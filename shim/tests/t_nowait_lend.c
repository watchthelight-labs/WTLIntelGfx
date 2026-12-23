/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * An M_NOWAIT malloc with preemption off must not enter IOMalloc while the reserve holds any block that is large
 * enough: IOMalloc sleeps when its zone has to grow, and XNU panics on a thread that sleeps there. A thread that may
 * sleep has to leave the larger classes alone. Borrowed blocks must go back to the class they came from. A class is
 * locked with interrupts off only: XNU could switch its owner out otherwise, and those who may not sleep would spin.
 */
// extract: shim/src/fbsd/xg_mem.c xg_nw_size xg_nw_class_of xg_nw_lock xg_nw_unlock xg_nw_refill xg_nw_kick
// extract: shim/src/fbsd/xg_mem.c xg_nw_start xg_nw_take xg_nw_note_open xg_nw_give (malloc) xg_hdr_of free xg_mem_diag
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the host's allocator under other names: the shim's malloc and free take the usual ones below */
static void *host_alloc(size_t n) { return calloc(1, n); }
static void host_free(void *p) { free(p); }
#define malloc xg_malloc
#define free xg_free

typedef unsigned u_int;
typedef void *xg_call_t;
struct malloc_type { const char *ks_shortdesc; };
static struct malloc_type M_KMALLOC[1];
struct xg_spin { unsigned long long t0; unsigned n, counted; };
#define M_NOWAIT 0x1
#define M_WAITOK 0x2
#define M_ZERO 0x100
#define XG_TC_PRIORITY_KERNEL 1
#define XG_HDR 16
#define XG_MAGIC 0x5867414cu
#define XG_NW_CLASSES 7
#define XG_NW_CAP 512
#define XG_NW_LOW 128
struct xg_hdr { size_t size; uint32_t magic; uint32_t pool; };
struct xg_nw_class { volatile u_int lock; int count; void *items[XG_NW_CAP]; };
static struct xg_nw_class xg_nw[XG_NW_CLASSES];
static xg_call_t xg_nw_call;
static volatile u_int xg_nw_state, xg_nw_pending, xg_nw_misses, xg_nw_lent, xg_nw_open;
static size_t xg_nw_open_max;

#define panic(...) (printf(__VA_ARGS__), puts(""), exit(1))
static int irq_on = 1, bad_lock;
static int ml_set_interrupts_enabled(int on) { int was = irq_on; irq_on = on; return was; }
#define IS_CLASS(p) ((uintptr_t)(p) >= (uintptr_t)xg_nw && (uintptr_t)(p) < (uintptr_t)(xg_nw + XG_NW_CLASSES))
static int
atomic_cmpset_acq_int(volatile u_int *p, u_int o, u_int n)
{
	if (*p != o)
		panic("t_nowait_lend: a lock is still held");
	bad_lock += irq_on;
	*p = n;
	return 1;
}
#define atomic_cmpset_int(p, o, n) (*(p) == (u_int)(o) ? (*(p) = (n), 1) : 0)
static void
atomic_store_rel_int(volatile u_int *p, u_int v)
{
	if (IS_CLASS(p))
		bad_lock += irq_on || *p == 0;	/* given back while interrupts are still off, and only by an owner */
	*p = v;
}
#define atomic_load_acq_int(p) (*(p))
#define atomic_add_int(p, v) (*(p) += (v))
#define cpu_spinwait() ((void)0)
#define xg_spin_note(s, kind, name, file, line, owner) ((void)(s))

static int preempt_off, unsafe_calls, plain_calls, bad_free, frees;
static size_t sizes[16384];
static unsigned char *blocks[16384];
static int nblocks;
static int preemption_enabled(void) { return preempt_off == 0; }
static void *
IOMalloc(unsigned long n)
{
	if (preempt_off || !irq_on)
		unsafe_calls++;		/* the real one may sleep here */
	plain_calls++;
	blocks[nblocks] = host_alloc(n + 16);
	memset(blocks[nblocks] + n, 0x5a, 16);
	sizes[nblocks] = n;
	return blocks[nblocks++];
}
/* the 16 bytes behind a block belong to somebody else */
static int
behind(int i)
{
	int n = 0;

	for (int k = 0; blocks[i] != NULL && k < 16; k++)
		n += blocks[i][sizes[i] + k] != 0x5a;
	return n;
}
static void *IOMallocZero(unsigned long n) { return IOMalloc(n); }
static void
IOFree(void *p, unsigned long n)
{
	for (int i = 0; i < nblocks; i++)
		if (blocks[i] == p) {
			bad_free += sizes[i] != n || behind(i) != 0 || !irq_on;
			frees++;
			blocks[i] = NULL;
			host_free(p);
			return;
		}
	bad_free++;
}
static void IOFreeContiguous(void *p, unsigned long n) { bad_free++; }
static unsigned long xg_contig_find(const void *p, bool remove) { return 0; }
static void *
thread_call_allocate_with_options(void (*fn)(void *, void *), void *a, int pri, u_int opt)
{
	return &xg_nw;
}
static int kicked, refill_begins;
static void
thread_call_enter1_delayed(xg_call_t c, void *a, unsigned long long t)
{
	kicked++;
	if (refill_begins)	/* on another CPU, at once: it has passed the class that asked */
		xg_nw_pending = 0;
}

#include "t_nowait_lend.inc"

static int failed;
#define CHECK(c) do { if (!(c)) { printf("t_nowait_lend: line %d: %s\n", __LINE__, #c); failed++; } } while (0)

static int
filled(int from)
{
	int n = 0;

	for (int c = from; c < XG_NW_CLASSES; c++)
		n += xg_nw[c].count;
	return n;
}

int
main(void)
{
	static struct malloc_type type = { "test" };
	static void *got[2048];
	char diag[192];
	int n, before, calls, dirty = 0, outside = 0;
	unsigned char *b;

	/* the first M_WAITOK block fills the reserve: 256 of each class */
	b = xg_malloc(100, &type, M_WAITOK);
	xg_free(b, &type);
	CHECK(xg_nw_state == 2 && filled(0) == 7 * XG_NW_CAP / 2);

	/* under a spinlock, more blocks than the class has, before the refill gets a CPU */
	preempt_off = 1;
	calls = plain_calls;
	for (n = 0; n < 1000; n++) {
		b = got[n] = xg_malloc(100, &type, M_NOWAIT | M_ZERO);
		for (int i = 0; i < 100; i++)
			dirty += b[i] != 0;
		memset(b, 0xa5, 100);
		outside += xg_hdr_of(b)->pool == 0 || xg_nw_size((int)xg_hdr_of(b)->pool - 1) < 100 + XG_HDR;
	}
	CHECK(unsafe_calls == 0 && plain_calls == calls);
	CHECK(dirty == 0 && outside == 0);
	CHECK(kicked == 1);			/* one refill is enough, and it is still on its way */
	CHECK(xg_nw_misses == 1000 - 256 && xg_nw_lent == 1000 - 256 && xg_nw_open == 0);
	CHECK(xg_nw[0].count == 256);		/* 64 bytes are too small to help */

	/* every block goes back where it came from, still under the lock */
	for (n = 0; n < 1000; n++)
		xg_free(got[n], &type);
	CHECK(filled(0) == 7 * XG_NW_CAP / 2 && bad_free == 0);
	for (int c = 0; c < XG_NW_CLASSES; c++)
		CHECK(xg_nw[c].count == XG_NW_CAP / 2);

	/* M_ZERO clears what was asked for, no more and no less: 112 bytes fill a block of 128 to its end */
	for (int zero = 0; zero <= 1; zero++) {
		for (n = 0; n < 600; n++) {
			b = got[n] = xg_malloc(112, &type, M_NOWAIT | (zero ? M_ZERO : 0));
			for (int i = 0; zero && i < 112; i++)
				dirty += b[i] != 0;
			memset(b, 0xa5, 112);
		}
		while (n > 0)
			xg_free(got[--n], &type);
	}
	for (int i = 0; i < nblocks; i++)
		outside += behind(i);
	CHECK(dirty == 0 && outside == 0);
	preempt_off = 0;
	xg_nw_refill(NULL, NULL);

	/* the class that lends asks for its own refill, for the case that the one on its way has passed it already */
	preempt_off = 1;
	refill_begins = 1;
	for (n = 0; n < 256 + XG_NW_LOW; n++)	/* 256 of 128 bytes, then 128 of 256 bytes */
		got[n] = xg_malloc(100, &type, M_NOWAIT);
	CHECK(xg_nw[1].count == 0 && xg_nw[2].count == XG_NW_LOW);
	kicked = 0;
	got[n++] = xg_malloc(100, &type, M_NOWAIT);
	CHECK(kicked == 2);
	refill_begins = 0;
	while (n > 0)
		xg_free(got[--n], &type);
	preempt_off = 0;
	xg_nw_refill(NULL, NULL);

	/* twice as many blocks as a class can hold come back: the rest is freed, with the size it was made with */
	for (n = 0; n < 1024; n++) {
		if (n % 256 == 0)
			xg_nw_refill(NULL, NULL);
		got[n] = xg_malloc(100, &type, M_NOWAIT);
	}
	calls = frees;
	while (n > 0)
		xg_free(got[--n], &type);
	CHECK(xg_nw[1].count == XG_NW_CAP && frees == calls + 1024 - XG_NW_CAP && bad_free == 0);
	CHECK(xg_nw[2].lock == 0 && xg_nw[2].count == XG_NW_CAP / 2);	/* what lies behind a full class */
	while (xg_nw[1].count > XG_NW_CAP / 2)		/* half full again, for the next case */
		IOFree(xg_hdr_of(xg_malloc(100, &type, M_NOWAIT)), 128);
	CHECK(bad_free == 0);

	/* a thread that may sleep takes its own class and then IOMalloc, never the larger classes */
	before = filled(2);
	calls = plain_calls;
	for (n = 0; n < 300; n++)
		got[n] = xg_malloc(100, &type, M_NOWAIT);
	CHECK(filled(2) == before && plain_calls == calls + 300 - 256 && unsafe_calls == 0);
	for (n = 0; n < 300; n++)
		xg_free(got[n], &type);
	CHECK(bad_free == 0);

	/* what is left: above the largest class, and with every larger class empty. Both still get memory, and count */
	preempt_off = 1;
	b = xg_malloc(5000, &type, M_NOWAIT);
	CHECK(b != NULL && unsafe_calls == 1 && xg_nw_open == 1 && xg_nw_open_max == 5000);
	xg_free(b, &type);
	for (n = 0; n < XG_NW_CAP; n++)		/* 256 of 2048 bytes, then 256 of 4096 */
		got[n] = xg_malloc(1500, &type, M_NOWAIT);
	CHECK(filled(5) == 0 && unsafe_calls == 1);
	b = xg_malloc(1500, &type, M_NOWAIT);
	CHECK(b != NULL && unsafe_calls == 2 && xg_nw_open == 2 && xg_nw_open_max == 5000);
	xg_free(b, &type);
	while (n > 0)
		xg_free(got[--n], &type);
	preempt_off = 0;
	CHECK(bad_free == 0);

	xg_mem_diag(diag, sizeof(diag));
	CHECK(strstr(diag, ", lent ") != NULL && strstr(diag, ", unsafe 2 up to 5000") != NULL);
	CHECK(bad_lock == 0 && irq_on);

	/* a caller that has interrupts off already gets them back that way, in every class and when all are empty */
	preempt_off = 1;
	irq_on = 0;
	calls = 0;
	for (n = 0; n < 1000; n++) {
		got[n] = xg_malloc(100, &type, M_NOWAIT);
		calls += irq_on;
	}
	while (n > 0) {
		xg_free(got[--n], &type);
		calls += irq_on;
	}
	CHECK(calls == 0 && bad_lock == 0);
	return failed != 0;
}
