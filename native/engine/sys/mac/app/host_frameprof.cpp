// sys/mac/app/host_frameprof.cpp - native port (development only, -autotest "frameprof"): per-frame
// times of the main loop and a sampling profiler of the main thread, to find what makes single frames
// slow (hitches) while the average frame rate is high. Engine.exe has nothing like it.
//
// The main loop reports each frame's end (ltmac_FrameProfFrame, from ltmac_AutotestFrame before the
// script's own work; script work can appear in the next frame, so keep screenshots outside measured windows). Between "frameprof start" and
// "frameprof stop":
//   - every frame's time, the d3d9metal counters of that frame (pipelines / shader functions built,
//     texture uploads) and the frame's start time go to a CSV file;
//   - a sampler thread interrupts the main thread every <interval> us (thread_suspend + the frame
//     pointer chain: no allocation or lock while the thread is stopped) and tags each stack with the
//     frame number; a frame longer than the spike threshold gets its samples symbolized (dladdr) and
//     the functions on most of its stacks printed ("frameprof: spike ...");
//   - stop prints the distribution (median, p90, p99, p99.9, max, frames over 8.3 / 16.7 / 33 ms), the
//     same for the main thread's CPU time of each frame (what the game itself spent: a frame whose wall
//     time is far above its CPU time waited - for the GPU, a lock, or a machine too busy to run it), and
//     the functions on most of the window's samples ("frameprof: <label> profile: ..."; inclusive and
//     self, the per-frame costs that set the average frame time);
//   - the files the client loads in the window (textures bound, models, sprites, sounds: the engine's
//     g_pfnLtmacLoadNote hook, kernel render.cpp) with the time each took: a spike lists what its
//     frame loaded ("frameprof:   loads: ..."), stop writes them all to <csv>.loads.txt;
//   - each spike's stacks folded ("frame <n> outer;...;inner <samples>") to <csv>.spikes.txt.
// CA_LOAD_LOG=1 prints every load of the whole run ("loadlog: <kind> <ms> ms frame <n>: <file>"),
// e.g. to see what a world load reads and what is left for the first frames of play;
// CA_LOAD_LOG_STACK=<text> also prints the call stack of each load whose file name contains the
// text (any case): who asked for a file the precache does not cover.
#include "bdefs.h"
#include "render.h"
#include "client_app.h"

#include <QuartzCore/CABase.h>
#include <cxxabi.h>
#include <time.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <strings.h>
#include <mach/mach.h>
#include <mach/thread_act.h>
#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

extern void (*g_pfnLtmacLoadNote)(const char *pKind, const char *pName, double fMs);   // kernel render.cpp

namespace {

typedef std::chrono::steady_clock Clock;

const int kMaxDepth = 64;
const size_t kRing = 32768;   // samples kept (32 s at 1 kHz; 17 MB, allocated by the first window)

struct Sample
{
	uint32_t frame;
	uint32_t depth;
	uintptr_t pc[kMaxDepth];
};

struct FrameRec
{
	unsigned frame;       // the samples' tag
	unsigned loopFrame;   // the main loop's frame number (as in "autotest: screenshot frame N")
	double startMs, ms;
	double cpuMs;         // the main thread's CPU time in the frame
	uint32_t pipelines, shaders, uploads;
	double pipeMs, shaderMs, drawableMs, frameWaitMs, gpuMs;
	uint64_t gpuBuffers, drawCalls;
	bool spike;
};

struct LoadRec
{
	unsigned frame;   // the samples' tag of the frame that loaded it
	const char *kind;
	std::string name;
	double ms;
};

struct Prof
{
	bool on = false;
	std::string csvPath, label;
	FILE *csv = NULL;
	double spikeMs = 25.0;
	std::atomic<unsigned> intervalUs{1000};
	int printTop = 18;
	Clock::time_point t0, frameStart;
	uint64_t cpuStartNs = 0;
	bool haveFrameStart = false;
	uint64_t firstSample = 0;   // the ring index of the window's first sample
	std::vector<FrameRec> frames;
	D3D9MStats lastStats, startStats;
	bool haveStats = false, haveStartStats = false;
	unsigned spikesPrinted = 0;
	std::vector<LoadRec> loads;   // the window's file loads (main thread)
	bool logLoads = false;        // CA_LOAD_LOG: print every load
	std::string logLoadStack;     // CA_LOAD_LOG_STACK: and the stack of these
	pthread_t mainPthread;
	unsigned loopFrame = 0;       // the main loop's latest frame number (for loadlog)

	// sampler
	thread_act_t mainThread = MACH_PORT_NULL;
	uintptr_t stackLo = 0, stackHi = 0;
	pthread_t sampler;
	bool samplerRunning = false;
	std::atomic<bool> sampling{false};
	std::atomic<bool> quit{false};
	std::atomic<uint32_t> curFrame{0};
	std::atomic<uint64_t> written{0};
	Sample *ring = NULL;
};
Prof g_p;

// the engine's load hook (kernel render.cpp): a texture bound, a model or a sprite loaded
void LoadNote(const char *pKind, const char *pName, double fMs)
{
	const bool bMain = g_p.mainThread != MACH_PORT_NULL && pthread_equal(pthread_self(), g_p.mainPthread);
	if (g_p.logLoads)
	{
		printf("loadlog: %s %.2f ms frame %u%s: %s\n", pKind, fMs, g_p.loopFrame, bMain ? "" : " (other thread)",
			pName ? pName : "?");
		if (!g_p.logLoadStack.empty() && pName)
		{
			std::string lower(pName);
			for (char &c : lower)
				c = (char)tolower((unsigned char)c);
			if (lower.find(g_p.logLoadStack) != std::string::npos)
			{
				void *pcs[48];
				const int n = backtrace(pcs, 48);
				char **syms = backtrace_symbols(pcs, n);
				for (int i = 1; i < n && syms; i++)
					printf("loadlog:   %s\n", syms[i]);
				free(syms);
			}
		}
	}
	if (g_p.on && bMain)
		g_p.loads.push_back({g_p.curFrame.load(std::memory_order_relaxed), pKind, pName ? pName : "?", fMs});
}

inline uintptr_t StripPAC(uintptr_t p)
{
	return p & 0x00007FFFFFFFFFFFull;
}

void *SamplerThread(void *)
{
	pthread_setname_np("frameprof sampler");
	// (above the game: on a busy machine the sampler starved and the spikes had no samples)
	pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
	while (!g_p.quit.load(std::memory_order_relaxed))
	{
		usleep(g_p.intervalUs.load(std::memory_order_relaxed));
		if (!g_p.sampling.load(std::memory_order_acquire))
			continue;
		const uint64_t idx = g_p.written.load(std::memory_order_relaxed);
		Sample &s = g_p.ring[idx % kRing];
		if (thread_suspend(g_p.mainThread) != KERN_SUCCESS)
			continue;
		arm_thread_state64_t st;
		mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
		uint32_t d = 0;
		if (thread_get_state(g_p.mainThread, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt) == KERN_SUCCESS)
		{
			s.pc[d++] = StripPAC((uintptr_t)arm_thread_state64_get_pc(st));
			s.pc[d++] = StripPAC((uintptr_t)arm_thread_state64_get_lr(st));
			uintptr_t fp = (uintptr_t)arm_thread_state64_get_fp(st);
			while (d < (uint32_t)kMaxDepth && fp >= g_p.stackLo && fp + 16 <= g_p.stackHi && !(fp & 7))
			{
				const uintptr_t next = ((const uintptr_t *)fp)[0];
				const uintptr_t ret = StripPAC(((const uintptr_t *)fp)[1]);
				if (!ret)
					break;
				s.pc[d++] = ret;
				if (next <= fp)
					break;
				fp = next;
			}
		}
		const uint32_t frame = g_p.curFrame.load(std::memory_order_relaxed);
		thread_resume(g_p.mainThread);
		if (!d)
			continue;
		s.depth = d;
		s.frame = frame;
		g_p.written.store(idx + 1, std::memory_order_release);
	}
	return NULL;
}

std::unordered_map<uintptr_t, std::string> g_symCache;

const std::string &Symbol(uintptr_t pc)
{
	auto it = g_symCache.find(pc);
	if (it != g_symCache.end())
		return it->second;
	std::string name;
	Dl_info info = {};
	if (dladdr((const void *)(pc - 1), &info) && info.dli_sname)
	{
		int status = 0;
		char *dem = abi::__cxa_demangle(info.dli_sname, NULL, NULL, &status);
		name = dem && status == 0 ? dem : info.dli_sname;
		free(dem);
		// drop the parameter list (long and rarely needed to tell the functions apart)
		size_t paren = name.find('(');
		if (paren != std::string::npos && paren > 0)
			name.erase(paren);
	}
	else
	{
		char b[64];
		snprintf(b, sizeof(b), "0x%lx", (unsigned long)pc);
		name = b;
	}
	if (info.dli_fname && name.compare(0, 2, "0x") != 0)
	{
		const char *base = strrchr(info.dli_fname, '/');
		name += std::string(" [") + (base ? base + 1 : info.dli_fname) + "]";
	}
	return g_symCache.emplace(pc, name).first->second;
}

// the files one frame loaded (by kind: count and time, then the slowest ones by name)
void PrintLoads(unsigned frame, const char *pPrefix)
{
	std::map<std::string, std::pair<int, double>> byKind;
	std::vector<const LoadRec *> v;
	for (const LoadRec &l : g_p.loads)
		if (l.frame == frame)
		{
			auto &k = byKind[l.kind];
			k.first++;
			k.second += l.ms;
			v.push_back(&l);
		}
	if (v.empty())
		return;
	std::string line;
	for (const auto &k : byKind)
	{
		char b[96];
		snprintf(b, sizeof(b), "%s%d %s%s %.1f ms", line.empty() ? "" : ", ", k.second.first, k.first.c_str(),
			k.second.first == 1 ? "" : "s", k.second.second);
		line += b;
	}
	std::sort(v.begin(), v.end(), [](const LoadRec *a, const LoadRec *b) { return a->ms > b->ms; });
	for (size_t i = 0; i < v.size() && i < 12; ++i)
	{
		char b[32];
		snprintf(b, sizeof(b), " (%.1f)", v[i]->ms);
		line += (i ? ", " : ": ") + v[i]->name + b;
	}
	if (v.size() > 12)
		line += ", ...";
	printf("%s%s\n", pPrefix, line.c_str());
}

// the samples of one frame: the functions on the most stacks (inclusive) and on top (self)
void PrintSpike(const FrameRec &r, FILE *pFolded)
{
	std::vector<const Sample *> ss;
	const uint64_t w = g_p.written.load(std::memory_order_acquire);
	// (the oldest slots are left out: the sampler may be writing the next one while this reads)
	const uint64_t kKeep = kRing - 256;
	for (uint64_t i = w > kKeep ? w - kKeep : 0; i < w; ++i)
		if (g_p.ring[i % kRing].frame == r.frame)
			ss.push_back(&g_p.ring[i % kRing]);
	printf("frameprof: spike frame %u at %.0f ms: %.2f ms (cpu %.2f ms, pipelines %u %.2f ms, shader functions %u %.2f ms, texture "
		"uploads %u), %zu samples\n", r.loopFrame, r.startMs, r.ms, r.cpuMs, r.pipelines, r.pipeMs, r.shaders, r.shaderMs, r.uploads,
		ss.size());
	if (ss.empty())
		return;
	if (pFolded)
	{
		std::map<std::string, int> folded;
		for (const Sample *s : ss)
		{
			std::string chain;
			for (uint32_t k = s->depth; k-- > 0;)
			{
				chain += Symbol(s->pc[k]);
				if (k)
					chain += ';';
			}
			folded[chain]++;
		}
		for (const auto &e : folded)
			fprintf(pFolded, "frame %u %s %d\n", r.loopFrame, e.first.c_str(), e.second);
	}
	std::map<std::string, int> incl, self;
	std::map<std::string, int> chainDepth;   // smallest depth from the bottom (for ordering)
	for (const Sample *s : ss)
	{
		std::vector<std::string> seen;
		for (uint32_t k = 0; k < s->depth; ++k)
		{
			const std::string &n = Symbol(s->pc[k]);
			if (k == 0)
				self[n]++;
			if (std::find(seen.begin(), seen.end(), n) != seen.end())
				continue;
			seen.push_back(n);
			incl[n]++;
			int fromBottom = (int)(s->depth - k);
			auto it = chainDepth.find(n);
			if (it == chainDepth.end() || fromBottom < it->second)
				chainDepth[n] = fromBottom;
		}
	}
	std::vector<std::pair<std::string, int>> v(incl.begin(), incl.end());
	// most samples first; equal counts: the outer function first (reads as a call chain)
	std::sort(v.begin(), v.end(), [&chainDepth](const std::pair<std::string, int> &a, const std::pair<std::string, int> &b) {
		if (a.second != b.second)
			return a.second > b.second;
		return chainDepth[a.first] < chainDepth[b.first];
	});
	const int n = (int)ss.size();
	int shown = 0;
	for (const auto &e : v)
	{
		if (shown >= g_p.printTop)
			break;
		// the frames every sample has (start, main, the main loop) say nothing
		if (e.second == n && chainDepth[e.first] <= 6)
			continue;
		printf("frameprof:   %3d%% %s\n", e.second * 100 / n, e.first.c_str());
		++shown;
	}
	std::vector<std::pair<std::string, int>> sv(self.begin(), self.end());
	std::sort(sv.begin(), sv.end(), [](const std::pair<std::string, int> &a, const std::pair<std::string, int> &b) {
		return a.second > b.second;
	});
	std::string top;
	for (size_t i = 0; i < sv.size() && i < 5; ++i)
	{
		char b[16];
		snprintf(b, sizeof(b), "%d%% ", sv[i].second * 100 / n);
		top += (i ? "; " : "") + std::string(b) + sv[i].first;
	}
	printf("frameprof:   self: %s\n", top.c_str());
	PrintLoads(r.frame, "frameprof:   loads: ");
}

// All samples of the window: the functions on most stacks (inclusive) and on top of them (self) -
// where the frames' time goes on average (the spikes are printed one by one above).
void PrintWindowProfile(const std::string &label)
{
	const uint64_t w = g_p.written.load(std::memory_order_acquire);
	const uint64_t kKeep = kRing - 256;
	uint64_t first = std::max(g_p.firstSample, w > kKeep ? w - kKeep : 0);
	if (w <= first)
		return;
	std::unordered_map<std::string, int> incl, self;
	std::unordered_map<std::string, int> chainDepth;
	std::map<std::string, int> folded;   // "outer;...;inner" -> samples (flame graph input)
	std::vector<std::string> seen;
	const int n = (int)(w - first);
	for (uint64_t i = first; i < w; ++i)
	{
		const Sample &smp = g_p.ring[i % kRing];
		std::string chain;
		for (uint32_t k = smp.depth; k-- > 0;)
		{
			chain += Symbol(smp.pc[k]);
			if (k)
				chain += ';';
		}
		folded[chain]++;
		seen.clear();
		for (uint32_t k = 0; k < smp.depth; ++k)
		{
			const std::string &name = Symbol(smp.pc[k]);
			if (k == 0)
				self[name]++;
			if (std::find(seen.begin(), seen.end(), name) != seen.end())
				continue;
			seen.push_back(name);
			incl[name]++;
			const int fromBottom = (int)(smp.depth - k);
			auto it = chainDepth.find(name);
			if (it == chainDepth.end() || fromBottom < it->second)
				chainDepth[name] = fromBottom;
		}
	}
	std::vector<std::pair<std::string, int>> v(incl.begin(), incl.end());
	std::sort(v.begin(), v.end(), [&chainDepth](const std::pair<std::string, int> &a, const std::pair<std::string, int> &b) {
		if (a.second != b.second)
			return a.second > b.second;
		return chainDepth[a.first] < chainDepth[b.first];
	});
	std::string foldedPath;
	if (!g_p.csvPath.empty())
	{
		foldedPath = g_p.csvPath;
		const size_t dot = foldedPath.rfind(".csv");
		if (dot != std::string::npos && dot + 4 == foldedPath.size())
			foldedPath.erase(dot);
		foldedPath += ".stacks.txt";
		if (FILE *f = fopen(foldedPath.c_str(), "w"))
		{
			for (const auto &e : folded)
				fprintf(f, "%s %d\n", e.first.c_str(), e.second);
			fclose(f);
		}
		else
			foldedPath.clear();
	}
	printf("frameprof: %s profile: %d samples (inclusive)%s%s\n", label.c_str(), n, foldedPath.empty() ? "" : ", stacks -> ",
		foldedPath.c_str());
	int shown = 0;
	for (const auto &e : v)
	{
		if (shown >= 45 || e.second * 200 < n)   // (down to 0.5%)
			break;
		if (e.second * 100 >= n * 97 && chainDepth[e.first] <= 6)
			continue;
		printf("frameprof:   %5.1f%% %s\n", e.second * 100.0 / n, e.first.c_str());
		++shown;
	}
	std::vector<std::pair<std::string, int>> sv(self.begin(), self.end());
	std::sort(sv.begin(), sv.end(), [](const std::pair<std::string, int> &a, const std::pair<std::string, int> &b) {
		return a.second > b.second;
	});
	printf("frameprof: %s profile: self\n", label.c_str());
	for (size_t i = 0; i < sv.size() && i < 25; ++i)
		printf("frameprof:   %5.1f%% %s\n", sv[i].second * 100.0 / n, sv[i].first.c_str());
}

double Percentile(std::vector<double> v, double p)
{
	if (v.empty())
		return 0.0;
	std::sort(v.begin(), v.end());
	size_t i = (size_t)std::min<double>(v.size() - 1, std::max(0.0, p / 100.0 * (v.size() - 1) + 0.5));
	return v[i];
}

D3D9MDevice *Device()
{
	if (!r_GetRenderStruct() || !r_GetRenderStruct()->m_bInitted)
		return NULL;
	return r_GetRenderStruct()->GetD3DDevice();
}

} // namespace

void ltmac_FrameProfInitMainThread()
{
	if (g_p.mainThread != MACH_PORT_NULL)
		return;
	g_p.mainThread = mach_thread_self();
	pthread_t self = pthread_self();
	g_p.stackHi = (uintptr_t)pthread_get_stackaddr_np(self);
	g_p.stackLo = g_p.stackHi - pthread_get_stacksize_np(self);
	g_p.mainPthread = self;
	const char *pLog = getenv("CA_LOAD_LOG");
	g_p.logLoads = pLog && *pLog && strcmp(pLog, "0") != 0;
	if (const char *pStack = getenv("CA_LOAD_LOG_STACK"))
	{
		g_p.logLoadStack = pStack;
		for (char &c : g_p.logLoadStack)
			c = (char)tolower((unsigned char)c);
	}
	if (g_p.logLoads)
		g_pfnLtmacLoadNote = LoadNote;
}

bool ltmac_FrameProfStart(const char *pCsvPath, double spikeMs, unsigned intervalUs, const char *pLabel)
{
	if (g_p.mainThread == MACH_PORT_NULL)
		return false;
	if (g_p.csv)
		fclose(g_p.csv);
	g_p.csv = pCsvPath && *pCsvPath ? fopen(pCsvPath, "w") : NULL;
	if (g_p.csv)
		fprintf(g_p.csv, "frame,start_ms,ms,cpu_ms,pipelines,pipeline_ms,shader_functions,shader_ms,texture_uploads,drawable_wait_ms,frame_wait_ms,gpu_completed_ms,gpu_buffers,draw_calls\n");
	g_p.csvPath = pCsvPath ? pCsvPath : "";
	g_p.label = pLabel ? pLabel : "";
	g_p.spikeMs = spikeMs > 0 ? spikeMs : 25.0;
	g_p.intervalUs = intervalUs ? intervalUs : 1000;
	g_p.frames.clear();
	g_p.frames.reserve(1 << 18);
	g_p.haveFrameStart = false;
	g_p.haveStats = false;
	g_p.spikesPrinted = 0;
	memset(&g_p.startStats, 0, sizeof(g_p.startStats));
	g_p.haveStartStats = false;
	if (D3D9MDevice *pDev = Device())
	{
		pDev->GetStats(&g_p.startStats);
		g_p.haveStartStats = true;
	}
	g_p.loads.clear();
	g_pfnLtmacLoadNote = LoadNote;
	g_p.t0 = Clock::now();
	printf("frameprof: clock base %.9f s (%s), main thread QoS 0x%x\n", CACurrentMediaTime(), g_p.label.c_str(),
		(unsigned)qos_class_self());
	if (!g_p.ring)
		g_p.ring = (Sample *)calloc(kRing, sizeof(Sample));
	// (the sample count keeps running across windows: a sample still being taken when the previous
	// window stopped lands after the ones before it; the frame numbers never repeat)
	if (!g_p.samplerRunning && intervalUs)
	{
		g_p.quit = false;
		g_p.samplerRunning = pthread_create(&g_p.sampler, NULL, SamplerThread, NULL) == 0;
	}
	g_p.firstSample = g_p.written.load(std::memory_order_acquire);
	g_p.on = true;
	g_p.sampling.store(intervalUs != 0 && g_p.samplerRunning, std::memory_order_release);
	return true;
}

void ltmac_FrameProfFrame(unsigned nFrame)
{
	g_p.loopFrame = nFrame;
	if (!g_p.on)
		return;
	const Clock::time_point now = Clock::now();
	D3D9MStats st;
	memset(&st, 0, sizeof(st));
	if (D3D9MDevice *pDev = Device())
		pDev->GetStats(&st);
	if (g_p.haveFrameStart)
	{
		FrameRec r;
		r.frame = g_p.curFrame.load(std::memory_order_relaxed);
		r.loopFrame = nFrame;
		r.startMs = std::chrono::duration<double, std::milli>(g_p.frameStart - g_p.t0).count();
		r.ms = std::chrono::duration<double, std::milli>(now - g_p.frameStart).count();
		r.cpuMs = (clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) - g_p.cpuStartNs) / 1e6;
		r.pipelines = g_p.haveStats ? (uint32_t)(st.pipelineCompiles - g_p.lastStats.pipelineCompiles) : 0;
		r.shaders = g_p.haveStats ? (uint32_t)(st.shaderCompiles - g_p.lastStats.shaderCompiles) : 0;
		r.uploads = g_p.haveStats ? (uint32_t)(st.textureUploads - g_p.lastStats.textureUploads) : 0;
		r.pipeMs = g_p.haveStats ? (st.pipelineCompileSeconds - g_p.lastStats.pipelineCompileSeconds) * 1000.0 : 0.0;
		r.shaderMs = g_p.haveStats ? (st.shaderCompileSeconds - g_p.lastStats.shaderCompileSeconds) * 1000.0 : 0.0;
		r.drawableMs = g_p.haveStats ? (st.drawableWaitSeconds - g_p.lastStats.drawableWaitSeconds) * 1000.0 : 0;
		r.frameWaitMs = g_p.haveStats ? (st.frameWaitSeconds - g_p.lastStats.frameWaitSeconds) * 1000.0 : 0;
		r.gpuMs = g_p.haveStats ? (st.gpuSeconds - g_p.lastStats.gpuSeconds) * 1000.0 : 0;
		r.gpuBuffers = g_p.haveStats ? st.gpuCompletedBuffers - g_p.lastStats.gpuCompletedBuffers : 0;
		r.drawCalls = g_p.haveStats ? st.drawCalls - g_p.lastStats.drawCalls : 0;
		r.spike = r.ms >= g_p.spikeMs;
		g_p.frames.push_back(r);
		// samples from here on belong to the next frame (this function's own work included)
		g_p.curFrame.fetch_add(1, std::memory_order_relaxed);
		// (the CSV rows and the spikes' stacks are written at stop: symbolizing a spike here took
		// the next frames' time and its samples)
	}
	else
		g_p.curFrame.fetch_add(1, std::memory_order_relaxed);
	g_p.lastStats = st;
	g_p.haveStats = true;
}

// The next frame starts now (after the script's own work of this frame: screenshots, image checks
// and this file's output are not counted).
void ltmac_FrameProfFrameBegin()
{
	if (!g_p.on)
		return;
	g_p.frameStart = Clock::now();
	g_p.cpuStartNs = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
	g_p.haveFrameStart = true;
}

bool ltmac_FrameProfActive()
{
	return g_p.on;
}

void ltmac_FrameProfStop(const char *pLabel)
{
	if (!g_p.on)
		return;
	g_p.on = false;
	g_p.sampling.store(false, std::memory_order_release);
	if (!g_p.logLoads)
		g_pfnLtmacLoadNote = NULL;
	FILE *pFolded = NULL;
	if (!g_p.csvPath.empty())
	{
		std::string sPath = g_p.csvPath;
		const size_t dot = sPath.rfind(".csv");
		if (dot != std::string::npos && dot + 4 == sPath.size())
			sPath.erase(dot);
		pFolded = fopen((sPath + ".spikes.txt").c_str(), "w");
	}
	// (at most 200 spikes are printed: the longest ones, in time order)
	std::vector<double> spikeMs;
	for (const FrameRec &r : g_p.frames)
		if (r.spike)
			spikeMs.push_back(r.ms);
	double minSpikeMs = 0.0;
	if (spikeMs.size() > 200)
	{
		std::nth_element(spikeMs.begin(), spikeMs.begin() + 199, spikeMs.end(), std::greater<double>());
		minSpikeMs = spikeMs[199];
	}
	for (const FrameRec &r : g_p.frames)
	{
		if (g_p.csv)
			fprintf(g_p.csv, "%u,%.3f,%.3f,%.3f,%u,%.3f,%u,%.3f,%u,%.3f,%.3f,%.3f,%llu,%llu\n", r.loopFrame, r.startMs, r.ms,
				r.cpuMs, r.pipelines, r.pipeMs, r.shaders, r.shaderMs, r.uploads, r.drawableMs, r.frameWaitMs, r.gpuMs,
				(unsigned long long)r.gpuBuffers, (unsigned long long)r.drawCalls);
		if (r.spike && r.ms >= minSpikeMs && g_p.spikesPrinted < 200)
		{
			++g_p.spikesPrinted;
			PrintSpike(r, pFolded);
		}
	}
	if (pFolded)
		fclose(pFolded);
	if (g_p.csv)
	{
		fclose(g_p.csv);
		g_p.csv = NULL;
	}
	std::vector<double> ms, cpu;
	ms.reserve(g_p.frames.size());
	cpu.reserve(g_p.frames.size());
	double total = 0.0, worst = 0.0, cpuTotal = 0.0;
	unsigned cpuOver8 = 0, cpuOver16 = 0;
	unsigned over8 = 0, over16 = 0, over33 = 0, pipes = 0, shaders = 0;
	for (const FrameRec &r : g_p.frames)
	{
		ms.push_back(r.ms);
		cpu.push_back(r.cpuMs);
		cpuTotal += r.cpuMs;
		cpuOver8 += r.cpuMs > 8.33;
		cpuOver16 += r.cpuMs > 16.67;
		total += r.ms;
		worst = std::max(worst, r.ms);
		over8 += r.ms > 8.33;
		over16 += r.ms > 16.67;
		over33 += r.ms > 33.3;
		pipes += r.pipelines;
		shaders += r.shaders;
	}
	const std::string label = pLabel && *pLabel ? pLabel : g_p.label;
	printf("frameprof: %s: %zu frames in %.1f s (%.0f fps): median %.2f ms, p90 %.2f, p99 %.2f, p99.9 %.2f, max %.2f; "
		"frames > 8.3 ms %u, > 16.7 ms %u, > 33 ms %u; pipelines built %u, shader functions %u%s%s\n",
		label.c_str(), ms.size(), total / 1000.0, ms.empty() ? 0.0 : ms.size() * 1000.0 / total, Percentile(ms, 50),
		Percentile(ms, 90), Percentile(ms, 99), Percentile(ms, 99.9), worst, over8, over16, over33, pipes, shaders,
		g_p.csvPath.empty() ? "" : " -> ", g_p.csvPath.c_str());
	printf("frameprof: %s cpu: main thread busy %.1f%% of the time; per frame median %.2f ms, p90 %.2f, p99 %.2f, p99.9 %.2f, "
		"max %.2f; frames > 8.3 ms %u, > 16.7 ms %u\n", label.c_str(), total > 0 ? cpuTotal * 100.0 / total : 0.0,
		Percentile(cpu, 50), Percentile(cpu, 90), Percentile(cpu, 99), Percentile(cpu, 99.9),
		cpu.empty() ? 0.0 : *std::max_element(cpu.begin(), cpu.end()), cpuOver8, cpuOver16);
	// the device's work per frame in the window (what the draws re-sent)
	if (g_p.haveStartStats && !ms.empty())
		if (D3D9MDevice *pDev = Device())
		{
			D3D9MStats st;
			pDev->GetStats(&st);
			const D3D9MStats &a = g_p.startStats;
			const double n = (double)ms.size();
			printf("frameprof: %s device: per frame %.0f draws, %.0f pipeline lookups, uniforms %.0f vertex / %.0f fragment / "
				"%.0f palette, %.0f texture and %.0f sampler bindings; %.0f lookups the bound key\n", label.c_str(), (st.drawCalls - a.drawCalls) / n,
				(st.pipelineLookups - a.pipelineLookups) / n, (st.vsUniformUploads - a.vsUniformUploads) / n,
				(st.psUniformUploads - a.psUniformUploads) / n, (st.paletteUploads - a.paletteUploads) / n,
				(st.textureBinds - a.textureBinds) / n, (st.samplerBinds - a.samplerBinds) / n,
				(st.pipelineRepeats - a.pipelineRepeats) / n);
		}
	PrintWindowProfile(label);
	// the window's loads: per kind, and every one to <csv>.loads.txt (frame as in the CSV)
	if (!g_p.loads.empty())
	{
		std::unordered_map<unsigned, unsigned> loopOf;
		for (const FrameRec &r : g_p.frames)
			loopOf[r.frame] = r.loopFrame;
		std::map<std::string, std::pair<int, double>> byKind;
		std::string loadsPath;
		FILE *f = NULL;
		if (!g_p.csvPath.empty())
		{
			loadsPath = g_p.csvPath;
			const size_t dot = loadsPath.rfind(".csv");
			if (dot != std::string::npos && dot + 4 == loadsPath.size())
				loadsPath.erase(dot);
			loadsPath += ".loads.txt";
			f = fopen(loadsPath.c_str(), "w");
		}
		for (const LoadRec &l : g_p.loads)
		{
			auto &k = byKind[l.kind];
			k.first++;
			k.second += l.ms;
			if (f)
				fprintf(f, "%u %s %.3f %s\n", loopOf.count(l.frame) ? loopOf[l.frame] : 0u, l.kind, l.ms, l.name.c_str());
		}
		if (f)
			fclose(f);
		std::string line;
		for (const auto &k : byKind)
		{
			char b[96];
			snprintf(b, sizeof(b), "%s%d %s%s %.1f ms", line.empty() ? "" : ", ", k.second.first, k.first.c_str(),
				k.second.first == 1 ? "" : "s", k.second.second);
			line += b;
		}
		printf("frameprof: %s loads: %s%s%s\n", label.c_str(), line.c_str(), f ? " -> " : "", f ? loadsPath.c_str() : "");
	}
	else
		printf("frameprof: %s loads: none\n", label.c_str());
	fflush(stdout);
}

void ltmac_FrameProfShutdown()
{
	g_p.on = false;
	g_p.sampling = false;
	if (g_p.samplerRunning)
	{
		g_p.quit = true;
		pthread_join(g_p.sampler, NULL);
		g_p.samplerRunning = false;
	}
}
