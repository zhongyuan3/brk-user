#include "ved.h"

struct termios saved_termios;
volatile int termios_saved;
volatile int winch_flag;
static volatile int alt_screen_active;

/* ---- terminal setup / teardown ---- */

void get_winsize(struct ved_editor *ed)
{
	struct winsize ws;

	if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row &&
	    ws.ws_col) {
		ed->view.rows = ws.ws_row;
		ed->view.cols = ws.ws_col;
	} else {
		ed->view.rows = 24;
		ed->view.cols = 80;
	}

	if (ed->view.rows < 3)
		ed->view.rows = 3;
	if (ed->view.cols < 20)
		ed->view.cols = 20;
}

int enter_alt_screen(void)
{
	static const char enter[] = "\033[?1049h\033[H\033[2J";

	if (write_all(STDOUT_FILENO, enter, sizeof(enter) - 1))
		return -1;
	alt_screen_active = 1;
	return 0;
}

void restore_terminal(void)
{
	static const char leave[] = "\033[?1049l";
	static const char show[] = "\033[?25h\033[0m\r\n";
	int had_alt = alt_screen_active;

	if (had_alt) {
		(void)write_all(STDOUT_FILENO, leave, sizeof(leave) - 1);
		alt_screen_active = 0;
	}
	if (!termios_saved)
		return;
	(void)write_all(STDOUT_FILENO, show, had_alt ? sizeof(show) - 3 :
		       sizeof(show) - 1);
	(void)ioctl(STDIN_FILENO, TCSETS, &saved_termios);
	termios_saved = 0;
}

void on_winch(int sig)
{
	(void)sig;
	winch_flag = 1;
}

void on_fatal(int sig)
{
	restore_terminal();
	_exit(128 + sig);
}

int set_raw_mode(void)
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

