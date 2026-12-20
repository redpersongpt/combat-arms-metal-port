// snd_output.cpp - CoreAudio output: the default output device through the DefaultOutput audio
// unit (AUHAL). The unit's input is our mixer format (44.1 kHz stereo float, interleaved); the
// unit converts to the device's own rate/format and follows default-device changes.
#include "snd_internal.h"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <stdlib.h>
#include <unistd.h>

namespace ltsnd {

namespace {

AudioComponentInstance g_unit = nullptr;

// Development mute: CA_MUTE=1, or the file /tmp/combatarms-mute exists (checked when the output
// opens). Automated test runs use it so they never play through the user's speakers.
bool is_muted()
{
    const char *e = getenv("CA_MUTE");
    if (e && *e) return *e != '0';
    return access("/tmp/combatarms-mute", F_OK) == 0;
}
const bool g_muted = is_muted();

OSStatus render_cb(void *, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *, UInt32, UInt32 frames,
                   AudioBufferList *io)
{
    float *out = (float *)io->mBuffers[0].mData;
    Global &g = G();
    std::lock_guard<std::mutex> l(g.lock);
    if (!output_users_locked()) {
        memset(out, 0, (size_t)frames * 2 * sizeof(float));
        *flags |= kAudioUnitRenderAction_OutputIsSilence;
        return noErr;
    }
    mix_locked(out, (int)frames);
    if (g_muted) { // development: silent output, the mixer keeps running (timing unchanged)
        memset(out, 0, (size_t)frames * 2 * sizeof(float));
        *flags |= kAudioUnitRenderAction_OutputIsSilence;
    }
    return noErr;
}

void query_device(LTMacSoundStats &st)
{
    AudioObjectPropertyAddress a = { kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal,
                                     kAudioObjectPropertyElementMain };
    AudioDeviceID dev = 0;
    UInt32 sz = sizeof(dev);
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &sz, &dev) != noErr || !dev)
        return;
    Float64 rate = 0;
    a.mSelector = kAudioDevicePropertyNominalSampleRate;
    sz = sizeof(rate);
    if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &sz, &rate) == noErr)
        st.device_rate = rate;
    CFStringRef name = nullptr;
    a.mSelector = kAudioObjectPropertyName;
    sz = sizeof(name);
    if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &sz, &name) == noErr && name) {
        CFStringGetCString(name, st.device_name, sizeof(st.device_name), kCFStringEncodingUTF8);
        CFRelease(name);
    }
}

} // namespace

bool output_is_open() { return g_unit != nullptr; }

bool output_open()
{
    if (g_unit)
        return true;
    AudioComponentDescription desc = {};
    desc.componentType = kAudioUnitType_Output;
    desc.componentSubType = kAudioUnitSubType_DefaultOutput;
    desc.componentManufacturer = kAudioUnitManufacturer_Apple;
    AudioComponent comp = AudioComponentFindNext(nullptr, &desc);
    if (!comp)
        return false;
    AudioComponentInstance unit = nullptr;
    if (AudioComponentInstanceNew(comp, &unit) != noErr || !unit)
        return false;
    AudioStreamBasicDescription f = {};
    f.mSampleRate = kOutRate;
    f.mFormatID = kAudioFormatLinearPCM;
    f.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    f.mBitsPerChannel = 32;
    f.mChannelsPerFrame = 2;
    f.mFramesPerPacket = 1;
    f.mBytesPerFrame = f.mBytesPerPacket = 8;
    AURenderCallbackStruct cb = { render_cb, nullptr };
    if (AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof(f)) != noErr ||
        AudioUnitSetProperty(unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof(cb)) != noErr ||
        AudioUnitInitialize(unit) != noErr) {
        AudioComponentInstanceDispose(unit);
        return false;
    }
    if (AudioOutputUnitStart(unit) != noErr) {
        AudioUnitUninitialize(unit);
        AudioComponentInstanceDispose(unit);
        return false;
    }
    g_unit = unit;
    std::lock_guard<std::mutex> l(G().lock);
    G().stats.device_open = 1;
    query_device(G().stats);
    return true;
}

void output_close()
{
    if (!g_unit)
        return;
    // must not hold G().lock: stopping waits for a running render callback
    AudioOutputUnitStop(g_unit);
    AudioUnitUninitialize(g_unit);
    AudioComponentInstanceDispose(g_unit);
    g_unit = nullptr;
    std::lock_guard<std::mutex> l(G().lock);
    G().stats.device_open = 0;
}

} // namespace ltsnd
