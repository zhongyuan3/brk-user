/*
 * #pragma push_macro / pop_macro.
 * Expected output: 111222111
 */
int putchar(int c);

#define word "111"

int main(void)
{
	putchar(word[0]);
	putchar(word[1]);
	putchar(word[2]);
#pragma push_macro("word")
#undef word
#define word "222"
	putchar(word[0]);
	putchar(word[1]);
	putchar(word[2]);
#pragma pop_macro("word")
	putchar(word[0]);
	putchar(word[1]);
	putchar(word[2]);
	putchar('\n');
	return 0;
}
