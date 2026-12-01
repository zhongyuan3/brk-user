/*
 * GNU preprocessor operators.
 * Expected output: 01
 */
#if !__has_attribute(packed)
#error packed attribute not detected
#endif
#if !__has_builtin(__builtin_offsetof)
#error offsetof builtin not detected
#endif

int first = __COUNTER__;
int second = __COUNTER__;

int main(void)
{
	putchar('0' + first);
	putchar('0' + second);
	putchar('\n');
	return 0;
}
