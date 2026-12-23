/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * td_locks says how many locks name a thread as their owner: a thread that leaves the driver with one keeps its shadow.
 * The count has to come back to zero on every way a lock is given up (with waiters, by another thread, by a destroy),
 * because a thread whose count stays up never gives its shadow back. Shared locks and spin mutexes do not count.
 */
// extract: shim/src/fbsd/xg_lock.c xg_sq_hash xg_sq_lock xg_sq_unlock xg_wake_all xg_own xg_disown _mtx_destroy
// extract: shim/src/fbsd/xg_lock.c __mtx_lock_flags __mtx_unlock_flags _mtx_trylock_flags_ __mtx_lock_spin_flags
// extract: shim/src/fbsd/xg_lock.c __mtx_unlock_spin_flags sx_try_xlock_ _sx_xlock _sx_xunlock _sx_slock _sx_sunlock
// extract: shim/src/fbsd/xg_lock.c _rw_wlock_cookie _rw_wunlock_cookie __rw_rlock _rw_runlock_cookie xg_lock_drop xg_lock_take
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>

/* FreeBSD: sys/lock.h, sys/mutex.h, sys/sx.h, sys/rwlock.h */
#define LO_CLASSSHIFT 24
#define LO_CLASSMASK 0x0f000000
#define LO_RECURSABLE 0x00080000
#define MTX_RECURSE 4
#define MTX_UNOWNED 0
#define MTX_RECURSED 1
#define MTX_WAITERS 2
#define MTX_DESTROYED 4
#define MTX_FLAGMASK 7
#define SX_INTERRUPTIBLE 0x40
#define SX_LOCK_SHARED 1
#define SX_LOCK_EXCLUSIVE_WAITERS 4
#define SX_LOCK_WAITERS 6
#define SX_LOCK_RECURSED 16
#define SX_OWNER(x) ((x) & ~(uintptr_t)31)
#define SX_SHARERS(x) (SX_OWNER(x) >> 5)
#define SX_ONE_SHARER 32
#define SX_LOCK_UNLOCKED 1
#define RW_LOCK_READ 1
#define RW_LOCK_WRITE_WAITERS 4
#define RW_LOCK_WAITERS 6
#define RW_LOCK_WRITER_RECURSED 16
#define RW_OWNER(x) ((x) & ~(uintptr_t)31)
#define RW_READERS(x) (RW_OWNER(x) >> 5)
#define RW_ONE_READER 32
#define RW_UNLOCKED 1
struct lock_object { const char *lo_name; u_int lo_flags; };
struct mtx { struct lock_object lock_object; volatile uintptr_t mtx_lock; int mtx_recurse; };
struct sx { struct lock_object lock_object; volatile uintptr_t sx_lock; int sx_recurse; };
struct rwlock { struct lock_object lock_object; volatile uintptr_t rw_lock; int rw_recurse; };
#define mtxlock2mtx(c) ((struct mtx *)((char *)(uintptr_t)(c) - offsetof(struct mtx, mtx_lock)))
#define rwlock2rw(c) ((struct rwlock *)((char *)(uintptr_t)(c) - offsetof(struct rwlock, rw_lock)))
struct thread { int td_critnest, td_locks; } __attribute__((aligned(32)));
static struct thread a, b, *curthread = &a;
static void spinlock_enter(void) { curthread->td_critnest++; }
static void spinlock_exit(void) { curthread->td_critnest--; }
#define critical_enter() spinlock_enter()
#define critical_exit() spinlock_exit()

/* xg_lock.c */
#define XG_LC_MTX (1 << LO_CLASSSHIFT)
#define XG_LC_SPIN (2 << LO_CLASSSHIFT)
#define XG_LC_SX (3 << LO_CLASSSHIFT)
#define XG_LC_RW (4 << LO_CLASSSHIFT)
#define XG_HOW_X 1
#define XG_HOW_S 2
#define XG_SPIN_TRIES 256
#define XG_SQ_BUCKETS 512
static struct { volatile u_int lock; } xg_sq[XG_SQ_BUCKETS];
struct xg_spin { unsigned long long t0; u_int n, counted; };
#define panic(...) (printf(__VA_ARGS__), printf("\n"), exit(1))
static void
xg_spin_note(struct xg_spin *s, const char *kind, const char *n, const char *f, int l, unsigned long o)
{
	panic("%s spins", kind);
}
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
#define XG_THREAD_AWAKENED 0
static void thread_wakeup_prim(void *ev, int one, int result) {}

/* what the other thread does while this one spins or sleeps, and what a sleep that is cut short returns */
static void (*meanwhile)(void);
static int in_spin, cut_short;
static void
other_runs(void)
{
	void (*f)(void) = meanwhile;

	meanwhile = NULL;
	if (f == NULL)
		panic("nobody will ever give the lock up");
	curthread = &b;
	f();
	curthread = &a;
}
static void cpu_spinwait(void) { if (in_spin) { in_spin = 0; other_runs(); } }
static void xg_sq_unlock(const volatile void *w);
static int
xg_block(const volatile void *chain, const volatile void *ev, int intr, long long t)
{
	xg_sq_unlock(chain);
	if (cut_short != 0)
		return (cut_short);
	other_runs();
	return (0);
}

#include "t_lock_owner.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s: %s (line %d)\n", kind[k].name, #c, __LINE__); bad = 1; } } while (0)
#define HERE __FILE__, __LINE__

static struct mtx m = { { "mtx", XG_LC_MTX | LO_RECURSABLE }, MTX_UNOWNED, 0 };
static struct sx s = { { "sx", XG_LC_SX | LO_RECURSABLE }, SX_LOCK_UNLOCKED, 0 };
static struct rwlock r = { { "rw", XG_LC_RW }, RW_UNLOCKED, 0 };
static void m_lock(void) { __mtx_lock_flags(&m.mtx_lock, 0, HERE); }
static void m_unlock(void) { __mtx_unlock_flags(&m.mtx_lock, 0, HERE); }
static int m_try(void) { return _mtx_trylock_flags_(&m.mtx_lock, 0, HERE); }
static void s_lock(void) { _sx_xlock(&s, 0, HERE); }
static void s_unlock(void) { _sx_xunlock(&s, HERE); }
static int s_try(void) { return sx_try_xlock_(&s, HERE); }
static void s_share(void) { _sx_slock(&s, 0, HERE); }
static void s_unshare(void) { _sx_sunlock(&s, HERE); }
static void r_lock(void) { _rw_wlock_cookie(&r.rw_lock, HERE); }
static void r_unlock(void) { _rw_wunlock_cookie(&r.rw_lock, HERE); }
static void r_share(void) { __rw_rlock(&r.rw_lock, HERE); }
static void r_unshare(void) { _rw_runlock_cookie(&r.rw_lock, HERE); }
static const struct {
	const char *name;
	void (*lock)(void), (*unlock)(void), (*share)(void), (*unshare)(void);
	int (*try)(void);
	volatile uintptr_t *word;
	uintptr_t open, waiters;
	struct lock_object *lo;
} kind[] = {
	{ "mtx", m_lock, m_unlock, NULL, NULL, m_try, &m.mtx_lock, MTX_UNOWNED, MTX_WAITERS, &m.lock_object },
	{ "sx", s_lock, s_unlock, s_share, s_unshare, s_try, &s.sx_lock, SX_LOCK_UNLOCKED, SX_LOCK_EXCLUSIVE_WAITERS,
	    &s.lock_object },
	{ "rw", r_lock, r_unlock, r_share, r_unshare, NULL, &r.rw_lock, RW_UNLOCKED, RW_LOCK_WRITE_WAITERS,
	    &r.lock_object },
};

int
main(void)
{
	struct mtx spin = { { "spin", XG_LC_SPIN | LO_RECURSABLE }, MTX_UNOWNED, 0 };
	int how;

	for (int k = 0; k < 3; k++) {
		kind[k].lock();
		CHECK(a.td_locks == 1);
		kind[k].lock();		/* recursion: still one lock */
		CHECK(a.td_locks == 1);
		kind[k].unlock();
		CHECK(a.td_locks == 1);
		kind[k].unlock();
		CHECK(a.td_locks == 0 && *kind[k].word == kind[k].open);

		/* somebody waits, so the unlock takes the long way */
		kind[k].lock();
		*kind[k].word |= kind[k].waiters;
		kind[k].unlock();
		CHECK(a.td_locks == 0 && *kind[k].word == kind[k].open);

		/* the other thread has it: this one gets it out of the sleep, and out of the spin before it */
		for (in_spin = 0; in_spin < 2; in_spin++) {
			int spun = in_spin;

			curthread = &b;
			kind[k].lock();
			curthread = &a;
			CHECK(b.td_locks == 1);
			if (kind[k].try != NULL)
				CHECK(!kind[k].try() && a.td_locks == 0 && b.td_locks == 1);
			meanwhile = kind[k].unlock;
			kind[k].lock();
			CHECK(a.td_locks == 1 && b.td_locks == 0 && meanwhile == NULL);
			kind[k].unlock();
			CHECK(a.td_locks == 0);
			in_spin = spun;
		}
		in_spin = 0;

		/* the other thread gives it up, with and without waiters */
		for (int w = 0; w < 2; w++) {
			kind[k].lock();
			if (w)
				*kind[k].word |= kind[k].waiters;
			curthread = &b;
			kind[k].unlock();
			curthread = &a;
			CHECK(a.td_locks == 0 && b.td_locks == 0 && *kind[k].word == kind[k].open);
		}
		/* nobody has it: an unlock too many was harmless and stays so */
		kind[k].unlock();
		CHECK(a.td_locks == 0 && *kind[k].word == kind[k].open);

		if (kind[k].try != NULL) {
			CHECK(kind[k].try() && a.td_locks == 1);
			CHECK(kind[k].try() && a.td_locks == 1);
			kind[k].unlock();
			kind[k].unlock();
			CHECK(a.td_locks == 0);
		}
		if (kind[k].share != NULL) {
			kind[k].share();
			kind[k].share();
			CHECK(a.td_locks == 0 && b.td_locks == 0);
			kind[k].unshare();
			/* an exclusive unlock of a shared lock names no owner, and must not take the count for one */
			*kind[k].word |= kind[k].waiters;
			kind[k].unlock();
			CHECK(a.td_locks == 0 && b.td_locks == 0 && *kind[k].word == kind[k].open);
		}
		/* dropped around a sleep and taken again */
		kind[k].lock();
		how = xg_lock_drop(kind[k].lo);
		CHECK(how == XG_HOW_X && a.td_locks == 0);
		xg_lock_take(kind[k].lo, how);
		CHECK(a.td_locks == 1);
		kind[k].unlock();
		CHECK(a.td_locks == 0 && a.td_critnest == 0 && b.td_critnest == 0);
	}

	/* a wait that a signal ends has not got the lock */
	int k = 1;
	curthread = &b;
	s_lock();
	curthread = &a;
	cut_short = EINTR;
	CHECK(_sx_xlock(&s, SX_INTERRUPTIBLE, HERE) == EINTR && a.td_locks == 0 && b.td_locks == 1);
	curthread = &b;
	s_unlock();
	curthread = &a;
	CHECK(a.td_locks == 0 && b.td_locks == 0 && s.sx_lock == SX_LOCK_UNLOCKED);

	/* the thread that holds a mutex may destroy it; one that nobody holds, or that is a spin mutex, changes no count */
	k = 0;
	m_lock();
	_mtx_destroy(&m.mtx_lock);
	CHECK(a.td_locks == 0 && m.mtx_lock == MTX_DESTROYED);
	_mtx_destroy(&m.mtx_lock);
	CHECK(a.td_locks == 0);
	__mtx_lock_spin_flags(&spin.mtx_lock, 0, HERE);
	CHECK(a.td_locks == 0 && a.td_critnest == 1);
	_mtx_destroy(&spin.mtx_lock);
	CHECK(a.td_locks == 0);
	return (bad);
}
