/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef NVMTL_WS_NAME_H
#define NVMTL_WS_NAME_H
#include <string.h>
/*
 * WindowServer gets a name without the word "Intel" for an Intel GPU. SkyLight looks for that word in the device name,
 * and when it is there, hands a full screen video layer (QuickTime) to AppleGVACore. That library asks the accelerator
 * for the name of Intel's video driver bundle (IODVDBundleName). Ours has none, and AppleGVACore releases the empty
 * answer: CFRelease(NULL) stops WindowServer, and the session with it (issue 19). Without the word the video stays in
 * the Metal pass that draws a video in a window. blackrion read this in macOS 26.7.3 and fixed it the same way in
 * hackintosh-matebook14-tahoe (pull request 74).
 */
#define NVMTL_WS_NAME "Xe Graphics"
static inline int nvmtl_ws_hides_intel(const char *program, int vendor)
{
    return vendor == 0x8086 && program && strcmp(program, "WindowServer") == 0;
}
#endif
