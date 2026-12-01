/*
 * A non-negative enum uses an unsigned underlying type, so an enum
 * bit-field must not sign-extend.
 * Expected output: 1
 */
int putchar(int c);

enum tree_code {
	SOME_CODE = 148,
	AMBIG_CONV,
};

struct tree_common {
	enum tree_code code : 8;
};

int main(void)
{
	struct tree_common t;

	t.code = AMBIG_CONV;
	putchar('0' + (t.code == AMBIG_CONV));
	putchar('\n');
	return 0;
}
