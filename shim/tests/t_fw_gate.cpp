/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * Stage 3 and up start i915, which needs the GuC image of the iGPU's family. xg_fw_gate refuses a chip whose image is
 * not linked into this build (issue 33), lets stage 1 and 2 through, and has one switch to go on anyway.
 */
// extract: shim/src/xnu/xg_kext.cpp xg_fw_gate
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cerrno>

#define kIOPCIConfigDeviceID 2
#define IOLog(...) ((void)0)
struct IOPCIDevice {
	unsigned id;
	int released = 0;
	unsigned configRead16(int) { return id; }
	void release() { released++; }
	bool setProperty(const char *k, const char *v) { strncpy(last_prop, v, sizeof(last_prop) - 1); (void)k; return true; }
	char last_prop[160] = "";
};
static IOPCIDevice dev;
static IOPCIDevice *have_gpu;
static IOPCIDevice *xg_find_igpu(void) { return have_gpu; }
static bool env_allow;
static bool xg_env_has(const char *kv) { return env_allow && strcmp(kv, "xegfx.allow_unlisted=1") == 0; }
static int linked;	/* the blob is in xg_fw_embedded */
static int xg_misc_fw_embedded(const char *name) { return linked && strcmp(name, "mtl_guc_70.bin") == 0; }
static const char *xg_dma_igpu_guc_fw(unsigned int d) { return d == 0x7d67 || d == 0x7d55 ? "mtl_guc_70.bin" : nullptr; }

#include "t_fw_gate.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

int
main(void)
{
	have_gpu = &dev;
	linked = 1;
	dev.id = 0x7d67;
	CHECK(xg_fw_gate(2) == 1);
	CHECK(xg_fw_gate(3) == 1);		/* the Legion with its image linked: unchanged */
	CHECK(xg_fw_gate(7) == 1);
	CHECK(dev.released == 2);	/* every found device is released */

	dev.id = 0x46d4;			/* Alder Lake-N: no image at all */
	CHECK(xg_fw_gate(1) == 1 && xg_fw_gate(2) == 1);	/* stages that only read stay open */
	CHECK(xg_fw_gate(3) < 0);
	CHECK(xg_fw_gate(4) < 0);
	CHECK(strstr(dev.last_prop, "46d4") != nullptr);
	env_allow = true;
	CHECK(xg_fw_gate(3) == 1);		/* the tester's switch */
	env_allow = false;

	dev.id = 0x7d67;
	linked = 0;				/* built without linux-firmware: the family is known, the image is not there */
	CHECK(xg_fw_gate(3) < 0);
	CHECK(strstr(dev.last_prop, "mtl_guc_70.bin") != nullptr);

	have_gpu = nullptr;			/* no iGPU: stage 3 reports that itself */
	CHECK(xg_fw_gate(3) == 1);
	return bad;
}
