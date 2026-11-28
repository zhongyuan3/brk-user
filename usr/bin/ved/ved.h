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

struct ved_syntax_provider {
	const char *name;
	bool (*matches)(const char *path);
	int (*token)(const char *s, size_t len, size_t i, size_t *n);
};

struct ved_document {
	struct line *lines;
	size_t nlines;
	size_t cap;
	char *path;
	char *dir;
	int dirty;

	struct history undo;
	struct history redo;
	const struct ved_syntax_provider *syntax;
};

struct ved_view {
	size_t row;
	size_t col;
	size_t top;
	size_t left;
	int rows;
	int cols;
	int line_numbers;

	size_t mark_row;
	size_t mark_col;
	int mark_active;
};

struct ved_editor {
	struct ved_document document;
	struct ved_view view;

	int quit;
	int quit_armed;
	int debug_keys;
	char keylog[64];
	char status[192];

	char *clipboard;
	size_t clipboard_len;

	int typing;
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


enum ved_command_id {
	VED_CMD_MOVE_LEFT,
	VED_CMD_MOVE_RIGHT,
	VED_CMD_MOVE_UP,
	VED_CMD_MOVE_DOWN,
	VED_CMD_MOVE_HOME,
	VED_CMD_MOVE_END,
	VED_CMD_KILL,
	VED_CMD_SAVE,
	VED_CMD_QUIT,
	VED_CMD_FIND,
	VED_CMD_REPLACE,
	VED_CMD_GOTO,
	VED_CMD_TOGGLE_LINE_NUMBERS,
	VED_CMD_COPY,
	VED_CMD_CUT,
	VED_CMD_PASTE,
	VED_CMD_UNDO,
	VED_CMD_REDO,
	VED_CMD_MARK,
};

struct ved_command {
	const char *name;
	void (*run)(struct ved_editor *ed);
};

struct ved_key_binding {
	unsigned char key;
	enum ved_command_id cmd;
};

extern const struct ved_command ved_commands[];
const struct ved_key_binding *ved_keymap_lookup(unsigned char key);

extern struct termios saved_termios;
extern volatile int termios_saved;
extern volatile int winch_flag;


/* ---- document/buffer ---- */
char *xstrndup(const char *s, size_t n);
int line_reserve(struct line *line, size_t need);
int line_assign(struct line *line, const char *s, size_t n);
int line_insert_bytes(struct line *line, size_t pos, const char *s, size_t n);
void line_delete_bytes(struct line *line, size_t pos, size_t n);
int ed_reserve_lines(struct ved_editor *ed, size_t n);
int ed_insert_line(struct ved_editor *ed, size_t idx);
void ed_remove_line(struct ved_editor *ed, size_t idx);
int ed_append_line(struct ved_editor *ed, const char *s, size_t n);
char *parent_dir(const char *path);
int load_file(struct ved_editor *ed);
int save_file(struct ved_editor *ed);

/* ---- terminal/output ---- */
int write_all(int fd, const char *buf, size_t len);
void get_winsize(struct ved_editor *ed);
int enter_alt_screen(void);
void restore_terminal(void);
void on_winch(int sig);
void on_fatal(int sig);
int set_raw_mode(void);

/* ---- view/render ---- */
void clamp_cursor(struct ved_editor *ed);
enum hl_style {
	HL_NORMAL,
	HL_KEYWORD,
	HL_NUMBER,
	HL_STRING,
	HL_COMMENT,
	HL_PREPROC,
};

extern const char *const hl_sequence[];
const struct ved_syntax_provider *ved_syntax_find(const char *path);
int render_line(struct outbuf *out, const struct line *line,
		size_t left, size_t cols,
		const struct ved_syntax_provider *syntax);
int print_highlight_line(const char *text);
int draw(struct ved_editor *ed);

/* ---- history ---- */
void history_clear(struct history *h);
void begin_edit(struct ved_editor *ed, int coalesce);
void undo_edit(struct ved_editor *ed);
void redo_edit(struct ved_editor *ed);

/* ---- editing commands ---- */
void mark_dirty(struct ved_editor *ed);
void move_up(struct ved_editor *ed);
void move_down(struct ved_editor *ed);
void move_left(struct ved_editor *ed);
void move_right(struct ved_editor *ed);
void move_home(struct ved_editor *ed);
void move_end(struct ved_editor *ed);
void move_page(struct ved_editor *ed, int direction);
void insert_byte(struct ved_editor *ed, unsigned char c);
void insert_newline(struct ved_editor *ed);
void backspace(struct ved_editor *ed);
void delete_forward(struct ved_editor *ed);
void kill_to_eol(struct ved_editor *ed);

/* ---- selection and clipboard ---- */
int copy_selection(struct ved_editor *ed);
void cut_selection(struct ved_editor *ed);
void delete_current_line(struct ved_editor *ed);
void insert_text(struct ved_editor *ed, const char *text, size_t len);
void paste_clipboard(struct ved_editor *ed);
void toggle_mark(struct ved_editor *ed);

/* ---- search and prompts ---- */
int find_next(struct ved_editor *ed, int advance);
int replace_all(struct ved_editor *ed, const char *needle, const char *with);
const char *ved_prompt_label(enum prompt_kind kind);
void prompt_start(struct ved_editor *ed, enum prompt_kind kind);
void handle_prompt_key(struct ved_editor *ed, unsigned char c);

/* ---- input ---- */
void reset_escape(struct key_state *keys);
void request_quit(struct ved_editor *ed);
void handle_key(struct ved_editor *ed, unsigned char c);
void feed_byte(struct ved_editor *ed, struct key_state *keys, unsigned char c);

#endif
