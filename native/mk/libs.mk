# mk/libs.mk - the libraries of Phase 1 (paths relative to $(SRC)).
# Include paths mirror the .vcxproj AdditionalIncludeDirectories.

LIBS := ltcompat ltmem stdlith lith CryptMgr rezmgr ButeMgr

# Files whose CP949 text must become UTF-8 (string literals printed to the console).
TRANSCODE_CP949 := ENGINE/libs/rezmgr/rezmgr.cpp ENGINE/libs/rezmgr/rezutils.cpp

# Code that includes the LithTech SDK headers (ENGINE/sdk/inc, bdefs.h) gets:
#   ltsdk_platform.h : the sys/win pieces those headers select with _WIN32
#   -fdelayed-template-parsing : the SDK templates rely on MSVC's lazy template checking
#     (names declared later, e.g. LTMatrix inside TVector3, TVector2 in ltrect.h)
SDK_FORCE := -include $(COMPAT)/ltsdk_platform.h
SDK_FLAGS := -fdelayed-template-parsing

# ---- ltcompat: the Windows compatibility layer (native/compat) ----------------------------
ltcompat_SRCS := wcrt16.cpp crt_compat.cpp wstring16.cpp win32_kernel.cpp win32_user.cpp win32_shell.cpp wsa_events.cpp hostpath.cpp
ltcompat_OBJS := $(patsubst %.cpp,$(OBJDIR)/ltcompat/%.o,$(ltcompat_SRCS))
$(OBJDIR)/ltcompat/%.o: $(COMPAT)/%.cpp $(FLAGS_STAMP)
	@mkdir -p $(dir $@)
	@echo "  CXX     compat/$*.cpp"
	@$(CXX) $(CXXSTD) $(CODEGEN) -Wall -Wextra -fno-builtin -DLTCOMPAT_NO_MSVC_STDIO $(DEFS) $(COMPAT_INC) $(DEPFLAGS) -c $< -o $@
$(LIBDIR)/libltcompat.a: $(ltcompat_OBJS)
	@mkdir -p $(dir $@)
	@echo "  AR      libltcompat.a"
	@rm -f $@ && $(AR) rcs $@ $^
ltcompat: $(LIBDIR)/libltcompat.a
.PHONY: ltcompat
ALL_OBJS += $(ltcompat_OBJS)

# ---- ENGINE/libs/ltmem ------------------------------------------------------------------------
ltmem_DIR  := ENGINE/libs/ltmem
ltmem_SRCS := ltmem.cpp ltmemdebug.cpp ltmemheap.cpp ltmemstats.cpp ltmemtrack.cpp StdAfx.cpp
ltmem_INCS  = -I$(call srcdir,stdlith) -I$(STAGE)/ENGINE/sdk/inc -I$(STAGE)/ENGINE/runtime/shared/src \
              -I$(STAGE)/ENGINE/runtime/kernel/src -I$(STAGE)/ENGINE/runtime/kernel/mem/src
ltmem_FORCE := $(SDK_FORCE)
ltmem_FLAGS := $(SDK_FLAGS)

# ---- LIBS/stdlith (patched: l_allocator.cpp aligned with a (uint32) pointer cast) -------------
stdlith_DIR  := LIBS/stdlith
stdlith_STAGE := 1
stdlith_SRCS := CA_Memory.cpp FramerateLimiter.cpp TimeSyncCalculator.cpp abstractio.cpp \
                dynarray.cpp fileio.cpp goodlinklist.cpp helpers.cpp l_allocator.cpp linklist.cpp \
                lithexception.cpp memory.cpp memoryio.cpp stringholder.cpp struct_bank.cpp zfstream.cpp
stdlith_INCS  = -I$(SRC)/LIBS/zlib

# ---- LIBS/lith (patched: MSVC explicit constructor call in baselistcounter.h) -------------
lith_DIR  := LIBS/lith
lith_STAGE := 1
lith_SRCS := SearchToMsgID.cpp basehash.cpp baselist.cpp baselistcounter.cpp dprintf.cpp lith.cpp \
             lithbaselist.cpp lithchunkallocator.cpp lithsimpary.cpp lithsimparystat.cpp virtlist.cpp

# ---- LIBS/CryptMgr (patched: 32-bit Blowfish/TwoFish words; TwoFish needs _M_IX86 = LE) -----
CryptMgr_DIR   := LIBS/CryptMgr
CryptMgr_SRCS  := cryptmgr.cpp blowfish.cpp CryptMgrTwoFish.cpp cryptmgr_twofish_impl.c
CryptMgr_STAGE := 1
CryptMgr_DEFS  := -D_M_IX86=600
CryptMgr_FORCE := -include $(COMPAT)/msvc_ver.h

# ---- ENGINE/libs/rezmgr (patched: drop the non-_WIN32 CRT stubs, compat provides them) -----------------------------------------------------------------------
rezmgr_DIR   := ENGINE/libs/rezmgr
rezmgr_SRCS  := rezfile.cpp rezhash.cpp rezmgr.cpp rezutils.cpp
rezmgr_STAGE := 1
rezmgr_STAGE_EXTRA := SHARED/COMBAT_CRYPT_KEY.h
rezmgr_INCS   = -I$(call srcdir,lith) -I$(STAGE)/ENGINE/sdk/inc -I$(call srcdir,CryptMgr)
rezmgr_FORCE := $(SDK_FORCE)
rezmgr_FLAGS := $(SDK_FLAGS)

# ---- LIBS/ButeMgr -----------------------------------------------------------------------------
ButeMgr_DIR   := LIBS/ButeMgr
ButeMgr_STAGE := 1   # patched: const overloads of the Get*(..., defVal) accessors (ButeMgr.h)
ButeMgr_SRCS  := stdafx.cpp butemgr.cpp avector.cpp arange.cpp
ButeMgr_DEFS  := -D_NOMFC
ButeMgr_INCS   = -I$(call srcdir,stdlith) -I$(call srcdir,CryptMgr) -I$(call srcdir,lith)
ButeMgr_FORCE := -include $(COMPAT)/msvc_ver.h

$(foreach L,$(filter-out ltcompat,$(LIBS)),$(eval $(call stage-list,$(L))))
$(foreach L,$(filter-out ltcompat,$(LIBS)),$(eval $(call static-lib,$(L))))
