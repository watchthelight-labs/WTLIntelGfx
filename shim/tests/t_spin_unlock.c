/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * XNU switches threads inside the call that turns preemption back on, when a thread that should run at once became
 * runnable meanwhile. In spin_unlock() the mutex has to be free by then: a thread that is switched out while it owns
 * one leaves every thread that wants it inside another spinlock spinning with preemption off until it runs again.
 * The real macro, mutex, pin and critical section run here on a model of XNU's preemption count.
 */
// extract: shim/src/fbsd/xg_kern.c critical_enter_KBI critical_exit_KBI
// extract: shim/src/fbsd/xg_sched.c xg_sched_pin xg_sched_unpin
// extract: shim/src/fbsd/xg_lock.c xg_sq_hash xg_sq_lock xg_sq_unlock xg_wake_all xg_own xg_disown
// extract: shim/src/fbsd/xg_lock.c __mtx_lock_flags __mtx_unlock_flags _mtx_trylock_flags_
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>

/* FreeBSD: sys/mutex.h, sys/lock.h */
#define MTX_UNOWNED 0
#define MTX_RECURSED 1
#define MTX_WAITERS 2
#define MTX_FLAGMASK 7
#define MTX_RECURSE 1
#define LO_RECURSABLE 0x10
struct lock_object { const char *lo_name; u_int lo_flags; };
struct mtx { struct lock_object lock_object; volatile uintptr_t mtx_lock; int mtx_recurse; };
#define mtxlock2mtx(c) ((struct mtx *)((char *)(uintptr_t)(c) - offsetof(struct mtx, mtx_lock)))
#define mtx_lock(m) __mtx_lock_flags(&(m)->mtx_lock, 0, __FILE__, __LINE__)
#define mtx_unlock(m) __mtx_unlock_flags(&(m)->mtx_lock, 0, __FILE__, __LINE__)
#define mtx_trylock(m) _mtx_trylock_flags_(&(m)->mtx_lock, 0, __FILE__, __LINE__)

struct thread { int td_critnest, td_pinned, td_locks; char crit[16]; };
static struct thread self __attribute__((aligned(16))), *curthread = &self;
#define XG_TD_CRIT(td) ((void *)(td)->crit)
#define panic(...) (printf(__VA_ARGS__), printf("\n"), exit(1))
#define cpu_spinwait() ((void)0)
#define atomic_interrupt_fence() __asm__ __volatile__("" ::: "memory")
static int cas(volatile uintptr_t *p, uintptr_t o, uintptr_t n) { return __sync_bool_compare_and_swap(p, o, n); }
#define atomic_cmpset_acq_ptr cas
#define atomic_cmpset_rel_ptr cas
#define atomic_cmpset_ptr cas
#define atomic_store_rel_ptr(p, v) (*(p) = (v))
#define atomic_set_ptr(p, v) (*(p) |= (v))
#define atomic_clear_ptr(p, v) (*(p) &= ~(uintptr_t)(v))
#define atomic_cmpset_acq_int(p, o, n) __sync_bool_compare_and_swap(p, o, n)
#define atomic_store_rel_int(p, v) (*(p) = (v))
#define atomic_subtract_int(p, v) __sync_fetch_and_sub(p, v)
#define XG_SPIN_TRIES 256
#define XG_SQ_BUCKETS 512
static struct { volatile u_int lock; } xg_sq[XG_SQ_BUCKETS];
struct xg_spin { unsigned long long t0; u_int n; int counted; };
static void xg_spin_note(struct xg_spin *s, const char *kind, const char *name, const char *file, int line,
    unsigned long owner) { panic("%s: nobody else is here, this would spin for ever", kind); }
static int xg_block(const volatile void *chain, const volatile void *ev, int intr, long long t) { panic("blocked"); }
#define XG_THREAD_AWAKENED 0

static struct mtx a = { { "a", 0 }, MTX_UNOWNED, 0 }, b = { { "b", 0 }, MTX_UNOWNED, 0 };
static int owned(const struct mtx *m) { return (m->mtx_lock & ~(uintptr_t)MTX_FLAGMASK) == (uintptr_t)&self; }

/* XNU: disable_preemption() counts; enable_preemption() switches at 0 when AST_URGENT is set (kernel_preempt_check) */
static int level, urgent, switches, held, wakeups, bad_wakeups;
static void lck_spin_lock(void *l) { level++; }
static void
lck_spin_unlock(void *l)
{
	if (--level != 0 || !urgent)
		return;
	urgent = 0;
	switches++;
	held += owned(&a) + owned(&b);
}
/* a waiter of high priority becomes runnable: the lock must be free and the waker still on its CPU */
static void
thread_wakeup_prim(void *ev, int one, int result)
{
	wakeups++;
	bad_wakeups += level == 0 || owned(&a) || owned(&b);
	urgent = 1;
}

#define critical_enter() critical_enter_KBI()
#define critical_exit() critical_exit_KBI()
#include "t_spin_unlock.inc"
#define local_bh_disable() xg_sched_pin()	/* FreeBSD: sched_pin() in linux_tasklet.c */
#define local_bh_enable() xg_sched_unpin()

#pragma clang diagnostic ignored "-Winclude-next-absolute-path"
#include "../include/linux/spinlock.h"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

/* one switch since the last call, nothing owned then or now, every count back at zero */
static void
once(int line)
{
	if (switches != 1 || held != 0 || level != 0 || self.td_critnest != 0 || self.td_pinned != 0 || self.td_locks != 0 ||
	    a.mtx_lock != MTX_UNOWNED || b.mtx_lock != MTX_UNOWNED) {
		printf("check failed: line %d: %d switches, %d locks owned at that time, level %d, critnest %d, pinned %d\n",
		    line, switches, held, level, self.td_critnest, self.td_pinned);
		bad = 1;
	}
	switches = held = 0;
}

int
main(void)
{
	unsigned long flags;

	spin_lock(&a);
	CHECK(owned(&a) && level == 1 && self.td_critnest == 1);
	urgent = 1;
	spin_unlock(&a);
	once(__LINE__);

	spin_lock_irqsave(&a, flags);
	urgent = 1;
	spin_unlock_irqrestore(&a, flags);
	once(__LINE__);

	spin_lock_bh(&a);
	urgent = 1;
	spin_unlock_bh(&a);
	once(__LINE__);

	CHECK(spin_trylock(&a));
	urgent = 1;
	spin_unlock(&a);
	once(__LINE__);

	/* two locks: the switch comes with the last unlock, in whatever order they go */
	spin_lock(&a);
	spin_lock(&b);
	urgent = 1;
	spin_unlock(&b);
	CHECK(switches == 0 && level == 1 && owned(&a) && !owned(&b));
	spin_unlock(&a);
	once(__LINE__);
	spin_lock(&a);
	spin_lock(&b);
	urgent = 1;
	spin_unlock(&a);
	CHECK(switches == 0 && level == 1 && !owned(&a) && owned(&b));
	spin_unlock(&b);
	once(__LINE__);

	/* somebody sleeps on the lock: woken once, and the switch it asks for finds the lock free */
	spin_lock(&a);
	a.mtx_lock |= MTX_WAITERS;
	spin_unlock(&a);
	once(__LINE__);
	CHECK(wakeups == 1 && bad_wakeups == 0);
	return bad;
}
