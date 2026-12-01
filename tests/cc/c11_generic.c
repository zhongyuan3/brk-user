/*
 * C11 generic selection: lvalue conversion, decay, qualifiers and
 * distinct integer types.
 * Expected output: 22021234110001
 */
int putchar(int c);

const int ci = 0;

struct a {
	int x;
};

struct b {
	int x;
};

typedef int (*fptr)(int);

int foo(int i)
{
	return i;
}

int main(void)
{
	int i = 1;
	const int * const cp = &ci;
	const char *s = "x";
	struct b sb;
	long l = 2;

	putchar('0' + _Generic(ci, int: 2, const int: 9));
	putchar('0' + _Generic(cp, int *: 9, const int *: 2));
	putchar('0' + _Generic(cp, int * const: 9, default: 0));
	putchar('0' + _Generic(sb, struct a: 9, struct b: 2));
	putchar('0' + _Generic(i + l, long: 1, long long: 9));
	putchar('0' + _Generic(0LL, long: 9, long long: 2));
	putchar('0' + _Generic("x", char *: 3, const char *: 9));
	putchar('0' + _Generic(foo, fptr: 4, int: 9));
	putchar('0' + _Generic('a', char: 9, int: 1));
	putchar('0' + __builtin_types_compatible_p(int, const int));
	putchar('0' + __builtin_types_compatible_p(int *, const int *));
	putchar('0' + __builtin_types_compatible_p(char, unsigned char));
	putchar('0' + __builtin_types_compatible_p(long, long long));
	putchar('0' + __builtin_types_compatible_p(char, char));
	putchar('\n');
	(void)s;
	return 0;
}
