#include <brk/limits.h>
#include <errno.h>
#include <grp.h>
#include <getopt.h>
#include <err.h>
#include <pwd.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdbool.h>
#include <stdlib.h>
#include <sys/types.h>

static const char usage[] = "Usage: groups [USER...]\n"
			    "Print the groups a user is in.\n"
			    "\n"
			    "Options:\n"
			    "  --help   display this help and exit";

static const struct option opts[] = {
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+";

static void print_group(gid_t gid)
{
	struct group *gr = getgrgid(gid);

	if (gr)
		fputs(gr->gr_name, stdout);
	else
		printf("%u", (unsigned int)gid);
}

static int print_current_groups(void)
{
	gid_t groups[NGROUPS_MAX];
	int n = getgroups(NGROUPS_MAX, groups);
	gid_t egid = getegid();
	bool first = true;

	print_group(egid);
	first = false;

	if (n < 0)
		return -1;
	for (int i = 0; i < n; i++) {
		if (groups[i] == egid)
			continue;
		if (!first)
			putchar(' ');
		print_group(groups[i]);
		first = false;
	}
	putchar('\n');
	return 0;
}

static int print_user_groups(const char *user)
{
	gid_t groups[NGROUPS_MAX];
	struct passwd *pw = getpwnam(user);
	int n = NGROUPS_MAX;

	if (!pw)
		return -1;
	if (getgrouplist(user, pw->pw_gid, groups, &n) < 0) {
		errno = EINVAL;
		return -1;
	}

	printf("%s :", user);
	for (int i = 0; i < n; i++) {
		putchar(' ');
		print_group(groups[i]);
	}
	putchar('\n');
	return 0;
}

int main(int argc, char *argv[])
{
	int opt;
	int ret = 0;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
	}

	if ((argc - optind) == 0) {
		if (print_current_groups() != 0)
			return (warn("%s", "groups"), 1);
		return 0;
	}

	for (int i = 0; i < (argc - optind); i++) {
		const char *user = argv[optind + i];

		if (print_user_groups(user) != 0) {
			warnx("%s: %s", user, strerror(errno));
			ret = 1;
		}
	}
	return ret;
}
