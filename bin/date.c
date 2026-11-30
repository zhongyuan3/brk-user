#include <err.h>
#include <getopt.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <stdlib.h>
#include <ctype.h>

/*
 * Return the local timezone offset east of UTC in seconds.
 *
 * TZ supports UTC/GMT, ISO-style UTC+08:00, POSIX-style CST-8 and
 * numeric POSIX offsets such as EST5.  Named zoneinfo files are not
 * available in the rootfs, so unknown region names fall back to UTC.
 */
static int tz_parse_offset(const char **pp)
{
	const char *p = *pp;
	int hh = 0;
	int mm = 0;

	if (!isdigit((unsigned char)*p))
		return -1;

	while (isdigit((unsigned char)*p)) {
		hh = hh * 10 + (*p - '0');
		if (hh > 23)
			return -1;
		p++;
	}

	if (*p == ':') {
		p++;
		if (!isdigit((unsigned char)p[0]) ||
		    !isdigit((unsigned char)p[1]))
			return -1;
		mm = (p[0] - '0') * 10 + (p[1] - '0');
		if (mm > 59)
			return -1;
		p += 2;
	}

	*pp = p;
	return hh * 3600 + mm * 60;
}

static long brk_tz_offset(void)
{
	const char *tz = getenv("TZ");
	const char *p;
	int sign;
	int offset;

	if (!tz || !tz[0])
		return 0;

	if (!strcmp(tz, "UTC") || !strcmp(tz, "GMT") ||
	    !strcmp(tz, "Etc/UTC") || !strcmp(tz, "Etc/GMT"))
		return 0;

	/* An explicit leading sign is treated as an ISO-style offset. */
	p = tz;
	if (*p == '+' || *p == '-') {
		sign = *p == '+' ? 1 : -1;
		p++;
		offset = tz_parse_offset(&p);
		return offset < 0 ? 0 : sign * offset;
	}

	/* UTC+08:00 and GMT-5 are commonly used as ISO-style offsets. */
	if (!strncmp(p, "UTC", 3) || !strncmp(p, "GMT", 3)) {
		p += 3;
		if (!*p)
			return 0;
		if (*p != '+' && *p != '-')
			return 0;
		sign = *p == '+' ? 1 : -1;
		p++;
		offset = tz_parse_offset(&p);
		return offset < 0 ? 0 : sign * offset;
	}

	/* POSIX std offset: the numeric offset is positive west of UTC. */
	while (isalpha((unsigned char)*p))
		p++;
	if (p == tz)
		return 0;

	sign = 1;
	if (*p == '+') {
		p++;
	} else if (*p == '-') {
		sign = -1;
		p++;
	} else if (!isdigit((unsigned char)*p)) {
		return 0;
	}

	offset = tz_parse_offset(&p);
	if (offset < 0)
		return 0;
	return -(sign * offset);
}

static const char usage[] =
	"Usage: date [-u] [+FORMAT]\n"
	"Print the current date and time.\n"
	"\n"
	"  -u       use UTC instead of the TZ environment variable\n"
	"  +%s      print seconds since the epoch\n"
	"  --help   display this help and exit";

/* Howard Hinnant's civil_from_days. */
static void civil_from_days(long z, int *year, unsigned int *month,
			    unsigned int *day)
{
	z += 719468;
	long era = (z >= 0 ? z : z - 146096) / 146097;
	unsigned int doe = (unsigned int)(z - era * 146097);
	unsigned int yoe =
		(doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	int y = (int)yoe + (int)era * 400;
	unsigned int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	unsigned int mp = (5 * doy + 2) / 153;
	unsigned int d = doy - (153 * mp + 2) / 5 + 1;
	unsigned int m = mp < 10 ? mp + 3 : mp - 9;

	*year = y + (m <= 2);
	*month = m;
	*day = d;
}

int main(int argc, char *argv[])
{
	static const struct option opts[] = {
		{ "help", no_argument, NULL, 1 },
		{ NULL, 0, NULL, 0 },
	};
	struct timeval tv;
	bool epoch = false;
	bool utc = false;
	int opt;

	while ((opt = getopt_long(argc, argv, "+u", opts, NULL)) != -1) {
		if (opt == '?')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		utc = true;
	}

	if (argc - optind > 1)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	if (optind < argc) {
		if (argv[optind][0] != '+') {
			{ fprintf(stderr, "%s\n", usage); exit(2); }
		}
		if (!strcmp(argv[optind], "+%s"))
			epoch = true;
		else {
			warnx("unsupported format '%s'", argv[optind]);
			return 1;
		}
	}

	if (gettimeofday(&tv, NULL) != 0)
		return (warn("%s", "gettimeofday failed"), 1);

	if (epoch) {
		printf("%ld\n", tv.tv_sec);
		return 0;
	}

	long offset = utc ? 0 : brk_tz_offset();
	long local = tv.tv_sec + offset;
	long days = local / 86400;
	long rem = local % 86400;

	if (rem < 0) {
		rem += 86400;
		days--;
	}

	int year;
	unsigned int month, day;
	civil_from_days(days, &year, &month, &day);

	printf("%04d-%02u-%02u %02ld:%02ld:%02ld", year, month, day, rem / 3600,
	       (rem % 3600) / 60, rem % 60);
	if (offset == 0) {
		puts(" UTC");
	} else {
		long abs = offset < 0 ? -offset : offset;

		printf(" UTC%c%02ld:%02ld\n", offset < 0 ? '-' : '+',
		       abs / 3600, (abs % 3600) / 60);
	}

	return 0;
}
