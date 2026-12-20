// ca_bink_test - checks the native Bink 1 decoder (engine/sys/mac/bink_shim/bink_decoder.cpp) on
// the game's movies (make bink-test; WP-MEDIA, B27).
//
// usage: ca_bink_test [--png-dir DIR] [--yuv-dir DIR] [--pcm-dir DIR] [--yuv-frames N]
//                     [--quiet] FILE.bik|DIR ...
// For every movie (a directory: every *.bik in it):
//   - the header: Bink 1 ("BIK" + version), size and frame count as in the file, a frame rate
//   - every frame decodes in order without an error; the time per frame (average, slowest)
//   - random access: frames decoded after a jump (from their keyframe) equal the same frames
//     decoded in order (checksums of the planes)
//   - the pictures: the planes have the movie's size; first, middle and last frame written as
//     PNG (--png-dir) to be looked at; a frame that is not one flat colour somewhere in the movie
//   - the sound (movies with tracks): decoded sample frames vs the frames the packets announce
//     (their decompressed byte counts) and vs the video's length; peak level; no NaN
// --yuv-dir writes the first N (--yuv-frames, default all) frames as raw I420 (X.yuv), --pcm-dir
// the sound as raw interleaved float (X.f32): for comparisons with another decoder.
// Prints "CHECK name: ok|FAILED ..." lines; exit status 1 when any check failed.
#include "../sys/mac/bink_shim/bink_decoder.h"

#include <dirent.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <zlib.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {

int g_failed = 0;
bool g_quiet = false;

void check(bool ok, const std::string &name, const char *fmt = "", ...) __attribute__((format(printf, 3, 4)));
void check(bool ok, const std::string &name, const char *fmt, ...)
{
	char msg[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);
	if (!ok)
		g_failed++;
	if (!ok || !g_quiet)
		printf("CHECK %s: %s%s%s\n", name.c_str(), ok ? "ok" : "FAILED", *msg ? " - " : "", msg);
}

double now_s()
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec * 1e-9;
}

void put32be(std::vector<uint8_t> &v, uint32_t x)
{
	v.push_back((uint8_t)(x >> 24)); v.push_back((uint8_t)(x >> 16)); v.push_back((uint8_t)(x >> 8)); v.push_back((uint8_t)x);
}

void chunk(FILE *f, const char *type, const std::vector<uint8_t> &data)
{
	std::vector<uint8_t> c;
	put32be(c, (uint32_t)data.size());
	c.insert(c.end(), type, type + 4);
	c.insert(c.end(), data.begin(), data.end());
	uint32_t crc = (uint32_t)crc32(0, c.data() + 4, (uInt)(c.size() - 4));
	put32be(c, crc);
	fwrite(c.data(), 1, c.size(), f);
}

// B,G,R,A pixels -> RGB PNG
bool write_png(const std::string &path, const uint8_t *bgra, uint32_t w, uint32_t h, size_t pitch)
{
	std::vector<uint8_t> raw;
	raw.reserve((size_t)(w * 3 + 1) * h);
	for (uint32_t y = 0; y < h; y++)
	{
		raw.push_back(0);
		const uint8_t *p = bgra + y * pitch;
		for (uint32_t x = 0; x < w; x++, p += 4)
		{
			raw.push_back(p[2]); raw.push_back(p[1]); raw.push_back(p[0]);
		}
	}
	uLongf zn = compressBound((uLong)raw.size());
	std::vector<uint8_t> z(zn);
	if (compress2(z.data(), &zn, raw.data(), (uLong)raw.size(), 6) != Z_OK)
		return false;
	z.resize(zn);
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		return false;
	static const uint8_t sig[8] = { 137, 'P', 'N', 'G', 13, 10, 26, 10 };
	fwrite(sig, 1, 8, f);
	std::vector<uint8_t> ihdr;
	put32be(ihdr, w);
	put32be(ihdr, h);
	ihdr.push_back(8); ihdr.push_back(2); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
	chunk(f, "IHDR", ihdr);
	chunk(f, "IDAT", z);
	chunk(f, "IEND", {});
	return fclose(f) == 0;
}

uint64_t plane_hash(LTMacBink *b)
{
	uint64_t hsh = 1469598103934665603ull;
	for (int p = 0; p < 4; p++)
	{
		uint32_t w, h;
		size_t stride;
		const uint8_t *d = ltmac_bink_plane(b, p, &w, &h, &stride);
		if (!d)
			continue;
		for (uint32_t y = 0; y < h; y++)
			for (uint32_t x = 0; x < w; x++)
				hsh = (hsh ^ d[y * stride + x]) * 1099511628211ull;
	}
	return hsh;
}

std::string base_of(const std::string &path)
{
	size_t s = path.rfind('/');
	std::string b = s == std::string::npos ? path : path.substr(s + 1);
	size_t d = b.rfind('.');
	return d == std::string::npos ? b : b.substr(0, d);
}

struct Opts
{
	std::string pngDir, yuvDir, pcmDir;
	uint32_t yuvFrames = 0xFFFFFFFFu;
};

void test_movie(const std::string &path, const Opts &o)
{
	std::string name = base_of(path);
	struct stat st;
	stat(path.c_str(), &st);
	char err[512] = "";
	LTMacMovieInfo info;
	LTMacBink *b = ltmac_bink_open(path.c_str(), &info, err, sizeof(err));
	check(b != nullptr, name + " open", "%s", err);
	if (!b)
		return;
	uint8_t hdr[48];
	FILE *f = fopen(path.c_str(), "rb");
	size_t got = f ? fread(hdr, 1, sizeof(hdr), f) : 0;
	if (f)
		fclose(f);
	uint32_t hSize, hFrames, hW, hH;
	memcpy(&hSize, hdr + 4, 4); memcpy(&hFrames, hdr + 8, 4); memcpy(&hW, hdr + 20, 4); memcpy(&hH, hdr + 24, 4);
	check(got == 48 && memcmp(hdr, "BIK", 3) == 0 && hSize + 8 == (uint32_t)st.st_size && hFrames == info.frames &&
		hW == info.width && hH == info.height && info.rateNum && info.rateDiv, name + " header",
		"%s %ux%u, %u frames at %u/%u (%.3f fps), file %lld bytes (header %u), sound: %u track(s) %u Hz %u ch",
		info.codec, info.width, info.height, info.frames, info.rateNum, info.rateDiv,
		(double)info.rateNum / info.rateDiv, (long long)st.st_size, hSize + 8, info.audioTracks, info.audioRate,
		info.audioChannels);

	// every frame in order
	size_t pitch = (size_t)info.width * 4;
	std::vector<uint8_t> rgba(pitch * info.height);
	std::vector<uint64_t> hashes(info.frames);
	uint32_t failedFrames = 0, keyframes = 0, nonFlat = 0;
	double total = 0, slowest = 0;
	uint32_t slowestFrame = 0;
	bool sizesOk = true;
	FILE *yuv = nullptr;
	if (!o.yuvDir.empty())
		yuv = fopen((o.yuvDir + "/" + name + ".yuv").c_str(), "wb");
	uint32_t pngFrames[3] = { 0, info.frames / 2, info.frames - 1 };
	for (uint32_t i = 0; i < info.frames; i++)
	{
		double t0 = now_s();
		int ok = ltmac_bink_decode_frame(b, i, rgba.data(), pitch);
		double dt = now_s() - t0;
		total += dt;
		if (dt > slowest) { slowest = dt; slowestFrame = i; }
		if (!ok)
			failedFrames++;
		keyframes += ltmac_bink_is_keyframe(b, i);
		hashes[i] = plane_hash(b);
		for (int p = 0; p < 3; p++)
		{
			uint32_t w, h;
			size_t stride;
			const uint8_t *d = ltmac_bink_plane(b, p, &w, &h, &stride);
			uint32_t ew = p ? info.width / 2 : info.width, eh = p ? info.height / 2 : info.height;
			if (!d || w != ew || h != eh || stride < w)
				sizesOk = false;
			if (yuv && i < o.yuvFrames && d)
			{
				uint32_t cw = p ? (info.width + 1) / 2 : w, ch = p ? (info.height + 1) / 2 : h;
				for (uint32_t y = 0; y < ch; y++)
					fwrite(d + (size_t)y * stride, 1, cw, yuv);
			}
		}
		// a picture with detail: the luma is not one value
		{
			uint32_t w, h;
			size_t stride;
			const uint8_t *d = ltmac_bink_plane(b, 0, &w, &h, &stride);
			uint8_t lo = 255, hi = 0;
			for (uint32_t y = 0; d && y < h; y += 4)
				for (uint32_t x = 0; x < w; x += 4)
				{
					lo = std::min(lo, d[y * stride + x]);
					hi = std::max(hi, d[y * stride + x]);
				}
			if (hi > lo + 16)
				nonFlat++;
		}
		for (uint32_t k = 0; k < 3; k++)
			if (!o.pngDir.empty() && i == pngFrames[k])
			{
				char fn[64];
				snprintf(fn, sizeof(fn), "_%04u.png", i + 1);
				write_png(o.pngDir + "/" + name + fn, rgba.data(), info.width, info.height, pitch);
			}
	}
	if (yuv)
		fclose(yuv);
	check(failedFrames == 0 && ltmac_bink_errors(b) == 0, name + " decode",
		"%u frames (%u keyframes), %u failed; %.2f ms per frame, slowest %.2f ms (frame %u)", info.frames, keyframes,
		failedFrames, total * 1000.0 / info.frames, slowest * 1000.0, slowestFrame + 1);
	check(sizesOk, name + " planes", "Y %ux%u, U/V %ux%u", info.width, info.height, info.width / 2, info.height / 2);
	check(nonFlat > 0, name + " pictures", "%u of %u frames with detail", nonFlat, info.frames);
	check(ltmac_bink_decode_frame(b, info.frames, nullptr, 0) == 0, name + " past the end");

	// random access: jumps backwards and forwards give the frames decoded in order
	{
		uint32_t picks[6] = { info.frames - 1, 0, info.frames / 3, info.frames / 2, info.frames / 3 + 1, info.frames - 2 };
		int bad = 0;
		for (uint32_t k = 0; k < 6; k++)
		{
			uint32_t i = picks[k] < info.frames ? picks[k] : 0;
			ltmac_bink_decode_frame(b, i, nullptr, 0);
			if (plane_hash(b) != hashes[i])
				bad++;
		}
		check(bad == 0, name + " seek", "%d of 6 jumps differ from decoding in order", bad);
	}

	// sound
	if (info.audioTracks)
	{
		size_t frames = 0, reported = 0;
		double t0 = now_s();
		float *pcm = ltmac_bink_read_audio_float(b, &frames, &reported);
		double dt = now_s() - t0;
		double videoLen = (double)info.frames * info.rateDiv / info.rateNum;
		double audioLen = (double)frames / info.audioRate;
		float peak = 0;
		double sum2 = 0;
		bool finite = true;
		for (size_t i = 0; pcm && i < frames * info.audioChannels; i++)
		{
			if (!isfinite(pcm[i]))
				finite = false;
			peak = std::max(peak, fabsf(pcm[i]));
			sum2 += (double)pcm[i] * pcm[i];
		}
		double rms = frames ? sqrt(sum2 / (frames * info.audioChannels)) : 0;
		// every block yields frame_len - frame_len/16 sample frames: the announced count may end
		// inside the last block of a packet
		long diff = (long)frames - (long)reported;
		check(pcm && finite && frames > 0 && diff >= 0 && diff < 2048 && fabs(audioLen - videoLen) < 1.0 && peak > 0.01 && peak <= 1.5,
			name + " sound", "%zu sample frames (%.3f s; video %.3f s), announced %zu (%+ld), peak %.3f, rms %.4f, decoded in %.0f ms",
			frames, audioLen, videoLen, reported, diff, peak, rms, dt * 1000.0);
		if (pcm && !o.pcmDir.empty())
		{
			FILE *pf = fopen((o.pcmDir + "/" + name + ".f32").c_str(), "wb");
			if (pf)
			{
				fwrite(pcm, sizeof(float), frames * info.audioChannels, pf);
				fclose(pf);
			}
		}
		free(pcm);
		size_t n16 = 0;
		int16_t *s16 = ltmac_bink_read_audio(b, &n16);
		check(s16 && n16 == frames, name + " sound s16", "%zu sample frames", n16);
		free(s16);
	}
	ltmac_bink_close(b);
}

} // namespace

int main(int argc, char **argv)
{
	Opts o;
	std::vector<std::string> files;
	for (int i = 1; i < argc; i++)
	{
		std::string a = argv[i];
		if (a == "--png-dir" && i + 1 < argc) o.pngDir = argv[++i];
		else if (a == "--yuv-dir" && i + 1 < argc) o.yuvDir = argv[++i];
		else if (a == "--pcm-dir" && i + 1 < argc) o.pcmDir = argv[++i];
		else if (a == "--yuv-frames" && i + 1 < argc) o.yuvFrames = (uint32_t)strtoul(argv[++i], nullptr, 10);
		else if (a == "--quiet") g_quiet = true;
		else if (!a.empty() && a[0] == '-')
		{
			fprintf(stderr, "usage: ca_bink_test [--png-dir DIR] [--yuv-dir DIR] [--pcm-dir DIR] [--yuv-frames N] [--quiet] FILE.bik|DIR ...\n");
			return 2;
		}
		else
		{
			struct stat st;
			if (stat(a.c_str(), &st) == 0 && S_ISDIR(st.st_mode))
			{
				DIR *d = opendir(a.c_str());
				std::vector<std::string> in;
				while (struct dirent *e = d ? readdir(d) : nullptr)
				{
					std::string n = e->d_name;
					if (n.size() > 4 && strcasecmp(n.c_str() + n.size() - 4, ".bik") == 0)
						in.push_back(a + "/" + n);
				}
				if (d)
					closedir(d);
				std::sort(in.begin(), in.end());
				files.insert(files.end(), in.begin(), in.end());
			}
			else
				files.push_back(a);
		}
	}
	for (const std::string &dir : { o.pngDir, o.yuvDir, o.pcmDir })
		for (size_t at = dir.find('/', 1); !dir.empty(); at = dir.find('/', at + 1))
		{
			mkdir(dir.substr(0, at).c_str(), 0755);     // every parent, then the directory itself
			if (at == std::string::npos)
				break;
		}
	if (files.empty())
	{
		fprintf(stderr, "ca_bink_test: no .bik files\n");
		return 2;
	}
	double terr = ltmac_bink_selftest_transforms();
	check(terr < 1e-4, "audio transforms", "DCT and RDFT vs their formulas: largest error %.2g of the peak", terr);
	for (const std::string &f : files)
		test_movie(f, o);
	printf("ca_bink_test: %zu movie(s), %d check(s) failed\n", files.size(), g_failed);
	return g_failed ? 1 : 0;
}
