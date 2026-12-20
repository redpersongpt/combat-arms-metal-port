# mk/rules.mk - generic rules: staging, static libraries, test programs.
#
# A library NAME is described by variables (see mk/libs.mk):
#   NAME_DIR    source directory relative to $(SRC)            (required)
#   NAME_SRCS   .c/.cpp file names inside NAME_DIR              (required)
#   NAME_INCS   extra -I flags (use $(call srcdir,OTHER) for other libraries)
#   NAME_DEFS   extra -D flags
#   NAME_FORCE  extra force-includes (-include ...)
#   NAME_FLAGS  any other compiler flags
#   NAME_STAGE  1 = compile from a staged copy in $(STAGE)/NAME_DIR (needed when a file is
#               patched (patches/<SRC-relative path>.patch) or transcoded (TRANSCODE_CP949)); the whole
#               directory's sources+headers are staged so quoted includes stay consistent.
#   NAME_STAGE_EXTRA  more $(SRC)-relative files to stage (e.g. headers included via ..\..)
# Produces $(LIBDIR)/libNAME.a.

# directory a library is compiled from (original or staged)
srcdir = $(if $(filter 1,$($(1)_STAGE)),$(STAGE)/$($(1)_DIR),$(SRC)/$($(1)_DIR))

# ---- staging ------------------------------------------------------------------------------
# patches/<path relative to $(SRC)>.patch is applied to that file when it is staged.
# Staged files are made by a pattern rule; keep make from deleting them as "intermediate".
# (.PRECIOUS on the pattern only: a bare .SECONDARY: made every target secondary, so deleted
# objects were never rebuilt while the dylib/archive that uses them was newer.)
# (Secondary expansion: each staged file depends only on its own patch, if any.)
.PRECIOUS: $(STAGE)/%
.SECONDEXPANSION:
$(STAGE)/%: $(SRC)/% mk/stage.sh $$(wildcard patches/$$*.patch)
	@echo "  STAGE   $*"
	@mk/stage.sh "$<" "$@" $(if $(filter $*,$(TRANSCODE_CP949)),cp949,auto) "patches/$*.patch"

# ---- staged file lists (pass 1, for every library, before any rule is generated) -------------
# Objects get an order-only dependency on ALL staged files: a library may include headers of
# another staged library (rezmgr -> lith), and prerequisites are expanded when a rule is read.
define stage-list
ifeq ($$($(1)_STAGE),1)
$(1)_STAGED := $$(patsubst $$(SRC)/%,$$(STAGE)/%,$$(wildcard $$(addprefix $$(SRC)/$$($(1)_DIR)/,*.c *.cpp *.h *.inl))) \
               $$(addprefix $$(STAGE)/,$$($(1)_STAGE_EXTRA))
STAGED_ALL += $$($(1)_STAGED)
endif
endef

# ---- per-library template (pass 2) -----------------------------------------------------------
define static-lib
$(1)_SRCDIR := $$(call srcdir,$(1))
$(1)_CSRCS  := $$(filter %.c,$$($(1)_SRCS))
$(1)_CXXSRCS := $$(filter %.cpp,$$($(1)_SRCS))
$(1)_OBJS   := $$(patsubst %.c,$$(OBJDIR)/$(1)/%.o,$$($(1)_CSRCS)) \
               $$(patsubst %.cpp,$$(OBJDIR)/$(1)/%.o,$$($(1)_CXXSRCS))
$(1)_CFLAGS = $$(CODEGEN) $$(WARN) $$(DEFS) $$($(1)_DEFS) $$(COMPAT_INC) -I$$($(1)_SRCDIR) $$($(1)_INCS) \
              $$(FORCE_INC) $$($(1)_FORCE) $$($(1)_FLAGS) $$(DEPFLAGS)

$$(OBJDIR)/$(1)/%.o: $$($(1)_SRCDIR)/%.cpp $$(FLAGS_STAMP) | $$(STAGED_ALL)
	@mkdir -p $$(dir $$@)
	@echo "  CXX     $(1)/$$*.cpp"
	@$$(CXX) $$(CXXSTD) $$($(1)_CFLAGS) -c $$< -o $$@

$$(OBJDIR)/$(1)/%.o: $$($(1)_SRCDIR)/%.c $$(FLAGS_STAMP) | $$(STAGED_ALL)
	@mkdir -p $$(dir $$@)
	@echo "  CC      $(1)/$$*.c"
	@$$(CC) $$(CSTD) $$($(1)_CFLAGS) -c $$< -o $$@

$$(LIBDIR)/lib$(1).a: $$($(1)_OBJS)
	@mkdir -p $$(dir $$@)
	@echo "  AR      lib$(1).a"
	@rm -f $$@ && $$(AR) rcs $$@ $$^

$(1): $$(LIBDIR)/lib$(1).a
.PHONY: $(1)
ALL_OBJS += $$($(1)_OBJS)
endef

# ---- test program template ------------------------------------------------------------------
#   TEST_NAME_SRCS  sources in tests/     TEST_NAME_LIBS  libraries (link order: users first)
define test-prog
$$(OBJDIR)/tests/$(1)/%.o: tests/%.cpp $$(FLAGS_STAMP) | $$(STAGED_ALL)
	@mkdir -p $$(dir $$@)
	@echo "  CXX     tests/$$*.cpp"
	@$$(CXX) $$(CXXSTD) $$(CODEGEN) $$(WARN) $$(DEFS) $$(TEST_$(1)_DEFS) $$(COMPAT_INC) $$(TEST_$(1)_INCS) \
	    $$(FORCE_INC) $$(TEST_$(1)_FORCE) $$(DEPFLAGS) -c $$< -o $$@

$$(BINDIR)/$(1): $$(patsubst %.cpp,$$(OBJDIR)/tests/$(1)/%.o,$$(TEST_$(1)_SRCS)) $$(foreach l,$$(TEST_$(1)_LIBS),$$(LIBDIR)/lib$$(l).a)
	@mkdir -p $$(dir $$@)
	@echo "  LD      $(1)"
	@$$(CXX) $$(LDFLAGS) -o $$@ $$(filter %.o,$$^) -L$$(LIBDIR) $$(addprefix -l,$$(TEST_$(1)_LIBS))
ALL_OBJS += $$(patsubst %.cpp,$$(OBJDIR)/tests/$(1)/%.o,$$(TEST_$(1)_SRCS))
endef
