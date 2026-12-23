/* <wtl> project: xegfx | author: watchthelight </wtl> */
/*
 * Host test for the stand-in descriptor table in patches/libdrm-xegfx.patch (xf86drm_xegfx.c). run.sh cuts that file out
 * of the patch and builds it with the stubs in stubs/. fstat() of a pipe is faked the way XNU answers it (st_dev 0,
 * one recycled st_ino), ioctl() is a fake XeGfx node. Linux or macOS host, no kext needed.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#define __APPLE__ 1
#include "xegfx_src.c"
#undef __APPLE__
#undef fstat
#undef ioctl

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: %s: ", __LINE__, #c); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* what XNU's pipe_stat reports: no device, and an inode that is a hash of the pipe's address and gets recycled */
int xg_test_fstat(int fd, struct stat *st)
{
    int r = fstat(fd, st);

    if (r == 0 && S_ISFIFO(st->st_mode)) {
        st->st_dev = 0;
        st->st_ino = 7;
    }
    return r;
}

static uint32_t next_syncobj = 100;
static struct { int fd; uint32_t handle; } destroyed[64];
static int n_destroyed;

/* a fake XeGfx node: syncobjs and fences work, the fence export of GEM handle 0 answers ENOENT */
int xg_test_ioctl(int fd, unsigned long request, void *arg)
{
    if (request == XG_DRM_IOCTL_BO_EXPORT_FENCE) {
        struct xg_drm_bo_fence *f = arg;

        if (f->handle == 0) {
            errno = ENOENT;
            return -1;
        }
        return 0;
    }
    if (request == DRM_IOCTL_SYNCOBJ_CREATE) {
        ((struct drm_syncobj_create *)arg)->handle = next_syncobj++;
        return 0;
    }
    if (request == DRM_IOCTL_SYNCOBJ_DESTROY) {
        if (n_destroyed < 64) {
            destroyed[n_destroyed].fd = fd;
            destroyed[n_destroyed].handle = ((struct drm_syncobj_destroy *)arg)->handle;
            n_destroyed++;
        }
        return 0;
    }
    if (request == DRM_IOCTL_SYNCOBJ_TRANSFER || request == XG_DRM_IOCTL_BO_IMPORT_FENCE)
        return 0;
    errno = ENOTTY;
    return -1;
}

static void reset(void)
{
    int i;

    for (i = 0; i < xg_n; i++)
        close(xg_tab[i].fd);
    xg_n = 0;
    n_destroyed = 0;
}

static int prime_export(int drm, uint32_t handle)
{
    struct drm_prime_handle p = { .handle = handle };
    int r = -1;

    if (!drmXeGfxIoctl(drm, DRM_IOCTL_PRIME_HANDLE_TO_FD, &p, &r) || r != 0)
        return -1;
    return p.fd;
}

static int prime_import(int drm, int fd, uint32_t *handle)
{
    struct drm_prime_handle p = { .fd = fd };
    int r = -1;

    if (!drmXeGfxIoctl(drm, DRM_IOCTL_PRIME_FD_TO_HANDLE, &p, &r) || r != 0)
        return -1;
    *handle = p.handle;
    return 0;
}

static int syncobj_export(int drm, uint32_t handle)
{
    struct drm_syncobj_handle a = { .handle = handle };
    int r = -1;

    if (!drmXeGfxIoctl(drm, DRM_IOCTL_SYNCOBJ_HANDLE_TO_FD, &a, &r) || r != 0)
        return -1;
    return a.fd;
}

/* a descriptor number that is handed out again after close must answer for the new stand-in */
static void t_recycled_number(void)
{
    int drm = open("/dev/null", O_RDONLY), a, b;
    uint32_t h = 0;

    reset();
    a = prime_export(drm, 1);
    CHECK(a >= 0, "export 1");
    close(a);
    b = prime_export(drm, 2);
    CHECK(b == a, "the kernel did not reuse the number (%d, %d)", a, b);
    CHECK(prime_import(drm, b, &h) == 0 && h == 2, "import gives handle %u, want 2", h);
    CHECK(xg_n == 1, "table has %d entries, want 1", xg_n);

    /* the same for sync stand-ins: the old syncobj goes away once, the new one is the one that answers */
    reset();
    a = syncobj_export(drm, 5);
    CHECK(a >= 0 && xg_n == 1, "syncobj export");
    close(a);
    b = syncobj_export(drm, 6);
    CHECK(b == a, "number not reused (%d, %d)", a, b);
    CHECK(xg_n == 1, "table has %d entries, want 1", xg_n);
    CHECK(n_destroyed == 1, "%d syncobjs destroyed, want 1", n_destroyed);
    close(drm);
}

/* the DRM file of a sync stand-in was closed and its number opened again: the sweep must not touch the new file */
static void t_drm_fd_reused(void)
{
    int drm = open("/dev/null", O_RDONLY), other, s, n, i, hits = 0;

    reset();
    s = syncobj_export(drm, 5);
    CHECK(s >= 0, "export");
    close(drm);
    other = open("/dev/zero", O_RDONLY);
    CHECK(other == drm, "number not reused (%d, %d)", drm, other);
    close(s);
    n = prime_export(other, 9);
    CHECK(n >= 0, "second export");
    for (i = 0; i < n_destroyed; i++)
        if (destroyed[i].fd == other)
            hits++;
    CHECK(hits == 0, "%d SYNCOBJ_DESTROY sent to a file that is not the stand-in's", hits);
    close(other);

    /* the DRM file is still open: its syncobj is destroyed, on that file */
    reset();
    drm = open("/dev/null", O_RDONLY);
    s = syncobj_export(drm, 5);
    close(s);
    n = prime_export(drm, 9);
    CHECK(n_destroyed == 1 && destroyed[0].fd == drm, "destroyed %d, on fd %d (drm %d)", n_destroyed, destroyed[0].fd, drm);
    close(drm);
}

static sigjmp_buf segv_jmp;

static void on_segv(int sig)
{
    (void)sig;
    siglongjmp(segv_jmp, 1);
}

/* ioctls on a dma-buf stand-in: unknown requests are ENOTTY whatever the argument holds */
static void t_standin_ioctls(void)
{
    int drm = open("/dev/null", O_RDONLY), a, r;
    uint64_t sync_flags = 7;                /* struct dma_buf_sync of DMA_BUF_IOCTL_SYNC, SYNC_END | SYNC_RW */
    struct xg_dma_buf_sync_file sf = { .flags = XG_DMA_BUF_SYNC_RW, .fd = -1 };
    struct sigaction sa = { .sa_handler = on_segv }, old;

    reset();
    a = prime_export(drm, 3);
    CHECK(a >= 0, "export");
    r = 0;
    errno = 0;
    CHECK(drmXeGfxIoctl(a, _IOW('b', 0, uint64_t), &sync_flags, &r) == 1 && r == -1 && errno == ENOTTY,
        "DMA_BUF_IOCTL_SYNC: ret %d errno %d, want -1 ENOTTY", r, errno);

    sigaction(SIGSEGV, &sa, &old);
    if (sigsetjmp(segv_jmp, 1) == 0) {
        r = 0;
        errno = 0;
        CHECK(drmXeGfxIoctl(a, _IO('z', 1), NULL, &r) == 1 && r == -1 && errno == ENOTTY,
            "unknown request, NULL argument: ret %d errno %d, want -1 ENOTTY", r, errno);
    } else
        CHECK(0, "unknown request with a NULL argument crashed");
    sigaction(SIGSEGV, &old, NULL);

    /* the real requests still work, and still refuse bad flags */
    r = 0;
    CHECK(drmXeGfxIoctl(a, XG_DMA_BUF_IOCTL_EXPORT_SYNC_FILE, &sf, &r) == 1 && r == 0 && sf.fd >= 0,
        "export_sync_file: ret %d", r);
    sf.flags = 4;
    errno = 0;
    CHECK(drmXeGfxIoctl(a, XG_DMA_BUF_IOCTL_EXPORT_SYNC_FILE, &sf, &r) == 1 && r == -1 && errno == EINVAL,
        "bad flags: ret %d errno %d, want -1 EINVAL", r, errno);
    close(drm);
}

/* live stand-ins stay, a closed one with a number that is not reused is swept */
static void t_good_cases(void)
{
    int drm = open("/dev/null", O_RDONLY), x, y, z, hole;
    uint32_t h = 0;

    reset();
    x = prime_export(drm, 10);
    y = prime_export(drm, 11);
    CHECK(x >= 0 && y >= 0 && x != y && xg_n == 2, "two live stand-ins, n=%d", xg_n);
    CHECK(prime_import(drm, x, &h) == 0 && h == 10, "x -> %u", h);
    CHECK(prime_import(drm, y, &h) == 0 && h == 11, "y -> %u", h);
    close(x);
    hole = open("/dev/null", O_RDONLY);     /* takes x's number: x is stale and not recycled as a stand-in */
    CHECK(hole == x, "hole %d x %d", hole, x);
    z = prime_export(drm, 12);
    CHECK(z != x && xg_n == 2, "after sweep n=%d, want 2 (y, z)", xg_n);
    CHECK(prime_import(drm, y, &h) == 0 && h == 11, "y after sweep -> %u", h);
    CHECK(prime_import(drm, z, &h) == 0 && h == 12, "z -> %u", h);
    CHECK(prime_import(drm, hole, &h) != 0 && errno == EBADF, "a plain descriptor must not answer");
    close(hole);
    close(drm);
}

int main(void)
{
    t_recycled_number();
    t_drm_fd_reused();
    t_standin_ioctls();
    t_good_cases();
    reset();
    printf(fails ? "xegfx_efd_test: %d failures\n" : "xegfx_efd_test: ok\n", fails);
    return fails != 0;
}
