/*
 * A forward-declared enum keeps one type object, so defining it later
 * updates the type used by existing prototypes.
 * Expected output: 1
 */
int putchar(int c);

enum E;

struct S {
	enum E (*fn)(void);
};

extern enum E get_e(void);

enum E {
	A,
	B,
};

enum E get_e(void)
{
	return B;
}

int main(void)
{
	struct S s;

	s.fn = get_e;
	putchar('0' + (s.fn() == B));
	putchar('\n');
	return 0;
}
