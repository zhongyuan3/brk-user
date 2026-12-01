#include <libbrkcc.h>

/*
 * brk-ld: simple static linker.
 *
 * Reads ELF64/CCO2 relocatable objects and static archives, resolves
 * symbols, patches relocations and writes the BRK ELF executable.  The cc
 * driver passes the compiler runtime mode and the default libc/libgcc
 * libraries; ld itself only links what it is given.
 */

static void usage(const char *argv0)
{
	fprintf(stderr,
		"usage: %s [-o output] [-L dir] [-l name] "
		"[-fhosted|-ffreestanding] [-pie] [-shared] "
		"[-dynamic-linker path] [-soname name] [-rpath path] "
		"[-Bsymbolic] input.o [...]\n",
		argv0);
}

int main(int argc, char **argv)
{
	const char *out = "a.out";
	const char **inputs = NULL;
	int ninputs = 0;
	bool hosted = true;
	bool pie = false;
	int i;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-o")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			out = argv[++i];
		} else if (!strcmp(argv[i], "-L")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			brkcc_ld_add_lib_dir(argv[++i]);
		} else if (!strncmp(argv[i], "-L", 2) && argv[i][2]) {
			brkcc_ld_add_lib_dir(argv[i] + 2);
		} else if (!strcmp(argv[i], "-l")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			brkcc_ld_add_library(argv[++i]);
		} else if (!strncmp(argv[i], "-l", 2) && argv[i][2]) {
			brkcc_ld_add_library(argv[i] + 2);
		} else if (!strcmp(argv[i], "-fhosted")) {
			hosted = true;
		} else if (!strcmp(argv[i], "-ffreestanding")) {
			hosted = false;
		} else if (!strcmp(argv[i], "-pie")) {
			pie = true;
		} else if (!strcmp(argv[i], "-no-pie")) {
			pie = false;
		} else if (!strcmp(argv[i], "-shared")) {
			brkcc_ld_set_shared(true);
		} else if (!strcmp(argv[i], "-dynamic-linker")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			brkcc_ld_set_dynamic_interp(argv[++i]);
		} else if (!strcmp(argv[i], "-soname")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			brkcc_ld_set_soname(argv[++i]);
		} else if (!strcmp(argv[i], "-rpath") || !strcmp(argv[i], "-R")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			brkcc_ld_set_rpath(argv[++i]);
		} else if (!strcmp(argv[i], "-Bsymbolic")) {
			brkcc_ld_set_symbolic(true);
		} else if (!strcmp(argv[i], "-h") ||
			   !strcmp(argv[i], "--help")) {
			usage(argv[0]);
			return 0;
		} else if (argv[i][0] == '-') {
			fprintf(stderr, "brk-ld: unknown option '%s'\n", argv[i]);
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

	brkcc_set_hosted_mode(hosted);
	brkcc_set_pie_mode(pie);
	brkcc_init_types();
	brkcc_buf_init(&brkcc_code);
	for (i = 0; i < ninputs; i++)
		(void)brkcc_read_object(inputs[i]);
	brkcc_ld_resolve_libraries();
	brkcc_link_and_write(out);
	return 0;
}
