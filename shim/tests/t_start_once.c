/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * A stage whose write failed is written again by the tester, and the kext starts it again. The FreeBSD side must not
 * run a stage's one-shot start code a second time: drm_core_init or an i915 probe twice registers or attaches twice.
 */
// extract: shim/src/fbsd/xg_init.c xg_start_stage
#include <stdio.h>

static int n_kern, n_sched, n_vm, n_misc, n_task, n_pci, n_dma, n_set, n_dump;
static void xg_kern_init(void) { n_kern++; }
static void xg_sched_init(void) { n_sched++; }
static void xg_vm_init(void) { n_vm++; }
static void xg_misc_init(void) { n_misc++; }
static void xg_task_init(void) { n_task++; }
static void xg_pci_init(void) { n_pci++; }
static void xg_dma_init(void) { n_dma++; }
static void xg_run_set(const char *set, int reverse) { n_set++; }
static void xg_newbus_dump(void) { n_dump++; }

#include "t_start_once.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

int
main(void)
{
	xg_start_stage(1);
	xg_start_stage(2);	/* has nothing on this side */
	xg_start_stage(3);
	xg_start_stage(4);
	CHECK(n_kern == 1 && n_vm == 1 && n_pci == 1 && n_dma == 1 && n_set == 1 && n_dump == 1);
	/* the second write of stage 4 after a failure */
	xg_start_stage(4);
	xg_start_stage(3);
	xg_start_stage(1);
	CHECK(n_kern == 1 && n_sched == 1 && n_misc == 1 && n_task == 1 && n_pci == 1 && n_dma == 1);
	CHECK(n_set == 1 && n_dump == 1);
	return bad;
}
