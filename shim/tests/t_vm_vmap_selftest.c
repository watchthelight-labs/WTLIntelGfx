/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * The stage 1 vmap self test maps nine pages out of three separate physical ranges (3 + 1 + 5, issue #26) and fails
 * when any page is not entered right after the mapping is returned. The stubs model IOKit: a mapping in which some
 * pages stay unentered must fail the test, a complete one must pass.
 */
// extract: shim/src/fbsd/xg_vm.c xg_vm_vmap_selftest
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint64_t vm_paddr_t;
typedef uintptr_t vm_offset_t;
#define PAGE_SIZE 4096UL
#define ptoa(n) ((unsigned long)(n) * PAGE_SIZE)
#define M_XGVM 0
#define M_WAITOK 0
#define M_ZERO 0
#define VM_MEMATTR_WRITE_BACK 6
#define printf(...) ((void)0)

static char *arena;
static size_t arena_used;
static int calls;
static vm_paddr_t pa_base[8];
static void *
contigmalloc(unsigned long size, void *t, int f, vm_paddr_t lo, vm_paddr_t hi, unsigned long al, unsigned long bd)
{
	void *p = arena + arena_used;
	pa_base[calls] = 0x40000000ULL + (vm_paddr_t)(calls + 1) * 0x1000000ULL;	/* never adjacent to another block */
	calls++;
	arena_used += size;
	return p;
}
static void contigfree(void *p, unsigned long size, void *t) { }
static vm_paddr_t
pmap_kextract(vm_offset_t va)
{
	size_t off = va - (vm_offset_t)arena;
	int blk = 0;
	size_t start = 0;
	/* blocks are 3, 1 and 5 pages in that order */
	static const int np[3] = { 3, 1, 5 };
	for (; blk < 3; blk++) {
		if (off < start + np[blk] * PAGE_SIZE)
			return pa_base[blk] + (off - start);
		start += np[blk] * PAGE_SIZE;
	}
	return 0;
}
static int unentered = -1;	/* page index that the IOKit stub leaves unentered, -1 for none */
static int vmap_fails;
static void *view;
static void *
xg_vm_vmap_pa(unsigned long long *pa, int n, int memattr)
{
	return vmap_fails ? NULL : view;
}
static unsigned long long
xg_vm_x_entered(const void *va)
{
	size_t k = ((const char *)va - (const char *)view) / PAGE_SIZE;
	return (int)k == unentered ? 0 : pmap_kextract((vm_offset_t)arena + k * PAGE_SIZE);
}
static int xg_vm_vunmap(void *p) { return 0; }

#include "t_vm_vmap_selftest.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)
#undef printf

static int
run(int skip, int fail)
{
	memset(arena, 0, 9 * PAGE_SIZE);
	arena_used = 0;
	calls = 0;
	unentered = skip;
	vmap_fails = fail;
	return xg_vm_vmap_selftest();
}

int
main(void)
{
	arena = calloc(1, 9 * PAGE_SIZE);
	view = arena;	/* the mapping aliases the pages, as a real one does */
	CHECK(run(-1, 0) == 0);		/* all nine pages entered: quiet */
	for (int k = 0; k < 9; k++)	/* any single missing page, in each of the three ranges, fails the stage */
		CHECK(run(k, 0) < 0);
	CHECK(run(-1, 1) < 0);		/* a mapping that cannot be made fails too */
	return bad;
}
