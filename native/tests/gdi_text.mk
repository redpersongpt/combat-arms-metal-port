# tests/gdi_text.mk - WP-TEXT test (PLAN_1TO1.md 2.12), included from mk/tests.mk (before the test
# programs are generated).
#   test_gdi_text  the d3d engine's GDI text subset (engine/sys/mac/render/gdi_coretext.cpp, CoreText)
#                  built on its own against ltcompat + rezmgr and checked against Windows GDI values
#                  (sizes, metrics, hdmx widths, lfWidth, gasp antialiasing, black boxes, embedded
#                  bitmaps, stock fonts, the GDI calls of text_mgr's 16 bpp path); part of
#                  `make test`. The game's private fonts
#                  are read from $(CA_GAME_ROOT)/Game/FONTS.rez (read only). text_mgr.cpp itself
#                  (ILTClient::CreateSurfaceFromString) is checked by `make engine-window` ('textsurf').

TESTS += test_gdi_text
TEST_test_gdi_text_SRCS := test_gdi_text.cpp
TEST_test_gdi_text_INCS  = -Iengine/sys/mac/render -I$(call srcdir,rezmgr) -I$(call srcdir,lith) \
                           -I$(STAGE)/ENGINE/sdk/inc -I$(SRC)/SHARED
TEST_test_gdi_text_LIBS := rezmgr CryptMgr lith ltcompat

# gdi_coretext.cpp with the test's flags (the engine builds it with ENGINE_CFLAGS + render_mac.h; it
# only needs ltcompat.h and gdi_mac.h). test-prog's link rule takes every .o prerequisite.
GDI_TEXT_IMPL_OBJ := $(OBJDIR)/tests/test_gdi_text/gdi_coretext.o
$(GDI_TEXT_IMPL_OBJ): engine/sys/mac/render/gdi_coretext.cpp $(FLAGS_STAMP)
	@mkdir -p $(dir $@)
	@echo "  CXX     engine/sys/mac/render/gdi_coretext.cpp (test_gdi_text)"
	@$(CXX) $(CXXSTD) $(CODEGEN) $(WARN) $(DEFS) $(COMPAT_INC) -Iengine/sys/mac/render $(FORCE_INC) $(DEPFLAGS) -c $< -o $@
$(BINDIR)/test_gdi_text: $(GDI_TEXT_IMPL_OBJ)
$(BINDIR)/test_gdi_text: LDFLAGS += -framework CoreText -framework CoreGraphics -framework CoreFoundation
ALL_OBJS += $(GDI_TEXT_IMPL_OBJ)

# tests/reference/gdi_measure_wine-11.18.txt: tests/gdi_measure.cs's output under Wine (metrics cross-check)
GDI_TEXT_WINE_REF := tests/reference/gdi_measure_wine-11.18.txt
test: run-test_gdi_text
run-test_gdi_text: $(BINDIR)/test_gdi_text $(GDI_TEXT_WINE_REF)
	@$(BINDIR)/test_gdi_text "$(CA_GAME_ROOT)" $(GDI_TEXT_WINE_REF)
.PHONY: run-test_gdi_text
