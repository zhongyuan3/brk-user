#include <getopt.h>
#include <err.h>
#include <stdbool.h>
#include <sys/utsname.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>

static const char usage[] = "Usage: uname [-asnrvm]\n"
			    "Print system information.\n"
			    "\n"
			    "Options:\n"
			    "  -a       print all information\n"
			    "  -s       print the kernel name\n"
			    "  -n       print the host name\n"
			    "  -r       print the kernel release\n"
			    "  -v       print the kernel version\n"
			    "  -m       print the machine hardware name\n"
			    "  --help   display this help and exit";

static const struct option opts[] = {
	{ "all", no_argument, NULL, 'a' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+asnrvm";

int main(int argc, char *argv[])
{
	struct utsname u;
	bool all = false, s = false, n = false, r = false, v = false, m = false;
	bool first = true;
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'a')
			all = true;
		if (opt == 's')
			s = true;
		if (opt == 'n')
			n = true;
		if (opt == 'r')
			r = true;
		if (opt == 'v')
			v = true;
		if (opt == 'm')
			m = true;
	}

	if (!all && !s && !n && !r && !v && !m)
		s = true;
	if (all)
		s = n = r = v = m = true;

	if (uname(&u) != 0)
		return (warn("%s", "uname failed"), 1);

#define EMIT(field)                   \
	do {                          \
		if (!first)           \
			putchar(' '); \
		fputs(field, stdout); \
		first = false;        \
	} while (0)

	if (s)
		EMIT(u.sysname);
	if (n)
		EMIT(u.nodename);
	if (r)
		EMIT(u.release);
	if (v)
		EMIT(u.version);
	if (m)
		EMIT(u.machine);
	putchar('\n');
	return 0;
}
