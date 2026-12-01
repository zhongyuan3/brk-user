/*
 * GNU __attribute__((mode(...))) sized integer typedefs and members.
 * Expected output: 8211811
 */
int putchar(int c);

typedef int __attribute__((mode(DI))) i64;
typedef unsigned int __attribute__((__mode__(__DI__))) u64;
typedef int __attribute__((mode(SI))) i32;
typedef unsigned char __attribute__((mode(HI))) u16;

struct box {
	int __attribute__((mode(DI))) x;
};

_Static_assert(sizeof(i64) == 8, "i64 mode");
_Static_assert(sizeof(u16) == 2, "u16 mode");

int main(void)
{
	i64 a = 0x100000000LL;
	u64 b = 0xffffffffffffffffULL;
	i32 c = 1;
	u16 d = 0xffff;
	struct box s = { 5 };

	putchar('0' + sizeof(i64));
	putchar('0' + sizeof(u16));
	putchar('0' + (a >> 32 == 1));
	putchar('0' + (b > 0));
	putchar('0' + sizeof(s.x));
	putchar('0' + (d == 65535));
	putchar('0' + c);
	putchar('\n');
	return 0;
}
