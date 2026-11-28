#include "ved.h"

void mark_dirty(struct ved_editor *ed)
{
	ed->document.dirty = 1;
	ed->quit_armed = 0;
	ed->view.mark_active = 0;
	ed->status[0] = '\0';
}

void move_up(struct ved_editor *ed)
{
	ed->typing = 0;
	if (ed->view.row > 0)
		ed->view.row--;
	clamp_cursor(ed);
}

void move_down(struct ved_editor *ed)
{
	ed->typing = 0;
	if (ed->view.row + 1 < ed->document.nlines)
		ed->view.row++;
	clamp_cursor(ed);
}

void move_left(struct ved_editor *ed)
{
	ed->typing = 0;
	if (ed->view.col > 0) {
		ed->view.col--;
	} else if (ed->view.row > 0) {
		ed->view.row--;
		ed->view.col = ed->document.lines[ed->view.row].len;
	}
}

void move_right(struct ved_editor *ed)
{
	struct line *line = &ed->document.lines[ed->view.row];

	ed->typing = 0;

	if (ed->view.col < line->len) {
		ed->view.col++;
	} else if (ed->view.row + 1 < ed->document.nlines) {
		ed->view.row++;
		ed->view.col = 0;
	}
}

void move_home(struct ved_editor *ed)
{
	ed->typing = 0;
	ed->view.col = 0;
}

void move_end(struct ved_editor *ed)
{
	ed->typing = 0;
	ed->view.col = ed->document.lines[ed->view.row].len;
}

void move_page(struct ved_editor *ed, int direction)
{
	int text_rows = ed->view.rows > 1 ? ed->view.rows - 1 : 1;
	size_t step = (size_t)text_rows;

	ed->typing = 0;
	if (direction < 0) {
		ed->view.row = ed->view.row > step ? ed->view.row - step : 0;
	} else {
		size_t last = ed->document.nlines ? ed->document.nlines - 1 : 0;

		ed->view.row += step;
		if (ed->view.row > last)
			ed->view.row = last;
	}
	clamp_cursor(ed);
}

void insert_byte(struct ved_editor *ed, unsigned char c)
{
	struct line *line = &ed->document.lines[ed->view.row];

	begin_edit(ed, 1);

	if (line_insert_bytes(line, ed->view.col, (const char *)&c, 1))
		return;
	ed->view.col++;
	mark_dirty(ed);
}

void insert_newline(struct ved_editor *ed)
{
	struct line *line = &ed->document.lines[ed->view.row];

	begin_edit(ed, 0);
	size_t tail = line->len - ed->view.col;

	if (ed_insert_line(ed, ed->view.row + 1))
		return;

	line = &ed->document.lines[ed->view.row];
	if (line_assign(&ed->document.lines[ed->view.row + 1],
			line->data ? line->data + ed->view.col : "", tail))
		return;

	line->len = ed->view.col;
	if (line->data)
		line->data[line->len] = '\0';

	ed->view.row++;
	ed->view.col = 0;
	mark_dirty(ed);
}

void backspace(struct ved_editor *ed)
{
	struct line *line = &ed->document.lines[ed->view.row];

	begin_edit(ed, 0);

	if (ed->view.col > 0) {
		line_delete_bytes(line, ed->view.col - 1, 1);
		ed->view.col--;
		mark_dirty(ed);
	} else if (ed->view.row > 0) {
		struct line *prev = &ed->document.lines[ed->view.row - 1];
		size_t old_len = prev->len;

		if (line->len &&
		    line_insert_bytes(prev, prev->len, line->data, line->len))
			return;
		ed_remove_line(ed, ed->view.row);
		ed->view.row--;
		ed->view.col = old_len;
		mark_dirty(ed);
	}
}

void delete_forward(struct ved_editor *ed)
{
	struct line *line = &ed->document.lines[ed->view.row];

	begin_edit(ed, 0);

	if (ed->view.col < line->len) {
		line_delete_bytes(line, ed->view.col, 1);
		mark_dirty(ed);
	} else if (ed->view.row + 1 < ed->document.nlines) {
		struct line *next = &ed->document.lines[ed->view.row + 1];

		if (next->len &&
		    line_insert_bytes(line, line->len, next->data, next->len))
			return;
		ed_remove_line(ed, ed->view.row + 1);
		mark_dirty(ed);
	}
}

void kill_to_eol(struct ved_editor *ed)
{
	struct line *line = &ed->document.lines[ed->view.row];

	begin_edit(ed, 0);

	if (ed->view.col >= line->len)
		return;
	line->len = ed->view.col;
	line->data[line->len] = '\0';
	mark_dirty(ed);
}



static void cmd_save(struct ved_editor *ed)
{
	save_file(ed);
}

static void cmd_find(struct ved_editor *ed)
{
	prompt_start(ed, PROMPT_FIND);
}

static void cmd_replace(struct ved_editor *ed)
{
	prompt_start(ed, PROMPT_REPLACE_FIND);
}

static void cmd_goto(struct ved_editor *ed)
{
	prompt_start(ed, PROMPT_GOTO);
}

static void cmd_toggle_line_numbers(struct ved_editor *ed)
{
	ed->view.line_numbers = !ed->view.line_numbers;
	ed->typing = 0;
	snprintf(ed->status, sizeof(ed->status), "line numbers %s",
		 ed->view.line_numbers ? "on" : "off");
}

static void cmd_copy(struct ved_editor *ed)
{
	copy_selection(ed);
}

static void cmd_kill(struct ved_editor *ed)
{
	if (ed->view.mark_active)
		cut_selection(ed);
	else
		kill_to_eol(ed);
}

const struct ved_command ved_commands[] = {
	[VED_CMD_MOVE_LEFT] = { "move-left", move_left },
	[VED_CMD_MOVE_RIGHT] = { "move-right", move_right },
	[VED_CMD_MOVE_UP] = { "move-up", move_up },
	[VED_CMD_MOVE_DOWN] = { "move-down", move_down },
	[VED_CMD_MOVE_HOME] = { "move-home", move_home },
	[VED_CMD_MOVE_END] = { "move-end", move_end },
	[VED_CMD_KILL] = { "kill", cmd_kill },
	[VED_CMD_SAVE] = { "save", cmd_save },
	[VED_CMD_QUIT] = { "quit", request_quit },
	[VED_CMD_FIND] = { "find", cmd_find },
	[VED_CMD_REPLACE] = { "replace", cmd_replace },
	[VED_CMD_GOTO] = { "goto", cmd_goto },
	[VED_CMD_TOGGLE_LINE_NUMBERS] = {
		"toggle-line-numbers", cmd_toggle_line_numbers
	},
	[VED_CMD_COPY] = { "copy", cmd_copy },
	[VED_CMD_CUT] = { "cut", cut_selection },
	[VED_CMD_PASTE] = { "paste", paste_clipboard },
	[VED_CMD_UNDO] = { "undo", undo_edit },
	[VED_CMD_REDO] = { "redo", redo_edit },
	[VED_CMD_MARK] = { "mark", toggle_mark },
};
