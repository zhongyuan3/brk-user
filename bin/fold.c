#include <getopt.h>
#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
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

static const char usage[] = "Usage: fold [-s] [-w WIDTH] [FILE...]\n"
			    "Wrap input lines to fit a specified width.\n"
			    "\n"
			    "Options:\n"
			    "  -s           break at spaces\n"
			    "  -w WIDTH     use WIDTH columns (default 80)\n"
			    "  --help       display this help and exit";

static const struct option opts[] = {
	{ "spaces", no_argument, NULL, 's' },
	{ "width", required_argument, NULL, 'w' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+sw:";

static void fold_line(const char *line, size_t len, int width, bool spaces)
{
	size_t pos = 0;

	while (pos < len) {
		size_t remaining = len - pos;
		size_t take = remaining < (size_t)width ? remaining :
							  (size_t)width;

		if (spaces && take < remaining) {
			size_t cut = take;

			while (cut > 0 && line[pos + cut] != ' ')
				cut--;
			if (cut > 0)
				take = cut;
		}

		fwrite(line + pos, 1, take, stdout);
		putchar('\n');
		pos += take;
		if (spaces) {
			while (pos < len && line[pos] == ' ')
				pos++;
		}
	}
}

int main(int argc, char *argv[])
{
	int width = 80;
	bool spaces = false;
	int opt;
	int ret = 0;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 's')
			spaces = true;
		if (opt == 'w') {
			long w;

			if (parse_long_arg(optarg, &w, 1, 4096) != 0)
				{ fprintf(stderr, "%s\n", usage); exit(2); }
			width = (int)w;
		}
	}

	int files = (argc - optind);

	if (files == 0) {
		char *line = NULL;
		size_t cap = 0;
		ssize_t n;

		while ((n = getline(&line, &cap, stdin)) >= 0) {
			size_t len = (size_t)n;

			while (len &&
			       (line[len - 1] == '\n' || line[len - 1] == '\r'))
				len--;
			fold_line(line, len, width, spaces);
		}
		free(line);
		return 0;
	}

	for (int i = 0; i < files; i++) {
		const char *path = argv[optind + i];
		FILE *fp = !strcmp(path, "-") ? stdin : fopen(path, "r");

		if (!fp) {
			ret = (warn("%s", path), 1);
			continue;
		}

		char *line = NULL;
		size_t cap = 0;
		ssize_t n;

		while ((n = getline(&line, &cap, fp)) >= 0) {
			size_t len = (size_t)n;

			while (len &&
			       (line[len - 1] == '\n' || line[len - 1] == '\r'))
				len--;
			fold_line(line, len, width, spaces);
		}
		free(line);
		if (fp != stdin)
			fclose(fp);
	}

	return ret;
}
