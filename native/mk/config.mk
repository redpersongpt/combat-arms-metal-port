# mk/config.mk - toolchain, global flags and directory layout for the native macOS port.
#
# All paths are RELATIVE to native/ (the repository path contains a space, which make cannot
# handle in absolute paths). Always run make from native/ (or `make -C native`).

SRC     := ../Source/src/CombatArms_UC/CombatArms
BUILD   := build
OBJDIR  := $(BUILD)/obj
LIBDIR  := $(BUILD)/lib
BINDIR  := $(BUILD)/bin
STAGE   := $(BUILD)/src-utf8

CC      := clang
CXX     := clang++
AR      := ar
ARCH    := -arch arm64 -mmacosx-version-min=13.0

# DEBUG=1 -> -O0 + _DEBUG (enables LithTech ASSERTs)
ifeq ($(DEBUG),1)
OPT     := -O0 -g -D_DEBUG
else
OPT     := -O2 -g -DNDEBUG
endif

# Build configuration of the Windows client that is reproduced (native/PLAN_1TO1.md, decision K1):
#   CA_CONFIG=final   (default) Final_BR: -D_FINAL -D__FINAL on the engine and the game, like the
#                     shipped Engine.exe/CShell.dll (pdb path Win32-Final_BR): encrypted XML/
#                     attribute/profile/Game\Etc data with the Final keys and file names, the
#                     engine's built-in szConfigLines instead of autoexec.cfg, Final console
#                     behaviour (IsBlockCommand), no !_FINAL debug paths. Final_BR's
#                     _ENABLE_XIGNCODE/CHECK_MODULE_INTEGRITY/ENABLE_SECURE_* stay out on purpose
#                     (NOT_CHECK_MODULE_INTEGRITY + DISABLE_SECURE_* are kept, see mk/contents.mk).
#   CA_CONFIG=release Release_BR (development): autoexec.cfg, debug paths; the game keeps
#                     LTCOMPAT_RETAIL_DATA so the retail data still decrypts (mk/game.mk).
# Changing it rebuilds every object (flags stamp, mk/flags.mk; per-module/per-test flags are not
# tracked).
CA_CONFIG ?= final
ifeq ($(filter final release,$(CA_CONFIG)),)
$(error CA_CONFIG must be final or release)
endif

# Code generation shared by every translation unit.
#  -fshort-wchar      : wchar_t = 2 bytes, like Windows (see compat/wcrt16.h)
#  -fsigned-char      : MSVC char is signed (LithTech's int8 is a plain char)
#  -fno-strict-aliasing: the code type-puns freely
#  -fms-extensions    : __int64/__forceinline/__declspec(align) and, importantly, backslash
#                       separators in #include paths ("..\..\SHARED\x.h")
#  -ffp-contract=off  : no fused multiply-add (arm64 clang contracts a*b+c by default); MSVC
#                       rounds every operation, so do we (PLAN_1TO1.md K7; x87's 24-bit
#                       precision mode is not emulated)
CODEGEN := $(ARCH) $(OPT) -fshort-wchar -fsigned-char -fno-strict-aliasing -fms-extensions \
           -fvisibility-inlines-hidden -fno-common -ffp-contract=off

# Warnings: keep the ones that find real porting bugs (64-bit truncation, format, uninitialized,
# varargs with non-POD), silence MSVC-isms that are noise.
WARN    := -Wall \
           -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-ignored-pragma-intrinsic \
           -Wno-microsoft -Wno-unused-variable -Wno-unused-but-set-variable -Wno-unused-function \
           -Wno-unused-private-field -Wno-unused-value -Wno-unused-local-typedef \
           -Wno-sign-compare -Wno-switch -Wno-parentheses -Wno-dangling-else -Wno-missing-braces \
           -Wno-char-subscripts -Wno-comment -Wno-invalid-offsetof -Wno-writable-strings \
           -Wno-deprecated-declarations -Wno-deprecated-register -Wno-nonportable-include-path \
           -Wno-gnu-anonymous-struct -Wno-nested-anon-types -Wno-delete-non-abstract-non-virtual-dtor \
           -Wno-overloaded-virtual -Wno-reorder-ctor -Wno-logical-op-parentheses \
           -Wno-self-assign -Wno-null-conversion -Wno-tautological-compare \
           -Wno-tautological-constant-out-of-range-compare -Wno-unused-label \
           -Wno-missing-field-initializers -Wno-c++11-narrowing-const-reference \
           -Wno-unqualified-std-cast-call -Wno-format-security \
           -Wno-constant-conversion -Wno-implicit-const-int-float-conversion -Wno-nontrivial-memcall

# 64-bit truncation must never compile silently (pointer <-> 32-bit integer casts).
WARN    += -Werror=pointer-to-int-cast -Werror=void-pointer-to-int-cast -Werror=int-to-pointer-cast

# sizeof(pointer) where the Win32 code meant 4 bytes or the array size (memset(p, 0, sizeof(p)),
# sizeof of an array parameter): errors in every tree (engine, libraries, game, tests) since
# WP-GAMEFIX fixed the sites (PLAN_1TO1.md 2.2 item 5); `make game-check` verifies the flags.
# SIZEOF_WERROR=0 turns them back into warnings (a local experiment only - game-check fails).
SIZEOF_WERROR ?= 1
WARN    += -Wsizeof-pointer-memaccess -Wsizeof-array-argument
ifeq ($(SIZEOF_WERROR),1)
WARN    += -Werror=sizeof-pointer-memaccess -Werror=sizeof-array-argument
endif

# -Wshorten-64-to-32 (implicit 64 -> 32-bit integer narrowing) is report only - thousands of
# benign size_t -> uint32 sites: `make shorten-report` runs a separate -fsyntax-only pass over the
# game modules (mk/game.mk) and writes build/shorten-64-to-32.txt; normal objects never see it.

COMPAT  := compat
COMPAT_INC := -I$(COMPAT)/include -I$(COMPAT)

# Global defines. _WIN32/WIN32/_MSC_VER are deliberately NOT defined (libc++/SDK use them).
# libc++ 21 no longer honours _LIBCPP_ENABLE_CXX17_REMOVED_FEATURES as an umbrella: the game code
# uses std::auto_ptr, bind1st/bind2nd/mem_fun/ptr_fun, unary_function/binary_function and
# random_shuffle, which are re-enabled one by one.
DEFS    := -D_WINDOWS -D_CRT_SECURE_NO_WARNINGS -D_LIBCPP_DISABLE_DEPRECATION_WARNINGS -D_LIBCPP_ENABLE_CXX17_REMOVED_FEATURES \
           -D_LIBCPP_ENABLE_CXX17_REMOVED_AUTO_PTR -D_LIBCPP_ENABLE_CXX17_REMOVED_BINDERS \
           -D_LIBCPP_ENABLE_CXX17_REMOVED_UNARY_BINARY_FUNCTION -D_LIBCPP_ENABLE_CXX17_REMOVED_RANDOM_SHUFFLE -D_LIBCPP_ENABLE_CXX17_REMOVED_UNEXPECTED_FUNCTIONS

# Final_BR keys + host paths (PLAN_1TO1.md K1/B3): ButeMgr maps Windows paths to host paths only
# together with the Final keys; libraries, game modules and tests must agree (see butemgr.h patch).
ifeq ($(CA_CONFIG),final)
DEFS    += -DLTCOMPAT_FINAL_KEYS
endif

FORCE_INC := -include $(COMPAT)/ltcompat.h

CSTD    := -std=gnu11
CXXSTD  := -std=gnu++17

# native port build: -MD (not -MMD) so SDK headers reached via <...> are tracked too
DEPFLAGS = -MD -MP

# Symbols of std::basic_string<wchar_t> that we instantiate ourselves (compat/wstring16.cpp)
# must never be exported, so dyld cannot coalesce them with libc++.dylib's 4-byte versions.
WSTRING_UNEXPORT := -Wl,-unexported_symbol,'__ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE*' \
                    -Wl,-unexported_symbol,'__ZNKSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE*'
LDFLAGS := $(ARCH) $(WSTRING_UNEXPORT)

# Every staged file (filled by mk/libs.mk and mk/engine.mk; objects order-only depend on all).
STAGED_ALL :=

# make does not track compiler flags: every object also depends on $(FLAGS_STAMP), which holds the
# global flag set (CA_CONFIG, DEBUG, CODEGEN, WARN, the defines) and is rewritten - so everything
# rebuilds - only when that set changes (mk/flags.mk, read last, compares and updates it).
FLAGS_STAMP := $(BUILD)/flags.stamp
