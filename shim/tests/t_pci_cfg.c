/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * The config space accessors forward to IOKit, so the offset has to be inside the 4096 byte space for the whole access
 * and aligned to its width. 4095 with width 4 and 2 with width 4 must not reach IOKit.
 */
// extract: shim/src/fbsd/xg_pci.c xg_pci_read_config_method xg_pci_write_config_method
#include <stdint.h>
#include <stdio.h>

typedef void *device_t;
struct xg_pci_dinfo { void *xh; };
#define PCIE_REGMAX 4095
static struct xg_pci_dinfo info;
static struct xg_pci_dinfo *xg_pci_di(device_t d) { return &info; }
static int reads, writes;
static unsigned xg_pci_xnu_cfg_read(void *h, int reg, int width) { reads++; return 0x1234; }
static void xg_pci_xnu_cfg_write(void *h, int reg, uint32_t v, int width) { writes++; }

#include "t_pci_cfg.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

int
main(void)
{
	/* good accesses reach IOKit: the first and last dword, word and byte of the space */
	CHECK(xg_pci_read_config_method(0, 0, 0, 4) == 0x1234);
	CHECK(xg_pci_read_config_method(0, 0, 4092, 4) == 0x1234);
	CHECK(xg_pci_read_config_method(0, 0, 4094, 2) == 0x1234);
	CHECK(xg_pci_read_config_method(0, 0, 4095, 1) == 0x1234);
	CHECK(reads == 4);
	xg_pci_write_config_method(0, 0, 4, 1, 4);
	xg_pci_write_config_method(0, 0, 4094, 1, 2);
	xg_pci_write_config_method(0, 0, 4095, 1, 1);
	CHECK(writes == 3);

	/* past the end, unaligned or out of range: answered with ~0 and not forwarded */
	CHECK(xg_pci_read_config_method(0, 0, 4095, 4) == ~0u);
	CHECK(xg_pci_read_config_method(0, 0, 4094, 4) == ~0u);
	CHECK(xg_pci_read_config_method(0, 0, 4095, 2) == ~0u);
	CHECK(xg_pci_read_config_method(0, 0, 2, 4) == ~0u);
	CHECK(xg_pci_read_config_method(0, 0, 1, 2) == ~0u);
	CHECK(xg_pci_read_config_method(0, 0, -4, 4) == ~0u);
	CHECK(xg_pci_read_config_method(0, 0, 4096, 1) == ~0u);
	CHECK(xg_pci_read_config_method(0, 0, 0, 3) == ~0u);
	CHECK(reads == 4);
	xg_pci_write_config_method(0, 0, 4095, 1, 4);
	xg_pci_write_config_method(0, 0, 2, 1, 4);
	xg_pci_write_config_method(0, 0, 1, 1, 2);
	CHECK(writes == 3);
	return bad;
}
