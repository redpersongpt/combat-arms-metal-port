/*
 * sys/mac/mss.h - shadows sound/src/mss.h (the Miles Sound System 9 SDK header, which has no
 * macOS/arm64 configuration). The engine's sound manager (sound/src/soundmgr.cpp,
 * soundinstance.cpp, soundmgr.h's CBGMManager) calls Miles directly through these functions;
 * EXE_Engine links mss32.lib (iltsound.cpp/ILTSoundSys is not part of the engine build).
 *
 * Implementations:
 *   native/sound (default, ENGINE_SOUND=coreaudio): software mixer on CoreAudio (mk/sound.mk)
 *   sys/mac/sound_null.cpp (ENGINE_SOUND=null): no-ops, sound disabled
 * The second block below (playback rate, loop block, ...) is Miles API the engine does not call
 * today; native/sound implements it, sound_null.cpp does not.
 */
#ifndef MSS_VERSION
#define MSS_VERSION "9.0-macstub"
#define MSS_H

#include <stdint.h>

typedef int8_t   S8;
typedef uint8_t  U8;
typedef int16_t  S16;
typedef uint16_t U16;
typedef int32_t  S32;
typedef uint32_t U32;
typedef int64_t  S64;
typedef uint64_t U64;
typedef float    F32;
typedef double   F64;
typedef uintptr_t UINTa;
typedef intptr_t  SINTa;

#define AILCALL
#define AILCALLBACK
#define AILEXPORT
#define DXDEC extern
#define DXDEF

typedef struct _SAMPLE     *HSAMPLE;
typedef struct _STREAM     *HSTREAM;
typedef struct _DIG_DRIVER *HDIGDRIVER;
typedef UINTa               HPROVIDER;

typedef char C8;

#define SMP_FREE               0x0001
#define SMP_DONE               0x0002
#define SMP_PLAYING            0x0004
#define SMP_STOPPED            0x0008
#define SMP_PLAYINGBUTRELEASED 0x0010

#define MAX_BUSSES             4
#define DIG_MIXER_CHANNELS     3
#define DIG_F_16BITS_MASK      1
#define DIG_F_STEREO_MASK      2
#define DIG_F_ADPCM_MASK       4
#define DIG_F_MONO_8           0
#define DIG_F_MONO_16          (DIG_F_16BITS_MASK)
#define DIG_F_STEREO_8         (DIG_F_STEREO_MASK)
#define DIG_F_STEREO_16        (DIG_F_STEREO_MASK | DIG_F_16BITS_MASK)
#define DIG_F_ADPCM_MONO_16    (DIG_F_ADPCM_MASK | DIG_F_16BITS_MASK)
#define DIG_F_ADPCM_STEREO_16  (DIG_F_ADPCM_MASK | DIG_F_16BITS_MASK | DIG_F_STEREO_MASK)
#define DIG_F_USING_ASI        16

typedef enum { MSS_MC_INVALID = 0, MSS_MC_MONO = 1, MSS_MC_STEREO = 2, MSS_MC_USE_SYSTEM_CONFIG = 0x10 } MSS_MC_SPEC;

#define MSS_EAX_REVERB 12

enum {
    ENVIRONMENT_GENERIC, ENVIRONMENT_PADDEDCELL, ENVIRONMENT_ROOM, ENVIRONMENT_BATHROOM,
    ENVIRONMENT_LIVINGROOM, ENVIRONMENT_STONEROOM, ENVIRONMENT_AUDITORIUM, ENVIRONMENT_CONCERTHALL,
    ENVIRONMENT_CAVE, ENVIRONMENT_ARENA, ENVIRONMENT_HANGAR, ENVIRONMENT_CARPETEDHALLWAY,
    ENVIRONMENT_HALLWAY, ENVIRONMENT_STONECORRIDOR, ENVIRONMENT_ALLEY, ENVIRONMENT_FOREST,
    ENVIRONMENT_CITY, ENVIRONMENT_MOUNTAINS, ENVIRONMENT_QUARRY, ENVIRONMENT_PLAIN,
    ENVIRONMENT_PARKINGLOT, ENVIRONMENT_SEWERPIPE, ENVIRONMENT_UNDERWATER, ENVIRONMENT_DRUGGED,
    ENVIRONMENT_DIZZY, ENVIRONMENT_PSYCHOTIC,
    ENVIRONMENT_COUNT
};

#ifdef __cplusplus
extern "C" {
#endif
S32        AIL_startup(void);
void       AIL_shutdown(void);
char      *AIL_set_redist_directory(char const *dir);
SINTa      AIL_set_preference(U32 number, SINTa value);
HDIGDRIVER AIL_open_digital_driver(U32 frequency, S32 bits, S32 channel, U32 flags);
void       AIL_close_digital_driver(HDIGDRIVER dig);
void       AIL_set_digital_master_volume_level(HDIGDRIVER dig, F32 master_volume);
F32        AIL_digital_master_volume_level(HDIGDRIVER dig);
void       AIL_set_digital_master_reverb(HDIGDRIVER dig, S32 bus_index, F32 reverb_decay_time, F32 reverb_predelay, F32 reverb_damping);
void       AIL_set_digital_master_reverb_levels(HDIGDRIVER dig, S32 bus_index, F32 dry_level, F32 wet_level);
S32        AIL_output_filter_driver_property(HDIGDRIVER dig, C8 const *name, void *before_value, void const *new_value, void *after_value);
void       AIL_set_3D_rolloff_factor(HDIGDRIVER dig, F32 factor);
void       AIL_set_listener_3D_position(HDIGDRIVER dig, F32 X, F32 Y, F32 Z);
void       AIL_set_listener_3D_orientation(HDIGDRIVER dig, F32 X_face, F32 Y_face, F32 Z_face, F32 X_up, F32 Y_up, F32 Z_up);
S32        AIL_room_type(HDIGDRIVER dig, S32 bus_index);
void       AIL_set_room_type(HDIGDRIVER dig, S32 bus_index, S32 room_type);
HSAMPLE    AIL_allocate_bus(HDIGDRIVER dig);
HSAMPLE    AIL_allocate_sample_handle(HDIGDRIVER dig);
void       AIL_release_sample_handle(HSAMPLE S);
S32        AIL_set_sample_file(HSAMPLE S, void const *file_image, S32 block);
void       AIL_start_sample(HSAMPLE S);
void       AIL_stop_sample(HSAMPLE S);
void       AIL_resume_sample(HSAMPLE S);
U32        AIL_sample_status(HSAMPLE S);
void       AIL_set_sample_loop_count(HSAMPLE S, S32 loop_count);
void       AIL_set_sample_bus(HSAMPLE S, S32 bus_index);
void       AIL_set_sample_volume_pan(HSAMPLE S, F32 volume, F32 pan);
void       AIL_sample_volume_pan(HSAMPLE S, F32 *volume, F32 *pan);
void       AIL_set_sample_volume_levels(HSAMPLE S, F32 left_level, F32 right_level);
void       AIL_set_sample_reverb_levels(HSAMPLE S, F32 dry_level, F32 wet_level);
void       AIL_set_sample_low_pass_cut_off(HSAMPLE S, S32 channel, F32 cut_off);
void       AIL_set_sample_ms_position(HSAMPLE S, S32 milliseconds);
void       AIL_sample_ms_position(HSAMPLE S, S32 *total_milliseconds, S32 *current_milliseconds);
void       AIL_set_sample_3D_position(HSAMPLE obj, F32 X, F32 Y, F32 Z);
void       AIL_set_sample_3D_distances(HSAMPLE S, F32 max_dist, F32 min_dist, S32 auto_3D_wet_atten);
HSTREAM    AIL_open_stream(HDIGDRIVER dig, char const *filename, S32 stream_mem);
void       AIL_close_stream(HSTREAM stream);
void       AIL_start_stream(HSTREAM stream);
S32        AIL_stream_status(HSTREAM stream);
HSAMPLE    AIL_stream_sample_handle(HSTREAM stream);
void       AIL_set_stream_loop_count(HSTREAM stream, S32 count);
void       AIL_stream_ms_position(HSTREAM S, S32 *total_milliseconds, S32 *current_milliseconds);

/* not called by the engine (native/sound only) */
void       AIL_end_sample(HSAMPLE S);
S32        AIL_set_named_sample_file(HSAMPLE S, C8 const *file_type_suffix, void const *file_image, U32 file_size, S32 block);
S32        AIL_sample_loop_count(HSAMPLE S);
void       AIL_set_sample_loop_block(HSAMPLE S, S32 loop_start_offset, S32 loop_end_offset);
void       AIL_set_sample_playback_rate(HSAMPLE S, S32 playback_rate);
S32        AIL_sample_playback_rate(HSAMPLE S);
void       AIL_sample_3D_position(HSAMPLE S, F32 *X, F32 *Y, F32 *Z);
void       AIL_sample_3D_distances(HSAMPLE S, F32 *max_dist, F32 *min_dist, S32 *auto_3D_wet_atten);
F32        AIL_3D_rolloff_factor(HDIGDRIVER dig);
void       AIL_pause_stream(HSTREAM stream, S32 onoff);
S32        AIL_stream_loop_count(HSTREAM stream);
void       AIL_set_stream_ms_position(HSTREAM S, S32 milliseconds);
S32        AIL_digital_handle_release(HDIGDRIVER dig);
S32        AIL_digital_handle_reacquire(HDIGDRIVER dig);
#ifdef __cplusplus
}
#endif

#endif /* MSS_VERSION */
