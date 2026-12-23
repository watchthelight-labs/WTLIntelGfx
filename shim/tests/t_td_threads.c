/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * The thread shadows on several CPUs at once: each host thread runs one XNU thread after the other, and the address of
 * one that ended goes to the next at once, on any CPU. A signal is an interrupt, so it comes at any instruction of an
 * entry or an exit. No two threads may ever have the same shadow, and nothing may be left when all are gone.
 */
// extract: shim/src/fbsd/xg_sched.c xg_sched_spin_lock xg_sched_spin_unlock xg_sched_tid_bucket xg_sched_td_register
// extract: shim/src/fbsd/xg_sched.c xg_sched_td_reset xg_sched_td_busy tdfind
// extract: shim/src/fbsd/xg_kern.c xg_spin_lock xg_spin_unlock xg_td_tab_lock xg_td_tab_unlock xg_td_hash xg_td_find
// extract: shim/src/fbsd/xg_kern.c xg_td_align xg_td_make xg_td_setup xg_td_take xg_td_drop xg_curthread xg_td_enter
// extract: shim/src/fbsd/xg_kern.c xg_td_leave critical_enter_KBI critical_exit_KBI xg_kern_init
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include "td_model.h"

static void assert_wait_deadline(void *ev, int how, unsigned long long t) {}
static int thread_block(void *c) { return (0); }
static void interrupt(void) { use_curthread_in_interrupt(); }
static void
on_signal(int s)
{
	if (irq_off)
		irq_waits = 1;
	else
		take_interrupt();
}

#include "t_td_threads.inc"

#define CPUS 6
#define ENDS 30000	/* XNU threads per CPU */
#define ADDRS 40
static struct xnu_thread mem[ADDRS], *unused[ADDRS];
static int nunused;
static int running = CPUS;
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_t cpu[CPUS];
static sigset_t irq;

static struct xnu_thread *
address(void)
{
	struct xnu_thread *t;

	pthread_mutex_lock(&m);
	t = unused[--nunused];
	pthread_mutex_unlock(&m);
	return (t);
}

/* the thread at t is over and off the CPU */
static void
ended(struct xnu_thread *t)
{
	static struct xnu_thread idle[CPUS];

	me = &idle[my_cpu];
	pthread_mutex_lock(&m);
	unused[nunused++] = t;
	pthread_mutex_unlock(&m);
}

static void
call(int pid, u_int r)
{
	struct thread *td;

	CHECK(xg_td_enter(pid) == 0);
	td = curthread;
	if (td->td_locks == 0)	/* else it is back from the call it left with a lock */
		CHECK(__sync_lock_test_and_set(&td->held_by, me) == NULL);
	CHECK(td->held_by == me && XG_TD_MORE(td)->xtid == me->id && XG_TD_MORE(td)->holds == 1);
	if (pid != XG_TD_KTHREAD)
		use_current();
	critical_enter_KBI();
	CHECK(td->td_critnest == 1 && curthread == td);
	critical_exit_KBI();
	CHECK(xg_td_enter(pid) == 0 && curthread == td);
	CHECK(tdfind(td->td_tid, -1) == td);
	(void)tdfind(PID_MAX + 2 + 1000 + r % 5000, -1);
	xg_td_leave();
	CHECK(curthread == td);
	td->td_locks = r % 512 == 0;	/* now and then one leaves with a lock, and its next call finds the same shadow */
	if (td->td_locks == 0)
		td->held_by = NULL;
	xg_td_leave();
}

static void *
run(void *arg)
{
	u_int r = 77 + (my_cpu = (int)(intptr_t)arg);

	me = address();
	ended(me);
	pthread_sigmask(SIG_UNBLOCK, &irq, NULL);	/* before this, no CPU and no thread are there to be interrupted */
	for (int i = 0; i < ENDS; i++) {
		struct xnu_thread *t = address();

		born(t);
		do {
			r = r * 1103515245 + 12345;
			call((r >> 4) % 5 == 0 ? XG_TD_MUST : (r >> 4) % 5 == 1 ? XG_TD_KTHREAD : 500 + my_cpu % 2, r >> 8);
		} while ((r >> 20) % 4 == 0);
		ended(t);
	}
	__sync_fetch_and_sub(&running, 1);
	while (__atomic_load_n(&running, __ATOMIC_SEQ_CST) >= 0)	/* main signals until all are done */
		nanosleep(&(struct timespec){ 0, 1000000 }, NULL);
	return (NULL);
}

int
main(void)
{
	struct sigaction sa = { .sa_handler = on_signal };
	int dead = 0;

	xg_kern_init();
	for (int i = 0; i < ADDRS; i++)
		unused[nunused++] = &mem[i];
	sigaction(SIGUSR1, &sa, NULL);
	sigemptyset(&irq);
	sigaddset(&irq, SIGUSR1);
	pthread_sigmask(SIG_BLOCK, &irq, NULL);	/* the new threads start with it blocked */
	for (int i = 0; i < CPUS; i++)
		CHECK(pthread_create(&cpu[i], NULL, run, (void *)(intptr_t)i) == 0);
	while (__atomic_load_n(&running, __ATOMIC_SEQ_CST) > 0) {
		for (int i = 0; i < CPUS; i++)
			pthread_kill(cpu[i], SIGUSR1);
		nanosleep(&(struct timespec){ 0, 20000 }, NULL);
	}
	__atomic_store_n(&running, -1, __ATOMIC_SEQ_CST);
	for (int i = 0; i < CPUS; i++)
		pthread_join(cpu[i], NULL);

	/* what is left are threads that ended with a lock; whoever gets such an address starts afresh */
	for (u_int i = 0; i < XG_TD_SLOTS; i++)
		if (xg_td[i].key != NULL && xg_td[i].key != XG_TD_GONE) {
			CHECK(xg_td[i].td->td_locks == 1 && XG_TD_MORE(xg_td[i].td)->holds == 0);
			dead++;
		}
	CHECK((u_int)dead == xg_td_used && xg_td_kept > 0 && xg_td_lost > 0 && xg_td_refused == 0);
	for (int i = 0; i < ADDRS; i++) {
		born(&mem[i]);
		call(500, 1);
	}
	CHECK(xg_td_used == 0 && xg_td_users == 0 && slots_in_use() == 0);
	CHECK(irqs_on_thread > 100 && irqs_on_cpu > 100);
	return (bad != 0);
}
