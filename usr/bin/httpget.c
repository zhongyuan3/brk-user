#include <arpa/inet.h>
#include <getopt.h>
#include <err.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <stdlib.h>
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
	"Usage: httpget [-i] URL\n"
	"Fetch an http:// URL and write the response body to stdout.\n"
	"\n"
	"Options:\n"
	"  -i       include response headers\n"
	"  --help   display this help and exit";

static const struct option opts[] = {
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+i";

static int write_all(int fd, const char *buf, size_t len)
{
	while (len) {
		ssize_t n = send(fd, buf, len, 0);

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

static int write_stdout(const char *buf, size_t len)
{
	while (len) {
		ssize_t n = write(STDOUT_FILENO, buf, len);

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

static int read_body(int fd, bool include_headers)
{
	char buf[1024];
	bool in_headers = !include_headers;

	for (;;) {
		ssize_t n = recv(fd, buf, sizeof(buf), 0);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			return (warn("%s", "recv failed"), 1);
		}
		if (n == 0)
			break;

		const char *p = buf;
		size_t left = (size_t)n;

		if (in_headers) {
			/* Discard headers, keeping a small carry between reads. */
			char carry[4];
			size_t carry_len = 0;

			while (left) {
				char c = *p++;

				left--;
				if (carry_len < sizeof(carry))
					carry[carry_len++] = c;
				else {
					memmove(carry, carry + 1,
						sizeof(carry) - 1);
					carry[sizeof(carry) - 1] = c;
				}
				if ((carry_len >= 4 &&
				     !memcmp(carry + carry_len - 4, "\r\n\r\n",
					     4)) ||
				    (carry_len >= 2 &&
				     !memcmp(carry + carry_len - 2, "\n\n",
					     2))) {
					in_headers = false;
					break;
				}
			}
			if (in_headers)
				continue;
		}

		if (left && write_stdout(p, left) != 0)
			return (warn("%s", "write stdout failed"), 1);
	}
	return 0;
}

int main(int argc, char *argv[])
{
	bool include_headers = false;
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'i')
			include_headers = true;
	}

	if ((argc - optind) != 1)
		{ fprintf(stderr, "%s\n", usage); exit(2); }

	const char *url = argv[optind];

	if (!strncmp(url, "http://", 7))
		url += 7;

	const char *slash = strchr(url, '/');
	const char *path = slash ? slash : "/";
	char hostport[256];

	size_t hostlen = slash ? (size_t)(slash - url) : strlen(url);

	if (!hostlen || hostlen >= sizeof(hostport))
		return (warnx("invalid URL"), 1);

	memcpy(hostport, url, hostlen);
	hostport[hostlen] = '\0';

	unsigned long port = 80;
	char *colon = strrchr(hostport, ':');

	if (colon) {
		*colon = '\0';
		if (parse_ulong_arg(colon + 1, &port, 1, 65535) != 0)
			return 1;
	}

	struct hostent *he = gethostbyname(hostport);

	if (!he)
		return (warnx("cannot resolve '%s'", hostport), 1);

	struct in_addr addr;

	memcpy(&addr.s_addr, he->h_addr, 4);

	struct sockaddr_in sa = {
		.sin_family = AF_INET,
		.sin_port = htons((unsigned short)port),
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

	char request[1024];
	int rlen = snprintf(request, sizeof(request),
			    "GET %s HTTP/1.0\r\n"
			    "Host: %s\r\n"
			    "User-Agent: brk-httpget/1.0\r\n"
			    "Connection: close\r\n\r\n",
			    path, hostport);

	if (rlen < 0 || (size_t)rlen >= sizeof(request) ||
	    write_all(fd, request, (size_t)rlen) != 0) {
		close(fd);
		return (warn("%s", "send request failed"), 1);
	}
	shutdown(fd, SHUT_WR);

	int ret = read_body(fd, include_headers);

	close(fd);
	return ret;
}
