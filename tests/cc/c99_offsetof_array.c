/*
 * Fallback offsetof expressions in array sizes and constant arithmetic.
 * Expected output: 881
 */
int putchar(int c);

struct aux {
	long dummy;
	long member;
};

union box {
	long *p;
	char pad[(unsigned long)((char *)&(((struct aux *)0)->member) -
				  (char *)0)];
};

struct nested {
	int a;
	struct aux x;
};

int main(void)
{
	putchar('0' + sizeof(union box));
	putchar('0' + sizeof(((union box *)0)->pad));
	putchar('0' + (((unsigned long)((char *)&(((struct nested *)0)->x.member) -
				       (char *)0)) == 16));
	putchar('\n');
	return 0;
}
