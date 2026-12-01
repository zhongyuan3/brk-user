/*
 * Universal character names in identifiers.
 * Expected output: 53
 */
int putchar(int c);
int \u00e9 = 5;
int main(void)
{
	int \u4f60 = 3;

	putchar('0' + \u00e9);
	putchar('0' + \u4f60);
	putchar('\n');
	return 0;
}
