// sys/mac/app/crash_quiet.cpp - automated runs crash quietly.
//
// native port (development): when the client runs unattended (-offscreen, -autotest, -quitafter, or
// CA_QUIET_CRASH=1), a fatal signal prints a backtrace to stderr and exits with 128+signal instead
// of dying by the signal, so macOS does not put a crash-report dialog in front of the user for every
// failed test run. Interactive runs (the app) are untouched and still produce normal crash reports.
#include <crt_externs.h>
#include <execinfo.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace {

void QuietCrash(int sig)
{
	static const char kMsg[] = "\nCombatArms: fatal signal in an unattended run - backtrace:\n";
	write(STDERR_FILENO, kMsg, sizeof(kMsg) - 1);
	void *frames[64];
	const int n = backtrace(frames, 64);
	backtrace_symbols_fd(frames, n, STDERR_FILENO);
	_exit(128 + sig);
}

bool Unattended()
{
	const char *e = getenv("CA_QUIET_CRASH");
	if (e && *e)
		return *e != '0';
	const int argc = *_NSGetArgc();
	char **argv = *_NSGetArgv();
	for (int i = 1; i < argc; ++i)
		if (!strcmp(argv[i], "-offscreen") || !strcmp(argv[i], "-autotest") || !strcmp(argv[i], "-quitafter"))
			return true;
	return false;
}

__attribute__((constructor)) void InstallQuietCrash()
{
	if (!Unattended())
		return;
	static char s_altStack[64 * 1024];
	stack_t ss = {};
	ss.ss_sp = s_altStack;
	ss.ss_size = sizeof(s_altStack);
	sigaltstack(&ss, nullptr);
	struct sigaction sa = {};
	sa.sa_handler = QuietCrash;
	sa.sa_flags = SA_ONSTACK;
	sigemptyset(&sa.sa_mask);
	for (int sig : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP })
		sigaction(sig, &sa, nullptr);
}

} // namespace
