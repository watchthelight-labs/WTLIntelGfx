/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * xg_dma_stolen_init reads the stolen memory range of an iGPU in its ID lists and leaves any other alone. An ID it does
 * not know can be older than the lists or newer, so the log line must not call it old.
 */
// extract: shim/src/fbsd/xg_dma.c xg_dma_id_in xg_dma_gms_size xg_dma_stolen_init
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define nitems(x) (sizeof(x) / sizeof((x)[0]))
#define XG_PCI_ID	0x00
#define XG_PCI_CLASS	0x08
#define XG_GMCH_CTRL	0x50
#define XG_BSM_DW0	0xC0
#define XG_BSM_DW1	0xC4
#define XG_BSM_MASK	0xFFF00000u
#define XG_MB		(1024ull * 1024)
typedef unsigned int u_int;
typedef uint64_t vm_paddr_t;
static vm_paddr_t intel_graphics_stolen_base, intel_graphics_stolen_size;
static const uint16_t xg_dma_gen11_ids[] = { 0x9a49 }, xg_dma_mtl_ids[] = { 0x7d67 };

static u_int dev, ggc;
static int
xg_dma_xnu_cfg_read32(int b, int d, int f, int off, u_int *v)
{
	switch (off) {
	case XG_PCI_ID: *v = dev << 16 | 0x8086; break;
	case XG_PCI_CLASS: *v = 0x03000000; break;
	case XG_GMCH_CTRL: *v = ggc; break;
	case XG_BSM_DW0: *v = 0x7c800001; break;
	default: *v = 0; break;
	}
	return 0;
}

static char out[256];
static int
log_line(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	int n = vsnprintf(out, sizeof(out), fmt, ap);
	va_end(ap);
	return n;
}
#define printf log_line
#include "t_dma_stolen.inc"
#undef printf

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d): %s\n", #c, __LINE__, out); bad = 1; } } while (0)

static void
probe(u_int id, u_int g)
{
	dev = id;
	ggc = g;
	out[0] = 0;
	xg_dma_stolen_init();
}

int
main(void)
{
	probe(0x9a49, 0x0200);
	CHECK(intel_graphics_stolen_base == 0x7c800000 && intel_graphics_stolen_size == 64 * XG_MB);
	probe(0x9a49, 0xf000);
	CHECK(intel_graphics_stolen_size == 4 * XG_MB);
	/* Panther Lake is newer than the lists, Skylake older */
	probe(0xb082, 0x0200);
	CHECK(intel_graphics_stolen_base == 0 && intel_graphics_stolen_size == 0);
	CHECK(strstr(out, "b082") != NULL && strstr(out, "not probed") != NULL && strstr(out, "older") == NULL);
	probe(0x1912, 0x0200);
	CHECK(intel_graphics_stolen_size == 0 && strstr(out, "not probed") != NULL);
	return bad;
}
