// Just enough of IOKit to compile small pieces of the framebuffer kexts on the host, with C headers only (no C++
// library, no RTTI, no new). A test sets what it needs.
// <wtl> project: xegfx | author: watchthelight </wtl>
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t UInt8; typedef uint16_t UInt16; typedef uint32_t UInt32; typedef uint64_t UInt64;
#define OSDynamicCast(T, p) T::cast(p)
struct OSObject { int kind; void release() {} };
struct OSData : OSObject {
    unsigned char b[64]; unsigned n;
    static OSData *cast(OSObject *o) { return o && o->kind == 1 ? static_cast<OSData *>(o) : nullptr; }
    static OSData *withBytes(const void *p, unsigned len) {
        static OSData pool[256]; static int used; if (used >= 256 || len > sizeof pool[0].b) return nullptr;
        OSData *d = &pool[used++]; d->kind = 1; d->n = len; memcpy(d->b, p, len); return d;
    }
    unsigned getLength() const { return n; }
    const void *getBytesNoCopy() const { return b; }
};
// the /options entry (NVRAM): setProperty keeps a value; removeProperty does not reach NVRAM (XeGfxIntelFB N-283)
struct IORegistryEntry : OSObject {
    struct Prop { char key[48]; unsigned char v[64]; unsigned n; bool set; } props[8];
    int removed;
    OSObject *copyProperty(const char *k) {
        for (Prop &p : props) if (p.set && !strcmp(p.key, k)) return OSData::withBytes(p.v, p.n);
        return nullptr;
    }
    bool setProperty(const char *k, OSData *d) {
        Prop *free_ = nullptr;
        for (Prop &p : props) { if (p.set && !strcmp(p.key, k)) { free_ = &p; break; } if (!p.set && !free_) free_ = &p; }
        if (!free_) return false;
        snprintf(free_->key, sizeof free_->key, "%s", k); memcpy(free_->v, d->b, d->n); free_->n = d->n; free_->set = true; return true;
    }
    void removeProperty(const char *) { removed++; }
    static IORegistryEntry *fromPath(const char *, void *);
};
struct IODTNVRAM : IORegistryEntry {
    int synced;
    static IODTNVRAM *cast(OSObject *o) { return o && o->kind == 2 ? static_cast<IODTNVRAM *>(o) : nullptr; }
    void sync() { synced++; }
};
extern IODTNVRAM gOptions; extern void *gIODTPlane;
inline IORegistryEntry *IORegistryEntry::fromPath(const char *, void *) { return &gOptions; }
#define IOLog printf
