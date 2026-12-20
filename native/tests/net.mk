# tests/net.mk - WP-NET tests, included from mk/tests.mk (before the test programs are generated).
#   test_net   compat Winsock / WSAEventSelect / one error slot / adapters / ShellExecute; part of
#              `make test` (stderr only carries the ShellExecute dry-run log)
#   net-test   the game's network library (GAME/Libs/DoobicClientInterface as built for CShell:
#              libgame_DClient.a) and messenger init (libgame_NMWrapper.a), each test file
#              compiled with its library's flags, on compat Winsock: replays the client's login
#              sequence against cae-lobby (../MacPort/cae-lobby, built with its own Makefile) on
#              private ports.

TESTS += test_net
TEST_test_net_SRCS := test_net.cpp
TEST_test_net_LIBS := ltcompat

test: run-test_net
run-test_net: $(BINDIR)/test_net
	@$(BINDIR)/test_net 2>/dev/null
.PHONY: run-test_net

CAE_LOBBY_DIR ?= ../MacPort/cae-lobby
NET_TEST_AUTH_PORT ?= 21002
NET_TEST_LOBBY_PORT ?= 28016
NET_TEST_LIBS = $(LIBDIR)/game/libgame_DClient.a $(LIBDIR)/game/libgame_NMWrapper.a
$(OBJDIR)/tests/net_login_test.o: tests/net_login_test.cpp $(NET_TEST_LIBS)
	@mkdir -p $(dir $@)
	@echo "  CXX     tests/net_login_test.cpp"
	@$(CXX) $(CXXSTD) $(G_DClient_FLAGS) -I$(STAGE)/GAME/Libs/DoobicClientInterface -c $< -o $@
$(OBJDIR)/tests/net_nmwrapper_check.o: tests/net_nmwrapper_check.cpp $(NET_TEST_LIBS)
	@mkdir -p $(dir $@)
	@echo "  CXX     tests/net_nmwrapper_check.cpp"
	@$(CXX) $(CXXSTD) $(G_NMWrapper_FLAGS) -include $(STAGE)/GAME/Libs/NMWrapper/stdafx.h -I$(STAGE)/GAME/Libs/NMWrapper \
	    -I$(STAGE)/GAME/ClientShellDLL/ClientShellShared -c $< -o $@
$(BINDIR)/net_login_test: $(OBJDIR)/tests/net_login_test.o $(OBJDIR)/tests/net_nmwrapper_check.o $(NET_TEST_LIBS) $(LIBDIR)/libltcompat.a
	@mkdir -p $(dir $@)
	@echo "  LD      net_login_test"
	@$(CXX) $(LDFLAGS) -o $@ $(filter %.o,$^) $(NET_TEST_LIBS) -L$(LIBDIR) -lltcompat
net-test: $(BINDIR)/net_login_test
	@$(MAKE) --no-print-directory -C $(CAE_LOBBY_DIR) >/dev/null
	$(BINDIR)/net_login_test --lobby $(CAE_LOBBY_DIR)/cae-lobby --data $(CAE_LOBBY_DIR)/data \
	    --auth-port $(NET_TEST_AUTH_PORT) --lobby-port $(NET_TEST_LOBBY_PORT) --log $(BUILD)/net-test-cae-lobby.log \
	    2>$(BUILD)/net-test.stderr
.PHONY: net-test
