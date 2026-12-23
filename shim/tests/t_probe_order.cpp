/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * xg_probe must allocate its OSDictionary before it looks up and retains the PCI devices. If the allocation came
 * after and failed, the early "return -12" would leave the retained devices unreleased. This is a static check of the
 * order in the source text (the function needs the IOKit headers and cannot be built on the host). XG_PROBE_SRC may name
 * another copy of xg_kext.cpp, and run.sh sets XG_ROOT.
 */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

/* 1: the allocation comes before every device lookup and the failure path returns before them; 0: wrong order; -1: no xg_probe */
static int
probe_order_ok(const std::string &s)
{
	size_t f = s.find("xg_probe(void)\n{");
	if (f == std::string::npos)
		return -1;
	size_t end = s.find("\n}\n", f);
	std::string body = s.substr(f, end == std::string::npos ? std::string::npos : end - f);
	size_t alloc = body.find("withCapacity");
	size_t ret = body.find("return -12");
	size_t igpu = body.find("xg_find_igpu(");
	size_t pci = body.find("xg_find_pci(");
	if (alloc == std::string::npos || ret == std::string::npos || igpu == std::string::npos || pci == std::string::npos)
		return 0;
	return alloc < ret && ret < igpu && ret < pci;
}

int
main(void)
{
	/* a good order and the order that leaked, as small samples */
	const char *good = "int\nxg_probe(void)\n{\n\tOSDictionary *d = OSDictionary::withCapacity(32);\n\tif (!d)\n\t\treturn -12;\n"
	    "\tIOPCIDevice *gpu = xg_find_igpu(), *smb = xg_find_pci(0x8086, 0x0c, 0x05);\n\treturn 1;\n}\n";
	const char *late = "int\nxg_probe(void)\n{\n\tIOPCIDevice *gpu = xg_find_igpu(), *smb = xg_find_pci(0x8086, 0x0c, 0x05);\n"
	    "\tOSDictionary *d = OSDictionary::withCapacity(32);\n\tif (!d)\n\t\treturn -12;\n\treturn 1;\n}\n";
	CHECK(probe_order_ok(good) == 1);
	CHECK(probe_order_ok(late) == 0);
	CHECK(probe_order_ok("nothing here") == -1);

	/* the real source: run.sh sets XG_ROOT to the repository folder */
	std::string path;
	const char *over = getenv("XG_PROBE_SRC");
	if (over && *over) {
		path = over;
	} else {
		const char *root = getenv("XG_ROOT");
		path = std::string(root ? root : ".") + "/shim/src/xnu/xg_kext.cpp";
	}
	FILE *fp = fopen(path.c_str(), "rb");
	CHECK(fp != NULL);
	if (fp) {
		std::string s;
		char buf[4096];
		size_t n;
		while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) s.append(buf, n);
		fclose(fp);
		std::string lf;
		for (char c : s) if (c != '\r') lf += c;
		CHECK(probe_order_ok(lf) == 1);
	}
	return bad;
}
