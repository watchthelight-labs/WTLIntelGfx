/* <wtl> project: xegfx | author: watchthelight </wtl> */
/* host test stand-in: no IOKit, the user client is never reached (the test nodes are not XeGfx remote nodes) */
#ifndef STUB_IOKITLIB_H
#define STUB_IOKITLIB_H
#include <stdint.h>
typedef int kern_return_t;
typedef unsigned io_service_t, io_connect_t, mach_port_t;
#define KERN_SUCCESS 0
#define MACH_PORT_NULL 0
#define kIOMainPortDefault 0 /* macOS 12 constant: lets the test build on code from before it was replaced by MACH_PORT_NULL */
#define mach_task_self() 0
static inline io_service_t IOServiceGetMatchingService(unsigned p, void *m) { (void)p; (void)m; return 0; }
static inline void *IOServiceMatching(const char *n) { (void)n; return 0; }
static inline kern_return_t IOServiceOpen(io_service_t s, unsigned t, uint32_t ty, io_connect_t *c)
{ (void)s; (void)t; (void)ty; (void)c; return 1; }
static inline void IOObjectRelease(io_service_t s) { (void)s; }
static inline kern_return_t IOConnectCallScalarMethod(io_connect_t c, uint32_t sel, const uint64_t *in, uint32_t n,
    uint64_t *out, uint32_t *no) { (void)c; (void)sel; (void)in; (void)n; (void)out; (void)no; return 1; }
#endif
