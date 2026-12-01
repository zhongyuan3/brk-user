#include <libbrkcc.h>

/* ------------------------------------------------------------------ */
/* parser state                                                        */
/* ------------------------------------------------------------------ */

static int tok_pos;

struct switch_ctx {
	struct brkcc_case_entry *cases;
	struct switch_ctx *prev;
	bool unsigned_cases;
};

static struct switch_ctx *switches;

struct label_decl {
	char *name;
	char *internal;
	struct label_decl *next;
};

struct label_scope {
	struct label_decl *decls;
	struct label_scope *prev;
};

static struct label_scope *label_scopes;
static int label_scope_id;

static void label_scope_enter(void)
{
	struct label_scope *s = brkcc_xcalloc(1, sizeof(*s));

	s->prev = label_scopes;
	label_scopes = s;
}

static void label_scope_leave(void)
{
	if (label_scopes)
		label_scopes = label_scopes->prev;
}

static void label_declare(const char *name)
{
	struct label_decl *d;
	char *internal;
	size_t len;

	if (!label_scopes)
		brkcc_fatal("__label__ outside a block");
	for (d = label_scopes->decls; d; d = d->next) {
		if (!strcmp(d->name, name))
			return;
	}
	d = brkcc_xcalloc(1, sizeof(*d));
	d->name = brkcc_xstrdup(name);
	len = strlen(name) + 32;
	internal = brkcc_xmalloc(len);
	snprintf(internal, len, "%s.__l%d", name, label_scope_id++);
	d->internal = internal;
	d->next = label_scopes->decls;
	label_scopes->decls = d;
}

static const char *label_lookup(const char *name)
{
	struct label_scope *s;
	struct label_decl *d;

	for (s = label_scopes; s; s = s->prev) {
		for (d = s->decls; d; d = d->next) {
			if (!strcmp(d->name, name))
				return d->internal;
		}
	}
	return name;
}

/*
 * Calls to functions that are not defined yet are remembered so that a
 * later prototype or definition can give them their real type and argument
 * conversions.  A call made through an implicit declaration whose real
 * return type is floating point or an aggregate is rejected: the enclosing
 * expression was already built assuming an int result and cannot be
 * corrected safely.
 */
struct fn_state {
	struct brkcc_obj *fn;
	bool implicit;
	struct fn_state *next;
};

struct pending_call {
	struct brkcc_node *call;
	struct brkcc_obj *fn;
	bool implicit;
	struct pending_call *next;
};

static struct fn_state *fn_states;
static struct pending_call *pending_calls;

static struct fn_state *fn_state_for(struct brkcc_obj *fn)
{
	struct fn_state *s;

	for (s = fn_states; s; s = s->next) {
		if (s->fn == fn)
			return s;
	}
	s = brkcc_xcalloc(1, sizeof(*s));
	s->fn = fn;
	s->next = fn_states;
	fn_states = s;
	return s;
}

static struct brkcc_token *cur_token(void)
{
	return &brkcc_tokens[tok_pos];
}

static bool is(const char *s)
{
	struct brkcc_token *t = cur_token();

	return (t->kind == BRKCC_TK_IDENT || t->kind == BRKCC_TK_PUNCT) &&
	       t->text && !strcmp(t->text, s);
}

static bool is_kind(int kind)
{
	return cur_token()->kind == kind;
}

static bool consume(const char *s)
{
	if (is(s)) {
		tok_pos++;
		return true;
	}
	return false;
}

static void expect(const char *s)
{
	if (!consume(s))
		brkcc_fatal("%d:%d: expected '%s' near '%s'", cur_token()->line,
		      cur_token()->col, s, cur_token()->text);
}

struct cc_attr {
	bool packed;
	bool weak;
	bool constructor;
	bool destructor;
	int align;
	char *section;
	char *alias;
	char *cleanup;
	char *mode;
	int visibility;
};

static struct brkcc_node *parse_expr(void);
static long eval_const(struct brkcc_node *n);

static int section_attr_kind(const char *name, bool is_tls, bool has_init)
{
	if (!name)
		return is_tls ? (has_init ? BRKCC_SEC_TDATA : BRKCC_SEC_TBSS) :
				(has_init ? BRKCC_SEC_DATA : BRKCC_SEC_BSS);
	if (!strncmp(name, ".rodata", 7) || !strncmp(name, ".srodata", 8))
		return BRKCC_SEC_RODATA;
	if (!strncmp(name, ".init_array", 11))
		return BRKCC_SEC_INIT_ARRAY;
	if (!strncmp(name, ".fini_array", 11))
		return BRKCC_SEC_FINI_ARRAY;
	if (!strncmp(name, ".tdata", 6))
		return BRKCC_SEC_TDATA;
	if (!strncmp(name, ".tbss", 5))
		return BRKCC_SEC_TBSS;
	if (!strncmp(name, ".bss", 4))
		return BRKCC_SEC_BSS;
	if (!strncmp(name, ".data", 5))
		return BRKCC_SEC_DATA;
	brkcc_fatal("unsupported section '%s'", name);
	return BRKCC_SEC_DATA;
}

static void add_array_entry(struct brkcc_sym *fn, int sec)
{
	static int array_id;
	char name[32];
	struct brkcc_sym *s;
	struct brkcc_data_reloc *dr;

	snprintf(name, sizeof(name), ".Larray%d", array_id++);
	s = brkcc_new_sym(name, sec, 8, 8);
	s->defined = true;
	s->is_static = true;
	s->init = brkcc_xcalloc(1, 8);
	dr = brkcc_xcalloc(1, sizeof(*dr));
	dr->sec = sec;
	dr->offset = 0;
	dr->size = 8;
	dr->kind = BRKCC_DR_ABS;
	dr->sym = fn;
	s->drel = dr;
}
static void apply_type_attrs(struct brkcc_type *ty, bool packed, int align);
static struct brkcc_type *apply_mode_attr(struct brkcc_type *ty,
					  const char *mode);


static struct cc_attr parse_attributes(void)
{
	struct cc_attr a = { 0 };

	while (is("__attribute__") || is("__attribute")) {
		int depth = 1;

		tok_pos++;
		expect("(");
		expect("(");
		while (depth > 0) {
			if (is_kind(BRKCC_TK_EOF))
				brkcc_fatal("unterminated __attribute__");
			if (is("packed") || is("__packed__")) {
				a.packed = true;
				tok_pos++;
				continue;
			}
			if (is("weak") || is("__weak__")) {
				a.weak = true;
				tok_pos++;
				continue;
			}
			if (is("constructor") || is("__constructor__")) {
				a.constructor = true;
				tok_pos++;
				continue;
			}
			if (is("destructor") || is("__destructor__")) {
				a.destructor = true;
				tok_pos++;
				continue;
			}
			if (is("cleanup") || is("__cleanup__")) {
				tok_pos++;
				expect("(");
				if (!is_kind(BRKCC_TK_IDENT))
					brkcc_fatal("expected cleanup function name");
				free(a.cleanup);
				a.cleanup = brkcc_xstrdup(cur_token()->text);
				tok_pos++;
				expect(")");
				continue;
			}
			if (is("mode") || is("__mode__")) {
				const char *m;

				tok_pos++;
				expect("(");
				if (!is_kind(BRKCC_TK_IDENT))
					brkcc_fatal("expected mode name");
				m = cur_token()->text;
				if (m[0] == '_' && m[1] == '_') {
					size_t ml = strlen(m);

					m = brkcc_xstrndup(m + 2,
							  ml > 4 ? ml - 4 : 0);
				} else {
					m = brkcc_xstrdup(m);
				}
				free(a.mode);
				a.mode = (char *)m;
				tok_pos++;
				expect(")");
				continue;
			}
			if (is("alias") || is("__alias__")) {
				tok_pos++;
				expect("(");
				if (!is_kind(BRKCC_TK_STR))
					brkcc_fatal("expected alias target string");
				free(a.alias);
				a.alias = brkcc_xstrdup((const char *)cur_token()->str);
				tok_pos++;
				expect(")");
				continue;
			}
			if (is("visibility") || is("__visibility__")) {
				const char *v;

				tok_pos++;
				expect("(");
				if (!is_kind(BRKCC_TK_STR))
					brkcc_fatal("expected visibility string");
				v = (const char *)cur_token()->str;
				if (!strcmp(v, "default"))
					a.visibility = BRKCC_STV_DEFAULT;
				else if (!strcmp(v, "internal"))
					a.visibility = BRKCC_STV_INTERNAL;
				else if (!strcmp(v, "hidden"))
					a.visibility = BRKCC_STV_HIDDEN;
				else if (!strcmp(v, "protected"))
					a.visibility = BRKCC_STV_PROTECTED;
				else
					brkcc_fatal("unknown visibility '%s'", v);
				tok_pos++;
				expect(")");
				continue;
			}
			if (is("section") || is("__section__")) {
				tok_pos++;
				expect("(");
				if (!is_kind(BRKCC_TK_STR))
					brkcc_fatal("expected section name string");
				free(a.section);
				a.section = brkcc_xstrdup((const char *)cur_token()->str);
				tok_pos++;
				expect(")");
				continue;
			}
			if (is("aligned") || is("__aligned__")) {
				tok_pos++;
				if (consume("(")) {
					a.align = (int)eval_const(parse_expr());
					expect(")");
				} else {
					a.align = 16;
				}
				continue;
			}
			if (consume("(")) {
				depth++;
			} else if (consume(")")) {
				depth--;
			} else {
				tok_pos++;
			}
		}
		expect(")");
	}
	return a;
}

/* ---- typedef, tag and enumerator namespaces ---- */

struct typedef_sym {
	char *name;
	struct brkcc_type *ty;
	struct typedef_sym *next;
};

struct tag_sym {
	char *name;
	int kind;
	struct brkcc_type *ty;
	struct tag_sym *next;
};

struct const_sym {
	char *name;
	long val;
	struct const_sym *next;
};

enum {
	TAG_STRUCT = 0,
	TAG_UNION,
	TAG_ENUM,
};

static struct typedef_sym *typedefs;
static struct tag_sym *tags;
static struct const_sym *consts;

struct parser_scope {
	struct tag_sym *tags;
	struct tag_sym *tag_start;
	struct typedef_sym *typedefs;
	struct const_sym *consts;
	struct parser_scope *prev;
};

static struct parser_scope *parser_scopes;
static struct tag_sym *tag_scope_start;
static struct typedef_sym *typedef_scope_start;
static struct const_sym *const_scope_start;

static void parser_scope_enter(void)
{
	struct parser_scope *s = brkcc_xcalloc(1, sizeof(*s));

	s->tags = tags;
	s->tag_start = tag_scope_start;
	s->typedefs = typedefs;
	s->consts = consts;
	s->prev = parser_scopes;
	parser_scopes = s;
	tag_scope_start = tags;
	typedef_scope_start = typedefs;
	const_scope_start = consts;
}

static void parser_scope_leave(void)
{
	struct parser_scope *s = parser_scopes;

	if (!s)
		return;
	tags = s->tags;
	tag_scope_start = s->tag_start;
	typedefs = s->typedefs;
	consts = s->consts;
	typedef_scope_start = s->typedefs;
	const_scope_start = s->consts;
	parser_scopes = s->prev;
}

static struct brkcc_type *find_typedef(const char *name)
{
	struct typedef_sym *t;

	for (t = typedefs; t; t = t->next) {
		if (!strcmp(t->name, name))
			return t->ty;
	}
	return NULL;
}

static void add_typedef(const char *name, struct brkcc_type *ty)
{
	struct typedef_sym *t;

	for (t = typedefs; t != typedef_scope_start; t = t->next) {
		if (!strcmp(t->name, name)) {
			t->ty = ty;
			return;
		}
	}
	t = brkcc_xcalloc(1, sizeof(*t));
	t->name = brkcc_xstrdup(name);
	t->ty = ty;
	t->next = typedefs;
	typedefs = t;
}

static struct brkcc_type *new_tag(int kind, const char *name)
{
	struct brkcc_type *ty;
	struct tag_sym *t;

	if (kind == TAG_ENUM) {
		ty = brkcc_new_type(BRKCC_TY_INT, 4, 4, false);
		ty->is_complete = false;
	} else {
		ty = brkcc_new_aggregate_type(
			kind == TAG_STRUCT ? BRKCC_TY_STRUCT : BRKCC_TY_UNION, name);
	}
	t = brkcc_xcalloc(1, sizeof(*t));
	t->name = brkcc_xstrdup(name);
	t->kind = kind;
	t->ty = ty;
	t->next = tags;
	tags = t;
	return ty;
}

static struct brkcc_type *find_tag(int kind, const char *name)
{
	struct tag_sym *t;

	for (t = tags; t; t = t->next) {
		if (!strcmp(t->name, name)) {
			if (t->kind != kind)
				brkcc_fatal("tag '%s' redeclared as a different kind",
				      name);
			return t->ty;
		}
	}
	return new_tag(kind, name);
}

/* A definition only looks in the current block scope, so a nested
 * struct/union/enum can shadow an outer tag. */
static struct brkcc_type *find_tag_current(int kind, const char *name)
{
	struct tag_sym *t;

	for (t = tags; t != tag_scope_start; t = t->next) {
		if (!strcmp(t->name, name)) {
			if (t->kind != kind)
				brkcc_fatal("tag '%s' redeclared as a different kind",
				      name);
			return t->ty;
		}
	}
	return new_tag(kind, name);
}

static bool find_const(const char *name, long *out)
{
	struct const_sym *c;

	for (c = consts; c; c = c->next) {
		if (!strcmp(c->name, name)) {
			if (out)
				*out = c->val;
			return true;
		}
	}
	return false;
}

static void add_const(const char *name, long val)
{
	struct const_sym *c;

	for (c = consts; c != const_scope_start; c = c->next) {
		if (!strcmp(c->name, name))
			brkcc_fatal("redefinition of enumerator '%s'", name);
	}
	c = brkcc_xcalloc(1, sizeof(*c));
	c->name = brkcc_xstrdup(name);
	c->val = val;
	c->next = consts;
	consts = c;
}

static bool is_typename_at(int pos)
{
	static const char *const names[] = {
		"void",	  "char",   "short", "int",	"long",	   "float",
		"double", "_Bool", "unsigned", "signed", "const", "volatile", "static",
		"extern", "register", "inline", "struct", "union",   "enum",
		"typedef", "__builtin_va_list", "typeof", "__typeof__", "__typeof",
		"__inline__", "__restrict__", "__const__", "__volatile__",
		"_Noreturn", "_Complex", "__complex__", "__auto_type",
		"_Atomic", "typeof_unqual", "__typeof_unqual__",
		"__typeof_unqual",
		"restrict", "_Thread_local", "__thread", "__attribute__",
		"__attribute", "__extension__",
	};

	if (pos < 0 || pos >= brkcc_ntokens || brkcc_tokens[pos].kind != BRKCC_TK_IDENT)
		return false;
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (!strcmp(brkcc_tokens[pos].text, names[i]))
			return true;
	}
	return find_typedef(brkcc_tokens[pos].text) != NULL;
}

static bool is_typename(void)
{
	return is_typename_at(tok_pos);
}

/* ------------------------------------------------------------------ */
/* forward declarations                                                */
/* ------------------------------------------------------------------ */

static struct brkcc_node *parse_expr(void);
static struct brkcc_node *parse_assign(void);
static struct brkcc_node *parse_cond(void);
static struct brkcc_node *parse_stmt(void);
static struct brkcc_node *parse_block(void);
static long eval_const(struct brkcc_node *n);
static double eval_const_double(struct brkcc_node *n);
static struct brkcc_type *parse_declspec(void);
static struct brkcc_node *parse_local_decl(void);
static struct brkcc_type *parse_struct_spec(int kind);
static struct brkcc_type *parse_enum_spec(void);
static void check_function_type(struct brkcc_type *ty, const char *name);
static struct brkcc_obj *new_temp_local(struct brkcc_type *ty);

struct declarator {
	char *name;
	struct brkcc_type *ty;
	bool is_weak;
	bool is_inline;
	bool is_extern;
	bool is_tls;
	char *section;
	bool constructor;
	bool destructor;
	char *alias;
	char *cleanup;
	char *mode;
	char *asm_name;
	int alignas;
	int visibility;
};

static void merge_leading_attrs(struct declarator *d, const struct cc_attr *a)
{
	if (a->weak)
		d->is_weak = true;
	if (a->constructor)
		d->constructor = true;
	if (a->destructor)
		d->destructor = true;
	if (a->section) {
		free(d->section);
		d->section = brkcc_xstrdup(a->section);
	}
	if (a->alias) {
		free(d->alias);
		d->alias = brkcc_xstrdup(a->alias);
	}
	if (a->cleanup) {
		free(d->cleanup);
		d->cleanup = brkcc_xstrdup(a->cleanup);
	}
	if (a->mode)
		d->ty = apply_mode_attr(d->ty, a->mode);
	if (a->visibility)
		d->visibility = a->visibility;
	if (a->packed)
		d->ty->is_packed = true;
	if (a->align) {
		struct brkcc_type *copy = brkcc_xmalloc(sizeof(*copy));

		*copy = *d->ty;
		copy->align = a->align;
		if (copy->size > 0)
			copy->size = brkcc_align_to(copy->size, a->align);
		d->ty = copy;
	}
}

static struct declarator parse_declarator(struct brkcc_type *base, bool abstract_ok);
static struct brkcc_type *parse_type_name(void);
static struct brkcc_node *parse_compound_literal(struct brkcc_type *ty);

/* ------------------------------------------------------------------ */
/* parser helpers                                                      */
/* ------------------------------------------------------------------ */

static bool is_lvalue(struct brkcc_node *n)
{
	if (n->kind == BRKCC_ND_VAR)
		return !n->var->is_function && n->ty->kind != BRKCC_TY_ARRAY &&
		       n->ty->kind != BRKCC_TY_FUNC;
	if (n->kind == BRKCC_ND_MEMBER)
		return n->ty->kind != BRKCC_TY_ARRAY && n->ty->kind != BRKCC_TY_FUNC;
	if (n->kind == BRKCC_ND_COMPOUND)
		return true;
	return n->kind == BRKCC_ND_DEREF && n->ty->kind != BRKCC_TY_ARRAY &&
	       n->ty->kind != BRKCC_TY_FUNC;
}

static struct brkcc_node *new_cast(struct brkcc_node *e, struct brkcc_type *ty)
{
	struct brkcc_node *n = brkcc_new_node(BRKCC_ND_CAST);

	if (e->ty->is_complex || ty->is_complex) {
		if (ty->kind != BRKCC_TY_VOID &&
		    (!brkcc_is_arith(e->ty) || !brkcc_is_arith(ty)))
			brkcc_fatal("invalid complex cast");
	} else if (brkcc_is_aggregate(e->ty) || brkcc_is_aggregate(ty)) {
		if (brkcc_unqualify(e->ty) == brkcc_unqualify(ty))
			return e;
		if (ty->kind == BRKCC_TY_VOID) {
			struct brkcc_node *n = brkcc_new_node(BRKCC_ND_CAST);

			n->lhs = e;
			n->ty = ty;
			return n;
		}
		brkcc_fatal("%d:%d: cannot cast a struct/union value",
			    cur_token()->line, cur_token()->col);
	}
	if (ty->kind == BRKCC_TY_ARRAY || ty->kind == BRKCC_TY_FUNC)
		brkcc_fatal("cannot cast to an array or function type");
	n->lhs = e;
	n->ty = ty;
	if (ty->is_complex && brkcc_scope)
		n->ret_tmp = new_temp_local(ty);
	return n;
}

static struct brkcc_node *cast_node(struct brkcc_node *e, struct brkcc_type *ty)
{
	if (e->ty == ty)
		return e;
	return new_cast(e, ty);
}

static struct brkcc_node *decay_node(struct brkcc_node *e)
{
	if (e->ty->kind == BRKCC_TY_ARRAY || e->ty->kind == BRKCC_TY_FUNC)
		return new_cast(e, brkcc_decay(e->ty));
	return e;
}

static struct brkcc_type *uint_of_size(int size)
{
	return size >= 8 ? brkcc_ty_ulong : brkcc_ty_uint;
}

static struct brkcc_type *int_of_size(int size)
{
	return size >= 8 ? brkcc_ty_long : brkcc_ty_int;
}

static struct brkcc_type *promote_int_type(struct brkcc_type *t)
{
	if (t->kind == BRKCC_TY_BOOL || t->kind == BRKCC_TY_CHAR ||
	    t->kind == BRKCC_TY_SHORT)
		return brkcc_ty_int;
	return t;
}

static struct brkcc_node *promote_node(struct brkcc_node *e)
{
	if (brkcc_is_integer(e->ty))
		return cast_node(e, promote_int_type(e->ty));
	return e;
}

/* Usual arithmetic conversions: only scalar arithmetic types reach here. */
static struct brkcc_type *usual_arith_type(struct brkcc_type *a, struct brkcc_type *b)
{
	if (brkcc_is_float(a) || brkcc_is_float(b)) {
		if (a->kind == BRKCC_TY_DOUBLE || b->kind == BRKCC_TY_DOUBLE)
			return brkcc_ty_double;
		return brkcc_ty_float;
	}
	a = promote_int_type(a);
	b = promote_int_type(b);
	if (a->size < b->size)
		return b;
	if (b->size < a->size)
		return a;
	if (a->is_unsigned || b->is_unsigned)
		return uint_of_size(a->size);
	return int_of_size(a->size);
}

static struct brkcc_type *convert_arith(struct brkcc_node **lhs, struct brkcc_node **rhs)
{
	struct brkcc_type *t = usual_arith_type((*lhs)->ty, (*rhs)->ty);

	*lhs = cast_node(*lhs, t);
	*rhs = cast_node(*rhs, t);
	return t;
}

static struct brkcc_type *complex_common_type(struct brkcc_type *a,
					      struct brkcc_type *b)
{
	bool d = false;

	if (a->is_complex)
		d = a->base->kind == BRKCC_TY_DOUBLE;
	else
		d = a->kind == BRKCC_TY_DOUBLE;
	if (b->is_complex)
		d = d || b->base->kind == BRKCC_TY_DOUBLE;
	else
		d = d || b->kind == BRKCC_TY_DOUBLE;
	return d ? brkcc_ty_cdouble : brkcc_ty_cfloat;
}

static struct brkcc_node *new_complex_zero(struct brkcc_type *ty)
{
	struct brkcc_node *n = brkcc_new_node(BRKCC_ND_COMPLEX_CONST);

	n->fval = 0.0;
	n->fval_im = 0.0;
	n->ty = ty;
	if (brkcc_scope)
		n->ret_tmp = new_temp_local(ty);
	return n;
}

static struct brkcc_node *new_complex_binary(int kind, struct brkcc_node *lhs,
					     struct brkcc_node *rhs)
{
	struct brkcc_node *n;
	struct brkcc_type *cty;

	if (kind != BRKCC_ND_ADD && kind != BRKCC_ND_SUB &&
	    kind != BRKCC_ND_MUL && kind != BRKCC_ND_DIV &&
	    kind != BRKCC_ND_EQ && kind != BRKCC_ND_NE)
		brkcc_fatal("invalid operator on complex values");
	cty = complex_common_type(lhs->ty, rhs->ty);
	lhs = cast_node(lhs, cty);
	rhs = cast_node(rhs, cty);
	if (kind == BRKCC_ND_EQ || kind == BRKCC_ND_NE) {
		n = brkcc_new_node(kind);
		n->lhs = lhs;
		n->rhs = rhs;
		n->ty = brkcc_ty_int;
		if (brkcc_scope)
			n->ret_tmp = new_temp_local(cty);
		return n;
	}
	n = brkcc_new_node(kind);
	n->lhs = lhs;
	n->rhs = rhs;
	n->ty = cty;
	if (brkcc_scope)
		n->ret_tmp = new_temp_local(cty);
	return n;
}

static struct brkcc_node *new_assign(struct brkcc_node *lhs, struct brkcc_node *rhs)
{
	struct brkcc_node *n;
	struct brkcc_type *lt;

	if (!is_lvalue(lhs))
		brkcc_fatal("assignment to non-lvalue");
	rhs = decay_node(rhs);
	lt = lhs->ty;
	n = brkcc_new_node(BRKCC_ND_ASSIGN);
	if (brkcc_is_complex(lt) || brkcc_is_complex(rhs->ty)) {
		if (!brkcc_is_arith(lt) || !brkcc_is_arith(rhs->ty))
			brkcc_fatal("invalid complex assignment");
		rhs = cast_node(rhs, lt);
	} else if (brkcc_is_aggregate(lt) || brkcc_is_aggregate(rhs->ty)) {
		if (!brkcc_is_aggregate(lt) || !brkcc_is_aggregate(rhs->ty) ||
		    lt->size != rhs->ty->size)
			brkcc_fatal("invalid struct/union assignment");
	} else if (lt->kind == BRKCC_TY_PTR) {
		if (brkcc_is_float(rhs->ty))
			brkcc_fatal("cannot assign a floating point value to a pointer");
		rhs = cast_node(rhs, lt);
	} else if (brkcc_is_arith(lt)) {
		if (rhs->ty->kind == BRKCC_TY_PTR)
			brkcc_fatal("cannot assign a pointer to an arithmetic type");
		if (!brkcc_is_arith(rhs->ty))
			brkcc_fatal("invalid assignment operand");
		rhs = cast_node(rhs, lt);
	} else {
		brkcc_fatal("invalid assignment target");
	}
	n->lhs = lhs;
	n->rhs = rhs;
	n->ty = lt;
	return n;
}

static struct brkcc_node *to_cond(struct brkcc_node *e);

static struct brkcc_node *new_binary(int kind, struct brkcc_node *lhs, struct brkcc_node *rhs)
{
	struct brkcc_node *n = brkcc_new_node(kind);
	struct brkcc_type *lt;
	struct brkcc_type *rt;

	lhs = decay_node(lhs);
	rhs = decay_node(rhs);
	lt = lhs->ty;
	rt = rhs->ty;
	if (kind == BRKCC_ND_LOGAND || kind == BRKCC_ND_LOGOR) {
		n->lhs = to_cond(lhs);
		n->rhs = to_cond(rhs);
		n->ty = brkcc_ty_int;
		return n;
	}
	if (brkcc_is_complex(lt) || brkcc_is_complex(rt))
		return new_complex_binary(kind, lhs, rhs);
	if (brkcc_is_aggregate(lt) || brkcc_is_aggregate(rt))
		brkcc_fatal("invalid operands to binary operator");

	if (kind == BRKCC_ND_ADD || kind == BRKCC_ND_SUB) {
		bool lptr = brkcc_is_ptr_like(lt);
		bool rptr = brkcc_is_ptr_like(rt);

		if (lptr && rptr) {
			if (kind == BRKCC_ND_ADD)
				brkcc_fatal("cannot add two pointers");
			n->lhs = lhs;
			n->rhs = rhs;
			n->ty = brkcc_ty_long;
			return n;
		}
		if (lptr || rptr) {
			struct brkcc_type *pt = lptr ? lt : rt;
			struct brkcc_node *idx = lptr ? rhs : lhs;

			if (kind == BRKCC_ND_SUB && !lptr)
				brkcc_fatal("invalid pointer subtraction");
			if (brkcc_is_float(idx->ty))
				brkcc_fatal("invalid floating point operand in pointer arithmetic");
			idx = cast_node(promote_node(idx), brkcc_ty_long);
			if (lptr) {
				n->lhs = lhs;
				n->rhs = idx;
			} else {
				n->lhs = idx;
				n->rhs = rhs;
			}
			n->ty = pt;
			return n;
		}
	}

	if (kind == BRKCC_ND_SHL || kind == BRKCC_ND_SHR) {
		if (!brkcc_is_integer(lt) || !brkcc_is_integer(rt))
			brkcc_fatal("shift operands must be integers");
		n->lhs = promote_node(lhs);
		n->rhs = promote_node(rhs);
		n->ty = n->lhs->ty;
		return n;
	}

	if (brkcc_is_ptr_like(lt) || brkcc_is_ptr_like(rt))
		brkcc_fatal("invalid pointer arithmetic");
	if (brkcc_is_float(lt) || brkcc_is_float(rt)) {
		if (kind != BRKCC_ND_ADD && kind != BRKCC_ND_SUB && kind != BRKCC_ND_MUL &&
		    kind != BRKCC_ND_DIV)
			brkcc_fatal("operator requires integer operands");
		if (!brkcc_is_arith(lt) || !brkcc_is_arith(rt))
			brkcc_fatal("invalid floating point operands");
	}
	n->ty = convert_arith(&lhs, &rhs);
	n->lhs = lhs;
	n->rhs = rhs;
	return n;
}

static struct brkcc_node *new_cmp(int kind, struct brkcc_node *lhs, struct brkcc_node *rhs)
{
	struct brkcc_node *n;

	lhs = decay_node(lhs);
	rhs = decay_node(rhs);
	if (brkcc_is_complex(lhs->ty) || brkcc_is_complex(rhs->ty)) {
		if (kind != BRKCC_ND_EQ && kind != BRKCC_ND_NE)
			brkcc_fatal("invalid comparison of complex values");
		return new_complex_binary(kind, lhs, rhs);
	}
	if (brkcc_is_aggregate(lhs->ty) || brkcc_is_aggregate(rhs->ty))
		brkcc_fatal("cannot compare struct/union values");
	if (brkcc_is_float(lhs->ty) || brkcc_is_float(rhs->ty)) {
		if (!brkcc_is_arith(lhs->ty) || !brkcc_is_arith(rhs->ty))
			brkcc_fatal("cannot compare a floating point value with a pointer");
		convert_arith(&lhs, &rhs);
	} else if (brkcc_is_ptr_like(lhs->ty) || brkcc_is_ptr_like(rhs->ty)) {
		if (brkcc_is_ptr_like(lhs->ty))
			rhs = cast_node(rhs, lhs->ty);
		else
			lhs = cast_node(lhs, rhs->ty);
	} else {
		convert_arith(&lhs, &rhs);
	}
	n = brkcc_new_node(kind);
	n->lhs = lhs;
	n->rhs = rhs;
	n->ty = brkcc_ty_int;
	return n;
}

static struct brkcc_node *to_cond(struct brkcc_node *e)
{
	e = decay_node(e);
	if (brkcc_is_float(e->ty))
		return new_cmp(BRKCC_ND_NE, e, brkcc_new_float(0.0, e->ty));
	if (brkcc_is_complex(e->ty))
		return new_complex_binary(BRKCC_ND_NE, e,
					  new_complex_zero(e->ty));
	if (!brkcc_is_scalar(e->ty))
		brkcc_fatal("scalar value required as a condition");
	return e;
}

static struct brkcc_node *new_unary(int kind, struct brkcc_node *e)
{
	struct brkcc_node *n;
	struct brkcc_type *t;

	if (kind != BRKCC_ND_ADDR && kind != BRKCC_ND_DEREF)
		e = decay_node(e);
	t = e->ty;
	if (kind != BRKCC_ND_DEREF && kind != BRKCC_ND_ADDR &&
	    brkcc_is_aggregate(t) && !brkcc_is_complex(t))
		brkcc_fatal("invalid unary operator on a struct/union value");
	if (kind == BRKCC_ND_NOT && brkcc_is_complex(t))
		return new_complex_binary(BRKCC_ND_NE, e, new_complex_zero(t));
	n = brkcc_new_node(kind);
	switch (kind) {
	case BRKCC_ND_DEREF:
		t = brkcc_decay(e->ty);
		if (t->kind != BRKCC_TY_PTR)
			brkcc_fatal("cannot dereference non-pointer");
		n->lhs = e;
		n->ty = t->base;
		break;
	case BRKCC_ND_ADDR:
		if (e->kind == BRKCC_ND_MEMBER && e->bit_width > 0)
			brkcc_fatal("cannot take the address of a bit-field");
		n->lhs = e;
		n->ty = brkcc_ty_ptr(e->ty);
		break;
	case BRKCC_ND_NEG:
		if (brkcc_is_complex(t)) {
			n->lhs = e;
			n->ty = t;
			if (brkcc_scope)
				n->ret_tmp = new_temp_local(t);
			break;
		}
		if (!brkcc_is_arith(t))
			brkcc_fatal("invalid operand to unary minus");
		e = promote_node(e);
		n->lhs = e;
		n->ty = e->ty;
		break;
	case BRKCC_ND_NOT:
		n->lhs = to_cond(e);
		n->ty = brkcc_ty_int;
		break;
	case BRKCC_ND_BITNOT:
		if (brkcc_is_complex(t)) {
			n->lhs = e;
			n->ty = t;
			if (brkcc_scope)
				n->ret_tmp = new_temp_local(t);
			break;
		}
		if (!brkcc_is_integer(t))
			brkcc_fatal("operator '~' requires an integer operand");
		e = promote_node(e);
		n->lhs = e;
		n->ty = e->ty;
		break;
	default:
		n->lhs = e;
		n->ty = e->ty;
		break;
	}
	return n;
}

static int temp_id;

static struct brkcc_obj *new_temp_local(struct brkcc_type *ty)
{
	char name[32];

	if (!brkcc_scope)
		brkcc_fatal("temporary object outside a function scope");
	snprintf(name, sizeof(name), ".tmp%d", temp_id++);
	return brkcc_new_local(name, ty, false, 0);
}

/* Default argument promotions for unprototyped calls. */
static struct brkcc_node *default_promote(struct brkcc_node *e)
{
	e = decay_node(e);
	if (e->ty->kind == BRKCC_TY_FLOAT)
		return new_cast(e, brkcc_ty_double);
	if (e->ty->kind == BRKCC_TY_CHAR || e->ty->kind == BRKCC_TY_SHORT)
		return new_cast(e, brkcc_ty_int);
	return e;
}

static struct brkcc_node *call_arg_cast(struct brkcc_node *e, struct brkcc_type *pt)
{
	e = decay_node(e);
	if (pt->is_complex || e->ty->is_complex) {
		if (!brkcc_is_arith(e->ty) || !brkcc_is_arith(pt))
			brkcc_fatal("invalid complex argument");
		return cast_node(e, pt);
	}
	if (brkcc_is_aggregate(pt)) {
		if (!brkcc_is_aggregate(e->ty) || e->ty->size != pt->size)
			brkcc_fatal("incompatible struct/union argument");
		return e;
	}
	if (brkcc_is_aggregate(e->ty))
		brkcc_fatal("cannot pass a struct/union value to a scalar parameter");
	if (pt->kind == BRKCC_TY_PTR && brkcc_is_float(e->ty))
		brkcc_fatal("cannot pass a floating point value to a pointer parameter");
	if (brkcc_is_float(pt) && !brkcc_is_arith(e->ty))
		brkcc_fatal("cannot pass a non-arithmetic value to a floating point parameter");
	return cast_node(e, pt);
}

/*
 * Apply the current type of the direct callee to a call node.  This runs
 * again when a prototype or definition arrives after the call was parsed,
 * which is how calls to later-defined functions get their final types.
 */
static void apply_call_type_with(struct brkcc_node *call, struct brkcc_type *fnty,
				 const char *name, bool can_alloc)
{
	struct brkcc_type *ret = fnty->base ? fnty->base : brkcc_ty_int;
	bool unprototyped = (fnty->nparams == 0 && !fnty->variadic) ||
			    fnty->old_style;
	int i;

	call->ty = ret;
	if (brkcc_is_aggregate(ret)) {
		if (!ret->is_complete || ret->size < 0)
			brkcc_fatal("call to '%s' returns an incomplete struct/union",
			      name);
		if (!call->ret_tmp || call->ret_tmp->ty != ret) {
			if (!can_alloc)
				brkcc_fatal("call to '%s' changes its result type after a declaration",
				      name);
			call->ret_tmp = new_temp_local(ret);
		}
	} else {
		call->ret_tmp = NULL;
	}
	if (call->nargs > 0 && !call->arg_temps)
		call->arg_temps = brkcc_xcalloc((size_t)call->nargs,
					  sizeof(*call->arg_temps));
	for (i = 0; i < call->nargs; i++) {
		struct brkcc_node *a = call->args[i];

		if (i < fnty->nparams)
			a = call_arg_cast(a, fnty->params[i].ty);
		else if (unprototyped || fnty->variadic)
			a = default_promote(a);
		else
			brkcc_fatal("too many arguments in call to '%s'", name);
		call->args[i] = a;
		if (brkcc_is_aggregate(a->ty)) {
			if (!a->ty->is_complete || a->ty->size < 0)
				brkcc_fatal("incomplete struct/union argument");
			if (!call->arg_temps[i] ||
			    call->arg_temps[i]->ty != a->ty) {
				if (!can_alloc)
					brkcc_fatal("call to '%s' changes its argument types after a declaration",
					      name);
				call->arg_temps[i] = new_temp_local(a->ty);
			}
		} else {
			call->arg_temps[i] = NULL;
		}
	}
}

static void apply_call_type(struct brkcc_node *call)
{
	apply_call_type_with(call, call->var->ty, call->var->name, true);
}

/* Compound assignment, desugared for float/double to get C semantics. */
static struct brkcc_node *new_opassign(struct brkcc_node *lhs, struct brkcc_node *rhs, int op)
{
	struct brkcc_node *n;
	struct brkcc_type *lt;

	if (!is_lvalue(lhs) || !brkcc_is_scalar(lhs->ty))
		brkcc_fatal("invalid compound assignment");
	rhs = decay_node(rhs);
	lt = lhs->ty;
	if (brkcc_is_float(lt) || brkcc_is_float(rhs->ty)) {
		struct brkcc_obj *addr;
		struct brkcc_node *save;
		struct brkcc_node *calc;
		struct brkcc_node *store;
		struct brkcc_node *result;
		struct brkcc_node *seq;

		if (op != BRKCC_ND_ADD && op != BRKCC_ND_SUB && op != BRKCC_ND_MUL &&
		    op != BRKCC_ND_DIV)
			brkcc_fatal("operator requires integer operands");
		if (lhs->kind == BRKCC_ND_MEMBER && lhs->bit_width > 0)
			brkcc_fatal("floating point compound assignment on a bit-field");
		/*
		 * Evaluate the lvalue once, then compute in the usual
		 * arithmetic type and convert back to the target type.
		 */
		addr = new_temp_local(brkcc_ty_ptr(lt));
		save = new_assign(brkcc_new_var_node(addr),
				  new_unary(BRKCC_ND_ADDR, lhs));
		calc = new_binary(op, new_unary(BRKCC_ND_DEREF, brkcc_new_var_node(addr)),
				  rhs);
		store = new_assign(new_unary(BRKCC_ND_DEREF, brkcc_new_var_node(addr)),
				   calc);
		result = new_unary(BRKCC_ND_DEREF, brkcc_new_var_node(addr));
		seq = brkcc_new_node(BRKCC_ND_COMMA);
		seq->lhs = save;
		seq->rhs = brkcc_new_node(BRKCC_ND_COMMA);
		seq->rhs->lhs = store;
		seq->rhs->rhs = result;
		seq->ty = result->ty;
		seq->rhs->ty = result->ty;
		return seq;
	}
	if (brkcc_is_complex(lt) || brkcc_is_complex(rhs->ty)) {
		struct brkcc_obj *addr;
		struct brkcc_node *save;
		struct brkcc_node *calc;
		struct brkcc_node *store;
		struct brkcc_node *result;
		struct brkcc_node *seq;

		if (op != BRKCC_ND_ADD && op != BRKCC_ND_SUB &&
		    op != BRKCC_ND_MUL && op != BRKCC_ND_DIV)
			brkcc_fatal("operator requires integer operands");
		addr = new_temp_local(brkcc_ty_ptr(lt));
		save = new_assign(brkcc_new_var_node(addr),
				  new_unary(BRKCC_ND_ADDR, lhs));
		calc = new_binary(op,
				  new_unary(BRKCC_ND_DEREF,
					    brkcc_new_var_node(addr)),
				  rhs);
		store = new_assign(new_unary(BRKCC_ND_DEREF,
					     brkcc_new_var_node(addr)),
				   calc);
		result = new_unary(BRKCC_ND_DEREF,
				   brkcc_new_var_node(addr));
		seq = brkcc_new_node(BRKCC_ND_COMMA);
		seq->lhs = save;
		seq->rhs = brkcc_new_node(BRKCC_ND_COMMA);
		seq->rhs->lhs = store;
		seq->rhs->rhs = result;
		seq->ty = result->ty;
		seq->rhs->ty = result->ty;
		return seq;
	}

	n = brkcc_new_node(BRKCC_ND_OPASSIGN);
	n->lhs = lhs;
	if (brkcc_is_ptr_like(lt)) {
		if (op != BRKCC_ND_ADD && op != BRKCC_ND_SUB)
			brkcc_fatal("invalid pointer compound assignment");
		if (!brkcc_is_integer(rhs->ty))
			brkcc_fatal("pointer compound assignment requires an integer operand");
		n->rhs = cast_node(promote_node(rhs), brkcc_ty_long);
	} else if (brkcc_is_integer(lt)) {
		if (!brkcc_is_integer(rhs->ty))
			brkcc_fatal("operator requires integer operands");
		n->rhs = promote_node(rhs);
	} else {
		brkcc_fatal("invalid compound assignment");
	}
	n->ty = lt;
	n->val = op;
	return n;
}

static void record_pending_call(struct brkcc_node *call)
{
	struct pending_call *p;
	struct brkcc_obj *fn = call->var;

	if (!fn || fn->defined)
		return;
	p = brkcc_xcalloc(1, sizeof(*p));
	p->call = call;
	p->fn = fn;
	p->implicit = fn_state_for(fn)->implicit;
	p->next = pending_calls;
	pending_calls = p;
}

static void patch_calls_for(struct brkcc_obj *fn)
{
	struct pending_call *p;

	for (p = pending_calls; p; p = p->next) {
		struct brkcc_type *ret;

		if (p->fn != fn)
			continue;
		ret = fn->ty->base;
		if (p->implicit && (brkcc_is_float(ret) || brkcc_is_aggregate(ret)))
			brkcc_fatal("call to '%s' with a non-integer return type must follow a declaration",
			      fn->name);
		apply_call_type_with(p->call, fn->ty, fn->name, false);
	}
}

/* ------------------------------------------------------------------ */
/* declarations                                                        */
/* ------------------------------------------------------------------ */

static bool declspec_static;
static bool declspec_extern;
static bool declspec_typedef;
static bool declspec_inline;
static bool declspec_thread;
static bool declspec_auto;
static struct brkcc_type *auto_placeholder;
static struct brkcc_type *current_fn_ret;
static int declspec_alignas;

struct param_placeholder {
	struct brkcc_obj *obj;
	struct param_placeholder *next;
};

static struct param_placeholder *param_placeholders;

static struct brkcc_obj *find_param_placeholder(const char *name)
{
	struct param_placeholder *p;

	for (p = param_placeholders; p; p = p->next) {
		if (p->obj->name && !strcmp(p->obj->name, name))
			return p->obj;
	}
	return NULL;
}

static void add_param_placeholder(struct brkcc_obj *obj)
{
	struct param_placeholder *p = brkcc_xcalloc(1, sizeof(*p));

	p->obj = obj;
	p->next = param_placeholders;
	param_placeholders = p;
}
static const char *current_fn_name;

static struct brkcc_type *typeof_unqual_type(struct brkcc_type *ty)
{
	if (ty->kind == BRKCC_TY_ARRAY) {
		struct brkcc_type *base = typeof_unqual_type(ty->base);

		if (ty->is_vla)
			return brkcc_ty_vla(base, ty->vla_len);
		return brkcc_ty_array(base, ty->array_len);
	}
	return brkcc_unqualify(ty);
}

static struct brkcc_type *parse_declspec_inner(void)
{
	enum {
		BS_NONE,
		BS_VOID,
		BS_CHAR,
		BS_SHORT,
		BS_INT,
		BS_LONG,
		BS_BOOL,
		BS_FLOAT,
		BS_DOUBLE
	} base = BS_NONE;
	bool uns = false;
	bool has_sign = false;
	bool seen = false;
	bool complex_seen = false;
	bool long_long_seen = false;
	unsigned int quals = 0;
	int line = cur_token()->line;
	int col = cur_token()->col;

	declspec_static = false;
	declspec_extern = false;
	declspec_typedef = false;
	declspec_inline = false;
	declspec_thread = false;
	declspec_auto = false;
	for (;;) {
		if (is("typeof") || is("__typeof__") || is("__typeof") ||
		    is("typeof_unqual") || is("__typeof_unqual__") ||
		    is("__typeof_unqual")) {
			bool unqual = !strncmp(cur_token()->text,
					       "typeof_unqual", 13) ||
				      !strncmp(cur_token()->text,
					       "__typeof_unqual", 15);
			struct brkcc_type *ty;

			tok_pos++;
			expect("(");
			if (is_typename()) {
				ty = parse_type_name();
			} else {
				struct brkcc_node *e = parse_expr();

				ty = e->ty;
				if (!is_lvalue(e))
					ty = brkcc_unqualify(ty);
			}
			expect(")");
			if (unqual)
				ty = typeof_unqual_type(ty);
			return brkcc_qualify(ty, quals);
		}
		if (consume("_Atomic")) {
			if (consume("(")) {
				struct brkcc_type *ty = parse_type_name();

				expect(")");
				return brkcc_qualify(ty, quals);
			}
			continue;
		}
		if (!seen && is_kind(BRKCC_TK_IDENT)) {
			struct brkcc_type *td = find_typedef(cur_token()->text);

			if (td) {
				tok_pos++;
				while (consume("const") || consume("__const__"))
					quals |= BRKCC_QUAL_CONST;
				while (consume("volatile") ||
				       consume("__volatile__"))
					quals |= BRKCC_QUAL_VOLATILE;
				while (consume("restrict") ||
				       consume("__restrict__"))
					quals |= BRKCC_QUAL_RESTRICT;
				return brkcc_qualify(td, quals);
			}
		}
		if (consume("void")) {
			base = BS_VOID;
			seen = true;
		} else if (consume("char")) {
			base = BS_CHAR;
			seen = true;
		} else if (consume("short")) {
			base = BS_SHORT;
			seen = true;
		} else if (consume("int")) {
			if (base == BS_NONE)
				base = BS_INT;
			seen = true;
		} else if (consume("long")) {
			if (base == BS_LONG)
				long_long_seen = true;
			base = BS_LONG;
			seen = true;
		} else if (consume("_Bool")) {
			base = BS_BOOL;
			seen = true;
		} else if (consume("_Complex") || consume("__complex__")) {
			complex_seen = true;
			seen = true;
		} else if (consume("__auto_type")) {
			if (base != BS_NONE || uns || has_sign || complex_seen)
				brkcc_fatal("%d:%d: __auto_type cannot be combined with other type specifiers",
				      line, col);
			declspec_auto = true;
			seen = true;
		} else if (consume("unsigned")) {
			uns = true;
			has_sign = true;
			seen = true;
		} else if (consume("signed")) {
			uns = false;
			has_sign = true;
			seen = true;
		} else if (consume("static")) {
			declspec_static = true;
		} else if (consume("extern")) {
			declspec_extern = true;
		} else if (consume("inline") || consume("__inline__")) {
			declspec_inline = true;
		} else if (consume("__thread") || consume("_Thread_local")) {
			declspec_thread = true;
		} else if (consume("_Alignas")) {
			int saved = declspec_alignas;
			int a;

			expect("(");
			if (is_typename()) {
				struct brkcc_type *at = parse_type_name();

				a = at->attr_align > at->align ? at->attr_align :
								at->align;
			} else {
				a = (int)eval_const(parse_assign());
			}
			expect(")");
			if (a <= 0 || (a & (a - 1)))
				brkcc_fatal("alignment must be a positive power of two");
			if (a > saved)
				declspec_alignas = a;
			else
				declspec_alignas = saved;
		} else if (consume("const") || consume("__const__")) {
			quals |= BRKCC_QUAL_CONST;
		} else if (consume("volatile") || consume("__volatile__")) {
			quals |= BRKCC_QUAL_VOLATILE;
		} else if (consume("restrict") || consume("__restrict__")) {
			quals |= BRKCC_QUAL_RESTRICT;
		} else if (consume("register") || consume("_Noreturn")) {
		} else if (consume("typedef")) {
			declspec_typedef = true;
		} else if (is("struct") || is("union") || is("enum")) {
			bool saved_static = declspec_static;
			bool saved_extern = declspec_extern;
			bool saved_typedef = declspec_typedef;
			struct brkcc_type *ty;

			if (consume("struct")) {
				ty = parse_struct_spec(BRKCC_TY_STRUCT);
			} else if (consume("union")) {
				ty = parse_struct_spec(BRKCC_TY_UNION);
			} else {
				expect("enum");
				ty = parse_enum_spec();
			}
			declspec_static = saved_static;
			declspec_extern = saved_extern;
			declspec_typedef = saved_typedef;
			while (consume("const") || consume("__const__"))
				quals |= BRKCC_QUAL_CONST;
			while (consume("volatile") || consume("__volatile__"))
				quals |= BRKCC_QUAL_VOLATILE;
			while (consume("restrict") || consume("__restrict__"))
				quals |= BRKCC_QUAL_RESTRICT;
			return brkcc_qualify(ty, quals);
		} else if (consume("__builtin_va_list")) {
			return brkcc_qualify(brkcc_ty_ptr(brkcc_ty_void),
					     quals);
		} else if (consume("float")) {
			base = base == BS_LONG ? BS_DOUBLE : BS_FLOAT;
			seen = true;
		} else if (consume("double")) {
			/* "long double" has the same representation as double. */
			base = BS_DOUBLE;
			seen = true;
		} else {
			break;
		}
	}

	if (!seen)
		brkcc_fatal("%d:%d: expected a type specifier", line, col);

	if (declspec_auto) {
		if (complex_seen || base != BS_NONE || uns || has_sign)
			brkcc_fatal("%d:%d: invalid use of __auto_type", line, col);
		if (!auto_placeholder)
			auto_placeholder = brkcc_new_type(BRKCC_TY_INT, 4, 4,
							 false);
		return auto_placeholder;
	}
	if (complex_seen) {
		if (has_sign)
			brkcc_fatal("%d:%d: complex type cannot be signed or unsigned",
			      line, col);
		if (base == BS_NONE || base == BS_DOUBLE)
			return brkcc_qualify(brkcc_ty_cdouble, quals);
		if (base == BS_FLOAT)
			return brkcc_qualify(brkcc_ty_cfloat, quals);
		brkcc_fatal("%d:%d: complex integer types are not supported",
		      line, col);
	}

	switch (base) {
	case BS_VOID:
		return brkcc_qualify(brkcc_ty_void, quals);
	case BS_CHAR:
		/* Plain char is unsigned on RISC-V but a distinct type. */
		if (!has_sign)
			return brkcc_qualify(brkcc_ty_char, quals);
		if (uns)
			return brkcc_qualify(brkcc_ty_uchar, quals);
		return brkcc_qualify(brkcc_ty_schar, quals);
	case BS_SHORT:
		return brkcc_qualify(uns ? brkcc_ty_ushort : brkcc_ty_short,
				     quals);
	case BS_LONG:
		if (long_long_seen)
			return brkcc_qualify(uns ? brkcc_ty_ullong :
						   brkcc_ty_llong,
					     quals);
		return brkcc_qualify(uns ? brkcc_ty_ulong : brkcc_ty_long,
				     quals);
	case BS_BOOL:
		if (has_sign)
			brkcc_fatal("%d:%d: _Bool cannot be signed or unsigned",
			      line, col);
		return brkcc_qualify(brkcc_ty_bool, quals);
	case BS_INT:
		return brkcc_qualify(uns ? brkcc_ty_uint : brkcc_ty_int,
				     quals);
	case BS_FLOAT:
	case BS_DOUBLE:
		if (has_sign)
			brkcc_fatal("%d:%d: floating point type cannot be signed or unsigned",
			      line, col);
		return brkcc_qualify(base == BS_FLOAT ? brkcc_ty_float :
						       brkcc_ty_double,
				     quals);
	case BS_NONE:
	default:
		return brkcc_qualify(uns ? brkcc_ty_uint : brkcc_ty_int,
				     quals);
	}
}

static struct brkcc_type *parse_declspec(void)
{
	struct brkcc_type *ty;
	struct cc_attr pre;
	struct cc_attr post;

	pre = parse_attributes();
	while (consume("__extension__"))
		;
	declspec_alignas = 0;
	ty = parse_declspec_inner();
	post = parse_attributes();
	if (pre.mode)
		ty = apply_mode_attr(ty, pre.mode);
	if (post.mode)
		ty = apply_mode_attr(ty, post.mode);
	apply_type_attrs(ty, pre.packed || post.packed,
			 post.align ? post.align : pre.align);
	return ty;
}

static struct brkcc_type *replace_placeholder(struct brkcc_type *t, struct brkcc_type *ph,
					struct brkcc_type *repl)
{
	if (t == ph)
		return repl;
	if (t->kind == BRKCC_TY_PTR) {
		struct brkcc_type *b = replace_placeholder(t->base, ph, repl);

		return b == t->base ?
			       t :
			       brkcc_qualify(brkcc_ty_ptr(b), t->quals);
	}
	if (t->kind == BRKCC_TY_ARRAY) {
		struct brkcc_type *b = replace_placeholder(t->base, ph, repl);

		return b == t->base ?
			       t :
			       brkcc_qualify(brkcc_ty_array(b, t->array_len),
					     t->quals);
	}
	if (t->kind == BRKCC_TY_FUNC) {
		struct brkcc_type *b = replace_placeholder(t->base, ph, repl);

		return b == t->base ?
			       t :
			       brkcc_qualify(brkcc_ty_func(b, t->params,
							   t->nparams,
							   t->variadic),
					     t->quals);
	}
	return t;
}

static bool addr_const(struct brkcc_node *n, long *v);

static bool lvalue_const(struct brkcc_node *n, long *v)
{
	if (n->kind == BRKCC_ND_DEREF)
		return addr_const(n->lhs, v);
	if (n->kind == BRKCC_ND_MEMBER) {
		long base;

		if (!lvalue_const(n->lhs, &base))
			return false;
		*v = base + n->member_offset;
		return true;
	}
	return false;
}

static bool addr_const(struct brkcc_node *n, long *v)
{
	long a;
	long b;

	switch (n->kind) {
	case BRKCC_ND_NUM:
		*v = n->val;
		return true;
	case BRKCC_ND_CAST:
		return addr_const(n->lhs, v);
	case BRKCC_ND_ADDR:
		return lvalue_const(n->lhs, v);
	case BRKCC_ND_ADD:
		if (!addr_const(n->lhs, &a) || !addr_const(n->rhs, &b))
			return false;
		*v = a + b;
		return true;
	case BRKCC_ND_SUB:
		if (!addr_const(n->lhs, &a) || !addr_const(n->rhs, &b))
			return false;
		*v = a - b;
		return true;
	default:
		return false;
	}
}

static bool const_expr_p(struct brkcc_node *n)
{
	if (!n)
		return true;
	switch (n->kind) {
	case BRKCC_ND_NUM:
		return true;
	case BRKCC_ND_CAST:
	case BRKCC_ND_NEG:
	case BRKCC_ND_NOT:
	case BRKCC_ND_BITNOT:
		return const_expr_p(n->lhs);
	case BRKCC_ND_ADDR: {
		long v;

		return addr_const(n, &v);
	}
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
	case BRKCC_ND_LOGAND:
	case BRKCC_ND_LOGOR:
		return const_expr_p(n->lhs) && const_expr_p(n->rhs);
	case BRKCC_ND_COND:
		return const_expr_p(n->cond) && const_expr_p(n->then) &&
		       const_expr_p(n->els);
	case BRKCC_ND_COMMA:
		return const_expr_p(n->lhs) && const_expr_p(n->rhs);
	default:
		return false;
	}
}

static struct brkcc_type *parse_type_suffix(struct brkcc_type *ty)
{
	if (consume("[")) {
		int len = -1;
		unsigned int aq = 0;

		while (consume("const") || consume("__const__"))
			aq |= BRKCC_QUAL_CONST;
		while (consume("volatile") || consume("__volatile__"))
			aq |= BRKCC_QUAL_VOLATILE;
		while (consume("restrict") || consume("__restrict__"))
			aq |= BRKCC_QUAL_RESTRICT;
		(void)consume("static");
		if (consume("*")) {
			expect("]");
			return brkcc_qualify(brkcc_ty_ptr(ty), aq);
		}
		if (!is("]")) {
			struct brkcc_node *size = parse_expr();

			if (!brkcc_is_integer(brkcc_decay(size->ty)))
				brkcc_fatal("array size is not an integer");
			if (const_expr_p(size)) {
				len = (int)eval_const(size);
				if (len < 0)
					brkcc_fatal("negative array size");
			} else {
				expect("]");
				ty = parse_type_suffix(ty);
				return brkcc_ty_vla(ty, size);
			}
		}
		expect("]");
		ty = parse_type_suffix(ty);
		{
			struct brkcc_type *arr = brkcc_ty_array(ty, len);

			arr->quals |= aq;
			return arr;
		}
	}
	if (consume("(")) {
		struct brkcc_param *params = NULL;
		struct param_placeholder *saved_placeholders =
			param_placeholders;
		int nparams = 0;
		int cap = 0;
		bool variadic = false;

		struct tag_sym *outer_tags = tags;
		struct tag_sym *param_tags = NULL;

		param_placeholders = NULL;
		parser_scope_enter();
		if (consume(")")) {
			/* old-style empty parameter list */
		} else if (is("void") && brkcc_tokens[tok_pos + 1].text &&
			   !strcmp(brkcc_tokens[tok_pos + 1].text, ")")) {
			tok_pos += 2;
		} else if (!is_typename() && is_kind(BRKCC_TK_IDENT)) {
			bool old_style = true;

			for (;;) {
				char *pname;

				if (!is_kind(BRKCC_TK_IDENT) ||
				    is_typename()) {
					old_style = false;
					break;
				}
				pname = brkcc_xstrdup(cur_token()->text);
				tok_pos++;
				if (nparams == cap) {
					cap = cap ? cap * 2 : 8;
					params = brkcc_xrealloc(
						params,
						(size_t)cap * sizeof(*params));
				}
				params[nparams].name = pname;
				params[nparams].ty = brkcc_ty_int;
				params[nparams].obj = NULL;
				{
					struct brkcc_obj *po =
						brkcc_xcalloc(1,
							      sizeof(*po));

					po->name = brkcc_xstrdup(pname);
					po->ty = brkcc_ty_int;
					po->is_param = true;
					po->param_index = nparams;
					params[nparams].obj = po;
				}
				nparams++;
				if (consume(","))
					continue;
				expect(")");
				break;
			}
			if (old_style) {
				if (tags != outer_tags)
					param_tags = tags;
				parser_scope_leave();
				param_placeholders = saved_placeholders;
				ty = parse_type_suffix(ty);
				{
					struct brkcc_type *fn =
						brkcc_ty_func(ty, params,
							      nparams,
							      false);

					fn->old_style = true;
					fn->param_tags = param_tags;
					return fn;
				}
			}
			brkcc_fatal("invalid parameter list");
		} else {
			for (;;) {
				if (consume("...")) {
					variadic = true;
					expect(")");
					break;
				}
				struct brkcc_type *pt = parse_declspec();
				struct declarator pd =
					parse_declarator(pt, true);

				if (pd.ty->kind == BRKCC_TY_ARRAY) {
					unsigned int aq = pd.ty->quals;

					pd.ty = brkcc_qualify(
						brkcc_ty_ptr(pd.ty->base), aq);
				} else if (pd.ty->kind == BRKCC_TY_FUNC)
					pd.ty = brkcc_ty_ptr(pd.ty);
				if (nparams == cap) {
					cap = cap ? cap * 2 : 8;
					params = brkcc_xrealloc(
						params,
						(size_t)cap * sizeof(*params));
				}
				params[nparams].name = pd.name;
				params[nparams].ty = pd.ty;
				params[nparams].obj = NULL;
				if (pd.name) {
					struct brkcc_obj *po =
						brkcc_xcalloc(1,
							      sizeof(*po));

					po->name = brkcc_xstrdup(pd.name);
					po->ty = pd.ty;
					po->is_param = true;
					po->param_index = nparams;
					params[nparams].obj = po;
					add_param_placeholder(po);
				}
				nparams++;
				if (!consume(",")) {
					expect(")");
					break;
				}
			}
		}
		if (tags != outer_tags)
			param_tags = tags;
		parser_scope_leave();
		param_placeholders = saved_placeholders;
		ty = parse_type_suffix(ty);
		{
			struct brkcc_type *fn =
				brkcc_ty_func(ty, params, nparams, variadic);

			fn->param_tags = param_tags;
			return fn;
		}
	}
	return ty;
}

static struct declarator parse_declarator_inner(struct brkcc_type *base, bool abstract_ok)
{
	struct declarator d;

	memset(&d, 0, sizeof(d));
	d.is_inline = declspec_inline;
	d.alignas = declspec_alignas;
	d.is_extern = declspec_extern;
	d.is_tls = declspec_thread;
	(void)parse_attributes();
	while (consume("*")) {
		unsigned int pquals = 0;

		base = brkcc_ty_ptr(base);
		while (consume("const") || consume("__const__"))
			pquals |= BRKCC_QUAL_CONST;
		while (consume("volatile") || consume("__volatile__"))
			pquals |= BRKCC_QUAL_VOLATILE;
		while (consume("restrict") || consume("__restrict__"))
			pquals |= BRKCC_QUAL_RESTRICT;
		base = brkcc_qualify(base, pquals);
		(void)parse_attributes();
	}
	if (is("(") &&
	    !(brkcc_tokens[tok_pos + 1].kind == BRKCC_TK_PUNCT &&
	      brkcc_tokens[tok_pos + 1].text &&
	      !strcmp(brkcc_tokens[tok_pos + 1].text, ")")) &&
	    !(is_typename_at(tok_pos + 1) &&
	      !(brkcc_tokens[tok_pos + 1].text &&
		(!strcmp(brkcc_tokens[tok_pos + 1].text, "__attribute__") ||
		 !strcmp(brkcc_tokens[tok_pos + 1].text, "__attribute") ||
		 !strcmp(brkcc_tokens[tok_pos + 1].text, "__extension__"))))) {
		struct brkcc_type *ph =
			brkcc_new_type(BRKCC_TY_PLACEHOLDER, 0, 0, false);
		struct declarator inner;

		tok_pos++;
		inner = parse_declarator(ph, abstract_ok);
		expect(")");
		d.name = inner.name;
		d.ty = replace_placeholder(inner.ty, ph,
					   parse_type_suffix(base));
	} else {
		if (is_kind(BRKCC_TK_IDENT)) {
			d.name = brkcc_xstrdup(cur_token()->text);
			tok_pos++;
		} else if (!abstract_ok) {
			brkcc_fatal("%d:%d: expected identifier near '%s'",
			      cur_token()->line, cur_token()->col,
			      cur_token()->text);
		}
		d.ty = parse_type_suffix(base);
	}
	{
		struct cc_attr a = parse_attributes();

		d.is_weak = d.is_weak || a.weak;
		d.constructor = d.constructor || a.constructor;
		d.destructor = d.destructor || a.destructor;
		if (a.section) {
			free(d.section);
			d.section = a.section;
			a.section = NULL;
		}
		if (a.alias) {
			free(d.alias);
			d.alias = a.alias;
			a.alias = NULL;
		}
		if (a.cleanup) {
			free(d.cleanup);
			d.cleanup = a.cleanup;
			a.cleanup = NULL;
		}
		if (a.mode) {
			free(d.mode);
			d.mode = a.mode;
			a.mode = NULL;
		}
		if (a.visibility)
			d.visibility = a.visibility;
		if (a.packed)
			d.ty->is_packed = true;
		if (a.align) {
			struct brkcc_type *copy = brkcc_xmalloc(sizeof(*copy));

			*copy = *d.ty;
			copy->align = a.align;
			if (copy->size > 0)
				copy->size = brkcc_align_to(copy->size, a.align);
			d.ty = copy;
		}
	}
	while (is("__asm__") || is("__asm") || is("asm")) {
		tok_pos++;
		while (consume("volatile") || consume("__volatile__") ||
		       consume("inline"))
			;
		expect("(");
		if (!is_kind(BRKCC_TK_STR))
			brkcc_fatal("expected symbol name in asm label");
		free(d.asm_name);
		d.asm_name = brkcc_xstrdup((const char *)cur_token()->str);
		tok_pos++;
		expect(")");
	}
	if (d.mode)
		d.ty = apply_mode_attr(d.ty, d.mode);
	if (d.alignas && d.alignas > d.ty->align) {
		struct brkcc_type *copy = brkcc_xmalloc(sizeof(*copy));

		*copy = *d.ty;
		copy->align = d.alignas;
		d.ty = copy;
	}
	if (d.ty->kind == BRKCC_TY_FUNC)
		check_function_type(d.ty, d.name ? d.name : "<function>");
	return d;
}

static struct declarator parse_declarator(struct brkcc_type *base, bool abstract_ok)
{
	return parse_declarator_inner(base, abstract_ok);
}

static struct brkcc_type *parse_type_name(void)
{
	struct brkcc_type *base = parse_declspec();
	struct declarator d = parse_declarator(base, true);

	return d.ty;
}

static void add_member(struct brkcc_type *t, const char *name, struct brkcc_type *ty)
{
	int i;

	if (name) {
		for (i = 0; i < t->nmembers; i++) {
			if (t->members[i].name &&
			    !strcmp(t->members[i].name, name))
				brkcc_fatal("duplicate member '%s'", name);
		}
	}
	t->members = brkcc_xrealloc(t->members,
			      (size_t)(t->nmembers + 1) * sizeof(*t->members));
	t->members[t->nmembers].name = name ? brkcc_xstrdup(name) : NULL;
	t->members[t->nmembers].ty = ty;
	t->members[t->nmembers].offset = 0;
	t->members[t->nmembers].bit_offset = 0;
	t->members[t->nmembers].bit_width = 0;
	t->members[t->nmembers].bit_access = 0;
	t->nmembers++;
}

static void layout_aggregate_members(struct brkcc_type *ty, bool packed,
				     int attr_align)
{
	int bitpos = 0;
	int max_align = 1;
	int max_size = 0;
	int i;

	if (ty->kind == BRKCC_TY_UNION) {
		for (i = 0; i < ty->nmembers; i++) {
			struct brkcc_member *m = &ty->members[i];
			int a = packed ? 1 : m->ty->align;

			if (m->bit_width < 0)
				continue;
			m->offset = 0;
			m->bit_offset = 0;
			m->bit_access = m->bit_width > 0 ? m->ty->size : 0;
			if (m->ty->size > max_size)
				max_size = m->ty->size;
			if (a > max_align)
				max_align = a;
		}
		if (attr_align > max_align)
			max_align = attr_align;
		ty->align = max_align;
		ty->size = brkcc_align_to(max_size, max_align);
		return;
	}

	for (i = 0; i < ty->nmembers; i++) {
		struct brkcc_member *m = &ty->members[i];
		int a = packed ? 1 : m->ty->align;

		if (m->bit_width < 0) {
			/* Zero-width bit-field: align but reserve no space. */
			if (!packed)
				bitpos = brkcc_align_to(bitpos, a * 8);
			continue;
		}
		if (m->bit_width > 0) {
			int unit_bits = m->ty->size * 8;

			if (unit_bits <= 0)
				brkcc_fatal("memset bit-field with an incomplete type");
			if (!packed &&
			    (bitpos % unit_bits) + m->bit_width > unit_bits)
				bitpos = brkcc_align_to(bitpos, a * 8);
			if (packed) {
				m->offset = bitpos;
				m->bit_offset = 0;
				m->bit_access = -1;
			} else {
				int unit_start = bitpos - (bitpos % unit_bits);

				m->offset = unit_start / 8;
				m->bit_offset = bitpos - unit_start;
				m->bit_access = m->ty->size;
			}
			bitpos += m->bit_width;
		} else {
			int byte = brkcc_align_to((bitpos + 7) / 8, a);

			m->offset = byte;
			m->bit_offset = 0;
			bitpos = (byte + m->ty->size) * 8;
		}
		if (a > max_align)
			max_align = a;
	}
	if (attr_align > max_align)
		max_align = attr_align;
	ty->align = max_align;
	ty->size = brkcc_align_to((bitpos + 7) / 8, max_align);
	for (i = 0; i < ty->nmembers; i++) {
		struct brkcc_member *m = &ty->members[i];
		int access = 1;
		int start;
		int off;

		if (m->bit_access != -1)
			continue;
		while (access < 8 && m->bit_width > access * 8)
			access <<= 1;
		start = m->offset / 8;
		off = m->offset - start * 8;
		while (access < 8 && off + m->bit_width > access * 8)
			access <<= 1;
		if (start + access > ty->size) {
			int ns = ty->size > access ? ty->size - access : 0;
			int noff = m->offset - ns * 8;

			if (noff >= 0 && noff + m->bit_width <= access * 8) {
				start = ns;
				off = noff;
			}
		}
		m->offset = start;
		m->bit_offset = off;
		m->bit_access = access;
	}
}

static void relayout_aggregate(struct brkcc_type *ty, bool packed, int align)
{
	layout_aggregate_members(ty, packed, align);
}

static void apply_type_attrs(struct brkcc_type *ty, bool packed, int align)
{
	if (!ty)
		return;
	if (packed)
		ty->is_packed = true;
	if (align)
		ty->attr_align = align;
	if (brkcc_is_aggregate(ty) && (packed || align || ty->is_packed ||
				       ty->attr_align))
		relayout_aggregate(ty, ty->is_packed || packed,
				   ty->attr_align ? ty->attr_align : align);
}

static struct brkcc_type *apply_mode_attr(struct brkcc_type *ty,
					  const char *mode)
{
	bool uns = ty->is_unsigned;
	struct brkcc_type *base;

	if (!strcmp(mode, "QI") || !strcmp(mode, "byte"))
		base = uns ? brkcc_ty_uchar : brkcc_ty_schar;
	else if (!strcmp(mode, "HI"))
		base = uns ? brkcc_ty_ushort : brkcc_ty_short;
	else if (!strcmp(mode, "SI"))
		base = uns ? brkcc_ty_uint : brkcc_ty_int;
	else if (!strcmp(mode, "DI") || !strcmp(mode, "word") ||
		 !strcmp(mode, "pointer"))
		base = uns ? brkcc_ty_ulong : brkcc_ty_long;
	else if (!strcmp(mode, "TI"))
		brkcc_fatal("__int128 mode is not supported");
	else if (!strcmp(mode, "SF"))
		base = brkcc_ty_float;
	else if (!strcmp(mode, "DF") || !strcmp(mode, "XF"))
		base = brkcc_ty_double;
	else
		brkcc_fatal("unknown machine mode '%s'", mode);
	if (base == brkcc_ty_float || base == brkcc_ty_double)
		return base;
	return brkcc_qualify(base, ty->quals);
}

static struct brkcc_type *parse_struct_spec(int kind)
{
	int tag_kind = kind == BRKCC_TY_STRUCT ? TAG_STRUCT : TAG_UNION;
	char *tag = NULL;
	struct brkcc_type *ty;
	struct cc_attr attrs;

	attrs = parse_attributes();
	if (is_kind(BRKCC_TK_IDENT)) {
		tag = brkcc_xstrdup(cur_token()->text);
		tok_pos++;
	}
	if (consume("{")) {
		int offset = 0;
		int max_align = 1;
		int max_size = 0;
		int bit_unit_offset = -1;
		int bit_unit_bits = 0;
		int bit_cursor = 0;
		bool saw_flexible = false;

		if (tag)
			ty = find_tag_current(tag_kind, tag);
		else
			ty = brkcc_new_aggregate_type(kind, NULL);
		if (ty->is_complete)
			brkcc_fatal("redefinition of %s '%s'",
			      kind == BRKCC_TY_STRUCT ? "struct" : "union",
			      tag ? tag : "<anonymous>");
		while (!consume("}")) {
			struct brkcc_type *base = parse_declspec();
			bool is_td = declspec_typedef;

			if (is_td)
				brkcc_fatal("typedef inside a struct/union is not supported");
			for (;;) {
				struct declarator d;

				if (saw_flexible)
					brkcc_fatal("flexible array member must be the last member");
				d = parse_declarator(base, true);
				bool is_bitfield = false;
				long width = 0;
				int idx;

				if (consume(":")) {
					is_bitfield = true;
					if (!brkcc_is_integer(d.ty))
						brkcc_fatal("bit-field '%s' must have an integer type",
						      d.name ? d.name :
							       "<anonymous>");
					width = eval_const(parse_cond());
					if (width < 0)
						brkcc_fatal("negative bit-field width");
					if (width > (long)d.ty->size * 8)
						brkcc_fatal("bit-field width %ld exceeds its type",
						      width);
					if (width == 0 && d.name)
						brkcc_fatal("zero-width bit-field must be unnamed");
					if (width == 0 && kind == BRKCC_TY_STRUCT) {
						offset = brkcc_align_to(offset,
								  d.ty->align);
						bit_unit_offset = -1;
						bit_unit_bits = 0;
						bit_cursor = 0;
					}
					if (width == 0 && d.ty->align > max_align)
						max_align = d.ty->align;
					if (width == 0) {
						add_member(ty, NULL, d.ty);
						ty->members[ty->nmembers - 1]
							.bit_width = -1;
					}
				} else if (!d.name) {
					if (d.ty->kind != BRKCC_TY_STRUCT &&
					    d.ty->kind != BRKCC_TY_UNION)
						brkcc_fatal("%d:%d: member name is missing",
						      cur_token()->line,
						      cur_token()->col);
				}
				if (d.ty->kind == BRKCC_TY_VOID)
					brkcc_fatal("void member '%s'",
					      d.name ? d.name : "<anonymous>");
				if (d.ty->kind == BRKCC_TY_FUNC)
					brkcc_fatal("function member '%s' is not supported",
					      d.name ? d.name : "<anonymous>");
				if (!is_bitfield) {
					bool flexible = d.ty->kind == BRKCC_TY_ARRAY &&
							d.ty->array_len < 0;

					if (flexible && kind == BRKCC_TY_UNION)
						brkcc_fatal("%d:%d: flexible array member in a union",
							    cur_token()->line,
							    cur_token()->col);
					if (!flexible &&
					    ((brkcc_is_aggregate(d.ty) &&
					      !d.ty->is_complete) ||
					     (d.ty->size <= 0 &&
					      !brkcc_is_aggregate(d.ty) &&
					      d.ty->kind != BRKCC_TY_ARRAY)))
						brkcc_fatal("incomplete member type for '%s'",
						      d.name);
					if (flexible)
						saw_flexible = true;
				}
				if (!is_bitfield || width > 0) {
					add_member(ty, d.name, d.ty);
					idx = ty->nmembers - 1;
					if (is_bitfield) {
						ty->members[idx].bit_width =
							(int)width;
						if (kind == BRKCC_TY_UNION) {
							ty->members[idx].offset = 0;
							ty->members[idx].bit_offset = 0;
						} else {
							int unit_bits =
								d.ty->size * 8;

							if (bit_unit_offset < 0 ||
							    bit_unit_bits != unit_bits ||
							    bit_cursor + (int)width >
								    unit_bits) {
								offset = brkcc_align_to(
									offset,
									d.ty->align);
								bit_unit_offset =
									offset;
								bit_unit_bits =
									unit_bits;
								bit_cursor = 0;
								offset += d.ty->size;
							}
							ty->members[idx].offset =
								bit_unit_offset;
							ty->members[idx]
								.bit_offset =
								bit_cursor;
							bit_cursor += (int)width;
						}
					} else if (kind == BRKCC_TY_STRUCT) {
						offset = brkcc_align_to(offset,
								  d.ty->align);
						ty->members[idx].offset = offset;
						offset += d.ty->size;
						bit_unit_offset = -1;
						bit_unit_bits = 0;
						bit_cursor = 0;
					} else {
						ty->members[idx].offset = 0;
					}
					if (d.ty->align > max_align)
						max_align = d.ty->align;
					if (d.ty->size > max_size)
						max_size = d.ty->size;
				}
				if (consume(","))
					continue;
				expect(";");
				break;
			}
		}
		(void)offset;
		(void)max_size;
		ty->is_packed = attrs.packed;
		ty->attr_align = attrs.align;
		ty->is_complete = true;
		layout_aggregate_members(ty, attrs.packed, attrs.align);
		free(tag);
		return ty;
	}
	if (!tag)
		brkcc_fatal("expected struct/union tag or definition");
	ty = find_tag(tag_kind, tag);
	apply_type_attrs(ty, attrs.packed, attrs.align);
	free(tag);
	return ty;
}

static struct brkcc_type *parse_enum_spec(void)
{
	char *tag = NULL;

	if (is_kind(BRKCC_TK_IDENT)) {
		tag = brkcc_xstrdup(cur_token()->text);
		tok_pos++;
	}
	if (consume("{")) {
		long val = 0;
		bool negative = false;

		while (!consume("}")) {
			char *name;

			if (!is_kind(BRKCC_TK_IDENT))
				brkcc_fatal("expected enumerator name");
			name = brkcc_xstrdup(cur_token()->text);
			tok_pos++;
			if (consume("="))
				val = eval_const(parse_assign());
			if (val < 0)
				negative = true;
			add_const(name, val);
			free(name);
			val++;
			if (consume(",")) {
				if (is("}")) {
					tok_pos++;
					break;
				}
				continue;
			}
			expect("}");
			break;
		}
		{
			struct brkcc_type *ety;

			if (tag)
				ety = find_tag_current(TAG_ENUM, tag);
			else
				ety = brkcc_new_type(BRKCC_TY_INT, 4, 4,
						     false);
			ety->is_unsigned = !negative;
			ety->is_complete = true;
			free(tag);
			return ety;
		}
	}
	if (!tag)
		brkcc_fatal("expected enum tag or definition");
	{
		struct brkcc_type *ty = find_tag(TAG_ENUM, tag);

		free(tag);
		return ty;
	}
}

static void check_function_type(struct brkcc_type *ty, const char *name)
{
	int i;

	if (ty->kind != BRKCC_TY_FUNC)
		return;
	if (ty->base->kind == BRKCC_TY_ARRAY || ty->base->kind == BRKCC_TY_FUNC)
		brkcc_fatal("function '%s' cannot return an array or function", name);
	if (brkcc_is_aggregate(ty->base) && !ty->base->is_complete)
		brkcc_fatal("function '%s' returns an incomplete struct/union", name);
	for (i = 0; i < ty->nparams; i++) {
		struct brkcc_type *pt = ty->params[i].ty;

		if (brkcc_is_aggregate(pt) && !pt->is_complete)
			brkcc_fatal("function '%s' has an incomplete struct/union parameter",
			      name);
	}
}

static bool types_compatible_at(struct brkcc_type *a, struct brkcc_type *b,
				bool ignore_top_quals)
{
	int i;

	if (a == b)
		return true;
	if (!ignore_top_quals && a->quals != b->quals)
		return false;
	if (a->kind != b->kind)
		return false;
	switch (a->kind) {
	case BRKCC_TY_PTR:
		return types_compatible_at(a->base, b->base, false);
	case BRKCC_TY_ARRAY:
		if (a->array_len >= 0 && b->array_len >= 0 &&
		    a->array_len != b->array_len)
			return false;
		return types_compatible_at(a->base, b->base, false);
	case BRKCC_TY_FUNC:
		if (!types_compatible_at(a->base, b->base, true))
			return false;
		if (a->old_style || b->old_style)
			return true;
		if (a->nparams != b->nparams ||
		    a->variadic != b->variadic)
			return false;
		for (i = 0; i < a->nparams; i++) {
			if (!types_compatible_at(a->params[i].ty,
						 b->params[i].ty, true))
				return false;
		}
		return true;
	case BRKCC_TY_STRUCT:
	case BRKCC_TY_UNION:
		return brkcc_unqualify(a) == brkcc_unqualify(b);
	default:
		return a->size == b->size &&
		       a->is_unsigned == b->is_unsigned &&
		       a->is_complex == b->is_complex &&
		       a->is_plain_char == b->is_plain_char &&
		       a->is_long_long == b->is_long_long;
	}
}

/* GCC's __builtin_types_compatible_p ignores top-level qualifiers. */
static bool types_compatible(struct brkcc_type *a, struct brkcc_type *b)
{
	return types_compatible_at(a, b, true);
}

/* C11 generic selection compares complete types, qualifiers included. */
static bool types_compatible_generic(struct brkcc_type *a,
				     struct brkcc_type *b)
{
	return types_compatible_at(a, b, false);
}

static void check_redeclaration(struct brkcc_obj *fn, struct brkcc_type *ty)
{
	struct brkcc_type *old = fn->ty;
	int i;

	if (!old || fn->defined || fn_state_for(fn)->implicit)
		return;
	if (!types_compatible(old->base, ty->base) ||
	    old->base->kind == BRKCC_TY_ARRAY || old->base->kind == BRKCC_TY_FUNC)
		brkcc_fatal("conflicting types for function '%s'", fn->name);
	/* An old-style declaration does not constrain the parameters. */
	if ((old->nparams == 0 && !old->variadic) || old->old_style ||
	    (ty->nparams == 0 && !ty->variadic) || ty->old_style)
		return;
	if (old->nparams != ty->nparams || old->variadic != ty->variadic)
		brkcc_fatal("conflicting types for function '%s'", fn->name);
	for (i = 0; i < old->nparams; i++) {
		if (!types_compatible(old->params[i].ty, ty->params[i].ty))
			brkcc_fatal("conflicting types for function '%s'",
			      fn->name);
	}
}

static struct brkcc_obj *get_function_obj(const char *name)
{
	struct brkcc_obj *o = brkcc_find_global(name);

	if (o) {
		if (!o->is_function)
			brkcc_fatal("'%s' is not a function", name);
		return o;
	}
	o = brkcc_new_global(name, brkcc_ty_func(brkcc_ty_int, NULL, 0, true));
	o->is_function = true;
	o->sym = brkcc_new_sym(name, BRKCC_SEC_TEXT, 0, 4);
	fn_state_for(o)->implicit = true;
	return o;
}

struct cleanup_entry {
	struct brkcc_obj *var;
	char *fn;
	struct cleanup_entry *next;
};

struct cleanup_level {
	struct cleanup_entry *entries;
	struct cleanup_level *parent;
};

static struct cleanup_level *cleanup_levels;
static struct cleanup_level *cleanup_loop_level;
static struct cleanup_level *cleanup_break_level;

static void cleanup_level_push(void)
{
	struct cleanup_level *l = brkcc_xcalloc(1, sizeof(*l));

	l->parent = cleanup_levels;
	cleanup_levels = l;
}

static struct cleanup_level *cleanup_level_pop(void)
{
	struct cleanup_level *l = cleanup_levels;

	if (l)
		cleanup_levels = l->parent;
	return l;
}

static void cleanup_register(struct brkcc_obj *var, const char *fn)
{
	struct cleanup_entry *e;

	if (!cleanup_levels)
		brkcc_fatal("cleanup attribute outside a block scope");
	e = brkcc_xcalloc(1, sizeof(*e));
	e->var = var;
	e->fn = brkcc_xstrdup(fn);
	e->next = cleanup_levels->entries;
	cleanup_levels->entries = e;
}

static struct brkcc_node *cleanup_call_node(struct cleanup_entry *e)
{
	struct brkcc_node *call = brkcc_new_node(BRKCC_ND_CALL);
	struct brkcc_obj *fn = get_function_obj(e->fn);

	call->var = fn;
	call->args = brkcc_xcalloc(1, sizeof(*call->args));
	call->args[0] = new_unary(BRKCC_ND_ADDR, brkcc_new_var_node(e->var));
	call->nargs = 1;
	apply_call_type(call);
	record_pending_call(call);
	return call;
}

static void cleanup_emit_level(struct cleanup_level *l,
			       struct brkcc_node ***tail)
{
	struct cleanup_entry *e;

	if (!l)
		return;
	for (e = l->entries; e; e = e->next) {
		struct brkcc_node *st = brkcc_new_node(BRKCC_ND_EXPR_STMT);

		st->lhs = cleanup_call_node(e);
		**tail = st;
		*tail = &st->next;
	}
}

static void cleanup_emit_to(struct cleanup_level *stop,
			    struct brkcc_node ***tail)
{
	struct cleanup_level *l;

	for (l = cleanup_levels; l && l != stop; l = l->parent)
		cleanup_emit_level(l, tail);
}

static struct brkcc_node *cleanup_wrap(struct brkcc_node *jump,
				       struct cleanup_level *stop)
{
	struct brkcc_node *blk = brkcc_new_node(BRKCC_ND_BLOCK);
	struct brkcc_node **tail = &blk->body;

	cleanup_emit_to(stop, &tail);
	*tail = jump;
	return blk;
}

struct label_level {
	const char *name;
	struct cleanup_level *level;
	struct label_level *next;
};

struct goto_fixup {
	struct brkcc_node *block;
	struct brkcc_node *jump;
	struct cleanup_level *from;
	const char *name;
	struct goto_fixup *next;
};

static struct label_level *label_levels;
static struct goto_fixup *goto_fixups;

static void cleanup_record_label(const char *name)
{
	struct label_level *l = brkcc_xcalloc(1, sizeof(*l));

	l->name = name;
	l->level = cleanup_levels;
	l->next = label_levels;
	label_levels = l;
}

static struct brkcc_node *cleanup_goto_node(struct brkcc_node *jump)
{
	struct goto_fixup *f = brkcc_xcalloc(1, sizeof(*f));
	struct brkcc_node *blk = brkcc_new_node(BRKCC_ND_BLOCK);

	blk->body = jump;
	f->block = blk;
	f->jump = jump;
	f->from = cleanup_levels;
	f->name = jump->label_name;
	f->next = goto_fixups;
	goto_fixups = f;
	return blk;
}

static bool cleanup_level_on_chain(struct cleanup_level *a,
				   struct cleanup_level *l)
{
	for (; l; l = l->parent) {
		if (l == a)
			return true;
	}
	return false;
}

static void cleanup_resolve_gotos(void)
{
	struct goto_fixup *f;

	for (f = goto_fixups; f; f = f->next) {
		struct label_level *ll;
		struct cleanup_level *common;
		struct cleanup_level *l;
		struct brkcc_node *head = NULL;
		struct brkcc_node **tail = &head;

		for (ll = label_levels; ll; ll = ll->next) {
			if (!strcmp(ll->name, f->name))
				break;
		}
		if (!ll)
			continue;
		common = f->from;
		while (common && !cleanup_level_on_chain(common, ll->level))
			common = common->parent;
		for (l = f->from; l && l != common; l = l->parent)
			cleanup_emit_level(l, &tail);
		if (!head)
			continue;
		*tail = f->jump;
		f->block->body = head;
	}
	goto_fixups = NULL;
	label_levels = NULL;
}

static void declare_function(struct declarator d, bool is_static)
{
	struct brkcc_obj *fn;

	if (!d.name)
		brkcc_fatal("function name is missing");
	fn = get_function_obj(d.name);
	check_redeclaration(fn, d.ty);
	if (!fn->defined)
		fn->ty = d.ty;
	fn_state_for(fn)->implicit = false;
	if (d.asm_name) {
		struct brkcc_obj *target = brkcc_find_global(d.asm_name);

		if (fn->sym) {
			if (strcmp(fn->sym->name, d.asm_name)) {
				if (fn->sym->defined)
					brkcc_fatal("conflicting asm label for function '%s'",
						    d.name);
				free(fn->sym->name);
				fn->sym->name = brkcc_xstrdup(d.asm_name);
			}
		} else if (target && target->is_function && target->sym) {
			fn->sym = target->sym;
		}
	}
	if (!fn->sym)
		fn->sym = brkcc_new_sym(d.asm_name ? d.asm_name : d.name,
					BRKCC_SEC_TEXT, 0, 4);
	if (is_static)
		brkcc_make_local_sym(fn->sym);
	if (d.is_weak && !fn->sym->is_static)
		fn->sym->is_weak = true;
	if (d.is_inline && !is_static && !d.is_extern)
		fn->sym->is_weak = true;
	if (d.section && strncmp(d.section, ".text", 5))
		brkcc_fatal("unsupported function section '%s'", d.section);
	if (d.visibility)
		fn->sym->visibility = d.visibility;
	if (d.alias) {
		if (fn->defined)
			brkcc_fatal("redefinition of function '%s'", d.name);
		if (!strcmp(d.name, d.alias))
			brkcc_fatal("function '%s' cannot alias itself", d.name);
		{
			struct brkcc_obj *target = brkcc_find_global(d.alias);

			fn->sym->alias_name = brkcc_xstrdup(
				target && target->sym ? target->sym->name :
						       d.alias);
		}
		fn->sym->defined = true;
		fn->defined = true;
	}
	patch_calls_for(fn);
}

static void parse_function(struct declarator d, bool is_static)
{
	struct brkcc_obj *fn = get_function_obj(d.name);
	int i;

	if (d.ty->old_style) {
		struct param_placeholder *saved = param_placeholders;
		struct tag_sym *outer_tags = tags;

		parser_scope_enter();
		param_placeholders = NULL;
		for (i = 0; i < d.ty->nparams; i++) {
			if (d.ty->params[i].obj)
				add_param_placeholder(d.ty->params[i].obj);
		}
		while (is_typename() || is("register")) {
			struct brkcc_type *base = parse_declspec();

			for (;;) {
				struct declarator pd =
					parse_declarator(base, false);
				int k;

				if (!pd.name)
					brkcc_fatal("parameter name missing in old-style definition");
				if (pd.ty->kind == BRKCC_TY_ARRAY) {
					unsigned int aq = pd.ty->quals;

					pd.ty = brkcc_qualify(
						brkcc_ty_ptr(pd.ty->base), aq);
				} else if (pd.ty->kind == BRKCC_TY_FUNC) {
					pd.ty = brkcc_ty_ptr(pd.ty);
				}
				for (k = 0; k < d.ty->nparams; k++) {
					if (d.ty->params[k].name &&
					    !strcmp(d.ty->params[k].name,
						    pd.name))
						break;
				}
				if (k == d.ty->nparams)
					brkcc_fatal("declaration for non-parameter '%s'",
						    pd.name);
				d.ty->params[k].ty = pd.ty;
				if (d.ty->params[k].obj)
					d.ty->params[k].obj->ty = pd.ty;
				if (consume(","))
					continue;
				expect(";");
				break;
			}
		}
		if (tags != outer_tags)
			d.ty->param_tags = tags;
		parser_scope_leave();
		d.ty->old_style = false;
		param_placeholders = saved;
	}
	if (d.alias)
		brkcc_fatal("alias function '%s' cannot have a body", d.name);
	if (fn->defined)
		brkcc_fatal("redefinition of function '%s'", d.name);
	check_redeclaration(fn, d.ty);
	fn->ty = d.ty;
	fn->defined = true;
	fn->sym->defined = true;
	fn_state_for(fn)->implicit = false;
	if (is_static)
		brkcc_make_local_sym(fn->sym);
	if (d.is_weak && !fn->sym->is_static)
		fn->sym->is_weak = true;
	if (d.is_inline && !is_static && !d.is_extern)
		fn->sym->is_weak = true;
	if (d.section && strncmp(d.section, ".text", 5))
		brkcc_fatal("unsupported function section '%s'", d.section);
	if (d.visibility)
		fn->sym->visibility = d.visibility;
	if (d.constructor)
		add_array_entry(fn->sym, BRKCC_SEC_INIT_ARRAY);
	if (d.destructor)
		add_array_entry(fn->sym, BRKCC_SEC_FINI_ARRAY);
	patch_calls_for(fn);
	brkcc_locals_size = 24;
	label_levels = NULL;
	goto_fixups = NULL;
	brkcc_enter_scope();
	for (i = 0; i < d.ty->nparams; i++) {
		struct brkcc_param *p = &d.ty->params[i];

		if (!p->name)
			brkcc_fatal("parameter name is missing in definition of '%s'",
			      d.name);
		p->obj = brkcc_new_local(p->name, p->ty, true, i);
	}
	if (d.ty->variadic)
		fn->va_area = brkcc_new_local("__cc_va_area", brkcc_ty_array(brkcc_ty_ulong, 16),
					false, 0);
	else
		fn->va_area = NULL;
	if (brkcc_is_aggregate(d.ty->base))
		fn->ret_ptr = brkcc_new_local(".retptr", brkcc_ty_ptr(d.ty->base), false,
					0);
	else
		fn->ret_ptr = NULL;
	current_fn_ret = d.ty->base;
	current_fn_name = d.name;
	{
		struct tag_sym *saved_tags = tags;
		struct tag_sym *saved_start = tag_scope_start;

		if (d.ty->param_tags)
			tags = (struct tag_sym *)d.ty->param_tags;
		fn->body = parse_block();
		tags = saved_tags;
		tag_scope_start = saved_start;
	}
	cleanup_resolve_gotos();
	current_fn_ret = NULL;
	current_fn_name = NULL;
	fn->frame_size = brkcc_align_to(brkcc_locals_size, 16);
	brkcc_leave_scope();
}

/* ------------------------------------------------------------------ */
/* constant expressions and global initialisers                        */
/* ------------------------------------------------------------------ */

static long truncate_const(long v, struct brkcc_type *ty)
{
	if (ty->kind == BRKCC_TY_BOOL)
		return v != 0;
	if (ty->kind == BRKCC_TY_PTR || ty->kind == BRKCC_TY_ARRAY ||
	    ty->kind == BRKCC_TY_FUNC || ty->size >= 8)
		return v;
	if (ty->size == 1) {
		v &= 0xff;
		if (!ty->is_unsigned)
			v = (v ^ 0x80L) - 0x80L;
	} else if (ty->size == 2) {
		v &= 0xffff;
		if (!ty->is_unsigned)
			v = (v ^ 0x8000L) - 0x8000L;
	} else if (ty->size == 4) {
		v &= 0xffffffffL;
		if (!ty->is_unsigned)
			v = (v ^ 0x80000000L) - 0x80000000L;
	}
	return v;
}

static long eval_const(struct brkcc_node *n)
{
	switch (n->kind) {
	case BRKCC_ND_NUM:
		return n->val;
	case BRKCC_ND_NEG:
		return -eval_const(n->lhs);
	case BRKCC_ND_NOT:
		return !eval_const(n->lhs);
	case BRKCC_ND_BITNOT:
		return ~eval_const(n->lhs);
	case BRKCC_ND_CAST:
		return truncate_const(eval_const(n->lhs), n->ty);
	case BRKCC_ND_ADD:
		return eval_const(n->lhs) + eval_const(n->rhs);
	case BRKCC_ND_SUB:
		return eval_const(n->lhs) - eval_const(n->rhs);
	case BRKCC_ND_MUL:
		return eval_const(n->lhs) * eval_const(n->rhs);
	case BRKCC_ND_DIV: {
		long b = eval_const(n->rhs);

		if (b == 0)
			brkcc_fatal("division by zero in constant expression");
		return eval_const(n->lhs) / b;
	}
	case BRKCC_ND_MOD: {
		long b = eval_const(n->rhs);

		if (b == 0)
			brkcc_fatal("division by zero in constant expression");
		return eval_const(n->lhs) % b;
	}
	case BRKCC_ND_BITAND:
		return eval_const(n->lhs) & eval_const(n->rhs);
	case BRKCC_ND_BITOR:
		return eval_const(n->lhs) | eval_const(n->rhs);
	case BRKCC_ND_BITXOR:
		return eval_const(n->lhs) ^ eval_const(n->rhs);
	case BRKCC_ND_SHL:
		return eval_const(n->lhs) << eval_const(n->rhs);
	case BRKCC_ND_SHR:
		return eval_const(n->lhs) >> eval_const(n->rhs);
	case BRKCC_ND_EQ:
		return eval_const(n->lhs) == eval_const(n->rhs);
	case BRKCC_ND_NE:
		return eval_const(n->lhs) != eval_const(n->rhs);
	case BRKCC_ND_LT:
		return eval_const(n->lhs) < eval_const(n->rhs);
	case BRKCC_ND_LE:
		return eval_const(n->lhs) <= eval_const(n->rhs);
	case BRKCC_ND_GT:
		return eval_const(n->lhs) > eval_const(n->rhs);
	case BRKCC_ND_GE:
		return eval_const(n->lhs) >= eval_const(n->rhs);
	case BRKCC_ND_LOGAND:
		return eval_const(n->lhs) && eval_const(n->rhs);
	case BRKCC_ND_LOGOR:
		return eval_const(n->lhs) || eval_const(n->rhs);
	case BRKCC_ND_COND:
		return eval_const(n->cond) ? eval_const(n->then) :
					     eval_const(n->els);
	case BRKCC_ND_ADDR:
	case BRKCC_ND_DEREF:
	case BRKCC_ND_MEMBER: {
		long v;

		if (!addr_const(n, &v) && !lvalue_const(n, &v))
			brkcc_fatal("not a constant expression");
		return v;
	}
	default:
		brkcc_fatal("%d:%d: not a constant expression",
			    cur_token()->line, cur_token()->col);
		return 0;
	}
}

static bool expr_has_float(struct brkcc_node *n)
{
	if (!n)
		return false;
	if (brkcc_is_float(n->ty))
		return true;
	switch (n->kind) {
	case BRKCC_ND_FLOAT:
		return true;
	case BRKCC_ND_CAST:
	case BRKCC_ND_NEG:
	case BRKCC_ND_NOT:
	case BRKCC_ND_BITNOT:
		return expr_has_float(n->lhs);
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
	case BRKCC_ND_LOGAND:
	case BRKCC_ND_LOGOR:
	case BRKCC_ND_COMMA:
		return expr_has_float(n->lhs) || expr_has_float(n->rhs);
	case BRKCC_ND_COND:
		return expr_has_float(n->cond) || expr_has_float(n->then) ||
		       expr_has_float(n->els);
	default:
		return false;
	}
}

static double round_const_type(struct brkcc_type *ty, double v)
{
	if (ty->kind == BRKCC_TY_FLOAT)
		return (double)(float)v;
	return v;
}

/*
 * Constant evaluator for initialisers that involve floating point.
 * Integer-only subtrees are evaluated by eval_const so 64-bit values keep
 * their exact bit pattern.
 */
static double eval_const_double(struct brkcc_node *n)
{
	double a;
	double b;

	if (!expr_has_float(n))
		return (double)eval_const(n);
	switch (n->kind) {
	case BRKCC_ND_FLOAT:
		return round_const_type(n->ty, n->fval);
	case BRKCC_ND_CAST:
		a = eval_const_double(n->lhs);
		if (brkcc_is_float(n->ty))
			return round_const_type(n->ty, a);
		if (n->ty->kind == BRKCC_TY_VOID)
			return 0.0;
		if (n->ty->kind == BRKCC_TY_PTR)
			return (double)(long)a;
		return (double)truncate_const((long)a, n->ty);
	case BRKCC_ND_NEG:
		return round_const_type(n->ty, -eval_const_double(n->lhs));
	case BRKCC_ND_NOT:
		return eval_const_double(n->lhs) == 0.0;
	case BRKCC_ND_BITNOT:
		return (double)~((long)eval_const_double(n->lhs));
	case BRKCC_ND_ADD:
		return round_const_type(n->ty, eval_const_double(n->lhs) +
							eval_const_double(n->rhs));
	case BRKCC_ND_SUB:
		return round_const_type(n->ty, eval_const_double(n->lhs) -
							eval_const_double(n->rhs));
	case BRKCC_ND_MUL:
		return round_const_type(n->ty, eval_const_double(n->lhs) *
							eval_const_double(n->rhs));
	case BRKCC_ND_DIV:
		a = eval_const_double(n->lhs);
		b = eval_const_double(n->rhs);
		if (brkcc_is_float(n->ty)) {
			if (b == 0.0)
				brkcc_fatal("division by zero in constant expression");
			return round_const_type(n->ty, a / b);
		}
		if ((long)b == 0)
			brkcc_fatal("division by zero in constant expression");
		return (double)((long)a / (long)b);
	case BRKCC_ND_MOD:
		a = eval_const_double(n->lhs);
		b = eval_const_double(n->rhs);
		if ((long)b == 0)
			brkcc_fatal("division by zero in constant expression");
		return (double)((long)a % (long)b);
	case BRKCC_ND_BITAND:
		return (double)((long)eval_const_double(n->lhs) &
				(long)eval_const_double(n->rhs));
	case BRKCC_ND_BITOR:
		return (double)((long)eval_const_double(n->lhs) |
				(long)eval_const_double(n->rhs));
	case BRKCC_ND_BITXOR:
		return (double)((long)eval_const_double(n->lhs) ^
				(long)eval_const_double(n->rhs));
	case BRKCC_ND_SHL:
		return (double)((long)eval_const_double(n->lhs) <<
				(long)eval_const_double(n->rhs));
	case BRKCC_ND_SHR:
		return (double)((long)eval_const_double(n->lhs) >>
				(long)eval_const_double(n->rhs));
	case BRKCC_ND_EQ:
		return eval_const_double(n->lhs) == eval_const_double(n->rhs);
	case BRKCC_ND_NE:
		return eval_const_double(n->lhs) != eval_const_double(n->rhs);
	case BRKCC_ND_LT:
		return eval_const_double(n->lhs) < eval_const_double(n->rhs);
	case BRKCC_ND_LE:
		return eval_const_double(n->lhs) <= eval_const_double(n->rhs);
	case BRKCC_ND_GT:
		return eval_const_double(n->lhs) > eval_const_double(n->rhs);
	case BRKCC_ND_GE:
		return eval_const_double(n->lhs) >= eval_const_double(n->rhs);
	case BRKCC_ND_LOGAND:
		return eval_const_double(n->lhs) != 0.0 &&
		       eval_const_double(n->rhs) != 0.0;
	case BRKCC_ND_LOGOR:
		return eval_const_double(n->lhs) != 0.0 ||
		       eval_const_double(n->rhs) != 0.0;
	case BRKCC_ND_COND:
		return eval_const_double(n->cond) != 0.0 ?
			       eval_const_double(n->then) :
			       eval_const_double(n->els);
	case BRKCC_ND_COMMA:
		(void)eval_const_double(n->lhs);
		return eval_const_double(n->rhs);
	default:
		brkcc_fatal("not a constant expression");
		return 0.0;
	}
}

static void store_int(unsigned char *p, long val, int size)
{
	int i;

	for (i = 0; i < size; i++)
		p[i] = (unsigned char)((unsigned long)val >> (i * 8));
}

static void store_float(unsigned char *p, double val, struct brkcc_type *ty)
{
	if (ty->kind == BRKCC_TY_FLOAT) {
		float f = (float)val;

		memcpy(p, &f, sizeof(f));
	} else {
		double d = val;

		memcpy(p, &d, sizeof(d));
	}
}

static void clear_data_reloc_range(struct brkcc_sym *s, int offset, int size);

static void materialize_scalar_global(struct brkcc_sym *s, struct brkcc_type *ty,
				      struct brkcc_node *expr, int offset)
{
	clear_data_reloc_range(s, offset, ty->size);
	if (brkcc_is_float(ty)) {
		store_float(s->init + offset, eval_const_double(expr), ty);
		return;
	}
	if (expr_has_float(expr)) {
		long v = (long)eval_const_double(expr);

		store_int(s->init + offset, truncate_const(v, ty), ty->size);
		return;
	}
	store_int(s->init + offset, eval_const(expr), ty->size);
}

static struct brkcc_sym *new_string_sym(const unsigned char *bytes, int len,
					int align)
{
	static int str_id;
	char name[32];
	struct brkcc_sym *s;

	snprintf(name, sizeof(name), ".Lstr%d", str_id++);
	s = brkcc_new_sym(name, BRKCC_SEC_RODATA, len, align);
	s->init = brkcc_xmalloc((size_t)(len > 0 ? len : 1));
	memcpy(s->init, bytes, (size_t)len);
	s->defined = true;
	s->is_static =
		true; /* local data; never resolved by name across units */
	return s;
}

/* Concatenate adjacent string literal tokens, as C does. */
static int concat_strings(unsigned char **out, int *width)
{
	struct brkcc_buf b;
	int w = 0;

	brkcc_buf_init(&b);
	while (is_kind(BRKCC_TK_STR)) {
		struct brkcc_token *t = cur_token();
		int n = t->str_len;

		if (w && t->str_width != w)
			brkcc_fatal("cannot concatenate strings with different element widths");
		w = t->str_width;
		if (b.len > 0)
			b.len -= w; /* drop the previous terminating code unit */
		brkcc_buf_grow(&b, n);
		memcpy(b.data + b.len, t->str, (size_t)n);
		b.len += n;
		tok_pos++;
	}
	*out = b.data;
	*width = w ? w : 1;
	return b.len;
}

enum {
	INIT_EXPR = 0,
	INIT_LIST,
	INIT_STRING,
};

struct init {
	int kind;
	struct brkcc_node *expr;
	struct init **items;
	int *indices;
	int n;
	int max_index;
	unsigned char *str;
	int str_len;
	int str_width;
};

static struct init *parse_initializer(struct brkcc_type *ty);
static struct brkcc_type *copy_incomplete_array(struct brkcc_type *ty);
static void add_data_reloc(struct brkcc_sym *s, int offset, struct brkcc_sym *target,
			   long addend);
static void clear_data_reloc_range(struct brkcc_sym *s, int offset, int size);
static int init_extent(struct brkcc_type *ty, struct init *in, int offset);
static void materialize_global_init(struct brkcc_sym *s, struct brkcc_type *ty,
				    struct init *in, int offset);

static void parse_global_var(struct declarator d, bool is_static,
			     bool is_extern)
{
	struct brkcc_obj *v;
	struct brkcc_sym *s;
	struct init *init = NULL;
	bool has_init;

	if (!d.name)
		brkcc_fatal("variable name is missing");
	if (d.ty->kind == BRKCC_TY_FUNC)
		brkcc_fatal("unexpected function declarator");
	if (d.ty->kind == BRKCC_TY_VOID)
		brkcc_fatal("incomplete type for '%s'", d.name);
	if (d.ty->is_vla)
		brkcc_fatal("variable-length array '%s' cannot have file scope", d.name);
	if (d.cleanup)
		brkcc_fatal("cleanup attribute requires automatic storage");
	d.ty = copy_incomplete_array(d.ty);
	if (brkcc_is_aggregate(d.ty) && !d.ty->is_complete)
		brkcc_fatal("incomplete type for '%s'", d.name);
	v = brkcc_find_global(d.name);
	if (v && v->is_function)
		brkcc_fatal("'%s' is already a function", d.name);
	has_init = is("=");
	if (d.asm_name && !has_init && !d.alias) {
		struct brkcc_obj *target = brkcc_find_global(d.asm_name);

		if (target && target->sym && !target->is_function) {
			if (!v)
				v = brkcc_new_global(d.name, d.ty);
			else
				v->ty = d.ty;
			v->is_function = false;
			v->defined = true;
			v->is_tentative = true;
			v->sym = target->sym;
			return;
		}
	}
	if (d.alias) {
		if (has_init)
			brkcc_fatal("alias variable '%s' cannot have an initializer",
				    d.name);
		if (v && v->defined)
			brkcc_fatal("redefinition of '%s'", d.name);
		if (!strcmp(d.name, d.alias))
			brkcc_fatal("variable '%s' cannot alias itself", d.name);
		if (!v)
			v = brkcc_new_global(d.name, d.ty);
		else
			v->ty = d.ty;
		v->is_function = false;
		v->defined = true;
		v->is_tentative = false;
		s = brkcc_new_sym(d.asm_name ? d.asm_name : d.name,
				  BRKCC_SEC_BSS, d.ty->size, d.ty->align);
		s->defined = true;
		{
			struct brkcc_obj *target = brkcc_find_global(d.alias);

			s->alias_name = brkcc_xstrdup(
				target && target->sym ? target->sym->name :
						       d.alias);
		}
		s->visibility = d.visibility;
		if (is_static)
			brkcc_make_local_sym(s);
		if (d.is_weak && !s->is_static)
			s->is_weak = true;
		v->sym = s;
		return;
	}
	if (v && v->defined) {
		if (is_extern && !has_init)
			return;
		/*
		 * C99 tentative definitions may be repeated, and a later
		 * declaration with an initializer completes them.  Two real
		 * initializers are still a redefinition.
		 */
		if (has_init && !v->is_tentative)
			brkcc_fatal("redefinition of '%s'", d.name);
		if (!has_init && !v->is_tentative)
			return;
	}
	if (has_init) {
		tok_pos++;
		init = parse_initializer(d.ty);
	}
	if (declspec_auto) {
		if (!init || init->kind != INIT_EXPR || !init->expr)
			brkcc_fatal("__auto_type requires an initializer");
		if (d.ty != auto_placeholder)
			brkcc_fatal("__auto_type requires a plain identifier declarator");
		if (is_extern)
			brkcc_fatal("__auto_type cannot be extern");
		d.ty = brkcc_decay(init->expr->ty);
		if (d.ty->kind == BRKCC_TY_VOID)
			brkcc_fatal("__auto_type cannot infer void");
	}
	if (d.ty->kind == BRKCC_TY_ARRAY && d.ty->array_len < 0) {
		int len;

		if ((is_extern || !init) && !has_init) {
			/* Completed by a later definition. */
		} else {
			if (!init)
				brkcc_fatal("array size is missing for '%s'", d.name);
			if (init->kind == INIT_STRING)
				len = init->str_len / init->str_width;
			else if (init->kind == INIT_LIST)
				len = init->max_index;
			else
				brkcc_fatal("cannot infer array size for '%s'", d.name);
			if (len < 0)
				brkcc_fatal("cannot infer array size for '%s'",
					    d.name);
			d.ty->array_len = len;
			d.ty->size = d.ty->base->size * len;
		}
	}
	if (init && init->kind == INIT_STRING) {
		if (d.ty->kind != BRKCC_TY_ARRAY ||
		    d.ty->base->size != init->str_width)
			brkcc_fatal("invalid string initialiser");
		if (init->str_len / init->str_width - 1 > d.ty->array_len)
			brkcc_fatal("initialiser string too long");
	}
	if (!v)
		v = brkcc_new_global(d.name, d.ty);
	else
		v->ty = d.ty;
	v->is_function = false;
	s = v->sym;
	if (!s) {
		s = brkcc_new_sym(d.asm_name ? d.asm_name : d.name,
				  BRKCC_SEC_BSS, d.ty->size, d.ty->align);
		v->sym = s;
	}
	if (is_static)
		brkcc_make_local_sym(s);
	if (d.is_weak && !s->is_static)
		s->is_weak = true;
	if (d.visibility)
		s->visibility = d.visibility;
	s->size = d.ty->size;
	s->align = d.ty->align;
	s->is_tls = d.is_tls || (d.section &&
		 (!strncmp(d.section, ".tdata", 6) ||
		  !strncmp(d.section, ".tbss", 5)));
	if (has_init) {
		v->defined = true;
		v->is_tentative = false;
		s->defined = true;
		s->sec = section_attr_kind(d.section, s->is_tls, true);
		s->size = d.ty->size;
		{
			int need = init_extent(d.ty, init, 0);

			if (need > s->size)
				s->size = need;
		}
		s->init = brkcc_xcalloc(1, (size_t)(s->size > 0 ? s->size : 1));
		materialize_global_init(s, d.ty, init, 0);
	} else if (is_extern) {
		v->defined = false;
		s->defined = false;
		s->sec = section_attr_kind(d.section, s->is_tls, false);
	} else {
		v->defined = true;
		v->is_tentative = true;
		s->defined = true;
		s->sec = section_attr_kind(d.section, s->is_tls, false);
		s->size = d.ty->size;
	}
	if (d.ty->size <= 0 &&
	    !(d.ty->kind == BRKCC_TY_ARRAY &&
	      (d.ty->array_len >= 0 || !has_init)) &&
	    !(brkcc_is_aggregate(d.ty) && d.ty->is_complete))
		brkcc_fatal("incomplete type for '%s'", d.name);
}

/* ---- local aggregate initialisers ---- */

static struct init *new_init(int kind)
{
	struct init *in = brkcc_xcalloc(1, sizeof(*in));

	in->kind = kind;
	return in;
}

static void init_add(struct init *in, struct init *item, int index)
{
	in->items =
		brkcc_xrealloc(in->items, (size_t)(in->n + 1) * sizeof(*in->items));
	in->indices = brkcc_xrealloc(in->indices,
			       (size_t)(in->n + 1) * sizeof(*in->indices));
	in->items[in->n] = item;
	in->indices[in->n] = index;
	in->n++;
	if (index + 1 > in->max_index)
		in->max_index = index + 1;
}

static struct brkcc_member *find_member_at(struct brkcc_type *ty,
					   const char *name, int base);

static int member_index(struct brkcc_type *ty, const char *name)
{
	int i;

	for (i = 0; i < ty->nmembers; i++) {
		if (ty->members[i].name &&
		    !strcmp(ty->members[i].name, name))
			return i;
	}
	return -1;
}

static int anonymous_member_index(struct brkcc_type *ty, const char *name)
{
	int i;

	for (i = 0; i < ty->nmembers; i++) {
		struct brkcc_member *m = &ty->members[i];

		if (!m->name && brkcc_is_aggregate(m->ty) &&
		    find_member_at(m->ty, name, 0))
			return i;
	}
	return -1;
}

static int next_named_member(struct brkcc_type *ty, int idx)
{
	while (idx < ty->nmembers && !ty->members[idx].name &&
	       !(ty->members[idx].bit_width == 0 &&
		 brkcc_is_aggregate(ty->members[idx].ty)))
		idx++;
	return idx;
}

static struct init *parse_flat(struct brkcc_type *ty);

static struct brkcc_type *designator_elem(struct brkcc_type *ty, int idx)
{
	if (ty->kind == BRKCC_TY_ARRAY) {
		if (idx < 0 || (ty->array_len >= 0 && idx >= ty->array_len))
			brkcc_fatal("array initialiser index out of range");
		return ty->base;
	}
	if (ty->kind == BRKCC_TY_STRUCT || ty->kind == BRKCC_TY_UNION) {
		if (idx < 0 || idx >= ty->nmembers)
			brkcc_fatal("struct/union initialiser index out of range");
		return ty->members[idx].ty;
	}
	brkcc_fatal("designator on a non-aggregate type");
	return NULL;
}

static struct init *parse_designated_value(struct brkcc_type *elem)
{
	if (is("{"))
		return parse_initializer(elem);
	if (elem->is_complex)
		return parse_initializer(elem);
	if (brkcc_is_aggregate(elem) || elem->kind == BRKCC_TY_ARRAY)
		return parse_flat(elem);
	return parse_initializer(elem);
}

static struct init *parse_designated_chain(struct brkcc_type *ty, int *idx_out,
					   int *hi_out)
{
	int idx = -1;
	struct brkcc_type *elem;
	struct init *in;

	if (consume(".")) {
		char *mname;

		if (ty->kind != BRKCC_TY_STRUCT && ty->kind != BRKCC_TY_UNION)
			brkcc_fatal("field designator on a non-struct type");
		if (!is_kind(BRKCC_TK_IDENT))
			brkcc_fatal("expected field name after '.'");
		mname = brkcc_xstrdup(cur_token()->text);
		tok_pos++;
		idx = member_index(ty, mname);
		if (idx < 0) {
			int anon = anonymous_member_index(ty, mname);
			int child_idx;
			int child_hi;
			struct init *child;
			int j;

			if (anon < 0)
				brkcc_fatal("no member named '%s'", mname);
			free(mname);
			tok_pos -= 2;
			child = parse_designated_chain(ty->members[anon].ty,
						       &child_idx, &child_hi);
			in = new_init(INIT_LIST);
			for (j = child_idx; j <= child_hi; j++)
				init_add(in, child, j);
			*idx_out = anon;
			*hi_out = anon;
			return in;
		}
		free(mname);
		*hi_out = idx;
	} else if (consume("[")) {
		long v;
		long w;

		if (ty->kind != BRKCC_TY_ARRAY)
			brkcc_fatal("array designator on a non-array type");
		v = eval_const(parse_expr());
		if (consume("...")) {
			w = eval_const(parse_expr());
			if (w < v)
				brkcc_fatal("decreasing array designator range");
		} else {
			w = v;
		}
		expect("]");
		if (v < 0)
			brkcc_fatal("negative array designator");
		if (ty->array_len >= 0 && w >= ty->array_len)
			brkcc_fatal("array designator range out of bounds");
		idx = (int)v;
		*hi_out = (int)w;
	} else {
		brkcc_fatal("expected a designator");
	}
	elem = designator_elem(ty, idx);
	if (is(".") || is("[")) {
		int child_idx;
		int child_hi;
		struct init *child =
			parse_designated_chain(elem, &child_idx, &child_hi);
		int j;

		in = new_init(INIT_LIST);
		for (j = child_idx; j <= child_hi; j++)
			init_add(in, child, j);
	} else {
		expect("=");
		in = parse_designated_value(elem);
	}
	*idx_out = idx;
	return in;
}

static struct init *parse_initializer(struct brkcc_type *ty)
{
	struct init *in;

	if (ty->kind == BRKCC_TY_ARRAY && is_kind(BRKCC_TK_STR) &&
	    ty->base->size == cur_token()->str_width) {
		in = new_init(INIT_STRING);
		in->str_len = concat_strings(&in->str, &in->str_width);
		return in;
	}

	if (ty->is_complex && is("{")) {
		struct brkcc_node *e;
		struct brkcc_node *e2;

		tok_pos++;
		if (consume("}"))
			return new_init(INIT_LIST);
		if (is("{")) {
			in = parse_initializer(ty);
			consume(",");
			expect("}");
			return in;
		}
		e = parse_assign();
		if (consume(",")) {
			if (consume("}")) {
				in = new_init(INIT_LIST);
				{
					struct init *item = new_init(INIT_EXPR);

					item->expr = e;
					init_add(in, item, 0);
				}
				return in;
			}
			e2 = parse_assign();
			consume(",");
			expect("}");
			in = new_init(INIT_LIST);
			{
				struct init *item = new_init(INIT_EXPR);

				item->expr = e;
				init_add(in, item, 0);
				item = new_init(INIT_EXPR);
				item->expr = e2;
				init_add(in, item, 1);
			}
			return in;
		}
		expect("}");
		if (brkcc_is_complex(e->ty)) {
			in = new_init(INIT_EXPR);
			in->expr = e;
			return in;
		}
		in = new_init(INIT_LIST);
		{
			struct init *item = new_init(INIT_EXPR);

			item->expr = e;
			init_add(in, item, 0);
		}
		return in;
	}

	if (is("{")) {
		/* Scalar braces, e.g. int x = { 1 }; */
		if (!brkcc_is_aggregate(ty) && ty->kind != BRKCC_TY_ARRAY) {
			struct init *one;

			tok_pos++;
			one = parse_initializer(ty);
			consume(",");
			expect("}");
			return one;
		}
		tok_pos++;
		in = new_init(INIT_LIST);
		if (consume("}"))
			return in;
		{
			int next_index = 0;

			for (;;) {
				struct brkcc_type *elem;
				struct init *item;
				int idx;
				int hi;

				if (is(".") || is("[")) {
					item = parse_designated_chain(ty, &idx,
								      &hi);
					elem = designator_elem(ty, idx);
				} else {
					idx = next_index;
					if (ty->kind == BRKCC_TY_STRUCT ||
					    ty->kind == BRKCC_TY_UNION)
						idx = next_named_member(ty, idx);
					elem = designator_elem(ty, idx);
					item = parse_designated_value(elem);
					hi = idx;
				}
				if (ty->kind == BRKCC_TY_UNION) {
					int k;

					for (k = 0; k < in->n; k++) {
						if (in->indices[k] != idx)
							brkcc_fatal("too many union initialisers");
					}
				}
				while (idx <= hi) {
					init_add(in, item, idx);
					idx++;
				}

				next_index = idx;
				if (consume(",")) {
					if (is("}")) {
						tok_pos++;
						break;
					}
					continue;
				}
				expect("}");
				break;
			}
		}
		return in;
	}

	in = new_init(INIT_EXPR);
	in->expr = parse_assign();
	return in;
}

static bool comma_before_designator(void)
{
	int k;

	if (!is(","))
		return false;
	k = tok_pos + 1;
	return brkcc_tokens[k].text &&
	       (!strcmp(brkcc_tokens[k].text, ".") ||
		!strcmp(brkcc_tokens[k].text, "["));
}

static struct init *parse_flat(struct brkcc_type *ty)
{
	struct init *in;
	int n;
	int i;

	if (ty->kind == BRKCC_TY_ARRAY && ty->base->kind == BRKCC_TY_CHAR &&
	    is_kind(BRKCC_TK_STR))
		return parse_initializer(ty);
	if (is("{"))
		return parse_initializer(ty);
	if (!brkcc_is_aggregate(ty) && ty->kind != BRKCC_TY_ARRAY)
		return parse_initializer(ty);
	if (!is("{") && !is("}") && !is("[") && !is(".")) {
		int save = tok_pos;
		struct brkcc_node *e = parse_assign();

		if (types_compatible(e->ty, ty)) {
			struct init *one = new_init(INIT_EXPR);

			one->expr = e;
			return one;
		}
		tok_pos = save;
	}

	in = new_init(INIT_LIST);
	if (ty->kind == BRKCC_TY_ARRAY) {
		n = ty->array_len;
		if (n < 0)
			brkcc_fatal("cannot flatten an incomplete array");
		for (i = 0; i < n; i++) {
			init_add(in, parse_flat(ty->base), i);
			if (i + 1 < n) {
				if (is("}") || comma_before_designator())
					break;
				expect(",");
				if (is("}"))
					break;
			}
		}
		return in;
	}
	if (ty->kind == BRKCC_TY_UNION) {
		for (i = 0; i < ty->nmembers; i++) {
			if (ty->members[i].name)
				break;
		}
		if (i < ty->nmembers)
			init_add(in, parse_flat(ty->members[i].ty), i);
		return in;
	}
	if (ty->kind != BRKCC_TY_STRUCT) {
		brkcc_fatal("invalid flat initialiser");
		return NULL;
	}
	{
		int added = 0;

		for (i = 0; i < ty->nmembers; i++) {
			if (!ty->members[i].name &&
			    !(ty->members[i].bit_width == 0 &&
			      brkcc_is_aggregate(ty->members[i].ty)))
				continue;
			if (added > 0) {
				if (is("}") || comma_before_designator())
					break;
				expect(",");
				if (is("}"))
					break;
			}
			init_add(in, parse_flat(ty->members[i].ty), i);
			added++;
		}
	}
	return in;
}

static struct brkcc_node *new_member_node(struct brkcc_node *base, struct brkcc_member *m)
{
	struct brkcc_node *n = brkcc_new_node(BRKCC_ND_MEMBER);

	n->lhs = base;
	n->member_offset = m->offset;
	n->bit_offset = m->bit_offset;
	n->bit_width = m->bit_width;
	n->bit_access = m->bit_access;
	n->ty = m->ty;
	return n;
}

static struct brkcc_node *new_element_node(struct brkcc_node *base, int idx)
{
	return new_unary(BRKCC_ND_DEREF, new_binary(BRKCC_ND_ADD, base, brkcc_new_num(idx)));
}

static void append_stmt(struct brkcc_node ***tail, struct brkcc_node *n)
{
	**tail = n;
	*tail = &n->next;
}

static void append_expr_stmt(struct brkcc_node ***tail, struct brkcc_node *expr)
{
	struct brkcc_node *s = brkcc_new_node(BRKCC_ND_EXPR_STMT);

	s->lhs = expr;
	append_stmt(tail, s);
}

static void build_local_init(struct brkcc_node *lv, struct brkcc_type *ty, struct init *in,
			     struct brkcc_node ***tail)
{
	int i;

	if (!in)
		return;
	if (in->kind == INIT_EXPR) {
		append_expr_stmt(tail, new_assign(lv, in->expr));
		return;
	}
	if (in->kind == INIT_STRING) {
		int copy, elem, j;

		if (ty->kind != BRKCC_TY_ARRAY ||
		    ty->base->size != in->str_width)
			brkcc_fatal("invalid string initialiser");
		copy = in->str_len / in->str_width;
		if (copy > ty->array_len)
			copy = ty->array_len;
		for (i = 0; i < copy; i++) {
			struct brkcc_node *el = new_element_node(lv, i);
			unsigned long v = 0;

			for (j = 0; j < in->str_width; j++)
				v |= (unsigned long)in->str[i * in->str_width + j] <<
				     (j * 8);
			elem = (int)v;
			append_expr_stmt(tail,
					 new_assign(el, brkcc_new_num(elem)));
		}
		return;
	}
	if (in->kind == INIT_LIST) {
		if (ty->kind == BRKCC_TY_ARRAY) {
			for (i = 0; i < in->n; i++) {
				int idx = in->indices[i];
				struct brkcc_node *el;
				int j = i + 1;

				if (idx < 0 || (ty->array_len >= 0 &&
						idx >= ty->array_len))
					brkcc_fatal("array initialiser index out of range");
				while (j < in->n &&
				       in->items[j] == in->items[i] &&
				       in->indices[j] ==
					       in->indices[j - 1] + 1)
					j++;
				if (j - i > 1 &&
				    ty->base->kind != BRKCC_TY_ARRAY &&
				    in->items[i]->kind != INIT_STRING) {
					struct brkcc_obj *tmp =
						new_temp_local(ty->base);
					struct brkcc_node *tlv =
						brkcc_new_var_node(tmp);
					int k;

					if (in->items[i]->kind != INIT_EXPR) {
						struct brkcc_node *mz =
							brkcc_new_node(
								BRKCC_ND_MEMZERO);

						mz->lhs = tlv;
						mz->val = ty->base->size;
						append_stmt(tail, mz);
						build_local_init(tlv, ty->base,
								 in->items[i],
								 tail);
					} else {
						if (!in->items[i]->expr)
							brkcc_fatal("invalid initialiser");
						append_expr_stmt(tail,
								 new_assign(tlv,
									    in->items[i]->expr));
					}
					for (k = i; k < j; k++) {
						el = new_element_node(
							lv, in->indices[k]);
						append_expr_stmt(tail,
								 new_assign(el,
									    brkcc_new_var_node(tmp)));
					}
					i = j - 1;
					continue;
				}
				el = new_element_node(lv, idx);
				build_local_init(el, ty->base, in->items[i],
						 tail);
			}
			return;
		}
		if (ty->kind == BRKCC_TY_STRUCT) {
			for (i = 0; i < in->n; i++) {
				int idx = in->indices[i];
				struct brkcc_node *mem;

				if (idx < 0 || idx >= ty->nmembers)
					brkcc_fatal("struct initialiser index out of range");
				mem = new_member_node(lv, &ty->members[idx]);
				build_local_init(mem, ty->members[idx].ty,
						 in->items[i], tail);
			}
			return;
		}
		if (ty->kind == BRKCC_TY_UNION) {
			int k;

			for (k = 0; k < in->n; k++) {
				int idx = in->indices[k];
				struct brkcc_node *mem;

				if (idx < 0 || idx >= ty->nmembers)
					brkcc_fatal("union initialiser index out of range");
				mem = new_member_node(lv, &ty->members[idx]);
				build_local_init(mem, ty->members[idx].ty,
						 in->items[k], tail);
			}
			return;
		}
		brkcc_fatal("braced initialiser for a scalar");
	}
}

static void clear_data_reloc_range(struct brkcc_sym *s, int offset, int size)
{
	struct brkcc_data_reloc **pp = &s->drel;

	if (size <= 0)
		size = 1;
	while (*pp) {
		struct brkcc_data_reloc *dr = *pp;

		if (dr->offset >= offset && dr->offset < offset + size) {
			*pp = dr->next;
			continue;
		}
		pp = &dr->next;
	}
}

static void add_data_reloc(struct brkcc_sym *s, int offset, struct brkcc_sym *target,
			   long addend)
{
	struct brkcc_data_reloc *dr;

	clear_data_reloc_range(s, offset, 1);
	dr = brkcc_xcalloc(1, sizeof(*dr));
	dr->offset = offset;
	dr->size = 8;
	dr->kind = BRKCC_DR_ABS;
	dr->sym = target;
	dr->addend = addend;
	dr->next = s->drel;
	s->drel = dr;
}

static bool global_pointer_value(struct brkcc_node *e, struct brkcc_sym **target,
				 long *addend);

static bool global_addr_of(struct brkcc_node *e, struct brkcc_sym **target, long *addend)
{
	if (e->kind == BRKCC_ND_VAR && !e->var->is_local) {
		*target = e->var->sym;
		*addend = 0;
		return true;
	}
	if (e->kind == BRKCC_ND_MEMBER) {
		if (!global_addr_of(e->lhs, target, addend))
			return false;
		*addend += e->member_offset;
		return true;
	}
	if (e->kind == BRKCC_ND_DEREF)
		return global_pointer_value(e->lhs, target, addend);
	if (e->kind == BRKCC_ND_CAST)
		return global_addr_of(e->lhs, target, addend);
	if (e->kind == BRKCC_ND_STR) {
		*target = e->sym;
		*addend = 0;
		return true;
	}
	return false;
}

static long global_addr_step(struct brkcc_type *t)
{
	t = brkcc_decay(t);
	if (t->kind != BRKCC_TY_PTR || !t->base || t->base->size <= 0)
		return 1;
	return t->base->size;
}

static bool global_pointer_value(struct brkcc_node *e, struct brkcc_sym **target,
				 long *addend)
{
	if (e->kind == BRKCC_ND_STR) {
		*target = e->sym;
		*addend = 0;
		return true;
	}
	if (e->kind == BRKCC_ND_CAST)
		return global_pointer_value(e->lhs, target, addend);
	if (e->kind == BRKCC_ND_LABEL_ADDR && current_fn_name) {
		*target = brkcc_label_sym(current_fn_name, e->label_name, true);
		*addend = 0;
		return true;
	}
	if (e->kind == BRKCC_ND_VAR && !e->var->is_local &&
	    (e->var->is_function || e->ty->kind == BRKCC_TY_ARRAY)) {
		*target = e->var->sym;
		*addend = 0;
		return true;
	}
	if (e->kind == BRKCC_ND_MEMBER && !e->var &&
	    (e->ty->kind == BRKCC_TY_ARRAY || e->ty->kind == BRKCC_TY_FUNC)) {
		/* An array/function member decays to the address of the member. */
		return global_addr_of(e, target, addend);
	}
	if (e->kind == BRKCC_ND_ADDR)
		return global_addr_of(e->lhs, target, addend);
	if (e->kind == BRKCC_ND_ADD || e->kind == BRKCC_ND_SUB) {
		struct brkcc_node *p;
		struct brkcc_node *idx;
		long step;
		long n;

		if (global_pointer_value(e->lhs, target, addend)) {
			p = e->lhs;
			idx = e->rhs;
		} else if (e->kind == BRKCC_ND_ADD &&
			   global_pointer_value(e->rhs, target, addend)) {
			p = e->rhs;
			idx = e->lhs;
		} else {
			return false;
		}
		step = global_addr_step(p->ty);
		n = eval_const(idx);
		if (e->kind == BRKCC_ND_SUB)
			n = -n;
		*addend += n * step;
		return true;
	}
	return false;
}

static void materialize_global_bitfield(struct brkcc_sym *s, struct brkcc_member *m,
					struct init *in, int offset)
{
	unsigned long unit = 0;
	unsigned long fmask;
	unsigned long mask;
	long v;
	int i;
	int bytes = m->bit_access ? m->bit_access : m->ty->size;

	if (!in || in->kind != INIT_EXPR)
		brkcc_fatal("unsupported bit-field initialiser");
	if (expr_has_float(in->expr))
		v = (long)eval_const_double(in->expr);
	else
		v = eval_const(in->expr);
	if (m->bit_width >= 64)
		fmask = ~0UL;
	else
		fmask = (1UL << m->bit_width) - 1;
	mask = fmask << m->bit_offset;
	for (i = 0; i < bytes; i++)
		unit |= (unsigned long)s->init[offset + i] << (i * 8);
	unit = (unit & ~mask) | (((unsigned long)v << m->bit_offset) & mask);
	store_int(s->init + offset, (long)unit, bytes);
}

static double complex_component(double v, struct brkcc_type *ty)
{
	if (ty->kind == BRKCC_TY_FLOAT)
		return (double)(float)v;
	return v;
}

static bool eval_complex_const(struct brkcc_node *n, double *re, double *im)
{
	double ar;
	double ai;
	double br;
	double bi;

	if (!n)
		return false;
	switch (n->kind) {
	case BRKCC_ND_COMPLEX_CONST:
		*re = n->fval;
		*im = n->fval_im;
		return true;
	case BRKCC_ND_NUM:
		*re = (double)n->val;
		*im = 0.0;
		return true;
	case BRKCC_ND_FLOAT:
		*re = n->fval;
		*im = 0.0;
		return true;
	case BRKCC_ND_CAST:
		if (!eval_complex_const(n->lhs, &ar, &ai))
			return false;
		if (n->ty->is_complex) {
			*re = complex_component(ar, n->ty->base);
			*im = complex_component(ai, n->ty->base);
		} else {
			if (n->ty->kind == BRKCC_TY_FLOAT)
				*re = (double)(float)ar;
			else if (n->ty->kind == BRKCC_TY_DOUBLE)
				*re = ar;
			else
				*re = (double)(long)ar;
			*im = 0.0;
		}
		return true;
	case BRKCC_ND_NEG:
		if (!eval_complex_const(n->lhs, &ar, &ai))
			return false;
		*re = -ar;
		*im = -ai;
		return true;
	case BRKCC_ND_BITNOT:
		if (!n->ty->is_complex)
			return false;
		if (!eval_complex_const(n->lhs, &ar, &ai))
			return false;
		*re = ar;
		*im = -ai;
		return true;
	case BRKCC_ND_ADD:
	case BRKCC_ND_SUB:
	case BRKCC_ND_MUL:
	case BRKCC_ND_DIV:
		if (!n->ty->is_complex)
			return false;
		if (!eval_complex_const(n->lhs, &ar, &ai) ||
		    !eval_complex_const(n->rhs, &br, &bi))
			return false;
		switch (n->kind) {
		case BRKCC_ND_ADD:
			*re = ar + br;
			*im = ai + bi;
			return true;
		case BRKCC_ND_SUB:
			*re = ar - br;
			*im = ai - bi;
			return true;
		case BRKCC_ND_MUL:
			*re = ar * br - ai * bi;
			*im = ar * bi + ai * br;
			return true;
		default:
			*re = (ar * br + ai * bi) / (br * br + bi * bi);
			*im = (ai * br - ar * bi) / (br * br + bi * bi);
			return true;
		}
	case BRKCC_ND_COND:
		if (!eval_complex_const(eval_const(n->cond) ? n->then : n->els,
					re, im))
			return false;
		return true;
	default:
		return false;
	}
}

static void materialize_global_init(struct brkcc_sym *s, struct brkcc_type *ty,
				    struct init *in, int offset)
{
	int i;

	if (!in)
		return;
	if (in->kind == INIT_EXPR) {
		if (ty->is_complex) {
			double re;
			double im;

			if (!eval_complex_const(in->expr, &re, &im))
				brkcc_fatal("complex initialiser is not a constant expression");
			if (ty->base->kind == BRKCC_TY_FLOAT) {
				float fr = (float)re;
				float fi = (float)im;

				memcpy(s->init + offset, &fr, sizeof(fr));
				memcpy(s->init + offset + sizeof(fr), &fi,
				       sizeof(fi));
			} else {
				memcpy(s->init + offset, &re, sizeof(re));
				memcpy(s->init + offset + sizeof(re), &im,
				       sizeof(im));
			}
			return;
		}
		if (brkcc_is_aggregate(ty)) {
			struct brkcc_sym *src;
			struct brkcc_data_reloc *dr;
			int copy;

			if (in->expr->kind != BRKCC_ND_VAR ||
			    !in->expr->var->sym ||
			    !in->expr->var->sym->is_compound_literal ||
			    !in->expr->var->sym->init)
				brkcc_fatal("aggregate copy initialiser is not a constant expression");
			src = in->expr->var->sym;
			copy = ty->size;
			if (src->size > copy)
				copy = src->size;
			clear_data_reloc_range(s, offset, copy);
			memcpy(s->init + offset, src->init, (size_t)copy);
			for (dr = src->drel; dr; dr = dr->next)
				add_data_reloc(s, offset + dr->offset,
					       dr->sym, dr->addend);
			return;
		}
		if (ty->kind == BRKCC_TY_PTR) {
			struct brkcc_sym *target;
			long addend;

			if (global_pointer_value(in->expr, &target, &addend)) {
				add_data_reloc(s, offset, target, addend);
				return;
			}
		}
		materialize_scalar_global(s, ty, in->expr, offset);
		return;
	}
	if (in->kind == INIT_STRING) {
		int copy;

		if (ty->kind != BRKCC_TY_ARRAY ||
		    ty->base->size != in->str_width)
			brkcc_fatal("invalid string initialiser");
		copy = in->str_len;
		if (copy > ty->array_len * in->str_width)
			copy = ty->array_len * in->str_width;
		memcpy(s->init + offset, in->str, (size_t)copy);
		return;
	}
	if (in->kind == INIT_LIST) {
		if (ty->kind == BRKCC_TY_ARRAY) {
			for (i = 0; i < in->n; i++) {
				int idx = in->indices[i];

				if (idx < 0 || (ty->array_len >= 0 &&
						idx >= ty->array_len))
					brkcc_fatal("array initialiser index out of range");
				materialize_global_init(
					s, ty->base, in->items[i],
					offset + idx * ty->base->size);
			}
			return;
		}
		if (ty->kind == BRKCC_TY_STRUCT) {
			for (i = 0; i < in->n; i++) {
				int idx = in->indices[i];
				struct brkcc_member *m;

				if (idx < 0 || idx >= ty->nmembers)
					brkcc_fatal("struct initialiser index out of range");
				m = &ty->members[idx];
				if (m->bit_width > 0)
					materialize_global_bitfield(
						s, m, in->items[i],
						offset + m->offset);
				else
					materialize_global_init(
						s, m->ty, in->items[i],
						offset + m->offset);
			}
			return;
		}
		if (ty->kind == BRKCC_TY_UNION) {
			int k;

			for (k = 0; k < in->n; k++) {
				int idx = in->indices[k];
				struct brkcc_member *m;

				if (idx < 0 || idx >= ty->nmembers)
					brkcc_fatal("union initialiser index out of range");
				m = &ty->members[idx];
				if (m->bit_width > 0)
					materialize_global_bitfield(
						s, m, in->items[k],
						offset + m->offset);
				else
					materialize_global_init(
						s, m->ty, in->items[k],
						offset + m->offset);
			}
			return;
		}
		brkcc_fatal("braced initialiser for a scalar");
	}
}

static int init_extent(struct brkcc_type *ty, struct init *in, int offset)
{
	int end = offset + (ty->size > 0 ? ty->size : 0);
	int i;

	if (!in)
		return end;
	if (in->kind == INIT_EXPR) {
		if (brkcc_is_aggregate(ty) && in->expr &&
		    in->expr->kind == BRKCC_ND_VAR && in->expr->var->sym &&
		    in->expr->var->sym->is_compound_literal &&
		    in->expr->var->sym->init &&
		    in->expr->var->sym->size > ty->size)
			return offset + in->expr->var->sym->size;
		return end;
	}
	if (in->kind == INIT_STRING) {
		int copy = in->str_len;

		if (ty->kind == BRKCC_TY_ARRAY && ty->array_len >= 0 &&
		    copy > ty->array_len * in->str_width)
			copy = ty->array_len * in->str_width;
		if (offset + copy > end)
			end = offset + copy;
		return end;
	}
	if (ty->kind == BRKCC_TY_ARRAY) {
		for (i = 0; i < in->n; i++) {
			int idx = in->indices[i];
			int ext;

			if (idx < 0 || (ty->array_len >= 0 &&
					idx >= ty->array_len))
				continue;
			ext = init_extent(ty->base, in->items[i],
					  offset + idx * ty->base->size);
			if (ext > end)
				end = ext;
		}
	} else if (ty->kind == BRKCC_TY_STRUCT ||
		   ty->kind == BRKCC_TY_UNION) {
		for (i = 0; i < in->n; i++) {
			int idx = in->indices[i];
			struct brkcc_member *m;
			int ext;

			if (idx < 0 || idx >= ty->nmembers)
				continue;
			m = &ty->members[idx];
			ext = init_extent(m->ty, in->items[i],
					  offset + m->offset);
			if (ext > end)
				end = ext;
		}
	}
	return end;
}

/* ------------------------------------------------------------------ */
/* statements                                                          */
/* ------------------------------------------------------------------ */

static int local_sym_id;

static char *new_local_sym_name(const char *name)
{
	char *p;
	size_t n = strlen(name) + 40;

	p = brkcc_xmalloc(n);
	snprintf(p, n, "%s.__s%d_%d", name, brkcc_unit_id, local_sym_id++);
	return p;
}

static struct brkcc_obj *new_scoped_obj(const char *name, struct brkcc_type *ty,
				  struct brkcc_sym *s)
{
	struct brkcc_obj *o = brkcc_xcalloc(1, sizeof(*o));

	if (!brkcc_scope)
		brkcc_fatal("object declared outside a block scope");
	o->name = brkcc_xstrdup(name);
	o->ty = ty;
	o->is_local = false;
	o->defined = s->defined;
	o->sym = s;
	o->next = brkcc_scope->vars;
	brkcc_scope->vars = o;
	return o;
}

static struct brkcc_type *copy_incomplete_array(struct brkcc_type *ty)
{
	struct brkcc_type *n;

	if (ty->kind != BRKCC_TY_ARRAY || ty->array_len != -1 ||
	    ty->is_vla)
		return ty;
	n = brkcc_ty_array(ty->base, ty->array_len);
	n->quals = ty->quals;
	n->attr_align = ty->attr_align;
	return n;
}

static void infer_local_array_size(struct brkcc_type *ty, struct init *in,
				   const char *name)
{
	int len;

	if (ty->kind != BRKCC_TY_ARRAY || ty->array_len >= 0 || ty->is_vla)
		return;
	if (!in)
		brkcc_fatal("array '%s' needs a size", name);
	if (in->kind == INIT_STRING)
		len = in->str_len / in->str_width;
	else if (in->kind == INIT_LIST)
		len = in->max_index;
	else
		brkcc_fatal("cannot infer size of array '%s'", name);
	if (len < 0)
		brkcc_fatal("cannot infer size of array '%s'", name);
	ty->array_len = len;
	ty->size = ty->base->size * len;
}

static struct brkcc_node *parse_local_decl(void)
{
	struct cc_attr lead = parse_attributes();
	struct brkcc_type *base = parse_declspec();
	bool is_auto = declspec_auto;
	bool is_typedef = declspec_typedef;
	bool is_static = declspec_static;
	bool is_extern = declspec_extern;
	struct brkcc_node *head = NULL;
	struct brkcc_node **tail = &head;

	if (consume(";")) {
		if (is_typedef)
			brkcc_fatal("typedef requires a name");
		return NULL;
	}
	if (is_typedef) {
		for (;;) {
			struct declarator d = parse_declarator(base, false);

			merge_leading_attrs(&d, &lead);
			if (!d.name)
				brkcc_fatal("typedef name is missing");
			add_typedef(d.name, d.ty);
			if (consume(","))
				continue;
			expect(";");
			break;
		}
		return NULL;
	}

	for (;;) {
		struct declarator d = parse_declarator(base, false);
		struct init *in = NULL;
		struct brkcc_obj *v;
		struct brkcc_obj *pre_v = NULL;
		struct brkcc_node *lv;

		merge_leading_attrs(&d, &lead);
		if (!d.name)
			brkcc_fatal("variable name is missing");
		if (d.cleanup && (is_static || is_extern))
			brkcc_fatal("cleanup attribute requires automatic storage");
		d.ty = copy_incomplete_array(d.ty);
		if (d.ty->is_vla) {
			struct brkcc_node *alloc;
			struct brkcc_obj *vla;

			if (is_static || is_extern)
				brkcc_fatal("VLA '%s' must have automatic storage", d.name);
			if (is("="))
				brkcc_fatal("VLA '%s' cannot be initialized", d.name);
			vla = brkcc_new_local(d.name, brkcc_ty_ptr(d.ty->base),
					      false, 0);
			vla->ty = d.ty;
			vla->is_vla = true;
			alloc = brkcc_new_node(BRKCC_ND_VLA_ALLOC);
			alloc->var = vla;
			alloc->cond = d.ty->vla_len;
			alloc->val = d.ty->base->size;
			append_stmt(&tail, alloc);
			if (consume(","))
				continue;
			expect(";");
			break;
		}
		if (d.ty->kind == BRKCC_TY_FUNC) {
			struct brkcc_obj *fn;

			if (is_static)
				brkcc_fatal("block-scope static function declaration '%s'",
				      d.name);
			declare_function(d, false);
			fn = get_function_obj(d.name);
			{
				struct brkcc_obj *local =
					new_scoped_obj(d.name, d.ty, fn->sym);

				local->is_function = true;
				local->defined = fn->defined;
				local->fn_origin = fn;
			}
			if (consume("="))
				brkcc_fatal("function '%s' cannot have an initialiser",
				      d.name);
			if (consume(","))
				continue;
			expect(";");
			break;
		}
		if (is_static && is_extern)
			brkcc_fatal("'%s' cannot be both static and extern", d.name);
		if (!is_static && !is_extern && !is_auto &&
		    d.ty->kind != BRKCC_TY_VOID &&
		    d.ty->kind != BRKCC_TY_FUNC && !d.ty->is_vla &&
		    !(d.ty->kind == BRKCC_TY_ARRAY && d.ty->array_len < 0))
			pre_v = brkcc_new_local(d.name, d.ty, false, 0);
		if (consume("=")) {
			if (is_extern)
				brkcc_fatal("'extern' local '%s' cannot have an initialiser",
				      d.name);
			in = parse_initializer(d.ty);
		}
		if (is_auto) {
			if (!in || in->kind != INIT_EXPR || !in->expr)
				brkcc_fatal("__auto_type requires an initializer");
			if (d.ty != auto_placeholder)
				brkcc_fatal("__auto_type requires a plain identifier declarator");
			if (is_extern)
				brkcc_fatal("__auto_type cannot be extern");
			d.ty = brkcc_decay(in->expr->ty);
			if (d.ty->kind == BRKCC_TY_VOID)
				brkcc_fatal("__auto_type cannot infer void");
		}
		if (!is_extern)
			infer_local_array_size(d.ty, in, d.name);
		if (in && in->kind == INIT_STRING) {
			if (d.ty->kind != BRKCC_TY_ARRAY ||
			    d.ty->base->size != in->str_width)
				brkcc_fatal("invalid string initialiser");
			if (in->str_len / in->str_width - 1 > d.ty->array_len)
				brkcc_fatal("initialiser string too long");
		}
		if (is_extern) {
			struct brkcc_sym *s;
			struct brkcc_obj *g = brkcc_find_global(d.name);

			if (d.ty->kind == BRKCC_TY_VOID ||
			    (brkcc_is_aggregate(d.ty) && !d.ty->is_complete) ||
			    (d.ty->kind != BRKCC_TY_ARRAY && d.ty->size <= 0 &&
			     !brkcc_is_aggregate(d.ty)))
				brkcc_fatal("incomplete type for extern '%s'", d.name);
			if (g && g->sym) {
				if (g->is_function)
					brkcc_fatal("extern '%s' is a function",
					      d.name);
				if (g->ty->kind == BRKCC_TY_ARRAY &&
				    g->ty->array_len < 0 &&
				    d.ty->kind == BRKCC_TY_ARRAY &&
				    d.ty->array_len >= 0) {
					g->ty = d.ty;
					g->sym->size = d.ty->size;
					g->sym->align = d.ty->align;
				} else if (g->ty->size != d.ty->size) {
					brkcc_fatal("conflicting types for extern '%s'",
					      d.name);
				}
				s = g->sym;
			} else {
				s = brkcc_new_sym(d.asm_name ? d.asm_name :
								     d.name,
					    section_attr_kind(d.section,
							      d.is_tls, false),
					    d.ty->size, d.ty->align);
				s->defined = false;
				s->is_tls = d.is_tls;
			}
			new_scoped_obj(d.name, d.ty, s);
		} else if (is_static) {
			struct brkcc_sym *s;
			char *sname;
			int sec = section_attr_kind(d.section,
						    d.is_tls || (d.section &&
						     (!strncmp(d.section, ".tdata", 6) ||
						      !strncmp(d.section, ".tbss", 5))),
						    in != NULL);

			if (d.ty->kind == BRKCC_TY_VOID ||
			    (brkcc_is_aggregate(d.ty) && !d.ty->is_complete) ||
			    (d.ty->size <= 0 && !brkcc_is_aggregate(d.ty) &&
			     !(d.ty->kind == BRKCC_TY_ARRAY &&
			       d.ty->array_len >= 0)))
				brkcc_fatal("incomplete type for static '%s'", d.name);
			sname = new_local_sym_name(d.name);
			s = brkcc_new_sym(sname, sec, d.ty->size, d.ty->align);
			free(sname);
			s->defined = true;
			s->is_static = true;
			s->visibility = d.visibility;
			s->is_tls = d.is_tls || (d.section &&
				 (!strncmp(d.section, ".tdata", 6) ||
				  !strncmp(d.section, ".tbss", 5)));
			if (in) {
				int need = init_extent(d.ty, in, 0);

				if (need > s->size)
					s->size = need;
				s->init = brkcc_xcalloc(1,
							(size_t)(s->size > 0 ?
								 s->size : 1));
				materialize_global_init(s, d.ty, in, 0);
			}
			new_scoped_obj(d.name, d.ty, s);
		} else {
			v = pre_v ? pre_v :
				    brkcc_new_local(d.name, d.ty, false, 0);
			if (d.cleanup)
				cleanup_register(v, d.cleanup);
			if (in) {
				lv = brkcc_new_var_node(v);
				if ((brkcc_is_aggregate(d.ty) ||
				     d.ty->kind == BRKCC_TY_ARRAY) &&
				    in->kind != INIT_EXPR) {
					struct brkcc_node *mz =
						brkcc_new_node(BRKCC_ND_MEMZERO);

					mz->lhs = lv;
					mz->val = d.ty->size;
					append_stmt(&tail, mz);
					build_local_init(lv, d.ty, in, &tail);
				} else {
					if (!in->expr)
						brkcc_fatal("invalid initialiser");
					append_expr_stmt(&tail,
							 new_assign(lv,
								    in->expr));
				}
			}
		}
		if (consume(",")) {
			if (is_auto)
				brkcc_fatal("__auto_type may only be used with a single declarator");
			continue;
		}
		expect(";");
		break;
	}
	return head;
}

static struct brkcc_node *wrap_block(struct brkcc_node *body)
{
	struct brkcc_node *n = brkcc_new_node(BRKCC_ND_BLOCK);

	n->body = body;
	return n;
}

static void parse_static_assert(void)
{
	struct brkcc_node *e;
	const char *msg;
	long v;

	expect("(");
	e = parse_assign();
	expect(",");
	if (is_kind(BRKCC_TK_STR)) {
		msg = (const char *)cur_token()->str;
		tok_pos++;
	} else {
		brkcc_fatal("expected string literal in _Static_assert");
		msg = "";
	}
	expect(")");
	expect(";");
	if (!const_expr_p(e))
		brkcc_fatal("_Static_assert expression is not constant");
	v = eval_const(e);
	if (!v)
		brkcc_fatal("static assertion failed: %s", msg);
}

static struct brkcc_node *parse_stmt(void)
{
	while (is("__attribute__") || is("__attribute")) {
		(void)parse_attributes();
		if (consume(";"))
			return brkcc_new_node(BRKCC_ND_NULL);
	}
	if (consume("_Static_assert")) {
		parse_static_assert();
		return brkcc_new_node(BRKCC_ND_NULL);
	}
	if (consume("__label__")) {
		for (;;) {
			if (!is_kind(BRKCC_TK_IDENT))
				brkcc_fatal("expected label name after __label__");
			label_declare(cur_token()->text);
			tok_pos++;
			if (!consume(","))
				break;
		}
		expect(";");
		return brkcc_new_node(BRKCC_ND_NULL);
	}
	if (is("{"))
		return parse_block();
	if (consume("switch")) {
		struct brkcc_node *n = brkcc_new_node(BRKCC_ND_SWITCH);
		struct switch_ctx ctx;

		parser_scope_enter();
		expect("(");
		n->cond = parse_expr();
		if (!brkcc_is_integer(brkcc_decay(n->cond->ty)))
			brkcc_fatal("switch condition must have an integer type");
		expect(")");
		ctx.cases = NULL;
		ctx.unsigned_cases = false;
		ctx.prev = switches;
		switches = &ctx;
		{
			struct cleanup_level *saved_break = cleanup_break_level;

			cleanup_break_level = cleanup_levels;
			n->body = parse_stmt();
			cleanup_break_level = saved_break;
		}
		switches = ctx.prev;
		n->cases = ctx.cases;
		n->case_unsigned = ctx.unsigned_cases;
		parser_scope_leave();
		return n;
	}
	if (consume("case")) {
		struct brkcc_node *n;
		struct brkcc_case_entry *e;
		struct brkcc_node *lo;
		long val;
		long val_hi;
		bool uns;

		if (!switches)
			brkcc_fatal("case outside switch");
		lo = parse_expr();
		val = eval_const(lo);
		uns = lo->ty->is_unsigned;
		val_hi = val;
		if (consume("...")) {
			struct brkcc_node *hi = parse_expr();

			val_hi = eval_const(hi);
			uns = uns || hi->ty->is_unsigned;
		}
		if (uns)
			switches->unsigned_cases = true;
		if ((uns ? (unsigned long)val_hi < (unsigned long)val :
			   val_hi < val))
			brkcc_fatal("%d:%d: empty case range",
				    cur_token()->line, cur_token()->col);
		expect(":");
		for (e = switches->cases; e; e = e->next) {
			if (e->is_default)
				continue;
			if (val <= e->val_hi && e->val <= val_hi)
				brkcc_fatal("duplicate or overlapping case value");
		}
		n = brkcc_new_node(BRKCC_ND_CASE);
		n->val = val;
		n->case_label = brkcc_new_label();
		e = brkcc_xcalloc(1, sizeof(*e));
		e->node = n;
		e->val = val;
		e->val_hi = val_hi;
		e->next = switches->cases;
		switches->cases = e;
		n->body = parse_stmt();
		return n;
	}
	if (consume("default")) {
		struct brkcc_node *n;
		struct brkcc_case_entry *e;

		if (!switches)
			brkcc_fatal("default outside switch");
		expect(":");
		for (e = switches->cases; e; e = e->next) {
			if (e->is_default)
				brkcc_fatal("duplicate default label");
		}
		n = brkcc_new_node(BRKCC_ND_DEFAULT);
		n->case_label = brkcc_new_label();
		e = brkcc_xcalloc(1, sizeof(*e));
		e->node = n;
		e->is_default = true;
		e->next = switches->cases;
		switches->cases = e;
		n->body = parse_stmt();
		return n;
	}
	if (consume("goto")) {
		struct brkcc_node *n;

		if (consume("*")) {
			n = brkcc_new_node(BRKCC_ND_GOTO_EXPR);
			n->cond = decay_node(parse_expr());
			if (n->cond->ty->kind != BRKCC_TY_PTR)
				brkcc_fatal("computed goto requires a pointer");
			expect(";");
			return n;
		}
		n = brkcc_new_node(BRKCC_ND_GOTO);
		if (!is_kind(BRKCC_TK_IDENT))
			brkcc_fatal("expected label name after goto");
		n->label_name = brkcc_xstrdup(label_lookup(cur_token()->text));
		tok_pos++;
		expect(";");
		return cleanup_goto_node(n);
	}
	if (is_kind(BRKCC_TK_IDENT) && brkcc_tokens[tok_pos + 1].text &&
	    !strcmp(brkcc_tokens[tok_pos + 1].text, ":")) {
		struct brkcc_node *n = brkcc_new_node(BRKCC_ND_LABEL);

		n->label_name = brkcc_xstrdup(label_lookup(cur_token()->text));
		cleanup_record_label(n->label_name);
		tok_pos += 2;
		n->body = parse_stmt();
		return n;
	}
	if (consume("if")) {
		struct brkcc_node *n = brkcc_new_node(BRKCC_ND_IF);

		parser_scope_enter();
		expect("(");
		n->cond = to_cond(parse_expr());
		expect(")");
		n->then = parse_stmt();
		if (consume("else"))
			n->els = parse_stmt();
		parser_scope_leave();
		return n;
	}
	if (consume("while")) {
		struct brkcc_node *n = brkcc_new_node(BRKCC_ND_WHILE);

		parser_scope_enter();
		expect("(");
		n->cond = to_cond(parse_expr());
		expect(")");
		{
			struct cleanup_level *sl = cleanup_loop_level;
			struct cleanup_level *sb = cleanup_break_level;

			cleanup_loop_level = cleanup_levels;
			cleanup_break_level = cleanup_levels;
			n->body = parse_stmt();
			cleanup_loop_level = sl;
			cleanup_break_level = sb;
		}
		parser_scope_leave();
		return n;
	}
	if (consume("do")) {
		struct brkcc_node *n = brkcc_new_node(BRKCC_ND_DO);
		struct cleanup_level *sl = cleanup_loop_level;
		struct cleanup_level *sb = cleanup_break_level;

		parser_scope_enter();
		cleanup_loop_level = cleanup_levels;
		cleanup_break_level = cleanup_levels;
		n->body = parse_stmt();
		cleanup_loop_level = sl;
		cleanup_break_level = sb;
		expect("while");
		expect("(");
		n->cond = to_cond(parse_expr());
		expect(")");
		expect(";");
		parser_scope_leave();
		return n;
	}
	if (consume("for")) {
		struct brkcc_node *n = brkcc_new_node(BRKCC_ND_FOR);

		parser_scope_enter();
		expect("(");
		brkcc_enter_scope();
		cleanup_level_push();
		if (consume(";")) {
			n->init = NULL;
		} else if (is_typename()) {
			n->init = wrap_block(parse_local_decl());
		} else {
			struct brkcc_node *e = parse_expr();

			expect(";");
			n->init = brkcc_new_node(BRKCC_ND_EXPR_STMT);
			n->init->lhs = e;
		}
		if (!consume(";")) {
			n->cond = to_cond(parse_expr());
			expect(";");
		}
		if (!is(")"))
			n->inc = parse_expr();
		expect(")");
		{
			struct cleanup_level *sl = cleanup_loop_level;
			struct cleanup_level *sb = cleanup_break_level;

			cleanup_loop_level = cleanup_levels;
			cleanup_break_level = cleanup_levels;
			n->body = parse_stmt();
			cleanup_loop_level = sl;
			cleanup_break_level = sb;
		}
		brkcc_leave_scope();
		parser_scope_leave();
		{
			struct cleanup_level *lvl = cleanup_level_pop();
			struct brkcc_node *blk;

			if (!lvl || !lvl->entries)
				return n;
			blk = brkcc_new_node(BRKCC_ND_BLOCK);
			{
				struct brkcc_node **tail = &blk->body;

				*tail = n;
				tail = &n->next;
				cleanup_emit_level(lvl, &tail);
			}
			return blk;
		}
	}
	if (consume("return")) {
		struct brkcc_node *n = brkcc_new_node(BRKCC_ND_RETURN);

		if (!consume(";")) {
			struct brkcc_node *e = parse_expr();

			if (current_fn_ret) {
				struct brkcc_type *rt = current_fn_ret;

				if (brkcc_is_complex(rt)) {
					if (!brkcc_is_arith(e->ty))
						brkcc_fatal("cannot return a non-arithmetic value from a complex function");
					e = cast_node(e, rt);
				} else if (brkcc_is_aggregate(rt)) {
					if (!brkcc_is_aggregate(e->ty) ||
					    e->ty->size != rt->size)
						brkcc_fatal("return type mismatch in function returning a struct/union");
				} else {
					e = decay_node(e);
					if (rt->kind == BRKCC_TY_VOID) {
						e = new_cast(e, brkcc_ty_void);
					} else if (brkcc_is_float(rt)) {
						if (!brkcc_is_arith(e->ty))
							brkcc_fatal("cannot return a non-arithmetic value from a function returning %s",
							      rt->kind == BRKCC_TY_FLOAT ?
								      "float" :
								      "double");
						e = cast_node(e, rt);
					} else if (rt->kind == BRKCC_TY_PTR) {
						if (brkcc_is_float(e->ty))
							brkcc_fatal("cannot return a floating point value from a function returning a pointer");
						e = cast_node(e, rt);
					} else {
						if (!brkcc_is_arith(e->ty))
							brkcc_fatal("cannot return a non-arithmetic value from a function returning an integer");
						e = cast_node(e, rt);
					}
				}
			}
			n->lhs = e;
			expect(";");
		}
		return cleanup_wrap(n, NULL);
	}
	if (consume("break")) {
		struct brkcc_node *n = brkcc_new_node(BRKCC_ND_BREAK);

		expect(";");
		return cleanup_break_level ?
			       cleanup_wrap(n, cleanup_break_level) :
			       n;
	}
	if (consume("continue")) {
		struct brkcc_node *n = brkcc_new_node(BRKCC_ND_CONTINUE);

		expect(";");
		return cleanup_loop_level ?
			       cleanup_wrap(n, cleanup_loop_level) :
			       n;
	}
	if (consume(";"))
		return brkcc_new_node(BRKCC_ND_NULL);
	if (is_typename()) {
		return wrap_block(parse_local_decl());
	}
	{
		struct brkcc_node *n = brkcc_new_node(BRKCC_ND_EXPR_STMT);

		n->lhs = parse_expr();
		expect(";");
		return n;
	}
}

static struct brkcc_node *parse_block(void)
{
	struct brkcc_node *head = NULL;
	struct brkcc_node **tail = &head;
	struct brkcc_node *block;

	expect("{");
	cleanup_level_push();
	brkcc_enter_scope();
	label_scope_enter();
	parser_scope_enter();
	while (!consume("}")) {
		struct brkcc_node *s;

		if (is_kind(BRKCC_TK_EOF))
			brkcc_fatal("unexpected end of file inside block");
		s = parse_stmt();
		*tail = s;
		tail = &s->next;
	}
	parser_scope_leave();
	label_scope_leave();
	brkcc_leave_scope();
	cleanup_emit_level(cleanup_level_pop(), &tail);
	block = brkcc_new_node(BRKCC_ND_BLOCK);
	block->body = head;
	return block;
}

/* ------------------------------------------------------------------ */
/* expressions                                                         */
/* ------------------------------------------------------------------ */

static struct brkcc_type *integer_literal_type(struct brkcc_token *t,
					       unsigned long v)
{
	bool dec = t->int_base == 10;
	bool u = t->int_unsigned;
	int nl = t->int_long;

	if (nl >= 2) {
		if (u || v > 0x7fffffffffffffffUL)
			return brkcc_ty_ullong;
		return brkcc_ty_llong;
	}
	if (nl == 1) {
		if (u || v > 0x7fffffffffffffffUL)
			return brkcc_ty_ulong;
		return brkcc_ty_long;
	}
	if (u) {
		if (v <= 0xffffffffUL)
			return brkcc_ty_uint;
		return brkcc_ty_ulong;
	}
	if (v <= 0x7fffffffUL)
		return brkcc_ty_int;
	if (!dec && v <= 0xffffffffUL)
		return brkcc_ty_uint;
	if (v <= 0x7fffffffffffffffUL)
		return brkcc_ty_long;
	return brkcc_ty_ulong;
}

static struct brkcc_node *parse_primary(void)
{
	if (consume("_Generic")) {
		struct brkcc_node *ctrl;
		struct brkcc_node *chosen = NULL;
		struct brkcc_node *dflt = NULL;
		struct brkcc_type *ct;

		expect("(");
		ctrl = parse_assign();
		ct = brkcc_unqualify(brkcc_decay(ctrl->ty));
		expect(",");
		for (;;) {
			struct brkcc_node *e;

			if (consume("default")) {
				expect(":");
				e = parse_assign();
				if (dflt)
					brkcc_fatal("duplicate default association in _Generic");
				dflt = e;
			} else {
				struct brkcc_type *aty = parse_type_name();

				aty = brkcc_decay(aty);
				expect(":");
				e = parse_assign();
				if (types_compatible_generic(ct, aty)) {
					if (chosen)
						brkcc_fatal("%d:%d: multiple compatible associations in _Generic",
							    cur_token()->line,
							    cur_token()->col);
					chosen = e;
				}
			}
			if (!consume(","))
				break;
		}
		expect(")");
		if (!chosen)
			chosen = dflt;
		if (!chosen)
			brkcc_fatal("%d:%d: no compatible association in _Generic",
				    cur_token()->line, cur_token()->col);
		return chosen;
	}
	if (is_kind(BRKCC_TK_NUM)) {
		struct brkcc_token *t = cur_token();
		unsigned long v = (unsigned long)t->val;
		struct brkcc_type *ty;
		struct brkcc_node *n;

		ty = integer_literal_type(t, v);
		n = brkcc_new_num_type(t->val, ty);
		tok_pos++;
		return n;
	}
	if (is_kind(BRKCC_TK_FLOAT)) {
		struct brkcc_token *t = cur_token();
		struct brkcc_node *n;

		if (t->is_imag) {
			struct brkcc_type *ty = t->is_float32 ?
						 brkcc_ty_cfloat :
						 brkcc_ty_cdouble;

			n = brkcc_new_node(BRKCC_ND_COMPLEX_CONST);
			n->fval = 0.0;
			n->fval_im = t->fval;
			n->ty = ty;
			if (brkcc_scope)
				n->ret_tmp = new_temp_local(ty);
			tok_pos++;
			return n;
		}
		n = brkcc_new_float(t->fval, t->is_float32 ? brkcc_ty_float :
							     brkcc_ty_double);
		tok_pos++;
		return n;
	}
	if (is_kind(BRKCC_TK_STR)) {
		unsigned char *bytes;
		int width;
		int len = concat_strings(&bytes, &width);
		struct brkcc_type *base;
		struct brkcc_sym *s;
		struct brkcc_node *n;

		base = width == 1 ? brkcc_ty_char :
		       width == 2 ? brkcc_ty_ushort : brkcc_ty_int;
		s = new_string_sym(bytes, len, width);
		n = brkcc_new_node(BRKCC_ND_STR);
		free(bytes);
		n->sym = s;
		n->ty = brkcc_ty_array(base, len / width);
		return n;
	}
	if (is_kind(BRKCC_TK_IDENT)) {
		char *name = brkcc_xstrdup(cur_token()->text);
		struct brkcc_obj *v;
		long cval;

		if (current_fn_name &&
		    (!strcmp(name, "__func__") ||
		     !strcmp(name, "__FUNCTION__") ||
		     !strcmp(name, "__PRETTY_FUNCTION__"))) {
			struct brkcc_sym *s;
			struct brkcc_node *n;
			int len = (int)strlen(current_fn_name) + 1;

			s = new_string_sym((const unsigned char *)current_fn_name,
					   len, 1);
			n = brkcc_new_node(BRKCC_ND_STR);
			n->sym = s;
			n->ty = brkcc_ty_array(brkcc_ty_char, len);
			free(name);
			tok_pos++;
			return n;
		}
		v = find_param_placeholder(name);
		if (!v)
			v = brkcc_find_local(name);
		if (!v)
			v = brkcc_find_global(name);
		if (v) {
			free(name);
			tok_pos++;
			return brkcc_new_var_node(v);
		}
		if (find_const(name, &cval)) {
			free(name);
			tok_pos++;
			return brkcc_new_num(cval);
		}
		if (brkcc_tokens[tok_pos + 1].text &&
		    !strcmp(brkcc_tokens[tok_pos + 1].text, "(")) {
			v = get_function_obj(name);
			free(name);
			tok_pos++;
			return brkcc_new_var_node(v);
		}
		brkcc_fatal("%d:%d: undefined variable '%s'", cur_token()->line,
		      cur_token()->col, name);
	}
	if (consume("(")) {
		struct brkcc_node *n;

		if (is("{")) {
			struct brkcc_node *block = parse_block();
			struct brkcc_node *last = block->body;
			struct brkcc_node *prev = NULL;

			n = brkcc_new_node(BRKCC_ND_STMT_EXPR);
			n->body = block;
			while (last && last->next) {
				prev = last;
				last = last->next;
			}
			if (last && last->kind == BRKCC_ND_EXPR_STMT) {
				n->lhs = last->lhs;
				if (prev)
					prev->next = NULL;
				else
					block->body = NULL;
			} else if (last && (last->kind == BRKCC_ND_LABEL ||
					    last->kind == BRKCC_ND_CASE ||
					    last->kind == BRKCC_ND_DEFAULT) &&
				   last->body &&
				   last->body->kind == BRKCC_ND_EXPR_STMT) {
				n->lhs = last->body->lhs;
				last->body = NULL;
			}
			n->ty = n->lhs ? n->lhs->ty : brkcc_ty_void;
			expect(")");
			return n;
		}
		n = parse_expr();
		expect(")");
		return n;
	}
	brkcc_fatal("%d:%d: expected expression near '%s'", cur_token()->line,
	      cur_token()->col, cur_token()->text);
	return NULL;
}

static long sizeof_type(struct brkcc_type *ty)
{
	if (ty->is_vla)
		brkcc_fatal("sizeof on a variable-length array is not constant");
	if (brkcc_is_aggregate(ty) && !ty->is_complete)
		brkcc_fatal("sizeof on an incomplete struct/union");
	if (ty->kind == BRKCC_TY_ARRAY && ty->array_len < 0)
		brkcc_fatal("sizeof on an incomplete array");
	if (ty->size <= 0 &&
	    !(brkcc_is_aggregate(ty) && ty->is_complete) &&
	    !(ty->kind == BRKCC_TY_ARRAY && ty->array_len >= 0))
		brkcc_fatal("sizeof on an incomplete type");
	return ty->size;
}

static struct brkcc_member *find_member_at(struct brkcc_type *ty,
					   const char *name, int base)
{
	int i;

	for (i = 0; i < ty->nmembers; i++) {
		struct brkcc_member *m = &ty->members[i];

		if (m->name && !strcmp(m->name, name)) {
			if (base == 0)
				return m;
			{
				struct brkcc_member *copy =
					brkcc_xcalloc(1, sizeof(*copy));

				*copy = *m;
				copy->offset += base;
				return copy;
			}
		}
		if (!m->name && brkcc_is_aggregate(m->ty)) {
			struct brkcc_member *sub =
				find_member_at(m->ty, name, base + m->offset);

			if (sub)
				return sub;
		}
	}
	return NULL;
}

static struct brkcc_member *find_member(struct brkcc_type *ty, const char *name)
{
	struct brkcc_member *m;

	if (!brkcc_is_aggregate(ty))
		brkcc_fatal("%d:%d: member access on a non-struct/union type",
			    cur_token()->line, cur_token()->col);
	if (!ty->is_complete)
		brkcc_fatal("member access on an incomplete type");
	m = find_member_at(ty, name, 0);
	if (m)
		return m;
	brkcc_fatal("no member named '%s' in %s '%s'", name,
	      ty->kind == BRKCC_TY_STRUCT ? "struct" : "union",
	      ty->tag ? ty->tag : "<anonymous>");
	return NULL;
}

static long builtin_member_offset(struct brkcc_type *ty, const char *name)
{
	struct brkcc_member *m;

	if (ty->kind != BRKCC_TY_STRUCT && ty->kind != BRKCC_TY_UNION)
		brkcc_fatal("offsetof requires a struct or union type");
	m = find_member_at(ty, name, 0);
	if (m)
		return m->offset;
	brkcc_fatal("no member named '%s' in offsetof", name);
	return 0;
}

static struct brkcc_node *parse_builtin_offsetof(void)
{
	struct brkcc_type *ty;
	long off = 0;

	ty = parse_type_name();
	expect(",");
	if (!is_kind(BRKCC_TK_IDENT))
		brkcc_fatal("expected member name in offsetof");
	for (;;) {
		char *name = brkcc_xstrdup(cur_token()->text);
		int i;

		tok_pos++;
		off += builtin_member_offset(ty, name);
		if (ty->kind == BRKCC_TY_STRUCT || ty->kind == BRKCC_TY_UNION) {
			for (i = 0; i < ty->nmembers; i++) {
				if (ty->members[i].name &&
				    !strcmp(ty->members[i].name, name)) {
					ty = ty->members[i].ty;
					break;
				}
			}
		}
		free(name);
		if (consume("."))
			continue;
		if (consume("[")) {
			off += (long)eval_const(parse_expr()) * ty->size;
			expect("]");
			if (consume("."))
				continue;
		}
		break;
	}
	expect(")");
	return brkcc_new_num(off);
}

static struct brkcc_node *parse_builtin_lib_call(const char *name,
						 struct brkcc_type *ret,
						 struct brkcc_type **ptypes,
						 int nptypes)
{
	struct brkcc_obj *fn = get_function_obj(name);
	struct brkcc_node *call = brkcc_new_node(BRKCC_ND_CALL);
	int nargs = 0;
	int cap = 0;

	if (fn_state_for(fn)->implicit) {
		struct brkcc_param *params = NULL;
		int i;

		if (nptypes > 0) {
			params = brkcc_xcalloc((size_t)nptypes,
					       sizeof(*params));
			for (i = 0; i < nptypes; i++)
				params[i].ty = ptypes[i];
		}
		fn->ty = brkcc_ty_func(ret, params, nptypes, false);
		fn_state_for(fn)->implicit = false;
	}
	call->var = fn;
	if (!consume(")")) {
		for (;;) {
			if (nargs == cap) {
				cap = cap ? cap * 2 : 8;
				call->args = brkcc_xrealloc(
					call->args,
					(size_t)cap * sizeof(*call->args));
			}
			call->args[nargs++] = parse_assign();
			if (!consume(",")) {
				expect(")");
				break;
			}
		}
	}
	call->nargs = nargs;
	apply_call_type(call);
	record_pending_call(call);
	return call;
}

static struct brkcc_node *parse_builtin_call(struct brkcc_node *n)
{
	const char *name = n->var->name;

	if (!strcmp(name, "__builtin_offsetof"))
		return parse_builtin_offsetof();
	if (!strcmp(name, "__builtin_constant_p")) {
		struct brkcc_node *e;

		e = parse_assign();
		expect(")");
		return brkcc_new_num(const_expr_p(e));
	}
	if (!strcmp(name, "__builtin_expect")) {
		struct brkcc_node *e;

		e = parse_assign();
		expect(",");
		(void)parse_assign();
		expect(")");
		return e;
	}
	if (!strcmp(name, "__builtin_unreachable")) {
		expect(")");
		return brkcc_new_num(0);
	}
	if (!strcmp(name, "__builtin_abs") ||
	    !strcmp(name, "__builtin_labs") ||
	    !strcmp(name, "__builtin_llabs")) {
		struct brkcc_node *n = brkcc_new_node(BRKCC_ND_ABS);
		struct brkcc_type *ty = !strcmp(name, "__builtin_abs") ?
						brkcc_ty_int : brkcc_ty_long;

		n->lhs = cast_node(parse_assign(), ty);
		expect(")");
		n->ty = ty;
		return n;
	}
	if (!strcmp(name, "__builtin_isnan")) {
		struct brkcc_node *e = decay_node(parse_assign());

		expect(")");
		if (!brkcc_is_float(e->ty))
			return brkcc_new_num(0);
		return new_cmp(BRKCC_ND_NE, e, e);
	}
	if (!strcmp(name, "__builtin_inf") ||
	    !strcmp(name, "__builtin_inff") ||
	    !strcmp(name, "__builtin_infl") ||
	    !strcmp(name, "__builtin_huge_val") ||
	    !strcmp(name, "__builtin_huge_valf") ||
	    !strcmp(name, "__builtin_huge_vall")) {
		union {
			unsigned long u;
			double d;
		} v;
		struct brkcc_type *ty;

		expect(")");
		v.u = 0x7ff0000000000000UL;
		ty = name[strlen(name) - 1] == 'f' ? brkcc_ty_float :
						       brkcc_ty_double;
		return brkcc_new_float(v.d, ty);
	}
	if (!strcmp(name, "__builtin_nan") ||
	    !strcmp(name, "__builtin_nanf") ||
	    !strcmp(name, "__builtin_nanl") ||
	    !strcmp(name, "__builtin_nans") ||
	    !strcmp(name, "__builtin_nansf") ||
	    !strcmp(name, "__builtin_nansl")) {
		union {
			unsigned long u;
			double d;
		} v;
		struct brkcc_type *ty;
		bool signaling = strstr(name, "nans") != NULL;

		(void)parse_assign();
		expect(")");
		v.u = signaling ? 0x7ff4000000000000UL :
				  0x7ff8000000000000UL;
		ty = (name[strlen(name) - 1] == 'f') ?
			     brkcc_ty_float :
			     brkcc_ty_double;
		return brkcc_new_float(v.d, ty);
	}
	if (!strcmp(name, "__builtin_fabs") ||
	    !strcmp(name, "__builtin_fabsf") ||
	    !strcmp(name, "__builtin_fabsl")) {
		struct brkcc_node *n;
		struct brkcc_node *e = decay_node(parse_assign());

		expect(")");
		if (!brkcc_is_float(e->ty))
			brkcc_fatal("__builtin_fabs requires a floating-point argument");
		n = brkcc_new_node(BRKCC_ND_FABS);
		n->lhs = e;
		n->ty = e->ty;
		return n;
	}
	if (!strcmp(name, "__builtin_copysign") ||
	    !strcmp(name, "__builtin_copysignf") ||
	    !strcmp(name, "__builtin_copysignl")) {
		struct brkcc_node *n;
		struct brkcc_node *a = decay_node(parse_assign());
		struct brkcc_node *b;
		struct brkcc_type *ty;

		expect(",");
		b = decay_node(parse_assign());
		expect(")");
		if (!brkcc_is_float(a->ty) || !brkcc_is_float(b->ty))
			brkcc_fatal("__builtin_copysign requires floating-point arguments");
		ty = a->ty->kind == BRKCC_TY_DOUBLE ? brkcc_ty_double :
						      brkcc_ty_float;
		n = brkcc_new_node(BRKCC_ND_COPYSIGN);
		n->lhs = cast_node(a, ty);
		n->rhs = cast_node(b, ty);
		n->ty = ty;
		return n;
	}
	if (!strcmp(name, "__builtin_isinf")) {
		struct brkcc_node *e = decay_node(parse_assign());
		struct brkcc_node *inf;
		struct brkcc_node *ninf;
		union {
			unsigned long u;
			double d;
		} v;

		expect(")");
		if (!brkcc_is_float(e->ty))
			return brkcc_new_num(0);
		v.u = 0x7ff0000000000000UL;
		inf = new_cmp(BRKCC_ND_EQ, e,
			      brkcc_new_float(v.d, e->ty));
		v.u = 0xfff0000000000000UL;
		ninf = new_cmp(BRKCC_ND_EQ, cast_node(e, e->ty),
			       brkcc_new_float(v.d, e->ty));
		return new_binary(BRKCC_ND_LOGOR, inf, ninf);
	}
	if (!strcmp(name, "__builtin_isfinite")) {
		struct brkcc_node *e = decay_node(parse_assign());
		struct brkcc_node *notinf;
		struct brkcc_node *notnan;

		expect(")");
		if (!brkcc_is_float(e->ty))
			return brkcc_new_num(1);
		{
			struct brkcc_node *inf;
			union {
				unsigned long u;
				double d;
			} v;

			v.u = 0x7ff0000000000000UL;
			inf = new_cmp(BRKCC_ND_EQ, e,
				      brkcc_new_float(v.d, e->ty));
			v.u = 0xfff0000000000000UL;
			inf = new_binary(BRKCC_ND_LOGOR, inf,
					 new_cmp(BRKCC_ND_EQ,
						 cast_node(e, e->ty),
						 brkcc_new_float(v.d, e->ty)));
			notinf = new_unary(BRKCC_ND_NOT, inf);
		}
		notnan = new_unary(BRKCC_ND_NOT,
				   new_cmp(BRKCC_ND_NE, e, e));
		return new_binary(BRKCC_ND_LOGAND, notinf, notnan);
	}
	if (!strcmp(name, "__builtin_abort")) {
		return parse_builtin_lib_call("abort", brkcc_ty_void, NULL, 0);
	}
	if (!strcmp(name, "__builtin_exit")) {
		struct brkcc_type *p[1];

		p[0] = brkcc_ty_int;
		return parse_builtin_lib_call("exit", brkcc_ty_void, p, 1);
	}
	if (!strcmp(name, "__builtin_trap")) {
		struct brkcc_node *n;

		expect(")");
		n = brkcc_new_node(BRKCC_ND_TRAP);
		n->ty = brkcc_ty_void;
		return n;
	}
	if (!strcmp(name, "__builtin_prefetch")) {
		struct brkcc_node *n = brkcc_new_node(BRKCC_ND_NULL);

		(void)parse_assign();
		while (consume(","))
			(void)parse_assign();
		expect(")");
		n->ty = brkcc_ty_void;
		return n;
	}
	if (!strcmp(name, "__builtin_assume_aligned") ||
	    !strcmp(name, "__builtin_expect_with_probability") ||
	    !strcmp(name, "__builtin_launder")) {
		struct brkcc_node *e = parse_assign();

		while (consume(","))
			(void)parse_assign();
		expect(")");
		return e;
	}
	{
		struct {
			const char *name;
			int kind;
			int width;
			struct brkcc_type *ty;
		} const ffsops[] = {
			{ "__builtin_ffs", BRKCC_ND_FFS, 32, brkcc_ty_uint },
			{ "__builtin_ffsl", BRKCC_ND_FFS, 64, brkcc_ty_ulong },
			{ "__builtin_ffsll", BRKCC_ND_FFS, 64, brkcc_ty_ulong },
			{ "__builtin_parity", BRKCC_ND_PARITY, 32, brkcc_ty_uint },
			{ "__builtin_parityl", BRKCC_ND_PARITY, 64, brkcc_ty_ulong },
			{ "__builtin_parityll", BRKCC_ND_PARITY, 64, brkcc_ty_ulong },
		};
		unsigned int i;

		for (i = 0; i < sizeof(ffsops) / sizeof(ffsops[0]); i++) {
			if (!strcmp(name, ffsops[i].name)) {
				struct brkcc_node *n =
					brkcc_new_node(ffsops[i].kind);
				struct brkcc_node *e = parse_assign();

				expect(")");
				n->lhs = cast_node(e, ffsops[i].ty);
				n->val = ffsops[i].width;
				n->ty = brkcc_ty_int;
				return n;
			}
		}
	}
	if (!strcmp(name, "__builtin_complex")) {
		struct brkcc_node *lhs;
		struct brkcc_node *rhs;
		struct brkcc_node *n;
		struct brkcc_type *base;

		lhs = decay_node(parse_assign());
		expect(",");
		rhs = decay_node(parse_assign());
		expect(")");
		if (!brkcc_is_float(lhs->ty) || !brkcc_is_float(rhs->ty))
			brkcc_fatal("__builtin_complex requires real floating operands");
		base = lhs->ty->kind == BRKCC_TY_DOUBLE ||
			       rhs->ty->kind == BRKCC_TY_DOUBLE ?
		       brkcc_ty_double :
		       brkcc_ty_float;
		n = brkcc_new_node(BRKCC_ND_COMPLEX_MAKE);
		n->lhs = cast_node(lhs, base);
		n->rhs = cast_node(rhs, base);
		n->ty = brkcc_ty_complex(base);
		if (brkcc_scope)
			n->ret_tmp = new_temp_local(n->ty);
		return n;
	}
	{
		struct brkcc_type *cv = brkcc_qualify(brkcc_ty_void,
						      BRKCC_QUAL_CONST);
		struct brkcc_type *cc = brkcc_qualify(brkcc_ty_char,
						      BRKCC_QUAL_CONST);
		struct brkcc_type *vp = brkcc_ty_ptr(brkcc_ty_void);
		struct brkcc_type *cp = brkcc_ty_ptr(brkcc_ty_char);
		struct brkcc_type *ccp = brkcc_ty_ptr(cc);
		struct brkcc_type *cvp = brkcc_ty_ptr(cv);
		struct brkcc_type *p[3];

		if (!strcmp(name, "__builtin_memcpy") ||
		    !strcmp(name, "__builtin_memmove")) {
			p[0] = vp;
			p[1] = cvp;
			p[2] = brkcc_ty_ulong;
			return parse_builtin_lib_call(
				name[strlen(name) - 1] == 'e' ? "memmove" :
								 "memcpy",
				vp, p, 3);
		}
		if (!strcmp(name, "__builtin_memset")) {
			p[0] = vp;
			p[1] = brkcc_ty_int;
			p[2] = brkcc_ty_ulong;
			return parse_builtin_lib_call("memset", vp, p, 3);
		}
		if (!strcmp(name, "__builtin_memcmp")) {
			p[0] = cvp;
			p[1] = cvp;
			p[2] = brkcc_ty_ulong;
			return parse_builtin_lib_call("memcmp", brkcc_ty_int,
						      p, 3);
		}
		if (!strcmp(name, "__builtin_strlen")) {
			p[0] = ccp;
			return parse_builtin_lib_call("strlen",
						      brkcc_ty_ulong, p, 1);
		}
		if (!strcmp(name, "__builtin_strcpy") ||
		    !strcmp(name, "__builtin_strncpy")) {
			bool n = !strcmp(name, "__builtin_strncpy");

			p[0] = cp;
			p[1] = ccp;
			if (n)
				p[2] = brkcc_ty_ulong;
			return parse_builtin_lib_call(n ? "strncpy" : "strcpy",
						      cp, p, n ? 3 : 2);
		}
		if (!strcmp(name, "__builtin_strcat") ||
		    !strcmp(name, "__builtin_strncat")) {
			bool n = !strcmp(name, "__builtin_strncat");

			p[0] = cp;
			p[1] = ccp;
			if (n)
				p[2] = brkcc_ty_ulong;
			return parse_builtin_lib_call(n ? "strncat" : "strcat",
						      cp, p, n ? 3 : 2);
		}
		if (!strcmp(name, "__builtin_strcmp") ||
		    !strcmp(name, "__builtin_strncmp")) {
			bool n = !strcmp(name, "__builtin_strncmp");

			p[0] = ccp;
			p[1] = ccp;
			if (n)
				p[2] = brkcc_ty_ulong;
			return parse_builtin_lib_call(n ? "strncmp" : "strcmp",
						      brkcc_ty_int, p,
						      n ? 3 : 2);
		}
		if (!strcmp(name, "__builtin_strchr") ||
		    !strcmp(name, "__builtin_strrchr")) {
			p[0] = ccp;
			p[1] = brkcc_ty_int;
			return parse_builtin_lib_call(
				!strcmp(name, "__builtin_strchr") ? "strchr" :
								   "strrchr",
				cp, p, 2);
		}
		if (!strcmp(name, "__builtin_strdup")) {
			p[0] = ccp;
			return parse_builtin_lib_call("strdup", cp, p, 1);
		}
		if (!strcmp(name, "__builtin_malloc")) {
			p[0] = brkcc_ty_ulong;
			return parse_builtin_lib_call("malloc", vp, p, 1);
		}
		if (!strcmp(name, "__builtin_calloc")) {
			p[0] = brkcc_ty_ulong;
			p[1] = brkcc_ty_ulong;
			return parse_builtin_lib_call("calloc", vp, p, 2);
		}
		if (!strcmp(name, "__builtin_realloc")) {
			p[0] = vp;
			p[1] = brkcc_ty_ulong;
			return parse_builtin_lib_call("realloc", vp, p, 2);
		}
		if (!strcmp(name, "__builtin_free")) {
			p[0] = vp;
			return parse_builtin_lib_call("free", brkcc_ty_void,
						      p, 1);
		}
	}
	{
		size_t nlen = strlen(name);
		const char *stem;
		const char *ops;
		bool is_p = false;
		int op;
		struct brkcc_type *ety = NULL;

		if (nlen > 20 && !strcmp(name + nlen - 11, "_overflow_p")) {
			is_p = true;
			nlen -= 11;
		} else if (nlen > 18 && !strcmp(name + nlen - 9, "_overflow")) {
			nlen -= 9;
		} else {
			nlen = 0;
		}
		if (nlen > 10) {
			char stembuf[64];
			size_t slen = nlen - 10;

			if (slen >= sizeof(stembuf))
				slen = sizeof(stembuf) - 1;
			memcpy(stembuf, name + 10, slen);
			stembuf[slen] = 0;
			stem = stembuf;
			if (!strncmp(stem, "add", 3) || !strncmp(stem, "sub", 3) ||
			    !strncmp(stem, "mul", 3)) {
				ops = stem;
			} else if ((stem[0] == 's' || stem[0] == 'u') &&
				   (!strncmp(stem + 1, "add", 3) ||
				    !strncmp(stem + 1, "sub", 3) ||
				    !strncmp(stem + 1, "mul", 3))) {
				const char *lenpart = stem + 4;
				bool uns = stem[0] == 'u';

				ops = stem + 1;
				if (!strcmp(lenpart, ""))
					ety = uns ? brkcc_ty_uint : brkcc_ty_int;
				else if (!strcmp(lenpart, "l"))
					ety = uns ? brkcc_ty_ulong : brkcc_ty_long;
				else if (!strcmp(lenpart, "ll"))
					ety = uns ? brkcc_ty_ullong :
						    brkcc_ty_llong;
				else
					ops = NULL;
			} else {
				ops = NULL;
			}
			if (ops) {
				op = !strncmp(ops, "add", 3) ? 0 :
				     !strncmp(ops, "sub", 3) ? 1 : 2;
				{
					struct brkcc_node *n;
					struct brkcc_node *a = parse_assign();
					struct brkcc_node *b;
					struct brkcc_node *c;
					struct brkcc_type *cty;

					expect(",");
					b = parse_assign();
					expect(",");
					c = parse_assign();
					expect(")");
					a = decay_node(a);
					b = decay_node(b);
					if (!ety) {
						if (is_p) {
							if (!brkcc_is_integer(c->ty))
								brkcc_fatal("overflow builtin needs an integer type");
							ety = brkcc_unqualify(c->ty);
						} else {
							if (c->ty->kind != BRKCC_TY_PTR ||
							    !c->ty->base ||
							    !brkcc_is_integer(c->ty->base))
								brkcc_fatal("overflow builtin needs a pointer to an integer");
							ety = brkcc_unqualify(c->ty->base);
						}
					}
					if (!brkcc_is_integer(a->ty) ||
					    !brkcc_is_integer(b->ty))
						brkcc_fatal("overflow builtin operands must be integers");
					if (ety->size != 1 && ety->size != 2 &&
					    ety->size != 4 && ety->size != 8)
						brkcc_fatal("unsupported overflow result type");
					cty = ety->is_unsigned ? brkcc_ty_ulong :
								 brkcc_ty_long;
					n = brkcc_new_node(BRKCC_ND_OVF);
					n->lhs = cast_node(a, cty);
					n->rhs = cast_node(b, cty);
					n->cond = is_p ? NULL : c;
					n->aux_ty = ety;
					n->val = op;
					n->ty = brkcc_ty_int;
					return n;
				}
			}
		}
	}
	if (!strcmp(name, "__builtin_types_compatible_p")) {
		struct brkcc_type *a;
		struct brkcc_type *b;

		a = parse_type_name();
		expect(",");
		b = parse_type_name();
		expect(")");
		return brkcc_new_num(types_compatible(a, b));
	}
	if (!strcmp(name, "__builtin_choose_expr")) {
		struct brkcc_node *cond;
		struct brkcc_node *yes;
		struct brkcc_node *no;

		cond = parse_assign();
		expect(",");
		yes = parse_assign();
		expect(",");
		no = parse_assign();
		expect(")");
		if (!const_expr_p(cond))
			brkcc_fatal("__builtin_choose_expr condition is not constant");
		return eval_const(cond) ? yes : no;
	}
	if (!strcmp(name, "__builtin_object_size") ||
	    !strcmp(name, "__builtin_dynamic_object_size")) {
		(void)parse_assign();
		expect(",");
		(void)parse_assign();
		expect(")");
		return brkcc_new_num_type(-1, brkcc_ty_ulong);
	}
	{
		struct {
			const char *name;
			int kind;
			int width;
			struct brkcc_type *ty;
		} const ops[] = {
			{ "__builtin_bswap16", BRKCC_ND_BSWAP, 16, brkcc_ty_ushort },
			{ "__builtin_bswap32", BRKCC_ND_BSWAP, 32, brkcc_ty_uint },
			{ "__builtin_bswap64", BRKCC_ND_BSWAP, 64, brkcc_ty_ulong },
			{ "__builtin_clz", BRKCC_ND_CLZ, 32, brkcc_ty_uint },
			{ "__builtin_clzl", BRKCC_ND_CLZ, 64, brkcc_ty_ulong },
			{ "__builtin_clzll", BRKCC_ND_CLZ, 64, brkcc_ty_ulong },
			{ "__builtin_ctz", BRKCC_ND_CTZ, 32, brkcc_ty_uint },
			{ "__builtin_ctzl", BRKCC_ND_CTZ, 64, brkcc_ty_ulong },
			{ "__builtin_ctzll", BRKCC_ND_CTZ, 64, brkcc_ty_ulong },
			{ "__builtin_popcount", BRKCC_ND_POPCOUNT, 32, brkcc_ty_uint },
			{ "__builtin_popcountl", BRKCC_ND_POPCOUNT, 64, brkcc_ty_ulong },
			{ "__builtin_popcountll", BRKCC_ND_POPCOUNT, 64, brkcc_ty_ulong },
		};
		unsigned int i;

		for (i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
			if (!strcmp(name, ops[i].name)) {
				struct brkcc_node *n = brkcc_new_node(ops[i].kind);
				struct brkcc_node *e = parse_assign();

				expect(")");
				n->lhs = cast_node(e, ops[i].ty);
				n->val = ops[i].width;
				n->ty = (ops[i].kind == BRKCC_ND_BSWAP) ?
						ops[i].ty : brkcc_ty_int;
				return n;
			}
		}
	}
	return NULL;
}

static struct brkcc_node *parse_postfix_tail(struct brkcc_node *n)
{
	for (;;) {
		if (consume("[")) {
			struct brkcc_node *idx = parse_expr();

			expect("]");
			n = new_unary(BRKCC_ND_DEREF, new_binary(BRKCC_ND_ADD, n, idx));
			continue;
		}
		if (is(".") || is("->")) {
			bool arrow = is("->");
			char *mname;
			struct brkcc_member *m;
			struct brkcc_node *mem;

			tok_pos++;
			if (!is_kind(BRKCC_TK_IDENT))
				brkcc_fatal("expected member name");
			mname = brkcc_xstrdup(cur_token()->text);
			tok_pos++;
			if (arrow)
				n = new_unary(BRKCC_ND_DEREF, n);
			m = find_member(n->ty, mname);
			mem = brkcc_new_node(BRKCC_ND_MEMBER);
			mem->lhs = n;
			mem->member_offset = m->offset;
			mem->bit_offset = m->bit_offset;
			mem->bit_width = m->bit_width;
			mem->bit_access = m->bit_access;
			mem->ty = m->ty;
			free(mname);
			n = mem;
			continue;
		}
		if (consume("(")) {
			if (n->kind == BRKCC_ND_VAR &&
			    n->var->name &&
			    !strncmp(n->var->name, "__builtin_", 10) &&
			    strncmp(n->var->name, "__builtin_va_", 13)) {
				struct brkcc_node *builtin =
					parse_builtin_call(n);

				if (builtin) {
					n = builtin;
					continue;
				}
				brkcc_fatal("unsupported builtin '%s'",
				      n->var->name);
			}
			if (n->kind == BRKCC_ND_VAR && n->var->name &&
			    !strcmp(n->var->name, "__builtin_va_arg")) {
				struct brkcc_node *ap = parse_assign();
				struct brkcc_node *va;
				struct brkcc_type *ty;

				expect(",");
				ty = parse_type_name();
				expect(")");
				va = brkcc_new_node(BRKCC_ND_VA_ARG);
				va->lhs = ap;
				va->ty = ty;
				n = va;
				continue;
			}
			struct brkcc_node *call;
			struct brkcc_node *callee = NULL;
			struct brkcc_obj *fn = NULL;
			struct brkcc_type *fnty;
			struct brkcc_type *ctype = n->ty;
			struct brkcc_node **args = NULL;
			int nargs = 0;
			int cap = 0;

			if (n->kind == BRKCC_ND_VAR && n->var->is_function) {
				fn = n->var->fn_origin ? n->var->fn_origin :
							 n->var;
				fnty = fn->ty;
			} else if (ctype->kind == BRKCC_TY_FUNC) {
				fnty = ctype;
				callee = n;
			} else if (ctype->kind == BRKCC_TY_PTR &&
				   ctype->base->kind == BRKCC_TY_FUNC) {
				fnty = ctype->base;
				callee = n;
			} else {
				brkcc_fatal("called object is not a function");
				return NULL;
			}
			if (!consume(")")) {
				for (;;) {
					if (nargs == cap) {
						cap = cap ? cap * 2 : 8;
						args = brkcc_xrealloc(
							args,
							(size_t)cap *
								sizeof(*args));
					}
					args[nargs++] = parse_assign();
					if (!consume(",")) {
						expect(")");
						break;
					}
				}
			}
			call = brkcc_new_node(BRKCC_ND_CALL);
			call->var = fn;
			call->callee = callee;
			call->args = args;
			call->nargs = nargs;
			if (fn) {
				apply_call_type(call);
				record_pending_call(call);
			} else {
				apply_call_type_with(call, fnty,
						     "<function pointer>", true);
			}
			n = call;
			continue;
		}
		if (consume("++")) {
			struct brkcc_node *u = brkcc_new_node(BRKCC_ND_POSTINC);

			if (!is_lvalue(n) || !brkcc_is_scalar(n->ty))
				brkcc_fatal("invalid increment operand");
			u->lhs = n;
			u->ty = n->ty;
			u->val = 1;
			if (brkcc_is_complex(n->ty) && brkcc_scope)
				u->ret_tmp = new_temp_local(n->ty);
			n = u;
			continue;
		}
		if (consume("--")) {
			struct brkcc_node *u = brkcc_new_node(BRKCC_ND_POSTINC);

			if (!is_lvalue(n) || !brkcc_is_scalar(n->ty))
				brkcc_fatal("invalid decrement operand");
			u->lhs = n;
			u->ty = n->ty;
			u->val = -1;
			if (brkcc_is_complex(n->ty) && brkcc_scope)
				u->ret_tmp = new_temp_local(n->ty);
			n = u;
			continue;
		}
		break;
	}
	return n;
}

static struct brkcc_node *parse_postfix(void)
{
	return parse_postfix_tail(parse_primary());
}

static struct brkcc_node *parse_compound_literal(struct brkcc_type *ty)
{
	struct brkcc_obj *v;
	struct brkcc_node *n;
	struct brkcc_node *head = NULL;
	struct brkcc_node **tail = &head;
	struct brkcc_node *lv;
	struct init *in;

	ty = copy_incomplete_array(ty);
	in = parse_initializer(ty);
	infer_local_array_size(ty, in, "<compound literal>");
	if (ty->kind == BRKCC_TY_VOID || ty->kind == BRKCC_TY_FUNC ||
	    (brkcc_is_aggregate(ty) && !ty->is_complete) ||
	    (ty->size <= 0 && !brkcc_is_aggregate(ty) &&
	     !(ty->kind == BRKCC_TY_ARRAY && ty->array_len >= 0)))
		brkcc_fatal("compound literal has an incomplete type");
	if (!current_fn_ret) {
		struct brkcc_sym *sym;
		struct brkcc_obj *g;
		char *name = new_local_sym_name(".compound");

		sym = brkcc_new_sym(name, BRKCC_SEC_DATA, ty->size, ty->align);
		sym->defined = true;
		sym->is_static = true;
		sym->is_compound_literal = true;
		{
			int need = init_extent(ty, in, 0);

			if (need > sym->size)
				sym->size = need;
		}
		sym->init = brkcc_xcalloc(1,
					  (size_t)(sym->size > 0 ?
						   sym->size : 1));
		materialize_global_init(sym, ty, in, 0);
		g = brkcc_new_global(name, ty);
		g->defined = true;
		g->is_function = false;
		g->sym = sym;
		free(name);
		return brkcc_new_var_node(g);
	}
	v = brkcc_new_local(".compound", ty, false, 0);
	lv = brkcc_new_var_node(v);
	if ((brkcc_is_aggregate(ty) || ty->kind == BRKCC_TY_ARRAY) &&
	    in->kind != INIT_EXPR) {
		struct brkcc_node *mz = brkcc_new_node(BRKCC_ND_MEMZERO);

		mz->lhs = lv;
		mz->val = ty->size;
		append_stmt(&tail, mz);
		build_local_init(lv, ty, in, &tail);
	} else {
		if (!in->expr)
			brkcc_fatal("invalid compound literal initialiser");
		append_expr_stmt(&tail, new_assign(lv, in->expr));
	}
	n = brkcc_new_node(BRKCC_ND_COMPOUND);
	n->var = v;
	n->body = head;
	n->ty = ty;
	return n;
}

static struct brkcc_node *sizeof_vla_node(struct brkcc_type *ty)
{
	struct brkcc_node *n = brkcc_new_node(BRKCC_ND_SIZEOF_VLA);

	n->cond = ty->vla_len;
	n->val = ty->base->size;
	n->ty = brkcc_ty_ulong;
	return n;
}

static struct brkcc_node *parse_unary(void)
{
	if (consume("__extension__"))
		return parse_unary();
	if (consume("+")) {
		struct brkcc_node *e = parse_unary();

		if (!brkcc_is_arith(e->ty))
			brkcc_fatal("invalid operand to unary plus");
		return promote_node(e);
	}
	if (consume("-"))
		return new_unary(BRKCC_ND_NEG, parse_unary());
	if (consume("!"))
		return new_unary(BRKCC_ND_NOT, parse_unary());
	if (consume("~"))
		return new_unary(BRKCC_ND_BITNOT, parse_unary());
	if (consume("&&")) {
		struct brkcc_node *n;

		if (!is_kind(BRKCC_TK_IDENT))
			brkcc_fatal("expected label name after &&");
		n = brkcc_new_node(BRKCC_ND_LABEL_ADDR);
		n->label_name = brkcc_xstrdup(label_lookup(cur_token()->text));
		n->ty = brkcc_ty_ptr(brkcc_ty_void);
		tok_pos++;
		return n;
	}
	if (consume("&"))
		return new_unary(BRKCC_ND_ADDR, parse_unary());
	if (consume("*"))
		return new_unary(BRKCC_ND_DEREF, parse_unary());
	if (consume("++")) {
		struct brkcc_node *e = parse_unary();
		struct brkcc_node *u = brkcc_new_node(BRKCC_ND_PREINC);

		if (!is_lvalue(e) || !brkcc_is_scalar(e->ty))
			brkcc_fatal("invalid increment operand");
		u->lhs = e;
		u->ty = e->ty;
		u->val = 1;
		if (brkcc_is_complex(e->ty) && brkcc_scope)
			u->ret_tmp = new_temp_local(e->ty);
		return u;
	}
	if (consume("--")) {
		struct brkcc_node *e = parse_unary();
		struct brkcc_node *u = brkcc_new_node(BRKCC_ND_PREINC);

		if (!is_lvalue(e) || !brkcc_is_scalar(e->ty))
			brkcc_fatal("invalid decrement operand");
		u->lhs = e;
		u->ty = e->ty;
		u->val = -1;
		if (brkcc_is_complex(e->ty) && brkcc_scope)
			u->ret_tmp = new_temp_local(e->ty);
		return u;
	}
	{
		bool gnualign = is("__alignof__") || is("__alignof");

		if (consume("_Alignof") || consume("__alignof__") ||
		    consume("__alignof")) {
			if (is("(") && is_typename_at(tok_pos + 1)) {
				struct brkcc_type *ty;

				tok_pos++;
				ty = parse_type_name();
				expect(")");
				return brkcc_new_num(ty->attr_align > ty->align ?
							     ty->attr_align :
							     (ty->align ? ty->align : 1));
			}
			if (gnualign && consume("(")) {
				struct brkcc_node *e = parse_expr();
				long a;

				expect(")");
				a = e->ty->attr_align > e->ty->align ?
					    e->ty->attr_align :
					    e->ty->align;
				return brkcc_new_num(a ? a : 1);
			}
			brkcc_fatal("_Alignof requires a type name");
		}
	}
	if (consume("sizeof")) {
		if (is("(") && is_typename_at(tok_pos + 1)) {
			struct brkcc_type *ty;

			tok_pos++;
			ty = parse_type_name();
			expect(")");
			if (ty->is_vla)
				return sizeof_vla_node(ty);
			return brkcc_new_num(sizeof_type(ty));
		}
		{
			struct brkcc_node *e = parse_unary();

			if (e->kind == BRKCC_ND_MEMBER && e->bit_width > 0)
				brkcc_fatal("sizeof cannot be applied to a bit-field");
			if (e->ty->is_vla)
				return sizeof_vla_node(e->ty);
			return brkcc_new_num(sizeof_type(e->ty));
		}
	}
	if (is("(") && is_typename_at(tok_pos + 1)) {
		struct brkcc_type *ty;

		tok_pos++;
		ty = parse_type_name();
		expect(")");
		if (is("{"))
			return parse_postfix_tail(parse_compound_literal(ty));
		return new_cast(parse_unary(), ty);
	}
	return parse_postfix();
}

static struct brkcc_node *parse_mul(void)
{
	struct brkcc_node *n = parse_unary();

	for (;;) {
		if (consume("*"))
			n = new_binary(BRKCC_ND_MUL, n, parse_unary());
		else if (consume("/"))
			n = new_binary(BRKCC_ND_DIV, n, parse_unary());
		else if (consume("%"))
			n = new_binary(BRKCC_ND_MOD, n, parse_unary());
		else
			return n;
	}
}

static struct brkcc_node *parse_add(void)
{
	struct brkcc_node *n = parse_mul();

	for (;;) {
		if (consume("+"))
			n = new_binary(BRKCC_ND_ADD, n, parse_mul());
		else if (consume("-"))
			n = new_binary(BRKCC_ND_SUB, n, parse_mul());
		else
			return n;
	}
}

static struct brkcc_node *parse_shift(void)
{
	struct brkcc_node *n = parse_add();

	for (;;) {
		if (consume("<<"))
			n = new_binary(BRKCC_ND_SHL, n, parse_add());
		else if (consume(">>"))
			n = new_binary(BRKCC_ND_SHR, n, parse_add());
		else
			return n;
	}
}

static struct brkcc_node *parse_relational(void)
{
	struct brkcc_node *n = parse_shift();

	for (;;) {
		if (consume("<"))
			n = new_cmp(BRKCC_ND_LT, n, parse_shift());
		else if (consume("<="))
			n = new_cmp(BRKCC_ND_LE, n, parse_shift());
		else if (consume(">"))
			n = new_cmp(BRKCC_ND_GT, n, parse_shift());
		else if (consume(">="))
			n = new_cmp(BRKCC_ND_GE, n, parse_shift());
		else
			return n;
	}
}

static struct brkcc_node *parse_equality(void)
{
	struct brkcc_node *n = parse_relational();

	for (;;) {
		if (consume("=="))
			n = new_cmp(BRKCC_ND_EQ, n, parse_relational());
		else if (consume("!="))
			n = new_cmp(BRKCC_ND_NE, n, parse_relational());
		else
			return n;
	}
}

static struct brkcc_node *parse_bitand(void)
{
	struct brkcc_node *n = parse_equality();

	while (consume("&"))
		n = new_binary(BRKCC_ND_BITAND, n, parse_equality());
	return n;
}

static struct brkcc_node *parse_bitxor(void)
{
	struct brkcc_node *n = parse_bitand();

	while (consume("^"))
		n = new_binary(BRKCC_ND_BITXOR, n, parse_bitand());
	return n;
}

static struct brkcc_node *parse_bitor(void)
{
	struct brkcc_node *n = parse_bitxor();

	while (consume("|"))
		n = new_binary(BRKCC_ND_BITOR, n, parse_bitxor());
	return n;
}

static struct brkcc_node *parse_logand(void)
{
	struct brkcc_node *n = parse_bitor();

	while (consume("&&"))
		n = new_binary(BRKCC_ND_LOGAND, n, parse_bitor());
	return n;
}

static struct brkcc_node *parse_logor(void)
{
	struct brkcc_node *n = parse_logand();

	while (consume("||"))
		n = new_binary(BRKCC_ND_LOGOR, n, parse_logand());
	return n;
}

static struct brkcc_type *composite_type(struct brkcc_type *a,
					 struct brkcc_type *b)
{
	unsigned int q = a->quals | b->quals;
	struct brkcc_type *base;
	struct brkcc_type *r;

	if (a == b)
		return a;
	if (a->kind != b->kind)
		return NULL;
	switch (a->kind) {
	case BRKCC_TY_PTR:
		base = composite_type(a->base, b->base);
		if (!base)
			return NULL;
		r = brkcc_ty_ptr(base);
		r->quals = q;
		return r;
	case BRKCC_TY_ARRAY:
		base = composite_type(a->base, b->base);
		if (!base)
			return NULL;
		if (a->array_len >= 0 && b->array_len >= 0 &&
		    a->array_len != b->array_len)
			return NULL;
		if (a->array_len >= 0)
			r = brkcc_ty_array(base, a->array_len);
		else if (b->array_len >= 0)
			r = brkcc_ty_array(base, b->array_len);
		else if (a->is_vla || b->is_vla)
			r = brkcc_ty_vla(base, a->is_vla ? a->vla_len :
							  b->vla_len);
		else
			r = brkcc_ty_array(base, -1);
		r->quals = q;
		return r;
	case BRKCC_TY_FUNC:
		if (!types_compatible_generic(a, b))
			return NULL;
		return a;
	case BRKCC_TY_STRUCT:
	case BRKCC_TY_UNION:
		if (brkcc_unqualify(a) != brkcc_unqualify(b))
			return NULL;
		return brkcc_qualify(brkcc_unqualify(a), q);
	default:
		if (!types_compatible_generic(brkcc_unqualify(a),
					     brkcc_unqualify(b)))
			return NULL;
		return brkcc_qualify(brkcc_unqualify(a), q);
	}
}

static struct brkcc_type *composite_pointer_type(struct brkcc_type *a,
						 struct brkcc_type *b)
{
	struct brkcc_type *base;
	struct brkcc_type *r;

	if (a->kind != BRKCC_TY_PTR || b->kind != BRKCC_TY_PTR)
		return NULL;
	if (brkcc_unqualify(a->base)->kind == BRKCC_TY_VOID ||
	    brkcc_unqualify(b->base)->kind == BRKCC_TY_VOID)
		base = brkcc_qualify(brkcc_ty_void,
				     a->base->quals | b->base->quals);
	else
		base = composite_type(a->base, b->base);
	if (!base)
		return NULL;
	r = brkcc_ty_ptr(base);
	return r;
}

static bool null_pointer_constant(struct brkcc_node *n)
{
	while (n->kind == BRKCC_ND_CAST) {
		if (n->ty->kind != BRKCC_TY_PTR || n->ty->quals ||
		    n->ty->base->kind != BRKCC_TY_VOID ||
		    n->ty->base->quals)
			return false;
		n = n->lhs;
	}
	return n->kind == BRKCC_ND_NUM && n->val == 0;
}

static struct brkcc_node *parse_cond(void)
{
	struct brkcc_node *n = parse_logor();

	if (consume("?")) {
		struct brkcc_node *c = brkcc_new_node(BRKCC_ND_COND);
		struct brkcc_node *then;
		struct brkcc_node *els;

		c->cond = to_cond(n);
		then = decay_node(parse_expr());
		expect(":");
		els = decay_node(parse_cond());
		if (then->ty->kind == BRKCC_TY_VOID ||
		    els->ty->kind == BRKCC_TY_VOID) {
			if (!brkcc_is_aggregate(then->ty))
				then = cast_node(then, brkcc_ty_void);
			if (!brkcc_is_aggregate(els->ty))
				els = cast_node(els, brkcc_ty_void);
			c->ty = brkcc_ty_void;
		} else if (brkcc_is_complex(then->ty) || brkcc_is_complex(els->ty)) {
			struct brkcc_type *cty;

			if (!brkcc_is_arith(then->ty) || !brkcc_is_arith(els->ty))
				brkcc_fatal("invalid conditional operands");
			cty = complex_common_type(then->ty, els->ty);
			then = cast_node(then, cty);
			els = cast_node(els, cty);
			c->ty = cty;
		} else if (brkcc_is_float(then->ty) || brkcc_is_float(els->ty)) {
			if (!brkcc_is_arith(then->ty) || !brkcc_is_arith(els->ty))
				brkcc_fatal("invalid conditional operands");
			c->ty = convert_arith(&then, &els);
		} else if (brkcc_is_ptr_like(then->ty) ||
			   brkcc_is_ptr_like(els->ty)) {
			bool tnull = null_pointer_constant(then);
			bool enull = null_pointer_constant(els);

			if (tnull && !enull) {
				then = cast_node(then, els->ty);
				c->ty = els->ty;
			} else if (enull && !tnull) {
				els = cast_node(els, then->ty);
				c->ty = then->ty;
			} else if (brkcc_is_ptr_like(then->ty) && brkcc_is_ptr_like(els->ty)) {
				struct brkcc_type *pt =
					composite_pointer_type(
						brkcc_decay(then->ty),
						brkcc_decay(els->ty));

				if (pt) {
					then = cast_node(then, pt);
					els = cast_node(els, pt);
					c->ty = pt;
				} else {
					els = cast_node(els, then->ty);
					c->ty = then->ty;
				}
			} else if (brkcc_is_ptr_like(then->ty)) {
				els = cast_node(els, then->ty);
				c->ty = then->ty;
			} else {
				then = cast_node(then, els->ty);
				c->ty = els->ty;
			}
		} else if (brkcc_is_aggregate(then->ty) ||
			   brkcc_is_aggregate(els->ty)) {
			if (!brkcc_is_aggregate(then->ty) ||
			    !brkcc_is_aggregate(els->ty) ||
			    then->ty->size != els->ty->size)
				brkcc_fatal("invalid conditional operands");
			c->ty = then->ty;
		} else if (then->ty->kind == BRKCC_TY_VOID &&
			   els->ty->kind == BRKCC_TY_VOID) {
			c->ty = brkcc_ty_void;
		} else if (brkcc_is_arith(then->ty) && brkcc_is_arith(els->ty)) {
			c->ty = convert_arith(&then, &els);
		} else {
			brkcc_fatal("invalid conditional operands");
		}
		c->then = then;
		c->els = els;
		return c;
	}
	return n;
}

static struct brkcc_node *parse_assign(void)
{
	struct brkcc_node *lhs = parse_cond();
	static const struct {
		const char *op;
		int kind;
	} ops[] = {
		{ "+=", BRKCC_ND_ADD },   { "-=", BRKCC_ND_SUB },	 { "*=", BRKCC_ND_MUL },
		{ "/=", BRKCC_ND_DIV },   { "%=", BRKCC_ND_MOD },	 { "&=", BRKCC_ND_BITAND },
		{ "|=", BRKCC_ND_BITOR }, { "^=", BRKCC_ND_BITXOR }, { "<<=", BRKCC_ND_SHL },
		{ ">>=", BRKCC_ND_SHR },
	};

	if (consume("="))
		return new_assign(lhs, parse_assign());
	for (size_t i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
		if (consume(ops[i].op))
			return new_opassign(lhs, parse_assign(),
					    ops[i].kind);
	}
	return lhs;
}

static struct brkcc_node *parse_expr(void)
{
	struct brkcc_node *n = parse_assign();

	while (consume(",")) {
		struct brkcc_node *c = brkcc_new_node(BRKCC_ND_COMMA);

		c->lhs = n;
		c->rhs = parse_assign();
		c->ty = c->rhs->ty;
		n = c;
	}
	return n;
}

void brkcc_parse_translation_unit(void)
{
	while (!is_kind(BRKCC_TK_EOF)) {
		struct brkcc_type *base;
		bool is_typedef;
		bool is_static;
		bool is_extern;

		if (consume(";"))
			continue;
		if (consume("_Static_assert")) {
			parse_static_assert();
			continue;
		}
		{
			struct cc_attr lead = parse_attributes();

			base = parse_declspec();
			is_typedef = declspec_typedef;
			is_static = declspec_static;
			is_extern = declspec_extern;
			if (consume(";")) {
				if (is_typedef)
					brkcc_fatal("typedef requires a name");
				continue;
			}
			if (is_typedef) {
				for (;;) {
					struct declarator d =
						parse_declarator(base, false);

					merge_leading_attrs(&d, &lead);
					if (!d.name)
						brkcc_fatal("typedef name is missing");
					add_typedef(d.name, d.ty);
					if (consume(","))
						continue;
					expect(";");
					break;
				}
				continue;
			}
			for (;;) {
				struct declarator d = parse_declarator(base, false);

				merge_leading_attrs(&d, &lead);
				if (d.ty->kind == BRKCC_TY_FUNC) {
					if (is("{") ||
					    (d.ty->old_style && !is(";") &&
					     !is(",") && is_typename())) {
						parse_function(d, is_static);
						break;
					}
					declare_function(d, is_static);
					if (consume(","))
						continue;
					expect(";");
					break;
				}
				parse_global_var(d, is_static, is_extern);
				if (consume(","))
					continue;
				expect(";");
				break;
			}
			continue;
		}
	}
}

void brkcc_reset_parser_state(void)
{
	typedefs = NULL;
	tags = NULL;
	consts = NULL;
	fn_states = NULL;
	pending_calls = NULL;
	current_fn_ret = NULL;
	tok_pos = 0;
	temp_id = 0;
	local_sym_id = 0;
}
