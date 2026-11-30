#include <getopt.h>
#include <err.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

static const char usage[] =
	"Usage: unexpand [-a] [-t LIST] [FILE...]\n"
	"Convert spaces to tabs.\n"
	"\n"
	"Options:\n"
	"  -a       convert all blanks, not just leading blanks\n"
	"  -t LIST  set tab stops (default 8)\n"
	"  --help   display this help and exit";

static const struct option opts[] = {
	{ "all", no_argument, NULL, 'a' },
	{ "tabs", required_argument, NULL, 't' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+at:";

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

static void flush_spaces(int *col, int *pending, const struct tabs *t,
			 bool convert)
{
	while (*pending > 0) {
		int next = next_tab(*col, t);
		int need = next - *col;

		if (convert && need > 1 && need <= *pending) {
			putchar('\t');
			*col = next;
			*pending -= need;
		} else {
			putchar(' ');
			(*col)++;
			(*pending)--;
		}
	}
}

static void unexpand_stream(FILE *fp, const struct tabs *t, bool all)
{
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;

	while ((n = getline(&line, &cap, fp)) >= 0) {
		int col = 0;
		int pending = 0;
		bool convert = all;

		for (ssize_t i = 0; i < n; i++) {
			char c = line[i];

			if (!convert) {
				putchar(c);
				continue;
			}
			if (c == ' ') {
				pending++;
				col++;
			} else if (c == '\t') {
				flush_spaces(&col, &pending, t, true);
				putchar('\t');
				col = next_tab(col, t);
			} else {
				flush_spaces(&col, &pending, t, true);
				putchar(c);
				if (c == '\n') {
					col = 0;
					if (!all)
						convert = false;
				} else {
					col++;
					if (!all)
						convert = false;
				}
			}
		}
		flush_spaces(&col, &pending, t, true);
	}
	free(line);
}

int main(int argc, char *argv[])
{
	struct tabs tabs = { 0 };
	bool all = false;
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'a')
			all = true;
		if (opt == 't' && parse_tabs(optarg, &tabs) != 0)
			{ fprintf(stderr, "%s\n", usage); exit(2); }
	}

	if ((argc - optind) == 0) {
		unexpand_stream(stdin, &tabs, all);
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
		unexpand_stream(fp, &tabs, all);
		if (fp != stdin)
			fclose(fp);
	}
	return ret;
}
