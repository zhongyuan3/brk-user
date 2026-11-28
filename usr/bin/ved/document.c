#include "ved.h"

/* ---- basic allocation helpers ---- */

char *xstrndup(const char *s, size_t n)
{
	char *p = malloc(n + 1);

	if (!p)
		return NULL;
	memcpy(p, s, n);
	p[n] = '\0';
	return p;
}

int line_reserve(struct line *line, size_t need)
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

int line_assign(struct line *line, const char *s, size_t n)
{
	if (line_reserve(line, n + 1))
		return -1;
	memcpy(line->data, s, n);
	line->data[n] = '\0';
	line->len = n;
	return 0;
}

int line_insert_bytes(struct line *line, size_t pos, const char *s,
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

void line_delete_bytes(struct line *line, size_t pos, size_t n)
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

int ed_reserve_lines(struct editor *ed, size_t n)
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

int ed_insert_line(struct editor *ed, size_t idx)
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

void ed_remove_line(struct editor *ed, size_t idx)
{
	if (idx >= ed->nlines)
		return;

	free(ed->lines[idx].data);
	memmove(&ed->lines[idx], &ed->lines[idx + 1],
		(ed->nlines - idx - 1) * sizeof(ed->lines[0]));
	ed->nlines--;
	memset(&ed->lines[ed->nlines], 0, sizeof(ed->lines[0]));
}

int ed_append_line(struct editor *ed, const char *s, size_t n)
{
	if (ed_insert_line(ed, ed->nlines))
		return -1;
	return line_assign(&ed->lines[ed->nlines - 1], s, n);
}

/* ---- file loading ---- */

int load_file(struct editor *ed)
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

/* ---- saving ---- */

char *parent_dir(const char *path)
{
	const char *slash = strrchr(path, '/');

	if (!slash)
		return xstrndup(".", 1);
	if (slash == path)
		return xstrndup("/", 1);
	return xstrndup(path, (size_t)(slash - path));
}

int save_file(struct editor *ed)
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

