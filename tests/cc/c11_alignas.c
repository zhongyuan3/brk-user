/*
 * C11 _Alignas and GNU __alignof__(expression).
 * Expected output: 1111111
 */
int putchar(int c);

_Alignas(16) int i1;
int _Alignas(16) i2;
int _Alignas(double) i3;
int _Alignas(int __attribute__((aligned(16)))) i4;
void _Alignas(16) *p2;

struct over {
	char c;
	_Alignas(16) int x;
};

int main(void)
{
	putchar('0' + (__alignof__(i1) == 16));
	putchar('0' + (__alignof__(i2) == 16));
	putchar('0' + (__alignof__(i3) == 8));
	putchar('0' + (__alignof__(i4) == 16));
	putchar('0' + (__alignof__(p2) == 16));
	putchar('0' + (__alignof__(struct over) == 16));
	putchar('0' + (__builtin_offsetof(struct over, x) == 16));
	putchar('\n');
	return 0;
}
