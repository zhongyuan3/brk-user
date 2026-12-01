/*
 * More GNU builtins: ffs, parity, prefetch, assume_aligned and trap.
 * Expected output: 1111111
 */
int putchar(int c);
int main(void)
{
	int x = 5;
	int *p = &x;

	putchar('0' + (__builtin_ffs(0) == 0));
	putchar('0' + (__builtin_ffs(0x80) == 8));
	putchar('0' + (__builtin_ffsll(1UL << 40) == 41));
	putchar('0' + (__builtin_parity(7) == 1));
	putchar('0' + (__builtin_parity(0) == 0));
	putchar('0' + (__builtin_parityll(0xf) == 0));
	putchar('0' + (__builtin_assume_aligned(p, 16) == p));
	__builtin_prefetch(p);
	__builtin_prefetch(p, 1, 3);
	if (0)
		__builtin_trap();
	putchar('\n');
	return 0;
}
