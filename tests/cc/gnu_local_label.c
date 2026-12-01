/*
 * GNU __label__ declarations scoped to a block.
 * Expected output: 103
 */
int putchar(int c);

#define FIND(v)                                       \
	({                                            \
		int _x = (v);                         \
		int _r = 0;                           \
		__label__ found;                      \
		if (_x)                               \
			goto found;                   \
		_r = 1;                               \
found:                                                \
		_r;                                   \
	})

#define SELF()                                        \
	({                                            \
		__label__ out;                        \
		void *p = &&out;                      \
		goto *p;                              \
out:                                                  \
		3;                                    \
	})

int main(void)
{
	putchar('0' + FIND(0));
	putchar('0' + FIND(1));
	putchar('0' + SELF());
	putchar('\n');
	return 0;
}
