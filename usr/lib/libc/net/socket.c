#include <sys/socket.h>
#include <syscall.h>

int socket(int domain, int type, int protocol)
{
	return syscall(SYS_CREATE_SOCK, domain, type, protocol);
}

int bind(int fd, const struct sockaddr *addr, socklen_t addrlen)
{
	return syscall(SYS_BIND, fd, addr, addrlen);
}

int connect(int fd, const struct sockaddr *addr, socklen_t addrlen)
{
	return syscall(SYS_CONNECT, fd, addr, addrlen);
}

int listen(int fd, int backlog)
{
	return syscall(SYS_LISTEN, fd, backlog);
}

int accept(int fd, struct sockaddr *addr, socklen_t *addrlen)
{
	return accept4(fd, addr, addrlen, 0);
}

int accept4(int fd, struct sockaddr *addr, socklen_t *addrlen, int flags)
{
	return syscall(SYS_ACCEPT, fd, addr, addrlen, flags);
}

ssize_t sendto(int fd, const void *buf, size_t len, int flags,
	       const struct sockaddr *addr, socklen_t addrlen)
{
	return syscall(SYS_SEND_SOCK, fd, buf, len, flags, addr, addrlen);
}

ssize_t recvfrom(int fd, void *buf, size_t len, int flags,
		 struct sockaddr *addr, socklen_t *addrlen)
{
	return syscall(SYS_RECV_SOCK, fd, buf, len, flags, addr, addrlen);
}

ssize_t send(int fd, const void *buf, size_t len, int flags)
{
	return sendto(fd, buf, len, flags, NULL, 0);
}

ssize_t recv(int fd, void *buf, size_t len, int flags)
{
	return recvfrom(fd, buf, len, flags, NULL, NULL);
}

int shutdown(int fd, int how)
{
	return syscall(SYS_SHUTDOWN, fd, how);
}

int getsockname(int fd, struct sockaddr *addr, socklen_t *addrlen)
{
	return syscall(SYS_GET_SOCKADDR, fd, addr, addrlen);
}

int getpeername(int fd, struct sockaddr *addr, socklen_t *addrlen)
{
	return syscall(SYS_GET_PEERADDR, fd, addr, addrlen);
}

int setsockopt(int fd, int level, int optname, const void *optval,
	       socklen_t optlen)
{
	return syscall(SYS_SET_SOCKOPT, fd, level, optname, optval, optlen);
}

int getsockopt(int fd, int level, int optname, void *optval, socklen_t *optlen)
{
	return syscall(SYS_GET_SOCKOPT, fd, level, optname, optval, optlen);
}
