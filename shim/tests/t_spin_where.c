/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * debug.xegfx_spin tells the longest wait for a lock and the place of that wait. Both have to come from the same spin,
 * also when several CPUs spin at once, and a spin must never wait for the record itself.
 */
// extract: shim/src/fbsd/xg_lock.c xg_spin_note xg_spin_where
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned u_int;
struct xg_spin { unsigned long long t0; unsigned int n, counted; };
int xg_spin_panic = 1;
unsigned long long xg_spin_max_us;
unsigned int xg_spin_long;
static volatile u_int xg_spin_max_lock;
static const char *xg_spin_max_kind, *xg_spin_max_file;
static int xg_spin_max_line;

static int bad, irq_on = 1, panics;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)
#define panic(...) (panics++, (void)sizeof(printf(__VA_ARGS__)))
static struct { int td_critnest; struct { int md_spinlock_count; } td_md; } curthread_, *curthread = &curthread_;
static int cpu_number(void) { return 0; }
static int ml_get_interrupts_enabled(void) { return irq_on; }
static int ml_set_interrupts_enabled(int on) { int was = irq_on; irq_on = on; return was; }
static unsigned long long clock_ns = 1000;	/* 0 would read as "not started" */
static unsigned long long mach_absolute_time(void) { return clock_ns; }
static void absolutetime_to_nanoseconds(unsigned long long t, unsigned long long *ns) { *ns = t; }
static void cpu_spinwait(void) { printf("t_spin_where: somebody waits for the record\n"); exit(1); }
static void (*before_lock)(void);
static int
atomic_cmpset_acq_int(volatile u_int *p, u_int o, u_int n)
{
	void (*f)(void) = before_lock;

	before_lock = NULL;
	if (f != NULL)
		f();
	return *p == o ? (*p = n, 1) : 0;
}
static void (*after_unlock)(void);
static void
atomic_store_rel_int(volatile u_int *p, u_int v)
{
	void (*f)(void) = after_unlock;

	CHECK(*p == 1);
	*p = v;
	after_unlock = NULL;
	if (f != NULL)
		f();
}

#include "t_spin_where.inc"

/* one sample is taken every 64 turns */
static void
turns(struct xg_spin *s, int us, const char *kind, const char *file, int line)
{
	clock_ns += us * 1000ull;
	for (int i = 0; i < 64; i++)
		xg_spin_note(s, kind, "name", file, line, 0);
}
static int
where(const char *want)
{
	char b[72];

	CHECK(xg_spin_where(b, sizeof(b)) == xg_spin_max_us);
	if (strcmp(b, want) != 0)
		printf("\"%s\", not \"%s\"\n", b, want);
	return strcmp(b, want) == 0;
}

/* another CPU enters a longer wait between a CPU's look at the maximum and its lock of the record */
static void
another_cpu(void)
{
	xg_spin_max_us = 900000;
	xg_spin_max_kind = "mtx";
	xg_spin_max_file = "b.c";
	xg_spin_max_line = 5;
}

int
main(void)
{
	struct xg_spin a = { 0, 0, 0 }, b = a, c = a;
	char small[12];

	CHECK(where("none"));
	turns(&a, 0, "mtx", "/src/i915/intel_uncore.c", 449);
	CHECK(xg_spin_max_us == 0 && where("none"));		/* the first sample only starts the clock */
	turns(&a, 30, "mtx", "/src/i915/intel_uncore.c", 449);
	CHECK(xg_spin_max_us == 30 && where("mtx at intel_uncore.c:449"));

	/* a second CPU starts later and overtakes, and then the first one is ahead once more */
	turns(&b, 0, "spin mtx", "xg_task.c", 392);
	turns(&b, 20, "spin mtx", "xg_task.c", 392);
	CHECK(xg_spin_max_us == 30 && where("mtx at intel_uncore.c:449"));
	turns(&b, 20, "spin mtx", "xg_task.c", 392);
	CHECK(xg_spin_max_us == 40 && where("spin mtx at xg_task.c:392"));
	turns(&a, 0, "mtx", "/src/i915/intel_uncore.c", 449);
	CHECK(xg_spin_max_us == 70 && where("mtx at intel_uncore.c:449"));

	/* the record is in use: this sample is lost as a whole, and the next one counts */
	xg_spin_max_lock = 1;
	turns(&a, 50, "mtx", "a.c", 1);
	CHECK(xg_spin_max_us == 70);
	xg_spin_max_lock = 0;
	CHECK(where("mtx at intel_uncore.c:449"));
	turns(&a, 10, "mtx", "a.c", 1);
	CHECK(xg_spin_max_us == 130 && where("mtx at a.c:1"));

	/* a wait without a file, and a buffer that is too small */
	turns(&c, 0, "sleepq bucket", NULL, 77);
	turns(&c, 12000, "sleepq bucket", NULL, 77);
	turns(&c, 1, "sleepq bucket", NULL, 77);
	CHECK(xg_spin_max_us == 12001 && xg_spin_long == 1 && where("sleepq bucket at ?:77"));
	xg_spin_where(small, sizeof(small));
	CHECK(strcmp(small, "sleepq buck") == 0);

	/* the limits did not move: 150 ms with interrupts off, 2 s with them on */
	turns(&c, 200000, "sleepq bucket", NULL, 77);
	CHECK(panics == 0);
	irq_on = 0;
	turns(&c, 1, "sleepq bucket", NULL, 77);
	CHECK(panics > 0);
	irq_on = 1;
	CHECK(where("sleepq bucket at ?:77") && irq_on && xg_spin_max_lock == 0);
	before_lock = another_cpu;
	turns(&c, 1000, "sleepq bucket", NULL, 77);
	CHECK(xg_spin_max_us == 900000 && where("mtx at b.c:5"));

	/* the reader: a longer wait is entered right before it has the lock, or right after it gave it back */
	xg_spin_max_us = 7; xg_spin_max_kind = "spin mtx"; xg_spin_max_file = "a.c"; xg_spin_max_line = 3;
	before_lock = another_cpu;
	{ char t[72]; CHECK(xg_spin_where(t, sizeof(t)) == 900000 && strcmp(t, "mtx at b.c:5") == 0); }
	xg_spin_max_us = 7; xg_spin_max_kind = "spin mtx"; xg_spin_max_file = "a.c"; xg_spin_max_line = 3;
	after_unlock = another_cpu;
	{ char t[72]; CHECK(xg_spin_where(t, sizeof(t)) == 7 && strcmp(t, "spin mtx at a.c:3") == 0); }

	/* a reader that has interrupts off already gets them back that way */
	irq_on = 0;
	CHECK(where("mtx at b.c:5") && !irq_on);
	return bad;
}
