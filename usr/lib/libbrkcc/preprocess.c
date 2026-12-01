#include <libbrkcc.h>

#include <limits.h>
#include <time.h>

/* ------------------------------------------------------------------ */
/* preprocessor                                                        */
/* ------------------------------------------------------------------ */

struct macro {
	char *name;
	char *body;
	bool is_func;
	char **params;
	int nparams;
	bool variadic;
	struct macro *next;
};

struct hide {
	struct macro *m;
	struct hide *next;
};

struct inc_path {
	char *path;
	struct inc_path *next;
};

struct once_path {
	char *path;
	struct once_path *next;
};

struct cond {
	bool parent_active;
	bool active;
	bool taken;
	bool seen_else;
	struct cond *prev;
};

static struct macro *macros;
static const char *pp_cur_path;
static int pp_cur_line;
static const char *pp_display_file;
static char *pp_owned_display;
static int pp_line_delta;
static struct inc_path *inc_paths;
static struct inc_path *inc_tail;
static struct inc_path *inc_after_paths;
static struct inc_path *inc_after_tail;
static struct once_path *once_paths;
static struct cond *conds;
static int pp_include_depth;

#define PP_MAX_INCLUDE 32
#define PP_MAX_EXPAND 100

static const char *pp_std_version = "201112L";
static bool pp_strict_ansi;
static unsigned long pp_counter;

static struct macro *find_macro(const char *name)
{
	struct macro *m;

	for (m = macros; m; m = m->next) {
		if (!strcmp(m->name, name))
			return m;
	}
	return NULL;
}

static void free_macro_params(struct macro *m)
{
	int i;

	if (!m->params)
		return;
	for (i = 0; i < m->nparams; i++)
		free(m->params[i]);
	free(m->params);
	m->params = NULL;
	m->nparams = 0;
	m->variadic = false;
}

static void define_macro(const char *name, const char *body)
{
	struct macro *m = find_macro(name);

	if (!m) {
		m = brkcc_xcalloc(1, sizeof(*m));
		m->name = brkcc_xstrdup(name);
		m->next = macros;
		macros = m;
	} else {
		free(m->body);
		free_macro_params(m);
	}
	m->is_func = false;
	m->body = brkcc_xstrdup(body);
}

static void define_func_macro(const char *name, char **params, int nparams,
			      bool variadic, const char *body)
{
	struct macro *m = find_macro(name);

	if (!m) {
		m = brkcc_xcalloc(1, sizeof(*m));
		m->name = brkcc_xstrdup(name);
		m->next = macros;
		macros = m;
	} else {
		free(m->body);
		free_macro_params(m);
	}
	m->is_func = true;
	m->params = params;
	m->nparams = nparams;
	m->variadic = variadic;
	m->body = brkcc_xstrdup(body);
}

static void undef_macro(const char *name)
{
	struct macro **pp;

	for (pp = &macros; *pp; pp = &(*pp)->next) {
		if (!strcmp((*pp)->name, name)) {
			struct macro *m = *pp;

			*pp = m->next;
			free(m->name);
			free(m->body);
			free_macro_params(m);
			free(m);
			return;
		}
	}
}

struct saved_macro {
	char *name;
	char *body;
	char **params;
	int nparams;
	bool is_func;
	bool variadic;
	bool existed;
	struct saved_macro *next;
};

static struct saved_macro *saved_macros;

static void push_macro_save(const char *name)
{
	struct saved_macro *s = brkcc_xcalloc(1, sizeof(*s));
	struct macro *m = find_macro(name);
	int i;

	s->name = brkcc_xstrdup(name);
	s->existed = m != NULL;
	if (m) {
		s->is_func = m->is_func;
		s->variadic = m->variadic;
		s->body = brkcc_xstrdup(m->body);
		s->nparams = m->nparams;
		if (m->nparams > 0) {
			s->params = brkcc_xcalloc((size_t)m->nparams,
						  sizeof(*s->params));
			for (i = 0; i < m->nparams; i++)
				s->params[i] = brkcc_xstrdup(m->params[i]);
		}
	}
	s->next = saved_macros;
	saved_macros = s;
}

static void pop_macro_restore(const char *name)
{
	struct saved_macro **pp;
	struct saved_macro *s;

	for (pp = &saved_macros; *pp; pp = &(*pp)->next) {
		if (!strcmp((*pp)->name, name))
			break;
	}
	s = *pp;
	if (!s)
		return;
	*pp = s->next;
	if (s->existed) {
		if (s->is_func)
			define_func_macro(s->name, s->params, s->nparams,
					  s->variadic, s->body);
		else
			define_macro(s->name, s->body);
	} else {
		undef_macro(s->name);
	}
	free(s->name);
	free(s->body);
	for (int i = 0; i < s->nparams; i++)
		free(s->params[i]);
	free(s->params);
	free(s);
}

void brkcc_pp_set_std(const char *std)
{
	if (!std)
		return;
	if (!strcmp(std, "c99")) {
		pp_std_version = "199901L";
		pp_strict_ansi = true;
	} else if (!strcmp(std, "gnu99")) {
		pp_std_version = "199901L";
		pp_strict_ansi = false;
	} else if (!strcmp(std, "c11")) {
		pp_std_version = "201112L";
		pp_strict_ansi = true;
	} else if (!strcmp(std, "gnu11")) {
		pp_std_version = "201112L";
		pp_strict_ansi = false;
	} else if (!strcmp(std, "c17") || !strcmp(std, "c18")) {
		pp_std_version = "201710L";
		pp_strict_ansi = true;
	} else if (!strcmp(std, "gnu17") || !strcmp(std, "gnu18")) {
		pp_std_version = "201710L";
		pp_strict_ansi = false;
	} else {
		brkcc_fatal("unknown C standard '%s'", std);
	}
}

void brkcc_pp_add_inc_path(const char *path)
{
	struct inc_path *p = brkcc_xcalloc(1, sizeof(*p));

	p->path = brkcc_xstrdup(path);
	if (inc_tail)
		inc_tail->next = p;
	else
		inc_paths = p;
	inc_tail = p;
}

void brkcc_pp_add_inc_path_after(const char *path)
{
	struct inc_path *p = brkcc_xcalloc(1, sizeof(*p));

	p->path = brkcc_xstrdup(path);
	if (inc_after_tail)
		inc_after_tail->next = p;
	else
		inc_after_paths = p;
	inc_after_tail = p;
}

static void pp_define_cli(const char *arg)
{
	const char *eq = strchr(arg, '=');
	char *name;
	char *body;

	if (eq) {
		name = brkcc_xstrndup(arg, (size_t)(eq - arg));
		body = brkcc_xstrdup(eq + 1);
	} else {
		name = brkcc_xstrdup(arg);
		body = brkcc_xstrdup("1");
	}
	if (!name[0])
		brkcc_fatal("bad -D option");
	define_macro(name, body);
	free(name);
	free(body);
}

static void pp_undef_cli(const char *name)
{
	undef_macro(name);
}

struct cli_macro {
	bool undef;
	char *arg;
	struct cli_macro *next;
};

static struct cli_macro *cli_macros;
static struct cli_macro *cli_macros_tail;

void brkcc_record_cli_macro(bool undef, const char *arg)
{
	struct cli_macro *m = brkcc_xcalloc(1, sizeof(*m));

	m->undef = undef;
	m->arg = brkcc_xstrdup(arg);
	if (cli_macros_tail)
		cli_macros_tail->next = m;
	else
		cli_macros = m;
	cli_macros_tail = m;
}

struct predef {
	const char *name;
	const char *body;
};

static const struct predef predefs[] = {
	{ "__SIZE_TYPE__", "unsigned long" },
	{ "__PTRDIFF_TYPE__", "long" },
	{ "__WCHAR_TYPE__", "int" },
	{ "__WINT_TYPE__", "unsigned int" },

	{ "__INT8_TYPE__", "signed char" },
	{ "__UINT8_TYPE__", "unsigned char" },
	{ "__INT16_TYPE__", "short" },
	{ "__UINT16_TYPE__", "unsigned short" },
	{ "__INT32_TYPE__", "int" },
	{ "__UINT32_TYPE__", "unsigned int" },
	{ "__INT64_TYPE__", "long" },
	{ "__UINT64_TYPE__", "unsigned long" },

	{ "__INT_LEAST8_TYPE__", "signed char" },
	{ "__UINT_LEAST8_TYPE__", "unsigned char" },
	{ "__INT_LEAST16_TYPE__", "short" },
	{ "__UINT_LEAST16_TYPE__", "unsigned short" },
	{ "__INT_LEAST32_TYPE__", "int" },
	{ "__UINT_LEAST32_TYPE__", "unsigned int" },
	{ "__INT_LEAST64_TYPE__", "long" },
	{ "__UINT_LEAST64_TYPE__", "unsigned long" },

	{ "__INT_FAST8_TYPE__", "signed char" },
	{ "__UINT_FAST8_TYPE__", "unsigned char" },
	{ "__INT_FAST16_TYPE__", "long" },
	{ "__UINT_FAST16_TYPE__", "unsigned long" },
	{ "__INT_FAST32_TYPE__", "long" },
	{ "__UINT_FAST32_TYPE__", "unsigned long" },
	{ "__INT_FAST64_TYPE__", "long" },
	{ "__UINT_FAST64_TYPE__", "unsigned long" },

	{ "__INTPTR_TYPE__", "long" },
	{ "__UINTPTR_TYPE__", "unsigned long" },
	{ "__INTMAX_TYPE__", "long" },
	{ "__UINTMAX_TYPE__", "unsigned long" },

	{ "__INT8_MAX__", "127" },
	{ "__UINT8_MAX__", "255" },
	{ "__INT16_MAX__", "32767" },
	{ "__UINT16_MAX__", "65535" },
	{ "__INT32_MAX__", "2147483647" },
	{ "__UINT32_MAX__", "4294967295U" },
	{ "__INT64_MAX__", "9223372036854775807L" },
	{ "__UINT64_MAX__", "18446744073709551615UL" },

	{ "__INT_LEAST8_MAX__", "127" },
	{ "__UINT_LEAST8_MAX__", "255" },
	{ "__INT_LEAST16_MAX__", "32767" },
	{ "__UINT_LEAST16_MAX__", "65535" },
	{ "__INT_LEAST32_MAX__", "2147483647" },
	{ "__UINT_LEAST32_MAX__", "4294967295U" },
	{ "__INT_LEAST64_MAX__", "9223372036854775807L" },
	{ "__UINT_LEAST64_MAX__", "18446744073709551615UL" },

	{ "__INT_FAST8_MAX__", "127" },
	{ "__UINT_FAST8_MAX__", "255" },
	{ "__INT_FAST16_MAX__", "9223372036854775807L" },
	{ "__UINT_FAST16_MAX__", "18446744073709551615UL" },
	{ "__INT_FAST32_MAX__", "9223372036854775807L" },
	{ "__UINT_FAST32_MAX__", "18446744073709551615UL" },
	{ "__INT_FAST64_MAX__", "9223372036854775807L" },
	{ "__UINT_FAST64_MAX__", "18446744073709551615UL" },

	{ "__INTPTR_MAX__", "9223372036854775807L" },
	{ "__UINTPTR_MAX__", "18446744073709551615UL" },
	{ "__INTMAX_MAX__", "9223372036854775807L" },
	{ "__UINTMAX_MAX__", "18446744073709551615UL" },
	{ "__SIZE_MAX__", "18446744073709551615UL" },
	{ "__PTRDIFF_MAX__", "9223372036854775807L" },

	{ "__SCHAR_MAX__", "127" },
	{ "__SHRT_MAX__", "32767" },
	{ "__INT_MAX__", "2147483647" },
	{ "__LONG_MAX__", "9223372036854775807L" },
	{ "__LONG_LONG_MAX__", "9223372036854775807LL" },
	{ "__WCHAR_MAX__", "2147483647" },
	{ "__WCHAR_MIN__", "(-2147483647 - 1)" },
	{ "__WINT_MAX__", "4294967295U" },
	{ "__WINT_MIN__", "0U" },
	{ "__SIG_ATOMIC_MAX__", "2147483647" },
	{ "__SIG_ATOMIC_MIN__", "(-2147483647 - 1)" },

	{ "__CHAR_BIT__", "8" },
	{ "__CHAR_UNSIGNED__", "1" },
	{ "__SIZEOF_SHORT__", "2" },
	{ "__SIZEOF_INT__", "4" },
	{ "__SIZEOF_LONG__", "8" },
	{ "__SIZEOF_LONG_LONG__", "8" },
	{ "__SIZEOF_FLOAT__", "4" },
	{ "__SIZEOF_DOUBLE__", "8" },
	{ "__SIZEOF_SIZE_T__", "8" },
	{ "__SIZEOF_PTRDIFF_T__", "8" },
	{ "__SIZEOF_POINTER__", "8" },

	{ "__ORDER_LITTLE_ENDIAN__", "1234" },
	{ "__ORDER_BIG_ENDIAN__", "4321" },
	{ "__ORDER_PDP_ENDIAN__", "3412" },
	{ "__BYTE_ORDER__", "1234" },

	{ "__FLT_RADIX__", "2" },
	{ "__FLT_MANT_DIG__", "24" },
	{ "__DBL_MANT_DIG__", "53" },
	{ "__LDBL_MANT_DIG__", "53" },
	{ "__FLT_DIG__", "6" },
	{ "__DBL_DIG__", "15" },
	{ "__LDBL_DIG__", "15" },
	{ "__FLT_MIN_EXP__", "(-125)" },
	{ "__DBL_MIN_EXP__", "(-1021)" },
	{ "__LDBL_MIN_EXP__", "(-1021)" },
	{ "__FLT_MIN_10_EXP__", "(-37)" },
	{ "__DBL_MIN_10_EXP__", "(-307)" },
	{ "__LDBL_MIN_10_EXP__", "(-307)" },
	{ "__FLT_MAX_EXP__", "128" },
	{ "__DBL_MAX_EXP__", "1024" },
	{ "__LDBL_MAX_EXP__", "1024" },
	{ "__FLT_MAX_10_EXP__", "38" },
	{ "__DBL_MAX_10_EXP__", "308" },
	{ "__LDBL_MAX_10_EXP__", "308" },
	{ "__FLT_MAX__", "3.40282347e+38F" },
	{ "__DBL_MAX__", "1.7976931348623157e+308" },
	{ "__LDBL_MAX__", "1.7976931348623157e+308" },
	{ "__FLT_EPSILON__", "1.19209290e-7F" },
	{ "__DBL_EPSILON__", "2.2204460492503131e-16" },
	{ "__LDBL_EPSILON__", "2.2204460492503131e-16" },
	{ "__FLT_MIN__", "1.17549435e-38F" },
	{ "__DBL_MIN__", "2.2250738585072014e-308" },
	{ "__LDBL_MIN__", "2.2250738585072014e-308" },
	{ "__FLT_DENORM_MIN__", "1.40129846e-45F" },
	{ "__DBL_DENORM_MIN__", "4.9406564584124654e-324" },
	{ "__LDBL_DENORM_MIN__", "4.9406564584124654e-324" },
	{ "__FLT_DECIMAL_DIG__", "9" },
	{ "__DBL_DECIMAL_DIG__", "17" },
	{ "__LDBL_DECIMAL_DIG__", "17" },
	{ "__DECIMAL_DIG__", "17" },
	{ "__FLT_HAS_DENORM__", "1" },
	{ "__DBL_HAS_DENORM__", "1" },
	{ "__LDBL_HAS_DENORM__", "1" },
	{ "__FLT_HAS_INFINITY__", "1" },
	{ "__DBL_HAS_INFINITY__", "1" },
	{ "__LDBL_HAS_INFINITY__", "1" },
	{ "__FLT_HAS_QUIET_NAN__", "1" },
	{ "__DBL_HAS_QUIET_NAN__", "1" },
	{ "__LDBL_HAS_QUIET_NAN__", "1" },
	{ "__FLT_EVAL_METHOD__", "0" },

	{ "__riscv", "1" },
	{ "__riscv_xlen", "64" },
	{ "__riscv_flen", "64" },
	{ "__riscv_float_abi_double", "1" },
	{ "__riscv_compressed", "0" },
	{ "__riscv_atomic", "1" },
	{ "__riscv_mul", "1" },
	{ "__riscv_div", "1" },
	{ "__ELF__", "1" },
	{ "__LP64__", "1" },
	{ "_LP64", "1" },
};

static void define_predefs(void)
{
	size_t i;

	for (i = 0; i < sizeof(predefs) / sizeof(predefs[0]); i++)
		define_macro(predefs[i].name, predefs[i].body);
}

void brkcc_apply_cli_macros(void)
{
	struct cli_macro *m;

	macros = NULL;
	pp_counter = 0;
	define_predefs();
	define_macro("__STDC_HOSTED__", "1");
	define_macro("__STDC_VERSION__", pp_std_version);
	if (pp_strict_ansi)
		define_macro("__STRICT_ANSI__", "1");
	for (m = cli_macros; m; m = m->next) {
		if (m->undef)
			pp_undef_cli(m->arg);
		else
			pp_define_cli(m->arg);
	}
}

int brkcc_try_read_file(const char *path, char **out, int *out_len)
{
	int fd = open(path, O_RDONLY);
	long sz;
	long off;
	char *buf;

	if (fd < 0)
		return -1;
	sz = lseek(fd, 0, SEEK_END);
	if (sz < 0) {
		close(fd);
		return -1;
	}
	if (lseek(fd, 0, SEEK_SET) < 0) {
		close(fd);
		return -1;
	}
	buf = brkcc_xmalloc((size_t)sz + 1);
	off = 0;
	while (off < sz) {
		ssize_t n = read(fd, buf + off, (size_t)(sz - off));

		if (n <= 0) {
			close(fd);
			free(buf);
			return -1;
		}
		off += (long)n;
	}
	buf[sz] = '\0';
	close(fd);
	*out = buf;
	*out_len = (int)sz;
	return 0;
}

static char *join_path(const char *dir, const char *name)
{
	size_t dl = strlen(dir);
	size_t nl = strlen(name);
	char *p = brkcc_xmalloc(dl + nl + 2);

	memcpy(p, dir, dl);
	p[dl] = '/';
	memcpy(p + dl + 1, name, nl + 1);
	return p;
}

static char *path_dirname(const char *path)
{
	const char *slash = strrchr(path, '/');

	if (!slash)
		return brkcc_xstrdup(".");
	if (slash == path)
		return brkcc_xstrdup("/");
	return brkcc_xstrndup(path, (size_t)(slash - path));
}

/*
 * Canonical absolute path for the #pragma once registry.  realpath()
 * also folds "." and ".." and follows symlinks, so every spelling of
 * the same file maps to one entry.
 */
static char *canonical_path(const char *path)
{
	char resolved[PATH_MAX];

	if (realpath(path, resolved))
		return brkcc_xstrdup(resolved);
	return brkcc_xstrdup(path);
}

static bool once_seen(const char *path)
{
	struct once_path *p;

	for (p = once_paths; p; p = p->next) {
		if (!strcmp(p->path, path))
			return true;
	}
	return false;
}

static void once_mark(const char *path)
{
	struct once_path *p;

	if (once_seen(path))
		return;
	p = brkcc_xcalloc(1, sizeof(*p));
	p->path = brkcc_xstrdup(path);
	p->next = once_paths;
	once_paths = p;
}

static void once_clear(void)
{
	struct once_path *p = once_paths;

	while (p) {
		struct once_path *next = p->next;

		free(p->path);
		free(p);
		p = next;
	}
	once_paths = NULL;
}

static bool is_space_ch(int c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
	       c == '\f' || c == '\v';
}

static char *splice_lines(const char *src, int len, int *out_len)
{
	struct brkcc_buf out;
	int i;

	brkcc_buf_init(&out);
	for (i = 0; i < len; i++) {
		if (src[i] == '\\' && i + 1 < len && src[i + 1] == '\n') {
			i++;
			continue;
		}
		if (src[i] == '\\' && i + 2 < len && src[i + 1] == '\r' &&
		    src[i + 2] == '\n') {
			i += 2;
			continue;
		}
		brkcc_buf_byte(&out, (unsigned char)src[i]);
	}
	*out_len = out.len;
	return (char *)out.data;
}

static char *strip_comments(const char *src, int len, int *out_len)
{
	struct brkcc_buf out;
	int i = 0;

	brkcc_buf_init(&out);
	while (i < len) {
		int c = (unsigned char)src[i];

		if (c == '/' && i + 1 < len && src[i + 1] == '/') {
			i += 2;
			while (i < len && src[i] != '\n')
				i++;
			continue;
		}
		if (c == '/' && i + 1 < len && src[i + 1] == '*') {
			i += 2;
			while (i < len && !(src[i] == '*' && i + 1 < len &&
					    src[i + 1] == '/')) {
				if (src[i] == '\n')
					brkcc_buf_byte(&out, '\n');
				i++;
			}
			if (i >= len)
				brkcc_fatal("unterminated block comment");
			i += 2;
			continue;
		}
		if (c == '"' || c == '\'') {
			int q = c;

			brkcc_buf_byte(&out, c);
			i++;
			while (i < len) {
				int d = (unsigned char)src[i];

				brkcc_buf_byte(&out, d);
				i++;
				if (d == '\\' && i < len) {
					brkcc_buf_byte(&out, (unsigned char)src[i]);
					i++;
					continue;
				}
				if (d == q)
					break;
				if (d == '\n')
					break;
			}
			continue;
		}
		brkcc_buf_byte(&out, c);
		i++;
	}
	*out_len = out.len;
	return (char *)out.data;
}

static bool pp_active(void)
{
	return !conds || conds->active;
}

static bool predefined_name(const char *name)
{
	return !strcmp(name, "__FILE__") || !strcmp(name, "__LINE__") ||
	       !strcmp(name, "__STDC__") ||
	       !strcmp(name, "__STDC_VERSION__") ||
	       !strcmp(name, "__DATE__") || !strcmp(name, "__TIME__") ||
	       !strcmp(name, "__COUNTER__");
}

static char *trim_right(char *s)
{
	char *e = s + strlen(s);

	while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r'))
		*--e = '\0';
	return s;
}

static char pp_date_buf[64];
static char pp_time_buf[64];
static bool pp_datetime_ready;

static void pp_prepare_datetime(void)
{
	static const char *const months[] = {
		"Jan", "Feb", "Mar", "Apr", "May", "Jun",
		"Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
	};
	struct tm tm;
	time_t now;

	if (pp_datetime_ready)
		return;
	pp_datetime_ready = true;
	now = time(NULL);
	if (now == (time_t)-1 || !localtime_r(&now, &tm) || tm.tm_mon < 0 ||
	    tm.tm_mon > 11) {
		strcpy(pp_date_buf, "??? ?? ????");
		strcpy(pp_time_buf, "??:??:??");
		return;
	}
	snprintf(pp_date_buf, sizeof(pp_date_buf), "%s %2d %04d",
		 months[tm.tm_mon], tm.tm_mday, tm.tm_year + 1900);
	snprintf(pp_time_buf, sizeof(pp_time_buf), "%02d:%02d:%02d",
		 tm.tm_hour, tm.tm_min, tm.tm_sec);
}

static void expand_func_macro(struct brkcc_buf *out, struct macro *m,
			      const char *text, int *pos, struct hide *hide,
			      int depth);

static bool macro_is_hidden(struct hide *hide, struct macro *m)
{
	struct hide *h;

	for (h = hide; h; h = h->next) {
		if (h->m == m)
			return true;
	}
	return false;
}

static bool tokens_merge(int a, int b)
{
	if (brkcc_is_ident_char(a) && brkcc_is_ident_char(b))
		return true;
	if ((a >= '0' && a <= '9' && b == '.') ||
	    (a == '.' && b >= '0' && b <= '9'))
		return true;
#define MERGE_PAIR(x, y) (a == (x) && b == (y))
	if (MERGE_PAIR('+', '+') || MERGE_PAIR('-', '-') ||
	    MERGE_PAIR('-', '>') || MERGE_PAIR('<', '<') ||
	    MERGE_PAIR('>', '>') || MERGE_PAIR('<', '=') ||
	    MERGE_PAIR('>', '=') || MERGE_PAIR('=', '=') ||
	    MERGE_PAIR('!', '=') || MERGE_PAIR('&', '&') ||
	    MERGE_PAIR('|', '|') || MERGE_PAIR('+', '=') ||
	    MERGE_PAIR('-', '=') || MERGE_PAIR('*', '=') ||
	    MERGE_PAIR('/', '=') || MERGE_PAIR('%', '=') ||
	    MERGE_PAIR('&', '=') || MERGE_PAIR('|', '=') ||
	    MERGE_PAIR('^', '=') || MERGE_PAIR('/', '*') ||
	    MERGE_PAIR('/', '/') || MERGE_PAIR('<', '<') ||
	    MERGE_PAIR('>', '>') || MERGE_PAIR('.', '.') ||
	    MERGE_PAIR('#', '#'))
		return true;
#undef MERGE_PAIR
	return false;
}

static void rescan_cross(struct brkcc_buf *out, const char *text, int *pos,
			 struct hide *hide, int depth)
{
	for (;;) {
		int end = out->len;
		int start;
		char *name;
		struct macro *m;
		int j;

		while (end > 0 && (out->data[end - 1] == ' ' ||
				   out->data[end - 1] == '\t'))
			end--;
		start = end;
		while (start > 0 &&
		       brkcc_is_ident_char(out->data[start - 1]))
			start--;
		if (start == end)
			return;
		name = brkcc_xstrndup((const char *)out->data + start,
				      (size_t)(end - start));
		m = find_macro(name);
		if (!m || !m->is_func || macro_is_hidden(hide, m)) {
			free(name);
			return;
		}
		j = *pos;
		while (text[j] && is_space_ch((unsigned char)text[j]))
			j++;
		if (text[j] != '(') {
			free(name);
			return;
		}
		out->len = start;
		expand_func_macro(out, m, text, &j, hide, depth);
		*pos = j;
		free(name);
	}
}

static void expand_into(struct brkcc_buf *out, const char *text, struct hide *hide,
			int depth)
{
	int i = 0;
	int n = (int)strlen(text);

	if (depth > PP_MAX_EXPAND)
		brkcc_fatal("macro expansion too deep");
	while (i < n) {
		int c = (unsigned char)text[i];

		if (c == '"' || c == '\'') {
			int q = c;

			brkcc_buf_byte(out, c);
			i++;
			while (i < n) {
				int d = (unsigned char)text[i];

				brkcc_buf_byte(out, d);
				i++;
				if (d == '\\' && i < n) {
					brkcc_buf_byte(out, (unsigned char)text[i]);
					i++;
					continue;
				}
				if (d == q)
					break;
			}
			continue;
		}
		if (brkcc_starts_ident(c)) {
			int start = i;
			char *name;
			struct macro *m;
			struct hide *h;
			bool hidden = false;

			while (i < n && brkcc_is_ident_char((unsigned char)text[i]))
				i++;
			name = brkcc_xstrndup(text + start, (size_t)(i - start));
			if (!strcmp(name, "__FILE__") && pp_cur_path) {
				const char *file = pp_display_file;
				const char *q;

				if (!file)
					file = pp_cur_path;
				brkcc_buf_byte(out, '"');
				for (q = file; *q; q++) {
					if (*q == '"' || *q == '\\')
						brkcc_buf_byte(out, '\\');
					brkcc_buf_byte(out, *q);
				}
				brkcc_buf_byte(out, '"');
				free(name);
				continue;
			}
			if (!strcmp(name, "__LINE__") && pp_cur_path) {
				char tmp[24];
				int tl = 0;
				long v = pp_cur_line;

				do {
					tmp[tl++] = (char)('0' + v % 10);
					v /= 10;
				} while (v);
				brkcc_buf_grow(out, tl);
				while (tl > 0)
					out->data[out->len++] =
						tmp[--tl];
				free(name);
				continue;
			}
			if (!strcmp(name, "__STDC__")) {
				brkcc_buf_byte(out, '1');
				free(name);
				continue;
			}
			if (!strcmp(name, "__COUNTER__")) {
				char tmp[32];
				int n = snprintf(tmp, sizeof(tmp), "%lu",
						 pp_counter++);

				brkcc_buf_grow(out, n);
				memcpy(out->data + out->len, tmp, (size_t)n);
				out->len += n;
				free(name);
				continue;
			}
			if (!strcmp(name, "__STDC_VERSION__")) {
				const char *ver = pp_std_version;
				int k;

				for (k = 0; ver[k]; k++)
					brkcc_buf_byte(out, (unsigned char)ver[k]);
				free(name);
				continue;
			}
			if (!strcmp(name, "__DATE__") ||
			    !strcmp(name, "__TIME__")) {
				const char *s;

				pp_prepare_datetime();
				if (!strcmp(name, "__DATE__"))
					s = pp_date_buf;
				else
					s = pp_time_buf;
				brkcc_buf_byte(out, '"');
				while (*s)
					brkcc_buf_byte(out, (unsigned char)*s++);
				brkcc_buf_byte(out, '"');
				free(name);
				continue;
			}
			m = find_macro(name);
			for (h = hide; h; h = h->next) {
				if (h->m == m) {
					hidden = true;
					break;
				}
			}
			if (m && !hidden) {
				if (m->is_func) {
					int j = i;

					while (j < n &&
					       is_space_ch(
						       (unsigned char)text[j]))
						j++;
					if (j < n && text[j] == '(') {
						expand_func_macro(out, m, text,
								  &j, hide,
								  depth);
						i = j;
						rescan_cross(out, text, &i, hide,
							     depth);
					} else {
						for (j = start; j < i; j++)
							brkcc_buf_byte(
								out,
								(unsigned char)
									text[j]);
					}
				} else {
					struct hide h2;

					h2.m = m;
					h2.next = hide;
					expand_into(out, m->body, &h2,
						    depth + 1);
					rescan_cross(out, text, &i, hide,
						     depth);
				}
			} else {
				int j;

				for (j = start; j < i; j++)
					brkcc_buf_byte(out, (unsigned char)text[j]);
			}
			free(name);
			continue;
		}
		brkcc_buf_byte(out, c);
		i++;
	}
}

struct marg {
	char *raw;
	char *exp;
};

static int macro_param_index(struct macro *m, const char *name)
{
	int i;

	for (i = 0; i < m->nparams; i++) {
		if (!strcmp(m->params[i], name))
			return i;
	}
	return -1;
}

static char *trim_slice(const char *s, int len)
{
	int a = 0;
	int b = len;

	while (a < b && is_space_ch((unsigned char)s[a]))
		a++;
	while (b > a && is_space_ch((unsigned char)s[b - 1]))
		b--;
	return brkcc_xstrndup(s + a, (size_t)(b - a));
}

/*
 * True when a function-like macro call opens parentheses on this
 * line that never close before the end of it.
 */
static bool pp_call_open(const char *line)
{
	const char *p = line;
	bool word = false;

	while (*p) {
		int c = (unsigned char)*p;

		if (c == '"' || c == '\'') {
			int q = c;

			p++;
			while (*p && *p != (char)q) {
				if (*p == '\\' && p[1])
					p++;
				p++;
			}
			if (*p)
				p++;
			word = false;
			continue;
		}
		if (brkcc_starts_ident(c)) {
			char *name;
			int nl = 0;

			while (brkcc_is_ident_char((unsigned char)p[nl]))
				nl++;
			name = brkcc_xstrndup(p, (size_t)nl);
			p += nl;
			if (find_macro(name) && find_macro(name)->params)
				word = true;
			else
				word = false;
			free(name);
			continue;
		}
		if (c == '(' && word) {
			int depth = 1;
			const char *q = p + 1;

			while (*q) {
				int d = (unsigned char)*q;

				if (d == '"' || d == '\'') {
					int qc = d;

					q++;
					while (*q && *q != (char)qc) {
						if (*q == '\\' && q[1])
							q++;
						q++;
					}
					if (*q)
						q++;
					continue;
				}
				if (d == '(')
					depth++;
				else if (d == ')')
					depth--;
				if (!depth)
					break;
				q++;
			}
			if (depth > 0)
				return true;
			word = false;
			p = q + 1;
			continue;
		}
		if (c && !is_space_ch(c))
			word = false;
		p++;
	}
	return false;
}

static void expand_func_macro(struct brkcc_buf *out, struct macro *m,
			      const char *text, int *pos, struct hide *hide,
			      int depth)
{
	int n = (int)strlen(text);
	int p = *pos + 1;
	struct marg *args = NULL;
	int nargs = 0;
	int cap = 0;
	int depthp = 1;
	int t = p;
	int i;
	char **exp;
	char *va;
	char *va_raw;
	struct brkcc_buf sub;
	struct hide h2;

	while (t < n && is_space_ch((unsigned char)text[t]))
		t++;
	if (t < n && text[t] == ')') {
		p = t + 1;
	} else {
		for (;;) {
			int start = p;
			int c;

			while (p < n) {
				c = (unsigned char)text[p];
				if (c == '"' || c == '\'') {
					int q = c;

					p++;
					while (p < n) {
						int d = (unsigned char)text[p];

						p++;
						if (d == '\\' && p < n) {
							p++;
							continue;
						}
						if (d == q)
							break;
					}
					continue;
				}
				if (c == '(') {
					depthp++;
					p++;
					continue;
				}
				if (c == ')') {
					depthp--;
					if (depthp == 0)
						break;
					p++;
					continue;
				}
				if (c == ',' && depthp == 1)
					break;
				p++;
			}
			if (p >= n)
				brkcc_fatal("unterminated macro invocation of '%s'",
				      m->name);
			if (nargs == cap) {
				cap = cap ? cap * 2 : 8;
				args = brkcc_xrealloc(args,
						(size_t)cap * sizeof(*args));
			}
			args[nargs].raw = trim_slice(text + start, p - start);
			args[nargs].exp = NULL;
			nargs++;
			if (text[p] == ')') {
				p++;
				break;
			}
			p++; /* comma */
		}
	}
	if (nargs == 0 && m->nparams == 1) {
		if (nargs == cap) {
			cap = cap ? cap * 2 : 8;
			args = brkcc_xrealloc(args, (size_t)cap * sizeof(*args));
		}
		args[0].raw = brkcc_xstrdup("");
		args[0].exp = NULL;
		nargs = 1;
	}
	if (m->variadic) {
		if (nargs < m->nparams)
			brkcc_fatal("macro '%s' expects at least %d arguments",
			      m->name, m->nparams);
	} else if (nargs != m->nparams) {
		brkcc_fatal("macro '%s' expects %d arguments, got %d", m->name,
		      m->nparams, nargs);
	}

	exp = brkcc_xcalloc((size_t)(nargs > 0 ? nargs : 1), sizeof(*exp));
	for (i = 0; i < nargs; i++) {
		struct brkcc_buf b;

		brkcc_buf_init(&b);
		expand_into(&b, args[i].raw, hide, depth + 1);
		brkcc_buf_byte(&b, 0);
		exp[i] = (char *)b.data;
	}

	va = brkcc_xstrdup("");
	va_raw = brkcc_xstrdup("");
	if (m->variadic && nargs > m->nparams) {
		struct brkcc_buf vb;
		struct brkcc_buf rb;

		brkcc_buf_init(&vb);
		brkcc_buf_init(&rb);
		for (i = m->nparams; i < nargs; i++) {
			size_t l = strlen(exp[i]);
			size_t rl = strlen(args[i].raw);

			if (i > m->nparams) {
				brkcc_buf_byte(&vb, ',');
				brkcc_buf_byte(&rb, ',');
			}
			brkcc_buf_grow(&vb, (int)l);
			memcpy(vb.data + vb.len, exp[i], l);
			vb.len += (int)l;
			brkcc_buf_grow(&rb, (int)rl);
			memcpy(rb.data + rb.len, args[i].raw, rl);
			rb.len += (int)rl;
		}
		brkcc_buf_byte(&vb, 0);
		brkcc_buf_byte(&rb, 0);
		va = (char *)vb.data;
		va_raw = (char *)rb.data;
	}

	brkcc_buf_init(&sub);
	{
		int bl = (int)strlen(m->body);
		int k = 0;
		bool after_paste = false;

		while (k < bl) {
			int c = (unsigned char)m->body[k];

			if (c == '"' || c == '\'') {
				int q = c;

				brkcc_buf_byte(&sub, c);
				k++;
				while (k < bl) {
					int d = (unsigned char)m->body[k];

					brkcc_buf_byte(&sub, d);
					k++;
					if (d == '\\' && k < bl) {
						brkcc_buf_byte(&sub,
							 (unsigned char)
								 m->body[k]);
						k++;
						continue;
					}
					if (d == q)
						break;
				}
				after_paste = false;
				continue;
			}
			if (c == '#') {
				if (k + 1 < bl &&
				    m->body[k + 1] == '#') {
					/* paste: retract the spaces before
					   ## and glue the next token on */
					while (sub.len > 0 &&
					       (sub.data[sub.len - 1] == ' ' ||
						sub.data[sub.len - 1] == '\t'))
						sub.len--;
					k += 2;
					after_paste = true;
					continue;
				}
				/* stringification of the next parameter */
				{
					int j = k + 1;
					int st, pi;
					char *name;
					const char *raw;

					while (j < bl &&
					       (m->body[j] == ' ' ||
						m->body[j] == '\t'))
						j++;
					st = j;
					while (j < bl &&
					       brkcc_is_ident_char(
						       (unsigned char)
							       m->body[j]))
						j++;
					if (j == st)
						brkcc_fatal("macro '%s': '#' must be followed by a parameter",
						      m->name);
					name = brkcc_xstrndup(m->body + st,
							(size_t)(j - st));
					pi = macro_param_index(m, name);
					if (pi >= 0) {
						raw = args[pi].raw;
					} else if (m->variadic &&
						   !strcmp(name,
							   "__VA_ARGS__")) {
						raw = va_raw;
					} else {
						brkcc_fatal("macro '%s': '#' applies to parameter '%s'",
						      m->name, name);
					}
					brkcc_buf_byte(&sub, '"');
					while (*raw == ' ' || *raw == '\t')
						raw++;
					{
						const char *e = raw +
							       strlen(raw);

						while (e > raw &&
						       (e[-1] == ' ' ||
							e[-1] == '\t'))
							e--;
						for (; raw < e; raw++) {
							if (*raw == '"' ||
							    *raw == '\\')
								brkcc_buf_byte(&sub,
									 '\\');
							brkcc_buf_byte(&sub, *raw);
						}
					}
					brkcc_buf_byte(&sub, '"');
					free(name);
					k = j;
					after_paste = false;
				}
				continue;
			}
			if (brkcc_starts_ident(c)) {
				int st = k;
				char *name;
				int pi;
				bool paste_next = false;
				bool substituted = false;
				int j;

				while (k < bl &&
				       brkcc_is_ident_char((unsigned char)m->body[k]))
					k++;
				name = brkcc_xstrndup(m->body + st, (size_t)(k - st));
				j = k;
				while (j < bl && (m->body[j] == ' ' ||
						  m->body[j] == '\t'))
					j++;
				if (j + 1 < bl && m->body[j] == '#' &&
				    m->body[j + 1] == '#')
					paste_next = true;
				pi = macro_param_index(m, name);
				if (pi >= 0) {
					const char *v =
						(paste_next || after_paste) ?
							args[pi].raw :
							exp[pi];
					size_t l = strlen(v);

					brkcc_buf_grow(&sub, (int)l);
					memcpy(sub.data + sub.len, v, l);
					sub.len += (int)l;
					substituted = true;
				} else if (m->variadic &&
					   !strcmp(name, "__VA_ARGS__")) {
					const char *v = (paste_next ||
							 after_paste) ?
							va_raw : va;
					size_t l = strlen(v);

					brkcc_buf_grow(&sub, (int)l);
					memcpy(sub.data + sub.len, v, l);
					sub.len += (int)l;
					substituted = true;
				} else {
					int q;

					if (after_paste && sub.len > 0 &&
					    tokens_merge(sub.data[sub.len - 1],
							 (unsigned char)
								 m->body[st]))
						brkcc_buf_byte(&sub, ' ');
					for (q = st; q < k; q++)
						brkcc_buf_byte(&sub,
							 (unsigned char)
								 m->body[q]);
				}
				free(name);
				after_paste = substituted;
				continue;
			}
			if (after_paste &&
			    (c == ' ' || c == '\t')) {
				k++;
				continue;
			}
			if (after_paste && sub.len > 0 &&
			    tokens_merge(sub.data[sub.len - 1], c))
				brkcc_buf_byte(&sub, ' ');
			brkcc_buf_byte(&sub, c);
			k++;
			after_paste = false;
		}
	}
	brkcc_buf_byte(&sub, 0);
	h2.m = m;
	h2.next = hide;
	expand_into(out, (char *)sub.data, &h2, depth + 1);

	for (i = 0; i < nargs; i++) {
		free(args[i].raw);
		free(exp[i]);
	}
	free(args);
	free(exp);
	free(va);
	free(va_raw);
	free(sub.data);
	*pos = p;
}

/* ---- #if expression evaluator ---- */

enum {
	PP_EOF = 0,
	PP_NUM,
	PP_IDENT,
	PP_OP,
};

struct pp_tok {
	int kind;
	long val;
	const char *s;
	int len;
};

struct pp_parser {
	const char *src;
	int pos;
	struct pp_tok tok;
	int depth;
};

static long pp_or(struct pp_parser *p, bool eval);
static long pp_cond(struct pp_parser *p, bool eval);

static int pp_hex_digit(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static void pp_next(struct pp_parser *p)
{
	const char *s = p->src;
	int n = (int)strlen(s);
	int i = p->pos;
	static const char *const ops[] = {
		"&&", "||", "==", "!=", "<=", ">=", "<<", ">>", "+", "-", "*",
		"/",  "%",  "!",  "~",	"&",  "|",  "^",  "<",	">", "(", ")",
		"?",  ":",
	};

	while (i < n && is_space_ch((unsigned char)s[i]))
		i++;
	if (i >= n) {
		p->tok.kind = PP_EOF;
		p->tok.s = "";
		p->tok.len = 0;
		p->pos = i;
		return;
	}
	if (s[i] >= '0' && s[i] <= '9') {
		char *end;
		unsigned long v = strtoul(s + i, &end, 0);

		i = (int)(end - s);
		while (i < n && (s[i] == 'u' || s[i] == 'U' || s[i] == 'l' ||
				 s[i] == 'L'))
			i++;
		p->tok.kind = PP_NUM;
		p->tok.val = (long)v;
		p->tok.s = s;
		p->tok.len = 0;
		p->pos = i;
		return;
	}
	if ((s[i] == 'L' || s[i] == 'u' || s[i] == 'U') &&
	    i + 1 < n && s[i + 1] == '\'') {
		i++;
		goto char_constant;
	}
	if (brkcc_starts_ident((unsigned char)s[i])) {
		int st = i;

		while (i < n && brkcc_is_ident_char((unsigned char)s[i]))
			i++;
		p->tok.kind = PP_IDENT;
		p->tok.s = s + st;
		p->tok.len = i - st;
		p->pos = i;
		return;
	}
char_constant:
	if (s[i] == '\'') {
		unsigned long v = 0;
		bool any = false;
		bool wide = i > p->pos;

		i++;
		while (i < n && s[i] != '\'') {
			unsigned long c;

			if (s[i] == '\\') {
				i++;
				if (i >= n)
					brkcc_fatal("bad character constant in #if");
				switch (s[i]) {
				case 'n':
					c = '\n';
					i++;
					break;
				case 't':
					c = '\t';
					i++;
					break;
				case 'r':
					c = '\r';
					i++;
					break;
				case 'a':
					c = '\a';
					i++;
					break;
				case 'b':
					c = '\b';
					i++;
					break;
				case 'f':
					c = '\f';
					i++;
					break;
				case 'v':
					c = '\v';
					i++;
					break;
				case '\\':
					c = '\\';
					i++;
					break;
				case '\'':
					c = '\'';
					i++;
					break;
				case '"':
					c = '"';
					i++;
					break;
				case 'x': {
					int d;
					bool got = false;

					c = 0;
					i++;
					while (i < n &&
					       (d = pp_hex_digit((unsigned char)s[i])) >= 0) {
						c = c * 16 + (unsigned long)d;
						i++;
						got = true;
					}
					if (!got)
						brkcc_fatal("bad hex escape in #if");
					break;
				}
				case 'u':
				case 'U': {
					int digits = s[i] == 'u' ? 4 : 8;
					int k;

					c = 0;
					i++;
					for (k = 0; k < digits; k++) {
						int d = i < n ? pp_hex_digit(
								 (unsigned char)s[i]) : -1;

						if (d < 0)
							brkcc_fatal("bad universal character name in #if");
						c = c * 16 + (unsigned long)d;
						i++;
					}
					break;
				}
				default:
					if (s[i] >= '0' && s[i] <= '7') {
						int k;

						c = 0;
						for (k = 0; k < 3 && i < n &&
							    s[i] >= '0' &&
							    s[i] <= '7'; k++)
							c = c * 8 +
							    (unsigned long)(s[i++] - '0');
					} else {
						c = (unsigned char)s[i];
						i++;
					}
					break;
				}
			} else {
				c = (unsigned char)s[i];
				i++;
			}
			if (any)
				v = (v << 8) | (c & 0xff);
			else
				v = c;
			any = true;
		}
		if (i >= n || s[i] != '\'')
			brkcc_fatal("bad character constant in #if");
		i++;
		if (!wide)
			v &= 0xff;
		p->tok.kind = PP_NUM;
		p->tok.val = (long)v;
		p->tok.s = s;
		p->tok.len = 0;
		p->pos = i;
		return;
	}
	for (size_t k = 0; k < sizeof(ops) / sizeof(ops[0]); k++) {
		int l = (int)strlen(ops[k]);

		if (i + l <= n && !strncmp(s + i, ops[k], (size_t)l)) {
			p->tok.kind = PP_OP;
			p->tok.s = s + i;
			p->tok.len = l;
			p->pos = i + l;
			return;
		}
	}
	brkcc_fatal("%s:%d: bad token in #if expression", pp_cur_path, pp_cur_line);
}

static bool tok_op(const struct pp_tok *t, const char *op)
{
	int n = (int)strlen(op);

	return t->kind == PP_OP && t->len == n && !strncmp(t->s, op, (size_t)n);
}

static bool tok_ident(const struct pp_tok *t, const char *name)
{
	int n = (int)strlen(name);

	return t->kind == PP_IDENT && t->len == n &&
	       !strncmp(t->s, name, (size_t)n);
}

static bool pp_accept(struct pp_parser *p, const char *op)
{
	if (!tok_op(&p->tok, op))
		return false;
	pp_next(p);
	return true;
}

static void pp_expect(struct pp_parser *p, const char *op)
{
	if (!pp_accept(p, op))
		brkcc_fatal("expected '%s' in #if expression", op);
}

static long pp_eval_text(const char *text, int depth);
static int load_include(const char *name, bool quoted, const char *cur_dir,
			const char *after_dir, char **text, int *len,
			char **resolved);

static bool include_exists(const char *name, bool quoted, bool next)
{
	char *cur_dir = path_dirname(pp_cur_path);
	char *text = NULL;
	char *resolved = NULL;
	int len = 0;
	int err;

	err = load_include(name, quoted, cur_dir,
			   next ? pp_cur_path : NULL, &text, &len, &resolved);
	free(text);
	free(resolved);
	free(cur_dir);
	return err == 0;
}

static long pp_primary(struct pp_parser *p, bool eval)
{
	if (p->tok.kind == PP_NUM) {
		long v = p->tok.val;

		pp_next(p);
		return eval ? v : 0;
	}
	if (p->tok.kind == PP_IDENT) {
		if (tok_ident(&p->tok, "defined")) {
			bool paren = false;
			char *name;
			long v;

			pp_next(p);
			if (pp_accept(p, "("))
				paren = true;
			if (p->tok.kind != PP_IDENT)
				brkcc_fatal("expected identifier after defined");
			name = brkcc_xstrndup(p->tok.s, (size_t)p->tok.len);
			v = (find_macro(name) || predefined_name(name)) ? 1 : 0;
			free(name);
			pp_next(p);
			if (paren)
				pp_expect(p, ")");
			return eval ? v : 0;
		}
		{
			char *name = brkcc_xstrndup(p->tok.s, (size_t)p->tok.len);
			struct macro *m;
			long v = 0;

			if (!strcmp(name, "__has_include") ||
			    !strcmp(name, "__has_include_next")) {
				bool next = !strcmp(name, "__has_include_next");
				const char *src = p->src;
				int i = p->pos;
				int start;
				char close;
				char *hdr;
				bool quoted;

				while (src[i] && is_space_ch((unsigned char)src[i]))
					i++;
				if (src[i] != '(')
					brkcc_fatal("expected '(' after __has_include");
				i++;
				while (src[i] && is_space_ch((unsigned char)src[i]))
					i++;
				if (src[i] == '<') {
					quoted = false;
					close = '>';
				} else if (src[i] == '"') {
					quoted = true;
					close = '"';
				} else {
					brkcc_fatal("expected header name in __has_include");
				}
				i++;
				start = i;
				while (src[i] && src[i] != close)
					i++;
				if (!src[i])
					brkcc_fatal("unterminated header name in __has_include");
				hdr = brkcc_xstrndup(src + start,
						     (size_t)(i - start));
				i++;
				while (src[i] && is_space_ch((unsigned char)src[i]))
					i++;
				if (src[i] != ')')
					brkcc_fatal("expected ')' after __has_include");
				p->pos = i + 1;
				pp_next(p);
				v = eval && include_exists(hdr, quoted, next);
				free(hdr);
				free(name);
				return v ? 1 : 0;
			}
			if (!strcmp(name, "__has_attribute") ||
			    !strcmp(name, "__has_builtin")) {
				bool attribute = !strcmp(name, "__has_attribute");
				char *arg;

				pp_next(p);
				pp_expect(p, "(");
				if (p->tok.kind != PP_IDENT)
					brkcc_fatal("expected identifier in __has_*");
				arg = brkcc_xstrndup(p->tok.s, (size_t)p->tok.len);
				v = !strcmp(arg, "packed") ||
				    !strcmp(arg, "aligned") ||
				    !strcmp(arg, "weak") ||
				    !strcmp(arg, "section") ||
				    !strcmp(arg, "constructor") ||
				    !strcmp(arg, "destructor") ||
				    (!attribute &&
				     (!strcmp(arg, "__builtin_offsetof") ||
				      !strcmp(arg, "__builtin_constant_p") ||
				      !strcmp(arg, "__builtin_expect") ||
				      !strcmp(arg, "__builtin_unreachable") ||
				      !strcmp(arg, "__builtin_va_arg")));
				free(arg);
				pp_next(p);
				pp_expect(p, ")");
				free(name);
				return eval ? v : 0;
			}
			m = find_macro(name);
			if (!strcmp(name, "__LINE__"))
				v = pp_cur_line;
			else if (!strcmp(name, "__STDC__"))
				v = 1;
			else if (!strcmp(name, "__STDC_VERSION__"))
				v = 201112L;
			else if (!strcmp(name, "__COUNTER__"))
				v = (long)pp_counter++;
			else if (m && eval && m->is_func) {
				int j = p->pos;

				while (p->src[j] &&
				       is_space_ch((unsigned char)p->src[j]))
					j++;
				if (p->src[j] == '(') {
					struct brkcc_buf eb;

					brkcc_buf_init(&eb);
					expand_func_macro(&eb, m, p->src, &j,
							  NULL, p->depth + 1);
					brkcc_buf_byte(&eb, 0);
					p->pos = j;
					v = pp_eval_text((char *)eb.data,
							 p->depth + 1);
					free(eb.data);
				}
			} else if (m && eval)
				v = pp_eval_text(m->body, p->depth + 1);
			free(name);
			pp_next(p);
			return eval ? v : 0;
		}
	}
	if (pp_accept(p, "(")) {
		long v = pp_cond(p, eval);

		pp_expect(p, ")");
		return v;
	}
	brkcc_fatal("expected expression in #if");
	return 0;
}

static long pp_unary(struct pp_parser *p, bool eval)
{
	if (pp_accept(p, "!")) {
		long v = pp_unary(p, eval);

		return eval ? !v : 0;
	}
	if (pp_accept(p, "~")) {
		long v = pp_unary(p, eval);

		return eval ? ~v : 0;
	}
	if (pp_accept(p, "+"))
		return pp_unary(p, eval);
	if (pp_accept(p, "-")) {
		long v = pp_unary(p, eval);

		return eval ? -v : 0;
	}
	return pp_primary(p, eval);
}

static long pp_mul(struct pp_parser *p, bool eval)
{
	long v = pp_unary(p, eval);

	for (;;) {
		if (pp_accept(p, "*")) {
			long r = pp_unary(p, eval);

			if (eval)
				v = v * r;
		} else if (pp_accept(p, "/")) {
			long r = pp_unary(p, eval);

			if (eval) {
				if (r == 0)
					brkcc_fatal("division by zero in #if");
				v = v / r;
			}
		} else if (pp_accept(p, "%")) {
			long r = pp_unary(p, eval);

			if (eval) {
				if (r == 0)
					brkcc_fatal("division by zero in #if");
				v = v % r;
			}
		} else {
			return eval ? v : 0;
		}
	}
}

static long pp_add(struct pp_parser *p, bool eval)
{
	long v = pp_mul(p, eval);

	for (;;) {
		if (pp_accept(p, "+")) {
			long r = pp_mul(p, eval);

			if (eval)
				v = v + r;
		} else if (pp_accept(p, "-")) {
			long r = pp_mul(p, eval);

			if (eval)
				v = v - r;
		} else {
			return eval ? v : 0;
		}
	}
}

static long pp_shift(struct pp_parser *p, bool eval)
{
	long v = pp_add(p, eval);

	for (;;) {
		if (pp_accept(p, "<<")) {
			long r = pp_add(p, eval);

			if (eval)
				v = v << r;
		} else if (pp_accept(p, ">>")) {
			long r = pp_add(p, eval);

			if (eval)
				v = v >> r;
		} else {
			return eval ? v : 0;
		}
	}
}

static long pp_rel(struct pp_parser *p, bool eval)
{
	long v = pp_shift(p, eval);

	for (;;) {
		if (pp_accept(p, "<")) {
			long r = pp_shift(p, eval);

			if (eval)
				v = v < r;
		} else if (pp_accept(p, "<=")) {
			long r = pp_shift(p, eval);

			if (eval)
				v = v <= r;
		} else if (pp_accept(p, ">")) {
			long r = pp_shift(p, eval);

			if (eval)
				v = v > r;
		} else if (pp_accept(p, ">=")) {
			long r = pp_shift(p, eval);

			if (eval)
				v = v >= r;
		} else {
			return eval ? v : 0;
		}
	}
}

static long pp_eq(struct pp_parser *p, bool eval)
{
	long v = pp_rel(p, eval);

	for (;;) {
		if (pp_accept(p, "==")) {
			long r = pp_rel(p, eval);

			if (eval)
				v = v == r;
		} else if (pp_accept(p, "!=")) {
			long r = pp_rel(p, eval);

			if (eval)
				v = v != r;
		} else {
			return eval ? v : 0;
		}
	}
}

static long pp_band(struct pp_parser *p, bool eval)
{
	long v = pp_eq(p, eval);

	while (pp_accept(p, "&")) {
		long r = pp_eq(p, eval);

		if (eval)
			v = v & r;
	}
	return eval ? v : 0;
}

static long pp_bxor(struct pp_parser *p, bool eval)
{
	long v = pp_band(p, eval);

	while (pp_accept(p, "^")) {
		long r = pp_band(p, eval);

		if (eval)
			v = v ^ r;
	}
	return eval ? v : 0;
}

static long pp_bor(struct pp_parser *p, bool eval)
{
	long v = pp_bxor(p, eval);

	while (pp_accept(p, "|")) {
		long r = pp_bxor(p, eval);

		if (eval)
			v = v | r;
	}
	return eval ? v : 0;
}

static long pp_and(struct pp_parser *p, bool eval)
{
	long v = pp_bor(p, eval);

	while (pp_accept(p, "&&")) {
		bool ev = eval && v != 0;
		long r = pp_bor(p, ev);

		if (eval)
			v = (v != 0 && r != 0);
	}
	return eval ? v : 0;
}

static long pp_or(struct pp_parser *p, bool eval)
{
	long v = pp_and(p, eval);

	while (pp_accept(p, "||")) {
		bool ev = eval && v == 0;
		long r = pp_and(p, ev);

		if (eval)
			v = (v != 0 || r != 0);
	}
	return eval ? v : 0;
}

static long pp_cond(struct pp_parser *p, bool eval)
{
	long v = pp_or(p, eval);

	if (pp_accept(p, "?")) {
		long a = pp_cond(p, eval && v != 0);
		long b;

		pp_expect(p, ":");
		b = pp_cond(p, eval && v == 0);
		return eval ? (v ? a : b) : 0;
	}
	return eval ? v : 0;
}

static long pp_eval_text(const char *text, int depth)
{
	struct pp_parser p;

	if (depth > PP_MAX_EXPAND)
		brkcc_fatal("#if macro expansion too deep");
	p.src = text;
	p.pos = 0;
	p.depth = depth;
	pp_next(&p);
	{
		long v = pp_cond(&p, true);

		if (p.tok.kind != PP_EOF)
			brkcc_fatal("%s:%d: unexpected token in #if expression", pp_cur_path, pp_cur_line);
		return v;
	}
}

/* ---- directive processing ---- */

static void push_cond(bool parent_active, bool active)
{
	struct cond *c = brkcc_xcalloc(1, sizeof(*c));

	c->parent_active = parent_active;
	c->active = active;
	c->taken = active;
	c->prev = conds;
	conds = c;
}

static int load_include(const char *name, bool quoted, const char *cur_dir,
			const char *after_dir, char **text, int *len,
			char **resolved)
{
	bool skip = after_dir && *after_dir;
	char *skip_dir = skip ? path_dirname(after_dir) : NULL;
	if (name[0] == '/') {
		if (brkcc_try_read_file(name, text, len) == 0) {
			*resolved = brkcc_xstrdup(name);
			free(skip_dir);
			return 0;
		}
		return -1;
	}
	if (quoted && !skip) {
		char *p = join_path(cur_dir, name);

		if (brkcc_try_read_file(p, text, len) == 0) {
			*resolved = p;
			free(skip_dir);
			return 0;
		}
		free(p);
	}
	for (struct inc_path *ip = inc_paths; ip; ip = ip->next) {
		char *p;

		if (skip_dir && !strcmp(ip->path, skip_dir))
			continue;
		p = join_path(ip->path, name);

		if (brkcc_try_read_file(p, text, len) == 0) {
			*resolved = p;
			free(skip_dir);
			return 0;
		}
		free(p);
	}
	for (struct inc_path *ip = inc_after_paths; ip; ip = ip->next) {
		char *p;

		if (skip_dir && !strcmp(ip->path, skip_dir))
			continue;
		p = join_path(ip->path, name);

		if (brkcc_try_read_file(p, text, len) == 0) {
			*resolved = p;
			free(skip_dir);
			return 0;
		}
		free(p);
	}
	free(skip_dir);
	return -1;
}

static void pp_process(const char *path, const char *src, int len,
		       struct brkcc_buf *out, struct cond *floor);

/*
 * #line N ["file"].  The arguments are macro-expanded first.  Only the
 * predefined __LINE__/__FILE__ values follow the new mapping; token line
 * numbers reported by the lexer still count preprocessed output lines.
 */
static void pp_line_directive(const char *path, int line_no, char *arg)
{
	struct brkcc_buf eb;
	char *p;
	char *end;
	long n;
	char *name = NULL;

	brkcc_buf_init(&eb);
	expand_into(&eb, arg, NULL, 0);
	brkcc_buf_byte(&eb, 0);
	p = (char *)eb.data;
	while (*p == ' ' || *p == '\t')
		p++;
	if (*p < '0' || *p > '9')
		brkcc_fatal("%s:%d: bad #line directive", path, line_no);
	n = strtol(p, &end, 10);
	if (end == p || n < 1 || n > 2147483647L)
		brkcc_fatal("%s:%d: bad #line directive", path, line_no);
	p = end;
	while (*p == ' ' || *p == '\t')
		p++;
	if (*p == '"') {
		struct brkcc_buf fb;

		brkcc_buf_init(&fb);
		p++;
		while (*p && *p != '"') {
			if (*p == '\\' && p[1]) {
				p++;
				if (*p != '\\' && *p != '"')
					brkcc_buf_byte(&fb, '\\');
			}
			brkcc_buf_byte(&fb, (unsigned char)*p);
			p++;
		}
		if (*p != '"')
			brkcc_fatal("%s:%d: bad #line directive", path, line_no);
		p++;
		brkcc_buf_byte(&fb, 0);
		name = (char *)fb.data;
	}
	while (*p == ' ' || *p == '\t')
		p++;
	if (*p != '\0')
		brkcc_fatal("%s:%d: bad #line directive", path, line_no);

	pp_line_delta = (int)(n - (line_no + 1));
	if (name) {
		free(pp_owned_display);
		pp_owned_display = name;
		pp_display_file = pp_owned_display;
	}
	free(eb.data);
}

static void pp_include(const char *path, int line_no, char *arg,
		       struct brkcc_buf *out, bool next)
{
	char *p = arg;
	bool quoted;
	char close;
	char *name;
	char *text;
	int tlen;
	char *resolved;
	char *cur_dir;
	int err;

	while (*p == ' ' || *p == '\t')
		p++;
	if (*p != '"' && *p != '<') {
		/* the include specification may itself be a macro */
		struct brkcc_buf eb;

		brkcc_buf_init(&eb);
		expand_into(&eb, arg, NULL, 0);
		brkcc_buf_byte(&eb, 0);
		p = (char *)eb.data;
		while (*p == ' ' || *p == '\t')
			p++;
	}
	if (*p != '"' && *p != '<')
		brkcc_fatal("%s:%d: malformed #include", path, line_no);
	quoted = *p == '"';
	close = quoted ? '"' : '>';
	p++;
	name = p;
	while (*p && *p != close)
		p++;
	if (*p != close)
		brkcc_fatal("%s:%d: malformed #include", path, line_no);
	*p = '\0';
	cur_dir = path_dirname(path);
	err = load_include(name, quoted, cur_dir,
			   next ? path : NULL, &text, &tlen, &resolved);
	free(cur_dir);
	if (err < 0)
		brkcc_fatal("%s:%d: cannot find include '%s'", path, line_no, name);
	{
		char *canon = canonical_path(resolved);

		if (once_seen(canon)) {
			free(canon);
			free(resolved);
			free(text);
			return;
		}
		free(canon);
	}
	if (++pp_include_depth > PP_MAX_INCLUDE)
		brkcc_fatal("%s:%d: include nesting too deep", path, line_no);
	pp_process(resolved, text, tlen, out, conds);
	pp_include_depth--;
	free(resolved);
	free(text);
}

static void pp_process(const char *path, const char *src, int len,
		       struct brkcc_buf *out, struct cond *floor)
{
	char *joined;
	char *clean;
	int jlen;
	int clen;
	int pos = 0;
	int line_no = 1;
	char *cur_dir = path_dirname(path);
	const char *saved_path = pp_cur_path;
	const char *saved_display = pp_display_file;
	char *saved_owned = pp_owned_display;
	int saved_delta = pp_line_delta;

	pp_cur_path = path;
	pp_display_file = path;
	pp_owned_display = NULL;
	pp_line_delta = 0;
	joined = splice_lines(src, len, &jlen);
	clean = strip_comments(joined, jlen, &clen);
	free(joined);

	while (pos < clen) {
		int start = pos;
		int line_len;
		bool had_nl;
		char *line;
		char *p;

		pp_cur_line = line_no + pp_line_delta;

		while (pos < clen && clean[pos] != '\n')
			pos++;
		line_len = pos - start;
		had_nl = pos < clen;
		if (had_nl)
			pos++;
		line = brkcc_xstrndup(clean + start, (size_t)line_len);
		p = line;
		while (*p == ' ' || *p == '\t' || *p == '\r')
			p++;

		if (*p == '#') {
			char *d = p + 1;
			char *name;
			int name_len;
			char *arg;

			while (*d == ' ' || *d == '\t')
				d++;
			name = d;
			while (*d && brkcc_is_ident_char((unsigned char)*d))
				d++;
			name_len = (int)(d - name);
			arg = d;
			while (*arg == ' ' || *arg == '\t')
				arg++;
			trim_right(arg);

			if (name_len == 7 && !strncmp(name, "include", 7)) {
				if (pp_active())
					pp_include(path, line_no, arg, out, false);
			} else if (name_len == 12 &&
				   !strncmp(name, "include_next", 12)) {
				if (pp_active())
					pp_include(path, line_no, arg, out, true);
			} else if (name_len == 6 &&
				   !strncmp(name, "define", 6)) {
				if (pp_active()) {
					char *n = arg;
					char *ne;
					char *body;
					char *mname;

					while (*n == ' ' || *n == '\t')
						n++;
					if (!brkcc_starts_ident((unsigned char)*n))
						brkcc_fatal("%s:%d: bad #define",
						      path, line_no);
					ne = n;
					while (brkcc_is_ident_char(
						(unsigned char)*ne))
						ne++;
					if (*ne == '(') {
						char **params = NULL;
						int np = 0;
						int cap = 0;
						bool variadic = false;
						char *q = ne + 1;

						while (*q == ' ' || *q == '\t')
							q++;
						if (*q == ')') {
							q++;
						} else {
							for (;;) {
								while (*q == ' ' ||
								       *q == '\t')
									q++;
								if (!strncmp(
									    q,
									    "...",
									    3)) {
									variadic =
										true;
									q += 3;
									while (*q == ' ' ||
									       *q == '\t')
										q++;
									if (*q !=
									    ')')
										brkcc_fatal("%s:%d: bad macro parameter list",
										      path,
										      line_no);
									q++;
									break;
								}
								if (!brkcc_starts_ident((
									    unsigned char)*q))
									brkcc_fatal("%s:%d: bad macro parameter list",
									      path,
									      line_no);
								{
									char *st =
										q;

									while (brkcc_is_ident_char(
										(unsigned char)*q))
										q++;
									if (np ==
									    cap) {
										cap = cap ? cap * 2 :
											    8;
										params = brkcc_xrealloc(
											params,
											(size_t)cap *
												sizeof(*params));
									}
									params[np++] = brkcc_xstrndup(
										st,
										(size_t)(q -
											 st));
								}
								while (*q == ' ' ||
								       *q == '\t')
									q++;
								if (*q == ',') {
									q++;
									continue;
								}
								if (*q == ')') {
									q++;
									break;
								}
								brkcc_fatal("%s:%d: bad macro parameter list",
								      path,
								      line_no);
							}
						}
						body = q;
						while (*body == ' ' ||
						       *body == '\t')
							body++;
						mname = brkcc_xstrndup(
							n, (size_t)(ne - n));
						define_func_macro(mname, params,
								  np, variadic,
								  body);
						free(mname);
					} else {
						body = ne;
						while (*body == ' ' ||
						       *body == '\t')
							body++;
						mname = brkcc_xstrndup(
							n, (size_t)(ne - n));
						define_macro(mname, body);
						free(mname);
					}
				}
			} else if (name_len == 5 &&
				   !strncmp(name, "undef", 5)) {
				if (pp_active()) {
					char *n = arg;
					char *ne;
					char *mname;

					while (*n == ' ' || *n == '\t')
						n++;
					ne = n;
					while (brkcc_is_ident_char(
						(unsigned char)*ne))
						ne++;
					mname = brkcc_xstrndup(n, (size_t)(ne - n));
					undef_macro(mname);
					free(mname);
				}
			} else if (name_len == 5 &&
				   !strncmp(name, "ifdef", 5)) {
				bool parent = pp_active();
				char *n = arg;
				char *ne;
				char *mname;
				bool val;

				while (*n == ' ' || *n == '\t')
					n++;
				ne = n;
				while (brkcc_is_ident_char((unsigned char)*ne))
					ne++;
				mname = brkcc_xstrndup(n, (size_t)(ne - n));
				val = find_macro(mname) != NULL ||
				      predefined_name(mname);
				free(mname);
				push_cond(parent, parent && val);
			} else if (name_len == 6 &&
				   !strncmp(name, "ifndef", 6)) {
				bool parent = pp_active();
				char *n = arg;
				char *ne;
				char *mname;
				bool val;

				while (*n == ' ' || *n == '\t')
					n++;
				ne = n;
				while (brkcc_is_ident_char((unsigned char)*ne))
					ne++;
				mname = brkcc_xstrndup(n, (size_t)(ne - n));
				val = find_macro(mname) == NULL &&
				      !predefined_name(mname);
				free(mname);
				push_cond(parent, parent && val);
			} else if (name_len == 2 && !strncmp(name, "if", 2)) {
				bool parent = pp_active();
				long v = parent ? pp_eval_text(arg, 0) : 0;

				push_cond(parent, parent && v != 0);
			} else if (name_len == 4 && !strncmp(name, "elif", 4)) {
				if (!conds || conds == floor)
					brkcc_fatal("%s:%d: unexpected #elif", path,
					      line_no);
				if (conds->seen_else)
					brkcc_fatal("%s:%d: #elif after #else", path,
					      line_no);
				if (conds->parent_active && !conds->taken) {
					long v = pp_eval_text(arg, 0);

					conds->active = v != 0;
					if (v)
						conds->taken = true;
				} else {
					conds->active = false;
				}
			} else if (name_len == 4 && !strncmp(name, "else", 4)) {
				if (!conds || conds == floor)
					brkcc_fatal("%s:%d: unexpected #else", path,
					      line_no);
				if (conds->seen_else)
					brkcc_fatal("%s:%d: duplicate #else", path,
					      line_no);
				conds->seen_else = true;
				conds->active = conds->parent_active &&
						!conds->taken;
				conds->taken = true;
			} else if (name_len == 5 &&
				   !strncmp(name, "endif", 5)) {
				if (!conds || conds == floor)
					brkcc_fatal("%s:%d: unexpected #endif", path,
					      line_no);
				conds = conds->prev;
			} else if (name_len == 5 &&
				   !strncmp(name, "error", 5)) {
				if (pp_active())
					brkcc_fatal("%s:%d: #error %s", path, line_no,
					      arg);
			} else if (name_len == 7 &&
				   !strncmp(name, "warning", 7)) {
				if (pp_active())
					fprintf(stderr,
						"cc: %s:%d: warning: %s\n",
						path, line_no, arg);
			} else if (name_len == 6 &&
				   !strncmp(name, "pragma", 6)) {
				if (pp_active() && !strncmp(arg, "once", 4) &&
				    (arg[4] == '\0' || arg[4] == ' ' ||
				     arg[4] == '\t')) {
					char *canon = canonical_path(path);

					once_mark(canon);
					free(canon);
				} else if (pp_active() &&
					   (!strncmp(arg, "push_macro", 10) ||
					    !strncmp(arg, "pop_macro", 9))) {
					bool push = !strncmp(arg, "push_macro", 10);
					const char *p = arg + (push ? 10 : 9);
					const char *end;
					char *name;

					while (*p == ' ' || *p == '\t')
						p++;
					if (*p != '(')
						continue;
					p++;
					while (*p == ' ' || *p == '\t')
						p++;
					if (*p != '"')
						continue;
					p++;
					end = p;
					while (*end && *end != '"')
						end++;
					if (*end != '"')
						continue;
					name = brkcc_xstrndup(p,
							      (size_t)(end - p));
					if (push)
						push_macro_save(name);
					else
						pop_macro_restore(name);
					free(name);
				}
			} else if (name_len == 4 && !strncmp(name, "line", 4)) {
				if (pp_active())
					pp_line_directive(path, line_no, arg);
			}
		} else if (pp_active()) {
			/*
			 * A function-like macro invocation may run past
			 * the end of the line; keep joining the following
			 * lines until its parentheses close.
			 */
			while (pp_call_open(line)) {
				int cstart = pos;
				int clen2;
				char *cont;

				while (pos < clen && clean[pos] != '\n')
					pos++;
				clen2 = pos - cstart;
				if (pos < clen)
					pos++;
				if (clen2 == 0 && pos >= clen)
					break;
				cont = brkcc_xstrndup(clean + cstart,
						(size_t)clen2);
				{
					size_t l1 = strlen(line);

					line = brkcc_xrealloc(line, l1 + clen2 + 2);
					line[l1] = ' ';
					memcpy(line + l1 + 1, cont, clen2);
					line[l1 + 1 + clen2] = 0;
				}
				free(cont);
				line_no++;
			}
			pp_cur_line = line_no + pp_line_delta;
			expand_into(out, line, NULL, 0);
			brkcc_buf_byte(out, '\n');
		}
		free(line);
		line_no++;
	}

	if (conds != floor)
		brkcc_fatal("%s: unterminated conditional directive", path);
	free(pp_owned_display);
	pp_cur_path = saved_path;
	pp_display_file = saved_display;
	pp_owned_display = saved_owned;
	pp_line_delta = saved_delta;
	free(cur_dir);
	free(clean);
}

char *brkcc_preprocess(const char *path, const char *src, int len, int *out_len)
{
	struct brkcc_buf out;

	brkcc_reset_pp_state();
	brkcc_buf_init(&out);
	pp_process(path, src, len, &out, NULL);
	*out_len = out.len;
	brkcc_buf_byte(&out, 0);
	return (char *)out.data;
}

void brkcc_reset_pp_state(void)
{
	pp_include_depth = 0;
	pp_cur_path = NULL;
	pp_cur_line = 0;
	pp_display_file = NULL;
	free(pp_owned_display);
	pp_owned_display = NULL;
	pp_line_delta = 0;
	once_clear();
}
