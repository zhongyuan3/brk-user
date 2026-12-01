/*
 * Block-scoped struct tags shadow outer tags.
 * Expected output: 12
 */
int putchar(int c);

struct T {
	int x;
};

int main(void)
{
	struct T a;
	{
		struct T {
			int y;
		} b;

		b.y = 2;
		a.x = 1;
		putchar('0' + a.x);
		putchar('0' + b.y);
	}
	putchar('\n');
	return 0;
}
