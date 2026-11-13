/* Runs once before files bootstrap/logon, with a kernel-owned VFS table.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "shell_links.h"
#include "vfs.h"
#include <ciuki/boot_info.h>
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#include <ciuki/task.h>
extern struct ciuki_boot_info g_boot;
void shell_links_boot_service(void)
{
    struct storage *s = storage_get();
    if (!s || !s->ready || s->stopped || s->setup_mode || (g_boot.flags & CBI_F_TEST_REQUEST) ||
        (g_boot.flags & (CBI_F_SAFE_MODE | CBI_F_SAFE_STORAGE)) == CBI_F_SAFE_MODE) return;
    bool writable = false;
    for (unsigned waited = 0; waited < 60000; waited += 100) {
        if (s->volumes[2].error || s->writer_error) break;
        if (s->volumes[2].present && !s->volumes[2].fat.readonly) { writable = true; break; }
        task_sleep_ms(100);
    }
    if (!writable) { klog("[shell-links] deferred: system volume is read-only"); return; }
    struct vfs_table *t = fs_contig_alloc(sizeof(*t));
    if (!t) { klog("[shell-links] deferred: no memory for kernel table"); return; }
    int e = vfs_table_init(&s->vfs, t, 2);
    if (!e) { e = shell_links_install(t); vfs_table_destroy(t); }
    fs_contig_free(t, sizeof(*t));
    klog("[shell-links] boot reconciliation result=%d", e);
}
