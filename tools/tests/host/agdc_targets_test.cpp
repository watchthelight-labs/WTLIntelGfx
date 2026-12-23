// nvdaAgdcTargets from kexts/XeGfxAGDC/nvrm-agdc.cpp (agdc_targets.inc) over a stub registry of framebuffers. A machine
// can have an IONDRVFramebuffer under a non-Intel PCI device ahead of the Intel one; the Intel one must be picked.
// <wtl> project: xegfx | author: watchthelight </wtl>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define NMX_XEGFX 1
#define AGDC_FB_CLASS "IONDRVFramebuffer"
#define AGDC_VENDOR_ID 0x8086
#define OSDynamicCast(T, p) T::cast(p)
struct OSObject { int kind; int refs; void retain() { refs++; } void release() { refs--; } };
struct OSDictionary : OSObject { void release() { refs--; } };
struct OSData : OSObject {
    uint16_t v;
    static OSData *cast(OSObject *o) { return o && o->kind == 1 ? static_cast<OSData *>(o) : nullptr; }
    unsigned getLength() const { return 2; }
    const void *getBytesNoCopy() const { return &v; }
};
struct IOService : OSObject {
    IOService *provider; bool pci; OSData vendor; OSData *vp;
    static IOService *cast(OSObject *o) { return o && o->kind == 2 ? static_cast<IOService *>(o) : nullptr; }
    IOService *getProvider() { return provider; }
    bool metaCast(const char *n) { return pci && !strcmp(n, "IOPCIDevice"); }
    OSObject *getProperty(const char *k) { return !strcmp(k, "vendor-id") ? vp : nullptr; }
    static OSDictionary *serviceMatching(const char *);
    static struct OSIterator *getMatchingServices(OSDictionary *);
    static IOService *copyMatchingService(OSDictionary *);
};
struct OSIterator : OSObject { IOService **list; int n, pos; OSObject *getNextObject() { return pos < n ? list[pos++] : nullptr; } };
static IOService *gReg[8]; static int gRegN; static OSDictionary gDict; static OSIterator gIt;
OSDictionary *IOService::serviceMatching(const char *) { return &gDict; }
OSIterator *IOService::getMatchingServices(OSDictionary *) { gIt.list = gReg; gIt.n = gRegN; gIt.pos = 0; return &gIt; }
IOService *IOService::copyMatchingService(OSDictionary *) { if (!gRegN) return nullptr; gReg[0]->retain(); return gReg[0]; }   // one arbitrary match, retained
static IOService *gAgdcFBRef;
#include "agdc_targets.inc"
static int fails;
static void ck(const char *what, bool ok) { if (!ok) { printf("FAIL: %s\n", what); fails = 1; } }
static IOService intelPci, nvPci, intelFb, nvFb, orphanFb;
static void setup()
{
    memset(&intelPci, 0, sizeof intelPci); memset(&nvPci, 0, sizeof nvPci); memset(&intelFb, 0, sizeof intelFb);
    memset(&nvFb, 0, sizeof nvFb); memset(&orphanFb, 0, sizeof orphanFb);
    intelPci.kind = nvPci.kind = intelFb.kind = nvFb.kind = orphanFb.kind = 2; intelPci.pci = nvPci.pci = true;
    intelPci.vendor.kind = nvPci.vendor.kind = 1; intelPci.vendor.v = 0x8086; nvPci.vendor.v = 0x10de;
    intelPci.vp = &intelPci.vendor; nvPci.vp = &nvPci.vendor;
    intelFb.provider = &intelPci; nvFb.provider = &nvPci; gAgdcFBRef = nullptr;
}
int main()
{
    IOService *pci, *fb;
    setup(); gReg[0] = &nvFb; gReg[1] = &intelFb; gRegN = 2; nvdaAgdcTargets(&pci, &fb);
    ck("an NVIDIA framebuffer listed first does not hide the Intel one", fb == &intelFb && pci == &intelPci);
    ck("the one picked is held (retained once, in gAgdcFBRef)", gAgdcFBRef == &intelFb && intelFb.refs == 1);
    ck("the one left alone is not retained", nvFb.refs == 0);
    setup(); gReg[0] = &intelFb; gReg[1] = &nvFb; gRegN = 2; nvdaAgdcTargets(&pci, &fb);
    ck("Intel listed first is picked", fb == &intelFb);
    setup(); gReg[0] = &nvFb; gRegN = 1; nvdaAgdcTargets(&pci, &fb);
    ck("only a non-Intel framebuffer: no target", !fb && !pci && !gAgdcFBRef);
    setup(); gReg[0] = &orphanFb; gReg[1] = &intelFb; gRegN = 2; nvdaAgdcTargets(&pci, &fb);
    ck("a framebuffer with no PCI parent is skipped", fb == &intelFb);
    setup(); gRegN = 0; nvdaAgdcTargets(&pci, &fb);
    ck("empty registry: no target", !fb && !pci);
    if (!fails) printf("ok\n");
    return fails;
}
