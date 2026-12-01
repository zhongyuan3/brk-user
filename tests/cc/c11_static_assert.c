/*
 * _Static_assert and _Alignof support.
 * Expected output: 8
 */
_Static_assert(sizeof(int) == 4, "int size");

struct S {
	char c;
	long x;
};

int main(void)
{
	_Static_assert(_Alignof(struct S) == 8, "align");
	_Static_assert(sizeof(struct S) == 16, "size");
	putchar('0' + (int)_Alignof(struct S));
	putchar('\n');
	return 0;
}
