/*
 * GNU constructor/destructor attributes and an explicit section.
 * Expected output: bOK
 */
int putchar(int c);

static int state = 'a';
static const char ro[] __attribute__((section(".rodata"))) = "OK";

__attribute__((constructor)) static void boot(void)
{
	state = 'b';
}

__attribute__((destructor)) static void shutdown(void)
{
}

int main(void)
{
	putchar(state);
	putchar(ro[0]);
	putchar(ro[1]);
	putchar('\n');
	return 0;
}
