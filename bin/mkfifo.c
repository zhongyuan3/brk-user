#include <getopt.h>
#include <err.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/types.h>

static const char usage[] = "Usage: mkfifo [-m MODE] NAME...\n"
			    "Create named pipes (FIFOs).\n"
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

int main(int argc, char *argv[])
{
	mode_t mode = 0666;
	int opt;
	int ret = 0;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'm' && parse_mode(optarg, &mode) != 0)
			{ fprintf(stderr, "%s\n", usage); exit(2); }
	}

	if ((argc - optind) == 0)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	for (int i = 0; i < (argc - optind); i++) {
		const char *path = argv[optind + i];

		if (mkfifo(path, mode) != 0) {
			warnx("%s: %s", path, strerror(errno));
			ret = 1;
		}
	}

	return ret;
}
