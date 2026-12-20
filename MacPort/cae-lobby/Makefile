# CAE Lobby - native macOS (arm64) build
ifeq ($(origin CXX),default)
CXX := clang++
endif
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers
CPPFLAGS += -DNDEBUG -Isrc
LDLIBS   +=

SRCS := $(wildcard src/*.cpp src/handlers/*.cpp)
OBJS := $(patsubst src/%.cpp,build/%.o,$(SRCS))
DEPS := $(OBJS:.o=.d)

all: cae-lobby

cae-lobby: $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDLIBS)

build/%.o: src/%.cpp | build build/handlers
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

build build/handlers:
	mkdir -p $@

# socket-level tests (expected layouts: tests/wire_win32.json); test_shop.py: the BR shop, the
# state file, wallet / inventory options (random private ports)
test: cae-lobby
	python3 tests/test_accept.py
	python3 tests/test_protocol.py
	python3 tests/test_native_decode.py
	python3 tests/test_shop.py
	python3 tests/test_all_items.py

# wire protocol against the BR client's own headers (needs the repo's Source/ tree and clang's
# i686-pc-windows-msvc target, which Xcode's clang has) and, when present, the shipped CShell.dll
PROTOCOL_CHECK := python3 tools/protocol-check/protocol_check.py
CLIENT_DLL     ?= $(wildcard ../Client/Game/CShell.dll)

check-protocol:
	$(PROTOCOL_CHECK) check $(addprefix --dll ,$(CLIENT_DLL))

check: check-protocol test

# regenerate src/protocol_ids.hpp, src/protocol_names.inc, src/wire_layout.hpp, tests/wire_win32.json
gen:
	$(PROTOCOL_CHECK) gen

clean:
	rm -rf build cae-lobby

.PHONY: all clean test check check-protocol gen
-include $(DEPS)
