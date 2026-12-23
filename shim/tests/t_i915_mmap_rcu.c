/*
 * <wtl> project: xegfx | author: watchthelight
 * xg_map_mmap must not call drm_vma_node_is_allowed inside an RCU read section: that function takes the node's
 * rwlock, which sleeps when contended in this shim, and an RCU reader cannot sleep. A node the file may not use must
 * give -EACCES with no reference left on the object, a missing one -EINVAL, an allowed one goes on.
 * The GTT mmap type stops the function right after the lookup, which keeps the stubs small.
 */
// extract: xkpi/src/i915/xg_i915_map.c xg_map_mmap
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef uint64_t u64;
#define PAGE_SHIFT 12
#define PAGE_MASK (~0xfffUL)
#define XG_PROT_WRITE 2
#define GFP_KERNEL 0
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
enum { I915_MMAP_TYPE_GTT, I915_MMAP_TYPE_WC, I915_MMAP_TYPE_WB, I915_MMAP_TYPE_UC, I915_MMAP_TYPE_FIXED };
enum { XG_VM_CACHE_WB, XG_VM_CACHE_WC, XG_VM_CACHE_UC };
struct drm_vma_offset_node { void *driver_private; };
struct drm_i915_gem_object { int refs; struct { u64 size; } base; struct { void *pages; } mm; };
struct i915_mmap_offset { struct drm_vma_offset_node vma_node; struct drm_i915_gem_object *mmo_obj; int mmap_type; struct drm_i915_gem_object *obj; };
struct drm_device { void *vma_offset_manager; };
struct minor { struct drm_device *dev; };
struct drm_file { struct minor *minor; };
struct file { struct drm_file *private_data; };
struct xg_drm_mmap { u64 offset, size, addr; int prot; };

struct xg_map { void *key, *xm; u64 size, addr; struct { int x; } link; struct drm_i915_gem_object *obj; };
struct { int x; } xg_maps, xg_maps_lock;
#define min(a, b) ((a) < (b) ? (a) : (b))
static void *kzalloc(unsigned long n, int f) { return 0; }
static void kfree(void *p) {}
static void kvfree(void *p) {}
static void list_add(void *a, void *b) {}
static void mutex_lock(void *m) {}
static void mutex_unlock(void *m) {}
static int xg_map_ranges(void *pg, u64 skip, u64 size, u64 **pa, u64 **len, unsigned int *n) { return -EIO; }
static void *xg_vm_x_map_user(u64 *pa, u64 *len, unsigned n, int c, int w, u64 *addr) { return 0; }
static int i915_gem_object_pin_pages_unlocked(void *o) { return 0; }
static void i915_gem_object_unpin_pages(void *o) {}
static unsigned long drm_vma_node_start(struct drm_vma_offset_node *n) { return 0; }
static int rcu_depth, bad_calls, lookup_locks, put_under_lock;
static void rcu_read_lock(void) { rcu_depth++; }
static void rcu_read_unlock(void) { rcu_depth--; }
static void drm_vma_offset_lock_lookup(void *m) { lookup_locks++; }
static void drm_vma_offset_unlock_lookup(void *m) { lookup_locks--; }

static struct drm_i915_gem_object obj;
static struct i915_mmap_offset mmo = { .obj = &obj, .mmap_type = I915_MMAP_TYPE_GTT };
static struct drm_vma_offset_node *the_node;
static int allowed;
static struct drm_vma_offset_node *
drm_vma_offset_lookup_locked(void *m, unsigned long start, unsigned long pages) { return the_node; }
static int
drm_vma_node_is_allowed(struct drm_vma_offset_node *n, struct drm_file *f)
{
	if (rcu_depth != 0)
		bad_calls++;
	return allowed;
}
static struct drm_i915_gem_object *
i915_gem_object_get_rcu(struct drm_i915_gem_object *o) { o->refs++; return o; }
static void i915_gem_object_put(struct drm_i915_gem_object *o) { if (lookup_locks != 0) put_under_lock++; o->refs--; }
static int i915_gem_object_is_readonly(struct drm_i915_gem_object *o) { return 0; }

#include "t_i915_mmap_rcu.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

int
main(void)
{
	struct drm_device dev;
	struct minor mi = { &dev };
	struct drm_file priv = { &mi };
	struct file f = { &priv };
	struct xg_drm_mmap a = { 0x1000, 0x1000, 0, 0 };

	/* no node at that offset */
	the_node = NULL;
	CHECK(xg_map_mmap(&f, NULL, &a) == -EINVAL);
	/* a node this file may not map */
	the_node = &mmo.vma_node;
	allowed = 0;
	CHECK(xg_map_mmap(&f, NULL, &a) == -EACCES);
	CHECK(obj.refs == 0 && rcu_depth == 0 && lookup_locks == 0);
	/* a node that belongs to a driver mapping */
	allowed = 1;
	mmo.vma_node.driver_private = &mmo;
	CHECK(xg_map_mmap(&f, NULL, &a) == -EACCES);
	mmo.vma_node.driver_private = NULL;
	CHECK(obj.refs == 0);
	/* an allowed node goes past the lookup (the GTT type stops it with -ENODEV) and puts its reference */
	CHECK(xg_map_mmap(&f, NULL, &a) == -ENODEV);
	CHECK(obj.refs == 0 && rcu_depth == 0 && lookup_locks == 0);
	/* the lock the check takes can sleep: never under RCU */
	CHECK(bad_calls == 0);
	/* the last put can free inline and take the lookup lock: never while it is held */
	CHECK(put_under_lock == 0);
	return bad;
}
