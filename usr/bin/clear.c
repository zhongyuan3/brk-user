#include <err.h>
#include <errno.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <string.h>

/* Home the cursor and erase the whole screen (ANSI/VT100). */
static const char clear_seq[] = "\033[H\033[2J";

static int write_clear(void)
{
	const char *p = clear_seq;
	size_t left = sizeof(clear_seq) - 1;

	while (left > 0) {
		ssize_t n = write(STDOUT_FILENO, p, left);

		if (n < 0) {
			if (errno == EINTR || errno == EBUSY)
				continue;
			return -1;
		}
		if (n == 0)
			return -1;
		p += n;
		left -= (size_t)n;
	}
	return 0;
}

int main(int argc, char *argv[])
{
	(void)argv;

	if ((argc - 1) != 0)
		{ fprintf(stderr, "%s\n", "Usage: clear"); exit(2); }

	const char *term = getenv("TERM");

	if (!term || !term[0]) {
		warnx("TERM is not set");
		return 1;
	}
	if (!strcmp(term, "dumb")) {
		warnx("terminal type '%s' is not supported", term);
		return 1;
	}

	if (write_clear())
		return (warn("%s", "clear: write error"), 1);

	return 0;
}
