#include <err.h>
#include <errno.h>
#include <getopt.h>
#include <pwd.h>
#include <shadow.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <limits.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <termios.h>

static uint32_t pwutil_ror(uint32_t x, int n)
{
	return (x >> n) | (x << (32 - n));
}

static void pwutil_sha256_block(uint32_t state[8],
				const unsigned char block[64])
{
	static const uint32_t K[64] = {
		0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5,
		0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
		0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
		0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
		0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
		0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
		0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
		0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
		0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
		0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
		0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
		0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
		0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
		0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
		0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
		0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
	};
	uint32_t w[64];
	uint32_t a, b, c, d, e, f, g, h;

	for (int i = 0; i < 16; i++) {
		w[i] = ((uint32_t)block[i * 4] << 24) |
		       ((uint32_t)block[i * 4 + 1] << 16) |
		       ((uint32_t)block[i * 4 + 2] << 8) |
		       (uint32_t)block[i * 4 + 3];
	}
	for (int i = 16; i < 64; i++) {
		uint32_t s0 = pwutil_ror(w[i - 15], 7) ^
			      pwutil_ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
		uint32_t s1 = pwutil_ror(w[i - 2], 17) ^
			      pwutil_ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}

	a = state[0];
	b = state[1];
	c = state[2];
	d = state[3];
	e = state[4];
	f = state[5];
	g = state[6];
	h = state[7];

	for (int i = 0; i < 64; i++) {
		uint32_t S1 = pwutil_ror(e, 6) ^ pwutil_ror(e, 11) ^
			      pwutil_ror(e, 25);
		uint32_t ch = (e & f) ^ (~e & g);
		uint32_t temp1 = h + S1 + ch + K[i] + w[i];
		uint32_t S0 = pwutil_ror(a, 2) ^ pwutil_ror(a, 13) ^
			      pwutil_ror(a, 22);
		uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
		uint32_t temp2 = S0 + maj;

		h = g;
		g = f;
		f = e;
		e = d + temp1;
		d = c;
		c = b;
		b = a;
		a = temp1 + temp2;
	}

	state[0] += a;
	state[1] += b;
	state[2] += c;
	state[3] += d;
	state[4] += e;
	state[5] += f;
	state[6] += g;
	state[7] += h;
}

static void sha256(const void *data, size_t len, unsigned char out[32])
{
	uint32_t state[8] = {
		0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
		0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
	};
	const unsigned char *p = data;
	size_t left = len;
	unsigned char block[64];
	size_t total = len;

	while (left >= 64) {
		pwutil_sha256_block(state, p);
		p += 64;
		left -= 64;
	}

	memset(block, 0, sizeof(block));
	memcpy(block, p, left);
	block[left] = 0x80;

	if (left >= 56) {
		pwutil_sha256_block(state, block);
		memset(block, 0, sizeof(block));
	}

	uint64_t bits = (uint64_t)total * 8;

	for (int i = 0; i < 8; i++)
		block[63 - i] = (unsigned char)(bits >> (i * 8));

	pwutil_sha256_block(state, block);

	for (int i = 0; i < 8; i++) {
		out[i * 4] = (unsigned char)(state[i] >> 24);
		out[i * 4 + 1] = (unsigned char)(state[i] >> 16);
		out[i * 4 + 2] = (unsigned char)(state[i] >> 8);
		out[i * 4 + 3] = (unsigned char)state[i];
	}
}

#define PW_HASH_HEX_LEN 64
#define PW_TMP_LEN 256

static void pwutil_hex_encode(const unsigned char *in, size_t len, char *out)
{
	static const char hex[] = "0123456789abcdef";

	for (size_t i = 0; i < len; i++) {
		out[i * 2] = hex[in[i] >> 4];
		out[i * 2 + 1] = hex[in[i] & 0xf];
	}
	out[len * 2] = '\0';
}

static int pw_verify(const char *password, const char *stored)
{
	const char *salt, *end;
	char computed[PW_HASH_HEX_LEN + 1];
	char saltbuf[32];
	unsigned char digest[32];
	size_t slen, plen;
	int diff = 0;

	if (!stored || strncmp(stored, "$sha256$", 8))
		return -1;

	salt = stored + 8;
	end = strchr(salt, '$');
	if (!end)
		return -1;

	slen = (size_t)(end - salt);
	if (slen == 0 || slen >= sizeof(saltbuf))
		return -1;
	memcpy(saltbuf, salt, slen);
	saltbuf[slen] = '\0';

	if (strlen(end + 1) != PW_HASH_HEX_LEN)
		return -1;

	plen = strlen(password);
	if (slen + plen >= PW_TMP_LEN)
		return -1;

	char buf[PW_TMP_LEN];

	memcpy(buf, saltbuf, slen);
	memcpy(buf + slen, password, plen);
	sha256(buf, slen + plen, digest);
	pwutil_hex_encode(digest, sizeof(digest), computed);

	for (int i = 0; i < PW_HASH_HEX_LEN; i++)
		diff |= computed[i] ^ end[1 + i];

	return diff ? -1 : 0;
}

static ssize_t read_password(char *buf, size_t size)
{
	struct termios old, noecho;
	int restore = 0;

	if (ioctl(STDIN_FILENO, TCGETS, &old) == 0) {
		noecho = old;
		noecho.c_lflag &= ~(ECHO | ECHOE | ECHOK | ECHOCTL);
		if (ioctl(STDIN_FILENO, TCSETS, &noecho) == 0)
			restore = 1;
	}

	if (!fgets(buf, size, stdin)) {
		if (restore)
			ioctl(STDIN_FILENO, TCSETS, &old);
		return -1;
	}

	if (restore) {
		ioctl(STDIN_FILENO, TCSETS, &old);
		putchar('\n');
	}

	size_t len = strlen(buf);

	while (len && (buf[len - 1] == '\n' || buf[len - 1] == '\r'))
		buf[--len] = '\0';

	return (ssize_t)len;
}

#define ENV_DEFAULT_PATH "/bin:/sbin:/usr/bin:/usr/sbin"
#define ENV_DEFAULT_TERM "vt100"

static const char *env_value_or(const char *value, const char *fallback)
{
	return value && value[0] ? value : fallback;
}

static int env_set_pwd(void)
{
	char buf[PATH_MAX];

	if (!getcwd(buf, sizeof(buf) - 1))
		return 0;
	buf[sizeof(buf) - 1] = '\0';
	return setenv("PWD", buf, 1);
}

static int env_set_identity(const char *user, const char *home,
			    const char *shell)
{
	if (setenv("HOME", home, 1) != 0)
		return -1;
	if (setenv("USER", user, 1) != 0)
		return -1;
	if (setenv("LOGNAME", user, 1) != 0)
		return -1;
	if (setenv("SHELL", shell, 1) != 0)
		return -1;
	if (setenv("PATH", ENV_DEFAULT_PATH, 1) != 0)
		return -1;
	return 0;
}

/*
 * Build a fresh login environment.  Used by login(1) and su -.
 */
static int env_login(const struct passwd *pw, const char *term)
{
	const char *user = env_value_or(pw->pw_name, "unknown");
	const char *home = env_value_or(pw->pw_dir, "/");
	const char *shell = env_value_or(pw->pw_shell, "/bin/sh");

	if (clearenv() != 0)
		return -1;

	if (env_set_identity(user, home, shell) != 0)
		return -1;
	if (setenv("TERM", env_value_or(term, ENV_DEFAULT_TERM), 1) != 0)
		return -1;
	return env_set_pwd();
}

/*
 * Rebuild the identity-related variables when changing user without a login
 * shell.  Unknown variables are preserved, but PATH, HOME and the shell
 * identity must never be inherited from the old user.
 */
static int env_user(const struct passwd *pw)
{
	const char *user = env_value_or(pw->pw_name, "unknown");
	const char *home = env_value_or(pw->pw_dir, "/");
	const char *shell = env_value_or(pw->pw_shell, "/bin/sh");
	const char *term;

	/*
	 * These variables can alter how a shell parses or locates commands,
	 * so they must not survive a user identity change.
	 */
	(void)unsetenv("IFS");
	(void)unsetenv("ENV");
	(void)unsetenv("CDPATH");
	(void)unsetenv("BASH_ENV");
	(void)unsetenv("SHELLOPTS");

	if (env_set_identity(user, home, shell) != 0)
		return -1;

	term = getenv("TERM");
	if (!term || !term[0]) {
		if (setenv("TERM", ENV_DEFAULT_TERM, 1) != 0)
			return -1;
	}
	return env_set_pwd();
}

static const char usage[] =
	"Usage: su [-l|-] [USER]\n"
	"Run a shell with the identity of USER (default root).\n"
	"\n"
	"Options:\n"
	"  -, -l, --login  start a login shell with a clean environment";

static int change_to_home(const struct passwd *pw)
{
	if (!pw->pw_dir || !pw->pw_dir[0])
		return 0;
	if (chdir(pw->pw_dir) != 0) {
		warnx("warning: cannot change directory to %s: %s", pw->pw_dir,
		      strerror(errno));
		return -1;
	}
	return 0;
}

int main(int argc, char *argv[])
{
	static const struct option opts[] = {
		{ "login", no_argument, NULL, 'l' },
		{ NULL, 0, NULL, 0 },
	};
	bool login = false;
	const char *user;
	struct passwd *pw;
	uid_t real = getuid();
	char term[64];
	const char *old_term;
	int opt;

	while ((opt = getopt_long(argc, argv, "+l", opts, NULL)) != -1) {
		if (opt == '?')
			return 2;
		login = true;
	}

	if (optind < argc && !strcmp(argv[optind], "-")) {
		login = true;
		optind++;
	}

	if (argc - optind > 1)
		{ fprintf(stderr, "%s\n", usage); exit(2); }
	user = optind < argc ? argv[optind] : "root";

	pw = getpwnam(user);
	if (!pw)
		return (warnx("unknown user '%s'", user), 1);

	if (real != 0) {
		struct spwd *sp = getspnam(user);
		char password[128];

		if (!sp || !sp->sp_pwdp[0])
			return (warnx("no password entry for '%s'", user), 1);

		fputs("Password: ", stdout);
		fflush(stdout);
		if (read_password(password, sizeof(password)) < 0)
			return 1;
		if (pw_verify(password, sp->sp_pwdp) != 0) {
			warnx("incorrect password");
			sleep(1);
			return 1;
		}
	}

	if (setgid(pw->pw_gid) != 0)
		return (warn("%s", "setgid failed"), 1);
	if (setuid(pw->pw_uid) != 0)
		return (warn("%s", "setuid failed"), 1);

	if (login)
		(void)change_to_home(pw);

	term[0] = '\0';
	old_term = getenv("TERM");
	if (old_term) {
		strncpy(term, old_term, sizeof(term) - 1);
		term[sizeof(term) - 1] = '\0';
	}

	if (login) {
		if (env_login(pw, term[0] ? term : NULL) != 0)
			return (warnx("cannot set login environment"), 1);
	} else if (env_user(pw) != 0) {
		return (warnx("cannot set user environment"), 1);
	}

	const char *shell = (pw->pw_shell && pw->pw_shell[0]) ? pw->pw_shell :
								"/bin/sh";
	char sh_name[256];
	const char *argv0 = shell;

	if (login) {
		const char *base = strrchr(shell, '/');

		base = base ? base + 1 : shell;
		int n = snprintf(sh_name, sizeof(sh_name), "-%s", base);

		if (n > 0 && (size_t)n < sizeof(sh_name))
			argv0 = sh_name;
	}

	char *sh_argv[] = { (char *)argv0, NULL };

	execv(shell, sh_argv);
	return (warn("%s", "exec shell failed"), 1);
}
