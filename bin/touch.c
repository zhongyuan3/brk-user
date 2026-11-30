#include <getopt.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <stdlib.h>

static const char usage[] =
	"Usage: touch [-acm] FILE...\n"
	"Update the access and modification times of each FILE.\n"
	"\n"
	"Options:\n"
	"  -a       change only the access time\n"
	"  -c       do not create files that do not exist\n"
	"  -m       change only the modification time\n"
	"  --help   display this help and exit";

static const struct option opts[] = {
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+acm";

static int touch_one(const char *path, bool no_create, bool do_atime,
		     bool do_mtime)
{
	struct timespec times[2];
	struct timespec *tp = NULL;

	if (!no_create) {
		int fd = open(path, O_WRONLY | O_CREAT, 0666);

		if (fd < 0) {
			warnx("%s: %s", path, strerror(errno));
			return -1;
		}
		close(fd);
	} else {
		struct stat st;

		if (stat(path, &st) != 0) {
			if (errno == ENOENT)
				return 0;
			warnx("%s: %s", path, strerror(errno));
			return -1;
		}
	}

	if (do_atime && do_mtime) {
		tp = NULL;
	} else {
		times[0].tv_sec = 0;
		times[0].tv_nsec = do_atime ? UTIME_NOW : UTIME_OMIT;
		times[1].tv_sec = 0;
		times[1].tv_nsec = do_mtime ? UTIME_NOW : UTIME_OMIT;
		tp = times;
	}

	if (utimensat(AT_FDCWD, path, tp, 0) != 0) {
		warnx("%s: %s", path, strerror(errno));
		return -1;
	}
	return 0;
}

int main(int argc, char *argv[])
{
	bool no_create = false;
	bool do_atime = false;
	bool do_mtime = false;
	int opt;
	int ret = 0;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'a')
			do_atime = true;
		if (opt == 'c')
			no_create = true;
		if (opt == 'm')
			do_mtime = true;
	}

	if (!do_atime && !do_mtime)
		do_atime = do_mtime = true;

	if ((argc - optind) == 0)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	for (int i = 0; i < (argc - optind); i++) {
		if (touch_one(argv[optind + i], no_create, do_atime,
			      do_mtime) != 0)
			ret = 1;
	}

	return ret;
}
