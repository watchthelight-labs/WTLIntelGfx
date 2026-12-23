/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * Some ioctls choose the size of a kernel allocation: execbuffer2 with its buffer count and its number of timeline
 * fences, a userptr with its length. XNU refuses a plain block above 2 GiB, and it panics for a contiguous one of
 * 512 GiB and more. i915 tests for NULL in all these places, so the shim has to hand NULL on instead of a panic.
 */
// extract: shim/src/fbsd/xg_mem.c xg_nw_size xg_nw_note_open (malloc) xg_contig_bucket xg_contig_lock_acquire
// extract: shim/src/fbsd/xg_mem.c xg_contig_lock_release xg_contig_find xg_hdr_of free contigmalloc
// extract: shim/src/fbsd/xg_vm.c vm_fault_quick_hold_pages
#include <limits.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the host's allocator under other names: the shim's malloc and free take the usual ones below */
static void *host_alloc(size_t n) { return aligned_alloc(4096, (n + 4095) & ~4095ul); }
static void host_free(void *p) { free(p); }
#define malloc xg_malloc
#define free xg_free

typedef unsigned u_int;
typedef unsigned long u_long, vm_offset_t, vm_size_t, vm_paddr_t;
typedef int vm_prot_t;
typedef void *vm_map_t, *xg_vm_xmem_t;
struct malloc_type { const char *ks_shortdesc; };
struct xg_spin { unsigned long long t0; unsigned n, counted; };
struct xg_hdr { size_t size; uint32_t magic; uint32_t pool; };
struct xg_contig { void *addr; unsigned long size; struct xg_contig *next; };
#define M_NOWAIT 0x1
#define M_WAITOK 0x2
#define M_ZERO 0x100
#define XG_HDR 16
#define XG_MAGIC 0x5867414cu
#define XG_CONTIG_BUCKETS 1024
#define PAGE_SHIFT 12
#define PAGE_SIZE 4096ul
#define PAGE_MASK 4095ul
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define trunc_page(x) ((x) & ~(PAGE_SIZE - 1))
#define round_page(x) (((x) + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1))
#define atop(x) ((x) >> PAGE_SHIFT)
#define cpu_spinwait() ((void)0)
#define xg_spin_note(s, kind, name, file, line, owner) ((void)(s))
#define atomic_load_acq_int(p) (*(p))
/* the only lock here is the contig table's: with interrupts on XNU could switch its owner out */
#define atomic_cmpset_acq_int(p, o, n) (bad_lock += irq_on, *(p) == (u_int)(o) ? (*(p) = (n), 1) : 0)
#define atomic_store_rel_int(p, v) (bad_lock += irq_on, *(p) = (v))
#define atomic_add_int(p, v) (*(p) += (v))
#define atomic_subtract_int(p, v) (*(p) -= (v))
static u_int atomic_fetchadd_int(volatile u_int *p, int v) { u_int old = *p; *p += v; return old; }
static int irq_on = 1, bad_lock, may_sleep = 1;
static int ml_set_interrupts_enabled(int on) { int was = irq_on; irq_on = on; return was; }

static struct malloc_type M_KMALLOC[1] = { { "lkpikmalloc" } }, M_XGVM[1] = { { "xgvm" } }, bsd[1] = { { "bsdcode" } };
static struct xg_contig *xg_contig_tab[XG_CONTIG_BUCKETS];
static volatile u_int xg_contig_lock, xg_nw_state = 2, xg_nw_open;	/* the reserve is up, and empty */
static size_t xg_nw_open_max;
static int preempt_on = 1;
static int preemption_enabled(void) { return preempt_on; }
static void xg_nw_start(void) { }
static struct xg_hdr *xg_nw_take(size_t total) { return NULL; }
static bool xg_nw_give(struct xg_hdr *h) { return false; }

/* a panic ends the call under test, and the rest of the test goes on */
static jmp_buf stopped;
static char why[200];
#define panic(...) do { snprintf(why, sizeof(why), __VA_ARGS__); longjmp(stopped, 1); } while (0)

/* XNU: kalloc_large and kmem_alloc_guard_internal with 39 significant bits, for a machine up to 128 GiB */
static int live, memory_short;
static unsigned long contig_asked;
static void *
IOMalloc(unsigned long n)
{
	bad_lock += may_sleep && !irq_on;	/* called with one of the shim's locks held */
	if (n > 1ul << 31 || (memory_short && n > 32768))
		return NULL;
	live++;
	return host_alloc(n);
}
static void *IOMallocZero(unsigned long n) { void *p = IOMalloc(n); return p == NULL ? NULL : memset(p, 0, n); }
static void IOFree(void *p, unsigned long n) { bad_lock += may_sleep && !irq_on; live--; host_free(p); }
static void *
IOMallocContiguous(unsigned long n, unsigned long align, unsigned long long *pa)
{
	contig_asked = n;
	if (n >> 39)
		panic("kmem: invalid size %lu", n);
	if (n == 0 || n > 1ul << 30)	/* above: no such run of free pages */
		return NULL;
	live++;
	*pa = 0x1000000;
	return host_alloc(n);
}
static void IOFreeContiguous(void *p, unsigned long n) { live--; host_free(p); }

/* what vm_fault_quick_hold_pages needs of xg_vm.c: every page is a new user page */
#define XG_VM_MAXUSER 0x00007ffffffff000ul
#define VM_PROT_WRITE 2
#define VM_MEMATTR_DEFAULT 6
#define XG_RUN_USER 4
#define PQ_NONE 255
struct vm_page { u_int ref_count; };
typedef struct vm_page *vm_page_t;
struct xg_vm_hold { volatile u_int refs; xg_vm_xmem_t xm; };
struct xg_vm_run { uint64_t pa; int kind; struct xg_vm_hold *hold; struct vm_page pages[1]; };
static int wired;
static void xg_vm_init(void) { }
static xg_vm_xmem_t
xg_vm_x_hold_user(unsigned long start, unsigned n, int write, unsigned long long *pa)
{
	for (unsigned i = 0; i < n; i++)
		pa[i] = 0x40000000ull + i * PAGE_SIZE;
	wired += n;
	return &wired;
}
static struct xg_vm_run *xg_vm_run_wire_user(uint64_t pa, bool *dying) { *dying = false; return NULL; }
static struct xg_vm_run *xg_vm_run_find(uint64_t pa) { return NULL; }
static struct xg_vm_run *xg_vm_run_new(int n, int kind);
static int xg_vm_run_insert(struct xg_vm_run *r) { return 0; }
static void xg_vm_page_init(vm_page_t m, uint64_t pa, int attr) { }
static void vm_page_unwire(vm_page_t m, int q) { }
static void pause(const char *w, int t) { }
static void xg_vm_hold_put(struct xg_vm_hold *h);

#include "t_alloc_refused.inc"

static struct xg_vm_run *
xg_vm_run_new(int n, int kind)
{
	struct xg_vm_run *r = xg_malloc(sizeof(*r), M_XGVM, M_WAITOK | M_ZERO);

	r->kind = kind;
	return r;
}
static struct xg_vm_hold *held;
static void
xg_vm_hold_put(struct xg_vm_hold *h)
{
	held = h;
	if (--h->refs == 0)
		xg_free(h, M_XGVM);
}

#define PANICKED ((void *)-1)
static void *
ask(size_t size, struct malloc_type *type, int flags)
{
	return setjmp(stopped) != 0 ? PANICKED : xg_malloc(size, type, flags);
}
static void *
ask_contig(unsigned long size, int flags)
{
	contig_asked = 0;
	return setjmp(stopped) != 0 ? PANICKED : contigmalloc(size, M_KMALLOC, flags, 0, ~0ul, PAGE_SIZE, 0);
}
static int
hold(unsigned long addr, unsigned long len, vm_page_t *ma)
{
	return setjmp(stopped) != 0 ? -2 : vm_fault_quick_hold_pages(NULL, addr, len, VM_PROT_WRITE, ma, INT_MAX);
}

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

#define EXEC_ENTRY 136ul	/* execbuffer2: struct drm_i915_gem_exec_object2 and struct eb_vma for each buffer */
#define EXEC_FENCE 32ul		/* struct eb_fence, for each timeline fence */

int
main(void)
{
	vm_page_t ma[3];
	unsigned char *p;
	int sum = 0;

	/* execbuffer2 takes a buffer count up to INT_MAX, and 15790319 is the first one above 2 GiB */
	CHECK(ask((INT_MAX + 2ul) * EXEC_ENTRY, M_KMALLOC, M_WAITOK) == NULL);
	CHECK(ask((15790319 + 2ul) * EXEC_ENTRY, M_KMALLOC, M_WAITOK) == NULL);
	/* the page array of a userptr of 1 TiB, and a property blob of the largest length */
	CHECK(ask((1ul << 40) / PAGE_SIZE * sizeof(void *), M_KMALLOC, M_WAITOK) == NULL);
	CHECK(ask(INT_MAX, M_KMALLOC, M_WAITOK | M_ZERO) == NULL);
	/* with the header in front these would wrap around to a few bytes */
	CHECK(ask(SIZE_MAX, M_KMALLOC, M_WAITOK) == NULL && ask(SIZE_MAX - XG_HDR + 1, bsd, M_WAITOK) == NULL);

	/* FreeBSD code does not test after M_WAITOK: there it stays a panic, and it names the type */
	CHECK(ask(3ul << 30, bsd, M_WAITOK) == PANICKED && strstr(why, "bsdcode") != NULL);
	CHECK(ask(3ul << 30, bsd, M_NOWAIT) == NULL);

	/* sizes that XNU can serve are served, for both */
	p = ask(100000, M_KMALLOC, M_WAITOK | M_ZERO);
	CHECK(p != NULL && p != PANICKED && live == 1);
	for (int i = 0; i < 100000; i++)
		sum += p[i];
	CHECK(sum == 0);
	xg_free(p, M_KMALLOC);
	p = ask(64, bsd, M_WAITOK);
	CHECK(p != NULL && p != PANICKED);
	xg_free(p, bsd);
	CHECK(live == 0);

	/* kmalloc above a page is contiguous: 2^34 timeline fences are the first size XNU panics for */
	CHECK(ask_contig((1ul << 34) * EXEC_FENCE, M_WAITOK) == NULL);
	CHECK(ask_contig((1ul << 53) * EXEC_FENCE, M_WAITOK) == NULL);
	CHECK(ask_contig(~0ul, M_WAITOK) == NULL);
	CHECK(ask_contig(1ul << 31, M_WAITOK) == NULL && contig_asked == 1ul << 31);	/* XNU decides up to 2 GiB */
	p = ask_contig(3 * PAGE_SIZE + 1, M_WAITOK | M_ZERO);
	CHECK(p != NULL && p != PANICKED && contig_asked == 4 * PAGE_SIZE && p[0] == 0 && p[4 * PAGE_SIZE - 1] == 0);
	xg_free(p, M_KMALLOC);
	CHECK(live == 0);

	/* the reserve has no such blocks: with preemption off XNU is asked all the same, and debug.xegfx_mem counts it */
	CHECK(xg_nw_open == 0);
	preempt_on = 0;
	p = ask_contig(PAGE_SIZE, M_NOWAIT);
	preempt_on = 1;
	CHECK(p != NULL && p != PANICKED && xg_nw_open == 1 && xg_nw_open_max == PAGE_SIZE);
	xg_free(p, M_KMALLOC);
	CHECK(live == 0);

	/* the shim's own list for a userptr has one entry per page as well */
	CHECK(hold(0x100000000ul, 1ul << 40, ma) == -1);
	memory_short = 1;		/* far below 2 GiB, with the kernel's address space or memory used up */
	CHECK(hold(0x100000000ul, 1ul << 30, ma) == -1);
	memory_short = 0;
	CHECK(live == 0 && wired == 0);
	CHECK(hold(0x100000123ul, 2 * PAGE_SIZE, ma) == 3 && wired == 3 && held->refs == 3);
	CHECK(live == 4);		/* three page runs and the hold; the list is gone */
	CHECK(bad_lock == 0 && irq_on);

	/* a caller that has interrupts off already gets them back that way */
	may_sleep = irq_on = preempt_on = 0;
	p = ask_contig(PAGE_SIZE, M_NOWAIT);
	CHECK(p != NULL && p != PANICKED && !irq_on);
	xg_free(p, M_KMALLOC);
	CHECK(!irq_on && bad_lock == 0 && live == 4);
	return bad;
}
