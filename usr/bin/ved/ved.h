#ifndef _VED_H
#define _VED_H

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

extern struct termios saved_termios;
extern volatile int termios_saved;
extern volatile int winch_flag;


/* ---- document/buffer ---- */
char *xstrndup(const char *s, size_t n);
int line_reserve(struct line *line, size_t need);
int line_assign(struct line *line, const char *s, size_t n);
int line_insert_bytes(struct line *line, size_t pos, const char *s, size_t n);
void line_delete_bytes(struct line *line, size_t pos, size_t n);
int ed_reserve_lines(struct editor *ed, size_t n);
int ed_insert_line(struct editor *ed, size_t idx);
void ed_remove_line(struct editor *ed, size_t idx);
int ed_append_line(struct editor *ed, const char *s, size_t n);
char *parent_dir(const char *path);
int load_file(struct editor *ed);
int save_file(struct editor *ed);

/* ---- terminal/output ---- */
int write_all(int fd, const char *buf, size_t len);
void get_winsize(struct editor *ed);
void restore_terminal(void);
void on_winch(int sig);
void on_fatal(int sig);
int set_raw_mode(void);

/* ---- view/render ---- */
void clamp_cursor(struct editor *ed);
enum hl_style {
	HL_NORMAL,
	HL_KEYWORD,
	HL_NUMBER,
	HL_STRING,
	HL_COMMENT,
	HL_PREPROC,
};

extern const char *const hl_sequence[];
int hl_token(const char *s, size_t len, size_t i, size_t *n);
bool has_c_syntax(const char *path);
int render_line(struct outbuf *out, const struct line *line,
		size_t left, size_t cols, bool highlight);
int print_highlight_line(const char *text);
int draw(struct editor *ed);

/* ---- history ---- */
void history_clear(struct history *h);
void begin_edit(struct editor *ed, int coalesce);
void undo_edit(struct editor *ed);
void redo_edit(struct editor *ed);

/* ---- editing commands ---- */
void mark_dirty(struct editor *ed);
void move_up(struct editor *ed);
void move_down(struct editor *ed);
void move_left(struct editor *ed);
void move_right(struct editor *ed);
void move_home(struct editor *ed);
void move_end(struct editor *ed);
void move_page(struct editor *ed, int direction);
void insert_byte(struct editor *ed, unsigned char c);
void insert_newline(struct editor *ed);
void backspace(struct editor *ed);
void delete_forward(struct editor *ed);
void kill_to_eol(struct editor *ed);

/* ---- selection and clipboard ---- */
int copy_selection(struct editor *ed);
void cut_selection(struct editor *ed);
void delete_current_line(struct editor *ed);
void insert_text(struct editor *ed, const char *text, size_t len);
void paste_clipboard(struct editor *ed);
void toggle_mark(struct editor *ed);

/* ---- search and prompts ---- */
int find_next(struct editor *ed, int advance);
int replace_all(struct editor *ed, const char *needle, const char *with);
void prompt_start(struct editor *ed, enum prompt_kind kind);
void handle_prompt_key(struct editor *ed, unsigned char c);

/* ---- input ---- */
void reset_escape(struct key_state *keys);
void handle_key(struct editor *ed, unsigned char c);
void feed_byte(struct editor *ed, struct key_state *keys, unsigned char c);

#endif
