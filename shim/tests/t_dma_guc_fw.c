/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * xg_dma_igpu_guc_fw names the GuC image that this build ships for an iGPU device ID and returns NULL for every chip
 * it has none for. The kext refuses stage 3 and up on NULL (issue 33). Needs i915's pciids.h: XG_PCIIDS is the folder
 * that holds it as pciids.h.
 */
// needs: XG_PCIIDS
// extract: shim/src/fbsd/xg_dma.c xg_dma_gen11_ids[] xg_dma_mtl_ids[] xg_dma_id_in xg_dma_igpu_guc_fw
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "pciids.h"

#define nitems(x) (sizeof(x) / sizeof((x)[0]))
#define XG_ID(id, ...)		(id)

#include "t_dma_guc_fw.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

int
main(void)
{
	/* every Meteor Lake and Arrow Lake ID has the one image the build links */
	static const uint16_t good[] = { INTEL_MTL_IDS(XG_ID), INTEL_ARL_IDS(XG_ID) };
	for (size_t i = 0; i < nitems(good); i++) {
		const char *fw = xg_dma_igpu_guc_fw(good[i]);
		CHECK(fw != NULL && strcmp(fw, "mtl_guc_70.bin") == 0);
	}
	CHECK(xg_dma_igpu_guc_fw(0x7d67) != NULL);	/* the Legion */
	/* Alder Lake-N (issue 33), Tiger Lake, Raptor Lake and an unknown ID have none */
	static const uint16_t other[] = { 0x46d4, 0x9a49, 0xa788, 0xa78b, 0x56a0, 0x0000, 0xffff };
	for (size_t i = 0; i < nitems(other); i++)
		CHECK(xg_dma_igpu_guc_fw(other[i]) == NULL);
	return bad;
}
