/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * xg_fmt walks a message itself when it holds a Linux %p extension. A '*' width or precision takes an int from the
 * arguments there too: when it did not, every later argument was read one place off, and a %s got a number.
 */
// extract: shim/src/xnu/xg_kext.cpp xg_has_pext xg_fmt
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

#define MIN(a, b) ((a) < (b) ? (a) : (b))
struct xg_va_format {
	const char	*fmt;
	va_list		*va;
};

#pragma clang diagnostic ignored "-Wformat-nonliteral"
#include "t_fmt.inc"

static int bad;

static void
want(int line, const char *exp, const char *fmt, ...)
{
	char b[256];
	va_list ap;

	va_start(ap, fmt);
	xg_fmt(b, sizeof(b), fmt, &ap);
	va_end(ap);
	if (strcmp(b, exp) != 0) {
		printf("check failed (line %d): got \"%s\", want \"%s\"\n", line, b, exp);
		bad = 1;
	}
}
#define WANT(...) want(__LINE__, __VA_ARGS__)

int
main(void)
{
	void *e = (void *)(intptr_t)-5;	/* ERR_PTR(-EIO) */

	/* no '*': as before */
	WANT("-5 7 abc", "%pe %d %s", e, 7, "abc");
	WANT("-5 0x001f 123456789012 100% x", "%pe %#06x %llu %d%% %c", e, 0x1f, 123456789012ull, 100, 'x');
	WANT("-5 ab|  ab|ab  |", "%pe %.2s|%4s|%-4s|", e, "abc", "ab", "ab");
	/* width, precision, both, left justified by a negative width, and a negative precision */
	WANT("-5    42 tail", "%pe %*d %s", e, 5, 42, "tail");
	WANT("-5 ab tail", "%pe %.*s %s", e, 2, "abcdef", "tail");
	WANT("-5    ab tail", "%pe %*.*s %s", e, 5, 2, "abcdef", "tail");
	WANT("-5 42   | tail", "%pe %*d| %s", e, -5, 42, "tail");
	WANT("-5 abc tail", "%pe %.*s %s", e, -1, "abc", "tail");
	WANT("-5 00000000000000ff tail", "%pe %0*llx %s", e, 16, 0xffull, "tail");
	/* a pointer extension with a length: the pointer is printed, the length is not taken for it */
	{
		char exp[64];
		int v = 0;

		snprintf(exp, sizeof(exp), "-5 %p 7 tail", (void *)&v);
		WANT(exp, "%pe %*ph %d %s", e, 8, (void *)&v, 7, "tail");
	}
	/* more flags and digits than a conversion ever has must not run past the buffer */
	WANT("-5 7", "%pe %----------------------------------------d", e, 7);
	return bad;
}
