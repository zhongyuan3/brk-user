#include <libcmdfw.h>

#include <time.h>

/*
 * Compatibility helper for commands written against the old BRK libc.
 * Return the local offset east of UTC in seconds.  musl derives it from
 * the TZ environment variable through localtime_r().
 */
long brk_tz_offset(void)
{
	time_t now = time(NULL);
	struct tm tm;

	if (!localtime_r(&now, &tm))
		return 0;
	return tm.tm_gmtoff;
}
