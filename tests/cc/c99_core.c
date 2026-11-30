/*
 * C99 core lexical/type checks used by the staged C99 bring-up.
 * Expected output: 0 1 1 3 1 0
 */
int main(void)
{
	_Bool a = 0;
	_Bool b = 2.5;
	_Bool c = -1;
	double d = 0x1.8p1;
	_Bool e = 42;
	_Bool f = 0;

	putchar('0' + (int)a);
	putchar(' ');
	putchar('0' + (int)b);
	putchar(' ');
	putchar('0' + (int)c);
	putchar(' ');
	putchar('0' + (int)d);
	putchar(' ');
	putchar('0' + (int)e);
	putchar(' ');
	putchar('0' + (int)f);
	putchar('\n');
	return 0;
}
