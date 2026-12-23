/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * taskqueue_free right after taskqueue_start_threads must wait for the worker that was just started, and it must run
 * the tasks that are still queued before it returns (taskqueue(9) does). The mocked kernel_thread_start only records
 * the worker; the test runs it when the freeing thread waits, like a second CPU would. The worker has a shadow (xg_td.h)
 * from before it first uses curthread, and gives it back as the last thing before it ends.
 */
// extract: shim/src/fbsd/xg_task.c xg_tq_worker taskqueue_start_threads taskqueue_free
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xg_td.h"

#define XG_TQ_THREADS 8
#define M_XGTQ 0
#define M_WAITOK 0
#define PWAIT 0
#define STAILQ_HEAD(n, t) struct { struct t *stqh_first, **stqh_last; }
#define STAILQ_EMPTY(h) ((h)->stqh_first == NULL)
#define STAILQ_FIRST(h) ((h)->stqh_first)
#define STAILQ_REMOVE_HEAD(h, f) ((h)->stqh_first = (h)->stqh_first->f)
struct task { struct task *ta_link; int ta_pending; void (*ta_func)(void *, int); void *ta_context; };
struct mtx { int locked; };
struct cv { int x; };
struct thread { int x; };
typedef void *xg_thread_t;
struct taskqueue {
	STAILQ_HEAD(, task) tq_queue;
	struct mtx tq_mutex;
	struct cv tq_cv, tq_idle;
	const char *tq_name;
	struct task *tq_running[XG_TQ_THREADS];
	struct thread *tq_td[XG_TQ_THREADS];
	int tq_nthreads, tq_alive, tq_exit;
};

struct xg_tq_arg { struct taskqueue *tq; int slot; };
static struct thread the_td;
#define curthread (&the_td)
static void *pending_arg;
static void (*pending_fn)(void *, int);
static int freed, ran_after_free, worker_runs, cv_wait_calls;
static struct taskqueue *tq_under_test;
static int in_worker, inside, outside;	/* outside: things a worker did without a shadow */
int xg_td_enter(int pid) { inside++; return pid == XG_TD_MUST ? 0 : EAGAIN; }
void xg_td_leave(void) { inside--; }
static void uses_curthread(void) { outside += in_worker && inside != 1; }

static void *malloc_(unsigned long n) { return calloc(1, n); }
#define malloc(n, t, f) malloc_(n)
static void
free_(void *p)
{
	uses_curthread();
	if (p == tq_under_test)
		freed = 1;
	else
		free(p);
}
#define free(p, t) free_(p)
static void mtx_lock(struct mtx *m) { uses_curthread(); m->locked++; }
static void mtx_unlock(struct mtx *m) { uses_curthread(); m->locked--; }
static void mtx_destroy(struct mtx *m) {}
static void cv_destroy(struct cv *c) {}
static void cv_broadcast(struct cv *c) {}
static void thread_terminate(void *t) { outside += inside != 0; }
static void *current_thread(void) { return 0; }
static void thread_deallocate(void *t) {}
static int
kernel_thread_start(void (*fn)(void *, int), void *arg, xg_thread_t *th)
{
	pending_fn = fn;
	pending_arg = arg;
	return 0;
}
static void
run_pending(void)
{
	void (*fn)(void *, int) = pending_fn;
	void *arg = pending_arg;

	pending_fn = NULL;
	if (fn != NULL) {
		if (freed)
			ran_after_free++;
		worker_runs++;
		in_worker = 1;
		fn(arg, 0);
		in_worker = 0;
	}
}
static void
cv_wait(struct cv *c, struct mtx *m)
{
	cv_wait_calls++;
	if (pending_fn == NULL) {
		printf("hang: cv_wait with nothing to run\n");
		exit(2);
	}
	run_pending();
}

#include "t_taskq_free.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

static int ran;
static void task_fn(void *ctx, int pending) { uses_curthread(); ran++; }

static struct taskqueue *
mk(void)
{
	struct taskqueue *tq = calloc(1, sizeof(*tq));

	tq->tq_queue.stqh_first = NULL;
	tq_under_test = tq;
	freed = ran_after_free = worker_runs = ran = 0;
	return tq;
}

int
main(void)
{
	struct taskqueue *tq;
	struct task t[3];

	/* free at once after the start: the worker is waited for and never runs on freed memory */
	tq = mk();
	CHECK(taskqueue_start_threads(&tq, 1, 0, "t") == 0);
	taskqueue_free(tq);
	CHECK(freed && ran_after_free == 0 && worker_runs == 1);

	/* three tasks queued when the queue is freed: all three run first */
	tq = mk();
	memset(t, 0, sizeof(t));
	for (int i = 0; i < 3; i++) {
		t[i].ta_func = task_fn;
		t[i].ta_pending = 1;
		t[i].ta_link = i < 2 ? &t[i + 1] : NULL;
	}
	tq->tq_queue.stqh_first = &t[0];
	CHECK(taskqueue_start_threads(&tq, 1, 0, "t") == 0);
	taskqueue_free(tq);
	CHECK(ran == 3 && freed && ran_after_free == 0);
	CHECK(inside == 0 && outside == 0);
	return bad;
}
