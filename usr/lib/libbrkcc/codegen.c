#include <libbrkcc.h>
#include <uapi/syscall.h>

/* ------------------------------------------------------------------ */
/* code generation                                                     */
/* ------------------------------------------------------------------ */

static int cur_break = -1;
static int cur_cont = -1;
static struct brkcc_obj *gen_fn;

static bool complex_double(struct brkcc_type *ty);
static void gen_complex_bin(struct brkcc_node *n);
static void gen_complex_cmp(struct brkcc_node *n);

struct clabel {
	char *name;
	int id;
	struct brkcc_sym *addr_sym;
	struct clabel *next;
};

static struct clabel *clabels;

static struct clabel *clabel_find(const char *name)
{
	struct clabel *l;

	for (l = clabels; l; l = l->next) {
		if (!strcmp(l->name, name))
			return l;
	}
	return NULL;
}

static int clabel_get(const char *name)
{
	struct clabel *l = clabel_find(name);

	if (l)
		return l->id;
	l = brkcc_xcalloc(1, sizeof(*l));
	l->name = brkcc_xstrdup(name);
	l->id = brkcc_new_label();
	l->next = clabels;
	clabels = l;
	return l->id;
}

static struct brkcc_sym *clabel_addr_sym(const char *name)
{
	struct clabel *l = clabel_find(name);
	char sym_name[32];
	struct brkcc_sym *s;

	if (!l) {
		clabel_get(name);
		l = clabel_find(name);
	}
	if (l->addr_sym)
		return l->addr_sym;
	(void)sym_name;
	s = brkcc_label_sym(gen_fn ? gen_fn->name : "", name, true);
	l->addr_sym = s;
	return s;
}

static void check_clabels(void)
{
	struct clabel *l;

	for (l = clabels; l; l = l->next) {
		if (brkcc_label_pos[l->id] < 0)
			brkcc_fatal("undefined label '%s'", l->name);
	}
	clabels = NULL;
}

static void push_reg(int reg)
{
	brkcc_i_addi(BRKCC_SP, BRKCC_SP, -16);
	brkcc_i_sd(reg, BRKCC_SP, 0);
}

static void pop_reg(int reg)
{
	brkcc_i_ld(reg, BRKCC_SP, 0);
	brkcc_i_addi(BRKCC_SP, BRKCC_SP, 16);
}

/* ------------------------------------------------------------------ */
/* small instruction helpers                                           */
/* ------------------------------------------------------------------ */

static void i_slli(int rd, int rs, int sh)
{
	if (sh < 0 || sh > 63)
		brkcc_fatal("internal error: bad shift amount");
	brkcc_emit32(brkcc_enc_i(0x13, rd, 1, rs, sh));
}

static void i_srli(int rd, int rs, int sh)
{
	if (sh < 0 || sh > 63)
		brkcc_fatal("internal error: bad shift amount");
	brkcc_emit32(brkcc_enc_i(0x13, rd, 5, rs, sh));
}

static void i_srai(int rd, int rs, int sh)
{
	if (sh < 0 || sh > 63)
		brkcc_fatal("internal error: bad shift amount");
	brkcc_emit32(brkcc_enc_i(0x13, rd, 5, rs, 0x400 | sh));
}

static void load_s1(int rd, int off)
{
	if (off >= -2048 && off <= 2047) {
		brkcc_i_ld(rd, BRKCC_S1, off);
		return;
	}
	brkcc_i_li(BRKCC_T6, off);
	brkcc_i_r(0, 0, rd, BRKCC_S1, BRKCC_T6);
	brkcc_i_ld(rd, rd, 0);
}

/* ------------------------------------------------------------------ */
/* floating point helpers                                              */
/* ------------------------------------------------------------------ */

static void fp_r(int f7, int rs2, int rs1, int f3, int rd)
{
	brkcc_emit32(brkcc_enc_r(f7, rs2, rs1, f3, rd, 0x53));
}

static void fp_from_int(int f, int r, bool d)
{
	brkcc_emit32(brkcc_enc_r(d ? 0x79 : 0x78, 0, r, 0, f, 0x53));
}

static void fp_to_int(int r, int f, bool d)
{
	brkcc_emit32(brkcc_enc_r(d ? 0x71 : 0x70, 0, f, 0, r, 0x53));
}

static void fp_const(int f, unsigned long bits, bool d)
{
	brkcc_i_li(BRKCC_T0, (long)bits);
	fp_from_int(f, BRKCC_T0, d);
}

static void i_flw(int fd, int rs1, int imm)
{
	brkcc_emit32(brkcc_enc_i(0x07, fd, 2, rs1, imm));
}

static void i_fld(int fd, int rs1, int imm)
{
	brkcc_emit32(brkcc_enc_i(0x07, fd, 3, rs1, imm));
}

static void i_fsw(int fs2, int rs1, int imm)
{
	brkcc_emit32(brkcc_enc_s(0x27, 2, rs1, fs2, imm));
}

static void i_fsd(int fs2, int rs1, int imm)
{
	brkcc_emit32(brkcc_enc_s(0x27, 3, rs1, fs2, imm));
}

/* ------------------------------------------------------------------ */
/* types and conversions                                               */
/* ------------------------------------------------------------------ */

static void cast_to(struct brkcc_type *ty)
{
	if (ty->kind == BRKCC_TY_VOID || ty->kind == BRKCC_TY_PTR ||
	    ty->kind == BRKCC_TY_ARRAY || ty->kind == BRKCC_TY_FUNC ||
	    brkcc_is_float(ty))
		return;
	if (ty->kind == BRKCC_TY_BOOL) {
		brkcc_i_snez(BRKCC_A0, BRKCC_A0);
		return;
	}
	if (ty->size == 1) {
		if (ty->is_unsigned) {
			brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 7, BRKCC_A0, 0xff)); /* andi */
		} else {
			brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 1, BRKCC_A0, 56)); /* slli */
			brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 5, BRKCC_A0, 0x438)); /* srai */
		}
	} else if (ty->size == 2) {
		brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 1, BRKCC_A0, 48)); /* slli */
		if (ty->is_unsigned)
			brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 5, BRKCC_A0, 48)); /* srli */
		else
			brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 5, BRKCC_A0, 0x430)); /* srai */
	} else if (ty->size == 4) {
		if (ty->is_unsigned) {
			brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 1, BRKCC_A0, 32));
			brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 5, BRKCC_A0, 32));
		} else {
			brkcc_emit32(brkcc_enc_i(0x1b, BRKCC_A0, 0, BRKCC_A0, 0)); /* addiw a0,a0,0 */
		}
	}
}

static void int_to_fp(struct brkcc_type *from, bool d)
{
	int rs2;

	if (from->kind == BRKCC_TY_PTR || from->size >= 8)
		rs2 = (from->is_unsigned || from->kind == BRKCC_TY_PTR) ? 3 : 2;
	else
		rs2 = from->is_unsigned ? 1 : 0;
	fp_r(d ? 0x69 : 0x68, rs2, BRKCC_A0, 0, BRKCC_F0);
	fp_to_int(BRKCC_A0, BRKCC_F0, d);
}

static void fp_to_int_value(struct brkcc_type *to, bool d)
{
	int rs2;

	if (to->kind == BRKCC_TY_PTR || to->size >= 8)
		rs2 = (to->is_unsigned || to->kind == BRKCC_TY_PTR) ? 3 : 2;
	else
		rs2 = to->is_unsigned ? 1 : 0;
	fp_r(d ? 0x61 : 0x60, rs2, BRKCC_F0, 1, BRKCC_A0); /* fcvt.*.[sd], RTZ */
	cast_to(to);
}

static void cast_convert(struct brkcc_type *from, struct brkcc_type *to)
{
	from = brkcc_decay(from);
	to = brkcc_decay(to);
	if (to->kind == BRKCC_TY_VOID)
		return;
	if (brkcc_is_aggregate(from) || brkcc_is_aggregate(to))
		brkcc_fatal("cannot cast a struct/union value");

	if (brkcc_is_float(from)) {
		bool d = from->kind == BRKCC_TY_DOUBLE;

		if (brkcc_is_float(to)) {
			if (to->kind == from->kind)
				return;
			fp_from_int(BRKCC_F0, BRKCC_A0, d);
			if (to->kind == BRKCC_TY_DOUBLE) {
				fp_r(0x21, 0, BRKCC_F0, 0, BRKCC_F0); /* fcvt.d.s */
				fp_to_int(BRKCC_A0, BRKCC_F0, true);
			} else {
				fp_r(0x20, 1, BRKCC_F0, 0, BRKCC_F0); /* fcvt.s.d */
				fp_to_int(BRKCC_A0, BRKCC_F0, false);
			}
			return;
		}
		if (brkcc_is_integer(to) || to->kind == BRKCC_TY_PTR) {
			fp_from_int(BRKCC_F0, BRKCC_A0, d);
			fp_to_int_value(to, d);
			return;
		}
		brkcc_fatal("invalid floating-point cast");
	}

	if (brkcc_is_float(to)) {
		if (!brkcc_is_integer(from) && from->kind != BRKCC_TY_PTR)
			brkcc_fatal("invalid cast to a floating-point type");
		cast_to(from);
		int_to_fp(from, to->kind == BRKCC_TY_DOUBLE);
		return;
	}

	if (to->kind == BRKCC_TY_PTR || to->kind == BRKCC_TY_ARRAY ||
	    to->kind == BRKCC_TY_FUNC)
		return;
	if (brkcc_is_integer(to))
		cast_to(to);
}

static void load_value(struct brkcc_type *ty)
{
	if (ty->kind == BRKCC_TY_ARRAY || ty->kind == BRKCC_TY_FUNC ||
	    ty->kind == BRKCC_TY_VOID || brkcc_is_aggregate(ty))
		return;
	if (ty->kind == BRKCC_TY_FLOAT) {
		brkcc_i_lw(BRKCC_A0, BRKCC_A0, 0);
		return;
	}
	if (ty->kind == BRKCC_TY_DOUBLE) {
		brkcc_i_ld(BRKCC_A0, BRKCC_A0, 0);
		return;
	}
	switch (ty->size) {
	case 1:
		if (ty->is_unsigned)
			brkcc_i_lbu(BRKCC_A0, BRKCC_A0, 0);
		else
			brkcc_i_lb(BRKCC_A0, BRKCC_A0, 0);
		break;
	case 2:
		if (ty->is_unsigned)
			brkcc_i_lhu(BRKCC_A0, BRKCC_A0, 0);
		else
			brkcc_i_lh(BRKCC_A0, BRKCC_A0, 0);
		break;
	case 4:
		if (ty->is_unsigned)
			brkcc_i_lwu(BRKCC_A0, BRKCC_A0, 0);
		else
			brkcc_i_lw(BRKCC_A0, BRKCC_A0, 0);
		break;
	case 8:
		brkcc_i_ld(BRKCC_A0, BRKCC_A0, 0);
		break;
	default:
		brkcc_fatal("internal error: bad load size");
	}
}

static void store_value(struct brkcc_type *ty)
{
	/* address in a0, value in a1 */
	if (brkcc_is_aggregate(ty))
		brkcc_fatal("internal error: aggregate store");
	switch (ty->size) {
	case 1:
		brkcc_i_sb(BRKCC_A1, BRKCC_A0, 0);
		break;
	case 2:
		brkcc_i_sh(BRKCC_A1, BRKCC_A0, 0);
		break;
	case 4:
		brkcc_i_sw(BRKCC_A1, BRKCC_A0, 0);
		break;
	case 8:
		brkcc_i_sd(BRKCC_A1, BRKCC_A0, 0);
		break;
	default:
		brkcc_fatal("internal error: bad store size");
	}
}

static void load_unit_to(int rd, int rs, int size)
{
	switch (size) {
	case 1:
		brkcc_i_lbu(rd, rs, 0);
		break;
	case 2:
		brkcc_i_lhu(rd, rs, 0);
		break;
	case 4:
		brkcc_i_lwu(rd, rs, 0);
		break;
	case 8:
		brkcc_i_ld(rd, rs, 0);
		break;
	default:
		brkcc_fatal("internal error: bad bit-field storage size");
	}
}

static void store_unit_from(int rs2, int rs1, int size)
{
	switch (size) {
	case 1:
		brkcc_i_sb(rs2, rs1, 0);
		break;
	case 2:
		brkcc_i_sh(rs2, rs1, 0);
		break;
	case 4:
		brkcc_i_sw(rs2, rs1, 0);
		break;
	case 8:
		brkcc_i_sd(rs2, rs1, 0);
		break;
	default:
		brkcc_fatal("internal error: bad bit-field storage size");
	}
}

static int type_step(struct brkcc_type *ty)
{
	struct brkcc_type *t = brkcc_decay(ty);
	int step;

	if (t->kind != BRKCC_TY_PTR)
		return 1;
	step = t->base->size;
	if (step <= 0)
		brkcc_fatal("pointer arithmetic on an incomplete type");
	return step;
}

/* ------------------------------------------------------------------ */
/* RISC-V LP64D argument classification                                */
/* ------------------------------------------------------------------ */

/*
 * The first two eight-byte words of a small aggregate are classified
 * independently.  GCC's RISC-V psABI uses per-field registers for a
 * two-field aggregate (including mixed float/int), packs integer-only
 * aggregates by eightbyte, and falls back to the integer convention for
 * aggregates with more than two leaf fields.  Aggregates larger than
 * 2*XLEN, or with unaligned/oversized fields, are passed by reference.
 */

struct abi_leaf {
	int offset;
	int size;
	bool fp;
};

struct abi_word {
	bool fp;
	int offset;
	int size;
};

struct abi_class {
	bool mem;
	int nwords;
	struct abi_word word[2];
};

static bool abi_collect_leaves(struct brkcc_type *ty, int off,
			       struct abi_leaf *leaf, int *n, int cap,
			       bool *bad)
{
	int i;

	if (brkcc_is_aggregate(ty)) {
		if (!ty->is_complete || ty->size <= 0 || ty->size > 16 ||
		    ty->align > 8)
			*bad = true;
		if (ty->kind == BRKCC_TY_UNION) {
			/*
			 * Unions overlap; use the conservative integer
			 * convention for multi-member unions.  A single-member
			 * union still classifies like that member.
			 */
			if (ty->nmembers != 1)
				return false;
			return abi_collect_leaves(ty->members[0].ty, off,
						  leaf, n, cap, bad);
		}
		for (i = 0; i < ty->nmembers; i++) {
			struct brkcc_member *m = &ty->members[i];

			if (!m->name && m->bit_width == 0)
				continue;
			if (!abi_collect_leaves(m->ty, off + m->offset,
						leaf, n, cap, bad))
				return false;
		}
		return true;
	}
	if (ty->kind == BRKCC_TY_ARRAY) {
		if (ty->array_len < 0 || ty->base->size <= 0)
			*bad = true;
		for (i = 0; i < ty->array_len; i++) {
			if (!abi_collect_leaves(ty->base,
						off + i * ty->base->size,
						leaf, n, cap, bad))
				return false;
		}
		return true;
	}
	if (ty->kind == BRKCC_TY_FUNC || ty->kind == BRKCC_TY_VOID || ty->size <= 0 ||
	    ty->size > 8 || ty->align > 8 || (off % ty->size) != 0) {
		*bad = true;
		return true;
	}
	if (*n >= cap)
		return false;
	leaf[*n].offset = off;
	leaf[*n].size = ty->size;
	leaf[*n].fp = brkcc_is_float(ty);
	(*n)++;
	return true;
}

static void abi_integer_words(struct abi_class *c, int size)
{
	int i;
	int left = size;

	c->mem = false;
	c->nwords = (size + 7) / 8;
	for (i = 0; i < c->nwords; i++) {
		int n = left > 8 ? 8 : left;

		c->word[i].fp = false;
		c->word[i].offset = i * 8;
		c->word[i].size = n;
		left -= n;
	}
}

static void classify_aggregate(struct brkcc_type *ty, struct abi_class *c)
{
	struct abi_leaf leaf[3];
	int n = 0;
	int fp_count = 0;
	int i;
	bool bad = false;
	bool overflow;

	memset(c, 0, sizeof(*c));
	if (!ty->is_complete || ty->size <= 0 || ty->size > 16 ||
	    ty->align > 8 || ty->kind == BRKCC_TY_UNION) {
		if (ty->kind == BRKCC_TY_UNION && ty->size > 0 && ty->size <= 16 &&
		    ty->align <= 8)
			abi_integer_words(c, ty->size);
		else
			c->mem = true;
		return;
	}
	overflow = !abi_collect_leaves(ty, 0, leaf, &n,
				       (int)(sizeof(leaf) / sizeof(leaf[0])),
				       &bad);
	if (bad || n == 0) {
		c->mem = true;
		return;
	}
	for (i = 0; i < n; i++)
		if (leaf[i].fp)
			fp_count++;

	/*
	 * More than two leaf fields use the integer convention.  This is
	 * what GCC does for {float,float,float}, float arrays, and large
	 * integer arrays.
	 */
	if (overflow || n > 2) {
		abi_integer_words(c, ty->size);
		return;
	}
	if (fp_count == 0) {
		abi_integer_words(c, ty->size);
		return;
	}
	if (fp_count == n) {
		c->nwords = n;
		for (i = 0; i < n; i++) {
			c->word[i].fp = true;
			c->word[i].offset = leaf[i].offset;
			c->word[i].size = leaf[i].size;
		}
		return;
	}
	/* Exactly two mixed fields, e.g. {float,int} or {char,double}. */
	if (n != 2) {
		abi_integer_words(c, ty->size);
		return;
	}
	c->nwords = 2;
	for (i = 0; i < 2; i++) {
		c->word[i].fp = leaf[i].fp;
		c->word[i].offset = leaf[i].offset;
		c->word[i].size = leaf[i].size;
	}
}

static void classify_type(struct brkcc_type *ty, bool fp_allowed,
			  struct abi_class *c)
{
	memset(c, 0, sizeof(*c));
	if (brkcc_is_aggregate(ty)) {
		classify_aggregate(ty, c);
		return;
	}
	c->nwords = 1;
	c->word[0].offset = 0;
	c->word[0].size = ty->size > 0 ? ty->size : 8;
	c->word[0].fp = fp_allowed && brkcc_is_float(ty);
}

struct abi_word_assign {
	int reg;      /* register number, or -1 */
	int reg_slot; /* temporary outgoing slot, or -1 */
	int stack_off;
	bool stack;
};

struct abi_value {
	struct abi_class cls;
	bool mem;        /* aggregate passed/returned by reference */
	bool agg;        /* value is a struct/union */
	bool fp_allowed; /* named argument or return value */
	int size;        /* size of the original type in bytes */
	int nwords;
	struct abi_word_assign w[2];
};

static void classify_value(struct brkcc_type *ty, bool fp_allowed,
			   struct abi_value *v)
{
	struct abi_class raw;

	memset(v, 0, sizeof(*v));
	classify_type(ty, fp_allowed, &raw);
	/*
	 * Variadic aggregates, including complex types, follow the integer
	 * convention: the callee only saves the integer argument registers.
	 */
	if (!fp_allowed && brkcc_is_aggregate(ty) && !raw.mem)
		abi_integer_words(&raw, ty->size);
	v->mem = brkcc_is_aggregate(ty) && raw.mem;
	v->agg = brkcc_is_aggregate(ty);
	v->fp_allowed = fp_allowed;
	v->size = ty->size;
	if (v->mem) {
		raw.mem = false;
		raw.nwords = 1;
		raw.word[0].fp = false;
		raw.word[0].offset = 0;
		raw.word[0].size = 8;
	}
	v->cls = raw;
	v->nwords = raw.nwords;
}

static void abi_count(struct abi_value *v, int *need_i, int *need_f)
{
	int i;

	*need_i = 0;
	*need_f = 0;
	for (i = 0; i < v->nwords; i++) {
		if (v->cls.word[i].fp)
			(*need_f)++;
		else
			(*need_i)++;
	}
}

static void abi_assign_regs(struct abi_value *v, int *ir, int *fr,
			    int *rs)
{
	int i;

	for (i = 0; i < v->nwords; i++) {
		v->w[i].stack = false;
		v->w[i].stack_off = -1;
		v->w[i].reg_slot = (*rs)++;
		if (v->cls.word[i].fp)
			v->w[i].reg = (*fr)++;
		else
			v->w[i].reg = (*ir)++;
	}
}

static void abi_assign_stack(struct abi_value *v, int *stk, int from)
{
	int i;

	for (i = from; i < v->nwords; i++) {
		v->w[i].stack = true;
		v->w[i].stack_off = (*stk)++;
		v->w[i].reg = -1;
		v->w[i].reg_slot = -1;
	}
}

/*
 * Assign one argument (or return value) to registers and/or the stack.
 *
 * The hardware floating-point convention says a named floating-point value
 * is passed in an FP register "if at least one floating-point argument
 * register is available.  Otherwise, it is passed according to the integer
 * calling convention."  A multiword value needs its whole FP register
 * group, so a two-FP struct with only one FP register left also falls back
 * to the integer convention.  The integer convention may split a two-word
 * aggregate when only one integer register remains: the first word goes in
 * the register, the rest on the stack.
 */
static void abi_assign(struct abi_value *v, int *ir, int *fr, int *stk,
		       int *rs)
{
	int need_i;
	int need_f;
	int i;

	abi_count(v, &need_i, &need_f);
	if (*ir + need_i <= 8 && *fr + need_f <= 8) {
		abi_assign_regs(v, ir, fr, rs);
		return;
	}

	if (v->fp_allowed && need_f > 0) {
		if (v->agg)
			abi_integer_words(&v->cls, v->size);
		else {
			v->cls.nwords = 1;
			v->cls.word[0].fp = false;
			v->cls.word[0].offset = 0;
			v->cls.word[0].size = v->size > 0 ? v->size : 8;
		}
		v->nwords = v->cls.nwords;
		v->fp_allowed = false;
		abi_count(v, &need_i, &need_f);
		if (*ir + need_i <= 8) {
			abi_assign_regs(v, ir, fr, rs);
			return;
		}
	}

	if (need_f == 0 && *ir < 8) {
		int avail = 8 - *ir;

		if (avail > v->nwords)
			avail = v->nwords;
		if (avail > 0 && v->agg) {
			/* Split an aggregate across the boundary. */
			for (i = 0; i < avail; i++) {
				v->w[i].stack = false;
				v->w[i].stack_off = -1;
				v->w[i].reg_slot = (*rs)++;
				v->w[i].reg = (*ir)++;
			}
			abi_assign_stack(v, stk, avail);
			return;
		}
	}

	for (i = 0; i < v->nwords; i++) {
		v->w[i].stack = true;
		v->w[i].stack_off = (*stk)++;
		v->w[i].reg = -1;
		v->w[i].reg_slot = -1;
	}
}

static void mem_base(int rd, int base, int off)
{
	if (off >= -2048 && off <= 2047) {
		brkcc_i_addi(rd, base, off);
		return;
	}
	brkcc_i_li(BRKCC_T6, off);
	brkcc_i_r(0, 0, rd, base, BRKCC_T6);
}

static void load_word_size(int rd, int base, int off, int size)
{
	mem_base(BRKCC_T6, base, off);
	switch (size) {
	case 1:
		brkcc_i_lbu(rd, BRKCC_T6, 0);
		break;
	case 2:
		brkcc_i_lhu(rd, BRKCC_T6, 0);
		break;
	case 4:
		brkcc_i_lwu(rd, BRKCC_T6, 0);
		break;
	case 8:
		brkcc_i_ld(rd, BRKCC_T6, 0);
		break;
	default:
		/* 3, 5, 6 or 7 bytes packed into one integer word. */
		brkcc_i_li(rd, 0);
		for (int i = size - 1; i >= 0; i--) {
			brkcc_i_lbu(BRKCC_T3, BRKCC_T6, i);
			if (i != size - 1)
				i_slli(rd, rd, 8);
			brkcc_i_r(0, 6, rd, rd, BRKCC_T3); /* or */
		}
		break;
	}
}

static void store_word_size(int reg, int base, int off, int size)
{
	mem_base(BRKCC_T6, base, off);
	switch (size) {
	case 1:
		brkcc_i_sb(reg, BRKCC_T6, 0);
		break;
	case 2:
		brkcc_i_sh(reg, BRKCC_T6, 0);
		break;
	case 4:
		brkcc_i_sw(reg, BRKCC_T6, 0);
		break;
	case 8:
		brkcc_i_sd(reg, BRKCC_T6, 0);
		break;
	default:
		brkcc_i_mv(BRKCC_T3, reg);
		for (int i = 0; i < size; i++) {
			brkcc_i_sb(BRKCC_T3, BRKCC_T6, i);
			i_srli(BRKCC_T3, BRKCC_T3, 8);
		}
		break;
	}
}

static void load_fp_size(int fd, int base, int off, int size)
{
	if (size == 4)
		i_flw(fd, base, off);
	else if (size == 8)
		i_fld(fd, base, off);
	else
		brkcc_fatal("internal error: bad FP ABI word size");
}

static void store_fp_size(int fs, int base, int off, int size)
{
	if (size == 4)
		i_fsw(fs, base, off);
	else if (size == 8)
		i_fsd(fs, base, off);
	else
		brkcc_fatal("internal error: bad FP ABI word size");
}

static int va_start_offset(struct brkcc_obj *fn)
{
	int ir = 0;
	int fr = 0;
	int stk = 0;
	int rs = 0;
	int i;
	struct brkcc_type *rt = fn->ty->base;

	if (brkcc_is_aggregate(rt)) {
		struct abi_value rv;

		classify_value(rt, true, &rv);
		if (rv.mem)
			ir = 1; /* hidden result pointer */
	}
	for (i = 0; i < fn->ty->nparams; i++) {
		struct abi_value v;

		classify_value(fn->ty->params[i].ty, true, &v);
		abi_assign(&v, &ir, &fr, &stk, &rs);
	}
	if (ir < 8)
		return ir * 8;
	return 64 + stk * 8;
}

/* ------------------------------------------------------------------ */
/* bit-fields                                                          */
/* ------------------------------------------------------------------ */

static unsigned long bf_mask(int width)
{
	if (width <= 0 || width > 64)
		brkcc_fatal("internal error: bad bit-field width");
	if (width == 64)
		return ~0UL;
	return (1UL << width) - 1;
}

/* Address in a0; leave the field value in a0. */
static void load_bitfield(struct brkcc_node *n)
{
	int width = n->bit_width;
	int access = n->bit_access ? n->bit_access : n->ty->size;
	unsigned long mask = bf_mask(width);

	load_unit_to(BRKCC_A0, BRKCC_A0, access);
	if (n->bit_offset)
		i_srli(BRKCC_A0, BRKCC_A0, n->bit_offset);
	if (mask != ~0UL) {
		brkcc_i_li(BRKCC_T0, (long)mask);
		brkcc_i_r(0, 7, BRKCC_A0, BRKCC_A0, BRKCC_T0); /* and */
	}
	if (!n->ty->is_unsigned && width < 64) {
		int sh = 64 - width;

		i_slli(BRKCC_A0, BRKCC_A0, sh);
		i_srai(BRKCC_A0, BRKCC_A0, sh);
	} else {
		cast_to(n->ty);
	}
}

/* Value in a0, storage-unit address in t1; leave the field value in a0. */
static void store_bitfield(struct brkcc_node *n)
{
	int width = n->bit_width;
	int off = n->bit_offset;
	int access = n->bit_access ? n->bit_access : n->ty->size;
	unsigned long mask = bf_mask(width);
	unsigned long shifted = mask << off;

	brkcc_i_mv(BRKCC_T2, BRKCC_A0);
	load_unit_to(BRKCC_T0, BRKCC_T1, access);
	if (shifted != ~0UL) {
		brkcc_i_li(BRKCC_A0, (long)~shifted);
		brkcc_i_r(0, 7, BRKCC_T0, BRKCC_T0, BRKCC_A0); /* and */
	}
	if (off)
		i_slli(BRKCC_T2, BRKCC_T2, off);
	if (shifted != ~0UL) {
		brkcc_i_li(BRKCC_A0, (long)shifted);
		brkcc_i_r(0, 7, BRKCC_T2, BRKCC_T2, BRKCC_A0); /* and */
	}
	brkcc_i_r(0, 6, BRKCC_T0, BRKCC_T0, BRKCC_T2); /* or */
	store_unit_from(BRKCC_T0, BRKCC_T1, access);

	if (off)
		i_srli(BRKCC_T2, BRKCC_T2, off);
	if (!n->ty->is_unsigned && width < 64) {
		int sh = 64 - width;

		i_slli(BRKCC_T2, BRKCC_T2, sh);
		i_srai(BRKCC_T2, BRKCC_T2, sh);
	}
	brkcc_i_mv(BRKCC_A0, BRKCC_T2);
	cast_to(n->ty);
}

/* ------------------------------------------------------------------ */
/* expression generation                                               */
/* ------------------------------------------------------------------ */

static void gen_expr(struct brkcc_node *n);
static void gen_stmt(struct brkcc_node *n);

static struct brkcc_sym *tls_get_addr_sym(void)
{
	struct brkcc_sym *s = brkcc_new_sym("__tls_get_addr", BRKCC_SEC_TEXT, 0, 4);

	s->defined = false;
	return s;
}

static void emit_call(struct brkcc_sym *sym)
{
	if (brkcc_pic && sym && !sym->is_static)
		brkcc_i_call_plt_sym(sym);
	else
		brkcc_i_call_sym(sym);
}

static void emit_sym_addr(int rd, struct brkcc_sym *sym, long addend)
{
	if (sym && sym->is_tls) {
		if (brkcc_tls_model == BRKCC_TLS_GLOBAL_DYNAMIC) {
			brkcc_i_tls_gd_la(rd, sym, addend);
			emit_call(tls_get_addr_sym());
		} else if (brkcc_tls_model == BRKCC_TLS_INITIAL_EXEC) {
			brkcc_i_tls_ie_la(rd, sym, addend);
		} else {
			brkcc_i_tls_la(rd, sym, addend);
		}
	} else if (brkcc_pic)
		brkcc_i_got_la(rd, sym, addend);
	else
		brkcc_i_la(rd, sym, addend);
}

static void gen_addr(struct brkcc_node *n)
{
	if (n->kind == BRKCC_ND_VAR) {
		if (n->var->is_vla) {
			brkcc_i_ld(BRKCC_A0, BRKCC_S0, -n->var->offset);
		} else if (n->var->is_local) {
			brkcc_i_addi(BRKCC_A0, BRKCC_S0, -n->var->offset);
		} else {
			emit_sym_addr(BRKCC_A0, n->var->sym, 0);
		}
		return;
	}
	if (n->kind == BRKCC_ND_DEREF) {
		gen_expr(n->lhs);
		return;
	}
	if (n->kind == BRKCC_ND_MEMBER) {
		gen_addr(n->lhs);
		if (n->member_offset)
			brkcc_i_addi(BRKCC_A0, BRKCC_A0, n->member_offset);
		return;
	}
	/*
	 * Aggregate-valued rvalues also denote a storage location: a call
	 * returns the address of its hidden result temporary, an aggregate
	 * assignment returns its destination, and conditional/comma
	 * expressions return one of their branch addresses.
	 */
	if (n->kind == BRKCC_ND_CALL || n->kind == BRKCC_ND_ASSIGN ||
	    n->kind == BRKCC_ND_COND || n->kind == BRKCC_ND_COMMA ||
	    n->kind == BRKCC_ND_STMT_EXPR) {
		gen_expr(n);
		return;
	}
	if (n->kind == BRKCC_ND_STR) {
		gen_expr(n);
		return;
	}
	if (n->kind == BRKCC_ND_COMPOUND) {
		struct brkcc_node *st;

		for (st = n->body; st; st = st->next)
			gen_stmt(st);
		brkcc_i_addi(BRKCC_A0, BRKCC_S0, -n->var->offset);
		return;
	}
	brkcc_fatal("not an lvalue");
}

static void gen_cond_expr(struct brkcc_node *n)
{
	struct brkcc_type *t;

	gen_expr(n);
	t = n->ty ? brkcc_decay(n->ty) : NULL;
	if (t && brkcc_is_float(t)) {
		bool d = t->kind == BRKCC_TY_DOUBLE;

		fp_from_int(BRKCC_F0, BRKCC_A0, d);
		brkcc_i_li(BRKCC_T0, 0);
		fp_from_int(BRKCC_F1, BRKCC_T0, d);
		fp_r(d ? 0x51 : 0x50, BRKCC_F1, BRKCC_F0, 2, BRKCC_A0); /* feq */
		brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 4, BRKCC_A0, 1)); /* xori a0,a0,1 */
	}
}

static struct brkcc_sym *puts_sym;
static struct brkcc_sym *memcpy_sym;
static struct brkcc_sym *memset_sym;
bool brkcc_cc_hosted;
bool brkcc_pic;
int brkcc_tls_model = BRKCC_TLS_LOCAL_EXEC;

void brkcc_set_pic_mode(bool pic)
{
	brkcc_pic = pic;
}

void brkcc_set_tls_model(int model)
{
	brkcc_tls_model = model;
}

void brkcc_set_hosted_mode(bool hosted)
{
	brkcc_cc_hosted = hosted;
}

static int builtin_syscall(const char *name)
{
	if (!strcmp(name, "write"))
		return __NR_write;
	if (!strcmp(name, "read"))
		return __NR_read;
	if (!strcmp(name, "close"))
		return __NR_close;
	if (!strcmp(name, "open"))
		return __NR_openat;
	return -1;
}

static void gen_call(struct brkcc_node *n)
{
	const char *name = n->var ? n->var->name : NULL;
	bool direct = n->var != NULL;
	bool builtin_ok = direct && !n->var->defined && !brkcc_cc_hosted;
	bool indirect = n->callee != NULL;
	struct brkcc_type *rt = n->ty;
	struct brkcc_type *fnty = NULL;
	bool varargs = false;
	bool hidden = false;
	struct abi_value retv;
	struct abi_value hiddenv;
	struct abi_value *av = NULL;
	int nparams = 0;
	int ir = 0;
	int fr = 0;
	int stk = 0;
	int rs = 0;
	int reg_words;
	int stack_words;
	int total_slots;
	int total;
	int int_slot[8];
	int fp_slot[8];
	int fp_size[8];
	int indirect_slot;
	int sysno = -1;
	int i;
	int j;

	if (direct && !strcmp(name, "__builtin_va_start")) {
		int off;

		if (!gen_fn || !gen_fn->ty->variadic)
			brkcc_fatal("va_start used outside a variadic function");
		off = va_start_offset(gen_fn);
		if (n->nargs > 0) {
			gen_addr(n->args[0]);
			brkcc_i_mv(BRKCC_T2, BRKCC_A0);
			brkcc_i_addi(BRKCC_A0, BRKCC_S0, off);
			brkcc_i_sd(BRKCC_A0, BRKCC_T2, 0);
		} else {
			brkcc_i_addi(BRKCC_A0, BRKCC_S0, off);
		}
		return;
	}

	if (direct && !strcmp(name, "__builtin_va_end")) {
		brkcc_i_li(BRKCC_A0, 0);
		return;
	}
	if (direct && !strcmp(name, "__builtin_va_copy")) {
		if (n->nargs != 2)
			brkcc_fatal("va_copy expects two arguments");
		gen_expr(n->args[1]);
		brkcc_i_mv(BRKCC_T0, BRKCC_A0);
		gen_addr(n->args[0]);
		brkcc_i_sd(BRKCC_T0, BRKCC_A0, 0);
		brkcc_i_mv(BRKCC_A0, BRKCC_T0);
		return;
	}

	if (builtin_ok && !strcmp(name, "putchar")) {
		if (n->nargs != 1)
			brkcc_fatal("putchar expects one argument");
		gen_expr(n->args[0]);
		brkcc_i_addi(BRKCC_SP, BRKCC_SP, -16);
		brkcc_i_sb(BRKCC_A0, BRKCC_SP, 0);
		brkcc_i_li(BRKCC_A0, 1);
		brkcc_i_mv(BRKCC_A1, BRKCC_SP);
		brkcc_i_li(BRKCC_A2, 1);
		brkcc_i_li(17, __NR_write); /* a7 = __NR_write */
		brkcc_i_ecall();
		brkcc_i_addi(BRKCC_SP, BRKCC_SP, 16);
		return;
	}
	if (builtin_ok && !strcmp(name, "puts")) {
		if (n->nargs != 1)
			brkcc_fatal("puts expects one argument");
		if (!puts_sym)
			brkcc_fatal("internal error: missing puts runtime reference");
		gen_expr(n->args[0]);
		emit_call(puts_sym);
		return;
	}
	if (builtin_ok && !strcmp(name, "exit")) {
		if (n->nargs > 0)
			gen_expr(n->args[0]);
		else
			brkcc_i_li(BRKCC_A0, 0);
		brkcc_i_li(17, __NR_exit); /* a7 = __NR_exit */
		brkcc_i_ecall();
		brkcc_emit32(brkcc_enc_j(0x6f, BRKCC_X0, 0));
		return;
	}
	if (builtin_ok)
		sysno = builtin_syscall(name);

	if (n->var && n->var->ty && n->var->ty->kind == BRKCC_TY_FUNC)
		fnty = n->var->ty;
	else if (n->callee) {
		struct brkcc_type *ct = brkcc_decay(n->callee->ty);

		if (ct->kind == BRKCC_TY_PTR && ct->base->kind == BRKCC_TY_FUNC)
			fnty = ct->base;
	}
	if (fnty) {
		nparams = fnty->nparams;
		varargs = fnty->variadic;
		if (fnty->base)
			rt = fnty->base;
	}
	if (!rt)
		rt = brkcc_ty_int;

	if (brkcc_is_aggregate(rt)) {
		classify_value(rt, true, &retv);
		hidden = retv.mem;
		if (!hidden && !n->ret_tmp)
			brkcc_fatal("internal error: missing aggregate-return temporary");
		if (hidden && !n->ret_tmp)
			brkcc_fatal("internal error: missing aggregate-return temporary");
	}

	memset(int_slot, -1, sizeof(int_slot));
	memset(fp_slot, -1, sizeof(fp_slot));
	memset(fp_size, 0, sizeof(fp_size));

	av = brkcc_xcalloc((size_t)(n->nargs > 0 ? n->nargs : 1), sizeof(*av));

	/* Hidden result pointer is always the first integer argument. */
	memset(&hiddenv, 0, sizeof(hiddenv));
	if (hidden) {
		hiddenv.nwords = 1;
		hiddenv.cls.nwords = 1;
		hiddenv.cls.word[0].size = 8;
		hiddenv.cls.word[0].fp = false;
		hiddenv.size = 8;
		abi_assign(&hiddenv, &ir, &fr, &stk, &rs);
		if (hiddenv.w[0].reg < 0)
			brkcc_fatal("internal error: hidden result pointer on stack");
	}

	for (i = 0; i < n->nargs; i++) {
		struct brkcc_node *arg = n->args[i];
		bool fp_allowed = !(varargs && i >= nparams);

		classify_value(arg->ty, fp_allowed, &av[i]);
		abi_assign(&av[i], &ir, &fr, &stk, &rs);
	}
	reg_words = rs;
	stack_words = stk;

	if (hidden)
		int_slot[hiddenv.w[0].reg] =
			stack_words + hiddenv.w[0].reg_slot;
	for (i = 0; i < n->nargs; i++) {
		for (j = 0; j < av[i].nwords; j++) {
			if (!av[i].w[j].stack) {
				if (av[i].cls.word[j].fp) {
					fp_slot[av[i].w[j].reg] =
						stack_words + av[i].w[j].reg_slot;
					fp_size[av[i].w[j].reg] =
						av[i].cls.word[j].size;
				} else {
					int_slot[av[i].w[j].reg] =
						stack_words + av[i].w[j].reg_slot;
				}
			}
		}
	}
	indirect_slot = stack_words + reg_words;
	total_slots = indirect_slot + (indirect ? 1 : 0);
	total = brkcc_align_to(total_slots * 8, 16);

	push_reg(BRKCC_S1);
	if (total)
		brkcc_i_addi(BRKCC_SP, BRKCC_SP, -total);
	brkcc_i_mv(BRKCC_S1, BRKCC_SP);

	if (hidden) {
		int off = stack_words + hiddenv.w[0].reg_slot;

		brkcc_i_addi(BRKCC_A0, BRKCC_S0, -n->ret_tmp->offset);
		store_word_size(BRKCC_A0, BRKCC_S1, off * 8, 8);
	}
	if (indirect) {
		gen_expr(n->callee);
		store_word_size(BRKCC_A0, BRKCC_S1, indirect_slot * 8, 8);
	}

	for (i = n->nargs - 1; i >= 0; i--) {
		struct brkcc_node *arg = n->args[i];

		if (brkcc_is_aggregate(arg->ty)) {
			struct brkcc_obj *tmp = n->arg_temps ? n->arg_temps[i] : NULL;

			if (!tmp)
				brkcc_fatal("internal error: missing aggregate argument copy");
			if (!memcpy_sym)
				brkcc_fatal("internal error: missing memcpy runtime reference");
			gen_expr(arg);
			brkcc_i_mv(BRKCC_A1, BRKCC_A0);
			brkcc_i_addi(BRKCC_A0, BRKCC_S0, -tmp->offset);
			brkcc_i_li(BRKCC_A2, arg->ty->size);
			emit_call(memcpy_sym);
			if (av[i].mem) {
				int off;

				if (av[i].w[0].stack)
					off = av[i].w[0].stack_off * 8;
				else
					off = (stack_words +
					       av[i].w[0].reg_slot) *
					      8;
				brkcc_i_addi(BRKCC_A0, BRKCC_S0, -tmp->offset);
				store_word_size(BRKCC_A0, BRKCC_S1, off, 8);
			} else {
				for (j = 0; j < av[i].nwords; j++) {
					int off;
					struct abi_word *w = &av[i].cls.word[j];

					load_word_size(BRKCC_T0, BRKCC_S0,
						       -tmp->offset + w->offset,
						       w->size);
					if (av[i].w[j].stack)
						off = av[i].w[j].stack_off * 8;
					else
						off = (stack_words +
						       av[i].w[j].reg_slot) *
						      8;
					store_word_size(BRKCC_T0, BRKCC_S1, off, w->size);
				}
			}
		} else {
			int off;
			struct abi_word *w = &av[i].cls.word[0];
			int size = w->size;

			gen_expr(arg);
			/*
			 * Scalar integers/pointers occupy a full XLEN register in
			 * the standard ABI.  Fill the whole outgoing slot so a
			 * syscall or an unprototyped callee cannot observe stale
			 * upper bits.
			 */
			if (!w->fp && !brkcc_is_float(arg->ty))
				size = 8;
			if (av[i].w[0].stack)
				off = av[i].w[0].stack_off * 8;
			else
				off = (stack_words + av[i].w[0].reg_slot) * 8;
			store_word_size(BRKCC_A0, BRKCC_S1, off, size);
		}
	}

	for (i = 0; i < 8; i++) {
		if (int_slot[i] >= 0)
			brkcc_i_ld(BRKCC_A0 + i, BRKCC_S1, int_slot[i] * 8);
		if (fp_slot[i] >= 0)
			load_fp_size(10 + i, BRKCC_S1, fp_slot[i] * 8, fp_size[i]);
	}
	if (indirect)
		load_s1(BRKCC_T2, indirect_slot * 8);

	brkcc_i_mv(BRKCC_SP, BRKCC_S1);
	if (sysno == __NR_openat) {
		if (n->nargs == 2) {
			brkcc_i_li(BRKCC_A0 + 3, 0);
			brkcc_i_mv(BRKCC_A2, BRKCC_A1);
			brkcc_i_mv(BRKCC_A1, BRKCC_A0);
			brkcc_i_li(BRKCC_A0, -100); /* AT_FDCWD */
		} else if (n->nargs == 3) {
			brkcc_i_mv(BRKCC_A0 + 3, BRKCC_A2);
			brkcc_i_mv(BRKCC_A2, BRKCC_A1);
			brkcc_i_mv(BRKCC_A1, BRKCC_A0);
			brkcc_i_li(BRKCC_A0, -100); /* AT_FDCWD */
		} else {
			brkcc_fatal("open expects two or three arguments");
		}
	}

	if (sysno >= 0) {
		brkcc_i_li(17, sysno);
		brkcc_i_ecall();
	} else if (direct) {
		if (!n->var->sym)
			brkcc_fatal("internal error: call to a function without a symbol");
		emit_call(n->var->sym);
	} else {
		brkcc_emit32(brkcc_enc_i(0x67, BRKCC_RA, 0, BRKCC_T2, 0)); /* jalr ra,0(t2) */
	}
	brkcc_i_addi(BRKCC_SP, BRKCC_S1, total);
	pop_reg(BRKCC_S1);

	if (brkcc_is_aggregate(rt)) {
		if (hidden) {
			brkcc_i_addi(BRKCC_A0, BRKCC_S0, -n->ret_tmp->offset);
			return;
		}
		{
			int rir = 0;
			int rfr = 0;
			int rstk = 0;
			int rrs = 0;

			abi_assign(&retv, &rir, &rfr, &rstk, &rrs);
			brkcc_i_addi(BRKCC_T0, BRKCC_S0, -n->ret_tmp->offset);
			for (j = 0; j < retv.nwords; j++) {
				struct abi_word *w = &retv.cls.word[j];

				if (retv.w[j].stack)
					brkcc_fatal("internal error: aggregate return spilled");
				if (w->fp)
					store_fp_size(10 + retv.w[j].reg, BRKCC_T0,
						      w->offset, w->size);
				else
					store_word_size(BRKCC_A0 + retv.w[j].reg, BRKCC_T0,
							w->offset, w->size);
			}
			brkcc_i_addi(BRKCC_A0, BRKCC_S0, -n->ret_tmp->offset);
			return;
		}
	}
	if (rt->kind == BRKCC_TY_FLOAT || rt->kind == BRKCC_TY_DOUBLE) {
		fp_to_int(BRKCC_A0, 10, rt->kind == BRKCC_TY_DOUBLE);
		return;
	}
	cast_to(rt);
}

static void gen_fp_bin(struct brkcc_node *n, struct brkcc_type *lt, struct brkcc_type *rt)
{
	bool d = lt->kind == BRKCC_TY_DOUBLE || rt->kind == BRKCC_TY_DOUBLE;
	struct brkcc_type *target = d ? brkcc_ty_double : brkcc_ty_float;
	int eqf7 = d ? 0x51 : 0x50;

	switch (n->kind) {
	case BRKCC_ND_ADD:
	case BRKCC_ND_SUB:
	case BRKCC_ND_MUL:
	case BRKCC_ND_DIV:
	case BRKCC_ND_EQ:
	case BRKCC_ND_NE:
	case BRKCC_ND_LT:
	case BRKCC_ND_LE:
	case BRKCC_ND_GT:
	case BRKCC_ND_GE:
		break;
	default:
		brkcc_fatal("invalid floating-point operator");
	}

	gen_expr(n->lhs);
	cast_convert(lt, target);
	push_reg(BRKCC_A0);
	gen_expr(n->rhs);
	cast_convert(rt, target);
	brkcc_i_mv(BRKCC_A1, BRKCC_A0);
	pop_reg(BRKCC_A0);

	fp_from_int(BRKCC_F0, BRKCC_A0, d);
	fp_from_int(BRKCC_F1, BRKCC_A1, d);

	switch (n->kind) {
	case BRKCC_ND_ADD:
		fp_r(d ? 0x01 : 0x00, BRKCC_F1, BRKCC_F0, 0, BRKCC_F0);
		fp_to_int(BRKCC_A0, BRKCC_F0, d);
		return;
	case BRKCC_ND_SUB:
		fp_r(d ? 0x05 : 0x04, BRKCC_F1, BRKCC_F0, 0, BRKCC_F0);
		fp_to_int(BRKCC_A0, BRKCC_F0, d);
		return;
	case BRKCC_ND_MUL:
		fp_r(d ? 0x09 : 0x08, BRKCC_F1, BRKCC_F0, 0, BRKCC_F0);
		fp_to_int(BRKCC_A0, BRKCC_F0, d);
		return;
	case BRKCC_ND_DIV:
		fp_r(d ? 0x0d : 0x0c, BRKCC_F1, BRKCC_F0, 0, BRKCC_F0);
		fp_to_int(BRKCC_A0, BRKCC_F0, d);
		return;
	case BRKCC_ND_EQ:
		fp_r(eqf7, BRKCC_F1, BRKCC_F0, 2, BRKCC_A0); /* feq */
		return;
	case BRKCC_ND_NE:
		fp_r(eqf7, BRKCC_F1, BRKCC_F0, 2, BRKCC_A0); /* feq */
		brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 4, BRKCC_A0, 1)); /* xori */
		return;
	case BRKCC_ND_LT:
		fp_r(eqf7, BRKCC_F1, BRKCC_F0, 1, BRKCC_A0); /* flt */
		return;
	case BRKCC_ND_LE:
		fp_r(eqf7, BRKCC_F1, BRKCC_F0, 0, BRKCC_A0); /* fle */
		return;
	case BRKCC_ND_GT:
		fp_r(eqf7, BRKCC_F0, BRKCC_F1, 1, BRKCC_A0); /* flt f1,f0 */
		return;
	default: /* ND_GE */
		fp_r(eqf7, BRKCC_F0, BRKCC_F1, 0, BRKCC_A0); /* fle f1,f0 */
		return;
	}
}

static void gen_int_binop(int kind, struct brkcc_type *lty)
{
	switch (kind) {
	case BRKCC_ND_ADD:
		if (brkcc_is_ptr_like(lty)) {
			int step = type_step(lty);

			if (step != 1) {
				brkcc_i_li(BRKCC_T0, step);
				brkcc_i_r(1, 0, BRKCC_A1, BRKCC_A1, BRKCC_T0); /* mul */
			}
		}
		brkcc_i_r(0, 0, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_SUB:
		if (brkcc_is_ptr_like(lty)) {
			int step = type_step(lty);

			if (step != 1) {
				brkcc_i_li(BRKCC_T0, step);
				brkcc_i_r(1, 0, BRKCC_A1, BRKCC_A1, BRKCC_T0);
			}
		}
		brkcc_i_r(0x20, 0, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_MUL:
		brkcc_i_r(1, 0, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_DIV:
		brkcc_i_r(1, lty->is_unsigned ? 5 : 4, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_MOD:
		brkcc_i_r(1, lty->is_unsigned ? 7 : 6, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_BITAND:
		brkcc_i_r(0, 7, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_BITOR:
		brkcc_i_r(0, 6, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_BITXOR:
		brkcc_i_r(0, 4, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_SHL:
		brkcc_i_r(0, 1, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_SHR:
		brkcc_i_r(lty->is_unsigned ? 0 : 0x20, 5, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	default:
		brkcc_fatal("internal error: bad binary operator");
	}
}

static void gen_bin(struct brkcc_node *n)
{
	struct brkcc_type *lt = brkcc_decay(n->lhs->ty);
	struct brkcc_type *rt = brkcc_decay(n->rhs->ty);
	int unsigned_cmp;

	if (brkcc_is_complex(lt) || brkcc_is_complex(rt)) {
		if (n->kind == BRKCC_ND_EQ || n->kind == BRKCC_ND_NE)
			gen_complex_cmp(n);
		else
			gen_complex_bin(n);
		return;
	}
	if (brkcc_is_float(lt) || brkcc_is_float(rt)) {
		gen_fp_bin(n, lt, rt);
		return;
	}

	unsigned_cmp = lt->is_unsigned || rt->is_unsigned ||
		       lt->kind == BRKCC_TY_PTR || rt->kind == BRKCC_TY_PTR;
	gen_expr(n->lhs);
	push_reg(BRKCC_A0);
	gen_expr(n->rhs);
	brkcc_i_mv(BRKCC_A1, BRKCC_A0);
	pop_reg(BRKCC_A0);

	switch (n->kind) {
	case BRKCC_ND_ADD:
		if (brkcc_is_ptr_like(lt) && brkcc_is_integer(rt)) {
			int step = type_step(lt);

			if (step != 1) {
				brkcc_i_li(BRKCC_T0, step);
				brkcc_i_r(1, 0, BRKCC_A1, BRKCC_A1, BRKCC_T0); /* mul a1,a1,t0 */
			}
			brkcc_i_r(0, 0, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		} else if (brkcc_is_ptr_like(rt) && brkcc_is_integer(lt)) {
			int step = type_step(rt);

			if (step != 1) {
				brkcc_i_li(BRKCC_T0, step);
				brkcc_i_r(1, 0, BRKCC_A0, BRKCC_A0, BRKCC_T0);
			}
			brkcc_i_r(0, 0, BRKCC_A0, BRKCC_A1, BRKCC_A0); /* add a0,a1,a0 */
		} else {
			brkcc_i_r(0, 0, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		}
		break;
	case BRKCC_ND_SUB:
		if (brkcc_is_ptr_like(lt) && brkcc_is_ptr_like(rt)) {
			int step = type_step(lt);

			brkcc_i_r(0x20, 0, BRKCC_A0, BRKCC_A0, BRKCC_A1); /* sub */
			if (step != 1) {
				brkcc_i_li(BRKCC_A1, step);
				brkcc_i_r(1, 4, BRKCC_A0, BRKCC_A0, BRKCC_A1); /* div */
			}
		} else if (brkcc_is_ptr_like(lt) && brkcc_is_integer(rt)) {
			int step = type_step(lt);

			if (step != 1) {
				brkcc_i_li(BRKCC_T0, step);
				brkcc_i_r(1, 0, BRKCC_A1, BRKCC_A1, BRKCC_T0);
			}
			brkcc_i_r(0x20, 0, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		} else {
			brkcc_i_r(0x20, 0, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		}
		break;
	case BRKCC_ND_MUL:
		brkcc_i_r(1, 0, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_DIV:
		brkcc_i_r(1, unsigned_cmp ? 5 : 4, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_MOD:
		brkcc_i_r(1, unsigned_cmp ? 7 : 6, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_BITAND:
		brkcc_i_r(0, 7, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_BITOR:
		brkcc_i_r(0, 6, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_BITXOR:
		brkcc_i_r(0, 4, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_SHL:
		brkcc_i_r(0, 1, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_SHR:
		brkcc_i_r(lt->is_unsigned ? 0 : 0x20, 5, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		break;
	case BRKCC_ND_EQ:
		brkcc_i_r(0, 4, BRKCC_A0, BRKCC_A0, BRKCC_A1); /* xor */
		brkcc_i_seqz(BRKCC_A0, BRKCC_A0);
		return;
	case BRKCC_ND_NE:
		brkcc_i_r(0, 4, BRKCC_A0, BRKCC_A0, BRKCC_A1);
		brkcc_i_snez(BRKCC_A0, BRKCC_A0);
		return;
	case BRKCC_ND_LT:
		brkcc_emit32(brkcc_enc_r(0, BRKCC_A1, BRKCC_A0, unsigned_cmp ? 3 : 2, BRKCC_A0, 0x33));
		return;
	case BRKCC_ND_GT:
		brkcc_emit32(brkcc_enc_r(0, BRKCC_A0, BRKCC_A1, unsigned_cmp ? 3 : 2, BRKCC_A0, 0x33));
		return;
	case BRKCC_ND_LE:
		brkcc_emit32(brkcc_enc_r(0, BRKCC_A0, BRKCC_A1, unsigned_cmp ? 3 : 2, BRKCC_A0, 0x33));
		brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 4, BRKCC_A0, 1)); /* xori a0,a0,1 */
		return;
	case BRKCC_ND_GE:
		brkcc_emit32(brkcc_enc_r(0, BRKCC_A1, BRKCC_A0, unsigned_cmp ? 3 : 2, BRKCC_A0, 0x33));
		brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 4, BRKCC_A0, 1));
		return;
	default:
		brkcc_fatal("internal error: bad binary node");
	}
	cast_to(n->ty);
}

static void gen_opassign(struct brkcc_node *n)
{
	struct brkcc_type *lty = brkcc_decay(n->lhs->ty);
	struct brkcc_type *rty = brkcc_decay(n->rhs->ty);

	if (n->lhs->kind == BRKCC_ND_MEMBER && n->lhs->bit_width > 0) {
		gen_addr(n->lhs);
		push_reg(BRKCC_A0);
		load_bitfield(n->lhs);
		push_reg(BRKCC_A0);
		gen_expr(n->rhs);
		brkcc_i_mv(BRKCC_A1, BRKCC_A0);
		pop_reg(BRKCC_A0);
		gen_int_binop(n->val, lty);
		pop_reg(BRKCC_T1);
		store_bitfield(n->lhs);
		return;
	}

	gen_addr(n->lhs);
	push_reg(BRKCC_A0);
	load_value(n->lhs->ty);
	push_reg(BRKCC_A0);
	gen_expr(n->rhs);
	if (brkcc_is_float(lty) || brkcc_is_float(rty)) {
		bool d = lty->kind == BRKCC_TY_DOUBLE || rty->kind == BRKCC_TY_DOUBLE;
		struct brkcc_type *target = d ? brkcc_ty_double : brkcc_ty_float;

		cast_convert(rty, target);
		brkcc_i_mv(BRKCC_A1, BRKCC_A0);
		pop_reg(BRKCC_A0);
		cast_convert(lty, target);
		fp_from_int(BRKCC_F0, BRKCC_A0, d);
		fp_from_int(BRKCC_F1, BRKCC_A1, d);
		switch (n->val) {
		case BRKCC_ND_ADD:
			fp_r(d ? 0x01 : 0x00, BRKCC_F1, BRKCC_F0, 0, BRKCC_F0);
			break;
		case BRKCC_ND_SUB:
			fp_r(d ? 0x05 : 0x04, BRKCC_F1, BRKCC_F0, 0, BRKCC_F0);
			break;
		case BRKCC_ND_MUL:
			fp_r(d ? 0x09 : 0x08, BRKCC_F1, BRKCC_F0, 0, BRKCC_F0);
			break;
		case BRKCC_ND_DIV:
			fp_r(d ? 0x0d : 0x0c, BRKCC_F1, BRKCC_F0, 0, BRKCC_F0);
			break;
		default:
			brkcc_fatal("invalid floating-point compound assignment");
		}
		fp_to_int(BRKCC_A0, BRKCC_F0, d);
		if (!brkcc_is_float(lty))
			cast_convert(target, lty);
	} else {
		brkcc_i_mv(BRKCC_A1, BRKCC_A0);
		pop_reg(BRKCC_A0);
		gen_int_binop(n->val, lty);
	}
	push_reg(BRKCC_A0);
	pop_reg(BRKCC_A1);
	pop_reg(BRKCC_A0);
	store_value(n->lhs->ty);
	brkcc_i_mv(BRKCC_A0, BRKCC_A1);
	cast_to(n->lhs->ty);
}

static void gen_complex_incdec(struct brkcc_node *n, struct brkcc_type *ty)
{
	bool d = complex_double(ty);
	bool prefix = n->kind == BRKCC_ND_PREINC;
	int delta = (int)n->val;

	gen_addr(n->lhs);
	brkcc_i_mv(BRKCC_T6, BRKCC_A0);

	if (!prefix) {
		int off;
		int i;

		if (!n->ret_tmp)
			brkcc_fatal("internal error: missing complex temporary");
		off = n->ret_tmp->offset;
		mem_base(BRKCC_T0, BRKCC_S0, -off);
		for (i = 0; i < ty->size; i += 8) {
			brkcc_i_ld(BRKCC_T1, BRKCC_T6, i);
			brkcc_i_sd(BRKCC_T1, BRKCC_T0, i);
		}
	}

	if (d) {
		i_fld(BRKCC_F0, BRKCC_T6, 0);
		fp_const(BRKCC_F1,
			 delta > 0 ? 0x3ff0000000000000UL :
				     0xbff0000000000000UL,
			 true);
	} else {
		i_flw(BRKCC_F0, BRKCC_T6, 0);
		fp_const(BRKCC_F1, delta > 0 ? 0x3f800000UL : 0xbf800000UL,
			 false);
	}
	fp_r(d ? 0x01 : 0x00, BRKCC_F1, BRKCC_F0, 0, BRKCC_F0);
	if (d)
		i_fsd(BRKCC_F0, BRKCC_T6, 0);
	else
		i_fsw(BRKCC_F0, BRKCC_T6, 0);

	if (prefix) {
		brkcc_i_mv(BRKCC_A0, BRKCC_T6);
	} else {
		mem_base(BRKCC_A0, BRKCC_S0, -n->ret_tmp->offset);
	}
}

static void gen_incdec(struct brkcc_node *n)
{
	struct brkcc_type *lty = brkcc_decay(n->lhs->ty);
	int delta = (int)n->val;
	int prefix = n->kind == BRKCC_ND_PREINC;

	if (n->lhs->kind == BRKCC_ND_MEMBER && n->lhs->bit_width > 0) {
		gen_addr(n->lhs);
		push_reg(BRKCC_A0);
		load_bitfield(n->lhs);
		brkcc_i_mv(BRKCC_T6, BRKCC_A0);
		brkcc_i_addi(BRKCC_A0, BRKCC_A0, delta);
		pop_reg(BRKCC_T1);
		store_bitfield(n->lhs);
		if (!prefix)
			brkcc_i_mv(BRKCC_A0, BRKCC_T6);
		return;
	}

	if (brkcc_is_complex(lty)) {
		gen_complex_incdec(n, lty);
		return;
	}
	if (brkcc_is_float(lty)) {
		bool d = lty->kind == BRKCC_TY_DOUBLE;

		gen_addr(n->lhs);
		push_reg(BRKCC_A0);
		load_value(n->lhs->ty);
		push_reg(BRKCC_A0);
		fp_from_int(BRKCC_F0, BRKCC_A0, d);
		if (d)
			fp_const(BRKCC_F1,
				 delta > 0 ? 0x3ff0000000000000UL :
					     0xbff0000000000000UL,
				 true);
		else
			fp_const(BRKCC_F1, delta > 0 ? 0x3f800000UL : 0xbf800000UL,
				 false);
		fp_r(d ? 0x01 : 0x00, BRKCC_F1, BRKCC_F0, 0, BRKCC_F0);
		fp_to_int(BRKCC_A0, BRKCC_F0, d);
		push_reg(BRKCC_A0);
		pop_reg(BRKCC_A1); /* new value */
		pop_reg(BRKCC_T0); /* old value */
		pop_reg(BRKCC_T1); /* address */
		brkcc_i_mv(BRKCC_A0, BRKCC_T1);
		store_value(n->lhs->ty);
		brkcc_i_mv(BRKCC_A0, prefix ? BRKCC_A1 : BRKCC_T0);
		cast_to(n->lhs->ty);
		return;
	}

	{
		int step = type_step(n->lhs->ty);

		gen_addr(n->lhs);
		push_reg(BRKCC_A0);
		load_value(n->lhs->ty);
		push_reg(BRKCC_A0);
		if (step != 1) {
			brkcc_i_li(BRKCC_T0, step * delta);
			brkcc_i_r(0, 0, BRKCC_A0, BRKCC_A0, BRKCC_T0);
		} else {
			brkcc_i_addi(BRKCC_A0, BRKCC_A0, delta);
		}
		push_reg(BRKCC_A0);
		pop_reg(BRKCC_A1); /* new value */
		pop_reg(BRKCC_T0); /* old value */
		pop_reg(BRKCC_T1); /* address */
		brkcc_i_mv(BRKCC_A0, BRKCC_T1);
		store_value(n->lhs->ty);
		brkcc_i_mv(BRKCC_A0, prefix ? BRKCC_A1 : BRKCC_T0);
		cast_to(n->lhs->ty);
	}
}

static void gen_float_const(struct brkcc_node *n)
{
	if (n->ty->kind == BRKCC_TY_FLOAT) {
		float f = (float)n->fval;
		unsigned int u = 0;

		memcpy(&u, &f, sizeof(u));
		brkcc_i_li(BRKCC_A0, (long)(unsigned long)u);
	} else {
		double d = n->fval;
		unsigned long u = 0;

		memcpy(&u, &d, sizeof(u));
		brkcc_i_li(BRKCC_A0, (long)u);
	}
}

static void gen_va_arg(struct brkcc_node *n)
{
	struct abi_value v;
	int align = n->ty->align > 8 ? n->ty->align : 8;
	int step = brkcc_align_to(n->ty->size > 8 ? n->ty->size : 8, align);
	bool mem;

	classify_value(n->ty, false, &v);
	mem = v.mem;
	if (mem) {
		align = 8;
		step = 8;
	}

	gen_addr(n->lhs);
	brkcc_i_mv(BRKCC_T2, BRKCC_A0);            /* address of the va_list object */
	brkcc_i_ld(BRKCC_T0, BRKCC_T2, 0);         /* current argument pointer */
	if (align > 8) {
		brkcc_i_addi(BRKCC_T1, BRKCC_T0, align - 1);
		brkcc_i_li(BRKCC_T6, -align);
		brkcc_i_r(0, 7, BRKCC_T0, BRKCC_T1, BRKCC_T6); /* and */
	}
	brkcc_i_addi(BRKCC_T1, BRKCC_T0, step);
	brkcc_i_sd(BRKCC_T1, BRKCC_T2, 0);         /* advance ap */
	if (mem) {
		brkcc_i_ld(BRKCC_A0, BRKCC_T0, 0);
		return;
	}
	if (brkcc_is_aggregate(n->ty)) {
		brkcc_i_mv(BRKCC_A0, BRKCC_T0);
		return;
	}
	brkcc_i_mv(BRKCC_A0, BRKCC_T0);
	load_value(n->ty);
}

static void gen_bswap(struct brkcc_node *n)
{
	int width = n->val;

	gen_expr(n->lhs);
	switch (width) {
	case 16:
		i_slli(BRKCC_T0, BRKCC_A0, 8);
		i_srli(BRKCC_T1, BRKCC_A0, 8);
		brkcc_i_r(0, 6, BRKCC_A0, BRKCC_T0, BRKCC_T1); /* or */
		brkcc_i_li(BRKCC_T0, 0xffff);
		brkcc_i_r(0, 7, BRKCC_A0, BRKCC_A0, BRKCC_T0); /* and */
		return;
	case 32:
		brkcc_i_li(BRKCC_T0, 0x00ff00ff);
		brkcc_i_r(0, 7, BRKCC_T1, BRKCC_A0, BRKCC_T0);
		i_slli(BRKCC_T1, BRKCC_T1, 8);
		i_srli(BRKCC_T2, BRKCC_A0, 8);
		brkcc_i_r(0, 7, BRKCC_T2, BRKCC_T2, BRKCC_T0);
		brkcc_i_r(0, 6, BRKCC_A0, BRKCC_T1, BRKCC_T2);
		brkcc_i_li(BRKCC_T0, 0xffff);
		brkcc_i_r(0, 7, BRKCC_T1, BRKCC_A0, BRKCC_T0);
		i_slli(BRKCC_T1, BRKCC_T1, 16);
		i_srli(BRKCC_T2, BRKCC_A0, 16);
		brkcc_i_r(0, 7, BRKCC_T2, BRKCC_T2, BRKCC_T0);
		brkcc_i_r(0, 6, BRKCC_A0, BRKCC_T1, BRKCC_T2);
		return;
	case 64:
		brkcc_i_li(BRKCC_T0, 0x00ff00ff00ff00ffL);
		brkcc_i_r(0, 7, BRKCC_T1, BRKCC_A0, BRKCC_T0);
		i_slli(BRKCC_T1, BRKCC_T1, 8);
		i_srli(BRKCC_T2, BRKCC_A0, 8);
		brkcc_i_r(0, 7, BRKCC_T2, BRKCC_T2, BRKCC_T0);
		brkcc_i_r(0, 6, BRKCC_A0, BRKCC_T1, BRKCC_T2);
		brkcc_i_li(BRKCC_T0, 0x0000ffff0000ffffL);
		brkcc_i_r(0, 7, BRKCC_T1, BRKCC_A0, BRKCC_T0);
		i_slli(BRKCC_T1, BRKCC_T1, 16);
		i_srli(BRKCC_T2, BRKCC_A0, 16);
		brkcc_i_r(0, 7, BRKCC_T2, BRKCC_T2, BRKCC_T0);
		brkcc_i_r(0, 6, BRKCC_A0, BRKCC_T1, BRKCC_T2);
		i_slli(BRKCC_T1, BRKCC_A0, 32);
		i_srli(BRKCC_T2, BRKCC_A0, 32);
		brkcc_i_r(0, 6, BRKCC_A0, BRKCC_T1, BRKCC_T2);
		return;
	default:
		brkcc_fatal("internal error: bad byte-swap width");
	}
}

static void gen_clz(struct brkcc_node *n)
{
	int loop = brkcc_new_label();
	int done = brkcc_new_label();
	bool wide = n->val == 64;

	gen_expr(n->lhs);
	brkcc_i_mv(BRKCC_T0, BRKCC_A0);
	brkcc_i_li(BRKCC_A0, 64);
	brkcc_jump_if_zero(BRKCC_T0, done);
	brkcc_i_li(BRKCC_A0, 0);
	brkcc_place_label(loop);
	brkcc_i_bf(4, BRKCC_T0, BRKCC_X0, 16); /* blt t0, x0, done */
	i_slli(BRKCC_T0, BRKCC_T0, 1);
	brkcc_i_addi(BRKCC_A0, BRKCC_A0, 1);
	brkcc_jump_to(loop);
	brkcc_place_label(done);
	if (!wide)
		brkcc_i_addi(BRKCC_A0, BRKCC_A0, -32);
}

static void gen_ctz(struct brkcc_node *n)
{
	int loop = brkcc_new_label();
	int done = brkcc_new_label();

	gen_expr(n->lhs);
	brkcc_i_mv(BRKCC_T0, BRKCC_A0);
	brkcc_i_li(BRKCC_A0, n->val);
	brkcc_jump_if_zero(BRKCC_T0, done);
	brkcc_i_li(BRKCC_A0, 0);
	brkcc_place_label(loop);
	i_slli(BRKCC_T1, BRKCC_T0, 63);
	i_srli(BRKCC_T1, BRKCC_T1, 63);
	brkcc_jump_if_nonzero(BRKCC_T1, done);
	i_srli(BRKCC_T0, BRKCC_T0, 1);
	brkcc_i_addi(BRKCC_A0, BRKCC_A0, 1);
	brkcc_jump_to(loop);
	brkcc_place_label(done);
}

static void gen_popcount(struct brkcc_node *n)
{
	int loop = brkcc_new_label();
	int done = brkcc_new_label();

	gen_expr(n->lhs);
	brkcc_i_mv(BRKCC_T0, BRKCC_A0);
	brkcc_i_li(BRKCC_A0, 0);
	brkcc_jump_if_zero(BRKCC_T0, done);
	brkcc_place_label(loop);
	brkcc_i_addi(BRKCC_A0, BRKCC_A0, 1);
	brkcc_i_addi(BRKCC_T1, BRKCC_T0, -1);
	brkcc_i_r(0, 7, BRKCC_T0, BRKCC_T0, BRKCC_T1); /* and */
	brkcc_jump_if_nonzero(BRKCC_T0, loop);
	brkcc_place_label(done);
}

static void gen_ovf(struct brkcc_node *n)
{
	struct brkcc_type *rt = n->aux_ty;
	bool uns = rt->is_unsigned;
	int bits = rt->size * 8;
	int op = (int)n->val;

	gen_expr(n->lhs);
	push_reg(BRKCC_A0);
	gen_expr(n->rhs);
	brkcc_i_mv(BRKCC_A1, BRKCC_A0);
	pop_reg(BRKCC_A0);

	if (op == 0) {
		brkcc_i_r(0, 0, BRKCC_T0, BRKCC_A0, BRKCC_A1); /* add */
		if (uns) {
			brkcc_i_r(0, 3, BRKCC_T1, BRKCC_T0, BRKCC_A0);
		} else {
			brkcc_i_r(0, 4, BRKCC_T2, BRKCC_A0, BRKCC_T0);
			brkcc_i_r(0, 4, BRKCC_T3, BRKCC_A1, BRKCC_T0);
			brkcc_i_r(0, 7, BRKCC_T2, BRKCC_T2, BRKCC_T3);
			i_srli(BRKCC_T1, BRKCC_T2, 63);
		}
	} else if (op == 1) {
		brkcc_i_r(0x20, 0, BRKCC_T0, BRKCC_A0, BRKCC_A1); /* sub */
		if (uns) {
			brkcc_i_r(0, 3, BRKCC_T1, BRKCC_A0, BRKCC_A1);
		} else {
			brkcc_i_r(0, 4, BRKCC_T2, BRKCC_A0, BRKCC_A1);
			brkcc_i_r(0, 4, BRKCC_T3, BRKCC_A0, BRKCC_T0);
			brkcc_i_r(0, 7, BRKCC_T2, BRKCC_T2, BRKCC_T3);
			i_srli(BRKCC_T1, BRKCC_T2, 63);
		}
	} else {
		brkcc_i_r(0x01, 0, BRKCC_T0, BRKCC_A0, BRKCC_A1); /* mul */
		if (uns) {
			brkcc_i_r(0x01, 3, BRKCC_T1, BRKCC_A0, BRKCC_A1);
			brkcc_i_snez(BRKCC_T1, BRKCC_T1);
		} else {
			brkcc_i_r(0x01, 1, BRKCC_T1, BRKCC_A0, BRKCC_A1);
			i_srai(BRKCC_T2, BRKCC_T0, 63);
			brkcc_i_r(0, 4, BRKCC_T1, BRKCC_T1, BRKCC_T2);
			brkcc_i_snez(BRKCC_T1, BRKCC_T1);
		}
	}
	if (bits < 64) {
		i_slli(BRKCC_T2, BRKCC_T0, 64 - bits);
		if (uns)
			i_srli(BRKCC_T2, BRKCC_T2, 64 - bits);
		else
			i_srai(BRKCC_T2, BRKCC_T2, 64 - bits);
		brkcc_i_r(0, 4, BRKCC_T2, BRKCC_T2, BRKCC_T0);
		brkcc_i_snez(BRKCC_T2, BRKCC_T2);
		brkcc_i_r(0, 6, BRKCC_T1, BRKCC_T1, BRKCC_T2);
	}
	if (n->cond) {
		push_reg(BRKCC_T0);
		push_reg(BRKCC_T1);
		gen_expr(n->cond);
		pop_reg(BRKCC_T1);
		pop_reg(BRKCC_T0);
		store_word_size(BRKCC_T0, BRKCC_A0, 0, rt->size);
	}
	brkcc_i_mv(BRKCC_A0, BRKCC_T1);
}

static bool complex_double(struct brkcc_type *ty)
{
	return ty->base->kind == BRKCC_TY_DOUBLE;
}

/* Base address in reg; load the real and imaginary parts into f0/f1. */
static void complex_load(struct brkcc_type *ty, int reg)
{
	if (complex_double(ty)) {
		i_fld(BRKCC_F0, reg, 0);
		i_fld(BRKCC_F1, reg, ty->base->size);
	} else {
		i_flw(BRKCC_F0, reg, 0);
		i_flw(BRKCC_F1, reg, ty->base->size);
	}
}

static void complex_store_at(struct brkcc_type *ty, int reg, int fre, int fim)
{
	if (complex_double(ty)) {
		i_fsd(fre, reg, 0);
		i_fsd(fim, reg, ty->base->size);
	} else {
		i_fsw(fre, reg, 0);
		i_fsw(fim, reg, ty->base->size);
	}
}

static void complex_store_tmp(struct brkcc_node *n, struct brkcc_type *ty,
			      int fre, int fim)
{
	if (!n->ret_tmp)
		brkcc_fatal("internal error: missing complex temporary for node %d", n->kind);
	mem_base(BRKCC_T0, BRKCC_S0, -n->ret_tmp->offset);
	complex_store_at(ty, BRKCC_T0, fre, fim);
}

static void complex_load_tmp(struct brkcc_node *n, struct brkcc_type *ty)
{
	if (!n->ret_tmp)
		brkcc_fatal("internal error: missing complex temporary for node %d", n->kind);
	mem_base(BRKCC_T0, BRKCC_S0, -n->ret_tmp->offset);
	if (complex_double(ty)) {
		i_fld(BRKCC_F2, BRKCC_T0, 0);
		i_fld(BRKCC_F3, BRKCC_T0, ty->base->size);
	} else {
		i_flw(BRKCC_F2, BRKCC_T0, 0);
		i_flw(BRKCC_F3, BRKCC_T0, ty->base->size);
	}
}

static void complex_result(struct brkcc_node *n)
{
	if (!n->ret_tmp)
		brkcc_fatal("internal error: missing complex temporary for node %d", n->kind);
	mem_base(BRKCC_A0, BRKCC_S0, -n->ret_tmp->offset);
}

static unsigned long fp_bits(double v, bool d)
{
	if (d) {
		unsigned long u;

		memcpy(&u, &v, sizeof(u));
		return u;
	}
	{
		float f = (float)v;
		unsigned int u;

		memcpy(&u, &f, sizeof(u));
		return u;
	}
}

static void gen_complex_const(struct brkcc_node *n)
{
	bool d = complex_double(n->ty);

	fp_const(BRKCC_F0, fp_bits(n->fval, d), d);
	fp_const(BRKCC_F1, fp_bits(n->fval_im, d), d);
	complex_store_tmp(n, n->ty, BRKCC_F0, BRKCC_F1);
	complex_result(n);
}

/* Negate or conjugate a complex value. */
static void gen_complex_unary(struct brkcc_node *n, bool conjugate)
{
	struct brkcc_type *ty = n->ty;
	bool d = complex_double(ty);

	gen_expr(n->lhs);
	complex_load(ty, BRKCC_A0);
	if (!conjugate)
		fp_r(d ? 0x11 : 0x10, BRKCC_F0, BRKCC_F0, 1, BRKCC_F0);
	fp_r(d ? 0x11 : 0x10, BRKCC_F1, BRKCC_F1, 1, BRKCC_F1);
	complex_store_tmp(n, ty, BRKCC_F0, BRKCC_F1);
	complex_result(n);
}

static void gen_complex_bin(struct brkcc_node *n)
{
	struct brkcc_type *ty = n->ty;
	bool d = complex_double(ty);
	int add = d ? 0x01 : 0x00;
	int sub = d ? 0x05 : 0x04;
	int mul = d ? 0x09 : 0x08;
	int div = d ? 0x0d : 0x0c;
	int copy = d ? 0x11 : 0x10;

	/* Evaluate the right side first and park it in the result object. */
	gen_expr(n->rhs);
	complex_load(ty, BRKCC_A0);
	complex_store_tmp(n, ty, BRKCC_F0, BRKCC_F1);

	gen_expr(n->lhs);
	complex_load(ty, BRKCC_A0);
	complex_load_tmp(n, ty);

	switch (n->kind) {
	case BRKCC_ND_ADD:
		fp_r(add, BRKCC_F2, BRKCC_F0, 0, BRKCC_F4);
		fp_r(add, BRKCC_F3, BRKCC_F1, 0, BRKCC_F5);
		break;
	case BRKCC_ND_SUB:
		fp_r(sub, BRKCC_F2, BRKCC_F0, 0, BRKCC_F4);
		fp_r(sub, BRKCC_F3, BRKCC_F1, 0, BRKCC_F5);
		break;
	case BRKCC_ND_MUL:
		fp_r(mul, BRKCC_F2, BRKCC_F0, 0, BRKCC_F4); /* re*re */
		fp_r(mul, BRKCC_F3, BRKCC_F1, 0, BRKCC_F5); /* im*im */
		fp_r(sub, BRKCC_F5, BRKCC_F4, 0, BRKCC_F4); /* re */
		fp_r(mul, BRKCC_F3, BRKCC_F0, 0, BRKCC_F5); /* re*im */
		fp_r(mul, BRKCC_F2, BRKCC_F1, 0, BRKCC_F6); /* im*re */
		fp_r(add, BRKCC_F6, BRKCC_F5, 0, BRKCC_F5); /* im */
		break;
	case BRKCC_ND_DIV:
		fp_r(mul, BRKCC_F2, BRKCC_F2, 0, BRKCC_F4); /* cr*cr */
		fp_r(mul, BRKCC_F3, BRKCC_F3, 0, BRKCC_F5); /* ci*ci */
		fp_r(add, BRKCC_F5, BRKCC_F4, 0, BRKCC_F4); /* denom */
		fp_r(mul, BRKCC_F2, BRKCC_F0, 0, BRKCC_F5); /* ar*cr */
		fp_r(mul, BRKCC_F3, BRKCC_F1, 0, BRKCC_F6); /* ai*ci */
		fp_r(add, BRKCC_F6, BRKCC_F5, 0, BRKCC_F5); /* num re */
		fp_r(mul, BRKCC_F2, BRKCC_F1, 0, BRKCC_F6); /* ai*cr */
		fp_r(mul, BRKCC_F3, BRKCC_F0, 0, BRKCC_F7); /* ar*ci */
		fp_r(sub, BRKCC_F7, BRKCC_F6, 0, BRKCC_F6); /* num im */
		fp_r(div, BRKCC_F4, BRKCC_F5, 0, BRKCC_F7); /* re */
		fp_r(div, BRKCC_F4, BRKCC_F6, 0, BRKCC_F6); /* im */
		fp_r(copy, BRKCC_F7, BRKCC_F7, 0, BRKCC_F4);
		fp_r(copy, BRKCC_F6, BRKCC_F6, 0, BRKCC_F5);
		break;
	default:
		brkcc_fatal("invalid complex binary operator");
	}

	complex_store_tmp(n, ty, BRKCC_F4, BRKCC_F5);
	complex_result(n);
}

static void gen_complex_cmp(struct brkcc_node *n)
{
	struct brkcc_type *ty = brkcc_decay(n->lhs->ty);
	bool d = complex_double(ty);

	gen_expr(n->rhs);
	complex_load(ty, BRKCC_A0);
	complex_store_tmp(n, ty, BRKCC_F0, BRKCC_F1);

	gen_expr(n->lhs);
	complex_load(ty, BRKCC_A0);
	complex_load_tmp(n, ty);

	fp_r(d ? 0x51 : 0x50, BRKCC_F2, BRKCC_F0, 2, BRKCC_A0); /* feq re */
	fp_r(d ? 0x51 : 0x50, BRKCC_F3, BRKCC_F1, 2, BRKCC_A1); /* feq im */
	brkcc_i_r(0, 7, BRKCC_A0, BRKCC_A0, BRKCC_A1); /* and */
	if (n->kind == BRKCC_ND_NE)
		brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 4, BRKCC_A0, 1));
}

static void complex_convert_parts(struct brkcc_type *from,
				  struct brkcc_type *to)
{
	bool from_d = complex_double(from);
	bool to_d = complex_double(to);

	if (from_d == to_d)
		return;
	if (to_d) {
		fp_r(0x21, 0, BRKCC_F0, 0, BRKCC_F0); /* fcvt.d.s */
		fp_r(0x21, 0, BRKCC_F1, 0, BRKCC_F1);
	} else {
		fp_r(0x20, 1, BRKCC_F0, 0, BRKCC_F0); /* fcvt.s.d */
		fp_r(0x20, 1, BRKCC_F1, 0, BRKCC_F1);
	}
}

static void gen_complex_cast(struct brkcc_node *n)
{
	struct brkcc_type *from = brkcc_decay(n->lhs->ty);
	struct brkcc_type *to = n->ty;

	if (to->kind == BRKCC_TY_VOID) {
		gen_expr(n->lhs);
		return;
	}
	if (to->is_complex) {
		bool d = complex_double(to);

		if (from->is_complex) {
			gen_expr(n->lhs);
			complex_load(from, BRKCC_A0);
			complex_convert_parts(from, to);
		} else {
			gen_expr(n->lhs);
			cast_convert(from, to->base);
			fp_from_int(BRKCC_F0, BRKCC_A0, d);
			fp_const(BRKCC_F1, 0, d);
		}
		complex_store_tmp(n, to, BRKCC_F0, BRKCC_F1);
		complex_result(n);
		return;
	}
	if (!from->is_complex) {
		gen_expr(n->lhs);
		cast_convert(from, to);
		return;
	}
	gen_expr(n->lhs);
	if (complex_double(from))
		i_fld(BRKCC_F0, BRKCC_A0, 0);
	else
		i_flw(BRKCC_F0, BRKCC_A0, 0);
	fp_to_int(BRKCC_A0, BRKCC_F0, complex_double(from));
	cast_convert(from->base, to);
}

static void gen_bin(struct brkcc_node *n);

static void gen_expr(struct brkcc_node *n)
{
	switch (n->kind) {
	case BRKCC_ND_NULL:
		return;
	case BRKCC_ND_NUM:
		brkcc_i_li(BRKCC_A0, n->val);
		return;
	case BRKCC_ND_FLOAT:
		gen_float_const(n);
		return;
	case BRKCC_ND_FABS: {
		bool d = n->ty->kind == BRKCC_TY_DOUBLE;

		gen_expr(n->lhs);
		fp_from_int(BRKCC_F0, BRKCC_A0, d);
		fp_r(d ? 0x11 : 0x10, BRKCC_F0, BRKCC_F0, 2,
		     BRKCC_F0); /* fsgnjx */
		fp_to_int(BRKCC_A0, BRKCC_F0, d);
		return;
	}
	case BRKCC_ND_COPYSIGN: {
		bool d = n->ty->kind == BRKCC_TY_DOUBLE;

		gen_expr(n->lhs);
		push_reg(BRKCC_A0);
		gen_expr(n->rhs);
		brkcc_i_mv(BRKCC_A1, BRKCC_A0);
		pop_reg(BRKCC_A0);
		fp_from_int(BRKCC_F0, BRKCC_A0, d);
		fp_from_int(BRKCC_F1, BRKCC_A1, d);
		fp_r(d ? 0x11 : 0x10, BRKCC_F1, BRKCC_F0, 0,
		     BRKCC_F0); /* fsgnj */
		fp_to_int(BRKCC_A0, BRKCC_F0, d);
		return;
	}
	case BRKCC_ND_FFS: {
		int loop = brkcc_new_label();
		int done = brkcc_new_label();

		gen_expr(n->lhs);
		brkcc_i_mv(BRKCC_T0, BRKCC_A0);
		brkcc_i_li(BRKCC_A0, 0);
		brkcc_jump_if_zero(BRKCC_T0, done);
		brkcc_i_li(BRKCC_A0, 1);
		brkcc_place_label(loop);
		i_slli(BRKCC_T1, BRKCC_T0, 63);
		i_srli(BRKCC_T1, BRKCC_T1, 63);
		brkcc_jump_if_nonzero(BRKCC_T1, done);
		i_srli(BRKCC_T0, BRKCC_T0, 1);
		brkcc_i_addi(BRKCC_A0, BRKCC_A0, 1);
		brkcc_jump_to(loop);
		brkcc_place_label(done);
		return;
	}
	case BRKCC_ND_ABS:
		gen_expr(n->lhs);
		i_srai(BRKCC_T0, BRKCC_A0, 63);
		brkcc_i_r(0, 4, BRKCC_A0, BRKCC_A0, BRKCC_T0); /* xor */
		brkcc_i_r(0x20, 0, BRKCC_A0, BRKCC_A0, BRKCC_T0); /* sub */
		cast_to(n->ty);
		return;
	case BRKCC_ND_PARITY:
		gen_popcount(n);
		brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 7, BRKCC_A0, 1));
		return;
	case BRKCC_ND_TRAP:
		brkcc_emit32(0x00100073); /* ebreak */
		return;
	case BRKCC_ND_OVF:
		gen_ovf(n);
		return;
	case BRKCC_ND_COMPLEX_CONST:
		gen_complex_const(n);
		return;
	case BRKCC_ND_COMPLEX_MAKE: {
		bool d = complex_double(n->ty);

		if (!n->ret_tmp)
			brkcc_fatal("internal error: missing complex temporary for node %d", n->kind);
		gen_expr(n->rhs);
		fp_from_int(BRKCC_F1, BRKCC_A0, d);
		mem_base(BRKCC_T0, BRKCC_S0, -n->ret_tmp->offset);
		if (d)
			i_fsd(BRKCC_F1, BRKCC_T0, n->ty->base->size);
		else
			i_fsw(BRKCC_F1, BRKCC_T0, n->ty->base->size);
		gen_expr(n->lhs);
		fp_from_int(BRKCC_F0, BRKCC_A0, d);
		mem_base(BRKCC_T0, BRKCC_S0, -n->ret_tmp->offset);
		if (d)
			i_fsd(BRKCC_F0, BRKCC_T0, 0);
		else
			i_fsw(BRKCC_F0, BRKCC_T0, 0);
		complex_result(n);
		return;
	}
	case BRKCC_ND_STR:
		emit_sym_addr(BRKCC_A0, n->sym, 0);
		return;
	case BRKCC_ND_VAR:
		if (n->var->is_function) {
			emit_sym_addr(BRKCC_A0, n->var->sym, 0);
			return;
		}
		gen_addr(n);
		load_value(n->ty);
		return;
	case BRKCC_ND_DEREF:
		gen_expr(n->lhs);
		load_value(n->ty);
		return;
	case BRKCC_ND_MEMBER:
		gen_addr(n);
		if (n->bit_width > 0)
			load_bitfield(n);
		else
			load_value(n->ty);
		return;
	case BRKCC_ND_ADDR:
		gen_addr(n->lhs);
		return;
	case BRKCC_ND_ASSIGN:
		if (brkcc_is_aggregate(n->lhs->ty)) {
			gen_addr(n->lhs);
			push_reg(BRKCC_A0);
			gen_expr(n->rhs);
			brkcc_i_mv(BRKCC_A1, BRKCC_A0);
			pop_reg(BRKCC_A0);
			brkcc_i_li(BRKCC_A2, n->lhs->ty->size);
			if (!memcpy_sym)
				brkcc_fatal("internal error: missing memcpy runtime reference");
			emit_call(memcpy_sym);
			return;
		}
		if (n->lhs->kind == BRKCC_ND_MEMBER && n->lhs->bit_width > 0) {
			gen_addr(n->lhs);
			push_reg(BRKCC_A0);
			gen_expr(n->rhs);
			cast_convert(n->rhs->ty, n->lhs->ty);
			pop_reg(BRKCC_T1);
			store_bitfield(n->lhs);
			return;
		}
		gen_addr(n->lhs);
		push_reg(BRKCC_A0);
		gen_expr(n->rhs);
		cast_convert(n->rhs->ty, n->lhs->ty);
		brkcc_i_mv(BRKCC_A1, BRKCC_A0);
		pop_reg(BRKCC_A0);
		store_value(n->lhs->ty);
		brkcc_i_mv(BRKCC_A0, BRKCC_A1);
		cast_to(n->lhs->ty);
		return;
	case BRKCC_ND_OPASSIGN:
		gen_opassign(n);
		return;
	case BRKCC_ND_PREINC:
	case BRKCC_ND_POSTINC:
		gen_incdec(n);
		return;
	case BRKCC_ND_CAST:
		if (brkcc_is_complex(n->lhs->ty) || brkcc_is_complex(n->ty)) {
			gen_complex_cast(n);
			return;
		}
		gen_expr(n->lhs);
		cast_convert(n->lhs->ty, n->ty);
		return;
	case BRKCC_ND_SIZEOF_VLA:
		gen_expr(n->cond);
		brkcc_i_li(BRKCC_T0, n->val);
		brkcc_i_r(1, 0, BRKCC_A0, BRKCC_A0, BRKCC_T0);
		return;
	case BRKCC_ND_VA_ARG:
		gen_va_arg(n);
		return;
	case BRKCC_ND_BSWAP:
		gen_bswap(n);
		return;
	case BRKCC_ND_CLZ:
		gen_clz(n);
		return;
	case BRKCC_ND_CTZ:
		gen_ctz(n);
		return;
	case BRKCC_ND_POPCOUNT:
		gen_popcount(n);
		return;
	case BRKCC_ND_COMMA:
		gen_expr(n->lhs);
		gen_expr(n->rhs);
		return;
	case BRKCC_ND_STMT_EXPR:
		gen_stmt(n->body);
		if (n->lhs)
			gen_expr(n->lhs);
		return;
	case BRKCC_ND_LABEL_ADDR: {
		struct brkcc_sym *s = clabel_addr_sym(n->label_name);

		brkcc_i_pcrel_la(BRKCC_A0, s, 0);
		return;
	}
	case BRKCC_ND_COMPOUND:
		gen_addr(n);
		load_value(n->ty);
		return;
	case BRKCC_ND_COND: {
		int lelse = brkcc_new_label();
		int lend = brkcc_new_label();

		gen_cond_expr(n->cond);
		brkcc_jump_if_zero(BRKCC_A0, lelse);
		gen_expr(n->then);
		brkcc_jump_to(lend);
		brkcc_place_label(lelse);
		gen_expr(n->els);
		brkcc_place_label(lend);
		return;
	}
	case BRKCC_ND_LOGAND: {
		int lfalse = brkcc_new_label();
		int lend = brkcc_new_label();

		gen_cond_expr(n->lhs);
		brkcc_jump_if_zero(BRKCC_A0, lfalse);
		gen_cond_expr(n->rhs);
		brkcc_jump_if_zero(BRKCC_A0, lfalse);
		brkcc_i_li(BRKCC_A0, 1);
		brkcc_jump_to(lend);
		brkcc_place_label(lfalse);
		brkcc_i_li(BRKCC_A0, 0);
		brkcc_place_label(lend);
		return;
	}
	case BRKCC_ND_LOGOR: {
		int ltrue = brkcc_new_label();
		int lend = brkcc_new_label();

		gen_cond_expr(n->lhs);
		brkcc_jump_if_nonzero(BRKCC_A0, ltrue);
		gen_cond_expr(n->rhs);
		brkcc_jump_if_nonzero(BRKCC_A0, ltrue);
		brkcc_i_li(BRKCC_A0, 0);
		brkcc_jump_to(lend);
		brkcc_place_label(ltrue);
		brkcc_i_li(BRKCC_A0, 1);
		brkcc_place_label(lend);
		return;
	}
	case BRKCC_ND_NEG:
		if (n->ty && brkcc_is_complex(n->ty)) {
			gen_complex_unary(n, false);
			return;
		}
		gen_expr(n->lhs);
		if (n->ty && brkcc_is_float(brkcc_decay(n->ty))) {
			bool d = brkcc_decay(n->ty)->kind == BRKCC_TY_DOUBLE;

			fp_from_int(BRKCC_F0, BRKCC_A0, d);
			fp_r(d ? 0x11 : 0x10, BRKCC_F0, BRKCC_F0, 1, BRKCC_F0); /* fsgnjn */
			fp_to_int(BRKCC_A0, BRKCC_F0, d);
			return;
		}
		brkcc_i_r(0x20, 0, BRKCC_A0, BRKCC_X0, BRKCC_A0);
		cast_to(n->ty);
		return;
	case BRKCC_ND_NOT:
		gen_cond_expr(n->lhs);
		/* Logical not must normalize any nonzero scalar to zero. */
		brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 3, BRKCC_A0, 1)); /* sltiu */
		return;
	case BRKCC_ND_BITNOT:
		if (n->ty && brkcc_is_complex(n->ty)) {
			gen_complex_unary(n, true);
			return;
		}
		if (n->ty && brkcc_is_float(brkcc_decay(n->ty)))
			brkcc_fatal("invalid bitwise negation of a floating-point value");
		gen_expr(n->lhs);
		brkcc_emit32(brkcc_enc_i(0x13, BRKCC_A0, 4, BRKCC_A0, -1)); /* xori */
		return;
	case BRKCC_ND_ADD:
	case BRKCC_ND_SUB:
	case BRKCC_ND_MUL:
	case BRKCC_ND_DIV:
	case BRKCC_ND_MOD:
	case BRKCC_ND_BITAND:
	case BRKCC_ND_BITOR:
	case BRKCC_ND_BITXOR:
	case BRKCC_ND_SHL:
	case BRKCC_ND_SHR:
	case BRKCC_ND_EQ:
	case BRKCC_ND_NE:
	case BRKCC_ND_LT:
	case BRKCC_ND_LE:
	case BRKCC_ND_GT:
	case BRKCC_ND_GE:
		gen_bin(n);
		return;
	case BRKCC_ND_CALL:
		gen_call(n);
		return;
	default:
		brkcc_fatal("internal error: bad expression node");
	}
}

static void gen_epilogue(void)
{
	/* s0 = old_sp - 64; the caller's stack starts at s0 + 64. */
	brkcc_i_addi(BRKCC_SP, BRKCC_S0, 64);
	brkcc_i_ld(BRKCC_RA, BRKCC_S0, -8);
	brkcc_i_ld(BRKCC_S1, BRKCC_S0, -24);
	brkcc_i_ld(BRKCC_S0, BRKCC_S0, -16);
	brkcc_i_ret();
}

static void gen_default_return(struct brkcc_obj *fn)
{
	struct brkcc_type *rt = fn->ty->base;

	if (brkcc_is_aggregate(rt)) {
		struct abi_value rv;

		classify_value(rt, true, &rv);
		if (rv.mem) {
			if (!fn->ret_ptr)
				brkcc_fatal("internal error: missing aggregate-return pointer");
			brkcc_i_addi(BRKCC_T0, BRKCC_S0, -fn->ret_ptr->offset);
			brkcc_i_ld(BRKCC_A0, BRKCC_T0, 0);
		} else {
			int ir = 0;
			int fr = 0;
			int stk = 0;
			int rs = 0;
			int i;

			abi_assign(&rv, &ir, &fr, &stk, &rs);
			for (i = 0; i < rv.nwords; i++) {
				if (rv.w[i].stack)
					continue;
				if (rv.cls.word[i].fp)
					fp_const(10 + rv.w[i].reg, 0,
						 rv.cls.word[i].size == 8);
				else
					brkcc_i_li(BRKCC_A0 + rv.w[i].reg, 0);
			}
		}
	} else if (rt->kind == BRKCC_TY_FLOAT || rt->kind == BRKCC_TY_DOUBLE) {
		brkcc_i_li(BRKCC_A0, 0);
		fp_from_int(10, BRKCC_A0, rt->kind == BRKCC_TY_DOUBLE);
	} else {
		brkcc_i_li(BRKCC_A0, 0);
	}
	gen_epilogue();
}

static void gen_return(struct brkcc_node *n)
{
	struct brkcc_type *rt = gen_fn->ty->base;

	if (n->lhs && brkcc_is_aggregate(rt)) {
		struct abi_value rv;
		int i;

		classify_value(rt, true, &rv);
		if (rv.mem) {
			if (!gen_fn->ret_ptr)
				brkcc_fatal("internal error: missing aggregate-return pointer");
			if (!memcpy_sym)
				brkcc_fatal("internal error: missing memcpy runtime reference");
			gen_expr(n->lhs);
			brkcc_i_mv(BRKCC_A1, BRKCC_A0);
			brkcc_i_addi(BRKCC_T0, BRKCC_S0, -gen_fn->ret_ptr->offset);
			brkcc_i_ld(BRKCC_A0, BRKCC_T0, 0); /* hidden result pointer */
			brkcc_i_li(BRKCC_A2, rt->size);
			emit_call(memcpy_sym);
			brkcc_i_addi(BRKCC_T0, BRKCC_S0, -gen_fn->ret_ptr->offset);
			brkcc_i_ld(BRKCC_A0, BRKCC_T0, 0);
			gen_epilogue();
			return;
		}
		gen_expr(n->lhs); /* source address in a0 */
		brkcc_i_mv(BRKCC_T0, BRKCC_A0);
		{
			int ir = 0;
			int fr = 0;
			int stk = 0;
			int rs = 0;

			abi_assign(&rv, &ir, &fr, &stk, &rs);
		}
		for (i = 0; i < rv.nwords; i++) {
			struct abi_word *w = &rv.cls.word[i];

			if (rv.w[i].stack)
				brkcc_fatal("internal error: aggregate return spilled");
			if (w->fp)
				load_fp_size(10 + rv.w[i].reg, BRKCC_T0, w->offset,
					     w->size);
			else
				load_word_size(BRKCC_A0 + rv.w[i].reg, BRKCC_T0, w->offset,
					       w->size);
		}
		gen_epilogue();
		return;
	}
	if (n->lhs) {
		gen_expr(n->lhs);
		if (rt->kind == BRKCC_TY_FLOAT || rt->kind == BRKCC_TY_DOUBLE) {
			fp_from_int(10, BRKCC_A0, rt->kind == BRKCC_TY_DOUBLE);
		} else if (rt->kind == BRKCC_TY_VOID) {
			brkcc_i_li(BRKCC_A0, 0);
		} else {
			cast_convert(n->lhs->ty, rt);
		}
	} else {
		gen_default_return(gen_fn);
		return;
	}
	gen_epilogue();
}

static void gen_stmt(struct brkcc_node *n)
{
	if (!n)
		return;
	switch (n->kind) {
	case BRKCC_ND_NULL:
		return;
	case BRKCC_ND_VLA_ALLOC:
		gen_expr(n->cond);
		brkcc_i_li(BRKCC_T0, n->val);
		brkcc_i_r(1, 0, BRKCC_A0, BRKCC_A0, BRKCC_T0);
		brkcc_i_addi(BRKCC_A0, BRKCC_A0, 15);
		brkcc_i_li(BRKCC_T0, -16);
		brkcc_i_r(0, 7, BRKCC_A0, BRKCC_A0, BRKCC_T0);
		brkcc_i_r(0x20, 0, BRKCC_SP, BRKCC_SP, BRKCC_A0);
		brkcc_i_sd(BRKCC_SP, BRKCC_S0, -n->var->offset);
		return;
	case BRKCC_ND_MEMZERO:
		gen_addr(n->lhs);
		brkcc_i_li(BRKCC_A1, 0);
		brkcc_i_li(BRKCC_A2, n->val);
		emit_call(memset_sym);
		return;
	case BRKCC_ND_BLOCK:
		for (struct brkcc_node *s = n->body; s; s = s->next)
			gen_stmt(s);
		return;
	case BRKCC_ND_EXPR_STMT:
		gen_expr(n->lhs);
		return;
	case BRKCC_ND_RETURN:
		gen_return(n);
		return;
	case BRKCC_ND_IF: {
		int lelse = brkcc_new_label();
		int lend = brkcc_new_label();

		gen_cond_expr(n->cond);
		brkcc_jump_if_zero(BRKCC_A0, lelse);
		gen_stmt(n->then);
		if (n->els) {
			brkcc_jump_to(lend);
			brkcc_place_label(lelse);
			gen_stmt(n->els);
			brkcc_place_label(lend);
		} else {
			brkcc_place_label(lelse);
		}
		return;
	}
	case BRKCC_ND_WHILE: {
		int lbegin = brkcc_new_label();
		int lend = brkcc_new_label();
		int old_break = cur_break;
		int old_cont = cur_cont;

		cur_break = lend;
		cur_cont = lbegin;
		brkcc_place_label(lbegin);
		gen_cond_expr(n->cond);
		brkcc_jump_if_zero(BRKCC_A0, lend);
		gen_stmt(n->body);
		brkcc_jump_to(lbegin);
		brkcc_place_label(lend);
		cur_break = old_break;
		cur_cont = old_cont;
		return;
	}
	case BRKCC_ND_FOR: {
		int lbegin = brkcc_new_label();
		int lcont = brkcc_new_label();
		int lend = brkcc_new_label();
		int old_break = cur_break;
		int old_cont = cur_cont;

		cur_break = lend;
		cur_cont = lcont;
		gen_stmt(n->init);
		brkcc_place_label(lbegin);
		if (n->cond) {
			gen_cond_expr(n->cond);
			brkcc_jump_if_zero(BRKCC_A0, lend);
		}
		gen_stmt(n->body);
		brkcc_place_label(lcont);
		if (n->inc)
			gen_expr(n->inc);
		brkcc_jump_to(lbegin);
		brkcc_place_label(lend);
		cur_break = old_break;
		cur_cont = old_cont;
		return;
	}
	case BRKCC_ND_DO: {
		int lbegin = brkcc_new_label();
		int lcont = brkcc_new_label();
		int lend = brkcc_new_label();
		int old_break = cur_break;
		int old_cont = cur_cont;

		cur_break = lend;
		cur_cont = lcont;
		brkcc_place_label(lbegin);
		gen_stmt(n->body);
		brkcc_place_label(lcont);
		gen_cond_expr(n->cond);
		brkcc_jump_if_nonzero(BRKCC_A0, lbegin);
		brkcc_place_label(lend);
		cur_break = old_break;
		cur_cont = old_cont;
		return;
	}
	case BRKCC_ND_BREAK:
		if (cur_break < 0)
			brkcc_fatal("break outside loop");
		brkcc_jump_to(cur_break);
		return;
	case BRKCC_ND_CONTINUE:
		if (cur_cont < 0)
			brkcc_fatal("continue outside loop");
		brkcc_jump_to(cur_cont);
		return;
	case BRKCC_ND_SWITCH: {
		int lend = brkcc_new_label();
		int old_break = cur_break;
		struct brkcc_case_entry *e;
		struct brkcc_case_entry *def = NULL;

		gen_expr(n->cond);
		brkcc_i_mv(BRKCC_A1, BRKCC_A0);
		for (e = n->cases; e; e = e->next) {
			int lt = (brkcc_decay(n->cond->ty)->is_unsigned ||
				  n->case_unsigned) ? 6 : 4;

			if (e->is_default) {
				def = e;
				continue;
			}
			brkcc_i_li(BRKCC_T0, e->val);
			if (e->val_hi != e->val) {
				brkcc_i_li(BRKCC_T1, e->val_hi);
				/* if (v < lo || hi < v) skip the jump */
				brkcc_i_bf(lt, BRKCC_A1, BRKCC_T0, 12);
				brkcc_i_bf(lt, BRKCC_T1, BRKCC_A1, 8);
			} else {
				brkcc_i_bf(1, BRKCC_A1, BRKCC_T0,
					   8); /* bne a1, t0, +8 */
			}
			brkcc_add_fixup(e->node->case_label);
		}
		if (def)
			brkcc_add_fixup(def->node->case_label);
		else
			brkcc_jump_to(lend);
		cur_break = lend;
		gen_stmt(n->body);
		brkcc_place_label(lend);
		cur_break = old_break;
		return;
	}
	case BRKCC_ND_CASE:
		brkcc_place_label(n->case_label);
		gen_stmt(n->body);
		return;
	case BRKCC_ND_DEFAULT:
		brkcc_place_label(n->case_label);
		gen_stmt(n->body);
		return;
	case BRKCC_ND_GOTO:
		brkcc_jump_to(clabel_get(n->label_name));
		return;
	case BRKCC_ND_GOTO_EXPR:
		gen_expr(n->cond);
		brkcc_emit32(brkcc_enc_i(0x67, BRKCC_X0, 0, BRKCC_A0, 0));
		return;
	case BRKCC_ND_LABEL: {
		struct clabel *l = clabel_find(n->label_name);
		int id = clabel_get(n->label_name);

		if (brkcc_label_pos[id] >= 0)
			brkcc_fatal("duplicate label '%s'", n->label_name);
		brkcc_place_label(id);
		if (l && l->addr_sym) {
			l->addr_sym->offset = brkcc_code.len;
			l->addr_sym->defined = true;
		}
		{
			struct brkcc_sym *ls = brkcc_label_sym(
				gen_fn ? gen_fn->name : "", n->label_name,
				false);

			if (ls) {
				ls->offset = brkcc_code.len;
				ls->defined = true;
			}
		}
		gen_stmt(n->body);
		return;
	}
	default:
		brkcc_fatal("internal error: bad statement node %d", n->kind);
	}
}

/* ------------------------------------------------------------------ */
/* function and runtime emission                                       */
/* ------------------------------------------------------------------ */

static void emit_prologue(struct brkcc_obj *fn)
{
	struct abi_value *pv;
	bool *copy;
	struct abi_value rv;
	bool hidden = false;
	int ir = 0;
	int fr = 0;
	int stk = 0;
	int rs = 0;
	int f;
	int i;
	int j;

	memset(&rv, 0, sizeof(rv));
	if (brkcc_is_aggregate(fn->ty->base)) {
		classify_value(fn->ty->base, true, &rv);
		hidden = rv.mem;
	}
	f = brkcc_align_to(fn->frame_size + 64, 16);
	if (f < 96)
		f = 96;

	/* Preserve the caller's s0 before s0 becomes the new frame pointer. */
	brkcc_i_mv(BRKCC_T0, BRKCC_S0);
	brkcc_i_addi(BRKCC_SP, BRKCC_SP, -f);
	brkcc_i_addi(BRKCC_S0, BRKCC_SP, f - 64);
	brkcc_i_sd(BRKCC_RA, BRKCC_S0, -8);
	brkcc_i_sd(BRKCC_T0, BRKCC_S0, -16);
	brkcc_i_sd(BRKCC_S1, BRKCC_S0, -24);

	/*
	 * The 64 bytes at s0+0..s0+63 are the va_list register save area.
	 * The caller's stack arguments start at s0+64 (the old sp).
	 */
	if (fn->ty->variadic) {
		for (i = 0; i < 8; i++)
			brkcc_i_sd(BRKCC_A0 + i, BRKCC_S0, i * 8);
	}

	pv = brkcc_xcalloc((size_t)(fn->ty->nparams > 0 ? fn->ty->nparams : 1),
		     sizeof(*pv));
	copy = brkcc_xcalloc((size_t)(fn->ty->nparams > 0 ? fn->ty->nparams : 1),
		       sizeof(*copy));

	if (hidden) {
		if (!fn->ret_ptr)
			brkcc_fatal("internal error: missing aggregate-return pointer");
		brkcc_i_addi(BRKCC_T0, BRKCC_S0, -fn->ret_ptr->offset);
		brkcc_i_sd(BRKCC_A0, BRKCC_T0, 0);
		ir = 1;
	}

	for (i = 0; i < fn->ty->nparams; i++) {
		struct brkcc_param *p = &fn->ty->params[i];

		if (!p->obj)
			brkcc_fatal("internal error: missing parameter");
		classify_value(p->ty, true, &pv[i]);
		abi_assign(&pv[i], &ir, &fr, &stk, &rs);
	}

	for (i = 0; i < fn->ty->nparams; i++) {
		struct brkcc_obj *v = fn->ty->params[i].obj;

		if (pv[i].mem) {
			struct abi_word_assign *w = &pv[i].w[0];

			if (w->stack)
				load_word_size(BRKCC_T0, BRKCC_S0, 64 + w->stack_off * 8, 8);
			else
				brkcc_i_mv(BRKCC_T0, BRKCC_A0 + w->reg);
			store_word_size(BRKCC_T0, BRKCC_S0, -v->offset, 8);
			copy[i] = true;
			continue;
		}
		for (j = 0; j < pv[i].nwords; j++) {
			struct abi_word *w = &pv[i].cls.word[j];
			struct abi_word_assign *a = &pv[i].w[j];
			int off = -v->offset + w->offset;

			if (a->stack) {
				load_word_size(BRKCC_T0, BRKCC_S0, 64 + a->stack_off * 8,
					       w->size);
				store_word_size(BRKCC_T0, BRKCC_S0, off, w->size);
			} else if (w->fp) {
				store_fp_size(10 + a->reg, BRKCC_S0, off, w->size);
			} else {
				store_word_size(BRKCC_A0 + a->reg, BRKCC_S0, off, w->size);
			}
		}
	}

	/* Copy by-reference aggregate parameters into their local objects. */
	for (i = 0; i < fn->ty->nparams; i++) {
		struct brkcc_obj *v = fn->ty->params[i].obj;

		if (!copy[i])
			continue;
		if (!memcpy_sym)
			brkcc_fatal("internal error: missing memcpy runtime reference");
		brkcc_i_addi(BRKCC_T0, BRKCC_S0, -v->offset);
		brkcc_i_ld(BRKCC_A1, BRKCC_T0, 0);
		brkcc_i_mv(BRKCC_A0, BRKCC_T0);
		brkcc_i_li(BRKCC_A2, v->ty->size);
		emit_call(memcpy_sym);
	}

	free(pv);
	free(copy);
}

void brkcc_gen_function(struct brkcc_obj *fn)
{
	fn->sym->offset = brkcc_code.len;
	clabels = NULL;
	emit_prologue(fn);
	gen_fn = fn;
	gen_stmt(fn->body);
	gen_fn = NULL;
	check_clabels();
	gen_default_return(fn);
	brkcc_patch_fixups();
}

void brkcc_gen_runtime(void)
{
	struct brkcc_sym *s = brkcc_new_sym("__cc_puts", BRKCC_SEC_TEXT, 0, 4);
	int l1 = brkcc_new_label();
	int l2 = brkcc_new_label();

	s->defined = true;
	s->offset = brkcc_code.len;
	/* t0 = s, t1 = len */
	brkcc_i_mv(BRKCC_T0, BRKCC_A0);
	brkcc_i_li(BRKCC_T1, 0);
	brkcc_place_label(l1);
	brkcc_i_r(0, 0, BRKCC_T2, BRKCC_T0, BRKCC_T1); /* add t2,t0,t1 */
	brkcc_i_lbu(28, BRKCC_T2, 0); /* t3 */
	brkcc_jump_if_zero(28, l2);
	brkcc_i_addi(BRKCC_T1, BRKCC_T1, 1);
	brkcc_jump_to(l1);
	brkcc_place_label(l2);
	/* write(1, s, len) */
	brkcc_i_li(BRKCC_A0, 1);
	brkcc_i_mv(BRKCC_A1, BRKCC_T0);
	brkcc_i_mv(BRKCC_A2, BRKCC_T1);
	brkcc_i_li(17, __NR_write);
	brkcc_i_ecall();
	/* write(1, "\n", 1) */
	brkcc_i_addi(BRKCC_SP, BRKCC_SP, -16);
	brkcc_i_li(BRKCC_T0, '\n');
	brkcc_i_sb(BRKCC_T0, BRKCC_SP, 0);
	brkcc_i_li(BRKCC_A0, 1);
	brkcc_i_mv(BRKCC_A1, BRKCC_SP);
	brkcc_i_li(BRKCC_A2, 1);
	brkcc_i_li(17, __NR_write);
	brkcc_i_ecall();
	brkcc_i_addi(BRKCC_SP, BRKCC_SP, 16);
	brkcc_i_li(BRKCC_A0, 0);
	brkcc_i_ret();
	brkcc_patch_fixups();
	puts_sym = s;

	{
		struct brkcc_sym *m = brkcc_new_sym("__cc_memcpy", BRKCC_SEC_TEXT, 0, 4);
		int loop = brkcc_new_label();
		int done = brkcc_new_label();

		m->defined = true;
		m->offset = brkcc_code.len;
		/* a0 = dst, a1 = src, a2 = n; returns dst in a0 */
		brkcc_i_mv(BRKCC_T0, BRKCC_A0);
		brkcc_jump_if_zero(BRKCC_A2, done);
		brkcc_place_label(loop);
		brkcc_i_lbu(BRKCC_T1, BRKCC_A1, 0);
		brkcc_i_sb(BRKCC_T1, BRKCC_T0, 0);
		brkcc_i_addi(BRKCC_A1, BRKCC_A1, 1);
		brkcc_i_addi(BRKCC_T0, BRKCC_T0, 1);
		brkcc_i_addi(BRKCC_A2, BRKCC_A2, -1);
		brkcc_jump_if_nonzero(BRKCC_A2, loop);
		brkcc_place_label(done);
		brkcc_i_ret();
		brkcc_patch_fixups();
		memcpy_sym = m;
	}

	{
		struct brkcc_sym *m = brkcc_new_sym("__cc_memset", BRKCC_SEC_TEXT, 0, 4);
		int loop = brkcc_new_label();
		int done = brkcc_new_label();

		m->defined = true;
		m->offset = brkcc_code.len;
		/* a0 = dst, a1 = byte, a2 = n; returns dst in a0 */
		brkcc_i_mv(BRKCC_T0, BRKCC_A0);
		brkcc_jump_if_zero(BRKCC_A2, done);
		brkcc_place_label(loop);
		brkcc_i_sb(BRKCC_A1, BRKCC_T0, 0);
		brkcc_i_addi(BRKCC_T0, BRKCC_T0, 1);
		brkcc_i_addi(BRKCC_A2, BRKCC_A2, -1);
		brkcc_jump_if_nonzero(BRKCC_A2, loop);
		brkcc_place_label(done);
		brkcc_i_ret();
		brkcc_patch_fixups();
		memset_sym = m;
	}
}

static void gen_array_calls(const char *start_name, const char *end_name)
{
	struct brkcc_sym *start = brkcc_new_sym(start_name, BRKCC_SEC_DATA, 0, 8);
	struct brkcc_sym *end = brkcc_new_sym(end_name, BRKCC_SEC_DATA, 0, 8);
	int loop = brkcc_new_label();
	int done = brkcc_new_label();

	start->defined = false;
	end->defined = false;
	emit_sym_addr(BRKCC_S0, start, 0);
	emit_sym_addr(BRKCC_S1, end, 0);
	brkcc_place_label(loop);
	brkcc_i_r(0x20, 0, BRKCC_T2, BRKCC_S0, BRKCC_S1); /* sub t2,s0,s1 */
	brkcc_jump_if_zero(BRKCC_T2, done);
	brkcc_i_ld(BRKCC_T2, BRKCC_S0, 0);
	brkcc_emit32(brkcc_enc_i(0x67, BRKCC_RA, 0, BRKCC_T2, 0));
	brkcc_i_addi(BRKCC_S0, BRKCC_S0, 8);
	brkcc_jump_to(loop);
	brkcc_place_label(done);
}

void brkcc_gen_start(struct brkcc_sym *main_sym)
{
	static struct brkcc_sym *start_sym;

	start_sym = brkcc_new_sym("__cc_start", BRKCC_SEC_TEXT, 0, 4);
	start_sym->defined = true;
	start_sym->offset = brkcc_code.len;
	gen_array_calls("__init_array_start", "__init_array_end");
	emit_call(main_sym);
	gen_array_calls("__fini_array_start", "__fini_array_end");
	brkcc_i_li(17, __NR_exit);
	brkcc_i_ecall();
	brkcc_emit32(brkcc_enc_j(0x6f, BRKCC_X0, 0));
	brkcc_patch_fixups();
}

static struct brkcc_sym *new_runtime_ref(const char *name)
{
	struct brkcc_sym *s = brkcc_new_sym(name, BRKCC_SEC_TEXT, 0, 4);

	s->defined = false;
	return s;
}

void brkcc_make_runtime_refs(void)
{
	if (brkcc_cc_hosted) {
		/* Hosted code uses the libc routines for generated copies. */
		puts_sym = NULL;
		memcpy_sym = new_runtime_ref("memcpy");
		memset_sym = new_runtime_ref("memset");
		return;
	}
	puts_sym = new_runtime_ref("__cc_puts");
	memcpy_sym = new_runtime_ref("__cc_memcpy");
	memset_sym = new_runtime_ref("__cc_memset");
}

void brkcc_reset_codegen_state(void)
{
	puts_sym = NULL;
	memcpy_sym = NULL;
	memset_sym = NULL;
	cur_break = -1;
	cur_cont = -1;
	gen_fn = NULL;
	clabels = NULL;
}
