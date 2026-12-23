/* <wtl> project: xegfx | author: watchthelight </wtl> */
#ifndef XF86DRM_XEGFX_H
#define XF86DRM_XEGFX_H
int drmXeGfxIoctl(int fd, unsigned long request, void *arg, int *ret);
int drmXeGfxRawIoctl(int fd, unsigned long request, void *arg);
int drmXeGfxOpen(const char *path, int flags);
#endif
