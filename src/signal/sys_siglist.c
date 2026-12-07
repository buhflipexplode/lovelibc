#define _GNU_SOURCE
#include <signal.h>

/* Legacy signal description table exported for prebuilt binaries that bind
 * against sys_siglist / _sys_siglist (NSIG entries: 65 on x86_64/i386/aarch64).
 * Real-time signal slots [32..NSIG-1] remain NULL. */
const char *const _sys_siglist[NSIG] = {
	[SIGHUP]    = "Hangup",
	[SIGINT]    = "Interrupt",
	[SIGQUIT]   = "Quit",
	[SIGILL]    = "Illegal instruction",
	[SIGTRAP]   = "Trace/breakpoint trap",
	[SIGABRT]   = "Aborted",
	[SIGBUS]    = "Bus error",
	[SIGFPE]    = "Floating point exception",
	[SIGKILL]   = "Killed",
	[SIGUSR1]   = "User defined signal 1",
	[SIGSEGV]   = "Segmentation fault",
	[SIGUSR2]   = "User defined signal 2",
	[SIGPIPE]   = "Broken pipe",
	[SIGALRM]   = "Alarm clock",
	[SIGTERM]   = "Terminated",
#ifdef SIGSTKFLT
	[SIGSTKFLT] = "Stack fault",
#endif
	[SIGCHLD]   = "Child exited",
	[SIGCONT]   = "Continued",
	[SIGSTOP]   = "Stopped (signal)",
	[SIGTSTP]   = "Stopped",
	[SIGTTIN]   = "Stopped (tty input)",
	[SIGTTOU]   = "Stopped (tty output)",
	[SIGURG]    = "Urgent I/O condition",
	[SIGXCPU]   = "CPU time limit exceeded",
	[SIGXFSZ]   = "File size limit exceeded",
	[SIGVTALRM] = "Virtual timer expired",
	[SIGPROF]   = "Profiling timer expired",
	[SIGWINCH]  = "Window changed",
#ifdef SIGPOLL
	[SIGPOLL]   = "I/O possible",
#endif
#ifdef SIGPWR
	[SIGPWR]    = "Power failure",
#endif
	[SIGSYS]    = "Bad system call",
};

weak_alias(_sys_siglist, sys_siglist);
