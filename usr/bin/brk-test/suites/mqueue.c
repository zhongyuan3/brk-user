#include "../harness.h"
#include "../util.h"

#include <errno.h>
#include <fcntl.h>
#include <mqueue.h>

#ifndef MQ_PRIO_MAX
#define MQ_PRIO_MAX 32768
#endif
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MQ_MAXMSG 4
#define MQ_MSGSIZE 64

static void mq_name(char *buf, size_t size, const char *suffix)
{
	snprintf(buf, size, "/brk_mq_%d_%s", (int)getpid(), suffix);
}

static int mq_create(const char *name, int oflag, struct mq_attr *attr)
{
	return mq_open(name, oflag | O_CREAT, 0600, attr);
}

static int case_open_getattr(struct test_ctx *ctx)
{
	char name[128];
	struct mq_attr attr = {
		.mq_maxmsg = MQ_MAXMSG,
		.mq_msgsize = MQ_MSGSIZE,
	};
	struct mq_attr got;
	mqd_t mq;

	(void)ctx;
	mq_name(name, sizeof(name), "attr");
	mq_unlink(name);

	mq = mq_create(name, O_RDWR, &attr);
	if (mq < 0)
		return test_fail_msg("mqueue: create: %d", errno);
	if (mq_getattr(mq, &got) != 0) {
		int err = errno;

		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: getattr: %d", err);
	}
	if (got.mq_maxmsg != MQ_MAXMSG || got.mq_msgsize != MQ_MSGSIZE ||
	    got.mq_curmsgs != 0 || got.mq_flags != 0) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: unexpected attrs");
	}

	mq_close(mq);
	mq_unlink(name);
	return 0;
}

static int case_send_receive(struct test_ctx *ctx)
{
	char name[128];
	char out[MQ_MSGSIZE];
	char in[MQ_MSGSIZE];
	unsigned int prio = 0;
	struct mq_attr attr = {
		.mq_maxmsg = MQ_MAXMSG,
		.mq_msgsize = MQ_MSGSIZE,
	};
	mqd_t mq;
	ssize_t n;

	(void)ctx;
	mq_name(name, sizeof(name), "basic");
	mq_unlink(name);

	mq = mq_create(name, O_RDWR, &attr);
	if (mq < 0)
		return test_fail_msg("mqueue: create: %d", errno);

	memset(out, 0, sizeof(out));
	strcpy(out, "hello mqueue");
	if (mq_send(mq, out, strlen(out) + 1, 7) != 0) {
		int err = errno;

		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: send: %d", err);
	}

	memset(in, 0, sizeof(in));
	n = mq_receive(mq, in, sizeof(in), &prio);
	if (n < 0) {
		int err = errno;

		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: receive: %d", err);
	}
	if (n != (ssize_t)strlen(out) + 1 || strcmp(in, out) || prio != 7) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: bad receive result");
	}

	mq_close(mq);
	mq_unlink(name);
	return 0;
}

static int case_priority(struct test_ctx *ctx)
{
	char name[128];
	char buf[MQ_MSGSIZE];
	unsigned int prio;
	struct mq_attr attr = {
		.mq_maxmsg = MQ_MAXMSG,
		.mq_msgsize = MQ_MSGSIZE,
	};
	mqd_t mq;

	(void)ctx;
	mq_name(name, sizeof(name), "prio");
	mq_unlink(name);
	mq = mq_create(name, O_RDWR, &attr);
	if (mq < 0)
		return test_fail_msg("mqueue: create: %d", errno);

	if (mq_send(mq, "low-1", 6, 1) ||
	    mq_send(mq, "high", 5, 9) ||
	    mq_send(mq, "low-2", 6, 1)) {
		int err = errno;

		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: send prio: %d", err);
	}

	if (mq_receive(mq, buf, sizeof(buf), &prio) < 0 || prio != 9 ||
	    strcmp(buf, "high")) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: wrong high-priority order");
	}
	if (mq_receive(mq, buf, sizeof(buf), &prio) < 0 || prio != 1 ||
	    strcmp(buf, "low-1")) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: wrong FIFO order");
	}
	if (mq_receive(mq, buf, sizeof(buf), &prio) < 0 || prio != 1 ||
	    strcmp(buf, "low-2")) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: wrong second FIFO order");
	}

	mq_close(mq);
	mq_unlink(name);
	return 0;
}

static int case_nonblock(struct test_ctx *ctx)
{
	char name[128];
	char buf[MQ_MSGSIZE];
	struct mq_attr attr = {
		.mq_maxmsg = 1,
		.mq_msgsize = MQ_MSGSIZE,
	};
	mqd_t mq;

	(void)ctx;
	mq_name(name, sizeof(name), "nonblock");
	mq_unlink(name);
	mq = mq_create(name, O_RDWR | O_NONBLOCK, &attr);
	if (mq < 0)
		return test_fail_msg("mqueue: create: %d", errno);

	if (mq_send(mq, "x", 2, 0) != 0) {
		int err = errno;

		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: first send: %d", err);
	}
	if (mq_send(mq, "y", 2, 0) >= 0 || errno != EAGAIN) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: full queue did not EAGAIN");
	}
	if (mq_receive(mq, buf, sizeof(buf), NULL) < 0 ||
	    strcmp(buf, "x")) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: receive failed");
	}
	if (mq_receive(mq, buf, sizeof(buf), NULL) >= 0 || errno != EAGAIN) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: empty queue did not EAGAIN");
	}

	mq_close(mq);
	mq_unlink(name);
	return 0;
}

static void mq_deadline(struct timespec *ts, long ms)
{
	clock_gettime(CLOCK_REALTIME, ts);
	ts->tv_nsec += ms * 1000000L;
	while (ts->tv_nsec >= 1000000000L) {
		ts->tv_sec++;
		ts->tv_nsec -= 1000000000L;
	}
}

static int case_timed(struct test_ctx *ctx)
{
	char name[128];
	char buf[MQ_MSGSIZE];
	struct timespec ts;
	struct mq_attr attr = {
		.mq_maxmsg = 1,
		.mq_msgsize = MQ_MSGSIZE,
	};
	mqd_t mq;

	(void)ctx;
	mq_name(name, sizeof(name), "timed");
	mq_unlink(name);
	mq = mq_create(name, O_RDWR, &attr);
	if (mq < 0)
		return test_fail_msg("mqueue: create: %d", errno);

	mq_deadline(&ts, 30);
	if (mq_timedreceive(mq, buf, sizeof(buf), NULL, &ts) >= 0 ||
	    errno != ETIMEDOUT) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: timed receive did not timeout");
	}

	if (mq_send(mq, "x", 2, 0) != 0) {
		int err = errno;

		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: send: %d", err);
	}
	mq_deadline(&ts, 30);
	if (mq_timedsend(mq, "y", 2, 0, &ts) >= 0 ||
	    errno != ETIMEDOUT) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: timed send did not timeout");
	}

	mq_close(mq);
	mq_unlink(name);
	return 0;
}

static int case_unlink(struct test_ctx *ctx)
{
	char name[128];
	char buf[MQ_MSGSIZE];
	struct mq_attr attr = {
		.mq_maxmsg = MQ_MAXMSG,
		.mq_msgsize = MQ_MSGSIZE,
	};
	mqd_t mq;

	(void)ctx;
	mq_name(name, sizeof(name), "unlink");
	mq_unlink(name);
	mq = mq_create(name, O_RDWR, &attr);
	if (mq < 0)
		return test_fail_msg("mqueue: create: %d", errno);
	if (mq_unlink(name) != 0) {
		int err = errno;

		mq_close(mq);
		return test_fail_msg("mqueue: unlink: %d", err);
	}
	if (mq_open(name, O_RDWR) >= 0 || errno != ENOENT) {
		mq_close(mq);
		return test_fail_msg("mqueue: unlinked name reopened");
	}
	if (mq_send(mq, "still", 6, 0) != 0 ||
	    mq_receive(mq, buf, sizeof(buf), NULL) < 0 ||
	    strcmp(buf, "still")) {
		mq_close(mq);
		return test_fail_msg("mqueue: open fd unusable after unlink");
	}

	mq_close(mq);
	return 0;
}

static int case_poll(struct test_ctx *ctx)
{
	char name[128];
	struct pollfd pfd;
	struct mq_attr attr = {
		.mq_maxmsg = 1,
		.mq_msgsize = MQ_MSGSIZE,
	};
	mqd_t mq;

	(void)ctx;
	mq_name(name, sizeof(name), "poll");
	mq_unlink(name);
	mq = mq_create(name, O_RDWR, &attr);
	if (mq < 0)
		return test_fail_msg("mqueue: create: %d", errno);

	pfd.fd = mq;
	pfd.events = POLLIN;
	pfd.revents = 0;
	if (poll(&pfd, 1, 0) != 0 || pfd.revents) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: empty queue poll readable");
	}
	if (mq_send(mq, "x", 2, 0) != 0) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: send failed");
	}
	if (poll(&pfd, 1, 0) != 1 || !(pfd.revents & POLLIN)) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: queue not poll-readable");
	}

	mq_close(mq);
	mq_unlink(name);
	return 0;
}

static int case_invalid(struct test_ctx *ctx)
{
	char name[128];
	char buf[MQ_MSGSIZE];
	struct mq_attr attr = {
		.mq_maxmsg = 1,
		.mq_msgsize = 8,
	};
	mqd_t mq;

	(void)ctx;
	if (mq_open("bad/name", O_RDWR) >= 0 || errno != EINVAL)
		return test_fail_msg("mqueue: invalid name accepted");

	mq_name(name, sizeof(name), "invalid");
	mq_unlink(name);
	mq = mq_create(name, O_RDWR, &attr);
	if (mq < 0)
		return test_fail_msg("mqueue: create: %d", errno);
	if (mq_send(mq, "123456789", 10, 0) >= 0 || errno != EMSGSIZE) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: oversized message accepted");
	}
	if (mq_send(mq, "x", 2, MQ_PRIO_MAX) >= 0 || errno != EINVAL) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: invalid priority accepted");
	}
	if (mq_receive(mq, buf, attr.mq_msgsize - 1, NULL) >= 0 ||
	    errno != EMSGSIZE) {
		mq_close(mq);
		mq_unlink(name);
		return test_fail_msg("mqueue: short receive buffer accepted");
	}

	mq_close(mq);
	mq_unlink(name);
	return 0;
}

static const struct test_case mqueue_cases[] = {
	{ "open_getattr", case_open_getattr, TEST_OWN_PGRP, 10000 },
	{ "send_receive", case_send_receive, TEST_OWN_PGRP, 10000 },
	{ "priority", case_priority, TEST_OWN_PGRP, 10000 },
	{ "nonblock", case_nonblock, TEST_OWN_PGRP, 10000 },
	{ "timed", case_timed, TEST_OWN_PGRP, 10000 },
	{ "unlink", case_unlink, TEST_OWN_PGRP, 10000 },
	{ "poll", case_poll, TEST_OWN_PGRP, 10000 },
	{ "invalid", case_invalid, TEST_OWN_PGRP, 10000 },
};

const struct test_suite brktest_mqueue_suite = {
	.name = "mqueue",
	.description = "POSIX message queues",
	.cases = mqueue_cases,
	.nr_cases = sizeof(mqueue_cases) / sizeof(mqueue_cases[0]),
};
