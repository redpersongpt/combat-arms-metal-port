# mk/game.mk - Phase 4: the game modules as arm64 dylibs.
#
#   make game          build/game/ClientFx.dylib, Object.dylib, CShell.dylib
#   make game-k        same, keep going after errors (make -k), summary of failing files
#   make clientfx | object | cshell
#
# Windows projects (VS2008 .vcproj, Release_BR|Win32; file lists, include paths and defines are
# generated into mk/game_srcs.mk by mk/vcproj2mk.py):
#   ClientFx.fxd  <- ClientFxDLL                                   -> build/game/ClientFx.dylib
#   Object.lto    <- Object_Client + ObjectShared_Client (lib)     -> build/game/Object.dylib
#   CShell.dll    <- ClientShellDLL + ClientShellShared (lib) + GUIControls (lib) +
#                    DoobicClientInterface (lib) + NMWrapper (lib)  -> build/game/CShell.dylib
# The client configuration of Object is Object_Client (CLIENT_OBJECT), as in the client install.
# The dylib names are the ones the engine's module loader looks for (engine/sys/mac/dsys_interface.cpp:
# cshell.dll -> CShell.dylib, object.lto -> Object.dylib, clientfx.fxd -> ClientFx.dylib).
#
# Sources are compiled from the staged tree ($(STAGE), like the engine) so patches
# (patches/<SRC-relative path>.patch) apply. Source/src/Shared (lobby protocol headers, outside
# $(SRC)) and Source/src/Tools/CAHash are staged to $(EXTSTAGE) (patches/_src/<path>.patch).
# Game-only native code: game/ (compat headers in front of the include path, stubs, wire checks).

include mk/game_srcs.mk

GAME_OUT   := $(BUILD)/game
GAME_OBJ   := $(OBJDIR)/game
GAME_LIB   := $(LIBDIR)/game
EXTSRC     := ../Source/src
EXTSTAGE   := $(BUILD)/src-ext

# ---- staging ------------------------------------------------------------------------------------
GAME_STAGE_DIRS := GAME/ClientFxDLL GAME/ClientShellDLL GAME/ObjectDLL GAME/Shared GAME/ClientRes \
                   GAME/Libs/GUIControls GAME/Libs/DoobicClientInterface GAME/Libs/NMWrapper GAME/Libs/Vivox \
                   LIBS/ButeMgr LIBS/MFCStub LIBS/CryptoPP LIBS/RegMgr LIBS/UiLib LIBS/WinLicenseSDK steam/include EAC \
                   ENGINE/tools/CaUITool
GAME_STAGED := $(addprefix $(STAGE)/,$(shell cd $(SRC) && find $(GAME_STAGE_DIRS) -type f \
                 \( -name '*.c' -o -name '*.cpp' -o -name '*.h' -o -name '*.hpp' -o -name '*.inl' -o -name '*.dat' \) \
                 -not -path '*/Debug/*' -not -path '*/Release/*' | sort))
GAME_EXT_DIRS := Shared Tools/CAHash/CAHashLib
GAME_EXT_STAGED := $(addprefix $(EXTSTAGE)/,$(shell cd $(EXTSRC) && find $(GAME_EXT_DIRS) -type f \
                 \( -name '*.c' -o -name '*.cpp' -o -name '*.h' \) | sort))

# Game sources whose wide string literals are CP949 (Korean ANSI) text: staged as UTF-8 so clang
# produces the same UTF-16 as MSVC did (mk/cp949_game.txt, one SRC-relative path per line; also
# read by mk/mkpatch.sh).
TRANSCODE_CP949 += $(shell cat mk/cp949_game.txt)

$(EXTSTAGE)/%: $(EXTSRC)/% mk/stage.sh $$(wildcard patches/_src/$$*.patch)
	@echo "  STAGE   _src/$*"
	@mk/stage.sh "$<" "$@" auto "patches/_src/$*.patch"

# Includes such as "../../../../../Shared/Lobby_Client.h" (GAME/Libs/DoobicClientInterface ->
# Source/src/Shared) or "..\..\..\..\Shared\TypeDefine.h" resolve against these anchor directories
# (the staged tree is not as deep as the original one, so the includer-relative lookup fails).
GAME_EXT_ANCHORS := $(EXTSTAGE)/_/_/_/_/_ $(EXTSTAGE)/_/_/_/_/_/_
$(GAME_EXT_ANCHORS):
	@mkdir -p $@

# empty stand-in for "stdafx.h" (see PCH_INC below)
GAME_PCHDIR := $(BUILD)/game-pch
$(GAME_PCHDIR)/stdafx.h:
	@mkdir -p $(dir $@)
	@echo '/* mk/game.mk: the project precompiled header is force-included (MSVC /Yu semantics) */' > $@

# Objects depend (order-only) on one stamp instead of on ~6000 staged files each: with secondary
# expansion, make spent more time matching those lists than the compiler did.
GAME_STAGE_STAMP := $(BUILD)/game-staged.stamp
$(GAME_STAGE_STAMP): $(STAGED_ALL) $(GAME_STAGED) $(GAME_EXT_STAGED) | $(GAME_EXT_ANCHORS) $(GAME_PCHDIR)/stdafx.h
	@touch $@
game-stage: $(GAME_STAGE_STAMP)
.PHONY: game-stage

# ---- flags --------------------------------------------------------------------------------------
# Project include dirs: SRC-relative -> staged copy, "@ext/X" -> $(EXTSTAGE)/X.
game_path = $(if $(filter @ext/%,$(1)),$(EXTSTAGE)/$(patsubst @ext/%,%,$(1)),$(STAGE)/$(1))
game_inc = $(foreach i,$(1),-I$(call game_path,$(i)))

# native port: defines common to all game modules.
#   _USE_EAC is not defined (mk/contents.mk). LITHTECH_ESD etc. are not used by Release_BR.
#   LTCOMPAT_RETAIL_DATA (CA_CONFIG=release only): the game data is the retail (Final_BR) install,
#   whose attribute and string files are TwoFish-encrypted; Release_BR only decrypts them under
#   _FINAL (3 patched guards: `#if defined(_FINAL) || defined(LTCOMPAT_RETAIL_DATA)`). With
#   CA_CONFIG=final (default) _FINAL itself selects the Final keys and file names everywhere.
GAME_PORT_DEFS := -DLTCOMPAT_GAME $(if $(filter release,$(CA_CONFIG)),-DLTCOMPAT_RETAIL_DATA)

# MSVC accepts these; they are not 64-bit hazards:
#   -Waddress-of-temporary : f(&LTVector(1,0,0)) (pointer used within the full expression)
#   -Winvalid-token-paste  : `x##,` in enum-generating macros (MSVC leaves the tokens unpasted,
#                            and so does clang in -fms-extensions mode once it is not an error)
# -fno-strict-return (Apple clang): falling off the end of a non-void function is not turned
#   into unreachable code (several game functions do it; MSVC just returned whatever was in eax)
GAME_WARN := -Wno-address-of-temporary -Wno-invalid-token-paste -ferror-limit=100 -fno-strict-return

# Last on the path: MSVC also searches the directories of every file in the current include
# chain; Source/src/Shared/Client_Lobby.h relies on that to find "Protocol_Base.h" (it is always
# included from GAME/Libs/DoobicClientInterface), also in modules without that include dir.
GAME_COMMON_INC = -Igame/compat $(D3D_INC) -I$(EXTSTAGE)/_/_/_/_/_ -I$(EXTSTAGE)/_/_/_/_
GAME_LAST_INC = -idirafter $(STAGE)/GAME/Libs/DoobicClientInterface -idirafter $(STAGE)/ENGINE/sdk/inc

GAME_CFLAGS = $(CODEGEN) $(WARN) $(GAME_WARN) $(ENGINE_WERROR) $(DEFS) $(RELEASE_BR_DEFS) $(CONTENTS_BR_DEFS) $(GAME_PORT_DEFS) \
              $(COMPAT_INC) $(GAME_COMMON_INC) -include game/compat/game_pre.h $(FORCE_INC) $(SDK_FORCE) \
              -include game/compat/game_compat.h \
              $(SDK_FLAGS) $(DEPFLAGS)

# Nexon messenger (NMWrapper + NMClass_BR): compiled as is, with the SDK's own dynamic-loading
# mode; nmcogame.dll never loads on macOS, so every messenger call fails cleanly (decision 6).
G_NMWrapper_EXTRA := -D_NM_DYNAMIC_LOAD

# GAME/Libs/Parsexml (only Parsexml.h + a prebuilt ParsexmlLib.lib, a tree-view loader of the
# layout tool) is not built: nothing in CShell references Parsexml:: - the screen loader the game
# uses is UiLib's own ::LoadScreenXml (LIBS/UiLib/Parsexml.cpp). `make game-check` verifies it.

# Wire layout checks (generated by mk/wirelayout.py) are compiled with DoobicClientInterface.

# UiLib relies on windows.h's min()/max() (no NOMINMAX in its stdafx.h)
G_UiLib_EXTRA := -include $(COMPAT)/include/ltcompat_minmax.h

# ---- modules -------------------------------------------------------------------------------------
# Files of the Windows projects that are not compiled (reason next to each) and native
# replacements (game/...). Kept short: everything else compiles from the original sources.
GAME_EXCLUDE_ClientFx    :=
# WebBrowserCtr.cpp: Internet Explorer hosted through ATL (decision 6) -> game/stubs/webbrowser_stub.cpp
# YoutubeUploader.cpp: external uploader process (decision 6)           -> game/stubs/youtube_stub.cpp
# + bdcap32.dll (Bandicam, loaded by bandicap.h's CBandiCaptureLibrary)  -> game/stubs/bandicap_native.cpp
#   (WP-MEDIA: screenshots as JPEG; video recording not ported), its LoadLibrary("bdcap32.dll")
#   in VideoCaptureMgr.cpp redirected to CShell's own image by game/stubs/bandicap_mac.h
GAME_EXCLUDE_CSShared    := GAME/ClientShellDLL/ClientShellShared/WebBrowserCtr.cpp \
                            GAME/ClientShellDLL/ClientShellShared/YoutubeUploader.cpp
GAME_EXCLUDE_CShell      :=
GAME_EXCLUDE_ObjShared   :=
GAME_EXCLUDE_Object      :=
GAME_EXCLUDE_GUIControls :=
GAME_EXCLUDE_DClient     :=
GAME_EXCLUDE_UiLib       :=
GAME_EXCLUDE_NMWrapper   :=
GAME_EXCLUDE_TinyXML     :=
GAME_EXCLUDE_CAHashLib   :=

GAME_NATIVE_ClientFx    :=
GAME_NATIVE_CSShared    := game/stubs/webbrowser_stub.cpp game/stubs/youtube_stub.cpp game/stubs/bandicap_native.cpp
# game/autotest/ui_text_probe.cpp: the visible UI text for the -autotest driver (click-text)
GAME_NATIVE_CShell      := game/autotest/ui_text_probe.cpp
GAME_NATIVE_ObjShared   :=
# game/autotest/ai_probe.cpp: a character's hit points and AI template for the -autotest driver
# (log-ai-health, aim-ai's target reports)
GAME_NATIVE_Object      := game/autotest/ai_probe.cpp
GAME_NATIVE_GUIControls :=
GAME_NATIVE_DClient     := game/wire/wire_layout_game.cpp
GAME_NATIVE_UiLib       :=
GAME_NATIVE_NMWrapper   :=
GAME_NATIVE_TinyXML     :=
GAME_NATIVE_CAHashLib   :=

GAME_MODULES := ClientFx CSShared CShell ObjShared Object GUIControls DClient NMWrapper UiLib TinyXML CAHashLib

# object of a source of module M: staged sources by SRC path, Source/src ones ("@ext/X") as _src/X,
# native ones (game/...) by their path
game_obj = $(GAME_OBJ)/$(1)/$(basename $(patsubst @ext/%,_src/%,$(2))).o

define game-module
G_$(1)_ALLSRCS := $$(filter-out $$(GAME_EXCLUDE_$(1)),$$(G_$(1)_SRCS))
G_$(1)_OBJS := $$(foreach s,$$(G_$(1)_ALLSRCS) $$(GAME_NATIVE_$(1)),$$(call game_obj,$(1),$$(s)))
G_$(1)_FLAGS = $$(GAME_CFLAGS) $$(G_$(1)_DEFS) $$(call game_inc,$$(G_$(1)_INCS)) $$(GAME_LAST_INC) $$(G_$(1)_EXTRA) $$(PCH_INC)
# MSVC precompiled header semantics: `#include "stdafx.h"` always meant the project's own PCH,
# even in files that live in another project's directory (CombatArms/XMLItemCategory.cpp is
# compiled by ClientShellShared): the project's header is force-included (same include guard).
G_$(1)_PCHOBJS := $$(foreach s,$$(filter-out $$(G_$(1)_NOPCH),$$(G_$(1)_ALLSRCS)),$$(call game_obj,$(1),$$(s)))
# A file whose directory has no stdafx.h (LIBS/UiLib/UIControl/*.cpp) would find another
# project's one on the include path (ENGINE/tools/CaUITool/stdafx.h, MFC): the -iquote directory
# holds an empty stdafx.h that wins over the -I path (the real one is already force-included).
G_$(1)_PCHINC = $$(if $$(G_$(1)_PCH),-include $$(call game_path,$$(G_$(1)_PCH)) -iquote $$(GAME_PCHDIR))
$$(G_$(1)_PCHOBJS): PCH_INC = $$(G_$(1)_PCHINC)

$$(GAME_OBJ)/$(1)/%.o: $$(STAGE)/%.cpp $$(FLAGS_STAMP) | $$(GAME_STAGE_STAMP) $$(GAME_PCHDIR)/stdafx.h
	@mkdir -p $$(dir $$@)
	@echo "  CXX     [$(1)] $$*.cpp"
	@$$(CXX) $$(CXXSTD) -I$$(dir $$<) $$(G_$(1)_FLAGS) -c $$< -o $$@ 2>$$(@:.o=.log) || { head -c 4000 $$(@:.o=.log); exit 1; }

$$(GAME_OBJ)/$(1)/%.o: $$(STAGE)/%.c $$(FLAGS_STAMP) | $$(GAME_STAGE_STAMP) $$(GAME_PCHDIR)/stdafx.h
	@mkdir -p $$(dir $$@)
	@echo "  CXX     [$(1)] $$*.c"
	@$$(CXX) -x c++ $$(CXXSTD) -I$$(dir $$<) $$(G_$(1)_FLAGS) -c $$< -o $$@ 2>$$(@:.o=.log) || { head -c 4000 $$(@:.o=.log); exit 1; }

$$(GAME_OBJ)/$(1)/_src/%.o: $$(EXTSTAGE)/%.cpp $$(FLAGS_STAMP) | $$(GAME_STAGE_STAMP) $$(GAME_PCHDIR)/stdafx.h
	@mkdir -p $$(dir $$@)
	@echo "  CXX     [$(1)] _src/$$*.cpp"
	@$$(CXX) $$(CXXSTD) -I$$(dir $$<) $$(G_$(1)_FLAGS) -c $$< -o $$@ 2>$$(@:.o=.log) || { head -c 4000 $$(@:.o=.log); exit 1; }

$$(GAME_OBJ)/$(1)/game/%.o: game/%.cpp $$(FLAGS_STAMP) | $$(GAME_STAGE_STAMP) $$(GAME_PCHDIR)/stdafx.h
	@mkdir -p $$(dir $$@)
	@echo "  CXX     [$(1)] game/$$*.cpp"
	@$$(CXX) $$(CXXSTD) $$(G_$(1)_FLAGS) -c $$< -o $$@ 2>$$(@:.o=.log) || { head -c 4000 $$(@:.o=.log); exit 1; }

game-objs-$(1): $$(G_$(1)_OBJS)
.PHONY: game-objs-$(1)
ALL_OBJS += $$(G_$(1)_OBJS)

# `make shorten-report`: the same compilations with -Wshorten-64-to-32, syntax only (mk/config.mk)
G_$(1)_SHORTEN := $$(patsubst $$(GAME_OBJ)/%.o,$$(SHORTEN_DIR)/%.txt,$$(G_$(1)_OBJS))
$$(patsubst $$(GAME_OBJ)/%.o,$$(SHORTEN_DIR)/%.txt,$$(G_$(1)_PCHOBJS)): PCH_INC = $$(G_$(1)_PCHINC)
$$(SHORTEN_DIR)/$(1)/%.txt: $$(STAGE)/%.cpp | $$(GAME_STAGE_STAMP) $$(GAME_PCHDIR)/stdafx.h
	@mkdir -p $$(dir $$@)
	@$$(CXX) $$(CXXSTD) -I$$(dir $$<) $$(filter-out $$(DEPFLAGS),$$(G_$(1)_FLAGS)) $$(SHORTEN_FLAGS) $$< 2>$$@ || true
$$(SHORTEN_DIR)/$(1)/%.txt: $$(STAGE)/%.c | $$(GAME_STAGE_STAMP) $$(GAME_PCHDIR)/stdafx.h
	@mkdir -p $$(dir $$@)
	@$$(CXX) -x c++ $$(CXXSTD) -I$$(dir $$<) $$(filter-out $$(DEPFLAGS),$$(G_$(1)_FLAGS)) $$(SHORTEN_FLAGS) $$< 2>$$@ || true
$$(SHORTEN_DIR)/$(1)/_src/%.txt: $$(EXTSTAGE)/%.cpp | $$(GAME_STAGE_STAMP) $$(GAME_PCHDIR)/stdafx.h
	@mkdir -p $$(dir $$@)
	@$$(CXX) $$(CXXSTD) -I$$(dir $$<) $$(filter-out $$(DEPFLAGS),$$(G_$(1)_FLAGS)) $$(SHORTEN_FLAGS) $$< 2>$$@ || true
$$(SHORTEN_DIR)/$(1)/game/%.txt: game/%.cpp | $$(GAME_STAGE_STAMP) $$(GAME_PCHDIR)/stdafx.h
	@mkdir -p $$(dir $$@)
	@$$(CXX) $$(CXXSTD) $$(filter-out $$(DEPFLAGS),$$(G_$(1)_FLAGS)) $$(SHORTEN_FLAGS) $$< 2>$$@ || true
endef
SHORTEN_DIR := $(BUILD)/shorten
SHORTEN_FLAGS := -fsyntax-only -Wno-everything -Wshorten-64-to-32
$(foreach M,$(GAME_MODULES),$(eval $(call game-module,$(M))))
$(call game_obj,CSShared,GAME/ClientShellDLL/ClientShellShared/VideoCaptureMgr.cpp): G_CSShared_EXTRA := -include game/stubs/bandicap_mac.h
$(call game_obj,CSShared,GAME/ClientShellDLL/ClientShellShared/VideoCaptureMgr.cpp): game/stubs/bandicap_mac.h
# (CShell's precompiled header, like the module's own sources: UiLib's headers expect it)
$(call game_obj,CShell,game/autotest/ui_text_probe.cpp): PCH_INC = $(G_CShell_PCHINC)
$(call game_obj,Object,game/autotest/ai_probe.cpp): PCH_INC = $(G_Object_PCHINC)

# Static libraries of the Windows build (linked into the dylibs like the .lib files were).
GAME_STATIC := CSShared ObjShared GUIControls DClient NMWrapper UiLib TinyXML CAHashLib
define game-static
$$(GAME_LIB)/libgame_$(1).a: $$(G_$(1)_OBJS)
	@mkdir -p $$(dir $$@)
	@echo "  AR      game/libgame_$(1).a"
	@rm -f $$@ && $$(AR) rcs $$@ $$^
endef
$(foreach M,$(GAME_STATIC),$(eval $(call game-static,$(M))))

# ---- dylibs ---------------------------------------------------------------------------------------
# Support libraries (Phase 1) as the Windows projects linked them; ltcompat last. Each module gets
# its own copy (the Windows modules used the static CRT, /MT, as well). The 2-byte
# std::basic_string<wchar_t> stays unexported ($(WSTRING_UNEXPORT) in $(LDFLAGS)).
GAME_SUPPORT_LIBS := ButeMgr CryptMgr ltmem stdlith lith ltcompat
GAME_SUPPORT_DEPS := $(foreach L,$(GAME_SUPPORT_LIBS),$(LIBDIR)/lib$(L).a)
GAME_SUPPORT_LINK := -L$(LIBDIR) $(addprefix -l,$(GAME_SUPPORT_LIBS))
GAME_LDFLAGS = $(LDFLAGS) -dynamiclib $(GAME_LDEXTRA)

$(GAME_OUT)/ClientFx.dylib: $(G_ClientFx_OBJS) $(GAME_SUPPORT_DEPS)
	@mkdir -p $(dir $@)
	@echo "  LD      ClientFx.dylib"
	@$(CXX) $(GAME_LDFLAGS) -install_name @rpath/ClientFx.dylib -o $@ $(G_ClientFx_OBJS) $(GAME_SUPPORT_LINK)

$(GAME_OUT)/Object.dylib: $(G_Object_OBJS) $(GAME_LIB)/libgame_ObjShared.a $(GAME_SUPPORT_DEPS)
	@mkdir -p $(dir $@)
	@echo "  LD      Object.dylib"
	@$(CXX) $(GAME_LDFLAGS) -install_name @rpath/Object.dylib -o $@ $(G_Object_OBJS) \
	    $(GAME_LIB)/libgame_ObjShared.a $(GAME_SUPPORT_LINK)

# CShell.dll linked ClientShellShared, GUIControls, DoobicClientInterface and NMWrapper (project
# references) and, through ClientShellShared's solution dependencies, UiLib (+ TinyXML), CAHashLib
# and CryptMgr.
# D3D9MDevice members CShell calls directly (non-virtual in native/d3d9metal) are left undefined
# (-Wl,-U) and bound to the executable's at load time: the d3d engine exports d3d9metal, the
# headless engine engine/stubs_render_ifaces.cpp.
CSHELL_LIBS := $(GAME_LIB)/libgame_CSShared.a $(GAME_LIB)/libgame_GUIControls.a $(GAME_LIB)/libgame_DClient.a \
               $(GAME_LIB)/libgame_NMWrapper.a \
               $(GAME_LIB)/libgame_UiLib.a $(GAME_LIB)/libgame_TinyXML.a $(GAME_LIB)/libgame_CAHashLib.a
$(GAME_OUT)/CShell.dylib: $(G_CShell_OBJS) $(CSHELL_LIBS) $(GAME_SUPPORT_DEPS)
	@mkdir -p $(dir $@)
	@echo "  LD      CShell.dylib"
	@syms=$$(nm -u $(G_CShell_OBJS) $(CSHELL_LIBS) 2>/dev/null | grep '^__ZN11D3D9MDevice' | sort -u | sed 's/^/-Wl,-U,/'); \
	$(CXX) $(GAME_LDFLAGS) -install_name @rpath/CShell.dylib -o $@ $(G_CShell_OBJS) \
	    $(CSHELL_LIBS) $(GAME_SUPPORT_LINK) $(CSHELL_FRAMEWORKS) $$syms

clientfx: $(GAME_OUT)/ClientFx.dylib
object: $(GAME_OUT)/Object.dylib
cshell: $(GAME_OUT)/CShell.dylib
game: clientfx object cshell
.PHONY: clientfx object cshell game

# Each object's compiler output (warnings) is kept next to it: build/obj/game/<Mod>/<path>.log
# make game-k : compile everything that compiles (make -k); mk/game_errors.sh summarizes the logs.
game-k:
	-@$(MAKE) --no-print-directory -k $(foreach M,$(GAME_MODULES),game-objs-$(M)) > $(BUILD)/game-k.log 2>&1
	@sh mk/game_errors.sh
.PHONY: game-k

# The headless engine test loads the game modules (engine/tools/ca_engine_headless.cpp steps 6-8),
# and `make` builds them with everything else.
engine-test: game
all: game

# ca_server_test's game side (`make ENGINE_RENDERER=d3d server-test`, mk/engine.mk): the network
# structures and server shell accessors it uses, compiled exactly like an Object.dylib source
# (Object_Client's flags and precompiled header) so they have the module's layout.
$(SERVER_TEST_GAME_OBJ): PCH_INC = $(G_Object_PCHINC)
$(SERVER_TEST_GAME_OBJ): engine/tools/ca_server_test_game.cpp $(FLAGS_STAMP) | $(GAME_STAGE_STAMP) $(GAME_PCHDIR)/stdafx.h
	@mkdir -p $(dir $@)
	@echo "  CXX     [Object] engine/tools/ca_server_test_game.cpp"
	@$(CXX) $(CXXSTD) $(G_Object_FLAGS) -c $< -o $@ 2>$(@:.o=.log) || { head -c 4000 $(@:.o=.log); exit 1; }
ALL_OBJS += $(SERVER_TEST_GAME_OBJ)

# ---- checks on the built modules (part of `make test`) -------------------------------------------
# mk/game_check.sh: no Parsexml:: code (CShell defines UiLib's ::LoadScreenXml::LoadFile), no libc++
# wide iostream symbols (4-byte wchar_t inside libc++; an error since WP-GAMEFIX B14,
# GAME_WSTREAM_CHECK=warn only reports), no other wchar_t-sized libc++/libSystem import, and for
# CA_CONFIG=final no Release-only file names (Test_CartList).
GAME_WSTREAM_CHECK ?= error
game-check: $(GAME_OUT)/ClientFx.dylib $(GAME_OUT)/Object.dylib $(GAME_OUT)/CShell.dylib
	@sh mk/game_check.sh $(GAME_OUT) $(CA_CONFIG) $(GAME_WSTREAM_CHECK)
test: game-check
.PHONY: game-check

# ---- make abi-check: interface vtable layouts (PLAN_1TO1.md 2.2 item 3) --------------------------
# mk/abi/abi_probe.cpp compiled with the engine's flags, CShell's and Object's (their PCH included),
# each for Final_BR and Release_BR (RELEASE_BR_DEFS overridden per target: the configured objects
# and the flags stamp are not touched); mk/abi_check.sh requires the six vtable dumps to be equal.
ABI_DIR := $(BUILD)/abi
ABI_PROBE := mk/abi/abi_probe.cpp
ABI_DUMPS := $(ABI_DIR)/engine$(ENG_VARIANT)-final.txt $(ABI_DIR)/engine$(ENG_VARIANT)-release.txt \
             $(ABI_DIR)/game-final.txt $(ABI_DIR)/game-release.txt \
             $(ABI_DIR)/object-final.txt $(ABI_DIR)/object-release.txt
ABI_DUMP_FLAGS := -Xclang -fdump-vtable-layouts -c -o /dev/null -w
$(filter %-final.txt,$(ABI_DUMPS)): RELEASE_BR_DEFS = $(RELEASE_BR_BASE_DEFS) $(FINAL_BR_EXTRA_DEFS)
$(filter %-release.txt,$(ABI_DUMPS)): RELEASE_BR_DEFS = $(RELEASE_BR_BASE_DEFS)
$(ABI_DIR)/engine$(ENG_VARIANT)-%.txt: $(ABI_PROBE) $(FLAGS_STAMP) | $(STAGED_ALL)
	@mkdir -p $(dir $@)
	@echo "  ABI     engine$(ENG_VARIANT) $*"
	@$(CXX) $(CXXSTD) $(filter-out $(DEPFLAGS),$(ENGINE_CFLAGS)) $(ABI_DUMP_FLAGS) $< > $@
$(ABI_DIR)/game-%.txt: $(ABI_PROBE) $(FLAGS_STAMP) | $(GAME_STAGE_STAMP) $(GAME_PCHDIR)/stdafx.h
	@mkdir -p $(dir $@)
	@echo "  ABI     game (CShell) $*"
	@$(CXX) $(CXXSTD) $(filter-out $(DEPFLAGS),$(G_CShell_FLAGS)) $(G_CShell_PCHINC) $(ABI_DUMP_FLAGS) $< > $@
$(ABI_DIR)/object-%.txt: $(ABI_PROBE) $(FLAGS_STAMP) | $(GAME_STAGE_STAMP) $(GAME_PCHDIR)/stdafx.h
	@mkdir -p $(dir $@)
	@echo "  ABI     game (Object) $*"
	@$(CXX) $(CXXSTD) $(filter-out $(DEPFLAGS),$(G_Object_FLAGS)) $(G_Object_PCHINC) $(ABI_DUMP_FLAGS) $< > $@
abi-check: $(ABI_DUMPS)
	@sh mk/abi_check.sh $(ABI_DUMPS)
.PHONY: abi-check

# ---- make final-audit: the _FINAL audit of the staged engine + game trees (mk/final_audit.py) ------
final-audit: $(GAME_STAGE_STAMP)
	@python3 mk/final_audit.py -v --build "$(BUILD)" > $(BUILD)/final-audit.txt
	@grep "^#" $(BUILD)/final-audit.txt; \
	awk '/^[^ #]/ {f=$$1} /  F:[0-9]+ (win32|crt|path|key) / {if (f != last) {print f; last = f} print}' \
	    $(BUILD)/final-audit.txt | head -60; \
	echo "(full list: $(BUILD)/final-audit.txt)"
.PHONY: final-audit

# ---- make shorten-report: -Wshorten-64-to-32 over the game modules (report only) -----------------
shorten-report: $(foreach M,$(GAME_MODULES),$(G_$(M)_SHORTEN))
	@python3 mk/shorten_report.py $(SHORTEN_DIR) > $(BUILD)/shorten-64-to-32.txt
	@head -30 $(BUILD)/shorten-64-to-32.txt; echo "(full report: $(BUILD)/shorten-64-to-32.txt)"
.PHONY: shorten-report
