/*
 * C99 tentative definitions and GNU typeof/__extension__ spellings.
 * Expected output: 45673
 */
int x;
int x;
int y;
int y = 3;
extern int y;
typeof(y) a = 4;
__typeof__(a) b = 5;
typeof(int) c = 6;
__extension__ int d = 7;

int main(void)
{
	putchar('0' + a);
	putchar('0' + b);
	putchar('0' + c);
	putchar('0' + d);
	putchar('0' + y);
	putchar('\n');
	return 0;
}
