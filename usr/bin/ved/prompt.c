#include "ved.h"

void prompt_start(struct ved_editor *ed, enum prompt_kind kind)
{
	ed->prompt = kind;
	ed->prompt_len = 0;
	ed->prompt_buf[0] = '\0';
	ed->typing = 0;
	ed->status[0] = '\0';
}

static void prompt_accept(struct ved_editor *ed)
{
	char *end;
	unsigned long line;

	switch (ed->prompt) {
	case PROMPT_FIND:
		snprintf(ed->search, sizeof(ed->search), "%s",
			 ed->prompt_buf);
		ed->prompt = PROMPT_NONE;
		find_next(ed, 0);
		break;
	case PROMPT_REPLACE_FIND:
		snprintf(ed->search, sizeof(ed->search), "%s",
			 ed->prompt_buf);
		prompt_start(ed, PROMPT_REPLACE_WITH);
		break;
	case PROMPT_REPLACE_WITH:
		ed->prompt = PROMPT_NONE;
		replace_all(ed, ed->search, ed->prompt_buf);
		break;
	case PROMPT_GOTO:
		line = strtoul(ed->prompt_buf, &end, 10);
		ed->prompt = PROMPT_NONE;
		if (end == ed->prompt_buf || *end != '\0' || line == 0) {
			snprintf(ed->status, sizeof(ed->status),
				 "invalid line");
			break;
		}
		if (line > ed->document.nlines)
			line = ed->document.nlines;
		ed->view.row = (size_t)line - 1;
		ed->view.col = 0;
		snprintf(ed->status, sizeof(ed->status), "line %lu",
			 line);
		break;
	default:
		ed->prompt = PROMPT_NONE;
		break;
	}
	ed->typing = 0;
}

void handle_prompt_key(struct ved_editor *ed, unsigned char c)
{
	if (c == 0x1b) {
		ed->prompt = PROMPT_NONE;
		snprintf(ed->status, sizeof(ed->status), "cancelled");
		return;
	}
	if (c == '\n' || c == '\r') {
		prompt_accept(ed);
		return;
	}
	if (c == 0x7f || c == 0x08) {
		if (ed->prompt_len) {
			ed->prompt_len--;
			ed->prompt_buf[ed->prompt_len] = '\0';
		}
		return;
	}
	if (c >= 0x20 && c < 0x7f &&
	    ed->prompt_len + 1 < sizeof(ed->prompt_buf)) {
		ed->prompt_buf[ed->prompt_len++] = (char)c;
		ed->prompt_buf[ed->prompt_len] = '\0';
	}
}

