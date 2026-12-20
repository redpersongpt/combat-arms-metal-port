# caviewer - native Metal viewer for Combat Arms LTB/DTX assets (arm64).
#   make            -> build/caviewer
#   make samples    -> render the verification PNGs into samples/
#   make clean

CXX      ?= clang++
CC       ?= clang
ARCH     := -arch arm64 -mmacosx-version-min=13.0
CXXFLAGS := $(ARCH) -std=c++17 -O2 -g -Wall -Wextra -Wno-unused-parameter
OBJCXXFLAGS := $(CXXFLAGS) -fobjc-arc
CFLAGS   := $(ARCH) -O2 -w -D_M_IX86=600
FRAMEWORKS := -framework Metal -framework MetalKit -framework Cocoa -framework QuartzCore \
              -framework ImageIO -framework CoreGraphics -framework Foundation

# TwoFish implementation shared with MacPort/tools/cafish (attribute decryption).
# _M_IX86 selects the little-endian code path (see cafish.c).
CAFISH   := ../../MacPort/tools/cafish
BUILD    := build

CPP_SRCS := ltb.cpp anim.cpp dtx.cpp attr.cpp util.cpp
MM_SRCS  := renderer.mm main.mm
OBJS     := $(CPP_SRCS:%.cpp=$(BUILD)/%.o) $(MM_SRCS:%.mm=$(BUILD)/%.o) $(BUILD)/twofish.o

all: $(BUILD)/caviewer

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: %.cpp *.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -I$(CAFISH) -c $< -o $@

$(BUILD)/%.o: %.mm *.h | $(BUILD)
	$(CXX) $(OBJCXXFLAGS) -c $< -o $@

$(BUILD)/twofish.o: $(CAFISH)/cryptmgr_twofish_impl.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/caviewer: $(OBJS)
	$(CXX) $(ARCH) $^ $(FRAMEWORKS) -o $@

samples: $(BUILD)/caviewer
	./make_samples.sh

clean:
	rm -rf $(BUILD)

.PHONY: all clean samples
