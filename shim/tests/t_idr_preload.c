/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * idr_preload must not allocate while the thread is pinned: sched_pin is a critical section here, and a sleeping
 * allocation (GFP_KERNEL) under it panics. After a migration while unpinned it must hold the cache of the CPU it is
 * on. Test 0 runs FreeBSD's own function as a negative control: the check has to see its violation.
 */
// extract: xkpi/src/lkpi/linux_idr.c idr_preload idr_preload_end
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned gfp_t;
#define GFP_KERNEL 0x2u		/* M_WAITOK */
#define GFP_ATOMIC 0x1u		/* M_NOWAIT */
#define M_ZERO 0x100u
#define M_IDR 0
#define MAX_IDR_FREE 6
struct idr_layer { struct idr_layer *ary[1]; };
typedef struct { int held; } spinlock_t;
struct linux_idr_cache { spinlock_t lock; struct idr_layer *head; unsigned count; };

static struct linux_idr_cache caches[2];
static int cpu, pin_depth, migrate_in_malloc, sleeping_while_pinned, locks_held, fail_malloc;
#define DPCPU_GET(x) (caches[cpu])
static void sched_pin(void) { pin_depth++; }
static void sched_unpin(void) { pin_depth--; }
static void spin_lock(spinlock_t *l) { l->held = 1; locks_held++; }
static void spin_unlock(spinlock_t *l) { l->held = 0; locks_held--; }
static void *
xg_malloc(size_t sz, int type, unsigned flags)
{
	if (pin_depth > 0 && (flags & GFP_KERNEL))
		sleeping_while_pinned++;
	if (pin_depth == 0 && migrate_in_malloc)
		cpu = 1 - cpu;	/* a sleeping allocation lets the scheduler move the thread */
	return fail_malloc ? NULL : calloc(1, sz);
}
#define malloc(sz, type, flags) xg_malloc(sz, type, flags)

/* FreeBSD's idr_preload as it is in freebsd-src, for the negative control */
static void
stock_idr_preload(gfp_t gfp_mask)
{
	struct linux_idr_cache *lic;
	struct idr_layer *cacheval;

	sched_pin();
	lic = &DPCPU_GET(linux_idr_cache);
	spin_lock(&lic->lock);
	while (lic->count < MAX_IDR_FREE) {
		spin_unlock(&lic->lock);
		cacheval = malloc(sizeof(*cacheval), M_IDR, M_ZERO | gfp_mask);
		spin_lock(&lic->lock);
		if (cacheval == NULL)
			break;
		cacheval->ary[0] = lic->head;
		lic->head = cacheval;
		lic->count++;
	}
}

#include "t_idr_preload.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

static void
reset(void)
{
	memset(caches, 0, sizeof(caches));
	cpu = pin_depth = migrate_in_malloc = sleeping_while_pinned = locks_held = fail_malloc = 0;
}

int
main(void)
{
	/* negative control: the stock function allocates under the pin, and the check sees it */
	reset();
	stock_idr_preload(GFP_KERNEL);
	CHECK(sleeping_while_pinned > 0);

	/* the real function with a sleeping allocation: never allocates pinned, returns pinned with the cache locked */
	reset();
	idr_preload(GFP_KERNEL);
	CHECK(sleeping_while_pinned == 0);
	CHECK(pin_depth == 1 && locks_held == 1);
	CHECK(caches[0].count == MAX_IDR_FREE && caches[0].lock.held == 1);
	idr_preload_end();
	CHECK(pin_depth == 0 && locks_held == 0);

	/* the thread moves to the other CPU during each allocation: the lock it holds is the one of the CPU it is on */
	reset();
	migrate_in_malloc = 1;
	idr_preload(GFP_KERNEL);
	CHECK(sleeping_while_pinned == 0);
	CHECK(pin_depth == 1 && locks_held == 1);
	CHECK(caches[cpu].lock.held == 1 && caches[1 - cpu].lock.held == 0);
	idr_preload_end();
	CHECK(pin_depth == 0 && locks_held == 0);

	/* a cache that is already full allocates nothing and keeps its pin and lock for the caller */
	reset();
	caches[0].count = MAX_IDR_FREE;
	idr_preload(GFP_KERNEL);
	CHECK(caches[0].count == MAX_IDR_FREE && pin_depth == 1 && locks_held == 1);
	idr_preload_end();
	CHECK(pin_depth == 0 && locks_held == 0);

	/* an allocation that fails ends the loop; pin and lock are still the caller's */
	reset();
	fail_malloc = 1;
	idr_preload(GFP_ATOMIC);
	CHECK(caches[0].count == 0 && pin_depth == 1 && locks_held == 1);
	idr_preload_end();
	CHECK(pin_depth == 0 && locks_held == 0);
	return bad;
}
