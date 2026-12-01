/*
 * GNU empty structs, zero-length and flexible arrays, range
 * designators, and constant aggregate copies.
 * Expected output: 11113458111057770
 */
int putchar(int c);

struct empty {
};

struct holder {
	unsigned char a;
	struct empty e;
	unsigned char b;
};

struct holder h = { 1, (struct empty){}, 2 };

struct pair {
	unsigned char a, b;
};

struct flex {
	struct pair p;
	struct pair tail[];
};

struct flex f = { { 3, 4 }, { { 5, 6 }, { 7, 8 } } };

int zero[0];

struct z {
	int n;
	int extra[0];
};

struct copy_src {
	int x, y;
};

struct copy_dst {
	int x, y;
};

struct copy_dst dst = (struct copy_dst){ 11, 12 };

struct r {
	unsigned char v[6];
};

struct r rr = { { [1 ... 3] = 5, [2 ... 4] = 7 } };

int main(void)
{
	putchar('0' + (sizeof(struct empty) == 0));
	putchar('0' + (sizeof(struct holder) == 2));
	putchar('0' + (h.a == 1 && h.b == 2));
	putchar('0' + (sizeof(struct flex) == sizeof(struct pair)));
	putchar('0' + f.p.a);
	putchar('0' + f.p.b);
	putchar('0' + f.tail[0].a);
	putchar('0' + f.tail[1].b);
	putchar('0' + (sizeof zero == 0));
	putchar('0' + (sizeof(struct z) == sizeof(int)));
	putchar('0' + (dst.x == 11 && dst.y == 12));
	putchar('0' + rr.v[0]);
	putchar('0' + rr.v[1]);
	putchar('0' + rr.v[2]);
	putchar('0' + rr.v[3]);
	putchar('0' + rr.v[4]);
	putchar('0' + rr.v[5]);
	putchar('\n');
	return 0;
}
