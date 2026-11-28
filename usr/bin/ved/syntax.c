#include "ved.h"

const char *const hl_sequence[] = {
	"\033[0m",
	"\033[1;34m",
	"\033[33m",
	"\033[32m",
	"\033[36m",
	"\033[35m",
};

static const char *const c_keywords[] = {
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

static bool c_is_keyword(const char *s, size_t n)
{
	size_t i;

	for (i = 0; i < sizeof(c_keywords) / sizeof(c_keywords[0]); i++) {
		size_t len = strlen(c_keywords[i]);

		if (len == n && !memcmp(s, c_keywords[i], n))
			return true;
	}
	return false;
}

/*
 * Classify one token on a single line.  The highlighter is deliberately
 * line-local: an unclosed block comment stops coloring at end of line and
 * strings do not carry escape state into the next line.
 */
static int c_token(const char *s, size_t len, size_t i, size_t *n)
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
		return c_is_keyword(s + i, *n) ? HL_KEYWORD : HL_NORMAL;
	}
	*n = 1;
	return HL_NORMAL;
}

static bool c_matches(const char *path)
{
	const char *dot = strrchr(path, '.');

	if (!dot)
		return false;
	return !strcmp(dot, ".c") || !strcmp(dot, ".h") ||
	       !strcmp(dot, ".cc") || !strcmp(dot, ".cpp") ||
	       !strcmp(dot, ".hpp") || !strcmp(dot, ".s") ||
	       !strcmp(dot, ".S");
}



static bool sh_matches(const char *path)
{
	const char *dot = strrchr(path, '.');

	return dot && (!strcmp(dot, ".sh") || !strcmp(dot, ".bash") ||
		       !strcmp(dot, ".zsh"));
}

static const char *const sh_keywords[] = {
	"if", "then", "else", "elif", "fi", "for", "while", "until",
	"do", "done", "case", "esac", "in", "function", "select", "time",
	"coproc", "return", "break", "continue", "export", "readonly",
	"local", "declare", "typeset", "unset", "shift", "test",
};

static bool sh_is_keyword(const char *word, size_t len)
{
	for (size_t i = 0; i < sizeof(sh_keywords) / sizeof(sh_keywords[0]);
	     i++) {
		if (strlen(sh_keywords[i]) == len &&
		    !memcmp(word, sh_keywords[i], len))
			return true;
	}
	return false;
}

static int sh_token(const char *s, size_t len, size_t i, size_t *n)
{
	unsigned char c = (unsigned char)s[i];

	if (c == '#' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t' ||
			 s[i - 1] == ';' || s[i - 1] == '(')) {
		*n = len - i;
		return HL_COMMENT;
	}
	if (c == '\'' || c == '"') {
		size_t j = i + 1;

		while (j < len) {
			if (c == '"' && s[j] == '\\' && j + 1 < len) {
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
		size_t j = i + 1;

		while (j < len && (hl_alnum((unsigned char)s[j]) ||
				   s[j] == '.')) 
			j++;
		*n = j - i;
		return HL_NUMBER;
	}
	if (hl_alpha(c)) {
		size_t j = i + 1;

		while (j < len && hl_alnum((unsigned char)s[j]))
			j++;
		*n = j - i;
		return sh_is_keyword(s + i, *n) ? HL_KEYWORD : HL_NORMAL;
	}
	*n = 1;
	return HL_NORMAL;
}

static bool lua_matches(const char *path)
{
	const char *dot = strrchr(path, '.');

	return dot && !strcmp(dot, ".lua");
}

static const char *const lua_keywords[] = {
	"and", "break", "do", "else", "elseif", "end", "false", "for",
	"function", "goto", "if", "in", "local", "nil", "not", "or",
	"repeat", "return", "then", "true", "until", "while",
};

static bool lua_is_keyword(const char *word, size_t len)
{
	for (size_t i = 0; i < sizeof(lua_keywords) / sizeof(lua_keywords[0]);
	     i++) {
		if (strlen(lua_keywords[i]) == len &&
		    !memcmp(word, lua_keywords[i], len))
			return true;
	}
	return false;
}

static int lua_token(const char *s, size_t len, size_t i, size_t *n)
{
	unsigned char c = (unsigned char)s[i];

	if (c == '-' && i + 1 < len && s[i + 1] == '-') {
		*n = len - i;
		return HL_COMMENT;
	}
	if (c == '\'' || c == '"') {
		size_t j = i + 1;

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
		size_t j = i + 1;

		while (j < len && (hl_alnum((unsigned char)s[j]) ||
				   s[j] == '.' || s[j] == 'x' || s[j] == 'X'))
			j++;
		*n = j - i;
		return HL_NUMBER;
	}
	if (hl_alpha(c) || c == '_') {
		size_t j = i + 1;

		while (j < len && (hl_alnum((unsigned char)s[j]) || s[j] == '_'))
			j++;
		*n = j - i;
		return lua_is_keyword(s + i, *n) ? HL_KEYWORD : HL_NORMAL;
	}
	*n = 1;
	return HL_NORMAL;
}

static const struct ved_syntax_provider c_provider = {
	.name = "c",
	.matches = c_matches,
	.token = c_token,
};

static const struct ved_syntax_provider sh_provider = {
	.name = "sh",
	.matches = sh_matches,
	.token = sh_token,
};

static const struct ved_syntax_provider lua_provider = {
	.name = "lua",
	.matches = lua_matches,
	.token = lua_token,
};

static const struct ved_syntax_provider *const providers[] = {
	&c_provider,
	&sh_provider,
	&lua_provider,
};

const struct ved_syntax_provider *ved_syntax_find(const char *path)
{
	for (size_t i = 0; i < sizeof(providers) / sizeof(providers[0]); i++) {
		if (providers[i]->matches(path))
			return providers[i];
	}
	return NULL;
}
