/* The whole of tools/xgthreads.c, on a stub of the driver and of macOS's limit for threads. The environment says what they
 * do: THREADS a process may have, LETIN is what the driver lets wait at once, FAIL the errno of the first step's calls,
 * FULL for how many milliseconds the driver refuses these calls.
 * <wtl> project: xegfx | author: watchthelight </wtl> */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif
struct drm_version { int major; };
struct drm_syncobj_create { uint32_t handle, flags; };
struct drm_syncobj_wait { uint64_t handles; int64_t timeout_nsec; uint32_t count_handles, flags; };
enum { DRM_IOCTL_VERSION = 1, DRM_IOCTL_SYNCOBJ_CREATE, DRM_IOCTL_SYNCOBJ_WAIT, DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT };
static int say(const char *name) { const char *s = getenv(name); return s ? atoi(s) : 1 << 20; }
static int alive, asked, inside;
static struct timespec opened;
static int stub_open(const char *path, int flags)
{
	(void)path; (void)flags;
	if (opened.tv_sec == 0) clock_gettime(CLOCK_MONOTONIC, &opened);
	return 3;
}
static int full(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return getenv("FULL") && (t.tv_sec - opened.tv_sec) * 1000 + (t.tv_nsec - opened.tv_nsec) / 1000000 < say("FULL");
}
static int stub_close(int f) { (void)f; return 0; }
static int
stub_create(pthread_t *t, void *attr, void *(*fn)(void *), void *arg)
{
	(void)attr;
	if (alive >= say("THREADS")) return EAGAIN;
	alive++;
	return pthread_create(t, NULL, fn, arg);
}
static int stub_join(pthread_t t, void **r) { alive--; return pthread_join(t, r); }
static int stub_ioctl(int f, unsigned long cmd, void *arg);
#define open stub_open
#define close stub_close
#define ioctl stub_ioctl
#define pthread_create stub_create
#define pthread_join stub_join
#define sysctlbyname(name, buf, len, new, n) (strcpy(buf, "in use 0"), 0)
#define main tool
#include "xgthreads.c"
#undef main
#undef pthread_create
#undef pthread_join
static int
stub_ioctl(int f, unsigned long cmd, void *arg)
{
	(void)f; (void)arg;
	if (cmd == DRM_IOCTL_VERSION && getenv("FAIL")) { errno = say("FAIL"); return -1; }
	if (cmd == DRM_IOCTL_VERSION && full()) { errno = EAGAIN; return -1; }
	if (cmd != DRM_IOCTL_SYNCOBJ_WAIT) return 0;
	int in = __sync_add_and_fetch(&inside, 1) <= say("LETIN");
	__sync_add_and_fetch(&asked, 1);
	/* a fence that nobody submits: everybody has asked before the first one gives up */
	for (int all = say("THREADS") < WAITERS ? say("THREADS") : WAITERS; in && __sync_add_and_fetch(&asked, 0) < all;) usleep(200);
	errno = in ? ETIME : EAGAIN;
	return -1;
}
int main(void) { return tool(0, NULL); }
