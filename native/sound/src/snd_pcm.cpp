// snd_pcm.cpp - PCM push streams (ltmac_sound.h: ltmac_pcm_*): sound produced outside Miles, i.e.
// the soundtrack of Bink movies (engine/sys/mac/bink_shim, WP-MEDIA). On Windows Bink played it in
// its own DirectSound buffer next to Miles; here it is one more input of the same mixer.
//
//   - the producer appends interleaved 16-bit PCM at the stream's rate; the mixer resamples it
//     (linear interpolation, like the Miles voices) to 44.1 kHz and adds it after the voices;
//   - gain: the stream's own (Bink's volume / 32768), ramped across a mix block; no Miles master
//     volume (a separate DirectSound buffer on Windows);
//   - clock: `played` counts the source frames the mixer has consumed - what the movie player
//     syncs its pictures to (Bink follows its sound track the same way);
//   - lifetime: a stream keeps the output device open, also when no Miles driver is open (sound
//     switched off in the options closes CSoundMgr's drivers; Bink never depended on Miles).
#include "snd_internal.h"

#include <stdio.h>
#include <stdlib.h>

#include <algorithm>

namespace ltsnd {

namespace {

typedef std::lock_guard<std::mutex> Lock;

bool valid_locked(const LTMacPcmStream *s)
{
    const std::vector<LTMacPcmStream *> &v = G().pcm;
    return s && std::find(v.begin(), v.end(), s) != v.end();
}

inline void frame_at(const LTMacPcmStream &s, size_t i, float &l, float &r)
{
    const int16_t *p = &s.buf[(s.rd + i) * (size_t)s.channels];
    l = p[0] * (1.0f / 32768.0f);
    r = s.channels > 1 ? p[1] * (1.0f / 32768.0f) : l;
}

// Mixes one stream into acc; consumes what it played.
void mix_one(LTMacPcmStream &s, float *acc, int frames)
{
    if (!s.gainInit) {
        s.lastGain = s.gain;
        s.gainInit = true;
    }
    if (s.paused)
        return;
    const double step = (double)s.rate / kOutRate;
    const float g0 = s.lastGain, g1 = s.gain;
    const float inv = 1.0f / frames;
    const size_t avail = s.queued();
    int f = 0;
    for (; f < frames; ++f) {
        size_t i = (size_t)s.pos;
        float fr = (float)(s.pos - (double)i);
        float l0, r0, l1, r1;
        if (i + 1 < avail) {
            frame_at(s, i, l0, r0);
            frame_at(s, i + 1, l1, r1);
        } else if (i < avail && s.ended) {
            frame_at(s, i, l0, r0);
            l1 = l0; r1 = r0;
        } else {
            break;
        }
        float g = g0 + (g1 - g0) * ((f + 1) * inv);
        acc[2 * f] += (l0 + (l1 - l0) * fr) * g;
        acc[2 * f + 1] += (r0 + (r1 - r0) * fr) * g;
        s.pos += step;
    }
    s.lastGain = g1;
    size_t used = (size_t)s.pos;
    if (used > avail) used = avail;
    s.rd += used;
    s.pos -= (double)used;
    s.played += (int64_t)used;
    if (f < frames && !s.ended)
        ++s.underruns;                         // producer behind: silence for the rest of the block
    // drop what has been played once it is a large part of the buffer
    size_t ch = (size_t)s.channels;
    if (s.rd > 16384 && s.rd * 2 > s.buf.size() / ch) {
        s.buf.erase(s.buf.begin(), s.buf.begin() + (ptrdiff_t)(s.rd * ch));
        s.rd = 0;
    }
}

} // namespace

void mix_pcm_locked(float *acc, int frames)
{
    for (LTMacPcmStream *s : G().pcm)
        mix_one(*s, acc, frames);
}

} // namespace ltsnd

using namespace ltsnd;

extern "C" {

LTMacPcmStream *ltmac_pcm_open(int rate, int channels, int paused)
{
    if (rate < 8000 || rate > 192000 || (channels != 1 && channels != 2))
        return nullptr;
    Global &g = G();
    bool offline;
    {
        Lock l(g.lock);
        const char *e = getenv("LTMAC_SOUND_OFFLINE");
        if (e && *e && *e != '0')
            g.offline = true;
        offline = g.offline;
    }
    if (!offline && !output_open())
        fprintf(stderr, "native sound: no audio output device for a PCM stream (it will not advance)\n");
    LTMacPcmStream *s = new LTMacPcmStream();
    s->rate = rate;
    s->channels = channels;
    s->paused = paused != 0;
    Lock l(g.lock);
    g.pcm.push_back(s);
    return s;
}

int ltmac_pcm_write(LTMacPcmStream *s, const int16_t *pcm, int frames)
{
    if (!pcm || frames <= 0)
        return 0;
    Lock l(G().lock);
    if (!valid_locked(s) || s->ended)
        return 0;
    s->buf.insert(s->buf.end(), pcm, pcm + (size_t)frames * (size_t)s->channels);
    return frames;
}

void ltmac_pcm_end(LTMacPcmStream *s)
{
    Lock l(G().lock);
    if (valid_locked(s))
        s->ended = true;
}

void ltmac_pcm_set_gain(LTMacPcmStream *s, float gain)
{
    Lock l(G().lock);
    if (valid_locked(s))
        s->gain = gain < 0.0f ? 0.0f : gain;
}

void ltmac_pcm_pause(LTMacPcmStream *s, int paused)
{
    Lock l(G().lock);
    if (valid_locked(s))
        s->paused = paused != 0;
}

int64_t ltmac_pcm_played(LTMacPcmStream *s)
{
    Lock l(G().lock);
    return valid_locked(s) ? s->played : 0;
}

int64_t ltmac_pcm_queued(LTMacPcmStream *s)
{
    Lock l(G().lock);
    return valid_locked(s) ? (int64_t)s->queued() : 0;
}

int ltmac_pcm_finished(LTMacPcmStream *s)
{
    Lock l(G().lock);
    return valid_locked(s) && s->ended && s->queued() == 0 ? 1 : 0;
}

uint32_t ltmac_pcm_underruns(LTMacPcmStream *s)
{
    Lock l(G().lock);
    return valid_locked(s) ? s->underruns : 0;
}

int ltmac_pcm_clock_running(void)
{
    {
        Lock l(G().lock);
        if (G().offline)
            return 1;
    }
    return output_is_open() ? 1 : 0;
}

void ltmac_pcm_close(LTMacPcmStream *s)
{
    Global &g = G();
    bool closeOutput;
    {
        Lock l(g.lock);
        auto it = std::find(g.pcm.begin(), g.pcm.end(), s);
        if (it == g.pcm.end())
            return;
        g.pcm.erase(it);
        closeOutput = !output_users_locked() && !g.offline;
    }
    delete s;   // no longer reachable from the render callback
    if (closeOutput)
        output_close();
}

} // extern "C"
