/*
 * GNU statement expressions.
 * Expected output: 7;:78
 */
int putchar(int c);

#define MAX(a, b) ({ int _a = (a); int _b = (b); _a > _b ? _a : _b; })

struct point {
	int x;
	int y;
};

int main(void)
{
	int x = ({ int a = 3; a + 4; });
	int y = MAX(5, 2) + ({ int s = 0; int i;

			      for (i = 0; i < 4; i++)
				      s += i;
			      s; });
	int z = ({ int a = ({ 5; }); a * 2; });
	struct point p = ({ struct point q = { 7, 8 }; q; });

	putchar('0' + x);
	putchar('0' + y);
	putchar('0' + z);
	putchar('0' + p.x);
	putchar('0' + p.y);
	putchar('\n');
	return 0;
}
