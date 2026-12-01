/*
 * Scope of enumerators in control statements.
 * Expected output: 01020
 */
int putchar(int c);

enum { v = 0 };

int main(void)
{
	putchar('0' + v);
	if (sizeof(enum { v = 1 }))
		putchar('0' + v);
	putchar('0' + v);
	for (sizeof(enum { v = 2 });; ) {
		putchar('0' + v);
		break;
	}
	putchar('0' + v);
	putchar('\n');
	return 0;
}
