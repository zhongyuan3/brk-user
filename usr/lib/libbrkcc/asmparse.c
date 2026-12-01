#include <libbrkcc.h>

#include <limits.h>

/*
 * Text assembler for the RISC-V subset emitted by cc1.
 *
 * The driver feeds cc1's .s output to this component, but the parser also
 * accepts ordinary GNU-style directives and instructions so the backend can
 * be inspected or assembled independently.  Address expressions in
 * instructions use the standard `%hi(sym+addend)` / `%lo(sym+addend)` and
 * `sym+addend` forms; numeric branch/jump targets are section offsets, and
 * `.` is the current section offset.
 */

enum {
	AT_EOF = 0,
	AT_IDENT,
	AT_NUM,
	AT_STR,
	AT_PUNCT,
};

struct atok {
	int kind;
	char *text;
	long num;
	unsigned char *str;
	int slen;
	char punct;
};

#define AS_MAX_TOK 512

enum {
	ASV_NONE = 0,
	ASV_GLOBAL,
	ASV_LOCAL,
	ASV_WEAK,
};

struct as_vis {
	char *name;
	int vis;
	int visibility;
	struct as_vis *next;
};

struct as_drel {
	int sec;
	int off;
	int size;
	int kind;
	struct brkcc_sym *sym;
	long addend;
	struct as_drel *next;
};

static struct as_vis *vis_head;

static struct as_drel *pending_drels;
static struct brkcc_buf rodata_buf;
static struct brkcc_buf data_buf;
static struct brkcc_buf init_buf;
static struct brkcc_buf fini_buf;
static struct brkcc_buf tdata_buf;
static int bss_len;
static int tbss_len;
static int cur_sec;

static struct brkcc_buf *sec_buf(int sec)
{
	switch (sec) {
	case BRKCC_SEC_TEXT:
		return &brkcc_code;
	case BRKCC_SEC_RODATA:
		return &rodata_buf;
	case BRKCC_SEC_DATA:
		return &data_buf;
	case BRKCC_SEC_INIT_ARRAY:
		return &init_buf;
	case BRKCC_SEC_FINI_ARRAY:
		return &fini_buf;
	case BRKCC_SEC_TDATA:
		return &tdata_buf;
	default:
		return NULL;
	}
}

static int *sec_len_ptr(int sec)
{
	switch (sec) {
	case BRKCC_SEC_BSS:
		return &bss_len;
	case BRKCC_SEC_TBSS:
		return &tbss_len;
	default:
		return NULL;
	}
}
static int cur_align;
static const char *asm_path;
static int asm_line;

/* ------------------------------------------------------------------ */
/* tokenizer                                                           */
/* ------------------------------------------------------------------ */

static bool ident_start(int c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
	       c == '.' || c == '$' || c >= 0x80;
}

static bool ident_char(int c)
{
	return ident_start(c) || (c >= '0' && c <= '9');
}

static int hex_digit(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static void tok_clear(struct atok *t)
{
	if (t->kind == AT_IDENT)
		free(t->text);
	else if (t->kind == AT_STR)
		free(t->str);
	memset(t, 0, sizeof(*t));
}

static void toks_clear(struct atok *toks, int n)
{
	int i;

	for (i = 0; i < n; i++)
		tok_clear(&toks[i]);
}

static int str_escape(const char **pp, unsigned char *out)
{
	const char *p = *pp;
	int c = (unsigned char)*p++;

	switch (c) {
	case 'n':
		c = '\n';
		break;
	case 't':
		c = '\t';
		break;
	case 'r':
		c = '\r';
		break;
	case '0':
		c = '\0';
		break;
	case '\\':
		c = '\\';
		break;
	case '"':
		c = '"';
		break;
	case '\'':
		c = '\'';
		break;
	case 'x': {
		int v = 0;
		int d;
		int n = 0;

		while ((d = hex_digit((unsigned char)*p)) >= 0 && n < 2) {
			v = v * 16 + d;
			p++;
			n++;
		}
		if (n == 0)
			brkcc_fatal("%s:%d: bad hex escape", asm_path, asm_line);
		c = v;
		break;
	}
	default:
		if (c >= '0' && c <= '7') {
			int v = c - '0';
			int n = 1;

			while (n < 3 && *p >= '0' && *p <= '7') {
				v = v * 8 + (*p - '0');
				p++;
				n++;
			}
			c = v & 0xff;
		}
		break;
	}
	*out = (unsigned char)c;
	*pp = p;
	return 1;
}

static int lex_line(const char *line, struct atok *toks, int max)
{
	const char *p = line;
	int n = 0;

	while (*p) {
		struct atok *t;
		int c;

		while (*p == ' ' || *p == '\t' || *p == '\r')
			p++;
		if (!*p || *p == '#')
			break;
		if (n == max)
			brkcc_fatal("%s:%d: too many tokens", asm_path, asm_line);
		t = &toks[n++];
		memset(t, 0, sizeof(*t));
		c = (unsigned char)*p;
		if (ident_start(c)) {
			const char *start = p;

			while (ident_char((unsigned char)*p))
				p++;
			t->kind = AT_IDENT;
			t->text = brkcc_xstrndup(start, (size_t)(p - start));
			continue;
		}
		if ((c >= '0' && c <= '9') ||
		    (c == '%' && (p[1] == 'h' || p[1] == 'l' || p[1] == 't' ||
				      p[1] == 'p' || p[1] == 'g'))) {
			if (c == '%') {
				const char *start = p++;

				while (ident_char((unsigned char)*p))
					p++;
				t->kind = AT_IDENT;
				t->text = brkcc_xstrndup(start, (size_t)(p - start));
				continue;
			}
			if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
				unsigned long v = 0;

				p += 2;
				if (hex_digit((unsigned char)*p) < 0)
					brkcc_fatal("%s:%d: bad hex number", asm_path,
					      asm_line);
				while (hex_digit((unsigned char)*p) >= 0) {
					v = v * 16 + (unsigned)hex_digit(
							     (unsigned char)*p);
					p++;
				}
				t->kind = AT_NUM;
				t->num = (long)v;
				continue;
			}
			{
				unsigned long v = 0;

				while (*p >= '0' && *p <= '9') {
					v = v * 10 + (unsigned)(*p - '0');
					p++;
				}
				t->kind = AT_NUM;
				t->num = (long)v;
			}
			continue;
		}
		if (c == '"') {
			struct brkcc_buf b;

			p++;
			brkcc_buf_init(&b);
			while (*p && *p != '"') {
				unsigned char ch;

				if (*p == '\\') {
					p++;
					if (!*p)
						brkcc_fatal("%s:%d: unterminated string",
						      asm_path, asm_line);
					str_escape(&p, &ch);
				} else {
					ch = (unsigned char)*p++;
				}
				brkcc_buf_byte(&b, ch);
			}
			if (*p != '"')
				brkcc_fatal("%s:%d: unterminated string", asm_path,
				      asm_line);
			p++;
			t->kind = AT_STR;
			t->str = b.data;
			t->slen = b.len;
			brkcc_buf_byte(&b, 0);
			continue;
		}
		if (c == '\'') {
			unsigned char ch;

			p++;
			if (!*p)
				brkcc_fatal("%s:%d: unterminated character", asm_path,
				      asm_line);
			if (*p == '\\') {
				p++;
				str_escape(&p, &ch);
			} else {
				ch = (unsigned char)*p++;
			}
			if (*p != '\'')
				brkcc_fatal("%s:%d: unterminated character", asm_path,
				      asm_line);
			p++;
			t->kind = AT_NUM;
			t->num = (long)ch;
			continue;
		}
		if (strchr(",()+-:%@=*", c)) {
			t->kind = AT_PUNCT;
			t->punct = (char)c;
			p++;
			continue;
		}
		brkcc_fatal("%s:%d: unexpected character '%c'", asm_path, asm_line,
		      c);
	}
	return n;
}

/* ------------------------------------------------------------------ */
/* symbols                                                             */
/* ------------------------------------------------------------------ */

static int vis_get(const char *name)
{
	struct as_vis *v;

	for (v = vis_head; v; v = v->next) {
		if (!strcmp(v->name, name))
			return v->vis;
	}
	return ASV_NONE;
}

static int vis_visibility_get(const char *name)
{
	struct as_vis *v;

	for (v = vis_head; v; v = v->next) {
		if (!strcmp(v->name, name))
			return v->visibility;
	}
	return 0;
}

static void vis_visibility_set(const char *name, int visibility)
{
	struct as_vis *v;

	for (v = vis_head; v; v = v->next) {
		if (!strcmp(v->name, name)) {
			v->visibility = visibility;
			return;
		}
	}
	v = brkcc_xcalloc(1, sizeof(*v));
	v->name = brkcc_xstrdup(name);
	v->visibility = visibility;
	v->next = vis_head;
	vis_head = v;
}

static void vis_set(const char *name, int vis)
{
	struct as_vis *v;

	for (v = vis_head; v; v = v->next) {
		if (!strcmp(v->name, name)) {
			v->vis = vis;
			return;
		}
	}
	v = brkcc_xcalloc(1, sizeof(*v));
	v->name = brkcc_xstrdup(name);
	v->vis = vis;
	v->next = vis_head;
	vis_head = v;
}

static struct brkcc_sym *sym_get(const char *name, int sec)
{
	struct brkcc_sym *s;

	for (s = brkcc_syms; s; s = s->next) {
		if (!strcmp(s->name, name))
			return s;
	}
	s = brkcc_new_sym(name, sec, 0, 1);
	s->defined = false;
	s->is_static = vis_get(name) == ASV_LOCAL;
	s->is_weak = vis_get(name) == ASV_WEAK;
	s->visibility = vis_visibility_get(name);
	return s;
}

static void sym_use(struct brkcc_sym *s, int sec)
{
	if (!s->defined)
		s->sec = sec;
}

static int cur_pos(void);

static void define_label(const char *name)
{
	struct brkcc_sym *s = sym_get(name, cur_sec);
	int vis = vis_get(name);

	if (s->defined)
		brkcc_fatal("%s:%d: duplicate label '%s'", asm_path, asm_line, name);
	s->defined = true;
	s->sec = cur_sec;
	s->is_tls = brkcc_section_is_tls(cur_sec);
	s->is_label = name[0] == '.' && name[1] == 'L';
	s->offset = cur_pos();
	s->align = cur_align > 0 ? cur_align : 1;
	s->is_static = vis != ASV_GLOBAL && vis != ASV_WEAK;
	s->is_weak = vis == ASV_WEAK;
}

/* ------------------------------------------------------------------ */
/* output helpers                                                      */
/* ------------------------------------------------------------------ */

static int cur_pos(void)
{
	struct brkcc_buf *b = sec_buf(cur_sec);
	int *len = sec_len_ptr(cur_sec);

	if (b)
		return b->len;
	if (len)
		return *len;
	brkcc_fatal("%s:%d: bad current section", asm_path, asm_line);
	return 0;
}

static void out_byte(int c)
{
	struct brkcc_buf *b = sec_buf(cur_sec);

	if (!b)
		brkcc_fatal("%s:%d: data directive in bss", asm_path, asm_line);
	brkcc_buf_byte(b, c);
}

static void out_zero(int n)
{
	struct brkcc_buf *b;
	int *len;
	int i;

	if (n < 0)
		brkcc_fatal("%s:%d: negative size", asm_path, asm_line);
	b = sec_buf(cur_sec);
	if (b) {
		for (i = 0; i < n; i++)
			brkcc_buf_byte(b, 0);
		return;
	}
	len = sec_len_ptr(cur_sec);
	if (!len)
		brkcc_fatal("%s:%d: bad current section", asm_path, asm_line);
	*len += n;
}

static void out_le(long v, int size)
{
	int i;

	for (i = 0; i < size; i++)
		out_byte((int)((unsigned long)v >> (i * 8)) & 0xff);
}

static void out_insn(unsigned int ins)
{
	if (cur_sec != BRKCC_SEC_TEXT)
		brkcc_fatal("%s:%d: instruction outside .text", asm_path, asm_line);
	brkcc_buf_u32(&brkcc_code, ins);
}

static void as_align(int n)
{
	if (n <= 0 || n > 4096 || (n & (n - 1)))
		brkcc_fatal("%s:%d: bad alignment %d", asm_path, asm_line, n);
	cur_align = n;
	{
		struct brkcc_buf *b = sec_buf(cur_sec);

		if (b) {
			brkcc_buf_align(b, n);
		} else {
			int *len = sec_len_ptr(cur_sec);

			if (!len)
				brkcc_fatal("%s:%d: bad current section",
					    asm_path, asm_line);
			*len = brkcc_align_to(*len, n);
		}
	}
}

static void add_data_reloc_pending(int size, struct brkcc_sym *sym, long addend)
{
	struct as_drel *dr;

	if (!sec_buf(cur_sec) || brkcc_section_is_nobits(cur_sec))
		brkcc_fatal("%s:%d: relocation outside an initialised section",
			    asm_path, asm_line);
	dr = brkcc_xcalloc(1, sizeof(*dr));
	dr->sec = cur_sec;
	dr->off = cur_pos();
	dr->size = size;
	dr->kind = BRKCC_DR_ABS;
	dr->sym = sym;
	dr->addend = addend;
	dr->next = pending_drels;
	pending_drels = dr;
	out_zero(size);
}

/* ------------------------------------------------------------------ */
/* expressions                                                         */
/* ------------------------------------------------------------------ */

struct aexpr {
	bool has_sym;
	struct brkcc_sym *sym;
	int sym_sign;
	bool has_dot;
	int dot_sign;
	long addend;
};

static void expr_parse(struct atok *t, int *i, int n, struct aexpr *e);

static void expr_add(struct aexpr *dst, const struct aexpr *src, int sign)
{
	dst->addend += (long)sign * src->addend;
	if (dst->has_sym && src->has_sym)
		brkcc_fatal("%s:%d: expression has more than one symbol", asm_path,
		      asm_line);
	if (src->has_sym) {
		dst->has_sym = true;
		dst->sym = src->sym;
		dst->sym_sign = sign * src->sym_sign;
	}
	dst->has_dot = dst->has_dot || src->has_dot;
	if (src->has_dot)
		dst->dot_sign = sign * src->dot_sign;
}

static void expr_term(struct atok *t, int *i, int n, struct aexpr *e)
{
	int sign = 1;

	if (*i < n && t[*i].kind == AT_PUNCT &&
	    (t[*i].punct == '+' || t[*i].punct == '-')) {
		if (t[*i].punct == '-')
			sign = -1;
		(*i)++;
	}
	if (*i >= n)
		brkcc_fatal("%s:%d: expected expression", asm_path, asm_line);
	if (t[*i].kind == AT_NUM) {
		e->addend += sign * t[*i].num;
		(*i)++;
		return;
	}
	if (t[*i].kind == AT_IDENT) {
		const char *name = t[*i].text;
		struct brkcc_sym *s;

		(*i)++;
		if (!strcmp(name, ".")) {
			e->has_dot = true;
			e->dot_sign = sign;
			return;
		}
		s = sym_get(name, BRKCC_SEC_TEXT);
		e->has_sym = true;
		e->sym = s;
		e->sym_sign = sign;
		return;
	}
	if (t[*i].kind == AT_PUNCT && t[*i].punct == '(') {
		struct aexpr sub;

		memset(&sub, 0, sizeof(sub));
		(*i)++;
		expr_parse(t, i, n, &sub);
		if (*i >= n || t[*i].kind != AT_PUNCT || t[*i].punct != ')')
			brkcc_fatal("%s:%d: expected ')'", asm_path, asm_line);
		(*i)++;
		expr_add(e, &sub, sign);
		return;
	}
	brkcc_fatal("%s:%d: expected expression", asm_path, asm_line);
}

static void expr_parse(struct atok *t, int *i, int n, struct aexpr *e)
{
	memset(e, 0, sizeof(*e));
	expr_term(t, i, n, e);
	while (*i < n && t[*i].kind == AT_PUNCT &&
	       (t[*i].punct == '+' || t[*i].punct == '-')) {
		int sign = t[*i].punct == '-' ? -1 : 1;
		struct aexpr term;

		(*i)++;
		memset(&term, 0, sizeof(term));
		expr_term(t, i, n, &term);
		expr_add(e, &term, sign);
	}
}

static long expr_eval(struct aexpr *e, int pos)
{
	long v = e->addend;

	if (e->has_sym) {
		if (!e->sym->defined)
			brkcc_fatal("%s:%d: undefined symbol '%s'", asm_path,
			      asm_line, e->sym->name);
		v += (long)e->sym_sign * e->sym->offset;
	}
	if (e->has_dot)
		v += (long)e->dot_sign * pos;
	return v;
}

static long expr_reloc_addend(struct aexpr *e, int pos)
{
	if (e->sym_sign < 0)
		brkcc_fatal("%s:%d: cannot negate symbol '%s'", asm_path, asm_line,
		      e->sym->name);
	if (e->has_dot)
		return e->addend + (long)e->dot_sign * pos;
	return e->addend;
}

/* ------------------------------------------------------------------ */
/* operands                                                            */
/* ------------------------------------------------------------------ */

static const char *const xreg_names[32] = {
	"zero", "ra", "sp", "gp", "tp",	 "t0",	"t1", "t2", "s0", "s1", "a0",
	"a1",	"a2", "a3", "a4", "a5",	 "a6",	"a7", "s2", "s3", "s4", "s5",
	"s6",	"s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6",
};

static const char *const freg_names[32] = {
	"ft0", "ft1", "ft2",  "ft3",  "ft4", "ft5", "ft6",  "ft7",
	"fs0", "fs1", "fa0",  "fa1",  "fa2", "fa3", "fa4",  "fa5",
	"fa6", "fa7", "fs2",  "fs3",  "fs4", "fs5", "fs6",  "fs7",
	"fs8", "fs9", "fs10", "fs11", "ft8", "ft9", "ft10", "ft11",
};

static int parse_reg_name(const char *s, const char *const *names)
{
	int i;

	for (i = 0; i < 32; i++) {
		if (!strcmp(s, names[i]))
			return i;
	}
	return -1;
}

static int expect_xreg(struct atok *t, int *i, int n)
{
	const char *s;
	int r;

	if (*i >= n || t[*i].kind != AT_IDENT)
		brkcc_fatal("%s:%d: expected integer register", asm_path, asm_line);
	s = t[*i].text;
	if (s[0] == 'x') {
		char *end;
		long v = strtol(s + 1, &end, 10);

		if (*end == '\0' && v >= 0 && v < 32) {
			(*i)++;
			return (int)v;
		}
	}
	r = parse_reg_name(s, xreg_names);
	if (r < 0)
		brkcc_fatal("%s:%d: unknown integer register '%s'", asm_path,
		      asm_line, s);
	(*i)++;
	return r;
}

static int expect_freg(struct atok *t, int *i, int n)
{
	const char *s;
	int r;

	if (*i >= n || t[*i].kind != AT_IDENT)
		brkcc_fatal("%s:%d: expected floating-point register", asm_path,
		      asm_line);
	s = t[*i].text;
	if (s[0] == 'f') {
		char *end;
		long v = strtol(s + 1, &end, 10);

		if (*end == '\0' && v >= 0 && v < 32) {
			(*i)++;
			return (int)v;
		}
	}
	r = parse_reg_name(s, freg_names);
	if (r < 0)
		brkcc_fatal("%s:%d: unknown floating-point register '%s'", asm_path,
		      asm_line, s);
	(*i)++;
	return r;
}

static void expect_punct(struct atok *t, int *i, int n, char c)
{
	if (*i >= n || t[*i].kind != AT_PUNCT || t[*i].punct != c)
		brkcc_fatal("%s:%d: expected '%c'", asm_path, asm_line, c);
	(*i)++;
}

static void expect_comma(struct atok *t, int *i, int n)
{
	expect_punct(t, i, n, ',');
}

static void parse_mem(struct atok *t, int *i, int n, int *base, long *off)
{
	struct aexpr e;

	if (*i < n && t[*i].kind == AT_PUNCT && t[*i].punct == '(') {
		*off = 0;
	} else {
		expr_parse(t, i, n, &e);
		*off = expr_eval(&e, cur_pos());
	}
	expect_punct(t, i, n, '(');
	*base = expect_xreg(t, i, n);
	expect_punct(t, i, n, ')');
}

static void imm12(long v, const char *what)
{
	if (v < -2048 || v > 2047)
		brkcc_fatal("%s:%d: %s immediate %ld out of range", asm_path,
		      asm_line, what, v);
}

/* ------------------------------------------------------------------ */
/* instructions                                                        */
/* ------------------------------------------------------------------ */

struct rrr_op {
	const char *name;
	int f7;
	int f3;
};

static const struct rrr_op rrr_ops[] = {
	{ "add", 0x00, 0 },    { "sub", 0x20, 0 },   { "sll", 0x00, 1 },
	{ "slt", 0x00, 2 },    { "sltu", 0x00, 3 },  { "xor", 0x00, 4 },
	{ "srl", 0x00, 5 },    { "sra", 0x20, 5 },   { "or", 0x00, 6 },
	{ "and", 0x00, 7 },    { "mul", 0x01, 0 },   { "mulh", 0x01, 1 },
	{ "mulhsu", 0x01, 2 }, { "mulhu", 0x01, 3 }, { "div", 0x01, 4 },
	{ "divu", 0x01, 5 },   { "rem", 0x01, 6 },   { "remu", 0x01, 7 },
};

struct fp_rrr_op {
	const char *name;
	int f7;
	int f3;
};

static const struct fp_rrr_op fp_rrr_ops[] = {
	{ "fadd.s", 0x00, 0 },	 { "fadd.d", 0x01, 0 },
	{ "fsub.s", 0x04, 0 },	 { "fsub.d", 0x05, 0 },
	{ "fmul.s", 0x08, 0 },	 { "fmul.d", 0x09, 0 },
	{ "fdiv.s", 0x0c, 0 },	 { "fdiv.d", 0x0d, 0 },
	{ "fsgnj.s", 0x10, 0 },	 { "fsgnj.d", 0x11, 0 },
	{ "fsgnjn.s", 0x10, 1 }, { "fsgnjn.d", 0x11, 1 },
	{ "fsgnjx.s", 0x10, 2 }, { "fsgnjx.d", 0x11, 2 },
	{ "fmin.s", 0x14, 0 },	 { "fmin.d", 0x15, 0 },
	{ "fmax.s", 0x14, 1 },	 { "fmax.d", 0x15, 1 },
};

static const struct fp_rrr_op fp_cmp_ops[] = {
	{ "fle.s", 0x50, 0 }, { "fle.d", 0x51, 0 }, { "flt.s", 0x50, 1 },
	{ "flt.d", 0x51, 1 }, { "feq.s", 0x50, 2 }, { "feq.d", 0x51, 2 },
};

struct fcvt_op {
	const char *name;
	int f7;
	int rs2;
	int f3;
	int to_int;
};

static const struct fcvt_op fcvt_ops[] = {
	{ "fcvt.w.s", 0x60, 0, 1, 1 }, { "fcvt.wu.s", 0x60, 1, 1, 1 },
	{ "fcvt.l.s", 0x60, 2, 1, 1 }, { "fcvt.lu.s", 0x60, 3, 1, 1 },
	{ "fcvt.w.d", 0x61, 0, 1, 1 }, { "fcvt.wu.d", 0x61, 1, 1, 1 },
	{ "fcvt.l.d", 0x61, 2, 1, 1 }, { "fcvt.lu.d", 0x61, 3, 1, 1 },
	{ "fcvt.s.w", 0x68, 0, 0, 0 }, { "fcvt.s.wu", 0x68, 1, 0, 0 },
	{ "fcvt.s.l", 0x68, 2, 0, 0 }, { "fcvt.s.lu", 0x68, 3, 0, 0 },
	{ "fcvt.d.w", 0x69, 0, 0, 0 }, { "fcvt.d.wu", 0x69, 1, 0, 0 },
	{ "fcvt.d.l", 0x69, 2, 0, 0 }, { "fcvt.d.lu", 0x69, 3, 0, 0 },
	{ "fcvt.s.d", 0x20, 1, 0, 0 }, { "fcvt.d.s", 0x21, 0, 0, 0 },
};

struct fmv_op {
	const char *name;
	int f7;
	int from_fp;
};

static const struct fmv_op fmv_ops[] = {
	{ "fmv.x.w", 0x70, 1 },
	{ "fmv.x.d", 0x71, 1 },
	{ "fmv.w.x", 0x78, 0 },
	{ "fmv.d.x", 0x79, 0 },
};

static void parse_target(struct atok *t, int *i, int n, struct aexpr *e,
			 int *is_sym, long *rel)
{
	int pos = cur_pos();

	expr_parse(t, i, n, e);
	*is_sym = e->has_sym;
	if (*is_sym)
		*rel = expr_reloc_addend(e, pos);
	else
		*rel = expr_eval(e, pos) - pos;
}

static void do_jump_target(int rd, struct atok *t, int *i, int n)
{
	struct aexpr e;
	int is_sym;
	long rel;

	parse_target(t, i, n, &e, &is_sym, &rel);
	if (is_sym) {
		sym_use(e.sym, BRKCC_SEC_TEXT);
		brkcc_add_reloc(BRKCC_R_JAL, e.sym, rel);
		out_insn(brkcc_enc_j(0x6f, rd, 0));
		return;
	}
	if (rel < -(1L << 20) || rel >= (1L << 20) || (rel & 1))
		brkcc_fatal("%s:%d: jal offset %ld out of range", asm_path, asm_line,
		      rel);
	out_insn(brkcc_enc_j(0x6f, rd, (int)rel));
}

static void do_branch_target(int f3, int rs1, int rs2, struct atok *t, int *i,
			     int n)
{
	struct aexpr e;
	int is_sym;
	long rel;

	parse_target(t, i, n, &e, &is_sym, &rel);
	if (is_sym) {
		sym_use(e.sym, BRKCC_SEC_TEXT);
		brkcc_add_reloc(BRKCC_R_BRANCH, e.sym, rel);
		out_insn(brkcc_enc_b(0x63, f3, rs1, rs2, 0));
		return;
	}
	if (rel < -4096 || rel > 4094 || (rel & 1))
		brkcc_fatal("%s:%d: branch offset %ld out of range", asm_path,
		      asm_line, rel);
	out_insn(brkcc_enc_b(0x63, f3, rs1, rs2, (int)rel));
}

static void parse_hi_lo(struct atok *t, int *i, int n, bool *is_hi,
			struct aexpr *e)
{
	const char *op;

	if (*i >= n || t[*i].kind != AT_IDENT)
		brkcc_fatal("%s:%d: expected %%hi or %%lo", asm_path, asm_line);
	op = t[*i].text;
	if (!strcmp(op, "%hi"))
		*is_hi = true;
	else if (!strcmp(op, "%lo"))
		*is_hi = false;
	else
		brkcc_fatal("%s:%d: expected %%hi or %%lo", asm_path, asm_line);
	(*i)++;
	expect_punct(t, i, n, '(');
	expr_parse(t, i, n, e);
	expect_punct(t, i, n, ')');
}

static void do_lui(int rd, struct atok *t, int *i, int n)
{
	struct aexpr e;
	bool is_hi;
	int pos = cur_pos();
	long v;

	if (*i < n && t[*i].kind == AT_IDENT &&
	    !strcmp(t[*i].text, "%tprel_hi")) {
		(*i)++;
		expect_punct(t, i, n, '(');
		expr_parse(t, i, n, &e);
		expect_punct(t, i, n, ')');
		if (!e.has_sym)
			brkcc_fatal("%s:%d: %%tprel_hi requires a symbol",
				    asm_path, asm_line);
		e.sym->is_tls = true;
		sym_use(e.sym, BRKCC_SEC_TDATA);
		brkcc_add_reloc(BRKCC_R_TPREL_HI20, e.sym,
				expr_reloc_addend(&e, pos));
		out_insn(brkcc_enc_u(0x37, rd, 0));
		return;
	}
	if (*i < n && t[*i].kind == AT_IDENT &&
	    (!strcmp(t[*i].text, "%hi") || !strcmp(t[*i].text, "%lo"))) {
		parse_hi_lo(t, i, n, &is_hi, &e);
		if (e.has_sym) {
			if (!is_hi)
				brkcc_fatal("%s:%d: %%lo in lui", asm_path, asm_line);
			sym_use(e.sym, BRKCC_SEC_TEXT);
			brkcc_add_reloc(BRKCC_R_HI20, e.sym, expr_reloc_addend(&e, pos));
			out_insn(brkcc_enc_u(0x37, rd, 0));
			return;
		}
		v = expr_eval(&e, pos);
		if (is_hi)
			v = (v + 0x800) >> 12;
		else
			v = (v & 0xfff);
		out_insn(brkcc_enc_u(0x37, rd, (int)v));
		return;
	}
	expr_parse(t, i, n, &e);
	v = expr_eval(&e, pos);
	if (v < -0x80000 || v > 0xfffff)
		brkcc_fatal("%s:%d: lui immediate %ld out of range", asm_path,
		      asm_line, v);
	out_insn(brkcc_enc_u(0x37, rd, (int)v));
}

static void do_la(int rd, struct atok *t, int *i, int n)
{
	struct aexpr e;
	int pos = cur_pos();

	expr_parse(t, i, n, &e);
	if (!e.has_sym)
		brkcc_fatal("%s:%d: la requires a symbol", asm_path, asm_line);
	sym_use(e.sym, BRKCC_SEC_TEXT);
	brkcc_add_reloc(BRKCC_R_HI20, e.sym, expr_reloc_addend(&e, pos));
	out_insn(brkcc_enc_u(0x37, rd, 0));
	brkcc_add_reloc(BRKCC_R_LO12I, e.sym, expr_reloc_addend(&e, pos));
	out_insn(brkcc_enc_i(0x13, rd, 0, rd, 0));
}

static void do_auipc(int rd, struct atok *t, int *i, int n)
{
	struct aexpr e;
	int pos = cur_pos();
	long v;

	if (*i < n && t[*i].kind == AT_IDENT &&
	    !strcmp(t[*i].text, "%tls_gd_hi")) {
		(*i)++;
		expect_punct(t, i, n, '(');
		expr_parse(t, i, n, &e);
		expect_punct(t, i, n, ')');
		if (!e.has_sym)
			brkcc_fatal("%s:%d: %%tls_gd_hi requires a symbol",
				    asm_path, asm_line);
		brkcc_add_reloc(BRKCC_R_TLS_GD_HI20, e.sym,
				expr_reloc_addend(&e, pos));
		out_insn(brkcc_enc_u(0x17, rd, 0));
		return;
	}
	if (*i < n && t[*i].kind == AT_IDENT &&
	    !strcmp(t[*i].text, "%tls_ie_pcrel_hi")) {
		(*i)++;
		expect_punct(t, i, n, '(');
		expr_parse(t, i, n, &e);
		expect_punct(t, i, n, ')');
		if (!e.has_sym)
			brkcc_fatal("%s:%d: %%tls_ie_pcrel_hi requires a symbol",
				    asm_path, asm_line);
		brkcc_add_reloc(BRKCC_R_TLS_IE_HI20, e.sym,
				expr_reloc_addend(&e, pos));
		out_insn(brkcc_enc_u(0x17, rd, 0));
		return;
	}
	if (*i < n && t[*i].kind == AT_IDENT &&
	    !strcmp(t[*i].text, "%got_pcrel_hi")) {
		(*i)++;
		expect_punct(t, i, n, '(');
		expr_parse(t, i, n, &e);
		expect_punct(t, i, n, ')');
		if (!e.has_sym)
			brkcc_fatal("%s:%d: %%got_pcrel_hi requires a symbol",
				    asm_path, asm_line);
		brkcc_add_reloc(BRKCC_R_GOT_HI20, e.sym,
				expr_reloc_addend(&e, pos));
		out_insn(brkcc_enc_u(0x17, rd, 0));
		return;
	}
	if (*i < n && t[*i].kind == AT_IDENT &&
	    !strcmp(t[*i].text, "%pcrel_hi")) {
		(*i)++;
		expect_punct(t, i, n, '(');
		expr_parse(t, i, n, &e);
		expect_punct(t, i, n, ')');
		if (!e.has_sym)
			brkcc_fatal("%s:%d: %%pcrel_hi requires a symbol",
				    asm_path, asm_line);
		brkcc_add_reloc(BRKCC_R_PCREL_HI20, e.sym,
				expr_reloc_addend(&e, pos));
		out_insn(brkcc_enc_u(0x17, rd, 0));
		return;
	}
	expr_parse(t, i, n, &e);
	v = expr_eval(&e, pos);
	if (v < -0x80000 || v > 0xfffff)
		brkcc_fatal("%s:%d: auipc immediate %ld out of range",
			    asm_path, asm_line, v);
	out_insn(brkcc_enc_u(0x17, rd, (int)v));
}

static void do_addi(int op, int f3, int rd, struct atok *t, int *i, int n)
{
	int rs1 = expect_xreg(t, i, n);
	struct aexpr e;
	long v;

	expect_comma(t, i, n);
	if (*i < n && t[*i].kind == AT_IDENT &&
	    !strcmp(t[*i].text, "%pcrel_lo")) {
		(*i)++;
		expect_punct(t, i, n, '(');
		expr_parse(t, i, n, &e);
		expect_punct(t, i, n, ')');
		if (!e.has_sym)
			brkcc_fatal("%s:%d: %%pcrel_lo requires a symbol",
				    asm_path, asm_line);
		brkcc_add_reloc(BRKCC_R_PCREL_LO12I, e.sym,
				expr_reloc_addend(&e, cur_pos()));
		out_insn(brkcc_enc_i(op, rd, f3, rs1, 0));
		return;
	}
	if (*i < n && t[*i].kind == AT_IDENT &&
	    !strcmp(t[*i].text, "%tprel_lo")) {
		(*i)++;
		expect_punct(t, i, n, '(');
		expr_parse(t, i, n, &e);
		expect_punct(t, i, n, ')');
		if (!e.has_sym)
			brkcc_fatal("%s:%d: %%tprel_lo requires a symbol",
				    asm_path, asm_line);
		e.sym->is_tls = true;
		sym_use(e.sym, BRKCC_SEC_TDATA);
		brkcc_add_reloc(BRKCC_R_TPREL_LO12I, e.sym,
				expr_reloc_addend(&e, cur_pos()));
		out_insn(brkcc_enc_i(op, rd, f3, rs1, 0));
		return;
	}
	if (*i < n && t[*i].kind == AT_IDENT &&
	    (!strcmp(t[*i].text, "%hi") || !strcmp(t[*i].text, "%lo"))) {
		bool is_hi;

		parse_hi_lo(t, i, n, &is_hi, &e);
		if (is_hi)
			brkcc_fatal("%s:%d: %%hi in addi", asm_path, asm_line);
		if (e.has_sym) {
			sym_use(e.sym, BRKCC_SEC_TEXT);
			brkcc_add_reloc(BRKCC_R_LO12I, e.sym,
				  expr_reloc_addend(&e, cur_pos()));
			out_insn(brkcc_enc_i(op, rd, f3, rs1, 0));
			return;
		}
		v = expr_eval(&e, cur_pos()) & 0xfff;
		if (v & 0x800)
			v -= 0x1000;
		imm12(v, "addi");
		out_insn(brkcc_enc_i(op, rd, f3, rs1, (int)v));
		return;
	}
	expr_parse(t, i, n, &e);
	v = expr_eval(&e, cur_pos());
	imm12(v, "addi");
	out_insn(brkcc_enc_i(op, rd, f3, rs1, (int)v));
}

static void do_shift(int op, int f3, int high, int rd, struct atok *t, int *i,
		     int n)
{
	int rs1 = expect_xreg(t, i, n);
	struct aexpr e;
	long v;
	int max = op == 0x1b ? 31 : 63;

	expect_comma(t, i, n);
	expr_parse(t, i, n, &e);
	v = expr_eval(&e, cur_pos());
	if (v < 0 || v > max)
		brkcc_fatal("%s:%d: shift amount %ld out of range", asm_path,
		      asm_line, v);
	out_insn(brkcc_enc_i(op, rd, f3, rs1, (int)(high | v)));
}

static void do_load(int f3, int rd, struct atok *t, int *i, int n)
{
	int base;
	long off;

	expect_comma(t, i, n);
	if (*i < n && t[*i].kind == AT_IDENT &&
	    !strcmp(t[*i].text, "%pcrel_lo")) {
		struct aexpr e;

		(*i)++;
		expect_punct(t, i, n, '(');
		expr_parse(t, i, n, &e);
		expect_punct(t, i, n, ')');
		expect_punct(t, i, n, '(');
		base = expect_xreg(t, i, n);
		expect_punct(t, i, n, ')');
		if (!e.has_sym)
			brkcc_fatal("%s:%d: %%pcrel_lo requires a symbol",
				    asm_path, asm_line);
		brkcc_add_reloc(BRKCC_R_PCREL_LO12I, e.sym,
				expr_reloc_addend(&e, cur_pos()));
		out_insn(brkcc_enc_i(0x03, rd, f3, base, 0));
		return;
	}
	parse_mem(t, i, n, &base, &off);
	imm12(off, "load");
	out_insn(brkcc_enc_i(0x03, rd, f3, base, (int)off));
}

static void do_store(int f3, int rs2, struct atok *t, int *i, int n)
{
	int base;
	long off;

	expect_comma(t, i, n);
	if (*i < n && t[*i].kind == AT_IDENT &&
	    !strcmp(t[*i].text, "%pcrel_lo")) {
		struct aexpr e;

		(*i)++;
		expect_punct(t, i, n, '(');
		expr_parse(t, i, n, &e);
		expect_punct(t, i, n, ')');
		expect_punct(t, i, n, '(');
		base = expect_xreg(t, i, n);
		expect_punct(t, i, n, ')');
		if (!e.has_sym)
			brkcc_fatal("%s:%d: %%pcrel_lo requires a symbol",
				    asm_path, asm_line);
		brkcc_add_reloc(BRKCC_R_PCREL_LO12S, e.sym,
				expr_reloc_addend(&e, cur_pos()));
		out_insn(brkcc_enc_s(0x23, f3, base, rs2, 0));
		return;
	}
	parse_mem(t, i, n, &base, &off);
	imm12(off, "store");
	out_insn(brkcc_enc_s(0x23, f3, base, rs2, (int)off));
}

static void do_fp_load(int f3, int fd, struct atok *t, int *i, int n)
{
	int base;
	long off;

	expect_comma(t, i, n);
	parse_mem(t, i, n, &base, &off);
	imm12(off, "load");
	out_insn(brkcc_enc_i(0x07, fd, f3, base, (int)off));
}

static void do_fp_store(int f3, int fs, struct atok *t, int *i, int n)
{
	int base;
	long off;

	expect_comma(t, i, n);
	parse_mem(t, i, n, &base, &off);
	imm12(off, "store");
	out_insn(brkcc_enc_s(0x27, f3, base, fs, (int)off));
}

static void do_rrr(int f7, int f3, int rd, struct atok *t, int *i, int n)
{
	int rs1 = expect_xreg(t, i, n);
	int rs2;

	expect_comma(t, i, n);
	rs2 = expect_xreg(t, i, n);
	out_insn(brkcc_enc_r(f7, rs2, rs1, f3, rd, 0x33));
}

static void do_fp_rrr(int f7, int f3, int fd, struct atok *t, int *i, int n)
{
	int fs1 = expect_freg(t, i, n);
	int fs2;

	expect_comma(t, i, n);
	fs2 = expect_freg(t, i, n);
	out_insn(brkcc_enc_r(f7, fs2, fs1, f3, fd, 0x53));
}

static void do_fp_cmp(int f7, int f3, int rd, struct atok *t, int *i, int n)
{
	int fs1 = expect_freg(t, i, n);
	int fs2;

	expect_comma(t, i, n);
	fs2 = expect_freg(t, i, n);
	out_insn(brkcc_enc_r(f7, fs2, fs1, f3, rd, 0x53));
}

static void do_fcvt(const struct fcvt_op *op, int rd, struct atok *t, int *i,
		    int n)
{
	if (op->to_int) {
		int fs = expect_freg(t, i, n);

		out_insn(brkcc_enc_r(op->f7, op->rs2, fs, op->f3, rd, 0x53));
	} else {
		int rs;

		if (!strcmp(op->name, "fcvt.s.d") ||
		    !strcmp(op->name, "fcvt.d.s"))
			rs = expect_freg(t, i, n);
		else
			rs = expect_xreg(t, i, n);
		out_insn(brkcc_enc_r(op->f7, op->rs2, rs, op->f3, rd, 0x53));
	}
}

static void do_fmv(const struct fmv_op *op, int rd, struct atok *t, int *i,
		   int n)
{
	if (op->from_fp) {
		int fs = expect_freg(t, i, n);

		out_insn(brkcc_enc_r(op->f7, 0, fs, 0, rd, 0x53));
	} else {
		int rs = expect_xreg(t, i, n);

		out_insn(brkcc_enc_r(op->f7, 0, rs, 0, rd, 0x53));
	}
}

static void instruction(struct atok *t, int ti, int n)
{
	const char *op = t[ti].text;

#define MATCH(s) (!strcmp(op, s))
	if (MATCH("add") || MATCH("sub") || MATCH("sll") || MATCH("slt") ||
	    MATCH("sltu") || MATCH("xor") || MATCH("srl") || MATCH("sra") ||
	    MATCH("or") || MATCH("and") || MATCH("mul") || MATCH("mulh") ||
	    MATCH("mulhsu") || MATCH("mulhu") || MATCH("div") ||
	    MATCH("divu") || MATCH("rem") || MATCH("remu")) {
		size_t k;
		int rd;

		ti++;
		rd = expect_xreg(t, &ti, n);
		expect_comma(t, &ti, n);
		for (k = 0; k < sizeof(rrr_ops) / sizeof(rrr_ops[0]); k++) {
			if (!strcmp(op, rrr_ops[k].name)) {
				do_rrr(rrr_ops[k].f7, rrr_ops[k].f3, rd, t, &ti,
				       n);
				return;
			}
		}
	}
	if (MATCH("addi") || MATCH("slti") || MATCH("sltiu") || MATCH("xori") ||
	    MATCH("ori") || MATCH("andi") || MATCH("addiw")) {
		static const char *const names[] = { "addi", "slti", "sltiu",
						     "xori", "ori",  "andi",
						     "addiw" };
		static const int f3s[] = { 0, 2, 3, 4, 6, 7, 0 };
		int rd;
		int k;

		ti++;
		rd = expect_xreg(t, &ti, n);
		expect_comma(t, &ti, n);
		for (k = 0; k < 7; k++) {
			if (!strcmp(op, names[k])) {
				do_addi(k == 6 ? 0x1b : 0x13, f3s[k], rd, t,
					&ti, n);
				return;
			}
		}
	}
	if (MATCH("slli") || MATCH("srli") || MATCH("srai") || MATCH("slliw") ||
	    MATCH("srliw") || MATCH("sraiw")) {
		int rd;
		int f3;
		int high = 0;
		int opc;

		ti++;
		rd = expect_xreg(t, &ti, n);
		expect_comma(t, &ti, n);
		if (MATCH("slli") || MATCH("slliw")) {
			f3 = 1;
		} else {
			f3 = 5;
			if (MATCH("srai") || MATCH("sraiw"))
				high = 0x400;
		}
		opc = strstr(op, "w") ? 0x1b : 0x13;
		do_shift(opc, f3, high, rd, t, &ti, n);
		return;
	}
	if (MATCH("lb") || MATCH("lh") || MATCH("lw") || MATCH("ld") ||
	    MATCH("lbu") || MATCH("lhu") || MATCH("lwu")) {
		static const char *const names[] = { "lb",  "lh",  "lw", "ld",
						     "lbu", "lhu", "lwu" };
		static const int f3s[] = { 0, 1, 2, 3, 4, 5, 6 };
		int rd;
		int k;

		ti++;
		rd = expect_xreg(t, &ti, n);
		for (k = 0; k < 7; k++) {
			if (!strcmp(op, names[k])) {
				do_load(f3s[k], rd, t, &ti, n);
				return;
			}
		}
	}
	if (MATCH("sb") || MATCH("sh") || MATCH("sw") || MATCH("sd")) {
		static const char *const names[] = { "sb", "sh", "sw", "sd" };
		int rs2;
		int k;

		ti++;
		rs2 = expect_xreg(t, &ti, n);
		for (k = 0; k < 4; k++) {
			if (!strcmp(op, names[k])) {
				do_store(k, rs2, t, &ti, n);
				return;
			}
		}
	}
	if (MATCH("flw") || MATCH("fld")) {
		int fd;

		ti++;
		fd = expect_freg(t, &ti, n);
		do_fp_load(MATCH("flw") ? 2 : 3, fd, t, &ti, n);
		return;
	}
	if (MATCH("fsw") || MATCH("fsd")) {
		int fs;

		ti++;
		fs = expect_freg(t, &ti, n);
		do_fp_store(MATCH("fsw") ? 2 : 3, fs, t, &ti, n);
		return;
	}
	if (MATCH("beq") || MATCH("bne") || MATCH("blt") || MATCH("bge") ||
	    MATCH("bltu") || MATCH("bgeu")) {
		static const char *const names[] = { "beq", "bne",  "blt",
						     "bge", "bltu", "bgeu" };
		static const int f3s[] = { 0, 1, 4, 5, 6, 7 };
		int rs1;
		int rs2;
		int k;

		ti++;
		rs1 = expect_xreg(t, &ti, n);
		expect_comma(t, &ti, n);
		rs2 = expect_xreg(t, &ti, n);
		expect_comma(t, &ti, n);
		for (k = 0; k < 6; k++) {
			if (!strcmp(op, names[k])) {
				do_branch_target(f3s[k], rs1, rs2, t, &ti, n);
				return;
			}
		}
	}
	if (MATCH("jal")) {
		int rd;

		ti++;
		rd = expect_xreg(t, &ti, n);
		expect_comma(t, &ti, n);
		do_jump_target(rd, t, &ti, n);
		return;
	}
	if (MATCH("jalr")) {
		int rd;
		int base;
		long off;

		ti++;
		rd = expect_xreg(t, &ti, n);
		expect_comma(t, &ti, n);
		parse_mem(t, &ti, n, &base, &off);
		imm12(off, "jalr");
		out_insn(brkcc_enc_i(0x67, rd, 0, base, (int)off));
		return;
	}
	if (MATCH("lui")) {
		int rd;

		ti++;
		rd = expect_xreg(t, &ti, n);
		expect_comma(t, &ti, n);
		do_lui(rd, t, &ti, n);
		return;
	}
	if (MATCH("auipc")) {
		int rd;

		ti++;
		rd = expect_xreg(t, &ti, n);
		expect_comma(t, &ti, n);
		do_auipc(rd, t, &ti, n);
		return;
	}
	if (MATCH("la")) {
		int rd;

		ti++;
		rd = expect_xreg(t, &ti, n);
		expect_comma(t, &ti, n);
		do_la(rd, t, &ti, n);
		return;
	}
	if (MATCH("ecall")) {
		out_insn(0x00000073);
		return;
	}
	if (MATCH("ebreak")) {
		out_insn(0x00100073);
		return;
	}
	if (MATCH("nop")) {
		out_insn(brkcc_enc_i(0x13, 0, 0, 0, 0));
		return;
	}
	if (MATCH("mv")) {
		int rd;
		int rs;

		ti++;
		rd = expect_xreg(t, &ti, n);
		expect_comma(t, &ti, n);
		rs = expect_xreg(t, &ti, n);
		out_insn(brkcc_enc_i(0x13, rd, 0, rs, 0));
		return;
	}
	if (MATCH("ret")) {
		out_insn(brkcc_enc_i(0x67, 0, 0, 1, 0));
		return;
	}
	if (MATCH("j") || MATCH("call")) {
		ti++;
		do_jump_target(MATCH("j") ? 0 : 1, t, &ti, n);
		return;
	}
	if (MATCH("call_plt")) {
		struct aexpr e;
		int pos = cur_pos();
		long rel;

		ti++;
		expr_parse(t, &ti, n, &e);
		if (!e.has_sym)
			brkcc_fatal("%s:%d: call_plt requires a symbol",
				    asm_path, asm_line);
		rel = expr_reloc_addend(&e, pos);
		brkcc_add_reloc(BRKCC_R_CALL_PLT, e.sym, rel);
		out_insn(brkcc_enc_u(0x17, 1, 0));
		out_insn(brkcc_enc_i(0x67, 1, 0, 1, 0));
		return;
	}
	if (MATCH("fadd.s") || MATCH("fadd.d") || MATCH("fsub.s") ||
	    MATCH("fsub.d") || MATCH("fmul.s") || MATCH("fmul.d") ||
	    MATCH("fdiv.s") || MATCH("fdiv.d") || MATCH("fsgnj.s") ||
	    MATCH("fsgnj.d") || MATCH("fsgnjn.s") || MATCH("fsgnjn.d") ||
	    MATCH("fsgnjx.s") || MATCH("fsgnjx.d") || MATCH("fmin.s") ||
	    MATCH("fmin.d") || MATCH("fmax.s") || MATCH("fmax.d")) {
		size_t k;
		int fd;

		ti++;
		fd = expect_freg(t, &ti, n);
		expect_comma(t, &ti, n);
		for (k = 0; k < sizeof(fp_rrr_ops) / sizeof(fp_rrr_ops[0]);
		     k++) {
			if (!strcmp(op, fp_rrr_ops[k].name)) {
				do_fp_rrr(fp_rrr_ops[k].f7, fp_rrr_ops[k].f3,
					  fd, t, &ti, n);
				return;
			}
		}
	}
	if (MATCH("feq.s") || MATCH("feq.d") || MATCH("flt.s") ||
	    MATCH("flt.d") || MATCH("fle.s") || MATCH("fle.d")) {
		size_t k;
		int rd;

		ti++;
		rd = expect_xreg(t, &ti, n);
		expect_comma(t, &ti, n);
		for (k = 0; k < sizeof(fp_cmp_ops) / sizeof(fp_cmp_ops[0]);
		     k++) {
			if (!strcmp(op, fp_cmp_ops[k].name)) {
				do_fp_cmp(fp_cmp_ops[k].f7, fp_cmp_ops[k].f3,
					  rd, t, &ti, n);
				return;
			}
		}
	}
	{
		size_t k;

		for (k = 0; k < sizeof(fcvt_ops) / sizeof(fcvt_ops[0]); k++) {
			if (strcmp(op, fcvt_ops[k].name))
				continue;
			if (fcvt_ops[k].to_int) {
				int rd;

				ti++;
				rd = expect_xreg(t, &ti, n);
				expect_comma(t, &ti, n);
				do_fcvt(&fcvt_ops[k], rd, t, &ti, n);
			} else {
				int fd;

				ti++;
				fd = expect_freg(t, &ti, n);
				expect_comma(t, &ti, n);
				do_fcvt(&fcvt_ops[k], fd, t, &ti, n);
			}
			return;
		}
		for (k = 0; k < sizeof(fmv_ops) / sizeof(fmv_ops[0]); k++) {
			if (strcmp(op, fmv_ops[k].name))
				continue;
			if (fmv_ops[k].from_fp) {
				int rd;

				ti++;
				rd = expect_xreg(t, &ti, n);
				expect_comma(t, &ti, n);
				do_fmv(&fmv_ops[k], rd, t, &ti, n);
			} else {
				int fd;

				ti++;
				fd = expect_freg(t, &ti, n);
				expect_comma(t, &ti, n);
				do_fmv(&fmv_ops[k], fd, t, &ti, n);
			}
			return;
		}
	}
	brkcc_fatal("%s:%d: unknown instruction '%s'", asm_path, asm_line, op);
#undef MATCH
}

/* ------------------------------------------------------------------ */
/* directives                                                          */
/* ------------------------------------------------------------------ */

static void directive(struct atok *t, int ti, int n)
{
	const char *d = t[ti].text;

	ti++;
	if (!strcmp(d, ".text")) {
		cur_sec = BRKCC_SEC_TEXT;
		cur_align = 4;
		return;
	}
	if (!strcmp(d, ".data")) {
		cur_sec = BRKCC_SEC_DATA;
		cur_align = 1;
		return;
	}
	if (!strcmp(d, ".bss")) {
		cur_sec = BRKCC_SEC_BSS;
		cur_align = 1;
		return;
	}
	if (!strcmp(d, ".rodata")) {
		cur_sec = BRKCC_SEC_RODATA;
		cur_align = 1;
		return;
	}
	if (!strcmp(d, ".tdata")) {
		cur_sec = BRKCC_SEC_TDATA;
		cur_align = 1;
		return;
	}
	if (!strcmp(d, ".tbss")) {
		cur_sec = BRKCC_SEC_TBSS;
		cur_align = 1;
		return;
	}
	if (!strcmp(d, ".init_array")) {
		cur_sec = BRKCC_SEC_INIT_ARRAY;
		cur_align = 8;
		return;
	}
	if (!strcmp(d, ".fini_array")) {
		cur_sec = BRKCC_SEC_FINI_ARRAY;
		cur_align = 8;
		return;
	}
	if (!strcmp(d, ".section")) {
		const char *name = "";

		if (ti < n && t[ti].kind == AT_IDENT)
			name = t[ti].text;
		else if (ti < n && t[ti].kind == AT_STR)
			name = (const char *)t[ti].str;
		if (!strncmp(name, ".text", 5))
			cur_sec = BRKCC_SEC_TEXT;
		else if (!strncmp(name, ".rodata", 7) ||
			 !strncmp(name, ".srodata", 8) ||
			 !strncmp(name, ".data.rel.ro", 12))
			cur_sec = BRKCC_SEC_RODATA;
		else if (!strncmp(name, ".init_array", 11))
			cur_sec = BRKCC_SEC_INIT_ARRAY;
		else if (!strncmp(name, ".fini_array", 11))
			cur_sec = BRKCC_SEC_FINI_ARRAY;
		else if (!strncmp(name, ".tdata", 6))
			cur_sec = BRKCC_SEC_TDATA;
		else if (!strncmp(name, ".tbss", 5))
			cur_sec = BRKCC_SEC_TBSS;
		else if (!strncmp(name, ".bss", 4))
			cur_sec = BRKCC_SEC_BSS;
		else if (!strncmp(name, ".data", 5))
			cur_sec = BRKCC_SEC_DATA;
		else
			brkcc_fatal("%s:%d: unsupported section '%s'",
				    asm_path, asm_line, name);
		cur_align = cur_sec == BRKCC_SEC_TEXT ? 4 : 1;
		return;
	}
	if (!strcmp(d, ".hidden") || !strcmp(d, ".protected") ||
	    !strcmp(d, ".internal")) {
		int visibility = !strcmp(d, ".hidden") ? BRKCC_STV_HIDDEN :
				 !strcmp(d, ".protected") ? BRKCC_STV_PROTECTED :
							    BRKCC_STV_INTERNAL;

		while (ti < n) {
			if (t[ti].kind == AT_PUNCT && t[ti].punct == ',') {
				ti++;
				continue;
			}
			if (t[ti].kind != AT_IDENT)
				brkcc_fatal("%s:%d: expected symbol", asm_path,
					    asm_line);
			vis_visibility_set(t[ti].text, visibility);
			{
				struct brkcc_sym *s = sym_get(t[ti].text, cur_sec);

				s->visibility = visibility;
			}
			ti++;
		}
		return;
	}
	if (!strcmp(d, ".set") || !strcmp(d, ".equ")) {
		struct brkcc_sym *s;
		struct brkcc_sym *target;
		struct aexpr e;

		if (ti >= n || t[ti].kind != AT_IDENT)
			brkcc_fatal("%s:%d: expected alias symbol", asm_path,
				    asm_line);
		s = sym_get(t[ti].text, cur_sec);
		ti++;
		expect_comma(t, &ti, n);
		expr_parse(t, &ti, n, &e);
		if (!e.has_sym)
			brkcc_fatal("%s:%d: .set requires a symbol target",
				    asm_path, asm_line);
		target = e.sym;
		if (!target->defined)
			brkcc_fatal("%s:%d: .set target '%s' is not defined",
				    asm_path, asm_line, target->name);
		s->defined = true;
		s->sec = target->sec;
		s->offset = target->offset;
		s->size = target->size;
		s->align = target->align;
		s->is_tls = target->is_tls;
		s->alias_name = brkcc_xstrdup(target->name);
		return;
	}
	if (!strcmp(d, ".globl") || !strcmp(d, ".global")) {
		while (ti < n) {
			struct brkcc_sym *s;

			if (t[ti].kind == AT_PUNCT && t[ti].punct == ',') {
				ti++;
				continue;
			}
			if (t[ti].kind != AT_IDENT)
				brkcc_fatal("%s:%d: expected symbol", asm_path,
				      asm_line);
			vis_set(t[ti].text, ASV_GLOBAL);
			s = sym_get(t[ti].text, BRKCC_SEC_TEXT);
			s->is_static = false;
			ti++;
		}
		return;
	}
	if (!strcmp(d, ".weak")) {
		while (ti < n) {
			struct brkcc_sym *s;

			if (t[ti].kind == AT_PUNCT && t[ti].punct == ',') {
				ti++;
				continue;
			}
			if (t[ti].kind != AT_IDENT)
				brkcc_fatal("%s:%d: expected symbol", asm_path,
				      asm_line);
			vis_set(t[ti].text, ASV_WEAK);
			s = sym_get(t[ti].text, BRKCC_SEC_TEXT);
			s->is_static = false;
			s->is_weak = true;
			ti++;
		}
		return;
	}
	if (!strcmp(d, ".local")) {
		while (ti < n) {
			struct brkcc_sym *s;

			if (t[ti].kind == AT_PUNCT && t[ti].punct == ',') {
				ti++;
				continue;
			}
			if (t[ti].kind != AT_IDENT)
				brkcc_fatal("%s:%d: expected symbol", asm_path,
				      asm_line);
			vis_set(t[ti].text, ASV_LOCAL);
			s = sym_get(t[ti].text, BRKCC_SEC_TEXT);
			s->is_static = true;
			ti++;
		}
		return;
	}
	if (!strcmp(d, ".type")) {
		return;
	}
	if (!strcmp(d, ".size")) {
		struct brkcc_sym *s;
		struct aexpr e;
		long v;

		if (ti >= n || t[ti].kind != AT_IDENT)
			brkcc_fatal("%s:%d: expected symbol", asm_path, asm_line);
		s = sym_get(t[ti].text, cur_sec);
		ti++;
		expect_comma(t, &ti, n);
		expr_parse(t, &ti, n, &e);
		v = expr_eval(&e, cur_pos());
		if (v < 0 || v > INT_MAX)
			brkcc_fatal("%s:%d: bad size %ld", asm_path, asm_line, v);
		s->size = (int)v;
		if (v > 0)
			s->is_label = false;
		return;
	}
	if (!strcmp(d, ".balign") || !strcmp(d, ".align") ||
	    !strcmp(d, ".p2align")) {
		struct aexpr e;
		long v;

		expr_parse(t, &ti, n, &e);
		v = expr_eval(&e, cur_pos());
		if (v < 0 || v > 31)
			brkcc_fatal("%s:%d: bad alignment %ld", asm_path, asm_line,
			      v);
		if (strcmp(d, ".balign"))
			v = 1L << v;
		as_align((int)v);
		return;
	}
	if (!strcmp(d, ".byte")) {
		while (ti < n) {
			struct aexpr e;
			long v;

			if (t[ti].kind == AT_PUNCT && t[ti].punct == ',') {
				ti++;
				continue;
			}
			expr_parse(t, &ti, n, &e);
			if (e.has_sym)
				brkcc_fatal("%s:%d: symbolic .byte", asm_path,
				      asm_line);
			v = expr_eval(&e, cur_pos());
			out_byte((int)(v & 0xff));
		}
		return;
	}
	if (!strcmp(d, ".half") || !strcmp(d, ".2byte") ||
	    !strcmp(d, ".short")) {
		while (ti < n) {
			struct aexpr e;
			long v;

			if (t[ti].kind == AT_PUNCT && t[ti].punct == ',') {
				ti++;
				continue;
			}
			expr_parse(t, &ti, n, &e);
			if (e.has_sym)
				brkcc_fatal("%s:%d: symbolic .half", asm_path,
				      asm_line);
			v = expr_eval(&e, cur_pos());
			out_le(v, 2);
		}
		return;
	}
	if (!strcmp(d, ".word") || !strcmp(d, ".4byte") ||
	    !strcmp(d, ".long")) {
		while (ti < n) {
			struct aexpr e;
			long v;

			if (t[ti].kind == AT_PUNCT && t[ti].punct == ',') {
				ti++;
				continue;
			}
			expr_parse(t, &ti, n, &e);
			if (e.has_sym) {
				if (!sec_buf(cur_sec) ||
				    brkcc_section_is_nobits(cur_sec))
					brkcc_fatal("%s:%d: symbolic .word outside an initialised section",
					      asm_path, asm_line);
				sym_use(e.sym, cur_sec);
				add_data_reloc_pending(
					4, e.sym,
					expr_reloc_addend(&e, cur_pos()));
				continue;
			}
			v = expr_eval(&e, cur_pos());
			out_le(v, 4);
		}
		return;
	}
	if (!strcmp(d, ".quad") || !strcmp(d, ".8byte") ||
	    !strcmp(d, ".dword")) {
		while (ti < n) {
			struct aexpr e;
			long v;

			if (t[ti].kind == AT_PUNCT && t[ti].punct == ',') {
				ti++;
				continue;
			}
			expr_parse(t, &ti, n, &e);
			if (e.has_sym) {
				if (!sec_buf(cur_sec) ||
				    brkcc_section_is_nobits(cur_sec))
					brkcc_fatal("%s:%d: symbolic .quad outside an initialised section",
					      asm_path, asm_line);
				sym_use(e.sym, cur_sec);
				add_data_reloc_pending(
					8, e.sym,
					expr_reloc_addend(&e, cur_pos()));
				continue;
			}
			v = expr_eval(&e, cur_pos());
			out_le(v, 8);
		}
		return;
	}
	if (!strcmp(d, ".zero") || !strcmp(d, ".space")) {
		struct aexpr e;
		long v;

		expr_parse(t, &ti, n, &e);
		v = expr_eval(&e, cur_pos());
		if (v < 0 || v > INT_MAX)
			brkcc_fatal("%s:%d: bad zero size %ld", asm_path, asm_line,
			      v);
		out_zero((int)v);
		return;
	}
	if (!strcmp(d, ".ascii") || !strcmp(d, ".asciz") ||
	    !strcmp(d, ".string")) {
		while (ti < n) {
			int i;

			if (t[ti].kind == AT_PUNCT && t[ti].punct == ',') {
				ti++;
				continue;
			}
			if (t[ti].kind != AT_STR)
				brkcc_fatal("%s:%d: expected string", asm_path,
				      asm_line);
			for (i = 0; i < t[ti].slen; i++)
				out_byte(t[ti].str[i]);
			if (strcmp(d, ".ascii"))
				out_byte(0);
			ti++;
		}
		return;
	}
	if (!strcmp(d, ".file") || !strcmp(d, ".ident") ||
	    !strcmp(d, ".option") || !strcmp(d, ".attribute") ||
	    !strcmp(d, ".loc") || strncmp(d, ".cfi_", 5) == 0)
		return;
	brkcc_fatal("%s:%d: unknown directive '%s'", asm_path, asm_line, d);
}

static void assemble_line(char *line)
{
	static struct atok toks[AS_MAX_TOK];
	int n;
	int ti = 0;

	n = lex_line(line, toks, AS_MAX_TOK);
	if (n == 0)
		return;
	while (ti + 1 < n && toks[ti].kind == AT_IDENT &&
	       toks[ti + 1].kind == AT_PUNCT && toks[ti + 1].punct == ':') {
		define_label(toks[ti].text);
		ti += 2;
	}
	if (ti < n) {
		if (toks[ti].kind == AT_IDENT && toks[ti].text[0] == '.')
			directive(toks, ti, n);
		else
			instruction(toks, ti, n);
	}
	toks_clear(toks, n);
}

static void attach_data_relocs(void)
{
	struct as_drel *dr;

	for (dr = pending_drels; dr; dr = dr->next) {
		struct brkcc_sym *s;
		bool found = false;

		for (s = brkcc_syms; s; s = s->next) {
			if (!s->defined || s->alias_name ||
			    s->sec != dr->sec || s->size <= 0)
				continue;
			if (dr->off < s->offset ||
			    dr->off + dr->size > s->offset + s->size)
				continue;
			{
				struct brkcc_data_reloc *d = brkcc_xcalloc(1, sizeof(*d));

				d->sec = dr->sec;
				d->offset = dr->off - s->offset;
				d->size = dr->size;
				d->kind = dr->kind;
				d->sym = dr->sym;
				d->addend = dr->addend;
				d->next = s->drel;
				s->drel = d;
				found = true;
			}
			break;
		}
		if (!found)
			brkcc_fatal("data relocation at offset %d is not inside a symbol",
				    dr->off);
	}
}

void brkcc_assemble_file(const char *in_path, const char *out_path, bool cco2)
{
	struct brkcc_buf srcbuf;
	struct brkcc_unit *u;
	char *src;
	int len;
	char *p;
	int line_no = 0;

	if (brkcc_try_read_file(in_path, &src, &len) < 0)
		brkcc_fatal("cannot open '%s'", in_path);
	brkcc_reset_emit_state();
	brkcc_buf_init(&brkcc_code);
	brkcc_buf_init(&rodata_buf);
	brkcc_buf_init(&data_buf);
	brkcc_buf_init(&init_buf);
	brkcc_buf_init(&fini_buf);
	brkcc_buf_init(&tdata_buf);
	vis_head = NULL;
	pending_drels = NULL;
	bss_len = 0;
	tbss_len = 0;
	cur_sec = BRKCC_SEC_TEXT;
	cur_align = 4;
	asm_path = in_path;

	brkcc_buf_init(&srcbuf);
	brkcc_buf_grow(&srcbuf, len + 1);
	memcpy(srcbuf.data, src, (size_t)len);
	srcbuf.data[len] = 0;
	srcbuf.len = len;
	free(src);

	p = (char *)srcbuf.data;
	while (*p) {
		char *start = p;
		char *line;

		while (*p && *p != '\n')
			p++;
		line = brkcc_xstrndup(start, (size_t)(p - start));
		if (*p == '\n')
			p++;
		line_no++;
		asm_line = line_no;
		assemble_line(line);
		free(line);
	}

	attach_data_relocs();

	u = brkcc_xcalloc(1, sizeof(*u));
	u->code = brkcc_code.data;
	u->code_len = brkcc_code.len;
	u->rodata = rodata_buf.data;
	u->rodata_len = rodata_buf.len;
	u->data = data_buf.data;
	u->data_len = data_buf.len;
	u->bss_len = bss_len;
	u->init_array = init_buf.data;
	u->init_array_len = init_buf.len;
	u->fini_array = fini_buf.data;
	u->fini_array_len = fini_buf.len;
	u->tdata = tdata_buf.data;
	u->tdata_len = tdata_buf.len;
	u->tbss_len = tbss_len;
	u->syms = brkcc_syms;
	u->relocs = brkcc_relocs;
	if (cco2)
		brkcc_write_object(out_path, u);
	else
		brkcc_write_elf_object(out_path, u);
}
