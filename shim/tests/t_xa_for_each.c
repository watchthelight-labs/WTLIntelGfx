/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * xa_for_each has to pass over an entry that xa_alloc reserved with NULL, as on Linux. i915 hands out a context id that
 * way and stores the context at its first use, so a file can have a reserved id in front of used ones. FreeBSD's
 * __xa_next answered NULL there, which ends the loop: i915_gem_context_close never closed the contexts behind it, and
 * each of them kept a pointer to the freed file.
 */
// extract: xkpi/src/lkpi/linux_xarray.c __xa_erase xa_erase xa_load __xa_alloc xa_alloc __xa_store xa_store
// extract: xkpi/src/lkpi/linux_xarray.c __xa_next xa_next
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* the types and macros of FreeBSD's linux/xarray.h */
typedef unsigned gfp_t;
#define M_WAITOK 0x2u
#define GFP_KERNEL M_WAITOK
#define NULL_VALUE (void *)0x1
#define XA_FLAGS_ALLOC1 (1u << 2)
#define XA_ERROR(x) ((void *)(long)(x))
#define ENOMEM 12
#define EEXIST 17
#define MPASS(c) ((void)0)
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define likely(x) (x)
#define unlikely(x) (x)
struct xa_limit { uint32_t max, min; };
#define xa_limit_32b (struct xa_limit){ .min = 0, .max = UINT_MAX }
#define xa_for_each(xa, index, entry) \
	for ((entry) = NULL, (index) = 0; \
	     ((entry) = xa_next(xa, &index, (entry) != NULL)) != NULL; )

/* a flat radix tree: the first 4096 indexes and the very last one */
#define SLOTS 4096
struct radix_tree_root { void *slot[SLOTS]; void *last; };
struct radix_tree_iter { unsigned long index; };
struct xarray { struct radix_tree_root xa_head; int xa_lock; uint32_t xa_flags; };
static int bad, finds;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)
#define XA_ASSERT_LOCKED(xa) CHECK((xa)->xa_lock == 1)
#define xa_lock(xa) ((xa)->xa_lock++)
#define xa_unlock(xa) ((xa)->xa_lock--)
static void xa_vm_wait_locked(struct xarray *xa) { }
static void *radix_tree_lookup(struct radix_tree_root *r, unsigned long i) { return i < SLOTS ? r->slot[i] : NULL; }
static int
radix_tree_insert(struct radix_tree_root *r, unsigned long i, void *p)
{
	if (r->slot[i] != NULL)
		return -EEXIST;
	r->slot[i] = p;
	return 0;
}
static int
radix_tree_store(struct radix_tree_root *r, unsigned long i, void **p)
{
	void *old = r->slot[i];

	r->slot[i] = *p;
	*p = old;
	return 0;
}
static void *
radix_tree_delete(struct radix_tree_root *r, unsigned long i)
{
	void *old = NULL;

	radix_tree_store(r, i, &old);
	return old;
}
static bool
radix_tree_iter_find(struct radix_tree_root *r, struct radix_tree_iter *iter, void ***slot, int flags)
{
	finds++;
	for (unsigned long i = iter->index; i < SLOTS; i++)
		if (r->slot[i] != NULL) {
			iter->index = i;
			*slot = &r->slot[i];
			return true;
		}
	if (r->last == NULL)
		return false;
	iter->index = ULONG_MAX;
	*slot = &r->last;
	return true;
}

#include "t_xa_for_each.inc"

/* a context, and what i915 does with its file's context_xa */
struct ctx { uint32_t id; int closed; };
static struct ctx ctxs[SLOTS];
static uint32_t
reserve(struct xarray *xa)		/* I915_GEM_CONTEXT_CREATE */
{
	uint32_t id;

	CHECK(xa_alloc(xa, &id, NULL, xa_limit_32b, GFP_KERNEL) == 0);
	CHECK(xa_load(xa, id) == NULL);
	return id;
}
static void
use(struct xarray *xa, uint32_t id)	/* the first execbuffer or parameter call that names it */
{
	ctxs[id] = (struct ctx){ .id = id };
	CHECK(xa_store(xa, id, &ctxs[id], GFP_KERNEL) == NULL);
}
static int
close_all(struct xarray *xa)		/* i915_gem_context_close */
{
	struct ctx *ctx;
	unsigned long idx;
	uint32_t last = 0;
	int n = 0;

	xa_for_each(xa, idx, ctx) {
		CHECK(ctx->id == idx && idx > last);
		last = idx;
		ctx->closed++;
		n++;
	}
	CHECK(xa->xa_lock == 0);
	return n;
}

static struct xarray xa;

int
main(void)
{
	struct ctx *ctx;
	unsigned long idx;
	int i;

	xa.xa_flags = XA_FLAGS_ALLOC1;
	CHECK(close_all(&xa) == 0);

	/* five contexts, the first and the third never used: the other three have to be closed */
	for (i = 1; i <= 5; i++)
		CHECK(reserve(&xa) == (uint32_t)i);
	use(&xa, 2);
	use(&xa, 4);
	use(&xa, 5);
	CHECK(close_all(&xa) == 3);
	CHECK(ctxs[2].closed == 1 && ctxs[4].closed == 1 && ctxs[5].closed == 1);

	/* all of them used, then only reserved ones left */
	use(&xa, 1);
	use(&xa, 3);
	CHECK(close_all(&xa) == 5);
	memset(&xa.xa_head, 0, sizeof(xa.xa_head));
	for (i = 1; i <= 5; i++)
		reserve(&xa);
	CHECK(close_all(&xa) == 0);

	/* a long run of reserved ids in the middle and at the end: one step each, and the loop ends */
	memset(&xa.xa_head, 0, sizeof(xa.xa_head));
	for (i = 1; i <= 700; i++)
		reserve(&xa);
	use(&xa, 1);
	use(&xa, 302);
	finds = 0;
	CHECK(close_all(&xa) == 2 && finds == 701);

	/* the loop body may erase what it was given */
	xa_for_each(&xa, idx, ctx)
		CHECK(xa_erase(&xa, idx) == ctx);
	CHECK(xa_load(&xa, 1) == NULL && xa_load(&xa, 302) == NULL && close_all(&xa) == 0);

	/* a reserved entry at the last index does not start the loop again */
	xa.xa_head.last = NULL_VALUE;
	CHECK(close_all(&xa) == 0);
	use(&xa, 9);
	CHECK(close_all(&xa) == 1);
	return bad;
}
