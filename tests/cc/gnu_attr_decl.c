/*
 * Attributes inside a declarator, including a cast to a function pointer.
 * Expected output: 42
 */
int putchar(int c);

#define ATTR __attribute__((noinline))

int actual(void)
{
	return 42;
}

static void putnum(int n)
{
	if (n >= 10)
		putnum(n / 10);
	putchar('0' + n % 10);
}

int main(void)
{
	void *p = &actual;
	int a = ((ATTR int (*)(void))p)();
	int b = ((int(ATTR *)(void))p)();

	putnum(a);
	putnum(b);
	putchar('\n');
	return 0;
}
