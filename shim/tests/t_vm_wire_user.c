/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * xg_vm_run_wire_user must wire a user page run and nothing else: a lookup that lands on a shim page run (a GEM
 * buffer mapped into a process) has to come back NULL so that vm_fault_quick_hold_pages refuses the page.
 */
// extract: shim/src/fbsd/xg_vm.c xg_vm_run_wire_user
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint64_t vm_paddr_t;
typedef unsigned int u_int;
#define PAGE_SIZE 4096UL
#define ptoa(n) ((unsigned long)(n) * PAGE_SIZE)
#define XG_RUN_PAGES 1
#define XG_RUN_USER 4
#define VPRC_WIRE_COUNT(x) ((x) & 0x3fffffffU)
struct vm_page { volatile u_int ref_count; };
struct xg_vm_run {
	uint64_t pa;
	unsigned long npages;
	int kind;
	struct vm_page pages[4];
};
static struct xg_vm_run runs[2];
static struct xg_vm_run *
lookup_le(vm_paddr_t pa)
{
	struct xg_vm_run *best = NULL;
	for (int i = 0; i < 2; i++)
		if (runs[i].npages && runs[i].pa <= pa && (!best || runs[i].pa > best->pa))
			best = &runs[i];
	return best;
}
#define XG_VM_RUN_PCTRIE_LOOKUP_LE(h, pa) lookup_le(pa)
static int xg_vm_mtx;
#define mtx_lock(m) ((void)(m))
#define mtx_unlock(m) ((void)(m))
#define atomic_load_int(p) (*(p))
static int
atomic_fcmpset_int(volatile u_int *p, u_int *old, u_int nw)
{
	if (*p == *old) { *p = nw; return 1; }
	*old = *p;
	return 0;
}
#define xg_vm_runs 0

#include "t_vm_wire_user.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

int
main(void)
{
	bool dying;
	struct xg_vm_run *r;

	runs[0] = (struct xg_vm_run){ .pa = 0x10000, .npages = 4, .kind = XG_RUN_PAGES };
	runs[0].pages[0].ref_count = 1;
	runs[1] = (struct xg_vm_run){ .pa = 0x80000, .npages = 1, .kind = XG_RUN_USER };
	runs[1].pages[0].ref_count = 1;

	/* a shim page in the middle of a PAGES run: refused, nothing wired */
	r = xg_vm_run_wire_user(0x10000 + 2 * PAGE_SIZE, &dying);
	CHECK(r == NULL);
	CHECK(!dying);
	CHECK(runs[0].pages[0].ref_count == 1);

	/* the good case: a user page is wired once */
	r = xg_vm_run_wire_user(0x80000, &dying);
	CHECK(r == &runs[1]);
	CHECK(runs[1].pages[0].ref_count == 2);

	/* a user page whose last wiring is gone is dying, not wired again */
	runs[1].pages[0].ref_count = 0;
	r = xg_vm_run_wire_user(0x80000, &dying);
	CHECK(r == NULL);
	CHECK(dying);

	/* an address that no run covers */
	r = xg_vm_run_wire_user(0x20000, &dying);
	CHECK(r == NULL);
	CHECK(!dying);
	return bad;
}
