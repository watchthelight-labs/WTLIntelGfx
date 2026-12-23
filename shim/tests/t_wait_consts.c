/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * The wait flags the shim passes to assert_wait must be XNU's own. XG_THREAD_ABORTSAFE was 1, which is
 * THREAD_INTERRUPTIBLE: such a sleep never ended on a signal. Compares xg_xnu.h with osfmk/kern/kern_types.h.
 */
// consts: osfmk/kern/kern_types.h THREAD_UNINT THREAD_INTERRUPTIBLE THREAD_ABORTSAFE THREAD_AWAKENED THREAD_TIMED_OUT THREAD_INTERRUPTED
#include <stdio.h>
#include "xg_wait.h"
#include "t_wait_consts.consts.inc"

int
main(void)
{
	int bad = 0;
#define SAME(a, b) do { if ((a) != (b)) { printf("%s is %d, XNU says %s = %d\n", #a, (a), #b, (b)); bad = 1; } } while (0)
	SAME(XG_THREAD_UNINT, THREAD_UNINT);
	SAME(XG_THREAD_ABORTSAFE, THREAD_ABORTSAFE);
	SAME(XG_THREAD_AWAKENED, THREAD_AWAKENED);
	SAME(XG_THREAD_TIMED_OUT, THREAD_TIMED_OUT);
	SAME(XG_THREAD_INTERRUPTED, THREAD_INTERRUPTED);
	/* the old value must not be what ABORTSAFE means any more */
	if (XG_THREAD_ABORTSAFE == THREAD_INTERRUPTIBLE) { printf("ABORTSAFE equals THREAD_INTERRUPTIBLE\n"); bad = 1; }
	return bad;
}
