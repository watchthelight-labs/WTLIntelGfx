// xifbSnapHz from kexts/XeGfxIntelFB/intelfb.cpp (snaphz.inc), fed EDIDs built here.
// <wtl> project: xegfx | author: watchthelight </wtl>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "snaphz.inc"
static void dtd(uint8_t *d, unsigned clk10k, unsigned ha, unsigned hb, unsigned va, unsigned vb)
{
    d[0] = clk10k & 0xff; d[1] = clk10k >> 8;
    d[2] = ha & 0xff; d[3] = hb & 0xff; d[4] = (uint8_t)(((ha >> 8) << 4) | (hb >> 8));
    d[5] = va & 0xff; d[6] = vb & 0xff; d[7] = (uint8_t)(((va >> 8) << 4) | (vb >> 8));
}
static int fails;
static void want(const char *what, uint32_t got16, double hz, double tol)
{
    double g = got16 / 65536.0;
    if (g < hz - tol || g > hz + tol) { printf("FAIL: %s: got %.2f Hz, want %.2f\n", what, g, hz); fails = 1; }
}
int main()
{
    uint8_t e[128]; memset(e, 0, sizeof e);
    dtd(e + 54, 40837, 1920, 280, 1080, 45);     // preferred: 2200 x 1125 at 408.37 MHz = 165.0 Hz
    dtd(e + 72, 14850, 1920, 280, 1080, 45);     // second: 148.5 MHz = 60.0 Hz
    want("no measurement keeps the preferred timing", xifbSnapHz(e, 128, 0), 165.0, 0.05);
    want("measured 164.9 snaps to 165", xifbSnapHz(e, 128, (uint32_t)(164.9 * 65536)), 165.0, 0.05);
    want("measured 59.9 snaps to 60", xifbSnapHz(e, 128, (uint32_t)(59.9 * 65536)), 60.0, 0.05);
    want("a far-off measurement is kept", xifbSnapHz(e, 128, (uint32_t)(100.0 * 65536)), 100.0, 0.01);
    uint8_t n[128]; memset(n, 0, sizeof n);
    want("no timing and no measurement stays 0", xifbSnapHz(n, 128, 0), 0.0, 0.01);
    if (!fails) printf("ok\n");
    return fails;
}
