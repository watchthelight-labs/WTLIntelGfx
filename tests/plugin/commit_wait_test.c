/* <wtl> project: xegfx | author: watchthelight </wtl> */
/* Host test for plugin/nvmtl_commit_wait.h: when -[NVMTLCommandBuffer commit] waits. */
#include <stdio.h>
#include "nvmtl_commit_wait.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: %s: ", __LINE__, #c); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* the condition commit() had before the event wait was taken into account */
static int before(unsigned m, unsigned raw, unsigned kinds, int surf, int app)
{
    return (m && ((m & 8) || (kinds & m))) || (app && !(raw & 64) && (surf || (kinds & 4)));
}

int main(void)
{
    unsigned m, raw, kinds;
    int surf, app, n = 0;

    /* without an event wait nothing changes, for every combination of the inputs */
    for (m = 0; m < 128; m++)
        for (raw = 0; raw < 128; raw += 64)
            for (kinds = 0; kinds < 8; kinds++)
                for (surf = 0; surf < 2; surf++)
                    for (app = 0; app < 2; app++, n++)
                        CHECK(nvmtl_commit_waits(m, raw, kinds, surf, app, 0) == (before(m, raw, kinds, surf, app) != 0),
                              "m %u raw %u kinds %u surf %d app %d", m, raw, kinds, surf, app);

    /* an app render pass or surface write waits, unless the buffer encodes an event wait */
    CHECK(nvmtl_commit_waits(0, 0, 4, 0, 1, 0) == 1, "render pass in an app must wait");
    CHECK(nvmtl_commit_waits(0, 0, 0, 1, 1, 0) == 1, "surface write in an app must wait");
    CHECK(nvmtl_commit_waits(0, 0, 4, 0, 1, 1) == 0, "render pass that waits for an event must not wait");
    CHECK(nvmtl_commit_waits(0, 0, 0, 1, 1, 1) == 0, "surface write that waits for an event must not wait");
    CHECK(nvmtl_commit_waits(0, 64, 4, 0, 1, 0) == 0, "bit 64 turns the wait off");
    CHECK(nvmtl_commit_waits(0, 0, 4, 0, 0, 0) == 0, "WindowServer or a non-Intel vendor does not wait");
    CHECK(nvmtl_commit_waits(0, 0, 2, 0, 1, 0) == 0, "a compute-only buffer without a surface does not wait");
    /* the debug bits stay what they were */
    CHECK(nvmtl_commit_waits(8, 0, 0, 0, 0, 1) == 1, "xe-live bit 8 waits for every buffer");
    printf(fails ? "commit_wait_test: %d failures\n" : "commit_wait_test: ok (%d combinations)\n", fails ? fails : n);
    return fails != 0;
}
