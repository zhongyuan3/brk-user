#include <getopt.h>
#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char usage[] = "Usage: expand [-t LIST] [FILE...]\n"
			    "Convert tabs to spaces.\n"
			    "\n"
			    "Options:\n"
			    "  -t LIST  set tab stops (default 8)\n"
			    "  --help   display this help and exit";

static const struct option opts[] = {
	{ "tabs", required_argument, NULL, 't' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+t:";

struct tabs {
	int stops[64];
	int count;
	int interval;
};

static int parse_tabs(const char *s, struct tabs *t)
{
	t->count = 0;
	t->interval = 8;
	if (!s)
		return 0;

	while (*s) {
		char *end;
		long v;

		while (*s == ',' || *s == ' ')
			s++;
		if (!*s)
			break;
		v = strtol(s, &end, 0);
		if (end == s || v <= 0 || v > 4096 || t->count >= 64)
			return -1;
		t->stops[t->count++] = (int)v;
		s = end;
	}

	if (t->count == 1)
		t->interval = t->stops[0];
	return 0;
}

static int next_tab(int col, const struct tabs *t)
{
	if (t->count == 0 || t->count == 1)
		return (col / t->interval + 1) * t->interval;
	for (int i = 0; i < t->count; i++) {
		if (t->stops[i] > col)
			return t->stops[i];
	}
	int last = t->stops[t->count - 1];
	int prev = t->count > 1 ? t->stops[t->count - 2] : 0;
	int step = last - prev;

	if (step <= 0)
		step = t->interval;
	return last + ((col - last) / step + 1) * step;
}

static void expand_stream(FILE *fp, const struct tabs *t)
{
	int col = 0;
	int c;

	while ((c = getc(fp)) != EOF) {
		if (c == '\t') {
			int next = next_tab(col, t);

			while (col < next) {
				putchar(' ');
				col++;
			}
		} else if (c == '\n') {
			putchar(c);
			col = 0;
		} else if (c == '\b') {
			putchar(c);
			if (col > 0)
				col--;
		} else {
			putchar(c);
			col++;
		}
	}
}

int main(int argc, char *argv[])
{
	struct tabs tabs = { 0 };
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 't' && parse_tabs(optarg, &tabs) != 0)
			{ fprintf(stderr, "%s\n", usage); exit(2); }
	}

	if ((argc - optind) == 0) {
		expand_stream(stdin, &tabs);
		return 0;
	}

	int ret = 0;
	for (int i = 0; i < (argc - optind); i++) {
		const char *path = argv[optind + i];
		FILE *fp = !strcmp(path, "-") ? stdin : fopen(path, "r");

		if (!fp) {
			ret = (warn("%s", path), 1);
			continue;
		}
		expand_stream(fp, &tabs);
		if (fp != stdin)
			fclose(fp);
	}
	return ret;
}
