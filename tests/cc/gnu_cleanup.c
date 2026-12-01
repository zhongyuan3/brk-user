/*
 * GNU __attribute__((cleanup)) at block exits, returns, break,
 * continue and for-statement scope exit.
 * Expected output: 21723182319abcxyz0
 */
int putchar(int c);

static void done(int *p)
{
	putchar('0' + *p);
}

static void show(char *p)
{
	putchar(*p);
}

static int f(int n)
{
	__attribute__((cleanup(done))) int a = 1;

	{
		__attribute__((cleanup(done))) int b = 2;

		if (n == 1)
			return 7;
	}

	{
		__attribute__((cleanup(done))) int c = 3;

		if (n == 2)
			return 8;
	}
	return 9;
}

static void loops(void)
{
	int i;

	for (i = 0; i < 4; i++) {
		__attribute__((cleanup(show))) char x = (char)('a' + i);

		if (i == 1)
			continue;
		if (i == 2)
			break;
	}
	for (i = 0; i < 2; i++) {
		__attribute__((cleanup(show))) char y = (char)('x' + i);

		if (i == 1)
			break;
	}
	for (__attribute__((cleanup(show))) char z = 'z'; i < 0; i++)
		putchar('!');
}

int main(void)
{
	putchar('0' + f(1));
	putchar('0' + f(2));
	putchar('0' + f(3));
	loops();
	putchar('0');
	putchar('\n');
	return 0;
}
