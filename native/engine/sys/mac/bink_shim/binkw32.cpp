// engine/sys/mac/bink_shim/binkw32.cpp - the native binkw32 (decision K5, WP-MEDIA, B27).
//
// Windows: Engine.exe's BinkVideoMgr (kernel/src/sys/win/binkvideomgrimpl.cpp, compiled here
// unchanged) loads RAD's binkw32.dll (Bink 1.5) and calls 13 of its entry points by their stdcall
// names. This file is that DLL's API - RAD's own bink.h, the BINK structure the engine reads
// (Width, Height, Frames, FrameNum) included. BinkOpen("...\X.bik") plays X.bik itself: the native
// Bink 1 decoder (bink_decoder.cpp - every block type, Bink audio DCT/RDFT, RAD's tables) decodes
// its pictures at BinkDoFrame and its first sound track at the open, at run time, no conversion
// step. Only when there is no Bink 1 file (or it does not open) does it fall back to a converted
// X.mov next to it (package/transcode_movies.sh, the old WP-MEDIA path) through AVFoundation
// (movie_mac.mm), which keeps Bink's size, frame count and exact frame rate.
//
// Semantics kept from Bink 1.5 (what the engine's loop relies on):
//   - FrameNum is the 1-based frame to be displayed; BinkDoFrame decompresses frame FrameNum into
//     Bink's buffer (again only if it changed), BinkCopyToBuffer copies that buffer, BinkNextFrame
//     advances (after the last frame back to frame 1, Bink loops), BinkGoto jumps.
//   - The frame clock is Bink 1.5e's, taken from the disassembly of the Windows client's
//     binkw32.dll (_BinkDoFrame@4, _BinkWait@4, _BinkCopyToBufferRect@44, _BinkNextFrame@4,
//     _BinkGoto@12, _BinkPause@8, _BinkSetSoundOnOff@8), on the BINK fields it uses, in integer
//     milliseconds like RADTimerRead:
//       BinkDoFrame of a frame not decompressed yet (lastdecompframe != FrameNum) counts it
//       (++playedframes) and starts the clock if it is not running (startsynctime = now,
//       startsyncframe = playedframes - 1). BinkWait returns 1 while
//       now - big_sound_skip_adj - startsynctime < (playedframes - startsyncframe) * 1000 *
//       FrameRateDiv / FrameRate. The pictures therefore follow the decompressed frames, not
//       FrameNum: the engine's first BinkWait (after InitScreen's BinkDoFrame) waits one frame,
//       and the sound - started with the clock - leads the first picture by that frame.
//       A frame more than twoframestime (2000 * FrameRateDiv / FrameRate ms) late: a movie without
//       playing sound tracks restarts the clock there (startsynctime = now, startsyncframe =
//       playedframes - 1: no backlog shown back-to-back, the movie ends that much later); one
//       with sound sets big_sound_skip_adj = the lateness (replacing, not adding to, the previous
//       adjustment, as the DLL does) and big_sound_skip_reduce = lateness / fps, taken off
//       big_sound_skip_adj at every BinkWait that shows a frame (it catches up over one second of
//       frames). With sound tracks BinkWait also waits while the sound is off.
//       BinkCopyToBufferRect with sound tracks skips the copy (returns 1, the buffer keeps the
//       previous picture) while the frame is more than twoframestime late, at most 3 times in a
//       row, unless BINKNOSKIP (then it copies and returns 1).
//       BinkPause(0), turning the sound on, BinkGoto of a movie with sound tracks and any seek to
//       frame 1 (BinkNextFrame after the last frame) stop the clock (startsynctime = 0,
//       big_sound_skip_adj = 0); the next BinkWait/BinkDoFrame/BinkCopyToBufferRect starts it.
//     Not modelled (nothing to do here): the background I/O idling of BinkWait/BinkDoFrame, the
//     sound-dropout recovery of BinkNextFrame (the PCM stream holds the whole track), statistics
//     the engine never reads (frame/blit times).
//   - The timer: Bink reads RADTimerRead and scales the frame times by its sound output's
//     VideoScale, i.e. a movie with sound runs on the sound card's clock. Here: the played-frame
//     clock of the PCM stream while the sound plays (never more than 0.25 s behind the wall
//     clock, in case the device stalls), the wall clock before it starts and after it ends.
//   - Sound: the first sound track, pushed to the native mixer (ltmac_pcm_*) and started with the
//     frame clock (the first BinkDoFrame, where Bink starts its DirectSound buffer); volume 32768 =
//     unchanged, BinkSetSoundOnOff, BinkPause. Gain = volume / 32768, at most 1: Bink's
//     DirectSound output turns the volume into a secondary buffer attenuation, and DirectSound
//     cannot amplify (DSBVOLUME_MAX = 0 dB) - the game's SetVideoVolume passes
//     0xFFFF * sound volume / 100, i.e. above 32768 from 51 % up, which stays at full level.
//     BinkSetSoundSystem(BinkOpenDirectSound, 0) (what the engine calls) selects it; it is also the
//     default, as DirectSound was on Windows. Bink's playingtracks is 1 when the PCM stream
//     opened (ENGINE_SOUND=null: never - the movie then runs on the wall clock with the
//     no-sound rules above, like Bink when its sound output fails to open).
//   - Surfaces: BINKSURFACE32 (B,G,R,x - the engine's A8R8G8B8 texture), 32R/32A/32RA, 24/24R,
//     565/555/5551/4444; destx/desty/destpitch/destheight like Bink. Bink copies only changed
//     pixels unless BINKCOPYALL; copying all of them gives the same picture.
//   - BinkOpen of a missing (or undecodable, without a converted .mov) movie fails like Bink (the
//     engine skips it: "BinkOpen failed"); BINKFILEHANDLE/BINKFROMMEMORY opens fail (the game
//     uses neither).
//   - Cursor helpers (BinkCheckCursor/BinkRestoreCursor/BinkIsSoftwareCursor) do nothing: the
//     hardware cursor needs no hiding. BinkDX8SurfaceType/BinkDDSurfaceType report BINKSURFACE32.
// The stdcall-decorated names ("_BinkOpen@8", ...) are exported from the executable, so the
// engine's GetProcAddress (compat: dlsym) finds them; LoadLibrary("Binkw32.dll") is redirected to
// this image by binkw32_mac.h (force-included into binkvideomgrimpl.cpp): ltmac_BinkLoadLibrary.
//
// Diagnostics go to stderr ("binkw32: ..."): each open (file, size, frames, rate, sound) and each
// close (frames reached, play time, pictures copied, copies skipped, frames found more than two
// frames late, slowest decode). BINKW32_DEBUG=1 also prints every late frame.
#include <dlfcn.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#include <set>
#include <string>
#include <vector>

#include "bink_decoder.h"
#include "movie_mac.h"
#include "ltmac_sound.h"

// RAD's header last (it defines u32/U32/... as macros); __NT__ + __RADINEXE__: its Win32 API
// without __declspec(dllimport) (mk/engine.mk)
#undef S32
#undef U32
#include "bink.h"

namespace {

// ---- state -----------------------------------------------------------------------------------
struct ShimBink
{
	BINK b;                         // HBINK points here (first member)
	LTMacBink *bink;                // the .bik through the native decoder, or
	LTMacMovie *movie;              // a converted movie through AVFoundation
	LTMacMovieInfo info;
	std::string name;               // as given to BinkOpen
	std::string path;               // the movie file played
	std::vector<uint8_t> pixels;    // Bink's buffer: the last decompressed frame, B,G,R,A, Width*4 pitch
	uint32_t pixelsFrame;           // 1-based frame in `pixels` (0: none yet)
	std::vector<int16_t> sound;     // the whole first sound track (interleaved 16-bit)
	size_t soundFrames;
	LTMacPcmStream *pcm;            // the sound from the current position (NULL: none / off / past its end)
	S32 volume;
	// The movie's timer (Bink: RADTimerRead; here clock_now in seconds, timer_ms in ms): the wall
	// clock + clockOffset, or the PCM stream's played-frame clock while the sound plays. Bink's
	// frame clock itself lives in the BINK fields the DLL uses (playedframes, startsynctime,
	// startsyncframe, twoframestime, big_sound_skip_adj/reduce, skipped_in_a_row, ...).
	double clockOffset;
	double pausedClock;             // the timer while paused (b.Paused)
	bool audioStarted;              // pcm was started (it may have ended since)
	bool audioClock;                // the timer follows pcm
	double audioClock0;             // the timer at pcm's first sample
	uint32_t copies;                // pictures copied out (statistics)
	uint32_t maxFrameReached;
	uint32_t resyncs;               // statistics: BinkWait found a frame more than two frames late
	double maxDecode;               // statistics: slowest BinkDoFrame decode (s), and its frame
	U32 maxDecodeFrame;
	bool playStarted;               // statistics: wall time of the first clock start
	double playStart;
};

static_assert(offsetof(ShimBink, b) == 0, "HBINK must point at the start of the shim's state");

char g_error[256] = "";
BINKSNDOPEN g_soundOpen = NULL;     // BinkSetSoundSystem
bool g_soundSystemSet = false;
U32 g_forceRate = 0, g_forceRateDiv = 0;   // BinkSetFrameRate (BINKFRAMERATE)

inline ShimBink *S(HBINK h) { return reinterpret_cast<ShimBink *>(h); }

double now_s()
{
	struct timespec ts;
	clock_gettime(CLOCK_UPTIME_RAW, &ts);
	return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

void set_error(const char *fmt, const char *a = "", const char *b = "")
{
	snprintf(g_error, sizeof(g_error), fmt, a, b);
}

bool is_file(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

// "Game\MOVIES\nelogo.bik" -> the host file, found the way NTFS finds files (ltc_resolve_path: '\',
// any case): the Bink file itself when it is one (isBink), else a converted movie next to it
// ("Game/MOVIES/nelogo.mov"). bikOut: the host path of the name itself.
bool find_movie(const char *name, std::string &movie, std::string &bikOut, bool &isBink, bool allowBink = true)
{
	char host[PATH_MAX];
	isBink = false;
	if (ltc_resolve_path(name, host, sizeof(host), 0) != 0)
		return false;
	bikOut = host;
	if (allowBink && is_file(host) && ltmac_bink_probe(host))
	{
		movie = host;
		isBink = true;
		return true;
	}
	std::string base = host;
	size_t slash = base.rfind('/');
	size_t dot = base.rfind('.');
	if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
	{
		std::string ext = base.substr(dot);
		if (!strcasecmp(ext.c_str(), ".mov") || !strcasecmp(ext.c_str(), ".mp4") || !strcasecmp(ext.c_str(), ".m4v"))
		{
			if (is_file(host)) { movie = host; return true; }
		}
		base.resize(dot);
	}
	static const char *const kExt[] = { ".mov", ".mp4", ".m4v" };
	for (const char *e : kExt)
	{
		std::string cand = base + e;
		char res[PATH_MAX];
		if (ltc_resolve_path(cand.c_str(), res, sizeof(res), 0) == 0 && is_file(res))
		{
			movie = res;
			return true;
		}
	}
	return false;
}

double fps_of(const ShimBink *s) { return (double)s->b.FrameRate / (double)s->b.FrameRateDiv; }

// BinkSetVolume -> linear gain of the PCM stream (DirectSound attenuates only: at most 0 dB)
float gain_of(S32 volume) { return volume >= 32768 ? 1.0f : volume <= 0 ? 0.0f : (float)volume / 32768.0f; }

// The movie's timer in seconds (Bink: RADTimerRead, with the frame times scaled by the sound
// output's VideoScale): the PCM stream's played-frame clock while the sound plays - never more than
// 0.25 s behind the wall clock, in case the device stalls - else the wall clock; continuous when
// it switches, frozen while paused.
double clock_now(ShimBink *s)
{
	if (s->b.Paused)
		return s->pausedClock;
	double now = now_s(), wall = now + s->clockOffset;
	if (!s->audioClock || !s->pcm || !s->info.audioRate || !ltmac_pcm_clock_running())
		return wall;
	double a = s->audioClock0 + (double)ltmac_pcm_played(s->pcm) / (double)s->info.audioRate;
	if (a < wall - 0.25)
		a = wall - 0.25;
	if (ltmac_pcm_finished(s->pcm))
	{
		s->audioClock = false;          // the sound has ended: the wall clock again, from here
		s->clockOffset = a - now;
	}
	return a;
}

// Closes the PCM stream; the timer goes on from where it is on the wall clock.
void stop_sound(ShimBink *s)
{
	if (s->pcm)
	{
		if (s->audioClock && !s->b.Paused)
			s->clockOffset = clock_now(s) - now_s();
		ltmac_pcm_close(s->pcm);
		s->pcm = NULL;
	}
	s->audioClock = false;
	s->audioStarted = false;
}

// (Re)creates the PCM stream from movie time t (seconds), paused: play_sound starts it (with the
// frame clock). False when no stream could be opened (no sound, past its end, no sound backend).
bool open_sound_at(ShimBink *s, double t)
{
	stop_sound(s);
	if (s->soundFrames == 0 || !s->info.audioRate)
		return false;
	size_t first = (size_t)llround(t * s->info.audioRate);
	if (first >= s->soundFrames)
		return false;
	s->pcm = ltmac_pcm_open((int)s->info.audioRate, (int)s->info.audioChannels, 1);
	if (!s->pcm)
		return false;
	ltmac_pcm_set_gain(s->pcm, gain_of(s->volume));
	ltmac_pcm_write(s->pcm, s->sound.data() + first * s->info.audioChannels, (int)(s->soundFrames - first));
	ltmac_pcm_end(s->pcm);
	return true;
}

// Starts the PCM stream (once; not while paused): from here the timer follows it.
void play_sound(ShimBink *s)
{
	if (!s->pcm || s->audioStarted || s->b.Paused)
		return;
	s->audioClock0 = clock_now(s);
	s->audioStarted = true;
	s->audioClock = true;
	ltmac_pcm_pause(s->pcm, 0);
}

// RADTimerRead: the movie's timer in whole milliseconds (wraps like timeGetTime).
U32 timer_ms(ShimBink *s) { return (U32)(uint64_t)(int64_t)floor(clock_now(s) * 1000.0); }

// Bink 1.5e (_BinkWait@4, _BinkCopyToBufferRect@44): the time after startsynctime at which frame
// number playedframes is due, (playedframes - startsyncframe) * 1000 * FrameRateDiv / FrameRate ms
// with the DLL's 32-bit products and 64/32-bit division. (The DLL scales it by the sound output's
// VideoScale, 16.16, 1.0 unless the sound card's clock differs; here the timer follows the sound.)
U32 due_ms(const BINK &b)
{
	U32 n = b.playedframes * 1000u - b.startsyncframe * 1000u;
	return (U32)((uint64_t)n * b.FrameRateDiv / b.FrameRate);
}

// Bink: startsynctime = now, startsyncframe = playedframes - 1 (the first BinkDoFrame, or the
// first BinkWait/BinkDoFrame/BinkCopyToBufferRect after the clock was stopped). The sound starts
// with it (Bink starts its DirectSound buffer at the first BinkDoFrame).
void start_sync(ShimBink *s)
{
	play_sound(s);
	s->b.startsynctime = timer_ms(s);
	s->b.startsyncframe = s->b.playedframes - 1;
	if (!s->playStarted)
	{
		s->playStarted = true;
		s->playStart = now_s();
	}
}

inline uint16_t pack565(const uint8_t *p) { return (uint16_t)((p[2] >> 3) << 11 | (p[1] >> 2) << 5 | (p[0] >> 3)); }
inline uint16_t pack555(const uint8_t *p, int a) { return (uint16_t)(a << 15 | (p[2] >> 3) << 10 | (p[1] >> 3) << 5 | (p[0] >> 3)); }
inline uint16_t pack4444(const uint8_t *p) { return (uint16_t)(0xF000 | (p[2] >> 4) << 8 | (p[1] >> 4) << 4 | (p[0] >> 4)); }
inline uint16_t pack655(const uint8_t *p) { return (uint16_t)((p[2] >> 2) << 10 | (p[1] >> 3) << 5 | (p[0] >> 3)); }
inline uint16_t pack664(const uint8_t *p) { return (uint16_t)((p[2] >> 2) << 10 | (p[1] >> 2) << 4 | (p[0] >> 4)); }

// One row of B,G,R,A pixels into the destination surface type. False: unsupported type.
bool convert_row(const uint8_t *src, uint8_t *dst, uint32_t n, U32 type)
{
	switch (type)
	{
	case BINKSURFACE32:
	case BINKSURFACE32A:
		for (uint32_t i = 0; i < n; ++i, src += 4, dst += 4)
		{
			dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = 0xFF;
		}
		return true;
	case BINKSURFACE32R:
	case BINKSURFACE32RA:
		for (uint32_t i = 0; i < n; ++i, src += 4, dst += 4)
		{
			dst[0] = src[2]; dst[1] = src[1]; dst[2] = src[0]; dst[3] = 0xFF;
		}
		return true;
	case BINKSURFACE24:
		for (uint32_t i = 0; i < n; ++i, src += 4, dst += 3)
		{
			dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2];
		}
		return true;
	case BINKSURFACE24R:
		for (uint32_t i = 0; i < n; ++i, src += 4, dst += 3)
		{
			dst[0] = src[2]; dst[1] = src[1]; dst[2] = src[0];
		}
		return true;
	case BINKSURFACE565:
	case BINKSURFACE555:
	case BINKSURFACE5551:
	case BINKSURFACE4444:
	case BINKSURFACE655:
	case BINKSURFACE664:
	{
		uint16_t *d = (uint16_t *)dst;
		for (uint32_t i = 0; i < n; ++i, src += 4)
		{
			switch (type)
			{
			case BINKSURFACE565: d[i] = pack565(src); break;
			case BINKSURFACE555: d[i] = pack555(src, 0); break;
			case BINKSURFACE5551: d[i] = pack555(src, 1); break;
			case BINKSURFACE4444: d[i] = pack4444(src); break;
			case BINKSURFACE655: d[i] = pack655(src); break;
			default: d[i] = pack664(src); break;
			}
		}
		return true;
	}
	default:
		return false;
	}
}

uint32_t bytes_per_pixel(U32 type)
{
	switch (type)
	{
	case BINKSURFACE32: case BINKSURFACE32A: case BINKSURFACE32R: case BINKSURFACE32RA: return 4;
	case BINKSURFACE24: case BINKSURFACE24R: return 3;
	default: return 2;
	}
}

S32 RADLINK shim_sound_open(BINKSND *, U32, S32, S32, U32, HBINK) { return 1; }

// _BinkSetSoundOnOff@8: only movies with playing sound tracks; returns 1 when the sound is on.
// Turning it on (from off) stops the frame clock (startsynctime = 0, big_sound_skip_adj = 0) and
// the sound goes on from the frame to be displayed, started with the clock; off drops it.
S32 set_sound(ShimBink *s, bool on)
{
	BINK &b = s->b;
	if (!b.playingtracks)
		return 0;
	if (on)
	{
		if (!b.soundon)
		{
			b.soundon = 1;
			b.startsynctime = 0;
			b.big_sound_skip_adj = 0;
			open_sound_at(s, (double)(b.FrameNum - 1) / fps_of(s));
		}
		return 1;
	}
	if (b.soundon)
	{
		b.soundon = 0;
		stop_sound(s);
	}
	return 0;
}

// Bink's internal seek (BinkNextFrame, BinkGoto): f becomes the frame to be displayed (not
// decompressed yet). Frame 1 - the loop after the last frame, or a goto to the start - turns the
// sound off and on (it restarts from the beginning) and stops the frame clock.
void seek_to(ShimBink *s, U32 f)
{
	BINK &b = s->b;
	b.LastFrameNum = b.FrameNum;
	b.FrameNum = f;
	if (f == 1)
	{
		if (b.soundon)
		{
			set_sound(s, false);
			set_sound(s, true);
		}
		b.startsynctime = 0;
		b.big_sound_skip_adj = 0;
	}
	if (f > s->maxFrameReached)
		s->maxFrameReached = f;
}

} // namespace

// ================================================================================================
// the Bink API (RAD bink.h, Bink 1.5)
// ================================================================================================
RADEXPFUNC HBINK RADEXPLINK BinkOpen(const char PTR4 *name, U32 flags)
{
	g_error[0] = 0;
	if (!name || !*name)
	{
		set_error("BinkOpen: no file name");
		return NULL;
	}
	if (flags & (BINKFILEHANDLE | BINKFROMMEMORY))
	{
		set_error("BinkOpen: file handles and memory images are not supported (%s)", name);
		fprintf(stderr, "binkw32: %s\n", g_error);
		return NULL;
	}
	std::string moviePath, bikPath;
	bool isBink = false;
	if (!find_movie(name, moviePath, bikPath, isBink))
	{
		set_error("%s: no Bink movie found", name);
		static std::set<std::string> told;
		if (told.insert(name).second)
		{
			if (is_file(bikPath.c_str()))
				fprintf(stderr, "binkw32: %s: not a Bink 1 movie and no converted movie is next to it - skipped\n",
					bikPath.c_str());
			else
				fprintf(stderr, "binkw32: %s: not found\n", name);
		}
		return NULL;
	}
	char err[512] = "";
	LTMacMovieInfo info;
	LTMacBink *bk = NULL;
	LTMacMovie *m = NULL;
	if (isBink)
	{
		bk = ltmac_bink_open(moviePath.c_str(), &info, err, sizeof(err));
		if (!bk)
		{
			// a damaged .bik: a converted movie next to it, if there is one
			fprintf(stderr, "binkw32: %s\n", err);
			bool unused;
			if (!find_movie(name, moviePath, bikPath, unused, false))
			{
				set_error("%s", err);
				return NULL;
			}
		}
	}
	if (!bk)
	{
		m = ltmac_movie_open(moviePath.c_str(), &info, err, sizeof(err));
		if (!m)
		{
			set_error("%s", err);
			fprintf(stderr, "binkw32: %s\n", err);
			return NULL;
		}
	}
	ShimBink *s = new ShimBink();
	memset(&s->b, 0, sizeof(s->b));
	s->bink = bk;
	s->movie = m;
	s->info = info;
	s->name = name;
	s->path = moviePath;
	s->pcm = NULL;
	s->volume = 32768;
	s->clockOffset = s->pausedClock = s->audioClock0 = 0.0;
	s->audioStarted = s->audioClock = false;
	s->playStarted = false;
	s->playStart = 0.0;
	s->copies = 0;
	s->maxFrameReached = 1;
	s->resyncs = 0;
	s->maxDecode = 0.0;
	s->maxDecodeFrame = 0;
	s->pixelsFrame = 0;
	s->soundFrames = 0;

	BINK &b = s->b;
	b.Width = info.width;
	b.Height = info.height;
	b.Frames = info.frames;
	b.FrameNum = 1;
	b.LastFrameNum = 0;
	b.lastdecompframe = 0;
	b.FrameRate = info.rateNum;
	b.FrameRateDiv = info.rateDiv;
	if ((flags & BINKFRAMERATE) && g_forceRate && g_forceRateDiv)
	{
		b.FrameRate = g_forceRate;
		b.FrameRateDiv = g_forceRateDiv;
	}
	// BinkOpen: twoframestime = 2000 * FrameRateDiv / FrameRate ms (2000 without a rate)
	b.twoframestime = b.FrameRate ? (U32)(2000ull * b.FrameRateDiv / b.FrameRate) : 2000;
	b.fileframerate = info.rateNum;
	b.fileframeratediv = info.rateDiv;
	b.OpenFlags = flags;
	struct stat st;
	b.Size = stat(moviePath.c_str(), &st) == 0 ? (U32)st.st_size : 0;
	b.NumTracks = (S32)info.audioTracks;
	b.YWidth = b.decompwidth = info.width;
	b.YHeight = b.decompheight = info.height;
	b.UVWidth = (info.width + 1) / 2;
	b.UVHeight = (info.height + 1) / 2;
	b.InternalFrames = info.frames;
	b.videoon = 1;
	b.NumRects = 0;
	s->pixels.assign((size_t)info.width * info.height * 4, 0);

	// sound: the whole first track (a few MB at most), pushed now and started with the frame clock
	bool wantSound = !g_soundSystemSet || g_soundOpen != NULL;
	if (info.audioTracks && wantSound)
	{
		size_t frames = 0;
		int16_t *pcm = bk ? ltmac_bink_read_audio(bk, &frames) : ltmac_movie_read_audio(m, &frames);
		if (pcm)
		{
			s->sound.assign(pcm, pcm + frames * info.audioChannels);
			s->soundFrames = frames;
			free(pcm);
		}
	}
	// Bink: playingtracks = the tracks whose sound output opened; soundon = 1 when there are any
	b.playingtracks = open_sound_at(s, 0.0) ? 1 : 0;
	b.soundon = b.playingtracks ? 1 : 0;

	fprintf(stderr, "binkw32: %s -> %s: %ux%u, %u frames at %u/%u (%.3f fps), %s, %s%s%s\n", name, moviePath.c_str(),
		(unsigned)b.Width, (unsigned)b.Height, (unsigned)b.Frames, (unsigned)b.FrameRate, (unsigned)b.FrameRateDiv,
		fps_of(s), info.codec, s->soundFrames ? "sound " : "no sound",
		s->soundFrames ? (std::to_string(info.audioRate) + " Hz " + std::to_string(info.audioChannels) + " ch").c_str() : "",
		s->soundFrames && !b.playingtracks ? " (no sound output: silent, on the wall clock)" : "");
	return &s->b;
}

RADEXPFUNC void RADEXPLINK BinkClose(HBINK bnk)
{
	if (!bnk)
		return;
	ShimBink *s = S(bnk);
	double played = s->playStarted ? now_s() - s->playStart : 0.0;
	fprintf(stderr, "binkw32: close %s: frame %u/%u reached, %.2f s played, %u pictures copied, %u copies skipped, "
		"%u frames more than two frames late, slowest decode %.1f ms (frame %u)\n", s->path.c_str(),
		(unsigned)s->maxFrameReached, (unsigned)s->b.Frames, played, (unsigned)s->copies, (unsigned)s->b.skippedblits,
		(unsigned)s->resyncs, s->maxDecode * 1000.0, (unsigned)s->maxDecodeFrame);
	stop_sound(s);
	if (s->bink)
		ltmac_bink_close(s->bink);
	if (s->movie)
		ltmac_movie_close(s->movie);
	delete s;
}

// _BinkDoFrame@4: a frame already decompressed is not done again (and not counted); otherwise it
// is decompressed (with the video on), counted in playedframes, and the frame clock starts if it is
// not running.
RADEXPFUNC S32 RADEXPLINK BinkDoFrame(HBINK bnk)
{
	if (!bnk)
		return 0;
	ShimBink *s = S(bnk);
	BINK &b = s->b;
	U32 f = b.FrameNum;
	if (b.lastdecompframe == f || f < 1 || f > b.Frames)
		return 0;
	if (b.ReadError)
		return 1;
	if (s->pixelsFrame != f && b.videoon)
	{
		double t = now_s();
		bool ok = (s->bink ? ltmac_bink_decode_frame(s->bink, f - 1, s->pixels.data(), (size_t)b.Width * 4)
			: ltmac_movie_decode_frame(s->movie, f - 1, s->pixels.data(), (size_t)b.Width * 4)) != 0;
		t = now_s() - t;
		if (t > s->maxDecode)
		{
			s->maxDecode = t;
			s->maxDecodeFrame = f;
		}
		if (ok)
			s->pixelsFrame = f;
		else if (!s->pixelsFrame)
		{
			b.ReadError = 1;                    // nothing decodable: Bink's read error
			return 1;
		}
		// (a frame past the decodable end keeps the last picture)
	}
	++b.playedframes;
	if (!b.startsynctime)
		start_sync(s);
	b.lastdecompframe = f;
	b.LastFrameNum = f;
	return 0;
}

// _BinkNextFrame@4: the next frame is to be displayed; after the last one Bink loops to frame 1.
RADEXPFUNC void RADEXPLINK BinkNextFrame(HBINK bnk)
{
	if (!bnk)
		return;
	ShimBink *s = S(bnk);
	seek_to(s, s->b.FrameNum >= s->b.Frames ? 1 : s->b.FrameNum + 1);
}

// _BinkWait@4 (without its background I/O idling): 1 while the frame is not due yet.
RADEXPFUNC S32 RADEXPLINK BinkWait(HBINK bnk)
{
	if (!bnk)
		return 0;
	ShimBink *s = S(bnk);
	BINK &b = s->b;
	if (b.playedframes == 0 && !b.Paused)
		return 0;                               // nothing decompressed yet
	if (b.ReadError)
		return 0;
	if (!b.startsynctime)
		start_sync(s);
	U32 now = timer_ms(s);
	if (b.Paused)
		return 1;
	if (b.playingtracks && !b.soundon)
		return 1;                               // Bink 1.5e: sound tracks turned off hold the movie
	if (!b.FrameRate)
		return 0;
	S32 due = (S32)due_ms(b);
	S32 elapsed = (S32)(now - b.big_sound_skip_adj - b.startsynctime);
	if (elapsed < due)
		return 1;
	S32 late = elapsed - due;
	if (late > (S32)b.twoframestime)
	{
		// more than two frames late (a stall): no catching up with the backlog back-to-back
		++s->resyncs;
		if (getenv("BINKW32_DEBUG"))
			fprintf(stderr, "binkw32: frame %u (played %u) %d ms late\n", (unsigned)b.FrameNum, (unsigned)b.playedframes,
				(int)late);
		if (!b.playingtracks)
		{
			b.startsynctime = now;              // the clock restarts here
			b.startsyncframe = b.playedframes - 1;
		}
		else
		{
			b.big_sound_skip_adj = (U32)late;   // shifted by the lateness, taken back over 1 s of frames
			b.big_sound_skip_reduce = (U32)((uint64_t)(U32)late * b.FrameRateDiv / b.FrameRate);
		}
	}
	if (b.big_sound_skip_adj < b.big_sound_skip_reduce)
		b.big_sound_skip_adj = 0;
	else
		b.big_sound_skip_adj -= b.big_sound_skip_reduce;
	return 0;
}

// _BinkPause@8: the sound tracks pause with the movie; BinkPause(0) of a paused movie stops the frame
// clock (startsynctime = 0, big_sound_skip_adj = 0: it restarts at the next BinkWait). Returns Paused.
RADEXPFUNC S32 RADEXPLINK BinkPause(HBINK bnk, S32 pause)
{
	if (!bnk)
		return 0;
	ShimBink *s = S(bnk);
	BINK &b = s->b;
	if (pause && !b.Paused)
		s->pausedClock = clock_now(s);
	else if (!pause && b.Paused)
	{
		s->clockOffset = s->pausedClock - now_s();
		b.startsynctime = 0;
		b.big_sound_skip_adj = 0;
	}
	b.Paused = pause;
	if (s->pcm && s->audioStarted)
		ltmac_pcm_pause(s->pcm, pause ? 1 : 0);  // a stream not started yet starts with the clock
	return b.Paused;
}

// _BinkCopyToBufferRect@44: Bink's buffer (the last decompressed frame) into the caller's surface.
// With playing sound tracks a frame more than twoframestime late is not copied (returns 1, the
// surface keeps the previous picture), at most 3 times in a row; BINKNOSKIP copies it and returns 1.
RADEXPFUNC S32 RADEXPLINK BinkCopyToBufferRect(HBINK bnk, void *dest, S32 destpitch, U32 destheight, U32 destx,
	U32 desty, U32 srcx, U32 srcy, U32 srcw, U32 srch, U32 flags)
{
	if (!bnk || !dest)
		return 0;
	ShimBink *s = S(bnk);
	BINK &b = s->b;
	S32 ret = 0;
	if (b.playingtracks && b.FrameRate && !b.Paused)
	{
		if (!b.startsynctime)
			start_sync(s);
		U32 elapsed = timer_ms(s) - b.big_sound_skip_adj - b.startsynctime;
		U32 due = due_ms(b);
		if (elapsed < due)                      // (unsigned comparisons here, as in the DLL)
			b.skippedlastblit = 0;
		else if (elapsed - due <= b.twoframestime)
		{
			b.skipped_in_a_row = 0;
			b.skippedlastblit = 0;
		}
		else if (++b.skipped_in_a_row > 3)
			b.skipped_in_a_row = 0;             // the 4th late one is copied
		else if ((flags | b.OpenFlags) & BINKNOSKIP)
			ret = 1;
		else
		{
			b.skippedlastblit = 1;
			++b.skippedblits;
			return 1;
		}
	}
	U32 type = flags & BINKSURFACEMASK;
	uint32_t bpp = bytes_per_pixel(type);
	if (srcx >= s->b.Width || srcy >= s->b.Height)
		return 0;
	if (srcx + srcw > s->b.Width) srcw = s->b.Width - srcx;
	if (srcy + srch > s->b.Height) srch = s->b.Height - srcy;
	// the source rectangle lands at (destx + srcx, desty + srcy), like the whole frame at (destx, desty)
	U32 rows = srch;
	if (desty + srcy >= destheight)
		return 0;
	if (desty + srcy + rows > destheight)
		rows = destheight - desty - srcy;
	uint8_t *d0 = (uint8_t *)dest;
	const size_t srcPitch = (size_t)s->b.Width * 4;
	for (U32 r = 0; r < rows; ++r)
	{
		const uint8_t *src = s->pixels.data() + (size_t)(srcy + r) * srcPitch + (size_t)srcx * 4;
		uint8_t *dst = d0 + (ptrdiff_t)(desty + srcy + r) * destpitch + (size_t)(destx + srcx) * bpp;
		if (!convert_row(src, dst, srcw, type))
		{
			static bool told = false;
			if (!told)
			{
				told = true;
				fprintf(stderr, "binkw32: surface type %u not supported (copy skipped)\n", (unsigned)type);
			}
			return 0;
		}
	}
	++s->copies;
	return ret;
}

RADEXPFUNC S32 RADEXPLINK BinkCopyToBuffer(HBINK bnk, void *dest, S32 destpitch, U32 destheight, U32 destx, U32 desty, U32 flags)
{
	if (!bnk)
		return 0;
	return BinkCopyToBufferRect(bnk, dest, destpitch, destheight, destx, desty, 0, 0, S(bnk)->b.Width, S(bnk)->b.Height, flags);
}

RADEXPFUNC S32 RADEXPLINK BinkGetRects(HBINK bnk, U32 flags)
{
	if (!bnk)
		return 0;
	BINK &b = S(bnk)->b;
	b.FrameRects[0].Left = 0;
	b.FrameRects[0].Top = 0;
	b.FrameRects[0].Width = (S32)b.Width;
	b.FrameRects[0].Height = (S32)b.Height;
	b.NumRects = 1;
	b.numrects = 1;
	return 1;
}

// _BinkGoto@12 with every frame a key frame (BinkGetKeyFrame): `frame` becomes the frame to be
// displayed, not decompressed yet. Without playing sound tracks (or with BINKGOTOQUICKSOUND) that is
// only the seek. With sound, Bink decompresses the second before it with the video off (counted in
// playedframes) to prime the sound, then stops the frame clock and turns the sound off and on: it
// restarts at `frame`.
RADEXPFUNC void RADEXPLINK BinkGoto(HBINK bnk, U32 frame, S32 flags)
{
	if (!bnk)
		return;
	ShimBink *s = S(bnk);
	BINK &b = s->b;
	U32 target = frame < 1 ? 1 : frame > b.Frames ? b.Frames : frame;
	U32 from = target;
	if (!(flags & BINKGOTOQUICKSOUND) && b.playingtracks)
	{
		U32 fpsUp = (b.FrameRate + b.FrameRateDiv - 1) / b.FrameRateDiv;
		from = fpsUp >= target ? 1 : target - fpsUp;
	}
	if (b.FrameNum == target)
		return;
	if (from >= target)
	{
		seek_to(s, target);
		return;
	}
	if (target < b.FrameNum || from > b.FrameNum)
		seek_to(s, from);
	bool soundWas = b.soundon != 0;
	if (soundWas)
		set_sound(s, false);
	U32 videoWas = b.videoon;
	b.videoon = 0;
	if (b.FrameNum != b.lastdecompframe)
	{
		BinkDoFrame(bnk);
		b.skippedlastblit = 1;
	}
	BinkNextFrame(bnk);
	while (b.FrameNum != target)
	{
		BinkDoFrame(bnk);
		b.skippedlastblit = 1;
		BinkNextFrame(bnk);
	}
	b.startsynctime = 0;
	b.videoon = videoWas;
	if (soundWas)
		set_sound(s, true);
}

RADEXPFUNC U32 RADEXPLINK BinkGetKeyFrame(HBINK bnk, U32 frame, S32 flags)
{
	return frame;   // every frame can be decoded directly
}

RADEXPFUNC S32 RADEXPLINK BinkSetVideoOnOff(HBINK bnk, S32 onoff)
{
	if (!bnk)
		return 0;
	S(bnk)->b.videoon = onoff ? 1 : 0;
	return onoff;
}

RADEXPFUNC S32 RADEXPLINK BinkSetSoundOnOff(HBINK bnk, S32 onoff)
{
	if (!bnk)
		return 0;
	return set_sound(S(bnk), onoff != 0);
}

RADEXPFUNC void RADEXPLINK BinkSetVolume(HBINK bnk, U32 trackid, S32 volume)
{
	if (!bnk)
		return;
	ShimBink *s = S(bnk);
	s->volume = volume < 0 ? 0 : volume;
	if (s->pcm)
		ltmac_pcm_set_gain(s->pcm, gain_of(s->volume));
}

RADEXPFUNC void RADEXPLINK BinkSetPan(HBINK bnk, U32 trackid, S32 pan)
{
	// 32768 = centre; the movies' sound is played as it is (no engine caller)
}

RADEXPFUNC void RADEXPLINK BinkService(HBINK bink)
{
}

RADEXPFUNC void RADEXPLINK BinkGetSummary(HBINK bnk, BINKSUMMARY PTR4 *sum)
{
	if (!bnk || !sum)
		return;
	ShimBink *s = S(bnk);
	memset(sum, 0, sizeof(*sum));
	sum->Width = s->b.Width;
	sum->Height = s->b.Height;
	sum->FileFrameRate = s->b.fileframerate;
	sum->FileFrameRateDiv = s->b.fileframeratediv;
	sum->FrameRate = s->b.FrameRate;
	sum->FrameRateDiv = s->b.FrameRateDiv;
	sum->TotalFrames = s->b.Frames;
	sum->TotalPlayedFrames = s->b.playedframes;
	sum->SkippedBlits = s->b.skippedblits;
	sum->TotalTime = s->playStarted ? (U32)((now_s() - s->playStart) * 1000.0) : 0;
}

RADEXPFUNC void RADEXPLINK BinkGetRealtime(HBINK bink, BINKREALTIME PTR4 *run, U32 frames)
{
	if (run)
		memset(run, 0, sizeof(*run));
}

RADEXPFUNC S32 RADEXPLINK BinkSetSoundSystem(BINKSNDSYSOPEN open, U32 param)
{
	g_soundSystemSet = true;
	g_soundOpen = open ? open(param) : NULL;
	return g_soundOpen ? 1 : 0;
}

RADEXPFUNC BINKSNDOPEN RADEXPLINK BinkOpenDirectSound(U32 param) { return shim_sound_open; }
RADEXPFUNC BINKSNDOPEN RADEXPLINK BinkOpenWaveOut(U32 param) { return shim_sound_open; }
RADEXPFUNC BINKSNDOPEN RADEXPLINK BinkOpenMiles(U32 param) { return shim_sound_open; }

RADEXPFUNC void RADEXPLINK BinkSetFrameRate(U32 forcerate, U32 forceratediv)
{
	g_forceRate = forcerate;
	g_forceRateDiv = forceratediv;
}

RADEXPFUNC void RADEXPLINK BinkSetSoundTrack(U32 total_tracks, U32 PTR4 *tracks) {}
RADEXPFUNC void RADEXPLINK BinkSetIOSize(U32 iosize) {}
RADEXPFUNC void RADEXPLINK BinkSetSimulate(U32 sim) {}
RADEXPFUNC void PTR4 *RADEXPLINK BinkLogoAddress(void) { return NULL; }
RADEXPFUNC void RADEXPLINK BinkSetError(const char PTR4 *err) { snprintf(g_error, sizeof(g_error), "%s", err ? err : ""); }
RADEXPFUNC char PTR4 *RADEXPLINK BinkGetError(void) { return g_error; }

RADEXPFUNC S32 RADEXPLINK BinkDX8SurfaceType(void *lpD3Ds) { return BINKSURFACE32; }
RADEXPFUNC S32 RADEXPLINK BinkDDSurfaceType(void PTR4 *lpDDS) { return BINKSURFACE32; }
RADEXPFUNC S32 RADEXPLINK BinkIsSoftwareCursor(void PTR4 *lpDDSP, void *cur) { return 0; }
RADEXPFUNC S32 RADEXPLINK BinkCheckCursor(void *wnd, S32 x, S32 y, S32 w, S32 h) { return 0; }
RADEXPFUNC void RADEXPLINK BinkRestoreCursor(S32 checkcount) {}

// ================================================================================================
// binkw32.dll's export table: the stdcall-decorated names GetProcAddress looks up
// ("_BinkOpen@8" -> Mach-O symbol "__BinkOpen@8"; the number is the argument bytes on x86)
// ================================================================================================
#define BINKW32_EXPORT(ret, fn, decorated, params, args) \
	extern "C" __attribute__((used, visibility("default"))) ret ltmac_binkw32_##fn params __asm__("_" decorated); \
	extern "C" ret ltmac_binkw32_##fn params { return fn args; }

BINKW32_EXPORT(HBINK, BinkOpen, "_BinkOpen@8", (const char *n, U32 f), (n, f))
BINKW32_EXPORT(void, BinkClose, "_BinkClose@4", (HBINK b), (b))
BINKW32_EXPORT(S32, BinkDoFrame, "_BinkDoFrame@4", (HBINK b), (b))
BINKW32_EXPORT(void, BinkNextFrame, "_BinkNextFrame@4", (HBINK b), (b))
BINKW32_EXPORT(S32, BinkWait, "_BinkWait@4", (HBINK b), (b))
BINKW32_EXPORT(S32, BinkPause, "_BinkPause@8", (HBINK b, S32 p), (b, p))
BINKW32_EXPORT(S32, BinkCopyToBuffer, "_BinkCopyToBuffer@28",
	(HBINK b, void *d, S32 p, U32 h, U32 x, U32 y, U32 f), (b, d, p, h, x, y, f))
BINKW32_EXPORT(S32, BinkCopyToBufferRect, "_BinkCopyToBufferRect@44",
	(HBINK b, void *d, S32 p, U32 h, U32 x, U32 y, U32 sx, U32 sy, U32 sw, U32 sh, U32 f), (b, d, p, h, x, y, sx, sy, sw, sh, f))
BINKW32_EXPORT(S32, BinkGetRects, "_BinkGetRects@8", (HBINK b, U32 f), (b, f))
BINKW32_EXPORT(void, BinkGoto, "_BinkGoto@12", (HBINK b, U32 fr, S32 f), (b, fr, f))
BINKW32_EXPORT(U32, BinkGetKeyFrame, "_BinkGetKeyFrame@12", (HBINK b, U32 fr, S32 f), (b, fr, f))
BINKW32_EXPORT(S32, BinkSetVideoOnOff, "_BinkSetVideoOnOff@8", (HBINK b, S32 o), (b, o))
BINKW32_EXPORT(S32, BinkSetSoundOnOff, "_BinkSetSoundOnOff@8", (HBINK b, S32 o), (b, o))
BINKW32_EXPORT(void, BinkSetVolume, "_BinkSetVolume@12", (HBINK b, U32 t, S32 v), (b, t, v))
BINKW32_EXPORT(void, BinkSetPan, "_BinkSetPan@12", (HBINK b, U32 t, S32 p), (b, t, p))
BINKW32_EXPORT(void, BinkService, "_BinkService@4", (HBINK b), (b))
BINKW32_EXPORT(void, BinkGetSummary, "_BinkGetSummary@8", (HBINK b, BINKSUMMARY *s), (b, s))
BINKW32_EXPORT(void, BinkGetRealtime, "_BinkGetRealtime@12", (HBINK b, BINKREALTIME *r, U32 f), (b, r, f))
BINKW32_EXPORT(S32, BinkSetSoundSystem, "_BinkSetSoundSystem@8", (BINKSNDSYSOPEN o, U32 p), (o, p))
BINKW32_EXPORT(BINKSNDOPEN, BinkOpenDirectSound, "_BinkOpenDirectSound@4", (U32 p), (p))
BINKW32_EXPORT(BINKSNDOPEN, BinkOpenWaveOut, "_BinkOpenWaveOut@4", (U32 p), (p))
BINKW32_EXPORT(BINKSNDOPEN, BinkOpenMiles, "_BinkOpenMiles@4", (U32 p), (p))
BINKW32_EXPORT(void, BinkSetFrameRate, "_BinkSetFrameRate@8", (U32 r, U32 d), (r, d))
BINKW32_EXPORT(void, BinkSetSoundTrack, "_BinkSetSoundTrack@8", (U32 n, U32 *t), (n, t))
BINKW32_EXPORT(void, BinkSetIOSize, "_BinkSetIOSize@4", (U32 s), (s))
BINKW32_EXPORT(void, BinkSetSimulate, "_BinkSetSimulate@4", (U32 s), (s))
BINKW32_EXPORT(void *, BinkLogoAddress, "_BinkLogoAddress@0", (void), ())
BINKW32_EXPORT(void, BinkSetError, "_BinkSetError@4", (const char *e), (e))
BINKW32_EXPORT(char *, BinkGetError, "_BinkGetError@0", (void), ())
BINKW32_EXPORT(S32, BinkDX8SurfaceType, "_BinkDX8SurfaceType@4", (void *s), (s))
BINKW32_EXPORT(S32, BinkDDSurfaceType, "_BinkDDSurfaceType@4", (void *s), (s))
BINKW32_EXPORT(S32, BinkIsSoftwareCursor, "_BinkIsSoftwareCursor@8", (void *s, void *c), (s, c))
BINKW32_EXPORT(S32, BinkCheckCursor, "_BinkCheckCursor@20", (void *w, S32 x, S32 y, S32 cx, S32 cy), (w, x, y, cx, cy))
BINKW32_EXPORT(void, BinkRestoreCursor, "_BinkRestoreCursor@4", (S32 c), (c))

// ================================================================================================
// LoadLibrary("Binkw32.dll") of binkvideomgrimpl.cpp (binkw32_mac.h)
// ================================================================================================
extern "C" void *ltmac_BinkLoadLibrary(const char *pName)
{
	const char *base = pName;
	for (const char *p = pName; p && *p; ++p)
		if (*p == '\\' || *p == '/')
			base = p + 1;
	if (base && !strcasecmp(base, "binkw32.dll"))
	{
		// the image that contains this file (the executable): GetProcAddress then finds the
		// decorated exports above
		Dl_info di;
		void *h = NULL;
		if (dladdr((const void *)&ltmac_BinkLoadLibrary, &di) && di.dli_fname)
			h = dlopen(di.dli_fname, RTLD_NOW | RTLD_NOLOAD);
		if (!h)
			h = dlopen(NULL, RTLD_NOW);
		if (h && !dlsym(h, "_BinkOpen@8"))
		{
			dlclose(h);
			h = NULL;
		}
		if (!h)
			fprintf(stderr, "binkw32: the native binkw32 exports are missing from this image\n");
		return h;
	}
	return (void *)LoadLibraryA(pName);
}
