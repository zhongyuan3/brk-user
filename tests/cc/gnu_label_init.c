/*
 * Static label-address initializers and computed goto.
 * Expected output: B
 */
int putchar(int c);

int main(void)
{
	static void *table[] = { &&first, &&second };
	int which = 1;

	goto *table[which];
first:
	putchar('A');
	return 0;
second:
	putchar('B');
	putchar('\n');
	return 0;
}
