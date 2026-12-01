/*
 * K&R-style function definitions and later block declarations.
 * Expected output: 45
 */
int putchar(int c);

float half(x)
float x;
{
	return x / 2;
}

int add(a, b)
int a;
int b;
{
	return a + b;
}

int main(void)
{
	float half();
	int add();

	putchar('0' + half(8));
	putchar('0' + add(2, 3));
	putchar('\n');
	return 0;
}
