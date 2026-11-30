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

static const char usage[] = "Usage: mv SOURCE... DEST\n"
			    "Move or rename files and directories.";

static const struct option opts[] = {
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+";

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

static int join_path(char *out, size_t size, const char *dir, const char *name)
{
	int n = snprintf(out, size, "%s/%s", dir, name);

	if (n < 0 || (size_t)n >= size) {
		errno = ENAMETOOLONG;
		return -1;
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

static int copy_tree(const char *src, const char *dest);

static int copy_dir(const char *src, const char *dest)
{
	char dbuf[4096];
	size_t used = 0;
	int fd, ret = -1;

	if (mkdir(dest, 0755) != 0 && errno != EEXIST)
		return (warn("%s", "mkdir failed"), 1);

	fd = open(src, O_RDONLY | O_DIRECTORY);
	if (fd < 0)
		return (warn("%s", "open directory failed"), 1);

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
				if (copy_tree(sp, dp) != 0) {
					ret = -1;
					goto out;
				}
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

static int copy_tree(const char *src, const char *dest)
{
	struct stat st;

	if (stat(src, &st) != 0)
		return (warn("%s", "stat failed"), 1);

	if (S_ISDIR(st.st_mode))
		return copy_dir(src, dest);
	return copy_file(src, dest);
}

static int remove_tree(const char *path)
{
	struct stat st;
	char dbuf[4096], lbuf[PATH_MAX];
	size_t used = 0;
	int fd, ret = 0;

	if (readlink(path, lbuf, sizeof(lbuf)) >= 0)
		return unlink(path) == 0 ? 0 :
					   (warn("%s", "remove failed"), 1);

	if (stat(path, &st) != 0)
		return (warn("%s", "stat failed"), 1);

	if (!S_ISDIR(st.st_mode))
		return unlink(path) == 0 ? 0 :
					   (warn("%s", "remove failed"), 1);

	fd = open(path, O_RDONLY | O_DIRECTORY);
	if (fd < 0)
		return (warn("%s", "open directory failed"), 1);

	for (;;) {
		ssize_t rcnt =
			posix_getdents(fd, dbuf + used, sizeof(dbuf) - used, 0);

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

		struct posix_dent *d = (struct posix_dent *)dbuf;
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
				} else if (remove_tree(child) != 0) {
					ret = -1;
				}
			}
			pos += d->d_reclen;
			d = (struct posix_dent *)((char *)d + d->d_reclen);
		}
		used = 0;
	}
	close(fd);

	if (rmdir(path) != 0)
		ret = (warn("%s", "remove directory failed"), 1);

	return ret;
}

static int move_one(const char *src, const char *dest)
{
	if (rename(src, dest) == 0)
		return 0;

	if (errno != EXDEV)
		return (warn("%s", "cannot move"), 1);

	if (copy_tree(src, dest) != 0)
		return 1;

	if (remove_tree(src) != 0) {
		remove_tree(dest);
		return 1;
	}
	return 0;
}

int main(int argc, char *argv[])
{
	struct stat dst;
	char target[PATH_MAX];
	int opt;
	int ret = 0;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
	}

	if ((argc - optind) < 2)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	const char *dest =
		argv[argc - 1];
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

		if (move_one(src, out) != 0)
			ret = 1;
	}

	return ret;
}
