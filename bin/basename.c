#include <err.h>
#include <brk/limits.h>
#include <string.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

static const char help[] = "Usage: basename PATH [SUFFIX]\n"
			   "Print PATH with its directory components removed.\n"
			   "If SUFFIX is given, remove it from the result.";

int main(int argc, char *argv[])
{
	char path[PATH_MAX];

	if (argc > 1 && !strcmp(argv[1], "--help"))
		{ puts(help); exit(0); }
	if (argc < 2 || argc > 3)
		{ fprintf(stderr, "%s\n", help); exit(2); }

	if (strlen(argv[1]) >= sizeof(path))
		return (warnx("path too long"), 1);
	strcpy(path, argv[1]);

	size_t len = strlen(path);
	while (len > 1 && path[len - 1] == '/')
		path[--len] = '\0';
	if (len == 0) {
		puts(".");
		return 0;
	}

	char *base = strrchr(path, '/');
	base = base ? base + 1 : path;
	if (!base[0]) {
		puts("/");
		return 0;
	}

	if (argc == 3) {
		size_t blen = strlen(base);
		size_t slen = strlen(argv[2]);

		if (blen > slen && !strcmp(base + blen - slen, argv[2]))
			base[blen - slen] = '\0';
	}

	puts(base);
	return 0;
}
