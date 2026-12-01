/*
 * A local name is in scope in its own initializer, and a
 * struct-returning call can be cast to void.
 * Expected output: 4451
 */
int putchar(int c);

struct box {
	int x;
	int y;
};

static struct box make(int x)
{
	struct box b = { x, x + 1 };

	return b;
}

int main(void)
{
	int n = sizeof(n);
	struct box *p = (struct box *)0;
	struct box b = make(4);

	(void)make(9);
	putchar('0' + n);
	putchar('0' + b.x);
	putchar('0' + b.y);
	putchar('0' + (p == 0));
	putchar('\n');
	return 0;
}
