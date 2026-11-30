#include <err.h>
#include <unistd.h>
#include <stdio.h>

int main(void)
{
	char buf[1024];

	if (getcwd(buf, sizeof(buf)) == NULL)
		return (warn("%s", "getcwd failed"), 1);

	buf[sizeof(buf) - 1] = '\0';
	puts(buf);
	return 0;
}
