// snd_internal.h - native sound backend (Miles API subset on a software mixer + CoreAudio).
//
// Object model (mirrors Miles 9):
//   _DIG_DRIVER  a "digital driver": master volume, listener, 3D rolloff, reverb/room settings
//                and a pool of sample handles. Several drivers may be open at once (the engine
//                opens two: CSoundMgr's and CBGMManager's); they are all mixed into the one
//                output (CoreAudio default device, or the host in offline mode).
//   _SAMPLE      a voice: PCM source (a WAV file image in memory, or a stream's ring buffer),
//                status, volume/pan, playback rate, loop count + loop block, 2D or 3D (becomes
//                3D when a 3D position is set, back to 2D on AIL_set_sample_file), low-pass,
//                dry/wet (reverb) levels and bus. Levels follow Miles 9 exactly (snd_miles.h).
//   _STREAM      a file decoded progressively (ExtAudioFile: MP3/WAV/AIFF/...) into a ring
//                buffer by the streamer thread (or synchronously in offline mode), played by its
//                own sample.
// One mutex (g.lock) protects all of it; the render callback takes it for each buffer. Decoding
// (ExtAudioFileRead) happens outside the lock.
#ifndef LTMAC_SND_INTERNAL_H
#define LTMAC_SND_INTERNAL_H

#include "../../engine/sys/mac/mss.h"
#include "ltmac_sound.h"
#include "snd_miles.h"

#include <string.h>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ltsnd {

constexpr int kOutRate = LTMAC_SOUND_RATE;
constexpr int kMaxBusses = MAX_BUSSES;
constexpr int kDefaultMixerChannels = 64;     // Miles' default DIG_MIXER_CHANNELS

// ---- PCM sources ---------------------------------------------------------------------------
enum class SampleFmt { None, U8, S16, S24, S32, F32 };

// Interleaved PCM. Either references a caller-owned image (PCM WAV data: Miles plays file images
// in place, the image must stay valid while the sample plays) or owns decoded data (ADPCM, MP3).
struct PcmSource {
    const uint8_t *data = nullptr;
    size_t frames = 0;
    int channels = 0;
    int rate = 0;
    SampleFmt fmt = SampleFmt::None;
    int frameBytes = 0;
    std::shared_ptr<std::vector<int16_t>> owned;   // decoded data (data points into it)

    bool valid() const { return data && frames && channels > 0 && rate > 0; }
    inline void frame(size_t i, float &l, float &r) const;
};

inline float s24(const uint8_t *p) { return (float)((int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8) * (1.0f / 8388608.0f); }

inline void PcmSource::frame(size_t i, float &l, float &r) const
{
    const uint8_t *p = data + i * (size_t)frameBytes;
    switch (fmt) {
    case SampleFmt::U8:
        l = ((int)p[0] - 128) * (1.0f / 128.0f);
        r = channels > 1 ? ((int)p[1] - 128) * (1.0f / 128.0f) : l;
        break;
    case SampleFmt::S16: {
        int16_t a, b;
        memcpy(&a, p, 2);
        l = a * (1.0f / 32768.0f);
        if (channels > 1) { memcpy(&b, p + 2, 2); r = b * (1.0f / 32768.0f); } else r = l;
        break;
    }
    case SampleFmt::S24:
        l = s24(p);
        r = channels > 1 ? s24(p + 3) : l;
        break;
    case SampleFmt::S32: {
        int32_t a, b;
        memcpy(&a, p, 4);
        l = (float)a * (1.0f / 2147483648.0f);
        if (channels > 1) { memcpy(&b, p + 4, 4); r = (float)b * (1.0f / 2147483648.0f); } else r = l;
        break;
    }
    case SampleFmt::F32:
        memcpy(&l, p, 4);
        if (channels > 1) memcpy(&r, p + 4, 4); else r = l;
        break;
    default:
        l = r = 0.0f;
    }
}

// Parses a sound file image (RIFF WAVE: PCM 8/16/24/32/float, IMA ADPCM, MPEG layer 3 in WAVE;
// or a raw MP3) into a PcmSource. PCM references the image; compressed formats are decoded.
bool parse_sound_image(const void *image, size_t size, PcmSource &out, std::string *err);

// ---- streams -------------------------------------------------------------------------------
struct FileDecoder {   // snd_decode.cpp
    void *ext = nullptr;   // ExtAudioFileRef
    int channels = 2;
    ~FileDecoder();        // disposes ext
};
std::unique_ptr<FileDecoder> open_file_decoder(const char *path, int &channels, int &rate, int64_t &totalFrames);
// Reads up to `frames` frames (float, `channels` interleaved). Returns frames read, 0 at EOF.
int  decoder_read(FileDecoder &d, float *out, int frames);
bool decoder_seek(FileDecoder &d, int64_t frame);
void close_file_decoder(std::unique_ptr<FileDecoder> &d);
// Windows-style path of the game ("Game\BGM\X.mp3") -> existing host path (or "" if missing).
std::string resolve_game_path(const char *path);

struct FloatRing {
    std::vector<float> buf;
    size_t capFrames = 0, rd = 0, count = 0;
    int ch = 1;
    void init(size_t frames, int channels) { ch = channels; capFrames = frames; buf.assign(frames * channels, 0.0f); rd = count = 0; }
    size_t space() const { return capFrames - count; }
    void clear() { rd = count = 0; }
    void push(const float *src, size_t n);
    inline void at(size_t i, float &l, float &r) const {
        size_t k = ((rd + i) % capFrames) * ch;
        l = buf[k];
        r = ch > 1 ? buf[k + 1] : l;
    }
    void drop(size_t n) { if (n > count) n = count; rd = (rd + n) % capFrames; count -= n; }
};

} // namespace ltsnd

// Miles' opaque handle types (HSAMPLE = struct _SAMPLE *, ...), defined here.
struct _SAMPLE {
    _DIG_DRIVER *dig = nullptr;
    bool isBus = false;
    int busIndex = 0;          // for bus samples: which bus they are
    U32 status = SMP_DONE;

    // source
    ltsnd::PcmSource pcm;
    _STREAM *stream = nullptr; // set for a stream's sample

    // playback state
    double pos = 0.0;          // source frame position
    S32 loopCount = 1;         // 0 = infinite
    S32 loopsDone = 0;
    S32 loopStartByte = 0, loopEndByte = -1;
    S32 playbackRate = 0;      // Hz; set from the file by AIL_set_sample_file

    // levels (Miles 9: save_volume/save_pan, left/right_volume, dry/wet_level; snd_miles.h)
    float saveVolume = 1.0f, savePan = 0.5f;
    float leftVolume = 1.0f, rightVolume = 1.0f;
    float dryLevel = 1.0f, wetLevel = 0.0f;
    int bus = 0;

    // low-pass (per source channel, on the resampled source)
    float lpCutoff = 1.0f;     // AIL_set_sample_low_pass_cut_off: fraction of the Nyquist, 1 = off
    bool lpChanged = false;    // low_pass_changed: coefficients recomputed at the next mix
    ltsnd::miles::LowPass lp[2];

    // 3D
    bool is3D = false;
    ltsnd::miles::Source3D src3D;

    // channel scales of the last mix (cur_scale, 0..2048), ramped from at the next one
    int scale[2] = {0, 0};

    void reset_params();

    size_t loop_start_frame() const;
    size_t loop_end_frame() const;
};

struct _STREAM {
    _DIG_DRIVER *dig = nullptr;
    _SAMPLE *sample = nullptr;
    std::string path;

    std::mutex decMutex;                   // guards dec (decoding happens outside g.lock)
    std::unique_ptr<ltsnd::FileDecoder> dec;
    int channels = 2, rate = 44100;        // (set before the stream is published, or by the opener
    int64_t totalFrames = 0;               // under decMutex + g.lock while `opening`)
    bool opening = false;                  // g.lock: the decoder is being opened on a worker (live mode)

    // protected by g.lock
    ltsnd::FloatRing ring;
    S32 loopCount = 1;                     // 0 = infinite
    S32 decodeLoops = 0;                   // loops started by the decoder
    bool decodeEof = false;                // decoder reached the end and will not loop again
    int64_t decodedFrames = 0;             // frames decoded in the current pass
    int64_t playedFrames = 0;              // frames consumed by the mixer (all passes)
    bool started = false, paused = false;
    bool closed = false;
};

struct _DIG_DRIVER {
    float master = 1.0f;
    int maxSamples = ltsnd::kDefaultMixerChannels;
    std::vector<std::unique_ptr<_SAMPLE>> samples;           // all handles ever allocated
    std::vector<std::shared_ptr<_STREAM>> streams;
    int bussesAllocated = 0;

    ltsnd::miles::Listener3D listener;        // D3D: listener, rolloff, speaker constellation
    ltsnd::miles::Reverb reverb[ltsnd::kMaxBusses];   // REVERB_SETTINGS per bus (software reverb)
    bool released = false;     // AIL_digital_handle_release
    _DIG_DRIVER() { for (auto &r : reverb) r.allocate(ltsnd::kOutRate); }
};

// A PCM push stream (ltmac_pcm_*, snd_pcm.cpp): Bink movie sound. Protected by G().lock.
struct LTMacPcmStream {
    int rate = 44100, channels = 2;
    std::vector<int16_t> buf;    // interleaved; frames before `rd` have been played
    size_t rd = 0;               // first unplayed frame in buf
    double pos = 0.0;            // fractional read position past rd (in source frames)
    int64_t played = 0;          // frames consumed by the mixer
    float gain = 1.0f, lastGain = 0.0f;
    bool gainInit = false;
    bool paused = false, ended = false;
    uint32_t underruns = 0;

    size_t queued() const { return buf.size() / (size_t)channels - rd; }
};

namespace ltsnd {

struct Global {
    std::mutex lock;
    bool started = false;
    bool offline = false;
    std::vector<_DIG_DRIVER *> drivers;
    std::vector<LTMacPcmStream *> pcm;   // PCM push streams (snd_pcm.cpp)
    SINTa mixerChannelsPref = kDefaultMixerChannels;
    std::string redistDir;

    // streamer thread (live mode)
    std::thread streamer;
    std::condition_variable streamerCv;
    std::condition_variable streamOpenedCv;   // a stream's `opening` ended (AIL_open_stream's worker)
    bool streamerQuit = false;

    // statistics (under lock)
    LTMacSoundStats stats{};
    std::vector<float> scratch;   // mixer: one voice's resampled, low-passed source
    std::vector<float> send[kMaxBusses];   // mixer: the reverb sends of a driver's busses
};
Global &G();

// mixer (snd_mixer.cpp), called with G().lock held
void mix_locked(float *out, int frames);
// PCM push streams (snd_pcm.cpp), called with G().lock held: adds them to `acc`
void mix_pcm_locked(float *acc, int frames);
// true while a Miles driver or a PCM stream needs the output (called with G().lock held)
inline bool output_users_locked() { return !G().drivers.empty() || !G().pcm.empty(); }
// stream decoding (snd_stream.cpp), called WITHOUT G().lock
void fill_stream(const std::shared_ptr<_STREAM> &s, size_t wantFrames);
void start_streamer();
void stop_streamer();
std::vector<std::shared_ptr<_STREAM>> snapshot_streams_locked();

// CoreAudio output (snd_output.cpp)
bool output_open();      // idempotent; returns false if no device could be opened
void output_close();
bool output_is_open();

} // namespace ltsnd

#endif
