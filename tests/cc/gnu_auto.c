/*
 * GNU __auto_type inference.
 * Expected output: 11111128537
 */
int putchar(int c);

__auto_type g = 7;

int main(void)
{
	__auto_type x = 5;
	__auto_type y = 2.5;
	__auto_type s = "hi";
	__auto_type p = &x;
	static __auto_type z = 3;

	putchar('0' + (sizeof(x) == 4));
	putchar('0' + (sizeof(y) == 8));
	putchar('0' + (sizeof(s) == 8));
	putchar('0' + (sizeof(*s) == 1));
	putchar('0' + (sizeof(p) == 8));
	putchar('0' + (sizeof(z) == 4));
	putchar('0' + (int)y);
	putchar('0' + s[0] - 'a' + 1);
	putchar('0' + *p);
	putchar('0' + z);
	putchar('0' + g);
	putchar('\n');
	return 0;
}
