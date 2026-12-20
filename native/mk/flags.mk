# mk/flags.mk - the global compiler flags stamp (read last by the Makefile: every flag variable is
# defined by now). Objects depend on $(FLAGS_STAMP) (mk/config.mk); its content is the global flag
# set, rewritten at parse time only when that set differs - after `CA_CONFIG=release`, `DEBUG=1`
# or a change of CODEGEN/WARN/the property-sheet defines everything is rebuilt, no `make clean`
# needed. (Per-module and per-test flags are not part of it; the renderer variants have their own
# object directories.) Parse time on purpose: a FORCE'd stamp rule would make `make -n` list every
# object.
# A dry run (`make -n`) never rewrites the stamp; when the flags differ it lists every object as
# out of date instead (the stamp is then forced for that run only).
FLAGS_SIG := $(strip $(CA_CONFIG) | $(OPT) | $(CODEGEN) | $(WARN) | $(DEFS) | $(RELEASE_BR_DEFS) | $(CONTENTS_BR_DEFS))
ifneq ($(shell cat $(FLAGS_STAMP) 2>/dev/null),$(FLAGS_SIG))
ifeq ($(findstring n,$(firstword -$(MAKEFLAGS))),n)
$(info   FLAGS   compiler flags differ from the last build (CA_CONFIG=$(CA_CONFIG)): everything would be rebuilt)
$(FLAGS_STAMP): flags-changed
	@true
flags-changed:
.PHONY: flags-changed
else
$(shell mkdir -p $(BUILD) && echo '$(FLAGS_SIG)' > $(FLAGS_STAMP))
$(info   FLAGS   compiler flags changed (CA_CONFIG=$(CA_CONFIG)): everything is rebuilt)
endif
endif
$(FLAGS_STAMP):

# mk/sound.mk (WP-MEDIA) has its own object rule; its flags use $(OPT), so its objects follow the
# stamp too (an extra prerequisite only, the rule stays in sound.mk).
$(ltsound_OBJS): $(FLAGS_STAMP)
