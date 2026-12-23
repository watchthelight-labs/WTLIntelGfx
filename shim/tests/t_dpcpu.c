/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * The table of per-CPU variables: a variable has one block for the whole kext, with a copy of its initial value for
 * every CPU, whoever asks first. The table is locked with interrupts off only, because XNU could switch the owner out
 * otherwise while a thread that must not sleep spins for it, and a block is never given back while it is locked.
 */
// extract: shim/src/fbsd/xg_kern.c xg_spin_lock xg_spin_unlock xg_dpcpu_block
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned u_int;
#define XG_MAXCPU 256
#define XG_DPCPU_MAX 128
#define cpu_spinwait() ((void)0)
#define panic(...) (printf(__VA_ARGS__), puts(""), exit(1))

static struct { const void *tmpl; void *blk; } xg_dpcpu[XG_DPCPU_MAX];
static volatile u_int xg_dpcpu_lock;
static int irq_on = 1, bad, allocs, frees;
static size_t given;
static void (*while_allocating)(void);
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

static int ml_set_interrupts_enabled(int on) { int was = irq_on; irq_on = on; return was; }
static int
atomic_cmpset_acq_int(volatile u_int *p, u_int o, u_int n)
{
	CHECK(!irq_on);
	if (*p != o)
		panic("t_dpcpu: the table is still locked");
	*p = n;
	return 1;
}
static void atomic_store_rel_int(volatile u_int *p, u_int v) { CHECK(!irq_on && *p == 1); *p = v; }
static void *
IOMallocZero(unsigned long n)
{
	void (*f)(void) = while_allocating;

	CHECK(irq_on && xg_dpcpu_lock == 0);	/* it may sleep */
	allocs++;
	given = n;
	while_allocating = NULL;
	if (f != NULL)
		f();
	return calloc(1, n);
}
static void IOFree(void *p, unsigned long n) { CHECK(irq_on && xg_dpcpu_lock == 0 && n == given); frees++; free(p); }

#include "t_dpcpu.inc"

struct var { int a; char b[20]; };
static struct var one = { 7, "one" }, two = { 9, "two" };
static void *other;
static void another_cpu_is_first(void) { other = xg_dpcpu_block(&two, sizeof(two)); }

int
main(void)
{
	struct var *v = xg_dpcpu_block(&one, sizeof(one)), *w;

	CHECK(allocs == 1 && given == sizeof(one) * XG_MAXCPU);
	for (int c = 0; c < XG_MAXCPU; c++)
		CHECK(memcmp(&v[c], &one, sizeof(one)) == 0);
	v[3].a = 100;
	CHECK(xg_dpcpu_block(&one, sizeof(one)) == v && allocs == 1 && v[3].a == 100);

	/* two threads ask for a new variable at once: both get the block that was entered first, and the other one goes */
	while_allocating = another_cpu_is_first;
	w = xg_dpcpu_block(&two, sizeof(two));
	CHECK(w == other && w != v && allocs == 3 && frees == 1 && w[255].a == 9);
	CHECK(xg_dpcpu_block(&two, sizeof(two)) == w && xg_dpcpu_block(&one, sizeof(one)) == v && allocs == 3);
	CHECK(irq_on && xg_dpcpu_lock == 0);

	/* a caller that has interrupts off already gets them back that way */
	irq_on = 0;
	CHECK(xg_dpcpu_block(&one, sizeof(one)) == v && !irq_on);
	return bad;
}
