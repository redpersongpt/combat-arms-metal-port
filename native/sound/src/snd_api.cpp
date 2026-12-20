// snd_api.cpp - the Miles Sound System 9 API (subset declared in engine/sys/mac/mss.h) on the
// native mixer, plus the host control API (ltmac_sound.h).
//
// Semantics follow Miles where the engine depends on them:
//   - AIL_set_sample_file re-initializes the sample (AIL_init_sample: levels 1/1 - reported as
//     volume 1.133, pan 0.5 -, dry 1, wet 0, bus 0, loop count 1, no loop block, 2D with the
//     default 3D distances 1..200, playback rate = the file's, low-pass off) and leaves it
//     SMP_DONE; samples are pooled by CSoundMgr, so a voice that was 3D/looping must not keep
//     that state.
//   - status: SMP_DONE (never started / finished), SMP_PLAYING, SMP_STOPPED (AIL_stop_sample;
//     AIL_resume_sample continues), SMP_FREE (released handle).
//   - loop count 0 = forever, n = play n times; the loop block (byte offsets into the data)
//     bounds the looped part, after the last pass playback runs to the end of the data.
//   - DIG_MIXER_CHANNELS (AIL_set_preference, read when a driver opens) limits the sample
//     handles of a driver (AIL_allocate_sample_handle returns NULL beyond it).
//   - the driver's 3D rolloff factor scales distance attenuation (CSoundMgr sets 0: the engine
//     fades 3D sounds itself by distance and only wants panning from Miles).
//   - levels, 3D, low-pass and reverb are Miles 9's software mixer (snd_miles.h, ported from the
//     MilesSDK sources): volume^(10/6) with the 0.3-power pan law, the stereo speaker
//     constellation with its virtual rear speaker, the 2-pole low-pass, and the software reverb
//     with room types - AIL_room_type is 0 after AIL_open_digital_driver as with mss32.dll's
//     software provider, so CSoundMgr reports IsSupportEAX2() == LT_OK and its sound filters
//     (EAX room presets per world volume, or the master reverb parameters) work.
// Not implemented: Doppler, occlusion/obstruction, cones, falloff graphs (the engine passes none
// of these to Miles), EAX output-filter properties (AIL_output_filter_driver_property returns 0
// like the software provider, which has no voice filter).
#include "snd_internal.h"

#include <dispatch/dispatch.h>
#include <stdio.h>
#include <stdlib.h>

#include <algorithm>

namespace ltsnd {
Global &G()
{
    static Global *g = new Global();   // never destroyed: the render thread may outlive statics
    return *g;
}
}

using namespace ltsnd;

// ---- _SAMPLE helpers -----------------------------------------------------------------------
void _SAMPLE::reset_params()
{
    pos = 0.0;
    loopCount = 1;
    loopsDone = 0;
    loopStartByte = 0;
    loopEndByte = -1;
    playbackRate = pcm.rate;
    // AIL_init_sample: 100% volume to each speaker (AIL_set_sample_volume_levels(S, 1, 1))
    leftVolume = rightVolume = 1.0f;
    miles::levels_to_volume_pan(1.0f, 1.0f, saveVolume, savePan);
    dryLevel = 1.0f;
    wetLevel = 0.0f;
    bus = 0;
    lpCutoff = 1.0f;
    lpChanged = false;
    lp[0].reset();
    lp[1].reset();
    is3D = false;
    src3D = miles::Source3D();     // init_sample_3D_state: min 1, max 200, auto wet attenuation
    scale[0] = scale[1] = 0;       // clear_last_sample: the next mix ramps in from silence
}

size_t _SAMPLE::loop_start_frame() const
{
    if (!pcm.frameBytes || loopStartByte <= 0)
        return 0;
    return std::min<size_t>((size_t)loopStartByte / pcm.frameBytes, pcm.frames);
}

size_t _SAMPLE::loop_end_frame() const
{
    if (!pcm.frameBytes || loopEndByte < 0)
        return pcm.frames;
    return std::min<size_t>((size_t)loopEndByte / pcm.frameBytes, pcm.frames);
}

namespace {

typedef std::lock_guard<std::mutex> Lock;

bool env_offline()
{
    const char *e = getenv("LTMAC_SOUND_OFFLINE");
    return e && *e && *e != '0';
}

bool driver_valid_locked(HDIGDRIVER d)
{
    for (_DIG_DRIVER *x : G().drivers)
        if (x == d)
            return true;
    return false;
}

// SS_update_sample_reverb_state: a sample with a wet level turns its bus's reverb on
void update_sample_reverb_state_locked(_SAMPLE *S)
{
    if (!S || !S->dig || S->isBus || S->bus < 0 || S->bus >= kMaxBusses)
        return;
    miles::Reverb &r = S->dig->reverb[S->bus];
    if (S->wetLevel > 0.0001f && r.masterWet > 0.0001f && r.decay > 0.0001f) {
        r.sinceSend = 0;
        r.on = true;
    }
}

std::shared_ptr<_STREAM> find_stream_locked(HSTREAM s)
{
    if (!s)
        return nullptr;
    for (_DIG_DRIVER *d : G().drivers)
        for (auto &p : d->streams)
            if (p.get() == s)
                return p;
    return nullptr;
}

_SAMPLE *new_sample_locked(_DIG_DRIVER *d, bool bus)
{
    if (!bus) {
        int used = 0;
        _SAMPLE *freeOne = nullptr;
        for (auto &s : d->samples) {
            if (s->isBus)
                continue;
            if (s->status == SMP_FREE) { if (!freeOne) freeOne = s.get(); }
            else ++used;
        }
        if (used >= d->maxSamples)
            return nullptr;
        if (freeOne) {
            freeOne->pcm = PcmSource();
            freeOne->stream = nullptr;
            freeOne->reset_params();
            freeOne->status = SMP_DONE;
            return freeOne;
        }
    }
    d->samples.push_back(std::make_unique<_SAMPLE>());
    _SAMPLE *s = d->samples.back().get();
    s->dig = d;
    s->isBus = bus;
    s->status = SMP_DONE;
    return s;
}

int ms_of(int64_t frames, int rate) { return rate > 0 ? (int)(frames * 1000 / rate) : 0; }

void report(const char *fmt, const char *a, const char *b)
{
    static int n = 0;
    if (n++ < 32)
        fprintf(stderr, fmt, a, b);
}

} // namespace

extern "C" {

// ---- system ------------------------------------------------------------------------------------
S32 AIL_startup(void)
{
    Global &g = G();
    Lock l(g.lock);
    if (env_offline())
        g.offline = true;
    g.started = true;
    return 1;
}

void AIL_shutdown(void)
{
    std::vector<_DIG_DRIVER *> drivers;
    {
        Lock l(G().lock);
        drivers = G().drivers;
    }
    for (_DIG_DRIVER *d : drivers)
        AIL_close_digital_driver(d);
    stop_streamer();
    bool idle;
    {
        Lock l(G().lock);
        idle = !output_users_locked();   // a PCM stream (Bink movie sound) keeps the device
    }
    if (idle)
        output_close();
    Lock l(G().lock);
    G().started = false;
}

char *AIL_set_redist_directory(char const *dir)
{
    Lock l(G().lock);
    G().redistDir = dir ? dir : "";
    return (char *)G().redistDir.c_str();
}

SINTa AIL_set_preference(U32 number, SINTa value)
{
    Lock l(G().lock);
    if (number == DIG_MIXER_CHANNELS) {
        SINTa old = G().mixerChannelsPref;
        G().mixerChannelsPref = value > 0 ? value : kDefaultMixerChannels;
        return old;
    }
    return 0;
}

// ---- digital drivers ------------------------------------------------------------------------------
HDIGDRIVER AIL_open_digital_driver(U32, S32, S32, U32)
{
    Global &g = G();
    bool offline;
    {
        Lock l(g.lock);
        if (env_offline())
            g.offline = true;
        offline = g.offline;
    }
    if (!offline && !output_open()) {
        report("native sound: no audio output device could be opened%s%s\n", "", "");
        return nullptr;
    }
    _DIG_DRIVER *d = new _DIG_DRIVER();
    {
        Lock l(g.lock);
        d->maxSamples = (int)g.mixerChannelsPref;
        g.drivers.push_back(d);
    }
    start_streamer();
    return d;
}

void AIL_close_digital_driver(HDIGDRIVER dig)
{
    Global &g = G();
    std::vector<std::shared_ptr<_STREAM>> streams;
    bool last, closeOutput;
    {
        Lock l(g.lock);
        auto it = std::find(g.drivers.begin(), g.drivers.end(), dig);
        if (it == g.drivers.end())
            return;
        g.drivers.erase(it);
        streams.swap(dig->streams);
        for (auto &s : streams) {
            s->closed = true;
            s->sample = nullptr;   // deleted with the driver
        }
        last = g.drivers.empty();
        closeOutput = !output_users_locked();   // a PCM stream (Bink movie) may still play
    }
    for (auto &s : streams) {
        std::lock_guard<std::mutex> dl(s->decMutex);
        close_file_decoder(s->dec);
    }
    streams.clear();
    if (last)
        stop_streamer();
    if (closeOutput)
        output_close();
    delete dig;   // no longer reachable from the render callback
}

void AIL_set_digital_master_volume_level(HDIGDRIVER dig, F32 v)
{
    Lock l(G().lock);
    if (driver_valid_locked(dig))
        dig->master = v < 0.0f ? 0.0f : v;
}

F32 AIL_digital_master_volume_level(HDIGDRIVER dig)
{
    Lock l(G().lock);
    return driver_valid_locked(dig) ? dig->master : 0.0f;
}

// AIL_API_set_digital_master_reverb: the bus's software reverb (decay time, predelay, damping)
void AIL_set_digital_master_reverb(HDIGDRIVER dig, S32 bus, F32 decay, F32 predelay, F32 damping)
{
    Lock l(G().lock);
    if (!driver_valid_locked(dig) || bus < 0 || bus >= kMaxBusses)
        return;
    dig->reverb[bus].set_params(decay, predelay, damping);
}

// AIL_API_set_digital_master_reverb_levels: master dry (scales every dry path of the bus) and wet
void AIL_set_digital_master_reverb_levels(HDIGDRIVER dig, S32 bus, F32 dry, F32 wet)
{
    Lock l(G().lock);
    if (!driver_valid_locked(dig) || bus < 0 || bus >= kMaxBusses)
        return;
    dig->reverb[bus].masterDry = dry;
    dig->reverb[bus].masterWet = wet;
    for (auto &r : dig->reverb)                 // SS_update_driver_reverb_state
        r.update_driver_state();
}

S32 AIL_output_filter_driver_property(HDIGDRIVER, C8 const *, void *, void const *, void *)
{
    return 0;   // no output filter (EAX) provider
}

void AIL_set_3D_rolloff_factor(HDIGDRIVER dig, F32 factor)
{
    Lock l(G().lock);
    if (driver_valid_locked(dig))
        dig->listener.rolloff = factor;
}

F32 AIL_3D_rolloff_factor(HDIGDRIVER dig)
{
    Lock l(G().lock);
    return driver_valid_locked(dig) ? dig->listener.rolloff : 0.0f;
}

void AIL_set_listener_3D_position(HDIGDRIVER dig, F32 x, F32 y, F32 z)
{
    Lock l(G().lock);
    if (!driver_valid_locked(dig))
        return;
    dig->listener.pos = { x, y, z };
}

void AIL_set_listener_3D_orientation(HDIGDRIVER dig, F32 xf, F32 yf, F32 zf, F32 xu, F32 yu, F32 zu)
{
    Lock l(G().lock);
    if (!driver_valid_locked(dig))
        return;
    dig->listener.set_orientation(xf, yf, zf, xu, yu, zu);
}

// AIL_API_room_type: the software provider keeps room types (0 after the driver opened), so the
// engine sees EAX-style rooms as supported (CSoundMgr::m_bIsSupportEAX)
S32 AIL_room_type(HDIGDRIVER dig, S32 bus)
{
    Lock l(G().lock);
    if (!driver_valid_locked(dig) || bus < 0 || bus >= kMaxBusses)
        return -1;
    return dig->reverb[bus].roomType;
}

// AIL_API_set_room_type without a voice filter: the room's software reverb (m3d.cpp rooms[])
void AIL_set_room_type(HDIGDRIVER dig, S32 bus, S32 type)
{
    Lock l(G().lock);
    if (!driver_valid_locked(dig) || bus < 0 || bus >= kMaxBusses)
        return;
    dig->reverb[bus].roomType = type;
    if (type < 0 || type >= miles::kRoomCount)
        return;                                 // (Miles would index past its table)
    const miles::RoomParams &room = miles::kRooms[type];
    miles::Reverb &r = dig->reverb[bus];
    r.masterDry = 1.0f;
    r.masterWet = room.level;
    for (auto &x : dig->reverb)
        x.update_driver_state();
    r.set_params(room.time, room.predelay, room.damping);
}

S32 AIL_digital_handle_release(HDIGDRIVER dig)
{
    Lock l(G().lock);
    if (!driver_valid_locked(dig))
        return 0;
    dig->released = true;
    return 1;
}

S32 AIL_digital_handle_reacquire(HDIGDRIVER dig)
{
    Lock l(G().lock);
    if (!driver_valid_locked(dig))
        return 0;
    dig->released = false;
    return 1;
}

// ---- samples -------------------------------------------------------------------------------------
HSAMPLE AIL_allocate_bus(HDIGDRIVER dig)
{
    Lock l(G().lock);
    if (!driver_valid_locked(dig) || dig->bussesAllocated >= kMaxBusses - 1)   // bus 0 always exists
        return nullptr;
    _SAMPLE *s = new_sample_locked(dig, true);
    s->busIndex = ++dig->bussesAllocated;
    return s;
}

HSAMPLE AIL_allocate_sample_handle(HDIGDRIVER dig)
{
    Lock l(G().lock);
    if (!driver_valid_locked(dig))
        return nullptr;
    return new_sample_locked(dig, false);
}

void AIL_release_sample_handle(HSAMPLE S)
{
    Lock l(G().lock);
    if (!S || S->stream)      // a stream's sample belongs to the stream
        return;
    S->status = SMP_FREE;
    S->pcm = PcmSource();
}

static S32 set_sample_image(HSAMPLE S, void const *image, size_t size)
{
    if (!S || S->isBus)
        return 0;
    PcmSource src;
    std::string err;
    bool ok = parse_sound_image(image, size, src, &err);
    Lock l(G().lock);
    S->pcm = ok ? src : PcmSource();
    S->stream = nullptr;
    S->reset_params();
    S->status = SMP_DONE;
    if (!ok)
        report("native sound: sample file: %s%s\n", err.c_str(), "");
    return ok ? 1 : 0;
}

// Miles takes no size here: the image is a RIFF WAVE file whose header gives it.
S32 AIL_set_sample_file(HSAMPLE S, void const *image, S32)
{
    const uint8_t *p = (const uint8_t *)image;
    size_t size = 0;
    if (p && memcmp(p, "RIFF", 4) == 0) {
        uint32_t riff;
        memcpy(&riff, p + 4, 4);
        size = (size_t)riff + 8;
    }
    return set_sample_image(S, image, size);   // size 0 (not RIFF): rejected
}

// Any supported image with an explicit size (WAV, or MP3 data: ".mp3").
S32 AIL_set_named_sample_file(HSAMPLE S, C8 const *, void const *image, U32 size, S32)
{
    return set_sample_image(S, image, size);
}

void AIL_start_sample(HSAMPLE S)
{
    Lock l(G().lock);
    if (!S || S->isBus || S->status == SMP_FREE)
        return;
    if (S->stream) {
        update_sample_reverb_state_locked(S);
        S->status = SMP_PLAYING;
        return;
    }
    if (!S->pcm.valid())
        return;
    S->pos = 0.0;
    S->loopsDone = 0;
    update_sample_reverb_state_locked(S);
    S->status = SMP_PLAYING;
}

void AIL_stop_sample(HSAMPLE S)
{
    Lock l(G().lock);
    if (S && S->status == SMP_PLAYING)
        S->status = SMP_STOPPED;
}

void AIL_resume_sample(HSAMPLE S)
{
    Lock l(G().lock);
    if (!S || S->isBus || (!S->pcm.valid() && !S->stream))
        return;
    if (S->status == SMP_STOPPED) {
        update_sample_reverb_state_locked(S);
        S->status = SMP_PLAYING;
    } else if (S->status == SMP_DONE) {
        if (!S->stream && S->pos >= (double)S->pcm.frames)
            S->pos = 0.0;
        S->loopsDone = 0;
        update_sample_reverb_state_locked(S);
        S->status = SMP_PLAYING;
    }
}

void AIL_end_sample(HSAMPLE S)
{
    Lock l(G().lock);
    if (S && S->status != SMP_FREE) {
        S->status = SMP_DONE;
        S->pos = (double)S->pcm.frames;
    }
}

U32 AIL_sample_status(HSAMPLE S)
{
    Lock l(G().lock);
    return S ? S->status : SMP_FREE;
}

void AIL_set_sample_loop_count(HSAMPLE S, S32 n)
{
    Lock l(G().lock);
    if (!S) return;
    S->loopCount = n < 0 ? 0 : n;
    if (S->stream) S->stream->loopCount = S->loopCount;
}

S32 AIL_sample_loop_count(HSAMPLE S)
{
    Lock l(G().lock);
    if (!S) return 0;
    if (S->loopCount == 0) return -1;     // Miles: -1 = infinite
    return std::max(0, S->loopCount - S->loopsDone);
}

void AIL_set_sample_loop_block(HSAMPLE S, S32 start, S32 end)
{
    Lock l(G().lock);
    if (!S) return;
    S->loopStartByte = start < 0 ? 0 : start;
    S->loopEndByte = end;
}

void AIL_set_sample_playback_rate(HSAMPLE S, S32 rate)
{
    Lock l(G().lock);
    if (!S || rate <= 0) return;
    if (rate != S->playbackRate)
        S->lpChanged = true;                    // the low-pass is relative to the playback rate
    S->playbackRate = rate;
}

S32 AIL_sample_playback_rate(HSAMPLE S)
{
    Lock l(G().lock);
    return S ? S->playbackRate : 0;
}

void AIL_set_sample_bus(HSAMPLE S, S32 bus)
{
    Lock l(G().lock);
    if (S && bus >= 0 && bus < kMaxBusses) S->bus = bus;
}

// AIL_API_set_sample_volume_pan: volume^(10/6), pan law (1-pan)^0.3 / pan^0.3, centre 0.812
void AIL_set_sample_volume_pan(HSAMPLE S, F32 volume, F32 pan)
{
    Lock l(G().lock);
    if (!S) return;
    miles::volume_pan_levels(volume, pan, S->saveVolume, S->leftVolume, S->rightVolume);
    S->savePan = pan;
}

void AIL_sample_volume_pan(HSAMPLE S, F32 *volume, F32 *pan)
{
    Lock l(G().lock);
    if (volume) *volume = S ? miles::reported_volume(S->saveVolume) : 0.0f;
    if (pan) *pan = S ? S->savePan : 0.5f;
}

// AIL_API_set_sample_volume_levels: linear scalars as given (+ the volume/pan they report)
void AIL_set_sample_volume_levels(HSAMPLE S, F32 left, F32 right)
{
    Lock l(G().lock);
    if (!S) return;
    S->leftVolume = left;
    S->rightVolume = right;
    miles::levels_to_volume_pan(left, right, S->saveVolume, S->savePan);
}

void AIL_set_sample_reverb_levels(HSAMPLE S, F32 dry, F32 wet)
{
    Lock l(G().lock);
    if (!S) return;
    S->dryLevel = dry;
    S->wetLevel = wet;
    if (S->status == SMP_PLAYING)
        update_sample_reverb_state_locked(S);
}

// AIL_API_set_sample_low_pass_cut_off: -1 = every source channel; applied at the next mix
void AIL_set_sample_low_pass_cut_off(HSAMPLE S, S32, F32 cut)
{
    Lock l(G().lock);
    if (!S) return;
    S->lpCutoff = cut;
    S->lpChanged = true;
}

void AIL_set_sample_ms_position(HSAMPLE S, S32 ms)
{
    _STREAM *stream;
    {
        Lock l(G().lock);
        stream = S ? S->stream : nullptr;
    }
    if (stream) {
        AIL_set_stream_ms_position(stream, ms);
        return;
    }
    Lock l(G().lock);
    if (!S || !S->pcm.valid()) return;
    int rate = S->playbackRate > 0 ? S->playbackRate : S->pcm.rate;
    double f = (double)(ms < 0 ? 0 : ms) * rate / 1000.0;
    S->pos = f > (double)S->pcm.frames ? (double)S->pcm.frames : f;
}

void AIL_sample_ms_position(HSAMPLE S, S32 *total, S32 *current)
{
    _STREAM *stream;
    {
        Lock l(G().lock);
        stream = S ? S->stream : nullptr;
    }
    if (stream) {
        AIL_stream_ms_position(stream, total, current);
        return;
    }
    Lock l(G().lock);
    int rate = S ? (S->playbackRate > 0 ? S->playbackRate : S->pcm.rate) : 0;
    if (total) *total = (S && S->pcm.valid()) ? ms_of((int64_t)S->pcm.frames, rate) : 0;
    if (current) *current = (S && S->pcm.valid()) ? ms_of((int64_t)S->pos, rate) : 0;
}

void AIL_set_sample_3D_position(HSAMPLE S, F32 x, F32 y, F32 z)
{
    Lock l(G().lock);
    if (!S) return;
    S->is3D = true;            // until the next AIL_set_sample_file (AIL_init_sample)
    S->src3D.pos = { x, y, z };
}

void AIL_sample_3D_position(HSAMPLE S, F32 *x, F32 *y, F32 *z)
{
    Lock l(G().lock);
    if (x) *x = S ? S->src3D.pos.x : 0.0f;
    if (y) *y = S ? S->src3D.pos.y : 0.0f;
    if (z) *z = S ? S->src3D.pos.z : 0.0f;
}

// AIL_API_set_sample_3D_distances: swapped when min > max, otherwise taken as given
void AIL_set_sample_3D_distances(HSAMPLE S, F32 maxDist, F32 minDist, S32 autoWet)
{
    Lock l(G().lock);
    if (!S) return;
    if (minDist > maxDist) { F32 t = minDist; minDist = maxDist; maxDist = t; }
    S->src3D.maxDist = maxDist;
    S->src3D.minDist = minDist;
    S->src3D.autoWetAtten = autoWet;
}

void AIL_sample_3D_distances(HSAMPLE S, F32 *maxDist, F32 *minDist, S32 *autoWet)
{
    Lock l(G().lock);
    if (maxDist) *maxDist = S ? S->src3D.maxDist : 0.0f;
    if (minDist) *minDist = S ? S->src3D.minDist : 0.0f;
    if (autoWet) *autoWet = S ? S->src3D.autoWetAtten : 0;
}

// ---- streams -------------------------------------------------------------------------------------
// native port: in live mode AIL_open_stream opens the file's decoder on a worker thread. On the game's
// thread ExtAudioFile's open (MP3 parsing, the converter, the packet scan for the length) took 30 to
// 170 ms every time the BGM changed (a wave start in Fireteam: a visible hitch). The handle is there
// at once, as with Miles; a missing file still fails here. AIL_start_stream on a stream still opening
// is carried out by the worker as soon as the decoder is ready; the calls that need the file's
// length or position wait for it. Offline renders (tests) open synchronously as before.
namespace {

void start_stream_now(const std::shared_ptr<_STREAM> &st, bool resetPause)
{
    {
        std::lock_guard<std::mutex> dl(st->decMutex);
        if (st->dec)
            decoder_seek(*st->dec, 0);
        Lock l(G().lock);
        st->ring.clear();
        st->decodeLoops = 0;
        st->decodeEof = false;
        st->decodedFrames = 0;
        st->playedFrames = 0;
        st->started = true;
        if (resetPause)
            st->paused = false;
        if (st->sample) {
            st->sample->pos = 0.0;
            st->sample->status = SMP_DONE;   // not mixed until the prefill below is in the ring
        }
    }
    fill_stream(st, (size_t)st->rate / 4);   // a quarter second ready before the voice starts
    {
        Lock l(G().lock);
        if (st->sample && !st->closed && st->started) {
            update_sample_reverb_state_locked(st->sample);
            st->sample->status = st->paused ? SMP_STOPPED : SMP_PLAYING;
        }
    }
    G().streamerCv.notify_all();
}

void open_stream_worker(void *ctx)
{
    std::shared_ptr<_STREAM> st = std::move(*static_cast<std::shared_ptr<_STREAM> *>(ctx));
    delete static_cast<std::shared_ptr<_STREAM> *>(ctx);
    {
        // closed before the worker ran (CBGMManager::IsPlayable opens and closes every BGM file):
        // nothing to open
        Lock l(G().lock);
        if (st->closed) {
            st->opening = false;
            G().streamOpenedCv.notify_all();
            return;
        }
    }
    int ch = 2, rate = 44100;
    int64_t total = 0;
    std::unique_ptr<FileDecoder> dec = open_file_decoder(st->path.c_str(), ch, rate, total);
    if (!dec)
        report("native sound: AIL_open_stream: can't open %s%s\n", st->path.c_str(), " (no decoder)");
    bool start = false;
    {
        std::lock_guard<std::mutex> dl(st->decMutex);
        Lock l(G().lock);
        if (!st->closed && dec) {
            st->dec = std::move(dec);
            st->channels = ch;
            st->rate = rate;
            st->totalFrames = total;
            st->ring.init((size_t)rate * 2, ch);
            if (st->sample)
                st->sample->playbackRate = rate;
        }
        st->opening = false;
        start = !st->closed && st->started && st->dec;
    }
    G().streamOpenedCv.notify_all();
    dec.reset();   // (the decoder of a stream closed meanwhile: released outside the locks)
    if (start)
        start_stream_now(st, false);
}

// the calls that need the decoder's facts (length, rate, position) wait for the worker
void wait_opened(const std::shared_ptr<_STREAM> &st)
{
    std::unique_lock<std::mutex> l(G().lock);
    G().streamOpenedCv.wait(l, [&st] { return !st->opening; });
}

} // namespace

HSTREAM AIL_open_stream(HDIGDRIVER dig, char const *filename, S32)
{
    if (!dig || !filename)
        return nullptr;
    bool offline;
    {
        Lock l(G().lock);
        offline = G().offline;
    }
    auto st = std::make_shared<_STREAM>();
    st->dig = dig;
    st->path = filename;
    if (offline) {
        int ch = 2, rate = 44100;
        int64_t total = 0;
        std::unique_ptr<FileDecoder> dec = open_file_decoder(filename, ch, rate, total);
        if (!dec) {
            report("native sound: AIL_open_stream: can't open %s%s\n", filename, "");
            return nullptr;
        }
        st->dec = std::move(dec);
        st->channels = ch;
        st->rate = rate;
        st->totalFrames = total;
        st->ring.init((size_t)rate * 2, ch);
    } else {
        if (resolve_game_path(filename).empty()) {
            report("native sound: AIL_open_stream: can't open %s%s\n", filename, "");
            return nullptr;
        }
        st->opening = true;
    }
    const int rate = st->rate;
    Lock l(G().lock);
    if (!driver_valid_locked(dig)) {
        close_file_decoder(st->dec);
        return nullptr;
    }
    // the stream's voice comes from the driver's pool (like Miles); beyond the limit it gets
    // its own so that music never fails because effects took all handles
    _SAMPLE *s = new_sample_locked(dig, false);
    if (!s) {
        dig->samples.push_back(std::make_unique<_SAMPLE>());
        s = dig->samples.back().get();
        s->dig = dig;
    }
    s->pcm = PcmSource();
    s->reset_params();
    s->playbackRate = rate;
    s->stream = st.get();
    s->status = SMP_DONE;
    st->sample = s;
    dig->streams.push_back(st);
    if (st->opening)
        dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), new std::shared_ptr<_STREAM>(st),
                         open_stream_worker);
    return st.get();
}

void AIL_close_stream(HSTREAM stream)
{
    std::shared_ptr<_STREAM> st;
    {
        Lock l(G().lock);
        st = find_stream_locked(stream);
        if (!st)
            return;
        st->closed = true;
        auto &v = st->dig->streams;
        v.erase(std::find(v.begin(), v.end(), st));
        if (st->sample) {
            st->sample->stream = nullptr;
            st->sample->status = SMP_FREE;
            st->sample = nullptr;
        }
    }
    std::lock_guard<std::mutex> dl(st->decMutex);
    close_file_decoder(st->dec);
}

void AIL_start_stream(HSTREAM stream)
{
    std::shared_ptr<_STREAM> st;
    {
        Lock l(G().lock);
        st = find_stream_locked(stream);
    }
    if (!st)
        return;
    {
        Lock l(G().lock);
        if (st->opening) {
            // the worker starts it when the decoder is ready (open_stream_worker)
            st->started = true;
            st->paused = false;
            st->playedFrames = 0;
            return;
        }
    }
    start_stream_now(st, true);
}

void AIL_pause_stream(HSTREAM stream, S32 onoff)
{
    Lock l(G().lock);
    std::shared_ptr<_STREAM> st = find_stream_locked(stream);
    if (!st) return;
    st->paused = onoff != 0;
    if (st->sample && st->sample->status != SMP_DONE)
        st->sample->status = st->paused ? SMP_STOPPED : SMP_PLAYING;
}

S32 AIL_stream_status(HSTREAM stream)
{
    Lock l(G().lock);
    std::shared_ptr<_STREAM> st = find_stream_locked(stream);
    if (!st || !st->sample)
        return -1;
    if (st->opening && st->started)   // started, its decoder still opening: playing as far as the game is concerned
        return st->paused ? SMP_STOPPED : SMP_PLAYING;
    return (S32)st->sample->status;
}

HSAMPLE AIL_stream_sample_handle(HSTREAM stream)
{
    Lock l(G().lock);
    std::shared_ptr<_STREAM> st = find_stream_locked(stream);
    return st ? st->sample : nullptr;
}

void AIL_set_stream_loop_count(HSTREAM stream, S32 count)
{
    Lock l(G().lock);
    std::shared_ptr<_STREAM> st = find_stream_locked(stream);
    if (st) st->loopCount = count < 0 ? 0 : count;
}

S32 AIL_stream_loop_count(HSTREAM stream)
{
    std::unique_lock<std::mutex> l(G().lock);
    std::shared_ptr<_STREAM> st = find_stream_locked(stream);
    if (!st) return 0;
    G().streamOpenedCv.wait(l, [&st] { return !st->opening; });   // (the length)
    if (st->loopCount == 0) return -1;
    int64_t passes = st->totalFrames > 0 ? st->playedFrames / st->totalFrames : 0;
    return (S32)std::max<int64_t>(0, st->loopCount - passes);
}

void AIL_stream_ms_position(HSTREAM stream, S32 *total, S32 *current)
{
    std::unique_lock<std::mutex> l(G().lock);
    std::shared_ptr<_STREAM> st = find_stream_locked(stream);
    if (st)
        G().streamOpenedCv.wait(l, [&st] { return !st->opening; });   // (the length and rate)
    if (!st) {
        if (total) *total = 0;
        if (current) *current = 0;
        return;
    }
    if (total) *total = ms_of(st->totalFrames, st->rate);
    int64_t cur = st->totalFrames > 0 ? st->playedFrames % st->totalFrames : st->playedFrames;
    if (st->sample && st->sample->status == SMP_DONE && st->decodeEof)
        cur = st->totalFrames;
    if (current) *current = ms_of(cur, st->rate);
}

void AIL_set_stream_ms_position(HSTREAM stream, S32 ms)
{
    std::shared_ptr<_STREAM> st;
    {
        Lock l(G().lock);
        st = find_stream_locked(stream);
    }
    if (!st)
        return;
    wait_opened(st);
    int64_t frame = (int64_t)(ms < 0 ? 0 : ms) * st->rate / 1000;
    if (st->totalFrames > 0 && frame > st->totalFrames) frame = st->totalFrames;
    std::lock_guard<std::mutex> dl(st->decMutex);
    if (st->dec)
        decoder_seek(*st->dec, frame);
    Lock l(G().lock);
    st->ring.clear();
    st->decodeEof = false;
    st->decodedFrames = frame;
    st->playedFrames = frame + (st->totalFrames > 0 ? (st->playedFrames / st->totalFrames) * st->totalFrames : 0);
    if (st->sample) st->sample->pos = 0.0;
}

// ---- host control (ltmac_sound.h) ------------------------------------------------------------------
int ltmac_sound_set_offline(int enable)
{
    Lock l(G().lock);
    int old = G().offline ? 1 : 0;
    G().offline = enable != 0;
    return old;
}

int ltmac_sound_is_offline(void)
{
    Lock l(G().lock);
    return G().offline ? 1 : 0;
}

int ltmac_sound_render(float *out, int frames)
{
    Global &g = G();
    std::vector<std::shared_ptr<_STREAM>> streams;
    {
        Lock l(g.lock);
        if (!g.offline || !output_users_locked() || frames <= 0)
            return 0;
        streams = snapshot_streams_locked();
    }
    // decode exactly what this block can consume (plus interpolation headroom)
    for (auto &s : streams) {
        size_t want;
        {
            Lock l(g.lock);
            if (!s->sample) continue;
            double step = (double)(s->sample->playbackRate > 0 ? s->sample->playbackRate : s->rate) / kOutRate;
            want = (size_t)(frames * step + s->sample->pos + 4);
        }
        fill_stream(s, want);
    }
    Lock l(g.lock);
    mix_locked(out, frames);
    return frames;
}

void ltmac_sound_get_stats(LTMacSoundStats *out)
{
    if (!out) return;
    Global &g = G();
    Lock l(g.lock);
    LTMacSoundStats st = g.stats;
    st.drivers_open = (int)g.drivers.size();
    st.samples_allocated = 0;
    st.streams_open = 0;
    for (_DIG_DRIVER *d : g.drivers) {
        for (auto &s : d->samples)
            if (s->status != SMP_FREE) ++st.samples_allocated;
        st.streams_open += (int)d->streams.size();
    }
    *out = st;
}

void ltmac_sound_reset_peaks(void)
{
    Lock l(G().lock);
    LTMacSoundStats &st = G().stats;
    st.peak_left = st.peak_right = 0.0f;
    st.sum_sq_left = st.sum_sq_right = 0.0;
    st.frames_since_reset = 0;
}

} // extern "C"
