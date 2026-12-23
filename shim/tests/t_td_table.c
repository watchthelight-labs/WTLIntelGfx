/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * Every XNU thread that calls into the shim needs a shadow (curthread), and any process may have thousands of threads that
 * open the render node. A thread gets its shadow when it enters and gives it back when it leaves: however many come and
 * go, none is left behind. A full table is an errno for a process and a wait for a close, a callout or a kernel thread;
 * only a thread that never entered can do neither, and it panics when even the last entries are gone. A shadow that
 * something still names (a lock its thread owns, a critical section, a task reference) stays with that thread.
 */
// extract: shim/src/fbsd/xg_sched.c xg_sched_spin_lock xg_sched_spin_unlock xg_sched_tid_bucket xg_sched_td_register
// extract: shim/src/fbsd/xg_sched.c xg_sched_td_reset xg_sched_td_busy tdfind
// extract: shim/src/fbsd/xg_kern.c xg_spin_lock xg_spin_unlock xg_td_tab_lock xg_td_tab_unlock xg_td_hash xg_td_find
// extract: shim/src/fbsd/xg_kern.c xg_td_align xg_td_make xg_td_setup xg_td_take xg_td_drop xg_curthread xg_td_enter
// extract: shim/src/fbsd/xg_kern.c xg_td_leave xg_td_diag critical_enter_KBI critical_exit_KBI xg_kern_init
#include "td_model.h"
#include <setjmp.h>

static void (*at_block)(void);
static int blocks;
static void assert_wait_deadline(void *ev, int how, unsigned long long t) { CHECK(irq_off == 0 && t == 1000001); }
static int
thread_block(void *c)
{
	if (++blocks > 100) {
		fputs("check failed: it waits for ever\n", stderr);
		exit(1);
	}
	if (at_block != NULL)
		at_block();
	return (0);
}
static void interrupt(void) { use_curthread_in_interrupt(); }

#include "t_td_table.inc"

#define MANY 20000	/* more than the table has slots */
static struct xnu_thread t[MANY];

/* thread n of process pid enters, uses the driver and leaves */
static struct thread *
visit(struct xnu_thread *x, int pid)
{
	struct thread *td;

	me = x;
	CHECK(xg_td_enter(pid) == 0);
	td = curthread;
	critical_enter_KBI();
	critical_exit_KBI();
	use_current();
	CHECK(curthread == td && td->td_proc == &proc0 && td->td_ucred == &xg_cred0 && td->td_lock == &xg_thread_lock_mtx);
	CHECK(td->td_tid > PID_MAX && td->td_priority == PUSER && strcmp(td->td_name, "xnu") == 0);
	CHECK(td->td_flags == 0 && td->td_pflags == 0 && td->td_locks == 0 && td->td_siglist.bits == 0 && td->td_critnest == 0);
	CHECK(td->td_lkpi_task->task_thread == td && td->td_lkpi_task->pid == td->td_tid);
	CHECK(td->td_lkpi_task->state.counter == TASK_RUNNING && td->td_lkpi_task->bsd_interrupt_value == 0);
	CHECK(tdfind(td->td_tid, -1) == td && ((uintptr_t)td & 31) == 0);
	/* what the next one must not see */
	td->td_flags = td->td_pflags = td->td_siglist.bits = 1;
	strcpy(td->td_name, "somebody");
	td->td_lkpi_task->state.counter = 2;
	td->td_lkpi_task->bsd_interrupt_value = EINTR;
	xg_td_leave();
	return (td);
}

static void
come_and_go(void)
{
	int m = mallocs, n = proc0.p_numthreads;

	for (int i = 0; i < MANY; i++) {
		born(&t[i]);
		visit(&t[i], 500);
	}
	CHECK(xg_td_used == 0 && slots_in_use() == 0 && xg_td_most == 1 && xg_td_refused == 0);
	CHECK(mallocs == m + (n == 0) && proc0.p_numthreads == n + (n == 0) && logged == 0);
}

/* a thread that comes again has the td_tid it had (drm_auth.c knows an opener by it), and nobody else has it */
static void
same_tid(void)
{
	struct xnu_thread *who = &t[0], *other = &t[1], *stays = &t[2];
	int tid;

	born(stays);
	CHECK(xg_td_enter(500) == 0);
	born(who);
	CHECK(xg_td_enter(500) == 0 && tdfind(curthread->td_tid, -1) == curthread);
	tid = curthread->td_tid;
	xg_td_leave();
	me = stays;
	CHECK(tdfind(tid, -1) == NULL);
	born(other);
	CHECK(xg_td_enter(500) == 0 && curthread->td_tid != tid && tdfind(tid, -1) == NULL);
	me = who;
	CHECK(xg_td_enter(500) == 0 && curthread->td_tid == tid && tdfind(tid, -1) == curthread);
	xg_td_leave();
	me = other;
	xg_td_leave();
	me = stays;
	xg_td_leave();
	CHECK(xg_td_used == 0 && slots_in_use() == 0);
}

/* calls inside calls: the outer one keeps the shadow, and the inner ones cost nothing even when the table is full */
static void
nested(void)
{
	struct thread *td;

	born(&t[0]);
	CHECK(xg_td_enter(500) == 0);
	td = curthread;
	CHECK(xg_td_enter(500) == 0 && xg_td_enter(XG_TD_MUST) == 0 && curthread == td && xg_td_used == 1);
	xg_td_leave();
	xg_td_leave();
	CHECK(curthread == td && xg_td_used == 1);
	xg_td_leave();
	CHECK(xg_td_used == 0 && slots_in_use() == 0);
	xg_td_leave();		/* one too many */
	CHECK(xg_td_used == 0 && slots_in_use() == 0);
}

static jmp_buf after_panic;
static void panicked(void) { longjmp(after_panic, 1); }
static void one_leaves(void) { struct xnu_thread *w = me; me = &t[5]; xg_td_leave(); me = w; at_block = NULL; }

/* closes and callouts are never refused, but what they use up is not there for the processes */
static void
closes_take_from_all(void)
{
	u_int n = 0;

	for (; n < 1000; n++) {
		born(&t[n]);
		CHECK(xg_td_enter(XG_TD_MUST) == 0);
	}
	for (born(&t[n]); xg_td_enter(500 + n % 8) == 0; born(&t[n]))
		n++;
	CHECK(n == XG_TD_USER && xg_td_users == XG_TD_USER - 1000);
	while (n-- > 0) {
		me = &t[n];
		xg_td_leave();
	}
	CHECK(xg_td_used == 0 && xg_td_users == 0);
}

/* thousands inside at the same time: the limits, and every one of them finds its own shadow */
static void
full(void)
{
	u_int n = 0, first = xg_td_refused;
	static struct thread *had[XG_TD_MAX];

	/* one process with too many threads is told so, and does not lock the others out */
	for (; n < XG_TD_PERPROC; n++) {
		born(&t[n]);
		CHECK(xg_td_enter(500) == 0);
		had[n] = curthread;
	}
	born(&t[n]);
	CHECK(xg_td_enter(500) == EAGAIN && xg_td_enter(500) == EAGAIN && xg_td_find(me) == NULL);
	CHECK(xg_td_enter(501) == 0);
	had[n++] = curthread;
	me = &t[3];
	CHECK(xg_td_enter(500) == 0);	/* it is in already */
	xg_td_leave();
	xg_td_leave();
	born(&t[3]);
	CHECK(xg_td_enter(500) == 0);
	had[3] = curthread;
	CHECK(xg_td_refused == first + 2);

	/* all processes together */
	for (; n < XG_TD_USER; n++) {
		born(&t[n]);
		CHECK(xg_td_enter(501 + n % 7) == 0);
		had[n] = curthread;
	}
	born(&t[n]);
	CHECK(xg_td_enter(900) == EAGAIN && xg_td_used == XG_TD_USER);
	/* a close and a kernel thread still get in, and wait when there is nothing for them either */
	for (; n < XG_TD_WAIT; n++) {
		born(&t[n]);
		CHECK(xg_td_enter(n & 1 ? XG_TD_MUST : XG_TD_KTHREAD) == 0);
		had[n] = curthread;
	}
	CHECK(blocks == 0);
	at_block = one_leaves;
	born(&t[n]);
	first = xg_td_refused;
	CHECK(xg_td_enter(XG_TD_MUST) == 0 && blocks == 1 && xg_td_refused == first);
	had[5] = curthread;	/* t[n] has it now, t[5] is out */
	/* curthread alone cannot fail and cannot wait, so it gets the rest, and past that the Mac stops */
	for (u_int i = n + 1; i < n + 1 + XG_TD_MAX - XG_TD_WAIT; i++) {
		born(&t[i]);
		CHECK(curthread != NULL && curthread == curthread);
	}
	CHECK(xg_td_used == XG_TD_MAX);
	born(&t[MANY - 1]);
	on_panic = panicked;
	if (setjmp(after_panic) == 0) {
		(void)curthread;
		CHECK(!"no panic with the table full");
	}
	CHECK(strcmp(said, "xegfx: no thread shadow, 4096 in use") == 0);
	on_panic = NULL;

	for (u_int i = 0; i < n; i++) {
		me = i == 5 ? &t[n] : &t[i];
		CHECK(curthread == had[i]);
		for (u_int k = i + 1; k < i + 9 && k < n; k++)
			CHECK(had[k] != had[i]);
	}
	/* they leave in another order than they came in */
	for (u_int i = 0; i < XG_TD_MAX + 1; i++) {
		me = &t[i * 1237 % (XG_TD_MAX + 1)];
		if (me != &t[5])
			xg_td_leave();
	}
	CHECK(xg_td_used == 0 && xg_td_users == 0 && slots_in_use() == 0);
	for (int i = 0; i < 256; i++)
		CHECK(xg_td_share[i] == 0);
	CHECK(xg_td_nfree <= XG_TD_MAX && xg_td_lost == 0 && xg_td_kept == 0);
}

static void
no_memory(void)
{
	struct thread *f[2] = { xg_td_free[0], xg_td_free[1] };
	int m = mallocs, fr = frees;

	xg_td_free[0] = xg_td_free[1] = NULL;
	born(&t[0]);
	refuse_mallocs = 1;
	CHECK(xg_td_enter(500) == ENOMEM);
	refuse_mallocs = 0;
	refuse_locks = 1;
	CHECK(xg_td_enter(500) == ENOMEM && mallocs == m + 1 && frees == fr + 1);
	refuse_locks = 0;
	CHECK(xg_td_used == 0 && xg_td_users == 0 && xg_td_share[500 & 0xff] == 0 && slots_in_use() == 0);
	CHECK(xg_td_enter(500) == 0);
	xg_td_leave();
	CHECK(xg_td_free[0] != NULL && xg_td_free[1] == NULL && xg_td_used == 0);
	xg_td_nfree--;
	xg_td_free[0] = f[0];
	xg_td_free[1] = f[1];
}

/* a thread that leaves while it owns something: said once, kept, and given back when it leaves without */
static void
keeps_what_is_named(void)
{
	struct thread *td, *td2;

	logged = 0;
	for (int how = 0; how < 3; how++) {
		born(&t[0]);
		CHECK(xg_td_enter(500) == 0);
		td = curthread;
		use_current();
		if (how == 0)
			td->td_locks++;
		else if (how == 1)
			critical_enter_KBI();
		else
			td->td_lkpi_task->usage.counter++;
		xg_td_leave();
		CHECK(xg_td_used == 1 && xg_td_find(me) == td && xg_td_kept == how + 1);
		CHECK(logged == 1 && strstr(said, "left the driver holding 1 locks, critical section 0") != NULL);
		/* nobody else gets it meanwhile */
		for (int i = 1; i < 50; i++) {
			born(&t[i]);
			CHECK(visit(&t[i], 501) != td);
		}
		me = &t[0];
		CHECK(xg_td_enter(500) == 0 && curthread == td);
		if (how == 0)
			td->td_locks--;
		else if (how == 1)
			critical_exit_KBI();
		else
			td->td_lkpi_task->usage.counter--;
		xg_td_leave();
		CHECK(xg_td_used == 0 && slots_in_use() == 0);
	}

	/* the thread ends with a lock in its name, and XNU gives its address to a new one */
	born(&t[0]);
	CHECK(xg_td_enter(500) == 0);
	td = curthread;
	td->td_locks++;
	xg_td_leave();
	born(&t[0]);
	CHECK(xg_td_enter(501) == 0 && (td2 = curthread) != td && td2->td_locks == 0 && td->td_locks == 1);
	CHECK(xg_td_used == 1 && xg_td_lost == 1 && xg_td_share[500 & 0xff] == 0 && xg_td_share[501 & 0xff] == 1);
	xg_td_leave();
	for (int i = 0; i < 100; i++) {
		born(&t[i]);
		CHECK(visit(&t[i], 501) != td);
	}
	/* the same with nothing in its name (a thread that used curthread without entering): the shadow goes round */
	born(&t[0]);
	td = curthread;
	CHECK(XG_TD_MORE(td)->pid < 0 && xg_td_used == 1);
	td->td_pflags = 7;
	born(&t[0]);
	CHECK(xg_td_enter(501) == 0 && curthread->td_pflags == 0 && xg_td_used == 1 && xg_td_lost == 1);
	CHECK(curthread->td_tid == (lwpid_t)(PID_MAX + 2 + me->id));
	xg_td_leave();
	CHECK(xg_td_used == 0 && slots_in_use() == 0 && logged == 1);
}

/*
 * A wakeup that comes too late: i915's request_wait_wake() takes itself off the waiter and then wakes the task, and the
 * waiter may have returned to user space by then. The task_struct has to be there still, and no kthread may have it,
 * because kthread_stop() frees a kthread's.
 */
static void
late_wakeup(void)
{
	struct task_struct *ts;
	struct thread *td;
	int fr = frees;

	born(&t[0]);
	CHECK(xg_td_enter(500) == 0);
	ts = use_current();
	td = curthread;
	xg_td_leave();
	CHECK(td->td_lkpi_task == ts && ts->task_thread == td && frees == fr);
	ts->state.counter = 0x100;	/* the wakeup */
	for (int i = 1; i < 300; i++) {
		born(&t[i]);
		CHECK(xg_td_enter(XG_TD_KTHREAD) == 0 && curthread->td_lkpi_task == NULL);
	}
	for (int i = 1; i < 300; i++) {
		me = &t[i];
		xg_td_leave();
	}
	CHECK(td->td_lkpi_task == ts && ts->task_thread == td && frees == fr);
	/* every other thread may, and starts with a clean one */
	born(&t[1]);
	CHECK(xg_td_enter(501) == 0 && curthread == td && ts->state.counter == TASK_RUNNING && ts->pid == td->td_tid);
	xg_td_leave();
	CHECK(xg_td_used == 0 && slots_in_use() == 0);
}

/* threads that stay (they sleep in the driver) while others come and go around them, in every order */
static void
sleepers(void)
{
	static struct thread *had[3000];
	u_int r = 1, in = 0;

	for (int i = 0; i < 300000; i++) {
		u_int n = (r = r * 1103515245 + 12345) >> 8, k = n % 3000;

		me = &t[k];
		if (had[k] != NULL && (n >> 12) % 3 == 0) {
			CHECK(curthread == had[k] && had[k]->held_by == me);
			had[k]->held_by = NULL;
			xg_td_leave();
			had[k] = NULL;
			in--;
		} else if (had[k] != NULL) {
			CHECK(curthread == had[k]);
		} else {
			born(&t[k]);
			CHECK(xg_td_enter(k % 5) == 0);
			had[k] = curthread;
			CHECK(had[k]->held_by == NULL);	/* nobody else's */
			had[k]->held_by = me;
			in++;
		}
		CHECK(xg_td_used == in);
	}
	for (int k = 0; k < 3000; k++) {
		me = &t[k];
		if (had[k] == NULL)
			continue;
		CHECK(curthread == had[k]);
		had[k]->held_by = NULL;
		had[k] = NULL;
		xg_td_leave();
	}
	CHECK(xg_td_used == 0 && slots_in_use() == 0);
}

/*
 * Threads come and go at 20,000 addresses, up to 3,072 of them inside. What they leave behind can fill every empty slot
 * of the table, and a thread that enters looks for its own key first: that must not become a walk through all of it.
 */
static void
wear(void)
{
	static u_short in[XG_TD_USER], at[MANY];	/* who is inside, and where in that list, from 1 */
	u_int r = 7, n = 0, most = 0;

	for (int i = 0; i < 2000000; i++) {
		u_int k = (r = r * 1103515245 + 12345) / 7 % MANY;

		if (at[k] == 0 && n == XG_TD_USER)
			k = in[r / 11 % n];
		me = &t[k];
		if (at[k] == 0) {
			born(&t[k]);
			CHECK(xg_td_enter(k % 7) == 0);
			in[n++] = k;
			at[k] = n;
		} else {
			xg_td_leave();
			in[at[k] - 1] = in[--n];
			at[in[n]] = at[k];
			at[k] = 0;
		}
	}
	CHECK(n > XG_TD_USER - 100 && xg_td_used == n);
	while (n > 0) {
		me = &t[in[--n]];
		at[in[n]] = 0;
		xg_td_leave();
	}
	for (int i = 0; i < MANY; i++) {
		slots_read = 0;
		CHECK(xg_td_find(&t[i]) == NULL);
		if (slots_read > most)
			most = slots_read;
	}
	fprintf(stderr, "after 2 million turns: %d slots are empty, a thread without a shadow reads %u at most\n",
	    XG_TD_SLOTS - slots_in_use(), most);
	CHECK(xg_td_used == 0 && most < 200);
}

int
main(void)
{
	char b[200];

	xg_kern_init();
	for (int i = 0; i < mp_ncpus; i++)	/* aligned, and with the part behind the struct thread */
		CHECK(((uintptr_t)xg_td_intr[i] & 31) == 0 && XG_TD_CRIT(xg_td_intr[i]) != NULL);
	mallocs = 0;
	for (irq_always = 0; irq_always < 2; irq_always++) {
		come_and_go();
		same_tid();
		nested();
		late_wakeup();
		sleepers();
		xg_td_most = 0;
	}
	CHECK(irqs_on_thread > 1000 && irqs_on_cpu > 1000);
	irq_always = 0;
	closes_take_from_all();
	full();
	no_memory();
	keeps_what_is_named();
	xg_td_diag(b, sizeof(b));
	CHECK(strstr(b, "in use 0 (0 by kernel threads), most 4096, free ") == b && strstr(b, "left busy 4, lost 1") != NULL);
	wear();
	return (bad != 0);
}
