// test_snd_miles - the native sound backend's Miles 9 level model (sound/src/snd_miles.h) through
// the Miles API, offline (no audio device). Expected values come from the MilesSDK sources
// (wavefile.cpp, m3d.cpp, mssdig.cpp), computed independently here:
//   volume   AIL_set_sample_volume_pan: volume^(10/6), pan (1-pan)^0.3 / pan^0.3, centre 0.812252;
//            AIL_set_sample_volume_levels: linear; the init levels (1, 1) report volume 1.133
//   3D       stereo speakers at +-45 degrees + the virtual rear speaker, falloff power 3:
//            right (0.272387, 1), front 0.961912 both, behind 0.431947 both; falloff
//            min/(min + rolloff*(d-min)); muted beyond max (default 200); listener orientation
//   low-pass the 2-pole filter with 13-bit coefficients: measured attenuation of an 8 kHz tone
//            at cut-off 0.25 against the filter's exact response
//   reverb   AIL_room_type 0 after the driver opened (EAX rooms supported, as with mss32.dll's
//            software provider); HALLWAY: master wet 0.361, first reverb sample predelay (488) +
//            comb (1309) samples after the input, RT60 ~ 1.493 s; wet 0 / GENERIC: no tail;
//            master reverb parameters (decay 0.5 s); master dry level scales the dry path
// usage: test_snd_miles [--wav FILE]   (the whole render as a WAV, for listening)
#include "../../engine/sys/mac/mss.h"
#include "ltmac_sound.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {

int g_fail = 0;
const int kRate = LTMAC_SOUND_RATE;
std::vector<float> g_all;   // everything rendered (--wav)

void Check(const char *name, bool ok, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    printf("CHECK %-14s %s %s\n", name, ok ? "OK  " : "FAIL", buf);
    if (!ok) ++g_fail;
}

void put16(std::vector<uint8_t> &v, uint16_t x) { v.push_back((uint8_t)x); v.push_back((uint8_t)(x >> 8)); }
void put32(std::vector<uint8_t> &v, uint32_t x) { put16(v, (uint16_t)x); put16(v, (uint16_t)(x >> 16)); }

std::vector<uint8_t> wav(int rate, int ch, const std::vector<int16_t> &pcm)
{
    std::vector<uint8_t> v;
    uint32_t bytes = (uint32_t)pcm.size() * 2;
    v.insert(v.end(), { 'R', 'I', 'F', 'F' });
    put32(v, 36 + bytes);
    v.insert(v.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    put32(v, 16); put16(v, 1); put16(v, (uint16_t)ch); put32(v, (uint32_t)rate);
    put32(v, (uint32_t)(rate * ch * 2)); put16(v, (uint16_t)(ch * 2)); put16(v, 16);
    v.insert(v.end(), { 'd', 'a', 't', 'a' });
    put32(v, bytes);
    for (int16_t s : pcm) put16(v, (uint16_t)s);
    return v;
}

std::vector<int16_t> sine(double hz, double seconds, int rate, double amp = 0.5)
{
    std::vector<int16_t> v((size_t)(seconds * rate));
    for (size_t i = 0; i < v.size(); ++i)
        v[i] = (int16_t)lrint(32768.0 * amp * sin(2.0 * M_PI * hz * (double)i / rate));
    return v;
}

std::vector<float> render(double seconds)
{
    std::vector<float> out((size_t)(seconds * kRate) * 2);
    const int block = 512;   // like a CoreAudio buffer
    for (size_t f = 0; f < out.size() / 2; f += block) {
        int n = (int)std::min<size_t>(block, out.size() / 2 - f);
        ltmac_sound_render(out.data() + 2 * f, n);
    }
    g_all.insert(g_all.end(), out.begin(), out.end());
    return out;
}

double rms(const std::vector<float> &x, int ch, size_t from = 0, size_t to = (size_t)-1)
{
    to = std::min(to, x.size() / 2);
    double s = 0;
    for (size_t i = from; i < to; ++i) s += (double)x[2 * i + ch] * x[2 * i + ch];
    return to > from ? sqrt(s / (double)(to - from)) : 0.0;
}

double db(double a, double b) { return 20.0 * log10((a + 1e-15) / (b + 1e-15)); }

const double kSineRms = 0.5 / sqrt(2.0);   // amplitude 0.5

// steady-state RMS of a looping tone after a level change (skips the 32-sample ramp)
void measure(double &l, double &r)
{
    render(0.02);
    std::vector<float> x = render(0.25);
    l = rms(x, 0);
    r = rms(x, 1);
}

// the low-pass's response, from update_low_pass_coef's formulas (13-bit coefficients)
double lp_gain(double cutoff, double rateHz, double outRate, double f)
{
    const double MY_PI = 3.14159265, SQ2 = 1.414213562, FP = 8192.0;
    double cut = cutoff * rateHz / outRate;
    if (cut > 0.98) cut = 0.98;
    double C = 1.0 / tan(MY_PI * cut * 0.5);
    int nA = (int)(float)(FP / (1.0 + SQ2 * C + C * C));
    double A = nA / FP;
    C = (sqrt(4.0 / A - 2.0) - SQ2) / 2.0;
    double B0 = (int)(float)(2.0 * (1.0 - C * C) * A * FP) / FP;
    double B1 = (int)(float)((1.0 - SQ2 * C + C * C) * A * FP) / FP;
    double w = 2.0 * M_PI * f / outRate;
    // H = A (1 + 2 z^-1 + z^-2) / (1 + B0 z^-1 + B1 z^-2)
    double nr = A * (1 + 2 * cos(w) + cos(2 * w)), ni = -A * (2 * sin(w) + sin(2 * w));
    double dr = 1 + B0 * cos(w) + B1 * cos(2 * w), di = -(B0 * sin(w) + B1 * sin(2 * w));
    return sqrt((nr * nr + ni * ni) / (dr * dr + di * di));
}

} // namespace

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    std::string wavPath;
    for (int i = 1; i < argc; ++i)
        if (!strcmp(argv[i], "--wav") && i + 1 < argc) wavPath = argv[++i];

    ltmac_sound_set_offline(1);
    AIL_startup();
    HDIGDRIVER dig = AIL_open_digital_driver(44100, 16, MSS_MC_USE_SYSTEM_CONFIG, 0);
    if (!dig) { printf("test_snd_miles: no driver\n"); return 1; }
    Check("room-type", AIL_room_type(dig, 0) == 0, "AIL_room_type(dig, 0) = %d after opening (software reverb: 0, not -1)",
          (int)AIL_room_type(dig, 0));

    // ---- volume / pan ----------------------------------------------------------------------------
    std::vector<uint8_t> tone = wav(kRate, 1, sine(1000.0, 1.0, kRate));
    HSAMPLE S = AIL_allocate_sample_handle(dig);
    AIL_set_sample_file(S, tone.data(), 0);
    AIL_set_sample_loop_count(S, 0);
    F32 v = 0, p = 0;
    AIL_sample_volume_pan(S, &v, &p);
    Check("init-levels", fabs(v - 1.13283) < 1e-3 && fabs(p - 0.5) < 1e-6,
          "after AIL_set_sample_file: volume %.5f pan %.3f (levels 1/1 -> save_volume 0.5^-0.3, reported ^0.6)", v, p);
    AIL_start_sample(S);
    double l, r;
    measure(l, r);
    Check("init-gain", fabs(db(l, kSineRms)) < 0.05 && fabs(db(r, kSineRms)) < 0.05,
          "levels 1/1: %+.2f / %+.2f dB (expected 0)", db(l, kSineRms), db(r, kSineRms));
    AIL_set_sample_volume_pan(S, 0.5f, 0.5f);
    measure(l, r);
    double want = kSineRms * pow(0.5, 10.0 / 6.0) * 0.812252196;
    Check("volume-pan", fabs(db(l, want)) < 0.1 && fabs(db(r, want)) < 0.1,
          "volume 0.5 pan 0.5: L %.4f R %.4f, expected %.4f (-10 dB * 0.812)", l, r, want);
    AIL_set_sample_volume_pan(S, 1.0f, 0.25f);
    measure(l, r);
    double wl = kSineRms * pow(0.75, 0.3), wr = kSineRms * pow(0.25, 0.3);
    AIL_sample_volume_pan(S, &v, &p);
    Check("pan-law", fabs(db(l, wl)) < 0.1 && fabs(db(r, wr)) < 0.1 && fabs(v - 1.0) < 1e-4 && fabs(p - 0.25) < 1e-6,
          "pan 0.25: L %.4f R %.4f, expected %.4f %.4f ((1-pan)^0.3, pan^0.3); reported %.4f/%.3f", l, r, wl, wr, v, p);
    AIL_set_sample_volume_levels(S, 0.3f, 0.6f);
    measure(l, r);
    Check("volume-levels", fabs(db(l, kSineRms * 0.3)) < 0.1 && fabs(db(r, kSineRms * 0.6)) < 0.1,
          "levels 0.3/0.6: L %.4f R %.4f (linear)", l, r);

    // ---- 3D ----------------------------------------------------------------------------------------
    AIL_set_sample_file(S, tone.data(), 0);
    AIL_set_sample_loop_count(S, 0);
    AIL_set_3D_rolloff_factor(dig, 0.0f);                // CSoundMgr: the engine fades by distance itself
    AIL_set_sample_volume_pan(S, 1.0f, 0.5f);
    AIL_set_sample_3D_position(S, 100.0f, 0.0f, 0.0f);
    AIL_start_sample(S);
    struct Dir { const char *name; float x, y, z; double el, er; } dirs[] = {
        { "right", 100, 0, 0, 0.272387, 1.0 }, { "front", 0, 0, 100, 0.961912, 0.961912 },
        { "left", -100, 0, 0, 1.0, 0.272387 }, { "behind", 0, 0, -100, 0.431947, 0.431947 },
    };
    const double c = kSineRms * 0.812252196;
    bool ok3d = true;
    std::string d3;
    for (const Dir &d : dirs) {
        AIL_set_sample_3D_position(S, d.x, d.y, d.z);
        measure(l, r);
        bool ok = fabs(db(l, c * d.el)) < 0.1 && fabs(db(r, c * d.er)) < 0.1;
        ok3d = ok3d && ok;
        char b[128];
        snprintf(b, sizeof(b), " %s %.3f/%.3f%s", d.name, l / c, r / c, ok ? "" : "(!)");
        d3 += b;
    }
    Check("3D-levels", ok3d, "channel levels / 0.812:%s (Miles: 0.272/1, 0.962/0.962, 1/0.272, 0.432/0.432)", d3.c_str());
    AIL_set_sample_3D_position(S, 0.0f, 0.0f, 300.0f);
    measure(l, r);
    Check("3D-max", l < 1e-6 && r < 1e-6, "300 units away, default max distance 200: muted (%.6f/%.6f)", l, r);
    AIL_set_sample_3D_distances(S, 1000.0f, 10.0f, 1);
    AIL_set_3D_rolloff_factor(dig, 1.0f);
    AIL_set_sample_3D_position(S, 0.0f, 0.0f, 40.0f);
    measure(l, r);
    Check("3D-falloff", fabs(db(l, c * 0.961912 * 0.25)) < 0.1 && fabs(db(r, c * 0.961912 * 0.25)) < 0.1,
          "rolloff 1, min 10, distance 40: %.4f (expected 10/(10+30) = 0.25 of the front level %.4f)", l / (c * 0.961912), 0.25);
    AIL_set_3D_rolloff_factor(dig, 0.0f);
    AIL_set_listener_3D_orientation(dig, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);   // facing +X
    AIL_set_sample_3D_position(S, 100.0f, 0.0f, 0.0f);
    measure(l, r);
    double lr = l / c, rr = r / c;
    AIL_set_sample_3D_position(S, 0.0f, 0.0f, 100.0f);                        // now on the left
    double l2, r2;
    measure(l2, r2);
    Check("3D-orient", fabs(db(lr, 0.961912)) < 0.1 && fabs(db(rr, 0.961912)) < 0.1 && fabs(db(l2 / c, 1.0)) < 0.1 &&
          fabs(db(r2 / c, 0.272387)) < 0.1,
          "listener facing +X: source at +X %.3f/%.3f (front), at +Z %.3f/%.3f (left)", lr, rr, l2 / c, r2 / c);
    AIL_set_listener_3D_orientation(dig, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f);
    AIL_stop_sample(S);

    // ---- low-pass ------------------------------------------------------------------------------------
    std::vector<uint8_t> tone8 = wav(kRate, 1, sine(8000.0, 1.0, kRate));
    struct LpCase { const std::vector<uint8_t> *img; double hz; float cut; } cases[] = {
        { &tone, 1000.0, 0.25f }, { &tone8, 8000.0, 0.25f }, { &tone8, 8000.0, 0.1f }, { &tone8, 8000.0, 1.0f },
    };
    bool okLp = true;
    std::string lps;
    for (const LpCase &k : cases) {
        AIL_set_sample_file(S, k.img->data(), 0);
        AIL_set_sample_loop_count(S, 0);
        AIL_set_sample_low_pass_cut_off(S, -1, k.cut);
        AIL_start_sample(S);
        render(0.05);
        std::vector<float> x = render(0.25);
        double got = db(rms(x, 0), kSineRms);
        double exp = k.cut >= 0.999f ? 0.0 : 20.0 * log10(lp_gain(k.cut, kRate, kRate, k.hz));
        bool ok = fabs(got - exp) < 0.3;
        okLp = okLp && ok;
        char b[128];
        snprintf(b, sizeof(b), " %.0f Hz cut %.2f: %+.2f dB (exp %+.2f)%s;", k.hz, k.cut, got, exp, ok ? "" : "(!)");
        lps += b;
        AIL_stop_sample(S);
    }
    Check("low-pass", okLp, "%s", lps.c_str());

    // ---- reverb ---------------------------------------------------------------------------------------
    // a 20 ms noise burst (amplitude 0.5), then 2 s of the reverb tail
    std::vector<int16_t> burst((size_t)(0.02 * kRate));
    uint32_t seed = 12345;
    for (int16_t &s : burst) { seed = seed * 1664525u + 1013904223u; s = (int16_t)((int32_t)(seed >> 16) - 32768) / 2; }
    burst[0] = 16000;   // a defined first sample: the reverb's first output is ~1e-3 (threshold 3e-4)
    std::vector<uint8_t> burstWav = wav(kRate, 1, burst);
    auto play_burst = [&](float wet) {
        AIL_set_sample_file(S, burstWav.data(), 0);
        AIL_set_sample_reverb_levels(S, 1.0f, wet);
        AIL_start_sample(S);
        return render(2.0);
    };
    auto first_after = [&](const std::vector<float> &x, size_t from, double thr) {
        for (size_t i = from; i < x.size() / 2; ++i)
            if (fabs(x[2 * i]) > thr || fabs(x[2 * i + 1]) > thr) return (long)i;
        return -1L;
    };
    // RT60 from the energy decay (20 ms windows) between -5 and -35 dB below the tail's start
    auto rt60 = [&](const std::vector<float> &x) {
        std::vector<double> t, e;
        for (size_t w = (size_t)(0.06 * kRate); w + 882 <= x.size() / 2; w += 882) {
            double m = rms(x, 0, w, w + 882) + rms(x, 1, w, w + 882);
            t.push_back((double)w / kRate);
            e.push_back(20.0 * log10(m + 1e-12));
        }
        double top = *std::max_element(e.begin(), e.end());
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        int n = 0;
        for (size_t i = 0; i < e.size(); ++i)
            if (e[i] < top - 5 && e[i] > top - 35) { sx += t[i]; sy += e[i]; sxx += t[i] * t[i]; sxy += t[i] * e[i]; ++n; }
        double slope = n > 2 ? (n * sxy - sx * sy) / (n * sxx - sx * sx) : 0.0;
        return slope < 0 ? -60.0 / slope : 0.0;
    };
    AIL_set_room_type(dig, 0, ENVIRONMENT_HALLWAY);
    Check("room-set", AIL_room_type(dig, 0) == ENVIRONMENT_HALLWAY, "AIL_set_room_type(HALLWAY) -> %d",
          (int)AIL_room_type(dig, 0));
    std::vector<float> x = play_burst(1.0f);
    // (Miles keeps the delay lines when a reverb turns off: a later tail may start with the
    // residue of an earlier one, ~1e-5 here)
    long first = first_after(x, burst.size() + 2, 3e-4);
    long expectFirst = 488 + 1309;   // predelay 0.011 s (16-byte steps) + the shortest comb (0.0297 s)
    double t60 = rt60(x);
    double tail = rms(x, 0, (size_t)(0.05 * kRate), (size_t)(0.5 * kRate));
    Check("reverb-hallway", first >= expectFirst - 2 && first <= expectFirst + 2 && t60 > 1.493 * 0.75 && t60 < 1.493 * 1.25 &&
          tail > 1e-3,
          "first reverb sample %ld (expected %ld: predelay + comb), RT60 %.2f s (room 1.493 s), tail RMS %.4f", first, expectFirst,
          t60, tail);
    x = play_burst(0.0f);
    first = first_after(x, burst.size() + 2, 1e-6);
    Check("reverb-dry", first < 0, "wet level 0: nothing after the burst (%ld)", first);
    AIL_set_room_type(dig, 0, ENVIRONMENT_GENERIC);
    render(2.0);                                         // the hallway tail dies out
    x = play_burst(1.0f);
    first = first_after(x, burst.size() + 2, 1e-6);
    Check("reverb-generic", first < 0, "room GENERIC (wet level 0 in the MSS 6 table): no tail (%ld)", first);
    AIL_set_digital_master_reverb(dig, 0, 0.5f, 0.0f, 1.0f);
    AIL_set_digital_master_reverb_levels(dig, 0, 1.0f, 1.0f);
    x = play_burst(1.0f);
    t60 = rt60(x);
    first = first_after(x, burst.size() + 2, 3e-4);
    Check("reverb-params", t60 > 0.5 * 0.75 && t60 < 0.5 * 1.25 && first == 1309,
          "master reverb decay 0.5 s, predelay 0: RT60 %.2f s, first reverb sample %ld (comb 1309)", t60, first);
    AIL_set_digital_master_reverb_levels(dig, 0, 0.5f, 0.0f);
    AIL_set_sample_file(S, tone.data(), 0);
    AIL_set_sample_loop_count(S, 0);
    AIL_start_sample(S);
    measure(l, r);
    Check("master-dry", fabs(db(l, kSineRms * 0.5)) < 0.1 && fabs(db(r, kSineRms * 0.5)) < 0.1,
          "master dry 0.5: %+.2f dB (expected -6.02)", db(l, kSineRms));
    AIL_stop_sample(S);

    AIL_close_digital_driver(dig);
    AIL_shutdown();
    if (!wavPath.empty()) {
        std::vector<int16_t> pcm(g_all.size());
        for (size_t i = 0; i < g_all.size(); ++i)
            pcm[i] = (int16_t)lrintf(std::max(-1.0f, std::min(1.0f, g_all[i])) * 32767.0f);
        std::vector<uint8_t> w = wav(kRate, 2, pcm);
        FILE *f = fopen(wavPath.c_str(), "wb");
        if (f) { fwrite(w.data(), 1, w.size(), f); fclose(f); }
    }
    printf("test_snd_miles: %s (%d failure%s)\n", g_fail ? "FAILED" : "all checks passed", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
