/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * Kernel threads that the shim starts and that end again (kthreads, group task queue workers) leave no shadow behind.
 * kthread_stop() frees the task_struct of its kthread, so that must never be one that an earlier thread used as current:
 * a late wakeup may still be on its way to it. Every XNU thread here is a host thread at an address of its own.
 */
// extract: shim/src/fbsd/xg_sched.c xg_sched_spin_lock xg_sched_spin_unlock xg_sched_tid_bucket xg_sched_td_register
// extract: shim/src/fbsd/xg_sched.c xg_sched_td_reset xg_sched_td_busy xg_sched_td_unregister_locked
// extract: shim/src/fbsd/xg_kern.c xg_spin_lock xg_spin_unlock xg_td_tab_lock xg_td_tab_unlock xg_td_hash xg_td_find
// extract: shim/src/fbsd/xg_kern.c xg_td_align xg_td_make xg_td_setup xg_td_take xg_td_drop xg_curthread xg_td_enter
// extract: shim/src/fbsd/xg_kern.c xg_td_leave critical_enter_KBI critical_exit_KBI
// extract: shim/src/fbsd/xg_sched.c kthread_exit xg_sched_kthread_start xg_sched_release kthread_add sched_add
// extract: shim/src/fbsd/xg_sched.c xg_sched_gtq_worker xg_sched_gtq_create xg_sched_gtq_wait xg_sched_gtq_busy
// extract: shim/src/fbsd/xg_sched.c grouptaskqueue_enqueue xg_sched_gtq_drain_all xg_sched_gtq_free
#include <pthread.h>
#include <stdarg.h>
#include "td_model.h"

#define KTHREADS 300
#define QUEUES 40
static struct xnu_thread mem[KTHREADS + QUEUES + 2];
static pthread_t host[KTHREADS + QUEUES];
static int started, taken = 2;

/* XNU's wait queues, with one lock for all */
static pthread_mutex_t wm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wc = PTHREAD_COND_INITIALIZER;
static struct waiter { void *ev; struct waiter *next; } *waiters;
static _Thread_local struct waiter self;
static void
assert_wait(void *ev, int how)
{
	pthread_mutex_lock(&wm);
	self = (struct waiter){ ev, waiters };
	waiters = &self;
	pthread_mutex_unlock(&wm);
}
static void assert_wait_deadline(void *ev, int how, unsigned long long t) { CHECK(!"nobody has to wait for a shadow here"); }
static int
thread_block(void *c)
{
	pthread_mutex_lock(&wm);
	while (self.ev != NULL)
		pthread_cond_wait(&wc, &wm);
	pthread_mutex_unlock(&wm);
	return (0);
}
#define XG_THREAD_AWAKENED 0
static void
thread_wakeup_prim(void *ev, int one, int r)
{
	pthread_mutex_lock(&wm);
	for (struct waiter **p = &waiters; *p != NULL;)
		if ((*p)->ev == ev) {
			(*p)->ev = NULL;
			*p = (*p)->next;
		} else {
			p = &(*p)->next;
		}
	pthread_cond_broadcast(&wc);
	pthread_mutex_unlock(&wm);
}

struct start { void (*fn)(void *, int); void *arg; struct xnu_thread *x; int cpu; };
static void *
host_main(void *p)
{
	struct start s = *(struct start *)p;

	free(p);
	my_cpu = s.cpu;
	born(s.x);
	s.fn(s.arg, 0);
	CHECK(!"a kernel thread returned");
	return (NULL);
}
static int
kernel_thread_start(void (*fn)(void *, int), void *arg, xg_thread_t *th)
{
	struct start *s = calloc(1, sizeof(*s));

	*s = (struct start){ fn, arg, &mem[taken++], 1 + started % (XG_MAXCPU - 1) };
	*th = s->x;
	return (pthread_create(&host[started++], NULL, host_main, s));
}
static void thread_deallocate(xg_thread_t t) {}
static void thread_set_thread_name(xg_thread_t t, const char *n) {}
static struct thread *xg_td_find(const void *k);
static void
thread_terminate(xg_thread_t t)
{
	CHECK(t == me && xg_td_find(me) == NULL && irq_off == 0);
	pthread_exit(NULL);
}
static void interrupt(void) {}

/* FreeBSD and LinuxKPI */
#define TDP_KTHREAD 0x200000
#define RFSTOPPED 0x20000
#define SRQ_HOLDTD 8
#define TASK_ENQUEUED 1
#define TASK_NOENQUEUE 2
#define XG_TD_XTHREAD(td) ((td)->td_emuldata)
#undef __unused
#define __unused __attribute__((unused))
#define mtx_owned(m) ((m)->taken)
static void thread_unlock(struct thread *td) {}
#define STAILQ_INIT(h) ((h)->stqh_first = NULL, (h)->stqh_last = &(h)->stqh_first)
#define STAILQ_EMPTY(h) ((h)->stqh_first == NULL)
#define STAILQ_FIRST(h) ((h)->stqh_first)
#define STAILQ_REMOVE_HEAD(h, f) do { if (((h)->stqh_first = (h)->stqh_first->f.stqe_next) == NULL) STAILQ_INIT(h); } while (0)
#define STAILQ_INSERT_TAIL(h, e, f) ((e)->f.stqe_next = NULL, *(h)->stqh_last = (e), (h)->stqh_last = &(e)->f.stqe_next)
struct gtask { struct { struct gtask *stqe_next; } ta_link; int ta_flags; void (*ta_func)(void *); void *ta_context; };
struct gtaskqueue {
	struct { struct gtask *stqh_first, **stqh_last; } tq_queue;
	struct gtask *tq_running;
	const char *tq_name;
	volatile u_int tq_lock;
	int tq_exit, tq_alive;
};
struct xg_sched_start { struct xg_sched_start *next; void (*func)(void *); void *arg; struct thread *td; volatile int go; };
static struct xg_sched_start *xg_sched_starts;
static volatile u_int xg_sched_start_lock;
static int freed;
static void
put_task_struct(struct task_struct *ts)
{
	if (__sync_sub_and_fetch(&ts->usage.counter, 1) == 0) {
		memset(ts, 0xdb, sizeof(*ts));
		__sync_fetch_and_add(&freed, 1);
	}
}
void kthread_exit(void);
#define malloc(n, type, flags) calloc(1, n)
#define free(p, type) (free)(p)

#include "t_td_kthread.inc"

/* linux_kthread_fn: a kthread that is told to stop leaves its task_struct to kthread_stop(), any other one frees it */
struct job { int stop; struct task_struct *volatile ts; };
static void
kthread_fn(void *arg)
{
	struct job *j = arg;
	struct thread *td = curthread;

	CHECK((td->td_pflags & TDP_KTHREAD) != 0 && strncmp(td->td_name, "kt ", 3) == 0 && td->td_critnest == 0);
	CHECK(td->td_lkpi_task != NULL && td->td_lkpi_task->task_thread == td && td->td_lkpi_task->usage.counter == 1);
	critical_enter_KBI();
	critical_exit_KBI();
	if (j->stop) {
		struct task_struct *ts = td->td_lkpi_task;

		td->td_lkpi_task = NULL;
		__atomic_store_n(&j->ts, ts, __ATOMIC_SEQ_CST);
	}
}

static volatile int gtasks;
static void
gtask_fn(void *arg)
{
	CHECK(use_current()->task_thread == curthread && curthread->td_locks == 0);
	__sync_fetch_and_add(&gtasks, 1);
}

int
main(void)
{
	static struct job jobs[KTHREADS];
	struct task_struct *seen[64] = { NULL };
	struct thread *td;
	int nseen = 0;

	born(&mem[0]);
	CHECK(xg_td_enter(XG_TD_MUST) == 0);
	for (int i = 0; i < KTHREADS; i++) {
		struct xnu_thread *creator = me;
		struct task_struct *ts;
		int k;

		/* linux_kthread_create and _setup_and_run */
		jobs[i].stop = i % 3 != 0;
		CHECK(kthread_add(kthread_fn, &jobs[i], NULL, &td, RFSTOPPED, 0, "kt %d", i) == 0);
		CHECK(td->td_lkpi_task == NULL && td != curthread);
		ts = calloc(1, sizeof(*ts));
		*ts = (struct task_struct){ td, { 1 }, { TASK_RUNNING }, td->td_tid, 0 };
		td->td_lkpi_task = ts;
		sched_add(td, 0);

		/* meanwhile a thread of some process comes in, waits for something, and goes */
		born(&mem[1]);
		CHECK(xg_td_enter(500) == 0);
		ts = use_current();
		CHECK(ts->task_thread == curthread && ts->pid == curthread->td_tid);
		for (k = 0; k < nseen && seen[k] != ts; k++)
			;
		if (k == nseen && nseen < 64)
			seen[nseen++] = ts;
		xg_td_leave();
		me = creator;

		/* kthread_stop */
		if (jobs[i].stop) {
			while (__atomic_load_n(&jobs[i].ts, __ATOMIC_SEQ_CST) == NULL)
				cpu_spinwait();
			put_task_struct(jobs[i].ts);
		}
	}
	for (int i = 0; i < QUEUES; i++) {
		struct xnu_thread *creator = me;
		struct gtaskqueue *q;
		struct gtask g = { .ta_func = gtask_fn };

		/* the worker starts at the address of a thread that ended with a lock in its name */
		born(&mem[taken]);
		CHECK(xg_td_enter(500) == 0);
		curthread->td_locks++;
		xg_td_leave();
		me = creator;
		q = xg_sched_gtq_create("gtq");
		CHECK(q != NULL && grouptaskqueue_enqueue(q, &g) == 0);
		xg_sched_gtq_free(q);
	}
	CHECK(gtasks == QUEUES);
	xg_td_leave();
	for (int i = 0; i < started; i++)
		pthread_join(host[i], NULL);
	CHECK(started == KTHREADS + QUEUES && slots_in_use() == 0 && xg_td_used == 0 && xg_sched_starts == NULL);
	CHECK(freed == KTHREADS && xg_td_lost == QUEUES && logged == 1);
	/* the tasks of the threads that came in are all still there */
	for (int k = 0; k < nseen; k++)
		CHECK(seen[k]->usage.counter == 1 && seen[k]->task_thread->td_lkpi_task == seen[k]);
	return (bad != 0);
}
