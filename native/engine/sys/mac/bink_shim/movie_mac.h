/*
 * engine/sys/mac/bink_shim/movie_mac.h - QuickTime movies on AVFoundation, the media side of the
 * native binkw32 (decision K5, WP-MEDIA). Plain C interface (the shim and the tools are C++ with
 * the Win32 compat headers; this file's implementation is Objective-C++).
 *
 * Reader: the converted movies (Game/MOVIES/X.mov next to X.bik, written by
 * package/transcode_movies.sh -> ca_movie_encode) are decoded frame by frame into 32-bit BGRA
 * (Bink's BINKSURFACE32 byte order), the sound track into interleaved 16-bit PCM.
 * Writer: what ca_movie_encode and the tests use to make them: I420 frames (Bink's planes, BT.601
 * video range) -> HEVC (or H.264 / ProRes 422), 16-bit LPCM (or AAC) sound, the Bink frame rate
 * kept exactly (track time scale = the Bink rate numerator, frame duration = its divisor).
 */
#ifndef LTMAC_MOVIE_MAC_H
#define LTMAC_MOVIE_MAC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LTMacMovieInfo {
    uint32_t width, height;
    uint32_t frames;            /* video frames */
    uint32_t rateNum, rateDiv;  /* frames per second = rateNum / rateDiv */
    uint32_t audioTracks;       /* sound tracks in the movie (only the first one is played) */
    uint32_t audioRate;         /* first sound track: sample rate (Hz) and channels (1 or 2) */
    uint32_t audioChannels;
    char codec[8];              /* video codec four-char code ("hvc1", "avc1", "apcn", ...) */
} LTMacMovieInfo;

typedef struct LTMacMovie LTMacMovie;

/* Opens a movie file (host path). NULL (and a message in err) if it has no video track. */
LTMacMovie *ltmac_movie_open(const char *path, LTMacMovieInfo *info, char *err, size_t errSize);
/* Decodes frame `index` (0-based) into dst: width x height pixels of 32-bit B,G,R,A, rows `pitch`
 * bytes apart. Reading forward is sequential decoding; an earlier index restarts the reader at
 * that frame. Returns 1, or 0 when the frame cannot be decoded (past the end, decoder error). */
int ltmac_movie_decode_frame(LTMacMovie *m, uint32_t index, uint8_t *dst, size_t pitch);
/* The whole first sound track as interleaved signed 16-bit PCM at info.audioRate with
 * info.audioChannels channels (malloc'ed, the caller frees it); NULL when there is none. */
int16_t *ltmac_movie_read_audio(LTMacMovie *m, size_t *frames);
void ltmac_movie_close(LTMacMovie *m);

/* ---- writer ---------------------------------------------------------------------------------- */
enum { LTMAC_MOVIE_HEVC = 0, LTMAC_MOVIE_H264 = 1, LTMAC_MOVIE_PRORES = 2 };

typedef struct LTMacMovieWriterParams {
    uint32_t width, height;     /* even sizes are not required (I420 chroma is (w+1)/2 x (h+1)/2) */
    uint32_t rateNum, rateDiv;  /* each frame lasts rateDiv / rateNum s (rateNum <= 2^31-1) */
    uint32_t audioRate;         /* 0 = no sound track */
    uint32_t audioChannels;     /* 1 or 2 */
    int codec;                  /* LTMAC_MOVIE_*; HEVC falls back to H.264 where unavailable */
    float quality;              /* 0..1 for HEVC/H.264 (0 = default 0.85) */
    int aac;                    /* sound as AAC instead of 16-bit LPCM */
} LTMacMovieWriterParams;

typedef struct LTMacMovieWriter LTMacMovieWriter;

/* Creates (replaces) a QuickTime movie at path. */
LTMacMovieWriter *ltmac_movie_writer_open(const char *path, const LTMacMovieWriterParams *p, char *err, size_t errSize);
/* Queues sound (interleaved 16-bit PCM, audioChannels channels); the writer interleaves it with the
 * pictures by time. Queue the whole soundtrack before the frames (ca_movie_encode does): when the
 * writer needs sound past what is queued to take the next picture, the sound track is finished and
 * later calls return 0. */
int ltmac_movie_writer_add_audio(LTMacMovieWriter *w, const int16_t *pcm, size_t frames);
/* Appends the next frame: I420 planes, tightly packed (Y: w x h, U and V: (w+1)/2 x (h+1)/2). */
int ltmac_movie_writer_add_frame_i420(LTMacMovieWriter *w, const uint8_t *y, const uint8_t *u, const uint8_t *v);
/* Writes the rest, closes the file and frees the writer (also on failure). Returns 1 on success.
 * codecUsed (optional, 8 bytes) receives the video codec's four-char code. */
int ltmac_movie_writer_finish(LTMacMovieWriter *w, char *err, size_t errSize, char *codecUsed);

#ifdef __cplusplus
}
#endif

#endif /* LTMAC_MOVIE_MAC_H */
