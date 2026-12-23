/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * A kernel mapping must have all its pages entered when it is returned (wire and unwire in thread context), and a
 * failed wire must fail the mapping, not only log: the caller would otherwise touch an unentered page under a spinlock.
 * Stubs stand in for IOKit; the functions are the real ones.
 */
// extract: shim/src/xnu/xg_vm.cpp xg_vm_prefault xg_vm_map_ranges xg_vm_x_map_at
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

typedef int IOReturn;
typedef uint64_t mach_vm_size_t, mach_vm_address_t;
#define KERN_SUCCESS 0
#define PAGE_SIZE 4096ULL
#define ptoa_64(n) ((uint64_t)(n) * PAGE_SIZE)
enum { kIODirectionInOut = 3, kIODirectionNone = 0, kIOMemoryTypePhysical64 = 0x100, kIOMemoryMapperNone = 0x200,
    kIOMapAnywhere = 1, kIOMapReadOnly = 2, kIOMapOverwrite = 4 };
struct IOAddressRange { uint64_t address, length; };
struct task { char c; };
typedef task *task_t;
static task kt, ut;
static task_t kernel_task = &kt;

static int wire_calls, wire_fail_at, map_released, md_released;
static int wire_dirs[4];
static uint64_t wire_sizes[4];
struct IOMemoryMap {
	uint64_t addr = 0x1000;
	IOReturn wireRange(int dir, uint64_t, uint64_t size) {
		if (wire_calls < 4) { wire_dirs[wire_calls] = dir; wire_sizes[wire_calls] = size; }
		wire_calls++;
		return wire_calls == wire_fail_at ? -1 : KERN_SUCCESS;
	}
	uint64_t getAddress() { return addr; }
	uint64_t getLength() { return 0x100000; }
	void release() { map_released++; }
};
struct IOMemoryDescriptor {
	static IOMemoryDescriptor *withAddressRanges(IOAddressRange *, unsigned, int, task_t) { return new IOMemoryDescriptor; }
	IOMemoryMap *createMappingInTask(task_t, uint64_t, int, uint64_t, uint64_t) { return new IOMemoryMap; }
	void release() { md_released++; }
};
static void *IOMallocZero(size_t n) { return calloc(1, n); }
static void *IOMalloc(size_t n) { return calloc(1, n); }
static void IOFree(void *p, size_t) { free(p); }
static int xg_vm_cacheopt(int) { return 0; }
#define xg_printf(...) ((void)0)
struct xg_vm_xmem { IOMemoryMap *map; IOMemoryDescriptor *md; };
typedef xg_vm_xmem *xg_vm_xmem_t;
static xg_vm_xmem_t xg_vm_xnew(IOMemoryDescriptor *md, IOMemoryMap *map) { return new xg_vm_xmem{map, md}; }

static xg_vm_xmem_t xg_vm_map_ranges(task_t task, const unsigned long long *pa, const unsigned long long *len,
    unsigned int n, int cache, int writable, unsigned long long *addr);

#include "t_vm_prefault.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)
static void reset(int fail_at) { wire_calls = 0; wire_fail_at = fail_at; map_released = md_released = 0; }

int
main(void)
{
	/* the 3 + 1 + 5 page layout of issue 26: three ranges, nine pages */
	const unsigned long long pa[3] = { 0x100000, 0x200000, 0x300000 };
	const unsigned long long len[3] = { 3 * PAGE_SIZE, PAGE_SIZE, 5 * PAGE_SIZE };
	unsigned long long addr = 0;
	xg_vm_xmem_t xm;

	/* kernel mapping: wired for read and write, then unwired, over all nine pages */
	reset(0);
	xm = xg_vm_map_ranges(kernel_task, pa, len, 3, 0, 1, &addr);
	CHECK(xm != nullptr);
	CHECK(wire_calls == 2);
	CHECK(wire_dirs[0] == kIODirectionInOut && wire_dirs[1] == kIODirectionNone);
	CHECK(wire_sizes[0] == 9 * PAGE_SIZE && wire_sizes[1] == 9 * PAGE_SIZE);
	CHECK(addr == 0x1000);

	/* the wire fails: no mapping comes back, map and descriptor are released, nothing is unwired */
	reset(1);
	addr = 0;
	xm = xg_vm_map_ranges(kernel_task, pa, len, 3, 0, 1, &addr);
	CHECK(xm == nullptr);
	CHECK(wire_calls == 1);
	CHECK(map_released == 1 && md_released == 1);

	/* a mapping into a process is not prefaulted (the fault happens in the process, in thread context) */
	reset(0);
	xm = xg_vm_map_ranges(&ut, pa, len, 3, 0, 1, &addr);
	CHECK(xm != nullptr);
	CHECK(wire_calls == 0);

	/* the overlay of a reserved range (pmap_qenter) is prefaulted the same way */
	xg_vm_xmem reservation;
	IOMemoryMap rm;
	rm.addr = 0x10000;
	reservation.map = &rm;
	reservation.md = nullptr;
	const unsigned long long ppa[9] = { 0x100000, 0x101000, 0x102000, 0x200000, 0x300000, 0x301000, 0x302000, 0x303000,
	    0x304000 };
	reset(0);
	xm = xg_vm_x_map_at(&reservation, (void *)0x10000, ppa, 9, 0);
	CHECK(xm != nullptr);
	CHECK(wire_calls == 2 && wire_sizes[0] == 9 * PAGE_SIZE);
	reset(1);
	xm = xg_vm_x_map_at(&reservation, (void *)0x10000, ppa, 9, 0);
	CHECK(xm == nullptr);
	CHECK(map_released == 1 && md_released == 1);
	return bad;
}
