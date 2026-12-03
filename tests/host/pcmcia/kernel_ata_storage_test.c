/* SPDX-License-Identifier: GPL-2.0-only
 * Production PC Card Stop preflight/removal over the actual storage/VFS
 * stack. Two ATA units: an open file or cwd on the second must preserve
 * both mounted drives and both published flags, with no flush or teardown. */
#define main storage_fixture_main
#include "../fs/test_storage.c"
#undef main
#include <ciuki/ata.h>
#include "../../../src/kernel/drivers/pcmcia/platform.h"

static unsigned channel_removes, irq_detaches, contexts_freed;
static void free_context(void *p, size_t bytes) { CHECK(p && bytes); contexts_freed++; free(p); }
#define kpages_free free_context
void ata_hotplug_remove(struct ata_channel *c, bool surprise)
{ CHECK(!surprise); channel_removes++; c->hotplug_free = true; }
void pcp_irq_detach(unsigned irq, void *cookie)
{ CHECK(irq == 5 && cookie); irq_detaches++; }
#include "kernel_ata_stop.inc"

int main(int argc, char **argv)
{
    CHECK(argc == 4);
    for (unsigned i = 0; i < 3; i++) OK(fake_open(&media[i], argv[i + 1]));
    struct storage *s = start();
    struct ata_channel *c = calloc(1, sizeof(*c)); CHECK(c);
    struct pck_ata *a = calloc(1, sizeof(*a)); CHECK(a);
    a->c = c; a->irq = 5; a->member = true; c->port_ctx = a;
    for (unsigned u = 0; u < 2; u++) {
        c->devices[u].block = media[u + 1].dev;
        OK(storage_add_removable(s, &c->devices[u].block));
        CHECK(storage_activate_removable(s, &c->devices[u].block) == 1);
        a->published[u] = true;
    }
    CHECK(s->vfs.volumes[4] && s->vfs.volumes[5]);
    int h = vfs_open(&table, "F:/SHORT.BIN", VFS_READ | VFS_WRITE, VFS_DENY_NONE, 0); CHECK(h >= 0);
    size_t n; OK(vfs_write(&table, h, "dirty CF data", 13, &n)); CHECK(n == 13);
    unsigned writes = media[1].writes + media[2].writes;
    unsigned flushes = media[1].flush_calls + media[2].flush_calls;
    void *channels[] = { a };
    CHECK(pcp_ata_prepare_stop(channels, 1) == -FS_EBUSY);
    CHECK(a->published[0] && a->published[1] && s->vfs.volumes[4] && s->vfs.volumes[5]);
    CHECK(s->volumes[4].fat.mounted && s->volumes[5].fat.mounted);
    CHECK(media[1].writes + media[2].writes == writes && media[1].flush_calls + media[2].flush_calls == flushes);
    CHECK(!channel_removes && !irq_detaches && !contexts_freed && !c->devices[1].block.quarantined);
    /* Defense at the teardown boundary too: refusal cannot free a channel. */
    pcp_ata_remove(a, false);
    CHECK(!channel_removes && !irq_detaches && !contexts_freed && a->published[1]);
    OK(vfs_write(&table, h, "still usable", 12, &n)); CHECK(n == 12);
    OK(vfs_close(&table, h));
    OK(vfs_chdir(&table, "F:/Fixture dir"));
    CHECK(pcp_ata_prepare_stop(channels, 1) == -FS_EBUSY);
    CHECK(a->published[0] && a->published[1] && s->vfs.volumes[4] && s->vfs.volumes[5]);
    OK(vfs_chdir(&table, "F:/")); OK(vfs_chdir(&table, "C:/"));
    OK(pcp_ata_prepare_stop(channels, 1));
    CHECK(!a->published[0] && !a->published[1] && !s->vfs.volumes[4] && !s->vfs.volumes[5]);
    CHECK(!channel_removes && media[2].flush_calls > flushes);
    pcp_ata_remove(a, false);
    CHECK(channel_removes == 1 && irq_detaches == 1 && contexts_freed == 1);
    free(c); stop(s, true);
    for (unsigned i = 0; i < 3; i++) fake_close(&media[i]);
    CHECK(!blk_request_pool_host_cleanup());
    puts("PASS PC Card ATA storage: open file and cwd refuse Stop, both units stay mounted/published, I/O continues, retry flushes/detaches before channel teardown");
    return 0;
}
