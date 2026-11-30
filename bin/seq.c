#include <err.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>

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

static const char usage[] = "Usage: seq [FIRST [INCREMENT]] LAST\n"
			    "Print numbers from FIRST to LAST.";

int main(int argc, char *argv[])
{
	long first = 1;
	long inc = 1;
	long last;
	const char *sfirst = NULL;
	const char *sinc = NULL;
	const char *slast = NULL;

	if (argc == 2) {
		slast = argv[1];
	} else if (argc == 3) {
		sfirst = argv[1];
		slast = argv[2];
	} else if (argc == 4) {
		sfirst = argv[1];
		sinc = argv[2];
		slast = argv[3];
	} else {
		{ fprintf(stderr, "%s\n", usage); exit(2); }
	}

	if (sfirst &&
	    parse_long_arg(sfirst, &first, LONG_MIN, LONG_MAX) != 0)
		return 1;
	if (sinc && parse_long_arg(sinc, &inc, LONG_MIN, LONG_MAX) != 0)
		return 1;
	if (parse_long_arg(slast, &last, LONG_MIN, LONG_MAX) != 0)
		return 1;

	if (inc == 0)
		return (warnx("increment must not be zero"), 1);

	if (inc > 0) {
		for (long i = first; i <= last; i += inc)
			printf("%ld\n", i);
	} else {
		for (long i = first; i >= last; i += inc)
			printf("%ld\n", i);
	}

	return 0;
}
