#include <libbrkcc.h>

#include <sys/wait.h>

/*
 * brk-cc: compiler driver.
 *
 * The actual work is split into four components, following the classic
 * compiler pipeline:
 *
 *   brk-cpp   C source          -> preprocessed C
 *   brk-cc1   preprocessed C    -> RISC-V assembly
 *   brk-as    assembly          -> ELF64 relocatable object
 *   brk-ld    objects/archives  -> ELF executable
 *
 * brk-cc only parses options, runs the stages in the right order and cleans
 * up temporary files.  Each component is a normal executable so it can also
 * be used on its own.
 */

struct args {
	char **v;
	int n;
	int cap;
};

static void args_init(struct args *a)
{
	memset(a, 0, sizeof(*a));
}

static void args_push(struct args *a, const char *s)
{
	if (a->n == a->cap) {
		a->cap = a->cap ? a->cap * 2 : 8;
		a->v = brkcc_xrealloc(a->v, (size_t)a->cap * sizeof(*a->v));
	}
	a->v[a->n++] = (char *)s;
}

static char *dir_name(const char *path)
{
	const char *slash = strrchr(path, '/');

	if (!slash)
		return brkcc_xstrdup(".");
	if (slash == path)
		return brkcc_xstrdup("/");
	return brkcc_xstrndup(path, (size_t)(slash - path));
}

static char program_path[4096];
static char **temp_files;
static int ntemp_files;
static bool verbose;
static bool keep_temps;

static const char *tool_env(const char *name)
{
	if (!strcmp(name, "brk-cpp"))
		return getenv("BRK_CC_CPP");
	if (!strcmp(name, "brk-cc1"))
		return getenv("BRK_CC1");
	if (!strcmp(name, "brk-as"))
		return getenv("BRK_AS");
	if (!strcmp(name, "brk-ld"))
		return getenv("BRK_LD");
	return NULL;
}

static bool executable(const char *path)
{
	return path && access(path, X_OK) == 0;
}

static char *find_tool(const char *name)
{
	static char *dir;
	const char *env = tool_env(name);
	char *path;
	size_t n;

	if (env && executable(env))
		return brkcc_xstrdup(env);
	if (!dir)
		dir = dir_name(program_path);
	n = strlen(dir) + strlen(name) + 20;
	path = brkcc_xmalloc(n);
	snprintf(path, n, "%s/%s", dir, name);
	if (executable(path))
		return path;
	free(path);
	n = strlen(dir) + strlen(name) + 32;
	path = brkcc_xmalloc(n);
	snprintf(path, n, "%s/cc-host-tools/%s", dir, name);
	if (executable(path))
		return path;
	free(path);
	return NULL;
}

static void cleanup_temps(void)
{
	int i;

	if (keep_temps)
		return;
	for (i = 0; i < ntemp_files; i++)
		unlink(temp_files[i]);
	ntemp_files = 0;
}

static void fail_status(int status)
{
	cleanup_temps();
	exit(status ? status : 1);
}

static void remember_temp(const char *path)
{
	temp_files = brkcc_xrealloc(temp_files,
			      (size_t)(ntemp_files + 1) * sizeof(*temp_files));
	temp_files[ntemp_files++] = brkcc_xstrdup(path);
}

static char *make_temp(const char *suffix)
{
	const char *tmp = getenv("TMPDIR");
	char *path;
	size_t n;

	(void)suffix;
	if (!tmp || !*tmp)
		tmp = "/tmp";
	n = strlen(tmp) + 16;
	path = brkcc_xmalloc(n);
	snprintf(path, n, "%s/brk-cc.XXXXXX", tmp);
	if (mkstemp(path) < 0)
		brkcc_fatal("cannot create temporary file");
	remember_temp(path);
	return path;
}

static char *temp_for(const char *input, const char *suffix)
{
	const char *base;
	size_t n;
	char *p;

	if (!keep_temps)
		return make_temp(suffix);
	base = strrchr(input, '/');
	base = base ? base + 1 : input;
	n = strlen(base) + strlen(suffix) + 2;
	p = brkcc_xmalloc(n);
	strcpy(p, base);
	if (strlen(p) > 2 && !strcmp(p + strlen(p) - 2, ".c"))
		p[strlen(p) - 2] = '\0';
	strcat(p, suffix);
	remember_temp(p);
	return p;
}

static int run_tool(const char *name, struct args *a)
{
	char *path = find_tool(name);
	pid_t pid;
	int status;
	int i;

	args_push(a, NULL);
	if (verbose) {
		fprintf(stderr, "brk-cc:");
		for (i = 0; i < a->n - 1; i++)
			fprintf(stderr, " %s", a->v[i]);
		fprintf(stderr, "\n");
	}
	pid = fork();
	if (pid < 0)
		brkcc_fatal("fork failed");
	if (pid == 0) {
		if (path)
			execv(path, a->v);
		else
			execvp(name, a->v);
		perror(name);
		_exit(127);
	}
	free(path);
	if (waitpid(pid, &status, 0) < 0)
		brkcc_fatal("waitpid failed");
	if (!WIFEXITED(status))
		return 1;
	return WEXITSTATUS(status);
}

static void run_or_die(const char *name, struct args *a)
{
	int st = run_tool(name, a);

	if (st)
		fail_status(st);
}

static bool ends_with(const char *s, const char *suffix)
{
	size_t n = strlen(s);
	size_t m = strlen(suffix);

	return n >= m && !strcmp(s + n - m, suffix);
}

static char *replace_suffix(const char *input, const char *suffix)
{
	const char *base = strrchr(input, '/');
	char *p;
	size_t base_len;
	size_t suffix_len = strlen(suffix);

	base = base ? base + 1 : input;
	base_len = strlen(base);
	p = brkcc_xmalloc(base_len + suffix_len + 1);
	if (base_len > 2 && !strcmp(base + base_len - 2, ".c"))
		base_len -= 2;
	memcpy(p, base, base_len);
	memcpy(p + base_len, suffix, suffix_len + 1);
	return p;
}

struct driver {
	bool hosted;
	bool force_freestanding;
	bool force_hosted;
	bool pic;
	bool pie;
	bool shared;
	bool dynamic_link;
	const char *tls_model;
	bool symbolic;
	const char *interp;
	const char *soname;
	const char *crt1;
	const char *rpath;
	int pic_level;
	bool cco2_object;
	bool preprocess_only;
	bool compile_only;
	bool assembly_only;
	bool out_given;
	const char *out;
	struct args cpp_opts;
	struct args ld_dirs;
	struct args lib_names;
	const char **inputs;
	int ninputs;
};

static void usage(const char *argv0)
{
	fprintf(stderr,
		"usage: %s [-c] [-E] [-S] [-o output] [-I dir] [-isystem dir] "
		"[-idirafter dir] [-L dir] "
		"[-D name[=value]] [-U name] [-l name] [-fhosted|-ffreestanding] "
		"[-std=c99|gnu99|c11|gnu11|c17|gnu17] "
		"[-fpic|-fPIC] [-ftls-model=...] [-pie] [-shared] "
		"[-dynamic-linker path] [-soname name] [-crt1 path] "
		"[-rpath path] [-Bsymbolic] "
		"[--cco2-object] [--save-temps] [-v] "
		"input.c|input.s|input.o [...]\n",
		argv0);
}

static void set_pic(struct driver *d, int level)
{
	d->pic = true;
	d->pic_level = level;
	args_push(&d->cpp_opts, "-D");
	args_push(&d->cpp_opts, level == 2 ? "__PIC__=2" : "__PIC__=1");
	args_push(&d->cpp_opts, "-D");
	args_push(&d->cpp_opts, level == 2 ? "__pic__=2" : "__pic__=1");
}

static void run_cpp_all(struct driver *d)
{
	struct args a;
	int i;

	args_init(&a);
	args_push(&a, "brk-cpp");
	if (d->out_given) {
		args_push(&a, "-o");
		args_push(&a, d->out);
	}
	for (i = 0; i < d->cpp_opts.n; i++)
		args_push(&a, d->cpp_opts.v[i]);
	for (i = 0; i < d->ninputs; i++)
		args_push(&a, d->inputs[i]);
	run_or_die("brk-cpp", &a);
	free(a.v);
}

static int run_cpp(const char *input, const char *out, struct args *opts)
{
	struct args a;

	args_init(&a);
	args_push(&a, "brk-cpp");
	if (out) {
		args_push(&a, "-o");
		args_push(&a, out);
	}
	for (int i = 0; i < opts->n; i++)
		args_push(&a, opts->v[i]);
	args_push(&a, input);
	run_or_die("brk-cpp", &a);
	free(a.v);
	return 0;
}

static int run_cc1(const char *input, const char *out, bool hosted, bool pic,
		   const char *tls_model)
{
	struct args a;

	args_init(&a);
	args_push(&a, "brk-cc1");
	args_push(&a, "-o");
	args_push(&a, out);
	args_push(&a, hosted ? "-fhosted" : "-ffreestanding");
	if (pic)
		args_push(&a, "-fpic");
	if (tls_model) {
		char opt[64];

		snprintf(opt, sizeof(opt), "-ftls-model=%s", tls_model);
		args_push(&a, opt);
	}
	args_push(&a, input);
	run_or_die("brk-cc1", &a);
	free(a.v);
	return 0;
}

static int run_as(const char *input, const char *out, bool cco2)
{
	struct args a;

	args_init(&a);
	args_push(&a, "brk-as");
	args_push(&a, "-o");
	args_push(&a, out);
	if (cco2)
		args_push(&a, "--cco2-object");
	args_push(&a, input);
	run_or_die("brk-as", &a);
	free(a.v);
	return 0;
}

static void compile_to_object(const char *input, const char *obj,
			      struct driver *d)
{
	char *pp;
	char *asm_path;

	if (ends_with(input, ".s")) {
		run_as(input, obj, d->cco2_object);
		return;
	}
	pp = temp_for(input, ".i");
	asm_path = temp_for(input, ".s");
	run_cpp(input, pp, &d->cpp_opts);
	run_cc1(pp, asm_path, d->hosted, d->pic, d->tls_model);
	run_as(asm_path, obj, d->cco2_object);
}

static void compile_each(struct driver *d, const char *suffix, bool assemble)
{
	int i;

	for (i = 0; i < d->ninputs; i++) {
		char *out;

		if (ends_with(d->inputs[i], ".o"))
			brkcc_fatal("cannot use %s with object file '%s'",
			      assemble ? "-c" : "-S", d->inputs[i]);
		out = (d->out_given && d->ninputs == 1) ?
			      (char *)d->out :
			      replace_suffix(d->inputs[i], suffix);
		if (ends_with(d->inputs[i], ".s")) {
			if (!assemble)
				brkcc_fatal("cannot use -S with assembly file '%s'",
				      d->inputs[i]);
			run_as(d->inputs[i], out, d->cco2_object);
		} else if (assemble) {
			char *pp = temp_for(d->inputs[i], ".i");
			char *asm_path = temp_for(d->inputs[i], ".s");

			run_cpp(d->inputs[i], pp, &d->cpp_opts);
			run_cc1(pp, asm_path, d->hosted, d->pic, d->tls_model);
			run_as(asm_path, out, d->cco2_object);
		} else {
			char *pp = temp_for(d->inputs[i], ".i");

			run_cpp(d->inputs[i], pp, &d->cpp_opts);
			run_cc1(pp, out, d->hosted, d->pic, d->tls_model);
		}
		if (out != d->out)
			free(out);
	}
}

static void add_default_libraries(struct driver *d)
{
	bool has_libc = false;
	bool has_libgcc = false;
	int i;

	if (d->shared)
		return;

	for (i = 0; i < d->lib_names.n; i++) {
		if (!strcmp(d->lib_names.v[i], "c") ||
		    !strcmp(d->lib_names.v[i], "libc"))
			has_libc = true;
		if (!strcmp(d->lib_names.v[i], "gcc") ||
		    !strcmp(d->lib_names.v[i], "libgcc"))
			has_libgcc = true;
	}
	if (d->hosted && !has_libc) {
		args_push(&d->lib_names, "c");
		has_libc = true;
	}
	if (has_libc && !has_libgcc && !d->dynamic_link)
		args_push(&d->lib_names, "gcc");
}

static void link_inputs(struct driver *d, const char *out)
{
	struct args a;
	const char **objs = NULL;
	int nobjs = 0;
	int i;

	for (i = 0; i < d->ninputs; i++) {
		const char *input = d->inputs[i];

		if (ends_with(input, ".o")) {
			objs = brkcc_xrealloc(objs,
					(size_t)(nobjs + 1) * sizeof(*objs));
			objs[nobjs++] = input;
		} else {
			char *obj = make_temp(".o");

			compile_to_object(input, obj, d);
			objs = brkcc_xrealloc(objs,
					(size_t)(nobjs + 1) * sizeof(*objs));
			objs[nobjs++] = obj;
		}
	}
	if (d->dynamic_link && !d->shared && !d->crt1) {
		const char *env = getenv("BRK_CC_CRT1");

		if (env && access(env, R_OK) == 0)
			d->crt1 = env;
		else if (access("/usr/lib/crt1.o", R_OK) == 0)
			d->crt1 = "/usr/lib/crt1.o";
	}
	if (d->crt1 && !d->shared) {
		objs = brkcc_xrealloc(objs,
				(size_t)(nobjs + 1) * sizeof(*objs));
		memmove(objs + 1, objs, (size_t)nobjs * sizeof(*objs));
		objs[0] = d->crt1;
		nobjs++;
	}
	add_default_libraries(d);

	args_init(&a);
	args_push(&a, "brk-ld");
	args_push(&a, "-o");
	args_push(&a, out);
	args_push(&a, d->hosted ? "-fhosted" : "-ffreestanding");
	if (d->symbolic)
		args_push(&a, "-Bsymbolic");
	if (d->rpath) {
		args_push(&a, "-rpath");
		args_push(&a, d->rpath);
	}
	if (d->pie)
		args_push(&a, "-pie");
	if (d->shared)
		args_push(&a, "-shared");
	if (d->dynamic_link) {
		args_push(&a, "-dynamic-linker");
		args_push(&a, d->interp);
	}
	if (d->soname) {
		args_push(&a, "-soname");
		args_push(&a, d->soname);
	}
	for (i = 0; i < d->ld_dirs.n; i++) {
		args_push(&a, "-L");
		args_push(&a, d->ld_dirs.v[i]);
	}
	for (i = 0; i < d->lib_names.n; i++) {
		args_push(&a, "-l");
		args_push(&a, d->lib_names.v[i]);
	}
	for (i = 0; i < nobjs; i++)
		args_push(&a, objs[i]);
	run_or_die("brk-ld", &a);
	free(a.v);
	free(objs);
}

int main(int argc, char **argv)
{
	struct driver d;
	int i;

	memset(&d, 0, sizeof(d));
	d.hosted = true;
	d.out = "a.out";
	{
		char resolved[4096];

		if (realpath(argv[0], resolved))
			snprintf(program_path, sizeof(program_path), "%s",
				 resolved);
		else
			snprintf(program_path, sizeof(program_path), "%s",
				 argv[0]);
	}

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-o")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			d.out = argv[++i];
			d.out_given = true;
		} else if (!strcmp(argv[i], "-c")) {
			d.compile_only = true;
		} else if (!strcmp(argv[i], "--cco2-object")) {
			d.cco2_object = true;
		} else if (!strcmp(argv[i], "-ffreestanding")) {
			d.force_freestanding = true;
		} else if (!strcmp(argv[i], "-fhosted")) {
			d.force_hosted = true;
		} else if (!strcmp(argv[i], "-fpic") ||
			   !strcmp(argv[i], "-fPIC")) {
			set_pic(&d, argv[i][3] == 'P' ? 2 : 1);
		} else if (!strcmp(argv[i], "-fno-pic")) {
			d.pic = false;
		} else if (!strcmp(argv[i], "-pie")) {
			d.pie = true;
		} else if (!strcmp(argv[i], "-no-pie")) {
			d.pie = false;
		} else if (!strcmp(argv[i], "-shared")) {
			d.shared = true;
			d.tls_model = "global-dynamic";
			set_pic(&d, 1);
		} else if (!strcmp(argv[i], "-dynamic-linker")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			d.dynamic_link = true;
			d.interp = argv[++i];
			set_pic(&d, 1);
		} else if (!strcmp(argv[i], "-soname")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			d.soname = argv[++i];
		} else if (!strcmp(argv[i], "-rpath") || !strcmp(argv[i], "-R")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			d.rpath = argv[++i];
		} else if (!strncmp(argv[i], "-Wl,-rpath,", 11)) {
			d.rpath = argv[i] + 11;
		} else if (!strcmp(argv[i], "-Bsymbolic")) {
			d.symbolic = true;
		} else if (!strcmp(argv[i], "-ftls-model=global-dynamic")) {
			d.tls_model = "global-dynamic";
		} else if (!strcmp(argv[i], "-ftls-model=initial-exec")) {
			d.tls_model = "initial-exec";
		} else if (!strcmp(argv[i], "-ftls-model=local-exec")) {
			d.tls_model = "local-exec";
		} else if (!strcmp(argv[i], "-crt1")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			d.crt1 = argv[++i];
		} else if (!strcmp(argv[i], "-S")) {
			d.assembly_only = true;
		} else if (!strcmp(argv[i], "-E")) {
			d.preprocess_only = true;
		} else if (!strcmp(argv[i], "-I")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			args_push(&d.cpp_opts, "-I");
			args_push(&d.cpp_opts, argv[++i]);
		} else if (!strncmp(argv[i], "-I", 2) && argv[i][2]) {
			args_push(&d.cpp_opts, argv[i]);
		} else if (!strcmp(argv[i], "-isystem") ||
			   !strcmp(argv[i], "-idirafter")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			args_push(&d.cpp_opts, argv[i]);
			args_push(&d.cpp_opts, argv[++i]);
		} else if (!strcmp(argv[i], "-L")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			args_push(&d.ld_dirs, argv[++i]);
		} else if (!strncmp(argv[i], "-L", 2) && argv[i][2]) {
			args_push(&d.ld_dirs, argv[i] + 2);
		} else if (!strcmp(argv[i], "-l")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			args_push(&d.lib_names, argv[++i]);
		} else if (!strncmp(argv[i], "-l", 2) && argv[i][2]) {
			args_push(&d.lib_names, argv[i] + 2);
		} else if (!strcmp(argv[i], "-D")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			args_push(&d.cpp_opts, "-D");
			args_push(&d.cpp_opts, argv[++i]);
		} else if (!strncmp(argv[i], "-D", 2) && argv[i][2]) {
			args_push(&d.cpp_opts, argv[i]);
		} else if (!strcmp(argv[i], "-U")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			args_push(&d.cpp_opts, "-U");
			args_push(&d.cpp_opts, argv[++i]);
		} else if (!strncmp(argv[i], "-U", 2) && argv[i][2]) {
			args_push(&d.cpp_opts, argv[i]);
		} else if (!strcmp(argv[i], "-std")) {
			if (i + 1 >= argc)
				usage(argv[0]);
			args_push(&d.cpp_opts, "-std");
			args_push(&d.cpp_opts, argv[++i]);
		} else if (!strncmp(argv[i], "-std=", 5) && argv[i][5]) {
			args_push(&d.cpp_opts, argv[i]);
		} else if (!strcmp(argv[i], "-v")) {
			verbose = true;
		} else if (!strcmp(argv[i], "-save-temps") ||
			   !strcmp(argv[i], "--save-temps")) {
			keep_temps = true;
		} else if (!strcmp(argv[i], "-h") ||
			   !strcmp(argv[i], "--help")) {
			usage(argv[0]);
			return 0;
		} else if (argv[i][0] == '-') {
			fprintf(stderr, "cc: unknown option '%s'\n", argv[i]);
			usage(argv[0]);
			return 2;
		} else {
			d.inputs =
				brkcc_xrealloc(d.inputs, (size_t)(d.ninputs + 1) *
							   sizeof(*d.inputs));
			d.inputs[d.ninputs++] = argv[i];
		}
	}
	if (d.ninputs == 0) {
		usage(argv[0]);
		return 2;
	}
	if (d.compile_only && d.preprocess_only)
		brkcc_fatal("-c and -E are mutually exclusive");
	if (d.assembly_only && d.preprocess_only)
		brkcc_fatal("-S and -E are mutually exclusive");
	if (d.assembly_only && d.compile_only)
		brkcc_fatal("-S and -c are mutually exclusive");
	if ((d.compile_only || d.assembly_only) && d.ninputs > 1 && d.out_given)
		brkcc_fatal("-o with %s requires a single input file",
		      d.compile_only ? "-c" : "-S");

	if (d.force_hosted)
		d.hosted = true;
	if (d.force_freestanding)
		d.hosted = false;

	if (d.preprocess_only) {
		run_cpp_all(&d);
		cleanup_temps();
		return 0;
	}
	if (d.assembly_only) {
		compile_each(&d, ".s", false);
		cleanup_temps();
		return 0;
	}
	if (d.compile_only) {
		compile_each(&d, ".o", true);
		cleanup_temps();
		return 0;
	}

	link_inputs(&d, d.out);
	cleanup_temps();
	return 0;
}
