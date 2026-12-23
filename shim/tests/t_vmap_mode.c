/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * vmap() maps one array of pages at one address with one memory attribute. An array whose pages carry different
 * attributes (WB and WC mixed) cannot be mapped that way and is refused, instead of being mapped with the first
 * page's attribute for all of them. An array with one attribute throughout maps as before.
 */
// extract: xkpi/src/lkpi/linux_page.c vmap
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

struct md { int pat_mode; };
struct page { struct md md; unsigned long long phys; };
#define M_TEMP 0
#define M_WAITOK 0
#define ptoa(n) ((unsigned long)(n) << 12)
#define VM_PAGE_TO_PHYS(p) ((p)->phys)
static void *malloc_(unsigned long n) { return calloc(1, n); }
static void free_(void *p) { free(p); }
#define malloc(n, t, f) malloc_(n)
#define free(p, t) free_(p)

static int calls, last_n, last_attr, added;
static char fake[4096];
static void *
xg_vm_vmap_pa(unsigned long long *pa, unsigned n, int attr)
{
	calls++;
	last_n = n;
	last_attr = attr;
	return fake;
}
static void vmmap_add(void *a, unsigned long sz) { added++; }

#include "t_vmap_mode.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

int
main(void)
{
	struct page p[3] = { { { 1 }, 0x1000 }, { { 1 }, 0x2000 }, { { 2 }, 0x3000 } };
	struct page *wb2[] = { &p[0], &p[1] };
	struct page *mix[] = { &p[0], &p[1], &p[2] };
	struct page *mix2[] = { &p[2], &p[0] };

	CHECK(vmap(wb2, 2, 0, 0) == fake && calls == 1 && last_n == 2 && last_attr == 1 && added == 1);
	CHECK(vmap(mix, 3, 0, 0) == NULL && calls == 1 && added == 1);
	CHECK(vmap(mix2, 2, 0, 0) == NULL && calls == 1);
	CHECK(vmap(wb2, 0, 0, 0) == NULL && calls == 1);
	return bad;
}
