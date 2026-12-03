/* SPDX-License-Identifier: MIT
 * Toolkit/printing replays have no native process service. Dedicated driver
 * fixtures provide their own spawn implementation; local printers must never
 * try to start the PostScript renderer.
 */
#include "replay_base.h"
#include "../../../sdk/sysroot-overlay/include/ciuki/spawn.h"
#include <assert.h>
#include <errno.h>

__attribute__((weak)) ciuki_pid_t ciuki_spawn_cwd(const char *path,
    char *const argv[], char *const env[], const struct ciuki_spawn_fd *mapping,
    uint32_t count, uint32_t flags, const char *cwd)
{
    (void)path; (void)argv; (void)env; (void)mapping;
    (void)count; (void)flags; (void)cwd;
    assert(!"unexpected renderer spawn in isolated printing replay");
    errno = ENOSYS;
    return -1;
}
