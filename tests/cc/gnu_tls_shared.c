/*
 * Thread-local storage in a shared object.  Linked with -shared -fpic;
 * the object expects __tls_get_addr from the runtime libc.
 */
__thread int shared_tls = 5;
__thread int shared_tls_bss;
static __thread int shared_tls_static = 7;

int tls_shared_get1(void)
{
	return shared_tls;
}

void tls_shared_set1(int v)
{
	shared_tls = v;
}

int tls_shared_get2(void)
{
	return shared_tls_bss;
}

int tls_shared_get3(void)
{
	return shared_tls_static;
}
