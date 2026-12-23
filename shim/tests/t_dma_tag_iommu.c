/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * With an active IOMapper the shim's 1:1 bus addresses are wrong, so bus_dma_tag_create has to refuse a tag that has
 * a parent (a real device behind it) with ENXIO. The root tag (no parent) stays possible, and xegfx.allow_iommu=1
 * switches the refusal off.
 */
// extract: shim/src/fbsd/xg_pci.c bus_dma_tag_create
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint64_t bus_addr_t, bus_size_t, vm_paddr_t;
typedef unsigned int u_int;
typedef void bus_dma_filter_t, bus_dma_lock_t;
#define PAGE_SIZE 4096UL
#define trunc_page(x) ((x) & ~(PAGE_SIZE - 1))
#define powerof2(x) ((((x) - 1) & (x)) == 0)
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define BUS_DMA_NOWAIT 1
#define M_NOWAIT 1
#define M_WAITOK 2
#define M_ZERO 4
#define M_DEVBUF 0
#define printf(...) ((void)0)
#define XG_PCI_DMA_SEGS 256
#define malloc(sz, ty, fl) calloc(1, (sz))
#define free(p, ty) free(p)
struct bus_dma_impl;
typedef struct bus_dma_tag *bus_dma_tag_t;
struct bus_dma_tag_common {
	struct bus_dma_impl *impl;
	bus_size_t alignment, boundary;
	bus_addr_t lowaddr, highaddr;
	bus_size_t maxsize;
	u_int nsegments;
	bus_size_t maxsegsz;
	int flags;
	bus_dma_lock_t *lockfunc;
	void *lockfuncarg;
	int domain;
};
struct bus_dma_segment { bus_addr_t ds_addr; bus_size_t ds_len; };
typedef struct bus_dma_segment bus_dma_segment_t;
struct bus_dma_tag {
	struct bus_dma_tag_common common;
	bus_dma_segment_t *segments;
};
static struct bus_dma_impl *xg_pci_dma_impl_p;
#define xg_pci_dma_impl (*xg_pci_dma_impl_p)

static int iommu_state, allow_env_set, allow_env_value, env_reads;
static int xg_dma_iommu_active(void) { return iommu_state != 0; }
static int
getenv_int(const char *name, int *data)
{
	env_reads++;
	if (strcmp(name, "xegfx.allow_iommu") != 0 || !allow_env_set)
		return 0;
	*data = allow_env_value;
	return 1;
}

#include "t_dma_tag_iommu.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

static int
mk(bus_dma_tag_t parent, bus_dma_tag_t *out)
{
	return bus_dma_tag_create(parent, 1, 0, UINT32_MAX, UINT64_MAX, NULL, NULL, 1 << 20, 1, 1 << 20, 0, NULL, NULL,
	    out);
}

int
main(void)
{
	bus_dma_tag_t root, child = NULL;

	/* no IOMMU: nothing changes */
	CHECK(mk(NULL, &root) == 0 && root != NULL);
	CHECK(mk(root, &child) == 0 && child != NULL);

	/* IOMMU active: the root tag is still made (the PCI bus tag), a device's tag is refused */
	iommu_state = 2;
	CHECK(mk(NULL, &root) == 0 && root != NULL);
	CHECK(mk(root, &child) == ENXIO);
	CHECK(child == NULL);

	/* the state "not decided yet" counts as active, like xg_dma_iommu_active() says */
	iommu_state = 1;
	CHECK(mk(root, &child) == ENXIO);

	/* the documented switch lets a tester go on; 0 keeps the refusal */
	iommu_state = 2;
	allow_env_set = 1;
	allow_env_value = 1;
	CHECK(mk(root, &child) == 0 && child != NULL);
	allow_env_value = 0;
	CHECK(mk(root, &child) == ENXIO);
	return bad;
}
