#include <getopt.h>
#include <err.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

static const char usage[] =
	"Usage: csplit [-s] [-f PREFIX] [-n DIGITS] FILE PATTERN...\n"
	"Split FILE at line numbers or /literal/ patterns.";

static const struct option opts[] = {
	{ "silent", no_argument, NULL, 's' },
	{ "prefix", required_argument, NULL, 'f' },
	{ "digits", required_argument, NULL, 'n' },
	{ "keep-files", no_argument, NULL, 'k' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+sf:n:k";

static int output_piece(const char *prefix, int digits, int index, char **lines,
			size_t start, size_t end, bool silent)
{
	char name[512];
	int n = snprintf(name, sizeof(name), "%s%0*d", prefix, digits, index);

	if (n < 0 || (size_t)n >= sizeof(name))
		return -1;
	FILE *fp = fopen(name, "w");
	if (!fp)
		return -1;

	unsigned long long bytes = 0;

	for (size_t i = start; i < end; i++) {
		size_t len = strlen(lines[i]);

		if (fwrite(lines[i], 1, len, fp) != len) {
			fclose(fp);
			return -1;
		}
		bytes += len;
	}
	fclose(fp);
	if (!silent)
		printf("%llu\n", bytes);
	return 0;
}

int main(int argc, char *argv[])
{
	const char *prefix = "xx";
	int digits = 2;
	bool silent = false;
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 's')
			silent = true;
		if (opt == 'f')
			prefix = optarg;
		if (opt == 'n') {
			long v;

			if (parse_long_arg(optarg, &v, 1, 8) != 0)
				{ fprintf(stderr, "%s\n", usage); exit(2); }
			digits = (int)v;
		}
	}

	if ((argc - optind) < 2)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	const char *path = argv[optind];
	FILE *fp = !strcmp(path, "-") ? stdin : fopen(path, "r");
	if (!fp)
		return (warn("%s", path), 1);

	char **lines = NULL;
	size_t count = 0, cap = 0;
	char *line = NULL;
	size_t linecap = 0;
	ssize_t n;

	while ((n = getline(&line, &linecap, fp)) >= 0) {
		if (count == cap) {
			size_t ncap = cap ? cap * 2 : 64;
			char **nl = realloc(lines, ncap * sizeof(*nl));

			if (!nl) {
				free(line);
				goto oom;
			}
			lines = nl;
			cap = ncap;
		}
		lines[count] = strdup(line);
		if (!lines[count]) {
			free(line);
			goto oom;
		}
		count++;
	}
	free(line);
	if (fp != stdin)
		fclose(fp);

	size_t current = 0;
	int out_index = 0;

	for (int i = 1; i < (argc - optind); i++) {
		const char *pat = argv[optind + i];
		size_t split;

		if (pat[0] == '/' && pat[1]) {
			size_t plen = strlen(pat);

			if (plen < 2 || pat[plen - 1] != '/') {
				warnx("invalid pattern: %s", pat);
				goto fail;
			}
			char *needle = strndup(pat + 1, plen - 2);

			if (!needle)
				goto oom;
			split = count;
			for (size_t j = current; j < count; j++) {
				if (strstr(lines[j], needle)) {
					split = j;
					break;
				}
			}
			free(needle);
			if (split == count) {
				warnx("pattern not found: %s", pat);
				goto fail;
			}
		} else {
			char *end;
			unsigned long v = strtoul(pat, &end, 10);

			if (*end || v == 0 || v > count) {
				warnx("invalid line number: %s", pat);
				goto fail;
			}
			split = (size_t)v - 1;
		}

		if (split < current) {
			warnx("split point out of order");
			goto fail;
		}
		if (output_piece(prefix, digits, out_index++, lines, current,
				 split, silent) != 0) {
			warn("%s", "cannot write output");
			goto fail;
		}
		current = split;
	}

	if (output_piece(prefix, digits, out_index++, lines, current, count,
			 silent) != 0) {
		warn("%s", "cannot write output");
		goto fail;
	}

	for (size_t i = 0; i < count; i++)
		free(lines[i]);
	free(lines);
	return 0;

oom:
	warnx("out of memory");
fail:
	for (size_t i = 0; i < count; i++)
		free(lines[i]);
	free(lines);
	return 1;
}
