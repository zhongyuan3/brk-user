
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char *argv[])
{
	(void)argv;

	if ((argc - 1) > 0)
		{ fprintf(stderr, "%s\n", "Usage: sync"); exit(2); }

	sync();
	return 0;
}
