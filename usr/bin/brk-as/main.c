#include <libbrkcc.h>

/*
 * brk-as: RISC-V text assembler.
 *
 * Consumes the .s format produced by cc1 (and a useful subset of GNU
 * assembly syntax) and writes an ELF64 ET_REL object.  The legacy CCO2
 * format remains available with --cco2-object for compatibility tests.
 */

static void usage(const char *argv0)
{
	fprintf(stderr, "usage: %s [-o output.o] [--cco2-object] input.s\n",
		argv0);
}

static bool ends_with(const char *s, const char *suffix)
{
	size_t n = strlen(s);
	size_t m = strlen(suffix);

	return n >= m && !strcmp(s + n - m, suffix);
}

static char *object_path(const char *input)
{
	const char *base = strrchr(input, '/');
	size_t n;
	char *p;

	base = base ? base + 1 : input;
	n = strlen(base);
	p = brkcc_xmalloc(n + 3);
	if (n > 2 && !strcmp(base + n - 2, ".s")) {
		memcpy(p, base, n - 2);
		p[n - 2] = '\0';
	} else {
		memcpy(p, base, n + 1);
	}
	strcat(p, ".o");
	return p;
}

int main(int argc, char **argv)
{
	const char *out = NULL;
	const char *input = NULL;
	bool cco2 = false;
	bool out_given = false;
	int i;
	char *obj;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-o")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			out = argv[++i];
			out_given = true;
		} else if (!strcmp(argv[i], "--cco2-object")) {
			cco2 = true;
		} else if (!strcmp(argv[i], "-h") ||
			   !strcmp(argv[i], "--help")) {
			usage(argv[0]);
			return 0;
		} else if (argv[i][0] == '-') {
			fprintf(stderr, "brk-as: unknown option '%s'\n", argv[i]);
			usage(argv[0]);
			return 2;
		} else if (!input) {
			input = argv[i];
		} else {
			fprintf(stderr, "brk-as: multiple input files\n");
			usage(argv[0]);
			return 2;
		}
	}
	if (!input) {
		usage(argv[0]);
		return 2;
	}
	if (ends_with(input, ".o"))
		brkcc_fatal("cannot assemble object file '%s'", input);

	obj = out_given ? (char *)out : object_path(input);
	brkcc_assemble_file(input, obj, cco2);
	if (obj != out)
		free(obj);
	return 0;
}
