/*
 * XeGfx: FreeBSD kernel basics on XNU. curthread (a FreeBSD struct thread kept per XNU thread), CPU numbers,
 * per-CPU data blocks, critical sections, the clock globals and boot-arg tunables in place of the kernel environment.
 * <wtl> project: xegfx | author: watchthelight </wtl>
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kernel.h>
#include <sys/proc.h>
#include <sys/smp.h>
#include <sys/pcpu.h>
#include <sys/time.h>
#include <sys/malloc.h>
#include <machine/atomic.h>
#include "xg_xnu.h"
#include "xg_sched.h"
#include "xg_td.h"

int hz = 1000;
sbintime_t tick_sbt = SBT_1S / 1000;
int cold = 0;
int kdb_active = 0;
bool scheduler_stopped = false;
const char *panicstr = NULL;
int mp_ncpus = 1;
u_int mp_maxid = 0;
struct proc proc0;
extern struct mtx xg_thread_lock_mtx;
static struct ucred xg_cred0;
static unsigned long long xg_boot_abs;

/*
 * Thread shadows. curthread is the struct thread kept for the XNU thread that runs, found by the thread's address in the
 * table xg_td (open addressing). Who gets a shadow, and until when, is in docs/xg_sched.md.
 *
 * curthread reads the table without a lock, from any context. That is safe because a thread looks only for its own key,
 * which nobody else takes out while it lives, and because a removal leaves XG_TD_GONE wherever a probe for another key
 * passes. A shadow is never freed, as FreeBSD never frees a struct thread, so whoever is late still finds one.
 */
#define XG_TD_GONE	((void *)1)
static struct { void *key; struct thread *td; } xg_td[XG_TD_SLOTS];
CTASSERT(XG_TD_MAX <= XG_TD_SLOTS / 2);		/* a full table would have no end for a probe */
static volatile u_int xg_td_lock;		/* held with interrupts off, for every change to the table and to: */
static struct thread *xg_td_free[2];		/* [1]: with a task_struct */
static u_int xg_td_nfree, xg_td_used, xg_td_most, xg_td_users, xg_td_refused, xg_td_lost;
static u_short xg_td_share[256];		/* of xg_td_users, by the low byte of the pid */
static volatile u_int xg_td_kept;
static volatile u_int xg_td_reach;		/* how far behind its own slot a key was ever put: no probe goes further */
static struct thread *xg_td_intr[XG_MAXCPU];	/* for an interrupt on top of a thread that has no shadow */

/* what follows each shadow; crit is its thread's own lck_spin, held for the length of a critical section */
struct xg_td_more {
	xg_lck_spin_t		*crit;
	struct thread		*next;		/* free list */
	unsigned long long	xtid;		/* thread_tid(): XNU gives the address to another thread after this one */
	int			pid;		/* the process that is charged for it, negative for none */
	u_int			holds;		/* entries that have not left; a first curthread without one counts too */
};
#define XG_TD_MORE(td)	((struct xg_td_more *)((td) + 1))
#define XG_TD_CRIT(td)	(XG_TD_MORE(td)->crit)
static xg_lck_grp_t *xg_lck_grp;

static void
xg_spin_lock(volatile u_int *l)
{
	/* a CPU that waits only reads, so that it does not take the word away from the one that has the lock */
	while (*l != 0 || !atomic_cmpset_acq_int(l, 0, 1))
		cpu_spinwait();
}

static void
xg_spin_unlock(volatile u_int *l)
{
	atomic_store_rel_int(l, 0);
}

int
xg_curcpu(void)
{
	return (cpu_number());
}

static int
xg_td_tab_lock(void)
{
	int en = ml_set_interrupts_enabled(0);

	xg_spin_lock(&xg_td_lock);
	return (en);
}

static void
xg_td_tab_unlock(int en)
{
	xg_spin_unlock(&xg_td_lock);
	ml_set_interrupts_enabled(en);
}

static u_int
xg_td_hash(const void *k)
{
	/* the product's high bits: the low bits of a thread's address repeat from one zone chunk to the next */
	return ((u_int)(((uintptr_t)k * 0x9e3779b97f4a7c15ull) >> (64 - XG_TD_BITS)));
}

static struct thread *
xg_td_find(const void *k)
{
	void *sk;

	for (u_int i = 0, s = xg_td_hash(k); i <= xg_td_reach; i++, s = (s + 1) % XG_TD_SLOTS) {
		sk = (void *)atomic_load_acq_ptr((volatile uintptr_t *)&xg_td[s].key);
		if (sk == k)
			return (xg_td[s].td);
		if (sk == NULL)
			break;
	}
	return (NULL);
}

/* the low five bits of its address are flags in a lock word, and IOMallocZero promises nothing about them: + 31 bytes */
static struct thread *
xg_td_align(char *mem)
{
	return ((struct thread *)(((uintptr_t)mem + 31) & ~(uintptr_t)31));
}

static struct thread *
xg_td_make(void)
{
	const unsigned long bytes = sizeof(struct thread) + sizeof(struct xg_td_more) + 31;
	char *mem = IOMallocZero(bytes);
	struct thread *td = xg_td_align(mem);

	if (mem == NULL)
		return (NULL);
	if (xg_lck_grp == NULL)
		xg_lck_grp = lck_grp_alloc_init("xegfx", NULL);
	if ((XG_TD_CRIT(td) = lck_spin_alloc_init(xg_lck_grp, NULL)) == NULL) {
		IOFree(mem, bytes);
		return (NULL);
	}
	return (td);
}

static void
xg_td_setup(struct thread *td, const char *name)
{
	td->td_proc = &proc0;
	td->td_ucred = &xg_cred0;
	td->td_lock = &xg_thread_lock_mtx;
	td->td_priority = PUSER;
	strlcpy(td->td_name, name, sizeof(td->td_name));
}

/* gives thread k a shadow, a free one or a new one, when fewer than limit are in use */
static int
xg_td_take(void *k, u_int limit, int pid)
{
	unsigned long long xtid = thread_tid(k);
	u_short *share = pid >= 0 ? &xg_td_share[pid & 0xff] : NULL;
	struct thread *td, **fl;
	u_int i, s;
	int en;

	en = xg_td_tab_lock();
	if (xg_td_used >= limit || (share != NULL && *share >= XG_TD_PERPROC)) {
		xg_td_refused += pid >= 0;	/* the others wait and ask again, or panic in xg_curthread() */
		xg_td_tab_unlock(en);
		return (EAGAIN);
	}
	if (++xg_td_used > xg_td_most)
		xg_td_most = xg_td_used;
	if (share != NULL) {
		(*share)++;
		xg_td_users++;
	}
	/* kthread_stop() frees a kthread's task_struct, so it must not be one that others had (xg_sched_td_reset) */
	fl = &xg_td_free[pid != XG_TD_KTHREAD && xg_td_free[1] != NULL];
	if ((td = *fl) != NULL) {
		*fl = XG_TD_MORE(td)->next;
		xg_td_nfree--;
	}
	xg_td_tab_unlock(en);

	if (td == NULL && (td = xg_td_make()) == NULL) {
		en = xg_td_tab_lock();
		xg_td_used--;
		if (share != NULL) {
			(*share)--;
			xg_td_users--;
		}
		xg_td_tab_unlock(en);
		return (ENOMEM);
	}
	/* a thread that comes back has the same td_tid again: drm_auth.c knows the one that opened a file by it */
	xg_sched_td_reset(td, PID_MAX + 2 + (lwpid_t)(xtid % (INT_MAX - PID_MAX - 2)));
	xg_td_setup(td, "xnu");
	xg_sched_td_register(td);	/* tid lookup (tdfind) and proc0's thread list */
	XG_TD_MORE(td)->xtid = xtid;
	XG_TD_MORE(td)->pid = pid;
	XG_TD_MORE(td)->holds = 1;

	/* k has no entry yet: only the thread itself makes one, and an interrupt on it does not (xg_curthread) */
	en = xg_td_tab_lock();
	for (i = 0, s = xg_td_hash(k); xg_td[s].key != NULL && xg_td[s].key != XG_TD_GONE; i++, s = (s + 1) % XG_TD_SLOTS)
		;
	if (i > xg_td_reach)
		xg_td_reach = i;	/* before the key is there: only this thread looks for it */
	xg_td[s].td = td;
	atomic_store_rel_ptr((volatile uintptr_t *)&xg_td[s].key, (uintptr_t)k);
	xg_td_tab_unlock(en);
	return (0);
}

/* takes the shadow away from thread k; when something still refers to it, no other thread may have it */
static void
xg_td_drop(void *k, struct thread *td, int busy)
{
	struct xg_td_more *m = XG_TD_MORE(td);
	struct thread **fl;
	u_int s;
	int en;

	en = xg_td_tab_lock();
	fl = &xg_td_free[td->td_lkpi_task != NULL];
	for (s = xg_td_hash(k); xg_td[s].key != k; s = (s + 1) % XG_TD_SLOTS)
		;
	atomic_store_rel_ptr((volatile uintptr_t *)&xg_td[s].key, (uintptr_t)XG_TD_GONE);
	/* no key's probe goes on past a slot that has an empty one behind it, so such marks are empty slots again */
	if (xg_td[(s + 1) % XG_TD_SLOTS].key == NULL)
		for (; xg_td[s].key == XG_TD_GONE; s = (s - 1) % XG_TD_SLOTS)
			atomic_store_rel_ptr((volatile uintptr_t *)&xg_td[s].key, 0);
	xg_td_used--;
	if (m->pid >= 0) {
		xg_td_share[m->pid & 0xff]--;
		xg_td_users--;
	}
	td->td_tid = -1;		/* tdfind passes it over */
	if (busy) {
		xg_td_lost++;
	} else {
		m->next = *fl;
		*fl = td;
		xg_td_nfree++;
	}
	xg_td_tab_unlock(en);
}

struct thread *
xg_curthread(void)
{
	void *k = current_thread();
	struct thread *td = xg_td_find(k);

	if (td != NULL)
		return (td);
	/* the thread below may be on its way in or out, or have nothing to do with the driver */
	if (ml_at_interrupt_context())
		return (xg_td_intr[cpu_number()]);
	/* a thread that XNU made and that has not entered, such as an interrupt's work loop: it keeps the shadow */
	if (xg_td_take(k, XG_TD_MAX, XG_TD_MUST) != 0)
		panic("xegfx: no thread shadow, %u in use", xg_td_used);
	return (xg_td_find(k));
}

int
xg_td_enter(int pid)
{
	void *k = current_thread();
	struct thread *td = xg_td_find(k);
	unsigned long long ms;
	int error;

	if (td != NULL && XG_TD_MORE(td)->xtid == thread_tid(k)) {
		XG_TD_MORE(td)->holds++;
		return (0);
	}
	if (td != NULL)		/* it was a dead thread's, and XNU gave the address to this one */
		xg_td_drop(k, td, xg_sched_td_busy(td));
	while ((error = xg_td_take(k, pid >= 0 ? XG_TD_USER : XG_TD_WAIT, pid)) != 0 && pid < 0) {
		nanoseconds_to_absolutetime(1000000, &ms);
		assert_wait_deadline(xg_td_free, XG_THREAD_UNINT, mach_absolute_time() + ms);
		thread_block(NULL);
	}
	return (error);
}

void
xg_td_leave(void)
{
	void *k = current_thread();
	struct thread *td = xg_td_find(k);

	/* a kernel thread that ends without having used curthread has none */
	if (td == NULL || XG_TD_MORE(td)->holds == 0 || --XG_TD_MORE(td)->holds != 0)
		return;
	if (xg_sched_td_busy(td)) {
		/* a lock names its owner by the shadow's address; it stays this thread's until it leaves without one */
		if (atomic_fetchadd_int(&xg_td_kept, 1) == 0)
			printf("xegfx: thread %d left the driver holding %d locks, critical section %u: "
			    "it keeps its shadow\n", td->td_tid, td->td_locks, td->td_critnest);
		return;
	}
	xg_td_drop(k, td, 0);
}

void
xg_td_diag(char *buf, unsigned long len)
{
	snprintf(buf, len, "in use %u (%u by kernel threads), most %u, free %u; refused %u, left busy %u, lost %u",
	    xg_td_used, xg_td_used - xg_td_users, xg_td_most, xg_td_nfree, xg_td_refused, xg_td_kept, xg_td_lost);
}

void
thread_reap_barrier(void)
{
}

/* per-CPU copies of a DPCPU variable, made on first use from the variable's initial value */
#define XG_DPCPU_MAX 128
static struct { const void *tmpl; void *blk; } xg_dpcpu[XG_DPCPU_MAX];
static volatile u_int xg_dpcpu_lock;

void *
xg_dpcpu_block(const void *tmpl, unsigned long size)
{
	void *blk = NULL, *mine;
	int en, i;

	en = ml_set_interrupts_enabled(0);	/* the owner of this lock must not be switched out, see xg_mem.c */
	xg_spin_lock(&xg_dpcpu_lock);
	for (i = 0; i < XG_DPCPU_MAX && xg_dpcpu[i].tmpl != NULL; i++)
		if (xg_dpcpu[i].tmpl == tmpl) {
			blk = xg_dpcpu[i].blk;
			break;
		}
	xg_spin_unlock(&xg_dpcpu_lock);
	ml_set_interrupts_enabled(en);
	if (blk != NULL)
		return (blk);
	mine = IOMallocZero(size * XG_MAXCPU);
	if (mine == NULL)
		panic("xegfx: no memory for per-CPU data");
	for (int c = 0; c < XG_MAXCPU; c++)
		memcpy((char *)mine + c * size, tmpl, size);
	en = ml_set_interrupts_enabled(0);
	xg_spin_lock(&xg_dpcpu_lock);
	for (i = 0; i < XG_DPCPU_MAX && xg_dpcpu[i].tmpl != NULL; i++)
		if (xg_dpcpu[i].tmpl == tmpl)
			break;
	if (i == XG_DPCPU_MAX)
		panic("xegfx: too many DPCPU variables");
	if (xg_dpcpu[i].tmpl == NULL) {
		xg_dpcpu[i].blk = mine;
		xg_dpcpu[i].tmpl = tmpl;
	}
	blk = xg_dpcpu[i].blk;
	xg_spin_unlock(&xg_dpcpu_lock);
	ml_set_interrupts_enabled(en);
	if (blk != mine)	/* another thread was first */
		IOFree(mine, size * XG_MAXCPU);
	return (blk);
}

/* critical sections: no preemption, so the current CPU (and its DPCPU data) stays put. Holding the thread's own,
 * never contended lck_spin is how a kext turns preemption off; sleeping inside one panics, as it should. */
void
critical_enter_KBI(void)
{
	struct thread *td = curthread;

	if (td->td_critnest++ == 0)
		lck_spin_lock(XG_TD_CRIT(td));
}

void
critical_exit_KBI(void)
{
	struct thread *td = curthread;

	/* the count drops after the unlock: the interrupt filter nests on this shadow and must not lock a held lock */
	if (td->td_critnest == 1)
		lck_spin_unlock(XG_TD_CRIT(td));
	td->td_critnest--;
}

/* per CPU: since when and from where interrupts are off in a spin section or the interrupt filter (I-116 watchdog) */
struct xg_irqoff xg_irqoff[XG_IRQOFF_CPUS];

void
xg_irqoff_mark(int what, const void *pc)
{
	int c = cpu_number();

	if (c < XG_IRQOFF_CPUS) {
		xg_irqoff[c].pc = (uintptr_t)pc;
		xg_irqoff[c].what = what;
		xg_irqoff[c].t0 = mach_absolute_time();
	}
}

void
xg_irqoff_clear(void)
{
	int c = cpu_number();

	if (c < XG_IRQOFF_CPUS)
		xg_irqoff[c].t0 = 0;
}

void
spinlock_enter(void)
{
	struct thread *td = curthread;

	if (td->td_md.md_spinlock_count++ == 0) {
		td->td_md.md_saved_flags = ml_set_interrupts_enabled(0);
		xg_irqoff_mark(1, __builtin_return_address(0));
	}
	critical_enter_KBI();
}

void
spinlock_exit(void)
{
	struct thread *td = curthread;

	critical_exit_KBI();
	if (--td->td_md.md_spinlock_count == 0) {
		xg_irqoff_clear();
		ml_set_interrupts_enabled((int)td->td_md.md_saved_flags);
	}
}

/* time: FreeBSD's ticks and LinuxKPI's jiffies are read through these (shim sys/kernel.h, linux/jiffies.h) */
static unsigned long long
xg_uptime_ns(void)
{
	unsigned long long ns;

	absolutetime_to_nanoseconds(mach_absolute_time() - xg_boot_abs, &ns);
	return (ns);
}

int
xg_ticks(void)
{
	return ((int)(xg_uptime_ns() / (1000000000ull / hz)));
}

unsigned long
xg_jiffies(void)
{
	return ((unsigned long)(xg_uptime_ns() / (1000000000ull / hz)));
}

sbintime_t
xg_sbinuptime(void)
{
	return (nstosbt(xg_uptime_ns()));
}

void
getnanouptime(struct timespec *ts)
{
	unsigned long long ns = xg_uptime_ns();

	ts->tv_sec = ns / 1000000000ull;
	ts->tv_nsec = ns % 1000000000ull;
}

void
DELAY(int usec)
{
	if (usec > 0)
		IODelay((unsigned)usec);
}

/* tunables come from boot-args: "hw.i915kms.enable_guc=2" is passed as i915kms.enable_guc=2 */
static const char *
xg_tunable(const char *name)
{
	if (strncmp(name, "hw.", 3) == 0)
		return (name + 3);
	return (name);
}

/*
 * debug.xegfx_env (set by the xe-guard before a stage) overrides boot-args, so one boot can try several settings:
 * space-separated name=value pairs under the same names as the boot-args.
 */
extern char xg_env[];

static int
xg_env_lookup(const char *name, char *buf, size_t len)
{
	const char *key = xg_tunable(name), *p = xg_env;
	size_t kl = strlen(key), n;

	while (*p) {
		while (*p == ' ')
			p++;
		if (strncmp(p, key, kl) == 0 && p[kl] == '=') {
			p += kl + 1;
			for (n = 0; n + 1 < len && p[n] && p[n] != ' '; n++)
				buf[n] = p[n];
			buf[n] = 0;
			return (1);
		}
		while (*p && *p != ' ')
			p++;
	}
	return (0);
}

int
getenv_int(const char *name, int *data)
{
	char buf[32];
	int v;

	if (xg_env_lookup(name, buf, sizeof(buf))) {
		*data = (int)strtol(buf, NULL, 0);
		return (1);
	}
	if (!PE_parse_boot_argn(xg_tunable(name), &v, sizeof(v)))
		return (0);
	*data = v;
	return (1);
}

int
getenv_long(const char *name, long *data)
{
	char buf[32];
	long v;

	if (xg_env_lookup(name, buf, sizeof(buf))) {
		*data = strtol(buf, NULL, 0);
		return (1);
	}
	if (!PE_parse_boot_argn(xg_tunable(name), &v, sizeof(v)))
		return (0);
	*data = v;
	return (1);
}

char *
kern_getenv(const char *name)
{
	char buf[128];
	char *s;
	size_t n;

	/* the _str variant: PE_parse_boot_argn stores a numeric value in binary */
	if (!xg_env_lookup(name, buf, sizeof(buf)) && !PE_parse_boot_arg_str(xg_tunable(name), buf, sizeof(buf)))
		return (NULL);
	n = strnlen(buf, sizeof(buf) - 1) + 1;
	s = malloc(n, M_TEMP, M_WAITOK);
	memcpy(s, buf, n - 1);
	s[n - 1] = 0;
	return (s);
}

void
freeenv(char *env)
{
	free(env, M_TEMP);
}

void
arc4random_buf(void *p, size_t n)
{
	read_random(p, (unsigned)n);
}

uint32_t
arc4random_uniform(uint32_t bound)
{
	uint32_t r, min;

	if (bound < 2)
		return (0);
	min = -bound % bound;
	do
		read_random(&r, sizeof(r));
	while (r < min);
	return (r % bound);
}

/* the shim's start: clock base and CPU counts, before any SYSINIT runs */
void
xg_kern_init(void)
{
	/* ktime counts from boot (mach_absolute_time), not from kext load; syncobj wait deadlines from userspace are
	 * rebased onto it in xg_fd.cpp */
	xg_boot_abs = 0;
	mp_ncpus = (int)real_ncpus;
	mp_maxid = mp_ncpus - 1;
	if (mp_ncpus > XG_MAXCPU)
		panic("xegfx: %d CPUs, XG_MAXCPU is %d", mp_ncpus, XG_MAXCPU);
	CPU_ZERO(&all_cpus);
	for (int i = 0; i < mp_ncpus; i++)
		CPU_SET(i, &all_cpus);
	proc0.p_pid = 0;
	strlcpy(proc0.p_comm, "kernel", sizeof(proc0.p_comm));
	for (int i = 0; i < mp_ncpus; i++) {
		struct thread *td = xg_td_make();

		if (td == NULL)
			panic("xegfx: no memory for the interrupt shadows");
		xg_td_setup(td, "interrupt");
		/* preemption is off already, so its critical sections need no lock: the count never falls to 0 */
		td->td_critnest = td->td_intr_nesting_level = td->td_no_sleeping = 1;
		xg_td_intr[i] = td;
	}
}
