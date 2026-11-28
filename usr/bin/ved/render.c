#include "ved.h"

/* ---- output helpers ---- */

int write_all(int fd, const char *buf, size_t len)
{
	size_t off = 0;

	while (off < len) {
		ssize_t n = write(fd, buf + off, len - off);

		if (n < 0) {
			if (errno == EINTR || errno == EBUSY)
				continue;
			return -1;
		}
		if (n == 0)
			return -1;
		off += (size_t)n;
	}
	return 0;
}

static int out_flush(struct outbuf *out)
{
	if (out->len == 0)
		return 0;
	if (write_all(STDOUT_FILENO, out->data, out->len))
		return -1;
	out->len = 0;
	return 0;
}

static int out_write(struct outbuf *out, const char *s, size_t n)
{
	while (n > 0) {
		size_t room = sizeof(out->data) - out->len;
		size_t chunk = n < room ? n : room;

		memcpy(out->data + out->len, s, chunk);
		out->len += chunk;
		s += chunk;
		n -= chunk;

		if (out->len == sizeof(out->data) && out_flush(out))
			return -1;
	}
	return 0;
}

static int out_str(struct outbuf *out, const char *s)
{
	return out_write(out, s, strlen(s));
}

static int out_char(struct outbuf *out, char c)
{
	return out_write(out, &c, 1);
}

static int out_fmt(struct outbuf *out, const char *fmt, ...)
{
	char tmp[256];
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
	va_end(ap);

	if (n < 0)
		return -1;
	if ((size_t)n >= sizeof(tmp))
		n = (int)sizeof(tmp) - 1;
	return out_write(out, tmp, (size_t)n);
}

/* ---- display geometry ---- */

static size_t line_width(const struct line *line, size_t col)
{
	size_t width = 0;

	if (col > line->len)
		col = line->len;

	for (size_t i = 0; i < col; i++) {
		if (line->data[i] == '\t')
			width += TAB_WIDTH - (width % TAB_WIDTH);
		else
			width++;
	}
	return width;
}

void clamp_cursor(struct editor *ed)
{
	struct line *line;

	if (ed->nlines == 0)
		return;
	if (ed->row >= ed->nlines)
		ed->row = ed->nlines - 1;
	if (ed->top > ed->row)
		ed->top = ed->row;

	line = &ed->lines[ed->row];
	if (ed->col > line->len)
		ed->col = line->len;
}

static int digit_count(size_t n)
{
	int digits = 1;

	while (n >= 10) {
		n /= 10;
		digits++;
	}
	return digits;
}

static int text_cols(const struct editor *ed)
{
	int used = ed->line_numbers ? digit_count(ed->nlines) + 1 : 0;
	int cols = ed->cols - used;

	if (cols < 1)
		cols = 1;
	return cols;
}

static void ensure_visible(struct editor *ed)
{
	int text_rows = ed->rows > 1 ? ed->rows - 1 : 1;
	struct line *line;
	size_t width;

	clamp_cursor(ed);

	if (ed->row >= ed->top + (size_t)text_rows)
		ed->top = ed->row - (size_t)text_rows + 1;
	if (ed->row < ed->top)
		ed->top = ed->row;

	line = &ed->lines[ed->row];
	width = line_width(line, ed->col);

	if (width < ed->left)
		ed->left = width;
	else if (width >= ed->left + (size_t)text_cols(ed))
		ed->left = width - (size_t)text_cols(ed) + 1;
}

static const char *prompt_label(enum prompt_kind kind)
{
	switch (kind) {
	case PROMPT_FIND:
		return "Find: ";
	case PROMPT_REPLACE_FIND:
		return "Replace: ";
	case PROMPT_REPLACE_WITH:
		return "With: ";
	case PROMPT_GOTO:
		return "Go to line: ";
	default:
		return "";
	}
}

int render_line(struct outbuf *out, const struct line *line,
		       size_t left, size_t cols, bool highlight)
{
	size_t disp = 0;
	size_t i = 0;
	int cur_style = HL_NORMAL;

	while (i < line->len && disp < left + cols) {
		size_t n = 1;
		int style = highlight ? hl_token(line->data, line->len, i, &n) :
					HL_NORMAL;
		size_t end = i + n;

		while (i < end) {
			unsigned char c = (unsigned char)line->data[i++];
			size_t next;

			if (c == '\t')
				next = disp + (TAB_WIDTH - (disp % TAB_WIDTH));
			else
				next = disp + 1;

			if (next > left) {
				if (highlight && style != cur_style) {
					if (out_str(out, hl_sequence[style]))
						return -1;
					cur_style = style;
				}
				if (c == '\t') {
					size_t d = disp < left ? left : disp;

					for (; d < next && d < left + cols; d++)
						if (out_char(out, ' '))
							return -1;
				} else if (disp >= left) {
					char show = (c >= 0x20 && c != 0x7f) ?
							    (char)c :
							    '.';
					if (out_char(out, show))
						return -1;
				}
			}
			disp = next;
		}
	}
	if (cur_style != HL_NORMAL && out_str(out, hl_sequence[HL_NORMAL]))
		return -1;
	return 0;
}


int print_highlight_line(const char *text)
{
	struct line line = {
		.data = (char *)text,
		.len = strlen(text),
	};
	struct outbuf out = { .len = 0 };

	if (render_line(&out, &line, 0, 4096, true) ||
	    out_str(&out, "\n") || out_flush(&out))
		return -1;
	return 0;
}

static const char *const help_lines[] = {
	"ved - visual editor",
	"",
	"Arrows/Home/End/PgUp/PgDn   move",
	"Ctrl-A / Ctrl-E             start / end of line",
	"Ctrl-F                     find",
	"F3                         find next",
	"Ctrl-R                     replace all",
	"Ctrl-G                     go to line",
	"Ctrl-L                     toggle line numbers",
	"Ctrl-Space / Ctrl-T        set/cancel mark",
	"Ctrl-C / Ctrl-X / Ctrl-V   copy / cut / paste",
	"Ctrl-K                     cut from cursor to end of line",
	"Ctrl-Z / Ctrl-Y            undo / redo",
	"Ctrl-S / Ctrl-Q            save / quit",
	"F1                         help",
	"",
	"Press any key to return.",
};

static int draw_help(struct outbuf *out, const struct editor *ed)
{
	size_t n = sizeof(help_lines) / sizeof(help_lines[0]);

	if (out_str(out, "\033[?25l\033[H\033[2J"))
		return -1;
	for (size_t i = 0; i < n; i++) {
		if (out_str(out, help_lines[i]) || out_str(out, "\r\n"))
			return -1;
	}
	if (out_str(out, "\033[7m  ved help  "))
		return -1;
	for (int i = 12; i < ed->cols - 1; i++)
		if (out_char(out, ' '))
			return -1;
	return out_str(out, "\033[0m\033[K");
}

int draw(struct editor *ed)
{
	struct outbuf out = { .len = 0 };
	char status[256];
	int text_rows = ed->rows > 1 ? ed->rows - 1 : 1;
	int tcols = text_cols(ed);
	int numwidth = ed->line_numbers ? digit_count(ed->nlines) + 1 : 0;
	size_t width;
	size_t crow;
	size_t ccol;
	bool highlight = has_c_syntax(ed->path);

	ensure_visible(ed);

	if (ed->help)
		return draw_help(&out, ed) || out_flush(&out) ? -1 : 0;

	if (out_str(&out, "\033[?25l\033[H"))
		return -1;

	for (int r = 0; r < text_rows; r++) {
		size_t idx = ed->top + (size_t)r;

		if (ed->line_numbers) {
			if (idx < ed->nlines) {
				if (out_fmt(&out, "%*lu ",
					    digit_count(ed->nlines),
					    (unsigned long)(idx + 1)))
					return -1;
			} else {
				for (int i = 0; i < numwidth; i++)
					if (out_char(&out, ' '))
						return -1;
			}
		}
		if (idx < ed->nlines &&
		    render_line(&out, &ed->lines[idx], ed->left,
				(size_t)tcols, highlight))
			return -1;
		if (out_str(&out, "\033[K\r\n"))
			return -1;
	}

	if (out_str(&out, "\033[0m"))
		return -1;

	if (ed->prompt != PROMPT_NONE) {
		snprintf(status, sizeof(status), " %s%s",
			 prompt_label(ed->prompt), ed->prompt_buf);
	} else {
		snprintf(status, sizeof(status), " %s%s  %lu:%lu%s  %s%s%s",
			 ed->path, ed->dirty ? " [modified]" : "",
			 (unsigned long)(ed->row + 1),
			 (unsigned long)(ed->col + 1),
			 ed->mark_active ? " [mark]" : "",
			 ed->debug_keys ? "keys: " : "",
			 ed->debug_keys ? ed->keylog : "",
			 ed->status);
	}

	size_t status_len = strlen(status);

	if (out_str(&out, "\033[7m"))
		return -1;
	/* Avoid writing the very last cell: it can trigger terminal wrap. */
	for (int i = 0; i < ed->cols - 1; i++) {
		char c = i < (int)status_len ? status[i] : ' ';

		if (out_char(&out, c))
			return -1;
	}
	if (out_str(&out, "\033[0m\033[K"))
		return -1;

	if (ed->prompt != PROMPT_NONE) {
		size_t pcol = strlen(prompt_label(ed->prompt)) +
			      ed->prompt_len + 2;

		if (pcol >= (size_t)ed->cols)
			pcol = (size_t)ed->cols - 1;
		if (out_fmt(&out, "\033[%d;%luH\033[?25h", ed->rows,
			    (unsigned long)pcol))
			return -1;
		return out_flush(&out);
	}

	width = line_width(&ed->lines[ed->row], ed->col);
	crow = ed->row - ed->top + 1;
	ccol = (width >= ed->left ? width - ed->left + 1 : 1) +
	       (size_t)numwidth;
	if (ccol >= (size_t)ed->cols)
		ccol = (size_t)ed->cols - 1;
	if (out_fmt(&out, "\033[%lu;%luH\033[?25h", (unsigned long)crow,
		    (unsigned long)ccol))
		return -1;

	return out_flush(&out);
}

/* ---- editing operations ---- */

