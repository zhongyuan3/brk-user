#include "ved.h"

/* ---- undo / redo ---- */

static void snapshot_destroy(struct snapshot *snap)
{
	for (size_t i = 0; i < snap->nlines; i++)
		free(snap->lines[i].data);
	free(snap->lines);
	memset(snap, 0, sizeof(*snap));
}

static int snapshot_save(struct ved_editor *ed, struct snapshot *snap)
{
	struct line *lines = NULL;
	size_t bytes = 0;

	memset(snap, 0, sizeof(*snap));
	if (ed->document.nlines) {
		lines = calloc(ed->document.nlines, sizeof(*lines));
		if (!lines)
			return -1;
	}
	for (size_t i = 0; i < ed->document.nlines; i++) {
		struct line *src = &ed->document.lines[i];

		if (line_assign(&lines[i], src->data ? src->data : "",
				src->len)) {
			for (size_t j = 0; j < i; j++)
				free(lines[j].data);
			free(lines);
			return -1;
		}
		bytes += src->len + 1;
	}
	snap->lines = lines;
	snap->nlines = ed->document.nlines;
	snap->row = ed->view.row;
	snap->col = ed->view.col;
	snap->dirty = ed->document.dirty;
	snap->bytes = bytes + ed->document.nlines * sizeof(*lines);
	return 0;
}

void history_clear(struct history *h)
{
	for (size_t i = 0; i < h->len; i++)
		snapshot_destroy(&h->items[i]);
	free(h->items);
	memset(h, 0, sizeof(*h));
}

static void history_push(struct ved_editor *ed, struct history *h,
			 struct snapshot *snap)
{
	if (snap->bytes > MAX_HISTORY_BYTES) {
		snapshot_destroy(snap);
		snprintf(ed->status, sizeof(ed->status),
			 "history limit reached");
		return;
	}
	if (h->len == h->cap) {
		size_t cap = h->cap ? h->cap * 2 : 8;
		struct snapshot *items = realloc(h->items,
						 cap * sizeof(*items));

		if (!items) {
			snapshot_destroy(snap);
			return;
		}
		h->items = items;
		h->cap = cap;
	}
	h->items[h->len++] = *snap;
	h->bytes += snap->bytes;
	while (h->len > MAX_HISTORY || h->bytes > MAX_HISTORY_BYTES) {
		h->bytes -= h->items[0].bytes;
		snapshot_destroy(&h->items[0]);
		memmove(&h->items[0], &h->items[1],
			(h->len - 1) * sizeof(h->items[0]));
		h->len--;
	}
}

void begin_edit(struct ved_editor *ed, int coalesce)
{
	struct snapshot snap;

	if (coalesce && ed->typing)
		return;
	if (snapshot_save(ed, &snap)) {
		snprintf(ed->status, sizeof(ed->status),
			 "out of memory saving undo state");
		return;
	}
	history_push(ed, &ed->document.undo, &snap);
	history_clear(&ed->document.redo);
	ed->typing = coalesce;
}

static void restore_snapshot(struct ved_editor *ed, struct snapshot *snap)
{
	for (size_t i = 0; i < ed->document.nlines; i++)
		free(ed->document.lines[i].data);
	free(ed->document.lines);
	ed->document.lines = snap->lines;
	ed->document.nlines = snap->nlines;
	ed->document.cap = snap->nlines;
	ed->view.row = snap->row;
	ed->view.col = snap->col;
	ed->document.dirty = snap->dirty;
	ed->view.mark_active = 0;
	ed->typing = 0;
	memset(snap, 0, sizeof(*snap));
	clamp_cursor(ed);
}

void undo_edit(struct ved_editor *ed)
{
	struct snapshot current;
	struct snapshot previous;

	if (!ed->document.undo.len) {
		snprintf(ed->status, sizeof(ed->status), "nothing to undo");
		ed->typing = 0;
		return;
	}
	if (snapshot_save(ed, &current))
		return;
	previous = ed->document.undo.items[--ed->document.undo.len];
	ed->document.undo.bytes -= previous.bytes;
	history_push(ed, &ed->document.redo, &current);
	restore_snapshot(ed, &previous);
	snprintf(ed->status, sizeof(ed->status), "undo");
}

void redo_edit(struct ved_editor *ed)
{
	struct snapshot current;
	struct snapshot next;

	if (!ed->document.redo.len) {
		snprintf(ed->status, sizeof(ed->status), "nothing to redo");
		ed->typing = 0;
		return;
	}
	if (snapshot_save(ed, &current))
		return;
	next = ed->document.redo.items[--ed->document.redo.len];
	ed->document.redo.bytes -= next.bytes;
	history_push(ed, &ed->document.undo, &current);
	restore_snapshot(ed, &next);
	snprintf(ed->status, sizeof(ed->status), "redo");
}

