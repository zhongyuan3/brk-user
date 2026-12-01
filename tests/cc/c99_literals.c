/*
 * C99 integer literal typing and unsigned arithmetic.
 * Expected output: 4811
 */
int main(void)
{
	putchar('0' + (int)sizeof(0xffffffff));
	putchar('0' + (int)sizeof(0xffffffffffffffffUL));
	putchar('0' + (0xffffffffU + 1U == 0));
	putchar('0' + (1U - 2U > 0));
	putchar('\n');
	return 0;
}
