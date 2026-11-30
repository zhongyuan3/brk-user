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

static int parse_ulong_arg(const char *s, unsigned long *out,
			   unsigned long min, unsigned long max)
{
	char *end;
	unsigned long n;

	if (!s || !s[0]) {
		warnx("invalid number");
		return -1;
	}

	n = strtoul(s, &end, 10);
	if (*end != '\0') {
		warnx("invalid number '%s'", s);
		return -1;
	}
	if (n < min || n > max) {
		warnx("number out of range: '%s'", s);
		return -1;
	}

	*out = n;
	return 0;
}

static const char usage[] =
	"Usage: chown [-R] OWNER[:GROUP] FILE...\n"
	"Change the owner and/or group of each FILE.\n"
	"OWNER and GROUP must be numeric IDs; use -1 to leave one unchanged.\n"
	"\n"
	"Options:\n"
	"  -R, --recursive   change files and directories recursively\n"
	"  --help            display this help and exit";

static int join_path(char *out, size_t size, const char *dir, const char *name)
{
	int n = snprintf(out, size, "%s/%s", dir, name);

	if (n < 0 || (size_t)n >= size) {
		errno = ENAMETOOLONG;
		return -1;
	}
	return 0;
}

static int parse_owner(const char *spec, long *uid, long *gid)
{
	char buf[64];
	char *owner = buf;
	char *group = NULL;
	unsigned long v;

	if (strlen(spec) >= sizeof(buf))
		return -1;
	strcpy(buf, spec);

	*uid = -1;
	*gid = -1;

	char *colon = strchr(buf, ':');
	if (colon) {
		*colon = '\0';
		group = colon + 1;
	}

	if (*owner) {
		if (parse_ulong_arg(owner, &v, 0, 0xffffffffUL) != 0)
			return -1;
		*uid = (long)v;
	}

	if (group && *group) {
		if (parse_ulong_arg(group, &v, 0, 0xffffffffUL) != 0)
			return -1;
		*gid = (long)v;
	}

	if (!owner[0] && (!group || !*group))
		return -1;

	return 0;
}

static int chown_tree(const char *path, uid_t uid, gid_t gid, bool recursive)
{
	struct stat st;

	if (chown(path, uid, gid) != 0) {
		warnx("%s: %s", path, strerror(errno));
		return -1;
	}

	if (!recursive)
		return 0;

	if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode))
		return 0;

	int fd = open(path, O_RDONLY | O_DIRECTORY);
	if (fd < 0) {
		warnx("%s: %s", path, strerror(errno));
		return -1;
	}

	char dbuf[4096];
	size_t used = 0;
	int ret = 0;

	for (;;) {
		ssize_t rcnt =
			posix_getdents(fd, dbuf + used, sizeof(dbuf) - used, 0);

		if (rcnt < 0) {
			if (errno == EINTR)
				continue;
			warnx("%s: %s", path, strerror(errno));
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
			if (strcmp(d->d_name, ".") && strcmp(d->d_name, "..") &&
			    d->d_type != DT_LNK) {
				char child[PATH_MAX];

				if (join_path(child, sizeof(child), path,
					      d->d_name) != 0) {
					warnx("%s: path too long",
						      path);
					ret = -1;
				} else if (chown_tree(child, uid, gid, true) !=
					   0) {
					ret = -1;
				}
			}
			pos += d->d_reclen;
			d = (struct posix_dent *)((char *)d + d->d_reclen);
		}
		used = 0;
	}

	close(fd);
	return ret;
}

int main(int argc, char *argv[])
{
	bool recursive = false;
	long uid, gid;
	int i = 1;
	int ret = 0;

	while (i < argc) {
		if (!strcmp(argv[i], "--help"))
			{ puts(usage); exit(0); }
		if (!strcmp(argv[i], "-R") || !strcmp(argv[i], "--recursive")) {
			recursive = true;
			i++;
			continue;
		}
		if (!strcmp(argv[i], "--")) {
			i++;
			break;
		}
		break;
	}

	if (argc - i < 2)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	if (parse_owner(argv[i++], &uid, &gid) != 0)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	for (; i < argc; i++) {
		if (chown_tree(argv[i], (uid_t)uid, (gid_t)gid, recursive) != 0)
			ret = 1;
	}

	return ret;
}
