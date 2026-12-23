// One boot of XeGfxIntelFB's boot guard, with the real functions from kexts/XeGfxIntelFB/intelfb.cpp (xifb_guard.inc).
// usage: xifb_guard_test <state file> <clear|noclear|decline>
// The state file stands for NVRAM. decline: the start counted and then returned false (nothing hung), so it takes its
// count back.
// <wtl> project: xegfx | author: watchthelight </wtl>
#include "iokit_stub.h"
#define XIFBLOG(fmt, ...) printf("log: " fmt "\n", ##__VA_ARGS__)
IODTNVRAM gOptions; void *gIODTPlane;
#include "xifb_guard.inc"
static int guardValue() { for (auto &p : gOptions.props) if (p.set && !strcmp(p.key, XIFB_GUARD_VAR)) return p.v[0]; return 0; }
int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    gOptions.kind = 2;
    if (FILE *f = fopen(argv[1], "r")) { int v; if (fscanf(f, "%d", &v) == 1) { unsigned char c = (unsigned char)v; OSData *d = OSData::withBytes(&c, 1); gOptions.setProperty(XIFB_GUARD_VAR, d); } fclose(f); }
    bool t = xifbGuardTripped();
    printf("tripped=%d\n", t);
    if (!t) {
        bool counted = xifbGuardCount();
        if (!strcmp(argv[2], "decline") && counted) xifbGuardUndo();
        if (!strcmp(argv[2], "clear")) xifbGuardClear();
    }
    int stored = guardValue();
    printf("stored=%d\n", stored);
    if (FILE *f = fopen(argv[1], "w")) { fprintf(f, "%d\n", stored); fclose(f); }
    return 0;
}
