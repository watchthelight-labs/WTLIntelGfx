/*
 * XeGfx: FreeBSD taskqueues and callouts on XNU. A taskqueue is a list run by its own XNU kernel threads; callouts
 * wait in one sorted queue that a thread_call serves. A callout's lock is taken before it runs, and it is skipped
 * when it was stopped while the caller held that lock, as callout(9) promises.
 * <wtl> project: xegfx | author: watchthelight </wtl>
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/condvar.h>
#include <sys/malloc.h>
#include <sys/proc.h>
#include <sys/queue.h>
#include <sys/taskqueue.h>
#include <sys/callout.h>
#include <sys/time.h>
#include "xg_sched_xnu.h"
#include "xg_td.h"

sbintime_t xg_sbinuptime(void);
void xg_lock_acquire(struct lock_object *lo);
void xg_lock_release(struct lock_object *lo);

static MALLOC_DEFINE(M_XGTQ, "xgtq", "taskqueues");

#define XG_TQ_THREADS 8
struct taskqueue {
	STAILQ_HEAD(, task) tq_queue;
	struct mtx tq_mutex;
	struct cv tq_cv;		/* work arrived */
	struct cv tq_idle;		/* a task finished */
	const char *tq_name;
	struct task *tq_running[XG_TQ_THREADS];
	struct thread *tq_td[XG_TQ_THREADS];
	int tq_nthreads;
	int tq_alive;
	int tq_exit;
};

struct taskqueue *taskqueue_thread;

static struct taskqueue *
xg_tq_create(const char *name, int mflags)
{
	struct taskqueue *tq = malloc(sizeof(*tq), M_XGTQ, mflags | M_ZERO);

	if (tq == NULL)
		return (NULL);
	STAILQ_INIT(&tq->tq_queue);
	mtx_init(&tq->tq_mutex, name, NULL, MTX_DEF);
	cv_init(&tq->tq_cv, name);
	cv_init(&tq->tq_idle, name);
	tq->tq_name = name;
	return (tq);
}

struct taskqueue *
taskqueue_create(const char *name, int mflags, taskqueue_enqueue_fn enqueue, void *context)
{
	return (xg_tq_create(name, mflags));
}

struct taskqueue *
taskqueue_create_fast(const char *name, int mflags, taskqueue_enqueue_fn enqueue, void *context)
{
	return (xg_tq_create(name, mflags));
}

void
taskqueue_thread_enqueue(void *context)
{
}

struct xg_tq_arg { struct taskqueue *tq; int slot; };

static void
xg_tq_worker(void *arg, int wr)
{
	struct xg_tq_arg a = *(struct xg_tq_arg *)arg;
	struct taskqueue *tq = a.tq;
	struct task *t;
	int pending;

	xg_td_enter(XG_TD_MUST);
	free(arg, M_XGTQ);
	mtx_lock(&tq->tq_mutex);
	tq->tq_td[a.slot] = curthread;	/* tq_alive was counted by taskqueue_start_threads, before this thread existed */
	for (;;) {
		while (STAILQ_EMPTY(&tq->tq_queue) && !tq->tq_exit)
			cv_wait(&tq->tq_cv, &tq->tq_mutex);
		if (STAILQ_EMPTY(&tq->tq_queue))	/* exit, and nothing queued: taskqueue_free runs what is left first */
			break;
		t = STAILQ_FIRST(&tq->tq_queue);
		STAILQ_REMOVE_HEAD(&tq->tq_queue, ta_link);
		pending = t->ta_pending;
		t->ta_pending = 0;
		tq->tq_running[a.slot] = t;
		mtx_unlock(&tq->tq_mutex);
		t->ta_func(t->ta_context, pending);
		mtx_lock(&tq->tq_mutex);
		tq->tq_running[a.slot] = NULL;
		cv_broadcast(&tq->tq_idle);
	}
	tq->tq_td[a.slot] = NULL;
	tq->tq_alive--;
	cv_broadcast(&tq->tq_idle);
	mtx_unlock(&tq->tq_mutex);
	xg_td_leave();
	thread_terminate(current_thread());
}

int
taskqueue_start_threads(struct taskqueue **tqp, int count, int pri, const char *name, ...)
{
	struct taskqueue *tq = *tqp;
	xg_thread_t th;

	for (int i = 0; i < count && tq->tq_nthreads < XG_TQ_THREADS; i++) {
		struct xg_tq_arg *a = malloc(sizeof(*a), M_XGTQ, M_WAITOK);

		a->tq = tq;
		a->slot = tq->tq_nthreads++;
		mtx_lock(&tq->tq_mutex);
		tq->tq_alive++;	/* counted here: a taskqueue_free right after this call has to wait for the worker */
		mtx_unlock(&tq->tq_mutex);
		if (kernel_thread_start(xg_tq_worker, a, &th) != 0) {
			free(a, M_XGTQ);
			tq->tq_nthreads--;
			mtx_lock(&tq->tq_mutex);
			tq->tq_alive--;
			mtx_unlock(&tq->tq_mutex);
			return (ENOMEM);
		}
		thread_deallocate(th);
	}
	return (0);
}

static int
xg_tq_running(struct taskqueue *tq, struct task *t)
{
	for (int i = 0; i < tq->tq_nthreads; i++)
		if (tq->tq_running[i] == t)
			return (1);
	return (0);
}

int
taskqueue_enqueue_flags(struct taskqueue *tq, struct task *t, int flags)
{
	mtx_lock(&tq->tq_mutex);
	if (t->ta_pending != 0) {
		if (flags & TASKQUEUE_FAIL_IF_PENDING) {
			mtx_unlock(&tq->tq_mutex);
			return (EEXIST);
		}
		if (t->ta_pending < USHRT_MAX)
			t->ta_pending++;
		mtx_unlock(&tq->tq_mutex);
		return (0);
	}
	if ((flags & TASKQUEUE_FAIL_IF_CANCELING) && xg_tq_running(tq, t)) {
		/* fine to queue again while running; FreeBSD only refuses while a cancel is in progress */
	}
	STAILQ_INSERT_TAIL(&tq->tq_queue, t, ta_link);
	t->ta_pending = 1;
	cv_signal(&tq->tq_cv);
	mtx_unlock(&tq->tq_mutex);
	return (0);
}

int
taskqueue_enqueue(struct taskqueue *tq, struct task *t)
{
	return (taskqueue_enqueue_flags(tq, t, 0));
}

int
taskqueue_cancel(struct taskqueue *tq, struct task *t, u_int *pendp)
{
	int busy;

	mtx_lock(&tq->tq_mutex);
	if (t->ta_pending != 0)
		STAILQ_REMOVE(&tq->tq_queue, t, task, ta_link);
	if (pendp != NULL)
		*pendp = t->ta_pending;
	t->ta_pending = 0;
	busy = xg_tq_running(tq, t);
	mtx_unlock(&tq->tq_mutex);
	return (busy ? EBUSY : 0);
}

void
taskqueue_drain(struct taskqueue *tq, struct task *t)
{
	mtx_lock(&tq->tq_mutex);
	while (t->ta_pending != 0 || xg_tq_running(tq, t))
		cv_wait(&tq->tq_idle, &tq->tq_mutex);
	mtx_unlock(&tq->tq_mutex);
}

static int
xg_tq_busy(struct taskqueue *tq)
{
	for (int i = 0; i < tq->tq_nthreads; i++)
		if (tq->tq_running[i] != NULL)
			return (1);
	return (!STAILQ_EMPTY(&tq->tq_queue));
}

void
taskqueue_drain_all(struct taskqueue *tq)
{
	mtx_lock(&tq->tq_mutex);
	while (xg_tq_busy(tq))
		cv_wait(&tq->tq_idle, &tq->tq_mutex);
	mtx_unlock(&tq->tq_mutex);
}

int
taskqueue_poll_is_busy(struct taskqueue *tq, struct task *t)
{
	int r;

	mtx_lock(&tq->tq_mutex);
	r = t->ta_pending != 0 || xg_tq_running(tq, t);
	mtx_unlock(&tq->tq_mutex);
	return (r);
}

int
taskqueue_member(struct taskqueue *tq, struct thread *td)
{
	for (int i = 0; i < tq->tq_nthreads; i++)
		if (tq->tq_td[i] == td)
			return (1);
	return (0);
}

void
taskqueue_free(struct taskqueue *tq)
{
	mtx_lock(&tq->tq_mutex);
	tq->tq_exit = 1;
	cv_broadcast(&tq->tq_cv);
	while (tq->tq_alive > 0)
		cv_wait(&tq->tq_idle, &tq->tq_mutex);
	mtx_unlock(&tq->tq_mutex);
	cv_destroy(&tq->tq_cv);
	cv_destroy(&tq->tq_idle);
	mtx_destroy(&tq->tq_mutex);
	free(tq, M_XGTQ);
}

/*
 * ---- callouts ----
 * One queue in the order of the due times, served by one thread call. FreeBSD runs every callout that names no CPU on
 * one softclock thread, and no caller here names one. A callout is its own list entry, so a timer costs no allocation:
 * FreeBSD has no call that ends a callout, and with a thread call per callout every GPU request, which carries a
 * watchdog timer, left one behind. xg_co_mtx covers the queue and the callout that was taken off it, so a stop or a
 * drain finds a callout in one of the two places.
 */
#define XG_CO_WAIT	0	/* waits for its lock: the owner of that lock can still call it off */
#define XG_CO_OFF	1	/* called off while it waited, or its handler is done */
#define XG_CO_RUN	2	/* its handler runs, or is about to */

static struct callout_tailq xg_co_q = TAILQ_HEAD_INITIALIZER(xg_co_q);
static struct mtx xg_co_mtx;
static xg_call_t xg_co_call;
static struct callout *xg_co_cur;	/* taken off the queue and not finished */
static int xg_co_state;			/* XG_CO_* of xg_co_cur */
static int xg_co_drain;			/* somebody waits for the end of xg_co_cur: it may not be armed again */

/* xg_co_mtx is held, so the last call always has the time of the first entry */
static void
xg_callout_arm(sbintime_t when)
{
	sbintime_t d = when - xg_sbinuptime();
	unsigned long long iv;

	nanoseconds_to_absolutetime(d > 0 ? (unsigned long long)sbttons(d) : 0, &iv);
	thread_call_enter1_delayed(xg_co_call, NULL, mach_absolute_time() + iv + 1);	/* sbttons rounds down */
}

static void
xg_callout_run(void *p0, void *p1)
{
	struct callout *c;
	struct lock_object *lo;
	callout_func_t *fn;
	void *arg;
	int flags, go;

	xg_td_enter(XG_TD_MUST);	/* the threads of XNU's thread call pool come and go */
	mtx_lock_spin(&xg_co_mtx);
	while ((c = TAILQ_FIRST(&xg_co_q)) != NULL && c->c_time <= xg_sbinuptime()) {
		TAILQ_REMOVE(&xg_co_q, c, c_links.tqe);
		c->c_iflags &= ~CALLOUT_PENDING;
		fn = c->c_func;
		arg = c->c_arg;
		lo = c->c_lock;
		flags = c->c_flags;
		xg_co_cur = c;
		xg_co_state = lo != NULL ? XG_CO_WAIT : XG_CO_RUN;
		if (lo != NULL) {
			mtx_unlock_spin(&xg_co_mtx);
			xg_lock_acquire(lo);
			mtx_lock_spin(&xg_co_mtx);
		}
		go = xg_co_state != XG_CO_OFF;
		if (go)
			xg_co_state = XG_CO_RUN;
		mtx_unlock_spin(&xg_co_mtx);
		if (go)
			fn(arg);	/* c may be freed from here on */
		if (lo != NULL && !(go && (flags & CALLOUT_RETURNUNLOCKED))) {
			xg_co_state = XG_CO_OFF;	/* whoever gets the lock next finds nothing running */
			xg_lock_release(lo);
		}
		mtx_lock_spin(&xg_co_mtx);
		xg_co_cur = NULL;
		xg_co_drain = 0;
	}
	if (c != NULL)
		xg_callout_arm(c->c_time);
	mtx_unlock_spin(&xg_co_mtx);
	xg_td_leave();
}

void
callout_init(struct callout *c, int mpsafe)
{
	bzero(c, sizeof(*c));
	if (mpsafe)
		c->c_iflags |= CALLOUT_MPSAFE;
}

void
_callout_init_lock(struct callout *c, struct lock_object *lock, int flags)
{
	callout_init(c, 1);
	c->c_lock = lock;
	c->c_flags |= flags & (CALLOUT_RETURNUNLOCKED | CALLOUT_SHAREDLOCK);
}

int
callout_reset_sbt_on(struct callout *c, sbintime_t sbt, sbintime_t prec, callout_func_t *func, void *arg,
    int cpu, int flags)
{
	sbintime_t now = xg_sbinuptime(), when;
	struct callout *first, *it;
	int was = 0;

	if (flags & C_ABSOLUTE)
		when = sbt;
	else
		when = sbt > SBT_MAX - now ? SBT_MAX : now + sbt;
	mtx_lock_spin(&xg_co_mtx);
	if (xg_co_cur == c) {
		if (xg_co_state == XG_CO_WAIT) {	/* the caller has its lock: only the new time counts */
			xg_co_state = XG_CO_OFF;
			was = 1;
		}
		if (xg_co_drain) {
			mtx_unlock_spin(&xg_co_mtx);
			return (was);
		}
	}
	if (c->c_iflags & CALLOUT_PENDING) {
		TAILQ_REMOVE(&xg_co_q, c, c_links.tqe);
		was = 1;
	}
	c->c_func = func;
	c->c_arg = arg;
	c->c_time = when;
	c->c_iflags |= CALLOUT_PENDING;
	c->c_flags |= CALLOUT_ACTIVE;
	first = TAILQ_FIRST(&xg_co_q);
	if (first == NULL || when < first->c_time) {
		TAILQ_INSERT_HEAD(&xg_co_q, c, c_links.tqe);
		xg_callout_arm(when);
	} else {
		/*
		 * Behind the last entry that is not later. The search starts at the nearer end: a request's watchdog (20 s)
		 * belongs at the back, a forcewake timer (1 ms) at the front, and there can be hundreds of the former.
		 */
		it = TAILQ_LAST(&xg_co_q, callout_tailq);
		if (when - first->c_time < it->c_time - when)
			for (it = first; TAILQ_NEXT(it, c_links.tqe)->c_time <= when;)
				it = TAILQ_NEXT(it, c_links.tqe);
		else
			while (it->c_time > when)
				it = TAILQ_PREV(it, callout_tailq, c_links.tqe);
		TAILQ_INSERT_AFTER(&xg_co_q, it, c, c_links.tqe);
	}
	mtx_unlock_spin(&xg_co_mtx);
	return (was);
}

/* 1: called off before it ran; 0: it runs now; -1: it was not armed, or a drain waited for its end */
int
_callout_stop_safe(struct callout *c, int flags)
{
	int r = -1;

	mtx_lock_spin(&xg_co_mtx);
again:
	c->c_flags &= ~CALLOUT_ACTIVE;
	if (c->c_iflags & CALLOUT_PENDING) {	/* the thread call stays armed; it finds nothing due and looks again */
		TAILQ_REMOVE(&xg_co_q, c, c_links.tqe);
		c->c_iflags &= ~CALLOUT_PENDING;
		r = 1;
	}
	if (flags & CS_DRAIN) {
		if (xg_co_cur == c) {
			xg_co_drain = 1;
			mtx_unlock_spin(&xg_co_mtx);
			if (preemption_enabled())
				pause_sbt("cdrain", SBT_1MS, 0, 0);
			else
				DELAY(1);	/* an irq_work function runs in an RCU section, which turns it off here */
			mtx_lock_spin(&xg_co_mtx);
			goto again;	/* its handler may have ended long ago, and anybody could arm it since */
		}
	} else if (xg_co_cur == c && xg_co_state == XG_CO_WAIT) {
		xg_co_state = XG_CO_OFF;
		r = 1;
	} else if (xg_co_cur == c && xg_co_state == XG_CO_RUN)
		r = 0;
	mtx_unlock_spin(&xg_co_mtx);
	return (r);
}

/* the system "thread" taskqueue FreeBSD starts at boot, and what serves the callouts */
void
xg_task_init(void)
{
	mtx_init(&xg_co_mtx, "callout", NULL, MTX_SPIN);
	xg_co_call = thread_call_allocate_with_options(xg_callout_run, NULL, XG_TC_PRIORITY_KERNEL, XG_TC_OPTIONS_ONCE);
	if (xg_co_call == NULL)
		panic("xegfx: no thread call for the callouts");
	taskqueue_thread = xg_tq_create("thread taskq", M_WAITOK);
	taskqueue_start_threads(&taskqueue_thread, 1, PWAIT, "thread taskq");
}
