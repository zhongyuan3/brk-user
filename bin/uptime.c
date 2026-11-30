#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char help[] = "Usage: uptime\n"
			   "Show how long the system has been running.";

int main(int argc, char *argv[])
{
	char buf[128];
	FILE *f;
	char *end;
	unsigned long seconds;

	if (argc > 1 && !strcmp(argv[1], "--help"))
		{ puts(help); exit(0); }
	if (argc != 1)
		{ fprintf(stderr, "%s\n", help); exit(2); }

	f = fopen("/proc/uptime", "r");
	if (!f)
		return (warn("%s", "/proc/uptime"), 1);
	if (!fgets(buf, sizeof(buf), f)) {
		fclose(f);
		return (warnx("/proc/uptime is empty"), 1);
	}
	fclose(f);

	seconds = strtoul(buf, &end, 10);
	if (end == buf)
		return (warnx("cannot parse /proc/uptime"), 1);

	unsigned long days = seconds / 86400;
	unsigned long rem = seconds % 86400;
	unsigned long hours = rem / 3600;
	unsigned long minutes = (rem % 3600) / 60;
	unsigned long secs = rem % 60;

	printf("up %lu day%s, %02lu:%02lu:%02lu\n", days, days == 1 ? "" : "s",
	       hours, minutes, secs);
	return 0;
}
