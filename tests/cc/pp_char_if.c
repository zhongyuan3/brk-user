/*
 * Character constants in #if: hex/octal escapes, narrow unsigned char,
 * and wide character prefixes.
 * Expected output: 101111
 */
int putchar(int c);

#if '\xff' > 0
#define NARROW 1
#else
#define NARROW 0
#endif

#if L'\0' - 1 > 0
#define WIDE 1
#else
#define WIDE 0
#endif

#if '\x41' == 'A'
#define HEXOK 1
#else
#define HEXOK 0
#endif

#if '\101' == 'A'
#define OCTOK 1
#else
#define OCTOK 0
#endif

#if '\n' == 10
#define NL 1
#else
#define NL 0
#endif

#define PPBITS(b) ((0x7fffffffUL >> (b)) >= 1)
#define PPLEN (4 + 4 + 1)

#if PPBITS(PPLEN)
#define MACROOK 1
#else
#define MACROOK 0
#endif

int main(void)
{
	putchar('0' + NARROW);
	putchar('0' + WIDE);
	putchar('0' + HEXOK);
	putchar('0' + OCTOK);
	putchar('0' + NL);
	putchar('0' + MACROOK);
	putchar('\n');
	return 0;
}
