/*
 * GNU bit-manipulation, type and choice builtins.
 * Expected output: 1111111111111111
 */
int putchar(int c);

int main(void)
{
	int arr[4];
	unsigned long objsz = __builtin_object_size(arr, 0);

	putchar('0' + (__builtin_choose_expr(1, 5, "no") == 5));
	putchar('0' + __builtin_types_compatible_p(int, signed int));
	putchar('0' + (__builtin_types_compatible_p(int, long) == 0));
	putchar('0' + (objsz == (unsigned long)-1));
	putchar('0' + (__builtin_bswap16(0x1234) == 0x3412));
	putchar('0' + (__builtin_bswap32(0x12345678) == 0x78563412));
	putchar('0' + (__builtin_bswap64(0x0123456789abcdefUL) ==
		       0xefcdab8967452301UL));
	putchar('0' + (__builtin_clz(1) == 31));
	putchar('0' + (__builtin_clz(0x80000000u) == 0));
	putchar('0' + (__builtin_clz(0) == 32));
	putchar('0' + (__builtin_clzll(1) == 63));
	putchar('0' + (__builtin_ctz(0x80) == 7));
	putchar('0' + (__builtin_ctz(0) == 32));
	putchar('0' + (__builtin_ctzll(1UL << 40) == 40));
	putchar('0' + (__builtin_popcount(0xf0f0) == 8));
	putchar('0' + (__builtin_popcountll(0xffffffffffffffffUL) == 64));
	putchar('\n');
	return 0;
}
