#include <getopt.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>

static const char help[] =
	"Usage: cmp [-s] [-l] FILE1 FILE2\n"
	"Compare two files byte by byte.\n"
	"\n"
	"Options:\n"
	"  -s       print nothing; only set the exit status\n"
	"  -l       print every differing byte\n"
	"  --help   display this help and exit";

static const struct option opts[] = {
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+sl";

static ssize_t read_chunk(int fd, unsigned char *buf, size_t cap)
{
	size_t used = 0;

	while (used < cap) {
		ssize_t n = read(fd, buf + used, cap - used);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			break;
		used += (size_t)n;
	}
	return (ssize_t)used;
}

int main(int argc, char *argv[])
{
	bool silent = false;
	bool list = false;
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(help); exit(0); }
		if (opt == 's')
			silent = true;
		if (opt == 'l')
			list = true;
	}

	if ((argc - optind) != 2)
		{ fprintf(stderr, "%s\n", help); exit(2); }

	const char *name1 = argv[optind];
	const char *name2 = argv[optind + 1];

	if (!strcmp(name1, "-") && !strcmp(name2, "-"))
		return (warnx("both inputs cannot be standard input"), 1);

	int fd1 = !strcmp(name1, "-") ? STDIN_FILENO : open(name1, O_RDONLY);
	int fd2 = !strcmp(name2, "-") ? STDIN_FILENO : open(name2, O_RDONLY);

	if (fd1 < 0)
		return (warn("%s", name1), 1);
	if (fd2 < 0) {
		if (fd1 != STDIN_FILENO)
			close(fd1);
		return (warn("%s", name2), 1);
	}

	unsigned char b1[4096];
	unsigned char b2[4096];
	unsigned long offset = 0;
	unsigned long line = 1;
	bool differ = false;

	for (;;) {
		ssize_t n1 = read_chunk(fd1, b1, sizeof(b1));
		ssize_t n2 = read_chunk(fd2, b2, sizeof(b2));

		if (n1 < 0 || n2 < 0) {
			warn("%s", n1 < 0 ? name1 : name2);
			differ = true;
			break;
		}

		ssize_t common = n1 < n2 ? n1 : n2;

		for (ssize_t i = 0; i < common; i++) {
			if (b1[i] != b2[i]) {
				differ = true;
				if (silent) {
					goto done;
				}
				if (list) {
					printf("%6lu %3o %3o\n", offset + i + 1,
					       b1[i], b2[i]);
				} else {
					printf("%s %s differ: byte %lu, line %lu\n",
					       name1, name2, offset + i + 1,
					       line);
					goto done;
				}
			}
			if (b1[i] == '\n')
				line++;
		}

		if (n1 != n2) {
			if (!silent && !list)
				printf("cmp: EOF on %s after byte %lu\n",
				       n1 < n2 ? name1 : name2,
				       offset + (unsigned long)common);
			differ = true;
			break;
		}
		if (n1 == 0)
			break;
		offset += (unsigned long)common;
	}

done:
	if (fd1 != STDIN_FILENO)
		close(fd1);
	if (fd2 != STDIN_FILENO)
		close(fd2);
	return differ ? 1 : 0;
}
