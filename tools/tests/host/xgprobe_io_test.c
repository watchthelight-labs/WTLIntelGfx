/* io() and engines_fit() from tools/xgprobe.c (xgprobe_io.inc) against a stub ioctl.
 * <wtl> project: xegfx | author: watchthelight </wtl> */
#include <errno.h>
#include <stdio.h>
#include <string.h>
static int fd = 3, calls, mode;   /* mode 0: always EAGAIN, 1: EAGAIN twice then ok, 2: ok at once */
static int ioctl_stub(int f, unsigned long cmd, void *arg)
{
	(void)f; (void)cmd; (void)arg; calls++;
	if (mode == 2 || (mode == 1 && calls > 2)) return 0;
	errno = EAGAIN; return -1;
}
#define ioctl(f, c, a) ioctl_stub(f, c, a)
static int io(unsigned long cmd, void *arg);
#include "xgprobe_io.inc"
static int fails;
static void ck(const char *w, int ok) { if (!ok) { printf("FAIL: %s\n", w); fails = 1; } }
int main(void)
{
	int r;
	mode = 2; calls = 0; r = io(1, 0); ck("a call that works returns 0 once", r == 0 && calls == 1);
	mode = 1; calls = 0; r = io(1, 0); ck("EAGAIN twice then ok: retried, returns 0", r == 0 && calls == 3);
	mode = 0; calls = 0; r = io(1, 0); ck("EAGAIN for ever: gives up with -1", r == -1 && calls > 1 && calls <= 1000);
	ck("a header of 8 and two engines of 16 fit in 40", engines_fit(40, 8, 16, 2));
	ck("the same with 3 engines does not", !engines_fit(40, 8, 16, 3));
	ck("0 engines fit in the bare header", engines_fit(8, 8, 16, 0));
	ck("a length below the header never fits", !engines_fit(4, 8, 16, 0));
	ck("a negative length never fits", !engines_fit(-1, 8, 16, 0));
	ck("a huge count does not overflow into a fit", !engines_fit(40, 8, 16, 0xffffffffu));
	if (!fails) printf("ok\n");
	return fails;
}
