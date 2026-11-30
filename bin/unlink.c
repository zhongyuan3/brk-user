#include <err.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>

static const char usage[] = "Usage: unlink <linkname>";

int main(int argc, char *argv[])
{

	if ((argc - 1) < 1) { fprintf(stderr, "%s\n", usage); exit(2); }
	if ((argc - 1) != 1)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	if (unlink(argv[1]) != 0)
		return (warn("%s", "unlink failed"), 1);

	return 0;
}
