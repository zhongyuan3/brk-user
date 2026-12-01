/*
 * Dynamic executable using TLS from a shared object.
 * Requires the optional shared musl sysroot and libtls_shared.so.
 */
#include <stdio.h>

extern int tls_shared_get1(void);
extern void tls_shared_set1(int v);
extern int tls_shared_get2(void);
extern int tls_shared_get3(void);

int main(void)
{
	printf("%d %d %d\n", tls_shared_get1(), tls_shared_get2(),
	       tls_shared_get3());
	tls_shared_set1(42);
	printf("%d\n", tls_shared_get1());
	return 0;
}
