#include <libbrkcc.h>

struct brkcc_type *brkcc_ty_void;
struct brkcc_type *brkcc_ty_char;
struct brkcc_type *brkcc_ty_schar;
struct brkcc_type *brkcc_ty_uchar;
struct brkcc_type *brkcc_ty_short;
struct brkcc_type *brkcc_ty_ushort;
struct brkcc_type *brkcc_ty_int;
struct brkcc_type *brkcc_ty_uint;
struct brkcc_type *brkcc_ty_long;
struct brkcc_type *brkcc_ty_ulong;
struct brkcc_type *brkcc_ty_llong;
struct brkcc_type *brkcc_ty_ullong;
struct brkcc_type *brkcc_ty_bool;
struct brkcc_type *brkcc_ty_float;
struct brkcc_type *brkcc_ty_double;
struct brkcc_type *brkcc_ty_cfloat;
struct brkcc_type *brkcc_ty_cdouble;

struct brkcc_obj *brkcc_globals;
struct brkcc_sym *brkcc_syms;
struct brkcc_sym *brkcc_sym_tail;
int brkcc_unit_id;

struct brkcc_scope *brkcc_scope;
int brkcc_locals_size;

struct brkcc_type *brkcc_new_type(int kind, int size, int align, bool uns)
{
	struct brkcc_type *t = brkcc_xcalloc(1, sizeof(*t));

	t->kind = kind;
	t->size = size;
	t->align = align;
	t->is_unsigned = uns;
	t->is_complete = true;
	t->array_len = -1;
	return t;
}

struct brkcc_type *brkcc_ty_ptr(struct brkcc_type *base)
{
	struct brkcc_type *t = brkcc_new_type(BRKCC_TY_PTR, 8, 8, true);

	t->base = base;
	return t;
}

struct brkcc_type *brkcc_qualify(struct brkcc_type *ty, unsigned int quals)
{
	struct brkcc_type *copy;

	if (!quals || (ty->quals & quals) == quals)
		return ty;
	copy = brkcc_xmalloc(sizeof(*copy));
	*copy = *ty;
	copy->quals = ty->quals | quals;
	copy->unqual = ty->unqual ? ty->unqual : ty;
	return copy;
}

struct brkcc_type *brkcc_unqualify(struct brkcc_type *ty)
{
	return ty->unqual ? ty->unqual : ty;
}

struct brkcc_type *brkcc_ty_array(struct brkcc_type *base, int len)
{
	struct brkcc_type *t = brkcc_new_type(BRKCC_TY_ARRAY, 0, base->align, false);

	t->base = base;
	t->array_len = len;
	if (len >= 0)
		t->size = base->size * len;
	return t;
}

struct brkcc_type *brkcc_ty_vla(struct brkcc_type *base,
				struct brkcc_node *len)
{
	struct brkcc_type *t = brkcc_new_type(BRKCC_TY_ARRAY, 0, base->align,
					     false);

	t->base = base;
	t->array_len = -2;
	t->is_vla = true;
	t->vla_len = len;
	return t;
}

struct brkcc_type *brkcc_ty_func(struct brkcc_type *ret, struct brkcc_param *params, int n,
		     bool variadic)
{
	struct brkcc_type *t = brkcc_new_type(BRKCC_TY_FUNC, 8, 8, false);

	t->base = ret;
	t->params = params;
	t->nparams = n;
	t->variadic = variadic;
	return t;
}

struct brkcc_type *brkcc_new_aggregate_type(int kind, const char *tag)
{
	struct brkcc_type *t = brkcc_new_type(kind, 0, 1, false);

	t->is_complete = false;
	t->tag = tag ? brkcc_xstrdup(tag) : NULL;
	return t;
}

void brkcc_init_types(void)
{
	brkcc_ty_void = brkcc_new_type(BRKCC_TY_VOID, 1, 1, false);
	brkcc_ty_char = brkcc_new_type(BRKCC_TY_CHAR, 1, 1, true);
	brkcc_ty_char->is_plain_char = true;
	brkcc_ty_schar = brkcc_new_type(BRKCC_TY_CHAR, 1, 1, false);
	brkcc_ty_uchar = brkcc_new_type(BRKCC_TY_CHAR, 1, 1, true);
	brkcc_ty_short = brkcc_new_type(BRKCC_TY_SHORT, 2, 2, false);
	brkcc_ty_ushort = brkcc_new_type(BRKCC_TY_SHORT, 2, 2, true);
	brkcc_ty_int = brkcc_new_type(BRKCC_TY_INT, 4, 4, false);
	brkcc_ty_uint = brkcc_new_type(BRKCC_TY_INT, 4, 4, true);
	brkcc_ty_long = brkcc_new_type(BRKCC_TY_LONG, 8, 8, false);
	brkcc_ty_ulong = brkcc_new_type(BRKCC_TY_LONG, 8, 8, true);
	brkcc_ty_llong = brkcc_new_type(BRKCC_TY_LONG, 8, 8, false);
	brkcc_ty_llong->is_long_long = true;
	brkcc_ty_ullong = brkcc_new_type(BRKCC_TY_LONG, 8, 8, true);
	brkcc_ty_ullong->is_long_long = true;
	brkcc_ty_bool = brkcc_new_type(BRKCC_TY_BOOL, 1, 1, true);
	brkcc_ty_float = brkcc_new_type(BRKCC_TY_FLOAT, 4, 4, false);
	brkcc_ty_double = brkcc_new_type(BRKCC_TY_DOUBLE, 8, 8, false);
	brkcc_ty_cfloat = brkcc_ty_complex(brkcc_ty_float);
	brkcc_ty_cdouble = brkcc_ty_complex(brkcc_ty_double);
}

struct brkcc_type *brkcc_ty_complex(struct brkcc_type *base)
{
	struct brkcc_type *t;

	if (base == brkcc_ty_float && brkcc_ty_cfloat)
		return brkcc_ty_cfloat;
	if (base == brkcc_ty_double && brkcc_ty_cdouble)
		return brkcc_ty_cdouble;
	t = brkcc_new_type(BRKCC_TY_STRUCT, base->size * 2, base->align, false);
	t->is_complete = true;
	t->is_complex = true;
	t->base = base;
	t->nmembers = 2;
	t->members = brkcc_xcalloc(2, sizeof(*t->members));
	t->members[0].name = brkcc_xstrdup("re");
	t->members[0].ty = base;
	t->members[0].offset = 0;
	t->members[1].name = brkcc_xstrdup("im");
	t->members[1].ty = base;
	t->members[1].offset = base->size;
	return t;
}

bool brkcc_is_integer(struct brkcc_type *t)
{
	return t->kind == BRKCC_TY_CHAR || t->kind == BRKCC_TY_SHORT ||
	       t->kind == BRKCC_TY_INT || t->kind == BRKCC_TY_LONG ||
	       t->kind == BRKCC_TY_BOOL;
}

bool brkcc_is_float(struct brkcc_type *t)
{
	return t->kind == BRKCC_TY_FLOAT || t->kind == BRKCC_TY_DOUBLE;
}

bool brkcc_is_complex(struct brkcc_type *t)
{
	return t->is_complex;
}

bool brkcc_is_arith(struct brkcc_type *t)
{
	return brkcc_is_integer(t) || brkcc_is_float(t) ||
	       brkcc_is_complex(t);
}

bool brkcc_is_ptr_like(struct brkcc_type *t)
{
	return t->kind == BRKCC_TY_PTR || t->kind == BRKCC_TY_ARRAY;
}

bool brkcc_is_aggregate(struct brkcc_type *t)
{
	return t->kind == BRKCC_TY_STRUCT || t->kind == BRKCC_TY_UNION;
}

bool brkcc_is_scalar(struct brkcc_type *t)
{
	return brkcc_is_integer(t) || brkcc_is_float(t) ||
	       brkcc_is_complex(t) || t->kind == BRKCC_TY_PTR;
}

struct brkcc_type *brkcc_decay(struct brkcc_type *t)
{
	if (t->kind == BRKCC_TY_ARRAY)
		return brkcc_ty_ptr(t->base);
	if (t->kind == BRKCC_TY_FUNC)
		return brkcc_ty_ptr(t);
	return t;
}

struct brkcc_node *brkcc_new_node(int kind)
{
	struct brkcc_node *n = brkcc_xcalloc(1, sizeof(*n));

	n->kind = kind;
	return n;
}

struct brkcc_node *brkcc_new_num(long val)
{
	struct brkcc_node *n = brkcc_new_node(BRKCC_ND_NUM);

	n->val = val;
	n->ty = (val >= -2147483648L && val <= 2147483647L) ? brkcc_ty_int : brkcc_ty_long;
	return n;
}

struct brkcc_node *brkcc_new_num_type(long val, struct brkcc_type *ty)
{
	struct brkcc_node *n = brkcc_new_node(BRKCC_ND_NUM);

	n->val = val;
	n->ty = ty;
	return n;
}

struct brkcc_node *brkcc_new_float(double val, struct brkcc_type *ty)
{
	struct brkcc_node *n = brkcc_new_node(BRKCC_ND_FLOAT);

	n->fval = val;
	n->ty = ty;
	return n;
}

const char *brkcc_section_name(int sec)
{
	switch (sec) {
	case BRKCC_SEC_TEXT:
		return ".text";
	case BRKCC_SEC_RODATA:
		return ".rodata";
	case BRKCC_SEC_DATA:
		return ".data";
	case BRKCC_SEC_BSS:
		return ".bss";
	case BRKCC_SEC_INIT_ARRAY:
		return ".init_array";
	case BRKCC_SEC_FINI_ARRAY:
		return ".fini_array";
	case BRKCC_SEC_TDATA:
		return ".tdata";
	case BRKCC_SEC_TBSS:
		return ".tbss";
	default:
		brkcc_fatal("internal error: bad section %d", sec);
		return "";
	}
}

bool brkcc_section_is_tls(int sec)
{
	return sec == BRKCC_SEC_TDATA || sec == BRKCC_SEC_TBSS;
}

bool brkcc_section_is_nobits(int sec)
{
	return sec == BRKCC_SEC_BSS || sec == BRKCC_SEC_TBSS;
}

unsigned char *brkcc_unit_section(struct brkcc_unit *u, int sec, int *len)
{
	if (!u)
		brkcc_fatal("internal error: missing unit for section");
	switch (sec) {
	case BRKCC_SEC_TEXT:
		*len = u->code_len;
		return u->code;
	case BRKCC_SEC_RODATA:
		*len = u->rodata_len;
		return u->rodata;
	case BRKCC_SEC_DATA:
		*len = u->data_len;
		return u->data;
	case BRKCC_SEC_BSS:
		*len = u->bss_len;
		return NULL;
	case BRKCC_SEC_INIT_ARRAY:
		*len = u->init_array_len;
		return u->init_array;
	case BRKCC_SEC_FINI_ARRAY:
		*len = u->fini_array_len;
		return u->fini_array;
	case BRKCC_SEC_TDATA:
		*len = u->tdata_len;
		return u->tdata;
	case BRKCC_SEC_TBSS:
		*len = u->tbss_len;
		return NULL;
	default:
		brkcc_fatal("internal error: bad section %d", sec);
		return NULL;
	}
}

struct brkcc_sym *brkcc_new_sym(const char *name, int sec, int size, int align)
{
	struct brkcc_sym *s = brkcc_xcalloc(1, sizeof(*s));

	s->name = brkcc_xstrdup(name);
	s->sec = sec;
	s->size = size;
	s->align = align ? align : 1;
	s->is_tls = brkcc_section_is_tls(sec);
	if (brkcc_sym_tail)
		brkcc_sym_tail->next = s;
	else
		brkcc_syms = s;
	brkcc_sym_tail = s;
	return s;
}

struct brkcc_sym *brkcc_label_sym(const char *fn, const char *label,
				  bool create)
{
	size_t n = strlen(fn ? fn : "") + strlen(label) + 24;
	char *name = brkcc_xmalloc(n);
	struct brkcc_sym *s;

	snprintf(name, n, ".Lclabel.%s.%s", fn ? fn : "", label);
	for (s = brkcc_syms; s; s = s->next) {
		if (!strcmp(s->name, name)) {
			free(name);
			return s;
		}
	}
	if (!create) {
		free(name);
		return NULL;
	}
	s = brkcc_new_sym(name, BRKCC_SEC_TEXT, 0, 4);
	free(name);
	s->is_static = true;
	s->is_label = true;
	return s;
}

void brkcc_make_local_sym(struct brkcc_sym *s)
{
	char *p;
	size_t n;

	if (s->is_static)
		return;
	s->is_static = true;
	n = strlen(s->name) + 40;
	p = brkcc_xmalloc(n);
	snprintf(p, n, "%s.__u%d", s->name, brkcc_unit_id);
	free(s->name);
	s->name = p;
}

struct brkcc_obj *brkcc_find_global(const char *name)
{
	struct brkcc_obj *o;

	for (o = brkcc_globals; o; o = o->next) {
		if (!strcmp(o->name, name))
			return o;
	}
	return NULL;
}

struct brkcc_obj *brkcc_new_global(const char *name, struct brkcc_type *ty)
{
	struct brkcc_obj *o = brkcc_xcalloc(1, sizeof(*o));

	o->name = brkcc_xstrdup(name);
	o->ty = ty;
	o->next = brkcc_globals;
	brkcc_globals = o;
	return o;
}

void brkcc_enter_scope(void)
{
	struct brkcc_scope *s = brkcc_xcalloc(1, sizeof(*s));

	s->parent = brkcc_scope;
	brkcc_scope = s;
}

void brkcc_leave_scope(void)
{
	if (brkcc_scope)
		brkcc_scope = brkcc_scope->parent;
}

struct brkcc_obj *brkcc_find_local(const char *name)
{
	struct brkcc_scope *s;

	for (s = brkcc_scope; s; s = s->parent) {
		struct brkcc_obj *o;

		for (o = s->vars; o; o = o->next) {
			if (!strcmp(o->name, name))
				return o;
		}
	}
	return NULL;
}

void brkcc_register_local_obj(struct brkcc_obj *o)
{
	struct brkcc_type *ty = o->ty;

	if (ty->size <= 0 &&
	    !(ty->kind == BRKCC_TY_ARRAY && ty->array_len >= 0) &&
	    !(brkcc_is_aggregate(ty) && ty->is_complete))
		brkcc_fatal("incomplete type for local '%s'",
			    o->name ? o->name : "<local>");
	o->is_local = true;
	{
		int align = ty->align;
		int alloc;

		if (ty->attr_align > align)
			align = ty->attr_align;
		if (align < 8)
			align = 8;
		if (align > 16)
			brkcc_fatal("automatic alignment %d is not supported", align);
		alloc = ty->size > 8 ? brkcc_align_to(ty->size, 8) : 8;
		brkcc_locals_size = brkcc_align_to(brkcc_locals_size + alloc,
						   align);
		o->offset = brkcc_locals_size;
	}
	o->next = brkcc_scope->vars;
	brkcc_scope->vars = o;
}

struct brkcc_obj *brkcc_new_local(const char *name, struct brkcc_type *ty, bool is_param,
		      int param_index)
{
	struct brkcc_obj *o = brkcc_xcalloc(1, sizeof(*o));

	o->name = brkcc_xstrdup(name);
	o->ty = ty;
	o->is_param = is_param;
	o->param_index = param_index;
	brkcc_register_local_obj(o);
	return o;
}

struct brkcc_node *brkcc_new_var_node(struct brkcc_obj *var)
{
	struct brkcc_node *n = brkcc_new_node(BRKCC_ND_VAR);

	n->var = var;
	n->ty = var->ty;
	return n;
}
