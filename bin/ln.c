#include <getopt.h>
#include <err.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdbool.h>
#include <stdlib.h>

static const char usage[] = "Usage: ln [-sf] TARGET LINK_NAME\n"
			    "Create a hard link, or a symbolic link with -s.\n"
			    "\n"
			    "Options:\n"
			    "  -s       create a symbolic link\n"
			    "  -f       remove an existing destination first\n"
			    "  --help   display this help and exit";

static const struct option opts[] = {
	{ "symbolic", no_argument, NULL, 's' },
	{ "force", no_argument, NULL, 'f' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+sf";

int main(int argc, char *argv[])
{
	bool symbolic = false;
	bool force = false;
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 's')
			symbolic = true;
		if (opt == 'f')
			force = true;
	}

	if ((argc - optind) != 2)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	const char *target = argv[optind];
	const char *linkname = argv[optind + 1];

	if (force)
		unlink(linkname);

	int ret = symbolic ? symlink(target, linkname) : link(target, linkname);

	if (ret != 0)
		return (warn("%s", symbolic ? "symlink failed" :
						     "link failed"), 1);

	return 0;
}
