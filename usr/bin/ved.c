#include <libcmdfw.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <termios.h>
#include <unistd.h>

#define TAB_WIDTH 8
#define MAX_FILE_SIZE (4 * 1024 * 1024)
#define OUTBUF_SIZE 4096
#define PROMPT_MAX 256
#define MAX_HISTORY 64
#define MAX_HISTORY_BYTES (16 * 1024 * 1024)

struct line {
	char *data;
	size_t len;
	size_t cap;
};

struct snapshot {
	struct line *lines;
	size_t nlines;
	size_t row;
	size_t col;
	int dirty;
	size_t bytes;
};

struct history {
	struct snapshot *items;
	size_t len;
	size_t cap;
	size_t bytes;
};

enum prompt_kind {
	PROMPT_NONE,
	PROMPT_FIND,
	PROMPT_REPLACE_FIND,
	PROMPT_REPLACE_WITH,
	PROMPT_GOTO,
};

struct editor {
	struct line *lines;
	size_t nlines;
	size_t cap;

	char *path;
	char *dir;

	size_t row;
	size_t col;
	size_t top;
	size_t left;

	int rows;
	int cols;
	int dirty;
	int quit;
	int quit_armed;
	int debug_keys;
	char keylog[64];
	char status[192];

	size_t mark_row;
	size_t mark_col;
	int mark_active;
	char *clipboard;
	size_t clipboard_len;

	struct history undo;
	struct history redo;
	int typing;

	int line_numbers;
	int help;
	enum prompt_kind prompt;
	char prompt_buf[PROMPT_MAX];
	size_t prompt_len;
	char search[PROMPT_MAX];
};

struct outbuf {
	char data[OUTBUF_SIZE];
	size_t len;
};

struct key_state {
	int esc;
	int ticks;
	unsigned char seq[8];
	size_t n;
};

static struct termios saved_termios;
static volatile int termios_saved;
static volatile int winch_flag;

/* ---- basic allocation helpers ---- */

static char *xstrndup(const char *s, size_t n)
{
	char *p = malloc(n + 1);

	if (!p)
		return NULL;
	memcpy(p, s, n);
	p[n] = '\0';
	return p;
}

static int line_reserve(struct line *line, size_t need)
{
	size_t cap;
	char *p;

	if (need <= line->cap)
		return 0;

	cap = line->cap ? line->cap : 32;
	while (cap < need) {
		if (cap > (size_t)-1 / 2) {
			cap = need;
			break;
		}
		cap *= 2;
	}

	p = realloc(line->data, cap);
	if (!p)
		return -1;
	line->data = p;
	line->cap = cap;
	return 0;
}

static int line_assign(struct line *line, const char *s, size_t n)
{
	if (line_reserve(line, n + 1))
		return -1;
	memcpy(line->data, s, n);
	line->data[n] = '\0';
	line->len = n;
	return 0;
}

static int line_insert_bytes(struct line *line, size_t pos, const char *s,
			     size_t n)
{
	if (pos > line->len)
		return -1;
	if (line_reserve(line, line->len + n + 1))
		return -1;

	memmove(line->data + pos + n, line->data + pos, line->len - pos);
	memcpy(line->data + pos, s, n);
	line->len += n;
	line->data[line->len] = '\0';
	return 0;
}

static void line_delete_bytes(struct line *line, size_t pos, size_t n)
{
	if (pos >= line->len)
		return;
	if (n > line->len - pos)
		n = line->len - pos;
	memmove(line->data + pos, line->data + pos + n,
		line->len - pos - n);
	line->len -= n;
	line->data[line->len] = '\0';
}

static int ed_reserve_lines(struct editor *ed, size_t n)
{
	size_t cap;
	struct line *p;

	if (n <= ed->cap)
		return 0;

	cap = ed->cap ? ed->cap : 16;
	while (cap < n) {
		if (cap > (size_t)-1 / 2) {
			cap = n;
			break;
		}
		cap *= 2;
	}

	p = realloc(ed->lines, cap * sizeof(*p));
	if (!p)
		return -1;

	memset(p + ed->cap, 0, (cap - ed->cap) * sizeof(*p));
	ed->lines = p;
	ed->cap = cap;
	return 0;
}

static int ed_insert_line(struct editor *ed, size_t idx)
{
	if (idx > ed->nlines)
		return -1;
	if (ed_reserve_lines(ed, ed->nlines + 1))
		return -1;

	memmove(&ed->lines[idx + 1], &ed->lines[idx],
		(ed->nlines - idx) * sizeof(ed->lines[0]));
	memset(&ed->lines[idx], 0, sizeof(ed->lines[0]));
	ed->nlines++;
	return 0;
}

static void ed_remove_line(struct editor *ed, size_t idx)
{
	if (idx >= ed->nlines)
		return;

	free(ed->lines[idx].data);
	memmove(&ed->lines[idx], &ed->lines[idx + 1],
		(ed->nlines - idx - 1) * sizeof(ed->lines[0]));
	ed->nlines--;
	memset(&ed->lines[ed->nlines], 0, sizeof(ed->lines[0]));
}

static int ed_append_line(struct editor *ed, const char *s, size_t n)
{
	if (ed_insert_line(ed, ed->nlines))
		return -1;
	return line_assign(&ed->lines[ed->nlines - 1], s, n);
}

/* ---- file loading ---- */

static int load_file(struct editor *ed)
{
	struct stat st;
	char *buf = NULL;
	size_t size, done = 0, start = 0;
	int fd;

	fd = open(ed->path, O_RDONLY);
	if (fd < 0) {
		if (errno != ENOENT)
			return -1;
		if (ed_append_line(ed, "", 0))
			return -1;
		return 0;
	}

	if (fstat(fd, &st) || st.st_size < 0 ||
	    (unsigned long)st.st_size > MAX_FILE_SIZE) {
		close(fd);
		errno = EFBIG;
		return -1;
	}

	size = (size_t)st.st_size;
	if (size) {
		buf = malloc(size);
		if (!buf) {
			close(fd);
			return -1;
		}
		while (done < size) {
			ssize_t n = read(fd, buf + done, size - done);

			if (n < 0) {
				if (errno == EINTR)
					continue;
				free(buf);
				close(fd);
				return -1;
			}
			if (n == 0)
				break;
			done += (size_t)n;
		}
	}
	close(fd);

	while (start < done) {
		size_t i = start;
		size_t len;

		while (i < done && buf[i] != '\n')
			i++;
		len = i - start;
		if (len > 0 && buf[start + len - 1] == '\r')
			len--;
		if (ed_append_line(ed, buf + start, len)) {
			free(buf);
			return -1;
		}
		if (i == done)
			break;
		start = i + 1;
	}

	if (ed->nlines == 0 && ed_append_line(ed, "", 0)) {
		free(buf);
		return -1;
	}

	free(buf);
	return 0;
}

/* ---- output helpers ---- */

static int write_all(int fd, const char *buf, size_t len)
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

static void clamp_cursor(struct editor *ed)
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

enum hl_style {
	HL_NORMAL,
	HL_KEYWORD,
	HL_NUMBER,
	HL_STRING,
	HL_COMMENT,
	HL_PREPROC,
};

static const char *const hl_sequence[] = {
	"\033[0m",
	"\033[1;34m",
	"\033[33m",
	"\033[32m",
	"\033[36m",
	"\033[35m",
};

static const char *const hl_keywords[] = {
	"_Alignas", "_Alignof", "_Atomic", "_Bool", "_Complex", "_Generic",
	"_Imaginary", "_Noreturn", "_Static_assert", "_Thread_local",
	"auto", "break", "case", "char", "const", "continue", "default",
	"do", "double", "else", "enum", "extern", "float", "for", "goto",
	"if", "inline", "int", "long", "register", "restrict", "return",
	"short", "signed", "sizeof", "static", "struct", "switch",
	"typedef", "union", "unsigned", "void", "volatile", "while",
};

static bool hl_alpha(unsigned char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool hl_digit(unsigned char c)
{
	return c >= '0' && c <= '9';
}

static bool hl_alnum(unsigned char c)
{
	return hl_alpha(c) || hl_digit(c);
}

static bool hl_is_keyword(const char *s, size_t n)
{
	size_t i;

	for (i = 0; i < sizeof(hl_keywords) / sizeof(hl_keywords[0]); i++) {
		size_t len = strlen(hl_keywords[i]);

		if (len == n && !memcmp(s, hl_keywords[i], n))
			return true;
	}
	return false;
}

/*
 * Classify one token on a single line.  The highlighter is deliberately
 * line-local: an unclosed block comment stops coloring at end of line and
 * strings do not carry escape state into the next line.
 */
static int hl_token(const char *s, size_t len, size_t i, size_t *n)
{
	unsigned char c = (unsigned char)s[i];
	size_t j;

	if (i == 0) {
		size_t k = 0;

		while (k < len && (s[k] == ' ' || s[k] == '\t'))
			k++;
		if (k < len && s[k] == '#') {
			*n = len - i;
			return HL_PREPROC;
		}
	}
	if (c == '/' && i + 1 < len && s[i + 1] == '/') {
		*n = len - i;
		return HL_COMMENT;
	}
	if (c == '/' && i + 1 < len && s[i + 1] == '*') {
		j = i + 2;
		while (j + 1 < len && !(s[j] == '*' && s[j + 1] == '/'))
			j++;
		j = (j + 1 < len) ? j + 2 : len;
		*n = j - i;
		return HL_COMMENT;
	}
	if (c == '"' || c == '\'') {
		j = i + 1;
		while (j < len) {
			if (s[j] == '\\' && j + 1 < len) {
				j += 2;
				continue;
			}
			j++;
			if (s[j - 1] == c)
				break;
		}
		*n = j - i;
		return HL_STRING;
	}
	if (hl_digit(c)) {
		j = i + 1;
		while (j < len) {
			unsigned char d = (unsigned char)s[j];

			if (hl_alnum(d) || d == '.') {
				j++;
				continue;
			}
			if ((d == '+' || d == '-') &&
			    (s[j - 1] == 'e' || s[j - 1] == 'E' ||
			     s[j - 1] == 'p' || s[j - 1] == 'P')) {
				j++;
				continue;
			}
			break;
		}
		*n = j - i;
		return HL_NUMBER;
	}
	if (hl_alpha(c)) {
		j = i + 1;
		while (j < len && hl_alnum((unsigned char)s[j]))
			j++;
		*n = j - i;
		return hl_is_keyword(s + i, *n) ? HL_KEYWORD : HL_NORMAL;
	}
	*n = 1;
	return HL_NORMAL;
}

static bool has_c_syntax(const char *path)
{
	const char *dot = strrchr(path, '.');

	if (!dot)
		return false;
	return !strcmp(dot, ".c") || !strcmp(dot, ".h") ||
	       !strcmp(dot, ".cc") || !strcmp(dot, ".cpp") ||
	       !strcmp(dot, ".hpp") || !strcmp(dot, ".s") ||
	       !strcmp(dot, ".S");
}

static int render_line(struct outbuf *out, const struct line *line,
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

static int draw(struct editor *ed)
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

/* ---- undo / redo ---- */

static void snapshot_destroy(struct snapshot *snap)
{
	for (size_t i = 0; i < snap->nlines; i++)
		free(snap->lines[i].data);
	free(snap->lines);
	memset(snap, 0, sizeof(*snap));
}

static int snapshot_save(struct editor *ed, struct snapshot *snap)
{
	struct line *lines = NULL;
	size_t bytes = 0;

	memset(snap, 0, sizeof(*snap));
	if (ed->nlines) {
		lines = calloc(ed->nlines, sizeof(*lines));
		if (!lines)
			return -1;
	}
	for (size_t i = 0; i < ed->nlines; i++) {
		struct line *src = &ed->lines[i];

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
	snap->nlines = ed->nlines;
	snap->row = ed->row;
	snap->col = ed->col;
	snap->dirty = ed->dirty;
	snap->bytes = bytes + ed->nlines * sizeof(*lines);
	return 0;
}

static void history_clear(struct history *h)
{
	for (size_t i = 0; i < h->len; i++)
		snapshot_destroy(&h->items[i]);
	free(h->items);
	memset(h, 0, sizeof(*h));
}

static void history_push(struct editor *ed, struct history *h,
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

static void begin_edit(struct editor *ed, int coalesce)
{
	struct snapshot snap;

	if (coalesce && ed->typing)
		return;
	if (snapshot_save(ed, &snap)) {
		snprintf(ed->status, sizeof(ed->status),
			 "out of memory saving undo state");
		return;
	}
	history_push(ed, &ed->undo, &snap);
	history_clear(&ed->redo);
	ed->typing = coalesce;
}

static void restore_snapshot(struct editor *ed, struct snapshot *snap)
{
	for (size_t i = 0; i < ed->nlines; i++)
		free(ed->lines[i].data);
	free(ed->lines);
	ed->lines = snap->lines;
	ed->nlines = snap->nlines;
	ed->cap = snap->nlines;
	ed->row = snap->row;
	ed->col = snap->col;
	ed->dirty = snap->dirty;
	ed->mark_active = 0;
	ed->typing = 0;
	memset(snap, 0, sizeof(*snap));
	clamp_cursor(ed);
}

static void undo_edit(struct editor *ed)
{
	struct snapshot current;
	struct snapshot previous;

	if (!ed->undo.len) {
		snprintf(ed->status, sizeof(ed->status), "nothing to undo");
		ed->typing = 0;
		return;
	}
	if (snapshot_save(ed, &current))
		return;
	previous = ed->undo.items[--ed->undo.len];
	ed->undo.bytes -= previous.bytes;
	history_push(ed, &ed->redo, &current);
	restore_snapshot(ed, &previous);
	snprintf(ed->status, sizeof(ed->status), "undo");
}

static void redo_edit(struct editor *ed)
{
	struct snapshot current;
	struct snapshot next;

	if (!ed->redo.len) {
		snprintf(ed->status, sizeof(ed->status), "nothing to redo");
		ed->typing = 0;
		return;
	}
	if (snapshot_save(ed, &current))
		return;
	next = ed->redo.items[--ed->redo.len];
	ed->redo.bytes -= next.bytes;
	history_push(ed, &ed->undo, &current);
	restore_snapshot(ed, &next);
	snprintf(ed->status, sizeof(ed->status), "redo");
}

static void mark_dirty(struct editor *ed)
{
	ed->dirty = 1;
	ed->quit_armed = 0;
	ed->mark_active = 0;
	ed->status[0] = '\0';
}

static void move_up(struct editor *ed)
{
	ed->typing = 0;
	if (ed->row > 0)
		ed->row--;
	clamp_cursor(ed);
}

static void move_down(struct editor *ed)
{
	ed->typing = 0;
	if (ed->row + 1 < ed->nlines)
		ed->row++;
	clamp_cursor(ed);
}

static void move_left(struct editor *ed)
{
	ed->typing = 0;
	if (ed->col > 0) {
		ed->col--;
	} else if (ed->row > 0) {
		ed->row--;
		ed->col = ed->lines[ed->row].len;
	}
}

static void move_right(struct editor *ed)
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

static void move_home(struct editor *ed)
{
	ed->typing = 0;
	ed->col = 0;
}

static void move_end(struct editor *ed)
{
	ed->typing = 0;
	ed->col = ed->lines[ed->row].len;
}

static void move_page(struct editor *ed, int direction)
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

static void insert_byte(struct editor *ed, unsigned char c)
{
	struct line *line = &ed->lines[ed->row];

	begin_edit(ed, 1);

	if (line_insert_bytes(line, ed->col, (const char *)&c, 1))
		return;
	ed->col++;
	mark_dirty(ed);
}

static void insert_newline(struct editor *ed)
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

static void backspace(struct editor *ed)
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

static void delete_forward(struct editor *ed)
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

static void kill_to_eol(struct editor *ed)
{
	struct line *line = &ed->lines[ed->row];

	begin_edit(ed, 0);

	if (ed->col >= line->len)
		return;
	line->len = ed->col;
	line->data[line->len] = '\0';
	mark_dirty(ed);
}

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

static int copy_selection(struct editor *ed)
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

static void delete_current_line(struct editor *ed);

static void cut_selection(struct editor *ed)
{
	if (copy_selection(ed) == 0) {
		size_t r1, c1, r2, c2;

		if (selection_bounds(ed, &r1, &c1, &r2, &c2))
			delete_selection(ed);
		else
			delete_current_line(ed);
	}
}

static void delete_current_line(struct editor *ed)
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

static void insert_text(struct editor *ed, const char *text, size_t len)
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

static void paste_clipboard(struct editor *ed)
{
	if (!ed->clipboard || !ed->clipboard_len) {
		snprintf(ed->status, sizeof(ed->status), "clipboard empty");
		return;
	}
	insert_text(ed, ed->clipboard, ed->clipboard_len);
}

static void toggle_mark(struct editor *ed)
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

/* ---- search and replace ---- */

static int find_next(struct editor *ed, int advance)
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

static int replace_all(struct editor *ed, const char *needle,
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

static void prompt_start(struct editor *ed, enum prompt_kind kind)
{
	ed->prompt = kind;
	ed->prompt_len = 0;
	ed->prompt_buf[0] = '\0';
	ed->typing = 0;
	ed->status[0] = '\0';
}

static void prompt_accept(struct editor *ed)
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
		if (line > ed->nlines)
			line = ed->nlines;
		ed->row = (size_t)line - 1;
		ed->col = 0;
		snprintf(ed->status, sizeof(ed->status), "line %lu",
			 line);
		break;
	default:
		ed->prompt = PROMPT_NONE;
		break;
	}
	ed->typing = 0;
}

static void handle_prompt_key(struct editor *ed, unsigned char c)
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

/* ---- saving ---- */

static char *parent_dir(const char *path)
{
	const char *slash = strrchr(path, '/');

	if (!slash)
		return xstrndup(".", 1);
	if (slash == path)
		return xstrndup("/", 1);
	return xstrndup(path, (size_t)(slash - path));
}

static int save_file(struct editor *ed)
{
	size_t plen = strlen(ed->path);

	ed->typing = 0;
	char *tmp = malloc(plen + 16);
	int fd;
	int saved_errno;
	int result = -1;

	if (!tmp)
		return -1;
	snprintf(tmp, plen + 16, "%s.edit.tmp", ed->path);

	fd = open(tmp, O_CREAT | O_WRONLY | O_TRUNC, 0644);
	if (fd < 0) {
		snprintf(ed->status, sizeof(ed->status), "open %s: %s", tmp,
			 strerror(errno));
		goto out_free;
	}

	for (size_t i = 0; i < ed->nlines; i++) {
		struct line *line = &ed->lines[i];
		bool newline = (i + 1 < ed->nlines) || line->len > 0;

		if (line->len &&
		    write_all(fd, line->data, line->len)) {
			snprintf(ed->status, sizeof(ed->status),
				 "write: %s", strerror(errno));
			goto out_close;
		}
		if (newline && write_all(fd, "\n", 1)) {
			snprintf(ed->status, sizeof(ed->status),
				 "write: %s", strerror(errno));
			goto out_close;
		}
	}

	if (fsync(fd)) {
		snprintf(ed->status, sizeof(ed->status), "fsync: %s",
			 strerror(errno));
		goto out_close;
	}
	if (close(fd)) {
		fd = -1;
		snprintf(ed->status, sizeof(ed->status), "close: %s",
			 strerror(errno));
		goto out_unlink;
	}
	fd = -1;

	if (rename(tmp, ed->path) != 0) {
		snprintf(ed->status, sizeof(ed->status), "rename: %s",
			 strerror(errno));
		goto out_unlink;
	}

	/* Persist the directory entry too (rename durability). */
	fd = open(ed->dir, O_RDONLY);
	if (fd >= 0) {
		(void)fsync(fd);
		close(fd);
	}
	fd = -1;

	ed->dirty = 0;
	ed->quit_armed = 0;
	snprintf(ed->status, sizeof(ed->status), "saved");
	result = 0;
	goto out_free;

out_close:
	saved_errno = errno;
	if (fd >= 0)
		close(fd);
	errno = saved_errno;
out_unlink:
	unlink(tmp);
out_free:
	free(tmp);
	return result;
}

/* ---- key handling ---- */

static void request_quit(struct editor *ed)
{
	if (ed->dirty && !ed->quit_armed) {
		snprintf(ed->status, sizeof(ed->status),
			 "unsaved changes - ^Q again to discard");
		ed->quit_armed = 1;
		return;
	}
	ed->quit = 1;
}

static void reset_escape(struct key_state *keys)
{
	keys->esc = 0;
	keys->ticks = 0;
	keys->n = 0;
}

/* Return 0: need more bytes, 1: handled, -1: invalid sequence. */
static int parse_escape(struct editor *ed, struct key_state *keys)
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

static void handle_key(struct editor *ed, unsigned char c)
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
		if (ed->mark_active)
			cut_selection(ed);
		else
			kill_to_eol(ed);
		break;
	case 0x0c: /* ^L */
		ed->line_numbers = !ed->line_numbers;
		ed->typing = 0;
		snprintf(ed->status, sizeof(ed->status), "line numbers %s",
			 ed->line_numbers ? "on" : "off");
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

static void feed_byte(struct editor *ed, struct key_state *keys,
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

/* ---- terminal setup / teardown ---- */

static void get_winsize(struct editor *ed)
{
	struct winsize ws;

	if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row &&
	    ws.ws_col) {
		ed->rows = ws.ws_row;
		ed->cols = ws.ws_col;
	} else {
		ed->rows = 24;
		ed->cols = 80;
	}

	if (ed->rows < 3)
		ed->rows = 3;
	if (ed->cols < 20)
		ed->cols = 20;
}

static void restore_terminal(void)
{
	static const char show[] = "\033[?25h\033[0m\r\n";

	if (!termios_saved)
		return;
	(void)write_all(STDOUT_FILENO, show, sizeof(show) - 1);
	(void)ioctl(STDIN_FILENO, TCSETS, &saved_termios);
	termios_saved = 0;
}

static void on_winch(int sig)
{
	(void)sig;
	winch_flag = 1;
}

static void on_fatal(int sig)
{
	restore_terminal();
	_exit(128 + sig);
}

static int set_raw_mode(void)
{
	struct termios raw;

	if (ioctl(STDIN_FILENO, TCGETS, &saved_termios) != 0)
		return -1;

	raw = saved_termios;
	raw.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
	raw.c_iflag &= ~(ICRNL | INLCR | IGNCR | IXON | IXOFF);
	raw.c_oflag &= ~OPOST;
	raw.c_cc[VMIN] = 0;
	raw.c_cc[VTIME] = 1;

	if (ioctl(STDIN_FILENO, TCSETS, &raw) != 0)
		return -1;

	termios_saved = 1;
	return 0;
}

static void free_editor(struct editor *ed)
{
	for (size_t i = 0; i < ed->nlines; i++)
		free(ed->lines[i].data);
	free(ed->lines);
	free(ed->path);
	free(ed->dir);
	free(ed->clipboard);
	history_clear(&ed->undo);
	history_clear(&ed->redo);
}

int main(int argc, char *argv[])
{
	struct cmdfw_optctx ctx;
	struct editor ed;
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
		struct line line = {
			.data = (char *)highlight_line,
			.len = strlen(highlight_line),
		};
		struct outbuf out = { .len = 0 };

		if (render_line(&out, &line, 0, 4096, true) ||
		    out_str(&out, "\n") || out_flush(&out))
			return CMDFW_EXIT_FAIL;
		return CMDFW_EXIT_OK;
	}

	if (cmdfw_operand_count(&ctx) != 1)
		cmdfw_usage("Usage: ved [-k] [--highlight-line TEXT] FILE");

	if (cmdfw_term_check() != 0)
		return CMDFW_EXIT_FAIL;

	memset(&ed, 0, sizeof(ed));
	ed.debug_keys = debug_keys;
	ed.line_numbers = 1;
	ed.path = strdup(cmdfw_operand(&ctx, 0));
	if (!ed.path)
		cmdfw_fail("out of memory");
	ed.dir = parent_dir(ed.path);
	if (!ed.dir)
		cmdfw_fail("out of memory");
	ed.rows = 24;
	ed.cols = 80;

	if (load_file(&ed)) {
		cmdfw_error("cannot load %s: %s", ed.path, strerror(errno));
		free_editor(&ed);
		return CMDFW_EXIT_FAIL;
	}

	get_winsize(&ed);

	if (set_raw_mode()) {
		cmdfw_error("standard input is not a terminal");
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
