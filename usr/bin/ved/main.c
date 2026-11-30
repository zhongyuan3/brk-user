#include "ved.h"
#include <getopt.h>
#include <err.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

static void free_editor(struct ved_editor *ed)
{
	for (size_t i = 0; i < ed->document.nlines; i++)
		free(ed->document.lines[i].data);
	free(ed->document.lines);
	free(ed->document.path);
	free(ed->document.dir);
	free(ed->clipboard);
	history_clear(&ed->document.undo);
	history_clear(&ed->document.redo);
}

int main(int argc, char *argv[])
{
	struct ved_editor ed;
	struct key_state keys = { 0 };
	char buf[128];
	int err = 0;

	static const struct option options[] = {
		{ "keys", no_argument, NULL, 'k' },
		/* Non-interactive rendering hook used by tests. */
		{ "highlight-line", required_argument, NULL, 2 },
		{ NULL, 0, NULL, 0 },
	};
	static const char optstring[] = "+k";
	const char *highlight_line = NULL;
	int opt;
	int debug_keys = 0;

	while ((opt = getopt_long(argc, argv, optstring, options, NULL)) != -1) {
		if (opt == 'k')
			debug_keys = 1;
		else if (opt == 2)
			highlight_line = optarg;
	}

	if (highlight_line) {
		if (print_highlight_line(highlight_line))
			return 1;
		return 0;
	}

	if ((argc - optind) != 1)
		{ fprintf(stderr, "%s\n", "Usage: ved [-k] [--highlight-line TEXT] FILE"); exit(2); }

	const char *term = getenv("TERM");

	if (!term || !term[0]) {
		warnx("TERM is not set");
		return 1;
	}
	if (!strcmp(term, "dumb")) {
		warnx("terminal type '%s' is not supported", term);
		return 1;
	}

	memset(&ed, 0, sizeof(ed));
	ed.debug_keys = debug_keys;
	ed.view.line_numbers = 1;
	ed.document.path = strdup(argv[optind]);
	if (!ed.document.path)
		warnx("out of memory");
	ed.document.dir = parent_dir(ed.document.path);
	if (!ed.document.dir)
		warnx("out of memory");
	ed.document.syntax = ved_syntax_find(ed.document.path);
	ed.view.rows = 24;
	ed.view.cols = 80;

	if (load_file(&ed)) {
		warnx("cannot load %s: %s", ed.document.path,
			    strerror(errno));
		free_editor(&ed);
		return 1;
	}

	get_winsize(&ed);

	if (set_raw_mode()) {
		warnx("standard input is not a terminal");
		free_editor(&ed);
		return 1;
	}
	if (enter_alt_screen()) {
		warnx("cannot enter alternate screen");
		restore_terminal();
		free_editor(&ed);
		return 1;
	}

	signal(SIGWINCH, on_winch);
	signal(SIGTERM, on_fatal);
	signal(SIGHUP, on_fatal);

	if (draw(&ed)) {
		err = 1;
		goto done;
	}

	for (;;) {
		ssize_t n;

		if (winch_flag) {
			winch_flag = 0;
			get_winsize(&ed);
			if (draw(&ed)) {
				err = 1;
				break;
			}
		}

		if (ed.quit)
			break;

		n = read(STDIN_FILENO, buf, sizeof(buf));
		if (n < 0) {
			if (errno == EINTR)
				continue;
			snprintf(ed.status, sizeof(ed.status), "read: %s",
				 strerror(errno));
			err = 1;
			break;
		}

		if (n == 0) {
			/*
			 * A lone ESC is not a key by itself.  Give the rest of
			 * an arrow/function-key sequence a few poll intervals
			 * to arrive before discarding it.
			 */
			if (keys.esc && ++keys.ticks >= 30) {
				reset_escape(&keys);
				if (draw(&ed)) {
					err = 1;
					break;
				}
			}
			continue;
		}

		for (ssize_t i = 0; i < n; i++)
			feed_byte(&ed, &keys, (unsigned char)buf[i]);

		/* Wait for an in-flight ESC sequence before redrawing. */
		if (!keys.esc && draw(&ed)) {
			err = 1;
			break;
		}
	}

done:
	restore_terminal();
	free_editor(&ed);
	return err;
}
