#include <libbrkcc.h>

struct brkcc_token *brkcc_tokens;
int brkcc_ntokens;
static int token_cap;
static const char *lex_src;
static int lex_pos;
static int lex_len;
static int lex_line = 1;
static int lex_col = 1;

static int peekc(void)
{
	return lex_pos < lex_len ? (unsigned char)lex_src[lex_pos] : -1;
}

static int peekc2(void)
{
	return lex_pos + 1 < lex_len ? (unsigned char)lex_src[lex_pos + 1] : -1;
}

static int advancec(void)
{
	int c = peekc();

	if (c < 0)
		return -1;
	lex_pos++;
	if (c == '\n') {
		lex_line++;
		lex_col = 1;
	} else {
		lex_col++;
	}
	return c;
}

static void push_token(int kind, char *text, long val, int line, int col)
{
	struct brkcc_token t;

	if (brkcc_ntokens == token_cap) {
		token_cap = token_cap ? token_cap * 2 : 256;
		brkcc_tokens = brkcc_xrealloc(brkcc_tokens, (size_t)token_cap * sizeof(*brkcc_tokens));
	}
	memset(&t, 0, sizeof(t));
	t.kind = kind;
	t.text = text;
	t.val = val;
	t.line = line;
	t.col = col;
	brkcc_tokens[brkcc_ntokens++] = t;
}

static int hexval(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static int read_hex_digits(int n)
{
	int v = 0;
	int i;

	for (i = 0; i < n; i++) {
		int d = hexval(peekc());

		if (d < 0)
			brkcc_fatal("%d:%d: malformed universal character name",
			      lex_line, lex_col);
		v = v * 16 + d;
		advancec();
	}
	return v;
}

static int read_escape(bool *ucn)
{
	int c = advancec();

	*ucn = false;
	if (c < 0)
		return -1;
	switch (c) {
	case 'n':
		return '\n';
	case 't':
		return '\t';
	case 'r':
		return '\r';
	case 'a':
		return '\a';
	case 'b':
		return '\b';
	case 'f':
		return '\f';
	case 'v':
		return '\v';
	case '\\':
		return '\\';
	case '\'':
		return '\'';
	case '"':
		return '"';
	case '?':
		return '?';
	case 'u':
	case 'U': {
		int cp = read_hex_digits(c == 'u' ? 4 : 8);

		if (cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
			brkcc_fatal("%d:%d: invalid universal character name",
			      lex_line, lex_col);
		*ucn = true;
		return cp;
	}
	case 'x': {
		int v = 0;
		int d;
		int n = 0;

		while ((d = hexval(peekc())) >= 0) {
			v = v * 16 + d;
			advancec();
			n++;
		}
		if (n == 0)
			brkcc_fatal("%d:%d: invalid hex escape", lex_line, lex_col);
		return v & 0xff;
	}
	default:
		if (c >= '0' && c <= '7') {
			int v = c - '0';
			int n = 1;

			while (n < 3 && peekc() >= '0' && peekc() <= '7') {
				v = v * 8 + (advancec() - '0');
				n++;
			}
			return v & 0xff;
		}
		return c;
	}
}

static int decode_utf8(int c)
{
	int extra;
	int cp;
	int i;

	if (c >= 0xc0 && c <= 0xdf) {
		extra = 1;
		cp = c & 0x1f;
	} else if (c >= 0xe0 && c <= 0xef) {
		extra = 2;
		cp = c & 0x0f;
	} else if (c >= 0xf0 && c <= 0xf7) {
		extra = 3;
		cp = c & 0x07;
	} else {
		return c;
	}
	for (i = 0; i < extra; i++) {
		int d = peekc();

		if (d < 0 || (d & 0xc0) != 0x80)
			return c;
		advancec();
		cp = (cp << 6) | (d & 0x3f);
	}
	return cp;
}

static void string_ucn(struct brkcc_buf *b, int width, unsigned int cp)
{
	int i;

	if (width == 1) {
		if (cp <= 0x7f) {
			brkcc_buf_byte(b, cp);
		} else if (cp <= 0x7ff) {
			brkcc_buf_byte(b, 0xc0 | (cp >> 6));
			brkcc_buf_byte(b, 0x80 | (cp & 0x3f));
		} else if (cp <= 0xffff) {
			brkcc_buf_byte(b, 0xe0 | (cp >> 12));
			brkcc_buf_byte(b, 0x80 | ((cp >> 6) & 0x3f));
			brkcc_buf_byte(b, 0x80 | (cp & 0x3f));
		} else {
			brkcc_buf_byte(b, 0xf0 | (cp >> 18));
			brkcc_buf_byte(b, 0x80 | ((cp >> 12) & 0x3f));
			brkcc_buf_byte(b, 0x80 | ((cp >> 6) & 0x3f));
			brkcc_buf_byte(b, 0x80 | (cp & 0x3f));
		}
		return;
	}
	if (width == 2 && cp > 0xffff) {
		unsigned int hi = 0xd800 + ((cp - 0x10000) >> 10);
		unsigned int lo = 0xdc00 + ((cp - 0x10000) & 0x3ff);

		for (i = 0; i < 2; i++)
			brkcc_buf_byte(b, (hi >> (i * 8)) & 0xff);
		for (i = 0; i < 2; i++)
			brkcc_buf_byte(b, (lo >> (i * 8)) & 0xff);
		return;
	}
	for (i = 0; i < width; i++)
		brkcc_buf_byte(b, (cp >> (i * 8)) & 0xff);
}

static void lex_string(int width)
{
	int line = lex_line;
	int col = lex_col;
	struct brkcc_buf b;
	char *raw;
	int i;

	advancec(); /* opening quote */
	brkcc_buf_init(&b);
	for (;;) {
		int c = advancec();

		if (c < 0 || c == '\n')
			brkcc_fatal("%d:%d: unterminated string literal", line, col);
		if (c == '"')
			break;
		if (c == '\\') {
			bool ucn;

			c = read_escape(&ucn);
			if (ucn) {
				string_ucn(&b, width, (unsigned int)c);
				continue;
			}
		}
		if (width > 1 && c >= 0xc0) {
			int cp = decode_utf8(c);

			string_ucn(&b, width, (unsigned int)cp);
			continue;
		}
		for (i = 0; i < width; i++)
			brkcc_buf_byte(&b, (c >> (i * 8)) & 0xff);
	}
	for (i = 0; i < width; i++)
		brkcc_buf_byte(&b, 0);
	raw = brkcc_xstrndup((const char *)b.data, (size_t)b.len);
	push_token(BRKCC_TK_STR, raw, 0, line, col);
	brkcc_tokens[brkcc_ntokens - 1].str = (unsigned char *)raw;
	brkcc_tokens[brkcc_ntokens - 1].str_len = b.len;
	brkcc_tokens[brkcc_ntokens - 1].str_width = width;
	free(b.data);
}

static void lex_char(int width)
{
	int line = lex_line;
	int col = lex_col;
	int c;
	bool ucn = false;

	advancec(); /* opening quote */
	if (peekc() < 0)
		brkcc_fatal("%d:%d: unterminated character literal", line, col);
	if (peekc() == '\\') {
		advancec(); /* consume the backslash */
		c = read_escape(&ucn);
	} else {
		c = advancec();
		if (width > 1 && c >= 0xc0)
			c = decode_utf8(c);
	}
	if (ucn && width == 1 && c > 0xff)
		c &= 0xff;
	if (advancec() != '\'')
		brkcc_fatal("%d:%d: malformed character literal", line, col);
	push_token(BRKCC_TK_NUM, brkcc_xstrdup("0"),
		   width == 1 ? (long)(unsigned char)c : (long)c, line, col);
	brkcc_tokens[brkcc_ntokens - 1].int_base = 10;
}

static bool hex_is_float(void)
{
	int i = lex_pos;

	if (i + 1 >= lex_len || lex_src[i] != '0' ||
	    (lex_src[i + 1] != 'x' && lex_src[i + 1] != 'X'))
		return false;
	i += 2;
	while (i < lex_len && hexval(lex_src[i]) >= 0)
		i++;
	if (i < lex_len && lex_src[i] == '.')
		return true;
	return i < lex_len && (lex_src[i] == 'p' || lex_src[i] == 'P');
}

static long lex_hex_float(void)
{
	int line = lex_line;
	int col = lex_col;
	int start = lex_pos;
	bool is32 = false;
	bool is_imag = false;
	bool has_digit = false;
	bool has_exponent = false;
	bool fractional = false;
	unsigned long long mant = 0;
	int frac_digits = 0;
	int exponent = 0;
	int sign = 1;
	double v;
	int e;

	advancec(); /* 0 */
	advancec(); /* x */
	while (peekc() >= 0 && hexval(peekc()) >= 0) {
		has_digit = true;
		if (mant <= (~0ULL - 15) / 16)
			mant = mant * 16 + (unsigned)hexval(peekc());
		if (fractional)
			frac_digits++;
		advancec();
	}
	if (peekc() == '.') {
		fractional = true;
		advancec();
		while (peekc() >= 0 && hexval(peekc()) >= 0) {
			has_digit = true;
			if (mant <= (~0ULL - 15) / 16)
				mant = mant * 16 + (unsigned)hexval(peekc());
			frac_digits++;
			advancec();
		}
	}
	if (!has_digit)
		brkcc_fatal("%d:%d: malformed hexadecimal floating literal",
		      line, col);
	if (peekc() == 'p' || peekc() == 'P') {
		has_exponent = true;
		advancec();
		if (peekc() == '+' || peekc() == '-') {
			if (peekc() == '-')
				sign = -1;
			advancec();
		}
		if (peekc() < '0' || peekc() > '9')
			brkcc_fatal("%d:%d: malformed hexadecimal floating literal",
			      line, col);
		while (peekc() >= '0' && peekc() <= '9')
			exponent = exponent * 10 + (advancec() - '0');
	}
	if (!has_exponent)
		brkcc_fatal("%d:%d: hexadecimal floating literal requires a p exponent",
		      line, col);
	for (;;) {
		if (peekc() == 'f' || peekc() == 'F') {
			if (is32)
				brkcc_fatal("%d:%d: duplicate float suffix", line,
				      col);
			is32 = true;
			advancec();
			continue;
		}
		if (peekc() == 'l' || peekc() == 'L' ||
		    peekc() == 'i' || peekc() == 'I' ||
		    peekc() == 'j' || peekc() == 'J') {
			if (peekc() == 'i' || peekc() == 'I' ||
			    peekc() == 'j' || peekc() == 'J') {
				if (is_imag)
					brkcc_fatal("%d:%d: duplicate imaginary suffix",
					      line, col);
				is_imag = true;
			}
			advancec();
			continue;
		}
		break;
	}
	if (peekc() == '.' || brkcc_starts_ident(peekc()) ||
	    (peekc() >= '0' && peekc() <= '9'))
		brkcc_fatal("%d:%d: malformed hexadecimal floating literal",
		      line, col);

	/*
	 * Avoid strtod here: musl's strtod pulls the long-double libgcc
	 * helpers, which contain Zbb instructions on some cross toolchains.
	 * Convert the accumulated integer mantissa directly instead.
	 */
	v = (double)mant;
	e = sign * exponent - 4 * frac_digits;
	while (e > 0) {
		v *= 2.0;
		e--;
	}
	while (e < 0) {
		v /= 2.0;
		e++;
	}
	push_token(BRKCC_TK_FLOAT,
		   brkcc_xstrndup(lex_src + start, (size_t)(lex_pos - start)), 0,
		   line, col);
	brkcc_tokens[brkcc_ntokens - 1].fval = v;
	brkcc_tokens[brkcc_ntokens - 1].is_float32 = is32;
	brkcc_tokens[brkcc_ntokens - 1].is_imag = is_imag;
	return 0;
}

/*
 * A decimal number is a floating constant when a '.', 'e' or 'E' follows
 * the leading digit sequence.
 */
static bool decimal_is_float(void)
{
	int i = lex_pos;

	if (peekc() == '.')
		return true;
	if (peekc() == '0' && (peekc2() == 'x' || peekc2() == 'X'))
		return false;
	while (i < lex_len && lex_src[i] >= '0' && lex_src[i] <= '9')
		i++;
	return i < lex_len &&
	       (lex_src[i] == '.' || lex_src[i] == 'e' || lex_src[i] == 'E');
}

static long lex_float(void)
{
	int line = lex_line;
	int col = lex_col;
	int start = lex_pos;
	bool is32 = false;
	bool is_imag = false;
	bool fractional = false;
	unsigned long long mant = 0;
	int frac_digits = 0;
	int exponent = 0;
	int sign = 1;
	char *text;
	double v;
	int i;

	if (peekc() == '.') {
		fractional = true;
		advancec();
		while (peekc() >= '0' && peekc() <= '9') {
			if (mant <= (~0ULL - 9) / 10)
				mant = mant * 10 + (unsigned)(peekc() - '0');
			frac_digits++;
			advancec();
		}
	} else {
		while (peekc() >= '0' && peekc() <= '9') {
			if (mant <= (~0ULL - 9) / 10)
				mant = mant * 10 + (unsigned)(peekc() - '0');
			advancec();
		}
		if (peekc() == '.') {
			fractional = true;
			advancec();
			while (peekc() >= '0' && peekc() <= '9') {
				if (mant <= (~0ULL - 9) / 10)
					mant = mant * 10 + (unsigned)(peekc() - '0');
				frac_digits++;
				advancec();
			}
		}
	}
	if (peekc() == 'e' || peekc() == 'E') {
		advancec();
		if (peekc() == '+' || peekc() == '-') {
			if (peekc() == '-')
				sign = -1;
			advancec();
		}
		while (peekc() >= '0' && peekc() <= '9')
			exponent = exponent * 10 + (advancec() - '0');
	}
	for (;;) {
		if (peekc() == 'f' || peekc() == 'F') {
			if (is32)
				brkcc_fatal("%d:%d: duplicate float suffix", line,
				      col);
			is32 = true;
			advancec();
			continue;
		}
		if (peekc() == 'l' || peekc() == 'L' ||
		    peekc() == 'i' || peekc() == 'I' ||
		    peekc() == 'j' || peekc() == 'J') {
			if (peekc() == 'i' || peekc() == 'I' ||
			    peekc() == 'j' || peekc() == 'J') {
				if (is_imag)
					brkcc_fatal("%d:%d: duplicate imaginary suffix",
					      line, col);
				is_imag = true;
			}
			advancec();
			continue;
		}
		break;
	}
	if (peekc() == '.' || brkcc_starts_ident(peekc()) ||
	    (peekc() >= '0' && peekc() <= '9'))
		brkcc_fatal("%d:%d: malformed floating literal", line, col);
	(void)fractional;

	text = brkcc_xstrndup(lex_src + start, (size_t)(lex_pos - start));
	v = (double)mant;
	for (i = 0; i < frac_digits; i++)
		v /= 10.0;
	for (i = 0; i < exponent; i++) {
		if (sign > 0)
			v *= 10.0;
		else
			v /= 10.0;
	}
	push_token(BRKCC_TK_FLOAT, text, 0, line, col);
	brkcc_tokens[brkcc_ntokens - 1].fval = v;
	brkcc_tokens[brkcc_ntokens - 1].is_float32 = is32;
	brkcc_tokens[brkcc_ntokens - 1].is_imag = is_imag;
	return 0;
}

static long lex_number(void)
{
	int line = lex_line;
	int col = lex_col;
	int base = 10;
	unsigned long v = 0;
	int start = lex_pos;
	int c;

	if (hex_is_float())
		return lex_hex_float();
	if (decimal_is_float())
		return lex_float();
	if (peekc() == '0' && (peekc2() == 'x' || peekc2() == 'X')) {
		advancec();
		advancec();
		base = 16;
		while ((c = hexval(peekc())) >= 0) {
			v = v * (unsigned long)base + (unsigned long)c;
			advancec();
		}
	} else if (peekc() == '0' &&
		   (peekc2() == 'b' || peekc2() == 'B')) {
		bool any = false;

		advancec();
		advancec();
		base = 2;
		while (peekc() == '0' || peekc() == '1') {
			v = v * 2 + (unsigned long)(advancec() - '0');
			any = true;
		}
		if (!any)
			brkcc_fatal("%d:%d: malformed binary literal", line, col);
		if (peekc() >= '0' && peekc() <= '9')
			brkcc_fatal("%d:%d: invalid digit in binary literal",
			      line, col);
	} else {
		if (peekc() == '0')
			base = 8;
		while (peekc() >= '0' && peekc() <= '9') {
			int d = advancec() - '0';

			if (d >= base)
				brkcc_fatal("%d:%d: invalid digit", line, col);
			v = v * (unsigned long)base + (unsigned long)d;
		}
	}
	{
		bool uns = false;
		int longs = 0;

		while (peekc() == 'u' || peekc() == 'U' || peekc() == 'l' ||
		       peekc() == 'L') {
			int sfx = advancec();

			if (sfx == 'u' || sfx == 'U') {
				if (uns)
					brkcc_fatal("%d:%d: duplicate integer suffix",
					      line, col);
				uns = true;
			} else {
				if (++longs > 2)
					brkcc_fatal("%d:%d: invalid integer suffix",
					      line, col);
			}
		}
		push_token(BRKCC_TK_NUM,
			   brkcc_xstrndup(lex_src + start,
					  (size_t)(lex_pos - start)),
			   (long)v, line, col);
		if (peekc() == 'i' || peekc() == 'I' ||
		    peekc() == 'j' || peekc() == 'J')
			brkcc_fatal("%d:%d: integer imaginary constants are not supported",
			      line, col);
		brkcc_tokens[brkcc_ntokens - 1].int_unsigned = uns;
		brkcc_tokens[brkcc_ntokens - 1].int_long = longs;
		brkcc_tokens[brkcc_ntokens - 1].int_base = base;
	}
	return (long)v;
}

bool brkcc_starts_ident(int c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
	       c == '_' || c == '$' || c >= 0x80;
}

bool brkcc_is_ident_char(int c)
{
	return brkcc_starts_ident(c) || (c >= '0' && c <= '9');
}

static void append_utf8(struct brkcc_buf *b, unsigned int cp)
{
	if (cp <= 0x7f) {
		brkcc_buf_byte(b, cp);
	} else if (cp <= 0x7ff) {
		brkcc_buf_byte(b, 0xc0 | (cp >> 6));
		brkcc_buf_byte(b, 0x80 | (cp & 0x3f));
	} else if (cp <= 0xffff) {
		brkcc_buf_byte(b, 0xe0 | (cp >> 12));
		brkcc_buf_byte(b, 0x80 | ((cp >> 6) & 0x3f));
		brkcc_buf_byte(b, 0x80 | (cp & 0x3f));
	} else {
		brkcc_buf_byte(b, 0xf0 | (cp >> 18));
		brkcc_buf_byte(b, 0x80 | ((cp >> 12) & 0x3f));
		brkcc_buf_byte(b, 0x80 | ((cp >> 6) & 0x3f));
		brkcc_buf_byte(b, 0x80 | (cp & 0x3f));
	}
}

static void lex_ident(void)
{
	int line = lex_line;
	int col = lex_col;
	struct brkcc_buf b;

	brkcc_buf_init(&b);
	for (;;) {
		int c = peekc();

		if (brkcc_is_ident_char(c)) {
			brkcc_buf_byte(&b, (unsigned char)c);
			advancec();
			continue;
		}
		if (c == '\\' && (peekc2() == 'u' || peekc2() == 'U')) {
			int kind;
			int cp;

			advancec();
			kind = advancec();
			cp = read_hex_digits(kind == 'u' ? 4 : 8);
			if (cp > 0x10ffff ||
			    (cp >= 0xd800 && cp <= 0xdfff))
				brkcc_fatal("%d:%d: invalid universal character name",
				      lex_line, lex_col);
			append_utf8(&b, (unsigned int)cp);
			continue;
		}
		break;
	}
	brkcc_buf_byte(&b, 0);
	push_token(BRKCC_TK_IDENT, (char *)b.data, 0, line, col);
}

static const char *const multi_ops[] = {
	"<<=", ">>=", "...", "==", "!=", "<=", ">=", "&&", "||", "<<", ">>",
	"++",  "--",  "->",  "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=",
};

static bool lex_operator(void)
{
	int line = lex_line;
	int col = lex_col;
	size_t i;

	for (i = 0; i < sizeof(multi_ops) / sizeof(multi_ops[0]); i++) {
		size_t n = strlen(multi_ops[i]);

		if (lex_pos + (int)n <= lex_len &&
		    !strncmp(lex_src + lex_pos, multi_ops[i], n)) {
			lex_pos += (int)n;
			lex_col += (int)n;
			push_token(BRKCC_TK_PUNCT, brkcc_xstrdup(multi_ops[i]), 0, line,
				   col);
			return true;
		}
	}
	if (strchr("+-*/%(){}[];,.<>=!~&|^?:", peekc())) {
		char *s = brkcc_xmalloc(2);

		s[0] = (char)advancec();
		s[1] = '\0';
		push_token(BRKCC_TK_PUNCT, s, 0, line, col);
		return true;
	}
	return false;
}

void brkcc_lex_all(const char *src, int len)
{
	lex_src = src;
	lex_pos = 0;
	lex_len = len;
	lex_line = 1;
	lex_col = 1;

	for (;;) {
		int c = peekc();

		if (c < 0)
			break;
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
		    c == '\f' || c == '\v') {
			advancec();
			continue;
		}
		if (c == '/' && peekc2() == '/') {
			while (peekc() >= 0 && peekc() != '\n')
				advancec();
			continue;
		}
		if (c == '/' && peekc2() == '*') {
			int line = lex_line;
			int col = lex_col;

			advancec();
			advancec();
			while (!(peekc() == '*' && peekc2() == '/')) {
				if (peekc() < 0)
					brkcc_fatal("%d:%d: unterminated comment",
					      line, col);
				advancec();
			}
			advancec();
			advancec();
			continue;
		}
		if (c == '#')
			brkcc_fatal("%d:%d: preprocessor directives are not supported",
			      lex_line, lex_col);
		if (c == '_' && lex_len - lex_pos >= 7 &&
		    !strncmp(lex_src + lex_pos, "_Pragma", 7) &&
		    !brkcc_is_ident_char(lex_src[lex_pos + 7])) {
			int j = lex_pos + 7;

			while (j < lex_len &&
			       (lex_src[j] == ' ' || lex_src[j] == '\t' ||
				lex_src[j] == '\n' || lex_src[j] == '\r'))
				j++;
			if (j < lex_len && lex_src[j] == '(') {
				int depth = 0;

				while (lex_pos <= j)
					advancec();
				depth = 1;
				while (depth > 0) {
					int q = advancec();

					if (q < 0)
						brkcc_fatal("%d:%d: unterminated _Pragma",
						      lex_line, lex_col);
					if (q == '"' || q == '\'') {
						int quote = q;

						for (;;) {
							q = advancec();
							if (q < 0)
								brkcc_fatal("%d:%d: unterminated string in _Pragma",
								      lex_line, lex_col);
							if (q == '\\') {
								advancec();
								continue;
							}
							if (q == quote)
								break;
						}
					} else if (q == '(') {
						depth++;
					} else if (q == ')') {
						depth--;
					}
				}
				continue;
			}
		}
		if (c == 'L' && (peekc2() == '"' || peekc2() == '\'')) {
			advancec();
			if (peekc() == '"')
				lex_string(4);
			else
				lex_char(4);
			continue;
		}
		if (c == 'u' && peekc2() == '8' && lex_pos + 2 < lex_len &&
		    lex_src[lex_pos + 2] == '"') {
			advancec();
			advancec();
			lex_string(1);
			continue;
		}
		if (c == 'u' && (peekc2() == '"' || peekc2() == '\'')) {
			advancec();
			if (peekc() == '"')
				lex_string(2);
			else
				lex_char(2);
			continue;
		}
		if (c == 'U' && (peekc2() == '"' || peekc2() == '\'')) {
			advancec();
			if (peekc() == '"')
				lex_string(4);
			else
				lex_char(4);
			continue;
		}
		if (c == '\\' && (peekc2() == 'u' || peekc2() == 'U')) {
			lex_ident();
			continue;
		}
		if (brkcc_starts_ident(c)) {
			lex_ident();
			continue;
		}
		if (c >= '0' && c <= '9') {
			lex_number();
			continue;
		}
		if (c == '.' && peekc2() >= '0' && peekc2() <= '9') {
			lex_number();
			continue;
		}
		if (c == '\'') {
			lex_char(1);
			continue;
		}
		if (c == '"') {
			lex_string(1);
			continue;
		}
		if (lex_operator())
			continue;
		brkcc_fatal("%d:%d: unexpected character '%c'", lex_line, lex_col, c);
	}
	push_token(BRKCC_TK_EOF, brkcc_xstrdup(""), 0, lex_line, lex_col);
}

void brkcc_reset_lexer_state(void)
{
	brkcc_ntokens = 0;
}
