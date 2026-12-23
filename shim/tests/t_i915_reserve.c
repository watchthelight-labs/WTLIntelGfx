/*
 * <wtl> project: xegfx | author: watchthelight
 * xg_i915_find hands back the pci_dev with a reference. xg_i915_reserve_bootfb has to drop it on every path that
 * found one: the success path, the "already reserved" path and the failure path. A refused lookup holds nothing.
 */
// extract: xkpi/src/i915/xg_i915_exec.c xg_i915_reserve_bootfb
#include <errno.h>
#include <stdio.h>

struct pci_dev { int refs; };
struct drm_mm_node { int allocated; };
struct i915_ggtt { struct { int mutex; } vm; };
struct intel_gt { struct i915_ggtt *ggtt; };
struct drm_i915_private { int x; };
#define I915_GTT_PAGE_SIZE 4096ULL
#define I915_COLOR_UNEVICTABLE 1
#define PIN_NOEVICT 2
#define round_down(x, y) ((x) & ~((y) - 1))
#define round_up(x, y) (((x) + (y) - 1) & ~((y) - 1))
#define mutex_lock(m) ((void)0)
#define mutex_unlock(m) ((void)0)

static struct pci_dev dev;
static struct i915_ggtt ggtt;
static struct intel_gt gt0 = { &ggtt };
static struct drm_i915_private priv;
static int have_dev = 1, reserve_err;
static struct drm_i915_private *
xg_i915_find(struct pci_dev **p)
{
	if (!have_dev)
		return NULL;
	dev.refs++;
	*p = &dev;
	return &priv;
}
static void pci_dev_put(struct pci_dev *p) { p->refs--; }
static int drm_mm_node_allocated(struct drm_mm_node *n) { return n->allocated; }
static struct intel_gt *to_gt(struct drm_i915_private *p) { return &gt0; }
static int
i915_gem_gtt_reserve(void *vm, void *ww, struct drm_mm_node *n, unsigned long long size, unsigned long long off,
    int color, int flags)
{
	if (!reserve_err)
		n->allocated = 1;
	return reserve_err;
}

#include "t_i915_reserve.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

int
main(void)
{
	have_dev = 0;
	CHECK(xg_i915_reserve_bootfb(0x1000, 0x2000) == -ENODEV && dev.refs == 0);
	have_dev = 1;
	reserve_err = -ENOSPC;
	CHECK(xg_i915_reserve_bootfb(0x1000, 0x2000) == -ENOSPC && dev.refs == 0);
	reserve_err = 0;
	CHECK(xg_i915_reserve_bootfb(0x1000, 0x2000) == 0 && dev.refs == 0);
	CHECK(xg_i915_reserve_bootfb(0x1000, 0x2000) == 0 && dev.refs == 0);	/* already reserved */
	return bad;
}
