// snd_miles.cpp - Miles Sound System 9 software-mixer algorithms (see snd_miles.h), ported from the
// MilesSDK sources of the tree. Function and field names follow the originals so the two can be
// read side by side; differences are noted where they are.
#include "snd_miles.h"

#include <math.h>
#include <string.h>

namespace ltsnd {
namespace miles {

namespace {

constexpr float MY_PI = 3.14159265F;      // wavefile.cpp
constexpr float SQRTOF2 = 1.414213562f;
constexpr float MSS_EPSILON = 0.0001F;
constexpr float LP_FP = 8192.0f;          // 13-bit fixed point (LP_SHIFT 13)
constexpr int LP_RAMP = (1 << 4) - 1;     // LP_RAMP_BITS 4: 15 crossfade samples

inline float clamp_s16(float v)           // the S16 clamp of do_low_pass
{
    return v < -1.0f ? -1.0f : (v > 32767.0f / 32768.0f ? 32767.0f / 32768.0f : v);
}

inline float dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(const Vec3 &v) { return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z); }

// RAD_vector_normalize(MSSVECTOR3D *): degenerate vectors become +X
void normalize_vec(Vec3 &v)
{
    float len = length(v);
    if (len < 0.0001F) { v.x = 1.0F; v.y = 0.0F; v.z = 0.0F; }
    else { v.x /= len; v.y /= len; v.z /= len; }
}

// RAD_vector_normalize(F32*, F32*, F32*): degenerate vectors are left alone
void normalize_xyz(float &x, float &y, float &z)
{
    float len = sqrtf(x * x + y * y + z * z);
    if (len > 0.0001F) { x /= len; y /= len; z /= len; }
}

// RAD_vector_cross_product (Miles' operand order: the left-handed cross product)
Vec3 cross_product(const Vec3 &v1, const Vec3 &v2)
{
    Vec3 c;
    c.x = v1.z * v2.y - v1.y * v2.z;
    c.y = v1.x * v2.z - v1.z * v2.x;
    c.z = v1.y * v2.x - v1.x * v2.y;
    return c;
}

inline void check_denorm(float &f)
{
    if (fabsf(f) < 1.0e-30f)
        f = 0.0f;
}

} // namespace

// ================================================================================================
// volume / pan
// ================================================================================================
void volume_pan_levels(float volume, float pan, float &saveVolume, float &left, float &right)
{
    if (!(volume > 0.0f)) volume = 0.0f;           // (Miles: pow of a negative volume is NaN)
    if (!(pan >= 0.0f)) pan = 0.0f;
    if (pan > 1.0f) pan = 1.0f;
    saveVolume = powf(volume, 10.0f / 6.0f);        // 0.5 -> linear scalar for -10 dB
    if (pan == 0.5f) {
        left = saveVolume * kCentrePan;
        right = saveVolume * kCentrePan;
    } else {
        left = saveVolume * powf(1.0f - pan, 0.3f);
        right = saveVolume * powf(pan, 0.3f);
    }
}

void levels_to_volume_pan(float left, float right, float &saveVolume, float &savePan)
{
    if (left > 0.0001f) {
        float ratio = powf(right / left, 10.0f / 3.0f);
        savePan = ratio / (ratio + 1);
        if (savePan < 0.0001f)
            saveVolume = left;
        else
            saveVolume = right * powf(savePan, -0.3f);
    } else if (right > 0.0001f) {
        savePan = 1.0f;
        saveVolume = right;
    } else {
        savePan = 0.5f;
        saveVolume = 0.0f;
    }
}

float reported_volume(float saveVolume)
{
    return saveVolume > 0.0f ? powf(saveVolume, 6.0f / 10.0f) : 0.0f;
}

int channel_scale(float level)
{
    if (!(level > 0.0f))
        return 0;
    float s = 2048.0f * level + 0.5f;
    return s >= 2048.0f ? 2048 : (int)s;
}

// ================================================================================================
// 3D
// ================================================================================================
void Listener3D::set_orientation(float fx, float fy, float fz, float ux, float uy, float uz)
{
    normalize_xyz(fx, fy, fz);
    normalize_xyz(ux, uy, uz);
    face = { fx, fy, fz };
    up = { ux, uy, uz };
    cross = cross_product(face, up);
    normalize_vec(cross);
    update();
}

// SS_set_speaker_configuration for the stereo speaker array of AIL_open_digital_driver
// (mssdig.cpp: SPKR[0] = (-1/sqrt2, 0, 1/sqrt2), SPKR[1] = (1/sqrt2, 0, 1/sqrt2))
void Listener3D::update()
{
    const float RSQRTF = 0.707106781F;
    const Vec3 spk[2] = { { -RSQRTF, 0.0F, RSQRTF }, { RSQRTF, 0.0F, RSQRTF } };
    nReceivers = 0;
    Vec3 V = { 0.0F, 0.0F, 0.0F };
    Vec3 lts[2];
    for (int s = 0; s < 2; ++s) {
        Vec3 P = spk[s];
        float len = length(P);
        P.x /= len; P.y /= len; P.z /= len;
        // rotate into world space: columns cross (+X), up (+Y), face (+Z)
        lts[s].x = P.x * cross.x + P.y * up.x + P.z * face.x;
        lts[s].y = P.x * cross.y + P.y * up.y + P.z * face.y;
        lts[s].z = P.x * cross.z + P.y * up.z + P.z * face.z;
        V.x += lts[s].x; V.y += lts[s].y; V.z += lts[s].z;
        receiver[nReceivers] = lts[s];
        receiverChannel[nReceivers] = s;
        ++nReceivers;
    }
    V.x /= 2.0f; V.y /= 2.0f; V.z /= 2.0f;
    float len = length(V);
    if (len > 0.0001F) {
        V.x = -(V.x / len); V.y = -(V.y / len); V.z = -(V.z / len);
        int i;
        for (i = 0; i < 2; ++i)
            if (dot(lts[i], V) > 0.0F)
                break;
        if (i == 2) {
            receiver[nReceivers] = V;            // virtual speaker (channel -1)
            receiverChannel[nReceivers] = -1;
            ++nReceivers;
        }
    }
}

void channel_levels_3D(const Listener3D &L, const Source3D &S, float levels[2], float &atten3D)
{
    // SS_calculate_3D_attenuation (point source, no graphs, no cone, default falloff callback)
    Vec3 lts = { S.pos.x - L.pos.x, S.pos.y - L.pos.y, S.pos.z - L.pos.z };
    float distance = length(lts);
    normalize_vec(lts);
    if (L.muteAtMax) {
        if (distance > S.maxDist) {
            atten3D = 0.0F;
            levels[0] = levels[1] = 0.0F;
            return;
        }
    } else if (distance > S.maxDist) {
        distance = S.maxDist;
    }
    atten3D = 1.0F;
    float minD = S.minDist < MSS_EPSILON ? MSS_EPSILON : S.minDist;
    if (distance > minD + MSS_EPSILON)                       // SS_default_falloff_function_callback
        atten3D = minD / (minD + (L.rolloff * (distance - minD)));

    // SS_calculate_3D_channel_levels (2 logical channels, spread 0, one source vector)
    float vol = atten3D;
    if (distance <= MSS_EPSILON) {
        levels[0] = levels[1] = vol * sqrtf(1.0F / 2);
        return;
    }
    float contrib[2] = { 0.0F, 0.0F };
    float angle[3];
    float thetaSum = 0.0F;
    for (int i = 0; i < L.nReceivers; ++i) {
        float cosine = dot(L.receiver[i], lts);
        if (cosine > 0.9999F) angle[i] = MY_PI;
        else if (cosine < -0.9999F) angle[i] = 0.0F;
        else angle[i] = MY_PI - acosf(cosine);              // pi = loud, 0 = quiet
        thetaSum += angle[i];
    }
    for (int i = 0; i < L.nReceivers; ++i) {
        float lvl = sqrtf(powf(angle[i], L.falloffPower) / thetaSum);
        if (L.receiverChannel[i] == -1) {
            // the virtual speaker's share is spread over the real ones (so that mono sources
            // straight behind do not drop out)
            for (int j = 0; j < L.nReceivers; ++j)
                if (L.receiverChannel[j] != -1)
                    contrib[L.receiverChannel[j]] += lvl / (L.nReceivers * 2);
            continue;
        }
        contrib[L.receiverChannel[i]] += lvl;
    }
    float comp = sqrtf(L.falloffPower);
    for (int c = 0; c < 2; ++c) {
        float lvl = contrib[c] / comp;
        if (lvl <= 0.0F) lvl = 0.0F;
        else if (lvl >= 1.0F) lvl = 1.0F;
        levels[c] = lvl * vol;
    }
}

// ================================================================================================
// low-pass
// ================================================================================================
// set_lp_info: the current filter becomes the crossfade's "old" one, the new one gets a history
// estimated from the last inputs
void LowPass::set_info(int newA, int newB0, int newB1)
{
    bool wasOn = mode == On;
    oA = A; oB0 = B0; oB1 = B1;
    oY0 = Y0; oY1 = Y1;
    intA = newA;
    A = newA / LP_FP; B0 = newB0 / LP_FP; B1 = newB1 / LP_FP;
    float s1 = (X0 + X1 * 3.0f) * A - B0 * oY0 - B1 * oY1;
    float s0 = (X0 * 3.0f + X1) * A - B0 * s1 - B1 * oY0;
    Y0 = s0;
    Y1 = s1;
    rampType = wasOn ? 1 : 2;               // ramp from the old filter / from no filtering
    ramp = LP_RAMP;
    mode = On;
}

// update_low_pass_coef
void LowPass::set_cutoff(float cutoff, float rateHz, float outRate)
{
    if (ramp > 0) {
        if (ramp != LP_RAMP) {
            // in the middle of a crossfade: queued for its end
            pending = true;
            pendingCutoff = cutoff;
            pendingRate = rateHz;
            pendingOutRate = outRate;
            return;
        }
        // none of the crossfade happened yet: override it
        if (rampType == 2) {                       // clear the "none -> new" blend
            float x0 = X0, x1 = X1;
            reset();
            X0 = x0; X1 = x1;
        } else if (rampType == 1) {                // back to the old filter
            A = oA; B0 = oB0; B1 = oB1;
            intA = (int)lrintf(oA * LP_FP);
            Y0 = oY0; Y1 = oY1;
            calculatedCut = -1.0f;
        }
        ramp = 0;
        if (mode == On)
            rampType = 0;
    }
    if (cutoff < 0.0f || cutoff >= 0.999f) {
        calculatedCut = -1.0F;
        if (mode == On) {                          // ramp the filtering out
            oA = A; oB0 = B0; oB1 = B1;
            rampType = 3;
            ramp = LP_RAMP;
        }
        return;
    }
    // low pass is a function of the playback rate
    float cut = (cutoff * rateHz) / outRate;
    if (cut > 0.98F) cut = 0.98F;                  // (higher values cause feedback artifacts)
    if (cut < 0.0001F) cut = 0.0F;
    if (cut == calculatedCut)
        return;
    calculatedCut = cut;
    if (cut < 0.001F) {                            // so low that everything is filtered
        set_info(0, 0, 0);
        return;
    }
    float C = 1.0F / tanf(MY_PI * cut * 0.5f);
    float Af = LP_FP / (1.0F + (SQRTOF2 * C) + C * C);
    int newA = (int)Af;
    if (newA == 0) {
        set_info(0, 0, 0);
        return;
    }
    Af = (float)newA / LP_FP;                      // back-calculate C from the clamped A
    C = (sqrtf((4.0f / Af) - 2.0f) - SQRTOF2) / 2.0f;
    int newB0 = (int)(2.0F * (1.0F - C * C) * Af * LP_FP);
    int newB1 = (int)((1.0F - (SQRTOF2 * C) + C * C) * Af * LP_FP);
    if (newA != intA)
        set_info(newA, newB0, newB1);
}

// do_low_pass, one sample
float LowPass::process(float in)
{
    if (mode == Off)
        return in;
    if (ramp > 0) {
        float oout;
        if (rampType > 1)
            oout = in;
        else
            oout = clamp_s16((in + X0 + X0 + X1) * oA - oB0 * oY0 - oB1 * oY1);
        float out = clamp_s16((in + X0 + X0 + X1) * A - B0 * Y0 - B1 * Y1);
        X1 = X0; X0 = in;
        Y1 = Y0; Y0 = out;
        oY1 = oY0; oY0 = oout;
        // blend between them (the weights inverted when fading the filter out)
        float res;
        if (rampType == 3)
            res = (oout * (float)((LP_RAMP + 1) - ramp) + out * (float)ramp) / (LP_RAMP + 1);
        else
            res = (out * (float)((LP_RAMP + 1) - ramp) + oout * (float)ramp) / (LP_RAMP + 1);
        if (--ramp == 0) {
            bool p = pending;
            float pc = pendingCutoff, pr = pendingRate, po = pendingOutRate;
            if (rampType == 3)
                reset();                            // faded out: all filter state cleared
            else
                rampType = 0;
            pending = false;
            if (p)
                set_cutoff(pc, pr, po);
        }
        return res;
    }
    float out = clamp_s16((in + X0 + X0 + X1) * A - B0 * Y0 - B1 * Y1);
    X1 = X0; X0 = in;
    Y1 = Y0; Y0 = out;
    return out;
}

// ================================================================================================
// reverb
// ================================================================================================
// m3d.cpp: the "MSS 6 values" table (the one compiled in); level = wet, time = decay (s),
// damping, predelay (s)
const RoomParams kRooms[kRoomCount] = {
    { 0.0F,   1.493F, 0.5F,   0.011F },   // GENERIC
    { 0.25F,  0.1F,   0.1F,   0.002F },   // PADDEDCELL
    { 0.417F, 0.4F,   0.666F, 0.003F },   // ROOM
    { 0.75F,  1.499F, 0.166F, 0.011F },   // BATHROOM
    { 0.208F, 0.478F, 0.1F,   0.004F },   // LIVINGROOM
    { 0.3F,   2.309F, 0.68F,  0.017F },   // STONEROOM
    { 0.403F, 4.279F, 0.5F,   0.03F  },   // AUDITORIUM
    { 0.5F,   3.961F, 0.5F,   0.029F },   // CONCERTHALL
    { 0.5F,   2.886F, 1.304F, 0.022F },   // CAVE
    { 0.361F, 7.284F, 0.332F, 0.03F  },   // ARENA
    { 0.5F,   10.0F,  0.3F,   0.03F  },   // HANGAR
    { 0.153F, 0.259F, 0.55F,  0.03F  },   // CARPETEDHALLWAY
    { 0.361F, 1.493F, 0.50F,  0.011F },   // HALLWAY
    { 0.444F, 2.697F, 0.638F, 0.02F  },   // STONECORRIDOR
    { 0.25F,  1.752F, 0.776F, 0.011F },   // ALLEY
    { 0.111F, 3.145F, 0.472F, 0.088F },   // FOREST
    { 0.111F, 2.767F, 0.224F, 0.011F },   // CITY
    { 0.2F,   0.8F,   0.2F,   0.300F },   // MOUNTAINS
    { 0.55F,  3.00F,  0.55F,  0.043F },   // QUARRY
    { 0.12F,  0.8F,   0.18F,  0.100F },   // PLAIN
    { 0.208F, 1.652F, 1.5F,   0.012F },   // PARKINGLOT
    { 0.652F, 2.886F, 0.25F,  0.021F },   // SEWERPIPE
    { 1.0F,   1.499F, 0.1F,   0.011F },   // UNDERWATER
    { 0.875F, 8.392F, 1.388F, 0.011F },   // DRUGGED
    { 0.139F, 10.00F, 1.5F,   0.011F },   // DIZZY
    { 0.486F, 7.563F, 2.5F,   0.011F },   // PSYCHOTIC
};

namespace {
const float kReverbDelayTimes[6] = { 0.0297F, 0.0371F, 0.0411F, 0.0437F, 0.005F, 0.0017F };
const float kReverbAllPass[2] = { 0.0968535f, 0.032924f };
const int kMaxPredelayMs = 500;            // DIG_MAX_PREDELAY_MS (DEFAULT_MPDMS)
}

void Reverb::allocate(int sampleRate)
{
    rate = sampleRate;
    pre.assign((size_t)((kMaxPredelayMs / 1000.0f) * (float)rate) + 1, 0.0f);
    head = 0;
    delay = 0;
    for (int i = 0; i < 6; ++i) {
        line[i].assign((size_t)(int)((float)rate * kReverbDelayTimes[i]), 0.0f);
        addr[i] = 0;
    }
    X0 = X1 = Y0 = Y1 = 0.0f;
}

void Reverb::set_params(float decayTime, float predelayTime, float dampingValue)
{
    // (Miles clamps the predelay against DIG_MAX_PREDELAY_MS in seconds, i.e. never; the buffer
    // length bounds it below)
    decay = decayTime;
    predelay = predelayTime;
    damping = dampingValue;
    update_driver_state();
    if (pre.empty())
        return;
    // tail (output) is <predelay> behind head (input), in 16-byte steps of the S32 buffer
    long bytes = (((long)(predelayTime * (float)rate)) * 4 + 15) & ~15L;
    long bufBytes = (long)pre.size() * 4;
    if (bytes >= bufBytes)
        bytes = bufBytes - 1;
    if (bytes < 0)
        bytes = 0;
    delay = (size_t)(bytes / 4);
    // calc_constants
    for (int i = 0; i < 4; ++i)
        C[i] = powf(0.001f, kReverbDelayTimes[i] / decayTime);
    C[4] = powf(0.001f, kReverbDelayTimes[4] / kReverbAllPass[0]);
    C[5] = powf(0.001f, kReverbDelayTimes[5] / kReverbAllPass[1]);
    if (dampingValue < 0.0001f) {
        A = B0 = B1 = 0.0f;
    } else {
        float c = 1.0f / tanf(MY_PI * dampingValue * 0.125f);
        A = 1.0f / (1.0f + sqrtf(2.0f) * c + c * c);
        B0 = 2.0f * (1.0f - c * c) * A;
        B1 = (1.0f - sqrtf(2.0F) * c + c * c) * A;
    }
    for (float &c : C)
        check_denorm(c);
    check_denorm(A);
    check_denorm(B0);
    check_denorm(B1);
}

void Reverb::update_driver_state()
{
    if (masterWet > 0.0001f && decay > 0.0001f) {
        sinceSend = 0;
        on = true;
    }
}

void Reverb::process(const float *send, bool hadSend, float *out, int frames)
{
    if (!on || pre.empty())
        return;
    const size_t N = pre.size();
    // the denormal guard of do_reverb, in the mixer's units (Miles: 2 * FLT_EPSILON on samples
    // scaled by 32768 * 2048)
    const float kBias = (1.192092896e-06F * 2.0f) / (32768.0f * 2048.0f);
    float *l0 = line[0].data(), *l1 = line[1].data(), *l2 = line[2].data(), *l3 = line[3].data();
    float *l4 = line[4].data(), *l5 = line[5].data();
    const size_t n0 = line[0].size(), n1 = line[1].size(), n2 = line[2].size(), n3 = line[3].size();
    const size_t n4 = line[4].size(), n5 = line[5].size();
    for (int f = 0; f < frames; ++f) {
        pre[head] = send[f];
        size_t tail = (head + N - delay) % N;
        head = (head + 1) % N;
        float samp = pre[tail] * A;
        check_denorm(samp);
        // input low-pass (damping)
        float lp = samp + X0 + X0 + X1 - B0 * Y0 - B1 * Y1 + kBias;
        check_denorm(lp);
        X1 = X0; X0 = samp;
        Y1 = Y0; Y0 = lp;
        // four combs
        float comb = l0[addr[0]] + l1[addr[1]] + l2[addr[2]] + l3[addr[3]];
        check_denorm(comb);
        l0[addr[0]] = C[0] * l0[addr[0]] + lp;
        l1[addr[1]] = C[1] * l1[addr[1]] + lp;
        l2[addr[2]] = C[2] * l2[addr[2]] + lp;
        l3[addr[3]] = C[3] * l3[addr[3]] + lp;
        check_denorm(l0[addr[0]]); check_denorm(l1[addr[1]]); check_denorm(l2[addr[2]]); check_denorm(l3[addr[3]]);
        if (++addr[0] >= n0) addr[0] = 0;
        if (++addr[1] >= n1) addr[1] = 0;
        if (++addr[2] >= n2) addr[2] = 0;
        if (++addr[3] >= n3) addr[3] = 0;
        // two all-passes
        float U1 = l4[addr[4]];
        float temp = C[4] * U1 + comb;
        l4[addr[4]] = temp;
        U1 -= C[4] * temp;
        float U2 = l5[addr[5]];
        temp = C[5] * U2 + (U1 * 0.25f);
        l5[addr[5]] = temp;
        check_denorm(l4[addr[4]]); check_denorm(l5[addr[5]]);
        if (++addr[4] >= n4) addr[4] = 0;
        if (++addr[5] >= n5) addr[5] = 0;
        float left = U2 - C[5] * temp;
        float right = U2 - C[5] * (C[5] * U2 + (U1 * 0.15f));
        check_denorm(left);
        check_denorm(right);
        // speaker_wet_reverb_response = 1.0
        out[2 * f] += left;
        out[2 * f + 1] += right;
    }
    // reverb_off_time_ms / reverb_duration_ms: off 100 ms after the tail of the last send
    if (hadSend)
        sinceSend = 0;
    else
        sinceSend += frames;
    double durationMs = (double)(int)((decay + predelay) * 1000.0F);
    if ((double)sinceSend * 1000.0 / rate > durationMs + 100.0)
        on = false;
}

} // namespace miles
} // namespace ltsnd
