/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef NVMTL_COMMIT_WAIT_H
#define NVMTL_COMMIT_WAIT_H
/*
 * Whether -[NVMTLCommandBuffer commit] waits for the GPU work of the command buffer before it returns.
 *
 * live_mask: the xe-live debug bits that wait by encoder kind (1, 2, 4, 8; 16 and 32 pick the process); live_raw: the
 * unmasked word (bit 64 turns the app wait off); kinds: the encoder kinds of the buffer (4 is render); surf: it wrote
 * an IOSurface; app_wait: the app wait is on for this process; event_wait: the buffer encodes a wait for an event.
 *
 * A buffer that waits for an event may be waiting for a signal that a later commit makes. The app wait would then
 * hold the thread that has to make that commit, so it is not done for such a buffer. The debug bits wait regardless.
 */
static inline int nvmtl_commit_waits(unsigned live_mask, unsigned live_raw, unsigned kinds, int surf, int app_wait,
                                     int event_wait)
{
    if (live_mask && ((live_mask & 8) || (kinds & live_mask)))
        return 1;
    return app_wait && !(live_raw & 64) && !event_wait && (surf || (kinds & 4));
}
#endif
