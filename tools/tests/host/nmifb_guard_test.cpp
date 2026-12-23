// One boot of NMIntelFB's boot guard, with the real functions from kexts/NMIntelFB/intelfb.cpp (nmifb_guard.inc).
// usage: nmifb_guard_test <state file> <clear|noclear|decline>
// decline: the start counted and then returned false (a clean decline, nothing hung), so it takes its count back
// The state file stands for NVRAM: it keeps what setProperty wrote and ignores removeProperty.
// <wtl> project: xegfx | author: watchthelight </wtl>
#include "iokit_stub.h"
#define IFBLOG(fmt, ...) printf("log: " fmt "\n", ##__VA_ARGS__)
IODTNVRAM gOptions; void *gIODTPlane;
#include "nmifb_guard.inc"
static int guardValue() { for (auto &p : gOptions.props) if (p.set && !strcmp(p.key, NMIFB_GUARD_VAR)) return p.v[0]; return 0; }
int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    gOptions.kind = 2;
    if (FILE *f = fopen(argv[1], "r")) { int v; if (fscanf(f, "%d", &v) == 1) { unsigned char c = (unsigned char)v; OSData *d = OSData::withBytes(&c, 1); gOptions.setProperty(NMIFB_GUARD_VAR, d); } fclose(f); }
    bool t = nmifbGuardTripped();
    printf("tripped=%d\n", t);
    if (!t) {
        bool counted = nmifbGuardCount();
        printf("synced_after_count=%d\n", gOptions.synced > 0);
        if (!strcmp(argv[2], "decline") && counted) nmifbGuardUndo();
        if (!strcmp(argv[2], "clear")) nmifbGuardClear();
    }
    int stored = guardValue();
    printf("stored=%d\n", stored);
    if (FILE *f = fopen(argv[1], "w")) { fprintf(f, "%d\n", stored); fclose(f); }
    return 0;
}
