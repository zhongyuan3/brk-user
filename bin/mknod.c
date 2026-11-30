#include <getopt.h>
#include <err.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/types.h>

static const char usage[] =
	"Usage: mknod [-m MODE] NAME TYPE [MAJOR MINOR]\n"
	"Create a special file.\n"
	"\n"
	"TYPE is one of:\n"
	"  b       block device (requires MAJOR and MINOR)\n"
	"  c       character device (requires MAJOR and MINOR)\n"
	"  p       FIFO (same as mkfifo)\n"
	"\n"
	"Options:\n"
	"  -m MODE  set file permission bits (octal)\n"
	"  --help   display this help and exit";

static const struct option opts[] = {
	{ "mode", required_argument, NULL, 'm' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+m:";

static int parse_mode(const char *s, mode_t *out)
{
	char *end;
	unsigned long v;

	if (!s || !s[0])
		return -1;
	v = strtoul(s, &end, 8);
	if (*end || v > 07777)
		return -1;
	*out = (mode_t)v;
	return 0;
}

static int parse_number(const char *s, unsigned long max, unsigned long *out)
{
	char *end;
	unsigned long v;

	if (!s || !s[0])
		return -1;
	v = strtoul(s, &end, 0);
	if (*end || v > max)
		return -1;
	*out = v;
	return 0;
}

int main(int argc, char *argv[])
{
	mode_t perm = 0666;
	mode_t mode;
	dev_t dev = 0;
	char type;
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'm' && parse_mode(optarg, &perm) != 0)
			{ fprintf(stderr, "%s\n", usage); exit(2); }
	}

	if ((argc - optind) < 2)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	const char *path = argv[optind];
	const char *type_s = argv[optind + 1];

	if (!type_s[0] || type_s[1])
		{ fprintf(stderr, "%s\n", usage); exit(2); }
	type = type_s[0];

	switch (type) {
	case 'p':
		if ((argc - optind) != 2)
			{ fprintf(stderr, "%s\n", usage); exit(2); }
		mode = S_IFIFO | perm;
		break;
	case 'b':
	case 'c': {
		unsigned long major, minor;

		if ((argc - optind) != 4)
			{ fprintf(stderr, "%s\n", usage); exit(2); }
		if (parse_number(argv[optind + 2], 255, &major) != 0 ||
		    parse_number(argv[optind + 3], 0xfffff, &minor) !=
			    0)
			{ fprintf(stderr, "%s\n", usage); exit(2); }

		mode = (type == 'b' ? S_IFBLK : S_IFCHR) | perm;
		dev = (dev_t)((major << 20) | minor);
		if (type == 'b')
			dev |= (dev_t)1 << 28;
		break;
	}
	default:
		{ fprintf(stderr, "%s\n", usage); exit(2); }
	}

	if (mknod(path, mode, dev) != 0)
		return (warnx("%s: %s", path, strerror(errno)), 1);

	return 0;
}
