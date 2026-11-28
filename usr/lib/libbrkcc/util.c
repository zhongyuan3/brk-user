#include <libbrkcc.h>

void brkcc_fatal(const char *fmt, ...)
	__attribute__((noreturn, format(printf, 1, 2)));

void brkcc_fatal(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	fprintf(stderr, "cc: ");
	vfprintf(stderr, fmt, ap);
	fprintf(stderr, "\n");
	va_end(ap);
	exit(1);
}

void *brkcc_xmalloc(size_t n)
{
	void *p = malloc(n ? n : 1);

	if (!p)
		brkcc_fatal("out of memory");
	return p;
}

void *brkcc_xcalloc(size_t n, size_t sz)
{
	void *p = calloc(n ? n : 1, sz ? sz : 1);

	if (!p)
		brkcc_fatal("out of memory");
	return p;
}

void *brkcc_xrealloc(void *p, size_t n)
{
	void *q = realloc(p, n ? n : 1);

	if (!q)
		brkcc_fatal("out of memory");
	return q;
}

char *brkcc_xstrndup(const char *s, size_t n)
{
	char *p = brkcc_xmalloc(n + 1);

	memcpy(p, s, n);
	p[n] = '\0';
	return p;
}

char *brkcc_xstrdup(const char *s)
{
	return brkcc_xstrndup(s, strlen(s));
}

int brkcc_align_to(int n, int a)
{
	return (n + a - 1) / a * a;
}

void brkcc_buf_init(struct brkcc_buf *b)
{
	b->len = 0;
	b->cap = 256;
	b->data = brkcc_xmalloc((size_t)b->cap);
}

void brkcc_buf_grow(struct brkcc_buf *b, int need)
{
	if (b->len + need <= b->cap)
		return;
	while (b->cap < b->len + need)
		b->cap *= 2;
	b->data = brkcc_xrealloc(b->data, (size_t)b->cap);
}

void brkcc_buf_byte(struct brkcc_buf *b, int c)
{
	brkcc_buf_grow(b, 1);
	b->data[b->len++] = (unsigned char)c;
}

void brkcc_buf_u32(struct brkcc_buf *b, unsigned int v)
{
	brkcc_buf_byte(b, (int)(v & 0xff));
	brkcc_buf_byte(b, (int)((v >> 8) & 0xff));
	brkcc_buf_byte(b, (int)((v >> 16) & 0xff));
	brkcc_buf_byte(b, (int)((v >> 24) & 0xff));
}

void brkcc_buf_u64(struct brkcc_buf *b, unsigned long v)
{
	int i;

	for (i = 0; i < 8; i++)
		brkcc_buf_byte(b, (int)((v >> (i * 8)) & 0xff));
}

void brkcc_buf_pad(struct brkcc_buf *b, int n)
{
	while (n-- > 0)
		brkcc_buf_byte(b, 0);
}

int brkcc_buf_align(struct brkcc_buf *b, int a)
{
	int pad = brkcc_align_to(b->len, a) - b->len;

	brkcc_buf_pad(b, pad);
	return pad;
}
