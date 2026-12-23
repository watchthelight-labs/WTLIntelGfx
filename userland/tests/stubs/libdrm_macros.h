/* <wtl> project: xegfx | author: watchthelight </wtl> */
/* host test stand-in for libdrm_macros.h; also fakes fstat() of pipes the way XNU answers it (dev 0, recycled inode) */
#ifndef STUB_LIBDRM_MACROS_H
#define STUB_LIBDRM_MACROS_H
#include <sys/stat.h>
#define drm_public
int xg_test_fstat(int fd, struct stat *st);
int xg_test_ioctl(int fd, unsigned long request, void *arg);
#define fstat xg_test_fstat
#define ioctl xg_test_ioctl
#endif
