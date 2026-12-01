/*
 * __has_include and __has_include_next.
 * Expected output: 123
 */
int putchar(int c);

#if __has_include(<stddef.h>)
int a = 1;
#else
int a = 0;
#endif

#if __has_include("definitely_missing_header_xyz.h")
int b = 1;
#else
int b = 2;
#endif

#if __has_include_next(<stdarg.h>)
int c = 3;
#else
int c = 4;
#endif

int main(void)
{
	putchar('0' + a);
	putchar('0' + b);
	putchar('0' + c);
	putchar('\n');
	return 0;
}
