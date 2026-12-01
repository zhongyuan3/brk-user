/*
 * __asm__ symbol labels on variables and functions.
 * Expected output: 74
 */
int putchar(int c);

int real_var = 7;
int target_fn(void)
{
	return 4;
}

extern int alias_var __asm__("real_var");
int alias_fn(void) __asm__("target_fn");

int main(void)
{
	putchar('0' + alias_var);
	putchar('0' + alias_fn());
	putchar('\n');
	return 0;
}
