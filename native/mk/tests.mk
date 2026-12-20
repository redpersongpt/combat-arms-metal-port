# mk/tests.mk - test programs (tests/*.cpp) and `make test`.
# Test data comes from the Wine-based MacPort install next to this tree.

TESTS := test_wcrt16 test_win32 test_rez test_butemgr test_ltbasedefs test_ltbasedefs_release test_final_data test_msvc_crt

TEST_test_wcrt16_SRCS := test_wcrt16.cpp
TEST_test_wcrt16_LIBS := ltcompat

TEST_test_win32_SRCS := test_win32.cpp
TEST_test_win32_LIBS := ltcompat

# MSVC CRT semantics (WP-CRT, PLAN_1TO1.md 2.6): uses the game data ($(CA_GAME_ROOT)); the TLV and
# unload checks use the game modules in $(BUILD)/game when they are built.
TEST_test_msvc_crt_SRCS := test_msvc_crt.cpp
TEST_test_msvc_crt_LIBS := ltcompat

include tests/net.mk
include tests/gdi_text.mk

TEST_test_rez_SRCS := test_rez.cpp
TEST_test_rez_INCS  = -I$(call srcdir,rezmgr) -I$(call srcdir,lith) -I$(call srcdir,CryptMgr) -I$(STAGE)/ENGINE/sdk/inc -I$(SRC)/SHARED
TEST_test_rez_LIBS := rezmgr CryptMgr lith ltcompat

TEST_test_butemgr_SRCS := test_butemgr.cpp
TEST_test_butemgr_INCS  = -I$(call srcdir,ButeMgr) -I$(call srcdir,stdlith) -I$(call srcdir,CryptMgr) \
                          -I$(call srcdir,lith) -I$(call srcdir,rezmgr) -I$(STAGE)/ENGINE/sdk/inc -I$(SRC)/SHARED
TEST_test_butemgr_FORCE := -include $(COMPAT)/msvc_ver.h
TEST_test_butemgr_LIBS := ButeMgr rezmgr CryptMgr stdlith lith ltcompat

# SAFE_STRCPY / LTStrCpy / LTStrnCpy / LTStrCat of the SDK (patches/ENGINE/sdk/inc/ltbasedefs.h.patch),
# built in both configurations whatever CA_CONFIG is: ltbasedefs.h has #ifndef _FINAL branches
# (test_ltbasedefs = Final_BR, test_ltbasedefs_release = Release_BR).
TEST_test_ltbasedefs_SRCS := test_ltbasedefs.cpp
TEST_test_ltbasedefs_INCS  = -I$(STAGE)/ENGINE/sdk/inc
TEST_test_ltbasedefs_DEFS := $(SDK_FLAGS) $(RELEASE_BR_BASE_DEFS) $(FINAL_BR_EXTRA_DEFS)
TEST_test_ltbasedefs_FORCE := $(SDK_FORCE)
TEST_test_ltbasedefs_LIBS := ltcompat
TEST_test_ltbasedefs_release_SRCS := test_ltbasedefs.cpp
TEST_test_ltbasedefs_release_INCS  = $(TEST_test_ltbasedefs_INCS)
TEST_test_ltbasedefs_release_DEFS := $(SDK_FLAGS) $(RELEASE_BR_BASE_DEFS)
TEST_test_ltbasedefs_release_FORCE := $(SDK_FORCE)
TEST_test_ltbasedefs_release_LIBS := ltcompat

# The Final_BR keys/file names against the retail data (XML.rez, Profiles, Game/Etc; read only).
# Every file must be there; FINAL_DATA_ALLOW_MISSING=1 lets a partial data set skip missing ones.
TEST_test_final_data_SRCS := test_final_data.cpp
TEST_test_final_data_INCS  = $(TEST_test_butemgr_INCS)
TEST_test_final_data_FORCE := -include $(COMPAT)/msvc_ver.h
TEST_test_final_data_LIBS := ButeMgr rezmgr CryptMgr stdlith lith ltcompat

$(foreach T,$(TESTS),$(eval $(call test-prog,$(T))))

REZ_FILE     := ../MacPort/Client/Game/ATTRIBUTES.rez
PROFILE_FILE := ../MacPort/Client/Profiles/player.txt
FINAL_DATA_DIR := ../MacPort/Client

# No std::basic_string<wchar_t> code may come from libc++.dylib (4-byte wchar_t there).
test: $(addprefix $(BINDIR)/,$(TESTS))
	@set -e; \
	for t in $(TESTS); do \
	    n=$$(nm -m $(BINDIR)/$$t | /usr/bin/grep 'basic_stringIw' | /usr/bin/grep -c 'from libc++' || true); \
	    if [ "$$n" != "0" ]; then echo "$$t imports $$n basic_string<wchar_t> symbols from libc++.dylib"; exit 1; fi; \
	done; \
	echo "wstring check: no basic_string<wchar_t> imported from libc++"; \
	$(BINDIR)/test_wcrt16 2>/dev/null; \
	$(BINDIR)/test_win32; \
	$(BINDIR)/test_rez "$(REZ_FILE)"; \
	$(BINDIR)/test_butemgr "$(REZ_FILE)" "$(PROFILE_FILE)"; \
	$(BINDIR)/test_ltbasedefs; \
	$(BINDIR)/test_ltbasedefs_release; \
	FINAL_DATA_ALLOW_MISSING="$(FINAL_DATA_ALLOW_MISSING)" $(BINDIR)/test_final_data "$(FINAL_DATA_DIR)"; \
	$(BINDIR)/test_msvc_crt "$(CA_GAME_ROOT)" "$(BUILD)/game"; \
	echo "ALL TESTS PASSED"
