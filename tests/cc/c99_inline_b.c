inline int inline_value(void) { return 3; }
int call_inline(void);
int main(void)
{
	putchar('0' + inline_value());
	putchar('0' + call_inline());
	putchar('\n');
	return 0;
}
