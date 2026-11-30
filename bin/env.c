#include <getopt.h>
#include <err.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char usage[] =
	"Usage: env [-i] [-u NAME]... [NAME=VALUE]... [COMMAND [ARG]...]\n"
	"Run COMMAND with a modified environment, or print the environment.\n"
	"\n"
	"Options:\n"
	"  -i       start with an empty environment\n"
	"  -u NAME  remove NAME from the environment\n"
	"  --help   display this help and exit";

static const struct option opts[] = {
	{ "ignore-environment", no_argument, NULL, 'i' },
	{ "unset", required_argument, NULL, 'u' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+iu:";

static int set_assignment(const char *assignment)
{
	const char *eq = strchr(assignment, '=');
	char name[256];
	size_t len;

	if (!eq)
		return -1;
	len = (size_t)(eq - assignment);
	if (len == 0 || len >= sizeof(name))
		return -1;
	memcpy(name, assignment, len);
	name[len] = '\0';

	return setenv(name, eq + 1, 1);
}

int main(int argc, char *argv[])
{
	bool ignore_env = false;
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'i')
			ignore_env = true;
		if (opt == 'u' && unsetenv(optarg) != 0)
			return (warn("%s", "unsetenv"), 1);
	}

	if (ignore_env)
		(void)clearenv();

	int i = optind;

	while (i < argc && strchr(argv[i], '=')) {
		if (set_assignment(argv[i]) != 0)
			return (warnx(
				"invalid environment assignment: %s", argv[i]), 1);
		i++;
	}

	if (i >= argc) {
		if (environ) {
			for (int j = 0; environ[j]; j++)
				printf("%s\n", environ[j]);
		}
		return 0;
	}

	execvp(argv[i], &argv[i]);
	int saved_errno = errno;

	warn("%s", argv[i]);
	return saved_errno == ENOENT ? 127 : 126;
}
