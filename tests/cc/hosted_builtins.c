/*
 * GNU builtins that map to libc: memory, string and allocation.
 * Expected output: 142171
 */
int putchar(int c);

int main(void)
{
	char a[8];
	char b[8];
	char *p;

	__builtin_memset(a, 'x', 3);
	a[3] = 0;
	putchar('0' + (__builtin_strlen(a) == 3));

	__builtin_strcpy(b, "42");
	putchar(b[0]);
	putchar(b[1]);
	putchar('0' + (__builtin_memcmp(b, "42", 3) == 0));

	p = __builtin_malloc(4);
	__builtin_memset(p, '7', 3);
	p[3] = 0;
	putchar(p[0]);
	putchar('0' + (__builtin_strcmp(b, "42") == 0));
	__builtin_free(p);
	putchar('\n');
	return 0;
}
