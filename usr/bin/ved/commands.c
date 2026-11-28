#include "ved.h"

void mark_dirty(struct editor *ed)
{
	ed->dirty = 1;
	ed->quit_armed = 0;
	ed->mark_active = 0;
	ed->status[0] = '\0';
}

void move_up(struct editor *ed)
{
	ed->typing = 0;
	if (ed->row > 0)
		ed->row--;
	clamp_cursor(ed);
}

void move_down(struct editor *ed)
{
	ed->typing = 0;
	if (ed->row + 1 < ed->nlines)
		ed->row++;
	clamp_cursor(ed);
}

void move_left(struct editor *ed)
{
	ed->typing = 0;
	if (ed->col > 0) {
		ed->col--;
	} else if (ed->row > 0) {
		ed->row--;
		ed->col = ed->lines[ed->row].len;
	}
}

void move_right(struct editor *ed)
{
	struct line *line = &ed->lines[ed->row];

	ed->typing = 0;

	if (ed->col < line->len) {
		ed->col++;
	} else if (ed->row + 1 < ed->nlines) {
		ed->row++;
		ed->col = 0;
	}
}

void move_home(struct editor *ed)
{
	ed->typing = 0;
	ed->col = 0;
}

void move_end(struct editor *ed)
{
	ed->typing = 0;
	ed->col = ed->lines[ed->row].len;
}

void move_page(struct editor *ed, int direction)
{
	int text_rows = ed->rows > 1 ? ed->rows - 1 : 1;
	size_t step = (size_t)text_rows;

	ed->typing = 0;
	if (direction < 0) {
		ed->row = ed->row > step ? ed->row - step : 0;
	} else {
		size_t last = ed->nlines ? ed->nlines - 1 : 0;

		ed->row += step;
		if (ed->row > last)
			ed->row = last;
	}
	clamp_cursor(ed);
}

void insert_byte(struct editor *ed, unsigned char c)
{
	struct line *line = &ed->lines[ed->row];

	begin_edit(ed, 1);

	if (line_insert_bytes(line, ed->col, (const char *)&c, 1))
		return;
	ed->col++;
	mark_dirty(ed);
}

void insert_newline(struct editor *ed)
{
	struct line *line = &ed->lines[ed->row];

	begin_edit(ed, 0);
	size_t tail = line->len - ed->col;

	if (ed_insert_line(ed, ed->row + 1))
		return;

	line = &ed->lines[ed->row];
	if (line_assign(&ed->lines[ed->row + 1],
			line->data ? line->data + ed->col : "", tail))
		return;

	line->len = ed->col;
	if (line->data)
		line->data[line->len] = '\0';

	ed->row++;
	ed->col = 0;
	mark_dirty(ed);
}

void backspace(struct editor *ed)
{
	struct line *line = &ed->lines[ed->row];

	begin_edit(ed, 0);

	if (ed->col > 0) {
		line_delete_bytes(line, ed->col - 1, 1);
		ed->col--;
		mark_dirty(ed);
	} else if (ed->row > 0) {
		struct line *prev = &ed->lines[ed->row - 1];
		size_t old_len = prev->len;

		if (line->len &&
		    line_insert_bytes(prev, prev->len, line->data, line->len))
			return;
		ed_remove_line(ed, ed->row);
		ed->row--;
		ed->col = old_len;
		mark_dirty(ed);
	}
}

void delete_forward(struct editor *ed)
{
	struct line *line = &ed->lines[ed->row];

	begin_edit(ed, 0);

	if (ed->col < line->len) {
		line_delete_bytes(line, ed->col, 1);
		mark_dirty(ed);
	} else if (ed->row + 1 < ed->nlines) {
		struct line *next = &ed->lines[ed->row + 1];

		if (next->len &&
		    line_insert_bytes(line, line->len, next->data, next->len))
			return;
		ed_remove_line(ed, ed->row + 1);
		mark_dirty(ed);
	}
}

void kill_to_eol(struct editor *ed)
{
	struct line *line = &ed->lines[ed->row];

	begin_edit(ed, 0);

	if (ed->col >= line->len)
		return;
	line->len = ed->col;
	line->data[line->len] = '\0';
	mark_dirty(ed);
}

