#pragma once
#ifndef KERNEL
#include <stdint.h>
#endif

// physical panel size in mm: prefer a base DTD's 12-bit mm size over the 1 cm basic fields (edid[21..22])
static inline void xifbEdidSizeMm(const uint8_t *e, int len, uint16_t *w, uint16_t *h)
{
    if (e && len >= 128) {
        uint16_t bw = (uint16_t)(e[21] * 10u), bh = (uint16_t)(e[22] * 10u);
        for (int i = 0; i < 4; i++) {
            const uint8_t *d = e + 54 + 18 * i;
            if ((d[0] | d[1]) == 0) continue;
            uint16_t mw = (uint16_t)(d[12] | ((unsigned)(d[14] & 0xf0) << 4));
            uint16_t mh = (uint16_t)(d[13] | ((unsigned)(d[14] & 0x0f) << 8));
            if (!mw || !mh) continue;
            // ignore DTD sizes that disagree with the basic cm fields by >20 mm (e.g. cm encoded in DTD mm fields)
            if (bw && bh && ((mw > bw ? mw - bw : bw - mw) > 20 || (mh > bh ? mh - bh : bh - mh) > 20)) continue;
            *w = mw; *h = mh; return;
        }
        if (bw && bh) { *w = bw; *h = bh; return; }
    }
    *w = 0; *h = 0;
}
