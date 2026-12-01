/*
 * _Pragma is accepted and ignored (except for packing semantics).
 * Expected output: 7
 */
int putchar(int c);

#define DO_PRAGMA(x) _Pragma(#x)

_Pragma("GCC diagnostic push")
DO_PRAGMA(GCC diagnostic ignored "-Wunused-variable")

int main(void)
{
	_Pragma("GCC diagnostic push")
	_Pragma("GCC diagnostic ignored \"-Wunused-variable\"")
	int unused = 5;

	(void)unused;
	_Pragma("GCC diagnostic pop")
	putchar('0' + 7);
	putchar('\n');
	return 0;
}
