#include "ved.h"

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
	struct cmdfw_optctx ctx;
	struct ved_editor ed;
	struct key_state keys = { 0 };
	char buf[128];
	int err = 0;

	cmdfw_init(argc, argv);
	cmdfw_optctx_init(&ctx, argc, argv);

	static const struct cmdfw_option options[] = {
		{ 'k', 'k', "keys", CMDFW_OPT_NO_ARG },
		/* Non-interactive rendering hook used by tests. */
		{ 2, 0, "highlight-line", CMDFW_OPT_REQUIRED_ARG },
		CMDFW_OPTION_END,
	};
	const char *highlight_line = NULL;
	int opt;
	int debug_keys = 0;

	while ((opt = cmdfw_optparse(&ctx, options)) > 0) {
		if (opt == 'k')
			debug_keys = 1;
		else if (opt == 2)
			highlight_line = ctx.arg;
	}

	if (highlight_line) {
		if (print_highlight_line(highlight_line))
			return CMDFW_EXIT_FAIL;
		return CMDFW_EXIT_OK;
	}


	if (cmdfw_operand_count(&ctx) != 1)
		cmdfw_usage("Usage: ved [-k] [--highlight-line TEXT] FILE");

	if (cmdfw_term_check() != 0)
		return CMDFW_EXIT_FAIL;

	memset(&ed, 0, sizeof(ed));
	ed.debug_keys = debug_keys;
	ed.view.line_numbers = 1;
	ed.document.path = strdup(cmdfw_operand(&ctx, 0));
	if (!ed.document.path)
		cmdfw_fail("out of memory");
	ed.document.dir = parent_dir(ed.document.path);
	if (!ed.document.dir)
		cmdfw_fail("out of memory");
	ed.document.syntax = ved_syntax_find(ed.document.path);
	ed.view.rows = 24;
	ed.view.cols = 80;

	if (load_file(&ed)) {
		cmdfw_error("cannot load %s: %s", ed.document.path,
			    strerror(errno));
		free_editor(&ed);
		return CMDFW_EXIT_FAIL;
	}

	get_winsize(&ed);

	if (set_raw_mode()) {
		cmdfw_error("standard input is not a terminal");
		free_editor(&ed);
		return CMDFW_EXIT_FAIL;
	}
	if (enter_alt_screen()) {
		cmdfw_error("cannot enter alternate screen");
		restore_terminal();
		free_editor(&ed);
		return CMDFW_EXIT_FAIL;
	}

	signal(SIGWINCH, on_winch);
	signal(SIGTERM, on_fatal);
	signal(SIGHUP, on_fatal);

	if (draw(&ed)) {
		err = CMDFW_EXIT_FAIL;
		goto done;
	}

	for (;;) {
		ssize_t n;

		if (winch_flag) {
			winch_flag = 0;
			get_winsize(&ed);
			if (draw(&ed)) {
				err = CMDFW_EXIT_FAIL;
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
			err = CMDFW_EXIT_FAIL;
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
					err = CMDFW_EXIT_FAIL;
					break;
				}
			}
			continue;
		}

		for (ssize_t i = 0; i < n; i++)
			feed_byte(&ed, &keys, (unsigned char)buf[i]);

		/* Wait for an in-flight ESC sequence before redrawing. */
		if (!keys.esc && draw(&ed)) {
			err = CMDFW_EXIT_FAIL;
			break;
		}
	}

done:
	restore_terminal();
	free_editor(&ed);
	return err;
}
