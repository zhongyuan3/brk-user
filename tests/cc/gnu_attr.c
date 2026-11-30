/*
 * GNU packed/aligned aggregate attributes.
 * Expected output: 5151@
 */
struct __attribute__((packed)) P {
	char c;
	int x;
};

struct Q {
	char c;
	int x;
} __attribute__((packed));

struct R {
	char c;
	long x;
} __attribute__((aligned(16)));

int main(void)
{
	putchar('0' + (int)sizeof(struct P));
	putchar('0' + (int)__builtin_offsetof(struct P, x));
	putchar('0' + (int)sizeof(struct Q));
	putchar('0' + (int)__builtin_offsetof(struct Q, x));
	putchar('0' + (int)sizeof(struct R));
	putchar('\n');
	return 0;
}
