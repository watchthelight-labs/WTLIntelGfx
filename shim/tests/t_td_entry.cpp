/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * Every way from user space into the driver goes through xg_td_enter() first and xg_td_leave() last, on every path out.
 * When there is no shadow for the thread, the caller gets the errno and the driver is not called; a close and the return
 * of a device instance have no way to fail, so they ask for one that waits. The stage sysctl runs the driver's start.
 */
// extract: shim/src/xnu/xg_fd.cpp xg_fd_minor xg_fd_makedev xg_fd_inst_of xg_fd_d_open xg_fd_d_close xg_fd_d_rw
// extract: shim/src/xnu/xg_fd.cpp xg_fd_d_read xg_fd_d_write xg_fd_d_ioctl xg_fd_remote_ioctl xg_fd_d_select xg_fd_clone
// extract: shim/src/xnu/xg_kext.cpp xegfx_stage_sysctl
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <strings.h>
#include <sys/types.h>
#include "xg_fd.h"
#include "xg_td.h"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

static int refuse, inside, asked, entries, calls;
extern "C" int
xg_td_enter(int pid)
{
	asked = pid;
	entries++;
	if (refuse && pid >= 0)
		return refuse;
	inside++;
	return 0;
}
extern "C" void xg_td_leave(void) { inside--; }
static int driver(int r) { CHECK(inside == 1); calls++; return r; }

/* the FreeBSD side: all of it uses curthread */
extern "C" {
int xg_fd_dev_open(int, int) { return driver(0); }
int xg_fd_dev_close(int) { return driver(0); }
int
xg_fd_dev_rw(int, int, unsigned long long, unsigned long, long long *, int, unsigned long *done)
{
	*done = 1;
	return driver(0);
}
int xg_fd_dev_ioctl(int, int, unsigned long, void *, int) { return driver(0); }
int xg_fd_dev_poll(int, int) { return driver(0); }
int xg_fd_inst_alloc(int) { return driver(5); }
void xg_fd_inst_free(int) { driver(0); }
static int owner = 77;
int xg_fd_inst_owner(int) { CHECK(inside == 1); return owner; }
}

/* XNU */
#define IOC_VOID 0x20000000ul
#define IOC_OUT 0x40000000ul
#define IOC_IN 0x80000000ul
#define IOCPARM_MAX 0x2000ul
#define IOCPARM_LEN(x) (((x) >> 16) & 0x1ffful)
#define DEVFS_CLONE_ALLOC 1
#define DEVFS_CLONE_FREE 0
#define IO_NDELAY 0x10
typedef unsigned int u_int;
typedef unsigned long u_long;
typedef char *caddr_t;
typedef uint64_t user_addr_t, user_size_t;
struct proc;
struct uio { user_size_t len; unsigned long done; };
static int proc_selfpid(void) { return 77; }
static bool uio_isuserspace(struct uio *) { return true; }
static user_size_t uio_curriovlen(struct uio *u) { return u->len; }
static user_addr_t uio_curriovbase(struct uio *) { return 0; }
static long long uio_offset(struct uio *) { return 0; }
static void uio_update(struct uio *u, user_size_t n) { u->done += n; }
static int copyin(user_addr_t from, void *to, size_t n) { if (from == 0) return EFAULT; memcpy(to, (void *)from, n); return 0; }
static int copyout(const void *from, user_addr_t to, size_t n) { memcpy((void *)to, from, n); return 0; }
static void *IOMalloc(size_t n) { return malloc(n); }
static void IOFree(void *p, size_t) { free(p); }
struct IOLock { int held; };
static struct IOLock sel_lock, stage_lock, *xg_fd_sel_lock = &sel_lock, *gStageLock = &stage_lock;
static void IOLockLock(IOLock *l) { l->held++; }
static void IOLockUnlock(IOLock *l) { l->held--; }
struct selinfo;
static struct { char si[128]; bool recorded; } xg_fd_sels[XG_FD_NINST];
static void selrecord(struct proc *, struct selinfo *, void *) {}
static void selthreadclear(struct selinfo *) {}
struct xg_fd_wait_save { int unused; };
static void xg_fd_rebase_wait(unsigned long, char *, xg_fd_wait_save *) {}
static void xg_fd_restore_wait(const xg_fd_wait_save *) {}
static int xg_fd_ioctl_note(int, unsigned long, int error) { return error; }
static int xg_fd_ioctl_errno(int error) { return error; }
static int xg_fd_errno(int error) { return error; }
struct sysctl_oid;
struct sysctl_req { int newptr, value; };
static int sysctl_handle_int(void *, int *v, int, struct sysctl_req *r) { *v = r->value; return 0; }
static int gStage, gResult[8];
static int xg_run_stage(int) { return driver(1); }
struct dict { void setProperty(const char *, unsigned long long, int) {} };
static dict *gResident;

#include "t_td_entry.inc"

enum { NODE = 3 };
static dev_t open_dev(void) { return xg_fd_makedev(24, XG_FD_INST_MINOR(5, NODE)); }

/* r: what the call returned; ok, no: what it returns when it runs and when there is no shadow */
static void
went(const char *what, int r, int ok, int no, bool must)
{
	int want = refuse && !must ? no : ok;

	if (r != want || inside != 0 || calls != (refuse && !must ? 0 : 1) || entries != 1 ||
	    asked != (must ? XG_TD_MUST : 77)) {
		printf("check failed: %s with refuse %d: returned %d, not %d; %d driver calls, %d entries for %d, "
		    "%d still inside\n", what, refuse, r, want, calls, entries, asked, inside);
		bad = 1;
	}
	calls = entries = inside = 0;
}

int
main()
{
	const unsigned long cmd = IOC_IN | IOC_OUT | 16ul << 16 | 'd' << 8 | 0x46;
	const unsigned long big = IOC_IN | IOC_OUT | 1024ul << 16 | 'd' << 8 | 0x47;
	const unsigned long none = IOC_VOID | 'd' << 8 | 0x1e;
	const int refusals[] = { 0, EAGAIN, ENOMEM };
	char arg[1024] = { 0 };

	for (int no : refusals) {
		refuse = no;
		struct uio u = { 8, 0 };
		struct sysctl_req req = { 1, 1 };

		went("clone", xg_fd_clone(xg_fd_makedev(24, NODE), DEVFS_CLONE_ALLOC), XG_FD_INST_MINOR(5, NODE), -1, false);
		went("open", xg_fd_d_open(open_dev(), 0, 0, nullptr), 0, no, false);
		went("read", xg_fd_d_read(open_dev(), &u, 0), 0, no, false);
		went("write", xg_fd_d_write(open_dev(), &u, 0), 0, no, false);
		CHECK(u.done == (no ? 0u : 2u));
		went("ioctl", xg_fd_d_ioctl(open_dev(), cmd, arg, 0, nullptr), 0, no, false);
		for (unsigned long c : { cmd, big, none })
			went("remote ioctl", xg_fd_remote_ioctl(XG_FD_INST_MINOR(5, NODE), c, (uintptr_t)arg), 0, no, false);
		/* ready: the call that follows reports it, and nobody sleeps on a record that was not made */
		went("select", xg_fd_d_select(open_dev(), 1, nullptr, nullptr), 0, 1, false);
		went("close", xg_fd_d_close(open_dev(), 0, 0, nullptr), 0, 0, true);
		went("unclone", xg_fd_clone(open_dev(), DEVFS_CLONE_FREE), 0, 0, true);
		gStage = 0;
		went("stage", xegfx_stage_sysctl(nullptr, nullptr, 0, &req), 0, 0, true);
		CHECK(gStage == 1 && sel_lock.held == 0 && stage_lock.held == 0);
	}

	/* the ways out before the driver is reached leave too */
	refuse = 0;
	owner = 78;
	CHECK(xg_fd_remote_ioctl(XG_FD_INST_MINOR(5, NODE), cmd, (uintptr_t)arg) == EBADF && calls == 0 && inside == 0);
	owner = 77;
	CHECK(xg_fd_remote_ioctl(XG_FD_INST_MINOR(5, NODE), cmd, 0) == EFAULT && calls == 0 && inside == 0);
	CHECK(xg_fd_remote_ioctl(NODE, cmd, (uintptr_t)arg) == EBADF && calls == 0 && inside == 0);
	CHECK(xg_fd_d_open(xg_fd_makedev(24, NODE), 0, 0, nullptr) == ENXIO && calls == 0 && inside == 0);
	CHECK(xg_fd_clone(open_dev(), DEVFS_CLONE_ALLOC) == -1 && calls == 0 && inside == 0);

	/* an entry that is added to the device switch belongs into this test */
	const std::set<std::string> known = { "xg_fd_d_open", "xg_fd_d_close", "xg_fd_d_read", "xg_fd_d_write", "xg_fd_d_ioctl",
	    "xg_fd_d_select" };
	const char *root = getenv("XG_ROOT");
	std::ifstream in(std::string(root ? root : ".") + "/shim/src/xnu/xg_fd.cpp");
	std::stringstream all;
	std::set<std::string> used;
	all << in.rdbuf();
	std::string s = all.str(), name;
	size_t at = s.find("static struct cdevsw xg_fd_cdevsw = {"), end = s.find("};", at);
	CHECK(at != std::string::npos && end != std::string::npos);
	for (size_t i = at == std::string::npos ? end : s.find('{', at); i < end; i++) {
		if (isalnum((unsigned char)s[i]) || s[i] == '_') {
			name += s[i];
			continue;
		}
		if (name.compare(0, 6, "xg_fd_") == 0)
			used.insert(name);
		name.clear();
	}
	CHECK(used == known);
	return bad;
}
