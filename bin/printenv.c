
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char usage[] = "Usage: printenv [NAME]...\n"
			    "Print environment variables.";

int main(int argc, char *argv[])
{

	if (argc > 1 && !strcmp(argv[1], "--help"))
		{ puts(usage); exit(0); }

	if (argc == 1) {
		for (char **entry = environ; entry && *entry; entry++)
			puts(*entry);
		return 0;
	}

	int status = 0;

	for (int i = 1; i < argc; i++) {
		const char *value = getenv(argv[i]);

		if (value)
			puts(value);
		else
			status = 1;
	}
	return status;
}
