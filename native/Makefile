# Combat Arms native macOS port (arm64) - Phase 0/1/3 build.
#   make            build all static libraries into build/lib (+ the engine, build/bin/ca_engine_headless)
#   make test       build and run the tests in build/bin
#   make engine-test  run the headless engine in a fresh APFS clone of the game install
#                     (CA_GAME_ROOT=../MacPort/Client, clone CA_TEST_DATA=build/test-data/Client)
#   make sound-test   native sound (Miles API on CoreAudio): offline render + analysis, then live playback
#   make game       Phase 4: the game modules (build/game/ClientFx.dylib, Object.dylib, CShell.dylib)
#   make e2e [M="2 3"]  end-to-end milestones M1-M5 (tests/autotest/e2e/run.sh: the native client
#                     (make ENGINE_RENDERER=d3d client game) against a private cae-lobby)
#   make <lib>      build one library (ltcompat ltmem stdlith lith CryptMgr rezmgr ButeMgr eng_*)
#   make DEBUG=1    -O0 + _DEBUG
#   make CA_CONFIG=release   Release_BR instead of Final_BR (default CA_CONFIG=final, mk/config.mk)
#   make clean
# Run from this directory (paths are relative; the repo path contains a space).

.DEFAULT_GOAL := all
ALL_OBJS :=

include mk/config.mk
include mk/rules.mk
include mk/contents.mk
include mk/sound.mk
include mk/engine.mk
include mk/libs.mk
include mk/tests.mk
ifneq ($(NO_GAME),1)
include mk/game.mk
endif
include mk/flags.mk

all: $(foreach L,$(LIBS),$(LIBDIR)/lib$(L).a) engine

clean:
	rm -rf $(BUILD)

# M=2, M=m2 or M=drop (several: M="2 3"; run.sh maps 1..5 to m1..m5); all cases without M
e2e:
	CA_GAME_ROOT="$(CA_GAME_ROOT)" sh tests/autotest/e2e/run.sh $(M)

.PHONY: all clean test engine-test e2e

-include $(wildcard $(ALL_OBJS:.o=.d))
