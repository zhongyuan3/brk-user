#include "../harness.h"
#include "../util.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define SHM_SIZE 8192

static void shm_name(char *buf, size_t size, const char *suffix)
{
	snprintf(buf, size, "/brk_ipc_%d_%s", (int)getpid(), suffix);
}

static int map_shared(int fd, size_t size, void **addr)
{
	void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

	if (p == MAP_FAILED)
		return -1;
	*addr = p;
	return 0;
}

static int case_shm_basic(struct test_ctx *ctx)
{
	char name[128];
	unsigned char *p;
	int fd;
	int err = 0;

	(void)ctx;
	shm_name(name, sizeof(name), "basic");
	shm_unlink(name);

	fd = shm_open(name, O_CREAT | O_EXCL | O_RDWR, 0600);
	if (fd < 0)
		return test_fail_msg("ipc: shm_open create: %d", errno);

	if (ftruncate(fd, SHM_SIZE) != 0) {
		err = errno;
		close(fd);
		shm_unlink(name);
		return test_fail_msg("ipc: shm ftruncate: %d", err);
	}

	if (map_shared(fd, SHM_SIZE, (void **)&p) != 0) {
		err = errno;
		close(fd);
		shm_unlink(name);
		return test_fail_msg("ipc: shm mmap: %d", err);
	}

	for (int i = 0; i < SHM_SIZE; i++)
		p[i] = (unsigned char)(i * 37 + 11);

	if (msync(p, SHM_SIZE, MS_SYNC) != 0) {
		err = errno;
		munmap(p, SHM_SIZE);
		close(fd);
		shm_unlink(name);
		return test_fail_msg("ipc: shm msync: %d", err);
	}

	munmap(p, SHM_SIZE);
	close(fd);

	fd = shm_open(name, O_RDWR, 0);
	if (fd < 0) {
		err = errno;
		shm_unlink(name);
		return test_fail_msg("ipc: shm_open reopen: %d", err);
	}
	if (map_shared(fd, SHM_SIZE, (void **)&p) != 0) {
		err = errno;
		close(fd);
		shm_unlink(name);
		return test_fail_msg("ipc: shm remap: %d", err);
	}

	for (int i = 0; i < SHM_SIZE; i++) {
		if (p[i] != (unsigned char)(i * 37 + 11)) {
			munmap(p, SHM_SIZE);
			close(fd);
			shm_unlink(name);
			return test_fail_msg("ipc: shm data mismatch at %d",
					     i);
		}
	}

	munmap(p, SHM_SIZE);
	close(fd);
	shm_unlink(name);
	return 0;
}

static int case_shm_fork(struct test_ctx *ctx)
{
	char name[128];
	char *p;
	pid_t pid;
	int status;
	int fd;

	(void)ctx;
	shm_name(name, sizeof(name), "fork");
	shm_unlink(name);

	fd = shm_open(name, O_CREAT | O_EXCL | O_RDWR, 0600);
	if (fd < 0)
		return test_fail_msg("ipc: fork shm_open: %d", errno);
	if (ftruncate(fd, SHM_SIZE) != 0) {
		int err = errno;

		close(fd);
		shm_unlink(name);
		return test_fail_msg("ipc: fork ftruncate: %d", err);
	}
	if (map_shared(fd, SHM_SIZE, (void **)&p) != 0) {
		int err = errno;

		close(fd);
		shm_unlink(name);
		return test_fail_msg("ipc: fork mmap: %d", err);
	}

	memset(p, 0, SHM_SIZE);
	strcpy(p, "parent");

	pid = fork();
	if (pid < 0) {
		int err = errno;

		munmap(p, SHM_SIZE);
		close(fd);
		shm_unlink(name);
		return test_fail_msg("ipc: shm fork: %d", err);
	}
	if (pid == 0) {
		int cfd = shm_open(name, O_RDWR, 0);
		char *q;

		if (cfd < 0)
			_exit(10);
		if (map_shared(cfd, SHM_SIZE, (void **)&q) != 0)
			_exit(11);
		if (strcmp(q, "parent") != 0)
			_exit(12);
		strcpy(q, "child");
		munmap(q, SHM_SIZE);
		close(cfd);
		_exit(0);
	}

	if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) ||
	    WEXITSTATUS(status) != 0) {
		munmap(p, SHM_SIZE);
		close(fd);
		shm_unlink(name);
		return test_fail_msg("ipc: shm child failed: 0x%x", status);
	}

	if (strcmp(p, "child") != 0) {
		munmap(p, SHM_SIZE);
		close(fd);
		shm_unlink(name);
		return test_fail_msg("ipc: parent did not see child write");
	}

	munmap(p, SHM_SIZE);
	close(fd);
	shm_unlink(name);
	return 0;
}

static int case_shm_unlink(struct test_ctx *ctx)
{
	char name[128];
	char *p;
	int fd;

	(void)ctx;
	shm_name(name, sizeof(name), "unlink");
	shm_unlink(name);

	fd = shm_open(name, O_CREAT | O_EXCL | O_RDWR, 0600);
	if (fd < 0)
		return test_fail_msg("ipc: unlink shm_open: %d", errno);
	if (ftruncate(fd, SHM_SIZE) != 0 || map_shared(fd, SHM_SIZE,
						       (void **)&p) != 0) {
		int err = errno;

		close(fd);
		shm_unlink(name);
		return test_fail_msg("ipc: unlink setup: %d", err);
	}

	strcpy(p, "still-here");
	if (shm_unlink(name) != 0) {
		int err = errno;

		munmap(p, SHM_SIZE);
		close(fd);
		return test_fail_msg("ipc: shm_unlink: %d", err);
	}

	if (shm_open(name, O_RDWR, 0) >= 0) {
		munmap(p, SHM_SIZE);
		close(fd);
		return test_fail_msg("ipc: shm name survived unlink");
	}
	if (errno != ENOENT) {
		int err = errno;

		munmap(p, SHM_SIZE);
		close(fd);
		return test_fail_msg("ipc: unexpected unlink errno: %d", err);
	}
	if (strcmp(p, "still-here") != 0) {
		munmap(p, SHM_SIZE);
		close(fd);
		return test_fail_msg("ipc: mapping lost after unlink");
	}

	munmap(p, SHM_SIZE);
	close(fd);
	return 0;
}

static int case_shm_excl(struct test_ctx *ctx)
{
	char name[128];
	int fd;
	int fd2;

	(void)ctx;
	shm_name(name, sizeof(name), "excl");
	shm_unlink(name);

	fd = shm_open(name, O_CREAT | O_EXCL | O_RDWR, 0600);
	if (fd < 0)
		return test_fail_msg("ipc: excl create: %d", errno);

	fd2 = shm_open(name, O_CREAT | O_EXCL | O_RDWR, 0600);
	if (fd2 >= 0) {
		close(fd2);
		close(fd);
		shm_unlink(name);
		return test_fail_msg("ipc: O_EXCL did not fail");
	}
	if (errno != EEXIST) {
		int err = errno;

		close(fd);
		shm_unlink(name);
		return test_fail_msg("ipc: O_EXCL errno: %d", err);
	}

	close(fd);
	shm_unlink(name);
	return 0;
}

static int case_shm_invalid(struct test_ctx *ctx)
{
	(void)ctx;

	if (shm_open("no-leading-slash", O_RDWR, 0) >= 0)
		return test_fail_msg("ipc: invalid name accepted");
	if (errno != EINVAL)
		return test_fail_msg("ipc: invalid name errno: %d", errno);

	if (shm_open("/bad/name", O_RDWR, 0) >= 0)
		return test_fail_msg("ipc: slash name accepted");
	if (errno != EINVAL)
		return test_fail_msg("ipc: slash name errno: %d", errno);

	if (shm_unlink("no-leading-slash") >= 0)
		return test_fail_msg("ipc: invalid unlink accepted");
	if (errno != EINVAL)
		return test_fail_msg("ipc: invalid unlink errno: %d", errno);

	return 0;
}

static const struct test_case ipc_cases[] = {
	{ "shm_basic", case_shm_basic, TEST_OWN_PGRP, 10000 },
	{ "shm_fork", case_shm_fork, TEST_OWN_PGRP, 10000 },
	{ "shm_unlink", case_shm_unlink, TEST_OWN_PGRP, 10000 },
	{ "shm_excl", case_shm_excl, TEST_OWN_PGRP, 10000 },
	{ "shm_invalid", case_shm_invalid, TEST_OWN_PGRP, 10000 },
};

const struct test_suite brktest_ipc_suite = {
	.name = "ipc",
	.description = "POSIX shared memory",
	.cases = ipc_cases,
	.nr_cases = sizeof(ipc_cases) / sizeof(ipc_cases[0]),
};
