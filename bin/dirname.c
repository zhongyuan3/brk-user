#include <err.h>
#include <brk/limits.h>
#include <string.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

static const char help[] = "Usage: dirname PATH\n"
			   "Print PATH with its last component removed.";

int main(int argc, char *argv[])
{
	char path[PATH_MAX];

	if (argc > 1 && !strcmp(argv[1], "--help"))
		{ puts(help); exit(0); }
	if (argc != 2)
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

	char *slash = strrchr(path, '/');
	if (!slash) {
		puts(".");
		return 0;
	}
	if (slash == path) {
		puts("/");
		return 0;
	}

	*slash = '\0';
	len = strlen(path);
	while (len > 1 && path[len - 1] == '/')
		path[--len] = '\0';
	puts(path);
	return 0;
}
