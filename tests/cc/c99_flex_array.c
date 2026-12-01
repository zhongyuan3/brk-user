/*
 * C99 flexible array member declaration and trailing storage access.
 * Expected output: 1AB1
 */
int putchar(int c);
struct S { int n; char data[]; };
union U { struct S s; char raw[8]; } u;
int main(void){ u.s.n=3; u.s.data[0]='A'; u.s.data[1]='B'; putchar('0'+(sizeof(struct S)==4)); putchar(u.s.data[0]); putchar(u.s.data[1]); putchar('0'+(u.s.n==3)); putchar('\n'); return 0; }
