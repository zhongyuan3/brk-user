/*
 * GCC overflow-checking builtins, including truncating result types.
 * Expected output: 1103111011111101
 */
int putchar(int c);

int main(void)
{
	int r;
	unsigned int u;
	long long ll;
	unsigned long long ull;
	unsigned char uc;

	putchar('0' + __builtin_add_overflow(2147483647, 1, &r));
	putchar('0' + (r == (int)0x80000000));
	putchar('0' + __builtin_add_overflow(1, 2, &r));
	putchar('0' + r);

	putchar('0' + __builtin_sub_overflow(0u, 1u, &u));
	putchar('0' + (u == 0xffffffffu));

	putchar('0' + __builtin_mul_overflow(1LL << 62, 4, &ll));
	putchar('0' + __builtin_mul_overflow(123, 2, &r));
	putchar('0' + (r == 246));

	putchar('0' + __builtin_add_overflow(200u, 100u, &uc));
	putchar('0' + (uc == 44));

	putchar('0' + __builtin_sadd_overflow(2147483647, 1, &r));
	putchar('0' + __builtin_uaddll_overflow(0xffffffffffffffffULL, 1,
						&ull));
	putchar('0' + __builtin_add_overflow_p(2147483647, 1, (int)0));
	putchar('0' + __builtin_mul_overflow_p(2, 3, (int)0));
	putchar('0' + __builtin_ssubll_overflow(-0x7fffffffffffffffLL - 1, 1,
					       &ll));
	putchar('\n');
	return 0;
}
