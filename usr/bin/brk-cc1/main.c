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

	if (brkcc_try_read_file(path, &buf, out_len) < 0)
		brkcc_fatal("cannot open '%s'", path);
	return buf;
}

static void usage(const char *argv0)
{
	fprintf(stderr,
		"usage: %s [-o output.s] [-fhosted|-ffreestanding] "
		"[-fpic] [-ftls-model=local-exec|global-dynamic] input.i\n",
		argv0);
}

int main(int argc, char **argv)
{
	const char *out = NULL;
	const char *input = NULL;
	bool hosted = true;
	bool pic = false;
	int tls_model = BRKCC_TLS_LOCAL_EXEC;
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
		} else if (!strcmp(argv[i], "-fpic") ||
			   !strcmp(argv[i], "-fPIC")) {
			pic = true;
		} else if (!strcmp(argv[i], "-ftls-model=global-dynamic")) {
			tls_model = BRKCC_TLS_GLOBAL_DYNAMIC;
		} else if (!strcmp(argv[i], "-ftls-model=initial-exec")) {
			tls_model = BRKCC_TLS_INITIAL_EXEC;
		} else if (!strcmp(argv[i], "-ftls-model=local-exec")) {
			tls_model = BRKCC_TLS_LOCAL_EXEC;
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

	brkcc_init_types();
	brkcc_buf_init(&brkcc_code);
	brkcc_set_hosted_mode(hosted);
	brkcc_set_pic_mode(pic);
	brkcc_set_tls_model(tls_model);

	brkcc_reset_emit_state();
	brkcc_reset_parser_state();
	brkcc_reset_codegen_state();
	brkcc_reset_lexer_state();

	{
		char *src = read_source(input, &i);

		brkcc_lex_all(src, i);
		free(src);
	}

	brkcc_parse_translation_unit();

	/* Runtime is injected once by ld; this unit only references it. */
	brkcc_make_runtime_refs();

	for (struct brkcc_obj *o = brkcc_globals; o; o = o->next) {
		if (!o->is_function || !o->defined)
			continue;
		brkcc_gen_function(o);
	}

	brkcc_finalize_unit();
	brkcc_asm_print_unit(out ? out : "-");
	return 0;
}
