#include <libbrkcc.h>

/*
 * brk-cpp: standalone preprocessor.
 *
 * Reads C source, expands macros and includes, and writes preprocessed C
 * text.  cc runs it as the first stage; invoking it directly is useful for
 * inspecting macro expansion with the same options the driver uses.
 */

static void usage(const char *argv0)
{
	fprintf(stderr,
		"usage: %s [-o output.i] [-I dir] [-isystem dir] "
		"[-idirafter dir] [-D name[=value]] "
		"[-U name] [-std=c99|gnu99|c11|gnu11|c17|gnu17] input.c [...]\n",
		argv0);
}

static void write_output(FILE *fp, const char *buf, int len)
{
	if (len > 0 && fwrite(buf, 1, (size_t)len, fp) != (size_t)len)
		brkcc_fatal("write failed");
}

static char *read_source(const char *path, int *out_len)
{
	char *buf;

	if (brkcc_try_read_file(path, &buf, out_len) < 0)
		brkcc_fatal("cannot open '%s'", path);
	return buf;
}

int main(int argc, char **argv)
{
	const char *out = NULL;
	const char **inputs = NULL;
	int ninputs = 0;
	FILE *fp = stdout;
	int i;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-o")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			out = argv[++i];
		} else if (!strcmp(argv[i], "-I")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			brkcc_pp_add_inc_path(argv[++i]);
		} else if (!strncmp(argv[i], "-I", 2) && argv[i][2]) {
			brkcc_pp_add_inc_path(argv[i] + 2);
		} else if (!strcmp(argv[i], "-isystem")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			brkcc_pp_add_inc_path(argv[++i]);
		} else if (!strcmp(argv[i], "-idirafter")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			brkcc_pp_add_inc_path_after(argv[++i]);
		} else if (!strcmp(argv[i], "-D")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			brkcc_record_cli_macro(false, argv[++i]);
		} else if (!strncmp(argv[i], "-D", 2) && argv[i][2]) {
			brkcc_record_cli_macro(false, argv[i] + 2);
		} else if (!strcmp(argv[i], "-U")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			brkcc_record_cli_macro(true, argv[++i]);
		} else if (!strncmp(argv[i], "-U", 2) && argv[i][2]) {
			brkcc_record_cli_macro(true, argv[i] + 2);
		} else if (!strcmp(argv[i], "-std")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			brkcc_pp_set_std(argv[++i]);
		} else if (!strncmp(argv[i], "-std=", 5) && argv[i][5]) {
			brkcc_pp_set_std(argv[i] + 5);
		} else if (!strcmp(argv[i], "-E")) {
			/* Accepted for compatibility with the cc driver. */
		} else if (!strcmp(argv[i], "-h") ||
			   !strcmp(argv[i], "--help")) {
			usage(argv[0]);
			return 0;
		} else if (argv[i][0] == '-') {
			fprintf(stderr, "brk-cpp: unknown option '%s'\n", argv[i]);
			usage(argv[0]);
			return 2;
		} else {
			inputs = brkcc_xrealloc(inputs, (size_t)(ninputs + 1) *
							  sizeof(*inputs));
			inputs[ninputs++] = argv[i];
		}
	}
	if (ninputs == 0) {
		usage(argv[0]);
		return 2;
	}

	brkcc_pp_add_inc_path(".");
	brkcc_pp_add_inc_path("/usr/include");
	brkcc_pp_add_inc_path("/usr/local/include");

	if (out && strcmp(out, "-")) {
		fp = fopen(out, "w");
		if (!fp)
			brkcc_fatal("cannot open '%s'", out);
	}

	for (i = 0; i < ninputs; i++) {
		char *src;
		char *pp;
		int len;
		int pplen;

		brkcc_apply_cli_macros();
		src = read_source(inputs[i], &len);
		pp = brkcc_preprocess(inputs[i], src, len, &pplen);
		free(src);
		write_output(fp, pp, pplen);
		free(pp);
	}

	if (fp != stdout && fclose(fp) != 0)
		brkcc_fatal("write failed");
	return 0;
}
