#include <getopt.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/types.h>

static const char help[] =
	"Usage: od [-A BASE] [-t TYPE] [FILE...]\n"
	"Dump FILE(s) in a simple octal/hex/character format.\n"
	"\n"
	"Options:\n"
	"  -A BASE   address base: o (octal), x (hex), d (decimal), n (none)\n"
	"  -t TYPE   output type: x1, o1, u1, or c\n"
	"  --help    display this help and exit";

static const struct option opts[] = {
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+A:t:";

static void print_address(unsigned long offset, char base)
{
	switch (base) {
	case 'n':
		break;
	case 'x':
		printf("%07lx ", offset);
		break;
	case 'd':
		printf("%07lu ", offset);
		break;
	case 'o':
	default:
		printf("%07lo ", offset);
		break;
	}
}

static void print_byte(unsigned char c, char type)
{
	switch (type) {
	case 'o':
		printf("%03o ", c);
		break;
	case 'u':
		printf("%3u ", c);
		break;
	case 'c':
		if (c >= 0x20 && c < 0x7f)
			printf("%3c ", c);
		else if (c == '\n')
			printf(" \\n ");
		else if (c == '\t')
			printf(" \\t ");
		else if (c == '\r')
			printf(" \\r ");
		else
			printf("  . ");
		break;
	case 'x':
	default:
		printf("%02x ", c);
		break;
	}
}

static int dump_fd(int fd, unsigned long *offset, char addr_base, char type)
{
	unsigned char buf[16];

	for (;;) {
		ssize_t n = read(fd, buf, sizeof(buf));

		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			break;

		print_address(*offset, addr_base);
		for (ssize_t i = 0; i < n; i++)
			print_byte(buf[i], type);
		putchar('\n');
		*offset += (unsigned long)n;
	}
	return 0;
}

int main(int argc, char *argv[])
{
	char addr_base = 'o';
	char type = 'o';
	int opt;
	int ret = 0;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(help); exit(0); }
		if (opt == 'A') {
			if (optarg[0] && strchr("oxdn", optarg[0]) &&
			    !optarg[1])
				addr_base = optarg[0];
			else
				return (warnx("invalid address base '%s'",
						    optarg), 1);
		}
		if (opt == 't') {
			if ((optarg[0] == 'x' || optarg[0] == 'o' ||
			     optarg[0] == 'u' || optarg[0] == 'c') &&
			    (!optarg[1] || (optarg[1] == '1' && !optarg[2])))
				type = optarg[0];
			else
				return (warnx("unsupported type '%s'",
						    optarg), 1);
		}
	}

	unsigned long offset = 0;

	if ((argc - optind) == 0) {
		if (dump_fd(STDIN_FILENO, &offset, addr_base, type) != 0)
			return (warn("%s", "read"), 1);
		return 0;
	}

	for (int i = 0; i < (argc - optind); i++) {
		const char *path = argv[optind + i];
		int fd = !strcmp(path, "-") ? STDIN_FILENO :
					      open(path, O_RDONLY);

		if (fd < 0) {
			ret = (warn("%s", path), 1);
			continue;
		}
		if (dump_fd(fd, &offset, addr_base, type) != 0)
			ret = (warn("%s", path), 1);
		if (fd != STDIN_FILENO)
			close(fd);
	}
	return ret;
}
