#include <err.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>

static const char usage[] = "Usage: link <target> <linkname>";

int main(int argc, char *argv[])
{

	if ((argc - 1) < 2) { fprintf(stderr, "%s\n", usage); exit(2); }
	if ((argc - 1) != 2)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	if (link(argv[1], argv[1 + 1]) != 0)
		return (warn("%s", "link failed"), 1);

	return 0;
}
