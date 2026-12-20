/*
 * ltmac_sound.h - host-side control of the native sound backend (native/sound).
 *
 * The engine itself only uses the Miles API (engine/sys/mac/mss.h). These functions are for the
 * host executable and tests: offline rendering (no audio device; the host pulls mixed frames),
 * and statistics about what the mixer produced.
 */
#ifndef LTMAC_SOUND_H
#define LTMAC_SOUND_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Output format of the mixer: 44100 Hz, stereo, 32-bit float interleaved. */
#define LTMAC_SOUND_RATE     44100
#define LTMAC_SOUND_CHANNELS 2

/* Offline mode: no CoreAudio device is opened; the mixer only advances when the host calls
 * ltmac_sound_render(), and streams are decoded synchronously as the render needs them.
 * Must be selected before the first AIL_open_digital_driver (also: env LTMAC_SOUND_OFFLINE=1).
 * Returns the previous setting. */
int ltmac_sound_set_offline(int enable);
int ltmac_sound_is_offline(void);

/* Offline mode: mix the next `frames` frames into `out` (interleaved stereo float).
 * Returns the number of frames written (0 if not in offline mode, or neither a driver nor a PCM
 * stream is open). */
int ltmac_sound_render(float *out, int frames);

typedef struct LTMacSoundStats {
    uint64_t frames_rendered;     /* frames produced by the mixer (device callback or offline) */
    float    peak_left;           /* peak |sample| since the last ltmac_sound_reset_peaks() */
    float    peak_right;
    double   sum_sq_left;         /* sum of squares since the last reset (for RMS) */
    double   sum_sq_right;
    uint64_t frames_since_reset;
    uint32_t stream_underruns;    /* mixer needed stream data the decoder had not produced yet */
    uint32_t clipped_frames;      /* frames where the mix exceeded full scale (clamped) */
    int      drivers_open;
    int      samples_allocated;   /* sample handles (incl. bus and stream samples) */
    int      voices_playing;      /* samples in SMP_PLAYING */
    int      streams_open;
    int      device_open;         /* 1 when a CoreAudio output unit is running */
    double   device_rate;         /* nominal rate of the output device (0 offline) */
    char     device_name[128];
} LTMacSoundStats;

void ltmac_sound_get_stats(LTMacSoundStats *stats);
void ltmac_sound_reset_peaks(void);

/* ---- PCM push streams ---------------------------------------------------------------------------
 * Sound that does not come through Miles: the soundtrack of Bink movies (engine/sys/mac/bink_shim,
 * WP-MEDIA; on Windows Bink played it through its own DirectSound buffer). The producer pushes
 * interleaved signed 16-bit PCM at the stream's own rate (1 or 2 channels); the mixer resamples it
 * to the output and adds it after the Miles voices. The Miles drivers' master volumes do not apply
 * (a separate DirectSound buffer on Windows): only the stream's own gain does.
 * A stream keeps the output device open while it exists (also when no Miles driver is open); in
 * offline mode ltmac_sound_render() advances it like the drivers.
 * The played-frame clock (frames of the stream's rate consumed by the mixer) is what a movie player
 * syncs its pictures to. All functions are thread safe. */
typedef struct LTMacPcmStream LTMacPcmStream;

/* rate: 8000..192000 Hz, channels: 1 or 2. Starts paused when `paused` is non-zero. NULL on bad
 * parameters. The output device is opened if needed (failure is not an error: see clock_running). */
LTMacPcmStream *ltmac_pcm_open(int rate, int channels, int paused);
/* Appends `frames` frames (interleaved). Returns the number of frames queued. */
int ltmac_pcm_write(LTMacPcmStream *s, const int16_t *pcm, int frames);
/* No more data will be written: running out is then the end of the stream, not an underrun. */
void ltmac_pcm_end(LTMacPcmStream *s);
/* Linear gain applied to the stream (1 = unchanged); ramped per mix block. */
void ltmac_pcm_set_gain(LTMacPcmStream *s, float gain);
void ltmac_pcm_pause(LTMacPcmStream *s, int paused);
/* Frames (at the stream's rate) the mixer has consumed so far. */
int64_t ltmac_pcm_played(LTMacPcmStream *s);
/* Frames written and not played yet. */
int64_t ltmac_pcm_queued(LTMacPcmStream *s);
/* 1 when ltmac_pcm_end was called and everything has been played. */
int ltmac_pcm_finished(LTMacPcmStream *s);
/* Mixer underruns of this stream (it needed data that had not been written yet). */
uint32_t ltmac_pcm_underruns(LTMacPcmStream *s);
/* 1 when something advances the streams: a running output device, or offline mode. */
int ltmac_pcm_clock_running(void);
/* Stops and frees the stream; closes the output device when nothing else uses it. */
void ltmac_pcm_close(LTMacPcmStream *s);

#ifdef __cplusplus
}
#endif

#endif /* LTMAC_SOUND_H */
