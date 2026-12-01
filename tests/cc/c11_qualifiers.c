/*
 * typeof_unqual, _Atomic, _Alignas, __alignof__(expr), parameter
 * qualifiers and composite pointer types.
 * Expected output: 1111111
 */
int putchar(int c);

typedef const volatile int A2[2][3];

_Alignas(16) int aligned_var = 3;

int main(void)
{
	volatile int *const p = &aligned_var;

	putchar('0' + __builtin_types_compatible_p(typeof_unqual(p) *,
						   volatile int **));
	putchar('0' + __builtin_types_compatible_p(typeof_unqual(A2) *,
						   int (*)[2][3]));
	putchar('0' + __builtin_types_compatible_p(
			      __typeof_unqual__(const _Atomic int) *, int *));
	putchar('0' + (__alignof__(aligned_var) == 16));
	putchar('0' + _Generic(&p, volatile int *const *: 1, default: 0));
	_Generic(0 ? (long volatile *)0 : (long const *)0,
		 long const volatile *: putchar('1'));
	_Generic(0 ? (int volatile *)0 : (void const *)0,
		 void const volatile *: putchar('1'));
	putchar('\n');
	return 0;
}
