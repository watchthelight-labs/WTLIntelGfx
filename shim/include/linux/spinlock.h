/*
 * XeGfx: LinuxKPI's spinlock.h, but spin_unlock() gives the mutex back before it lets preemption in again.
 * local_bh_enable() ends a critical section here (sched_unpin() in xg_sched.c), and XNU switches threads in that very
 * call when one that should run at once became runnable under the lock. FreeBSD calls it first, where it only counts;
 * here the thread then left its CPU with the mutex still taken, and whoever wanted it inside another spinlock spun with
 * preemption off until it came back. No caller can tell the difference: neither step waits, and nothing touches the
 * lock after the release. Two inlines of FreeBSD's header keep its order: atomic_dec_and_lock_irqsave() when the count
 * went up again, and the spinlock_irqsave guard, which nothing here uses.
 * Two locks stay open to the same delay. A timer's handler runs with the timer's own mutex held, so XNU can switch the
 * thread of all callouts out between the handler's last spin_unlock() and the release of that mutex, and whoever arms
 * the timer under a spinlock (i915's forcewake does) spins meanwhile. And xa_lock() takes a plain mutex.
 * <wtl> project: xegfx | author: watchthelight </wtl>
 */
#ifndef _XG_SPINLOCK_H_
#define _XG_SPINLOCK_H_
#include_next <linux/spinlock.h>
#undef spin_unlock
#define spin_unlock(_l) do {		\
	if (SPIN_SKIP())		\
		break;			\
	mtx_unlock(_l);			\
	local_bh_enable();		\
} while (0)
#endif
