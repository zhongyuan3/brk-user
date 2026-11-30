int weak_value = 2;
int weak_func(void) { return 2; }
int main(void)
{
	putchar('0' + weak_value);
	putchar('0' + weak_func());
	putchar('\n');
	return 0;
}
