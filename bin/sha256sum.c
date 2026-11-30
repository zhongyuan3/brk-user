#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <stdint.h>

static uint32_t pwutil_ror(uint32_t x, int n)
{
	return (x >> n) | (x << (32 - n));
}

static void pwutil_sha256_block(uint32_t state[8],
				const unsigned char block[64])
{
	static const uint32_t K[64] = {
		0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5,
		0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
		0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
		0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
		0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
		0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
		0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
		0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
		0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
		0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
		0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
		0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
		0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
		0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
		0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
		0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
	};
	uint32_t w[64];
	uint32_t a, b, c, d, e, f, g, h;

	for (int i = 0; i < 16; i++) {
		w[i] = ((uint32_t)block[i * 4] << 24) |
		       ((uint32_t)block[i * 4 + 1] << 16) |
		       ((uint32_t)block[i * 4 + 2] << 8) |
		       (uint32_t)block[i * 4 + 3];
	}
	for (int i = 16; i < 64; i++) {
		uint32_t s0 = pwutil_ror(w[i - 15], 7) ^
			      pwutil_ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
		uint32_t s1 = pwutil_ror(w[i - 2], 17) ^
			      pwutil_ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}

	a = state[0];
	b = state[1];
	c = state[2];
	d = state[3];
	e = state[4];
	f = state[5];
	g = state[6];
	h = state[7];

	for (int i = 0; i < 64; i++) {
		uint32_t S1 = pwutil_ror(e, 6) ^ pwutil_ror(e, 11) ^
			      pwutil_ror(e, 25);
		uint32_t ch = (e & f) ^ (~e & g);
		uint32_t temp1 = h + S1 + ch + K[i] + w[i];
		uint32_t S0 = pwutil_ror(a, 2) ^ pwutil_ror(a, 13) ^
			      pwutil_ror(a, 22);
		uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
		uint32_t temp2 = S0 + maj;

		h = g;
		g = f;
		f = e;
		e = d + temp1;
		d = c;
		c = b;
		b = a;
		a = temp1 + temp2;
	}

	state[0] += a;
	state[1] += b;
	state[2] += c;
	state[3] += d;
	state[4] += e;
	state[5] += f;
	state[6] += g;
	state[7] += h;
}

static void sha256(const void *data, size_t len, unsigned char out[32])
{
	uint32_t state[8] = {
		0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
		0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
	};
	const unsigned char *p = data;
	size_t left = len;
	unsigned char block[64];
	size_t total = len;

	while (left >= 64) {
		pwutil_sha256_block(state, p);
		p += 64;
		left -= 64;
	}

	memset(block, 0, sizeof(block));
	memcpy(block, p, left);
	block[left] = 0x80;

	if (left >= 56) {
		pwutil_sha256_block(state, block);
		memset(block, 0, sizeof(block));
	}

	uint64_t bits = (uint64_t)total * 8;

	for (int i = 0; i < 8; i++)
		block[63 - i] = (unsigned char)(bits >> (i * 8));

	pwutil_sha256_block(state, block);

	for (int i = 0; i < 8; i++) {
		out[i * 4] = (unsigned char)(state[i] >> 24);
		out[i * 4 + 1] = (unsigned char)(state[i] >> 16);
		out[i * 4 + 2] = (unsigned char)(state[i] >> 8);
		out[i * 4 + 3] = (unsigned char)state[i];
	}
}

static const char help[] =
	"Usage: sha256sum [FILE...]\n"
	"Print the SHA-256 checksum of each FILE, or standard input.";

static int read_all(int fd, unsigned char **out, size_t *out_len)
{
	size_t cap = 4096;
	size_t len = 0;
	unsigned char *buf = malloc(cap);

	if (!buf)
		return -1;

	for (;;) {
		if (len == cap) {
			if (cap > (size_t)-1 / 2) {
				free(buf);
				errno = ENOMEM;
				return -1;
			}
			cap *= 2;

			unsigned char *nb = realloc(buf, cap);

			if (!nb) {
				free(buf);
				return -1;
			}
			buf = nb;
		}

		ssize_t n = read(fd, buf + len, cap - len);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			free(buf);
			return -1;
		}
		if (n == 0)
			break;
		len += (size_t)n;
	}

	*out = buf;
	*out_len = len;
	return 0;
}

static int hash_file(const char *name)
{
	unsigned char *data;
	size_t len;
	unsigned char digest[32];
	int fd;

	if (!strcmp(name, "-")) {
		fd = STDIN_FILENO;
	} else {
		fd = open(name, O_RDONLY);
		if (fd < 0)
			return (warn("%s", name), 1);
	}

	if (read_all(fd, &data, &len) != 0) {
		if (fd != STDIN_FILENO)
			close(fd);
		return (warn("%s", name), 1);
	}
	if (fd != STDIN_FILENO)
		close(fd);

	sha256(data, len, digest);
	free(data);

	for (size_t i = 0; i < sizeof(digest); i++)
		printf("%02x", digest[i]);
	printf("  %s\n", name);
	return 0;
}

int main(int argc, char *argv[])
{
	int ret = 0;

	if (argc > 1 && !strcmp(argv[1], "--help"))
		{ puts(help); exit(0); }

	if (argc == 1)
		return hash_file("-");

	for (int i = 1; i < argc; i++) {
		if (hash_file(argv[i]) != 0)
			ret = 1;
	}
	return ret;
}
