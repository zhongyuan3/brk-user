/*
 * Static position-independent code generation.
 * Expected output: 5353P
 */
#if !defined(__PIC__) || (__PIC__ != 1 && __PIC__ != 2)
#error -fpic/-fPIC should define __PIC__
#endif

int putchar(int c);

int pic_global = 5;
static int pic_static = 3;
static const char pic_msg[] = "P";

int pic_add(int a, int b)
{
	return a + b;
}

int (*pic_fp)(int, int) = pic_add;

int main(void)
{
	const char *s = pic_msg;

	putchar('0' + pic_global);
	putchar('0' + pic_static);
	putchar('0' + pic_add(2, 3));
	putchar('0' + pic_fp(1, 2));
	putchar(*s);
	putchar('\n');
	return 0;
}
