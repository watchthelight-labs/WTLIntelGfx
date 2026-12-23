/* <wtl> project: xegfx | author: watchthelight </wtl> */
/* Host test for plugin/nvmtl_pci_class.h */
#include <stdio.h>
#include <string.h>
#include "nvmtl_pci_class.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
    CHECK(nvmtl_pci_class_is_display(0x030000));    /* VGA, the iGPU of the Legion */
    CHECK(nvmtl_pci_class_is_display(0x038000));    /* other display controller */
    CHECK(nvmtl_pci_class_is_display(0x030200));    /* 3D controller */
    CHECK(!nvmtl_pci_class_is_display(0x028000));   /* network, other: Wi-Fi */
    CHECK(!nvmtl_pci_class_is_display(0x020000));   /* Ethernet */
    CHECK(!nvmtl_pci_class_is_display(0x060400));   /* PCI bridge */
    CHECK(!nvmtl_pci_class_is_display(0x0c0330));   /* USB controller (Thunderbolt) */
    CHECK(!nvmtl_pci_class_is_display(0x010802));   /* NVMe */
    CHECK(!nvmtl_pci_class_is_display(0));
    {   /* the property bytes are interface, sub class, base class, 0; a little endian host reads them as 0x00bbssii */
        const unsigned char vga[4] = { 0x00, 0x00, 0x03, 0x00 }, usb[4] = { 0x30, 0x03, 0x0c, 0x00 };
        const unsigned char wrong_order[4] = { 0x03, 0x00, 0x00, 0x00 };
        uint32_t v;
        memcpy(&v, vga, 4);
        CHECK(nvmtl_pci_class_is_display(v));
        memcpy(&v, usb, 4);
        CHECK(!nvmtl_pci_class_is_display(v));
        memcpy(&v, wrong_order, 4);
        CHECK(!nvmtl_pci_class_is_display(v));
    }
    printf(fails ? "pci_class_test: %d failures\n" : "pci_class_test: ok\n", fails);
    return fails != 0;
}
