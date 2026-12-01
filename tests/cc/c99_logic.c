/*
 * Logical not must normalize an arbitrary nonzero scalar.
 * Expected output: 1111111
 */
int putchar(int c);

int main(void)
{
	int x = 5;
	int *p = &x;
	int *q = 0;
	double d = 3.5;
	double z = 0.0;

	putchar('0' + (!x == 0));
	putchar('0' + (!0));
	putchar('0' + (!p == 0));
	putchar('0' + (!q));
	putchar('0' + (!d == 0));
	putchar('0' + (!z));
	putchar('0' + (!!x));
	putchar('\n');
	return 0;
}
