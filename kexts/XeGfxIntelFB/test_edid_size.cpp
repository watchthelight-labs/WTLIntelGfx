// Host test for xifbEdidSizeMm():
//   clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
//     -I kexts/XeGfxIntelFB kexts/XeGfxIntelFB/test_edid_size.cpp -o /tmp/test_edid_size && /tmp/test_edid_size
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "edid_size.h"

static void set_dtd(uint8_t *e, int idx, uint16_t pclk10k, uint16_t mw, uint16_t mh)
{
    uint8_t *d = e + 54 + 18 * idx;
    d[0] = (uint8_t)(pclk10k & 0xffu);
    d[1] = (uint8_t)((pclk10k >> 8) & 0xffu);
    d[12] = (uint8_t)(mw & 0xffu);
    d[13] = (uint8_t)(mh & 0xffu);
    d[14] = (uint8_t)(((mw >> 4) & 0xf0u) | ((mh >> 8) & 0x0fu));
}

int main()
{
    uint16_t w = 0, h = 0;

    // 1. Real 128-byte TL145ADMP010 EDID (basic 31x20 cm, DTD0/DTD1 2560x1600 312x195 mm)
    static const uint8_t tl145[128] = {
        0x00,0xff,0xff,0xff,0xff,0xff,0xff,0x00,0x51,0xa1,0xe7,0x07,0x00,0x00,0x00,0x00,
        0x14,0x21,0x01,0x04,0xb5,0x1f,0x14,0x78,0x07,0xee,0x95,0xa3,0x54,0x4c,0x99,0x26,
        0x0f,0x50,0x54,0x00,0x00,0x00,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,
        0x01,0x01,0x01,0x01,0x01,0x01,0x98,0x6a,0x00,0xa0,0xa0,0x40,0x48,0x60,0x30,0x20,
        0x36,0x00,0x38,0xc3,0x10,0x00,0x00,0x1a,0xe3,0x9f,0x00,0xa0,0xa0,0x40,0x48,0x60,
        0x30,0x20,0x36,0x00,0x38,0xc3,0x10,0x00,0x00,0x1a,0x00,0x00,0x00,0xfd,0x00,0x28,
        0x5a,0x96,0x96,0x29,0x01,0x0a,0x20,0x20,0x20,0x20,0x20,0x20,0x00,0x00,0x00,0xfe,
        0x00,0x54,0x4c,0x31,0x34,0x35,0x41,0x44,0x4d,0x50,0x30,0x31,0x30,0x0a,0x00,0x7f,
    };
    uint8_t sum = 0;
    for (int i = 0; i < 128; i++) sum += tl145[i];
    assert(sum == 0);
    const uint8_t *d0 = tl145 + 54;
    uint16_t ha = (uint16_t)(d0[2] | ((unsigned)(d0[4] & 0xf0) << 4));
    uint16_t va = (uint16_t)(d0[5] | ((unsigned)(d0[7] & 0xf0) << 4));
    assert(ha == 2560 && va == 1600);
    xifbEdidSizeMm(tl145, sizeof(tl145), &w, &h);
    assert(w == 312 && h == 195);

    // 2. Small 4.3-inch embedded panel (95x54 mm, basic 10x5 cm)
    uint8_t e[128];
    memset(e, 0, sizeof(e));
    e[21] = 10; e[22] = 5;
    set_dtd(e, 0, 900, 95, 54);
    xifbEdidSizeMm(e, sizeof(e), &w, &h);
    assert(w == 95 && h == 54);

    // 3. 7-inch portrait handheld (87x155 mm, basic 9x16 cm)
    memset(e, 0, sizeof(e));
    e[21] = 9; e[22] = 16;
    set_dtd(e, 0, 15000, 87, 155);
    xifbEdidSizeMm(e, sizeof(e), &w, &h);
    assert(w == 87 && h == 155);

    // 4. Laptop cm-in-DTD quirk (basic 31x20 cm, DTD says 31x20 mm) -> fall back to basic
    memset(e, 0, sizeof(e));
    e[21] = 31; e[22] = 20;
    set_dtd(e, 0, 14000, 31, 20);
    xifbEdidSizeMm(e, sizeof(e), &w, &h);
    assert(w == 310 && h == 200);

    // 5. 27-inch cm-in-DTD quirk (basic 60x34 cm, DTD says 60x34 mm) -> fall back to basic
    memset(e, 0, sizeof(e));
    e[21] = 60; e[22] = 34;
    set_dtd(e, 0, 24150, 60, 34);
    xifbEdidSizeMm(e, sizeof(e), &w, &h);
    assert(w == 600 && h == 340);

    // 6. TV aspect-ratio-in-DTD quirk (basic 121x68 cm, DTD says 16x9 mm) -> fall back to basic
    memset(e, 0, sizeof(e));
    e[21] = 121; e[22] = 68;
    set_dtd(e, 0, 14850, 16, 9);
    xifbEdidSizeMm(e, sizeof(e), &w, &h);
    assert(w == 1210 && h == 680);

    // 7. EDID 1.4 aspect-ratio-only basic fields (edid[22] == 0) + zero DTD size -> 0x0
    memset(e, 0, sizeof(e));
    e[21] = 0x3a; e[22] = 0;
    set_dtd(e, 0, 14850, 0, 0);
    xifbEdidSizeMm(e, sizeof(e), &w, &h);
    assert(w == 0 && h == 0);

    // 8. DTD0 has 0x0 size, DTD1 has valid 344x194 mm -> skip DTD0, take DTD1
    memset(e, 0, sizeof(e));
    e[21] = 34; e[22] = 19;
    set_dtd(e, 0, 14850, 0, 0);
    set_dtd(e, 1, 14850, 344, 194);
    xifbEdidSizeMm(e, sizeof(e), &w, &h);
    assert(w == 344 && h == 194);

    // 9. Null / short buffer -> 0x0
    xifbEdidSizeMm(nullptr, 128, &w, &h);
    assert(w == 0 && h == 0);
    xifbEdidSizeMm(tl145, 127, &w, &h);
    assert(w == 0 && h == 0);

    puts("test_edid_size: 9/9 passed");
    return 0;
}
