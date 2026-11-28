#include "ved.h"

void prompt_start(struct ved_editor *ed, enum prompt_kind kind)
{
	ed->prompt = kind;
	ed->prompt_len = 0;
	ed->prompt_buf[0] = '\0';
	ed->typing = 0;
	ed->status[0] = '\0';
}

static void accept_find(struct ved_editor *ed, const char *text)
{
	snprintf(ed->search, sizeof(ed->search), "%s", text);
	ed->prompt = PROMPT_NONE;
	find_next(ed, 0);
}

static void accept_replace_find(struct ved_editor *ed, const char *text)
{
	snprintf(ed->search, sizeof(ed->search), "%s", text);
	prompt_start(ed, PROMPT_REPLACE_WITH);
}

static void accept_replace_with(struct ved_editor *ed, const char *text)
{
	ed->prompt = PROMPT_NONE;
	replace_all(ed, ed->search, text);
}

static void accept_goto(struct ved_editor *ed, const char *text)
{
	char *end;
	unsigned long line = strtoul(text, &end, 10);

	ed->prompt = PROMPT_NONE;
	if (end == text || *end != '\0' || line == 0) {
		snprintf(ed->status, sizeof(ed->status), "invalid line");
		return;
	}
	if (line > ed->document.nlines)
		line = ed->document.nlines;
	ed->view.row = (size_t)line - 1;
	ed->view.col = 0;
	snprintf(ed->status, sizeof(ed->status), "line %lu", line);
}

struct ved_prompt_ops {
	const char *label;
	void (*accept)(struct ved_editor *ed, const char *text);
};

static const struct ved_prompt_ops prompt_ops[] = {
	[PROMPT_FIND] = { "Find: ", accept_find },
	[PROMPT_REPLACE_FIND] = { "Replace: ", accept_replace_find },
	[PROMPT_REPLACE_WITH] = { "With: ", accept_replace_with },
	[PROMPT_GOTO] = { "Go to line: ", accept_goto },
};

const char *ved_prompt_label(enum prompt_kind kind)
{
	if (kind <= PROMPT_NONE ||
	    kind >= (enum prompt_kind)(sizeof(prompt_ops) /
				       sizeof(prompt_ops[0])) ||
	    !prompt_ops[kind].label)
		return "";
	return prompt_ops[kind].label;
}

static void prompt_accept(struct ved_editor *ed)
{
	size_t n = sizeof(prompt_ops) / sizeof(prompt_ops[0]);

	if (ed->prompt <= PROMPT_NONE || ed->prompt >= (enum prompt_kind)n ||
	    !prompt_ops[ed->prompt].accept) {
		ed->prompt = PROMPT_NONE;
		return;
	}
	prompt_ops[ed->prompt].accept(ed, ed->prompt_buf);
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

