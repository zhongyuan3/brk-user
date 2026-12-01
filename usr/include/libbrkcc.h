#ifndef _LIBBRKCC_H
#define _LIBBRKCC_H

#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * Public compiler-core API.  Types, functions and global variables use the
 * brkcc_ prefix; enum constants use BRKCC_.
 */

/* ------------------------------------------------------------------ */
/* basic utilities                                                     */
/* ------------------------------------------------------------------ */

struct brkcc_buf {
	unsigned char *data;
	int len;
	int cap;
};

void brkcc_fatal(const char *fmt, ...)
	__attribute__((noreturn, format(printf, 1, 2)));
void *brkcc_xmalloc(size_t n);
void *brkcc_xcalloc(size_t n, size_t sz);
void *brkcc_xrealloc(void *p, size_t n);
char *brkcc_xstrndup(const char *s, size_t n);
char *brkcc_xstrdup(const char *s);
int brkcc_align_to(int n, int a);

void brkcc_buf_init(struct brkcc_buf *b);
void brkcc_buf_grow(struct brkcc_buf *b, int need);
void brkcc_buf_byte(struct brkcc_buf *b, int c);
void brkcc_buf_u32(struct brkcc_buf *b, unsigned int v);
void brkcc_buf_u64(struct brkcc_buf *b, unsigned long v);
void brkcc_buf_pad(struct brkcc_buf *b, int n);
int brkcc_buf_align(struct brkcc_buf *b, int a);

/* ------------------------------------------------------------------ */
/* lexer                                                               */
/* ------------------------------------------------------------------ */

enum {
	BRKCC_TK_EOF = 0,
	BRKCC_TK_IDENT,
	BRKCC_TK_NUM,
	BRKCC_TK_FLOAT,
	BRKCC_TK_STR,
	BRKCC_TK_PUNCT,
};

struct brkcc_token {
	int kind;
	char *text;
	long val;
	double fval;
	bool is_float32; /* BRKCC_TK_FLOAT with an f/F suffix */
	bool is_imag;    /* floating literal with an i/j suffix */
	bool int_unsigned;
	int int_long; /* number of L suffixes, capped at 2 */
	int int_base; /* 8, 10 or 16 for integer literals */
	unsigned char *str;
	int str_len;
	int str_width; /* 1, 2 or 4 bytes per code unit */
	int line;
	int col;
};

extern struct brkcc_token *brkcc_tokens;
extern int brkcc_ntokens;

void brkcc_lex_all(const char *src, int len);
bool brkcc_starts_ident(int c);
bool brkcc_is_ident_char(int c);
void brkcc_reset_lexer_state(void);

/* ------------------------------------------------------------------ */
/* preprocessor                                                        */
/* ------------------------------------------------------------------ */

void brkcc_pp_add_inc_path(const char *path);
void brkcc_pp_add_inc_path_after(const char *path);
void brkcc_pp_set_std(const char *std);
void brkcc_record_cli_macro(bool undef, const char *arg);
void brkcc_apply_cli_macros(void);
int brkcc_try_read_file(const char *path, char **out, int *out_len);
char *brkcc_preprocess(const char *path, const char *src, int len, int *out_len);
void brkcc_reset_pp_state(void);

/* ------------------------------------------------------------------ */
/* types                                                               */
/* ------------------------------------------------------------------ */

enum {
	BRKCC_TY_VOID = 0,
	BRKCC_TY_CHAR,
	BRKCC_TY_SHORT,
	BRKCC_TY_INT,
	BRKCC_TY_LONG,
	BRKCC_TY_BOOL,
	BRKCC_TY_FLOAT,
	BRKCC_TY_DOUBLE,
	BRKCC_TY_PTR,
	BRKCC_TY_ARRAY,
	BRKCC_TY_FUNC,
	BRKCC_TY_STRUCT,
	BRKCC_TY_UNION,
	BRKCC_TY_PLACEHOLDER,
};

struct brkcc_obj;
struct brkcc_node;

struct brkcc_param {
	char *name;
	struct brkcc_type *ty;
	struct brkcc_obj *obj; /* set only while generating a definition */
};

struct brkcc_member {
	char *name;
	struct brkcc_type *ty;
	int offset;
	int bit_offset;
	int bit_width; /* 0 means a normal member, -1 a zero-width marker */
	int bit_access; /* bytes touched by a bit-field access */
};

#define BRKCC_QUAL_CONST 1u
#define BRKCC_QUAL_VOLATILE 2u
#define BRKCC_QUAL_RESTRICT 4u

struct brkcc_type {
	int kind;
	int size;
	int align;
	unsigned int quals;
	bool is_unsigned;
	bool is_complete;
	bool is_vla;
	bool is_packed;
	bool is_complex;
	bool is_plain_char;
	bool is_long_long;
	bool old_style;
	int attr_align;
	struct brkcc_type *base;
	int array_len;
	struct brkcc_node *vla_len;
	struct brkcc_param *params;
	int nparams;
	bool variadic;
	struct brkcc_member *members;
	int nmembers;
	char *tag;
	struct brkcc_type *unqual;
	void *param_tags;
};

extern struct brkcc_type *brkcc_ty_void;
extern struct brkcc_type *brkcc_ty_char;
extern struct brkcc_type *brkcc_ty_schar;
extern struct brkcc_type *brkcc_ty_uchar;
extern struct brkcc_type *brkcc_ty_short;
extern struct brkcc_type *brkcc_ty_ushort;
extern struct brkcc_type *brkcc_ty_int;
extern struct brkcc_type *brkcc_ty_uint;
extern struct brkcc_type *brkcc_ty_long;
extern struct brkcc_type *brkcc_ty_ulong;
extern struct brkcc_type *brkcc_ty_llong;
extern struct brkcc_type *brkcc_ty_ullong;
extern struct brkcc_type *brkcc_ty_bool;
extern struct brkcc_type *brkcc_ty_float;
extern struct brkcc_type *brkcc_ty_double;
extern struct brkcc_type *brkcc_ty_cfloat;
extern struct brkcc_type *brkcc_ty_cdouble;

struct brkcc_type *brkcc_new_type(int kind, int size, int align, bool uns);
struct brkcc_type *brkcc_ty_ptr(struct brkcc_type *base);
struct brkcc_type *brkcc_qualify(struct brkcc_type *ty, unsigned int quals);
struct brkcc_type *brkcc_unqualify(struct brkcc_type *ty);
struct brkcc_type *brkcc_ty_complex(struct brkcc_type *base);
struct brkcc_type *brkcc_ty_array(struct brkcc_type *base, int len);
struct brkcc_type *brkcc_ty_vla(struct brkcc_type *base,
				struct brkcc_node *len);
struct brkcc_type *brkcc_ty_func(struct brkcc_type *ret, struct brkcc_param *params, int n,
		     bool variadic);
struct brkcc_type *brkcc_new_aggregate_type(int kind, const char *tag);
void brkcc_init_types(void);
bool brkcc_is_integer(struct brkcc_type *t);
bool brkcc_is_float(struct brkcc_type *t);
bool brkcc_is_complex(struct brkcc_type *t);
bool brkcc_is_arith(struct brkcc_type *t);
bool brkcc_is_ptr_like(struct brkcc_type *t);
bool brkcc_is_aggregate(struct brkcc_type *t);
bool brkcc_is_scalar(struct brkcc_type *t);
struct brkcc_type *brkcc_decay(struct brkcc_type *t);

/* ------------------------------------------------------------------ */
/* AST                                                                 */
/* ------------------------------------------------------------------ */

enum {
	BRKCC_ND_NULL = 0,
	BRKCC_ND_MEMZERO,
	BRKCC_ND_NUM,
	BRKCC_ND_FLOAT,
	BRKCC_ND_STR,
	BRKCC_ND_VAR,
	BRKCC_ND_ADD,
	BRKCC_ND_SUB,
	BRKCC_ND_MUL,
	BRKCC_ND_DIV,
	BRKCC_ND_MOD,
	BRKCC_ND_BITAND,
	BRKCC_ND_BITOR,
	BRKCC_ND_BITXOR,
	BRKCC_ND_SHL,
	BRKCC_ND_SHR,
	BRKCC_ND_EQ,
	BRKCC_ND_NE,
	BRKCC_ND_LT,
	BRKCC_ND_LE,
	BRKCC_ND_GT,
	BRKCC_ND_GE,
	BRKCC_ND_LOGAND,
	BRKCC_ND_LOGOR,
	BRKCC_ND_ASSIGN,
	BRKCC_ND_OPASSIGN,
	BRKCC_ND_PREINC,
	BRKCC_ND_POSTINC,
	BRKCC_ND_NEG,
	BRKCC_ND_NOT,
	BRKCC_ND_BITNOT,
	BRKCC_ND_ADDR,
	BRKCC_ND_DEREF,
	BRKCC_ND_MEMBER,
	BRKCC_ND_CALL,
	BRKCC_ND_CAST,
	BRKCC_ND_COND,
	BRKCC_ND_COMMA,
	BRKCC_ND_STMT_EXPR,
	BRKCC_ND_LABEL_ADDR,
	BRKCC_ND_COMPOUND,
	BRKCC_ND_VLA_ALLOC,
	BRKCC_ND_SIZEOF_VLA,
	BRKCC_ND_VA_ARG,
	BRKCC_ND_BSWAP,
	BRKCC_ND_CLZ,
	BRKCC_ND_CTZ,
	BRKCC_ND_POPCOUNT,
	BRKCC_ND_RETURN,
	BRKCC_ND_IF,
	BRKCC_ND_WHILE,
	BRKCC_ND_FOR,
	BRKCC_ND_DO,
	BRKCC_ND_BLOCK,
	BRKCC_ND_EXPR_STMT,
	BRKCC_ND_BREAK,
	BRKCC_ND_CONTINUE,
	BRKCC_ND_SWITCH,
	BRKCC_ND_CASE,
	BRKCC_ND_DEFAULT,
	BRKCC_ND_GOTO,
	BRKCC_ND_GOTO_EXPR,
	BRKCC_ND_LABEL,
	BRKCC_ND_COMPLEX_CONST,
	BRKCC_ND_COMPLEX_MAKE,
	BRKCC_ND_FFS,
	BRKCC_ND_PARITY,
	BRKCC_ND_OVF,
	BRKCC_ND_FABS,
	BRKCC_ND_COPYSIGN,
	BRKCC_ND_TRAP,
	BRKCC_ND_ABS,
};

struct brkcc_sym;
struct brkcc_case_entry;

struct brkcc_node {
	int kind;
	struct brkcc_type *ty;
	struct brkcc_type *aux_ty;
	struct brkcc_node *lhs;
	struct brkcc_node *rhs;
	struct brkcc_node *cond;
	struct brkcc_node *then;
	struct brkcc_node *els;
	struct brkcc_node *init;
	struct brkcc_node *inc;
	struct brkcc_node *body;
	struct brkcc_node *next;
	struct brkcc_node **args;
	int nargs;
	struct brkcc_obj *var;
	struct brkcc_node *callee;
	struct brkcc_sym *sym;
	struct brkcc_case_entry *cases;
	char *label_name;
	long val;
	double fval;
	double fval_im;
	int member_offset;
	int bit_offset;
	int bit_width;
	int bit_access;
	bool case_unsigned;
	struct brkcc_obj *ret_tmp;  /* hidden result temporary for aggregate calls */
	struct brkcc_obj **arg_temps; /* per-argument aggregate copies, or NULL */
	int case_label;
};

struct brkcc_case_entry {
	struct brkcc_node *node;
	long val;
	long val_hi;
	bool is_default;
	struct brkcc_case_entry *next;
};

struct brkcc_node *brkcc_new_node(int kind);
struct brkcc_node *brkcc_new_num(long val);
struct brkcc_node *brkcc_new_num_type(long val, struct brkcc_type *ty);
struct brkcc_node *brkcc_new_float(double val, struct brkcc_type *ty);
struct brkcc_node *brkcc_new_var_node(struct brkcc_obj *var);

/* ------------------------------------------------------------------ */
/* symbols and scopes                                                  */
/* ------------------------------------------------------------------ */

enum {
	BRKCC_SEC_TEXT = 0,
	BRKCC_SEC_RODATA,
	BRKCC_SEC_DATA,
	BRKCC_SEC_BSS,
	BRKCC_SEC_INIT_ARRAY,
	BRKCC_SEC_FINI_ARRAY,
	BRKCC_SEC_TDATA,
	BRKCC_SEC_TBSS,
	BRKCC_SEC_COUNT,
};

struct brkcc_data_reloc {
	int sec;    /* target section when attached to a unit */
	int offset;
	int size;   /* 1, 2, 4 or 8 bytes */
	int kind;   /* BRKCC_DR_* */
	struct brkcc_sym *sym;
	long addend;
	struct brkcc_data_reloc *next;
};

struct brkcc_sym {
	char *name;
	int sec;
	int offset;
	int size;
	int align;
	bool defined;
	bool is_static;
	bool is_weak;
	bool is_tls;
	bool is_label;
	bool is_compound_literal;
	char *alias_name;
	int visibility;
	unsigned long addr;
	unsigned char *init;
	struct brkcc_data_reloc *drel;
	struct brkcc_sym *next;
};

struct brkcc_obj {
	char *name;
	struct brkcc_type *ty;
	bool is_local;
	bool is_function;
	bool defined;
	bool is_tentative;
	bool is_vla;
	int offset;
	bool is_param;
	int param_index;
	struct brkcc_sym *sym;
	struct brkcc_obj *fn_origin;
	struct brkcc_node *body;
	struct brkcc_obj *va_area;
	struct brkcc_obj *ret_ptr; /* hidden aggregate-return pointer */
	int frame_size;
	struct brkcc_obj *next;
};

extern struct brkcc_obj *brkcc_globals;
extern struct brkcc_sym *brkcc_syms;
extern struct brkcc_sym *brkcc_sym_tail;
extern int brkcc_unit_id;

struct brkcc_scope {
	struct brkcc_obj *vars;
	struct brkcc_scope *parent;
};

extern struct brkcc_scope *brkcc_scope;
extern int brkcc_locals_size;

struct brkcc_sym *brkcc_new_sym(const char *name, int sec, int size, int align);
struct brkcc_sym *brkcc_label_sym(const char *fn, const char *label,
				  bool create);
void brkcc_make_local_sym(struct brkcc_sym *s);
struct brkcc_obj *brkcc_find_global(const char *name);
struct brkcc_obj *brkcc_new_global(const char *name, struct brkcc_type *ty);
void brkcc_enter_scope(void);
void brkcc_leave_scope(void);
struct brkcc_obj *brkcc_find_local(const char *name);
struct brkcc_obj *brkcc_new_local(const char *name, struct brkcc_type *ty, bool is_param,
		      int param_index);
void brkcc_register_local_obj(struct brkcc_obj *o);

/* ------------------------------------------------------------------ */
/* instruction encoding                                                */
/* ------------------------------------------------------------------ */

enum {
	BRKCC_X0 = 0,
	BRKCC_RA = 1,
	BRKCC_SP = 2,
	BRKCC_T0 = 5,
	BRKCC_T1 = 6,
	BRKCC_T2 = 7,
	BRKCC_T3 = 28,
	BRKCC_S0 = 8,
	BRKCC_S1 = 9,
	BRKCC_A0 = 10,
	BRKCC_A1 = 11,
	BRKCC_A2 = 12,
	BRKCC_T6 = 31,
	BRKCC_F0 = 0,
	BRKCC_F1 = 1,
	BRKCC_F2 = 2,
	BRKCC_F3 = 3,
	BRKCC_F4 = 4,
	BRKCC_F5 = 5,
	BRKCC_F6 = 6,
	BRKCC_F7 = 7,
};

extern struct brkcc_buf brkcc_code;

void brkcc_emit32(unsigned int x);
unsigned int brkcc_enc_r(int f7, int rs2, int rs1, int f3, int rd, int op);
unsigned int brkcc_enc_i(int op, int rd, int f3, int rs1, int imm);
unsigned int brkcc_enc_s(int op, int f3, int rs1, int rs2, int imm);
unsigned int brkcc_enc_b(int op, int f3, int rs1, int rs2, int imm);
unsigned int brkcc_enc_u(int op, int rd, int imm20);
unsigned int brkcc_enc_j(int op, int rd, int imm);
void brkcc_i_addi(int rd, int rs, int imm);
void brkcc_i_addiw(int rd, int rs, int imm);
void brkcc_i_lui(int rd, int imm20);
void brkcc_i_ld(int rd, int rs, int imm);
void brkcc_i_sd(int rs2, int rs1, int imm);
void brkcc_i_lw(int rd, int rs, int imm);
void brkcc_i_lwu(int rd, int rs, int imm);
void brkcc_i_sw(int rs2, int rs1, int imm);
void brkcc_i_lh(int rd, int rs, int imm);
void brkcc_i_lhu(int rd, int rs, int imm);
void brkcc_i_sh(int rs2, int rs1, int imm);
void brkcc_i_lb(int rd, int rs, int imm);
void brkcc_i_lbu(int rd, int rs, int imm);
void brkcc_i_sb(int rs2, int rs1, int imm);
void brkcc_i_r(int f7, int f3, int rd, int rs1, int rs2);
void brkcc_i_mv(int rd, int rs);
void brkcc_i_seqz(int rd, int rs);
void brkcc_i_snez(int rd, int rs);
void brkcc_i_ret(void);
void brkcc_i_ecall(void);
void brkcc_i_li(int rd, long val);
void brkcc_i_bf(int f3, int rs1, int rs2, int imm);

/* ------------------------------------------------------------------ */
/* labels, relocations and units                                       */
/* ------------------------------------------------------------------ */

struct brkcc_fixup {
	int pos;
	int label;
	struct brkcc_fixup *next;
};

struct brkcc_reloc {
	int pos;
	int kind;
	struct brkcc_sym *sym;
	long addend;
	int got_index;
	int tls_gd_index;
	struct brkcc_reloc *next;
};

enum {
	BRKCC_R_HI20 = 0,
	BRKCC_R_LO12I,
	BRKCC_R_JAL,
	BRKCC_R_LO12S,
	BRKCC_R_BRANCH,
	BRKCC_R_CALL,      /* AUIPC + JALR */
	BRKCC_R_PCREL_HI20,
	BRKCC_R_PCREL_LO12I,
	BRKCC_R_PCREL_LO12S,
	BRKCC_R_GOT_HI20,
	BRKCC_R_RVC_BRANCH,
	BRKCC_R_RVC_JUMP,
	BRKCC_R_TPREL_HI20,
	BRKCC_R_TPREL_LO12I,
	BRKCC_R_TPREL_LO12S,
	BRKCC_R_CALL_PLT,
	BRKCC_R_TLS_GD_HI20,
	BRKCC_R_TLS_IE_HI20,
	BRKCC_R_TPREL_ADD,
};

enum {
	BRKCC_DR_ABS = 0,
	BRKCC_DR_PCREL,
	BRKCC_DR_ADD,
	BRKCC_DR_SUB,
	BRKCC_DR_SET,
};

struct brkcc_unit {
	unsigned char *code;
	int code_len;
	struct brkcc_sym *syms;
	struct brkcc_reloc *relocs;
	unsigned char *rodata;
	int rodata_len;
	unsigned char *data;
	int data_len;
	int bss_len;
	unsigned char *init_array;
	int init_array_len;
	unsigned char *fini_array;
	int fini_array_len;
	unsigned char *tdata;
	int tdata_len;
	int tbss_len;
	struct brkcc_data_reloc *data_relocs;
	bool uses_rvc;
	unsigned long text_base;
	unsigned long rodata_base;
	unsigned long data_base;
	unsigned long bss_base;
	unsigned long init_array_base;
	unsigned long fini_array_base;
	unsigned long tdata_base;
	unsigned long tbss_base;
	struct brkcc_unit *next;
};

const char *brkcc_section_name(int sec);
bool brkcc_section_is_tls(int sec);
bool brkcc_section_is_nobits(int sec);
int brkcc_section_align(struct brkcc_unit *u, int sec);
unsigned char *brkcc_unit_section(struct brkcc_unit *u, int sec, int *len);

extern struct brkcc_fixup *brkcc_fixups;
extern struct brkcc_reloc *brkcc_relocs;
extern int *brkcc_label_pos;
extern int brkcc_nlabels;
extern struct brkcc_unit *brkcc_units;
extern struct brkcc_unit *brkcc_unit_tail;

int brkcc_new_label(void);
void brkcc_place_label(int id);
void brkcc_jump_if_zero(int reg, int label);
void brkcc_jump_if_nonzero(int reg, int label);
void brkcc_jump_to(int label);
void brkcc_add_fixup(int label);
void brkcc_patch_fixups(void);
void brkcc_add_reloc(int kind, struct brkcc_sym *sym, long addend);
void brkcc_i_la(int rd, struct brkcc_sym *sym, long addend);
void brkcc_i_pcrel_la(int rd, struct brkcc_sym *sym, long addend);
void brkcc_i_got_la(int rd, struct brkcc_sym *sym, long addend);
void brkcc_i_tls_la(int rd, struct brkcc_sym *sym, long addend);
void brkcc_i_tls_gd_la(int rd, struct brkcc_sym *sym, long addend);
void brkcc_i_tls_ie_la(int rd, struct brkcc_sym *sym, long addend);
void brkcc_i_call_sym(struct brkcc_sym *sym);
void brkcc_i_call_plt_sym(struct brkcc_sym *sym);
unsigned int brkcc_rd_of(unsigned int ins);
unsigned int brkcc_rs1_of(unsigned int ins);
void brkcc_reset_emit_state(void);

/* Structured assembler: instruction records -> encoded text section. */
void brkcc_asm_finalize(void);
void brkcc_asm_print_unit(const char *path);

/* Text assembler: .s source -> struct brkcc_unit -> object file. */
void brkcc_assemble_file(const char *in_path, const char *out_path, bool cco2);

/* ------------------------------------------------------------------ */
/* parser                                                              */
/* ------------------------------------------------------------------ */

void brkcc_parse_translation_unit(void);
void brkcc_reset_parser_state(void);

/* ------------------------------------------------------------------ */
/* code generation                                                     */
/* ------------------------------------------------------------------ */

void brkcc_gen_function(struct brkcc_obj *fn);
void brkcc_gen_runtime(void);
void brkcc_gen_start(struct brkcc_sym *main_sym);
void brkcc_reset_codegen_state(void);
extern bool brkcc_cc_hosted;
extern bool brkcc_pic;
enum {
	BRKCC_TLS_LOCAL_EXEC = 0,
	BRKCC_TLS_GLOBAL_DYNAMIC,
	BRKCC_TLS_INITIAL_EXEC,
};
extern int brkcc_tls_model;
enum { BRKCC_STV_DEFAULT = 0, BRKCC_STV_INTERNAL, BRKCC_STV_HIDDEN,
       BRKCC_STV_PROTECTED };

void brkcc_set_hosted_mode(bool hosted);
void brkcc_set_pic_mode(bool pic);
void brkcc_set_tls_model(int model);
void brkcc_set_pie_mode(bool pie);

/* ------------------------------------------------------------------ */
/* ELF writer and linker                                               */
/* ------------------------------------------------------------------ */

void brkcc_finalize_unit(void);
void brkcc_make_runtime_refs(void);
void brkcc_write_object(const char *path, struct brkcc_unit *u);
struct brkcc_unit *brkcc_read_object(const char *path);
void brkcc_write_elf_object(const char *path, struct brkcc_unit *u);
struct brkcc_unit *brkcc_read_elf_object(const char *path, const unsigned char *buf,
			     int len);

/* static archives (ar) */
struct brkcc_archive;
struct brkcc_archive *brkcc_open_archive(const char *path);
bool brkcc_archive_has_symbol(struct brkcc_archive *a, const char *name);
bool brkcc_archive_load_symbol(struct brkcc_archive *a, const char *name);
void brkcc_link_and_write(const char *path);

/* Linker driver helpers. */
void brkcc_ld_add_library(const char *name);
void brkcc_ld_set_shared(bool shared);
void brkcc_ld_set_dynamic_interp(const char *path);
void brkcc_ld_set_soname(const char *name);
void brkcc_ld_set_rpath(const char *path);
void brkcc_ld_set_symbolic(bool symbolic);
void brkcc_ld_add_lib_dir(const char *dir);
void brkcc_ld_resolve_libraries(void);

#endif
