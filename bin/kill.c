#include <err.h>
#include <signal.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <limits.h>

static int parse_long_arg(const char *s, long *out, long min, long max)
{
	char *end;
	long n;

	if (!s || !s[0]) {
		warnx("invalid number");
		return -1;
	}

	n = strtol(s, &end, 10);
	if (*end != '\0') {
		warnx("invalid number '%s'", s);
		return -1;
	}
	if (n < min || n > max) {
		warnx("number out of range: '%s'", s);
		return -1;
	}

	*out = n;
	return 0;
}

static int parse_pid_arg(const char *s, pid_t *out)
{
	long n;

	if (parse_long_arg(s, &n, 1, LONG_MAX) != 0)
		return -1;

	*out = (pid_t)n;
	return 0;
}

static const char usage[] =
	"Usage: kill [-SIGNAL] PID...\n"
	"       kill -l [SIGNAL]\n"
	"Send a signal (default: TERM) to each PID.\n"
	"SIGNAL may be a number or a name such as TERM, KILL or USR1.";

struct sig_name {
	const char *name;
	int num;
};

static const struct sig_name signals[] = {
	{ "HUP", SIGHUP },   { "INT", SIGINT },	    { "QUIT", SIGQUIT },
	{ "ILL", SIGILL },   { "TRAP", SIGTRAP },   { "ABRT", SIGABRT },
	{ "BUS", SIGBUS },   { "FPE", SIGFPE },	    { "KILL", SIGKILL },
	{ "USR1", SIGUSR1 }, { "SEGV", SIGSEGV },   { "USR2", SIGUSR2 },
	{ "PIPE", SIGPIPE }, { "ALRM", SIGALRM },   { "TERM", SIGTERM },
	{ "CHLD", SIGCHLD }, { "CONT", SIGCONT },   { "STOP", SIGSTOP },
	{ "TSTP", SIGTSTP }, { "WINCH", SIGWINCH },
};

static int parse_signal_name(const char *s)
{
	for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
		if (!strcasecmp(s, signals[i].name))
			return signals[i].num;
	}
	return -1;
}

static const char *signal_name(int num)
{
	for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
		if (signals[i].num == num)
			return signals[i].name;
	}
	return NULL;
}

static bool all_digits(const char *s)
{
	if (!*s)
		return false;
	for (; *s; s++) {
		if (*s < '0' || *s > '9')
			return false;
	}
	return true;
}

static void list_signals(void)
{
	for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++)
		printf("%2d) SIG%s\n", signals[i].num, signals[i].name);
}

int main(int argc, char *argv[])
{
	int sig = SIGTERM;
	int arg = 1;

	if (arg < argc && !strcmp(argv[arg], "-l")) {
		arg++;
		if (arg < argc) {
			if (all_digits(argv[arg])) {
				long n;

				if (parse_long_arg(argv[arg], &n, 0,
						       NSIG - 1) != 0)
					return 1;
				const char *nm = signal_name((int)n);

				if (nm)
					printf("%s\n", nm);
				else
					printf("%ld\n", n);
			} else {
				int num = parse_signal_name(argv[arg]);

				if (num < 0)
					return (warnx(
						"unknown signal '%s'",
						argv[arg]), 1);
				printf("%d\n", num);
			}
		} else {
			list_signals();
		}
		return 0;
	}

	if (arg < argc && argv[arg][0] == '-' && argv[arg][1]) {
		const char *s = argv[arg] + 1;
		long n;
		int named = parse_signal_name(s);

		if (named > 0) {
			sig = named;
		} else if (parse_long_arg(s, &n, 0, NSIG - 1) == 0) {
			sig = (int)n;
		} else {
			return 1;
		}
		arg++;
	}

	if (arg >= argc)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	for (; arg < argc; arg++) {
		pid_t pid;

		if (parse_pid_arg(argv[arg], &pid) != 0)
			return 1;
		if (kill(pid, sig) != 0)
			return (warn("%s", "kill failed"), 1);
	}

	return 0;
}
