#include <getopt.h>
#include <err.h>
#include <brk/limits.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/types.h>

static const char usage[] = "Usage: rm [-f] [-r] FILE...\n"
			    "Remove FILE(s).\n"
			    "\n"
			    "Options:\n"
			    "  -f       ignore missing files\n"
			    "  -r       remove directories recursively\n"
			    "  --help   display this help and exit";

static const struct option opts[] = {
	{ "force", no_argument, NULL, 'f' },
	{ "recursive", no_argument, NULL, 'r' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+fr";

static int join_path(char *out, size_t size, const char *dir, const char *name)
{
	int n = snprintf(out, size, "%s/%s", dir, name);

	if (n < 0 || (size_t)n >= size) {
		errno = ENAMETOOLONG;
		return -1;
	}
	return 0;
}

static int remove_path(const char *path, bool recursive, bool force)
{
	struct stat st;
	char lbuf[PATH_MAX];
	char buf[4096];
	size_t used = 0;
	int fd;
	int ret = 0;

	/* Do not follow a symlink: remove the link itself. */
	if (readlink(path, lbuf, sizeof(lbuf)) >= 0) {
		if (unlink(path) != 0)
			return (warn("%s", "cannot remove"), 1);
		return 0;
	}

	if (stat(path, &st) != 0) {
		if (force && errno == ENOENT)
			return 0;
		return (warn("%s", "cannot stat"), 1);
	}

	if (!S_ISDIR(st.st_mode)) {
		if (unlink(path) != 0)
			return (warn("%s", "cannot remove"), 1);
		return 0;
	}

	if (!recursive)
		return (warnx("cannot remove directory '%s' without -r",
				    path), 1);

	fd = open(path, O_RDONLY | O_DIRECTORY);
	if (fd < 0)
		return (warn("%s", "cannot open directory"), 1);

	for (;;) {
		ssize_t rcnt =
			posix_getdents(fd, buf + used, sizeof(buf) - used, 0);

		if (rcnt < 0) {
			if (errno == EINTR)
				continue;
			warn("%s", "posix_getdents failed");
			ret = -1;
			break;
		}
		if (rcnt == 0)
			break;
		used += (size_t)rcnt;

		struct posix_dent *d = (struct posix_dent *)buf;
		size_t pos = 0;

		while (pos < used) {
			if (d->d_reclen == 0)
				break;
			if (strcmp(d->d_name, ".") && strcmp(d->d_name, "..")) {
				char child[PATH_MAX];

				if (join_path(child, sizeof(child), path,
					      d->d_name) != 0) {
					warn("%s", "path too long");
					ret = -1;
				} else if (remove_path(child, recursive,
						       force) != 0) {
					ret = -1;
				}
			}
			pos += d->d_reclen;
			d = (struct posix_dent *)((char *)d + d->d_reclen);
		}
		used = 0;
	}
	close(fd);

	if (rmdir(path) != 0) {
		if (!(force && errno == ENOENT))
			ret = (warn("%s", "cannot remove directory"), 1);
	}
	return ret;
}

int main(int argc, char *argv[])
{
	bool force = false;
	bool recursive = false;
	int opt;
	int ret = 0;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'f')
			force = true;
		if (opt == 'r')
			recursive = true;
	}

	if ((argc - optind) == 0)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	for (int i = 0; i < (argc - optind); i++) {
		if (remove_path(argv[optind + i], recursive, force) !=
		    0)
			ret = 1;
	}

	return ret;
}
