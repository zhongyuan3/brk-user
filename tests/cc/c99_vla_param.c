/*
 * VLA parameter bounds may refer to earlier parameter names.
 * Expected output: 1
 */
int putchar(int c);

static void check(int n, int (*p)[n], int (*q)[4])
{
	_Static_assert(__builtin_types_compatible_p(int[n], int[4]),
		       "VLA and fixed bounds are compatible");
	_Static_assert(__builtin_types_compatible_p(typeof(n ? q : p),
						    typeof(q)),
		       "conditional keeps the fixed bound");
	_Static_assert(sizeof *(n ? q : p) == 4 * sizeof(int),
		       "conditional composite size");
}

int main(void)
{
	putchar('1');
	putchar('\n');
	return 0;
}
