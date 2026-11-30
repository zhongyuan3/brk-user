/*
 * File-scope C99 compound literals have static storage duration.
 * Expected output: 73
 */
struct P {
	int x;
};

int *p = &(int){ 7 };
struct P *q = &(struct P){ .x = 3 };

int main(void)
{
	putchar('0' + *p);
	putchar('0' + q->x);
	putchar('\n');
	return 0;
}
