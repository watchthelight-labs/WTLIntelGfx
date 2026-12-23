// nvSrcRows from kexts/XeGfxAccel/accel/nvrm-accel.cpp (srcrows.inc): rows of a source buffer inside its allocation.
// <wtl> project: xegfx | author: watchthelight </wtl>
#include <stdio.h>
#include "srcrows.inc"
static int fails;
static void want(const char *what, unsigned got, unsigned w) { if (got != w) { printf("FAIL: %s: got %u, want %u\n", what, got, w); fails = 1; } }
int main()
{
    // good cases: a buffer that holds all its rows, exactly and with room to spare, must keep every row
    want("exact fit", nvSrcRows(64, 64, 256, 64ull * 256), 64);
    want("room to spare", nvSrcRows(64, 64, 256, 1ull << 20), 64);
    want("pitch wider than the row", nvSrcRows(100, 10, 512, 10ull * 512), 10);
    want("panel sized", nvSrcRows(2560, 1600, 10240, 1600ull * 10240), 1600);
    // a resource that names more rows than its buffer holds is cut at the buffer
    want("64 rows of 256 in 8192 bytes", nvSrcRows(64, 64, 256, 8192), 32);
    want("one byte short of the last row", nvSrcRows(64, 64, 256, 64ull * 256 - 1), 63);
    // geometry that cannot be a surface
    want("pitch below 4 w", nvSrcRows(64, 64, 100, 1ull << 20), 0);
    want("zero pitch", nvSrcRows(64, 64, 0, 1ull << 20), 0);
    want("zero width", nvSrcRows(0, 64, 256, 1ull << 20), 0);
    want("zero height", nvSrcRows(64, 0, 256, 1ull << 20), 0);
    want("no allocation", nvSrcRows(64, 64, 256, 0), 0);
    // 16-bit height with a huge pitch: h * pitch passes 2^32 and must not wrap
    want("h * pitch past 32 bits", nvSrcRows(1000, 40000, 262144, 4096), 0);
    want("h * pitch past 32 bits, big buffer", nvSrcRows(1000, 40000, 262144, 1ull << 31), 8192);
    if (!fails) printf("ok\n");
    return fails;
}
