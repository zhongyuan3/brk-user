/*
 * GNU $ and UTF-8 identifiers, and binary integer literals.
 * Expected output: 121
 */
int putchar(int c);

int $dollar = 1;
int café = 2;

int main(void)
{
	putchar('0' + $dollar);
	putchar('0' + café);
	putchar('0' + (0b110 == 6));
	putchar('\n');
	return 0;
}
