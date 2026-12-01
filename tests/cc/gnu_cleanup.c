/*
 * GNU __attribute__((cleanup)) at block exits, returns, break,
 * continue, for-statement scope exit and goto.
 * Expected output: 21723182319abcxyz0baXbcaX01z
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

static void g(int mode)
{
	{
		__attribute__((cleanup(show))) char a = 'a';

		{
			__attribute__((cleanup(show))) char b = 'b';

			if (mode)
				goto out;
		}
		{
			__attribute__((cleanup(show))) char c = 'c';
		}
	}
out:
	putchar('X');
}

static void h(void)
{
	int i = 0;

	__attribute__((cleanup(show))) char z = 'z';
loop:
	{
		__attribute__((cleanup(show))) char q = (char)('0' + i);

		i++;
		if (i < 2)
			goto loop;
	}
}

int main(void)
{
	putchar('0' + f(1));
	putchar('0' + f(2));
	putchar('0' + f(3));
	loops();
	putchar('0');
	g(1);
	g(0);
	h();
	putchar('\n');
	return 0;
}
