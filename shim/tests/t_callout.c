/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * Callouts on a model of XNU's thread calls with a clock of its own. A timer that is set up, armed and stopped must
 * leave nothing allocated, because every GPU request carries one. A callout runs once, at its time and in due order.
 * A stop, a move to another time and a drain must do what callout(9) says, also for a callout that has already left
 * the queue and waits for its lock. The at_* hooks are what another CPU does at that moment. The threads that run thread
 * calls come and go, so a run needs a shadow for its thread (xg_td.h) and gives it back.
 */
// extract: shim/src/fbsd/xg_task.c xg_callout_arm xg_callout_run callout_init _callout_init_lock callout_reset_sbt_on
// extract: shim/src/fbsd/xg_task.c _callout_stop_safe xg_task_init
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/queue.h>
#include "xg_td.h"

typedef unsigned u_int;
typedef int64_t sbintime_t;
typedef void callout_func_t(void *);
#define SBT_1S ((sbintime_t)1 << 32)
#define SBT_1MS (SBT_1S / 1000)
#define SBT_MAX INT64_MAX
#define C_ABSOLUTE 0x0200
#define CS_DRAIN 1
#define CALLOUT_ACTIVE 0x0002
#define CALLOUT_PENDING 0x0004
#define CALLOUT_MPSAFE 0x0008
#define CALLOUT_RETURNUNLOCKED 0x0010
#define CALLOUT_SHAREDLOCK 0x0020
#define MTX_SPIN 1
#define M_WAITOK 2
#define PWAIT 0
#define XG_TC_PRIORITY_KERNEL 1
#define XG_TC_OPTIONS_ONCE 1
#define XG_CO_WAIT 0
#define XG_CO_OFF 1
#define XG_CO_RUN 2
struct lock_object { int held, dead; };
struct mtx { int held, up; };
struct callout {
	union { TAILQ_ENTRY(callout) tqe; } c_links;
	sbintime_t c_time;
	void *c_arg;
	callout_func_t *c_func;
	struct lock_object *c_lock;
	short c_flags, c_iflags;
	volatile int c_cpu;
};
TAILQ_HEAD(callout_tailq, callout);

static int bad;
#define CHECK(x) do { if (!(x)) { printf("t_callout.c:%d: %s\n", __LINE__, #x); bad++; } } while (0)
#define panic(...) (printf(__VA_ARGS__), puts(""), exit(1))

/* one absolute time unit is 1 ns, as on x86; both conversions round down */
static unsigned long long clock_ns = 5000000000ull;
#define NS 1000000000ull
static sbintime_t nstosbt(uint64_t n) { return ((sbintime_t)((n / NS << 32) + ((n % NS) << 32) / NS)); }
static uint64_t sbttons(sbintime_t s) { return (((uint64_t)s >> 32) * NS + (((s & 0xffffffff) * NS) >> 32)); }
static sbintime_t xg_sbinuptime(void) { return (nstosbt(clock_ns)); }
static unsigned long long mach_absolute_time(void) { return (clock_ns); }
static void nanoseconds_to_absolutetime(unsigned long long n, unsigned long long *a) { *a = n; }

static struct callout_tailq xg_co_q = TAILQ_HEAD_INITIALIZER(xg_co_q);
static struct mtx xg_co_mtx;
static struct callout *xg_co_cur;
static int xg_co_state, xg_co_drain;
static void (*at_dequeue)(void), (*at_return)(void), (*at_lock)(void), (*at_unlock)(void);
static void
fire_hook(void (**h)(void))
{
	void (*f)(void) = *h;

	*h = NULL;
	if (f != NULL)
		f();
}

static int inside;
int xg_td_enter(int pid) { CHECK(pid == XG_TD_MUST && !xg_co_mtx.held); inside++; return (0); }
void xg_td_leave(void) { CHECK(!xg_co_mtx.held); inside--; }
static void mtx_init(struct mtx *m, const char *n, const char *t, int o) { CHECK(o == MTX_SPIN); m->up = 1; }
static void mtx_lock_spin(struct mtx *m) { CHECK(m->up && !m->held); m->held = 1; }
static void mtx_unlock_spin(struct mtx *m) { CHECK(m->held); m->held = 0; }
static void
xg_lock_acquire(struct lock_object *lo)
{
	CHECK(!xg_co_mtx.held && inside == 1);
	CHECK(!lo->dead);	/* its owner has freed it */
	fire_hook(&at_lock);
	CHECK(!lo->held);
	lo->held = 1;
}
static void
xg_lock_release(struct lock_object *lo)
{
	CHECK(lo->held && !xg_co_mtx.held);
	lo->held = 0;
	fire_hook(&at_unlock);
}
/*
 * A second CPU for a drain that has to wait. One of the two runs at a time: the drain hands the turn back when it
 * waits, and goes on from there when it gets the turn again.
 */
static pthread_mutex_t turn_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t turn_cv = PTHREAD_COND_INITIALIZER;
static int turn, draining, drain_ret, waits;	/* turn 1: the drain's */
static int drain_level;				/* preemption level of the drain's caller */
static __thread int is_drain, level;
static int preemption_enabled(void) { return (level == 0); }
static void
give_turn(int to, int come_back)
{
	pthread_mutex_lock(&turn_mtx);
	turn = to;
	pthread_cond_broadcast(&turn_cv);
	while (come_back && turn == to)
		pthread_cond_wait(&turn_cv, &turn_mtx);
	pthread_mutex_unlock(&turn_mtx);
}
static void
drain_waits(void)
{
	CHECK(!xg_co_mtx.held);
	if (!is_drain)
		panic("t_callout.c: a drain waits for nothing");
	waits++;
	give_turn(0, 1);
}
static int
pause_sbt(const char *w, sbintime_t sbt, sbintime_t pr, int flags)
{
	CHECK(preemption_enabled());	/* XNU panics on a thread that blocks otherwise */
	drain_waits();
	return (0);
}
static void DELAY(int usec) { CHECK(usec > 0 && !preemption_enabled()); drain_waits(); }

/* thread calls: with the ONCE option a call that is entered while it runs is queued again when it returns */
typedef struct xg_xnu_call {
	void (*fn)(void *, void *);
	void *p0, *p1;
	unsigned long long at;
	int queued, running, again, once;
	struct xg_xnu_call *next;
} *xg_call_t;
static xg_call_t xg_co_call, calls;
static int ncalls;
static xg_call_t
thread_call_allocate_with_options(void (*fn)(void *, void *), void *p0, int pri, u_int opt)
{
	xg_call_t c = calloc(1, sizeof(*c));

	c->fn = fn;
	c->p0 = p0;
	c->once = opt == XG_TC_OPTIONS_ONCE;
	c->next = calls;
	calls = c;
	ncalls++;
	return (c);
}
static int
thread_call_enter1_delayed(xg_call_t c, void *p1, unsigned long long at)
{
	int was = c->queued;

	c->p1 = p1;
	c->at = at;
	if (c->running && c->once)
		c->again = 1;
	else
		c->queued = 1;
	return (was);
}
static int
thread_call_cancel(xg_call_t c)
{
	int was = c->queued;

	c->queued = c->again = 0;
	return (was);
}
static void
run_until(unsigned long long t)
{
	xg_call_t c, first;

	for (;;) {
		for (first = NULL, c = calls; c != NULL; c = c->next)
			if (c->queued && c->at <= t && (first == NULL || c->at < first->at))
				first = c;
		if (first == NULL)
			break;
		if (first->at > clock_ns)
			clock_ns = first->at;
		first->queued = 0;
		fire_hook(&at_dequeue);
		first->running = 1;
		first->fn(first->p0, first->p1);
		CHECK(!xg_co_mtx.held && inside == 0);
		fire_hook(&at_return);
		first->running = 0;
		first->queued |= first->again;
		first->again = 0;
	}
	clock_ns = t;
}

struct taskqueue;
static struct taskqueue *taskqueue_thread;
static struct taskqueue *xg_tq_create(const char *name, int flags) { return (NULL); }
static int taskqueue_start_threads(struct taskqueue **q, int n, int pri, const char *name, ...) { return (0); }

#include "t_callout.inc"

#define callout_stop(c) _callout_stop_safe(c, 0)
#define callout_drain(c) _callout_stop_safe(c, CS_DRAIN)
#define callout_pending(c) (((c)->c_iflags & CALLOUT_PENDING) != 0)
#define callout_active(c) (((c)->c_flags & CALLOUT_ACTIVE) != 0)
#define MS 1000000ull
static struct callout a, b, d, e;
static struct lock_object la;
static char ids[16];
static unsigned long long at[16], t0;
static int nran, r1, r2;
static int
arm(struct callout *c, unsigned long long ns, callout_func_t *f, void *arg)
{
	return (callout_reset_sbt_on(c, nstosbt(ns), 0, f, arg, -1, 0));
}
static void
note(void *arg)
{
	CHECK(inside == 1);
	if (nran < 15) {
		at[nran] = clock_ns;
		ids[nran] = *(char *)arg;
	}
	nran++;
}
static void fresh(void) { nran = 0; memset(ids, 0, sizeof(ids)); t0 = clock_ns; }
/* run i came at t0 + ns: never before, and at most 2 ns of rounding after it */
static int on_time(int i, unsigned long long ns) { return (at[i] >= t0 + ns && at[i] <= t0 + ns + 2); }

static void arm_b(void) { arm(&b, 5 * MS, note, "b"); }
static void
order_and_moves(void)
{
	callout_init(&a, 1);
	callout_init(&b, 1);
	callout_init(&d, 1);
	callout_init(&e, 1);
	fresh();
	CHECK(callout_stop(&a) == -1 && !callout_active(&a));
	CHECK(arm(&a, 30 * MS, note, "a") == 0 && callout_active(&a));
	CHECK(arm(&b, 10 * MS, note, "b") == 0);
	CHECK(arm(&d, 20 * MS, note, "d") == 0);
	CHECK(arm(&e, 10 * MS, note, "e") == 0);	/* the time of b: runs after it */
	run_until(t0 + 25 * MS);
	CHECK(strcmp(ids, "bed") == 0 && callout_pending(&a) && !callout_pending(&b));
	run_until(t0 + 100 * MS);
	CHECK(strcmp(ids, "beda") == 0 && on_time(0, 10 * MS) && on_time(1, 10 * MS));
	CHECK(on_time(2, 20 * MS) && on_time(3, 30 * MS));
	/* active says that nobody stopped it since it was armed, so a run does not end it; i915's forcewake reset asks */
	CHECK(callout_active(&a) && callout_stop(&a) == -1 && !callout_active(&a));
	/* a point in time, not a distance */
	fresh();
	CHECK(callout_reset_sbt_on(&a, nstosbt(t0 + 7 * MS), 0, note, "a", -1, C_ABSOLUTE) == 0);
	run_until(t0 + 50 * MS);
	CHECK(nran == 1 && on_time(0, 7 * MS));
	/* equal times keep the order they were armed in, whichever end of the queue the search starts from */
	fresh();
	arm(&a, 10 * MS, note, "a");
	arm(&b, 12 * MS, note, "b");
	arm(&d, 100 * MS, note, "d");
	arm(&e, 12 * MS, note, "e");
	run_until(t0 + 200 * MS);
	CHECK(strcmp(ids, "abed") == 0);
	fresh();
	arm(&a, 10 * MS, note, "a");
	arm(&b, 30 * MS, note, "b");
	arm(&d, 30 * MS, note, "d");
	run_until(t0 + 200 * MS);
	CHECK(strcmp(ids, "abd") == 0);

	/* a long time, stopped, then a short one */
	fresh();
	arm(&a, 20000 * MS, note, "a");
	CHECK(callout_stop(&a) == 1);
	CHECK(callout_stop(&a) == -1);
	arm(&a, MS, note, "a");
	run_until(t0 + 2 * MS);
	CHECK(nran == 1 && on_time(0, MS));
	callout_stop(&a);
	/* to an earlier time without a stop, and to a later one */
	fresh();
	arm(&a, 20000 * MS, note, "a");
	CHECK(arm(&a, MS, note, "a") == 1);
	run_until(t0 + 2 * MS);
	CHECK(nran == 1 && on_time(0, MS));
	callout_stop(&a);
	fresh();
	arm(&a, MS, note, "a");
	CHECK(arm(&a, 20 * MS, note, "a") == 1);
	run_until(t0 + 30000 * MS);
	CHECK(nran == 1 && on_time(0, 20 * MS));
	/* another CPU arms b when the thread call has had its last look at the queue but has not returned */
	fresh();
	arm(&a, MS, note, "a");
	at_return = arm_b;
	run_until(t0 + 50 * MS);
	CHECK(strcmp(ids, "ab") == 0 && on_time(1, 6 * MS));
}

static void locked(void *arg) { CHECK(la.held); r1 = callout_stop(&a); note(arg); }
static void unlocks(void *arg) { CHECK(la.held); xg_lock_release(&la); note(arg); }
static void owner_stops(void) { r1 = callout_stop(&a); }
static void owner_moves(void) { r1 = arm(&a, 5 * MS, locked, "m"); }
static void next_owner(void) { r2 = arm(&a, 5 * MS, locked, "n") == 0 && callout_stop(&a) == 1; }
static void
with_a_lock(void)
{
	_callout_init_lock(&a, &la, 0);
	fresh();
	arm(&a, MS, locked, "a");
	run_until(t0 + 2 * MS);
	CHECK(nran == 1 && !la.held && r1 == 0);	/* a stop from the handler: too late */
	/* it is due and waits for its lock, and the owner of the lock stops it */
	fresh();
	arm(&a, MS, locked, "a");
	at_lock = owner_stops;
	run_until(t0 + 10 * MS);
	CHECK(nran == 0 && !la.held && r1 == 1);
	CHECK(callout_stop(&a) == -1);
	/* ... or gives it another time */
	fresh();
	arm(&a, MS, locked, "a");
	at_lock = owner_moves;
	run_until(t0 + 3 * MS);
	CHECK(nran == 0 && !la.held && r1 == 1 && callout_pending(&a));
	run_until(t0 + 50 * MS);
	CHECK(strcmp(ids, "m") == 0 && on_time(0, 6 * MS));
	/* the handler is done and the next owner of the lock arms it and stops it: that is not a run in progress */
	fresh();
	arm(&a, MS, locked, "a");
	at_unlock = next_owner;
	run_until(t0 + 50 * MS);
	CHECK(strcmp(ids, "a") == 0 && r1 == 0 && r2 == 1);
	_callout_init_lock(&a, &la, CALLOUT_RETURNUNLOCKED);
	fresh();
	arm(&a, MS, unlocks, "a");
	run_until(t0 + 2 * MS);
	CHECK(nran == 1 && !la.held);
}

static pthread_t drain_thread;
static void *
drain_on_its_cpu(void *arg)
{
	is_drain = 1;
	level = drain_level;
	drain_ret = callout_drain(&a);
	draining = 0;
	give_turn(0, 0);
	return (NULL);
}
static void
drain_starts(void)
{
	draining = 1;
	waits = 0;
	pthread_create(&drain_thread, NULL, drain_on_its_cpu, NULL);
	give_turn(1, 1);
}
static int
drain_ends(void)
{
	give_turn(1, 1);
	if (draining)
		panic("t_callout.c: the drain still waits");
	pthread_join(drain_thread, NULL);
	return (drain_ret);
}
/* the handler of a runs here, and another CPU drains a: the drain has to wait, and a may not arm itself meanwhile */
static void
drained(void *arg)
{
	note(arg);
	drain_starts();
	CHECK(draining && waits == 1);
	r2 = arm(&a, MS, note, "x");
	give_turn(1, 1);
	CHECK(draining && waits == 2);
}
static void needs_lock(void *arg) { CHECK(la.held); note(arg); }
static void drain_comes(void) { drain_starts(); CHECK(draining && waits == 1); }
/* the drain comes while the callout waits for its lock, or when its handler is done and the lock is not free yet. It has
 * to wait in both cases, because the owner frees the lock after the drain */
static void
drains_around_the_lock(int with_level)
{
	drain_level = with_level;
	_callout_init_lock(&a, &la, 0);
	for (int i = 0; i < 2; i++) {
		fresh();
		arm(&a, MS, needs_lock, "a");
		*(i == 0 ? &at_lock : &at_unlock) = drain_comes;
		run_until(t0 + 2 * MS);
		CHECK(nran == 1 && !la.held);
		CHECK(drain_ends() == -1 && !callout_pending(&a) && !callout_active(&a));
		run_until(t0 + 50 * MS);
		CHECK(nran == 1);
	}
}
/* the drain still waits when a third CPU arms a again and the second run begins: it waits for that one too, and that run
 * may not arm itself either */
static int second_run;
static void
runs_twice(void *arg)
{
	note(arg);
	if (!second_run) {
		second_run = 1;
		drain_comes();
		return;
	}
	give_turn(1, 1);
	CHECK(draining && waits == 2);
	CHECK(arm(&a, MS, note, "x") == 0 && !callout_pending(&a));
}
static void
drains_over_two_runs(int with_level)
{
	drain_level = with_level;
	callout_init(&a, 1);
	second_run = 0;
	fresh();
	arm(&a, MS, runs_twice, "a");
	run_until(t0 + 2 * MS);
	CHECK(nran == 1 && arm(&a, MS, runs_twice, "a") == 0);
	run_until(t0 + 10 * MS);
	CHECK(nran == 2);
	CHECK(drain_ends() == -1 && !callout_pending(&a) && !callout_active(&a));
	run_until(t0 + 50 * MS);
	CHECK(nran == 2);
}
/* the handler has armed itself again when the drain comes: the drain takes that off and still waits for the handler */
static void
rearms(void *arg)
{
	note(arg);
	CHECK(arm(&a, MS, note, "x") == 0);
	drain_comes();
	give_turn(1, 1);
	CHECK(draining && waits == 2);
}
static void
drains_an_armed_one(int with_level)
{
	drain_level = with_level;
	callout_init(&a, 1);
	fresh();
	arm(&a, MS, rearms, "a");
	run_until(t0 + 50 * MS);
	CHECK(nran == 1);
	CHECK(drain_ends() == 1 && !callout_pending(&a) && !callout_active(&a));
}
static void drain_and_free(void) { r1 = callout_drain(&a); la.dead = 1; }
static void
drains(int with_level)
{
	drain_level = with_level;
	callout_init(&a, 1);
	CHECK(callout_drain(&a) == -1);
	fresh();
	arm(&a, MS, drained, "a");
	run_until(t0 + 2 * MS);
	CHECK(nran == 1 && r2 == 0 && !callout_pending(&a));
	CHECK(drain_ends() == -1);
	CHECK(callout_drain(&a) == -1);
	run_until(t0 + 50 * MS);
	CHECK(nran == 1);
	/* the handler is done, the drain still sleeps, and a third CPU arms a: the drain has to take it off the queue */
	fresh();
	arm(&a, MS, drained, "a");
	run_until(t0 + 2 * MS);
	CHECK(arm(&a, 5 * MS, note, "x") == 0 && callout_pending(&a));
	CHECK(drain_ends() == 1 && !callout_pending(&a) && !callout_active(&a));
	run_until(t0 + 50 * MS);
	CHECK(nran == 1);
	CHECK(arm(&a, MS, note, "a") == 0);	/* the drain is over: it can be armed again */
	run_until(t0 + 60 * MS);
	CHECK(nran == 2);
	/* the thread call has left XNU's queue and has not begun: after a drain the timer's memory may be gone */
	_callout_init_lock(&a, &la, 0);
	fresh();
	arm(&a, MS, note, "a");
	at_dequeue = drain_and_free;
	run_until(t0 + 50 * MS);
	CHECK(nran == 0 && r1 == 1);
	la.dead = 0;
}

/* many callouts against a plain table of due times */
#define N 64
static struct callout rc[N];
static struct lock_object rl[N];
static unsigned long long due[N], last_due;
static uint64_t seed = 88172645463325252ull;
static unsigned
rnd(unsigned n)
{
	seed ^= seed << 13;
	seed ^= seed >> 7;
	seed ^= seed << 17;
	return ((unsigned)(seed >> 11) % n);
}
static void random_run(void *arg);
static void
random_arm(int i)
{
	unsigned long long ns = rnd(8) == 0 ? 20000 * MS : rnd(20 * MS);

	CHECK(arm(&rc[i], ns, random_run, (void *)(intptr_t)i) == (due[i] != 0));
	due[i] = clock_ns + ns;
}
static void
random_run(void *arg)
{
	int i = (int)(intptr_t)arg;

	CHECK(due[i] != 0 && clock_ns >= due[i] && clock_ns <= due[i] + 2 && due[i] >= last_due);
	CHECK(rc[i].c_lock == NULL || rl[i].held);
	last_due = due[i];
	due[i] = 0;
	nran++;
	if (rnd(4) == 0)
		random_arm(rnd(2) ? i : (int)rnd(N));
}
static void
random_ops(void)
{
	fresh();
	for (int i = 0; i < N; i++)
		if (i & 1)
			callout_init(&rc[i], 1);
		else
			_callout_init_lock(&rc[i], &rl[i], 0);
	for (int n = 0; n < 200000 && bad == 0; n++) {
		int i = rnd(N), op = rnd(20);

		if (op < 9)
			random_arm(i);
		else if (op < 15) {
			CHECK(_callout_stop_safe(&rc[i], op == 9 ? CS_DRAIN : 0) == (due[i] != 0 ? 1 : -1));
			due[i] = 0;
		} else {
			run_until(clock_ns + rnd(2 * MS));
			for (i = 0; i < N; i++)
				CHECK(due[i] == 0 || due[i] + 2 > clock_ns);
		}
	}
	CHECK(nran > 20000);
	for (int i = 0; i < N; i++)
		callout_stop(&rc[i]);
	CHECK(TAILQ_EMPTY(&xg_co_q));
}

/* a request: its memory is used again, the watchdog is set up anew, armed for 20 s and stopped 1 ms later */
static void
requests(void)
{
	int before = ncalls;

	fresh();
	for (int i = 0; i < 10000; i++) {
		memset(&a, 0, sizeof(a));
		_callout_init_lock(&a, &la, 0);
		arm(&a, 20000 * MS, note, "a");
		run_until(clock_ns + MS);
		CHECK(callout_stop(&a) == 1);
	}
	run_until(clock_ns + 30000 * MS);
	CHECK(nran == 0);
	if (ncalls != before)
		printf("t_callout.c: 10000 requests left %d thread calls behind\n", ncalls - before);
	bad += ncalls != before;
}

int
main(void)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	xg_task_init();
	CHECK(xg_co_call == NULL || xg_co_call->once);	/* two threads must not serve the queue at the same time */
	order_and_moves();
	with_a_lock();
	drains(0);
	drains(1);	/* in an irq_work function: preemption is off */
	for (int i = 0; i < 2; i++) {
		drains_around_the_lock(i);
		drains_over_two_runs(i);
		drains_an_armed_one(i);
	}
	random_ops();
	requests();
	/* as late as it gets: no overflow on the way */
	callout_init(&a, 1);
	CHECK(callout_reset_sbt_on(&a, SBT_MAX, 0, note, "a", -1, 0) == 0 && a.c_time == SBT_MAX);
	CHECK(callout_stop(&a) == 1);
	if (bad != 0)
		printf("t_callout: %d failed checks\n", bad);
	return (bad != 0);
}
