/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * The NVRAM trace has two owners: a stage that has xegfx.nvram_trace=1 in debug.xegfx_env, and the debug.xegfx_trace
 * sysctl. A stage must neither switch off a trace the sysctl started, nor leave on one it started itself, and the
 * sysctl must keep what a stage started running only until the stage ends.
 */
// extract: shim/src/xnu/xg_kext.cpp xg_trace_update xg_trace_stage_begin xg_trace_stage_end xg_trace_sysctl_set
#include <cstdio>

static bool gTraceOn, gTraceSysctl, gTraceStage;
static int gTraceCall = 1, writes, enters, cancels;
static void xg_trace_write(void) { writes++; }
static void thread_call_enter(int) { enters++; }
static void thread_call_cancel(int) { cancels++; }

#include "t_trace_flags.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

static void
reset(void)
{
	gTraceOn = gTraceSysctl = gTraceStage = false;
	writes = enters = cancels = 0;
}

int
main(void)
{
	/* no trace anywhere: a stage does nothing */
	reset();
	bool st = xg_trace_stage_begin(false);
	xg_trace_stage_end(st);
	CHECK(!gTraceOn && enters == 0 && cancels == 0);

	/* a stage with the env switch traces for its length and then stops */
	reset();
	st = xg_trace_stage_begin(true);
	CHECK(gTraceOn && enters == 1);
	xg_trace_stage_end(st);
	CHECK(!gTraceOn && cancels == 1);

	/* a trace the sysctl started survives a stage with and without the env switch */
	reset();
	xg_trace_sysctl_set(true);
	CHECK(gTraceOn && gTraceSysctl && enters == 1);
	st = xg_trace_stage_begin(false);
	xg_trace_stage_end(st);
	CHECK(gTraceOn && cancels == 0);
	st = xg_trace_stage_begin(true);
	xg_trace_stage_end(st);
	CHECK(gTraceOn && cancels == 0);
	xg_trace_sysctl_set(false);
	CHECK(!gTraceOn && cancels == 1);

	/* the sysctl switched off during a stage without the env switch stops the trace at once */
	reset();
	xg_trace_sysctl_set(true);
	st = xg_trace_stage_begin(false);
	xg_trace_sysctl_set(false);
	CHECK(!gTraceOn);
	xg_trace_stage_end(st);
	CHECK(!gTraceOn && enters == 1 && cancels == 1);

	/* the sysctl on and off in the middle of a stage that has the env switch: the stage keeps its trace to its end */
	reset();
	st = xg_trace_stage_begin(true);
	xg_trace_sysctl_set(true);
	xg_trace_sysctl_set(false);
	CHECK(gTraceOn && cancels == 0);	/* the stage still wants it */
	xg_trace_stage_end(st);
	CHECK(!gTraceOn);
	return bad;
}
