#include <libbrkcc.h>

#include <limits.h>

/*
 * Standard ELF64 little-endian RISC-V relocatable object support.
 *
 * `-c` writes these objects.  The CCO2/CCO1 formats remain readable (and can
 * still be written with --cco2-object for compatibility tests), but ELF is
 * the canonical external representation from this point on.
 */

#define EI_NIDENT 16

#define ET_REL 1
#define EM_RISCV 243
#define EF_RISCV_FLOAT_ABI_DOUBLE 4

#define SHT_NULL 0
#define SHT_PROGBITS 1
#define SHT_SYMTAB 2
#define SHT_STRTAB 3
#define SHT_RELA 4
#define SHT_NOBITS 8
#define SHT_RISCV_ATTRIBUTES 0x70000003

#define SHF_WRITE 0x1
#define SHF_ALLOC 0x2
#define SHF_EXECINSTR 0x4
#define SHF_INFO_LINK 0x40

#define SHN_UNDEF 0
#define SHN_ABS 0xfff1
#define SHN_COMMON 0xfff2

#define STB_LOCAL 0
#define STB_GLOBAL 1
#define STB_WEAK 2
#define STT_NOTYPE 0
#define STT_OBJECT 1
#define STT_FUNC 2
#define STT_SECTION 3
#define STT_FILE 4

#define R_RISCV_32 1
#define R_RISCV_64 2
#define R_RISCV_32_PCREL 57
#define R_RISCV_TPREL_ADD 32
#define R_RISCV_SET8 54
#define R_RISCV_SET16 55
#define R_RISCV_SET32 56
#define R_RISCV_BRANCH 16
#define R_RISCV_JAL 17
#define R_RISCV_CALL 18
#define R_RISCV_CALL_PLT 19
#define R_RISCV_GOT_HI20 20
#define R_RISCV_TLS_GD_HI20 22
#define R_RISCV_TLS_GOT_HI20 21
#define R_RISCV_PCREL_HI20 23
#define R_RISCV_PCREL_LO12_I 24
#define R_RISCV_PCREL_LO12_S 25
#define R_RISCV_HI20 26
#define R_RISCV_LO12_I 27
#define R_RISCV_LO12_S 28
#define R_RISCV_TPREL_HI20 29
#define R_RISCV_TPREL_LO12_I 30
#define R_RISCV_TPREL_LO12_S 31
#define R_RISCV_ADD8 33
#define R_RISCV_ADD16 34
#define R_RISCV_ADD32 35
#define R_RISCV_ADD64 36
#define R_RISCV_SUB8 37
#define R_RISCV_SUB16 38
#define R_RISCV_SUB32 39
#define R_RISCV_SUB64 40
#define R_RISCV_ALIGN 43
#define R_RISCV_RVC_BRANCH 44
#define R_RISCV_RVC_JUMP 45
#define R_RISCV_RELAX 51

#define ELF_MAX_BYTES 0x40000000

enum {
	SH_NULL = 0,
	SH_TEXT,
	SH_DATA,
	SH_BSS,
	SH_RELA_TEXT,
	SH_RELA_DATA,
	SH_SYMTAB,
	SH_STRTAB,
	SH_ATTR,
	SH_NOTE,
	SH_SHSTRTAB,
	SH_COUNT,
};

static void elf_put16(unsigned char *p, unsigned int v)
{
	p[0] = (unsigned char)(v & 0xff);
	p[1] = (unsigned char)((v >> 8) & 0xff);
}

static void elf_put32(unsigned char *p, unsigned long v)
{
	p[0] = (unsigned char)(v & 0xff);
	p[1] = (unsigned char)((v >> 8) & 0xff);
	p[2] = (unsigned char)((v >> 16) & 0xff);
	p[3] = (unsigned char)((v >> 24) & 0xff);
}

static void elf_put64(unsigned char *p, unsigned long v)
{
	int i;

	for (i = 0; i < 8; i++)
		p[i] = (unsigned char)((v >> (i * 8)) & 0xff);
}

static unsigned int elf_str_add(struct brkcc_buf *b, const char *s)
{
	size_t n;
	unsigned int off;

	if (!s)
		brkcc_fatal("internal error: ELF symbol without a name");
	n = strlen(s);
	off = (unsigned int)b->len;
	if ((unsigned long)b->len + n + 1 > 0xffffffffUL)
		brkcc_fatal("ELF string table too large");
	brkcc_buf_grow(b, (int)n + 1);
	memcpy(b->data + b->len, s, n);
	b->len += (int)n;
	brkcc_buf_byte(b, 0);
	return off;
}

static int elf_sym_alignment(struct brkcc_sym *s)
{
	if (s->align <= 0 || s->align > 4096)
		brkcc_fatal("internal error: bad alignment for symbol '%s'", s->name);
	if (s->align & (s->align - 1))
		brkcc_fatal("internal error: non-power-of-two alignment for symbol '%s'",
		      s->name);
	return s->align;
}

static unsigned long elf_section_align(struct brkcc_unit *u, int sec)
{
	unsigned long a = 1;
	struct brkcc_sym *s;

	for (s = u->syms; s; s = s->next) {
		unsigned long sa;

		if (!s->defined || s->sec != sec)
			continue;
		sa = (unsigned long)elf_sym_alignment(s);
		if (sa > a)
			a = sa;
	}
	return a;
}


static void elf_append(struct brkcc_buf *b, const void *p, int n)
{
	if (n < 0 || b->len < 0 || b->len > ELF_MAX_BYTES ||
	    n > ELF_MAX_BYTES - b->len)
		brkcc_fatal("ELF object too large");
	brkcc_buf_grow(b, n);
	if (n)
		memcpy(b->data + b->len, p, (size_t)n);
	b->len += n;
}

static void elf_rela(struct brkcc_buf *b, unsigned long off, unsigned int type,
		     unsigned int symidx, long addend)
{
	brkcc_buf_u64(b, off);
	brkcc_buf_u64(b, ((unsigned long)symidx << 32) | (unsigned long)type);
	brkcc_buf_u64(b, (unsigned long)addend);
	if (b->len > ELF_MAX_BYTES)
		brkcc_fatal("ELF object too large");
}

static void write_elf_bytes(const char *path, const unsigned char *buf,
			    int len, int mode)
{
	int fd;
	int off = 0;

	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
	if (fd < 0)
		brkcc_fatal("cannot open '%s'", path);
	while (off < len) {
		ssize_t n = write(fd, buf + off, (size_t)(len - off));

		if (n <= 0)
			brkcc_fatal("write failed");
		off += (int)n;
	}
	close(fd);
	chmod(path, mode);
}

#define SHF_TLS 0x400
#define STT_TLS 6
#define MAX_OUT_SEC 64

struct out_sec {
	const char *name;
	unsigned int type;
	unsigned long flags;
	unsigned long align;
	unsigned long entsize;
	unsigned int link;
	unsigned int info;
	unsigned long size;
	unsigned char *data;
	struct brkcc_buf owned;
	int kind; /* BRKCC_SEC_* for allocatable sections, -1 otherwise */
	unsigned long off;
	unsigned int name_off;
	unsigned int shndx;
};

static struct out_sec *add_out_sec(struct out_sec *secs, int *n,
				   const char *name, unsigned int type,
				   unsigned long flags, unsigned long align,
				   unsigned long entsize, int kind)
{
	struct out_sec *s;

	if (*n >= MAX_OUT_SEC)
		brkcc_fatal("too many ELF sections");
	s = &secs[(*n)++];
	memset(s, 0, sizeof(*s));
	s->name = name;
	s->type = type;
	s->flags = flags;
	s->align = align ? align : 1;
	s->entsize = entsize;
	s->kind = kind;
	brkcc_buf_init(&s->owned);
	return s;
}

static void elf_sym_put(struct brkcc_buf *symtab, unsigned int name,
			unsigned int info, unsigned int other,
			unsigned int shndx, unsigned long value,
			unsigned long size)
{
	brkcc_buf_u32(symtab, name);
	brkcc_buf_byte(symtab, (int)(info & 0xff));
	brkcc_buf_byte(symtab, (int)(other & 0xff));
	brkcc_buf_byte(symtab, (int)(shndx & 0xff));
	brkcc_buf_byte(symtab, (int)((shndx >> 8) & 0xff));
	brkcc_buf_u64(symtab, value);
	brkcc_buf_u64(symtab, size);
}

void brkcc_write_elf_object(const char *path, struct brkcc_unit *u)
{
	struct out_sec secs[MAX_OUT_SEC];
	struct brkcc_buf rela[BRKCC_SEC_COUNT];
	bool has_rela[BRKCC_SEC_COUNT];
	struct brkcc_buf symtab;
	struct brkcc_buf strtab;
	struct brkcc_buf attr;
	struct brkcc_buf shstrtab;
	struct brkcc_sym **arr;
	int *symidx;
	struct brkcc_sym *s;
	struct brkcc_reloc *r;
	struct brkcc_data_reloc *dr;
	unsigned long shname[64];
	unsigned long e_shoff;
	unsigned int first_global;
	int nsecs = 0;
	int nsyms = 0;
	int nlocal = 0;
	int nrela_secs = 0;
	int i;
	int sec;
	int strtab_idx;
	int shstrtab_idx;

	if (!u)
		brkcc_fatal("internal error: invalid unit");

	for (sec = 0; sec < BRKCC_SEC_COUNT; sec++) {
		int len;

		brkcc_unit_section(u, sec, &len);
		brkcc_buf_init(&rela[sec]);
		has_rela[sec] = false;
	}

	for (s = u->syms; s; s = s->next) {
		if (nsyms == INT_MAX)
			brkcc_fatal("too many symbols in object");
		if (s->is_static)
			nlocal++;
		nsyms++;
	}
	first_global = (unsigned int)(1 + BRKCC_SEC_COUNT + nlocal);

	arr = brkcc_xcalloc((size_t)(nsyms > 0 ? nsyms : 1), sizeof(*arr));
	symidx = brkcc_xcalloc((size_t)(nsyms > 0 ? nsyms : 1), sizeof(*symidx));
	i = 0;
	for (s = u->syms; s; s = s->next)
		arr[i++] = s;
	{
		int li = 1 + BRKCC_SEC_COUNT;
		unsigned int gi = first_global;

		for (i = 0; i < nsyms; i++)
			symidx[i] = arr[i]->is_static ? li++ : (int)gi++;
	}

	brkcc_buf_init(&strtab);
	brkcc_buf_byte(&strtab, 0);
	brkcc_buf_init(&symtab);
	brkcc_buf_pad(&symtab, 24);
	for (i = 0; i < BRKCC_SEC_COUNT; i++)
		elf_sym_put(&symtab, 0, (STB_LOCAL << 4) | STT_SECTION, 0,
			    (unsigned int)(1 + i), 0, 0);

	for (i = 0; i < nsyms; i++) {
		unsigned int info;
		unsigned int shndx = 0;
		unsigned long value = 0;
		unsigned long size = 0;

		s = arr[i];
		if (!s->is_static)
			continue;
		info = (STB_LOCAL << 4) |
		       (s->is_label ? STT_NOTYPE :
			s->sec == BRKCC_SEC_TEXT ? STT_FUNC :
			(brkcc_section_is_tls(s->sec) ? STT_TLS : STT_OBJECT));
		if (s->defined) {
			if (s->sec < 0 || s->sec >= BRKCC_SEC_COUNT)
				brkcc_fatal("internal error: bad section for symbol '%s'",
					    s->name);
			shndx = (unsigned int)(1 + s->sec);
			value = (unsigned long)s->offset;
			size = (unsigned long)s->size;
		}
		elf_sym_put(&symtab, elf_str_add(&strtab, s->name), info,
			    (unsigned int)(s->visibility & 3), shndx, value,
			    size);
	}
	for (i = 0; i < nsyms; i++) {
		unsigned int info;
		unsigned int shndx = 0;
		unsigned long value = 0;
		unsigned long size = 0;

		s = arr[i];
		if (s->is_static)
			continue;
		info = ((s->is_weak ? STB_WEAK : STB_GLOBAL) << 4) |
		       (s->is_label ? STT_NOTYPE :
			s->sec == BRKCC_SEC_TEXT ? STT_FUNC :
			(brkcc_section_is_tls(s->sec) ? STT_TLS : STT_OBJECT));
		if (s->defined) {
			if (s->sec < 0 || s->sec >= BRKCC_SEC_COUNT)
				brkcc_fatal("internal error: bad section for symbol '%s'",
					    s->name);
			shndx = (unsigned int)(1 + s->sec);
			value = (unsigned long)s->offset;
			size = (unsigned long)s->size;
		}
		elf_sym_put(&symtab, elf_str_add(&strtab, s->name), info,
			    (unsigned int)(s->visibility & 3), shndx, value,
			    size);
	}

	for (r = u->relocs; r; r = r->next) {
		unsigned int type;
		int idx = -1;

		switch (r->kind) {
		case BRKCC_R_HI20:
			type = R_RISCV_HI20;
			break;
		case BRKCC_R_LO12I:
			type = R_RISCV_LO12_I;
			break;
		case BRKCC_R_JAL:
			type = R_RISCV_JAL;
			break;
		case BRKCC_R_BRANCH:
			type = R_RISCV_BRANCH;
			break;
		case BRKCC_R_LO12S:
			type = R_RISCV_LO12_S;
			break;
		case BRKCC_R_CALL:
			type = R_RISCV_CALL;
			break;
		case BRKCC_R_CALL_PLT:
			type = R_RISCV_CALL_PLT;
			break;
		case BRKCC_R_PCREL_HI20:
			type = R_RISCV_PCREL_HI20;
			break;
		case BRKCC_R_PCREL_LO12I:
			type = R_RISCV_PCREL_LO12_I;
			break;
		case BRKCC_R_PCREL_LO12S:
			type = R_RISCV_PCREL_LO12_S;
			break;
		case BRKCC_R_GOT_HI20:
			type = R_RISCV_GOT_HI20;
			break;
		case BRKCC_R_RVC_BRANCH:
			type = R_RISCV_RVC_BRANCH;
			break;
		case BRKCC_R_RVC_JUMP:
			type = R_RISCV_RVC_JUMP;
			break;
		case BRKCC_R_TLS_GD_HI20:
			type = R_RISCV_TLS_GD_HI20;
			break;
		case BRKCC_R_TLS_IE_HI20:
			type = R_RISCV_TLS_GOT_HI20;
			break;
		case BRKCC_R_TPREL_HI20:
			type = R_RISCV_TPREL_HI20;
			break;
		case BRKCC_R_TPREL_LO12I:
			type = R_RISCV_TPREL_LO12_I;
			break;
		case BRKCC_R_TPREL_LO12S:
			type = R_RISCV_TPREL_LO12_S;
			break;
		default:
			brkcc_fatal("internal error: bad relocation kind");
		}
		for (i = 0; i < nsyms; i++) {
			if (arr[i] == r->sym) {
				idx = symidx[i];
				break;
			}
		}
		if (idx < 0)
			brkcc_fatal("internal error: relocation target is not in the symbol table");
		elf_rela(&rela[BRKCC_SEC_TEXT], (unsigned long)r->pos, type,
			 (unsigned int)idx, r->addend);
	}
	has_rela[BRKCC_SEC_TEXT] = rela[BRKCC_SEC_TEXT].len > 0;

	for (i = 0; i < nsyms; i++) {
		s = arr[i];
		if (!s->defined)
			continue;
		if (s->sec < 0 || s->sec >= BRKCC_SEC_COUNT)
			brkcc_fatal("internal error: bad section for symbol '%s'",
				    s->name);
		if (brkcc_section_is_nobits(s->sec)) {
			if (s->drel)
				brkcc_fatal("relocation in a NOBITS section for '%s'",
					    s->name);
			continue;
		}
		for (dr = s->drel; dr; dr = dr->next) {
			unsigned long at;
			int idx = -1;
			unsigned int type;

			if (dr->offset < 0 || dr->size <= 0 ||
			    (dr->size != 1 && dr->size != 2 &&
			     dr->size != 4 && dr->size != 8) ||
			    s->size < dr->size ||
			    dr->offset > s->size - dr->size)
				brkcc_fatal("data relocation out of range for '%s'",
					    s->name);
			switch (dr->kind) {
			case BRKCC_DR_ABS:
				type = dr->size == 4 ? R_RISCV_32 : R_RISCV_64;
				break;
			case BRKCC_DR_PCREL:
				if (dr->size != 4)
					brkcc_fatal("unsupported PC-relative data relocation size for '%s'",
						    s->name);
				type = R_RISCV_32_PCREL;
				break;
			case BRKCC_DR_ADD:
				type = dr->size == 1 ? R_RISCV_ADD8 :
				       dr->size == 2 ? R_RISCV_ADD16 :
				       dr->size == 4 ? R_RISCV_ADD32 : R_RISCV_ADD64;
				break;
			case BRKCC_DR_SUB:
				type = dr->size == 1 ? R_RISCV_SUB8 :
				       dr->size == 2 ? R_RISCV_SUB16 :
				       dr->size == 4 ? R_RISCV_SUB32 : R_RISCV_SUB64;
				break;
			case BRKCC_DR_SET:
				type = dr->size == 1 ? R_RISCV_SET8 :
				       dr->size == 2 ? R_RISCV_SET16 : R_RISCV_SET32;
				break;
			default:
				brkcc_fatal("internal error: bad data relocation kind");
				type = 0;
			}
			for (int j = 0; j < nsyms; j++) {
				if (arr[j] == dr->sym) {
					idx = symidx[j];
					break;
				}
			}
			if (idx < 0)
				brkcc_fatal("internal error: data relocation target is not in the symbol table");
			at = (unsigned long)s->offset + (unsigned long)dr->offset;
			elf_rela(&rela[s->sec], at, type, (unsigned int)idx,
				 dr->addend);
			has_rela[s->sec] = true;
		}
	}
	for (dr = u->data_relocs; dr; dr = dr->next) {
		unsigned long at;
		int idx = -1;
		unsigned int type;

		if (dr->sec < 0 || dr->sec >= BRKCC_SEC_COUNT ||
		    brkcc_section_is_nobits(dr->sec))
			brkcc_fatal("internal error: bad data relocation section");
		switch (dr->kind) {
		case BRKCC_DR_ABS:
			type = dr->size == 4 ? R_RISCV_32 : R_RISCV_64;
			break;
		case BRKCC_DR_PCREL:
			type = R_RISCV_32_PCREL;
			break;
		case BRKCC_DR_ADD:
			type = dr->size == 1 ? R_RISCV_ADD8 :
			       dr->size == 2 ? R_RISCV_ADD16 :
			       dr->size == 4 ? R_RISCV_ADD32 : R_RISCV_ADD64;
			break;
		case BRKCC_DR_SUB:
			type = dr->size == 1 ? R_RISCV_SUB8 :
			       dr->size == 2 ? R_RISCV_SUB16 :
			       dr->size == 4 ? R_RISCV_SUB32 : R_RISCV_SUB64;
			break;
		case BRKCC_DR_SET:
			type = dr->size == 1 ? R_RISCV_SET8 :
			       dr->size == 2 ? R_RISCV_SET16 : R_RISCV_SET32;
			break;
		default:
			brkcc_fatal("internal error: bad data relocation kind");
			type = 0;
		}
		for (i = 0; i < nsyms; i++) {
			if (arr[i] == dr->sym) {
				idx = symidx[i];
				break;
			}
		}
		if (idx < 0)
			brkcc_fatal("internal error: data relocation target is not in the symbol table");
		at = (unsigned long)dr->offset;
		elf_rela(&rela[dr->sec], at, type, (unsigned int)idx, dr->addend);
		has_rela[dr->sec] = true;
	}
	for (sec = 0; sec < BRKCC_SEC_COUNT; sec++)
		if (has_rela[sec])
			nrela_secs++;

	{
		static const char arch[] = "rv64i2p1_m2p0_f2p2_d2p2";
		unsigned int attrs_len = 3 + (unsigned int)sizeof(arch);
		unsigned int sub_len = 4 + 1 + attrs_len;
		unsigned int vendor_len = 4 + 6 + 1 + 4 + attrs_len;

		brkcc_buf_init(&attr);
		brkcc_buf_byte(&attr, 'A');
		brkcc_buf_u32(&attr, vendor_len);
		elf_append(&attr, "riscv", 6);
		brkcc_buf_byte(&attr, 1);
		brkcc_buf_u32(&attr, sub_len);
		brkcc_buf_byte(&attr, 4);
		brkcc_buf_byte(&attr, 16);
		brkcc_buf_byte(&attr, 5);
		elf_append(&attr, arch, (int)sizeof(arch));
	}

	/* Null section. */
	add_out_sec(secs, &nsecs, "", SHT_NULL, 0, 1, 0, -1);

	for (sec = 0; sec < BRKCC_SEC_COUNT; sec++) {
		static const char *const names[BRKCC_SEC_COUNT] = {
			".text", ".rodata", ".data", ".bss",
			".init_array", ".fini_array", ".tdata", ".tbss",
		};
		unsigned long flags = SHF_ALLOC;
		unsigned int type = SHT_PROGBITS;
		unsigned long align;
		unsigned long size;
		unsigned char *data;
		struct out_sec *os;
		int len;

		data = brkcc_unit_section(u, sec, &len);
		size = (unsigned long)len;
		if (brkcc_section_is_nobits(sec)) {
			type = SHT_NOBITS;
			data = NULL;
		}
		if (sec == BRKCC_SEC_DATA ||
		    sec == BRKCC_SEC_INIT_ARRAY ||
		    sec == BRKCC_SEC_FINI_ARRAY)
			flags |= SHF_WRITE;
		if (brkcc_section_is_tls(sec))
			flags |= SHF_WRITE | SHF_TLS;
		if (brkcc_section_is_nobits(sec))
			flags &= ~SHF_EXECINSTR;
		if (sec == BRKCC_SEC_TEXT)
			flags |= SHF_EXECINSTR;
		align = elf_section_align(u, sec);
		os = add_out_sec(secs, &nsecs, names[sec], type, flags, align,
				 sec == BRKCC_SEC_INIT_ARRAY ||
				 sec == BRKCC_SEC_FINI_ARRAY ? 8 : 0,
				 sec);
		os->size = size;
		os->data = data;
	}

	for (sec = 0; sec < BRKCC_SEC_COUNT; sec++) {
		char *name;
		struct out_sec *os;
		unsigned int info;

		if (!has_rela[sec])
			continue;
		name = brkcc_xmalloc(strlen(brkcc_section_name(sec)) + 8);
		sprintf(name, ".rela%s", brkcc_section_name(sec));
		os = add_out_sec(secs, &nsecs, name, SHT_RELA, SHF_INFO_LINK,
				 8, 24, -1);
		os->owned = rela[sec];
		os->size = (unsigned long)rela[sec].len;
		os->data = rela[sec].data;
		os->entsize = 24;
		/* filled after symtab/strtab section indexes are known */
		(void)info;
	}

	{
		struct out_sec *os = add_out_sec(secs, &nsecs, ".symtab",
						 SHT_SYMTAB, 0, 8, 24, -1);

		os->size = (unsigned long)symtab.len;
		os->data = symtab.data;
	}
	strtab_idx = nsecs;
	{
		struct out_sec *os = add_out_sec(secs, &nsecs, ".strtab",
						 SHT_STRTAB, 0, 1, 0, -1);

		os->size = (unsigned long)strtab.len;
		os->data = strtab.data;
	}
	{
		struct out_sec *os = add_out_sec(secs, &nsecs,
						 ".riscv.attributes",
						 SHT_RISCV_ATTRIBUTES, 0, 1,
						 0, -1);

		os->size = (unsigned long)attr.len;
		os->data = attr.data;
	}
	add_out_sec(secs, &nsecs, ".note.GNU-stack", SHT_PROGBITS, 0, 1, 0,
		    -1);
	shstrtab_idx = nsecs;
	add_out_sec(secs, &nsecs, ".shstrtab", SHT_STRTAB, 0, 1, 0, -1);

	for (i = 0; i < nsecs; i++)
		secs[i].shndx = (unsigned int)i;
	for (i = 0; i < nsecs; i++) {
		if (secs[i].kind < 0)
			continue;
		if (secs[i].type == SHT_RELA) {
			/* handled by name parsing below */
		}
	}
	{
		int symtab_idx = -1;

		for (i = 0; i < nsecs; i++) {
			if (!strcmp(secs[i].name, ".symtab"))
				symtab_idx = i;
		}
		for (i = 0; i < nsecs; i++) {
			struct out_sec *os = &secs[i];

			if (os->type == SHT_RELA) {
				const char *n = os->name + 5;
				int t = -1;

				for (sec = 0; sec < BRKCC_SEC_COUNT; sec++) {
					if (!strcmp(n, brkcc_section_name(sec))) {
						t = sec;
						break;
					}
				}
				if (t < 0)
					brkcc_fatal("internal error: bad rela section");
				os->link = (unsigned int)symtab_idx;
				os->info = (unsigned int)(1 + t);
			}
		}
		secs[symtab_idx].link = (unsigned int)strtab_idx;
		secs[symtab_idx].info = first_global;
	}

	brkcc_buf_init(&shstrtab);
	brkcc_buf_byte(&shstrtab, 0);
	for (i = 0; i < nsecs; i++)
		shname[i] = 0;
	for (i = 1; i < nsecs; i++)
		shname[i] = elf_str_add(&shstrtab, secs[i].name);
	secs[shstrtab_idx].size = (unsigned long)shstrtab.len;
	secs[shstrtab_idx].data = shstrtab.data;

	{
		struct brkcc_buf out;

		brkcc_buf_init(&out);
		brkcc_buf_pad(&out, 64);
		for (i = 1; i < nsecs; i++) {
			struct out_sec *os = &secs[i];

			if (os->type == SHT_NOBITS) {
				os->off = (unsigned long)out.len;
				continue;
			}
			brkcc_buf_align(&out, (int)os->align);
			os->off = (unsigned long)out.len;
			if (os->size > (unsigned long)ELF_MAX_BYTES ||
			    os->size > (unsigned long)(INT_MAX - out.len))
				brkcc_fatal("ELF section too large");
			elf_append(&out, os->data, (int)os->size);
		}
		brkcc_buf_align(&out, 8);
		e_shoff = (unsigned long)out.len;

		out.data[0] = 0x7f;
		out.data[1] = 'E';
		out.data[2] = 'L';
		out.data[3] = 'F';
		out.data[4] = 2;
		out.data[5] = 1;
		out.data[6] = 1;
		out.data[7] = 0;
		elf_put16(out.data + 16, ET_REL);
		elf_put16(out.data + 18, EM_RISCV);
		elf_put32(out.data + 20, 1);
		elf_put64(out.data + 24, 0);
		elf_put64(out.data + 32, 0);
		elf_put64(out.data + 40, e_shoff);
		elf_put32(out.data + 48, EF_RISCV_FLOAT_ABI_DOUBLE);
		elf_put16(out.data + 52, 64);
		elf_put16(out.data + 54, 0);
		elf_put16(out.data + 56, 0);
		elf_put16(out.data + 58, 64);
		elf_put16(out.data + 60, (unsigned int)nsecs);
		elf_put16(out.data + 62, (unsigned int)shstrtab_idx);

		for (i = 0; i < nsecs; i++) {
			struct out_sec *os = &secs[i];

			brkcc_buf_u32(&out, shname[i]);
			brkcc_buf_u32(&out, os->type);
			brkcc_buf_u64(&out, os->flags);
			brkcc_buf_u64(&out, 0);
			brkcc_buf_u64(&out, os->off);
			brkcc_buf_u64(&out, os->size);
			brkcc_buf_u32(&out, os->link);
			brkcc_buf_u32(&out, os->info);
			brkcc_buf_u64(&out, os->align);
			brkcc_buf_u64(&out, os->entsize);
		}
		if (out.len > ELF_MAX_BYTES)
			brkcc_fatal("ELF object too large");
		write_elf_bytes(path, out.data, out.len, 0644);
		free(out.data);
	}

	free(arr);
	free(symidx);
	free(symtab.data);
	free(strtab.data);
	free(attr.data);
	free(shstrtab.data);
	for (sec = 0; sec < BRKCC_SEC_COUNT; sec++)
		free(rela[sec].data);
}

/* ------------------------------------------------------------------ */
/* ELF reader                                                          */
/* ------------------------------------------------------------------ */

struct elf_file {
	const unsigned char *p;
	unsigned long len;
	const char *path;
};

enum {
	ESEC_IGNORE = 0,
	ESEC_TEXT,
	ESEC_RODATA,
	ESEC_DATA,
	ESEC_BSS,
	ESEC_INIT_ARRAY,
	ESEC_FINI_ARRAY,
	ESEC_TDATA,
	ESEC_TBSS,
};

struct elf_section {
	unsigned int name;
	unsigned int type;
	unsigned long flags;
	unsigned long offset;
	unsigned long size;
	unsigned int link;
	unsigned int info;
	unsigned long align;
	unsigned long entsize;
	int kind;
	unsigned long base;
};

static void er_need(const struct elf_file *e, unsigned long off,
		    unsigned long n, const char *what)
{
	if (off > e->len || n > e->len - off)
		brkcc_fatal("truncated ELF object '%s' (%s)", e->path, what);
}

static unsigned int er_u16(const struct elf_file *e, unsigned long off,
			   const char *what)
{
	er_need(e, off, 2, what);
	return (unsigned int)e->p[off] | ((unsigned int)e->p[off + 1] << 8);
}

static unsigned int er_u32(const struct elf_file *e, unsigned long off,
			   const char *what)
{
	er_need(e, off, 4, what);
	return (unsigned int)e->p[off] |
	       ((unsigned int)e->p[off + 1] << 8) |
	       ((unsigned int)e->p[off + 2] << 16) |
	       ((unsigned int)e->p[off + 3] << 24);
}

static unsigned long er_u64(const struct elf_file *e, unsigned long off,
			    const char *what)
{
	unsigned long v = 0;
	int i;

	er_need(e, off, 8, what);
	for (i = 0; i < 8; i++)
		v |= (unsigned long)e->p[off + (unsigned long)i] << (i * 8);
	return v;
}

static void er_check_section(const struct elf_file *e,
			     const struct elf_section *s, const char *name)
{
	if (s->type == SHT_NOBITS)
		return;
	er_need(e, s->offset, s->size, name);
}

static unsigned long er_align(unsigned long n, unsigned long a, const char *path)
{
	unsigned long pad;

	if (a == 0)
		a = 1;
	if (a > 4096 || (a & (a - 1)))
		brkcc_fatal("bad section alignment in ELF object '%s'", path);
	pad = (a - n % a) % a;
	if (n > (unsigned long)INT_MAX - pad)
		brkcc_fatal("section too large in ELF object '%s'", path);
	return n + pad;
}

static void er_append(struct brkcc_buf *b, const unsigned char *p, unsigned long n,
		      const char *path)
{
	if (n > (unsigned long)INT_MAX || b->len > INT_MAX - (int)n)
		brkcc_fatal("section too large in ELF object '%s'", path);
	brkcc_buf_grow(b, (int)n);
	if (n)
		memcpy(b->data + b->len, p, (size_t)n);
	b->len += (int)n;
}

static int er_sec_kind(const struct elf_section *s, const char *name)
{
	if (!(s->flags & SHF_ALLOC))
		return ESEC_IGNORE;
	if (!strcmp(name, ".eh_frame") || !strncmp(name, ".eh_frame.", 10) ||
	    !strcmp(name, ".eh_frame_hdr") ||
	    !strcmp(name, ".gcc_except_table") ||
	    !strncmp(name, ".gcc_except_table.", 18))
		return ESEC_IGNORE;
	if (!strncmp(name, ".init_array", 11))
		return ESEC_INIT_ARRAY;
	if (!strncmp(name, ".fini_array", 11))
		return ESEC_FINI_ARRAY;
	if (s->flags & SHF_TLS)
		return s->type == SHT_NOBITS ? ESEC_TBSS : ESEC_TDATA;
	if (s->flags & SHF_EXECINSTR)
		return ESEC_TEXT;
	if (s->type == SHT_NOBITS)
		return ESEC_BSS;
	if (!strncmp(name, ".rodata", 7) ||
	    !strncmp(name, ".srodata", 8))
		return ESEC_RODATA;
	return ESEC_DATA;
}

static int er_kind_sec(int kind)
{
	switch (kind) {
	case ESEC_TEXT:
		return BRKCC_SEC_TEXT;
	case ESEC_RODATA:
		return BRKCC_SEC_RODATA;
	case ESEC_DATA:
		return BRKCC_SEC_DATA;
	case ESEC_BSS:
		return BRKCC_SEC_BSS;
	case ESEC_INIT_ARRAY:
		return BRKCC_SEC_INIT_ARRAY;
	case ESEC_FINI_ARRAY:
		return BRKCC_SEC_FINI_ARRAY;
	case ESEC_TDATA:
		return BRKCC_SEC_TDATA;
	case ESEC_TBSS:
		return BRKCC_SEC_TBSS;
	default:
		brkcc_fatal("internal error: bad ELF section kind");
		return 0;
	}
}

struct brkcc_unit *brkcc_read_elf_object(const char *path, const unsigned char *buf,
			     int len)
{
	struct elf_file e;
	struct elf_section *secs;
	struct brkcc_unit *u;
	struct brkcc_sym *tail = NULL;
	struct brkcc_sym **byidx;
	struct brkcc_sym **secsym;
	struct brkcc_buf textbuf;
	struct brkcc_buf rodata_buf;
	struct brkcc_buf databuf;
	struct brkcc_buf init_buf;
	struct brkcc_buf fini_buf;
	struct brkcc_buf tdata_buf;
	unsigned long shoff;
	unsigned long bss_len = 0;
	unsigned long tbss_len = 0;
	unsigned int nsecs;
	unsigned int shentsize;
	unsigned int shstrndx;
	int symtab_sec = -1;
	int strtab_sec = -1;
	unsigned long shstr_size = 0;
	const char *shstr = "";
	unsigned int nsyms = 0;
	unsigned int eflags = 0;
	unsigned int i;

	memset(&e, 0, sizeof(e));
	e.p = buf;
	e.len = (unsigned long)len;
	e.path = path;

	if (len < 64 || buf[0] != 0x7f || buf[1] != 'E' || buf[2] != 'L' ||
	    buf[3] != 'F')
		brkcc_fatal("'%s' is not an ELF object", path);
	if (buf[4] != 2 || buf[5] != 1 || buf[6] != 1)
		brkcc_fatal("unsupported ELF class/encoding/version in '%s'", path);
	if (er_u16(&e, 16, "e_type") != ET_REL)
		brkcc_fatal("'%s' is not a relocatable ELF object", path);
	if (er_u16(&e, 18, "e_machine") != EM_RISCV)
		brkcc_fatal("'%s' is not a RISC-V ELF object", path);
	if (er_u32(&e, 20, "e_version") != 1)
		brkcc_fatal("unsupported ELF version in '%s'", path);
	eflags = er_u32(&e, 48, "e_flags");

	shoff = er_u64(&e, 40, "e_shoff");
	shentsize = er_u16(&e, 58, "e_shentsize");
	nsecs = er_u16(&e, 60, "e_shnum");
	shstrndx = er_u16(&e, 62, "e_shstrndx");
	if (nsecs == 0)
		brkcc_fatal("ELF object '%s' has no section header table", path);
	if (shentsize != 64)
		brkcc_fatal("bad section header size in ELF object '%s'", path);
	if (nsecs > 100000)
		brkcc_fatal("too many sections in ELF object '%s'", path);
	if (shoff > e.len ||
	    (unsigned long)nsecs > (e.len - shoff) / 64)
		brkcc_fatal("truncated section header table in ELF object '%s'", path);
	if (shstrndx == 0 || shstrndx >= nsecs)
		brkcc_fatal("bad section name table index in ELF object '%s'", path);

	secs = brkcc_xcalloc(nsecs, sizeof(*secs));
	for (i = 0; i < nsecs; i++) {
		unsigned long o = shoff + (unsigned long)i * 64;

		secs[i].name = er_u32(&e, o + 0, "section name");
		secs[i].type = er_u32(&e, o + 4, "section type");
		secs[i].flags = er_u64(&e, o + 8, "section flags");
		secs[i].offset = er_u64(&e, o + 24, "section offset");
		secs[i].size = er_u64(&e, o + 32, "section size");
		secs[i].link = er_u32(&e, o + 40, "section link");
		secs[i].info = er_u32(&e, o + 44, "section info");
		secs[i].align = er_u64(&e, o + 48, "section alignment");
		secs[i].entsize = er_u64(&e, o + 56, "section entry size");
	}

	{
		const struct elf_section *sh = &secs[shstrndx];

		if (sh->type != SHT_STRTAB)
			brkcc_fatal("section name table is not a string table in '%s'",
			      path);
		er_check_section(&e, sh, ".shstrtab");
		shstr_size = sh->size;
		shstr = (const char *)(buf + sh->offset);
	}

	for (i = 1; i < nsecs; i++) {
		const char *name;

		if (secs[i].name >= shstr_size)
			brkcc_fatal("bad section name offset in ELF object '%s'",
			      path);
		name = shstr + secs[i].name;
		if (!memchr(name, '\0', (size_t)(shstr_size - secs[i].name)))
			brkcc_fatal("unterminated section name in ELF object '%s'",
			      path);
		if (!strcmp(name, ".symtab"))
			symtab_sec = (int)i;
		else if (!strcmp(name, ".strtab"))
			strtab_sec = (int)i;
	}
	if (symtab_sec < 0 || strtab_sec < 0)
		brkcc_fatal("ELF object '%s' is missing a symbol table", path);
	if (secs[symtab_sec].type != SHT_SYMTAB ||
	    secs[symtab_sec].entsize != 24 ||
	    secs[symtab_sec].size % 24)
		brkcc_fatal("bad symbol table in ELF object '%s'", path);
	if (secs[strtab_sec].type != SHT_STRTAB)
		brkcc_fatal("bad string table in ELF object '%s'", path);
	er_check_section(&e, &secs[strtab_sec], ".strtab");
	if (secs[symtab_sec].link != (unsigned int)strtab_sec)
		brkcc_fatal("symbol table does not reference .strtab in '%s'", path);

	brkcc_buf_init(&textbuf);
	brkcc_buf_init(&rodata_buf);
	brkcc_buf_init(&databuf);
	brkcc_buf_init(&init_buf);
	brkcc_buf_init(&fini_buf);
	brkcc_buf_init(&tdata_buf);
	u = brkcc_xcalloc(1, sizeof(*u));
	secsym = brkcc_xcalloc(nsecs, sizeof(*secsym));
	for (i = 1; i < nsecs; i++) {
		struct elf_section *s = &secs[i];
		const char *name = shstr + s->name;
		unsigned long align;

		s->kind = er_sec_kind(s, name);
		if (s->kind == ESEC_IGNORE)
			continue;
		er_check_section(&e, s, name);
		align = s->align;
		if (align == 0)
			align = 1;
		if (align > 4096 || (align & (align - 1)))
			brkcc_fatal("bad section alignment in ELF object '%s'", path);
		switch (s->kind) {
		case ESEC_TEXT:
			brkcc_buf_align(&textbuf, (int)align);
			s->base = (unsigned long)textbuf.len;
			er_append(&textbuf, buf + s->offset, s->size, path);
			break;
		case ESEC_RODATA:
			brkcc_buf_align(&rodata_buf, (int)align);
			s->base = (unsigned long)rodata_buf.len;
			er_append(&rodata_buf, buf + s->offset, s->size, path);
			break;
		case ESEC_DATA:
			brkcc_buf_align(&databuf, (int)align);
			s->base = (unsigned long)databuf.len;
			er_append(&databuf, buf + s->offset, s->size, path);
			break;
		case ESEC_INIT_ARRAY:
			brkcc_buf_align(&init_buf, (int)align);
			s->base = (unsigned long)init_buf.len;
			er_append(&init_buf, buf + s->offset, s->size, path);
			break;
		case ESEC_FINI_ARRAY:
			brkcc_buf_align(&fini_buf, (int)align);
			s->base = (unsigned long)fini_buf.len;
			er_append(&fini_buf, buf + s->offset, s->size, path);
			break;
		case ESEC_TDATA:
			brkcc_buf_align(&tdata_buf, (int)align);
			s->base = (unsigned long)tdata_buf.len;
			er_append(&tdata_buf, buf + s->offset, s->size, path);
			break;
		case ESEC_BSS:
			bss_len = er_align(bss_len, align, path);
			if (s->size > (unsigned long)INT_MAX - bss_len)
				brkcc_fatal("section too large in ELF object '%s'",
				      path);
			s->base = bss_len;
			bss_len += s->size;
			break;
		case ESEC_TBSS:
			tbss_len = er_align(tbss_len, align, path);
			if (s->size > (unsigned long)INT_MAX - tbss_len)
				brkcc_fatal("section too large in ELF object '%s'",
				      path);
			s->base = tbss_len;
			tbss_len += s->size;
			break;
		default:
			break;
		}
		if (s->kind != ESEC_IGNORE) {
			struct brkcc_sym *ssym = brkcc_xcalloc(1, sizeof(*ssym));

			ssym->name = brkcc_xstrdup(name);
			ssym->sec = er_kind_sec(s->kind);
			ssym->defined = true;
			ssym->is_static = true;
			ssym->offset = (int)s->base;
			ssym->size = (int)s->size;
			ssym->align = (int)align;
			ssym->is_tls = brkcc_section_is_tls(ssym->sec);
			if (ssym->align < 1 || ssym->align > 4096 ||
			    (ssym->align & (ssym->align - 1)))
				ssym->align = 1;
			secsym[i] = ssym;
			if (tail)
				tail->next = ssym;
			else
				u->syms = ssym;
			tail = ssym;
		}
	}

	nsyms = (unsigned int)(secs[symtab_sec].size / 24);
	if (nsyms == 0)
		brkcc_fatal("ELF object '%s' has an empty symbol table", path);
	byidx = brkcc_xcalloc(nsyms, sizeof(*byidx));

	u->code = textbuf.data;
	u->code_len = textbuf.len;
	u->rodata = rodata_buf.data;
	u->rodata_len = rodata_buf.len;
	u->data = databuf.data;
	u->data_len = databuf.len;
	u->bss_len = (int)bss_len;
	u->init_array = init_buf.data;
	u->init_array_len = init_buf.len;
	u->fini_array = fini_buf.data;
	u->fini_array_len = fini_buf.len;
	u->tdata = tdata_buf.data;
	u->tdata_len = tdata_buf.len;
	u->tbss_len = (int)tbss_len;
	u->uses_rvc = (eflags & 1) != 0;

	{
		const struct elf_section *st = &secs[symtab_sec];
		const struct elf_section *str = &secs[strtab_sec];
		const char *strp = (const char *)(buf + str->offset);
		unsigned long strsz = str->size;

		for (i = 1; i < nsyms; i++) {
			unsigned long o = st->offset + (unsigned long)i * 24;
			unsigned int nameoff = er_u32(&e, o + 0, "st_name");
			unsigned int info = e.p[o + 4];
			unsigned int other = e.p[o + 5];
			unsigned int bind = info >> 4;
			unsigned int type = info & 0xf;
			unsigned int shndx = er_u16(&e, o + 6, "st_shndx");
			unsigned long value = er_u64(&e, o + 8, "st_value");
			unsigned long size = er_u64(&e, o + 16, "st_size");
			const char *name;
			struct brkcc_sym *s;

			if (type == STT_SECTION) {
				if (shndx < nsecs && secsym[shndx])
					byidx[i] = secsym[shndx];
				continue;
			}
			if (type == STT_FILE)
				continue;
			if (shndx == SHN_ABS)
				continue;
			if (nameoff >= strsz)
				brkcc_fatal("bad symbol name offset in ELF object '%s'",
				      path);
			name = strp + nameoff;
			if (!memchr(name, '\0', (size_t)(strsz - nameoff)))
				brkcc_fatal("unterminated symbol name in ELF object '%s'",
				      path);
			if (bind != STB_LOCAL && bind != STB_GLOBAL &&
			    bind != STB_WEAK)
				brkcc_fatal("unsupported symbol binding for '%s' in '%s'",
				      name, path);

			s = brkcc_xcalloc(1, sizeof(*s));
			s->name = brkcc_xstrdup(name);
			s->visibility = (int)(other & 3);
			s->is_static = bind == STB_LOCAL;
			s->is_weak = bind == STB_WEAK;
			if (shndx == SHN_UNDEF) {
				s->defined = false;
				s->sec = type == STT_FUNC ? BRKCC_SEC_TEXT : BRKCC_SEC_DATA;
				s->offset = 0;
				s->size = 0;
				s->align = 8;
			} else if (shndx == SHN_COMMON) {
				unsigned long align = value ? value : 8;

				if (align > 4096 || (align & (align - 1)))
					brkcc_fatal("bad common alignment for '%s' in '%s'",
					      name, path);
				bss_len = er_align(bss_len, align, path);
				if (size > (unsigned long)INT_MAX - bss_len)
					brkcc_fatal("common symbol too large in '%s'",
					      path);
				s->defined = true;
				s->sec = BRKCC_SEC_BSS;
				s->offset = (int)bss_len;
				s->size = (int)size;
				s->align = (int)align;
				bss_len += size;
			} else if (shndx >= nsecs) {
				brkcc_fatal("symbol '%s' in '%s' has an unsupported section index",
				      name, path);
			} else {
				const struct elf_section *ss = &secs[shndx];

				if (ss->kind == ESEC_IGNORE)
					continue;
				if (value > ss->size ||
				    size > ss->size - value)
					brkcc_fatal("symbol '%s' is outside its section in '%s'",
					      name, path);
				if (ss->base + value >
				    (unsigned long)INT_MAX - size)
					brkcc_fatal("symbol offset too large in '%s'",
					      path);
				s->defined = true;
				s->sec = er_kind_sec(ss->kind);
				s->is_tls = brkcc_section_is_tls(s->sec);
				s->offset = (int)(ss->base + value);
				s->size = (int)size;
				s->align = (int)(ss->align ?
							 ss->align : 1);
				if (s->align < 1 || s->align > 4096 ||
				    (s->align & (s->align - 1)))
					s->align = 1;
			}
			byidx[i] = s;
			if (tail)
				tail->next = s;
			else
				u->syms = s;
			tail = s;
		}
	}

	u->bss_len = (int)bss_len;

	for (i = 1; i < nsecs; i++) {
		const struct elf_section *rs = &secs[i];
		unsigned int tgt;
		unsigned long count;
		unsigned long j;

		if (rs->type != SHT_RELA)
			continue;
		if (rs->info >= nsecs)
			brkcc_fatal("bad relocation target section in ELF object '%s'",
			      path);
		tgt = rs->info;
		if (secs[tgt].kind == ESEC_IGNORE)
			continue;
		if (rs->entsize != 24 || rs->size % 24 ||
		    rs->link != (unsigned int)symtab_sec)
			brkcc_fatal("bad relocation section in ELF object '%s'", path);
		er_check_section(&e, rs, "relocation section");
		count = rs->size / 24;
		for (j = 0; j < count; j++) {
			unsigned long o = rs->offset + j * 24;
			unsigned long off = er_u64(&e, o, "r_offset");
			unsigned long info =
				er_u64(&e, o + 8, "r_info");
			unsigned int type =
				(unsigned int)(info & 0xffffffffu);
			unsigned int target = (unsigned int)(info >> 32);
			long addend = (long)er_u64(&e, o + 16, "r_addend");

			if (type == R_RISCV_RELAX || type == R_RISCV_ALIGN)
				continue;
			if (target >= nsyms || !byidx[target])
				brkcc_fatal("relocation target %u (type %u, section %s) is not a symbol in ELF object '%s'",
				      target, type,
				      shstr + secs[tgt].name, path);

			if (secs[tgt].kind == ESEC_TEXT) {
				unsigned long isz =
					(type == R_RISCV_RVC_BRANCH ||
					 type == R_RISCV_RVC_JUMP) ? 2 : 4;
				struct brkcc_reloc *r;
				int kind;

				if (off > secs[tgt].size ||
				    secs[tgt].size - off < isz)
					brkcc_fatal("text relocation out of range in ELF object '%s'",
					      path);
				switch (type) {
				case R_RISCV_HI20:
					kind = BRKCC_R_HI20;
					break;
				case R_RISCV_LO12_I:
					kind = BRKCC_R_LO12I;
					break;
				case R_RISCV_LO12_S:
					kind = BRKCC_R_LO12S;
					break;
				case R_RISCV_JAL:
					kind = BRKCC_R_JAL;
					break;
				case R_RISCV_BRANCH:
					kind = BRKCC_R_BRANCH;
					break;
				case R_RISCV_CALL:
					kind = BRKCC_R_CALL;
					break;
				case R_RISCV_CALL_PLT:
					kind = BRKCC_R_CALL_PLT;
					break;
				case R_RISCV_GOT_HI20:
					kind = BRKCC_R_GOT_HI20;
					break;
				case R_RISCV_TLS_GD_HI20:
					kind = BRKCC_R_TLS_GD_HI20;
					break;
				case R_RISCV_TLS_GOT_HI20:
					kind = BRKCC_R_TLS_IE_HI20;
					break;
				case R_RISCV_PCREL_HI20:
					kind = BRKCC_R_PCREL_HI20;
					break;
				case R_RISCV_PCREL_LO12_I:
					kind = BRKCC_R_PCREL_LO12I;
					break;
				case R_RISCV_PCREL_LO12_S:
					kind = BRKCC_R_PCREL_LO12S;
					break;
				case R_RISCV_RVC_BRANCH:
					kind = BRKCC_R_RVC_BRANCH;
					break;
				case R_RISCV_RVC_JUMP:
					kind = BRKCC_R_RVC_JUMP;
					break;
				case R_RISCV_TPREL_HI20:
					kind = BRKCC_R_TPREL_HI20;
					break;
				case R_RISCV_TPREL_LO12_I:
					kind = BRKCC_R_TPREL_LO12I;
					break;
				case R_RISCV_TPREL_LO12_S:
					kind = BRKCC_R_TPREL_LO12S;
					break;
				case R_RISCV_TPREL_ADD:
					kind = BRKCC_R_TPREL_ADD;
					break;
				default:
					brkcc_fatal("unsupported RISC-V text relocation %u in ELF object '%s'",
					      type, path);
				}
				r = brkcc_xcalloc(1, sizeof(*r));
				r->pos = (int)(secs[tgt].base + off);
				r->kind = kind;
				r->sym = byidx[target];
				r->addend = addend;
				r->next = u->relocs;
				u->relocs = r;
			} else {
				int size;
				int kind;
				int dsec = er_kind_sec(secs[tgt].kind);

				if (brkcc_section_is_nobits(dsec))
					brkcc_fatal("relocation in a NOBITS section in ELF object '%s'",
						    path);
				switch (type) {
				case R_RISCV_32:
					size = 4;
					kind = BRKCC_DR_ABS;
					break;
				case R_RISCV_64:
					size = 8;
					kind = BRKCC_DR_ABS;
					break;
				case R_RISCV_32_PCREL:
					size = 4;
					kind = BRKCC_DR_PCREL;
					break;
				case R_RISCV_ADD8:
					size = 1;
					kind = BRKCC_DR_ADD;
					break;
				case R_RISCV_ADD16:
					size = 2;
					kind = BRKCC_DR_ADD;
					break;
				case R_RISCV_ADD32:
					size = 4;
					kind = BRKCC_DR_ADD;
					break;
				case R_RISCV_ADD64:
					size = 8;
					kind = BRKCC_DR_ADD;
					break;
				case R_RISCV_SUB8:
					size = 1;
					kind = BRKCC_DR_SUB;
					break;
				case R_RISCV_SUB16:
					size = 2;
					kind = BRKCC_DR_SUB;
					break;
				case R_RISCV_SUB32:
					size = 4;
					kind = BRKCC_DR_SUB;
					break;
				case R_RISCV_SUB64:
					size = 8;
					kind = BRKCC_DR_SUB;
					break;
				case R_RISCV_SET8:
					size = 1;
					kind = BRKCC_DR_SET;
					break;
				case R_RISCV_SET16:
					size = 2;
					kind = BRKCC_DR_SET;
					break;
				case R_RISCV_SET32:
					size = 4;
					kind = BRKCC_DR_SET;
					break;
				default:
					brkcc_fatal("unsupported RISC-V data relocation %u in ELF object '%s'",
						    type, path);
				}
				if (off > secs[tgt].size ||
				    secs[tgt].size - off <
					    (unsigned long)size)
					brkcc_fatal("data relocation out of range in ELF object '%s'",
						    path);
				{
					struct brkcc_data_reloc *d =
						brkcc_xcalloc(1, sizeof(*d));

					d->sec = dsec;
					d->offset = (int)(secs[tgt].base + off);
					d->size = size;
					d->kind = kind;
					d->sym = byidx[target];
					d->addend = addend;
					d->next = u->data_relocs;
					u->data_relocs = d;
				}
			}
		}
	}

	/* Section symbol names are not repeated in the global string table. */
	free(byidx);
	free(secsym);
	free(secs);
	if (brkcc_unit_tail)
		brkcc_unit_tail->next = u;
	else
		brkcc_units = u;
	brkcc_unit_tail = u;
	return u;
}
