/*
 * GNU computed goto and label addresses.
 * Expected output: 123
 */
int putchar(int c);

static int dispatch(int op)
{
	void *table[3];
	int n;

	table[0] = &&add;
	table[1] = &&sub;
	table[2] = &&mul;
	goto *table[op];
add:
	n = 11;
	goto out;
sub:
	n = 22;
	goto out;
mul:
	n = 33;
	goto out;
out:
	return n;
}

int main(void)
{
	putchar('0' + dispatch(0) / 11);
	putchar('0' + dispatch(1) / 11);
	putchar('0' + dispatch(2) / 11);
	putchar('\n');
	return 0;
}
