#include <getopt.h>
#include <err.h>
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
	"Usage: nl [-b STYLE] [-w WIDTH] [-s SEP] [-v START] [-i INC] [FILE...]\n"
	"Number lines of files.\n"
	"\n"
	"Options:\n"
	"  -b STYLE   a=all, t=non-empty (default), n=none\n"
	"  -w WIDTH   number width (default 6)\n"
	"  -s SEP     separator after number (default TAB)\n"
	"  -v START   starting number (default 1)\n"
	"  -i INC     increment (default 1)\n"
	"  --help     display this help and exit";

static const struct option opts[] = {
	{ "body-numbering", required_argument, NULL, 'b' },
	{ "number-width", required_argument, NULL, 'w' },
	{ "number-separator", required_argument, NULL, 's' },
	{ "starting-line-number", required_argument, NULL, 'v' },
	{ "line-increment", required_argument, NULL, 'i' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+b:w:s:v:i:";

static void unescape(char *s)
{
	char *out = s;

	while (*s) {
		if (*s != '\\') {
			*out++ = *s++;
			continue;
		}
		s++;
		switch (*s) {
		case 'n':
			*out++ = '\n';
			s++;
			break;
		case 't':
			*out++ = '\t';
			s++;
			break;
		case 'r':
			*out++ = '\r';
			s++;
			break;
		case '\\':
			*out++ = '\\';
			s++;
			break;
		default:
			*out++ = '\\';
			if (*s)
				*out++ = *s++;
			break;
		}
	}
	*out = '\0';
}

static void process(FILE *fp, char style, int width, const char *sep,
		    long *number, long increment)
{
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;

	while ((n = getline(&line, &cap, fp)) >= 0) {
		size_t len = (size_t)n;
		bool nonempty = len > 0 && line[0] != '\n';
		bool print_number = style == 'a' || (style == 't' && nonempty);

		if (print_number) {
			printf("%*ld%s", width, *number, sep);
			*number += increment;
		}
		fwrite(line, 1, len, stdout);
	}
	free(line);
}

int main(int argc, char *argv[])
{
	char style = 't';
	int width = 6;
	char sepbuf[64];
	const char *sep = NULL;
	long number = 1;
	long increment = 1;
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'b') {
			if (!optarg || !optarg[0] ||
			    !strchr("atn", optarg[0]))
				{ fprintf(stderr, "%s\n", usage); exit(2); }
			style = optarg[0];
		}
		if (opt == 'w') {
			long v;

			if (parse_long_arg(optarg, &v, 1, 256) != 0)
				{ fprintf(stderr, "%s\n", usage); exit(2); }
			width = (int)v;
		}
		if (opt == 's') {
			strlcpy(sepbuf, optarg, sizeof(sepbuf));
			unescape(sepbuf);
			sep = sepbuf;
		}
		if (opt == 'v' &&
		    parse_long_arg(optarg, &number, 0, 0x7fffffffL) != 0)
			{ fprintf(stderr, "%s\n", usage); exit(2); }
		if (opt == 'i' && parse_long_arg(optarg, &increment, 1,
						     0x7fffffffL) != 0)
			{ fprintf(stderr, "%s\n", usage); exit(2); }
	}

	if (!sep)
		sep = "\t";

	if ((argc - optind) == 0) {
		process(stdin, style, width, sep, &number, increment);
		return 0;
	}

	for (int i = 0; i < (argc - optind); i++) {
		const char *path = argv[optind + i];
		FILE *fp = !strcmp(path, "-") ? stdin : fopen(path, "r");

		if (!fp) {
			warn("%s", path);
			continue;
		}
		process(fp, style, width, sep, &number, increment);
		if (fp != stdin)
			fclose(fp);
	}

	return 0;
}
