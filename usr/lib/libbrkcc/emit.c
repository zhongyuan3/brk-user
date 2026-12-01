#include <libbrkcc.h>

struct brkcc_buf brkcc_code;
struct brkcc_fixup *brkcc_fixups;
struct brkcc_reloc *brkcc_relocs;
int *brkcc_label_pos;
int brkcc_nlabels;
struct brkcc_unit *brkcc_units;
struct brkcc_unit *brkcc_unit_tail;

/*
 * Parallel instruction record list used by the structured assembler.
 * asm.c reads these records for -S output and re-encoding; the byte
 * stream in struct brkcc_buf brkcc_code stays authoritative for finalize_unit,
 * which keeps this branch usable while main.c does not yet call
 * brkcc_asm_finalize().
 */
unsigned int *brkcc_asm_records;
int brkcc_asm_nrecords;
static int asm_record_cap;

static void record_insn(unsigned int x)
{
	if (brkcc_asm_nrecords == asm_record_cap) {
		asm_record_cap = asm_record_cap ? asm_record_cap * 2 : 256;
		brkcc_asm_records = brkcc_xrealloc(brkcc_asm_records,
				       (size_t)asm_record_cap *
					       sizeof(*brkcc_asm_records));
	}
	brkcc_asm_records[brkcc_asm_nrecords++] = x;
}

void brkcc_emit32(unsigned int x)
{
	record_insn(x);
	brkcc_buf_u32(&brkcc_code, x);
}

unsigned int brkcc_enc_r(int f7, int rs2, int rs1, int f3, int rd, int op)
{
	return ((unsigned int)f7 << 25) | ((unsigned int)rs2 << 20) |
	       ((unsigned int)rs1 << 15) | ((unsigned int)f3 << 12) |
	       ((unsigned int)rd << 7) | (unsigned int)op;
}

unsigned int brkcc_enc_i(int op, int rd, int f3, int rs1, int imm)
{
	return ((unsigned int)(imm & 0xfff) << 20) | ((unsigned int)rs1 << 15) |
	       ((unsigned int)f3 << 12) | ((unsigned int)rd << 7) |
	       (unsigned int)op;
}

unsigned int brkcc_enc_s(int op, int f3, int rs1, int rs2, int imm)
{
	unsigned int u = (unsigned int)(imm & 0xfff);

	return ((u >> 5) << 25) | ((unsigned int)rs2 << 20) |
	       ((unsigned int)rs1 << 15) | ((unsigned int)f3 << 12) |
	       ((u & 0x1f) << 7) | (unsigned int)op;
}

unsigned int brkcc_enc_b(int op, int f3, int rs1, int rs2, int imm)
{
	unsigned int u = (unsigned int)imm;

	return (((u >> 12) & 1) << 31) | (((u >> 5) & 0x3f) << 25) |
	       ((unsigned int)rs2 << 20) | ((unsigned int)rs1 << 15) |
	       ((unsigned int)f3 << 12) | (((u >> 1) & 0xf) << 8) |
	       (((u >> 11) & 1) << 7) | (unsigned int)op;
}

unsigned int brkcc_enc_u(int op, int rd, int imm20)
{
	return ((unsigned int)(imm20 & 0xfffff) << 12) |
	       ((unsigned int)rd << 7) | (unsigned int)op;
}

unsigned int brkcc_enc_j(int op, int rd, int imm)
{
	unsigned int u = (unsigned int)imm;

	return (((u >> 20) & 1) << 31) | (((u >> 1) & 0x3ff) << 21) |
	       (((u >> 11) & 1) << 20) | (((u >> 12) & 0xff) << 12) |
	       ((unsigned int)rd << 7) | (unsigned int)op;
}

void brkcc_i_addi(int rd, int rs, int imm)
{
	if (imm >= -2048 && imm <= 2047) {
		brkcc_emit32(brkcc_enc_i(0x13, rd, 0, rs, imm));
	} else {
		/* li T6, imm; add rd, rs, T6 */
		brkcc_emit32(brkcc_enc_i(0x13, BRKCC_T6, 0, BRKCC_X0, 0));
		{
			unsigned long u = (unsigned long)imm;
			int i;

			for (i = 7; i >= 0; i--) {
				brkcc_emit32(brkcc_enc_i(0x13, BRKCC_T6, 1, BRKCC_T6, 8)); /* slli */
				brkcc_emit32(brkcc_enc_i(0x13, BRKCC_T6, 6, BRKCC_T6,
					     (int)((u >> (i * 8)) & 0xff)));
			}
		}
		brkcc_emit32(brkcc_enc_r(0, BRKCC_T6, rs, 0, rd, 0x33)); /* add */
	}
}

void brkcc_i_addiw(int rd, int rs, int imm)
{
	brkcc_emit32(brkcc_enc_i(0x1b, rd, 0, rs, imm));
}

void brkcc_i_lui(int rd, int imm20)
{
	brkcc_emit32(brkcc_enc_u(0x37, rd, imm20));
}

void brkcc_i_ld(int rd, int rs, int imm)
{
	brkcc_emit32(brkcc_enc_i(0x03, rd, 3, rs, imm));
}

void brkcc_i_sd(int rs2, int rs1, int imm)
{
	brkcc_emit32(brkcc_enc_s(0x23, 3, rs1, rs2, imm));
}

void brkcc_i_lw(int rd, int rs, int imm)
{
	brkcc_emit32(brkcc_enc_i(0x03, rd, 2, rs, imm));
}

void brkcc_i_lwu(int rd, int rs, int imm)
{
	brkcc_emit32(brkcc_enc_i(0x03, rd, 6, rs, imm));
}

void brkcc_i_sw(int rs2, int rs1, int imm)
{
	brkcc_emit32(brkcc_enc_s(0x23, 2, rs1, rs2, imm));
}

void brkcc_i_lh(int rd, int rs, int imm)
{
	brkcc_emit32(brkcc_enc_i(0x03, rd, 1, rs, imm));
}

void brkcc_i_lhu(int rd, int rs, int imm)
{
	brkcc_emit32(brkcc_enc_i(0x03, rd, 5, rs, imm));
}

void brkcc_i_sh(int rs2, int rs1, int imm)
{
	brkcc_emit32(brkcc_enc_s(0x23, 1, rs1, rs2, imm));
}

void brkcc_i_lb(int rd, int rs, int imm)
{
	brkcc_emit32(brkcc_enc_i(0x03, rd, 0, rs, imm));
}

void brkcc_i_lbu(int rd, int rs, int imm)
{
	brkcc_emit32(brkcc_enc_i(0x03, rd, 4, rs, imm));
}

void brkcc_i_sb(int rs2, int rs1, int imm)
{
	brkcc_emit32(brkcc_enc_s(0x23, 0, rs1, rs2, imm));
}

void brkcc_i_r(int f7, int f3, int rd, int rs1, int rs2)
{
	brkcc_emit32(brkcc_enc_r(f7, rs2, rs1, f3, rd, 0x33));
}

void brkcc_i_mv(int rd, int rs)
{
	brkcc_i_addi(rd, rs, 0);
}

void brkcc_i_seqz(int rd, int rs)
{
	brkcc_emit32(brkcc_enc_i(0x13, rd, 3, rs, 1)); /* sltiu rd, rs, 1 */
}

void brkcc_i_snez(int rd, int rs)
{
	brkcc_emit32(brkcc_enc_r(0, rs, BRKCC_X0, 3, rd, 0x33)); /* sltu rd, x0, rs */
}

void brkcc_i_ret(void)
{
	brkcc_emit32(brkcc_enc_i(0x67, BRKCC_X0, 0, BRKCC_RA, 0)); /* jalr x0, 0(ra) */
}

void brkcc_i_ecall(void)
{
	brkcc_emit32(0x00000073);
}

void brkcc_i_li(int rd, long val)
{
	unsigned long u = (unsigned long)val;

	if (val >= -2048 && val <= 2047) {
		brkcc_emit32(brkcc_enc_i(0x13, rd, 0, BRKCC_X0, (int)val));
		return;
	}
	if (val >= -2147483648L && val <= 2147483647L) {
		long hi = ((long)val + 0x800) >> 12;
		long lo = (long)val - (hi << 12);

		brkcc_i_lui(rd, (int)hi);
		brkcc_i_addiw(rd, rd, (int)lo);
		return;
	}
	brkcc_emit32(brkcc_enc_i(0x13, rd, 0, BRKCC_X0, 0));
	for (int i = 7; i >= 0; i--) {
		brkcc_emit32(brkcc_enc_i(0x13, rd, 1, rd, 8)); /* slli */
		brkcc_emit32(brkcc_enc_i(0x13, rd, 6, rd,
			     (int)((u >> (i * 8)) & 0xff))); /* ori */
	}
}

void brkcc_i_bf(int f3, int rs1, int rs2, int imm)
{
	brkcc_emit32(brkcc_enc_b(0x63, f3, rs1, rs2, imm));
}

int brkcc_new_label(void)
{
	int id = brkcc_nlabels++;

	brkcc_label_pos = brkcc_xrealloc(brkcc_label_pos, (size_t)brkcc_nlabels * sizeof(*brkcc_label_pos));
	brkcc_label_pos[id] = -1;
	return id;
}

void brkcc_place_label(int id)
{
	brkcc_label_pos[id] = brkcc_code.len;
}

void brkcc_add_fixup(int label)
{
	struct brkcc_fixup *f = brkcc_xcalloc(1, sizeof(*f));

	f->pos = brkcc_code.len;
	f->label = label;
	f->next = brkcc_fixups;
	brkcc_fixups = f;
	brkcc_emit32(brkcc_enc_j(0x6f, BRKCC_X0, 0));
}

void brkcc_jump_if_zero(int reg, int label)
{
	brkcc_i_bf(1, reg, BRKCC_X0, 8); /* bne reg, x0, +8 */
	brkcc_add_fixup(label);
}

void brkcc_jump_if_nonzero(int reg, int label)
{
	brkcc_i_bf(0, reg, BRKCC_X0, 8); /* beq reg, x0, +8 */
	brkcc_add_fixup(label);
}

void brkcc_jump_to(int label)
{
	brkcc_add_fixup(label);
}

static void write_insn(int pos, unsigned int ins)
{
	if (pos < 0 || pos % 4 != 0 || pos + 4 > brkcc_code.len)
		brkcc_fatal("internal error: instruction record out of range");
	brkcc_code.data[pos + 0] = (unsigned char)(ins & 0xff);
	brkcc_code.data[pos + 1] = (unsigned char)((ins >> 8) & 0xff);
	brkcc_code.data[pos + 2] = (unsigned char)((ins >> 16) & 0xff);
	brkcc_code.data[pos + 3] = (unsigned char)((ins >> 24) & 0xff);
	brkcc_asm_records[pos / 4] = ins;
}

void brkcc_patch_fixups(void)
{
	struct brkcc_fixup *f;

	for (f = brkcc_fixups; f; f = f->next) {
		int off;

		if (brkcc_label_pos[f->label] < 0)
			brkcc_fatal("internal error: unresolved label");
		off = brkcc_label_pos[f->label] - f->pos;
		if (off < -(1 << 20) || off >= (1 << 20))
			brkcc_fatal("function too large for jump");
		write_insn(f->pos, brkcc_enc_j(0x6f, BRKCC_X0, off));
	}
	brkcc_fixups = NULL;
}

void brkcc_add_reloc(int kind, struct brkcc_sym *sym, long addend)
{
	struct brkcc_reloc *r = brkcc_xcalloc(1, sizeof(*r));

	r->pos = brkcc_code.len;
	r->kind = kind;
	r->sym = sym;
	r->addend = addend;
	r->next = brkcc_relocs;
	brkcc_relocs = r;
}

void brkcc_i_la(int rd, struct brkcc_sym *sym, long addend)
{
	brkcc_add_reloc(BRKCC_R_HI20, sym, addend);
	brkcc_emit32(brkcc_enc_u(0x37, rd, 0));
	brkcc_add_reloc(BRKCC_R_LO12I, sym, addend);
	brkcc_emit32(brkcc_enc_i(0x13, rd, 0, rd, 0));
}

void brkcc_i_pcrel_la(int rd, struct brkcc_sym *sym, long addend)
{
	static int pcrel_label_id;
	char name[32];
	struct brkcc_sym *label;

	snprintf(name, sizeof(name), ".Laddr%d", pcrel_label_id++);
	label = brkcc_new_sym(name, BRKCC_SEC_TEXT, 0, 4);
	label->defined = true;
	label->is_static = true;
	label->is_label = true;
	label->offset = brkcc_code.len;
	brkcc_add_reloc(BRKCC_R_PCREL_HI20, sym, addend);
	brkcc_emit32(brkcc_enc_u(0x17, rd, 0));
	brkcc_add_reloc(BRKCC_R_PCREL_LO12I, label, 0);
	brkcc_emit32(brkcc_enc_i(0x13, rd, 0, rd, 0));
}

void brkcc_i_got_la(int rd, struct brkcc_sym *sym, long addend)
{
	static int got_label_id;
	char name[32];
	struct brkcc_sym *label;

	snprintf(name, sizeof(name), ".Lgot%d", got_label_id++);
	label = brkcc_new_sym(name, BRKCC_SEC_TEXT, 0, 4);
	label->defined = true;
	label->is_static = true;
	label->is_label = true;
	label->offset = brkcc_code.len;
	brkcc_add_reloc(BRKCC_R_GOT_HI20, sym, addend);
	brkcc_emit32(brkcc_enc_u(0x17, rd, 0)); /* auipc rd, %got_pcrel_hi */
	brkcc_add_reloc(BRKCC_R_PCREL_LO12I, label, 0);
	brkcc_emit32(brkcc_enc_i(0x03, rd, 3, rd, 0)); /* ld rd, 0(rd) */
}

void brkcc_i_tls_gd_la(int rd, struct brkcc_sym *sym, long addend)
{
	static int tls_label_id;
	char name[32];
	struct brkcc_sym *label;

	snprintf(name, sizeof(name), ".Ltls%d", tls_label_id++);
	label = brkcc_new_sym(name, BRKCC_SEC_TEXT, 0, 4);
	label->defined = true;
	label->is_static = true;
	label->is_label = true;
	label->offset = brkcc_code.len;
	brkcc_add_reloc(BRKCC_R_TLS_GD_HI20, sym, addend);
	brkcc_emit32(brkcc_enc_u(0x17, rd, 0));
	brkcc_add_reloc(BRKCC_R_PCREL_LO12I, label, 0);
	brkcc_emit32(brkcc_enc_i(0x13, rd, 0, rd, 0));
}

void brkcc_i_tls_ie_la(int rd, struct brkcc_sym *sym, long addend)
{
	static int tls_ie_label_id;
	char name[32];
	struct brkcc_sym *label;

	snprintf(name, sizeof(name), ".Ltlsie%d", tls_ie_label_id++);
	label = brkcc_new_sym(name, BRKCC_SEC_TEXT, 0, 4);
	label->defined = true;
	label->is_static = true;
	label->is_label = true;
	label->offset = brkcc_code.len;
	brkcc_add_reloc(BRKCC_R_TLS_IE_HI20, sym, addend);
	brkcc_emit32(brkcc_enc_u(0x17, rd, 0));
	brkcc_add_reloc(BRKCC_R_PCREL_LO12I, label, 0);
	brkcc_emit32(brkcc_enc_i(0x03, rd, 3, rd, 0)); /* ld rd, 0(rd) */
	brkcc_i_r(0, 0, rd, rd, 4); /* add rd, rd, tp */
}

void brkcc_i_tls_la(int rd, struct brkcc_sym *sym, long addend)
{
	brkcc_add_reloc(BRKCC_R_TPREL_HI20, sym, addend);
	brkcc_emit32(brkcc_enc_u(0x37, rd, 0));
	/* RISC-V local-exec TLS: lui %tprel_hi; add tp; addi %tprel_lo. */
	brkcc_emit32(brkcc_enc_r(0, 4, rd, 0, rd, 0x33));
	brkcc_add_reloc(BRKCC_R_TPREL_LO12I, sym, addend);
	brkcc_emit32(brkcc_enc_i(0x13, rd, 0, rd, 0));
}

void brkcc_i_call_sym(struct brkcc_sym *sym)
{
	brkcc_add_reloc(BRKCC_R_JAL, sym, 0);
	brkcc_emit32(brkcc_enc_j(0x6f, BRKCC_RA, 0));
}

void brkcc_i_call_plt_sym(struct brkcc_sym *sym)
{
	brkcc_add_reloc(BRKCC_R_CALL_PLT, sym, 0);
	brkcc_emit32(brkcc_enc_u(0x17, BRKCC_RA, 0));
	brkcc_emit32(brkcc_enc_i(0x67, BRKCC_RA, 0, BRKCC_RA, 0));
}

unsigned int brkcc_rd_of(unsigned int ins)
{
	return (ins >> 7) & 0x1f;
}

unsigned int brkcc_rs1_of(unsigned int ins)
{
	return (ins >> 15) & 0x1f;
}

void brkcc_reset_emit_state(void)
{
	brkcc_code.len = 0;
	brkcc_syms = NULL;
	brkcc_sym_tail = NULL;
	brkcc_relocs = NULL;
	brkcc_fixups = NULL;
	brkcc_nlabels = 0;
	brkcc_label_pos = NULL;
	free(brkcc_asm_records);
	brkcc_asm_records = NULL;
	brkcc_asm_nrecords = 0;
	asm_record_cap = 0;
	brkcc_globals = NULL;
	brkcc_scope = NULL;
	brkcc_locals_size = 0;
}
