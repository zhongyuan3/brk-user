/*
 * GNU visibility attributes and alias in a shared object.
 */
__attribute__((visibility("hidden"))) int hidden_value = 1;
__attribute__((visibility("protected"))) int protected_value = 2;
int default_value = 3;

__attribute__((visibility("hidden"))) int hidden_fn(void)
{
	return 4;
}

__attribute__((visibility("protected"))) int protected_fn(void)
{
	return 5;
}

int default_fn(void)
{
	return 6;
}

int alias_default(void) __attribute__((alias("default_fn")));
