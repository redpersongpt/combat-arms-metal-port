// sys/mac/sound_null.cpp - the Miles Sound System calls made directly by the engine's sound
// manager (sound/src/soundmgr.cpp, soundinstance.cpp; declared in sys/mac/mss.h), as no-ops.
// AIL_startup succeeds and AIL_open_digital_driver returns NULL, so CSoundMgr runs with sound
// disabled (the same path as a machine without an audio device on Windows).
//
// It also stands in for the rest of native/sound's host API (ltmac_sound.h), which ENGINE_SOUND=null
// builds still link: the PCM push streams the d3d engine's native binkw32 (bink_shim/binkw32.cpp)
// plays the movies' sound through - none opens, so the movies play silently on the wall clock, like
// Bink when its sound output fails to open - and the offline mixer of the tests (not available:
// ltmac_sound_set_offline does not switch it on, ltmac_sound_render produces nothing).
//
// The real backend is native/sound (ENGINE_SOUND=coreaudio, the default; mk/sound.mk).
#include "sys/mac/mss.h"
#include "ltmac_sound.h"

#include <stddef.h>
#include <string.h>

extern "C" {
S32 AIL_startup(void) { return 1; }
void AIL_shutdown(void) {}
char *AIL_set_redist_directory(char const *dir) { return (char *)dir; }
SINTa AIL_set_preference(U32, SINTa value) { return value; }
HDIGDRIVER AIL_open_digital_driver(U32, S32, S32, U32) { return NULL; }
void AIL_close_digital_driver(HDIGDRIVER) {}
void AIL_set_digital_master_volume_level(HDIGDRIVER, F32) {}
F32 AIL_digital_master_volume_level(HDIGDRIVER) { return 1.0f; }
void AIL_set_digital_master_reverb(HDIGDRIVER, S32, F32, F32, F32) {}
void AIL_set_digital_master_reverb_levels(HDIGDRIVER, S32, F32, F32) {}
S32 AIL_output_filter_driver_property(HDIGDRIVER, C8 const *, void *, void const *, void *) { return 0; }
void AIL_set_3D_rolloff_factor(HDIGDRIVER, F32) {}
void AIL_set_listener_3D_position(HDIGDRIVER, F32, F32, F32) {}
void AIL_set_listener_3D_orientation(HDIGDRIVER, F32, F32, F32, F32, F32, F32) {}
S32 AIL_room_type(HDIGDRIVER, S32) { return 0; }
void AIL_set_room_type(HDIGDRIVER, S32, S32) {}
HSAMPLE AIL_allocate_bus(HDIGDRIVER) { return NULL; }
HSAMPLE AIL_allocate_sample_handle(HDIGDRIVER) { return NULL; }
void AIL_release_sample_handle(HSAMPLE) {}
S32 AIL_set_sample_file(HSAMPLE, void const *, S32) { return 0; }
void AIL_start_sample(HSAMPLE) {}
void AIL_stop_sample(HSAMPLE) {}
void AIL_resume_sample(HSAMPLE) {}
U32 AIL_sample_status(HSAMPLE) { return SMP_DONE; }
void AIL_set_sample_loop_count(HSAMPLE, S32) {}
void AIL_set_sample_bus(HSAMPLE, S32) {}
void AIL_set_sample_volume_pan(HSAMPLE, F32, F32) {}
void AIL_sample_volume_pan(HSAMPLE, F32 *volume, F32 *pan)
{
	if (volume) *volume = 0.0f;
	if (pan) *pan = 0.5f;
}
void AIL_set_sample_volume_levels(HSAMPLE, F32, F32) {}
void AIL_set_sample_reverb_levels(HSAMPLE, F32, F32) {}
void AIL_set_sample_low_pass_cut_off(HSAMPLE, S32, F32) {}
void AIL_set_sample_ms_position(HSAMPLE, S32) {}
void AIL_sample_ms_position(HSAMPLE, S32 *total, S32 *current)
{
	if (total) *total = 0;
	if (current) *current = 0;
}
void AIL_set_sample_3D_position(HSAMPLE, F32, F32, F32) {}
void AIL_set_sample_3D_distances(HSAMPLE, F32, F32, S32) {}
HSTREAM AIL_open_stream(HDIGDRIVER, char const *, S32) { return NULL; }
void AIL_close_stream(HSTREAM) {}
void AIL_start_stream(HSTREAM) {}
S32 AIL_stream_status(HSTREAM) { return SMP_DONE; }
HSAMPLE AIL_stream_sample_handle(HSTREAM) { return NULL; }
void AIL_set_stream_loop_count(HSTREAM, S32) {}
void AIL_stream_ms_position(HSTREAM, S32 *total, S32 *current)
{
	if (total) *total = 0;
	if (current) *current = 0;
}
}

// native/sound's host API (ltmac_sound.h): no offline mixer, no statistics, no PCM streams
// (ltmac_pcm_open fails, which the movie player handles)
extern "C" {
int ltmac_sound_set_offline(int) { return 0; }
int ltmac_sound_is_offline(void) { return 0; }
int ltmac_sound_render(float *, int) { return 0; }
void ltmac_sound_get_stats(LTMacSoundStats *stats)
{
	if (stats) memset(stats, 0, sizeof(*stats));
}
void ltmac_sound_reset_peaks(void) {}

LTMacPcmStream *ltmac_pcm_open(int, int, int) { return NULL; }
int ltmac_pcm_write(LTMacPcmStream *, const int16_t *, int) { return 0; }
void ltmac_pcm_end(LTMacPcmStream *) {}
void ltmac_pcm_set_gain(LTMacPcmStream *, float) {}
void ltmac_pcm_pause(LTMacPcmStream *, int) {}
int64_t ltmac_pcm_played(LTMacPcmStream *) { return 0; }
int64_t ltmac_pcm_queued(LTMacPcmStream *) { return 0; }
int ltmac_pcm_finished(LTMacPcmStream *) { return 1; }
uint32_t ltmac_pcm_underruns(LTMacPcmStream *) { return 0; }
int ltmac_pcm_clock_running(void) { return 0; }
void ltmac_pcm_close(LTMacPcmStream *) {}
}
