/*
 * <wtl> project: xegfx | author: watchthelight
 * xg_map_ranges keeps one address and one length per segment of an object. Its two arrays grow with the object, and
 * the shim hands every kmalloc request above a page to contigmalloc, which fails on fragmented memory long before the
 * machine is out of memory. The arrays now come from kvcalloc, which takes the plain allocator. The stub below fails
 * kcalloc above one page the way contigmalloc does; kvcalloc always works. Every array must be freed on every path.
 */
// extract: xkpi/src/i915/xg_i915_map.c xg_map_ranges
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef uint64_t u64;
#define GFP_KERNEL 0
#define min(a, b) ((a) < (b) ? (a) : (b))
struct page { u64 phys; };
struct scatterlist { struct page *page; unsigned int length, offset; };
struct sg_table { struct scatterlist *sgl; unsigned int orig_nents; };
#define for_each_sg(sgl, sg, n, i) for ((i) = 0, (sg) = (sgl); (i) < (n); (i)++, (sg)++)
#define sg_page(sg) ((sg)->page)
#define page_to_phys(p) ((p)->phys)

static int live;
static void *
counted(size_t n)
{
	void *p = calloc(1, n);
	if (p != NULL)
		live++;
	return p;
}
static void *kcalloc(size_t n, size_t size, int flags) { return n * size > 4096 ? NULL : counted(n * size); }
static void *kvcalloc(size_t n, size_t size, int flags) { return counted(n * size); }
static void kfree(void *p) { if (p != NULL) { live--; free(p); } }
#define kvfree kfree

#include "t_map_ranges.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

int
main(void)
{
	enum { N = 1024 };
	static struct scatterlist sg[N];
	static struct page pg[N];
	struct sg_table t = { sg, N };
	u64 *pa = NULL, *len = NULL;
	unsigned int n, i;

	/* every segment on its own page, 3 pages apart: nothing merges and the arrays are 8 KiB */
	for (i = 0; i < N; i++) {
		pg[i].phys = 0x100000 + (u64)i * 3 * 4096;
		sg[i] = (struct scatterlist){ &pg[i], 4096, 0 };
	}
	CHECK(xg_map_ranges(&t, 0, (u64)N * 4096, &pa, &len, &n) == 0);
	CHECK(n == N && pa[N - 1] == pg[N - 1].phys && len[0] == 4096);
	kfree(pa);
	kfree(len);
	CHECK(live == 0);

	/* neighbours merge, and skip and size cut the ends */
	t.orig_nents = 4;
	for (i = 0; i < 4; i++) {
		pg[i].phys = 0x200000 + (u64)i * 4096;
		sg[i] = (struct scatterlist){ &pg[i], 4096, 0 };
	}
	CHECK(xg_map_ranges(&t, 2048, 3 * 4096, &pa, &len, &n) == 0);
	CHECK(n == 1 && pa[0] == 0x200000 + 2048 && len[0] == 3 * 4096);
	kfree(pa);
	kfree(len);
	CHECK(live == 0);

	/* too little memory behind the object: -EINVAL and nothing leaks */
	CHECK(xg_map_ranges(&t, 0, 5 * 4096, &pa, &len, &n) == -EINVAL);
	CHECK(live == 0);

	/* an object without pages (stolen memory) */
	sg[1].page = NULL;
	CHECK(xg_map_ranges(&t, 0, 4 * 4096, &pa, &len, &n) == -ENODEV);
	CHECK(live == 0);
	return bad;
}
