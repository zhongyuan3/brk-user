#include <libbrkcc.h>

/*
 * brk-cc1: C front end and code generator.
 *
 * Input is preprocessed C source (the output of cpp); output is RISC-V
 * assembly text.  The cc driver normally runs this component between cpp
 * and as, but it can be invoked directly for debugging.
 */

static char *read_source(const char *path, int *out_len)
{
	char *buf;

	if (try_read_file(path, &buf, out_len) < 0)
		fatal("cannot open '%s'", path);
	return buf;
}

static void usage(const char *argv0)
{
	fprintf(stderr,
		"usage: %s [-o output.s] [-fhosted|-ffreestanding] input.i\n",
		argv0);
}

int main(int argc, char **argv)
{
	const char *out = NULL;
	const char *input = NULL;
	bool hosted = true;
	int i;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-o")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			out = argv[++i];
		} else if (!strcmp(argv[i], "-fhosted")) {
			hosted = true;
		} else if (!strcmp(argv[i], "-ffreestanding")) {
			hosted = false;
		} else if (!strcmp(argv[i], "-h") ||
			   !strcmp(argv[i], "--help")) {
			usage(argv[0]);
			return 0;
		} else if (argv[i][0] == '-') {
			fprintf(stderr, "brk-cc1: unknown option '%s'\n", argv[i]);
			usage(argv[0]);
			return 2;
		} else if (!input) {
			input = argv[i];
		} else {
			fprintf(stderr, "brk-cc1: multiple input files\n");
			usage(argv[0]);
			return 2;
		}
	}
	if (!input) {
		usage(argv[0]);
		return 2;
	}

	init_types();
	buf_init(&code);
	set_hosted_mode(hosted);

	reset_emit_state();
	reset_parser_state();
	reset_codegen_state();
	reset_lexer_state();

	{
		char *src = read_source(input, &i);

		lex_all(src, i);
		free(src);
	}

	parse_translation_unit();

	/* Runtime is injected once by ld; this unit only references it. */
	make_runtime_refs();

	for (struct obj *o = globals; o; o = o->next) {
		if (!o->is_function || !o->defined)
			continue;
		gen_function(o);
	}

	finalize_unit();
	asm_print_unit(out ? out : "-");
	return 0;
}
