/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * xg_env_has must match a whole space separated token of debug.xegfx_env, like xg_env_lookup does:
 * "xegfx.nvram_trace=1" is not in "xegfx.nvram_trace=10" nor in "myxegfx.nvram_trace=1".
 */
// extract: shim/src/xnu/xg_kext.cpp xg_env_has
#include <cstdio>
#include <cstring>

static char xg_env[256];

#include "t_env_has.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); bad = 1; } } while (0)

static bool
has(const char *env, const char *kv)
{
	strcpy(xg_env, env);
	return xg_env_has(kv);
}

int
main(void)
{
	const char *k = "xegfx.nvram_trace=1";

	CHECK(has("xegfx.nvram_trace=1", k));
	CHECK(has("a=1 xegfx.nvram_trace=1", k));
	CHECK(has("xegfx.nvram_trace=1 b=2", k));
	CHECK(has("a=1  xegfx.nvram_trace=1   b=2", k));
	CHECK(!has("xegfx.nvram_trace=10", k));
	CHECK(!has("xegfx.nvram_trace=1x b=2", k));
	CHECK(!has("myxegfx.nvram_trace=1", k));
	CHECK(!has("a=1 myxegfx.nvram_trace=1", k));
	CHECK(!has("xegfx.nvram_trace=0", k));
	CHECK(!has("", k));
	CHECK(has("compat.linuxkpi.i915_enable_guc=3 xegfx.irqoff_check=0", "xegfx.irqoff_check=0"));
	return bad;
}
