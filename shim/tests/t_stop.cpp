/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * _stop may let the kext go only when no stage ever started. A stage 1 that fails leaves gStage at 0, but the shim's
 * threads and the 20 ms interrupts-off checker run from then on.
 */
// extract: shim/src/xnu/xg_kext.cpp _stop
#include <cstddef>
#include <cstdio>

typedef int kern_return_t;
#define KERN_SUCCESS 0
#define KERN_FAILURE 5
struct kmod_info_t;
struct sysctl_oid { int registered; };
struct call { int freed; };
typedef struct call *thread_call_t;
struct lock { int freed; };
typedef struct lock IOLock, IOSimpleLock;

static int gStage, xg_progress;
static sysctl_oid oid1, oid2;
static sysctl_oid *const gOids[] = { &oid1, &oid2 };
static struct call irqoff, wdog, hold, trace;
static thread_call_t gIrqoffCall, gWdogCall, gHoldCall, gTraceCall;
static struct lock stage, logl, snap;
static IOLock *gStageLock = &stage, *gSnapLock = &snap;
static IOSimpleLock *gLogLock = &logl;
static void sysctl_unregister_oid(sysctl_oid *o) { o->registered = 0; }
static bool thread_call_cancel(thread_call_t) { return false; }
static bool thread_call_free(thread_call_t c) { c->freed++; return true; }
static void IOLockFree(IOLock *l) { l->freed++; }
static void IOSimpleLockFree(IOSimpleLock *l) { l->freed++; }

#include "t_stop.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

static int
stop(int done, int progress)
{
	gStage = done;
	xg_progress = progress;
	oid1.registered = oid2.registered = 1;
	irqoff.freed = wdog.freed = hold.freed = trace.freed = stage.freed = logl.freed = snap.freed = 0;
	gIrqoffCall = &irqoff;
	gWdogCall = &wdog;
	gHoldCall = &hold;
	gTraceCall = &trace;
	return _stop(nullptr, nullptr);
}

int
main(void)
{
	/* nothing ran: everything _start made goes */
	CHECK(stop(0, 0) == KERN_SUCCESS);
	CHECK(!oid1.registered && !oid2.registered);
	CHECK(irqoff.freed == 1 && wdog.freed == 1 && hold.freed == 1 && trace.freed == 1);
	CHECK(stage.freed == 1 && logl.freed == 1 && snap.freed == 1);
	/* a stage passed */
	CHECK(stop(1, 10) == KERN_FAILURE);
	/* stage 1 failed, or still runs: the kext stays, whole */
	CHECK(stop(0, 10) == KERN_FAILURE);
	CHECK(oid1.registered && irqoff.freed == 0 && wdog.freed == 0 && stage.freed == 0);
	/* _start could not allocate the checker's call */
	gStage = xg_progress = 0;
	gIrqoffCall = nullptr;
	CHECK(_stop(nullptr, nullptr) == KERN_SUCCESS);
	return bad;
}
