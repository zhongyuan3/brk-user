#include <getopt.h>
#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <limits.h>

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

static const char usage[] = "Usage: tail [-n N] [FILE...]\n"
			    "Print the last N lines of each FILE (default 10).";

static const struct option opts[] = {
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+n:";

static int tail_file(FILE *f, unsigned long n)
{
	char **lines = NULL;
	char *line = NULL;
	size_t cap = 0;
	unsigned long count = 0;
	ssize_t len;

	if (n) {
		lines = calloc(n, sizeof(*lines));
		if (!lines)
			return (warn("%s", "out of memory"), 1);
	}

	while ((len = getline(&line, &cap, f)) != -1) {
		(void)len;
		if (!n) {
			free(line);
			line = NULL;
			cap = 0;
			continue;
		}
		unsigned long slot = count % n;

		free(lines[slot]);
		lines[slot] = line;
		line = NULL;
		cap = 0;
		count++;
	}
	free(line);

	unsigned long start = count > n ? count - n : 0;

	for (unsigned long i = start; i < count; i++) {
		const char *s = lines[i % n];

		if (fputs(s, stdout) < 0) {
			for (unsigned long j = 0; j < n; j++)
				free(lines[j]);
			free(lines);
			return (warn("%s", "write failed"), 1);
		}
	}

	for (unsigned long i = 0; i < n; i++)
		free(lines[i]);
	free(lines);
	return 0;
}

int main(int argc, char *argv[])
{
	unsigned long n = 10;
	int opt;
	int ret = 0;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'n') {
			if (parse_ulong_arg(optarg, &n, 0, 1000000) != 0)
				return 1;
		}
	}

	if ((argc - optind) == 0)
		return tail_file(stdin, n);

	for (int i = 0; i < (argc - optind); i++) {
		const char *path = argv[optind + i];
		FILE *f = fopen(path, "r");

		if (!f) {
			ret = (warn("%s", "cannot open"), 1);
			continue;
		}
		if ((argc - optind) > 1)
			printf("==> %s <==\n", path);
		if (tail_file(f, n) != 0)
			ret = 1;
		fclose(f);
	}

	return ret;
}
