/*
 * C99 wide/prefixed character and string literals.
 * Expected output: B4BB
 */
int w[] = L"ABC";

int main(void)
{
	char a[] = "ABC";
	unsigned short u[] = u"ABC";

	putchar(w[1]);
	putchar('0' + (int)(sizeof(w) / 4));
	putchar(a[1]);
	putchar((char)u[1]);
	putchar('\n');
	return 0;
}
