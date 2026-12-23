/* <wtl> project: xegfx | author: watchthelight </wtl> */
/* Host test for plugin/nvmtl_ws_name.h */
#include <stdio.h>
#include <string.h>
#include "nvmtl_ws_name.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
    CHECK(nvmtl_ws_hides_intel("WindowServer", 0x8086));
    CHECK(!nvmtl_ws_hides_intel("QuickTime Player", 0x8086));       /* apps see the real name */
    CHECK(!nvmtl_ws_hides_intel("WindowServerHelper", 0x8086));
    CHECK(!nvmtl_ws_hides_intel("", 0x8086));
    CHECK(!nvmtl_ws_hides_intel(NULL, 0x8086));
    CHECK(!nvmtl_ws_hides_intel("WindowServer", 0x10de));           /* NVIDIA and AMD names stay as they are */
    CHECK(!nvmtl_ws_hides_intel("WindowServer", 0x1002));
    CHECK(!nvmtl_ws_hides_intel("WindowServer", 0));                /* Vulkan did not come up */
    CHECK(strlen(NVMTL_WS_NAME) > 0);
    CHECK(strstr(NVMTL_WS_NAME, "Intel") == NULL);                  /* the word SkyLight looks for */
    printf(fails ? "ws_name_test: %d failures\n" : "ws_name_test: ok\n", fails);
    return fails != 0;
}
