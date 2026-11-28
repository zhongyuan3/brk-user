#include "ved.h"

/* ---- selection and clipboard ---- */

static int selection_bounds(struct editor *ed, size_t *r1, size_t *c1,
			    size_t *r2, size_t *c2)
{
	size_t mr = ed->mark_row;
	size_t mc = ed->mark_col;

	if (!ed->mark_active)
		return 0;
	if (mr > ed->row || (mr == ed->row && mc > ed->col)) {
		*r1 = ed->row;
		*c1 = ed->col;
		*r2 = mr;
		*c2 = mc;
	} else {
		*r1 = mr;
		*c1 = mc;
		*r2 = ed->row;
		*c2 = ed->col;
	}
	if (*r1 == *r2 && *c1 == *c2)
		return 0;
	if (*r1 >= ed->nlines || *r2 >= ed->nlines)
		return 0;
	if (*c1 > ed->lines[*r1].len)
		*c1 = ed->lines[*r1].len;
	if (*c2 > ed->lines[*r2].len)
		*c2 = ed->lines[*r2].len;
	return 1;
}

static int clipboard_set(struct editor *ed, const char *data, size_t len)
{
	char *copy = malloc(len + 1);

	if (!copy)
		return -1;
	if (len)
		memcpy(copy, data, len);
	copy[len] = '\0';
	free(ed->clipboard);
	ed->clipboard = copy;
	ed->clipboard_len = len;
	return 0;
}

int copy_selection(struct editor *ed)
{
	size_t r1, c1, r2, c2;
	size_t total = 0;
	char *buf;
	size_t pos = 0;

	if (!selection_bounds(ed, &r1, &c1, &r2, &c2)) {
		struct line *line = &ed->lines[ed->row];

		total = line->len + 1;
		buf = malloc(total);
		if (!buf)
			return -1;
		if (line->len)
			memcpy(buf, line->data, line->len);
		buf[line->len] = '\n';
		if (clipboard_set(ed, buf, total)) {
			free(buf);
			return -1;
		}
		free(buf);
		snprintf(ed->status, sizeof(ed->status), "copied line");
		return 0;
	}

	if (r1 == r2) {
		total = c2 - c1;
		buf = malloc(total + 1);
		if (!buf)
			return -1;
		if (total)
			memcpy(buf, ed->lines[r1].data + c1, total);
	} else {
		total = ed->lines[r1].len - c1 + 1;
		for (size_t r = r1 + 1; r < r2; r++)
			total += ed->lines[r].len + 1;
		total += c2;
		buf = malloc(total + 1);
		if (!buf)
			return -1;
		memcpy(buf, ed->lines[r1].data + c1,
		       ed->lines[r1].len - c1);
		pos = ed->lines[r1].len - c1;
		buf[pos++] = '\n';
		for (size_t r = r1 + 1; r < r2; r++) {
			memcpy(buf + pos, ed->lines[r].data,
			       ed->lines[r].len);
			pos += ed->lines[r].len;
			buf[pos++] = '\n';
		}
		if (c2) {
			memcpy(buf + pos, ed->lines[r2].data, c2);
			pos += c2;
		}
		total = pos;
	}
	if (clipboard_set(ed, buf, total)) {
		free(buf);
		return -1;
	}
	free(buf);
	snprintf(ed->status, sizeof(ed->status), "copied %lu byte(s)",
		 (unsigned long)total);
	return 0;
}

static void delete_selection(struct editor *ed)
{
	size_t r1, c1, r2, c2;

	if (!selection_bounds(ed, &r1, &c1, &r2, &c2))
		return;
	begin_edit(ed, 0);
	if (r1 == r2) {
		line_delete_bytes(&ed->lines[r1], c1, c2 - c1);
		ed->row = r1;
		ed->col = c1;
	} else {
		struct line *first = &ed->lines[r1];
		struct line *last = &ed->lines[r2];
		size_t tail_len = last->len - c2;

		first->len = c1;
		if (first->data)
			first->data[first->len] = '\0';
		if (tail_len &&
		    line_insert_bytes(first, first->len, last->data + c2,
				      tail_len))
			return;
		for (size_t r = r1 + 1; r <= r2; r++)
			ed_remove_line(ed, r1 + 1);
		ed->row = r1;
		ed->col = c1;
	}
	ed->mark_active = 0;
	ed->typing = 0;
	mark_dirty(ed);
	snprintf(ed->status, sizeof(ed->status), "deleted selection");
}

void delete_current_line(struct editor *ed);

void cut_selection(struct editor *ed)
{
	if (copy_selection(ed) == 0) {
		size_t r1, c1, r2, c2;

		if (selection_bounds(ed, &r1, &c1, &r2, &c2))
			delete_selection(ed);
		else
			delete_current_line(ed);
	}
}

void delete_current_line(struct editor *ed)
{
	begin_edit(ed, 0);
	if (ed->nlines <= 1) {
		struct line *line = &ed->lines[0];

		line->len = 0;
		if (line->data)
			line->data[0] = '\0';
		ed->row = 0;
		ed->col = 0;
	} else {
		ed_remove_line(ed, ed->row);
		if (ed->row >= ed->nlines)
			ed->row = ed->nlines - 1;
		ed->col = 0;
	}
	ed->mark_active = 0;
	ed->typing = 0;
	mark_dirty(ed);
	snprintf(ed->status, sizeof(ed->status), "deleted line");
}

void insert_text(struct editor *ed, const char *text, size_t len)
{
	size_t start = 0;

	begin_edit(ed, 0);
	while (start < len) {
		size_t end = start;
		struct line *line;

		while (end < len && text[end] != '\n')
			end++;
		line = &ed->lines[ed->row];
		if (end > start &&
		    line_insert_bytes(line, ed->col, text + start,
				      end - start))
			return;
		ed->col += end - start;
		if (end < len) {
			if (ed_insert_line(ed, ed->row + 1))
				return;
			ed->row++;
			ed->col = 0;
		}
		start = end + 1;
	}
	ed->mark_active = 0;
	ed->typing = 0;
	mark_dirty(ed);
	snprintf(ed->status, sizeof(ed->status), "pasted %lu byte(s)",
		 (unsigned long)len);
}

void paste_clipboard(struct editor *ed)
{
	if (!ed->clipboard || !ed->clipboard_len) {
		snprintf(ed->status, sizeof(ed->status), "clipboard empty");
		return;
	}
	insert_text(ed, ed->clipboard, ed->clipboard_len);
}

void toggle_mark(struct editor *ed)
{
	ed->typing = 0;
	if (ed->mark_active) {
		ed->mark_active = 0;
		snprintf(ed->status, sizeof(ed->status), "mark cleared");
	} else {
		ed->mark_active = 1;
		ed->mark_row = ed->row;
		ed->mark_col = ed->col;
		snprintf(ed->status, sizeof(ed->status), "mark set");
	}
}

