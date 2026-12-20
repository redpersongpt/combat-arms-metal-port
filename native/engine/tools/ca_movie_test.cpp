// ca_movie_test - WP-MEDIA test of the Bink videos (decision K5, B27; `make movie-test`).
//
// The movies are synthetic (engine/sys/mac/bink_shim/movie_pattern.h: every picture carries its own
// frame number and red/green/blue patches) and written with the converter's own writer, with the
// sizes, frame counts and exact Bink frame rates of the game's movies:
//   TestLogo    1024x768, 30 frames at 10000000/333333 (nelogo.bik), no sound
//   TestSound    640x480, 120 frames at 5000000/208333 (24 fps, like calogo.bik), 44.1 kHz stereo
//                1 kHz sine at half scale
//   TestCinema1..3  1280x720, 97/132/168 frames at 2500000/83333 (CabinFever_Ending01..03.bik)
// Phases (each prints CHECK lines; the exit code is the number of failures):
//   dll      LoadLibrary("Binkw32.dll") + the 13 GetProcAddress names BinkVideoMgr::Init uses
//   open     "game\movies\TESTLOGO.bik" -> Game/MOVIES/TestLogo.mov (case, '\'), the BINK fields
//            the engine reads; a missing movie fails like a missing .bik
//   play     BinkVideoInst::UpdateOnScreen's call order (Wait, CopyToBuffer, DoFrame, NextFrame)
//            on the logo: the pictures copied, in order, and Bink 1.5e's frame clock (+-1 frame);
//            the same with a 0.5 s stall of the caller: no backlog shown back-to-back, the clock
//            restarts like Bink's (startsyncframe = playedframes - 1)
//   surface  BINKSURFACE32/32R/24/565 conversion of the colour patches
//   sound    offline mixer: pictures following the sound clock (1 ms steps), the soundtrack's level
//            with BinkSetVolume (16384 = -6 dB, 65535 = 0 dB: DirectSound cannot amplify), a 0.5 s
//            stall caught up like Bink's big_sound_skip_adj (lateness/fps per frame), sound off
//            (BinkWait holds the movie while its tracks are off), a 2.4 s stall: BinkCopyToBuffer
//            skips 3 late copies and does the 4th, BINKNOSKIP copies and returns 1. With
//            ENGINE_SOUND=null (no mixer): no playing tracks, the frame clock on the wall clock.
//   engine   the engine itself (render_a on d3d9metal, offscreen 1280x800): CreateVideoMgr("BINK")
//            is not NULL, ILTVideoMgr plays the logo with RenderMovie's loop (client.cpp) and the
//            cinematic with the game's loop (GameClientShell::UpdateVideo, PLAYBACK_PAUSEATLASTFRAME);
//            every drawn frame is read back and its frame number decoded from the screen, where the
//            engine scaled and centred the movie; the times +-1 frame; PNGs of a logo and a
//            cinematic frame
//
// The expected values are worked out by hand from Bink 1.5e's code (the Windows client's binkw32.dll:
// _BinkDoFrame@4, _BinkWait@4, _BinkCopyToBufferRect@44; binkw32.cpp's header), not taken from the
// shim. The engine's loop on it: update k of
// UpdateOnScreen copies picture k-2 (k >= 2; update 1 picture 0) at k-1 frames after InitScreen's
// BinkDoFrame, update 1 at 1 frame. RenderMovie stops after update Frames-2 (IsAtLastFrame is
// FrameNum == Frames-1): (Frames-3)/fps. A PAUSEATLASTFRAME cinematic shows its last picture
// (Frames-2) at update Frames, (Frames-1)/fps - one frame before the movie's length Frames/fps.
//
// usage: ca_movie_test --dir DIR [--game GAMEROOT] [--keep]
//   DIR receives Game/MOVIES/*.mov and the PNGs (removed at the end unless --keep); GAMEROOT
//   (default $CA_GAME_ROOT) is only read: the engine phase starts the renderer from its .rez files.
#include "bdefs.h"

#include "clientmgr.h"
#include "consolecommands.h"
#include "console.h"
#include "render.h"
#include "videomgr.h"
#include "model_manager.h"
#include "icommandlineargs.h"
#include "CA_LocaleLanguageCode.h"
#include "iltclient.h"
#include "iltvideomgr.h"
#include "sys/mac/client_mac.h"
#include "window_mac.h"
#include "image_mac.h"

#include "movie_mac.h"
#include "movie_pattern.h"
#include "ltmac_sound.h"

#include <math.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <string>
#include <vector>

// RAD's headers last, as in binkvideomgrimpl.cpp (__NT__: their Win32 branch, mk/sound.mk)
#undef S32
#undef U32
#include "binkw32_mac.h"
#include "bink.h"

static ICommandLineArgs *command_line_args;
define_holder(ICommandLineArgs, command_line_args);

static ILTClient *ilt_client;
define_holder(ILTClient, ilt_client);

namespace {

int g_nFailures = 0;

void Check(const char *pName, bool bOk, const char *pFmt = "", ...)
{
	char detail[768];
	va_list ap;
	va_start(ap, pFmt);
	vsnprintf(detail, sizeof(detail), pFmt, ap);
	va_end(ap);
	printf("CHECK %-14s %s %s\n", pName, bOk ? "OK  " : "FAIL", detail);
	fflush(stdout);
	if (!bOk)
		++g_nFailures;
}

double now_s()
{
	struct timespec ts;
	clock_gettime(CLOCK_UPTIME_RAW, &ts);
	return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

// ---- the binkw32 entry points, typed as binkvideomgrimpl.h types them ---------------------------
typedef S32 (RADEXPLINK *BinkSoundFn)(BINKSNDSYSOPEN open, U32 param);
typedef BINKSNDOPEN (RADEXPLINK *BinkDSndFn)(U32 param);
typedef HBINK (RADEXPLINK *BinkOpenFn)(const char *name, U32 flags);
typedef void (RADEXPLINK *BinkCloseFn)(HBINK bnk);
typedef U32 (RADEXPLINK *BinkWaitFn)(HBINK bnk);
typedef S32 (RADEXPLINK *BinkToBufferFn)(HBINK bnk, void *dest, S32 destpitch, U32 destheight, U32 destx, U32 desty, U32 flags);
typedef U32 (RADEXPLINK *BinkDoFrameFn)(HBINK bnk);
typedef void (RADEXPLINK *BinkNextFrameFn)(HBINK bnk);
typedef S32 (RADEXPLINK *BinkIsSoftCursorFn)(void *surface, HCURSOR cur);
typedef S32 (RADEXPLINK *BinkCheckCursorFn)(HWND wnd, S32 x, S32 y, S32 w, S32 h);
typedef S32 (RADEXPLINK *BinkRestoreCursorFn)(S32 count);
typedef S32 (RADEXPLINK *BinkDX8SurfaceTypeFn)(void *surface);
typedef void (RADEXPLINK *BinkSetVolumeFn)(HBINK bnk, U32 trackid, S32 volume);
typedef S32 (RADEXPLINK *BinkSetSoundOnOffFn)(HBINK bnk, S32 onoff);
typedef char *(RADEXPLINK *BinkGetErrorFn)(void);

struct Bink
{
	HMODULE hDll = NULL;
	BinkSoundFn SetSoundSystem = NULL;
	BinkDSndFn OpenDirectSound = NULL;
	BinkOpenFn Open = NULL;
	BinkCloseFn Close = NULL;
	BinkWaitFn Wait = NULL;
	BinkToBufferFn CopyToBuffer = NULL;
	BinkDoFrameFn DoFrame = NULL;
	BinkNextFrameFn NextFrame = NULL;
	BinkIsSoftCursorFn IsSoftwareCursor = NULL;
	BinkCheckCursorFn CheckCursor = NULL;
	BinkRestoreCursorFn RestoreCursor = NULL;
	BinkDX8SurfaceTypeFn DX8SurfaceType = NULL;
	BinkSetVolumeFn SetVolume = NULL;
	BinkSetSoundOnOffFn SetSoundOnOff = NULL;
	BinkGetErrorFn GetError = NULL;
};
Bink g_bink;

// ---- test movies --------------------------------------------------------------------------------------
struct MovieSpec
{
	const char *name;
	uint32_t w, h, frames, rateNum, rateDiv, audioRate, audioChannels;
};
const MovieSpec kLogo = { "TestLogo", 1024, 768, 30, 10000000, 333333, 0, 0 };
const MovieSpec kSound = { "TestSound", 640, 480, 120, 5000000, 208333, 44100, 2 };
// CabinFever_Ending01..03.bik (PLAYCINEMA CabinFeverMove1..3)
const MovieSpec kCinemas[3] = { { "TestCinema1", 1280, 720, 97, 2500000, 83333, 0, 0 },
                                { "TestCinema2", 1280, 720, 132, 2500000, 83333, 0, 0 },
                                { "TestCinema3", 1280, 720, 168, 2500000, 83333, 0, 0 } };

double fps(const MovieSpec &m) { return (double)m.rateNum / m.rateDiv; }

bool WriteMovie(const std::string &path, const MovieSpec &m, std::string &err)
{
	LTMacMovieWriterParams p = {};
	p.width = m.w; p.height = m.h;
	p.rateNum = m.rateNum; p.rateDiv = m.rateDiv;
	p.audioRate = m.audioRate; p.audioChannels = m.audioChannels;
	p.codec = LTMAC_MOVIE_HEVC;
	char e[512] = "";
	LTMacMovieWriter *w = ltmac_movie_writer_open(path.c_str(), &p, e, sizeof(e));
	if (!w) { err = e; return false; }
	if (m.audioRate)
	{
		size_t n = (size_t)ceil((double)m.frames / fps(m) * m.audioRate);
		std::vector<int16_t> pcm(n * m.audioChannels);
		for (size_t i = 0; i < n; ++i)
		{
			int16_t v = (int16_t)lrint(16384.0 * sin(2.0 * M_PI * 1000.0 * (double)i / m.audioRate));
			for (uint32_t c = 0; c < m.audioChannels; ++c)
				pcm[i * m.audioChannels + c] = v;
		}
		ltmac_movie_writer_add_audio(w, pcm.data(), n);
	}
	size_t ys = (size_t)m.w * m.h, cs = (size_t)((m.w + 1) / 2) * ((m.h + 1) / 2);
	std::vector<uint8_t> yuv(ys + 2 * cs);
	for (uint32_t i = 0; i < m.frames; ++i)
	{
		ltmac_pattern::make_frame(i, m.w, m.h, yuv.data(), yuv.data() + ys, yuv.data() + ys + cs);
		if (!ltmac_movie_writer_add_frame_i420(w, yuv.data(), yuv.data() + ys, yuv.data() + ys + cs))
			break;
	}
	bool ok = ltmac_movie_writer_finish(w, e, sizeof(e), NULL) != 0;
	if (!ok) err = e;
	return ok;
}

// ---- phases ---------------------------------------------------------------------------------------------
void PhaseDll()
{
	Bink &b = g_bink;
	b.hDll = LoadLibrary("Binkw32.dll");           // binkw32_mac.h: this image
	if (!b.hDll)
	{
		Check("dll", false, "LoadLibrary(\"Binkw32.dll\") failed");
		return;
	}
	struct { void **fn; const char *name; } names[] = {
		{ (void **)&b.SetSoundSystem, "_BinkSetSoundSystem@8" }, { (void **)&b.OpenDirectSound, "_BinkOpenDirectSound@4" },
		{ (void **)&b.Open, "_BinkOpen@8" }, { (void **)&b.Close, "_BinkClose@4" }, { (void **)&b.Wait, "_BinkWait@4" },
		{ (void **)&b.CopyToBuffer, "_BinkCopyToBuffer@28" }, { (void **)&b.DoFrame, "_BinkDoFrame@4" },
		{ (void **)&b.NextFrame, "_BinkNextFrame@4" }, { (void **)&b.IsSoftwareCursor, "_BinkIsSoftwareCursor@8" },
		{ (void **)&b.CheckCursor, "_BinkCheckCursor@20" }, { (void **)&b.RestoreCursor, "_BinkRestoreCursor@4" },
		{ (void **)&b.DX8SurfaceType, "_BinkDX8SurfaceType@4" }, { (void **)&b.SetVolume, "_BinkSetVolume@12" },
		{ (void **)&b.SetSoundOnOff, "_BinkSetSoundOnOff@8" }, { (void **)&b.GetError, "_BinkGetError@0" },
	};
	int found = 0, total = (int)(sizeof(names) / sizeof(names[0]));
	std::string missing;
	for (auto &n : names)
	{
		*n.fn = (void *)GetProcAddress(b.hDll, n.name);
		if (*n.fn) ++found; else missing += std::string(" ") + n.name;
	}
	Check("dll", found == total, "LoadLibrary(\"Binkw32.dll\") -> this image, %d/%d GetProcAddress names%s%s", found, total,
		missing.empty() ? "" : ", missing:", missing.c_str());
	HMODULE hOther = LoadLibrary("ltmac_no_such_library.dll");
	Check("dll-other", hOther == NULL, "other DLL names go to compat LoadLibraryA (missing one: NULL)");
	// what BinkVideoMgr::Init does next: DirectSound sound
	if (b.SetSoundSystem && b.OpenDirectSound)
		Check("soundsystem", b.SetSoundSystem((BINKSNDSYSOPEN)b.OpenDirectSound, 0) != 0, "BinkSetSoundSystem(BinkOpenDirectSound, 0)");
}

void PhaseOpen()
{
	Bink &b = g_bink;
	if (!b.Open) return;
	HBINK h = b.Open("game\\movies\\TESTLOGO.bik", 0);
	Check("open", h != NULL, "BinkOpen(\"game\\\\movies\\\\TESTLOGO.bik\") -> Game/MOVIES/TestLogo.mov%s%s", h ? "" : ": ",
		h ? "" : b.GetError());
	if (h)
	{
		bool ok = h->Width == kLogo.w && h->Height == kLogo.h && h->Frames == kLogo.frames && h->FrameNum == 1 &&
			h->FrameRate == kLogo.rateNum && h->FrameRateDiv == kLogo.rateDiv;
		Check("bink-fields", ok, "Width %u Height %u Frames %u FrameNum %u FrameRate %u/%u", (unsigned)h->Width,
			(unsigned)h->Height, (unsigned)h->Frames, (unsigned)h->FrameNum, (unsigned)h->FrameRate, (unsigned)h->FrameRateDiv);
		b.Close(h);
	}
	HBINK hMissing = b.Open("Game\\MOVIES\\NoSuchMovie.bik", 0);
	const char *e = b.GetError ? b.GetError() : "";
	Check("open-missing", hMissing == NULL && e && *e, "BinkOpen of a missing movie: NULL, BinkGetError \"%s\"", e ? e : "");
	if (hMissing) b.Close(hMissing);
}

// BinkVideoInst::UpdateOnScreen's order on a w x h buffer; returns the frame numbers of the copies
// and their times (seconds after InitScreen's BinkDoFrame, which starts Bink's clock once the
// frame is decompressed). stallAfter > 0: the caller stalls for `stall` seconds after that update
// (a hitch of the main loop between two engine frames).
std::vector<int> PlayLikeEngine(HBINK h, std::vector<uint8_t> &buf, size_t pitch, std::vector<double> &times,
	int stallAfter = 0, double stall = 0.0)
{
	Bink &b = g_bink;
	std::vector<int> shown;
	times.clear();
	b.DoFrame(h);                                  // InitScreen: Bink's frame clock starts
	double t0 = now_s();
	for (int guard = 0; guard < 10000; ++guard)
	{
		while (b.Wait(h))
			usleep(1000);
		times.push_back(now_s() - t0);
		b.CopyToBuffer(h, buf.data(), (S32)pitch, h->Height, 0, 0, BINKSURFACE32);
		shown.push_back(ltmac_pattern::read_index(buf.data(), h->Width, h->Height, pitch));
		b.DoFrame(h);
		if (h->FrameNum == h->Frames - 1)          // IsAtLastFrame
			break;
		b.NextFrame(h);
		if (h->FrameNum == h->Frames - 1)          // RenderMovie: GetVideoStatus -> LT_FINISHED
			break;
		if ((int)shown.size() == stallAfter)
			usleep((useconds_t)(stall * 1e6));
	}
	return shown;
}

// shown[k] for the engine's order: the copy of update k shows what the DoFrame of update k-1
// decoded, so pictures 0, 0, 1, 2, ... (Bink's buffer holds the last decompressed frame)
bool ExpectedSequence(const std::vector<int> &shown, uint32_t frames, std::string &why)
{
	if (shown.size() != frames - 2) { why = "count " + std::to_string(shown.size()) + ", expected " + std::to_string(frames - 2); return false; }
	for (size_t k = 0; k < shown.size(); ++k)
	{
		int want = k == 0 ? 0 : (int)k - 1;
		if (shown[k] != want) { why = "update " + std::to_string(k + 1) + " shows " + std::to_string(shown[k]) + ", expected " + std::to_string(want); return false; }
	}
	why = "0, 0, 1 .. " + std::to_string(shown.back());
	return true;
}

// The longest interval between consecutive pictures (the first one from the clock start), the
// intended stall (index `skip`) left out. More than two frames means the loop itself was held up
// (a loaded machine, a cold decoder): Bink's BinkWait then restarts its clock - as on Windows - and
// every later picture moves, which is not what the timing checks measure; such a run is repeated.
double LongestGap(const std::vector<double> &times, int skip = -1)
{
	double g = 0.0;
	for (size_t i = 0; i < times.size(); ++i)
		if ((int)i != skip)
			g = fmax(g, times[i] - (i ? times[i - 1] : 0.0));
	return g;
}
const int kAttempts = 5;                         // (other jobs share the machine)

// The logo in UpdateOnScreen's order, up to kAttempts runs until one is not held up. Returns the
// last run's handle (open) in *keep when given, else closes it. `attempts`: runs made; `heldUp`:
// the longest gaps of the runs repeated.
std::vector<int> PlayLogo(std::vector<uint8_t> &buf, size_t pitch, std::vector<double> &times, int stallAfter, double stall,
	int &attempts, std::string &heldUp, HBINK *keep = NULL)
{
	Bink &b = g_bink;
	const double dur = 1.0 / fps(kLogo);
	std::vector<int> shown;
	heldUp.clear();
	for (attempts = 1; attempts <= kAttempts; ++attempts)
	{
		HBINK h = b.Open("Game\\MOVIES\\TestLogo.bik", 0);
		if (!h)
			break;
		shown = PlayLikeEngine(h, buf, pitch, times, stallAfter, stall);
		double g = LongestGap(times, stallAfter);
		bool again = g > 2.0 * dur + 0.002 && attempts < kAttempts;
		if (keep && !again)
			*keep = h;
		else
			b.Close(h);
		if (!again)
			break;
		char x[96];
		snprintf(x, sizeof(x), "%srun %d held up %.0f ms", heldUp.empty() ? "" : ", ", attempts, g * 1000.0);
		heldUp += x;
	}
	if (attempts > kAttempts) attempts = kAttempts;
	return shown;
}

std::string AttemptNote(int attempts, const std::string &heldUp)
{
	return attempts > 1 ? " [run " + std::to_string(attempts) + ": " + heldUp + "]" : std::string();
}

void PhasePlay()
{
	Bink &b = g_bink;
	if (!b.Open) return;
	size_t pitch = 1024 * 4;                       // the engine's 1024x1024 texture
	std::vector<uint8_t> buf(pitch * 1024, 0);
	std::vector<double> times;
	int attempts = 0;
	std::string heldUp;
	HBINK h = NULL;
	std::vector<int> shown = PlayLogo(buf, pitch, times, 0, 0.0, attempts, heldUp, &h);
	if (!h) { Check("play", false, "BinkOpen failed"); return; }
	std::string why;
	Check("play-order", ExpectedSequence(shown, kLogo.frames, why), "%u pictures copied: %s", (unsigned)shown.size(), why.c_str());
	// Bink 1.5e: update 1 at 1 frame after InitScreen's BinkDoFrame, the last (update Frames-2) at
	// Frames-3 frames; +-1 frame
	const double dur = 1.0 / fps(kLogo);
	double first = times.empty() ? -1.0 : times.front(), last = times.empty() ? -1.0 : times.back();
	double wantLast = (double)(kLogo.frames - 3) * dur;
	Check("play-clock", fabs(first - dur) <= dur && fabs(last - wantLast) <= dur,
		"first picture at %.3f s (due %.3f s), last at %.3f s (due %.3f s; %u frames at %.3f fps, +-1 frame)%s", first, dur, last,
		wantLast, (unsigned)kLogo.frames, fps(kLogo), AttemptNote(attempts, heldUp).c_str());
	// colour patches of the copied picture
	int rgb[3][3];
	bool pat = ltmac_pattern::check_patches(buf.data(), h->Width, h->Height, pitch, 40, rgb);
	Check("play-colour", pat, "patches R(%d,%d,%d) G(%d,%d,%d) B(%d,%d,%d) (BT.601 video range -> BGRA, +-40)", rgb[0][0], rgb[0][1],
		rgb[0][2], rgb[1][0], rgb[1][1], rgb[1][2], rgb[2][0], rgb[2][1], rgb[2][2]);

	// ---- surface types (the engine uses BINKSURFACE32; RAD's others for completeness) ----
	struct { U32 type; int bpp; const char *name; } types[] = {
		{ BINKSURFACE32R, 4, "32R" }, { BINKSURFACE24, 3, "24" }, { BINKSURFACE565, 2, "565" },
	};
	std::string detail;
	bool allOk = true;
	for (auto &t : types)
	{
		std::vector<uint8_t> d((size_t)h->Width * h->Height * t.bpp + 16, 0);
		b.CopyToBuffer(h, d.data(), (S32)(h->Width * t.bpp), h->Height, 0, 0, t.type);
		bool ok = true;
		for (int k = 0; k < 3; ++k)
		{
			ltmac_pattern::Cell c = ltmac_pattern::patch(h->Width, h->Height, k);
			const uint8_t *p = d.data() + (size_t)(c.y + c.h / 2) * h->Width * t.bpp + (size_t)(c.x + c.w / 2) * t.bpp;
			int r, g, bl;
			if (t.type == BINKSURFACE32R) { r = p[0]; g = p[1]; bl = p[2]; }
			else if (t.type == BINKSURFACE24) { bl = p[0]; g = p[1]; r = p[2]; }
			else { uint16_t v = (uint16_t)(p[0] | p[1] << 8); r = (v >> 11) << 3; g = ((v >> 5) & 63) << 2; bl = (v & 31) << 3; }
			int want[3] = { k == 0 ? 255 : 0, k == 1 ? 255 : 0, k == 2 ? 255 : 0 };
			int got[3] = { r, g, bl };
			for (int c2 = 0; c2 < 3; ++c2)
				if (abs(got[c2] - want[c2]) > 48) ok = false;
		}
		detail += std::string(" ") + t.name + (ok ? " ok" : " WRONG");
		allOk = allOk && ok;
	}
	Check("surface", allOk, "patch colours in BINKSURFACE%s", detail.c_str());
	b.Close(h);

	// ---- a 0.5 s stall of the caller after update 10 ----
	// Bink 1.5e's BinkWait, more than two frames late on a movie without sound: the clock restarts
	// (startsynctime = now, startsyncframe = playedframes - 1). The late picture comes at once, the
	// next one 2 frames later, then 1 frame apart again: no backlog shown back-to-back, and the
	// movie ends stall + 1 frame later.
	const int K = 10;
	const double stall = 0.5;
	shown = PlayLogo(buf, pitch, times, K, stall, attempts, heldUp);
	bool order = ExpectedSequence(shown, kLogo.frames, why);
	bool ok = order && (int)times.size() > K + 2;
	double gapStall = 0, gapAfter = 0, minGap = 1e9, maxGap = 0, tail = 0, wantTail = 0;
	if (ok)
	{
		gapStall = times[K] - times[K - 1];         // update K+1, the first after the stall
		gapAfter = times[K + 1] - times[K];
		for (size_t i = K + 2; i < times.size(); ++i)
		{
			double g = times[i] - times[i - 1];
			minGap = g < minGap ? g : minGap;
			maxGap = g > maxGap ? g : maxGap;
		}
		tail = times.back() - times[K];             // update Frames-2 is (Frames-2-K) frames after update K+1
		wantTail = (double)(kLogo.frames - 2 - K) * dur;
		ok = gapStall >= stall - 0.005 && fabs(gapAfter - 2.0 * dur) <= 0.5 * dur && minGap >= 0.5 * dur &&
			maxGap <= 1.5 * dur && fabs(tail - wantTail) <= dur;
	}
	Check("play-stall", ok,
		"%s; %.0f ms stall after update %d: next picture after %.3f s, then %.1f frames, then %.1f..%.1f frames apart "
		"(Bink: 2, then 1); last picture %.3f s after the late one (due %.3f s), ends at %.3f s%s",
		order ? why.c_str() : ("order: " + why).c_str(), stall * 1000.0, K, gapStall, gapAfter / dur, minGap / dur, maxGap / dur,
		tail, wantTail, times.empty() ? 0.0 : times.back(), AttemptNote(attempts, heldUp).c_str());
}

double RenderRms(int frames)
{
	std::vector<float> out((size_t)frames * 2);
	int done = ltmac_sound_render(out.data(), frames);
	double sum = 0;
	for (int i = 0; i < done * 2; ++i)
		sum += (double)out[i] * out[i];
	return done ? sqrt(sum / (done * 2)) : 0.0;
}

void PhaseSound()
{
	Bink &b = g_bink;
	if (!b.Open) return;
	ltmac_sound_set_offline(1);                    // the mixer advances only when rendered here
	const bool mixer = ltmac_sound_is_offline() != 0;
	HBINK h = b.Open("Game\\MOVIES\\TestSound.bik", 0);
	if (!h) { Check("sound", false, "BinkOpen failed"); return; }
	const double dur = 1.0 / fps(kSound);
	if (!mixer)
	{
		// ENGINE_SOUND=null (sound_null.cpp): no sound output opens - Bink with a failed sound open:
		// no playing tracks, soundon 0, the frame clock on the wall clock (update 1 one frame after
		// the first BinkDoFrame)
		Check("sound-open", h->soundon == 0 && h->playingtracks == 0 && h->NumTracks == 1,
			"no sound backend (ENGINE_SOUND=null): soundon %d, playingtracks %u, %d track(s) in the movie", (int)h->soundon,
			(unsigned)h->playingtracks, (int)h->NumTracks);
		b.DoFrame(h);
		double t0 = now_s();
		while (b.Wait(h))
			usleep(200);
		double t = now_s() - t0;
		Check("sound-null-clock", t >= dur - 0.002 && t <= dur + 0.010, "update 1 due after %.4f s on the wall clock (frame %.4f s)", t,
			dur);
		b.Close(h);
		return;
	}
	Check("sound-open", h->soundon != 0 && h->playingtracks == 1 && h->NumTracks == 1, "soundon %d, playingtracks %u, %d track(s)",
		(int)h->soundon, (unsigned)h->playingtracks, (int)h->NumTracks);
	const double full = 0.5 / sqrt(2.0);           // 1 kHz sine at half scale
	const int step = 44;                           // ~1 ms of sound at 44.1 kHz (the mixer's rate)
	double audioT = 0.0;                           // sound rendered (played) so far
	b.SetVolume(h, 0, 16384);                      // -6 dB
	// The engine's order (InitScreen's BinkDoFrame, then BinkWait / copy / DoFrame / NextFrame per
	// update); offline the movie's timer is the sound alone: the sound time at which each update
	// becomes due. Returns -1 if it never does.
	auto update = [&]() -> double {
		for (int guard = 0; b.Wait(h); ++guard)
		{
			if (guard > 100000) return -1.0;
			RenderRms(step);
			audioT += (double)step / LTMAC_SOUND_RATE;
		}
		double t = audioT;
		b.DoFrame(h);
		b.NextFrame(h);
		return t;
	};
	b.DoFrame(h);                                  // frame clock + sound start
	// ---- pictures on the sound clock: update 1 at 1 frame, update k >= 2 at k-1 frames ----
	double worst = 0.0;
	std::string seq;
	const int nUpd = 12;
	for (int k = 1; k <= nUpd; ++k)
	{
		double t = update(), want = (k == 1 ? 1 : k - 1) * dur;
		worst = fmax(worst, fabs(t - want));
		if (k <= 4 || k == nUpd) { char x[48]; snprintf(x, sizeof(x), "%s%d:%.4f", seq.empty() ? "" : " ", k, t); seq += x; }
		else if (k == 5) seq += " ..";
	}
	// Bink's timer has whole milliseconds: startsynctime and the due time are truncated (a frame
	// comes up to 2 ms early), and the sound advances here in ~1 ms steps
	Check("sound-clock", worst <= 0.002, "updates due at sound time %s s (frame %.4f s): worst %.2f ms off (ms timer)", seq.c_str(),
		dur, worst * 1000.0);
	// ---- level: 0.5 s of sound while the pictures stand still (the stall below) ----
	double r1 = RenderRms(22050);
	audioT += 22050.0 / LTMAC_SOUND_RATE;
	double db1 = 20.0 * log10(r1 / (full * 0.5));
	Check("sound-level", fabs(db1) <= 0.5, "BinkSetVolume 16384: RMS %.4f, expected %.4f (%+.2f dB)", r1, full * 0.5, db1);
	// ---- the stall: Bink 1.5e with sound tracks shifts its clock by the lateness and takes the
	// shift back by lateness/fps per shown frame (big_sound_skip_adj/reduce) ----
	double late = audioT - (double)nUpd * dur;     // update nUpd+1 (playedframes nUpd) was due at nUpd frames
	double reduce = late * dur;
	U32 wLate = b.Wait(h);
	b.DoFrame(h);
	b.NextFrame(h);
	U32 wNext = b.Wait(h);
	double t0 = audioT, worstGap = 0.0, firstGap = 0.0;
	for (int i = 0; i < 6; ++i)
	{
		double t = update();
		double gap = t - t0;
		if (i == 0) firstGap = gap;
		worstGap = fmax(worstGap, fabs(gap - (dur - reduce)));
		t0 = t;
	}
	Check("sound-stall", wLate == 0 && wNext != 0 && worstGap <= 0.002,
		"%.3f s late: that picture at once (wait %u), the next not (wait %u); next 6 every %.2f ms of sound (Bink: frame %.2f - "
		"lateness/fps %.2f = %.2f ms), worst %.2f ms off", late, (unsigned)wLate, (unsigned)wNext, firstGap * 1000.0, dur * 1000.0,
		reduce * 1000.0, (dur - reduce) * 1000.0, worstGap * 1000.0);
	b.SetVolume(h, 0, 65535);                      // the game's 100 %: DirectSound stays at 0 dB
	RenderRms(4410);
	double r2 = RenderRms(8820);
	double db2 = 20.0 * log10(r2 / full);
	Check("sound-max", fabs(db2) <= 0.5, "BinkSetVolume 65535: RMS %.4f, expected %.4f (%+.2f dB, no amplification)", r2, full, db2);
	// 0.3 s of sound without an update: the next frame is due. Bink 1.5e's BinkWait holds a movie
	// with playing tracks while its sound is off; turning it on restarts the clock (due 1 frame later).
	U32 wDue = b.Wait(h);
	b.SetSoundOnOff(h, 0);
	U32 wOff = b.Wait(h);
	double r3 = RenderRms(4410);
	Check("sound-off", r3 < 1e-4 && wDue == 0 && wOff == 1, "BinkSetSoundOnOff(0): RMS %.6f; BinkWait %u with the sound on, %u off",
		r3, (unsigned)wDue, (unsigned)wOff);
	S32 on = b.SetSoundOnOff(h, 1);
	U32 wOn = b.Wait(h);
	double r4 = RenderRms(4410);
	Check("sound-on", on == 1 && wOn == 1 && r4 > 0.1, "BinkSetSoundOnOff(1): %d, BinkWait %u (the clock restarts), RMS %.4f", (int)on,
		(unsigned)wOn, r4);
	b.Close(h);

	// ---- a 2.4 s stall with sound: BinkCopyToBuffer skips late copies ----
	// Worked out from _BinkWait@4 / _BinkCopyToBufferRect@44 for 24 fps (frame 41.67 ms,
	// twoframestime 83 ms), stall after update 3 (sound at ~83 ms, playedframes 3):
	//   A1 Wait: 2358 ms late -> skip_adj 2358 - 98; copy 98 ms late -> skipped (1)
	//   A2 Wait: 57 ms late; copy 155 -> skipped (2)
	//   A3 Wait: 113 late -> skip_adj 113 - 4; copy 2166 -> skipped (3)
	//   A4 Wait: 2124 late -> skip_adj 2124 - 88; copy 197 -> the 4th late one is copied (picture 5)
	//   A5 Wait: 156 late; copy 2042 late -> skipped again, but BINKNOSKIP copies it and returns 1 (picture 6)
	// BinkWait returns 0 every time (behind); the buffer keeps picture 1 through the skipped copies.
	h = b.Open("Game\\MOVIES\\TestSound.bik", 0);
	if (!h) { Check("sound-skip", false, "BinkOpen failed"); return; }
	std::vector<uint8_t> buf((size_t)h->Width * 4 * h->Height, 0);
	const size_t pitch = (size_t)h->Width * 4;
	b.DoFrame(h);
	for (int k = 0; k < 3; ++k)
	{
		for (int guard = 0; b.Wait(h) && guard < 1000; ++guard)
			RenderRms(step);
		b.CopyToBuffer(h, buf.data(), (S32)pitch, h->Height, 0, 0, BINKSURFACE32);
		b.DoFrame(h);
		b.NextFrame(h);
	}
	RenderRms((int)(2.4 * LTMAC_SOUND_RATE));
	const S32 wantRet[5] = { 1, 1, 1, 0, 1 };
	const int wantPic[5] = { 1, 1, 1, 5, 6 };
	bool skipOk = true;
	std::string got;
	for (int k = 0; k < 5; ++k)
	{
		U32 w = b.Wait(h);
		S32 r = b.CopyToBuffer(h, buf.data(), (S32)pitch, h->Height, 0, 0, BINKSURFACE32 | (k == 4 ? BINKNOSKIP : 0));
		int pic = ltmac_pattern::read_index(buf.data(), h->Width, h->Height, pitch);
		skipOk = skipOk && w == 0 && r == wantRet[k] && pic == wantPic[k];
		char x[48];
		snprintf(x, sizeof(x), "%sA%d wait %u copy %d picture %d", k ? ", " : "", k + 1, (unsigned)w, (int)r, pic);
		got += x;
		b.DoFrame(h);
		b.NextFrame(h);
	}
	Check("sound-skip", skipOk, "%s (Bink: copies 1,1,1,0,1 with BINKNOSKIP last, pictures 1,1,1,5,6; skipped %u)", got.c_str(),
		(unsigned)h->skippedblits);
	b.Close(h);
	LTMacSoundStats st;
	ltmac_sound_get_stats(&st);
	Check("sound-close", st.streams_open == 0, "streams open after BinkClose: %d", st.streams_open);
}

// ---- engine phase -------------------------------------------------------------------------------------
const char *g_GameRezFiles[] = {
	"GMS", "ATTACH_M", "ATTACH_T", "CHARS_M_BODY", "CHARS_M_FACE", "CHARS_M_HAND", "CHARS_M_HEAD",
	"CHARS_T_FACE", "CHARS_T_HAND", "CHARS_T_HEAD", "ClanMark0", "CLASSICONS", "CLIENTFX", "FONTS", "FX",
	"LOGO", "MODELS", "PREFABS", "PROPS", "PS", "SND", "TEXFX", "UI_SCR_Common", "UI_SND", "WORLDS",
	"Sprites", "TEXTURESCRIPTS", "TEXTUREEFFECTGROUPS", "ATTRIBUTES", "RS", "SHADERS", "TEXTURES", "XML",
};

// The back buffer, read back (IDirect3DDevice9::GetRenderTargetData)
bool ReadBackBuffer(std::vector<uint8_t> &px, uint32_t &w, uint32_t &h, size_t &pitch)
{
	IDirect3DDevice9 *pDev = r_GetRenderStruct()->GetD3DDevice();
	if (!pDev) return false;
	IDirect3DSurface9 *pRT = NULL, *pSys = NULL;
	if (FAILED(pDev->GetRenderTarget(0, &pRT)) || !pRT) return false;
	D3DSURFACE_DESC desc;
	pRT->GetDesc(&desc);
	bool ok = false;
	if (SUCCEEDED(pDev->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &pSys, NULL)) &&
		SUCCEEDED(pDev->GetRenderTargetData(pRT, pSys)))
	{
		D3DLOCKED_RECT lr;
		if (SUCCEEDED(pSys->LockRect(&lr, NULL, D3DLOCK_READONLY)))
		{
			w = desc.Width; h = desc.Height; pitch = (size_t)w * 4;
			px.resize(pitch * h);
			for (uint32_t y = 0; y < h; ++y)
				memcpy(px.data() + y * pitch, (const uint8_t *)lr.pBits + (size_t)y * lr.Pitch, pitch);
			pSys->UnlockRect();
			ok = true;
		}
	}
	if (pSys) pSys->Release();
	pRT->Release();
	return ok;
}

// The frame number on the screen: the engine fits the movie to the screen keeping its aspect ratio
// and centres it (BinkVideoInst::UpdateOnScreen).
int ScreenIndex(const std::vector<uint8_t> &px, uint32_t sw, uint32_t sh, size_t pitch, uint32_t vw, uint32_t vh)
{
	uint32_t rw = r_GetRenderStruct()->m_Width, rh = r_GetRenderStruct()->m_Height;
	uint32_t nW = rw, nH = nW * vh / vw;
	if (nH > rh) { nH = rh; nW = nH * vw / vh; }
	double sx = (double)sw / rw, sy = (double)sh / rh;   // back buffer vs render mode (Retina)
	double x0 = (rw - nW) / 2.0, y0 = (rh - nH) / 2.0;
	return ltmac_pattern::read_index_at(vw, vh, [&](uint32_t x, uint32_t y) {
		uint32_t X = (uint32_t)((x0 + (x + 0.5) * nW / vw) * sx), Y = (uint32_t)((y0 + (y + 0.5) * nH / vh) * sy);
		if (X >= sw) X = sw - 1;
		if (Y >= sh) Y = sh - 1;
		return px.data() + (size_t)Y * pitch + (size_t)X * 4;
	});
}

bool BootEngine(const std::string &gameRoot, std::vector<char *> &args)
{
	if (chdir(gameRoot.c_str()) != 0)
	{
		Check("engine", false, "cannot enter the game root %s", gameRoot.c_str());
		return false;
	}
	dsi_SetConsoleEcho(false);
	command_line_args->Init((int32)args.size(), &args[0]);
	CA_LanguageLocale::Init();
	g_IsHeadlessClient = false;
	g_ClientGlob = ClientGlob();
	g_ClientGlob.m_bConsoleEnabled = true;
	g_ClientGlob.m_bInputEnabled = LTTRUE;
	g_ClientGlob.m_WndClassName = (char *)"Combat_Arms";
	g_ClientGlob.m_WndCaption = "Combat_Arms";
	g_ClientGlob.m_hMainWnd = (HWND)ltmac_CreateMainWindow("Combat Arms (movie test)", 1280, 800, 0);
	if (!g_ClientGlob.m_hMainWnd || dsi_Init() != 0)
	{
		Check("engine", false, "window / dsi_Init failed");
		return false;
	}
	ModelManager::Init();
	cm_Init();
	g_ClientGlob.m_bClientActive = LTTRUE;
	if (!g_pClientMgr)
	{
		Check("engine", false, "cm_Init failed");
		return false;
	}
	std::vector<std::string> trees;
	trees.push_back("Game");
	for (size_t i = 0; i < sizeof(g_GameRezFiles) / sizeof(g_GameRezFiles[0]); ++i)
		trees.push_back(std::string("Game\\") + g_GameRezFiles[i] + ".rez");
	trees.push_back("engine.rez");
	const char *resTrees[MAX_RESTREES];
	uint32 nResTrees = 0;
	for (size_t i = 0; i < trees.size() && nResTrees < MAX_RESTREES; ++i)
		resTrees[nResTrees++] = trees[i].c_str();
	const char *configFiles[] = { "autoexec.cfg" };
	g_bMacSkipClientShell = true;                  // no CShell: CClientMgr::Init stops before it
	g_pClientMgr->Init(resTrees, nResTrees, 1, configFiles);
	c_InitConsoleCommands();
	con_InitBare();
	c_CommandHandler("windowed 1");
	c_CommandHandler("ScreenWidth 1280");
	c_CommandHandler("ScreenHeight 800");
	c_CommandHandler("BitDepth 32");
	LTRESULT rr = g_pClientMgr->StartRenderFromGlobals();
	RenderStruct *pRS = r_GetRenderStruct();
	bool ok = rr == LT_OK && pRS && pRS->m_bInitted && pRS->GetD3DDevice();
	Check("engine", ok, "render_a on d3d9metal, %ux%u offscreen", (unsigned)g_RMode.m_Width, (unsigned)g_RMode.m_Height);
	return ok;
}

std::string MoviePath(const std::string &dir, const MovieSpec &m)
{
	// Windows-style name with '\' (the engine passes "Game\MOVIES\X.bik"; here absolute)
	std::string p = dir + "/Game/MOVIES/" + m.name + ".bik";
	for (char &c : p)
		if (c == '/') c = '\\';
	return p;
}

void PhaseEngine(const std::string &dir, const std::string &gameRoot, std::vector<char *> &args)
{
	if (!BootEngine(gameRoot, args))
		return;
	// CClientMgr::Init (clientmgr.cpp): after OnEngineInitialized, which needs CShell
	g_pClientMgr->m_pVideoMgr = CreateVideoMgr("BINK");
	Check("videomgr", g_pClientMgr->m_pVideoMgr != NULL, "CreateVideoMgr(\"BINK\") -> %s",
		g_pClientMgr->m_pVideoMgr ? "BinkVideoMgr (binkvideomgrimpl.cpp on the native binkw32)" : "NULL");
	if (!g_pClientMgr->m_pVideoMgr)
		return;
	g_pClientMgr->m_pVideoMgr->OnRenderInit();
	ILTVideoMgr *pV = ilt_client->VideoMgr();

	std::vector<uint8_t> px;
	uint32_t sw = 0, sh = 0;
	size_t pitch = 0;

	// ---- logo: RenderMovie (client.cpp) ----
	{
		const double dur = 1.0 / fps(kLogo);
		std::string path = MoviePath(dir, kLogo), heldUp;
		std::vector<int> shown;
		std::vector<double> times;                 // after each UpdateVideo, from StartOnScreenVideo
		int nFlips = 0, attempts = 0;
		double tEnd = -1.0;
		bool savedPng = false, started = true;
		for (attempts = 1; attempts <= kAttempts; ++attempts)
		{
			HVIDEOI hVideo = NULL;
			LTRESULT r = pV->StartOnScreenVideo(path.c_str(), PLAYBACK_FULLSCREEN, hVideo);
			started = r == LT_OK && hVideo;
			if (!started)
			{
				Check("logo-start", false, "StartOnScreenVideo(PLAYBACK_FULLSCREEN): %u", (unsigned)r);
				break;
			}
			shown.clear();
			times.clear();
			nFlips = 0;
			double t0 = now_s();
			tEnd = -1.0;
			while (hVideo && now_s() - t0 < 10.0)
			{
				ltmac_PumpEvents();
				usleep(1000);                      // Sleep(1)
				if (pV->UpdateVideo(hVideo) != LT_OK)
					break;
				times.push_back(now_s() - t0);
				if (ReadBackBuffer(px, sw, sh, pitch))
				{
					shown.push_back(ScreenIndex(px, sw, sh, pitch, kLogo.w, kLogo.h));
					if (!savedPng && shown.size() == kLogo.frames / 2)
						savedPng = ltmac_WritePNG((dir + "/logo_frame.png").c_str(), px.data(), (int)sw, (int)sh, (int)pitch, 0) != 0;
				}
				if (pV->GetVideoStatus(hVideo) == LT_FINISHED)
				{
					tEnd = now_s() - t0;
					pV->StopVideo(hVideo);
					hVideo = NULL;
					break;
				}
				ilt_client->FlipScreen(0);
				++nFlips;
			}
			if (hVideo) pV->StopVideo(hVideo);
			double g = LongestGap(times);
			if (g <= 2.0 * dur + 0.002 || attempts == kAttempts)
				break;
			char x[96];
			snprintf(x, sizeof(x), "%srun %d held up %.0f ms", heldUp.empty() ? "" : ", ", attempts, g * 1000.0);
			heldUp += x;
		}
		if (started)
		{
			Check("logo-start", true, "StartOnScreenVideo(PLAYBACK_FULLSCREEN): 0");
			std::string why;
			Check("logo-screen", ExpectedSequence(shown, kLogo.frames, why), "frame numbers read back from the screen: %s (%d presented)",
				why.c_str(), nFlips);
			double want = (double)(kLogo.frames - 3) * dur;
			Check("logo-time", tEnd >= 0.0 && fabs(tEnd - want) <= dur,
				"finished after %.3f s (due at %.3f s = %u-3 frames, +-1 frame)%s", tEnd, want, (unsigned)kLogo.frames,
				AttemptNote(attempts, heldUp).c_str());
			Check("logo-png", savedPng, "%s/logo_frame.png", dir.c_str());
		}
	}

	// ---- cinematics: the game's loop (GameClientShell::StartVideo/UpdateVideo, PAUSEATLASTFRAME) ----
	bool savedPng = false;
	for (int ci = 0; ci < 3; ++ci)
	{
		const MovieSpec &kCinema = kCinemas[ci];
		const double dur = 1.0 / fps(kCinema);
		char tag[32];
		auto name = [&](const char *what) { snprintf(tag, sizeof(tag), "cinema%d-%s", ci + 1, what); return tag; };
		std::string path = MoviePath(dir, kCinema), heldUp;
		const int lastShown = (int)kCinema.frames - 2;   // the picture it stops on
		double tLast = -1.0, tFinished = -1.0;
		int maxSeen = -1, nAfter = 0, nAfterOk = 0, nBackwards = 0, attempts = 0;
		bool started = true;
		for (attempts = 1; attempts <= kAttempts; ++attempts)
		{
			HVIDEOI hVideo = NULL;
			LTRESULT r = pV->StartOnScreenVideo(path.c_str(), PLAYBACK_FULLSCREEN | PLAYBACK_PAUSEATLASTFRAME, hVideo);
			started = r == LT_OK && hVideo;
			if (!started)
			{
				Check(name("start"), false, "%s: StartOnScreenVideo(PLAYBACK_FULLSCREEN | PLAYBACK_PAUSEATLASTFRAME): %u",
					kCinema.name, (unsigned)r);
				break;
			}
			pV->SetVideoVolume(hVideo, 80);
			double t0 = now_s(), tPrev = 0.0, longest = 0.0;
			tLast = tFinished = -1.0;
			maxSeen = -1; nAfter = nAfterOk = nBackwards = 0;
			int prev = -1;
			while (now_s() - t0 < 12.0)
			{
				ltmac_PumpEvents();
				pV->UpdateVideo(hVideo);           // between End3D and Start3D, as the game calls it
				double t = now_s() - t0;
				if (tLast < 0.0)
					longest = fmax(longest, t - tPrev);
				tPrev = t;
				int idx = -1;
				if (ReadBackBuffer(px, sw, sh, pitch))
					idx = ScreenIndex(px, sw, sh, pitch, kCinema.w, kCinema.h);
				if (idx < prev) ++nBackwards;
				prev = idx;
				if (idx > maxSeen) maxSeen = idx;
				if (!savedPng && ci == 0 && idx == (int)kCinema.frames / 2)
					savedPng = ltmac_WritePNG((dir + "/cinema_frame.png").c_str(), px.data(), (int)sw, (int)sh, (int)pitch, 0) != 0;
				if (tFinished < 0.0 && pV->GetVideoStatus(hVideo) == LT_FINISHED)
					tFinished = now_s() - t0;
				if (idx == lastShown && tLast < 0.0)
					tLast = now_s() - t0;
				else if (tLast >= 0.0)
				{
					++nAfter;
					if (idx == lastShown) ++nAfterOk;
					if (now_s() - t0 > tLast + 0.5)
						break;
				}
				ilt_client->FlipScreen(0);
			}
			pV->StopVideo(hVideo);
			if (longest <= 2.0 * dur + 0.002 || attempts == kAttempts)
				break;
			char x[96];
			snprintf(x, sizeof(x), "%srun %d held up %.0f ms", heldUp.empty() ? "" : ", ", attempts, longest * 1000.0);
			heldUp += x;
		}
		if (!started)
			continue;
		Check(name("start"), true, "%s: StartOnScreenVideo(PLAYBACK_FULLSCREEN | PLAYBACK_PAUSEATLASTFRAME): 0", kCinema.name);
		// Bink 1.5e + the engine: the last picture at Frames-1 frames; PLAN_1TO1.md 2.13 gives the
		// movie's length (Frames frames: 3.2/4.4/5.6 s), one frame later
		double want = (double)(kCinema.frames - 1) * dur, plan = (double)kCinema.frames * dur;
		Check(name("screen"), maxSeen == lastShown && nBackwards == 0, "pictures 0 .. %d in order (expected 0 .. %d), %d backwards",
			maxSeen, lastShown, nBackwards);
		Check(name("time"), tLast >= 0.0 && fabs(tLast - want) <= dur,
			"last picture after %.3f s (frame %d due at %.3f s = %u-1 frames at %.3f fps, +-1 frame; plan %.1f s: %+.1f frames)%s",
			tLast, lastShown + 1, want, (unsigned)kCinema.frames, fps(kCinema), plan, (tLast - plan) / dur,
			AttemptNote(attempts, heldUp).c_str());
		Check(name("hold"), nAfter > 0 && nAfterOk == nAfter && tFinished >= 0.0,
			"PAUSEATLASTFRAME: %d/%d later frames keep picture %d, GetVideoStatus LT_FINISHED after %.3f s", nAfterOk, nAfter,
			lastShown, tFinished);
		if (ci == 0)
			Check("cinema-png", savedPng, "%s/cinema_frame.png", dir.c_str());
	}
}

void RemoveTree(const std::string &dir)
{
	std::string cmd = "rm -rf '" + dir + "/Game' '" + dir + "/logo_frame.png' '" + dir + "/cinema_frame.png'";
	if (system(cmd.c_str()) != 0) {}
}

} // namespace

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	std::string dir, gameRoot = getenv("CA_GAME_ROOT") ? getenv("CA_GAME_ROOT") : "";
	bool keep = false, engine = true;
	std::vector<char *> engineArgs;
	engineArgs.push_back(argv[0]);
	for (int i = 1; i < argc; ++i)
	{
		std::string a = argv[i];
		if (a == "--dir" && i + 1 < argc) dir = argv[++i];
		else if (a == "--game" && i + 1 < argc) gameRoot = argv[++i];
		else if (a == "--keep") keep = true;
		else if (a == "--no-engine") engine = false;
		else engineArgs.push_back(argv[i]);
	}
	if (dir.empty() || dir[0] != '/' || (engine && gameRoot.empty()))
	{
		fprintf(stderr, "usage: ca_movie_test --dir ABSDIR [--game GAMEROOT] [--keep] [--no-engine]\n");
		return 100;
	}
	printf("ca_movie_test: movies in %s, game root %s\n", dir.c_str(), engine ? gameRoot.c_str() : "(engine phase off)");

	// ---- the test movies ----
	std::string movies = dir + "/Game/MOVIES";
	if (system(("mkdir -p '" + movies + "'").c_str()) != 0) {}
	for (const MovieSpec *m : { &kLogo, &kSound, &kCinemas[0], &kCinemas[1], &kCinemas[2] })
	{
		std::string err, path = movies + "/" + m->name + ".mov";
		double t = now_s();
		bool ok = WriteMovie(path, *m, err);
		Check("write", ok, "%s.mov %ux%u, %u frames at %u/%u%s%s (%.2f s)%s%s", m->name, m->w, m->h, m->frames, m->rateNum, m->rateDiv,
			m->audioRate ? ", sound " : "", m->audioRate ? std::to_string(m->audioRate).c_str() : "", now_s() - t,
			ok ? "" : ": ", err.c_str());
	}
	if (chdir(dir.c_str()) != 0)
		return 100;

	PhaseDll();
	PhaseOpen();
	PhasePlay();
	PhaseSound();
	if (engine)
		PhaseEngine(dir, gameRoot, engineArgs);

	if (!keep && !g_nFailures)
		RemoveTree(dir);
	printf("ca_movie_test: %s (%d failure%s)\n", g_nFailures ? "FAILED" : "all checks passed", g_nFailures, g_nFailures == 1 ? "" : "s");
	fflush(stdout);
	_exit(g_nFailures > 99 ? 99 : g_nFailures);
}
