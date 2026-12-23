/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * For the tests of the thread shadows (t_td_*.c): FreeBSD's struct thread cut down to the fields the shim's code uses, in
 * their real order, xg_kern.c's table, and XNU threads and interrupts to run the real functions on. An XNU thread here is
 * an address, which goes to a new thread when it ends, and an id, which is never used again. The host thread that runs
 * stands for the CPU: it switches XNU threads by setting "me".
 */
#include <errno.h>
#include <limits.h>
#include <sched.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include "xg_td.h"

#undef LIST_HEAD
#undef LIST_ENTRY
#undef TAILQ_ENTRY
#define LIST_ENTRY(t) struct { struct t *le_next, **le_prev; }
#define TAILQ_ENTRY(t) struct { struct t *tqe_next, **tqe_prev; }
#define LIST_INSERT_HEAD(h, e, f) do { \
	if (((e)->f.le_next = (h)->lh_first) != NULL) \
		(h)->lh_first->f.le_prev = &(e)->f.le_next; \
	(h)->lh_first = (e); \
	(e)->f.le_prev = &(h)->lh_first; \
} while (0)
#define LIST_REMOVE(e, f) do { \
	if ((e)->f.le_next != NULL) \
		(e)->f.le_next->f.le_prev = (e)->f.le_prev; \
	*(e)->f.le_prev = (e)->f.le_next; \
} while (0)
#define LIST_FOREACH(v, h, f) for ((v) = (h)->lh_first; (v) != NULL; (v) = (v)->f.le_next)
#define TAILQ_REMOVE(h, e, f) do { \
	if ((e)->f.tqe_next != NULL) \
		(e)->f.tqe_next->f.tqe_prev = (e)->f.tqe_prev; \
	else \
		(h)->tqh_last = (e)->f.tqe_prev; \
	*(e)->f.tqe_prev = (e)->f.tqe_next; \
} while (0)

typedef int32_t lwpid_t;
#define PID_MAX 99999
#define PUSER 224
#define XG_MAXCPU 32
struct mtx { int taken; };
struct ucred { int x; };
typedef struct { int counter; } atomic_t;
struct task_struct { struct thread *task_thread; atomic_t usage, state; pid_t pid; int bsd_interrupt_value; };
#define atomic_read(a) __atomic_load_n(&(a)->counter, __ATOMIC_SEQ_CST)
#define TASK_RUNNING 0
#define set_task_state(t, s) ((t)->state.counter = (s))
typedef struct { int bits; } sigset_model;
#define SIGEMPTYSET(s) ((s).bits = 0)
struct thread {
	struct mtx	*td_lock;
	struct proc	*td_proc;
	TAILQ_ENTRY(thread) td_plist;
	LIST_ENTRY(thread) td_hash;
	lwpid_t		td_tid;
	sigset_model	td_siglist;
#define td_startzero td_flags
	int		td_flags, td_pflags, td_locks, td_intr_nesting_level, td_pinned;
	struct ucred	*td_ucred;
	char		td_name[20];
	u_int		td_no_sleeping;
	u_char		td_priority;
#define td_endcopy td_critnest
	volatile u_int	td_critnest;
	void		*td_emuldata;
	struct task_struct *td_lkpi_task;
	void		*held_by;	/* the test's own: the XNU thread this is the shadow of now */
};
struct proc { struct { struct thread *tqh_first, **tqh_last; } p_threads; int p_numthreads; pid_t p_pid; char p_comm[20]; };
#define __rangeof(t, s, e) (offsetof(t, e) - offsetof(t, s))
#define PROC_LOCK(p) ((void)(p), (void)curthread)	/* a mutex: it asks for curthread */
#define PROC_UNLOCK(p) ((void)(p), (void)curthread)

static _Thread_local u_int slots_read;	/* only the search for a key reads this way */
#define atomic_load_acq_ptr(p) (slots_read++, __atomic_load_n(p, __ATOMIC_ACQUIRE))
#define atomic_store_rel_ptr(p, v) (maybe_interrupt(), __atomic_store_n(p, v, __ATOMIC_RELEASE))
#define atomic_store_rel_int(p, v) __atomic_store_n(p, v, __ATOMIC_RELEASE)
#define atomic_cmpset_acq_int(p, o, n) __sync_bool_compare_and_swap(p, o, n)
#define atomic_fetchadd_int(p, v) __sync_fetch_and_add(p, v)
#define cpu_spinwait() sched_yield()
#undef strlcpy
#define strlcpy(d, s, n) snprintf(d, n, "%s", s)

static int bad;
#define CHECK(c) do { \
	if (!(c)) { \
		fprintf(stderr, "check failed: %s (line %d)\n", #c, __LINE__); \
		if (++bad > 20) \
			exit(1); \
	} \
} while (0)
/* a panic of the shim ends the test, except where one is expected; said is the last line it logged */
static void (*on_panic)(void);
static char said[200];
static int logged;
#define panic(...) do { \
	snprintf(said, sizeof(said), __VA_ARGS__); \
	if (on_panic != NULL) \
		on_panic(); \
	fprintf(stderr, "panic: %s\n", said); \
	exit(1); \
} while (0)
#define printf(...) (logged++, snprintf(said, sizeof(said), __VA_ARGS__))

/* ---- XNU ---- */
typedef struct xnu_thread { unsigned long long id; char size[2712]; } *xg_thread_t;	/* about the real size */
static _Thread_local struct xnu_thread *me;
static _Thread_local volatile int my_cpu, irq_off, irq_depth, irq_waits;
static int irq_always;			/* one at every call into XNU, else only when irq_waits is set */
static void interrupt(void);		/* the test's interrupt handler */
static void
take_interrupt(void)
{
	irq_waits = 0;
	irq_depth++;
	irq_off++;
	interrupt();
	irq_off--;
	irq_depth--;
}
static void
maybe_interrupt(void)
{
	if ((irq_always || irq_waits) && irq_off == 0 && irq_depth == 0)
		take_interrupt();
}
static int
ml_set_interrupts_enabled(int on)
{
	int was = irq_off == 0;

	maybe_interrupt();
	irq_off = !on;
	maybe_interrupt();
	return (was);
}
static int ml_at_interrupt_context(void) { return (irq_depth != 0); }
static xg_thread_t current_thread(void) { maybe_interrupt(); return (me); }
static int cpu_number(void) { return (my_cpu); }
static unsigned long long thread_tid(xg_thread_t t) { maybe_interrupt(); return (t->id); }
static unsigned long long mach_absolute_time(void) { return (1); }
static void nanoseconds_to_absolutetime(unsigned long long ns, unsigned long long *t) { *t = ns; }
#define XG_THREAD_UNINT 0

static int mallocs, frees, refuse_mallocs, refuse_locks;
#define SIZE_OF(p) (((unsigned long *)(p))[-1])	/* in the bytes before a block; 0 when it was given back */
static void *
IOMallocZero(unsigned long n)
{
	void *p;

	if (refuse_mallocs)
		return (NULL);
	CHECK(irq_off == 0 && irq_depth == 0);	/* it can sleep */
	__sync_fetch_and_add(&mallocs, 1);
	p = (void *)((((uintptr_t)calloc(1, n + 48) + 31) & ~(uintptr_t)31) + 16);	/* aligned to 16 and no more */
	SIZE_OF(p) = n;
	return (p);
}
static void
IOFree(void *p, unsigned long n)
{
	CHECK(((uintptr_t)p & 31) == 16 && SIZE_OF(p) == n);	/* the address and the size of IOMallocZero */
	SIZE_OF(p) = 0;
	__sync_fetch_and_add(&frees, 1);
}
typedef struct { int x; } xg_lck_grp_t;
typedef struct { volatile int held; } xg_lck_spin_t;
static xg_lck_grp_t the_grp;
static xg_lck_grp_t *lck_grp_alloc_init(const char *n, void *a) { return (&the_grp); }
static xg_lck_spin_t *
lck_spin_alloc_init(xg_lck_grp_t *g, void *a)
{
	return (refuse_locks ? NULL : calloc(1, sizeof(xg_lck_spin_t)));
}
static void lck_spin_lock(xg_lck_spin_t *l) { CHECK(l->held == 0); l->held = 1; }
static void lck_spin_unlock(xg_lck_spin_t *l) { CHECK(l->held == 1); l->held = 0; }

/* ---- xg_kern.c and xg_sched.c: what the functions work on ---- */
static struct proc proc0 = { { NULL, &proc0.p_threads.tqh_first } };
static struct mtx xg_thread_lock_mtx;
static struct ucred xg_cred0;
static unsigned real_ncpus = XG_MAXCPU, mp_maxid;
static int mp_ncpus, all_cpus;
static unsigned long long xg_boot_abs;
#define CPU_ZERO(s) (*(s) = 0)
#define CPU_SET(i, s) ((void)(i), (void)(s))
void xg_kern_init(void);
#define XG_TD_GONE	((void *)1)
static struct { void *key; struct thread *td; } xg_td[XG_TD_SLOTS];
static volatile u_int xg_td_lock;
static struct thread *xg_td_free[2];
static u_int xg_td_nfree, xg_td_used, xg_td_most, xg_td_users, xg_td_refused, xg_td_lost;
static u_short xg_td_share[256];
static volatile u_int xg_td_kept, xg_td_reach;
static struct thread *xg_td_intr[XG_MAXCPU];
struct xg_td_more {
	xg_lck_spin_t		*crit;
	struct thread		*next;
	unsigned long long	xtid;
	int			pid;
	u_int			holds;
};
#define XG_TD_MORE(td)	((struct xg_td_more *)((td) + 1))
#define XG_TD_CRIT(td)	(XG_TD_MORE(td)->crit)
static xg_lck_grp_t *xg_lck_grp;
#define XG_TID_BUCKETS 256
static struct { struct thread *lh_first; } xg_sched_tidhash[XG_TID_BUCKETS];
static volatile u_int xg_sched_reg_lock;
static void xg_sched_init(void) {}
void xg_sched_td_register(struct thread *td);
void xg_sched_td_reset(struct thread *td, int tid);
int xg_sched_td_busy(struct thread *td);
struct thread *xg_curthread(void);
#define curthread xg_curthread()
void critical_enter_KBI(void);
void critical_exit_KBI(void);

/* a new XNU thread at t */
static void
born(struct xnu_thread *t)
{
	static unsigned long long last = 1000;

	t->id = __sync_add_and_fetch(&last, 1);
	me = t;
}

/*
 * What an interrupt does with curthread, at any instant of a thread that comes in, goes out or has nothing to do with the
 * driver: it gets the thread's shadow or, when the thread has none, the CPU's own, and takes nothing from the table.
 */
static int irqs_on_thread, irqs_on_cpu;
static void
use_curthread_in_interrupt(void)
{
	u_int used = xg_td_used, nest;
	int m = mallocs;
	struct thread *td = curthread;

	/* or that of a thread that ended with a lock, when this one has its address and has not entered yet */
	CHECK(td != NULL && curthread == td);
	CHECK(td == xg_td_intr[my_cpu] || XG_TD_MORE(td)->xtid == me->id || XG_TD_MORE(td)->holds == 0);
	nest = td->td_critnest;
	critical_enter_KBI();
	CHECK(td->td_critnest == nest + 1);
	critical_exit_KBI();
	CHECK(td->td_critnest == nest);
	if (td == xg_td_intr[my_cpu]) {
		CHECK(nest == 1 && td->td_intr_nesting_level == 1 && td->td_no_sleeping == 1);
		__sync_fetch_and_add(&irqs_on_cpu, 1);
	} else {
		__sync_fetch_and_add(&irqs_on_thread, 1);
	}
	if (irq_always)		/* one host thread only, so nobody else counts, and a lock that is held was held below */
		CHECK(xg_td_used == used && mallocs == m && xg_td_lock == 0);
}

static int
slots_in_use(void)
{
	int n = 0;

	for (u_int i = 0; i < XG_TD_SLOTS; i++)
		n += xg_td[i].key != NULL;
	return (n);
}

/* what the driver does with current: a task_struct is made on first use and stays with the shadow */
static struct task_struct *
use_current(void)
{
	struct thread *td = curthread;

	if (td->td_lkpi_task == NULL) {
		td->td_lkpi_task = calloc(1, sizeof(struct task_struct));
		*td->td_lkpi_task = (struct task_struct){ td, { 1 }, { TASK_RUNNING }, td->td_tid, 0 };
	}
	return (td->td_lkpi_task);
}
