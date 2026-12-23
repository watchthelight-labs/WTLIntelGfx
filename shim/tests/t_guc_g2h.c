/*
 * <wtl> project: xegfx | author: watchthelight
 * Two G2H handlers of the GuC overlay take numbers from the firmware (Linux a36b5f39809d and 8f8c07d1eeaa).
 * A deregister-done message for a context that was not waiting for one must give -EPROTO and change nothing, and the
 * engine lookup must give NULL for a class or instance outside its table. The tables have no room past their end, so
 * UBSan stops the old code at the first bad index.
 */
// extract: xkpi/src/i915/intel_guc_submission.c intel_guc_deregister_done_process_msg intel_guc_lookup_engine
#include <errno.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint8_t u8;
typedef uint32_t u32;
#define unlikely(x) (x)
#define GEM_BUG_ON(x) ((void)0)	/* compiled out on production builds, which is the defect */
#define MAX_ENGINE_CLASS 5	/* the values of Linux master, so the table has its real size */
#define MAX_ENGINE_INSTANCE 8
#define GUC_LAST_ENGINE_CLASS 5
#define guc_err(guc, ...) (errors++)
#define trace_intel_context_deregister_done(ce) ((void)0)
#define with_intel_runtime_pm(rpm, wf) for (wf = 1, (void)(rpm); wf; wf = 0)

typedef int intel_wakeref_t;
struct intel_runtime_pm { int x; };
struct drm_i915_private { struct intel_runtime_pm runtime_pm; };
struct intel_gt;
struct intel_engine_cs { struct intel_gt *gt; };
struct intel_gt { struct drm_i915_private *i915; struct intel_engine_cs *engine_class[MAX_ENGINE_CLASS + 1][MAX_ENGINE_INSTANCE + 1]; };
struct intel_context { struct intel_engine_cs *engine; struct { int sched_state; } guc_state; int waiting, destroyed; };
struct intel_guc { struct intel_gt *gt; };

static int errors, registered, destroyed, decrements, released;
static struct intel_context *the_ce;

static struct intel_gt *guc_to_gt(struct intel_guc *g) { return g->gt; }
static struct intel_context *g2h_context_lookup(struct intel_guc *g, u32 id) { return id == 7 ? the_ce : NULL; }
static int context_wait_for_deregister_to_register(struct intel_context *ce) { return ce->waiting; }
static int context_destroyed(struct intel_context *ce) { return ce->destroyed; }
static void register_context(struct intel_context *ce, int loop) { registered++; }
static void guc_signal_context_fence(struct intel_context *ce) {}
static void intel_context_put(struct intel_context *ce) {}
static void intel_gt_pm_put_async_untracked(struct intel_gt *gt) {}
static void release_guc_id(struct intel_guc *g, struct intel_context *ce) { released++; }
static void __guc_context_destroy(struct intel_context *ce) { destroyed++; }
static void decr_outstanding_submission_g2h(struct intel_guc *g) { decrements++; }
static u8 guc_class_to_engine_class(u8 guc_class) { return guc_class; }

#include "t_guc_g2h.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

static void
reset(void)
{
	errors = registered = destroyed = decrements = released = 0;
}

int
main(void)
{
	struct drm_i915_private i915 = {{0}};
	static struct intel_gt gt;
	static struct intel_engine_cs eng;
	struct intel_guc guc = { &gt };
	struct intel_context ce = { &eng, { 0 }, 0, 0 };
	u32 msg[1] = { 7 };

	gt.i915 = &i915;
	eng.gt = &gt;
	the_ce = &ce;

	/* a context that waits to be registered again: register it and count the reply */
	ce.waiting = 1;
	reset();
	CHECK(intel_guc_deregister_done_process_msg(&guc, msg, 1) == 0);
	CHECK(registered == 1 && decrements == 1 && destroyed == 0);

	/* a destroyed context: release it and count the reply */
	ce.waiting = 0; ce.destroyed = 1;
	reset();
	CHECK(intel_guc_deregister_done_process_msg(&guc, msg, 1) == 0);
	CHECK(destroyed == 1 && released == 1 && decrements == 1 && registered == 0);

	/* a message nobody asked for: refused, nothing counted, nothing freed */
	ce.waiting = 0; ce.destroyed = 0;
	reset();
	CHECK(intel_guc_deregister_done_process_msg(&guc, msg, 1) == -EPROTO);
	CHECK(decrements == 0 && destroyed == 0 && released == 0 && registered == 0 && errors == 1);

	/* an unknown context and an empty message keep their old answers */
	msg[0] = 9;
	CHECK(intel_guc_deregister_done_process_msg(&guc, msg, 1) == -EPROTO);
	CHECK(intel_guc_deregister_done_process_msg(&guc, msg, 0) == -EPROTO);
	CHECK(decrements == 0);

	/* engine lookup: every slot of the table gives its engine, anything beyond gives NULL */
	for (int c = 0; c <= GUC_LAST_ENGINE_CLASS; c++)
		for (int i = 0; i <= MAX_ENGINE_INSTANCE; i++)
			gt.engine_class[c][i] = &eng;
	CHECK(intel_guc_lookup_engine(&guc, 0, 0) == &eng);
	CHECK(intel_guc_lookup_engine(&guc, GUC_LAST_ENGINE_CLASS, MAX_ENGINE_INSTANCE) == &eng);
	gt.engine_class[2][3] = NULL;
	CHECK(intel_guc_lookup_engine(&guc, 2, 3) == NULL);	/* an empty slot is not an error */
	CHECK(intel_guc_lookup_engine(&guc, GUC_LAST_ENGINE_CLASS + 1, 0) == NULL);
	CHECK(intel_guc_lookup_engine(&guc, 255, 0) == NULL);
	CHECK(intel_guc_lookup_engine(&guc, 0, MAX_ENGINE_INSTANCE + 1) == NULL);
	CHECK(intel_guc_lookup_engine(&guc, 0, 255) == NULL);
	return bad;
}
