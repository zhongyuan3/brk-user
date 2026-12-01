/*
 * GNU range designators evaluate their initializer once per range.
 * Expected output: 1122
 */
int putchar(int c);

int main(void)
{
	int c = 0;
	int values[] = {
		[0 ... 1] = ++c,
		[2 ... 3] = ++c,
	};
	int i;

	for (i = 0; i < 4; i++)
		putchar('0' + values[i]);
	putchar('\n');
	return 0;
}
