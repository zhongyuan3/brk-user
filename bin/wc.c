#include <getopt.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>

static const char usage[] = "Usage: wc [-lwc] [FILE...]\n"
			    "Count lines, words and bytes.\n"
			    "\n"
			    "Options:\n"
			    "  -l       count lines\n"
			    "  -w       count words\n"
			    "  -c       count bytes\n"
			    "  --help   display this help and exit";

static const struct option opts[] = {
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+lwc";

struct wc_count {
	unsigned long lines;
	unsigned long words;
	unsigned long bytes;
};

static int count_fd(int fd, struct wc_count *c)
{
	char buf[1024];
	bool word = false;

	memset(c, 0, sizeof(*c));

	for (;;) {
		ssize_t rcnt = read(fd, buf, sizeof(buf));

		if (rcnt < 0) {
			if (errno == EINTR)
				continue;
			return (warn("%s", "read error"), 1);
		}
		if (rcnt == 0)
			break;

		for (ssize_t i = 0; i < rcnt; i++) {
			c->bytes++;
			if (buf[i] == '\n')
				c->lines++;
			if (strchr(" \r\t\n\v\f", buf[i])) {
				word = false;
			} else if (!word) {
				c->words++;
				word = true;
			}
		}
	}
	return 0;
}

static void print_count(const struct wc_count *c, bool l, bool w, bool b,
			const char *name)
{
	bool first = true;

	if (l) {
		printf("%lu", c->lines);
		first = false;
	}
	if (w) {
		printf("%s%lu", first ? "" : " ", c->words);
		first = false;
	}
	if (b) {
		printf("%s%lu", first ? "" : " ", c->bytes);
		first = false;
	}
	if (name && name[0]) {
		if (!first)
			putchar(' ');
		fputs(name, stdout);
	}
	putchar('\n');
}

int main(int argc, char *argv[])
{
	bool show_l = false, show_w = false, show_c = false;
	struct wc_count total = { 0, 0, 0 };
	int opt;
	int ret = 0;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'l')
			show_l = true;
		if (opt == 'w')
			show_w = true;
		if (opt == 'c')
			show_c = true;
	}

	if (!show_l && !show_w && !show_c)
		show_l = show_w = show_c = true;

	if ((argc - optind) == 0) {
		struct wc_count c;

		if (count_fd(STDIN_FILENO, &c) != 0)
			return 1;
		print_count(&c, show_l, show_w, show_c, "");
		return 0;
	}

	for (int i = 0; i < (argc - optind); i++) {
		const char *path = argv[optind + i];
		struct wc_count c;
		int fd = open(path, O_RDONLY);

		if (fd < 0) {
			ret = (warn("%s", "open failed"), 1);
			continue;
		}
		if (count_fd(fd, &c) != 0) {
			ret = 1;
		} else {
			print_count(&c, show_l, show_w, show_c, path);
			total.lines += c.lines;
			total.words += c.words;
			total.bytes += c.bytes;
		}
		close(fd);
	}

	if ((argc - optind) > 1)
		print_count(&total, show_l, show_w, show_c, "total");

	return ret;
}
