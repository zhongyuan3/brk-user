#include <getopt.h>
#include <err.h>
#include <brk/limits.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>

static const char usage[] = "Usage: mkdir [-p] DIR...\n"
			    "Create directory (or directories).\n"
			    "\n"
			    "Options:\n"
			    "  -p       create parent directories as needed\n"
			    "  --help   display this help and exit";

static const struct option opts[] = {
	{ "parents", no_argument, NULL, 'p' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+p";

static int make_parents(const char *path)
{
	char tmp[PATH_MAX];
	int ret = 0;

	if (strlen(path) >= sizeof(tmp)) {
		warnx("path too long");
		return -1;
	}
	strcpy(tmp, path);

	for (char *p = tmp + 1; *p; p++) {
		if (*p != '/')
			continue;
		*p = '\0';
		if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
			warn("%s", "cannot create directory");
			ret = -1;
			break;
		}
		*p = '/';
	}

	if (ret == 0 && mkdir(path, 0755) != 0 && errno != EEXIST) {
		warn("%s", "cannot create directory");
		ret = -1;
	}

	return ret;
}

int main(int argc, char *argv[])
{
	bool parents = false;
	int opt;
	int ret = 0;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'p')
			parents = true;
	}

	if ((argc - optind) == 0)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	for (int i = 0; i < (argc - optind); i++) {
		const char *path = argv[optind + i];
		int err;

		if (parents)
			err = make_parents(path);
		else if (mkdir(path, 0755) != 0) {
			warn("%s", "cannot create directory");
			err = -1;
		} else {
			err = 0;
		}

		if (err)
			ret = 1;
	}

	return ret;
}
