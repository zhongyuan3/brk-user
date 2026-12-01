/*
 * Aggregates that fill a non-power-of-two ABI word (3 bytes here).
 * Expected output: 6
 */
int putchar(int c);

struct S3 {
	char a[3];
};

static struct S3 make(void)
{
	struct S3 s = { { 1, 2, 3 } };

	return s;
}

static int take(struct S3 s)
{
	return s.a[0] + s.a[1] + s.a[2];
}

int main(void)
{
	putchar('0' + take(make()));
	putchar('\n');
	return 0;
}
