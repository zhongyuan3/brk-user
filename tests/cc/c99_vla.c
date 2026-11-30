/*
 * C99 variable-length arrays and dynamic sizeof.
 * Expected output: 4: (sizeof(a)/4 == 4, sum == 10)
 */
int main(void)
{
	int n = 4;
	int a[n];
	int i;
	int sum = 0;

	for (i = 0; i < n; i++)
		a[i] = i + 1;
	for (i = 0; i < n; i++)
		sum += a[i];
	putchar('0' + (int)sizeof(a) / 4);
	putchar('0' + sum);
	putchar('\n');
	return 0;
}
