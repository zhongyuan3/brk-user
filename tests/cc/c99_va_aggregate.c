/*
 * va_arg for small and by-reference aggregate variadic arguments.
 * Expected output: 90 9 129
 */
#include <stdarg.h>

int putchar(int c);

struct small {
	int a;
	int b;
};

struct big {
	long v[4];
};

static void putnum(long n)
{
	if (n >= 10)
		putnum(n / 10);
	putchar('0' + n % 10);
}

static long sum_small(int n, ...)
{
	va_list ap;
	long sum = 0;

	va_start(ap, n);
	while (n-- > 0) {
		struct small x = va_arg(ap, struct small);

		sum += x.a * 10 + x.b;
	}
	va_end(ap);
	return sum;
}

static long sum_big(int n, ...)
{
	va_list ap;
	long sum = 0;

	va_start(ap, n);
	while (n-- > 0) {
		struct big x = va_arg(ap, struct big);

		sum += x.v[0] + x.v[3];
	}
	va_end(ap);
	return sum;
}

static long sum_mixed(int n, ...)
{
	va_list ap;
	long sum = 0;
	int i;

	va_start(ap, n);
	for (i = 0; i < n; i++) {
		if (i & 1) {
			struct big x = va_arg(ap, struct big);

			sum += x.v[0] + x.v[3];
		} else {
			struct small x = va_arg(ap, struct small);

			sum += x.a * 10 + x.b;
		}
	}
	va_end(ap);
	return sum;
}

int main(void)
{
	struct small a = { 1, 2 };
	struct big b = { { 3, 4, 5, 6 } };
	struct small c = { 7, 8 };
	struct big d = { { 10, 0, 0, 20 } };

	putnum(sum_small(2, a, c));
	putchar(' ');
	putnum(sum_big(1, b));
	putchar(' ');
	putnum(sum_mixed(4, a, b, c, d));
	putchar('\n');
	return 0;
}
