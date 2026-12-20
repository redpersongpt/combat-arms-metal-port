# mk/sound.mk - native sound and video (WP-MEDIA): the Miles Sound System API that the engine's
# sound manager calls (engine/sys/mac/mss.h) implemented on a software mixer + CoreAudio
# (native/sound), the sound test (`make sound-test`), and the Bink videos (decision K5): the
# native binkw32 on AVFoundation (engine/sys/mac/bink_shim), the movie converter
# (`make movie-encode`, package/transcode_movies.sh) and the movie test (`make movie-test`).
#
# Included by the Makefile BEFORE mk/engine.mk, which picks up:
#   SOUND_SYSMAC_EXCLUDE  engine/sys/mac sources replaced by the backend (sound_null.cpp)
#   SOUND_DEPS/SOUND_LINK what the engine executables link
#   VIDEO_*               the video files of the d3d engine (see "video" below)
#
#   ENGINE_SOUND=coreaudio (default)  native/sound -> build/lib/libltsound.a
#   ENGINE_SOUND=null                 engine/sys/mac/sound_null.cpp (no-op Miles, sound disabled)
#
#   make sound-test            offline render + analysis, then live playback on the default device
#   make sound-test-offline    offline render + analysis only (no audio device needed)
#   make sound-unit-test       the Miles 9 level model alone (test_snd_miles, offline)

ENGINE_SOUND ?= coreaudio
SOUND_DIR := sound

ltsound_SRCS := $(sort $(wildcard $(SOUND_DIR)/src/*.cpp))
ltsound_OBJS := $(patsubst %.cpp,$(OBJDIR)/%.o,$(ltsound_SRCS))
SOUND_LIB := $(LIBDIR)/libltsound.a

# Own flags (like d3d9metal): plain C++17 against the macOS SDK, no ltcompat.h force-include
# (AudioToolbox/CoreFoundation types would clash with the Win32 shims).
SOUND_CXXFLAGS = $(ARCH) $(OPT) -std=c++17 -Wall -Wextra -Wno-unused-parameter \
                 -Werror=pointer-to-int-cast -Werror=void-pointer-to-int-cast -Werror=int-to-pointer-cast \
                 -I$(SOUND_DIR)/include $(DEPFLAGS)
SOUND_FRAMEWORKS := -framework AudioToolbox -framework CoreAudio -framework CoreFoundation

$(OBJDIR)/$(SOUND_DIR)/%.o: $(SOUND_DIR)/%.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX     $(SOUND_DIR)/$*.cpp"
	@$(CXX) $(SOUND_CXXFLAGS) -c $< -o $@

$(SOUND_LIB): $(ltsound_OBJS)
	@mkdir -p $(dir $@)
	@echo "  AR      libltsound.a"
	@rm -f $@ && $(AR) rcs $@ $^

ltsound: $(SOUND_LIB)
.PHONY: ltsound
ALL_OBJS += $(ltsound_OBJS)

ifeq ($(ENGINE_SOUND),coreaudio)
SOUND_SYSMAC_EXCLUDE := engine/sys/mac/sound_null.cpp
SOUND_DEPS := $(SOUND_LIB)
SOUND_LINK := $(SOUND_LIB) $(SOUND_FRAMEWORKS)
else ifeq ($(ENGINE_SOUND),null)
SOUND_SYSMAC_EXCLUDE :=
SOUND_DEPS :=
SOUND_LINK :=
else
$(error ENGINE_SOUND must be coreaudio or null)
endif

# sound_null.cpp also defines native/sound's PCM stream API (ltmac_sound.h) as no-ops: the d3d
# engine's binkw32 plays the movie sound through it (mk/engine.mk applies this include path)
SOUND_NULL_INC := -I$(SOUND_DIR)/include

# libeng_sysmac.a must not keep sound_null.o (or miss it) after ENGINE_SOUND changes: the archive
# is not rebuilt when a member is merely dropped from its prerequisites, so drop it here.
SOUND_STAMP := $(BUILD)/.sound-backend
ifneq ($(shell cat $(SOUND_STAMP) 2>/dev/null),$(ENGINE_SOUND))
$(shell mkdir -p $(BUILD) && rm -f $(LIBDIR)/libeng_sysmac.a $(LIBDIR)/d3d/libeng_sysmac.a && echo $(ENGINE_SOUND) > $(SOUND_STAMP))
endif

# ---- test_snd_miles: the Miles 9 level model (sound/src/snd_miles.h) through the Miles API ---------------
# Offline, no engine: volume/pan law, 3D speaker levels and falloff, low-pass response, software
# reverb (room types, predelay, RT60, master levels). Runs first in sound-test(-offline).
SOUND_UNIT_OBJ := $(OBJDIR)/$(SOUND_DIR)/tests/test_snd_miles.o
ALL_OBJS += $(SOUND_UNIT_OBJ)
$(BINDIR)/test_snd_miles: $(SOUND_UNIT_OBJ) $(SOUND_LIB) $(LIBDIR)/libltcompat.a
	@mkdir -p $(dir $@)
	@echo "  LD      test_snd_miles"
	@$(CXX) $(ARCH) -o $@ $(SOUND_UNIT_OBJ) $(SOUND_LIB) $(LIBDIR)/libltcompat.a $(SOUND_FRAMEWORKS)
RUN_SOUND_UNIT_TEST = out=$(BUILD)/sound-unit-test.log; \
	$(BINDIR)/test_snd_miles > $$out 2>&1 || status=$$?; \
	grep -E '^(CHECK|test_snd_miles)' $$out || true; \
	if [ -n "$$status" ]; then echo "sound unit test: FAILED (exit $$status, full log in $$out)"; exit 1; fi
sound-unit-test: $(BINDIR)/test_snd_miles
	@set -e; $(RUN_SOUND_UNIT_TEST); echo "SOUND UNIT TEST PASSED"
.PHONY: sound-unit-test

# ---- ca_sound_test (headless engine + sound) -------------------------------------------------------
# Built in the null-renderer variant, linked like ca_engine_headless (LINKED_ENGINE_* come from
# mk/engine.mk, read later: secondary expansion, enabled in mk/rules.mk).
SOUND_TEST_WAV  ?= $(abspath $(BUILD))/sound-test.wav
SOUND_TEST_ARGS ?=
# (same default as mk/engine.mk, which is read after this file)
ENGINE_RENDERER ?= null
ifeq ($(ENGINE_RENDERER)$(ENGINE_SOUND),nullcoreaudio)
# compiled by mk/engine.mk's rule for engine/*.cpp (null variant: build/obj/engmac)
SOUND_TEST_OBJ := $(OBJDIR)/engmac/engine/tools/ca_sound_test.o
ALL_OBJS += $(SOUND_TEST_OBJ)

$(BINDIR)/ca_sound_test: $(SOUND_TEST_OBJ) $$(LINKED_ENGINE_DEPS)
	@mkdir -p $(dir $@)
	@echo "  LD      ca_sound_test"
	@$(CXX) $(LDFLAGS) -o $@ $(SOUND_TEST_OBJ) $(LINKED_ENGINE_LINK)

sound-test-offline: $(BINDIR)/ca_sound_test $(BINDIR)/test_snd_miles
	@set -e; $(RUN_SOUND_UNIT_TEST); \
	out=$(BUILD)/sound-test-offline.log; \
	CA_GAME_ROOT="$(CA_GAME_ROOT)" $(BINDIR)/ca_sound_test --offline --wav "$(SOUND_TEST_WAV)" $(SOUND_TEST_ARGS) > $$out 2>&1 || status=$$?; \
	grep -E '^(CHECK|ca_sound_test|  )' $$out || true; \
	if [ -n "$$status" ]; then echo "sound-test (offline): FAILED (exit $$status, full log in $$out)"; exit 1; fi; \
	echo "SOUND TEST (offline) PASSED (render: $(SOUND_TEST_WAV))"

sound-test: sound-test-offline
	@set -e; out=$(BUILD)/sound-test-live.log; \
	CA_GAME_ROOT="$(CA_GAME_ROOT)" $(BINDIR)/ca_sound_test --live $(SOUND_TEST_ARGS) > $$out 2>&1 || status=$$?; \
	grep -E '^(CHECK|ca_sound_test|  )' $$out || true; \
	if [ -n "$$status" ]; then echo "sound-test (live): FAILED (exit $$status, full log in $$out)"; exit 1; fi; \
	echo "SOUND TEST (live) PASSED"
else
sound-test sound-test-offline:
	@$(MAKE) --no-print-directory ENGINE_RENDERER=null ENGINE_SOUND=coreaudio $@
endif
.PHONY: sound-test sound-test-offline

# ---- video (decision K5, B27) ------------------------------------------------------------------------
# ENGINE_RENDERER=d3d (mk/engine.mk): the engine's own kernel/src/sys/win/videomgr.cpp and
# binkvideomgrimpl.cpp are compiled unchanged (CreateVideoMgr("BINK") -> BinkVideoMgr) on the native
# binkw32: engine/sys/mac/bink_shim/binkw32.cpp (RAD's Bink 1.5 API, the decorated exports) +
# bink_decoder.cpp (the native Bink 1 decoder: Game/MOVIES/X.bik played directly, video and Bink
# audio; standalone C++ on Accelerate, its own flags in mk/engine.mk) + movie_mac.mm (fallback: a
# converted X.mov through AVFoundation, when there is no Bink 1 file). binkw32_mac.h is
# force-included into binkvideomgrimpl.cpp (LoadLibrary("Binkw32.dll") -> this executable; __NT__
# for RAD's radbase.h). The headless engine keeps engine/sys/mac/video_null.cpp (no device).
VIDEO_KERNEL_SRCS    := videomgr.cpp binkvideomgrimpl.cpp
VIDEO_SYSMAC_SRCS    := engine/sys/mac/bink_shim/binkw32.cpp engine/sys/mac/bink_shim/bink_decoder.cpp \
                        engine/sys/mac/bink_shim/movie_mac.mm
VIDEO_SYSMAC_EXCLUDE := engine/sys/mac/video_null.cpp
VIDEO_FRAMEWORKS     := -framework AVFoundation -framework CoreMedia -framework CoreVideo -framework Accelerate
# per-file flags (applied in mk/engine.mk): RAD's headers with their Win32 branch (__NT__); the shim
# itself without __declspec(dllimport) (__RADINEXE__) and with native/sound's API
VIDEO_BINKMGR_INC    := -Iengine/sys/mac/bink_shim
VIDEO_BINKMGR_CFLAGS := -include engine/sys/mac/bink_shim/binkw32_mac.h
VIDEO_SHIM_INC       := -Iengine/sys/mac/bink_shim -I$(SOUND_DIR)/include
VIDEO_SHIM_CFLAGS    := -D__NT__ -D__RADINEXE__

# make movie-encode: build/bin/ca_movie_encode (packaging tool: I420 + PCM -> .mov with the Bink
# header's size/frames/rate; package/transcode_movies.sh feeds it ffmpeg's decoding of the .bik).
# Standalone (no engine, no compat): its own objects in build/obj/media.
MEDIA_OBJDIR := $(OBJDIR)/media
MEDIA_FRAMEWORKS := $(VIDEO_FRAMEWORKS) -framework Foundation
MEDIA_CXXFLAGS = $(ARCH) $(OPT) -std=gnu++17 -Wall -Wextra -Wno-unused-parameter $(DEPFLAGS)
MOVIE_ENCODE_OBJS := $(MEDIA_OBJDIR)/ca_movie_encode.o $(MEDIA_OBJDIR)/movie_mac.o
ALL_OBJS += $(MOVIE_ENCODE_OBJS)

$(MEDIA_OBJDIR)/movie_mac.o: engine/sys/mac/bink_shim/movie_mac.mm
	@mkdir -p $(dir $@)
	@echo "  OBJCXX  engine/sys/mac/bink_shim/movie_mac.mm (media)"
	@$(CXX) $(MEDIA_CXXFLAGS) -fobjc-arc -c $< -o $@

$(MEDIA_OBJDIR)/ca_movie_encode.o: engine/tools/ca_movie_encode.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX     engine/tools/ca_movie_encode.cpp"
	@$(CXX) $(MEDIA_CXXFLAGS) -c $< -o $@

$(BINDIR)/ca_movie_encode: $(MOVIE_ENCODE_OBJS)
	@mkdir -p $(dir $@)
	@echo "  LD      ca_movie_encode"
	@$(CXX) $(ARCH) -o $@ $^ $(MEDIA_FRAMEWORKS)

movie-encode: $(BINDIR)/ca_movie_encode
.PHONY: movie-encode

# make bink-test: build/bin/ca_bink_test (engine/tools/ca_bink_test.cpp) - the native Bink 1 decoder
# on every Game/MOVIES/*.bik of $(CA_GAME_ROOT): header, every frame decoded in order (no error, time
# per frame), random access = sequential, plane sizes, the sound's length vs the packets' announced
# sizes and the video's length; first/middle/last frame as PNG in $(BINK_TEST_DIR)/png.
# Standalone (no engine, no compat), objects in build/obj/media.
BINK_TEST_DIR ?= $(abspath $(BUILD))/bink-test
BINK_TEST_OBJS := $(MEDIA_OBJDIR)/ca_bink_test.o $(MEDIA_OBJDIR)/bink_decoder.o
ALL_OBJS += $(BINK_TEST_OBJS)

$(MEDIA_OBJDIR)/bink_decoder.o: engine/sys/mac/bink_shim/bink_decoder.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX     engine/sys/mac/bink_shim/bink_decoder.cpp (media)"
	@$(CXX) $(MEDIA_CXXFLAGS) -c $< -o $@

$(MEDIA_OBJDIR)/ca_bink_test.o: engine/tools/ca_bink_test.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX     engine/tools/ca_bink_test.cpp"
	@$(CXX) $(MEDIA_CXXFLAGS) -c $< -o $@

$(BINDIR)/ca_bink_test: $(BINK_TEST_OBJS)
	@mkdir -p $(dir $@)
	@echo "  LD      ca_bink_test"
	@$(CXX) $(ARCH) -o $@ $^ -framework Accelerate -lz

bink-test: $(BINDIR)/ca_bink_test
	@set -e; out=$(BUILD)/bink-test.log; \
	$(BINDIR)/ca_bink_test --png-dir "$(BINK_TEST_DIR)/png" $(BINK_TEST_ARGS) "$(CA_GAME_ROOT)/Game/MOVIES" > $$out 2>&1 || status=$$?; \
	grep -E '^(CHECK|ca_bink_test)' $$out || true; \
	if [ -n "$$status" ]; then echo "bink-test: FAILED (exit $$status, full log in $$out)"; exit 1; fi; \
	echo "BINK TEST PASSED (pictures: $(BINK_TEST_DIR)/png)"
.PHONY: bink-test

# make movie-test: build/bin/ca_movie_test (engine/tools/ca_movie_test.cpp) - synthetic movies with
# the game's sizes and Bink rates: the binkw32 API as BinkVideoMgr uses it (names, open, frame order
# and clock, surfaces, soundtrack level and sync on the offline mixer), then the engine itself
# (render_a on d3d9metal, offscreen): CreateVideoMgr("BINK"), RenderMovie's logo loop and the game's
# PAUSEATLASTFRAME cinematic, every frame's number read back from the screen. d3d variant, linked
# like CombatArms; CA_GAME_ROOT is only read (renderer start-up).
MOVIE_TEST_DIR ?= $(abspath $(BUILD))/movie-test
ifeq ($(ENGINE_RENDERER),d3d)
MOVIE_TEST_OBJ := $(OBJDIR)/engmac-d3d/engine/tools/ca_movie_test.o
ALL_OBJS += $(MOVIE_TEST_OBJ)
$(MOVIE_TEST_OBJ): EXTRA_INC := $(VIDEO_SHIM_INC)
$(MOVIE_TEST_OBJ): EXTRA_CFLAGS := $(VIDEO_SHIM_CFLAGS)

$(BINDIR)/ca_movie_test: $(MOVIE_TEST_OBJ) $$(LINKED_ENGINE_DEPS)
	@mkdir -p $(dir $@)
	@echo "  LD      ca_movie_test"
	@$(CXX) $(LDFLAGS) -o $@ $(MOVIE_TEST_OBJ) $(LINKED_ENGINE_LINK) $(ENGINE_FRAMEWORKS)

movie-test: $(BINDIR)/ca_movie_test
	@set -e; out=$(BUILD)/movie-test.log; \
	$(BINDIR)/ca_movie_test --dir "$(MOVIE_TEST_DIR)" --game "$(CA_GAME_ROOT)" $(MOVIE_TEST_ARGS) > $$out 2>&1 || status=$$?; \
	grep -E '^(CHECK|ca_movie_test)' $$out || true; \
	if [ -n "$$status" ]; then echo "movie-test: FAILED (exit $$status, full log in $$out)"; exit 1; fi; \
	echo "MOVIE TEST PASSED"
else
movie-test:
	@$(MAKE) --no-print-directory ENGINE_RENDERER=d3d $@
endif
.PHONY: movie-test
