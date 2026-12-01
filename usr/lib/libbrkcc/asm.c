#include <libbrkcc.h>

/*
 * Structured assembler: instruction records live in emit.c, next to the
 * encoded text buffer.  brkcc_asm_finalize() rebuilds the text bytes from the
 * records after fixups have been applied; brkcc_asm_print_unit() renders the
 * same records as a human-readable RISC-V listing for -S.
 */

extern unsigned int *brkcc_asm_records;
extern int brkcc_asm_nrecords;

void brkcc_asm_finalize(void)
{
	int need = brkcc_asm_nrecords * 4 - brkcc_code.len;
	int i;

	if (need > 0)
		brkcc_buf_grow(&brkcc_code, need);
	for (i = 0; i < brkcc_asm_nrecords; i++) {
		unsigned int ins = brkcc_asm_records[i];

		brkcc_code.data[i * 4 + 0] = (unsigned char)(ins & 0xff);
		brkcc_code.data[i * 4 + 1] = (unsigned char)((ins >> 8) & 0xff);
		brkcc_code.data[i * 4 + 2] = (unsigned char)((ins >> 16) & 0xff);
		brkcc_code.data[i * 4 + 3] = (unsigned char)((ins >> 24) & 0xff);
	}
	brkcc_code.len = brkcc_asm_nrecords * 4;
}

static const char *const xreg[32] = {
	"zero", "ra", "sp", "gp", "tp",	 "t0",	"t1", "t2", "s0", "s1", "a0",
	"a1",	"a2", "a3", "a4", "a5",	 "a6",	"a7", "s2", "s3", "s4", "s5",
	"s6",	"s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6",
};

static const char *const freg[32] = {
	"ft0", "ft1", "ft2",  "ft3",  "ft4", "ft5", "ft6",  "ft7",
	"fs0", "fs1", "fa0",  "fa1",  "fa2", "fa3", "fa4",  "fa5",
	"fa6", "fa7", "fs2",  "fs3",  "fs4", "fs5", "fs6",  "fs7",
	"fs8", "fs9", "fs10", "fs11", "ft8", "ft9", "ft10", "ft11",
};

static int imm_i(unsigned int ins)
{
	int v = (int)(ins >> 20);

	if (v & 0x800)
		v -= 0x1000;
	return v;
}

static int imm_s(unsigned int ins)
{
	int v = (int)(((ins >> 25) << 5) | ((ins >> 7) & 0x1f));

	if (v & 0x800)
		v -= 0x1000;
	return v;
}

static int imm_b(unsigned int ins)
{
	int v = (((ins >> 31) & 1) << 12) | (((ins >> 7) & 1) << 11) |
		(((ins >> 25) & 0x3f) << 5) | (((ins >> 8) & 0xf) << 1);

	if (v & 0x1000)
		v -= 0x2000;
	return v;
}

static int imm_j(unsigned int ins)
{
	int v = (((ins >> 31) & 1) << 20) | (((ins >> 12) & 0xff) << 12) |
		(((ins >> 20) & 1) << 11) | (((ins >> 21) & 0x3ff) << 1);

	if (v & 0x100000)
		v -= 0x200000;
	return v;
}

static const char *r_name(unsigned int r)
{
	return xreg[r & 31];
}

static const char *f_name(unsigned int r)
{
	return freg[r & 31];
}

static void print_rr(FILE *fp, const char *op, unsigned int rd,
		     unsigned int rs1, unsigned int rs2)
{
	fprintf(fp, "\t%s %s, %s, %s\n", op, r_name(rd), r_name(rs1),
		r_name(rs2));
}

/*
 * Print a PC-relative target without relying on the %+d conversion: the
 * BRK libc formatter does not render a negative %+d correctly.
 */
static void print_pcrel(FILE *fp, long off)
{
	if (off >= 0)
		fprintf(fp, ".+%ld", off);
	else
		fprintf(fp, ".%ld", off);
}

static void print_fp(FILE *fp, unsigned int ins)
{
	unsigned int rd = (ins >> 7) & 31;
	unsigned int f3 = (ins >> 12) & 7;
	unsigned int rs1 = (ins >> 15) & 31;
	unsigned int rs2 = (ins >> 20) & 31;
	unsigned int f7 = ins >> 25;

	switch (f7) {
	case 0x00:
	case 0x01:
		fprintf(fp, "\t%s %s, %s, %s\n", f7 == 0 ? "fadd.s" : "fadd.d",
			f_name(rd), f_name(rs1), f_name(rs2));
		return;
	case 0x04:
	case 0x05:
		fprintf(fp, "\t%s %s, %s, %s\n",
			f7 == 0x04 ? "fsub.s" : "fsub.d", f_name(rd),
			f_name(rs1), f_name(rs2));
		return;
	case 0x08:
	case 0x09:
		fprintf(fp, "\t%s %s, %s, %s\n",
			f7 == 0x08 ? "fmul.s" : "fmul.d", f_name(rd),
			f_name(rs1), f_name(rs2));
		return;
	case 0x0c:
	case 0x0d:
		fprintf(fp, "\t%s %s, %s, %s\n",
			f7 == 0x0c ? "fdiv.s" : "fdiv.d", f_name(rd),
			f_name(rs1), f_name(rs2));
		return;
	case 0x10:
	case 0x11: {
		const char *op;

		if (f3 == 0)
			op = f7 == 0x10 ? "fsgnj.s" : "fsgnj.d";
		else if (f3 == 1)
			op = f7 == 0x10 ? "fsgnjn.s" : "fsgnjn.d";
		else
			op = f7 == 0x10 ? "fsgnjx.s" : "fsgnjx.d";
		fprintf(fp, "\t%s %s, %s, %s\n", op, f_name(rd), f_name(rs1),
			f_name(rs2));
		return;
	}
	case 0x20:
		fprintf(fp, "\tfcvt.s.d %s, %s\n", f_name(rd), f_name(rs1));
		return;
	case 0x21:
		fprintf(fp, "\tfcvt.d.s %s, %s\n", f_name(rd), f_name(rs1));
		return;
	case 0x50:
	case 0x51: {
		const char *op;

		if (f3 == 0)
			op = f7 == 0x50 ? "fle.s" : "fle.d";
		else if (f3 == 1)
			op = f7 == 0x50 ? "flt.s" : "flt.d";
		else
			op = f7 == 0x50 ? "feq.s" : "feq.d";
		fprintf(fp, "\t%s %s, %s, %s\n", op, r_name(rd), f_name(rs1),
			f_name(rs2));
		return;
	}
	case 0x60:
	case 0x61: {
		static const char *const w[] = { "w", "wu", "l", "lu" };

		fprintf(fp, "\tfcvt.%s.%s %s, %s\n", w[rs2 & 3],
			f7 == 0x60 ? "s" : "d", r_name(rd), f_name(rs1));
		return;
	}
	case 0x68:
	case 0x69: {
		static const char *const w[] = { "w", "wu", "l", "lu" };

		fprintf(fp, "\tfcvt.%s.%s %s, %s\n", f7 == 0x68 ? "s" : "d",
			w[rs2 & 3], f_name(rd), r_name(rs1));
		return;
	}
	case 0x70:
		fprintf(fp, "\tfmv.x.w %s, %s\n", r_name(rd), f_name(rs1));
		return;
	case 0x71:
		fprintf(fp, "\tfmv.x.d %s, %s\n", r_name(rd), f_name(rs1));
		return;
	case 0x78:
		fprintf(fp, "\tfmv.w.x %s, %s\n", f_name(rd), r_name(rs1));
		return;
	case 0x79:
		fprintf(fp, "\tfmv.d.x %s, %s\n", f_name(rd), r_name(rs1));
		return;
	default:
		fprintf(fp, "\t.word 0x%08x\n", ins);
		return;
	}
}

static void print_insn(FILE *fp, unsigned int ins)
{
	unsigned int op = ins & 0x7f;
	unsigned int rd = (ins >> 7) & 31;
	unsigned int f3 = (ins >> 12) & 7;
	unsigned int rs1 = (ins >> 15) & 31;
	unsigned int rs2 = (ins >> 20) & 31;
	unsigned int f7 = ins >> 25;

	switch (op) {
	case 0x33: {
		static const char *const base[8] = {
			"add", "sll", "slt", "sltu", "xor", "srl", "or", "and",
		};
		static const char *const muldiv[8] = {
			"mul", "mulh", "mulhsu", "mulhu",
			"div", "divu", "rem",	 "remu",
		};

		if (f7 == 1)
			print_rr(fp, muldiv[f3], rd, rs1, rs2);
		else
			print_rr(fp,
				 f7 == 0x20 && f3 == 0 ? "sub" :
				 f7 == 0x20 && f3 == 5 ? "sra" :
							 base[f3],
				 rd, rs1, rs2);
		return;
	}
	case 0x13:
		switch (f3) {
		case 0:
			fprintf(fp, "\taddi %s, %s, %d\n", r_name(rd),
				r_name(rs1), imm_i(ins));
			return;
		case 1:
			fprintf(fp, "\tslli %s, %s, %d\n", r_name(rd),
				r_name(rs1), (int)(ins >> 20) & 63);
			return;
		case 2:
			fprintf(fp, "\tslti %s, %s, %d\n", r_name(rd),
				r_name(rs1), imm_i(ins));
			return;
		case 3:
			fprintf(fp, "\tsltiu %s, %s, %d\n", r_name(rd),
				r_name(rs1), imm_i(ins));
			return;
		case 4:
			fprintf(fp, "\txori %s, %s, %d\n", r_name(rd),
				r_name(rs1), imm_i(ins));
			return;
		case 5:
			fprintf(fp, "\t%s %s, %s, %d\n",
				(ins & 0x40000000) ? "srai" : "srli",
				r_name(rd), r_name(rs1), (int)(ins >> 20) & 63);
			return;
		case 6:
			fprintf(fp, "\tori %s, %s, %d\n", r_name(rd),
				r_name(rs1), imm_i(ins));
			return;
		default:
			fprintf(fp, "\tandi %s, %s, %d\n", r_name(rd),
				r_name(rs1), imm_i(ins));
			return;
		}
	case 0x1b:
		if (f3 == 0)
			fprintf(fp, "\taddiw %s, %s, %d\n", r_name(rd),
				r_name(rs1), imm_i(ins));
		else if (f3 == 1)
			fprintf(fp, "\tslliw %s, %s, %d\n", r_name(rd),
				r_name(rs1), (int)(ins >> 20) & 31);
		else if (f3 == 5)
			fprintf(fp, "\t%s %s, %s, %d\n",
				(ins & 0x40000000) ? "sraiw" : "srliw",
				r_name(rd), r_name(rs1), (int)(ins >> 20) & 31);
		else
			fprintf(fp, "\t.word 0x%08x\n", ins);
		return;
	case 0x37:
		fprintf(fp, "\tlui %s, 0x%x\n", r_name(rd),
			(ins >> 12) & 0xfffff);
		return;
	case 0x17:
		fprintf(fp, "\tauipc %s, 0x%x\n", r_name(rd),
			(ins >> 12) & 0xfffff);
		return;
	case 0x03:
		switch (f3) {
		case 0:
			fprintf(fp, "\tlb %s, %d(%s)\n", r_name(rd), imm_i(ins),
				r_name(rs1));
			return;
		case 1:
			fprintf(fp, "\tlh %s, %d(%s)\n", r_name(rd), imm_i(ins),
				r_name(rs1));
			return;
		case 2:
			fprintf(fp, "\tlw %s, %d(%s)\n", r_name(rd), imm_i(ins),
				r_name(rs1));
			return;
		case 3:
			fprintf(fp, "\tld %s, %d(%s)\n", r_name(rd), imm_i(ins),
				r_name(rs1));
			return;
		case 4:
			fprintf(fp, "\tlbu %s, %d(%s)\n", r_name(rd),
				imm_i(ins), r_name(rs1));
			return;
		case 5:
			fprintf(fp, "\tlhu %s, %d(%s)\n", r_name(rd),
				imm_i(ins), r_name(rs1));
			return;
		case 6:
			fprintf(fp, "\tlwu %s, %d(%s)\n", r_name(rd),
				imm_i(ins), r_name(rs1));
			return;
		default:
			fprintf(fp, "\t.word 0x%08x\n", ins);
			return;
		}
	case 0x07:
		if (f3 == 2) {
			fprintf(fp, "\tflw %s, %d(%s)\n", f_name(rd),
				imm_i(ins), r_name(rs1));
			return;
		}
		if (f3 == 3) {
			fprintf(fp, "\tfld %s, %d(%s)\n", f_name(rd),
				imm_i(ins), r_name(rs1));
			return;
		}
		fprintf(fp, "\t.word 0x%08x\n", ins);
		return;
	case 0x23: {
		static const char *const st[8] = {
			"sb",
			"sh",
			"sw",
			"sd",
		};

		if (f3 < 4)
			fprintf(fp, "\t%s %s, %d(%s)\n", st[f3], r_name(rs2),
				imm_s(ins), r_name(rs1));
		else
			fprintf(fp, "\t.word 0x%08x\n", ins);
		return;
	}
	case 0x27:
		if (f3 == 2) {
			fprintf(fp, "\tfsw %s, %d(%s)\n", f_name(rs2),
				imm_s(ins), r_name(rs1));
			return;
		}
		if (f3 == 3) {
			fprintf(fp, "\tfsd %s, %d(%s)\n", f_name(rs2),
				imm_s(ins), r_name(rs1));
			return;
		}
		fprintf(fp, "\t.word 0x%08x\n", ins);
		return;
	case 0x63: {
		static const char *const br[8] = {
			"beq", "bne", "?2", "?3", "blt", "bge", "bltu", "bgeu",
		};

		if (f3 == 0 || f3 == 1 || f3 >= 4) {
			fprintf(fp, "\t%s %s, %s, ", br[f3], r_name(rs1),
				r_name(rs2));
			print_pcrel(fp, imm_b(ins));
			fprintf(fp, "\n");
		} else {
			fprintf(fp, "\t.word 0x%08x\n", ins);
		}
		return;
	}
	case 0x6f:
		fprintf(fp, "\tjal %s, ", r_name(rd));
		print_pcrel(fp, imm_j(ins));
		fprintf(fp, "\n");
		return;
	case 0x67:
		if (f3 == 0)
			fprintf(fp, "\tjalr %s, %d(%s)\n", r_name(rd),
				imm_i(ins), r_name(rs1));
		else
			fprintf(fp, "\t.word 0x%08x\n", ins);
		return;
	case 0x73:
		if (ins == 0x00000073)
			fprintf(fp, "\tecall\n");
		else if (ins == 0x00100073)
			fprintf(fp, "\tebreak\n");
		else
			fprintf(fp, "\t.word 0x%08x\n", ins);
		return;
	case 0x53:
		print_fp(fp, ins);
		return;
	default:
		fprintf(fp, "\t.word 0x%08x\n", ins);
		return;
	}
}

static struct brkcc_reloc *reloc_at(int pos)
{
	struct brkcc_reloc *r;

	for (r = brkcc_relocs; r; r = r->next) {
		if (r->pos == pos)
			return r;
	}
	return NULL;
}

static char *reloc_target(struct brkcc_reloc *r)
{
	static char buf[256];
	long a = r->addend;
	long mag = a < 0 ? -a : a;

	/* Avoid %+ld here for the same reason as print_pcrel(). */

	if (a > 0)
		snprintf(buf, sizeof(buf), "%s+%ld", r->sym->name, mag);
	else if (a < 0)
		snprintf(buf, sizeof(buf), "%s-%ld", r->sym->name, mag);
	else
		snprintf(buf, sizeof(buf), "%s", r->sym->name);
	return buf;
}

static void print_reloc(FILE *fp, unsigned int ins, struct brkcc_reloc *r)
{
	char *name = reloc_target(r);
	unsigned int rd = (ins >> 7) & 31;
	unsigned int rs1 = (ins >> 15) & 31;

	switch (r->kind) {
	case BRKCC_R_HI20:
		fprintf(fp, "\tlui %s, %%hi(%s)\n", r_name(rd), name);
		break;
	case BRKCC_R_LO12I:
		fprintf(fp, "\taddi %s, %s, %%lo(%s)\n", r_name(rd),
			r_name(rs1), name);
		break;
	case BRKCC_R_GOT_HI20:
		fprintf(fp, "\tauipc %s, %%got_pcrel_hi(%s)\n", r_name(rd),
			name);
		break;
	case BRKCC_R_TLS_GD_HI20:
		fprintf(fp, "\tauipc %s, %%tls_gd_hi(%s)\n", r_name(rd),
			name);
		break;
	case BRKCC_R_TLS_IE_HI20:
		fprintf(fp, "\tauipc %s, %%tls_ie_pcrel_hi(%s)\n", r_name(rd),
			name);
		break;
	case BRKCC_R_PCREL_HI20:
		fprintf(fp, "\tauipc %s, %%pcrel_hi(%s)\n", r_name(rd),
			name);
		break;
	case BRKCC_R_PCREL_LO12I:
		if ((ins & 0x7f) == 0x03)
			fprintf(fp, "\tld %s, %%pcrel_lo(%s)(%s)\n", r_name(rd),
				name, r_name(rs1));
		else
			fprintf(fp, "\taddi %s, %s, %%pcrel_lo(%s)\n",
				r_name(rd), r_name(rs1), name);
		break;
	case BRKCC_R_PCREL_LO12S:
		fprintf(fp, "\tsd %s, %%pcrel_lo(%s)(%s)\n",
			r_name((ins >> 20) & 31), name, r_name(rs1));
		break;
	case BRKCC_R_TPREL_HI20:
		fprintf(fp, "\tlui %s, %%tprel_hi(%s)\n", r_name(rd), name);
		break;
	case BRKCC_R_TPREL_LO12I:
		fprintf(fp, "\taddi %s, %s, %%tprel_lo(%s)\n", r_name(rd),
			r_name(rs1), name);
		break;
	case BRKCC_R_JAL:
		fprintf(fp, "\tjal ra, %s\n", name);
		break;
	case BRKCC_R_CALL:
		fprintf(fp, "\tcall %s\n", name);
		break;
	case BRKCC_R_CALL_PLT:
		fprintf(fp, "\tcall_plt %s\n", name);
		break;
	default:
		fprintf(fp, "\t.word 0x%08x\n", ins);
		break;
	}
}

static int sym_offset_cmp(const void *pa, const void *pb)
{
	const struct brkcc_sym *a = *(struct brkcc_sym *const *)pa;
	const struct brkcc_sym *b = *(struct brkcc_sym *const *)pb;

	if (a->offset != b->offset)
		return a->offset < b->offset ? -1 : 1;
	return strcmp(a->name, b->name);
}

static struct brkcc_sym **section_syms(struct brkcc_unit *u, int sec, int *out_n)
{
	struct brkcc_sym **arr;
	struct brkcc_sym *s;
	int n = 0;
	int i = 0;

	for (s = u->syms; s; s = s->next) {
		if (s->defined && !s->alias_name && s->sec == sec)
			n++;
	}
	arr = brkcc_xcalloc((size_t)(n > 0 ? n : 1), sizeof(*arr));
	for (s = u->syms; s; s = s->next) {
		if (s->defined && !s->alias_name && s->sec == sec)
			arr[i++] = s;
	}
	qsort(arr, (size_t)n, sizeof(*arr), sym_offset_cmp);
	*out_n = n;
	return arr;
}

static void print_declarations(FILE *fp, struct brkcc_unit *u)
{
	struct brkcc_sym *s;

	for (s = u->syms; s; s = s->next) {
		if (s->defined)
			continue;
		fprintf(fp, "\t.%s %s\n",
			s->is_weak ? "weak" : (s->is_static ? "local" : "globl"),
			s->name);
	}
}

static void print_visibility(FILE *fp, struct brkcc_sym *s)
{
	if (s->visibility == BRKCC_STV_HIDDEN)
		fprintf(fp, "\t.hidden %s\n", s->name);
	else if (s->visibility == BRKCC_STV_PROTECTED)
		fprintf(fp, "\t.protected %s\n", s->name);
	else if (s->visibility == BRKCC_STV_INTERNAL)
		fprintf(fp, "\t.internal %s\n", s->name);
}

static void print_symbol_header(FILE *fp, struct brkcc_sym *s, const char *type)
{
	if (s->is_weak)
		fprintf(fp, "\t.weak %s\n", s->name);
	else if (!s->is_static)
		fprintf(fp, "\t.globl %s\n", s->name);
	print_visibility(fp, s);
	fprintf(fp, "\t.type %s, @%s\n", s->name, type);
	fprintf(fp, "%s:\n", s->name);
}

static void print_text_section(FILE *fp, struct brkcc_unit *u)
{
	struct brkcc_sym **arr;
	struct brkcc_sym **funcs;
	struct brkcc_sym **labels;
	int n;
	int nf = 0;
	int nl = 0;
	int i;
	int li = 0;
	int pos = 0;

	arr = section_syms(u, BRKCC_SEC_TEXT, &n);
	funcs = brkcc_xcalloc((size_t)(n > 0 ? n : 1), sizeof(*funcs));
	labels = brkcc_xcalloc((size_t)(n > 0 ? n : 1), sizeof(*labels));
	for (i = 0; i < n; i++) {
		if (arr[i]->is_label)
			labels[nl++] = arr[i];
		else
			funcs[nf++] = arr[i];
	}
	for (i = 0; i < nf; i++) {
		struct brkcc_sym *s = funcs[i];
		int end = (i + 1 < nf) ? funcs[i + 1]->offset : u->code_len;

		if (s->offset < pos)
			brkcc_fatal("internal error: overlapping text symbols '%s'",
				    s->name);
		if (s->offset > pos) {
			fprintf(fp, "\t.zero %d\n", s->offset - pos);
			pos = s->offset;
		}
		fprintf(fp, "\t.balign %d\n", s->align > 0 ? s->align : 4);
		print_symbol_header(fp, s, "function");
		while (li < nl && labels[li]->offset == pos) {
			fprintf(fp, "%s:\n", labels[li]->name);
			li++;
		}
		while (pos < end) {
			struct brkcc_reloc *r = reloc_at(pos);

			if (pos + 4 > u->code_len)
				brkcc_fatal("internal error: text symbol '%s' out of range",
					    s->name);
			while (li < nl && labels[li]->offset == pos) {
				fprintf(fp, "%s:\n", labels[li]->name);
				li++;
			}
			if (r) {
				print_reloc(fp, brkcc_asm_records[pos / 4], r);
				if (r->kind == BRKCC_R_CALL ||
				    r->kind == BRKCC_R_CALL_PLT)
					pos += 8;
				else
					pos += 4;
			} else {
				print_insn(fp, brkcc_asm_records[pos / 4]);
				pos += 4;
			}
		}
		fprintf(fp, "\t.size %s, %d\n", s->name, end - s->offset);
	}
	while (li < nl) {
		if (labels[li]->offset > pos) {
			fprintf(fp, "\t.zero %d\n", labels[li]->offset - pos);
			pos = labels[li]->offset;
		}
		fprintf(fp, "%s:\n", labels[li]->name);
		li++;
	}
	if (pos < u->code_len) {
		fprintf(fp, "\t.zero %d\n", u->code_len - pos);
		pos = u->code_len;
	}
	free(arr);
	free(funcs);
	free(labels);
}

static struct brkcc_data_reloc *drel_at(struct brkcc_sym *s, int off)
{
	struct brkcc_data_reloc *dr;

	for (dr = s->drel; dr; dr = dr->next) {
		if (dr->offset == off)
			return dr;
	}
	return NULL;
}

static int drel_next(struct brkcc_sym *s, int off, int limit)
{
	struct brkcc_data_reloc *dr;
	int next = limit;

	for (dr = s->drel; dr; dr = dr->next) {
		if (dr->offset > off && dr->offset < next)
			next = dr->offset;
	}
	return next;
}

static void print_data_bytes(FILE *fp, unsigned char *buf, struct brkcc_sym *s)
{
	int off = 0;

	while (off < s->size) {
		struct brkcc_data_reloc *dr = drel_at(s, off);
		int next;
		int i;

		if (dr) {
			char *name;
			char buf[256];
			long a = dr->addend;
			long mag = a < 0 ? -a : a;

			if (dr->kind != BRKCC_DR_ABS ||
			    (dr->size != 4 && dr->size != 8))
				brkcc_fatal("internal error: cannot print data relocation for '%s'",
				      s->name);
			/* Avoid %+ld here for the same reason as print_pcrel(). */
			if (a > 0)
				snprintf(buf, sizeof(buf), "%s+%ld",
					 dr->sym->name, mag);
			else if (a < 0)
				snprintf(buf, sizeof(buf), "%s-%ld",
					 dr->sym->name, mag);
			else
				snprintf(buf, sizeof(buf), "%s", dr->sym->name);
			name = buf;
			fprintf(fp, "\t.%s %s\n",
				dr->size == 4 ? "word" : "quad", name);
			off += dr->size;
			continue;
		}
		next = drel_next(s, off, s->size);
		for (i = off; i < next; i += 16) {
			int j;
			int end = i + 16 < next ? i + 16 : next;

			fprintf(fp, "\t.byte ");
			for (j = i; j < end; j++) {
				if (j != i)
					fprintf(fp, ", ");
				fprintf(fp, "%u",
					(unsigned)buf[s->offset + j]);
			}
			fprintf(fp, "\n");
		}
		off = next;
	}
}

static void print_nobits_section(FILE *fp, struct brkcc_unit *u, int sec)
{
	struct brkcc_sym **arr;
	int n;
	int i;
	int pos = 0;

	arr = section_syms(u, sec, &n);
	for (i = 0; i < n; i++) {
		struct brkcc_sym *s = arr[i];
		int pad;

		if (s->offset < pos)
			brkcc_fatal("internal error: overlapping bss symbols '%s'",
				    s->name);
		pad = brkcc_align_to(pos, s->align > 0 ? s->align : 1);
		if (pad > s->offset)
			brkcc_fatal("internal error: bad bss layout for '%s'",
				    s->name);
		fprintf(fp, "\t.balign %d\n", s->align > 0 ? s->align : 1);
		if (pad < s->offset) {
			fprintf(fp, "\t.zero %d\n", s->offset - pad);
			pad = s->offset;
		}
		print_symbol_header(fp, s, "object");
		if (s->size > 0)
			fprintf(fp, "\t.zero %d\n", s->size);
		fprintf(fp, "\t.size %s, %d\n", s->name, s->size);
		pos = s->offset + s->size;
	}
	free(arr);
}

static void print_progbits_section(FILE *fp, struct brkcc_unit *u, int sec)
{
	struct brkcc_sym **arr;
	unsigned char *buf;
	int len;
	int n;
	int i;
	int pos = 0;

	buf = brkcc_unit_section(u, sec, &len);
	arr = section_syms(u, sec, &n);
	for (i = 0; i < n; i++) {
		struct brkcc_sym *s = arr[i];
		int pad;

		if (s->offset < pos)
			brkcc_fatal("internal error: overlapping data symbols '%s'",
				    s->name);
		pad = brkcc_align_to(pos, s->align > 0 ? s->align : 1);
		if (pad > s->offset)
			brkcc_fatal("internal error: bad data layout for '%s'",
				    s->name);
		fprintf(fp, "\t.balign %d\n", s->align > 0 ? s->align : 1);
		if (pad < s->offset) {
			fprintf(fp, "\t.zero %d\n", s->offset - pad);
			pad = s->offset;
		}
		print_symbol_header(fp, s, "object");
		print_data_bytes(fp, buf, s);
		fprintf(fp, "\t.size %s, %d\n", s->name, s->size);
		pos = s->offset + s->size;
	}
	free(arr);
}

static int section_count(struct brkcc_unit *u, int sec)
{
	struct brkcc_sym **arr;
	int n;

	arr = section_syms(u, sec, &n);
	free(arr);
	return n;
}

static void print_aliases(FILE *fp, struct brkcc_unit *u)
{
	struct brkcc_sym *s;

	for (s = u->syms; s; s = s->next) {
		if (!s->alias_name)
			continue;
		if (s->is_weak)
			fprintf(fp, "\t.weak %s\n", s->name);
		else if (!s->is_static)
			fprintf(fp, "\t.globl %s\n", s->name);
		print_visibility(fp, s);
		fprintf(fp, "\t.set %s, %s\n", s->name, s->alias_name);
	}
}

void brkcc_asm_print_unit(const char *path)
{
	struct brkcc_unit *u = brkcc_unit_tail;
	FILE *fp = stdout;

	if (!u)
		brkcc_fatal("internal error: no unit to write");
	if (path && strcmp(path, "-")) {
		fp = fopen(path, "w");
		if (!fp)
			brkcc_fatal("cannot open '%s'", path);
	}
	print_declarations(fp, u);
	if (section_count(u, BRKCC_SEC_TEXT) > 0 ||
	    u->code_len > 0) {
		fprintf(fp, "\t.text\n");
		print_text_section(fp, u);
	}
	if (section_count(u, BRKCC_SEC_RODATA) > 0) {
		fprintf(fp, "\t.section .rodata,\"a\"\n");
		print_progbits_section(fp, u, BRKCC_SEC_RODATA);
	}
	if (section_count(u, BRKCC_SEC_DATA) > 0) {
		fprintf(fp, "\t.data\n");
		print_progbits_section(fp, u, BRKCC_SEC_DATA);
	}
	if (section_count(u, BRKCC_SEC_INIT_ARRAY) > 0) {
		fprintf(fp, "\t.section .init_array,\"aw\"\n");
		print_progbits_section(fp, u, BRKCC_SEC_INIT_ARRAY);
	}
	if (section_count(u, BRKCC_SEC_FINI_ARRAY) > 0) {
		fprintf(fp, "\t.section .fini_array,\"aw\"\n");
		print_progbits_section(fp, u, BRKCC_SEC_FINI_ARRAY);
	}
	if (section_count(u, BRKCC_SEC_TDATA) > 0) {
		fprintf(fp, "\t.section .tdata,\"awT\"\n");
		print_progbits_section(fp, u, BRKCC_SEC_TDATA);
	}
	if (u->bss_len > 0) {
		fprintf(fp, "\t.bss\n");
		print_nobits_section(fp, u, BRKCC_SEC_BSS);
	}
	if (u->tbss_len > 0) {
		fprintf(fp, "\t.section .tbss,\"awT\"\n");
		print_nobits_section(fp, u, BRKCC_SEC_TBSS);
	}
	print_aliases(fp, u);
	if (fp != stdout)
		fclose(fp);
}
