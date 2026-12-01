/*
 * Shared-object export fixture.  Linked with -shared -fpic.
 */
#if !defined(__PIC__)
#error -shared should imply PIC compilation
#endif

int shared_value = 7;

int shared_add(int a, int b)
{
	return a + b + shared_value;
}
