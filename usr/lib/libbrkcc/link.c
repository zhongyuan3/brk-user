#include <libbrkcc.h>

#include <limits.h>

/* ------------------------------------------------------------------ */
/* ELF writer                                                          */
/* ------------------------------------------------------------------ */

#define USER_BASE 0x10000UL
#define TEXT_FILE_OFF 0x1000
#define EM_RISCV 243
#define EF_RISCV_FLOAT_ABI_DOUBLE 4
#define LINK_MAX_ALIGN 4096
#define LINK_MAX_SECTION 0x40000000

#define STB_LOCAL 0
#define STB_GLOBAL 1
#define STB_WEAK 2
#define STT_NOTYPE 0
#define STT_OBJECT 1
#define STT_FUNC 2
#define STT_TLS 6

#define SHT_PROGBITS 1
#define SHT_SYMTAB 2
#define SHT_STRTAB 3
#define SHT_RELA 4
#define SHT_HASH 5
#define SHT_DYNAMIC 6
#define SHT_NOBITS 8
#define SHT_DYNSYM 11
#define SHT_INIT_ARRAY 14
#define SHT_FINI_ARRAY 15
#define SHF_WRITE 0x1
#define SHF_ALLOC 0x2
#define SHF_EXECINSTR 0x4
#define SHF_TLS 0x400
#define DYNAMIC_SECTION_COUNT 19

static void put16(unsigned char *p, unsigned int v)
{
	p[0] = (unsigned char)(v & 0xff);
	p[1] = (unsigned char)((v >> 8) & 0xff);
}

static void put32(unsigned char *p, unsigned long v)
{
	p[0] = (unsigned char)(v & 0xff);
	p[1] = (unsigned char)((v >> 8) & 0xff);
	p[2] = (unsigned char)((v >> 16) & 0xff);
	p[3] = (unsigned char)((v >> 24) & 0xff);
}

static void put64(unsigned char *p, unsigned long v)
{
	int i;

	for (i = 0; i < 8; i++)
		p[i] = (unsigned char)((v >> (i * 8)) & 0xff);
}

struct link_sym {
	char *name;
	struct brkcc_sym *sym;
	struct link_sym *next;
};

static struct link_sym *link_syms;
static unsigned long got_base;
static int got_count;
static unsigned long out_sec_addr[BRKCC_SEC_COUNT];
static bool pie_mode;
static unsigned long link_image_base;
static bool link_pie_mode;
static bool shared_mode;
static const char *dynamic_interp;
static const char *dynamic_soname;
static char *dynamic_rpath;
static bool link_dynamic_mode;
static bool link_symbolic;

static char **needed_names;
static int nneeded_names;

static void add_needed_name(const char *name)
{
	int i;

	for (i = 0; i < nneeded_names; i++) {
		if (!strcmp(needed_names[i], name))
			return;
	}
	needed_names = brkcc_xrealloc(needed_names,
				       (size_t)(nneeded_names + 1) *
					       sizeof(*needed_names));
	needed_names[nneeded_names++] = brkcc_xstrdup(name);
}

struct pie_reloc {
	unsigned long offset;
	unsigned long addend;
};

static struct pie_reloc *pie_relocs;
static int npie_relocs;
static int pie_reloc_cap;

void brkcc_set_pie_mode(bool pie)
{
	pie_mode = pie;
}

void brkcc_ld_set_shared(bool shared)
{
	shared_mode = shared;
}

void brkcc_ld_set_dynamic_interp(const char *path)
{
	dynamic_interp = path;
}

void brkcc_ld_set_soname(const char *name)
{
	dynamic_soname = name;
}

void brkcc_ld_set_rpath(const char *path)
{
	char *joined;
	size_t len;

	if (!dynamic_rpath) {
		dynamic_rpath = brkcc_xstrdup(path);
		return;
	}
	len = strlen(dynamic_rpath) + strlen(path) + 2;
	joined = brkcc_xmalloc(len);
	snprintf(joined, len, "%s:%s", dynamic_rpath, path);
	free(dynamic_rpath);
	dynamic_rpath = joined;
}

void brkcc_ld_set_symbolic(bool symbolic)
{
	link_symbolic = symbolic;
}

static void add_pie_reloc(unsigned long offset, unsigned long addend)
{
	if (npie_relocs >= pie_reloc_cap)
		brkcc_fatal("internal error: too many dynamic relocations");
	pie_relocs[npie_relocs].offset = offset;
	pie_relocs[npie_relocs].addend = addend;
	npie_relocs++;
}

static unsigned long unit_sec_base(struct brkcc_unit *u, int sec)
{
	switch (sec) {
	case BRKCC_SEC_TEXT:
		return u->text_base;
	case BRKCC_SEC_RODATA:
		return u->rodata_base;
	case BRKCC_SEC_DATA:
		return u->data_base;
	case BRKCC_SEC_BSS:
		return u->bss_base;
	case BRKCC_SEC_INIT_ARRAY:
		return u->init_array_base;
	case BRKCC_SEC_FINI_ARRAY:
		return u->fini_array_base;
	case BRKCC_SEC_TDATA:
		return u->tdata_base;
	case BRKCC_SEC_TBSS:
		return u->tbss_base;
	default:
		brkcc_fatal("internal error: bad section %d", sec);
		return 0;
	}
}

static int count_abs_data_relocs(void)
{
	struct brkcc_unit *u;
	int n = 0;

	for (u = brkcc_units; u; u = u->next) {
		struct brkcc_sym *s;
		struct brkcc_data_reloc *dr;

		for (s = u->syms; s; s = s->next) {
			if (!s->defined)
				continue;
			for (dr = s->drel; dr; dr = dr->next)
				if (dr->kind == BRKCC_DR_ABS)
					n++;
		}
		for (dr = u->data_relocs; dr; dr = dr->next)
			if (dr->kind == BRKCC_DR_ABS)
				n++;
	}
	return n;
}

static int unit_sec_len(struct brkcc_unit *u, int sec)
{
	int len;

	(void)brkcc_unit_section(u, sec, &len);
	return len;
}

static void set_unit_sec_base(struct brkcc_unit *u, int sec, unsigned long base)
{
	switch (sec) {
	case BRKCC_SEC_TEXT:
		u->text_base = base;
		break;
	case BRKCC_SEC_RODATA:
		u->rodata_base = base;
		break;
	case BRKCC_SEC_DATA:
		u->data_base = base;
		break;
	case BRKCC_SEC_BSS:
		u->bss_base = base;
		break;
	case BRKCC_SEC_INIT_ARRAY:
		u->init_array_base = base;
		break;
	case BRKCC_SEC_FINI_ARRAY:
		u->fini_array_base = base;
		break;
	case BRKCC_SEC_TDATA:
		u->tdata_base = base;
		break;
	case BRKCC_SEC_TBSS:
		u->tbss_base = base;
		break;
	default:
		brkcc_fatal("internal error: bad section %d", sec);
	}
}

static struct link_sym *link_find(const char *name)
{
	struct link_sym *l;

	for (l = link_syms; l; l = l->next) {
		if (!strcmp(l->name, name))
			return l;
	}
	return NULL;
}

static void link_define(struct brkcc_sym *s)
{
	struct link_sym *l;

	if (!s->defined || s->is_static)
		return;
	l = link_find(s->name);
	if (l) {
		/*
		 * A strong definition supersedes a weak one.  The first of
		 * several weak definitions wins, as with GNU ld; archive
		 * members such as close.o and __stdio_close.o both provide
		 * a weak __aio_close.
		 */
		if (s->is_weak)
			return;
		if (l->sym->is_weak) {
			l->sym = s;
			return;
		}
		brkcc_fatal("duplicate symbol '%s'", s->name);
	}
	l = brkcc_xcalloc(1, sizeof(*l));
	l->name = brkcc_xstrdup(s->name);
	l->sym = s;
	l->next = link_syms;
	link_syms = l;
}

static unsigned long resolve_sym(struct brkcc_sym *s)
{
	struct link_sym *l;

	if (s->defined && s->is_weak) {
		l = link_find(s->name);
		if (l && l->sym != s)
			return l->sym->addr;
	}
	if (s->defined)
		return s->addr;
	if (s->is_static)
		brkcc_fatal("undefined static symbol '%s'", s->name);
	l = link_find(s->name);
	if (!l) {
		/* ELF weak references resolve to zero at static link time. */
		if (s->is_weak)
			return 0;
		brkcc_fatal("undefined symbol '%s'", s->name);
	}
	return l->sym->addr;
}

static bool weak_undefined(struct brkcc_sym *s)
{
	return s && !s->defined && s->is_weak;
}

static unsigned long add_addend(unsigned long addr, long addend,
				const char *what, const char *name)
{
	unsigned long mag;

	if (addend < 0) {
		mag = (unsigned long)(-(addend + 1)) + 1;
		if (mag > addr)
			brkcc_fatal("%s relocation underflow for '%s'", what, name);
		return addr - mag;
	}
	mag = (unsigned long)addend;
	if (mag > (unsigned long)-1 - addr)
		brkcc_fatal("%s relocation overflow for '%s'", what, name);
	return addr + mag;
}

static void put_ins(unsigned char *buf, int pos, unsigned int ins)
{
	buf[pos + 0] = (unsigned char)(ins & 0xff);
	buf[pos + 1] = (unsigned char)((ins >> 8) & 0xff);
	buf[pos + 2] = (unsigned char)((ins >> 16) & 0xff);
	buf[pos + 3] = (unsigned char)((ins >> 24) & 0xff);
}

static int sym_alignment(struct brkcc_sym *s)
{
	if (s->align <= 0 || s->align > LINK_MAX_ALIGN)
		brkcc_fatal("internal error: bad alignment for symbol '%s'", s->name);
	if (s->align & (s->align - 1))
		brkcc_fatal("internal error: non-power-of-two alignment for symbol '%s'",
		      s->name);
	return s->align;
}

static int align_off(int off, int a, const char *what)
{
	int pad;

	if (off < 0)
		brkcc_fatal("internal error: negative %s offset", what);
	pad = (a - off % a) % a;
	if (pad > INT_MAX - off)
		brkcc_fatal("internal error: %s section too large", what);
	return off + pad;
}

static void layout_symbol_section(struct brkcc_unit *u, int sec)
{
	struct brkcc_sym *s;
	int off = 0;

	for (s = u->syms; s; s = s->next) {
		if (!s->defined || s->alias_name || s->sec != sec)
			continue;
		if (s->size < 0)
			brkcc_fatal("internal error: bad extent for symbol '%s'",
				    s->name);
		off = align_off(off, sym_alignment(s), "data");
		s->offset = off;
		if (s->size > LINK_MAX_SECTION - off)
			brkcc_fatal("%s section too large", brkcc_section_name(sec));
		off += s->size;
	}
	switch (sec) {
	case BRKCC_SEC_RODATA:
		u->rodata_len = off;
		break;
	case BRKCC_SEC_DATA:
		u->data_len = off;
		break;
	case BRKCC_SEC_BSS:
		u->bss_len = off;
		break;
	case BRKCC_SEC_INIT_ARRAY:
		u->init_array_len = off;
		break;
	case BRKCC_SEC_FINI_ARRAY:
		u->fini_array_len = off;
		break;
	case BRKCC_SEC_TDATA:
		u->tdata_len = off;
		break;
	case BRKCC_SEC_TBSS:
		u->tbss_len = off;
		break;
	default:
		brkcc_fatal("internal error: bad data section %d", sec);
	}
}

static void build_symbol_section(struct brkcc_unit *u, int sec,
				 unsigned char **out)
{
	struct brkcc_buf b;
	struct brkcc_sym *s;

	if (brkcc_section_is_nobits(sec)) {
		*out = NULL;
		return;
	}
	brkcc_buf_init(&b);
	for (s = u->syms; s; s = s->next) {
		if (!s->defined || s->alias_name || s->sec != sec)
			continue;
		brkcc_buf_align(&b, s->align);
		if (s->init && s->size > 0) {
			brkcc_buf_grow(&b, s->size);
			memcpy(b.data + b.len, s->init, (size_t)s->size);
			b.len += s->size;
		} else {
			brkcc_buf_pad(&b, s->size);
		}
	}
	*out = b.data;
}

static struct brkcc_sym *find_unit_sym(const char *name)
{
	struct brkcc_sym *s;

	for (s = brkcc_syms; s; s = s->next) {
		if (!strcmp(s->name, name))
			return s;
	}
	return NULL;
}

void brkcc_finalize_unit(void)
{
	/*
	 * The back end records instructions in a structured list and keeps the
	 * byte buffer synchronized for compatibility.  Encode the final records
	 * here, after all fixups have been applied, so the unit always carries
	 * the authoritative text bytes.
	 */
	brkcc_asm_finalize();
	struct brkcc_unit *u = brkcc_xcalloc(1, sizeof(*u));
	struct brkcc_sym *s;
	int sec;

	if (brkcc_code.len < 0 || brkcc_code.len > LINK_MAX_SECTION)
		brkcc_fatal("text section too large");
	u->code_len = brkcc_code.len;
	u->code = brkcc_xmalloc((size_t)(brkcc_code.len > 0 ? brkcc_code.len : 1));
	if (brkcc_code.len > 0)
		memcpy(u->code, brkcc_code.data, (size_t)brkcc_code.len);
	u->syms = brkcc_syms;
	u->relocs = brkcc_relocs;

	for (s = brkcc_syms; s; s = s->next) {
		if (s->sec < BRKCC_SEC_TEXT || s->sec >= BRKCC_SEC_COUNT)
			brkcc_fatal("internal error: bad section for symbol '%s'",
				    s->name);
		if (!s->defined)
			continue;
		if (s->size < 0 || s->offset < 0)
			brkcc_fatal("internal error: bad extent for symbol '%s'",
				    s->name);
		if (s->sec == BRKCC_SEC_TEXT &&
		    (s->offset > u->code_len || (s->offset % 4)))
			brkcc_fatal("internal error: text symbol '%s' outside text section",
				    s->name);
	}

	for (sec = BRKCC_SEC_RODATA; sec < BRKCC_SEC_COUNT; sec++) {
		unsigned char *buf = NULL;

		layout_symbol_section(u, sec);
		build_symbol_section(u, sec, &buf);
		switch (sec) {
		case BRKCC_SEC_RODATA:
			u->rodata = buf;
			break;
		case BRKCC_SEC_DATA:
			u->data = buf;
			break;
		case BRKCC_SEC_INIT_ARRAY:
			u->init_array = buf;
			break;
		case BRKCC_SEC_FINI_ARRAY:
			u->fini_array = buf;
			break;
		case BRKCC_SEC_TDATA:
			u->tdata = buf;
			break;
		default:
			break;
		}
	}

	for (s = u->syms; s; s = s->next) {
		struct brkcc_sym *target;

		if (!s->alias_name)
			continue;
		target = find_unit_sym(s->alias_name);
		if (!target || target == s)
			brkcc_fatal("alias target '%s' is not defined in this unit",
				    s->alias_name);
		if (!target->defined || target->alias_name)
			brkcc_fatal("alias target '%s' is not a direct definition",
				    s->alias_name);
		s->sec = target->sec;
		s->offset = target->offset;
		s->size = target->size;
		s->align = target->align;
		s->is_tls = target->is_tls;
		s->defined = true;
	}

	if (brkcc_unit_tail)
		brkcc_unit_tail->next = u;
	else
		brkcc_units = u;
	brkcc_unit_tail = u;
}

static unsigned int get_u32(const unsigned char *p)
{
	return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
	       ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static unsigned int get_u16(const unsigned char *p)
{
	return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

static unsigned long get_bytes(const unsigned char *p, int size)
{
	unsigned long v = 0;
	int i;

	for (i = 0; i < size; i++)
		v |= (unsigned long)p[i] << (i * 8);
	return v;
}

static void put_bytes(unsigned char *p, unsigned long v, int size)
{
	int i;

	for (i = 0; i < size; i++)
		p[i] = (unsigned char)((v >> (i * 8)) & 0xff);
}

static void put_half(unsigned char *buf, int pos, unsigned int ins)
{
	buf[pos + 0] = (unsigned char)(ins & 0xff);
	buf[pos + 1] = (unsigned char)((ins >> 8) & 0xff);
}

static unsigned long hi20_value(long long diff, const char *name)
{
	long long hi = (diff + 0x800) >> 12;

	if (hi < -(1LL << 19) || hi > (1LL << 19) - 1)
		brkcc_fatal("relocation target out of range for '%s'", name);
	return (unsigned long)hi & 0xfffffUL;
}

static long lo12_value(long long diff)
{
	long lo = (long)(diff & 0xfff);

	if (lo & 0x800)
		lo -= 0x1000;
	return lo;
}

static unsigned int rvc_cb(unsigned int old, long off, const char *name)
{
	unsigned int imm;

	if ((old & 0x3) != 1 || ((old >> 13) & 7) < 6 ||
	    ((old >> 13) & 7) > 7)
		brkcc_fatal("invalid RVC branch instruction for '%s'", name);
	if (off < -256 || off > 254 || (off & 1))
		brkcc_fatal("RVC branch out of range for '%s'", name);
	imm = (unsigned int)off;
	old &= ~(0x1c00u | 0x007cu);
	old |= (((imm >> 8) & 1) << 12);
	old |= (((imm >> 3) & 3) << 10);
	old |= (((imm >> 6) & 3) << 5);
	old |= (((imm >> 1) & 3) << 3);
	old |= (((imm >> 5) & 1) << 2);
	return old;
}

static unsigned int rvc_cj(unsigned int old, long off, const char *name)
{
	unsigned int imm;

	if ((old & 0x3) != 1 || ((old >> 13) & 7) != 5)
		brkcc_fatal("invalid RVC jump instruction for '%s'", name);
	if (off < -2048 || off > 2046 || (off & 1))
		brkcc_fatal("RVC jump out of range for '%s'", name);
	imm = (unsigned int)off;
	old &= ~0x1ffcu;
	old |= (((imm >> 11) & 1) << 12);
	old |= (((imm >> 4) & 1) << 11);
	old |= (((imm >> 8) & 3) << 9);
	old |= (((imm >> 10) & 1) << 8);
	old |= (((imm >> 6) & 1) << 7);
	old |= (((imm >> 7) & 1) << 6);
	old |= (((imm >> 1) & 7) << 3);
	old |= (((imm >> 5) & 1) << 2);
	return old;
}

static struct brkcc_reloc *find_pcrel_hi(struct brkcc_unit *u, struct brkcc_reloc *lo)
{
	struct brkcc_reloc *r;

	for (r = u->relocs; r; r = r->next) {
		if ((r->kind == BRKCC_R_PCREL_HI20 ||
		     r->kind == BRKCC_R_GOT_HI20 ||
		     r->kind == BRKCC_R_TLS_GD_HI20 ||
		     r->kind == BRKCC_R_TLS_IE_HI20) &&
		    r->pos == lo->sym->offset)
			return r;
	}
	return NULL;
}

static struct brkcc_sym *dynamic_lookup_def(struct brkcc_sym *s);
static bool symbol_preemptible(struct brkcc_sym *s);
static bool dynamic_plt_lookup(const char *name, unsigned long *addr);

static void patch_one_text_reloc(struct brkcc_unit *u, struct brkcc_reloc *r,
				 unsigned long text_section_base)
{
	unsigned long target;
	unsigned long pos_abs;
	unsigned long data;
	unsigned int old;
	long long diff;
	long lo;

	pos_abs = text_section_base + u->text_base +
		  (unsigned long)r->pos;

	if (r->kind == BRKCC_R_RVC_BRANCH || r->kind == BRKCC_R_RVC_JUMP) {
		target = add_addend(resolve_sym(r->sym), r->addend, "text",
				    r->sym->name);
		diff = (long long)target - (long long)pos_abs;
		if (r->kind == BRKCC_R_RVC_BRANCH)
			put_half(u->code, r->pos,
				 rvc_cb(get_u16(u->code + r->pos),
					(long)diff, r->sym->name));
		else
			put_half(u->code, r->pos,
				 rvc_cj(get_u16(u->code + r->pos),
					(long)diff, r->sym->name));
		return;
	}

	old = get_u32(u->code + r->pos);

	switch (r->kind) {
	case BRKCC_R_TPREL_ADD:
		/* The add of tp is already encoded; this is a marker. */
		return;
	case BRKCC_R_GOT_HI20:
	case BRKCC_R_TLS_IE_HI20:
		target = got_base + (unsigned long)r->got_index * 8;
		diff = (long long)target - (long long)pos_abs;
		data = hi20_value(diff, r->sym->name);
		put_ins(u->code, r->pos,
			(old & 0xfff) | ((unsigned int)data << 12));
		return;
	case BRKCC_R_TLS_GD_HI20:
		if (!link_dynamic_mode)
			brkcc_fatal("general-dynamic TLS for '%s' requires a dynamic link",
				    r->sym->name);
		target = got_base +
			 ((unsigned long)got_count + 2 *
			  (unsigned long)r->tls_gd_index) * 8;
		diff = (long long)target - (long long)pos_abs;
		data = hi20_value(diff, r->sym->name);
		put_ins(u->code, r->pos,
			(old & 0xfff) | ((unsigned int)data << 12));
		return;
	case BRKCC_R_HI20:
		if (link_dynamic_mode)
			brkcc_fatal("non-PIC text relocation to '%s' in a shared/dynamic object; recompile with -fpic",
				    r->sym->name);
		if (link_pie_mode)
			brkcc_fatal("non-PIC text relocation to '%s' in a PIE; recompile with -fpic",
				    r->sym->name);
		target = add_addend(resolve_sym(r->sym), r->addend, "text",
				    r->sym->name);
		data = hi20_value((long long)target, r->sym->name);
		put_ins(u->code, r->pos,
			(old & 0xfff) | ((unsigned int)data << 12));
		return;
	case BRKCC_R_PCREL_HI20:
		target = add_addend(resolve_sym(r->sym), r->addend, "text",
				    r->sym->name);
		diff = (long long)target - (long long)pos_abs;
		data = hi20_value(diff, r->sym->name);
		put_ins(u->code, r->pos,
			(old & 0xfff) | ((unsigned int)data << 12));
		return;
	case BRKCC_R_LO12I:
		if (link_dynamic_mode)
			brkcc_fatal("non-PIC text relocation to '%s' in a shared/dynamic object; recompile with -fpic",
				    r->sym->name);
		if (link_pie_mode)
			brkcc_fatal("non-PIC text relocation to '%s' in a PIE; recompile with -fpic",
				    r->sym->name);
		target = add_addend(resolve_sym(r->sym), r->addend, "text",
				    r->sym->name);
		lo = lo12_value((long long)target);
		put_ins(u->code, r->pos,
			(old & 0x000fffffUL) |
				(((unsigned long)lo & 0xfff) << 20));
		return;
	case BRKCC_R_LO12S:
		if (link_dynamic_mode)
			brkcc_fatal("non-PIC text relocation to '%s' in a shared/dynamic object; recompile with -fpic",
				    r->sym->name);
		if (link_pie_mode)
			brkcc_fatal("non-PIC text relocation to '%s' in a PIE; recompile with -fpic",
				    r->sym->name);
		target = add_addend(resolve_sym(r->sym), r->addend, "text",
				    r->sym->name);
		lo = lo12_value((long long)target);
		old &= ~((0x7fu << 25) | (0x1fu << 7));
		old |= (((unsigned long)lo >> 5) & 0x7f) << 25;
		old |= ((unsigned long)lo & 0x1f) << 7;
		put_ins(u->code, r->pos, old);
		return;
	case BRKCC_R_PCREL_LO12I: {
		struct brkcc_reloc *hi = find_pcrel_hi(u, r);

		if (!hi)
			brkcc_fatal("missing PCREL_HI20 pair for '%s'",
			      r->sym->name);
		if (hi->kind == BRKCC_R_GOT_HI20 ||
		    hi->kind == BRKCC_R_TLS_IE_HI20)
			target = got_base + (unsigned long)hi->got_index * 8;
		else if (hi->kind == BRKCC_R_TLS_GD_HI20)
			target = got_base +
				 ((unsigned long)got_count + 2 *
				  (unsigned long)hi->tls_gd_index) * 8;
		else
			target = add_addend(resolve_sym(hi->sym), hi->addend,
					    "text", hi->sym->name);
		{
			unsigned long hi_pos = text_section_base +
					       u->text_base +
					       (unsigned long)hi->pos;
			long long value = (long long)target -
					  (long long)hi_pos;

			lo = lo12_value(value);
		}
		put_ins(u->code, r->pos,
			(old & 0x000fffffUL) |
				(((unsigned long)lo & 0xfff) << 20));
		return;
	}
	case BRKCC_R_PCREL_LO12S: {
		struct brkcc_reloc *hi = find_pcrel_hi(u, r);

		if (!hi)
			brkcc_fatal("missing PCREL_HI20 pair for '%s'",
			      r->sym->name);
		if (hi->kind == BRKCC_R_GOT_HI20 ||
		    hi->kind == BRKCC_R_TLS_IE_HI20)
			target = got_base + (unsigned long)hi->got_index * 8;
		else if (hi->kind == BRKCC_R_TLS_GD_HI20)
			target = got_base +
				 ((unsigned long)got_count + 2 *
				  (unsigned long)hi->tls_gd_index) * 8;
		else
			target = add_addend(resolve_sym(hi->sym), hi->addend,
					    "text", hi->sym->name);
		{
			unsigned long hi_pos = text_section_base +
					       u->text_base +
					       (unsigned long)hi->pos;
			long long value = (long long)target -
					  (long long)hi_pos;

			lo = lo12_value(value);
		}
		old &= ~((0x7fu << 25) | (0x1fu << 7));
		old |= (((unsigned long)lo >> 5) & 0x7f) << 25;
		old |= ((unsigned long)lo & 0x1f) << 7;
		put_ins(u->code, r->pos, old);
		return;
	}
	case BRKCC_R_TPREL_HI20:
		if (shared_mode)
			brkcc_fatal("local-exec TLS for '%s' cannot be used in a shared object; recompile with -shared or -ftls-model=global-dynamic",
				    r->sym->name);
		target = add_addend(resolve_sym(r->sym), r->addend, "TLS",
				    r->sym->name);
		data = hi20_value((long long)target, r->sym->name);
		put_ins(u->code, r->pos,
			(old & 0xfff) | ((unsigned int)data << 12));
		return;
	case BRKCC_R_TPREL_LO12I:
		if (shared_mode)
			brkcc_fatal("local-exec TLS for '%s' cannot be used in a shared object; recompile with -shared or -ftls-model=global-dynamic",
				    r->sym->name);
		target = add_addend(resolve_sym(r->sym), r->addend, "TLS",
				    r->sym->name);
		lo = lo12_value((long long)target);
		put_ins(u->code, r->pos,
			(old & 0x000fffffUL) |
				(((unsigned long)lo & 0xfff) << 20));
		return;
	case BRKCC_R_TPREL_LO12S:
		if (shared_mode)
			brkcc_fatal("local-exec TLS for '%s' cannot be used in a shared object; recompile with -shared or -ftls-model=global-dynamic",
				    r->sym->name);
		target = add_addend(resolve_sym(r->sym), r->addend, "TLS",
				    r->sym->name);
		lo = lo12_value((long long)target);
		old &= ~((0x7fu << 25) | (0x1fu << 7));
		old |= (((unsigned long)lo >> 5) & 0x7f) << 25;
		old |= ((unsigned long)lo & 0x1f) << 7;
		put_ins(u->code, r->pos, old);
		return;
	case BRKCC_R_JAL:
		if (link_dynamic_mode) {
			struct brkcc_sym *def = dynamic_lookup_def(r->sym);

			if (!def || symbol_preemptible(def)) {
				if (!dynamic_plt_lookup(r->sym->name, &target))
					brkcc_fatal("undefined call target '%s'",
						    r->sym->name);
			} else {
				target = add_addend(resolve_sym(r->sym), r->addend,
						    "text", r->sym->name);
			}
		} else {
			target = add_addend(resolve_sym(r->sym), r->addend,
					    "text", r->sym->name);
		}
		diff = (long long)target - (long long)pos_abs;
		if ((diff & 1) || diff < -(1LL << 20) || diff >= (1LL << 20))
			brkcc_fatal("program too large for direct call to '%s'",
			      r->sym->name);
		put_ins(u->code, r->pos,
			brkcc_enc_j(0x6f, (int)((old >> 7) & 0x1f), (int)diff));
		return;
	case BRKCC_R_BRANCH:
		target = add_addend(resolve_sym(r->sym), r->addend, "text",
				    r->sym->name);
		diff = (long long)target - (long long)pos_abs;
		if ((diff & 1) || diff < -(1LL << 12) || diff >= (1LL << 12))
			brkcc_fatal("branch out of range for '%s'", r->sym->name);
		put_ins(u->code, r->pos,
			brkcc_enc_b(0x63, (int)((old >> 12) & 7),
			      (int)((old >> 15) & 0x1f),
			      (int)((old >> 20) & 0x1f), (int)diff));
		return;
	case BRKCC_R_CALL:
	case BRKCC_R_CALL_PLT:
		if (link_dynamic_mode) {
			struct brkcc_sym *def = dynamic_lookup_def(r->sym);

			if (!def || symbol_preemptible(def)) {
				if (!dynamic_plt_lookup(r->sym->name, &target))
					brkcc_fatal("undefined call target '%s'",
						    r->sym->name);
			} else {
				target = add_addend(resolve_sym(r->sym), r->addend,
						    "text", r->sym->name);
			}
		} else {
			target = add_addend(resolve_sym(r->sym), r->addend,
					    "text", r->sym->name);
		}
		if (r->pos > u->code_len - 8)
			brkcc_fatal("truncated call relocation in '%s'", r->sym->name);
		diff = (long long)target - (long long)pos_abs;
		{
			unsigned int old2 = get_u32(u->code + r->pos + 4);
			unsigned long hi = hi20_value(diff, r->sym->name);
			unsigned long v = hi << 12;
			long lo2 = lo12_value(diff - (long long)v);

			if ((old & 0x7f) != 0x17 ||
			    (old2 & 0x7f) != 0x67)
				brkcc_fatal("invalid call relocation pair for '%s'",
				      r->sym->name);
			put_ins(u->code, r->pos,
				(old & 0xfff) | ((unsigned int)hi << 12));
			put_ins(u->code, r->pos + 4,
				(old2 & 0x000fffffUL) |
					(((unsigned long)lo2 & 0xfff) << 20));
		}
		return;
	default:
		brkcc_fatal("bad relocation kind %d in object", r->kind);
	}
}

static void patch_one_data_reloc(struct brkcc_unit *u, int sec, int offset,
				 struct brkcc_data_reloc *dr, const char *owner)
{
	unsigned char *buf;
	unsigned long target;
	unsigned long at;
	unsigned long place;
	unsigned long value;
	int len;

	buf = brkcc_unit_section(u, sec, &len);
	if (offset < 0 || dr->size <= 0 ||
	    (dr->size != 1 && dr->size != 2 && dr->size != 4 &&
	     dr->size != 8) ||
	    offset > len || len - offset < dr->size)
		brkcc_fatal("data relocation out of range for '%s'", owner);
	if (!buf)
		brkcc_fatal("data relocation in a NOBITS section for '%s'",
			    owner);
	if (link_dynamic_mode && dr->kind == BRKCC_DR_ABS)
		return; /* emitted as a dynamic relocation below */
	if (dr->sym->is_tls && dr->kind == BRKCC_DR_ABS)
		brkcc_fatal("address of thread-local symbol '%s' is not a link-time constant",
			    dr->sym->name);
	target = add_addend(resolve_sym(dr->sym), dr->addend, "data", owner);
	at = unit_sec_base(u, sec) + (unsigned long)offset;
	place = out_sec_addr[sec] + at;
	switch (dr->kind) {
	case BRKCC_DR_ABS:
		if (link_dynamic_mode)
			return;
		if (link_pie_mode) {
			if (weak_undefined(dr->sym)) {
				put_bytes(buf + offset, 0, dr->size);
				break;
			}
			if (brkcc_section_is_tls(sec))
				brkcc_fatal("thread-local section '%s' cannot contain a dynamic relocation",
					    owner);
			if (dr->size != 8)
				brkcc_fatal("PIE data relocation for '%s' must be 8 bytes",
					    owner);
			add_pie_reloc(place, target - link_image_base);
			put_bytes(buf + offset, 0, dr->size);
			break;
		}
		if (dr->size == 4 && target > 0xffffffffUL)
			brkcc_fatal("32-bit data relocation overflow for '%s'",
				    owner);
		put_bytes(buf + offset, target, dr->size);
		break;
	case BRKCC_DR_PCREL:
		value = (unsigned long)((long long)target - (long long)place);
		put_bytes(buf + offset, value, dr->size);
		break;
	case BRKCC_DR_ADD:
		value = get_bytes(buf + offset, dr->size) + target;
		put_bytes(buf + offset, value, dr->size);
		break;
	case BRKCC_DR_SUB:
		value = get_bytes(buf + offset, dr->size) - target;
		put_bytes(buf + offset, value, dr->size);
		break;
	case BRKCC_DR_SET:
		put_bytes(buf + offset, target, dr->size);
		break;
	default:
		brkcc_fatal("bad data relocation kind for '%s'", owner);
	}
}

static void patch_unit_relocs(struct brkcc_unit *u, unsigned long text_section_base)
{
	struct brkcc_reloc *r;
	struct brkcc_sym *s;
	struct brkcc_data_reloc *dr;

	for (r = u->relocs; r; r = r->next) {
		int need = 4;

		if (r->kind == BRKCC_R_RVC_BRANCH || r->kind == BRKCC_R_RVC_JUMP)
			need = 2;
		else if (r->kind == BRKCC_R_CALL ||
			 r->kind == BRKCC_R_CALL_PLT)
			need = 8;
		if (r->pos < 0 || r->pos > u->code_len - need)
			brkcc_fatal("text relocation out of range in '%s'",
				    r->sym->name);
		patch_one_text_reloc(u, r, text_section_base);
	}

	for (s = u->syms; s; s = s->next) {
		if (!s->defined)
			continue;
		for (dr = s->drel; dr; dr = dr->next) {
			int offset = s->offset + dr->offset;

			if (dr->offset < 0 || dr->size <= 0 ||
			    s->size < dr->size ||
			    dr->offset > s->size - dr->size)
				brkcc_fatal("data relocation out of range for '%s'",
					    s->name);
			patch_one_data_reloc(u, s->sec, offset, dr, s->name);
		}
	}
	for (dr = u->data_relocs; dr; dr = dr->next)
		patch_one_data_reloc(u, dr->sec, dr->offset, dr,
				     brkcc_section_name(dr->sec));
}

static bool runtime_refs_needed(void)
{
	struct brkcc_unit *u;

	for (u = brkcc_units; u; u = u->next) {
		struct brkcc_sym *s;

		for (s = u->syms; s; s = s->next) {
			if (s->defined || s->is_static || !s->name)
				continue;
			if (!strcmp(s->name, "__cc_puts") ||
			    !strcmp(s->name, "__cc_memcpy") ||
			    !strcmp(s->name, "__cc_memset"))
				return true;
		}
	}
	return false;
}

static bool have_defined_text(const char *name)
{
	struct brkcc_unit *u;

	for (u = brkcc_units; u; u = u->next) {
		struct brkcc_sym *s;

		for (s = u->syms; s; s = s->next) {
			if (s->defined && !s->is_static && s->sec == BRKCC_SEC_TEXT &&
			    !strcmp(s->name, name))
				return true;
		}
	}
	return false;
}

static struct brkcc_sym *find_main_sym(void)
{
	struct brkcc_sym *found = NULL;
	struct brkcc_unit *u;

	for (u = brkcc_units; u; u = u->next) {
		struct brkcc_sym *s;

		for (s = u->syms; s; s = s->next) {
			if (!s->defined || s->is_static || s->sec != BRKCC_SEC_TEXT)
				continue;
			if (!strcmp(s->name, "main")) {
				if (found)
					brkcc_fatal("multiple definitions of 'main'");
				found = s;
			}
		}
	}
	return found;
}

static void ensure_runtime_unit(void)
{
	brkcc_reset_emit_state();
	brkcc_reset_codegen_state();
	brkcc_gen_runtime();
	brkcc_finalize_unit();
}

static void ensure_start_unit(void)
{
	struct brkcc_sym *main_sym = find_main_sym();

	if (!main_sym)
		brkcc_fatal("no definition of 'main'");
	brkcc_reset_emit_state();
	brkcc_reset_codegen_state();
	brkcc_gen_start(main_sym);
	brkcc_finalize_unit();
}

static unsigned long align_up(unsigned long n, unsigned long a,
			      const char *what)
{
	unsigned long pad;

	if (a == 0 || a > LINK_MAX_ALIGN || (a & (a - 1)))
		brkcc_fatal("internal error: bad %s alignment", what);
	pad = (a - n % a) % a;
	if (n > (unsigned long)-1 - pad)
		brkcc_fatal("program too large");
	return n + pad;
}

static unsigned long unit_align(struct brkcc_unit *u, int sec)
{
	unsigned long a = 16;
	struct brkcc_sym *s;

	for (s = u->syms; s; s = s->next) {
		unsigned long sa;

		if (!s->defined || s->sec != sec)
			continue;
		sa = (unsigned long)sym_alignment(s);
		if (sa > a)
			a = sa;
	}
	return a;
}

static unsigned long section_align(int sec)
{
	unsigned long a = 16;
	struct brkcc_unit *u;

	for (u = brkcc_units; u; u = u->next) {
		unsigned long ua = unit_align(u, sec);

		if (ua > a)
			a = ua;
	}
	return a;
}

static void link_define_abs(const char *name, unsigned long addr)
{
	struct link_sym *l;
	struct brkcc_sym *s;

	if (link_find(name))
		return;
	s = brkcc_xcalloc(1, sizeof(*s));
	s->name = brkcc_xstrdup(name);
	s->defined = true;
	s->addr = addr;
	l = brkcc_xcalloc(1, sizeof(*l));
	l->name = s->name;
	l->sym = s;
	l->next = link_syms;
	link_syms = l;
}

static void layout_sections(void)
{
	static const int order[] = {
		BRKCC_SEC_TEXT, BRKCC_SEC_RODATA, BRKCC_SEC_DATA,
		BRKCC_SEC_BSS, BRKCC_SEC_INIT_ARRAY, BRKCC_SEC_FINI_ARRAY,
		BRKCC_SEC_TDATA, BRKCC_SEC_TBSS,
	};
	unsigned long off;
	struct brkcc_unit *u;
	unsigned int i;

	for (i = 0; i < sizeof(order) / sizeof(order[0]); i++) {
		int sec = order[i];

		off = 0;
		for (u = brkcc_units; u; u = u->next) {
			int len = unit_sec_len(u, sec);

			if (len == 0) {
				set_unit_sec_base(u, sec, off);
				continue;
			}
			off = align_up(off, unit_align(u, sec),
				       brkcc_section_name(sec));
			if (off > LINK_MAX_SECTION)
				brkcc_fatal("program too large");
			set_unit_sec_base(u, sec, off);
			if ((unsigned long)len >
			    (unsigned long)LINK_MAX_SECTION - off)
				brkcc_fatal("program too large");
			off += (unsigned long)len;
		}
		out_sec_addr[sec] = off;
	}
}

struct dynamic_symbol {
	char *name;
	struct brkcc_sym *def;
	unsigned int name_off;
	bool weak;
	bool tls;
};

struct plt_entry {
	char *name;
	struct brkcc_sym *sym;
	int dynidx;
	int got_index;
	unsigned long addr;
	unsigned long got_addr;
};

struct dynamic_reloc {
	unsigned long offset;
	unsigned int type;
	unsigned int symidx;
	long addend;
};

static struct dynamic_symbol *dynamic_symbols;
static int ndynamic_symbols;
static int dynamic_symbols_cap;

static struct plt_entry *link_plts;
static int link_nplts;
static int link_plts_cap;

static struct dynamic_reloc *link_dyn_rels;
static int link_ndyn_rels;
static int link_dyn_rels_cap;
static struct dynamic_reloc *link_plt_rels;
static int link_nplt_rels;
static int link_plt_rels_cap;

static struct brkcc_sym *dynamic_lookup_def(struct brkcc_sym *s)
{
	struct link_sym *l;

	if (!s)
		return NULL;
	l = link_find(s->name);
	if (l && l->sym->defined)
		return l->sym;
	if (s->defined)
		return s;
	return NULL;
}

static bool symbol_preemptible(struct brkcc_sym *s)
{
	if (!s || s->is_static || link_symbolic)
		return false;
	return s->visibility == BRKCC_STV_DEFAULT;
}

static int dynamic_symbol_index(const char *name)
{
	int i;

	for (i = 1; i < ndynamic_symbols; i++) {
		if (!strcmp(dynamic_symbols[i].name, name))
			return i;
	}
	return -1;
}

static int dynamic_symbol_add(const char *name, struct brkcc_sym *def,
			      bool weak, bool tls)
{
	int i;
	struct dynamic_symbol *d;

	for (i = 1; i < ndynamic_symbols; i++) {
		if (strcmp(dynamic_symbols[i].name, name))
			continue;
		if (def && (!dynamic_symbols[i].def ||
			    (dynamic_symbols[i].weak && !def->is_weak))) {
			dynamic_symbols[i].def = def;
			dynamic_symbols[i].weak = def->is_weak;
		}
		if (tls)
			dynamic_symbols[i].tls = true;
		return i;
	}
	if (ndynamic_symbols == dynamic_symbols_cap) {
		dynamic_symbols_cap = dynamic_symbols_cap ?
					      dynamic_symbols_cap * 2 : 32;
		dynamic_symbols = brkcc_xrealloc(dynamic_symbols,
						 (size_t)dynamic_symbols_cap *
							 sizeof(*dynamic_symbols));
	}
	i = ndynamic_symbols++;
	d = &dynamic_symbols[i];
	memset(d, 0, sizeof(*d));
	d->name = brkcc_xstrdup(name);
	d->def = def;
	d->weak = def ? def->is_weak : weak;
	d->tls = tls || (def && def->is_tls);
	return i;
}

static int dynamic_plt_add(const char *name, struct brkcc_sym *sym)
{
	int i;

	for (i = 0; i < link_nplts; i++) {
		if (!strcmp(link_plts[i].name, name))
			return i;
	}
	if (link_nplts == link_plts_cap) {
		link_plts_cap = link_plts_cap ? link_plts_cap * 2 : 16;
		link_plts = brkcc_xrealloc(link_plts,
					   (size_t)link_plts_cap *
						   sizeof(*link_plts));
	}
	i = link_nplts++;
	memset(&link_plts[i], 0, sizeof(link_plts[i]));
	link_plts[i].name = brkcc_xstrdup(name);
	link_plts[i].sym = sym;
	link_plts[i].dynidx = dynamic_symbol_add(name, NULL, sym->is_weak,
						 sym->is_tls);
	return i;
}

static bool dynamic_plt_lookup(const char *name, unsigned long *addr)
{
	int i;

	for (i = 0; i < link_nplts; i++) {
		if (!strcmp(link_plts[i].name, name)) {
			*addr = link_plts[i].addr;
			return true;
		}
	}
	return false;
}

static void add_dynamic_reloc(struct dynamic_reloc **arr, int *n, int *cap,
			      unsigned long offset, unsigned int type,
			      unsigned int symidx, long addend)
{
	if (*n == *cap) {
		*cap = *cap ? *cap * 2 : 32;
		*arr = brkcc_xrealloc(*arr, (size_t)*cap * sizeof(**arr));
	}
	(*arr)[*n].offset = offset;
	(*arr)[*n].type = type;
	(*arr)[*n].symidx = symidx;
	(*arr)[*n].addend = addend;
	(*n)++;
}

static unsigned int dynamic_str_add(struct brkcc_buf *b, const char *s)
{
	unsigned int off = (unsigned int)b->len;
	size_t n = strlen(s) + 1;

	brkcc_buf_grow(b, (int)n);
	memcpy(b->data + b->len, s, n);
	b->len += (int)n;
	return off;
}



static void dynamic_put_entry(unsigned char *buf, int *off, unsigned long tag,
			      unsigned long val)
{
	put64(buf + *off, tag);
	put64(buf + *off + 8, val);
	*off += 16;
}

void brkcc_link_dynamic(const char *path)
{
	struct brkcc_unit *u;
	struct brkcc_sym *s;
	struct link_sym *l;
	unsigned long sec_len[BRKCC_SEC_COUNT];
	unsigned long text_units;
	unsigned long text_total;
	unsigned long plt_off;
	unsigned long text_section_base;
	unsigned long plt_base;
	unsigned long rodata_user;
	unsigned long rodata_total;
	unsigned long rodata_file_off;
	unsigned long rodata_section_base;
	unsigned long data_len;
	unsigned long data_blob_len;
	unsigned long data_file_off;
	unsigned long data_section_base;
	unsigned long bss_section_base;
	unsigned long mem_len;
	unsigned long init_len;
	unsigned long fini_len;
	unsigned long tdata_len;
	unsigned long bss_off;
	unsigned long tbss_off;
	unsigned long init_off;
	unsigned long fini_off;
	unsigned long tdata_off;
	unsigned long got_off;
	unsigned long tdata_align;
	unsigned long tbss_align;
	unsigned long tls_tbss_base;
	unsigned long dynstr_off;
	unsigned long dynstr_addr;
	unsigned long dynsym_off;
	unsigned long dynsym_addr;
	unsigned long hash_off;
	unsigned long hash_addr;
	unsigned long rela_dyn_off;
	unsigned long rela_dyn_addr;
	unsigned long rela_plt_off;
	unsigned long rela_plt_addr;
	unsigned long dynamic_off;
	unsigned long dynamic_addr;
	unsigned long interp_off = 0;
	unsigned long interp_addr = 0;
	unsigned long interp_len = 0;
	unsigned long dynstr_len;
	unsigned long dynsym_len;
	unsigned long hash_len;
	unsigned long rela_dyn_reserve;
	unsigned long rela_plt_reserve;
	unsigned long file_len;
	unsigned long file_shoff = 0;
	unsigned int file_shnum = 0;
	unsigned long entry = 0;
	unsigned long nabs;
	unsigned int out_flags = EF_RISCV_FLOAT_ABI_DOUBLE;
	unsigned int phnum;
	unsigned int *needed_offs;
	unsigned int soname_off = 0;
	unsigned int rpath_off = 0;
	int nneeded;
	bool has_tls;
	int i;
	int sec;
	int dynoff;
	int dyn_count = 0;
	int tls_gd_count = 0;
	unsigned char *text;
	unsigned char *rodata;
	unsigned char *data;
	unsigned char *file;
	unsigned char *ph;
	struct brkcc_buf dynstr;
	int fd;
	int written;

	if (shared_mode && dynamic_interp)
		brkcc_fatal("-shared and -dynamic-linker are mutually exclusive");
	if (shared_mode || dynamic_interp)
		brkcc_set_pic_mode(true);
	if (runtime_refs_needed() || (!brkcc_cc_hosted && !shared_mode))
		ensure_runtime_unit();
	if (!shared_mode && !have_defined_text("_start"))
		brkcc_fatal("no start symbol for a dynamic executable");
	link_syms = NULL;
	for (u = brkcc_units; u; u = u->next) {
		for (s = u->syms; s; s = s->next)
			link_define(s);
	}

	ndynamic_symbols = 1;
	dynamic_symbols_cap = 32;
	dynamic_symbols = brkcc_xcalloc((size_t)dynamic_symbols_cap,
					sizeof(*dynamic_symbols));
	for (u = brkcc_units; u; u = u->next) {
		for (s = u->syms; s; s = s->next) {
			struct brkcc_sym *def;

			if (s->is_static || s->is_label)
				continue;
			if (s->name[0] == '.' && s->name[1] == 'L')
				continue;
			if (s->defined && s->visibility != BRKCC_STV_DEFAULT &&
			    s->visibility != BRKCC_STV_PROTECTED)
				continue;
			def = dynamic_lookup_def(s);
			dynamic_symbol_add(s->name, def, s->is_weak, s->is_tls);
		}
	}

	link_nplts = 0;
	for (u = brkcc_units; u; u = u->next) {
		struct brkcc_reloc *r;

		for (r = u->relocs; r; r = r->next) {
			if (r->kind != BRKCC_R_CALL &&
			    r->kind != BRKCC_R_CALL_PLT)
				continue;
			{
				struct brkcc_sym *def = dynamic_lookup_def(r->sym);

				if (def && !symbol_preemptible(def))
					continue;
				dynamic_plt_add(r->sym->name,
						def ? def : r->sym);
			}
		}
	}

	got_count = 0;
	for (u = brkcc_units; u; u = u->next) {
		struct brkcc_reloc *r;

		for (r = u->relocs; r; r = r->next) {
			if (r->kind == BRKCC_R_GOT_HI20 ||
			    r->kind == BRKCC_R_TLS_IE_HI20)
				r->got_index = got_count++;
		}
	}
	for (u = brkcc_units; u; u = u->next) {
		struct brkcc_reloc *r;

		for (r = u->relocs; r; r = r->next) {
			if (r->kind == BRKCC_R_TLS_GD_HI20)
				r->tls_gd_index = tls_gd_count++;
		}
	}
	for (i = 0; i < link_nplts; i++)
		link_plts[i].got_index = got_count + 2 * tls_gd_count + i;

	nabs = (unsigned long)count_abs_data_relocs();

	brkcc_buf_init(&dynstr);
	brkcc_buf_byte(&dynstr, 0);
	for (i = 1; i < ndynamic_symbols; i++)
		dynamic_symbols[i].name_off =
			dynamic_str_add(&dynstr, dynamic_symbols[i].name);
	nneeded = nneeded_names;
	needed_offs = brkcc_xcalloc((size_t)(nneeded > 0 ? nneeded : 1),
				    sizeof(*needed_offs));
	for (i = 0; i < nneeded; i++)
		needed_offs[i] = dynamic_str_add(&dynstr, needed_names[i]);
	if (dynamic_soname)
		soname_off = dynamic_str_add(&dynstr, dynamic_soname);
	if (dynamic_rpath)
		rpath_off = dynamic_str_add(&dynstr, dynamic_rpath);
	dynstr_len = (unsigned long)dynstr.len;

	layout_sections();
	for (sec = 0; sec < BRKCC_SEC_COUNT; sec++)
		sec_len[sec] = out_sec_addr[sec];
	text_units = sec_len[BRKCC_SEC_TEXT];
	plt_off = align_up(text_units, 16, "PLT");
	text_total = plt_off + (unsigned long)link_nplts * 16;
	text_section_base = TEXT_FILE_OFF;
	plt_base = text_section_base + plt_off;
	rodata_user = sec_len[BRKCC_SEC_RODATA];
	data_len = sec_len[BRKCC_SEC_DATA];
	init_len = sec_len[BRKCC_SEC_INIT_ARRAY];
	fini_len = sec_len[BRKCC_SEC_FINI_ARRAY];
	tdata_len = sec_len[BRKCC_SEC_TDATA];
	bss_off = sec_len[BRKCC_SEC_BSS];
	tbss_off = sec_len[BRKCC_SEC_TBSS];

	tdata_align = section_align(BRKCC_SEC_TDATA);
	tbss_align = section_align(BRKCC_SEC_TBSS);
	if (tdata_align < 8)
		tdata_align = 8;
	if (tbss_align < 8)
		tbss_align = 8;
	if (tdata_align > LINK_MAX_ALIGN || tbss_align > LINK_MAX_ALIGN)
		brkcc_fatal("thread-local alignment is too large");
	if (tbss_align < tdata_align)
		tbss_align = tdata_align;

	init_off = align_up(data_len, 8, "init_array");
	fini_off = align_up(init_off + init_len, 8, "fini_array");
	tdata_off = align_up(fini_off + fini_len, tdata_align, "tdata");
	got_off = align_up(tdata_off + tdata_len, 8, "GOT");
	data_blob_len = got_off +
			(unsigned long)(got_count + 2 * tls_gd_count +
					link_nplts) * 8;
	if (data_blob_len > LINK_MAX_SECTION)
		brkcc_fatal("program too large");

	dynstr_off = rodata_user;
	dynsym_off = align_up(dynstr_off + dynstr_len, 8, "dynsym");
	dynsym_len = (unsigned long)ndynamic_symbols * 24;
	hash_off = align_up(dynsym_off + dynsym_len, 8, "hash");
	hash_len = 8 + 4 + (unsigned long)ndynamic_symbols * 4;
	rela_dyn_off = align_up(hash_off + hash_len, 8, "rela.dyn");
	rela_dyn_reserve = (nabs + (unsigned long)got_count +
			    2 * (unsigned long)tls_gd_count) * 24;
	rela_plt_off = align_up(rela_dyn_off + rela_dyn_reserve, 8, "rela.plt");
	rela_plt_reserve = (unsigned long)link_nplts * 24;
	dynamic_off = align_up(rela_plt_off + rela_plt_reserve, 8, "dynamic");
	dynoff = 20 + nneeded + (dynamic_soname ? 1 : 0) + 1;
	rodata_total = dynamic_off + (unsigned long)dynoff * 16;
	if (dynamic_interp) {
		interp_off = align_up(rodata_total, 1, "interp");
		interp_len = (unsigned long)strlen(dynamic_interp) + 1;
		rodata_total = interp_off + interp_len;
	}
	if (rodata_total == 0)
		rodata_total = 1;

	rodata_file_off = align_up(TEXT_FILE_OFF + text_total, 0x1000,
				   "rodata file offset");
	rodata_section_base = rodata_file_off;
	data_file_off = align_up(rodata_file_off + rodata_total, 0x1000,
				 "data file offset");
	data_section_base = data_file_off;
	bss_section_base = align_up(data_section_base + data_blob_len, 0x1000,
				    "bss section");
	tls_tbss_base = align_up(tdata_len, tbss_align, "tbss");
	mem_len = bss_section_base + bss_off + tbss_off;
	if (mem_len > (unsigned long)0x8000000000UL)
		brkcc_fatal("program too large");

	dynstr_addr = rodata_section_base + dynstr_off;
	dynsym_addr = rodata_section_base + dynsym_off;
	hash_addr = rodata_section_base + hash_off;
	rela_dyn_addr = rodata_section_base + rela_dyn_off;
	rela_plt_addr = rodata_section_base + rela_plt_off;
	dynamic_addr = rodata_section_base + dynamic_off;
	if (dynamic_interp)
		interp_addr = rodata_section_base + interp_off;

	out_sec_addr[BRKCC_SEC_TEXT] = text_section_base;
	out_sec_addr[BRKCC_SEC_RODATA] = rodata_section_base;
	out_sec_addr[BRKCC_SEC_DATA] = data_section_base;
	out_sec_addr[BRKCC_SEC_INIT_ARRAY] = data_section_base + init_off;
	out_sec_addr[BRKCC_SEC_FINI_ARRAY] = data_section_base + fini_off;
	out_sec_addr[BRKCC_SEC_TDATA] = data_section_base + tdata_off;
	out_sec_addr[BRKCC_SEC_BSS] = bss_section_base;
	out_sec_addr[BRKCC_SEC_TBSS] = bss_section_base + bss_off;
	got_base = data_section_base + got_off;
	for (i = 0; i < link_nplts; i++) {
		link_plts[i].addr = plt_base + (unsigned long)i * 16;
		link_plts[i].got_addr = got_base +
					(unsigned long)(got_count +
						       2 * tls_gd_count + i) * 8;
	}

	for (u = brkcc_units; u; u = u->next) {
		for (s = u->syms; s; s = s->next) {
			if (!s->defined)
				continue;
			if (s->sec == BRKCC_SEC_TDATA)
				s->addr = unit_sec_base(u, s->sec) +
					  (unsigned long)s->offset;
			else if (s->sec == BRKCC_SEC_TBSS)
				s->addr = tls_tbss_base +
					  unit_sec_base(u, s->sec) +
					  (unsigned long)s->offset;
			else
				s->addr = out_sec_addr[s->sec] +
					  unit_sec_base(u, s->sec) +
					  (unsigned long)s->offset;
		}
	}
	link_define_abs("_DYNAMIC", dynamic_addr);
	link_define_abs("__global_pointer$", got_base);
	link_define_abs("_GLOBAL_OFFSET_TABLE_", got_base);
	link_define_abs("__init_array_start", out_sec_addr[BRKCC_SEC_INIT_ARRAY]);
	link_define_abs("__init_array_end",
			out_sec_addr[BRKCC_SEC_INIT_ARRAY] + init_len);
	link_define_abs("__fini_array_start", out_sec_addr[BRKCC_SEC_FINI_ARRAY]);
	link_define_abs("__fini_array_end",
			out_sec_addr[BRKCC_SEC_FINI_ARRAY] + fini_len);
	l = link_find("_start");
	if (!shared_mode) {
		if (!l)
			brkcc_fatal("no start symbol for a dynamic executable");
		entry = l->sym->addr;
	}

	link_dynamic_mode = true;
	link_ndyn_rels = 0;
	link_nplt_rels = 0;
	link_dyn_rels_cap = got_count + 2 * tls_gd_count + (int)nabs + 1;
	link_plt_rels_cap = link_nplts + 1;
	link_dyn_rels = brkcc_xcalloc((size_t)link_dyn_rels_cap,
				      sizeof(*link_dyn_rels));
	link_plt_rels = brkcc_xcalloc((size_t)link_plt_rels_cap,
				      sizeof(*link_plt_rels));

	for (u = brkcc_units; u; u = u->next) {
		struct brkcc_reloc *r;

		for (r = u->relocs; r; r = r->next) {
			struct brkcc_sym *def;
			unsigned long off;
			int idx;

			if (r->kind != BRKCC_R_TLS_GD_HI20)
				continue;
			off = got_base +
			      ((unsigned long)got_count + 2 *
			       (unsigned long)r->tls_gd_index) * 8;
			def = dynamic_lookup_def(r->sym);
			if (def && !symbol_preemptible(def)) {
				if (!def->is_tls)
					brkcc_fatal("TLS access to non-TLS symbol '%s'",
						    def->name);
				add_dynamic_reloc(&link_dyn_rels,
						  &link_ndyn_rels,
						  &link_dyn_rels_cap, off, 7,
						  0, 0);
				add_dynamic_reloc(&link_dyn_rels,
						  &link_ndyn_rels,
						  &link_dyn_rels_cap, off + 8, 9,
						  0, (long)def->addr +
						     r->addend);
			} else {
				idx = dynamic_symbol_index(r->sym->name);
				if (idx < 0)
					brkcc_fatal("internal error: missing TLS symbol '%s'",
						    r->sym->name);
				add_dynamic_reloc(&link_dyn_rels,
						  &link_ndyn_rels,
						  &link_dyn_rels_cap, off, 7,
						  (unsigned int)idx, 0);
				add_dynamic_reloc(&link_dyn_rels,
						  &link_ndyn_rels,
						  &link_dyn_rels_cap, off + 8, 9,
						  (unsigned int)idx, r->addend);
			}
		}
	}
	for (u = brkcc_units; u; u = u->next) {
		struct brkcc_reloc *r;

		for (r = u->relocs; r; r = r->next) {
			struct brkcc_sym *def;
			unsigned long off;

			if (r->kind != BRKCC_R_GOT_HI20)
				continue;
			off = got_base + (unsigned long)r->got_index * 8;
			def = dynamic_lookup_def(r->sym);
			if (def && !symbol_preemptible(def)) {
				add_dynamic_reloc(&link_dyn_rels,
						  &link_ndyn_rels,
						  &link_dyn_rels_cap, off, 3, 0,
						  (long)def->addr);
			} else if (!def && r->sym->is_weak) {
				/* unresolved weak GOT entry stays zero */
			} else {
				int idx = dynamic_symbol_index(r->sym->name);

				if (idx < 0)
					brkcc_fatal("internal error: missing dynamic symbol '%s'",
						    r->sym->name);
				add_dynamic_reloc(&link_dyn_rels,
						  &link_ndyn_rels,
						  &link_dyn_rels_cap, off, 2,
						  (unsigned int)idx, 0);
			}
		}
		for (r = u->relocs; r; r = r->next) {
			struct brkcc_sym *def;
			unsigned long off;

			if (r->kind != BRKCC_R_TLS_IE_HI20)
				continue;
			off = got_base + (unsigned long)r->got_index * 8;
			def = dynamic_lookup_def(r->sym);
			if (!def)
				brkcc_fatal("undefined initial-exec TLS symbol '%s'",
					    r->sym->name);
			if (!def->is_tls)
				brkcc_fatal("initial-exec access to non-TLS symbol '%s'",
					    def->name);
			if (!symbol_preemptible(def)) {
				add_dynamic_reloc(&link_dyn_rels,
						  &link_ndyn_rels,
						  &link_dyn_rels_cap, off, 11,
						  0, (long)def->addr +
						     r->addend);
			} else {
				int idx = dynamic_symbol_index(r->sym->name);

				if (idx < 0)
					brkcc_fatal("internal error: missing TLS symbol '%s'",
						    r->sym->name);
				add_dynamic_reloc(&link_dyn_rels,
						  &link_ndyn_rels,
						  &link_dyn_rels_cap, off, 11,
						  (unsigned int)idx,
						  r->addend);
			}
		}
		for (s = u->syms; s; s = s->next) {
			struct brkcc_data_reloc *dr;

			if (!s->defined)
				continue;
			for (dr = s->drel; dr; dr = dr->next) {
				struct brkcc_sym *def;
				unsigned long off;
				unsigned char *buf;
				int len;

				if (dr->kind != BRKCC_DR_ABS)
					continue;
				if (dr->size != 8)
					brkcc_fatal("dynamic data relocation for '%s' must be 8 bytes",
						    s->name);
				off = out_sec_addr[s->sec] +
				      unit_sec_base(u, s->sec) +
				      (unsigned long)s->offset +
				      (unsigned long)dr->offset;
				def = dynamic_lookup_def(dr->sym);
				if (def && def->is_tls)
					brkcc_fatal("address of thread-local symbol '%s' is not supported in dynamic objects",
						    def->name);
				if (def && !symbol_preemptible(def)) {
					add_dynamic_reloc(&link_dyn_rels,
							  &link_ndyn_rels,
							  &link_dyn_rels_cap, off,
							  3, 0, (long)def->addr);
				} else if (!def && dr->sym->is_weak) {
					/* unresolved weak pointer stays zero */
				} else {
					int idx = dynamic_symbol_index(dr->sym->name);

					if (idx < 0)
						brkcc_fatal("internal error: missing dynamic symbol '%s'",
							    dr->sym->name);
					add_dynamic_reloc(&link_dyn_rels,
							  &link_ndyn_rels,
							  &link_dyn_rels_cap, off,
							  2, (unsigned int)idx,
							  dr->addend);
				}
				buf = brkcc_unit_section(u, s->sec, &len);
				if (buf && s->offset + dr->offset >= 0 &&
				    s->offset + dr->offset + 8 <= len)
					put64(buf + s->offset + dr->offset, 0);
			}
		}
		for (struct brkcc_data_reloc *dr = u->data_relocs; dr;
		     dr = dr->next) {
			struct brkcc_sym *def;
			unsigned long off;
			unsigned char *buf;
			int len;

			if (dr->kind != BRKCC_DR_ABS)
				continue;
			if (dr->size != 8)
				brkcc_fatal("dynamic data relocation must be 8 bytes");
			off = out_sec_addr[dr->sec] +
			      unit_sec_base(u, dr->sec) +
			      (unsigned long)dr->offset;
			def = dynamic_lookup_def(dr->sym);
			if (def && !symbol_preemptible(def)) {
				add_dynamic_reloc(&link_dyn_rels,
						  &link_ndyn_rels,
						  &link_dyn_rels_cap, off, 3, 0,
						  (long)def->addr);
			} else if (!def && dr->sym->is_weak) {
				/* unresolved weak pointer stays zero */
			} else {
				int idx = dynamic_symbol_index(dr->sym->name);

				if (idx < 0)
					brkcc_fatal("internal error: missing dynamic symbol '%s'",
						    dr->sym->name);
				add_dynamic_reloc(&link_dyn_rels,
						  &link_ndyn_rels,
						  &link_dyn_rels_cap, off, 2,
						  (unsigned int)idx, dr->addend);
			}
			buf = brkcc_unit_section(u, dr->sec, &len);
			if (buf && dr->offset >= 0 && dr->offset + 8 <= len)
				put64(buf + dr->offset, 0);
		}
	}
	for (i = 0; i < link_nplts; i++) {
		int idx = link_plts[i].dynidx;

		add_dynamic_reloc(&link_plt_rels, &link_nplt_rels,
				  &link_plt_rels_cap,
				  link_plts[i].got_addr, 5,
				  (unsigned int)idx, 0);
	}

	for (u = brkcc_units; u; u = u->next)
		patch_unit_relocs(u, text_section_base);

	text = brkcc_xcalloc(1, text_total ? (size_t)text_total : 1);
	rodata = brkcc_xcalloc(1, rodata_total ? (size_t)rodata_total : 1);
	data = brkcc_xcalloc(1, data_blob_len ? (size_t)data_blob_len : 1);
	for (u = brkcc_units; u; u = u->next) {
		if (u->code_len)
			memcpy(text + u->text_base, u->code,
			       (size_t)u->code_len);
		if (u->rodata_len)
			memcpy(rodata + u->rodata_base, u->rodata,
			       (size_t)u->rodata_len);
		if (u->data_len)
			memcpy(data + u->data_base, u->data,
			       (size_t)u->data_len);
		if (u->init_array_len)
			memcpy(data + init_off + u->init_array_base,
			       u->init_array, (size_t)u->init_array_len);
		if (u->fini_array_len)
			memcpy(data + fini_off + u->fini_array_base,
			       u->fini_array, (size_t)u->fini_array_len);
		if (u->tdata_len)
			memcpy(data + tdata_off + u->tdata_base, u->tdata,
			       (size_t)u->tdata_len);
	}
	for (i = 0; i < link_nplts; i++) {
		unsigned long addr = link_plts[i].addr;
		unsigned long got = link_plts[i].got_addr;
		long long diff = (long long)got - (long long)addr;
		unsigned long hi = hi20_value(diff, link_plts[i].name);
		long lo = lo12_value(diff);
		int at = (int)(plt_off + (unsigned long)i * 16);

		put_ins(text, at, brkcc_enc_u(0x17, 28, (int)hi));
		put_ins(text, at + 4, brkcc_enc_i(0x03, 28, 3, 28, (int)lo));
		put_ins(text, at + 8, brkcc_enc_i(0x67, 6, 0, 28, 0));
		put_ins(text, at + 12, brkcc_enc_i(0x13, 0, 0, 0, 0));
	}
	memcpy(rodata + dynstr_off, dynstr.data, (size_t)dynstr_len);
	for (i = 1; i < ndynamic_symbols; i++) {
		struct dynamic_symbol *d = &dynamic_symbols[i];
		struct brkcc_sym *def = d->def;
		unsigned char *p = rodata + dynsym_off + (unsigned long)i * 24;
		unsigned int bind = (def ? def->is_weak : d->weak) ?
					    STB_WEAK : STB_GLOBAL;
		unsigned int type = def ?
			(def->sec == BRKCC_SEC_TEXT ? STT_FUNC :
			 (brkcc_section_is_tls(def->sec) ? STT_TLS :
			  STT_OBJECT)) :
			(d->tls ? STT_TLS : STT_NOTYPE);

		put32(p + 0, d->name_off);
		p[4] = (unsigned char)((bind << 4) | type);
		p[5] = def ? (unsigned char)(def->visibility & 3) : 0;
		{
			int shndx = 0;

			if (def) {
				switch (def->sec) {
				case BRKCC_SEC_TEXT:
					shndx = 1;
					break;
				case BRKCC_SEC_RODATA:
					shndx = 3;
					break;
				case BRKCC_SEC_DATA:
					shndx = 11;
					break;
				case BRKCC_SEC_INIT_ARRAY:
					shndx = 12;
					break;
				case BRKCC_SEC_FINI_ARRAY:
					shndx = 13;
					break;
				case BRKCC_SEC_TDATA:
					shndx = 15;
					break;
				case BRKCC_SEC_TBSS:
					shndx = 16;
					break;
				case BRKCC_SEC_BSS:
					shndx = 17;
					break;
				default:
					shndx = 1;
				}
			}
			put16(p + 6, shndx);
		}
		put64(p + 8, def ? def->addr : 0);
		put64(p + 16, def ? (unsigned long)def->size : 0);
	}
	{
		unsigned char *p = rodata + hash_off;
		int head = 0;
		int last = 0;

		put32(p + 0, 1);
		put32(p + 4, (unsigned int)ndynamic_symbols);
		for (i = 1; i < ndynamic_symbols; i++) {
			put32(p + 12 + (unsigned long)i * 4, 0);
			if (!head)
				head = i;
			if (last)
				put32(p + 12 + (unsigned long)last * 4,
				      (unsigned int)i);
			last = i;
		}
		put32(p + 8, (unsigned int)head);
	}
	for (i = 0; i < link_ndyn_rels; i++) {
		unsigned char *p = rodata + rela_dyn_off + (unsigned long)i * 24;

		put64(p + 0, link_dyn_rels[i].offset);
		put64(p + 8, ((unsigned long)link_dyn_rels[i].symidx << 32) |
				     link_dyn_rels[i].type);
		put64(p + 16, (unsigned long)link_dyn_rels[i].addend);
	}
	for (i = 0; i < link_nplt_rels; i++) {
		unsigned char *p = rodata + rela_plt_off + (unsigned long)i * 24;

		put64(p + 0, link_plt_rels[i].offset);
		put64(p + 8, ((unsigned long)link_plt_rels[i].symidx << 32) |
				     link_plt_rels[i].type);
		put64(p + 16, (unsigned long)link_plt_rels[i].addend);
	}
	{
		unsigned char *p = rodata + dynamic_off;
		int off = 0;

		for (i = 0; i < nneeded; i++)
			dynamic_put_entry(p, &off, 1, needed_offs[i]);
		if (dynamic_soname)
			dynamic_put_entry(p, &off, 14, soname_off);
		if (dynamic_rpath)
			dynamic_put_entry(p, &off, 29, rpath_off);
		dynamic_put_entry(p, &off, 4, hash_addr);
		dynamic_put_entry(p, &off, 5, dynstr_addr);
		dynamic_put_entry(p, &off, 6, dynsym_addr);
		dynamic_put_entry(p, &off, 10, dynstr_len);
		dynamic_put_entry(p, &off, 11, 24);
		dynamic_put_entry(p, &off, 7, rela_dyn_addr);
		dynamic_put_entry(p, &off, 8,
				  (unsigned long)link_ndyn_rels * 24);
		dynamic_put_entry(p, &off, 9, 24);
		dynamic_put_entry(p, &off, 23, rela_plt_addr);
		dynamic_put_entry(p, &off, 2,
				  (unsigned long)link_nplt_rels * 24);
		dynamic_put_entry(p, &off, 20, 7);
		dynamic_put_entry(p, &off, 3, got_base);
		dynamic_put_entry(p, &off, 25, out_sec_addr[BRKCC_SEC_INIT_ARRAY]);
		dynamic_put_entry(p, &off, 27, init_len);
		dynamic_put_entry(p, &off, 26, out_sec_addr[BRKCC_SEC_FINI_ARRAY]);
		dynamic_put_entry(p, &off, 28, fini_len);
		dynamic_put_entry(p, &off, 24, 0);
		dynamic_put_entry(p, &off, 0, 0);
		dyn_count = off / 16;
		if (dynamic_interp)
			memcpy(rodata + interp_off, dynamic_interp,
			       (size_t)interp_len);
	}

	{
		static const char *const names[DYNAMIC_SECTION_COUNT] = {
			"", ".text", ".plt", ".rodata", ".interp", ".dynsym",
			".dynstr", ".hash", ".rela.dyn", ".rela.plt",
			".dynamic", ".data", ".init_array", ".fini_array",
			".got", ".tdata", ".tbss", ".bss", ".shstrtab",
		};
		struct brkcc_buf shstr;
		unsigned int shname[DYNAMIC_SECTION_COUNT];
		unsigned long str_off;
		unsigned long shoff;
		unsigned long data_end = data_file_off + data_blob_len;
		unsigned long total;
		unsigned char *sh;

		brkcc_buf_init(&shstr);
		brkcc_buf_byte(&shstr, 0);
		for (i = 1; i < DYNAMIC_SECTION_COUNT; i++) {
			shname[i] = (unsigned int)shstr.len;
			brkcc_buf_grow(&shstr, (int)strlen(names[i]) + 1);
			memcpy(shstr.data + shstr.len, names[i],
			       strlen(names[i]) + 1);
			shstr.len += (int)strlen(names[i]) + 1;
		}
		shname[0] = 0;
		str_off = data_end;
		shoff = align_up(data_end + (unsigned long)shstr.len, 8,
				 "section headers");
		total = shoff + (unsigned long)DYNAMIC_SECTION_COUNT * 64;
		if (total > (unsigned long)INT_MAX)
			brkcc_fatal("program too large");
		file = brkcc_xcalloc(1, (size_t)total);
		memcpy(file + TEXT_FILE_OFF, text, (size_t)text_total);
		memcpy(file + rodata_file_off, rodata, (size_t)rodata_total);
		memcpy(file + data_file_off, data, (size_t)data_blob_len);
		memcpy(file + str_off, shstr.data, (size_t)shstr.len);
		file_len = total;
		file_shoff = shoff;
		file_shnum = DYNAMIC_SECTION_COUNT;
		sh = file + shoff;
		for (i = 0; i < DYNAMIC_SECTION_COUNT; i++) {
			unsigned int type = SHT_PROGBITS;
			unsigned long flags = SHF_ALLOC;
			unsigned long off = 0;
			unsigned long addr = 0;
			unsigned long size = 0;
			unsigned long align = 1;
			unsigned long entsize = 0;
			unsigned int link = 0;
			unsigned int info = 0;

			switch (i) {
			case 1: /* .text */
				flags = SHF_ALLOC | SHF_EXECINSTR;
				off = TEXT_FILE_OFF;
				addr = text_section_base;
				size = text_units;
				align = 16;
				break;
			case 2: /* .plt */
				flags = SHF_ALLOC | SHF_EXECINSTR;
				off = TEXT_FILE_OFF + plt_off;
				addr = plt_base;
				size = (unsigned long)link_nplts * 16;
				align = 16;
				break;
			case 3: /* .rodata */
				off = rodata_file_off;
				addr = rodata_section_base;
				size = rodata_user;
				align = 16;
				break;
			case 4: /* .interp */
				if (dynamic_interp) {
					off = rodata_file_off + interp_off;
					addr = interp_addr;
					size = interp_len;
				}
				break;
			case 5: /* .dynsym */
				off = rodata_file_off + dynsym_off;
				addr = dynsym_addr;
				size = dynsym_len;
				align = 8;
				entsize = 24;
				link = 6;
				info = 1;
				type = SHT_DYNSYM;
				break;
			case 6: /* .dynstr */
				off = rodata_file_off + dynstr_off;
				addr = dynstr_addr;
				size = dynstr_len;
				type = SHT_STRTAB;
				break;
			case 7: /* .hash */
				off = rodata_file_off + hash_off;
				addr = hash_addr;
				size = hash_len;
				align = 8;
				link = 5;
				type = SHT_HASH;
				break;
			case 8: /* .rela.dyn */
				off = rodata_file_off + rela_dyn_off;
				addr = rela_dyn_addr;
				size = (unsigned long)link_ndyn_rels * 24;
				align = 8;
				entsize = 24;
				link = 5;
				type = SHT_RELA;
				break;
			case 9: /* .rela.plt */
				off = rodata_file_off + rela_plt_off;
				addr = rela_plt_addr;
				size = (unsigned long)link_nplt_rels * 24;
				align = 8;
				entsize = 24;
				link = 5;
				type = SHT_RELA;
				break;
			case 10: /* .dynamic */
				off = rodata_file_off + dynamic_off;
				addr = dynamic_addr;
				size = (unsigned long)dyn_count * 16;
				align = 8;
				entsize = 16;
				link = 6;
				type = SHT_DYNAMIC;
				break;
			case 11: /* .data */
				flags = SHF_ALLOC | SHF_WRITE;
				off = data_file_off;
				addr = data_section_base;
				size = data_len;
				align = 16;
				break;
			case 12: /* .init_array */
				flags = SHF_ALLOC | SHF_WRITE;
				off = data_file_off + init_off;
				addr = data_section_base + init_off;
				size = init_len;
				align = 8;
				entsize = 8;
				type = SHT_INIT_ARRAY;
				break;
			case 13: /* .fini_array */
				flags = SHF_ALLOC | SHF_WRITE;
				off = data_file_off + fini_off;
				addr = data_section_base + fini_off;
				size = fini_len;
				align = 8;
				entsize = 8;
				type = SHT_FINI_ARRAY;
				break;
			case 14: /* .got */
				flags = SHF_ALLOC | SHF_WRITE;
				off = data_file_off + got_off;
				addr = got_base;
				size = (unsigned long)(got_count +
						       2 * tls_gd_count +
						       link_nplts) * 8;
				align = 8;
				break;
			case 15: /* .tdata */
				flags = SHF_ALLOC | SHF_WRITE | SHF_TLS;
				off = data_file_off + tdata_off;
				addr = data_section_base + tdata_off;
				size = tdata_len;
				align = tdata_align;
				break;
			case 16: /* .tbss */
				flags = SHF_ALLOC | SHF_WRITE | SHF_TLS;
				off = data_file_off + data_blob_len;
				addr = data_section_base + data_blob_len;
				size = tbss_off;
				align = tbss_align;
				type = SHT_NOBITS;
				break;
			case 17: /* .bss */
				flags = SHF_ALLOC | SHF_WRITE;
				off = data_file_off + data_blob_len;
				addr = bss_section_base;
				size = bss_off;
				align = section_align(BRKCC_SEC_BSS);
				type = SHT_NOBITS;
				break;
			case 18: /* .shstrtab */
				flags = 0;
				off = str_off;
				size = (unsigned long)shstr.len;
				type = SHT_STRTAB;
				break;
			default:
				break;
			}
			sh = file + shoff + (unsigned long)i * 64;
			put32(sh + 0, shname[i]);
			put32(sh + 4, type);
			put64(sh + 8, flags);
			put64(sh + 16, addr);
			put64(sh + 24, off);
			put64(sh + 32, size);
			put32(sh + 40, link);
			put32(sh + 44, info);
			put64(sh + 48, align);
			put64(sh + 56, entsize);
		}
		/* e_shoff/e_shnum/e_shstrndx were patched above. */
		free(shstr.data);
	}

	file[0] = 0x7f;
	file[1] = 'E';
	file[2] = 'L';
	file[3] = 'F';
	file[4] = 2;
	file[5] = 1;
	file[6] = 1;
	put16(file + 16, 3);
	put16(file + 18, EM_RISCV);
	put32(file + 20, 1);
	put64(file + 24, shared_mode ? 0 : entry);
	put64(file + 32, 64);
	put64(file + 40, file_shoff);
	for (u = brkcc_units; u; u = u->next) {
		if (u->uses_rvc) {
			out_flags |= 1;
			break;
		}
	}
	put32(file + 48, out_flags);
	put16(file + 52, 64);
	put16(file + 54, 56);
	has_tls = tdata_len != 0 || tbss_off != 0;
	phnum = 4 + 1 + (dynamic_interp ? 1 : 0) + (has_tls ? 1 : 0) +
		(shared_mode ? 0 : 1);
	put16(file + 56, phnum);
	put16(file + 58, 64);
	put16(file + 60, file_shnum);
	put16(file + 62, 18);

	ph = file + 64;
	if (!shared_mode) {
		put32(ph + 0, 6); /* PT_PHDR */
		put32(ph + 4, 4);
		put64(ph + 8, 64);
		put64(ph + 16, 64);
		put64(ph + 24, 64);
		put64(ph + 32, (unsigned long)phnum * 56);
		put64(ph + 40, (unsigned long)phnum * 56);
		put64(ph + 48, 8);
		ph += 56;
	}
	put32(ph + 0, 1);
	put32(ph + 4, 5);
	put64(ph + 8, 0);
	put64(ph + 16, 0);
	put64(ph + 24, 0);
	put64(ph + 32, rodata_file_off);
	put64(ph + 40, rodata_file_off);
	put64(ph + 48, 0x1000);
	ph += 56;
	put32(ph + 0, 1);
	put32(ph + 4, 4);
	put64(ph + 8, rodata_file_off);
	put64(ph + 16, rodata_section_base);
	put64(ph + 24, rodata_section_base);
	put64(ph + 32, rodata_total);
	put64(ph + 40, rodata_total);
	put64(ph + 48, 0x1000);
	ph += 56;
	put32(ph + 0, 1);
	put32(ph + 4, 6);
	put64(ph + 8, data_file_off);
	put64(ph + 16, data_section_base);
	put64(ph + 24, data_section_base);
	put64(ph + 32, data_blob_len);
	put64(ph + 40, mem_len - data_file_off);
	put64(ph + 48, 0x1000);
	ph += 56;
	put32(ph + 0, 2);
	put32(ph + 4, 4);
	put64(ph + 8, rodata_file_off + dynamic_off);
	put64(ph + 16, dynamic_addr);
	put64(ph + 24, dynamic_addr);
	put64(ph + 32, (unsigned long)dyn_count * 16);
	put64(ph + 40, (unsigned long)dyn_count * 16);
	put64(ph + 48, 8);
	ph += 56;
	if (dynamic_interp) {
		put32(ph + 0, 3);
		put32(ph + 4, 4);
		put64(ph + 8, rodata_file_off + interp_off);
		put64(ph + 16, interp_addr);
		put64(ph + 24, interp_addr);
		put64(ph + 32, interp_len);
		put64(ph + 40, interp_len);
		put64(ph + 48, 1);
		ph += 56;
	}
	if (has_tls) {
		put32(ph + 0, 7);
		put32(ph + 4, 4);
		put64(ph + 8, data_file_off + tdata_off);
		put64(ph + 16, data_section_base + tdata_off);
		put64(ph + 24, data_section_base + tdata_off);
		put64(ph + 32, tdata_len);
		put64(ph + 40, tls_tbss_base + tbss_off);
		put64(ph + 48, tbss_align);
		ph += 56;
	}
	put32(ph + 0, 0x6474e551);
	put32(ph + 4, 6);
	put64(ph + 8, 0);
	put64(ph + 16, 0);
	put64(ph + 24, 0);
	put64(ph + 32, 0);
	put64(ph + 40, 0);
	put64(ph + 48, 0x10);

	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
	if (fd < 0)
		brkcc_fatal("cannot open output file '%s'", path);
	written = 0;
	while (written < (int)file_len) {
		ssize_t n = write(fd, file + written,
				  (size_t)((int)file_len - written));

		if (n <= 0)
			brkcc_fatal("write failed");
		written += (int)n;
	}
	close(fd);
	chmod(path, 0755);
	free(file);
	free(text);
	free(rodata);
	free(data);
}

void brkcc_link_and_write(const char *path)
{
	struct brkcc_unit *u;
	struct brkcc_sym *s;
	struct link_sym *l;
	unsigned long sec_len[BRKCC_SEC_COUNT];
	unsigned long text_off;
	unsigned long rodata_off;
	unsigned long data_len;
	unsigned long init_len;
	unsigned long fini_len;
	unsigned long tdata_len;
	unsigned long bss_off;
	unsigned long tbss_off;
	unsigned long init_off;
	unsigned long fini_off;
	unsigned long tdata_off;
	unsigned long got_off;
	unsigned long data_blob_len;
	unsigned long pie_rela_off = 0;
	unsigned long pie_dyn_off = 0;
	unsigned long pie_rela_len = 0;
	unsigned long pie_dyn_len = 0;
	unsigned long pie_rela_addr = 0;
	unsigned long pie_dyn_addr = 0;
	unsigned long image_base;
	unsigned long nabs;
	unsigned long text_section_base;
	unsigned long rodata_section_base;
	unsigned long data_section_base;
	unsigned long data_file_off;
	unsigned long rodata_file_off;
	unsigned long bss_section_base;
	unsigned long file_len;
	unsigned long mem_len;
	unsigned long entry;
	unsigned long tdata_align;
	unsigned long tbss_align;
	unsigned long tls_tbss_base;
	unsigned int out_flags = EF_RISCV_FLOAT_ABI_DOUBLE;
	unsigned int phnum = 4;
	int has_tls;
	unsigned char *text;
	unsigned char *rodata;
	unsigned char *data;
	unsigned char *file;
	unsigned char *ph;
	int fd;
	int written;
	int sec;

	if (shared_mode || dynamic_interp) {
		brkcc_link_dynamic(path);
		return;
	}
	if (pie_mode && brkcc_cc_hosted)
		brkcc_fatal("hosted PIE is not supported (libc is not compiled with -fpic)");
	if (pie_mode)
		brkcc_set_pic_mode(true);
	if (!brkcc_cc_hosted || runtime_refs_needed())
		ensure_runtime_unit();
	if (!have_defined_text("_start"))
		ensure_start_unit();

	link_syms = NULL;
	layout_sections();
	for (sec = 0; sec < BRKCC_SEC_COUNT; sec++)
		sec_len[sec] = out_sec_addr[sec];
	text_off = sec_len[BRKCC_SEC_TEXT];
	rodata_off = sec_len[BRKCC_SEC_RODATA];
	data_len = sec_len[BRKCC_SEC_DATA];
	init_len = sec_len[BRKCC_SEC_INIT_ARRAY];
	fini_len = sec_len[BRKCC_SEC_FINI_ARRAY];
	tdata_len = sec_len[BRKCC_SEC_TDATA];
	bss_off = sec_len[BRKCC_SEC_BSS];
	tbss_off = sec_len[BRKCC_SEC_TBSS];

	got_count = 0;
	for (u = brkcc_units; u; u = u->next) {
		struct brkcc_reloc *r;

		for (r = u->relocs; r; r = r->next) {
			if (r->kind == BRKCC_R_GOT_HI20 ||
			    r->kind == BRKCC_R_TLS_IE_HI20)
				r->got_index = got_count++;
		}
	}
	nabs = (unsigned long)count_abs_data_relocs();
	if (pie_mode) {
		pie_reloc_cap = got_count + (int)nabs;
		pie_relocs = brkcc_xcalloc((size_t)(pie_reloc_cap > 0 ?
						     pie_reloc_cap : 1),
					   sizeof(*pie_relocs));
	}

	tdata_align = section_align(BRKCC_SEC_TDATA);
	tbss_align = section_align(BRKCC_SEC_TBSS);
	if (tdata_align < 8)
		tdata_align = 8;
	if (tbss_align < 8)
		tbss_align = 8;
	if (tdata_align > LINK_MAX_ALIGN || tbss_align > LINK_MAX_ALIGN)
		brkcc_fatal("thread-local alignment is too large");
	if (tbss_align < tdata_align)
		tbss_align = tdata_align;

	init_off = align_up(data_len, 8, "init_array");
	fini_off = align_up(init_off + init_len, 8, "fini_array");
	tdata_off = align_up(fini_off + fini_len, tdata_align, "tdata");
	got_off = align_up(tdata_off + tdata_len, 8, "GOT");
	if (pie_mode) {
		pie_rela_len = (nabs + (unsigned long)got_count) * 24;
		pie_rela_off = align_up(got_off +
						(unsigned long)got_count * 8,
					8, "rela.dyn");
		pie_dyn_len = 4 * 16;
		pie_dyn_off = align_up(pie_rela_off + pie_rela_len, 8,
				       "dynamic");
		data_blob_len = pie_dyn_off + pie_dyn_len;
	} else {
		data_blob_len = got_off + (unsigned long)got_count * 8;
	}
	if (data_blob_len > LINK_MAX_SECTION)
		brkcc_fatal("program too large");

	image_base = pie_mode ? 0 : USER_BASE;
	text_section_base = image_base + TEXT_FILE_OFF;
	rodata_file_off = align_up(TEXT_FILE_OFF + text_off, 0x1000,
				   "rodata file offset");
	rodata_section_base = image_base + rodata_file_off;
	data_file_off = align_up(rodata_file_off + rodata_off, 0x1000,
				 "data file offset");
	data_section_base = image_base + data_file_off;
	bss_section_base = align_up(data_section_base + data_blob_len, 0x1000,
				    "bss section");
	tls_tbss_base = align_up(tdata_len, tbss_align, "tbss");
	mem_len = bss_section_base + bss_off + tbss_off;
	if (mem_len > (unsigned long)0x8000000000UL)
		brkcc_fatal("program too large");

	out_sec_addr[BRKCC_SEC_TEXT] = text_section_base;
	out_sec_addr[BRKCC_SEC_RODATA] = rodata_section_base;
	out_sec_addr[BRKCC_SEC_DATA] = data_section_base;
	out_sec_addr[BRKCC_SEC_INIT_ARRAY] = data_section_base + init_off;
	out_sec_addr[BRKCC_SEC_FINI_ARRAY] = data_section_base + fini_off;
	out_sec_addr[BRKCC_SEC_TDATA] = data_section_base + tdata_off;
	out_sec_addr[BRKCC_SEC_BSS] = bss_section_base;
	out_sec_addr[BRKCC_SEC_TBSS] = bss_section_base + bss_off;
	got_base = data_section_base + got_off;
	if (pie_mode) {
		pie_rela_addr = data_section_base + pie_rela_off;
		pie_dyn_addr = data_section_base + pie_dyn_off;
	}
	link_image_base = image_base;
	link_pie_mode = pie_mode;
	npie_relocs = 0;

	for (u = brkcc_units; u; u = u->next) {
		for (s = u->syms; s; s = s->next)
			link_define(s);
	}
	for (u = brkcc_units; u; u = u->next) {
		for (s = u->syms; s; s = s->next) {
			if (!s->defined)
				continue;
			if (s->sec == BRKCC_SEC_TDATA)
				s->addr = unit_sec_base(u, s->sec) +
					  (unsigned long)s->offset;
			else if (s->sec == BRKCC_SEC_TBSS)
				s->addr = tls_tbss_base +
					  unit_sec_base(u, s->sec) +
					  (unsigned long)s->offset;
			else
				s->addr = out_sec_addr[s->sec] +
					  unit_sec_base(u, s->sec) +
					  (unsigned long)s->offset;
		}
	}
	link_define_abs("__init_array_start", out_sec_addr[BRKCC_SEC_INIT_ARRAY]);
	link_define_abs("__init_array_end",
			out_sec_addr[BRKCC_SEC_INIT_ARRAY] + init_len);
	link_define_abs("__fini_array_start", out_sec_addr[BRKCC_SEC_FINI_ARRAY]);
	link_define_abs("__fini_array_end",
			out_sec_addr[BRKCC_SEC_FINI_ARRAY] + fini_len);
	link_define_abs("__preinit_array_start",
			out_sec_addr[BRKCC_SEC_INIT_ARRAY]);
	link_define_abs("__preinit_array_end",
			out_sec_addr[BRKCC_SEC_INIT_ARRAY]);

	for (u = brkcc_units; u; u = u->next)
		patch_unit_relocs(u, text_section_base);

	l = link_find("_start");
	if (!l)
		l = link_find("__cc_start");
	if (!l)
		brkcc_fatal("no start symbol (missing main?)");
	entry = l->sym->addr;

	text = brkcc_xcalloc(1, text_off ? (size_t)text_off : 1);
	rodata = brkcc_xcalloc(1, rodata_off ? (size_t)rodata_off : 1);
	data = brkcc_xcalloc(1, data_blob_len ? (size_t)data_blob_len : 1);
	for (u = brkcc_units; u; u = u->next) {
		if (u->code_len)
			memcpy(text + u->text_base, u->code,
			       (size_t)u->code_len);
		if (u->rodata_len)
			memcpy(rodata + u->rodata_base, u->rodata,
			       (size_t)u->rodata_len);
		if (u->data_len)
			memcpy(data + u->data_base, u->data,
			       (size_t)u->data_len);
		if (u->init_array_len)
			memcpy(data + init_off + u->init_array_base,
			       u->init_array, (size_t)u->init_array_len);
		if (u->fini_array_len)
			memcpy(data + fini_off + u->fini_array_base,
			       u->fini_array, (size_t)u->fini_array_len);
		if (u->tdata_len)
			memcpy(data + tdata_off + u->tdata_base, u->tdata,
			       (size_t)u->tdata_len);
	}
	for (u = brkcc_units; u; u = u->next) {
		struct brkcc_reloc *r;

		for (r = u->relocs; r; r = r->next) {
			unsigned long val;

			if (r->kind == BRKCC_R_TLS_IE_HI20) {
				val = add_addend(resolve_sym(r->sym),
						 r->addend, "TLS",
						 r->sym->name);
				put64(data + got_off +
					      (unsigned long)r->got_index * 8,
				      val);
				continue;
			}
			if (r->kind != BRKCC_R_GOT_HI20)
				continue;
			val = add_addend(resolve_sym(r->sym), r->addend,
					 "GOT", r->sym->name);
			if (pie_mode && !weak_undefined(r->sym)) {
				add_pie_reloc(got_base +
						      (unsigned long)r->got_index * 8,
					      val - link_image_base);
				val = 0;
			}
			put64(data + got_off + (unsigned long)r->got_index * 8,
			      val);
		}
	}

	if (pie_mode) {
		for (unsigned long i = 0; i < (unsigned long)npie_relocs; i++) {
			unsigned long at = pie_rela_off + i * 24;

			put64(data + at, pie_relocs[i].offset);
			put64(data + at + 8, 3); /* R_RISCV_RELATIVE */
			put64(data + at + 16, pie_relocs[i].addend);
		}
		put64(data + pie_dyn_off + 0, 7); /* DT_RELA */
		put64(data + pie_dyn_off + 8, npie_relocs ?
					      pie_rela_addr : 0);
		put64(data + pie_dyn_off + 16, 8); /* DT_RELASZ */
		put64(data + pie_dyn_off + 24, (unsigned long)npie_relocs * 24);
		put64(data + pie_dyn_off + 32, 9); /* DT_RELAENT */
		put64(data + pie_dyn_off + 40, 24);
		put64(data + pie_dyn_off + 48, 0); /* DT_NULL */
		put64(data + pie_dyn_off + 56, 0);
	}

	file_len = data_file_off + data_blob_len;
	if (file_len > (unsigned long)INT_MAX)
		brkcc_fatal("program too large");
	file = brkcc_xcalloc(1, (size_t)file_len);
	memcpy(file + TEXT_FILE_OFF, text, (size_t)text_off);
	memcpy(file + rodata_file_off, rodata, (size_t)rodata_off);
	memcpy(file + data_file_off, data, (size_t)data_blob_len);

	file[0] = 0x7f;
	file[1] = 'E';
	file[2] = 'L';
	file[3] = 'F';
	file[4] = 2;
	file[5] = 1;
	file[6] = 1;
	put16(file + 16, pie_mode ? 3 : 2);
	put16(file + 18, EM_RISCV);
	put32(file + 20, 1);
	put64(file + 24, entry);
	put64(file + 32, 64);
	put64(file + 40, 0);
	for (u = brkcc_units; u; u = u->next) {
		if (u->uses_rvc) {
			out_flags |= 1;
			break;
		}
	}
	put32(file + 48, out_flags);
	put16(file + 52, 64);
	put16(file + 54, 56);
	has_tls = tdata_len != 0 || tbss_off != 0;
	if (has_tls)
		phnum++;
	if (pie_mode)
		phnum++;
	put16(file + 56, phnum);
	put16(file + 58, 0);
	put16(file + 60, 0);
	put16(file + 62, 0);

	ph = file + 64;
	put32(ph + 0, 1);
	put32(ph + 4, 5);
	put64(ph + 8, 0);
	put64(ph + 16, image_base);
	put64(ph + 24, image_base);
	put64(ph + 32, rodata_file_off);
	put64(ph + 40, rodata_file_off);
	put64(ph + 48, 0x1000);
	ph += 56;
	put32(ph + 0, 1);
	put32(ph + 4, 4);
	put64(ph + 8, rodata_file_off);
	put64(ph + 16, rodata_section_base);
	put64(ph + 24, rodata_section_base);
	put64(ph + 32, rodata_off);
	put64(ph + 40, rodata_off);
	put64(ph + 48, 0x1000);
	ph += 56;
	put32(ph + 0, 1);
	put32(ph + 4, 6);
	put64(ph + 8, data_file_off);
	put64(ph + 16, data_section_base);
	put64(ph + 24, data_section_base);
	put64(ph + 32, data_blob_len);
	put64(ph + 40, mem_len - data_file_off);
	put64(ph + 48, 0x1000);
	ph += 56;
	if (pie_mode) {
		put32(ph + 0, 2); /* PT_DYNAMIC */
		put32(ph + 4, 6);
		put64(ph + 8, data_file_off + pie_dyn_off);
		put64(ph + 16, pie_dyn_addr);
		put64(ph + 24, pie_dyn_addr);
		put64(ph + 32, pie_dyn_len);
		put64(ph + 40, pie_dyn_len);
		put64(ph + 48, 8);
		ph += 56;
	}
	if (has_tls) {
		put32(ph + 0, 7);
		put32(ph + 4, 4);
		put64(ph + 8, data_file_off + tdata_off);
		put64(ph + 16, data_section_base + tdata_off);
		put64(ph + 24, data_section_base + tdata_off);
		put64(ph + 32, tdata_len);
		put64(ph + 40, tls_tbss_base + tbss_off);
		put64(ph + 48, tbss_align);
		ph += 56;
	}
	put32(ph + 0, 0x6474e551);
	put32(ph + 4, 6);
	put64(ph + 8, 0);
	put64(ph + 16, 0);
	put64(ph + 24, 0);
	put64(ph + 32, 0);
	put64(ph + 40, 0);
	put64(ph + 48, 0x10);

	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
	if (fd < 0)
		brkcc_fatal("cannot open output file '%s'", path);
	written = 0;
	while (written < (int)file_len) {
		ssize_t n = write(fd, file + written,
				  (size_t)((int)file_len - written));

		if (n <= 0)
			brkcc_fatal("write failed");
		written += (int)n;
	}
	close(fd);
	chmod(path, 0755);
	free(file);
	free(text);
	free(rodata);
	free(data);
}

/* ------------------------------------------------------------------ */
/* archive search used by the ld driver                                */
/* ------------------------------------------------------------------ */

static char **lib_dirs;
static int nlib_dirs;
static char **lib_names;
static int nlib_names;

void brkcc_ld_add_lib_dir(const char *dir)
{
	lib_dirs =
		brkcc_xrealloc(lib_dirs, (size_t)(nlib_dirs + 1) * sizeof(*lib_dirs));
	lib_dirs[nlib_dirs++] = brkcc_xstrdup(dir);
}

void brkcc_ld_add_library(const char *name)
{
	lib_names = brkcc_xrealloc(lib_names,
			     (size_t)(nlib_names + 1) * sizeof(*lib_names));
	lib_names[nlib_names++] = brkcc_xstrdup(name);
}

static bool global_defined(const char *name)
{
	struct brkcc_unit *u;

	for (u = brkcc_units; u; u = u->next) {
		struct brkcc_sym *s;

		for (s = u->syms; s; s = s->next) {
			if (s->defined && !s->is_static && !s->is_weak &&
			    s->name && !strcmp(s->name, name))
				return true;
		}
	}
	return false;
}

static char *library_path(const char *dir, const char *name)
{
	size_t n = strlen(dir) + strlen(name) + 6;
	char *path = brkcc_xmalloc(n);

	strcpy(path, dir);
	strcat(path, "/lib");
	strcat(path, name);
	strcat(path, ".a");
	return path;
}

static char *find_library(const char *name)
{
	static const char *const defaults[] = {
		"/usr/lib",
		"/usr/local/lib",
		"/lib",
	};
	char *path;
	int i;
	int j;

	for (j = 0; j < nlib_dirs; j++) {
		path = library_path(lib_dirs[j], name);
		if (brkcc_open_archive(path))
			return path;
		free(path);
	}
	for (i = 0; i < (int)(sizeof(defaults) / sizeof(defaults[0])); i++) {
		path = library_path(defaults[i], name);
		if (brkcc_open_archive(path))
			return path;
		free(path);
	}
	brkcc_fatal("cannot find -l%s", name);
	return NULL;
}

static char *shared_library_path(const char *dir, const char *name)
{
	size_t n = strlen(dir) + strlen(name) + 8;
	char *path = brkcc_xmalloc(n);

	strcpy(path, dir);
	strcat(path, "/lib");
	strcat(path, name);
	strcat(path, ".so");
	return path;
}

static char *find_shared_library(const char *name)
{
	static const char *const defaults[] = {
		"/usr/lib",
		"/usr/local/lib",
		"/lib",
	};
	char *path;
	int i;
	int j;

	for (j = 0; j < nlib_dirs; j++) {
		path = shared_library_path(lib_dirs[j], name);
		if (access(path, R_OK) == 0)
			return path;
		free(path);
	}
	for (i = 0; i < (int)(sizeof(defaults) / sizeof(defaults[0])); i++) {
		path = shared_library_path(defaults[i], name);
		if (access(path, R_OK) == 0)
			return path;
		free(path);
	}
	return NULL;
}

void brkcc_ld_resolve_libraries(void)
{
	struct brkcc_archive **ars;
	bool progress;
	int i;

	if (shared_mode || dynamic_interp) {
		for (i = 0; i < nlib_names; i++) {
			char *path = find_shared_library(lib_names[i]);
			const char *base;

			if (!path) {
				static const char *const musl_stubs[] = {
					"gcc", "m", "dl", "pthread", "rt",
					"util", "xnet", "crypt", "resolv",
				};
				unsigned int k;
				bool stub = false;

				for (k = 0;
				     k < sizeof(musl_stubs) / sizeof(musl_stubs[0]);
				     k++) {
					if (!strcmp(lib_names[i], musl_stubs[k])) {
						stub = true;
						break;
					}
				}
				if (stub)
					continue;
				brkcc_fatal("cannot find shared -l%s", lib_names[i]);
			}
			base = strrchr(path, '/');
			add_needed_name(base ? base + 1 : path);
			free(path);
		}
		return;
	}

	if (nlib_names == 0)
		return;
	ars = brkcc_xcalloc((size_t)nlib_names, sizeof(*ars));
	for (i = 0; i < nlib_names; i++) {
		char *path = find_library(lib_names[i]);

		ars[i] = brkcc_open_archive(path);
		free(path);
	}

	/*
	 * Prefer the conventional _start when a library provides one: this is
	 * what makes libc's exit()/stdio cleanup run.  A program that defines
	 * its own _start keeps it, and freestanding links fall back to the
	 * compiler-generated __cc_start.
	 */
	if (!global_defined("_start")) {
		for (i = 0; i < nlib_names; i++) {
			if (brkcc_archive_load_symbol(ars[i], "_start"))
				break;
		}
	}

	progress = true;
	while (progress) {
		struct brkcc_unit *u;

		progress = false;
		for (u = brkcc_units; u; u = u->next) {
			struct brkcc_sym *s;

			for (s = u->syms; s; s = s->next) {
				if (s->defined || s->is_static ||
				    global_defined(s->name))
					continue;
				for (i = 0; i < nlib_names; i++) {
					if (brkcc_archive_load_symbol(ars[i],
								s->name)) {
						progress = true;
						goto next_pass;
					}
				}
			}
		}
next_pass:;
	}
}
