#include <fcntl.h>
#include <mqueue.h>
#include <stdarg.h>
#include <stddef.h>
#include <syscall.h>
#include <unistd.h>

mqd_t mq_open(const char *name, int oflag, ...)
{
	va_list ap;
	mode_t mode = 0;
	struct mq_attr *attr = NULL;

	if (oflag & O_CREAT) {
		va_start(ap, oflag);
		mode = (mode_t)va_arg(ap, int);
		attr = va_arg(ap, struct mq_attr *);
		va_end(ap);
	}

	return (mqd_t)syscall(SYS_MQ_OPEN, name, oflag, mode, attr);
}

int mq_close(mqd_t mqdes)
{
	return close(mqdes);
}

int mq_unlink(const char *name)
{
	return (int)syscall(SYS_MQ_UNLINK, name);
}

int mq_getattr(mqd_t mqdes, struct mq_attr *attr)
{
	return (int)syscall(SYS_MQ_GETATTR, mqdes, attr);
}

int mq_setattr(mqd_t mqdes, const struct mq_attr *newattr,
	       struct mq_attr *oldattr)
{
	return (int)syscall(SYS_MQ_SETATTR, mqdes, newattr, oldattr);
}

int mq_send(mqd_t mqdes, const char *msg_ptr, size_t msg_len,
	    unsigned int msg_prio)
{
	return (int)syscall(SYS_MQ_SEND, mqdes, msg_ptr, msg_len, msg_prio,
			    NULL);
}

int mq_timedsend(mqd_t mqdes, const char *msg_ptr, size_t msg_len,
		 unsigned int msg_prio, const struct timespec *abs_timeout)
{
	return (int)syscall(SYS_MQ_SEND, mqdes, msg_ptr, msg_len, msg_prio,
			    abs_timeout);
}

ssize_t mq_receive(mqd_t mqdes, char *msg_ptr, size_t msg_len,
		   unsigned int *msg_prio)
{
	return (ssize_t)syscall(SYS_MQ_RECEIVE, mqdes, msg_ptr, msg_len,
				msg_prio, NULL);
}

ssize_t mq_timedreceive(mqd_t mqdes, char *msg_ptr, size_t msg_len,
			unsigned int *msg_prio,
			const struct timespec *abs_timeout)
{
	return (ssize_t)syscall(SYS_MQ_RECEIVE, mqdes, msg_ptr, msg_len,
				msg_prio, abs_timeout);
}
