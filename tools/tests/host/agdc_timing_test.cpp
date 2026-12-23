// The timing record XeGfxAGDC answers K5 link and plane-scaler queries with when the framebuffer has no NVRMTiming.
// The functions come from kexts/XeGfxAGDC/nvrm-agdc.cpp (agdc_timing.inc), the answer code from nvrm-agdc-k5.h.
// <wtl> project: xegfx | author: watchthelight </wtl>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "nvrm-agdc-k5.h"
#include "agdc_timing.inc"
static int fails;
static void ck(const char *what, bool ok) { if (!ok) { printf("FAIL: %s\n", what); fails = 1; } }
static int answer(const uint32_t *t, uint32_t *hActive)
{
    NVAGDCLinkConfig in; memset(&in, 0, sizeof in); in.id = 0;
    NVAGDCLinkConfig out; int why = 0;
    int r = nvk5_answer(NVK5_CMD_LINKCONFIG, &in, sizeof in, &out, sizeof out, t, t ? NVK5_TIMING_WORDS * 4 : 0, &why);
    if (hActive) *hActive = out.timing.hActive;
    return r;
}
int main()
{
    // the Legion (17AA:3E38) keeps its record, and the record is a valid one that answers with the panel's 2560 wide timing
    ck("17AA:3E38 is the Legion", agdcIsLegion(0x17AA, 0x3E38));
    const uint32_t *rec = agdcFallbackTiming(true);
    ck("the Legion gets a record", rec != NULL);
    uint32_t w = 0;
    ck("the Legion's record is answered as a link", rec && answer(rec, &w) == NVK5_R_LINK);
    ck("the Legion's link is 2560 wide", w == 2560);
    // every other machine declines: no record, and with no record the answer is NotFound, not another panel's link
    ck("another Lenovo is not the Legion", !agdcIsLegion(0x17AA, 0x3E39));
    ck("the same id from another vendor is not the Legion", !agdcIsLegion(0x8086, 0x3E38));
    ck("no vendor id", !agdcIsLegion(0, 0));
    ck("another machine gets no record", agdcFallbackTiming(false) == NULL);
    ck("no record: the K5 link query is declined", answer(NULL, NULL) == NVK5_R_NOTFOUND);
    if (!fails) printf("ok\n");
    return fails;
}
