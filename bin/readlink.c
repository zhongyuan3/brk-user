#include <getopt.h>
#include <err.h>
#include <brk/limits.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>

static const char usage[] = "Usage: readlink [-n] PATH...\n"
			    "Print the target of each symbolic link.\n"
			    "\n"
			    "Options:\n"
			    "  -n       do not append a newline\n"
			    "  --help   display this help and exit";

static const struct option opts[] = {
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+n";

int main(int argc, char *argv[])
{
	int no_newline = 0;
	int opt;
	int ret = 0;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'n')
			no_newline = 1;
	}

	if ((argc - optind) == 0)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	for (int i = 0; i < (argc - optind); i++) {
		const char *path = argv[optind + i];
		char buf[PATH_MAX + 1];
		ssize_t n = readlink(path, buf, sizeof(buf) - 1);

		if (n < 0) {
			ret = (warn("%s", path), 1);
			continue;
		}
		buf[n] = '\0';
		fputs(buf, stdout);
		if (!no_newline)
			putchar('\n');
	}
	return ret;
}
