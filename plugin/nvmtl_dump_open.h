/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef NVMTL_DUMP_OPEN_H
#define NVMTL_DUMP_OPEN_H
#include <fcntl.h>
#include <unistd.h>
/*
 * Opens a debug dump file under /tmp for writing. The names are predictable (pid and a counter) and /tmp is shared,
 * so a link left at that name by another user must not be followed: whatever is there is removed (a link goes, not
 * its target), and the file is made new, without following a link that appears in between. -1 when that fails.
 */
static inline int nvmtl_dump_open(const char *path)
{
    (void)unlink(path);
    return open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
}
#endif
