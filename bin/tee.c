#include <getopt.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>

#define TEE_MAX_FILES 16

static const char usage[] =
	"Usage: tee [-a] [FILE...]\n"
	"Copy standard input to standard output and FILE(s).\n"
	"\n"
	"Options:\n"
	"  -a       append to files instead of overwriting\n"
	"  --help   display this help and exit";

static const struct option opts[] = {
	{ "append", no_argument, NULL, 'a' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+a";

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

int main(int argc, char *argv[])
{
	bool append = false;
	int fds[TEE_MAX_FILES + 1];
	int nfds = 1;
	int opt;
	int ret = 0;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'a')
			append = true;
	}

	if ((argc - optind) > TEE_MAX_FILES)
		return (warnx("too many files"), 1);

	fds[0] = STDOUT_FILENO;
	for (int i = 0; i < (argc - optind); i++) {
		int flags = O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC);
		int fd = open(argv[optind + i], flags, 0644);

		if (fd < 0) {
			ret = (warn("%s", "cannot open"), 1);
			continue;
		}
		fds[nfds++] = fd;
	}

	char buf[4096];
	for (;;) {
		ssize_t rcnt = read(STDIN_FILENO, buf, sizeof(buf));

		if (rcnt < 0) {
			if (errno == EINTR)
				continue;
			ret = (warn("%s", "read error"), 1);
			break;
		}
		if (rcnt == 0)
			break;

		for (int i = 0; i < nfds; i++) {
			if (write_all(fds[i], buf, (size_t)rcnt)) {
				warn("%s", "write error");
				ret = 1;
			}
		}
	}

	for (int i = 1; i < nfds; i++)
		close(fds[i]);

	return ret;
}
