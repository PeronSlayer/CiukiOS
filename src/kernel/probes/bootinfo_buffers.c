/* Post-map workspace for the negative boot-record probes. The actual loader
 * handoff and early validation remain in their existing storage.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/boot_buffers.h>
#include <ciuki/kpages.h>
static struct ciuki_boot_info *backing;
int bootinfo_probe_buffers_reserve(void)
{
    if (!backing) backing=kpages_alloc(sizeof(*backing));
    return backing ? 0 : -ENOMEM;
}
struct ciuki_boot_info *bootinfo_probe_buffer(void) { return backing; }
