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

static const char usage[] =
	"Usage: cp [-r] SOURCE... DEST\n"
	"Copy files.  With -r, copy directories recursively.";

static const struct option opts[] = {
	{ "recursive", no_argument, NULL, 'r' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+r";

static const char *base_name(const char *path)
{
	const char *base = strrchr(path, '/');

	return base ? base + 1 : path;
}

static int write_all(int fd, const char *buf, size_t len)
{
	while (len) {
		ssize_t n = write(fd, buf, len);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0) {
			errno = EIO;
			return -1;
		}
		buf += n;
		len -= (size_t)n;
	}
	return 0;
}

static int copy_file(const char *src, const char *dest)
{
	char buf[4096];
	struct stat st;
	int in = -1, out = -1;
	int ret = -1;

	if (stat(src, &st) != 0)
		return (warn("%s", "stat failed"), 1);

	in = open(src, O_RDONLY);
	if (in < 0)
		return (warn("%s", "open failed"), 1);

	out = open(dest, O_WRONLY | O_CREAT | O_TRUNC,
		   st.st_mode & (S_IRWXU | S_IRWXG | S_IRWXO));
	if (out < 0) {
		warn("%s", "open failed");
		goto out;
	}

	for (;;) {
		ssize_t rcnt = read(in, buf, sizeof(buf));

		if (rcnt < 0) {
			if (errno == EINTR)
				continue;
			warn("%s", "read failed");
			goto out;
		}
		if (rcnt == 0)
			break;
		if (write_all(out, buf, (size_t)rcnt)) {
			warn("%s", "write failed");
			goto out;
		}
	}
	ret = 0;

out:
	if (in >= 0)
		close(in);
	if (out >= 0)
		close(out);
	return ret;
}

static int join_path(char *out, size_t size, const char *dir, const char *name)
{
	int n = snprintf(out, size, "%s/%s", dir, name);

	if (n < 0 || (size_t)n >= size) {
		errno = ENAMETOOLONG;
		return -1;
	}
	return 0;
}

static int copy_tree(const char *src, const char *dest, bool recursive);

static int copy_dir(const char *src, const char *dest, bool recursive)
{
	char dbuf[4096];
	size_t used = 0;
	int fd = open(src, O_RDONLY | O_DIRECTORY);
	int ret = -1;

	if (fd < 0)
		return (warn("%s", "open directory failed"), 1);

	if (mkdir(dest, 0755) != 0 && errno != EEXIST) {
		warn("%s", "mkdir failed");
		goto out;
	}

	for (;;) {
		ssize_t rcnt =
			posix_getdents(fd, dbuf + used, sizeof(dbuf) - used, 0);

		if (rcnt < 0) {
			if (errno == EINTR)
				continue;
			warn("%s", "posix_getdents failed");
			goto out;
		}
		if (rcnt == 0)
			break;
		used += (size_t)rcnt;

		struct posix_dent *d = (struct posix_dent *)dbuf;
		size_t pos = 0;

		while (pos < used) {
			if (d->d_reclen == 0)
				break;
			if (strcmp(d->d_name, ".") && strcmp(d->d_name, "..")) {
				char sp[PATH_MAX], dp[PATH_MAX];

				if (join_path(sp, sizeof(sp), src, d->d_name) ||
				    join_path(dp, sizeof(dp), dest,
					      d->d_name)) {
					warn("%s", "path too long");
					goto out;
				}
				copy_tree(sp, dp, recursive);
			}
			pos += d->d_reclen;
			d = (struct posix_dent *)((char *)d + d->d_reclen);
		}
		used = 0;
	}
	ret = 0;

out:
	close(fd);
	return ret;
}

static int copy_tree(const char *src, const char *dest, bool recursive)
{
	struct stat st;

	if (stat(src, &st) != 0)
		return (warn("%s", "stat failed"), 1);

	if (S_ISDIR(st.st_mode)) {
		if (!recursive)
			return (warnx("omitting directory '%s'", src), 1);
		return copy_dir(src, dest, recursive);
	}

	return copy_file(src, dest);
}

int main(int argc, char *argv[])
{
	bool recursive = false;
	int opt;
	int ret = 0;
	char target[PATH_MAX];

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'r')
			recursive = true;
	}

	if ((argc - optind) < 2)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	const char *dest =
		argv[argc - 1];
	struct stat dst;
	bool dest_is_dir = stat(dest, &dst) == 0 && S_ISDIR(dst.st_mode);

	if ((argc - optind) > 2 && !dest_is_dir)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	for (int i = 0; i < (argc - optind) - 1; i++) {
		const char *src = argv[optind + i];
		const char *out = dest;

		if (dest_is_dir) {
			if (join_path(target, sizeof(target), dest,
				      base_name(src)) != 0) {
				warn("%s", "path too long");
				ret = 1;
				continue;
			}
			out = target;
		}

		if (copy_tree(src, out, recursive) != 0)
			ret = 1;
	}

	return ret;
}
