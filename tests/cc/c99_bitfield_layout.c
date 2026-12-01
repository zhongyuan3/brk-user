/*
 * Bit-field layout and access for packed, mixed-base and zero-width
 * fields, matching the RISC-V psABI/GCC layout.
 * Expected output:
 *   2,1 5,3 2 5 4 8 8,3 12,8 5 4
 *   15 90
 *   15 703710 4660
 *   17 10
 *   703710 344865
 *   15 10
 *   703710 344865
 *   703710 119 344865
 *   15 61591023 153
 *   15 10
 *   15 703710
 */
int putchar(int c);

static void putnum(long n)
{
	if (n < 0) {
		putchar('-');
		n = -n;
	}
	if (n >= 10)
		putnum(n / 10);
	putchar('0' + n % 10);
}

struct p1 { unsigned int a:4; unsigned char b; } __attribute__((packed));
struct p2 { unsigned char a:4; unsigned int b:20; unsigned short c; } __attribute__((packed));
struct p3 { char c; unsigned int x:4; } __attribute__((packed));
struct p4 { unsigned int a:20; unsigned int b:20; } __attribute__((packed));
struct n1 { unsigned char a:4; unsigned int b:4; };
struct n2 { unsigned int a:20; unsigned int b:20; };
struct n3 { unsigned int a:20; unsigned char b; unsigned int c:20; };
struct n4 { unsigned char a:4; unsigned int b:30; unsigned char c; };
struct z1 { unsigned char a:4; unsigned int :0; unsigned char b:4; };
struct u1 { unsigned int a:4; unsigned int b:20; };

int main(void)
{
	struct p1 p1 = { 0 };
	struct p2 p2 = { 0 };
	struct p3 p3 = { 0 };
	struct p4 p4 = { 0 };
	struct n1 n1 = { 0 };
	struct n2 n2 = { 0 };
	struct n3 n3 = { 0 };
	struct n4 n4 = { 0 };
	struct z1 z1 = { 0 };
	struct u1 u1 = { 0 };

	putnum(sizeof(p1));
	putchar(',');
	putnum(__builtin_offsetof(struct p1, b));
	putchar(' ');
	putnum(sizeof(p2));
	putchar(',');
	putnum(__builtin_offsetof(struct p2, c));
	putchar(' ');
	putnum(sizeof(p3));
	putchar(' ');
	putnum(sizeof(p4));
	putchar(' ');
	putnum(sizeof(n1));
	putchar(' ');
	putnum(sizeof(n2));
	putchar(' ');
	putnum(sizeof(n3));
	putchar(',');
	putnum(__builtin_offsetof(struct n3, b));
	putchar(' ');
	putnum(sizeof(n4));
	putchar(',');
	putnum(__builtin_offsetof(struct n4, c));
	putchar(' ');
	putnum(sizeof(z1));
	putchar(' ');
	putnum(sizeof(u1));
	putchar('\n');

	p1.a = 0xf;
	p1.b = 0x5a;
	putnum(p1.a);
	putchar(' ');
	putnum(p1.b);
	putchar('\n');

	p2.a = 0xf;
	p2.b = 0xabcde;
	p2.c = 0x1234;
	putnum(p2.a);
	putchar(' ');
	putnum(p2.b);
	putchar(' ');
	putnum(p2.c);
	putchar('\n');

	p3.c = 0x11;
	p3.x = 0xa;
	putnum(p3.c);
	putchar(' ');
	putnum(p3.x);
	putchar('\n');

	p4.a = 0xabcde;
	p4.b = 0x54321;
	putnum(p4.a);
	putchar(' ');
	putnum(p4.b);
	putchar('\n');

	n1.a = 0xf;
	n1.b = 0xa;
	putnum(n1.a);
	putchar(' ');
	putnum(n1.b);
	putchar('\n');

	n2.a = 0xabcde;
	n2.b = 0x54321;
	putnum(n2.a);
	putchar(' ');
	putnum(n2.b);
	putchar('\n');

	n3.a = 0xabcde;
	n3.b = 0x77;
	n3.c = 0x54321;
	putnum(n3.a);
	putchar(' ');
	putnum(n3.b);
	putchar(' ');
	putnum(n3.c);
	putchar('\n');

	n4.a = 0xf;
	n4.b = 0x3abcdef;
	n4.c = 0x99;
	putnum(n4.a);
	putchar(' ');
	putnum(n4.b);
	putchar(' ');
	putnum(n4.c);
	putchar('\n');

	z1.a = 0xf;
	z1.b = 0xa;
	putnum(z1.a);
	putchar(' ');
	putnum(z1.b);
	putchar('\n');

	u1.a = 0xf;
	u1.b = 0xabcde;
	putnum(u1.a);
	putchar(' ');
	putnum(u1.b);
	putchar('\n');

	return 0;
}
