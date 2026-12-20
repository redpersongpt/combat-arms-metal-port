# d3d9metal - Direct3D 9 fixed-function subset on Metal (native macOS arm64 port).
#   make          -> build/libd3d9metal.a
#   make test     -> builds and runs the offscreen render tests (PNGs in tests/out/)
#   make example  -> build/hello_d3d9, one triangle in a window (or --png out.png offscreen)
#   make clean

CXX      ?= clang++
ARCH     := -arch arm64 -mmacosx-version-min=13.0
CXXFLAGS := $(ARCH) -std=c++17 -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
            -Iinclude -Isrc
OBJCXXFLAGS := $(CXXFLAGS) -fobjc-arc
FRAMEWORKS := -framework Metal -framework QuartzCore -framework Foundation -framework ImageIO \
              -framework CoreGraphics -framework CoreServices
BUILD    := build

LIB_SRCS := src/ffgen.cpp src/formats.mm src/resources.mm src/device.mm src/draw.mm src/direct3d.mm \
            src/d3dx_fxlib.cpp src/d3dx_effect.mm src/d3dx_tex.mm
LIB_OBJS := $(patsubst src/%,$(BUILD)/%.o,$(LIB_SRCS))
HEADERS  := $(wildcard include/*.h src/*.h)

TEST_SRCS := $(wildcard tests/*.mm)
TEST_OBJS := $(patsubst tests/%,$(BUILD)/tests/%.o,$(TEST_SRCS))
TEST_HDRS := $(wildcard tests/*.h)

all: $(BUILD)/libd3d9metal.a

$(BUILD) $(BUILD)/tests:
	mkdir -p $@

$(BUILD)/%.cpp.o: src/%.cpp $(HEADERS) | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/%.mm.o: src/%.mm $(HEADERS) | $(BUILD)
	$(CXX) $(OBJCXXFLAGS) -c $< -o $@

$(BUILD)/libd3d9metal.a: $(LIB_OBJS)
	rm -f $@
	ar rcs $@ $^

$(BUILD)/tests/%.mm.o: tests/%.mm $(HEADERS) $(TEST_HDRS) | $(BUILD)/tests
	$(CXX) $(OBJCXXFLAGS) -Itests -c $< -o $@

$(BUILD)/d3d9m_tests: $(TEST_OBJS) $(BUILD)/libd3d9metal.a
	$(CXX) $(ARCH) $(TEST_OBJS) $(BUILD)/libd3d9metal.a $(FRAMEWORKS) -o $@

tests: $(BUILD)/d3d9m_tests

# presentation latency on a window (development): build/latency_bench [frames] [cpu-ms]
$(BUILD)/latency_bench: tools/latency_bench.mm $(BUILD)/libd3d9metal.a | $(BUILD)
	$(CXX) $(OBJCXXFLAGS) $< $(BUILD)/libd3d9metal.a $(FRAMEWORKS) -framework Cocoa -o $@

latency: $(BUILD)/latency_bench

# smallest program on the layer: build/hello_d3d9 [--png out.png]
$(BUILD)/hello_d3d9: examples/hello_d3d9.mm $(BUILD)/libd3d9metal.a | $(BUILD)
	$(CXX) $(OBJCXXFLAGS) $< $(BUILD)/libd3d9metal.a $(FRAMEWORKS) -framework Cocoa -o $@

example: $(BUILD)/hello_d3d9

test: $(BUILD)/d3d9m_tests
	./$(BUILD)/d3d9m_tests --out tests/out

# Compile-only check of render_a's unmodified CDirect3DDevice9Wrapper header, standalone and with
# the engine compat layer (native/compat/win32types.h) force-included like the engine build does.
WRAPPER_DIR := ../../Source/src/CombatArms_UC/CombatArms/ENGINE/runtime/render_a/src/sys/d3d
wrapcheck:
	$(CXX) $(ARCH) -std=c++17 -fsyntax-only -Wno-everything -Iinclude -I"$(WRAPPER_DIR)" tests/wrapper_compile_check.cpp
	$(CXX) $(ARCH) -std=c++17 -fsyntax-only -Wno-everything -fshort-wchar -include ../compat/win32types.h \
	    -Iinclude -I"$(WRAPPER_DIR)" tests/wrapper_compile_check.cpp
	$(CXX) $(ARCH) -std=c++17 -fsyntax-only -Wall -Iinclude tests/d3dx_compile_check.cpp
	$(CXX) $(ARCH) -std=c++17 -fsyntax-only -Wno-everything -fshort-wchar -include ../compat/win32types.h \
	    -Iinclude tests/d3dx_compile_check.cpp
	@echo "wrapcheck: CDirect3DDevice9Wrapper + render_a-style D3DX usage compile against d3d9m (standalone + compat)"

clean:
	rm -rf $(BUILD)

.PHONY: all clean test tests wrapcheck example
