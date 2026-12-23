/*
 * XeGfx: who may call the FreeBSD side of the shim. curthread is a FreeBSD struct thread, the shadow of the XNU thread
 * that runs. A thread that comes from outside has one only from xg_td_enter() to xg_td_leave() (docs/xg_sched.md).
 * Plain C types only, so both sides can include it.
 * <wtl> project: xegfx | author: watchthelight </wtl>
 */
#ifndef _XG_TD_H_
#define _XG_TD_H_

#ifdef __cplusplus
extern "C" {
#endif

#define XG_TD_BITS	13
#define XG_TD_SLOTS	(1u << XG_TD_BITS)	/* the table; at most half of it is in use, so a key is put near its own slot */
/* shadows in use at once, whoever has them: a call that can fail leaves the last ones to those that wait, and they to a
 * bare curthread */
#define XG_TD_MAX	4096u
#define XG_TD_WAIT	4032u
#define XG_TD_USER	3072u
#define XG_TD_PERPROC	1024u		/* one process gets a third of XG_TD_USER, so it cannot lock the others out */

/*
 * pid is the process the call comes from. EAGAIN: it has too many threads in the driver, or XG_TD_USER shadows are in
 * use; ENOMEM: no memory for a new shadow. XG_TD_MUST waits instead. It is for a close, the release of a clone node, the
 * stage sysctl, a callout and a kernel thread's start. Every successful call needs its own xg_td_leave(), and calls nest.
 */
#define XG_TD_MUST	(-1)
#define XG_TD_KTHREAD	(-2)		/* the same, for a kthread: with no task_struct yet */
int	xg_td_enter(int pid);
void	xg_td_leave(void);
/* "in use N (K by kernel threads), most M, free F; refused R, left busy B, lost L" for debug.xegfx_threads */
void	xg_td_diag(char *buf, unsigned long len);

#ifdef __cplusplus
}

/* enters, and leaves again at the end of the block; error is what the caller returns when it is not 0 */
struct xg_td_in {
	const int	error;
	explicit xg_td_in(int pid) : error(xg_td_enter(pid)) {}
	~xg_td_in() { if (error == 0) xg_td_leave(); }
	xg_td_in(const xg_td_in &) = delete;
	xg_td_in &operator=(const xg_td_in &) = delete;
};
#endif
#endif
