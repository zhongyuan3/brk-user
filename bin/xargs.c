#include <getopt.h>
#include <err.h>
#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include <sys/types.h>
#include <limits.h>

static int parse_ulong_arg(const char *s, unsigned long *out,
			   unsigned long min, unsigned long max)
{
	char *end;
	unsigned long n;

	if (!s || !s[0]) {
		warnx("invalid number");
		return -1;
	}

	n = strtoul(s, &end, 10);
	if (*end != '\0') {
		warnx("invalid number '%s'", s);
		return -1;
	}
	if (n < min || n > max) {
		warnx("number out of range: '%s'", s);
		return -1;
	}

	*out = n;
	return 0;
}

static const char help[] =
	"Usage: xargs [-0] [-r] [-n N] [COMMAND [ARG...]]\n"
	"Run COMMAND with arguments read from standard input.\n"
	"\n"
	"Options:\n"
	"  -0       input items are separated by NUL\n"
	"  -r       do not run COMMAND if there is no input\n"
	"  -n N     use at most N input items per invocation\n"
	"  --help   display this help and exit";

struct token_list {
	char **items;
	size_t len;
	size_t cap;
};

static int token_add(struct token_list *tokens, char *token)
{
	if (tokens->len == tokens->cap) {
		size_t cap = tokens->cap ? tokens->cap * 2 : 32;
		char **items = realloc(tokens->items, cap * sizeof(*items));

		if (!items)
			return -1;
		tokens->items = items;
		tokens->cap = cap;
	}
	tokens->items[tokens->len++] = token;
	return 0;
}

static int read_all(int fd, char **out, size_t *out_len)
{
	size_t cap = 4096;
	size_t len = 0;
	char *buf = malloc(cap);

	if (!buf)
		return -1;

	for (;;) {
		if (len == cap) {
			if (cap > (size_t)-1 / 2) {
				free(buf);
				errno = ENOMEM;
				return -1;
			}
			cap *= 2;
			char *nb = realloc(buf, cap);

			if (!nb) {
				free(buf);
				return -1;
			}
			buf = nb;
		}

		ssize_t n = read(fd, buf + len, cap - len);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			free(buf);
			return -1;
		}
		if (n == 0)
			break;
		len += (size_t)n;
	}

	if (len == cap) {
		char *nb = realloc(buf, cap + 1);

		if (!nb) {
			free(buf);
			return -1;
		}
		buf = nb;
	}
	buf[len] = '\0';
	*out = buf;
	*out_len = len;
	return 0;
}

static int split_tokens(char *buf, size_t len, bool nul_separated,
			struct token_list *tokens)
{
	size_t i = 0;

	while (i < len) {
		if (nul_separated) {
			while (i < len && buf[i] == '\0')
				i++;
			if (i == len)
				break;
			char *start = buf + i;

			while (i < len && buf[i] != '\0')
				i++;
			if (i < len)
				buf[i++] = '\0';
			if (token_add(tokens, start))
				return -1;
		} else {
			while (i < len && isspace((unsigned char)buf[i]))
				i++;
			if (i == len)
				break;
			char *start = buf + i;

			while (i < len && !isspace((unsigned char)buf[i]))
				i++;
			if (i < len)
				buf[i++] = '\0';
			if (token_add(tokens, start))
				return -1;
		}
	}
	return 0;
}

static int run_batch(char *const *prefix, int prefix_count, char *const *tokens,
		     size_t token_count)
{
	size_t argc = (size_t)prefix_count + token_count;
	char **args = malloc((argc + 1) * sizeof(*args));

	if (!args)
		return 1;

	for (int i = 0; i < prefix_count; i++)
		args[i] = prefix[i];
	for (size_t i = 0; i < token_count; i++)
		args[prefix_count + i] = tokens[i];
	args[argc] = NULL;

	pid_t pid = fork();

	if (pid < 0) {
		perror("xargs: fork");
		free(args);
		return 1;
	}
	if (pid == 0) {
		execvp(args[0], args);
		fprintf(stderr, "xargs: %s: %s\n", args[0], strerror(errno));
		_exit(127);
	}

	free(args);

	int status = 0;

	if (waitpid(pid, &status, 0) < 0) {
		perror("xargs: waitpid");
		return 1;
	}
	if (!WIFEXITED(status))
		return 125;

	int code = WEXITSTATUS(status);

	if (code == 255)
		return 124;
	if (code != 0)
		return 123;
	return 0;
}

int main(int argc, char *argv[])
{
	struct token_list tokens = { 0 };
	char *input = NULL;
	size_t input_len = 0;
	unsigned long max_args = 0;
	bool nul_separated = false;
	bool no_run_empty = false;
	int opt;

	static const struct option opts[] = {
		{ "help", no_argument, NULL, 1 },
		{ NULL, 0, NULL, 0 },
	};
	static const char optstring[] = "+0rn:";

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(help); exit(0); }
		if (opt == '0')
			nul_separated = true;
		if (opt == 'r')
			no_run_empty = true;
		if (opt == 'n') {
			if (parse_ulong_arg(optarg, &max_args, 1,
						1000000) != 0)
				return 1;
		}
	}

	if (read_all(STDIN_FILENO, &input, &input_len) != 0)
		return (warn("%s", "read"), 1);
	if (split_tokens(input, input_len, nul_separated, &tokens) != 0) {
		free(input);
		free(tokens.items);
		return (warnx("out of memory"), 1);
	}

	char *default_command[] = { "echo", NULL };
	char **prefix = &argv[optind];
	int prefix_count = (argc - optind);

	if (prefix_count == 0) {
		prefix = default_command;
		prefix_count = 1;
	}

	int ret = 0;

	if (tokens.len == 0) {
		if (!no_run_empty)
			ret = run_batch(prefix, prefix_count, NULL, 0);
	} else {
		size_t start = 0;

		while (start < tokens.len) {
			size_t count = max_args ? (size_t)max_args :
						  tokens.len - start;

			if (count > tokens.len - start)
				count = tokens.len - start;

			int r = run_batch(prefix, prefix_count,
					  &tokens.items[start], count);

			if (r == 124 || (r != 0 && ret == 0))
				ret = r;
			start += count;
			if (!max_args)
				break;
		}
	}

	free(tokens.items);
	free(input);
	return ret;
}
