/*
 * C99 compound literals and chained designated initializers.
 * Expected output: 3345 75123
 */
struct P {
	int x;
	int y;
};

struct S {
	struct P p[2];
	int z;
};

struct S g = { .p[1].y = 7, .z = 5 };

int sum(struct P p)
{
	return p.x + p.y;
}

int main(void)
{
	struct P p = (struct P){ .y = 2, .x = 1 };
	int *q = (int[]){ 3, 4 };
	int v = (int){ 5 };
	struct S s = { .p[0].x = 1, .p[1].y = 2, .z = 3 };

	putchar('0' + sum(p));
	putchar('0' + q[0]);
	putchar('0' + q[1]);
	putchar('0' + v);
	putchar(' ');
	putchar('0' + g.p[1].y);
	putchar('0' + g.z);
	putchar('0' + s.p[0].x);
	putchar('0' + s.p[1].y);
	putchar('0' + s.z);
	putchar('\n');
	return 0;
}
