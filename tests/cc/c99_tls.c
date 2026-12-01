/*
 * GNU __thread / C11 _Thread_local storage.
 * Expected output: 50A1
 */
int putchar(int c);

__thread int tls_a = 5;
__thread int tls_b;
__thread char tls_c = 'A';
_Thread_local int tls_d = 1;

int main(void)
{
	putchar('0' + tls_a);
	putchar('0' + tls_b);
	putchar(tls_c);
	putchar('0' + tls_d);
	putchar('\n');
	return 0;
}
