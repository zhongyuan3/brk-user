#include <limits.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <err.h>
#include <sys/types.h>

static int parse_ulong_arg(const char *s, unsigned long *out,
			   unsigned long min, unsigned long max)
{
	char *end;
	unsigned long n;

	if (!s || !s[0]) {
		warnx("invalid number");
		return -1;
	}

	n = strtoul(s, &end, 10);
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

static const char usage[] = "Usage: sleep <seconds>";

int main(int argc, char *argv[])
{
	unsigned long secs;

	if ((argc - 1) != 1) { fprintf(stderr, "%s\n", usage); exit(2); }

	if (parse_ulong_arg(argv[1], &secs, 0, UINT_MAX) !=
	    0)
		return 1;

	return sleep((unsigned int)secs);
}
