#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <termios.h>
#include <unistd.h>

#define ED_TAB_WIDTH 8
#define ED_MAX_FILE_SIZE (4 * 1024 * 1024)
#define ED_OUTBUF_SIZE 4096

struct ed_line {
	char *data;
	size_t len;
	size_t cap;
};

struct ed_editor {
	struct ed_line *lines;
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
};

struct ed_outbuf {
	char data[ED_OUTBUF_SIZE];
	size_t len;
};

struct ed_key_state {
	int esc;
	int ticks;
	unsigned char seq[8];
	size_t n;
};

static struct termios ed_saved_termios;
static volatile int ed_termios_saved;
static volatile int ed_winch_flag;

static char *ed_xstrndup(const char *s, size_t n)
{
	char *p = malloc(n + 1);

	if (!p)
		return NULL;
	memcpy(p, s, n);
	p[n] = '\0';
	return p;
}

static int ed_line_reserve(struct ed_line *line, size_t need)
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

static int ed_line_assign(struct ed_line *line, const char *s, size_t n)
{
	if (ed_line_reserve(line, n + 1))
		return -1;
	memcpy(line->data, s, n);
	line->data[n] = '\0';
	line->len = n;
	return 0;
}

static int ed_line_insert_bytes(struct ed_line *line, size_t pos, const char *s,
				size_t n)
{
	if (pos > line->len)
		return -1;
	if (ed_line_reserve(line, line->len + n + 1))
		return -1;

	memmove(line->data + pos + n, line->data + pos, line->len - pos);
	memcpy(line->data + pos, s, n);
	line->len += n;
	line->data[line->len] = '\0';
	return 0;
}

static void ed_line_delete_bytes(struct ed_line *line, size_t pos, size_t n)
{
	if (pos >= line->len)
		return;
	if (n > line->len - pos)
		n = line->len - pos;
	memmove(line->data + pos, line->data + pos + n, line->len - pos - n);
	line->len -= n;
	line->data[line->len] = '\0';
}

static int ed_reserve_lines(struct ed_editor *ed, size_t n)
{
	size_t cap;
	struct ed_line *p;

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

static int ed_insert_line(struct ed_editor *ed, size_t idx)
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

static void ed_remove_line(struct ed_editor *ed, size_t idx)
{
	if (idx >= ed->nlines)
		return;

	free(ed->lines[idx].data);
	memmove(&ed->lines[idx], &ed->lines[idx + 1],
		(ed->nlines - idx - 1) * sizeof(ed->lines[0]));
	ed->nlines--;
	memset(&ed->lines[ed->nlines], 0, sizeof(ed->lines[0]));
}

static int ed_append_line(struct ed_editor *ed, const char *s, size_t n)
{
	if (ed_insert_line(ed, ed->nlines))
		return -1;
	return ed_line_assign(&ed->lines[ed->nlines - 1], s, n);
}

static int ed_load_file(struct ed_editor *ed)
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
	    (unsigned long)st.st_size > ED_MAX_FILE_SIZE) {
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

static int ed_write_all(int fd, const char *buf, size_t len)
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

static int ed_out_flush(struct ed_outbuf *out)
{
	if (out->len == 0)
		return 0;
	if (ed_write_all(STDOUT_FILENO, out->data, out->len))
		return -1;
	out->len = 0;
	return 0;
}

static int ed_out_write(struct ed_outbuf *out, const char *s, size_t n)
{
	while (n > 0) {
		size_t room = sizeof(out->data) - out->len;
		size_t chunk = n < room ? n : room;

		memcpy(out->data + out->len, s, chunk);
		out->len += chunk;
		s += chunk;
		n -= chunk;

		if (out->len == sizeof(out->data) && ed_out_flush(out))
			return -1;
	}
	return 0;
}

static int ed_out_str(struct ed_outbuf *out, const char *s)
{
	return ed_out_write(out, s, strlen(s));
}

static int ed_out_char(struct ed_outbuf *out, char c)
{
	return ed_out_write(out, &c, 1);
}

static int ed_out_fmt(struct ed_outbuf *out, const char *fmt, ...)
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
	return ed_out_write(out, tmp, (size_t)n);
}

static size_t ed_line_width(const struct ed_line *line, size_t col)
{
	size_t width = 0;

	if (col > line->len)
		col = line->len;

	for (size_t i = 0; i < col; i++) {
		if (line->data[i] == '\t')
			width += ED_TAB_WIDTH - (width % ED_TAB_WIDTH);
		else
			width++;
	}
	return width;
}

static void ed_clamp_cursor(struct ed_editor *ed)
{
	struct ed_line *line;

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

static void ed_ensure_visible(struct ed_editor *ed)
{
	int text_rows = ed->rows > 1 ? ed->rows - 1 : 1;
	struct ed_line *line;
	size_t width;

	ed_clamp_cursor(ed);

	if (ed->row >= ed->top + (size_t)text_rows)
		ed->top = ed->row - (size_t)text_rows + 1;
	if (ed->row < ed->top)
		ed->top = ed->row;

	line = &ed->lines[ed->row];
	width = ed_line_width(line, ed->col);

	if (width < ed->left)
		ed->left = width;
	else if (width >= ed->left + (size_t)ed->cols)
		ed->left = width - (size_t)ed->cols + 1;
}

static int ed_render_line(struct ed_outbuf *out, const struct ed_line *line,
			  size_t left, size_t cols)
{
	size_t disp = 0;
	size_t i = 0;

	while (i < line->len && disp < left + cols) {
		unsigned char c = (unsigned char)line->data[i++];
		size_t next;

		if (c == '\t')
			next = disp + (ED_TAB_WIDTH - (disp % ED_TAB_WIDTH));
		else
			next = disp + 1;

		if (next > left) {
			if (c == '\t') {
				size_t d = disp < left ? left : disp;

				for (; d < next && d < left + cols; d++)
					if (ed_out_char(out, ' '))
						return -1;
			} else if (disp >= left) {
				char show = (c >= 0x20 && c != 0x7f) ? (char)c :
								       '.';
				if (ed_out_char(out, show))
					return -1;
			}
		}
		disp = next;
	}
	return 0;
}

static int ed_draw(struct ed_editor *ed)
{
	struct ed_outbuf out = { .len = 0 };
	char status[256];
	int text_rows = ed->rows > 1 ? ed->rows - 1 : 1;
	size_t width;
	size_t crow;
	size_t ccol;
	ed_ensure_visible(ed);

	if (ed_out_str(&out, "\033[?25l\033[H"))
		return -1;

	for (int r = 0; r < text_rows; r++) {
		size_t idx = ed->top + (size_t)r;

		if (idx < ed->nlines &&
		    ed_render_line(&out, &ed->lines[idx], ed->left,
				   (size_t)ed->cols))
			return -1;
		if (ed_out_str(&out, "\033[K\r\n"))
			return -1;
	}

	if (ed_out_str(&out, "\033[0m"))
		return -1;

	snprintf(status, sizeof(status), " %s%s  %lu:%lu  %s%s%s", ed->path,
		 ed->dirty ? " [modified]" : "", (unsigned long)(ed->row + 1),
		 (unsigned long)(ed->col + 1), ed->debug_keys ? "keys: " : "",
		 ed->debug_keys ? ed->keylog : "", ed->status);

	size_t status_len = strlen(status);

	if (ed_out_str(&out, "\033[7m"))
		return -1;
	/* Avoid writing the very last cell: it can trigger terminal wrap. */
	for (int i = 0; i < ed->cols - 1; i++) {
		char c = i < (int)status_len ? status[i] : ' ';

		if (ed_out_char(&out, c))
			return -1;
	}
	if (ed_out_str(&out, "\033[0m\033[K"))
		return -1;

	width = ed_line_width(&ed->lines[ed->row], ed->col);
	crow = ed->row - ed->top + 1;
	ccol = width >= ed->left ? width - ed->left + 1 : 1;
	if (ed_out_fmt(&out, "\033[%lu;%luH\033[?25h", (unsigned long)crow,
		       (unsigned long)ccol))
		return -1;

	return ed_out_flush(&out);
}

static void ed_mark_dirty(struct ed_editor *ed)
{
	ed->dirty = 1;
	ed->quit_armed = 0;
	ed->status[0] = '\0';
}

static void ed_move_up(struct ed_editor *ed)
{
	if (ed->row > 0)
		ed->row--;
	ed_clamp_cursor(ed);
}

static void ed_move_down(struct ed_editor *ed)
{
	if (ed->row + 1 < ed->nlines)
		ed->row++;
	ed_clamp_cursor(ed);
}

static void ed_move_left(struct ed_editor *ed)
{
	if (ed->col > 0) {
		ed->col--;
	} else if (ed->row > 0) {
		ed->row--;
		ed->col = ed->lines[ed->row].len;
	}
}

static void ed_move_right(struct ed_editor *ed)
{
	struct ed_line *line = &ed->lines[ed->row];

	if (ed->col < line->len) {
		ed->col++;
	} else if (ed->row + 1 < ed->nlines) {
		ed->row++;
		ed->col = 0;
	}
}

static void ed_move_home(struct ed_editor *ed)
{
	ed->col = 0;
}

static void ed_move_end(struct ed_editor *ed)
{
	ed->col = ed->lines[ed->row].len;
}

static void ed_move_page(struct ed_editor *ed, int direction)
{
	int text_rows = ed->rows > 1 ? ed->rows - 1 : 1;
	size_t step = (size_t)text_rows;

	if (direction < 0) {
		ed->row = ed->row > step ? ed->row - step : 0;
	} else {
		size_t last = ed->nlines ? ed->nlines - 1 : 0;

		ed->row += step;
		if (ed->row > last)
			ed->row = last;
	}
	ed_clamp_cursor(ed);
}

static void ed_insert_byte(struct ed_editor *ed, unsigned char c)
{
	struct ed_line *line = &ed->lines[ed->row];

	if (ed_line_insert_bytes(line, ed->col, (const char *)&c, 1))
		return;
	ed->col++;
	ed_mark_dirty(ed);
}

static void ed_insert_newline(struct ed_editor *ed)
{
	struct ed_line *line = &ed->lines[ed->row];
	size_t tail = line->len - ed->col;

	if (ed_insert_line(ed, ed->row + 1))
		return;

	line = &ed->lines[ed->row];
	if (ed_line_assign(&ed->lines[ed->row + 1],
			   line->data ? line->data + ed->col : "", tail))
		return;

	line->len = ed->col;
	if (line->data)
		line->data[line->len] = '\0';

	ed->row++;
	ed->col = 0;
	ed_mark_dirty(ed);
}

static void ed_backspace(struct ed_editor *ed)
{
	struct ed_line *line = &ed->lines[ed->row];

	if (ed->col > 0) {
		ed_line_delete_bytes(line, ed->col - 1, 1);
		ed->col--;
		ed_mark_dirty(ed);
	} else if (ed->row > 0) {
		struct ed_line *prev = &ed->lines[ed->row - 1];
		size_t old_len = prev->len;

		if (line->len && ed_line_insert_bytes(prev, prev->len,
						      line->data, line->len))
			return;
		ed_remove_line(ed, ed->row);
		ed->row--;
		ed->col = old_len;
		ed_mark_dirty(ed);
	}
}

static void ed_delete_forward(struct ed_editor *ed)
{
	struct ed_line *line = &ed->lines[ed->row];

	if (ed->col < line->len) {
		ed_line_delete_bytes(line, ed->col, 1);
		ed_mark_dirty(ed);
	} else if (ed->row + 1 < ed->nlines) {
		struct ed_line *next = &ed->lines[ed->row + 1];

		if (next->len && ed_line_insert_bytes(line, line->len,
						      next->data, next->len))
			return;
		ed_remove_line(ed, ed->row + 1);
		ed_mark_dirty(ed);
	}
}

static void ed_kill_to_eol(struct ed_editor *ed)
{
	struct ed_line *line = &ed->lines[ed->row];

	if (ed->col >= line->len)
		return;
	line->len = ed->col;
	line->data[line->len] = '\0';
	ed_mark_dirty(ed);
}

static char *ed_parent_dir(const char *path)
{
	const char *slash = strrchr(path, '/');

	if (!slash)
		return ed_xstrndup(".", 1);
	if (slash == path)
		return ed_xstrndup("/", 1);
	return ed_xstrndup(path, (size_t)(slash - path));
}

static int ed_save_file(struct ed_editor *ed)
{
	size_t plen = strlen(ed->path);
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
		struct ed_line *line = &ed->lines[i];
		bool newline = (i + 1 < ed->nlines) || line->len > 0;

		if (line->len && ed_write_all(fd, line->data, line->len)) {
			snprintf(ed->status, sizeof(ed->status), "write: %s",
				 strerror(errno));
			goto out_close;
		}
		if (newline && ed_write_all(fd, "\n", 1)) {
			snprintf(ed->status, sizeof(ed->status), "write: %s",
				 strerror(errno));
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

static void ed_request_quit(struct ed_editor *ed)
{
	if (ed->dirty && !ed->quit_armed) {
		snprintf(ed->status, sizeof(ed->status),
			 "unsaved changes - ^Q again to discard");
		ed->quit_armed = 1;
		return;
	}
	ed->quit = 1;
}

static void ed_reset_escape(struct ed_key_state *keys)
{
	keys->esc = 0;
	keys->ticks = 0;
	keys->n = 0;
}

/* Return 0: need more bytes, 1: handled, -1: invalid sequence. */
static int ed_parse_escape(struct ed_editor *ed, struct ed_key_state *keys)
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
				ed_move_up(ed);
			else if (tmp[1] == 'B')
				ed_move_down(ed);
			else if (tmp[1] == 'C')
				ed_move_right(ed);
			else if (tmp[1] == 'D')
				ed_move_left(ed);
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
			ed_move_up(ed);
			break;
		case 'B':
			ed_move_down(ed);
			break;
		case 'C':
			ed_move_right(ed);
			break;
		case 'D':
			ed_move_left(ed);
			break;
		case 'H':
			ed_move_home(ed);
			break;
		case 'F':
			ed_move_end(ed);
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
			ed_move_home(ed);
			break;
		case 4:
		case 8:
			ed_move_end(ed);
			break;
		case 3:
			ed_delete_forward(ed);
			break;
		case 5:
			ed_move_page(ed, -1);
			break;
		case 6:
			ed_move_page(ed, 1);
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

static void ed_handle_key(struct ed_editor *ed, unsigned char c)
{
	switch (c) {
	case 0x02: /* ^B */
		ed_move_left(ed);
		break;
	case 0x06: /* ^F */
		ed_move_right(ed);
		break;
	case 0x0e: /* ^N */
		ed_move_down(ed);
		break;
	case 0x10: /* ^P */
		ed_move_up(ed);
		break;
	case 0x01: /* ^A */
		ed_move_home(ed);
		break;
	case 0x05: /* ^E */
		ed_move_end(ed);
		break;
	case 0x0b: /* ^K */
		ed_kill_to_eol(ed);
		break;
	case 0x0a:
	case 0x0d:
		ed_insert_newline(ed);
		break;
	case 0x08:
	case 0x7f:
		ed_backspace(ed);
		break;
	case 0x09:
		ed_insert_byte(ed, '\t');
		break;
	case 0x11: /* ^Q */
		ed_request_quit(ed);
		break;
	case 0x13: /* ^S */
		ed_save_file(ed);
		break;
	default:
		if (c >= 0x20 && c < 0x7f)
			ed_insert_byte(ed, c);
		break;
	}
}

static void ed_feed_byte(struct ed_editor *ed, struct ed_key_state *keys,
			 unsigned char c)
{
	if (ed->debug_keys) {
		size_t n = strlen(ed->keylog);

		snprintf(ed->keylog + n, sizeof(ed->keylog) - n, "%02x ", c);
		if (strlen(ed->keylog) > 40) {
			memmove(ed->keylog, ed->keylog + 12,
				strlen(ed->keylog + 12) + 1);
		}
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
			ed_reset_escape(keys);
			ed_handle_key(ed, c);
			return;
		}

		keys->ticks = 0;
		if (keys->n < sizeof(keys->seq))
			keys->seq[keys->n++] = c;

		r = ed_parse_escape(ed, keys);
		if (r != 0)
			ed_reset_escape(keys);
		return;
	}

	if (c == 0x1b) {
		keys->esc = 1;
		keys->ticks = 0;
		keys->n = 0;
		return;
	}

	ed_handle_key(ed, c);
}

static void ed_get_winsize(struct ed_editor *ed)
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

static volatile int alt_screen_active;

static int ed_enter_alt_screen(void)
{
	static const char enter[] = "\033[?1049h\033[H\033[2J";

	if (ed_write_all(STDOUT_FILENO, enter, sizeof(enter) - 1))
		return -1;
	alt_screen_active = 1;
	return 0;
}

static void ed_restore_terminal(void)
{
	static const char leave[] = "\033[?1049l";
	static const char show[] = "\033[?25h\033[0m\r\n";
	int had_alt = alt_screen_active;

	if (had_alt) {
		(void)ed_write_all(STDOUT_FILENO, leave, sizeof(leave) - 1);
		alt_screen_active = 0;
	}
	if (!ed_termios_saved)
		return;
	(void)ed_write_all(STDOUT_FILENO, show,
			   had_alt ? sizeof(show) - 3 : sizeof(show) - 1);
	(void)ioctl(STDIN_FILENO, TCSETS, &ed_saved_termios);
	ed_termios_saved = 0;
}

static void ed_on_winch(int sig)
{
	(void)sig;
	ed_winch_flag = 1;
}

static void ed_on_fatal(int sig)
{
	ed_restore_terminal();
	_exit(128 + sig);
}

static int ed_set_raw_mode(void)
{
	struct termios raw;

	if (ioctl(STDIN_FILENO, TCGETS, &ed_saved_termios) != 0)
		return -1;

	raw = ed_saved_termios;
	raw.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
	raw.c_iflag &= ~(ICRNL | INLCR | IGNCR | IXON | IXOFF);
	raw.c_oflag &= ~OPOST;
	raw.c_cc[VMIN] = 0;
	raw.c_cc[VTIME] = 1;

	if (ioctl(STDIN_FILENO, TCSETS, &raw) != 0)
		return -1;

	ed_termios_saved = 1;
	return 0;
}

static void ed_free_editor(struct ed_editor *ed)
{
	for (size_t i = 0; i < ed->nlines; i++)
		free(ed->lines[i].data);
	free(ed->lines);
	free(ed->path);
	free(ed->dir);
}

int main(int argc, char *argv[])
{
	struct ed_editor ed;
	struct ed_key_state keys = { 0 };
	char buf[128];
	int err = 0;

	static const struct option options[] = {
		{ "keys", no_argument, NULL, 'k' },
		{ NULL, 0, NULL, 0 },
	};
	static const char optstring[] = "+k";
	int opt;
	int debug_keys = 0;

	while ((opt = getopt_long(argc, argv, optstring, options, NULL)) !=
	       -1) {
		if (opt == 'k')
			debug_keys = 1;
	}

	if ((argc - optind) != 1) {
		fprintf(stderr, "%s\n", "Usage: edit [-k] FILE");
		exit(2);
	}

	const char *term = getenv("TERM");

	if (!term || !term[0]) {
		warnx("TERM is not set");
		return 1;
	}
	if (!strcmp(term, "dumb")) {
		warnx("terminal type '%s' is not supported", term);
		return 1;
	}

	memset(&ed, 0, sizeof(ed));
	ed.debug_keys = debug_keys;
	ed.path = strdup(argv[optind]);
	if (!ed.path)
		warnx("out of memory");
	ed.dir = ed_parent_dir(ed.path);
	if (!ed.dir)
		warnx("out of memory");
	ed.rows = 24;
	ed.cols = 80;

	if (ed_load_file(&ed)) {
		warnx("cannot load %s: %s", ed.path, strerror(errno));
		ed_free_editor(&ed);
		return 1;
	}

	ed_get_winsize(&ed);

	if (ed_set_raw_mode()) {
		warnx("standard input is not a terminal");
		ed_free_editor(&ed);
		return 1;
	}
	if (ed_enter_alt_screen()) {
		warnx("cannot enter alternate screen");
		ed_restore_terminal();
		ed_free_editor(&ed);
		return 1;
	}

	signal(SIGWINCH, ed_on_winch);
	signal(SIGTERM, ed_on_fatal);
	signal(SIGHUP, ed_on_fatal);

	if (ed_draw(&ed)) {
		err = 1;
		goto done;
	}

	for (;;) {
		ssize_t n;

		if (ed_winch_flag) {
			ed_winch_flag = 0;
			ed_get_winsize(&ed);
			if (ed_draw(&ed)) {
				err = 1;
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
			err = 1;
			break;
		}

		if (n == 0) {
			/*
			 * A lone ESC is not a key by itself.  Give the rest of
			 * an arrow/function-key sequence a few poll intervals
			 * to arrive before discarding it.
			 */
			if (keys.esc && ++keys.ticks >= 30) {
				ed_reset_escape(&keys);
				if (ed_draw(&ed)) {
					err = 1;
					break;
				}
			}
			continue;
		}

		for (ssize_t i = 0; i < n; i++)
			ed_feed_byte(&ed, &keys, (unsigned char)buf[i]);

		/* Wait for an in-flight ESC sequence before redrawing. */
		if (!keys.esc && ed_draw(&ed)) {
			err = 1;
			break;
		}
	}

done:
	ed_restore_terminal();
	ed_free_editor(&ed);
	return err;
}
