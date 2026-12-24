/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * xg_pci_scan makes a list of the PCI functions i915 needs and gives them to newbus in bus order. When an allocation
 * fails it must say so and forget what it found: it used to answer 0 with a device that newbus had never seen.
 */
// extract: shim/src/xnu/xg_pci.cpp xg_pci_lookup xg_pci_key xg_pci_scan
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

struct OSObject { virtual ~OSObject() {} };
struct IOPCIDevice : OSObject {
	int bus, dev, fn, refs = 1;
	IOPCIDevice(int b, int d, int f) : bus(b), dev(d), fn(f) {}
	int getBusNumber() { return bus; }
	int getDeviceNumber() { return dev; }
	int getFunctionNumber() { return fn; }
	void retain() { refs++; }
	void release() { refs--; }
};
#define OSDynamicCast(t, o) dynamic_cast<t *>(o)

#define NDEV 70	/* more than the 64 the array starts with */
static IOPCIDevice *devs[NDEV];
struct OSDictionary { void release() {} };
struct OSIterator {
	int i = 0;
	OSObject *getNextObject() { return i < NDEV ? devs[i++] : nullptr; }
	void release() { i = 0; }
};
static OSDictionary dict;
static OSIterator iter;
struct IOService {
	static OSDictionary *serviceMatching(const char *) { return &dict; }
	static OSIterator *getMatchingServices(OSDictionary *) { return &iter; }
};

static int allocs, fail_at;
static long bytes;
static void *
IOMallocZero(size_t n)
{
	if (++allocs == fail_at)
		return nullptr;
	bytes += (long)n;
	return calloc(1, n);
}
static void IOFree(void *p, size_t n) { bytes -= (long)n; free(p); }

struct xg_pci_xnu { IOPCIDevice *pci; xg_pci_xnu *next; };
static xg_pci_xnu *gXgPciDevs;
static bool gXgPciScanned;
static bool xg_pci_wanted(IOPCIDevice *) { return true; }
static int added, last_key, order_bad;
static unsigned int xg_pci_key(IOPCIDevice *pci);
static int
xg_pci_bus_add(xg_pci_xnu *h)
{
	int k = (int)xg_pci_key(h->pci);

	if (k < last_key)
		order_bad = 1;
	last_key = k;
	added++;
	return 0;
}

#include "t_pci_scan.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d, fail_at %d)\n", #c, __LINE__, fail_at); bad = 1; } } while (0)

int
main(void)
{
	int nalloc = 0;

	for (int i = 0; i < NDEV; i++)
		devs[i] = new IOPCIDevice((i * 7) % 5, (i * 11) % 32, i % 8);
	/* every allocation fails once, then the same scan runs again and has to find everything */
	for (fail_at = 1; fail_at == 1 || fail_at <= nalloc; fail_at++) {
		int at = fail_at;

		allocs = added = 0;
		CHECK(xg_pci_scan() == ENOMEM);
		CHECK(!gXgPciScanned && gXgPciDevs == nullptr && added == 0 && bytes == 0);
		for (auto *d : devs)
			CHECK(d->refs == 1);
		if (bad)
			return 1;
		fail_at = 0;
		allocs = 0;
		last_key = -1;
		CHECK(xg_pci_scan() == 0);
		nalloc = allocs;
		CHECK(gXgPciScanned && added == NDEV && !order_bad);
		for (auto *d : devs)
			CHECK(d->refs == 2 && xg_pci_lookup(d) != nullptr);
		CHECK(xg_pci_scan() == 0 && added == NDEV);
		while (gXgPciDevs != nullptr) {
			xg_pci_xnu *h = gXgPciDevs;

			gXgPciDevs = h->next;
			h->pci->release();
			IOFree(h, sizeof(*h));
		}
		CHECK(bytes == 0);
		gXgPciScanned = false;
		fail_at = at;
	}
	CHECK(nalloc == NDEV + 2);
	return bad;
}
