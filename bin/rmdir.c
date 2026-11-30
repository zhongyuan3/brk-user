#include <err.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>

static const char usage[] = "Usage: rmdir DIR...\n"
			    "Remove empty directories.";

int main(int argc, char *argv[])
{
	int ret = 0;

	if (argc > 1 && !strcmp(argv[1], "--help"))
		{ puts(usage); exit(0); }
	if (argc < 2)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	for (int i = 1; i < argc; i++) {
		if (rmdir(argv[i]) != 0)
			ret = (warn("%s", argv[i]), 1);
	}
	return ret;
}
