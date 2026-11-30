#include <getopt.h>
#include <err.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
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
	"Usage: split [-l LINES] [-b BYTES] [-a SUFFIX_LEN] [-d] [FILE [PREFIX]]\n"
	"Split FILE into pieces.\n"
	"\n"
	"Options:\n"
	"  -l LINES       lines per output file (default 1000)\n"
	"  -b BYTES       bytes per output file\n"
	"  -a SUFFIX_LEN  suffix length (default 2)\n"
	"  -d             use numeric suffixes\n"
	"  --help         display this help and exit";

static const struct option opts[] = {
	{ "lines", required_argument, NULL, 'l' },
	{ "bytes", required_argument, NULL, 'b' },
	{ "suffix-length", required_argument, NULL, 'a' },
	{ "numeric-suffixes", no_argument, NULL, 'd' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+l:b:a:d";

static int make_name(char *out, size_t size, const char *prefix,
		     unsigned long index, int suffix_len, bool numeric)
{
	if (numeric)
		return snprintf(out, size, "%s%0*lu", prefix, suffix_len,
				index) < (int)size ?
			       0 :
			       -1;

	char suffix[32];

	if (suffix_len <= 0 || suffix_len >= (int)sizeof(suffix))
		return -1;
	for (int i = suffix_len - 1; i >= 0; i--) {
		suffix[i] = (char)('a' + index % 26);
		index /= 26;
	}
	if (index)
		return -1;
	suffix[suffix_len] = '\0';
	return snprintf(out, size, "%s%s", prefix, suffix) < (int)size ? 0 : -1;
}

int main(int argc, char *argv[])
{
	unsigned long lines = 1000;
	unsigned long bytes = 0;
	int suffix_len = 2;
	bool numeric = false;
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'l' &&
		    parse_ulong_arg(optarg, &lines, 1, 0x7fffffffUL) != 0)
			{ fprintf(stderr, "%s\n", usage); exit(2); }
		if (opt == 'b' &&
		    parse_ulong_arg(optarg, &bytes, 1, 0x7fffffffUL) != 0)
			{ fprintf(stderr, "%s\n", usage); exit(2); }
		if (opt == 'a') {
			long v;

			if (parse_long_arg(optarg, &v, 1, 8) != 0)
				{ fprintf(stderr, "%s\n", usage); exit(2); }
			suffix_len = (int)v;
		}
		if (opt == 'd')
			numeric = true;
	}

	const char *file = argv[optind];
	const char *prefix = argv[optind + 1];
	if (!file)
		file = "-";
	if (!prefix)
		prefix = "x";
	if ((argc - optind) > 2)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	FILE *in = !strcmp(file, "-") ? stdin : fopen(file, "r");
	if (!in)
		return (warn("%s", file), 1);

	unsigned long index = 0;
	unsigned long count = 0;
	FILE *out = NULL;
	char name[512];
	int ret = 0;

	if (bytes) {
		unsigned char *buf = malloc(bytes);

		if (!buf) {
			ret = (warnx("out of memory"), 1);
			goto done;
		}

		for (;;) {
			size_t n = fread(buf, 1, bytes, in);

			if (!n)
				break;
			if (!out) {
				if (make_name(name, sizeof(name), prefix, index,
					      suffix_len, numeric) != 0) {
					ret = (warnx("suffix exhausted"), 1);
					break;
				}
				out = fopen(name, "w");
				if (!out) {
					ret = (warn("%s", name), 1);
					break;
				}
				index++;
			}
			if (fwrite(buf, 1, n, out) != n) {
				ret = (warn("%s", name), 1);
				break;
			}
			if (n < bytes) {
				fclose(out);
				out = NULL;
				break;
			}
			fclose(out);
			out = NULL;
		}
		free(buf);
	} else {
		char *line = NULL;
		size_t cap = 0;
		ssize_t n;

		while ((n = getline(&line, &cap, in)) >= 0) {
			if (!out) {
				if (make_name(name, sizeof(name), prefix, index,
					      suffix_len, numeric) != 0) {
					ret = (warnx("suffix exhausted"), 1);
					break;
				}
				out = fopen(name, "w");
				if (!out) {
					ret = (warn("%s", name), 1);
					break;
				}
				index++;
				count = 0;
			}
			if (fwrite(line, 1, (size_t)n, out) != (size_t)n) {
				ret = (warn("%s", name), 1);
				break;
			}
			count++;
			if (count >= lines) {
				fclose(out);
				out = NULL;
			}
		}
		free(line);
	}

done:
	if (out)
		fclose(out);
	if (in != stdin)
		fclose(in);
	return ret;
}
