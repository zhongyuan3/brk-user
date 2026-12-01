/*
 * Initial-exec TLS access.
 * Expected output: 7
 */
int putchar(int c);

__thread int ie_value = 4;

int main(void)
{
	ie_value += 3;
	putchar('0' + ie_value);
	putchar('\n');
	return 0;
}
