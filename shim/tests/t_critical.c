/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * critical_exit_KBI must keep td_critnest above zero until the thread's spin lock is released. The interrupt filter
 * runs on the interrupted thread's shadow: if it sees a count of zero while the lock is still held, its own
 * critical_enter_KBI spins on that lock for ever. The stub of lck_spin_unlock models an interrupt that arrives at
 * that instant and enters and leaves a critical section.
 */
// extract: shim/src/fbsd/xg_kern.c critical_enter_KBI critical_exit_KBI
#include <stdio.h>

struct thread { int td_critnest; };
static struct thread shadow;
#define curthread (&shadow)
typedef struct xg_lck_spin xg_lck_spin_t;
#define XG_TD_CRIT(td) ((xg_lck_spin_t *)&lock_word)
static int lock_word, deadlocked, in_irq, irq_at_unlock;
void critical_enter_KBI(void);
void critical_exit_KBI(void);
static void
lck_spin_lock(xg_lck_spin_t *l)
{
	if (lock_word)
		deadlocked++;	/* held already, by the code this interrupt interrupted: it would spin for ever */
	lock_word = 1;
}
static void
lck_spin_unlock(xg_lck_spin_t *l)
{
	if (irq_at_unlock && !in_irq) {
		in_irq = 1;
		critical_enter_KBI();
		critical_exit_KBI();
		in_irq = 0;
	}
	lock_word = 0;
}

#include "t_critical.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

int
main(void)
{
	/* plain use, no interrupt: the lock is taken at the outer enter and released at the outer exit */
	critical_enter_KBI();
	critical_enter_KBI();
	CHECK(lock_word == 1 && shadow.td_critnest == 2);
	critical_exit_KBI();
	CHECK(lock_word == 1 && shadow.td_critnest == 1);
	critical_exit_KBI();
	CHECK(lock_word == 0 && shadow.td_critnest == 0);
	CHECK(!deadlocked);

	/* an interrupt arriving while the outer exit releases the lock */
	irq_at_unlock = 1;
	critical_enter_KBI();
	critical_exit_KBI();
	CHECK(deadlocked == 0);
	CHECK(lock_word == 0 && shadow.td_critnest == 0);
	return bad;
}
