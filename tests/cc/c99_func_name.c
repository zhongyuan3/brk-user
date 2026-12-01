/*
 * C99 __func__ and the GNU spellings __FUNCTION__/__PRETTY_FUNCTION__.
 * Expected output: 1m11
 */
int putchar(int c);
int main(void)
{
	putchar('0' + (sizeof(__func__) == 5));
	putchar(__func__[0]);
	putchar('0' + (__FUNCTION__[1] == 'a'));
	putchar('0' + (__PRETTY_FUNCTION__[2] == 'i'));
	putchar('\n');
	return 0;
}
