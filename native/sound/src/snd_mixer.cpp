// snd_mixer.cpp - the software mixer: every playing sample of every open driver, resampled
// (linear interpolation) to 44.1 kHz stereo float, with Miles 9's level model (snd_miles.h).
//
// Per voice and mix, in the order of Miles' SS_stream_to_buffer / MC_mix:
//   1. resample the source to the output rate (loops, loop blocks, stream ring buffers)
//   2. low-pass it (AIL_set_sample_low_pass_cut_off; 2-pole, per source channel, coefficients
//      recomputed when the cut-off or the playback rate changed)
//   3. dry: per output channel scale = 2048 * left/right_volume * master * bus master dry *
//      dry level * 3D channel level, rounded and capped at 2048 (0 dB), ramped from the previous
//      mix's scale over the first 32 samples; mono sources feed both channels, stereo sources keep
//      theirs (also when 3D)
//   4. wet: while the bus's reverb is on, the mono send (L+R for stereo) * 2048-scale of master *
//      bus master wet * save_volume * wet level (* 3D attenuation with auto wet attenuation)
// Then per driver and bus the software reverb adds its output, then the PCM push streams
// (snd_pcm.cpp: Bink movie sound) are added with their own gain, and the sum is clamped like the
// S16 output. Doppler is not simulated (the engine sets no velocities).
#include "snd_internal.h"

#include <math.h>

namespace ltsnd {

namespace {

constexpr int kRampSamples = 32;   // DIG_LEVEL_RAMP_SAMPLES (DEFAULT_DLRS)

// Resamples the next `frames` output frames of a memory voice into dst (L, R per frame; a mono
// source gives L == R). Returns the frames produced: fewer when the data ended.
int fetch_memory(_SAMPLE &s, float *dst, int frames)
{
    const PcmSource &src = s.pcm;
    const double step = (double)(s.playbackRate > 0 ? s.playbackRate : src.rate) / kOutRate;
    const size_t total = src.frames;
    size_t loopStart = s.loop_start_frame(), loopEnd = s.loop_end_frame();
    if (loopEnd <= loopStart) { loopStart = 0; loopEnd = total; }
    for (int f = 0; f < frames; ++f) {
        // loop / end handling
        if (s.pos >= (double)loopEnd && (s.loopCount == 0 || s.loopsDone + 1 < s.loopCount)) {
            s.pos -= (double)(loopEnd - loopStart);
            if (s.pos < loopStart) s.pos = loopStart;
            ++s.loopsDone;
        }
        if (s.pos >= (double)total)
            return f;
        size_t i = (size_t)s.pos;
        float fr = (float)(s.pos - (double)i);
        float l0, r0, l1, r1;
        src.frame(i, l0, r0);
        size_t j = i + 1;
        bool wraps = (j >= loopEnd) && (s.loopCount == 0 || s.loopsDone + 1 < s.loopCount);
        if (wraps) j = loopStart;
        if (j < total) src.frame(j, l1, r1); else { l1 = l0; r1 = r0; }
        dst[2 * f] = l0 + (l1 - l0) * fr;
        dst[2 * f + 1] = r0 + (r1 - r0) * fr;
        s.pos += step;
    }
    return frames;
}

// The same for a stream's voice from its ring buffer. `ended`: the stream played to its end.
int fetch_stream(_SAMPLE &s, _STREAM &st, float *dst, int frames, bool &ended)
{
    ended = false;
    const double step = (double)(s.playbackRate > 0 ? s.playbackRate : st.rate) / kOutRate;
    int f = 0;
    for (; f < frames; ++f) {
        size_t i = (size_t)s.pos;
        float fr = (float)(s.pos - (double)i);
        float l0, r0, l1, r1;
        if (i + 1 < st.ring.count) {
            st.ring.at(i, l0, r0);
            st.ring.at(i + 1, l1, r1);
        } else if (i < st.ring.count && st.decodeEof) {
            st.ring.at(i, l0, r0);
            l1 = l0; r1 = r0;
        } else {
            break;
        }
        dst[2 * f] = l0 + (l1 - l0) * fr;
        dst[2 * f + 1] = r0 + (r1 - r0) * fr;
        s.pos += step;
    }
    size_t used = (size_t)s.pos;
    if (used > st.ring.count) used = st.ring.count;
    st.ring.drop(used);
    s.pos -= (double)used;
    st.playedFrames += (int64_t)used;
    if (f < frames) {
        if (st.decodeEof && st.ring.count <= 1)
            ended = true;                          // played to the end
        else
            ++G().stats.stream_underruns;          // decoder behind: silence for the rest
    }
    return f;
}

// Mixes one voice into out (and its reverb send into send); returns false when it finished.
bool mix_voice(_SAMPLE &s, _DIG_DRIVER &d, float *out, int frames, float *sendBuf, bool &sent)
{
    Global &g = G();
    if (g.scratch.size() < (size_t)frames * 2)
        g.scratch.resize((size_t)frames * 2);
    float *x = g.scratch.data();

    // 1. source
    int n;
    bool alive = true, stereo;
    if (s.stream) {
        if (s.stream->paused)
            return true;
        bool ended;
        n = fetch_stream(s, *s.stream, x, frames, ended);
        alive = !ended;
        stereo = s.stream->channels > 1;
    } else if (s.pcm.valid()) {
        n = fetch_memory(s, x, frames);
        alive = n == frames;
        stereo = s.pcm.channels > 1;
    } else {
        return false;
    }

    // 2. low-pass (SS_stream_to_buffer: extra_lp 96 kHz caps the cut-off at 1)
    if (s.lpChanged) {
        s.lpChanged = false;
        float cut = s.lpCutoff > 1.0f ? 1.0f : s.lpCutoff;
        float rate = (float)(s.playbackRate > 0 ? s.playbackRate : kOutRate);
        s.lp[0].set_cutoff(cut, rate, (float)kOutRate);
        s.lp[1].set_cutoff(cut, rate, (float)kOutRate);
    }
    if (s.lp[0].mode != miles::LowPass::Off || s.lp[1].mode != miles::LowPass::Off) {
        for (int f = 0; f < n; ++f) {
            x[2 * f] = s.lp[0].process(x[2 * f]);
            x[2 * f + 1] = stereo ? s.lp[1].process(x[2 * f + 1]) : x[2 * f];
        }
    }

    // 3. dry levels
    const int bus = s.bus >= 0 && s.bus < kMaxBusses ? s.bus : 0;
    miles::Reverb &rv = d.reverb[bus];
    float lv[2] = { 1.0f, 1.0f }, atten3D = 1.0f;
    if (s.is3D)
        miles::channel_levels_3D(d.listener, s.src3D, lv, atten3D);
    const float dryScale = d.master * rv.masterDry * s.dryLevel;
    int cur[2] = { miles::channel_scale(s.leftVolume * dryScale * lv[0]),
                   miles::channel_scale(s.rightVolume * dryScale * lv[1]) };
    const int prev[2] = { s.scale[0], s.scale[1] };
    s.scale[0] = cur[0];
    s.scale[1] = cur[1];

    // 4. reverb send
    float reverbScale = d.master * rv.masterWet * s.saveVolume * s.wetLevel;
    if (s.is3D && s.src3D.autoWetAtten)
        reverbScale *= atten3D;
    float wet = 0.0f;
    if (rv.on && reverbScale >= 0.0001f) {
        wet = miles::channel_scale(reverbScale) / 2048.0f;
        sent = true;
    }

    const float k = 1.0f / 2048.0f;
    for (int f = 0; f < n; ++f) {
        float gl, gr;
        if (f < kRampSamples && (prev[0] != cur[0] || prev[1] != cur[1])) {
            float t = (float)(f + 1) / kRampSamples;
            gl = (prev[0] + (cur[0] - prev[0]) * t) * k;
            gr = (prev[1] + (cur[1] - prev[1]) * t) * k;
        } else {
            gl = cur[0] * k;
            gr = cur[1] * k;
        }
        float xl = x[2 * f], xr = stereo ? x[2 * f + 1] : xl;
        out[2 * f] += xl * gl;
        out[2 * f + 1] += xr * gr;
        if (wet > 0.0f)
            sendBuf[f] += (stereo ? xl + xr : xl) * wet;
    }
    return alive;
}

} // namespace

void mix_locked(float *out, int frames)
{
    Global &g = G();
    memset(out, 0, sizeof(float) * 2 * (size_t)frames);
    int playing = 0;
    for (_DIG_DRIVER *d : g.drivers) {
        if (d->released)
            continue;
        bool sent[kMaxBusses] = { false, false, false, false };
        bool anyReverb = false;
        for (int b = 0; b < kMaxBusses; ++b) {
            if (g.send[b].size() < (size_t)frames)
                g.send[b].resize((size_t)frames);
            if (d->reverb[b].on) {
                memset(g.send[b].data(), 0, sizeof(float) * (size_t)frames);
                anyReverb = true;
            }
        }
        for (auto &sp : d->samples) {
            _SAMPLE &s = *sp;
            if (s.status != SMP_PLAYING || s.isBus)
                continue;
            const int bus = s.bus >= 0 && s.bus < kMaxBusses ? s.bus : 0;
            if (!mix_voice(s, *d, out, frames, g.send[bus].data(), sent[bus]))
                s.status = SMP_DONE;
            else
                ++playing;
        }
        // the busses' software reverb (do_reverb in SS_copy), after the dry mix
        if (anyReverb)
            for (int b = 0; b < kMaxBusses; ++b)
                d->reverb[b].process(g.send[b].data(), sent[b], out, frames);
    }
    // PCM push streams (Bink movie sound; snd_pcm.cpp): after the Miles voices, no master volume
    mix_pcm_locked(out, frames);
    // clamp (the S16 output) + statistics
    LTMacSoundStats &st = g.stats;
    for (int f = 0; f < frames; ++f) {
        float &l = out[2 * f], &r = out[2 * f + 1];
        bool clip = false;
        if (l > 1.0f) { l = 1.0f; clip = true; } else if (l < -1.0f) { l = -1.0f; clip = true; }
        if (r > 1.0f) { r = 1.0f; clip = true; } else if (r < -1.0f) { r = -1.0f; clip = true; }
        if (clip) ++st.clipped_frames;
        float al = fabsf(l), ar = fabsf(r);
        if (al > st.peak_left) st.peak_left = al;
        if (ar > st.peak_right) st.peak_right = ar;
        st.sum_sq_left += (double)l * l;
        st.sum_sq_right += (double)r * r;
    }
    st.frames_rendered += (uint64_t)frames;
    st.frames_since_reset += (uint64_t)frames;
    st.voices_playing = playing;
}

} // namespace ltsnd
