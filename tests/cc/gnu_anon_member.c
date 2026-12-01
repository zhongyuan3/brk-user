/*
 * Anonymous struct and union members.
 * Expected output: 12341234
 */
int putchar(int c);

struct S {
	int a;
	union {
		int b1;
		int b2;
	};
	struct {
		struct {
			int c;
		};
	};
	struct {
		int d;
	};
};

struct S g = { 1, 2, 3, 4 };

int main(void)
{
	struct S v = { 1, 2, 3, 4 };

	putchar('0' + v.a);
	putchar('0' + v.b1);
	putchar('0' + v.c);
	putchar('0' + v.d);
	putchar('0' + g.a);
	putchar('0' + g.b2);
	putchar('0' + g.c);
	putchar('0' + g.d);
	putchar('\n');
	return 0;
}
