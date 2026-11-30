#include <arpa/inet.h>
#include <errno.h>
#include <getopt.h>
#include <err.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <stdint.h>
#include <sys/types.h>
#include <limits.h>

static int parse_ulong_arg(const char *s, unsigned long *out,
			   unsigned long min, unsigned long max)
{
	char *end;
	unsigned long n;

	if (!s || !s[0]) {
		warnx("invalid number");
		return -1;
	}

	n = strtoul(s, &end, 10);
	if (*end != '\0') {
		warnx("invalid number '%s'", s);
		return -1;
	}
	if (n < min || n > max) {
		warnx("number out of range: '%s'", s);
		return -1;
	}

	*out = n;
	return 0;
}

static const char usage[] =
	"Usage: nc [-u] [-l] [-p PORT] [HOST] [PORT]\n"
	"Connect to HOST:PORT, or listen with -l.\n"
	"\n"
	"Options:\n"
	"  -u       use UDP\n"
	"  -l       listen for one connection/datagram\n"
	"  -p PORT  local/listen port\n"
	"  --help   display this help and exit\n"
	"\n"
	"UDP mode sends/receives one datagram; the listener echoes it back.";

static const struct option opts[] = {
	{ "udp", no_argument, NULL, 'u' },
	{ "listen", no_argument, NULL, 'l' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+ulp:";

static int write_all(int fd, const char *buf, size_t len)
{
	while (len) {
		ssize_t n = write(fd, buf, len);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			return -1;
		buf += n;
		len -= (size_t)n;
	}
	return 0;
}

static int tcp_relay(int fd)
{
	struct pollfd fds[2] = {
		{ .fd = STDIN_FILENO, .events = POLLIN },
		{ .fd = fd, .events = POLLIN },
	};
	bool stdin_open = true;

	for (;;) {
		int ret = poll(fds, 2, -1);

		if (ret < 0) {
			if (errno == EINTR)
				continue;
			return (warn("%s", "poll failed"), 1);
		}

		if (stdin_open && (fds[0].revents & (POLLIN | POLLHUP))) {
			char buf[1024];
			ssize_t n = read(STDIN_FILENO, buf, sizeof(buf));

			if (n < 0) {
				if (errno == EINTR)
					continue;
				return (warn("%s", "read stdin failed"), 1);
			}
			if (n == 0) {
				stdin_open = false;
				fds[0].fd = -1;
				shutdown(fd, SHUT_WR);
			} else if (write_all(fd, buf, (size_t)n) != 0) {
				if (errno == EPIPE || errno == ECONNRESET)
					break;
				return (warn("write socket failed"), 1);
			}
		}

		if (fds[1].revents & (POLLIN | POLLHUP | POLLERR)) {
			char buf[1024];
			ssize_t n = recv(fd, buf, sizeof(buf), 0);

			if (n < 0) {
				if (errno == EINTR)
					continue;
				if (errno == ECONNRESET || errno == EPIPE)
					break;
				return (warn("%s", "recv failed"), 1);
			}
			if (n == 0)
				break;
			if (write_all(STDOUT_FILENO, buf, (size_t)n) != 0)
				return (warn("write stdout failed"), 1);
		}
	}
	return 0;
}

static int tcp_client(struct in_addr addr, unsigned int port)
{
	struct sockaddr_in sa = {
		.sin_family = AF_INET,
		.sin_port = htons((uint16_t)port),
		.sin_addr = addr,
	};
	int fd = socket(AF_INET, SOCK_STREAM, 0);

	if (fd < 0)
		return (warn("%s", "socket failed"), 1);
	if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
		int err = errno;

		close(fd);
		errno = err;
		return (warn("%s", "connect failed"), 1);
	}
	int ret = tcp_relay(fd);

	close(fd);
	return ret;
}

static int tcp_server(unsigned int port)
{
	struct sockaddr_in sa = {
		.sin_family = AF_INET,
		.sin_port = htons((uint16_t)port),
		.sin_addr.s_addr = INADDR_ANY,
	};
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	int one = 1;

	if (fd < 0)
		return (warn("%s", "socket failed"), 1);
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
		int err = errno;

		close(fd);
		errno = err;
		return (warn("%s", "bind failed"), 1);
	}
	if (listen(fd, 1) != 0) {
		int err = errno;

		close(fd);
		errno = err;
		return (warn("%s", "listen failed"), 1);
	}

	fprintf(stderr, "nc: listening on port %u\n", port);
	fflush(stderr);

	int cfd = accept(fd, NULL, NULL);

	if (cfd < 0) {
		int err = errno;

		close(fd);
		errno = err;
		return (warn("%s", "accept failed"), 1);
	}
	close(fd);

	int ret = tcp_relay(cfd);

	close(cfd);
	return ret;
}

static int udp_client(struct in_addr addr, unsigned int port)
{
	struct sockaddr_in sa = {
		.sin_family = AF_INET,
		.sin_port = htons((uint16_t)port),
		.sin_addr = addr,
	};
	char buf[4096];
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	ssize_t n;

	if (fd < 0)
		return (warn("%s", "socket failed"), 1);
	if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
		int err = errno;

		close(fd);
		errno = err;
		return (warn("%s", "connect failed"), 1);
	}

	n = read(STDIN_FILENO, buf, sizeof(buf));
	if (n < 0) {
		close(fd);
		return (warn("%s", "read stdin failed"), 1);
	}
	if (n > 0) {
		if (send(fd, buf, (size_t)n, 0) < 0 && errno != EAGAIN) {
			int err = errno;

			close(fd);
			errno = err;
			return (warn("%s", "send failed"), 1);
		}
	}

	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	int ret = poll(&pfd, 1, 3000);

	if (ret < 0) {
		if (errno != EINTR) {
			close(fd);
			return (warn("%s", "poll failed"), 1);
		}
	} else if (ret > 0 && (pfd.revents & POLLIN)) {
		n = recv(fd, buf, sizeof(buf), 0);
		if (n > 0 && write_all(STDOUT_FILENO, buf, (size_t)n) != 0) {
			close(fd);
			return 1;
		}
	}
	close(fd);
	return 0;
}

static int udp_server(unsigned int port)
{
	struct sockaddr_in sa = {
		.sin_family = AF_INET,
		.sin_port = htons((uint16_t)port),
		.sin_addr.s_addr = INADDR_ANY,
	};
	struct sockaddr_in peer;
	socklen_t peerlen = sizeof(peer);
	char buf[4096];
	int fd = socket(AF_INET, SOCK_DGRAM, 0);

	if (fd < 0)
		return (warn("%s", "socket failed"), 1);
	if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
		int err = errno;

		close(fd);
		errno = err;
		return (warn("%s", "bind failed"), 1);
	}

	fprintf(stderr, "nc: listening on udp port %u\n", port);
	fflush(stderr);

	ssize_t n = recvfrom(fd, buf, sizeof(buf), 0, (struct sockaddr *)&peer,
			     &peerlen);

	if (n < 0) {
		int err = errno;

		close(fd);
		errno = err;
		return (warn("%s", "recvfrom failed"), 1);
	}
	if (write_all(STDOUT_FILENO, buf, (size_t)n) != 0) {
		close(fd);
		return 1;
	}
	sendto(fd, buf, (size_t)n, 0, (struct sockaddr *)&peer, peerlen);
	close(fd);
	return 0;
}

int main(int argc, char *argv[])
{
	bool udp = false;
	bool listen_mode = false;
	unsigned long local_port = 0;
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'u')
			udp = true;
		if (opt == 'l')
			listen_mode = true;
		if (opt == 'p') {
			if (parse_ulong_arg(optarg, &local_port, 0,
						65535) != 0)
				return 1;
		}
	}

	if (listen_mode) {
		if (!local_port) {
			if ((argc - optind) != 1)
				{ fprintf(stderr, "%s\n", usage); exit(2); }
			if (parse_ulong_arg(argv[optind],
						&local_port, 1, 65535) != 0)
				return 1;
		}
		if (udp)
			return udp_server((unsigned int)local_port);
		return tcp_server((unsigned int)local_port);
	}

	if ((argc - optind) != 2)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	struct in_addr addr;
	unsigned long port;
	const char *host = argv[optind];

	if (!strcmp(host, "localhost")) {
		addr.s_addr = INADDR_LOOPBACK;
	} else {
		struct hostent *he = gethostbyname(host);

		if (!he)
			return (warnx("cannot resolve '%s'", host), 1);
		memcpy(&addr.s_addr, he->h_addr, 4);
	}
	if (parse_ulong_arg(argv[optind + 1], &port, 1, 65535) != 0)
		return 1;

	if (udp)
		return udp_client(addr, (unsigned int)port);
	return tcp_client(addr, (unsigned int)port);
}
