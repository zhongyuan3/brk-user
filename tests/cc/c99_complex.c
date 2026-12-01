/*
 * C99 complex arithmetic, conversions, ABI and complex.h helpers.
 * Expected output:
 *   1,2 3,4 5,6 6,8 -7,24 6,8 -7,24 -7,24 -7 7,0 7,0 8,12 8,12 8,12
 *   2,3 0,1 1,1 6,8 11
 */
#include <complex.h>
#include <stdarg.h>

int putchar(int c);

double complex g1 = 1.0 + 2.0 * I;
float complex g2 = 3.0f + 4.0f * I;
double complex g3 = { 5.0, 6.0 };

struct wrap {
	int tag;
	double complex z;
};

union cut {
	double complex z;
	double xy[2];
};

static void putnum(int n)
{
	if (n < 0) {
		putchar('-');
		n = -n;
	}
	if (n >= 10)
		putnum(n / 10);
	putchar('0' + n % 10);
}

static void show(double complex z)
{
	putnum((int)creal(z));
	putchar(',');
	putnum((int)cimag(z));
}

static double complex addc(double complex a, double complex b)
{
	return a + b;
}

static float complex mulf(float complex a, float complex b)
{
	return a * b;
}

static double complex vsum(int n, ...)
{
	va_list ap;
	double complex sum = 0.0;

	va_start(ap, n);
	while (n-- > 0)
		sum += va_arg(ap, double complex);
	va_end(ap);
	return sum;
}

int main(void)
{
	double complex a = g1 + g3;
	float complex f = mulf(g2, g2);
	double complex b = addc(g1, g3);
	double complex c = (double complex)f;
	float complex d = c;
	double real = c;
	double complex fromreal = 7;
	double complex tern = (g1 == a) ? a : fromreal;
	double complex z = 1.0 + 2.0i;
	struct wrap w;
	union cut u;

	z += 3.0 + 4.0i;
	z *= 2;
	z++;
	--z;
	w.tag = 9;
	w.z = z;
	u.z = z;

	show(g1);
	putchar(' ');
	show(g2);
	putchar(' ');
	show(g3);
	putchar(' ');
	show(a);
	putchar(' ');
	show(f);
	putchar(' ');
	show(b);
	putchar(' ');
	show(c);
	putchar(' ');
	show(d);
	putchar(' ');
	putnum((int)real);
	putchar(' ');
	show(fromreal);
	putchar(' ');
	show(tern);
	putchar(' ');
	show(z);
	putchar(' ');
	show(w.z);
	putchar(' ');
	show(u.z);
	putchar(' ');
	show(CMPLX(2.0, 3.0));
	putchar(' ');
	putnum(creal(I));
	putchar(',');
	putnum(cimag(I));
	putchar(' ');
	putnum(sizeof(double complex) == 16 && _Alignof(double complex) == 8);
	putchar(',');
	putnum(a == a && a != g1);
	putchar(' ');
	show(vsum(2, g1, g3));
	putchar(' ');
	putnum(z ? 1 : 0);
	putnum(z && a ? 1 : 0);
	(void)z;
	putchar('\n');
	return 0;
}
