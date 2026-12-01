/*
 * Math builtins used by <math.h>: INFINITY/NAN, classification,
 * fabs and copysign.
 * Expected output: 1111111111
 */
#include <math.h>

int putchar(int c);

/* math.h's generic classification helpers reference this libc hook. */
int __fpclassifyl(long double x)
{
	return __builtin_isnan(x) ? 0 : (__builtin_isinf(x) ? 1 : 4);
}

int main(void)
{
	double d = INFINITY;
	float f = NAN;

	putchar('0' + (__builtin_isinf(d) != 0));
	putchar('0' + (__builtin_isnan(f) != 0));
	putchar('0' + (__builtin_isfinite(d) == 0));
	putchar('0' + (__builtin_isfinite(1.0) != 0));
	putchar('0' + (__builtin_fabs(-2.5) == 2.5));
	putchar('0' + (__builtin_copysign(2.0, -3.0) == -2.0));
	putchar('0' + (__builtin_inf() > 1e300));
	putchar('0' + (__builtin_nan("") != __builtin_nan("")));
	putchar('0' + (__builtin_isinf(-d) != 0));
	putchar('0' + (__builtin_huge_val() == INFINITY));
	putchar('\n');
	return 0;
}
