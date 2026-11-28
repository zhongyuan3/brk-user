#include "ved.h"

/* ---- search and replace ---- */

int find_next(struct editor *ed, int advance)
{
	size_t len = strlen(ed->search);

	ed->typing = 0;
	if (len == 0 || ed->nlines == 0) {
		snprintf(ed->status, sizeof(ed->status), "no search string");
		return 0;
	}
	for (size_t k = 0; k < ed->nlines; k++) {
		size_t r = (ed->row + k) % ed->nlines;
		struct line *line = &ed->lines[r];
		size_t from = (k == 0) ?
			ed->col + (advance ? 1 : 0) : 0;
		const char *data = line->data ? line->data : "";
		char *hit;

		if (from > line->len)
			continue;
		hit = strstr((char *)data + from, ed->search);
		if (hit) {
			ed->row = r;
			ed->col = (size_t)(hit - data);
			snprintf(ed->status, sizeof(ed->status),
				 "found");
			return 1;
		}
	}
	snprintf(ed->status, sizeof(ed->status), "not found");
	return 0;
}

int replace_all(struct editor *ed, const char *needle,
		       const char *with)
{
	size_t needle_len = strlen(needle);
	size_t with_len = strlen(with);
	size_t replaced = 0;

	if (needle_len == 0)
		return 0;
	begin_edit(ed, 0);
	for (size_t r = 0; r < ed->nlines; r++) {
		struct line *line = &ed->lines[r];
		size_t pos = 0;

		while (pos <= line->len) {
			const char *data = line->data ? line->data : "";
			char *hit = strstr((char *)data + pos, needle);
			size_t off;

			if (!hit)
				break;
			off = (size_t)(hit - data);
			line_delete_bytes(line, off, needle_len);
			if (with_len &&
			    line_insert_bytes(line, off, with, with_len))
				return -1;
			pos = off + with_len;
			replaced++;
		}
	}
	if (replaced) {
		ed->typing = 0;
		mark_dirty(ed);
		snprintf(ed->status, sizeof(ed->status),
			 "replaced %lu occurrence(s)",
			 (unsigned long)replaced);
	} else {
		snprintf(ed->status, sizeof(ed->status), "not found");
	}
	return 0;
}

