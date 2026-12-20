// snd_miles.h - Miles Sound System 9's software-mixer algorithms, ported from the SDK sources in the
// tree (Source/src/CombatArms_UC/CombatArms/MilesSDK/src/sdk; WP-MEDIA phase 2, PLAN_1TO1.md 2.13
// item 4). Engine.exe mixed with this code (mss32.dll, software provider: no voice filter), so the
// native mixer uses the same level model instead of an approximation:
//
//   volume / pan     AIL_set_sample_volume_pan: linear level = volume^(10/6) (0.5 -> -10 dB), pan
//                    law (1-pan)^0.3 / pan^0.3, centre 0.812252196 per side
//                    (wavefile.cpp AIL_API_set_sample_volume_pan / _volume_levels)
//   channel scales   per build-buffer channel: 2048 * level, rounded, at most 2048 (0 dB); ramped
//                    over the first 32 samples of a mix (DIG_LEVEL_RAMP_SAMPLES)
//   3D               stereo speakers at +-45 degrees plus the virtual rear speaker Miles adds,
//                    constant-power pan over reception angles with falloff power 3, default
//                    falloff min/(min + rolloff*(d-min)), mute beyond the max distance
//                    (SS_set_speaker_configuration, SS_calculate_3D_attenuation,
//                    SS_calculate_3D_channel_levels)
//   low-pass         2-pole Butterworth on the resampled source (13-bit fixed-point coefficients),
//                    cut-off = fraction of the sample's Nyquist, 15-sample crossfades
//                    (update_low_pass_coef, do_low_pass)
//   reverb           per bus: mono send, predelay line, input low-pass (damping), 4 combs + 2
//                    all-passes (do_reverb, calc_constants, AIL_allocate_reverb_buffers), the MSS 6
//                    room table of AIL_set_room_type (m3d.cpp)
// Units: the mixer works in floats where Miles used 16-bit samples scaled by 2048; every stage is
// linear in the signal, so the levels are the same.
#ifndef LTMAC_SND_MILES_H
#define LTMAC_SND_MILES_H

#include <stdint.h>

#include <vector>

namespace ltsnd {
namespace miles {

// ---- volume / pan (wavefile.cpp) ------------------------------------------------------------------
constexpr float kCentrePan = 0.812252196f;
// AIL_set_sample_volume_pan: save_volume and the left/right channel scalars
void volume_pan_levels(float volume, float pan, float &saveVolume, float &left, float &right);
// AIL_set_sample_volume_levels: the save_volume/save_pan reported for given linear levels
void levels_to_volume_pan(float left, float right, float &saveVolume, float &savePan);
// AIL_sample_volume_pan's volume (inverse of the 10/6 power)
float reported_volume(float saveVolume);
// channel scale of the build buffers: (S32)(2048 * level + 0.5), at most 2048
int channel_scale(float level);

// ---- 3D (wavefile.cpp, m3d.cpp) --------------------------------------------------------------------
struct Vec3 { float x, y, z; };

struct Listener3D {
    Vec3 pos{0, 0, 0};
    Vec3 face{0, 0, 1};
    Vec3 up{0, 1, 0};
    Vec3 cross{1, 0, 0};
    float rolloff = 1.0f;            // D3D.rolloff_factor
    float falloffPower = 3.0f;       // AIL_set_speaker_configuration(dig, SPKR, 2, 3.0F)
    bool muteAtMax = true;           // DIG_3D_MUTE_AT_MAX (DEFAULT_D3MAM YES)
    // receiver constellation (SS_set_speaker_configuration): the two speakers at +-45 degrees in
    // front plus the virtual speaker behind (channel -1)
    int nReceivers = 0;
    Vec3 receiver[3];
    int receiverChannel[3];          // 0 left, 1 right, -1 virtual
    Listener3D() { update(); }
    // AIL_set_listener_3D_orientation (normalises, cross = Miles' face x up, rebuilds receivers)
    void set_orientation(float fx, float fy, float fz, float ux, float uy, float uz);
    void update();
};

struct Source3D {
    Vec3 pos{0, 0, 0};
    float minDist = 1.0f, maxDist = 200.0f;   // init_sample_3D_state
    int autoWetAtten = 1;
};

// SS_calculate_3D_channel_levels for a stereo output: levels[0..1] (left, right), including the
// distance attenuation; atten3D receives S3D.atten_3D (0 when muted beyond the max distance).
void channel_levels_3D(const Listener3D &L, const Source3D &S, float levels[2], float &atten3D);

// ---- low-pass (wavefile.cpp do_low_pass / update_low_pass_coef) -----------------------------------
struct LowPass {
    // state of one source channel (LOWPASS_INFO)
    enum Mode { Off, On };
    Mode mode = Off;
    int intA = 0x7fff;                    // fixed-point A (0x7fff = unused, as in Miles)
    float A = 0, B0 = 0, B1 = 0;          // current coefficients (the 13-bit fixed-point ones)
    float oA = 0, oB0 = 0, oB1 = 0;       // previous coefficients during a crossfade
    float X0 = 0, X1 = 0, Y0 = 0, Y1 = 0; // history (new filter; X = raw input)
    float oY0 = 0, oY1 = 0;               // history of the previous filter during a crossfade
    int ramp = 0;                         // samples left in the crossfade (15 .. 1)
    int rampType = 0;                     // 1 old->new, 2 none->new, 3 filter->none
    float calculatedCut = -1.0f;
    bool pending = false;                 // a setting made during a crossfade (Miles' queuedA/B)
    float pendingCutoff = 1.0f, pendingRate = 0.0f, pendingOutRate = 0.0f;
    void reset() { *this = LowPass(); }
    // cutoff: AIL_set_sample_low_pass_cut_off (fraction of the sample's Nyquist, >= 0.999 = off);
    // rateHz: the sample's playback rate; outRate: the mixer's rate
    void set_cutoff(float cutoff, float rateHz, float outRate);
    float process(float in);              // one sample (clamped to [-1, 1) like the S16 path)
private:
    void set_info(int newA, int newB0, int newB1);
};

// ---- reverb (wavefile.cpp, m3d.cpp) -----------------------------------------------------------------
struct RoomParams { float level, time, damping, predelay; };
constexpr int kRoomCount = 26;           // EAX_ENVIRONMENT_COUNT
extern const RoomParams kRooms[kRoomCount];

struct Reverb {
    // REVERB_SETTINGS
    int roomType = 0;
    float masterDry = 1.0f, masterWet = 1.0f;
    float decay = 0.0f, predelay = 0.0f, damping = 0.0f;   // reverb_decay_time_s, _predelay_s, damping
    bool on = false;
    int64_t sinceSend = 0;               // frames since the last wet input (reverb_off_time_ms)
    // buffers
    int rate = 0;
    std::vector<float> pre;              // predelay line (reverb_build_buffer)
    size_t head = 0;                     // next input position
    size_t delay = 0;                    // predelay in samples (tail = head - delay)
    std::vector<float> line[6];          // comb 0-3, all-pass 4-5
    size_t addr[6] = {0, 0, 0, 0, 0, 0};
    float C[6] = {0, 0, 0, 0, 0, 0}, A = 0, B0 = 0, B1 = 0;
    float X0 = 0, X1 = 0, Y0 = 0, Y1 = 0;

    // AIL_allocate_reverb_buffers (DIG_MAX_PREDELAY_MS = 500)
    void allocate(int sampleRate);
    // AIL_set_digital_master_reverb (also recomputes the filter constants)
    void set_params(float decayTime, float predelayTime, float dampingValue);
    // SS_update_driver_reverb_state
    void update_driver_state();
    // Feeds `frames` mono send samples and adds the reverb output to the interleaved stereo `out`
    // (do_reverb), then applies the off timer (reverb_duration_ms + 100 ms after the last send).
    void process(const float *send, bool hadSend, float *out, int frames);
};

} // namespace miles
} // namespace ltsnd

#endif
