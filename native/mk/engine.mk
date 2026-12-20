# mk/engine.mk - Phase 3: the LithTech engine core (everything except the D3D renderer, sound
# driver, video and input) as static libraries, plus the headless test executable.
#
# Sources are compiled from a staged copy of the whole engine tree ($(STAGE)/...), so a patch to
# any header (patches/<SRC-relative path>.patch) is seen consistently by every module.
# The macOS platform layer lives in engine/sys/mac/ (native code, not staged); it is put in front
# of the include path so that its headers shadow the ones in kernel/src/sys/win and
# shared/src/sys/win, and the patched redirector headers (dsys.h, systhread.h, ...) select
# "sys/mac/..." when __APPLE__ is defined.
#
# Module source lists follow ENGINE/runtime/winbuild/Engine/EXE_Engine.vcxproj (+ Lib_UI,
# Lib_NullRender, Lib_Physics); the files that are replaced by engine/sys/mac or not built are
# listed next to each module with the reason.
#
#   make engine-libs        build/lib/libeng_*.a
#   make engine             + build/bin/ca_engine_headless
#   make engine-test        run it against a fresh APFS clone of the game install (CA_GAME_ROOT=...)

ER   := ENGINE/runtime
ESRC := $(STAGE)

# ---- staging of the engine tree ---------------------------------------------------------------
# LIBS/WinLicenseSDK: CWSInterfaceImpl (engine/sys/mac/wsinterface_mac.cpp) is built from the same
# staged CA_WinlicenseSDK.h / CA_VMMacro.h as CShell's CWSInterface (also staged by mk/game.mk).
ENGINE_STAGE_DIRS := $(ER)/client $(ER)/controlfilemgr $(ER)/kernel $(ER)/lithtemplate $(ER)/model \
                     $(ER)/physics $(ER)/server $(ER)/shared $(ER)/sound $(ER)/ui $(ER)/world \
                     $(ER)/render_a $(ER)/render_b ENGINE/sdk/inc ENGINE/libs/rezmgr ENGINE/libs/ltmem \
                     LIBS/Common LIBS/tinyxml LIBS/snappy-1.1.2 LIBS/stdlith LIBS/lith LIBS/CryptMgr \
                     LIBS/DebugMgr LIBS/WinLicenseSDK SHARED
ENGINE_STAGED := $(addprefix $(STAGE)/,$(shell cd $(SRC) && find $(ENGINE_STAGE_DIRS) -type f \
                   \( -name '*.c' -o -name '*.cpp' -o -name '*.cc' -o -name '*.h' -o -name '*.hpp' -o -name '*.inl' \) \
                   -not -path '*/Debug/*' | sort))
STAGED_ALL += $(ENGINE_STAGED)

engine-stage: $(ENGINE_STAGED)
.PHONY: engine-stage

# ---- renderer variant --------------------------------------------------------------------------
# ENGINE_RENDERER=null (default, Phase 3): render_a/render_b are not linked, the null renderer +
#   engine/sys/mac/render_link_null.cpp stand in, and DE_HEADLESS_CLIENT - the original LithTech
#   switch that compiles out direct D3D device calls (winconsole_impl.cpp) - is defined; the port
#   uses it for the few other engine-side device calls as well (see patches/).
# ENGINE_RENDERER=d3d (Phase 5): the engine's own D3D9 renderer (render_a + render_b +
#   ltrendermgr_impl) on native/d3d9metal, a Cocoa window (engine/sys/mac/*.mm) and CoreText text.
#   Objects and libraries go to separate directories (build/obj/eng-d3d, build/obj/engmac-d3d,
#   build/lib/d3d), so both variants can be built side by side without `make clean`.
ENGINE_RENDERER ?= null
ifeq ($(ENGINE_RENDERER),d3d)
ENG_VARIANT := -d3d
ENG_LIBDIR  := $(LIBDIR)/d3d
else ifeq ($(ENGINE_RENDERER),null)
ENG_VARIANT :=
ENG_LIBDIR  := $(LIBDIR)
else
$(error ENGINE_RENDERER must be null or d3d)
endif
ENG_OBJDIR    := $(OBJDIR)/eng$(ENG_VARIANT)
ENG_MACOBJDIR := $(OBJDIR)/engmac$(ENG_VARIANT)
ENGINE_HEADLESS_DEFS := $(if $(filter null,$(ENGINE_RENDERER)),-DDE_HEADLESS_CLIENT)
# d3d: every engine TU sees the Win32 display-device API of render_a (render_mac.h: DEVMODE, ...),
# the d3d9metal API and the window layer's C interface (many engine files include render_a headers).
ENGINE_RENDER_FORCE := $(if $(filter d3d,$(ENGINE_RENDERER)),-include engine/sys/mac/render/render_mac.h)

# ---- flags ---------------------------------------------------------------------------------
# Final_BR (CA_CONFIG=final, default) or Release_BR configuration (mk/contents.mk) + EXE_Engine
# defines. Final: _FINAL/__FINAL - the engine runs its built-in szConfigLines (concommand.cpp:
# 128 AddAction, enabledevice, default bindings) instead of reading autoexec.cfg, Final console
# (IsBlockCommand), no frame counters. The renderer-facing code keeps __D3D/__D3DREND so
# RenderStruct and the model/texture paths match what render_a (on d3d9metal) expects.
ENGINE_DEFS = -DDE_CLIENT_COMPILE -DDE_LOCAL_SERVERBIND -DDIRECTENGINE_COMPILE -D__D3D -D__D3DREND \
               $(RELEASE_BR_DEFS) -D_SECURE_SCL=0 $(CONTENTS_BR_DEFS) $(ENGINE_HEADLESS_DEFS)
# (CONTENTS_BR_DEFS: mk/contents.mk - Release_BR.vsprops inherits Contents_BR.vsprops; some of these
#  switches change engine <-> game interfaces (IClientShell), so engine and game use the same set.)

# 64-bit truncation must never compile silently (also part of $(WARN), mk/config.mk; repeated
# here for the snappy rule, which does not use $(WARN)'s MSVC-noise suppressions).
ENGINE_WERROR := -Werror=pointer-to-int-cast -Werror=void-pointer-to-int-cast -Werror=int-to-pointer-cast

# Direct3D 9 headers: the D3D9-on-Metal API of native/d3d9metal (d3d9m*.h, through the <d3d9.h>
# shell in engine/sys/mac/d3d9m_shell) when it is present, otherwise the type-only subset in
# engine/sys/mac/d3dshim. Either way the engine core makes no device calls while the renderer is
# the null renderer. Switching rebuilds nothing automatically: run `make clean`.
D3D9M_INC := d3d9metal/include
D3D_INC := $(if $(wildcard $(D3D9M_INC)/d3d9m_names.h),-Iengine/sys/mac/d3d9m_shell -I$(D3D9M_INC),-Iengine/sys/mac/d3dshim)


# Include path, in the order of EXE_Engine.vcxproj, with the macOS layer in front.
ENGINE_INC := -Iengine/sys/mac -Iengine $(D3D_INC) \
  $(addprefix -I$(ESRC)/,LIBS/stdlith LIBS/lith ENGINE/libs/rezmgr $(ER)/controlfilemgr $(ER)/lithtemplate \
     $(ER)/client/src $(ER)/kernel/mem/src $(ER)/kernel/io/src $(ER)/kernel/src $(ER)/kernel/src/sys/win \
     $(ER)/model/src $(ER)/sound/src $(ER)/server/src $(ER)/shared/src/sys/win $(ER)/shared/src $(ER)/world/src \
     ENGINE/sdk/inc $(ER)/kernel/net/src $(ER)/render_b/src $(ER)/ui/src $(ER)/physics/src \
     $(ER)/render_a/src/sys/d3d ENGINE/sdk/inc/physics LIBS LIBS/CryptMgr LIBS/tinyxml SHARED \
     LIBS/DebugMgr LIBS/Common LIBS/snappy-1.1.2)

ENGINE_CFLAGS = $(CODEGEN) $(WARN) $(ENGINE_WERROR) $(DEFS) $(ENGINE_DEFS) $(COMPAT_INC) $(ENGINE_INC) \
                $(FORCE_INC) $(SDK_FORCE) $(ENGINE_RENDER_FORCE) $(SDK_FLAGS) $(DEPFLAGS)

# ---- module source lists (paths relative to $(SRC)) ----------------------------------------
eng_sdk_SRCS := $(addprefix ENGINE/sdk/inc/,lterror.cpp ltmodule.cpp ltobjref.cpp ltquatbase.cpp)

eng_shared_SRCS := $(addprefix $(ER)/shared/src/,bdefs_engine.cpp classbind.cpp collision.cpp compress.cpp \
    concommand.cpp conparse.cpp debuggeometry.cpp dhashtable.cpp dtxmgr.cpp engine_vars.cpp findobj.cpp \
    ftclient.cpp ftserv.cpp gamemath.cpp genericprop_setup.cpp genltstream.cpp geometry.cpp geomroutines.cpp \
    impl_common.cpp lightmap_compress.cpp lightmap_planes.cpp ltmessage.cpp lttimer.cpp model_instance.cpp \
    motion.cpp moveobject.cpp moveplayer.cpp objectmgr.cpp parse_world_info.cpp pixelformat.cpp ratetracker.cpp \
    spritecontrolimpl.cpp stacktrace.cpp stdlterror.cpp strtools.cpp version_info.cpp interface_linkage.cpp \
    modellt_impl.cpp modelmanip_impl.cpp shared_iltcommon.cpp shared_iltphysics.cpp transformlt_impl.cpp) \
    $(ER)/shared/src/sys/win/dstreamopenqueuemgr.cpp \
    $(eng_sdk_SRCS) $(ER)/controlfilemgr/controlfilemgr.cpp \
    LIBS/Common/CA_ThreadingUtil.cpp LIBS/Common/CA_ThreadPool.cpp LIBS/Common/FilePathUtil.cpp
# not built: shared/src/sys/win/HttpPost.cpp, CA_HttpUploader.cpp (WinInet crash/statistics upload)

eng_kernel_SRCS := $(addprefix $(ER)/kernel/src/,debugging.cpp icommandlineargs.cpp) \
    $(addprefix $(ER)/kernel/src/sys/win/,CA_ThreadPoolInterface.cpp dutil.cpp interface_helpers.cpp bindmgr.cpp \
        CA_LocaleLanguageCode.cpp \
        load_pcx.cpp render.cpp streamsim.cpp stringmgr.cpp version_resource.cpp) \
    $(ER)/kernel/mem/src/ltmemory.cpp $(ER)/kernel/mem/src/sys/win/de_memory.cpp \
    $(addprefix $(ER)/kernel/net/src/,localdriver.cpp netmgr.cpp packet.cpp QueuedPacketRead.cpp \
        UDPPacketInternals.cpp waitpackets.cpp) \
    $(addprefix $(ER)/kernel/net/src/sys/win/,udpdriver.cpp UDPDriverInternals.cpp UDPSession.cpp)

# kernel files of EXE_Engine NOT compiled (replaced or deferred):
#   client.cpp (WinMain, window, message loop)   -> engine/sys/mac/client_mac.cpp + engine/tools/ca_engine_headless.cpp
#   dsys_interface.cpp                           -> engine/sys/mac/dsys_interface.cpp
#   de_file.cpp                                  -> engine/sys/mac/de_file.cpp
#   lthread ltthread counter timemgr systeminfo ltlibraryloader bindmgr -> engine/sys/mac (pthreads, mach, dlopen)
#   input.cpp InputSim.cpp (DirectInput)         -> engine/sys/mac/input_null.cpp        (TODO: Cocoa input)
#   videomgr.cpp binkvideomgrimpl.cpp (Bink)     -> headless: engine/sys/mac/video_null.cpp; d3d: built
#                                                   unchanged on the native binkw32 (mk/sound.mk VIDEO_*)
#   ltrendermgr_impl.cpp (D3D device calls)      -> engine/sys/mac/render_link_null.cpp  (until render_a links)
#   text_mgr dib_dc_mgr font_res_mgr string_texture_mgr sys_font_mgr system_font
#   international_features lt_cursor_impl (GDI/IME/cursor) -> stubs                     (TODO: CoreText/Cocoa)
#   CA_DebugManagerClient ceTracer TiEACInstance TiXignCode CA_LocaleLanguageCode CA_URLDownloader
#                                                (crash reporting, anti-cheat, WinInet)  -> stubs where referenced

eng_client_SRCS := $(addprefix $(ER)/client/src/,CA_ClientUserInfo.cpp client_formatmgr.cpp client_graphmgr.cpp \
    client_received_snapshots.cpp client_ticks.cpp clientde_impl.cpp clientmgr.cpp clientshell.cpp \
    cmoveabstract.cpp cnet.cpp cobject.cpp console.cpp consolecommands.cpp cutil.cpp de_object_interpolation.cpp \
    debuggraphmgr.cpp errorlog.cpp linesystem.cpp ltbenchmark_impl.cpp ltinfo_impl.cpp ltmessage_client.cpp \
    memorywatch.cpp particlesystem.cpp polygrid.cpp setupobject.cpp shellnet.cpp shelltransfer.cpp shellutil.cpp \
    sprite.cpp volumeeffect.cpp world_client_bsp.cpp client_filemgr.cpp client_iltmodel.cpp \
    client_modelmanip.cpp client_iltcommon.cpp client_iltphysics.cpp client_iltvideomgr.cpp) \
    $(addprefix $(ER)/client/src/sys/win/,winclientde_impl.cpp winconsole_impl.cpp)

eng_server_SRCS := $(addprefix $(ER)/server/src/,classmgr.cpp interlink.cpp ltmessage_server.cpp s_client.cpp \
    s_client_objupdateinfo.cpp s_concommand.cpp s_intersect.cpp s_net.cpp s_object.cpp server_consolestate.cpp \
    server_extradata.cpp server_filemgr.cpp serverde_impl.cpp serverevent.cpp servermgr.cpp serverobj.cpp \
    smoveabstract.cpp soundtrack.cpp world_server_bsp.cpp server_iltmodel.cpp server_modelmanip.cpp \
    server_iltcommon.cpp server_iltphysics.cpp server_iltsoundmgr.cpp)

eng_model_SRCS := $(addprefix $(ER)/model/src/,animtracker.cpp model.cpp model_load.cpp model_manager.cpp \
    model_memory.cpp model_sharing_manager.cpp modelallocations.cpp transformmaker.cpp) \
    $(ER)/model/src/sys/d3d/d3d_model_load.cpp

eng_world_SRCS := $(addprefix $(ER)/world/src/,de_mainworld.cpp de_nodes.cpp de_objects.cpp fullintersectline.cpp \
    intersect_line.cpp intersectsweptsphere.cpp light_table.cpp world_tree.cpp world_blind_object_data.cpp \
    world_blocker_data.cpp world_blocker_math.cpp world_particle_blocker_data.cpp world_shared_bsp.cpp)

# Lib_Physics: not part of EXE_Engine (built for the game modules; not linked into the engine).
eng_physics_SRCS := $(addprefix $(ER)/physics/src/,aabb.cpp aabb_tree.cpp build_aabb.cpp collision_data.cpp \
    collision_notify.cpp collision_object.cpp collision_stream.cpp coordinate_frame.cpp cylinder.cpp gjk.cpp \
    lt_collision_mgr.cpp math_phys.cpp move_object.cpp obb.cpp quaternion.cpp rigid_body.cpp sphere.cpp triangle.cpp)

eng_sound_SRCS := $(addprefix $(ER)/sound/src/,soundbuffer.cpp sounddata.cpp soundinstance.cpp wave.cpp soundmgr.cpp)

# not built: ui/src/sys/d3d/cuidebug.cpp (D3D debug overlay). cuivectorfont.cpp builds against the
# GDI stubs of compat/win32_user.h: vector fonts render nothing until the CoreText backend exists.
eng_ui_SRCS := $(addprefix $(ER)/ui/src/,cuibitmapfont.cpp cuifont_impl.cpp cuifontmanager.cpp \
    cuiformattedpolystring.cpp cuiformattedpolystring_impl.cpp cuipolystring.cpp cuipolystring_impl.cpp \
    cuirenderstate.cpp cuivectorfont.cpp)

# The null renderer stands in for render_a (completed by engine/sys/mac/nullrender_mac.cpp).
# not built: render_b/src/sys/d3d/d3ddrawprim.cpp, d3dtexinterface.cpp (D3D device; Phase 5).
eng_nullrender_SRCS := $(ER)/render_a/src/sys/nulldib/nullrender.cpp

# ENGINE_RENDERER=d3d: render_a (LIB_D3DRender.vcxproj, all 77 files) + render_b (EXE_Engine's
# d3ddrawprim, d3dtexinterface) on native/d3d9metal. (render_b/NDownloader.cpp is not in any project.)
RA := $(ER)/render_a/src/sys/d3d
eng_render_SRCS := $(addprefix $(RA)/,3d_ops.cpp aabb.cpp common_draw.cpp common_init.cpp common_stuff.cpp \
    d3d_device.cpp d3d_device_wrapper.cpp d3d_draw.cpp d3d_drawsky.cpp d3d_init.cpp d3d_optimizedsurface.cpp \
    d3d_renderblock.cpp d3d_rendershader_dynamiclight.cpp d3d_rendershader_glow.cpp d3d_rendershader_gouraud.cpp \
    d3d_rendershader_gouraud_fullbright.cpp d3d_rendershader_lightmap.cpp d3d_renderstatemgr.cpp \
    d3d_renderstyle.cpp d3d_renderstyleinterface.cpp d3d_renderworld.cpp d3d_renderworld_occluder.cpp \
    d3d_shell.cpp d3d_surface.cpp d3d_texture.cpp d3d_utils.cpp d3d_viewparams.cpp d3dmeshrendobj_rigid.cpp \
    d3dmeshrendobj_skel.cpp d3dmeshrendobj_vertanim.cpp devicelightlist.cpp dirtyrect.cpp draw_canvas.cpp \
    drawlight.cpp drawlinesystem.cpp drawmodel.cpp drawobjects.cpp drawparticles.cpp drawparticles_A.cpp \
    drawpolygrid.cpp drawsky.cpp drawsprite.cpp drawvolumeeffects.cpp drawworldmodel.cpp DynamicVBManager.cpp \
    LTEffectImpl.cpp LTEffectInclude.cpp lteffectshadermgr.cpp ltpixelshadermgr.cpp LTShaderDeviceStateImp.cpp \
    ltvertexshadermgr.cpp memstats_world.cpp modeldebug.cpp objectgroupmgr.cpp precompile.cpp \
    relevantlightlist.cpp rendererconsolevars.cpp rendererframestats.cpp renderlight.cpp rendermodelinfolist.cpp \
    rendermodelpiecelist.cpp rendershadowlist.cpp renderstylelookuptables.cpp renderstylemap.cpp rendertarget.cpp \
    rendertargetmgr.cpp screenglowmgr.cpp setupmodel.cpp setuptouchinglights.cpp tagnodes.cpp \
    VertexBufferController.cpp modelshadowshader.cpp texturescriptinstance.cpp texturescriptinterpreter.cpp \
    texturescriptmgr.cpp texturescriptvarmgr.cpp) \
    $(ER)/render_a/src/sys/shadows/d3dshadowtexture.cpp \
    $(ER)/render_b/src/sys/d3d/d3ddrawprim.cpp $(ER)/render_b/src/sys/d3d/d3dtexinterface.cpp

# native/d3d9metal, compiled into this build tree (its own Makefile/build dir stay untouched)
D3D9M_DIR := d3d9metal
eng_d3d9metal_SRCS := $(sort $(wildcard $(D3D9M_DIR)/src/*.cpp $(D3D9M_DIR)/src/*.mm))

eng_snappy_SRCS := $(addprefix LIBS/snappy-1.1.2/,snappy.cc snappy-sinksource.cc snappy-stubs-internal.cc)

# macOS platform layer (engine/sys/mac/*.cpp, native sources).
# d3d: + the Cocoa window / CoreText / cursor layer (*.mm and engine/sys/mac/render/*.cpp); the
# headless-only stand-ins (null renderer completion, render_a link stubs, text stubs) are left out.
# d3d also: the client application layer (engine/sys/mac/app: Win32 windows/messages on Cocoa,
# DirectInput 8 on Cocoa events, RunClientApp); input_null.cpp gives way to the engine's own
# InputMgr (kernel input.cpp).
SYSMAC_NULL_ONLY := engine/sys/mac/nullrender_mac.cpp engine/sys/mac/render_link_null.cpp engine/sys/mac/text_null.cpp \
                    engine/sys/mac/input_null.cpp
ifeq ($(ENGINE_RENDERER),d3d)
eng_sysmac_SRCS := $(filter-out $(SYSMAC_NULL_ONLY) $(SOUND_SYSMAC_EXCLUDE) $(VIDEO_SYSMAC_EXCLUDE),$(wildcard engine/sys/mac/*.cpp)) \
                   $(wildcard engine/sys/mac/*.mm) $(wildcard engine/sys/mac/render/*.cpp engine/sys/mac/render/*.mm) \
                   $(wildcard engine/sys/mac/app/*.cpp) $(VIDEO_SYSMAC_SRCS)
# + the kernel's renderer manager, its GDI text code (on engine/sys/mac/render/gdi_coretext.cpp) and
# the DirectInput input manager (on engine/sys/mac/app/dinput_mac.cpp)
eng_kernel_SRCS += $(addprefix $(ER)/kernel/src/sys/win/,ltrendermgr_impl.cpp text_mgr.cpp dib_dc_mgr.cpp \
                   font_res_mgr.cpp string_texture_mgr.cpp sys_font_mgr.cpp system_font.cpp lt_cursor_impl.cpp \
                   input.cpp) \
                   $(addprefix $(ER)/kernel/src/sys/win/,$(VIDEO_KERNEL_SRCS))
ENGINE_RENDER_MODULES := eng_render eng_d3d9metal
else
eng_sysmac_SRCS := $(filter-out $(SOUND_SYSMAC_EXCLUDE),$(wildcard engine/sys/mac/*.cpp))
ENGINE_RENDER_MODULES := eng_nullrender
endif

ENGINE_MODULES := eng_shared eng_kernel eng_client eng_server eng_model eng_world eng_physics eng_sound \
                  eng_ui $(ENGINE_RENDER_MODULES) eng_snappy eng_sysmac

# ---- rules ---------------------------------------------------------------------------------
# Objects of staged sources: $(ENG_OBJDIR)/<SRC-relative path>.o ; native (engine/..., d3d9metal/...):
# $(ENG_MACOBJDIR)/<path>.o  (ENG_OBJDIR = build/obj/eng or build/obj/eng-d3d, see above)
eng_obj = $(if $(filter engine/% $(D3D9M_DIR)/%,$(1)),$(ENG_MACOBJDIR)/$(basename $(1)).o,$(ENG_OBJDIR)/$(basename $(1)).o)

$(ENG_OBJDIR)/%.o: $(STAGE)/%.cpp $(FLAGS_STAMP) | $(STAGED_ALL)
	@mkdir -p $(dir $@)
	@echo "  CXX     $*.cpp"
	@$(CXX) $(CXXSTD) $(EXTRA_INC) $(ENGINE_CFLAGS) $(EXTRA_CFLAGS) -c $< -o $@

$(ENG_OBJDIR)/%.o: $(STAGE)/%.cc $(FLAGS_STAMP) | $(STAGED_ALL)
	@mkdir -p $(dir $@)
	@echo "  CXX     $*.cc"
	@$(CXX) $(CXXSTD) $(CODEGEN) $(WARN) $(ENGINE_WERROR) -I$(STAGE)/LIBS/snappy-1.1.2 -Iengine/sys/mac/snappy $(DEPFLAGS) -c $< -o $@

$(ENG_MACOBJDIR)/engine/%.o: engine/%.cpp $(FLAGS_STAMP) | $(STAGED_ALL)
	@mkdir -p $(dir $@)
	@echo "  CXX     engine/$*.cpp"
	@$(CXX) $(CXXSTD) $(EXTRA_INC) $(ENGINE_CFLAGS) $(EXTRA_CFLAGS) -c $< -o $@

# Objective-C++ (Cocoa/Metal/CoreText) files of the platform layer: no ltcompat.h force-include
# (BOOL clashes with Objective-C); they talk to the engine through plain C interfaces.
OBJCXX_FLAGS = $(CODEGEN) -fobjc-arc -Wall -Wno-unused-parameter $(ENGINE_WERROR) -Iengine/sys/mac -I$(D3D9M_INC) $(DEPFLAGS)
$(ENG_MACOBJDIR)/engine/%.o: engine/%.mm $(FLAGS_STAMP)
	@mkdir -p $(dir $@)
	@echo "  OBJCXX  engine/$*.mm"
	@$(CXX) $(CXXSTD) $(OBJCXX_FLAGS) -c $< -o $@

# native/d3d9metal (flags of its own Makefile; -fshort-wchar etc. do not matter: no wchar_t in its API)
D3D9M_CXXFLAGS = $(ARCH) $(OPT) -std=c++17 -Wall -Wno-unused-parameter -Wno-missing-field-initializers \
                 -I$(D3D9M_DIR)/include -I$(D3D9M_DIR)/src $(DEPFLAGS)
$(ENG_MACOBJDIR)/$(D3D9M_DIR)/%.o: $(D3D9M_DIR)/%.cpp $(FLAGS_STAMP)
	@mkdir -p $(dir $@)
	@echo "  CXX     $(D3D9M_DIR)/$*.cpp"
	@$(CXX) $(D3D9M_CXXFLAGS) -c $< -o $@
$(ENG_MACOBJDIR)/$(D3D9M_DIR)/%.o: $(D3D9M_DIR)/%.mm $(FLAGS_STAMP)
	@mkdir -p $(dir $@)
	@echo "  OBJCXX  $(D3D9M_DIR)/$*.mm"
	@$(CXX) $(D3D9M_CXXFLAGS) -fobjc-arc -c $< -o $@

define engine-lib
$(1)_OBJS := $$(foreach s,$$($(1)_SRCS),$$(call eng_obj,$$(s)))
$$(ENG_LIBDIR)/lib$(1).a: $$($(1)_OBJS)
	@mkdir -p $$(dir $$@)
	@echo "  AR      $$(patsubst $$(LIBDIR)/%,%,$$@)"
	@rm -f $$@ && $$(AR) rcs $$@ $$^
$(1): $$(ENG_LIBDIR)/lib$(1).a
.PHONY: $(1)
ALL_OBJS += $$($(1)_OBJS)
endef
$(foreach M,$(ENGINE_MODULES),$(eval $(call engine-lib,$(M))))

# Per-module include overrides (searched before the common engine path).
# physics was its own project (Lib_Physics): its "aabb.h" is sdk/inc/physics/aabb.h, not render_a's.
$(eng_physics_OBJS): EXTRA_INC := -I$(ESRC)/ENGINE/sdk/inc/physics -DLT_MEM_TYPE_PHYSICS=LT_MEM_TYPE_MISC
$(eng_physics_OBJS): EXTRA_CFLAGS := -include ltmem.h
# render_a was its own project (LIB_D3DRender): '.' and model/src/sys/d3d on the include path.
$(eng_render_OBJS): EXTRA_INC := -I$(ESRC)/$(ER)/model/src/sys/d3d -Iengine/sys/mac/render -DMODEL_SUPPORT_ABC
# ILTCursor on NSCursor (d3d only; the file is not built for the headless engine)
$(call eng_obj,$(ER)/kernel/src/sys/win/lt_cursor_impl.cpp): EXTRA_CFLAGS := -include engine/sys/mac/render/cursor_mac.h
# input.cpp: DirectInput 8 on Cocoa (its own #include "dinput.h" finds compat's DIK-only header)
$(call eng_obj,$(ER)/kernel/src/sys/win/input.cpp): EXTRA_CFLAGS := -include engine/sys/mac/app/dinput_mac.h
$(filter $(ENG_MACOBJDIR)/engine/sys/mac/app/%,$(eng_sysmac_OBJS)): EXTRA_INC := -Iengine/sys/mac/app
# Bink (d3d; mk/sound.mk, WP-MEDIA): the engine's videomgr.cpp/binkvideomgrimpl.cpp unchanged with
# RAD's headers on their Win32 branch, and the native binkw32 they load
$(foreach f,$(VIDEO_KERNEL_SRCS),$(call eng_obj,$(ER)/kernel/src/sys/win/$(f))): EXTRA_INC := $(VIDEO_BINKMGR_INC)
$(foreach f,$(VIDEO_KERNEL_SRCS),$(call eng_obj,$(ER)/kernel/src/sys/win/$(f))): EXTRA_CFLAGS := $(VIDEO_BINKMGR_CFLAGS)
$(foreach f,$(filter %.cpp,$(VIDEO_SYSMAC_SRCS)),$(call eng_obj,$(f))): EXTRA_INC := $(VIDEO_SHIM_INC)
$(foreach f,$(filter %.cpp,$(VIDEO_SYSMAC_SRCS)),$(call eng_obj,$(f))): EXTRA_CFLAGS := $(VIDEO_SHIM_CFLAGS)
# the Bink 1 decoder is standalone C++ (Accelerate; no Win32 compat force-include): its own flags
$(call eng_obj,engine/sys/mac/bink_shim/bink_decoder.cpp): engine/sys/mac/bink_shim/bink_decoder.cpp $(FLAGS_STAMP)
	@mkdir -p $(dir $@)
	@echo "  CXX     engine/sys/mac/bink_shim/bink_decoder.cpp"
	@$(CXX) $(MEDIA_CXXFLAGS) $(ENGINE_WERROR) -c $< -o $@
$(call eng_obj,engine/sys/mac/sound_null.cpp): EXTRA_INC := $(SOUND_NULL_INC)
# files that rely on the windows.h min/max macros
$(call eng_obj,$(ER)/client/src/sys/win/winconsole_impl.cpp): EXTRA_CFLAGS := -include $(COMPAT)/include/ltcompat_minmax.h

ENGINE_LIBS := $(ENGINE_MODULES)
engine-libs: $(foreach M,$(ENGINE_LIBS),$(ENG_LIBDIR)/lib$(M).a)
.PHONY: engine-libs

# ---- ca_engine_headless (null) / ca_engine_window (d3d) ------------------------------------------
# All engine modules are linked whole (-force_load): the engine registers its interface
# implementations through static constructors (define_interface), which nothing references
# directly - exactly like the Windows build, which linked the engine sources into one exe.
# physics is not part of EXE_Engine (it is a standalone library), so it is not linked here.
ENGINE_SUPPORT_LIBS := ltmem rezmgr ButeMgr CryptMgr stdlith lith ltcompat
ENGINE_SUPPORT_LINK := -L$(LIBDIR) -lltmem -lrezmgr -lButeMgr -lCryptMgr -lstdlith -llith -lltcompat
LINKED_ENGINE_LIBS := eng_shared eng_kernel eng_client eng_server eng_model eng_world eng_sound eng_ui \
                      $(ENGINE_RENDER_MODULES) eng_snappy eng_sysmac
LINKED_ENGINE_DEPS := $(foreach M,$(LINKED_ENGINE_LIBS),$(ENG_LIBDIR)/lib$(M).a) \
                      $(foreach L,$(ENGINE_SUPPORT_LIBS),$(LIBDIR)/lib$(L).a)
LINKED_ENGINE_LINK := $(foreach M,$(LINKED_ENGINE_LIBS),-Wl,-force_load,$(ENG_LIBDIR)/lib$(M).a) $(ENGINE_SUPPORT_LINK)
# + the sound backend (mk/sound.mk: native/sound on CoreAudio, or nothing for ENGINE_SOUND=null)
LINKED_ENGINE_DEPS += $(SOUND_DEPS)
LINKED_ENGINE_LINK += $(SOUND_LINK)

# ca_server_test's game side (compiled by mk/game.mk with Object.dylib's flags)
SERVER_TEST_GAME_OBJ := $(ENG_MACOBJDIR)/engine/tools/ca_server_test_game.o

ifeq ($(ENGINE_RENDERER),d3d)
ENGINE_FRAMEWORKS := -framework Cocoa -framework Metal -framework QuartzCore -framework CoreText \
                     -framework CoreGraphics -framework ImageIO -framework CoreServices -framework Foundation \
                     $(VIDEO_FRAMEWORKS)
WINDOW_OBJ := $(call eng_obj,engine/tools/ca_engine_window.cpp)
ALL_OBJS += $(WINDOW_OBJ)
# the world test (--world) reads the render_a world it loaded (render_a's own include paths)
$(WINDOW_OBJ): EXTRA_INC := -I$(ESRC)/$(RA) -I$(ESRC)/$(ER)/model/src/sys/d3d -Iengine/sys/mac/render

$(BINDIR)/ca_engine_window: $(WINDOW_OBJ) $(LINKED_ENGINE_DEPS)
	@mkdir -p $(dir $@)
	@echo "  LD      ca_engine_window"
	@$(CXX) $(LDFLAGS) -o $@ $(WINDOW_OBJ) $(LINKED_ENGINE_LINK) $(ENGINE_FRAMEWORKS)

# The native client (Engine.exe), the input test and the Final configuration test (ca_config_test:
# szConfigLines against the real DirectInput-on-Cocoa devices, B23).
CLIENT_OBJ := $(call eng_obj,engine/tools/combatarms_main.cpp)
INPUT_TEST_OBJ := $(call eng_obj,engine/tools/ca_input_test.cpp)
CONFIG_TEST_OBJ := $(call eng_obj,engine/tools/ca_config_test.cpp)
ALL_OBJS += $(CLIENT_OBJ) $(INPUT_TEST_OBJ) $(CONFIG_TEST_OBJ)
$(CLIENT_OBJ) $(INPUT_TEST_OBJ) $(CONFIG_TEST_OBJ): EXTRA_INC := -Iengine/sys/mac/app

$(BINDIR)/CombatArms: $(CLIENT_OBJ) $(LINKED_ENGINE_DEPS)
	@mkdir -p $(dir $@)
	@echo "  LD      CombatArms"
	@$(CXX) $(LDFLAGS) -o $@ $(CLIENT_OBJ) $(LINKED_ENGINE_LINK) $(ENGINE_FRAMEWORKS)

$(BINDIR)/ca_input_test: $(INPUT_TEST_OBJ) $(LINKED_ENGINE_DEPS)
	@mkdir -p $(dir $@)
	@echo "  LD      ca_input_test"
	@$(CXX) $(LDFLAGS) -o $@ $(INPUT_TEST_OBJ) $(LINKED_ENGINE_LINK) $(ENGINE_FRAMEWORKS)

$(BINDIR)/ca_config_test: $(CONFIG_TEST_OBJ) $(LINKED_ENGINE_DEPS)
	@mkdir -p $(dir $@)
	@echo "  LD      ca_config_test"
	@$(CXX) $(LDFLAGS) -o $@ $(CONFIG_TEST_OBJ) $(LINKED_ENGINE_LINK) $(ENGINE_FRAMEWORKS)

# The in-process single-play server gate (PLAN_1TO1.md B22, `make ENGINE_RENDERER=d3d server-test`):
# the engine side (engine flags) + ca_server_test_game.o, the game-side structures compiled with
# Object.dylib's flags (rule in mk/game.mk). Built by server-test only (it needs the staged game tree).
SERVER_TEST_OBJ := $(call eng_obj,engine/tools/ca_server_test.cpp)
ALL_OBJS += $(SERVER_TEST_OBJ)

$(BINDIR)/ca_server_test: $(SERVER_TEST_OBJ) $(SERVER_TEST_GAME_OBJ) $(LINKED_ENGINE_DEPS)
	@mkdir -p $(dir $@)
	@echo "  LD      ca_server_test"
	@$(CXX) $(LDFLAGS) -o $@ $(SERVER_TEST_OBJ) $(SERVER_TEST_GAME_OBJ) $(LINKED_ENGINE_LINK) $(ENGINE_FRAMEWORKS)

engine: engine-libs $(BINDIR)/ca_engine_window $(BINDIR)/CombatArms $(BINDIR)/ca_input_test $(BINDIR)/ca_config_test
client: $(BINDIR)/CombatArms
else
# engine/stubs_render_ifaces.cpp: D3D9MDevice members the game modules import (headless only)
# ca_engine_headless_profile.cpp: the profile read of the "display" check, with ButeMgr's flags
HEADLESS_PROFILE_OBJ := $(call eng_obj,engine/tools/ca_engine_headless_profile.cpp)
HEADLESS_OBJ := $(call eng_obj,engine/tools/ca_engine_headless.cpp) $(call eng_obj,engine/stubs_render_ifaces.cpp) \
                $(HEADLESS_PROFILE_OBJ)
ALL_OBJS += $(HEADLESS_OBJ)
$(HEADLESS_PROFILE_OBJ): EXTRA_INC := $(addprefix -I$(STAGE)/LIBS/,ButeMgr stdlith CryptMgr lith)
$(HEADLESS_PROFILE_OBJ): EXTRA_CFLAGS := -D_NOMFC -include $(COMPAT)/msvc_ver.h

$(BINDIR)/ca_engine_headless: $(HEADLESS_OBJ) $(LINKED_ENGINE_DEPS)
	@mkdir -p $(dir $@)
	@echo "  LD      ca_engine_headless"
	@$(CXX) $(LDFLAGS) -o $@ $(HEADLESS_OBJ) $(LINKED_ENGINE_LINK)

engine: engine-libs $(BINDIR)/ca_engine_headless
endif
.PHONY: engine

# make ENGINE_RENDERER=d3d engine-window : boot the engine with its D3D renderer on d3d9metal,
# draw a game texture (ILTDrawPrim), a model and text, save build/engine-window.png, report FPS.
# Offscreen by default (automated runs); CA_WINDOW_ARGS=--window shows the Cocoa window.
# It saves its fixed-function shader keys like d3d_Term to its own file (build/engine-window-keys.bin,
# not the player's cache), so from the second run on d3d_Init's shader warm-up runs too, and it
# fails on any Objective-C object autoreleased without a pool (OBJC_DEBUG_MISSING_POOLS, R4).
ENGINE_WINDOW_FRAMES ?= 300
engine-window:
ifeq ($(ENGINE_RENDERER),d3d)
engine-window: $(BINDIR)/ca_engine_window
	@set -e; out=$(BUILD)/engine-window.log; \
	OBJC_DEBUG_MISSING_POOLS=YES CA_SHADER_KEYS="$(abspath $(BUILD))/engine-window-keys.bin" CA_GAME_ROOT="$(CA_GAME_ROOT)" \
	    $(BINDIR)/ca_engine_window --frames $(ENGINE_WINDOW_FRAMES) \
	    --png "$(abspath $(BUILD))/engine-window.png" $(CA_WINDOW_ARGS) > $$out 2>&1 || status=$$?; \
	grep -E '^(CHECK|ca_engine_window|FPS)|precompiled' $$out || true; \
	if [ -n "$$status" ]; then echo "engine-window: FAILED (exit $$status, full log in $$out)"; exit 1; fi; \
	if grep -q 'MISSING POOLS' $$out; then echo "engine-window: objects autoreleased without a pool (R4, see $$out)"; exit 1; fi; \
	echo "ENGINE WINDOW TEST PASSED (screenshot $(BUILD)/engine-window.png)"
else
	@$(MAKE) --no-print-directory ENGINE_RENDERER=d3d engine-window
endif
.PHONY: engine-window

# make ENGINE_RENDERER=d3d world-test : WP-RENDER (R13/R17/R15). ca_engine_window --world loads Cabin
# Fever's WORLDS\CABINFEVER.DAT from the game's resource trees like a client joining a game, checks the
# render data the engine consumed (114 blocks, 39 world models, 1027 sections, stream end 11222177 -
# the 32-bit child indices of B20), recreates the renderer-relevant server objects (WorldProperties
# fog/sky/FarZ/LightmapTFactor, the sky world model, world models, light groups) and renders Camera00,
# two GameStartPoint views, the reference view and the props scene to build/world-test_*.png, under
# the Metal API validation layer.
# It runs twice with CA_SHADER_KEYS=build/d3d9m_keys.bin: the first run (--cold, validation layer)
# compiles the fixed-function shaders while rendering and saves their keys like d3d_Term does, the
# second (--warm, timed, without the validation layer, which slows pipeline creation down ~40x) must
# compile none of them while rendering because d3d_Init precompiled them (R15), and its worst frame
# must stay under 50 ms. Both runs share one fresh D3D9M_SHADER_SALT, so the OS Metal shader cache
# cannot make the cold run warm (its compiles must take >= 1 ms each). Both fail on an Objective-C
# object autoreleased without a pool (OBJC_DEBUG_MISSING_POOLS, R4; the warm run's precompile runs
# on GCD workers). build/d3d9m_keys.bin can seed a package.
WORLD_TEST_WORLD ?= WORLDS\CABINFEVER.DAT
WORLD_TEST_EXPECT ?= 114,39,1027,11222177
# the original client's view of the north room (Wine/wined3d), compared patch by patch with the
# "reference" shot; the props shot adds a lit character, render styles, a sprite, particles, a poly
# grid, lines and the screen glow pass in front of the first start point
WORLD_TEST_REF ?= $(abspath ../docs/screenshots/fireteam-cabin-fever-start.jpg)
WORLD_TEST_ARGS ?=
world-test:
ifeq ($(ENGINE_RENDERER),d3d)
world-test: $(BINDIR)/ca_engine_window
	@set -e; keys="$(abspath $(BUILD))/d3d9m_keys.bin"; rm -f "$$keys"; \
	salt="world-test-$$$$-$$(date +%s)"; \
	for run in cold warm; do \
	    if [ $$run = warm ]; then out=$(BUILD)/world-test-warm.log; layer=0; \
	    else out=$(BUILD)/world-test.log; layer=1; fi; \
	    status=; \
	    MTL_DEBUG_LAYER=$$layer MTL_DEBUG_LAYER_ERROR_MODE=assert D3D9M_SHADER_SALT="$$salt" OBJC_DEBUG_MISSING_POOLS=YES \
	        CA_SHADER_KEYS="$$keys" CA_GAME_ROOT="$(CA_GAME_ROOT)" \
	        $(BINDIR)/ca_engine_window --world '$(WORLD_TEST_WORLD)' --expect $(WORLD_TEST_EXPECT) \
	        --ref "$(WORLD_TEST_REF)" --png "$(abspath $(BUILD))/world-test.png" --$$run $(WORLD_TEST_ARGS) > $$out 2>&1 \
	        || status=$$?; \
	    echo "-- $$run run"; grep -E '^(CHECK|ca_engine_window|d3d9metal)|precompiled' $$out || true; \
	    if [ -n "$$status" ]; then echo "world-test: FAILED (exit $$status, full log in $$out)"; exit 1; fi; \
	    if grep -q -E 'validateFunctionArguments|MTLValidation|failed assertion' $$out; then echo "world-test: Metal validation errors (see $$out)"; exit 1; fi; \
	    if grep -q 'MISSING POOLS' $$out; then echo "world-test: objects autoreleased without a pool (R4, see $$out)"; exit 1; fi; \
	done; \
	echo "WORLD TEST PASSED (screenshots $(BUILD)/world-test_*.png)"
else
	@$(MAKE) --no-print-directory ENGINE_RENDERER=d3d world-test
endif
.PHONY: world-test

# make ENGINE_RENDERER=d3d client       : build/bin/CombatArms (the native client executable)
# make ENGINE_RENDERER=d3d client-test  : run it offscreen for CLIENT_TEST_FRAMES frames; it must
#   open its window, run the main loop (with or without CShell.dylib), close and exit cleanly
# make ENGINE_RENDERER=d3d input-test   : synthetic NSEvents -> Win32 messages + the engine's InputMgr;
#   CA_CONFIG=final also runs ca_config_test (the engine's szConfigLines enable the real keyboard
#   and mouse; W -> Forward, mouse button 0 -> Fire: B23). `config-test` runs only that part.
CLIENT_TEST_FRAMES ?= 120
ifneq ($(ENGINE_RENDERER),d3d)
client client-test input-test config-test:
	@$(MAKE) --no-print-directory ENGINE_RENDERER=d3d $@
else
client-test: $(BINDIR)/CombatArms
	@set -e; out=$(BUILD)/client-test.log; \
	$(PREPARE_TEST_DATA); \
	CA_GAME_DIR="$(CA_TEST_DATA)" $(BINDIR)/CombatArms -rez Engine.REZ -rez Game -windowtitle "Combat Arms" \
	    -offscreen -quitafter $(CLIENT_TEST_FRAMES) +ShowRunningTime 0 > $$out 2>&1 || status=$$?; \
	grep -E '^CombatArms' $$out || true; \
	if [ -n "$$status" ]; then echo "client-test: FAILED (exit $$status, full log in $$out)"; exit 1; fi; \
	grep -q "closing the window" $$out && grep -q "exit 1$$" $$out || { echo "client-test: no clean close"; exit 1; }; \
	grep -q "renderer: started\|LithTech initialized" $$out || { echo "client-test: renderer/engine did not start"; exit 1; }; \
	echo "CLIENT TEST PASSED"
RUN_CONFIG_TEST = out=$(BUILD)/config-test.log; \
	$(BINDIR)/ca_config_test $(INPUT_TEST_ARGS) > $$out 2>&1 || status=$$?; \
	grep -E '^(CHECK|ca_config_test)' $$out || true; \
	if [ -n "$$status" ]; then echo "config-test: FAILED (exit $$status, full log in $$out)"; exit 1; fi; \
	n=$$(grep -cE '^CHECK (config|forward|fire) +OK ' $$out || true); \
	if [ "$(CA_CONFIG)" = final ] && [ "$$n" -ne 3 ]; then echo "config-test: $$n/3 checks passed"; exit 1; fi; \
	echo "CONFIG TEST PASSED"
INPUT_TEST_FINAL := $(filter final,$(CA_CONFIG))
input-test: $(BINDIR)/ca_input_test $(if $(INPUT_TEST_FINAL),$(BINDIR)/ca_config_test)
	@set -e; out=$(BUILD)/input-test.log; \
	$(BINDIR)/ca_input_test $(INPUT_TEST_ARGS) > $$out 2>&1 || status=$$?; \
	grep -E '^(CHECK|ca_input_test)' $$out || true; \
	if [ -n "$$status" ]; then echo "input-test: FAILED (exit $$status, full log in $$out)"; exit 1; fi; \
	echo "INPUT TEST PASSED"$(if $(INPUT_TEST_FINAL),; $(RUN_CONFIG_TEST))
config-test: $(BINDIR)/ca_config_test
	@set -e; $(RUN_CONFIG_TEST)
endif
.PHONY: client client-test input-test config-test

# make ENGINE_RENDERER=d3d server-test : the in-process single-play server (PLAN_1TO1.md 2.10, B22):
#   engine/tools/ca_server_test starts Cabin Fever (Mode18/Map18) with SERVERSHELL_SINGLEPLAY_SETWORLD,
#   runs SERVER_TEST_SECONDS of simulation, ends the match (Object.dylib unloads) and plays a second,
#   shorter match that must start from fresh module state (B28). Two phases, each in a fresh
#   CA_TEST_DATA clone (the server writes logs into the data directory):
#   server  --server-only, PLAN 2.10 item 2: CClientShell::StartupLocal's server half (new
#           CServerMgr, IsSinglePlay, AddResources, Listen("local")) without a client and without a
#           render mode; the server is updated every 33 ms. Log: build/server-test.log.
#   client  the way CShell's waiting room starts a single-play room (ILTClient::StartGame): render_a
#           on d3d9metal (offscreen), the engine's own client enters the world, MID_CLIENT_LOADED, the
#           coop mission and its AIs run. Log: build/server-test-client.log. The client loads
#           CABINFEVER.DAT's render data, which needs render_a's R13 (WP-RENDER: the render block child
#           indices are 32-bit in the file; d3d_renderblock.cpp read them as size_t).
#           SERVER_TEST_CLIENT=auto runs it when the staged d3d_renderblock.cpp no longer reads them
#           as size_t and prints SKIP otherwise; 1 always runs it, 0 never.
SERVER_TEST_SECONDS ?= 30
SERVER_TEST_SECONDS2 ?= 15
SERVER_TEST_CLIENT ?= auto
SERVER_TEST_REQUIRED_SERVER := clientmgr classes startgame world objects lobbyuser mission ai unload fresh shutdown
SERVER_TEST_REQUIRED_CLIENT := clientmgr render classes startgame world objects lobbyuser mission player ai unload fresh shutdown
SERVER_TEST_R13_SRC := $(STAGE)/$(ER)/render_a/src/sys/d3d/d3d_renderblock.cpp
ifneq ($(ENGINE_RENDERER),d3d)
server-test:
	@$(MAKE) --no-print-directory ENGINE_RENDERER=d3d $@
else
server-test: $(BINDIR)/ca_server_test $(BUILD)/game/Object.dylib
	@set -e; \
	run_phase() { \
	    phase=$$1; out=$$2; required=$$3; shift 3; \
	    $(PREPARE_TEST_DATA); \
	    status=0; \
	    CA_GAME_ROOT="$(CA_TEST_DATA)" CA_MODULE_DIR="$(abspath $(BUILD))/game" $(BINDIR)/ca_server_test "$$@" \
	        --seconds $(SERVER_TEST_SECONDS) --seconds2 $(SERVER_TEST_SECONDS2) $(SERVER_TEST_ARGS) > $$out 2>&1 || status=$$?; \
	    grep -E '^(CHECK|ca_server_test)' $$out | grep -v ' t=' || true; \
	    if [ $$status != 0 ]; then echo "server-test: $$phase phase FAILED (exit $$status, full log in $$out)"; return 1; fi; \
	    for c in $$required; do \
	        grep -qE "^CHECK $$c +OK " $$out || { echo "server-test: $$phase phase: check '$$c' did not pass (log: $$out)"; return 1; }; \
	    done; \
	    echo "server-test: $$phase phase passed (log: $$out)"; \
	}; \
	run_phase server $(BUILD)/server-test.log "$(SERVER_TEST_REQUIRED_SERVER)" --server-only; \
	client="$(SERVER_TEST_CLIENT)"; why=""; \
	if [ "$$client" = auto ]; then \
	    if grep -qE '^[[:space:]]*size_t nIndex;' "$(SERVER_TEST_R13_SRC)"; then \
	        client=0; why="needs render_a's R13 (WP-RENDER): $(SERVER_TEST_R13_SRC) reads the render block child indices as size_t, so the client's world load (CWorldClientBSP::LoadRenderData) would run off CABINFEVER.DAT's render data; SERVER_TEST_CLIENT=1 runs it anyway"; \
	    else client=1; fi; \
	fi; \
	if [ "$$client" = 1 ]; then \
	    run_phase client $(BUILD)/server-test-client.log "$(SERVER_TEST_REQUIRED_CLIENT)"; \
	    echo "SERVER TEST PASSED (server and client phases)"; \
	else \
	    echo "server-test: client phase SKIPPED - $${why:-SERVER_TEST_CLIENT=$(SERVER_TEST_CLIENT)}" | tee $(BUILD)/server-test-client.log; \
	    echo "SERVER TEST PASSED (server phase; client phase skipped)"; \
	fi
endif
.PHONY: server-test

# Game data of the tests. CA_GAME_ROOT is the game install; engine-window and the sound tests only
# read from it. The tests that run game code (engine-test's cshell child, client-test) write into
# their data directory - profile, Game/Etc/*.txt and, until WP-DATA's B3, compat DeleteFile
# removing Game/Etc/CustomChange{Info,Slot}.txt while ButeMgr rewrites them under backslash names -
# so they never run in the install: they run in CA_TEST_DATA, a clone of it that mk/test_data.sh
# recreates before every run (cp -c, ~0.1 s; PLAN_1TO1.md 2.0 rule 3, Risk 2). The clone carries the
# marker .ca-test-data (ca_engine_headless runs the client shell only in such a directory);
# CA_TEST_DATA_KEEP=1 reuses the previous clone.
CA_GAME_ROOT ?= $(abspath ../MacPort/Client)
CA_TEST_DATA ?= $(abspath $(BUILD))/test-data/Client
PREPARE_TEST_DATA = CA_TEST_DATA_KEEP="$(CA_TEST_DATA_KEEP)" sh mk/test_data.sh "$(CA_GAME_ROOT)" "$(CA_TEST_DATA)"

# make engine-test : run the headless engine in CA_TEST_DATA (a fresh clone of CA_GAME_ROOT).
# Checks of ca_engine_headless that must pass (+3 with the game modules: clientfx, object, cshell).
# CA_CONFIG=final: the console configuration is the engine's szConfigLines (actions, devices: what
# it asks for - the real devices are ca_config_test's, see input-test; console) and the profile the
# display mode comes from needs the Final key (display: a data/key check - CShell's own
# CUserProfile::PreEngineInitialized needs WP-DATA's B3); release: autoexec.cfg.
ifeq ($(CA_CONFIG),final)
ENGINE_TEST_MIN := 12
ENGINE_TEST_REQUIRED := actions devices console display render
else
ENGINE_TEST_MIN := 9
ENGINE_TEST_REQUIRED := autoexec render
endif
ifeq ($(ENGINE_RENDERER),null)
engine-test: $(BINDIR)/ca_engine_headless
	@set -e; out=$(BUILD)/engine-test.log; \
	$(PREPARE_TEST_DATA); \
	CA_GAME_ROOT="$(CA_TEST_DATA)" $(BINDIR)/ca_engine_headless > $$out 2>&1 || status=$$?; \
	grep -E '^(CHECK|ClientMgr|ca_engine_headless|  cvar|CSHELL-RUN)|would load CShell' $$out; \
	if [ -n "$$status" ]; then echo "engine-test: FAILED (exit $$status, full log in $$out)"; exit 1; fi; \
	grep -q 'would load CShell' $$out || { echo "engine-test: no 'would load CShell' in the log"; exit 1; }; \
	n=$$(grep -c '^CHECK.* OK ' $$out); \
	min=$(ENGINE_TEST_MIN); [ -f $(BUILD)/game/CShell.dylib ] && min=$$((min + 3)); \
	if [ "$$n" -lt $$min ]; then echo "engine-test: only $$n checks passed"; exit 1; fi; \
	for c in $(ENGINE_TEST_REQUIRED); do \
	    grep -qE "^CHECK $$c +OK " $$out || { echo "engine-test: check '$$c' did not pass"; exit 1; }; \
	done; \
	echo "ENGINE TEST PASSED ($$n checks)"
else
engine-test:
	@$(MAKE) --no-print-directory ENGINE_RENDERER=null engine-test
endif
.PHONY: engine-test
