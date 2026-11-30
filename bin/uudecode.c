#include <getopt.h>
#include <err.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>

static const char usage[] = "Usage: uudecode [-o OUTFILE] [FILE]\n"
			    "Decode a uuencoded file.";

static const struct option opts[] = {
	{ "output", required_argument, NULL, 'o' },
	{ "help", no_argument, NULL, 1 },
	{ NULL, 0, NULL, 0 },
};
static const char optstring[] = "+o:";

static int decode_char(int c)
{
	if (c == '`')
		return 0;
	if (c >= 0x20 && c <= 0x5f)
		return c - 0x20;
	return -1;
}

int main(int argc, char *argv[])
{
	const char *outname = NULL;
	const char *inname = NULL;
	int opt;

	while ((opt = getopt_long(argc, argv, optstring, opts, NULL)) != -1) {
		if (opt == '?' || opt == ':')
			return 2;
		if (opt == 1)
			{ puts(usage); exit(0); }
		if (opt == 'o')
			outname = optarg;
	}

	if ((argc - optind) > 1)
		{ fprintf(stderr, "%s\n", usage); exit(2); }
	if ((argc - optind) == 1)
		inname = argv[optind];

	FILE *in = !inname || !strcmp(inname, "-") ? stdin : fopen(inname, "r");
	if (!in)
		return (warn("%s", inname), 1);

	char *line = NULL;
	size_t cap = 0;
	ssize_t n;
	char name[512];
	bool found = false;
	FILE *out = NULL;
	int ret = 0;

	while ((n = getline(&line, &cap, in)) >= 0) {
		if (!strncmp(line, "begin ", 6)) {
			char *p = line + 6;
			char *sp = strchr(p, ' ');

			if (!sp) {
				ret = (warnx("invalid uuencode header"), 1);
				goto out;
			}
			*sp = '\0';
			p = sp + 1;
			size_t len = strlen(p);

			while (len &&
			       (p[len - 1] == '\n' || p[len - 1] == '\r'))
				p[--len] = '\0';
			if (!len || len >= sizeof(name)) {
				ret = (warnx("invalid uuencode header"), 1);
				goto out;
			}
			strcpy(name, p);
			found = true;
			break;
		}
	}

	if (!found) {
		ret = (warnx("no begin line"), 1);
		goto out;
	}

	if (!outname)
		outname = name;
	out = fopen(outname, "w");
	if (!out) {
		ret = (warn("%s", outname), 1);
		goto out;
	}

	while ((n = getline(&line, &cap, in)) >= 0) {
		if (!strncmp(line, "end", 3))
			break;
		if (line[0] == '\n' || line[0] == '\r')
			continue;

		int len = decode_char((unsigned char)line[0]);
		if (len < 0) {
			ret = (warnx("invalid uuencode line"), 1);
			goto out;
		}
		unsigned char outbuf[45];
		int oi = 0;

		for (int i = 0; i < len; i += 3) {
			int c1 =
				decode_char((unsigned char)line[1 + i / 3 * 4]);
			int c2 =
				decode_char((unsigned char)line[2 + i / 3 * 4]);
			int c3 =
				decode_char((unsigned char)line[3 + i / 3 * 4]);
			int c4 =
				decode_char((unsigned char)line[4 + i / 3 * 4]);

			if (c1 < 0 || c2 < 0 || c3 < 0 || c4 < 0) {
				ret = (warnx("invalid uuencode data"), 1);
				goto out;
			}
			unsigned int v = ((unsigned int)c1 << 18) |
					 ((unsigned int)c2 << 12) |
					 ((unsigned int)c3 << 6) |
					 (unsigned int)c4;

			if (oi < len)
				outbuf[oi++] = (unsigned char)(v >> 16);
			if (oi < len)
				outbuf[oi++] = (unsigned char)(v >> 8);
			if (oi < len)
				outbuf[oi++] = (unsigned char)v;
		}
		if (fwrite(outbuf, 1, (size_t)oi, out) != (size_t)oi) {
			ret = (warn("%s", outname), 1);
			goto out;
		}
	}

out:
	free(line);
	if (out)
		fclose(out);
	if (in != stdin)
		fclose(in);
	return ret;
}
