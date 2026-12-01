/*
 * Universal character names in narrow, wide and UTF-prefixed literals.
 * Expected output: 11111111111
 */
int putchar(int c);
int w[] = L"A\u00e9B";
char n[] = "A\u00e9B";
unsigned short u[] = u"A\u00e9B";
unsigned int U[] = U"A\U0001F600B";
int main(void)
{
	putchar('0' + (int)(w[1] == 0xe9));
	putchar('0' + (sizeof(n) == 5));
	putchar('0' + (int)((unsigned char)n[1] == 0xc3));
	putchar('0' + (int)((unsigned char)n[2] == 0xa9));
	putchar('0' + (int)(u[1] == 0xe9));
	putchar('0' + (sizeof(u) == 8));
	putchar('0' + (int)(U[1] == 0x1f600));
	putchar('0' + (sizeof(U) == 16));
	putchar('0' + (int)(L'\u00e9' == 0xe9));
	putchar('0' + (int)(u'\u00e9' == 0xe9));
	putchar('0' + (int)(U'\U0001F600' == 0x1f600));
	putchar('\n');
	return 0;
}
