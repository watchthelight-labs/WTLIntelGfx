/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * Stands in for LinuxKPI's linux/spinlock.h in the host tests, which have no FreeBSD tree: the steps of each macro are
 * in the order FreeBSD has them (freebsd-src d2145e9). shim/include/linux/spinlock.h includes this as its next header.
 */
#ifndef _XG_TEST_SPINLOCK_H_
#define _XG_TEST_SPINLOCK_H_
typedef struct mtx spinlock_t;
#define SPIN_SKIP(void) 0
#define spin_lock(l) do { mtx_lock(l); local_bh_disable(); } while (0)
#define spin_unlock(l) do { local_bh_enable(); mtx_unlock(l); } while (0)
#define spin_trylock(l) ({ int ok_ = mtx_trylock(l); if (ok_) local_bh_disable(); ok_; })
#define spin_lock_bh(l) do { spin_lock(l); local_bh_disable(); } while (0)
#define spin_unlock_bh(l) do { local_bh_enable(); spin_unlock(l); } while (0)
#define spin_lock_irqsave(l, flags) do { (flags) = 0; spin_lock(l); } while (0)
#define spin_unlock_irqrestore(l, flags) do { (void)(flags); spin_unlock(l); } while (0)
#endif
