#include "ved.h"

/* ---- key handling ---- */

static void request_quit(struct ved_editor *ed)
{
	if (ed->document.dirty && !ed->quit_armed) {
		snprintf(ed->status, sizeof(ed->status),
			 "unsaved changes - ^Q again to discard");
		ed->quit_armed = 1;
		return;
	}
	ed->quit = 1;
}

void reset_escape(struct key_state *keys)
{
	keys->esc = 0;
	keys->ticks = 0;
	keys->n = 0;
}

/* Return 0: need more bytes, 1: handled, -1: invalid sequence. */
static int parse_escape(struct ved_editor *ed, struct key_state *keys)
{
	char tmp[sizeof(keys->seq) + 1];
	size_t n = keys->n;
	char final;

	if (n == 0)
		return 0;

	memcpy(tmp, keys->seq, n);
	tmp[n] = '\0';

	if (tmp[0] == 'O') {
		if (n < 2)
			return 0;
		if (n == 2) {
			if (tmp[1] == 'A')
				move_up(ed);
			else if (tmp[1] == 'B')
				move_down(ed);
			else if (tmp[1] == 'C')
				move_right(ed);
			else if (tmp[1] == 'D')
				move_left(ed);
			else if (tmp[1] == 'P')
				ed->help = 1;
			else if (tmp[1] == 'R')
				find_next(ed, 1);
			else
				return -1;
			return 1;
		}
		return -1;
	}

	if (tmp[0] != '[')
		return -1;
	if (n == 1)
		return 0;

	final = tmp[n - 1];
	if (final >= 'A' && final <= 'Z') {
		switch (final) {
		case 'A':
			move_up(ed);
			break;
		case 'B':
			move_down(ed);
			break;
		case 'C':
			move_right(ed);
			break;
		case 'D':
			move_left(ed);
			break;
		case 'H':
			move_home(ed);
			break;
		case 'F':
			move_end(ed);
			break;
		default:
			return -1;
		}
		return 1;
	}

	if (final == '~') {
		int code = atoi(tmp + 1);

		switch (code) {
		case 1:
		case 7:
			move_home(ed);
			break;
		case 4:
		case 8:
			move_end(ed);
			break;
		case 3:
			delete_forward(ed);
			break;
		case 5:
			move_page(ed, -1);
			break;
		case 6:
			move_page(ed, 1);
			break;
		case 11:
			ed->help = 1;
			break;
		case 13:
			find_next(ed, 1);
			break;
		default:
			return -1;
		}
		return 1;
	}

	if ((final >= '0' && final <= '9') || final == ';')
		return 0;

	return -1;
}

void handle_key(struct ved_editor *ed, unsigned char c)
{
	if (ed->help) {
		ed->help = 0;
		ed->typing = 0;
		return;
	}
	if (ed->prompt != PROMPT_NONE) {
		handle_prompt_key(ed, c);
		return;
	}

	switch (c) {
	case 0x00: /* ^Space */
		toggle_mark(ed);
		break;
	case 0x01: /* ^A */
		move_home(ed);
		break;
	case 0x02: /* ^B */
		move_left(ed);
		break;
	case 0x03: /* ^C */
		copy_selection(ed);
		break;
	case 0x05: /* ^E */
		move_end(ed);
		break;
	case 0x06: /* ^F */
		prompt_start(ed, PROMPT_FIND);
		break;
	case 0x07: /* ^G */
		prompt_start(ed, PROMPT_GOTO);
		break;
	case 0x0b: /* ^K */
		if (ed->view.mark_active)
			cut_selection(ed);
		else
			kill_to_eol(ed);
		break;
	case 0x0c: /* ^L */
		ed->view.line_numbers = !ed->view.line_numbers;
		ed->typing = 0;
		snprintf(ed->status, sizeof(ed->status), "line numbers %s",
			 ed->view.line_numbers ? "on" : "off");
		break;
	case 0x0e: /* ^N */
		move_down(ed);
		break;
	case 0x10: /* ^P */
		move_up(ed);
		break;
	case 0x11: /* ^Q */
		request_quit(ed);
		break;
	case 0x12: /* ^R */
		prompt_start(ed, PROMPT_REPLACE_FIND);
		break;
	case 0x13: /* ^S */
		save_file(ed);
		break;
	case 0x14: /* ^T */
		toggle_mark(ed);
		break;
	case 0x16: /* ^V */
		paste_clipboard(ed);
		break;
	case 0x18: /* ^X */
		cut_selection(ed);
		break;
	case 0x19: /* ^Y */
		redo_edit(ed);
		break;
	case 0x1a: /* ^Z */
		undo_edit(ed);
		break;
	case 0x0a:
	case 0x0d:
		insert_newline(ed);
		break;
	case 0x08:
	case 0x7f:
		backspace(ed);
		break;
	case 0x09:
		insert_byte(ed, '\t');
		break;
	default:
		if (c >= 0x20 && c < 0x7f)
			insert_byte(ed, c);
		break;
	}
}

void feed_byte(struct ved_editor *ed, struct key_state *keys,
		      unsigned char c)
{
	if (ed->debug_keys) {
		size_t n = strlen(ed->keylog);

		snprintf(ed->keylog + n, sizeof(ed->keylog) - n, "%02x ",
			 c);
		if (strlen(ed->keylog) > 40) {
			memmove(ed->keylog, ed->keylog + 12,
				strlen(ed->keylog + 12) + 1);
		}
	}

	if (ed->help) {
		ed->help = 0;
		return;
	}
	if (ed->prompt != PROMPT_NONE) {
		handle_prompt_key(ed, c);
		return;
	}

	/* 8-bit CSI: many terminals send 0x9b instead of ESC '['. */
	if (!keys->esc && c == 0x9b) {
		keys->esc = 1;
		keys->ticks = 0;
		keys->n = 0;
		keys->seq[keys->n++] = '[';
		return;
	}

	/* 8-bit SS3: 0x8f instead of ESC 'O'. */
	if (!keys->esc && c == 0x8f) {
		keys->esc = 1;
		keys->ticks = 0;
		keys->n = 0;
		keys->seq[keys->n++] = 'O';
		return;
	}

	if (keys->esc) {
		int r;

		/* Repeated ESC: ignore the duplicate, keep waiting. */
		if (keys->n == 0 && c == 0x1b) {
			keys->ticks = 0;
			return;
		}

		/* A lone ESC followed by a normal byte: drop ESC, keep byte. */
		if (keys->n == 0 && c != '[' && c != 'O') {
			reset_escape(keys);
			handle_key(ed, c);
			return;
		}

		keys->ticks = 0;
		if (keys->n < sizeof(keys->seq))
			keys->seq[keys->n++] = c;

		r = parse_escape(ed, keys);
		if (r != 0)
			reset_escape(keys);
		return;
	}

	if (c == 0x1b) {
		keys->esc = 1;
		keys->ticks = 0;
		keys->n = 0;
		return;
	}

	handle_key(ed, c);
}

