/*
 * xgthreads: many threads of one process in the driver. 5,000 threads that are all alive make one call each, then 200
 * threads open the render node, make a call and close it, 25 times each, then 2,000 threads wait in the driver at the
 * same time for five seconds. A line per step says how the calls ended, and the driver's count of threads
 * (debug.xegfx_threads) comes before and after. The driver lets 1,024 threads of a process in at once, so about 976 of
 * the last 2,000 get EAGAIN.
 *
 * macOS allows a process 1,024 threads for each 4 GB of memory. The first step needs more than the 4,096 entries the
 * driver has, so it needs a Mac with more than 16 GB. Where a step had too few threads to show anything, the tool says
 * "not tested". Exit status: 0 ok, 1 a call failed, 2 not started, 3 not everything was tested. It does not start on a
 * driver without the count, because the first step panics one.
 *   cc -O2 -I<libdrm>/include/drm -o xgthreads xgthreads.c
 * <wtl> project: xegfx | author: watchthelight </wtl>
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

#include <drm.h>

#define CALLERS	5000
#define TABLE	4096	/* the driver's entries for threads */
#define OPENERS	200
#define ROUNDS	25
#define WAITERS	2000

static const char *node = "/dev/dri/renderD128";
static int fd, made, ready, results[256];	/* by errno */
static uint32_t syncobj;
static int64_t deadline;
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;

static void
note(int rc)
{
	__sync_fetch_and_add(&results[rc == 0 ? 0 : errno & 255], 1);
}

/* EINTR and EAGAIN are tried again, as libdrm does, but not for ever, and a full driver gets a millisecond to empty */
static int
io(int f, unsigned long cmd, void *arg)
{
	int r, tries = 0;

	while ((r = ioctl(f, cmd, arg)) == -1 && (errno == EINTR || errno == EAGAIN) && ++tries < 100)
		if (errno == EAGAIN)
			usleep(1000);
	return r;
}

/* no thread ends before all of them have been in the driver */
static void *
stay(void)
{
	__sync_fetch_and_add(&ready, 1);
	pthread_mutex_lock(&gate);
	pthread_mutex_unlock(&gate);
	return NULL;
}

static void *
caller(void *arg)
{
	struct drm_version v = { 0 };

	(void)arg;
	note(io(fd, DRM_IOCTL_VERSION, &v));
	return stay();
}

static void *
opener(void *arg)
{
	(void)arg;
	for (int i = 0; i < ROUNDS; i++) {
		struct drm_version v = { 0 };
		int f = open(node, O_RDWR | O_CLOEXEC);

		note(f < 0 ? -1 : io(f, DRM_IOCTL_VERSION, &v));
		if (f >= 0)
			close(f);
	}
	return stay();
}

/* waits for a fence that nobody submits */
static void *
waiter(void *arg)
{
	struct drm_syncobj_wait w = { .handles = (uint64_t)(uintptr_t)&syncobj, .count_handles = 1,
	    .timeout_nsec = deadline, .flags = DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT };

	(void)arg;
	note(ioctl(fd, DRM_IOCTL_SYNCOBJ_WAIT, &w));
	return stay();
}

/* the number of calls that failed, without those that ended with one of the two errors allowed here */
static int
run(const char *what, void *(*fn)(void *), int n, int ok1, int ok2)
{
	static pthread_t th[CALLERS];
	int failed = 0;

	memset(results, 0, sizeof(results));
	made = ready = 0;
	pthread_mutex_lock(&gate);
	while (made < n && pthread_create(&th[made], NULL, fn, NULL) == 0)
		made++;
	while (__sync_fetch_and_add(&ready, 0) < made)
		usleep(1000);
	pthread_mutex_unlock(&gate);
	for (int i = 0; i < made; i++)
		pthread_join(th[i], NULL);
	printf("xgthreads: %d threads, %s:", made, what);
	for (int e = 0; e < 256; e++) {
		if (results[e] == 0)
			continue;
		printf(" %d %s;", results[e], e == 0 ? "ok" : strerror(e));
		if (e != 0 && e != ok1 && e != ok2)
			failed += results[e];
	}
	printf("\n");
	if (made < n)
		printf("xgthreads: macOS gives this process no more than %d threads (%d wanted)\n", made, n);
	return failed;
}

/* 1 when the step before it showed nothing */
static int
untested(int little, const char *why)
{
	if (little)
		printf("xgthreads: not tested: %s\n", why);
	return little;
}

static int
driver_count(const char *when)
{
#ifdef __APPLE__
	char s[256] = "";
	size_t len = sizeof(s) - 1;

	if (sysctlbyname("debug.xegfx_threads", s, &len, NULL, 0) != 0) {
		printf("xgthreads: no debug.xegfx_threads, so this driver would panic\n");
		return -1;
	}
	printf("xgthreads: %s: %s\n", when, s);
#else
	(void)when;
#endif
	return 0;
}

int
main(int argc, char **argv)
{
	struct drm_syncobj_create c = { 0 };
	struct timespec t;
	int failed, open_ends;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc > 1)
		node = argv[1];
	if (driver_count("before") != 0)
		return 2;
	fd = open(node, O_RDWR | O_CLOEXEC);
	if (fd < 0 || io(fd, DRM_IOCTL_SYNCOBJ_CREATE, &c) != 0) {
		printf("xgthreads: %s: %s\n", node, strerror(errno));
		return 2;
	}
	syncobj = c.handle;
	failed = run("one call each", caller, CALLERS, 0, 0);
	open_ends = untested(made <= TABLE, "the driver has an entry for each of these threads");
	failed += run("open, call and close 25 times", opener, OPENERS, 0, 0);
	clock_gettime(CLOCK_MONOTONIC, &t);
	deadline = (t.tv_sec + 5) * INT64_C(1000000000) + t.tv_nsec;
	failed += run("waiting in the driver at once", waiter, WAITERS, ETIME, EAGAIN);
	open_ends += untested(results[EAGAIN] == 0, "none was refused, so the limit for one process was not reached");
	driver_count("after");
	printf("xgthreads: %s\n", failed ? "FAILED" : open_ends ? "not everything was tested" : "ok");
	return failed ? 1 : open_ends ? 3 : 0;
}
