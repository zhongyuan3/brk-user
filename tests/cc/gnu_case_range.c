/*
 * GNU case ranges, including signed and unsigned switch conditions.
 * Expected output: 123479056
 */
int putchar(int c);

static int classify(int x)
{
	switch (x) {
	case -5 ... -1:
		return 1;
	case 0:
		return 2;
	case 1 ... 3:
		return 3;
	default:
		return 4;
	}
}

static int classify_u(unsigned int x)
{
	switch (x) {
	case 0 ... 2:
		return 7;
	case 0x80000000u ... 0x80000002u:
		return 9;
	default:
		return 0;
	}
}

static int cross_zero(int x)
{
	switch (x) {
	case -2 ... 2:
		return 5;
	default:
		return 6;
	}
}

int main(void)
{
	putchar('0' + classify(-4));
	putchar('0' + classify(0));
	putchar('0' + classify(2));
	putchar('0' + classify(9));
	putchar('0' + classify_u(1));
	putchar('0' + classify_u(0x80000001u));
	putchar('0' + classify_u(5));
	putchar('0' + cross_zero(-1));
	putchar('0' + cross_zero(3));
	putchar('\n');
	return 0;
}
