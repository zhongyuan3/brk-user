/*
 * GNU alias attribute.
 * Expected output: 571
 */
int putchar(int c);

int alias_target_fn(void)
{
	return 5;
}

int alias_fn(void) __attribute__((alias("alias_target_fn")));

int alias_target_data = 7;
int alias_data __attribute__((alias("alias_target_data")));

int main(void)
{
	putchar('0' + alias_fn());
	putchar('0' + alias_data);
	putchar('0' + ((&alias_fn == &alias_target_fn) &&
		       (&alias_data == &alias_target_data)));
	putchar('\n');
	return 0;
}
