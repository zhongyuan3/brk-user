/*
 * GNU builtins used by common headers and macros.
 * Expected output: 48101
 */
struct S {
	char c;
	int x;
	long y;
};

int main(void)
{
	int n = 3;

	putchar('0' + (int)__builtin_offsetof(struct S, x));
	putchar('0' + (int)__builtin_offsetof(struct S, y));
	putchar('0' + __builtin_constant_p(1 + 2));
	putchar('0' + __builtin_constant_p(n));
	putchar('0' + (__builtin_expect(n, 3) == 3));
	if (0)
		__builtin_unreachable();
	putchar('\n');
	return 0;
}
