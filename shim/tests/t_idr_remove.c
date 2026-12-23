/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * idr_remove must answer NULL for an id that is not allocated, as on Linux: drm_syncobj_destroy hands it the handle
 * from the ioctl and turns NULL into EINVAL. FreeBSD's older walk panicked there, so one process could stop the machine
 * by destroying a syncobj handle twice. The same function serves every ida_free. Test 0 runs the older walk as a
 * negative control: the check has to see its panic.
 */
// extract: xkpi/src/lkpi/linux_idr.c idr_max idr_pos idr_free_list_get idr_get idr_find_layer_locked idr_remove_locked
// extract: xkpi/src/lkpi/linux_idr.c idr_remove idr_replace idr_find_locked idr_find idr_get_new_locked
// extract: xkpi/src/lkpi/linux_idr.c idr_get_new_above_locked idr_alloc_locked idr_alloc ida_remove
#include <limits.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* the types and limits of FreeBSD's linux/idr.h */
#define IDR_BITS 5
#define IDR_SIZE (1 << IDR_BITS)
#define IDR_MASK (IDR_SIZE - 1)
#define MAX_ID_SHIFT ((sizeof(int) * 8) - 1)
#define MAX_ID_BIT (1U << MAX_ID_SHIFT)
#define MAX_ID_MASK (MAX_ID_BIT - 1)
#define MAX_LEVEL (MAX_ID_SHIFT + IDR_BITS - 1) / IDR_BITS
struct mtx { int held; };
struct idr_layer { unsigned long bitmap; struct idr_layer *ary[IDR_SIZE]; };
struct idr { struct mtx lock; struct idr_layer *top, *free; int layers, next_cyclic_id; };
struct ida { struct idr idr; };
struct linux_idr_cache { int unused; };

typedef unsigned gfp_t;
#define GFP_NOWAIT 0x1u
#define M_NOWAIT 0x1u
#define M_ZERO 0x100u
#define M_IDR 0
#define malloc(sz, type, flags) calloc(1, sz)
#define likely(x) (x)
#define unlikely(x) (x)
#define ERR_PTR(e) ((void *)(long)(e))
#undef ENOENT
#undef EAGAIN
#undef ENOSPC
#undef EINVAL
#define ENOENT 2
#define EAGAIN 11
#define EINVAL 22
#define ENOSPC 28
#define IDR_LOCK(i) ((i)->lock.held++)
#define IDR_UNLOCK(i) ((i)->lock.held--)
#define IDR_LOCK_ASSERT(i) do { if ((i)->lock.held != 1) bad = 1; } while (0)
#define DPCPU_GET(x) x
static struct linux_idr_cache linux_idr_cache;
static struct idr_layer *idr_preload_dequeue_locked(struct linux_idr_cache *c) { (void)c; return NULL; }
static void bitmap_fill(unsigned long *map, int n) { *map = (1ul << n) - 1; }
static unsigned long
find_next_bit(const unsigned long *map, unsigned long size, unsigned long from)
{
	for (; from < size && !(*map & (1ul << from)); from++)
		;
	return from;
}

static int bad, panics;
static jmp_buf stopped;
#define panic(...) do { panics++; longjmp(stopped, 1); } while (0)
#define KASSERT(c, m) do { if (!(c)) { panics++; longjmp(stopped, 1); } } while (0)
#define MPASS(c) KASSERT(c, )
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

/* the bit of slot 31 is written 1 << 31 there: fine for the kernel's compiler, but the sanitizer would stop on it */
#pragma clang attribute push(__attribute__((no_sanitize("shift"))), apply_to = function)
#include "t_idr_remove.inc"

/* FreeBSD's walk as it was before its commit de87d1678ddc, for the negative control */
static void *
old_idr_remove_locked(struct idr *idr, int id)
{
	struct idr_layer *il;
	void *res;
	int layer;
	int idx;

	id &= MAX_ID_MASK;
	il = idr->top;
	layer = idr->layers - 1;
	if (il == NULL || id > idr_max(idr))
		return (NULL);
	while (layer && il) {
		idx = idr_pos(id, layer);
		il->bitmap |= 1 << idx;
		il = il->ary[idx];
		layer--;
	}
	idx = id & IDR_MASK;
	if (il == NULL || (il->bitmap & (1 << idx)) != 0)
		panic("idr_remove: Item %d not allocated (%p, %p)\n",
		    id, idr, il);
	res = il->ary[idx];
	il->ary[idx] = NULL;
	il->bitmap |= 1 << idx;

	return (res);
}
#pragma clang attribute pop

/* what drm_syncobj_destroy does with the handle of its ioctl; -1 stands for a panic */
static int
destroy(struct idr *t, unsigned handle, void *(*rm)(struct idr *, int))
{
	void *obj;

	if (setjmp(stopped) != 0) {
		t->lock.held = 0;
		return -1;
	}
	t->lock.held = 1;
	obj = rm(t, handle);
	t->lock.held = 0;
	return obj == NULL ? EINVAL : 0;
}

/* every bitmap and slot of the tree in one number, to see whether a call that found nothing changed something */
static unsigned long
sum(const struct idr_layer *il, int layer)
{
	unsigned long h = il->bitmap * 31 + layer;

	for (int i = 0; i < IDR_SIZE; i++)
		h = h * 1000003 + (layer > 0 && il->ary[i] != NULL ? sum(il->ary[i], layer - 1) : (unsigned long)il->ary[i]);
	return h;
}
#define SUM(t) sum((t)->top, (t)->layers - 1)

static int obj[4096];

int
main(void)
{
	struct idr t = { { 0 } };
	struct ida a = { { { 0 } } };
	unsigned long before;
	int i, id, wrong;

	/* negative control: with the older walk the second destroy of one handle is a panic */
	CHECK(idr_alloc(&t, &obj[1], 1, 0, GFP_NOWAIT) == 1);
	CHECK(destroy(&t, 1, old_idr_remove_locked) == 0);
	CHECK(destroy(&t, 1, old_idr_remove_locked) == -1 && panics == 1);

	/* the real function: the first destroy gets the object, the second one EINVAL */
	memset(&t, 0, sizeof(t));
	panics = 0;
	CHECK(destroy(&t, 1, idr_remove_locked) == EINVAL);	/* no handle was ever made */
	CHECK(idr_alloc(&t, &obj[1], 1, 0, GFP_NOWAIT) == 1);
	CHECK(idr_alloc(&t, &obj[2], 1, 0, GFP_NOWAIT) == 2);
	CHECK(destroy(&t, 1, idr_remove_locked) == 0);
	CHECK(destroy(&t, 1, idr_remove_locked) == EINVAL);
	CHECK(destroy(&t, 0, idr_remove_locked) == EINVAL);	/* the invalid handle */
	CHECK(destroy(&t, 31, idr_remove_locked) == EINVAL);	/* never handed out, but in the same layer */
	CHECK(destroy(&t, 32, idr_remove_locked) == EINVAL);	/* past the tree */
	CHECK(destroy(&t, 0x7fffffff, idr_remove_locked) == EINVAL && destroy(&t, ~0u, idr_remove_locked) == EINVAL);
	CHECK(idr_find(&t, 2) == &obj[2]);			/* the neighbour is untouched */
	CHECK(idr_alloc(&t, &obj[3], 1, 0, GFP_NOWAIT) == 1);	/* and the freed id is given out once more, once */
	CHECK(idr_alloc(&t, &obj[4], 1, 0, GFP_NOWAIT) == 3);

	/* three layers with a hole: ids whose leaf, or whose middle layer, does not exist */
	memset(&t, 0, sizeof(t));
	for (i = 1; i < 32; i++)
		CHECK(idr_alloc(&t, &obj[i], 1, 0, GFP_NOWAIT) == i);
	CHECK(idr_alloc(&t, &obj[2000], 2000, 0, GFP_NOWAIT) == 2000);
	CHECK(t.layers == 3);
	before = SUM(&t);
	CHECK(destroy(&t, 40, idr_remove_locked) == EINVAL);
	CHECK(destroy(&t, 1030, idr_remove_locked) == EINVAL);
	CHECK(destroy(&t, 2001, idr_remove_locked) == EINVAL);
	CHECK(destroy(&t, 9000, idr_remove_locked) == EINVAL);
	CHECK(SUM(&t) == before);				/* a miss leaves the tree as it was */
	CHECK(destroy(&t, 2000, idr_remove_locked) == 0 && idr_find(&t, 2000) == NULL);

	/* after a remove the free bits lead back to the slot */
	CHECK(destroy(&t, 7, idr_remove_locked) == 0 && destroy(&t, 7, idr_remove_locked) == EINVAL);
	CHECK(idr_alloc(&t, &obj[7], 1, 0, GFP_NOWAIT) == 7);

	/* two full leaves, from id 0 on: the layer above has to learn that the second one has a free slot again */
	memset(&t, 0, sizeof(t));
	for (i = 0; i < 64; i++)
		CHECK(idr_alloc(&t, &obj[i], 0, 0, GFP_NOWAIT) == i);
	CHECK(destroy(&t, 40, idr_remove_locked) == 0);
	CHECK(idr_alloc(&t, &obj[40], 0, 0, GFP_NOWAIT) == 40 && idr_alloc(&t, &obj[64], 0, 0, GFP_NOWAIT) == 64);

	/* 4095 handles, each destroyed twice and out of order: no panic, and each object comes out exactly once */
	memset(&t, 0, sizeof(t));
	for (i = 1, wrong = 0; i < 4096; i++)
		wrong += idr_alloc(&t, &obj[i], 1, 0, GFP_NOWAIT) != i;
	CHECK(wrong == 0);
	for (i = 1; i < 4096; i++) {
		id = (i * 1237) % 4096;
		wrong += idr_find(&t, id) != &obj[id] || destroy(&t, id, idr_remove_locked) != 0 ||
		    destroy(&t, id, idr_remove_locked) != EINVAL;
	}
	CHECK(wrong == 0);

	/* idr_replace shares the lookup; it still says ENOENT for a free id and swaps a used one */
	CHECK(idr_replace(&t, &obj[1], 5) == ERR_PTR(-ENOENT));
	CHECK(idr_alloc(&t, &obj[5], 5, 0, GFP_NOWAIT) == 5);
	CHECK(idr_replace(&t, &obj[6], 5) == &obj[5] && idr_find(&t, 5) == &obj[6]);

	/* an ida stores no pointer, only the bit: ida_free of a free number is quiet as well */
	CHECK(idr_get_new_above_locked((a.idr.lock.held = 1, &a.idr), NULL, 3, &id) == 0 && id == 3);
	a.idr.lock.held = 0;
	if (setjmp(stopped) == 0) {
		ida_remove(&a, 3);
		ida_remove(&a, 3);
		ida_remove(&a, 700);
	} else
		a.idr.lock.held = 0;
	CHECK(panics == 0);
	CHECK(a.idr.lock.held == 0 && t.lock.held == 0);
	return bad;
}
