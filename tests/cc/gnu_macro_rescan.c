/*
 * Macro expansion must rescan pasted names against following tokens, keep
 * separate tokens apart, and not treat string contents as operators.
 * Expected output: 4242!
 */
int putchar(int c);

#define CAT2(a, b) a##b
#define CAT(a, b) CAT2(a, b)
#define AB(x) CAT(x, y)
#define Q(A, B) A##B+
#define P(A, B) A##B ; bob

int xy = 42;

static void putnum(int n)
{
	if (n >= 10)
		putnum(n / 10);
	putchar('0' + n % 10);
}

int main(void)
{
	int bob;
	int jim = 21;

	putnum(CAT(A, B)(x));
	bob = P(jim, ) *= 2;
	putnum(bob);
	putchar("!"[0]);
	putchar('\n');
	return 0;
}
