#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <err.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/types.h>

static const char usage[] = "Usage: netstat\n"
			    "Show active TCP connections from /proc/tcp.";

static const struct option opts[] = {
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+";

int main(int argc, char *argv[])
{
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
	}

	if ((argc - optind) != 0)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	int fd = open("/proc/tcp", O_RDONLY);

	if (fd < 0)
		return (warn("%s", "cannot open /proc/tcp"), 1);

	printf("Active TCP connections\n");

	char buf[512];
	for (;;) {
		ssize_t n = read(fd, buf, sizeof(buf));

		if (n < 0) {
			if (errno == EINTR)
				continue;
			close(fd);
			return (warn("%s", "read /proc/tcp failed"), 1);
		}
		if (n == 0)
			break;
		char *p = buf;
		ssize_t left = n;

		while (left > 0) {
			ssize_t w = write(STDOUT_FILENO, p, (size_t)left);

			if (w < 0) {
				if (errno == EINTR)
					continue;
				close(fd);
				return (warn("%s", "write failed"), 1);
			}
			p += w;
			left -= w;
		}
	}
	close(fd);
	return 0;
}
