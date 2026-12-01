/*
 * Dynamic executable fixture.  Link with -shared libgnu_shared.so;
 * requires the optional shared musl sysroot.
 */
#include <stdio.h>

extern int shared_add(int a, int b);

int main(void)
{
	printf("dyn=%d\n", shared_add(2, 3));
	return 0;
}
