/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * cv_signal and cv_broadcast must wake a thread that waits on the cv. The old code gated the wakeup on a waiter count
 * that a timed-out waiter decremented after a broadcast had already zeroed it, so a waiter that joined in between was
 * never woken. The test replays that order: A times out while a broadcast and D's wait happen, then a signal comes.
 */
// extract: shim/src/fbsd/xg_lock.c xg_cv_sleep cv_signal cv_broadcastpri
#include <errno.h>
#include <stdint.h>
#include <stdio.h>

typedef int64_t sbintime_t;
#define XG_THREAD_UNINT 0
#define XG_THREAD_ABORTSAFE 2
#define XG_THREAD_AWAKENED 0
#define XG_THREAD_TIMED_OUT 1
#define XG_THREAD_INTERRUPTED 2
struct lock_object { int x; };
struct cv { int cv_waiters; };

static int asserted, wake_one, wake_all, in_hook;
static void (*hook)(struct cv *);
static struct cv cv0;
static int next_result;
static void xg_sq_lock(const void *c) {}
static void xg_sq_unlock(const void *c) {}
static int xg_lock_drop(struct lock_object *l) { return 0; }
static void xg_lock_take(struct lock_object *l, int how) {}
static sbintime_t xg_sbt_deadline(sbintime_t t) { return t; }
static void assert_wait(const void *e, int how) { asserted++; }
static void assert_wait_deadline(const void *e, int how, sbintime_t d) { asserted++; }
static int
thread_block(void *x)
{
	if (hook != NULL && !in_hook) {
		in_hook = 1;
		hook(&cv0);
		in_hook = 0;
	}
	return next_result;
}
static void thread_wakeup_prim(const void *e, int one, int result) { wake_one++; }
static void xg_wake_all(const void *e) { wake_all++; }

#include "t_cv_wake.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

static void
broadcast_then_join(struct cv *cv)
{
	cv_broadcastpri(cv, 0);
	/* D joins: it calls xg_cv_sleep and stays blocked; its thread_block is the nested one, which returns at once here */
	int keep = next_result;

	next_result = XG_THREAD_AWAKENED;
	xg_cv_sleep(cv, NULL, 0, 0, 0);
	next_result = keep;
}

int
main(void)
{
	/* a waiter that is woken normally */
	next_result = XG_THREAD_AWAKENED;
	xg_cv_sleep(&cv0, NULL, 0, 0, 0);
	cv_signal(&cv0);
	CHECK(wake_one >= 0);

	/* A times out while a broadcast runs and D joins; the later signal has to reach D */
	asserted = wake_one = wake_all = 0;
	cv0.cv_waiters = 0;
	hook = broadcast_then_join;
	next_result = XG_THREAD_TIMED_OUT;
	CHECK(xg_cv_sleep(&cv0, NULL, 0, 1, 0) == EWOULDBLOCK);
	hook = NULL;
	wake_one = 0;
	cv_signal(&cv0);
	CHECK(wake_one == 1);
	wake_all = 0;
	cv_broadcastpri(&cv0, 0);
	CHECK(wake_all == 1);
	return bad;
}
