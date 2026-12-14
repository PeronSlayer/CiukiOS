/* fx-l10n control lane: Disk Management overview and New Partition page in
 * the session language, with the layout_audit.h text-fit audit (fixed disk
 * as in tests/host/desktop/diskmgmt_test.c). usage: diskmgmt_l10n [out-folder]
 * Host review harness; never guest evidence. SPDX-License-Identifier: MIT */
#include "../desktop/present_stub.h"
#include "../../../apps/systools/diskmgmt.h"
#include "layout_audit.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct dm_snapshot snapshot;
static int pending, release_job;
static int begin(void *ctx, const struct dm_request *q) { (void)ctx; (void)q; pending = 1; release_job = 0; return 0; }
static int job_poll(void *ctx, struct dm_snapshot *s, int *e, char *l, int *r)
{ (void)ctx; if (!pending || !release_job) return 0; *s = snapshot; *e = 0; *l = 0; *r = 0; pending = 0; return 1; }
static void settle(struct dm_app *a) { release_job = 1; dmv_poll(a); assert(!a->busy); }
static unsigned frame(struct dm_app *a, const char *folder, const char *name)
{
    a->ui->dirty = 1; du_render(a->ui);
    la_save(folder, name, a->ui->canvas.pixels, DM_WIDTH, DM_HEIGHT);
    return la_audit(a->ui, name, DM_WIDTH);
}
int main(int argc, char **argv)
{
    const char *folder = argc > 1 ? argv[1] : NULL;
    struct dm_app *a = calloc(1, sizeof(*a)); struct du_ui *u = calloc(1, sizeof(*u)); uint32_t *pixels = calloc(DM_WIDTH * DM_HEIGHT, 4);
    assert(a && u && pixels);
    snapshot.disk[0].present = 1; snapshot.disk[0].id.sectors = 8388608; strcpy(snapshot.disk[0].id.model, "IBM Travelstar");
    snapshot.count = 3;
    snapshot.region[0] = (struct dm_region){.disk = 0, .number = 1, .start = 2048, .sectors = 1048576, .system = 1, .active = 1, .mounted = 1,
                                            .letter = 'C', .filesystem = 32, .available = 123 * 1048576u, .space_known = 1};
    strcpy(snapshot.region[0].label, "CIUKIOS");
    snapshot.region[1] = (struct dm_region){.disk = 0, .number = 2, .start = 1050624, .sectors = 2097152, .filesystem = 32};
    strcpy(snapshot.region[1].label, "GAMES");
    snapshot.region[2] = (struct dm_region){.disk = 0, .start = 3147776, .sectors = 5240832, .free = 1};
    du_init(u, pixels, DM_WIDTH, DM_HEIGHT);
    struct dm_host host = {.administrator = 1, .begin = begin, .poll = job_poll};
    dmv_init(a, u, &host); settle(a);
    unsigned issues = frame(a, folder, "diskmgmt-overview");
    a->selected = 2; dmv_event(u, &(struct du_event){.type = DU_EV_ACTIVATE, .id = DMV_NEW}, a);
    issues += frame(a, folder, "diskmgmt-new");
    printf("FRAMES 2 ISSUES %u\n", issues);
    free(pixels); free(u); free(a);
    return 0;
}
