/* fx-sshdisk: the native services behind the disk commands: Disk
 * Management's worker model (diskmgmt_model.c), the ScanDisk system call,
 * /dev/media (defragmenter, space, label serial) and the caller's group.
 * SPDX-License-Identifier: MIT */
#include "diskcmds.h"
#include <ciuki/security.h>
#include <ciuki/media.h>
#include <ciuki/recovery.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

static int media(uint32_t op, void *record, unsigned bytes)
{
    int fd = open("/dev/media", O_RDWR | O_CLOEXEC);
    if (fd < 0) fd = open("/dev/media", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    int e = ciuki_devctl(fd, op, record, bytes) ? -errno : 0;
    close(fd); return e;
}
/* Disk Management's own test (diskmgmt_main.c administrator()). */
static int administrator(void)
{
    struct ciuki_credential c; memset(&c, 0, sizeof(c));
    if (ciuki_security_self(&c)) return 0;
    for (unsigned i = 0; i < c.group_count && i < 8; i++) if (c.groups[i] == CIUKI_GID_ADMINISTRATORS) return 1;
    return c.uid == CIUKI_UID_SYSTEM && !c.session_id;
}
static int region_space(char letter, uint64_t *bytes)
{
    struct ciuki_media_space s = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(s), .drive = (unsigned)(letter - 'A')};
    int e = media(MEDIA_GET_SPACE, &s, sizeof(s));
    if (!e && (s.flags & CIUKI_MEDIA_SPACE_COUNTING)) e = -EAGAIN;
    if (!e) *bytes = (uint64_t)s.free_clusters * s.cluster_bytes;
    return e;
}
static int collect(struct dm_snapshot *s) { return dm_collect(s, region_space); }
static int execute(const struct dm_request *q, char *letter, int *restart) { return dm_execute(q, administrator(), letter, restart); }
static int resize(const struct dm_request *q, struct dm_resize_answer *a, int *restart) { return dm_execute_resize(q, administrator(), a, restart); }
static int scandisk(unsigned drive, uint32_t flags, struct ciuki_scandisk *r)
{ return ciuki_scandisk(drive, flags, r) ? -errno : 0; }
static int defrag(int step, struct ciuki_media_defrag *r)
{ return media(step ? MEDIA_DEFRAG_STEP : MEDIA_DEFRAG_ANALYZE, r, sizeof(*r)); }
static int generation(unsigned drive, uint32_t *out)
{
    struct ciuki_media_state st = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(st)};
    int e = drive < 26 ? media(MEDIA_GET_STATE, &st, sizeof(st)) : -EINVAL;
    if (!e) *out = st.generation[drive];
    return e;
}
static int space(unsigned drive, uint64_t *total, uint64_t *free_bytes, uint32_t *cluster_bytes, int *counting)
{
    struct ciuki_media_space s = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(s), .drive = drive};
    int e = media(MEDIA_GET_SPACE, &s, sizeof(s)); if (e) return e;
    *total = (uint64_t)s.cluster_bytes * s.total_clusters; *free_bytes = (uint64_t)s.cluster_bytes * s.free_clusters;
    *cluster_bytes = s.cluster_bytes; *counting = !!(s.flags & CIUKI_MEDIA_SPACE_COUNTING);
    return 0;
}
static int serial(unsigned drive, uint32_t *out)
{
    struct ciuki_media_label r = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(r), .drive = drive};
    int e = media(MEDIA_GET_LABEL, &r, sizeof(r));
    if (!e) *out = r.serial;
    return e;
}
static int image(uint32_t op,struct ciuki_media_image *r)
{
    if (op==MEDIA_SAFE_REMOVE) {
        struct ciuki_media_remove remove={CIUKI_MEDIA_VERSION,sizeof(remove),r->drive,r->generation};
        return media(op,&remove,sizeof(remove));
    }
    return media(op,r,sizeof(*r));
}
const struct term_disk_ops term_disk_native_ops = {
    .collect = collect, .execute = execute, .resize = resize, .resize_status = pt_resize_status,
    .administrator = -1, .is_administrator = administrator, .scandisk = scandisk, .defrag = defrag,
    .generation = generation, .space = space, .serial = serial,
    .image = image,
};
