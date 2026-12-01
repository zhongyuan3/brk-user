/*
 * UTF-8 source characters in wide literals become code points.
 * Expected output: 11
 */
int putchar(int c);

int w[] = L"你";

int main(void)
{
	putchar('0' + (w[0] == 0x4f60));
	putchar('0' + (sizeof(w) / sizeof(w[0]) == 2));
	putchar('\n');
	return 0;
}
