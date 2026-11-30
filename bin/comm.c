#include <getopt.h>
#include <err.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

static const char usage[] = "Usage: comm [-123] FILE1 FILE2\n"
			    "Compare two sorted files line by line.\n"
			    "\n"
			    "Options:\n"
			    "  -1       suppress lines unique to FILE1\n"
			    "  -2       suppress lines unique to FILE2\n"
			    "  -3       suppress lines common to both files\n"
			    "  --help   display this help and exit";

static const struct option opts[] = {
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+123";

static bool next_line(FILE *fp, char **line, size_t *cap)
{
	ssize_t n = getline(line, cap, fp);

	if (n < 0)
		return false;
	while (n > 0 && ((*line)[n - 1] == '\n' || (*line)[n - 1] == '\r'))
		(*line)[--n] = '\0';
	return true;
}

static void emit(int column, const char *line)
{
	for (int i = 0; i < column; i++)
		putchar('\t');
	puts(line);
}

int main(int argc, char *argv[])
{
	bool s1 = false, s2 = false, s3 = false;
	char *a = NULL, *b = NULL;
	size_t ca = 0, cb = 0;
	bool ea = false, eb = false;
	int opt;
	int ret = 0;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == '1')
			s1 = true;
		if (opt == '2')
			s2 = true;
		if (opt == '3')
			s3 = true;
	}

	if ((argc - optind) != 2) { fprintf(stderr, "%s\n", usage); exit(2); }
	const char *pa = argv[optind];
	const char *pb = argv[optind + 1];
	FILE *fa = !strcmp(pa, "-") ? stdin : fopen(pa, "r");
	FILE *fb = !strcmp(pb, "-") ? stdin : fopen(pb, "r");

	if (!fa)
		return (warn("%s", pa), 1);
	if (!fb) {
		if (fa != stdin)
			fclose(fa);
		return (warn("%s", pb), 1);
	}

	for (;;) {
		if (!ea && !a)
			ea = !next_line(fa, &a, &ca);
		if (!eb && !b)
			eb = !next_line(fb, &b, &cb);
		if (ea && eb)
			break;

		if (ea) {
			if (!s2)
				emit(1, b);
			free(b);
			b = NULL;
			continue;
		}
		if (eb) {
			if (!s1)
				emit(0, a);
			free(a);
			a = NULL;
			continue;
		}

		int cmp = strcmp(a, b);

		if (cmp < 0) {
			if (!s1)
				emit(0, a);
			free(a);
			a = NULL;
		} else if (cmp > 0) {
			if (!s2)
				emit(1, b);
			free(b);
			b = NULL;
		} else {
			if (!s3)
				emit(2, a);
			free(a);
			free(b);
			a = b = NULL;
		}
	}

	free(a);
	free(b);
	if (fa != stdin)
		fclose(fa);
	if (fb != stdin)
		fclose(fb);
	return ret;
}
