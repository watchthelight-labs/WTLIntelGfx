/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * Loading a buffer into a bus_dma map. Two things must hold: a tag made with BUS_SPACE_UNRESTRICTED segments (a u_int
 * ~0, as FreeBSD's tag struct has it) takes a caller's segment array without EFBIG, and a kernel address that has no
 * physical page (pmap_kextract() == 0) is refused with EFAULT instead of being sent to the device as address 0.
 */
// extract: shim/src/fbsd/xg_pci.c xg_pci_dma_add_seg xg_pci_dma_segs xg_pci_dma_load_phys xg_pci_dma_load_buffer
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint64_t bus_addr_t, bus_size_t, vm_paddr_t, vm_offset_t;
typedef unsigned int u_int;
#define PAGE_SIZE 4096UL
#define PAGE_MASK (PAGE_SIZE - 1)
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define XG_PCI_DMA_SEGS 4
#define BUS_SPACE_UNRESTRICTED (~0)
struct bus_dma_segment { bus_addr_t ds_addr; bus_size_t ds_len; };
typedef struct bus_dma_segment bus_dma_segment_t;
struct bus_dma_tag_common { bus_size_t boundary, maxsegsz; u_int nsegments; };
struct bus_dma_tag { struct bus_dma_tag_common common; bus_dma_segment_t segments[XG_PCI_DMA_SEGS]; };
typedef struct bus_dma_tag *bus_dma_tag_t;
struct bus_dmamap { int loaded; };
typedef struct bus_dmamap *bus_dmamap_t;
struct pmap;

static vm_paddr_t holes_from = ~0ULL;	/* addresses from here on have no page */
static vm_paddr_t
pmap_kextract(vm_offset_t va)
{
	return va >= holes_from ? 0 : va;	/* identity map, with a hole */
}
static int xg_pci_dma_reachable(bus_dma_tag_t t, vm_paddr_t a, bus_size_t l) { return 1; }

#include "t_dma_load.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

int
main(void)
{
	struct bus_dma_tag t;
	struct bus_dmamap m = { 0 };
	bus_dma_segment_t own[64];
	int seg;

	memset(&t, 0, sizeof(t));
	t.common.maxsegsz = 1 << 20;

	/* a limited tag with the caller's array: 3 segments fit in 3, the fourth does not */
	t.common.nsegments = 2;
	seg = -1;
	CHECK(xg_pci_dma_load_phys(&t, &m, 0x10000, 0x1000, 0, own, &seg) == 0 && seg == 0);
	CHECK(xg_pci_dma_load_phys(&t, &m, 0x30000, 0x1000, 0, own, &seg) == 0 && seg == 1);
	CHECK(xg_pci_dma_load_phys(&t, &m, 0x50000, 0x1000, 0, own, &seg) == EFBIG);

	/* unrestricted: any number of segments goes into the caller's array */
	t.common.nsegments = BUS_SPACE_UNRESTRICTED;
	seg = -1;
	for (int i = 0; i < 20; i++)
		CHECK(xg_pci_dma_load_phys(&t, &m, 0x10000 + i * 0x4000, 0x1000, 0, own, &seg) == 0);
	CHECK(seg == 19);
	/* and the tag's own array stays at its size */
	seg = -1;
	CHECK(xg_pci_dma_load_phys(&t, &m, 0x10000, 0x1000, 0, NULL, &seg) == 0 && seg == 0);

	/* a buffer over mapped pages loads; one that runs into a page with no physical address does not */
	t.common.nsegments = BUS_SPACE_UNRESTRICTED;
	seg = -1;
	CHECK(xg_pci_dma_load_buffer(&t, &m, (void *)0x20000, 0x3000, NULL, 0, own, &seg) == 0);
	holes_from = 0x22000;
	seg = -1;
	CHECK(xg_pci_dma_load_buffer(&t, &m, (void *)0x20000, 0x3000, NULL, 0, own, &seg) == EFAULT);
	return bad;
}
