/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * A process's private descriptor table lives as long as somebody can close it again: a node of the process that is
 * open, or a call by number that runs. Other threads of the process close and open nodes at every moment of a call
 * that makes a descriptor, and a call by number comes at every moment of an open and of a close. Afterwards every file is
 * closed once, or it is in the table of a process with an open node.
 */
// extract: shim/src/fbsd/xg_fd.c xg_fd_tbl_find xg_fd_tbl_get xg_fd_tbl_rele xg_fd_tbl_close xg_fd_tbl_install
// extract: shim/src/fbsd/xg_fd.c xg_fd_dev_open xg_fd_dev_close xg_fd_inst_fget xg_fd_sync_nonblock xg_fd_inst_has
// extract: shim/src/fbsd/xg_fd.c xg_fd_dev_ioctl
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/queue.h>
#include <sys/stat.h>
#include "xg_fd.h"

typedef unsigned int u_int;
#define M_XGFD 0
#define M_WAITOK 2
#define M_ZERO 0x100
#define XG_FD_MAXFILES 65536
#define IOCGROUP(x) (((x) >> 8) & 0xff)
#undef FIONBIO
#define FIONBIO 0x8004667eul
#define FNONBLOCK 4
#define FMASK 0xffff
#define DTYPE_VNODE 1
#define mtx_assert(m, w) CHECK(locked)

static int bad, locked, blocks;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)
static void *zeroed(size_t n) { CHECK(!locked); blocks++; return calloc(1, n); }
static void give_back(void *p) { CHECK(!locked); blocks -= p != NULL; free(p); }
#define malloc(n, type, flags) zeroed(n)
#define free(p, type) give_back(p)

struct thread { void *td_ucred; };
static struct thread self, *curthread = &self;
struct fileops { int unused; };
struct vnode { int unused; };
struct file { u_int f_flag, f_count; void *f_data, *f_vnode; const struct fileops *f_ops; };
struct cdevsw;
struct cdev { struct cdevsw *si_devsw; };
struct cdevsw {
	int (*d_fdopen)(struct cdev *, int, struct thread *, struct file *);
	int (*d_open)(struct cdev *, int, int, struct thread *);
};
static struct fileops linuxfileops, xg_fd_badfileops, xg_fd_devfileops;

/* files are numbered in the order they are made and never reused, so a second close shows */
#define NFILE 4096
static struct file files[NFILE];
static int made, closed;
static int
_falloc_noinstall(struct thread *td, struct file **fpp, u_int refs)
{
	if (made == NFILE)
		exit(printf("t_fd_table: too many files\n"));
	*fpp = &files[made++];
	(*fpp)->f_count = refs;
	(*fpp)->f_ops = &xg_fd_badfileops;
	return 0;
}
static int fhold(struct file *fp) { CHECK(fp->f_count > 0); fp->f_count++; return 1; }
static int fdrop(struct file *fp, struct thread *td) { CHECK(!locked && fp->f_count > 0); closed += --fp->f_count == 0; return 0; }
static void finit(struct file *fp, u_int flag, int type, void *data, const struct fileops *ops) { fp->f_ops = ops; }
static void atomic_set_int(u_int *p, u_int v) { *p |= v; }
static void atomic_clear_int(u_int *p, u_int v) { *p &= ~v; }

enum { XI_FREE, XI_LOOKUP, XI_OPENING, XI_OPEN };
struct xg_fd_cdev { int xc_gone, xc_busy; struct cdev xc_cdev; struct vnode xc_vnode; };
struct xg_fd_tbl { LIST_ENTRY(xg_fd_tbl) ft_link; int ft_pid, ft_devrefs, ft_nfiles; struct file **ft_files; };
static LIST_HEAD(, xg_fd_tbl) xg_fd_tbls = LIST_HEAD_INITIALIZER(xg_fd_tbls);
struct xg_fd_inst { int xi_state, xi_pid; struct file *xi_fp; struct xg_fd_cdev *xi_cdev; };
static struct xg_fd_inst xg_fd_insts[XG_FD_NINST];
static void xg_fd_cdev_rele(struct xg_fd_cdev *xc) {}
static int pid;
int xg_fd_xnu_pid(void) { return pid; }

/* other threads get one turn, at the turn_at-th moment at which they could act */
static void (*others)(void);
static int turns, turn_at;
static void
moment(void)
{
	void (*f)(void) = others;

	if (f != NULL && ++turns == turn_at) {
		others = NULL;
		f();
	}
}
static void xg_fd_lock(void) { moment(); CHECK(!locked); locked = 1; }
static void xg_fd_unlock(void) { CHECK(locked); locked = 0; moment(); }

/* no mapping here, t_remote_ioctl has those */
static int no_map(void *lfile, void *key, unsigned long cmd, void *data) { return ENOTTY; }
int (*xg_fd_map_ioctl)(void *lfile, void *key, unsigned long cmd, void *data) = no_map;
void (*xg_fd_map_close)(void *key);

/* the ioctl: makes a descriptor, as SYNCOBJ_HANDLE_TO_FD does, or is refused */
static int xg_fd_tbl_install(struct file *fp, int *fdp);
static int refuse;
static int
fo_ioctl(struct file *fp, unsigned long cmd, void *data, void *cred, struct thread *td)
{
	struct file *nf;
	int error;

	moment();
	if (refuse)
		return EINVAL;
	_falloc_noinstall(td, &nf, 1);
	error = xg_fd_tbl_install(nf, data);
	moment();
	return error;
}

#include "t_fd_table.inc"

static int drm_open(struct cdev *dev, int flags, struct thread *td, struct file *fp) { fp->f_ops = &linuxfileops; return 0; }
static struct cdevsw sw = { drm_open, NULL };
static struct xg_fd_cdev card = { 0, 0, { &sw }, { 0 } };
enum { OWNER = 100, OTHER = 200 };
static void
node_open(int inst)
{
	xg_fd_insts[inst].xi_state = XI_LOOKUP;
	xg_fd_insts[inst].xi_cdev = &card;
	CHECK(xg_fd_dev_open(inst, 0) == 0);
}
static void close_5(void) { xg_fd_dev_close(5); }
static void close_5_open_6(void) { xg_fd_dev_close(5); node_open(6); }
static void open_6_close_5(void) { node_open(6); xg_fd_dev_close(5); }
static void open_6_close_both(void) { node_open(6); xg_fd_dev_close(5); xg_fd_dev_close(6); }
static void
call_close_5(void)
{
	int x = -1;

	xg_fd_dev_ioctl(5, OWNER, 0xc00c642dul, &x, 0);
	xg_fd_dev_close(5);
}
static void
child_closes_5(void)
{
	pid = OTHER;
	xg_fd_dev_close(5);
	pid = OWNER;
}
static int call_error, call_fd;
static void
call_5(void)
{
	call_fd = -1;
	call_error = xg_fd_dev_ioctl(5, OWNER, 0xc00c642dul, &call_fd, 0);
}
static void
other_process(void)
{
	pid = OTHER;
	node_open(7);
	xg_fd_dev_close(7);
	pid = OWNER;
}
static struct file *
lookup(int fd)
{
	struct file *fp;

	xg_fd_lock();
	fp = xg_fd_tbl_get(fd);
	xg_fd_unlock();
	return fp;
}
static int tables(void) { struct xg_fd_tbl *t; int n = 0; LIST_FOREACH(t, &xg_fd_tbls, ft_link) n++; return n; }

int
main(void)
{
	void (*const what[])(void) = { close_5, close_5_open_6, open_6_close_5, open_6_close_both, other_process, call_close_5,
	    child_closes_5 };
	const unsigned long prime = 0xc00c642dul;
	int fd, second;

	/* the usual order: the descriptor is there until the node is closed */
	pid = OWNER;
	node_open(5);
	CHECK(xg_fd_dev_ioctl(5, OWNER, prime, &fd, 0) == 0 && fd == XG_FD_BASE && lookup(fd) == &files[1]);
	CHECK(xg_fd_dev_ioctl(5, XG_FD_ANYPID, prime, &second, 0) == 0 && second == fd + 1);
	CHECK(tables() == 1 && closed == 0);
	close_5();
	CHECK(tables() == 0 && blocks == 0 && made == 3 && closed == 3);
	CHECK(xg_fd_dev_ioctl(5, OWNER, prime, &fd, 0) == EBADF && made == 3);

	/* two nodes: the table goes with the second one */
	node_open(5);
	node_open(6);
	CHECK(xg_fd_dev_ioctl(6, OWNER, prime, &fd, 0) == 0);
	xg_fd_dev_close(6);
	CHECK(tables() == 1 && lookup(fd) != NULL);
	close_5();
	CHECK(tables() == 0 && blocks == 0 && closed == made);

	/* the other threads act at every moment of a call by number */
	for (int i = 0; i < 7; i++) {
		int n = 0, acted;

		do {
			int error;

			made = closed = 0;
			memset(files, 0, sizeof(files));
			node_open(5);
			others = what[i];
			turns = 0;
			turn_at = ++n;
			fd = -1;
			error = xg_fd_dev_ioctl(5, OWNER, prime, &fd, 0);
			acted = others == NULL;
			others = NULL;
			CHECK(error == 0 || error == EBADF);
			if (xg_fd_insts[5].xi_state == XI_OPEN || xg_fd_insts[6].xi_state == XI_OPEN) {
				CHECK(tables() == 1 && LIST_FIRST(&xg_fd_tbls)->ft_devrefs == 1);
				/* a node was open all the time: what the call made is there */
				CHECK(what[i] == close_5_open_6 || (error == 0) == (lookup(fd) != NULL));
			} else
				CHECK(tables() == 0 && blocks == 0 && closed == made);
			/* the same pid once more, in a new process: nothing of the old one is left for it */
			close_5();
			xg_fd_dev_close(6);
			CHECK(tables() == 0 && blocks == 0 && closed == made);
			node_open(5);
			CHECK(fd == -1 || lookup(fd) == NULL);
			close_5();
			CHECK(tables() == 0 && blocks == 0 && closed == made);
		} while (acted);
		CHECK(n > 6);
	}

	/* a refused ioctl gives the table back as well */
	node_open(5);
	refuse = 1;
	CHECK(xg_fd_dev_ioctl(5, OWNER, prime, &fd, 0) == EINVAL);
	CHECK(tables() == 1 && LIST_FIRST(&xg_fd_tbls)->ft_devrefs == 1);
	refuse = 0;
	close_5();
	CHECK(tables() == 0 && blocks == 0 && closed == made);

	/* the other way round: a call by number at every moment of an open and of a close */
	for (int i = 0; i < 2; i++)
		for (int n = 1, acted = 1; acted; n++) {
			made = closed = 0;
			memset(files, 0, sizeof(files));
			turns = 0;
			turn_at = n;
			if (i == 0)
				others = call_5;
			node_open(5);
			if (i == 0) {
				acted = others == NULL;
				others = NULL;
				CHECK(tables() == 1 && LIST_FIRST(&xg_fd_tbls)->ft_devrefs == 1);
				CHECK(!acted || (call_error == 0) == (lookup(call_fd) != NULL));
			} else
				others = call_5;
			close_5();
			if (i == 1)
				acted = others == NULL;
			others = NULL;
			CHECK(tables() == 0 && blocks == 0 && closed == made);
			CHECK(acted || n > 2);
		}
	return bad;
}
