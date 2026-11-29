#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define SHM_DIR "/run/shm"

static int shm_path(const char *name, char *path, size_t size)
{
	size_t len;
	int n;

	if (!name || name[0] != '/' || name[1] == '\0' ||
	    strchr(name + 1, '/')) {
		errno = EINVAL;
		return -1;
	}

	len = strlen(name);
	if (len + sizeof(SHM_DIR) > size) {
		errno = ENAMETOOLONG;
		return -1;
	}

	n = snprintf(path, size, "%s%s", SHM_DIR, name);
	if (n < 0 || (size_t)n >= size) {
		errno = ENAMETOOLONG;
		return -1;
	}
	return 0;
}

int shm_open(const char *name, int oflag, mode_t mode)
{
	char path[PATH_MAX];

	if (shm_path(name, path, sizeof(path)) < 0)
		return -1;

	return open(path, oflag | O_NOFOLLOW, mode);
}

int shm_unlink(const char *name)
{
	char path[PATH_MAX];

	if (shm_path(name, path, sizeof(path)) < 0)
		return -1;

	return unlink(path);
}
