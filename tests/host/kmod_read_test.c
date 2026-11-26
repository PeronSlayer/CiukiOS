/* fx-kmod K1: core/kmod_read.c over a fake VFS (docs/design/kernel-modules.md
 * KM9 step 4, KM16; section 6 "temporary resources", review finding 10):
 * the table and every opened handle are closed on every path, success
 * included; the buffer is freed on every refusal; the first candidate whose
 * size and SHA-256 equal the record wins (a Previous-version kernel takes
 * its own generation from the rollback set). ASan/UBSan.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/core/kmod_read.c"
#include "../../src/kernel/lib/sha256.c"

static unsigned checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { printf("FAIL kmod_read:%d %s\n", __LINE__, #x); failures++; } } while (0)

/* ---- fake VFS: two files by path, failure injection ---- */
struct fake_file { const char *path; const uint8_t *data; uint32_t size; };
static struct fake_file files[2];
static unsigned tables_open, handles_open, opens, stat_calls;
static int fail_open, fail_read_after, fail_close, fail_table;
int vfs_table_init(struct vfs *v, struct vfs_table *t, unsigned drive)
{ (void)v; (void)t; (void)drive; if (fail_table) return -FS_ENOMEM; tables_open++; return 0; }
void vfs_table_destroy(struct vfs_table *t) { (void)t; CHECK(tables_open); tables_open--; }
static const struct fake_file *find(const char *path)
{ for (unsigned i = 0; i < 2; i++) if (files[i].path && !strcmp(files[i].path, path)) return &files[i]; return 0; }
int vfs_stat(struct vfs_table *t, const char *path, struct fat_entry *e)
{
    (void)t; stat_calls++;
    const struct fake_file *f = find(path);
    if (!f) return -FS_ENOENT;
    memset(e, 0, sizeof(*e));
    e->size = f->size;
    return 0;
}
static const struct fake_file *open_file[8];
static size_t positions[8];
int vfs_open(struct vfs_table *t, const char *path, unsigned flags, enum vfs_share share, uint8_t attr)
{
    (void)t; (void)attr;
    CHECK(flags == VFS_READ && share == VFS_DENY_WRITE);
    if (fail_open) return -FS_EACCES;
    const struct fake_file *f = find(path);
    if (!f) return -FS_ENOENT;
    for (int fd = 0; fd < 8; fd++) if (!open_file[fd]) { open_file[fd] = f; positions[fd] = 0; handles_open++; opens++; return fd; }
    return -FS_EMFILE;
}
int vfs_read(struct vfs_table *t, int fd, void *buf, size_t n, size_t *done)
{
    (void)t;
    CHECK(fd >= 0 && fd < 8 && open_file[fd]);
    if (fail_read_after && positions[fd] >= (size_t)fail_read_after) return -FS_EIO;
    size_t left = open_file[fd]->size - positions[fd], step = n < left ? n : left;
    if (step > 700) step = 700;                       /* short reads, as a cluster chain gives */
    memcpy(buf, open_file[fd]->data + positions[fd], step);
    positions[fd] += step;
    *done = step;
    return 0;
}
int vfs_close(struct vfs_table *t, int fd)
{
    (void)t;
    CHECK(fd >= 0 && fd < 8 && open_file[fd]);
    open_file[fd] = 0;
    handles_open--;
    return fail_close ? -FS_EIO : 0;
}

static void reset(void) { fail_open = fail_read_after = fail_close = fail_table = 0; opens = stat_calls = 0; }
static void closed(void) { CHECK(tables_open == 0 && handles_open == 0); }

int main(void)
{
    static uint8_t current[5000], previous[5000];
    for (unsigned i = 0; i < sizeof(current); i++) { current[i] = (uint8_t)(i * 7); previous[i] = (uint8_t)(i * 7 + 1); }
    uint8_t sha_current[32], sha_previous[32];
    sha256(current, sizeof(current), sha_current);
    sha256(previous, sizeof(previous), sha_previous);
    const char *const paths[] = { "C:/CiukiOS/System/Modules/CIRRUS.CKM", "C:/System/Rollback/System/Modules/CIRRUS.CKM" };
    files[0] = (struct fake_file){ paths[0], current, sizeof(current) };
    files[1] = (struct fake_file){ paths[1], previous, sizeof(previous) };
    struct vfs vfs;
    memset(&vfs, 0, sizeof(vfs));
    uint8_t *buf; uint32_t size; enum kmod_reason why;

    /* Success: the first candidate, closed before return. */
    reset();
    CHECK(!kmod_read_candidates(&vfs, paths, 2, sizeof(current), sha_current, &buf, &size, &why));
    CHECK(why == KMOD_OK && size == sizeof(current) && !memcmp(buf, current, size) && opens == 1);
    closed();
    kpages_free_owner(buf, size, MM_MODULE);
    /* A Previous-version kernel: its record matches the rollback copy only. */
    reset();
    CHECK(!kmod_read_candidates(&vfs, paths, 2, sizeof(previous), sha_previous, &buf, &size, &why));
    CHECK(why == KMOD_OK && !memcmp(buf, previous, size) && opens == 2);
    closed();
    kpages_free_owner(buf, size, MM_MODULE);
    /* Neither copy matches: hash, nothing left open, no buffer. */
    uint8_t other[32] = {1};
    reset();
    CHECK(kmod_read_candidates(&vfs, paths, 2, sizeof(current), other, &buf, &size, &why) && why == KMOD_R_HASH && !buf);
    closed();
    /* Size mismatch (stat), open refusal, a read error midway, a failing close. */
    reset();
    CHECK(kmod_read_candidates(&vfs, paths, 2, 4096, sha_current, &buf, &size, &why) && why == KMOD_R_FILE_SIZE && !buf && !opens);
    closed();
    reset(); fail_open = 1;
    CHECK(kmod_read_candidates(&vfs, paths, 2, sizeof(current), sha_current, &buf, &size, &why) && why == KMOD_R_FILE_OPEN && !buf);
    closed();
    reset(); fail_read_after = 1400;
    CHECK(kmod_read_candidates(&vfs, paths, 2, sizeof(current), sha_current, &buf, &size, &why) && why == KMOD_R_FILE_READ && !buf && opens == 2);
    closed();
    reset(); fail_close = 1;
    CHECK(kmod_read_candidates(&vfs, paths, 2, sizeof(current), sha_current, &buf, &size, &why) && why == KMOD_R_FILE_READ && !buf);
    closed();
    /* No file at all; no volume; a table that cannot be opened. */
    const char *const missing[] = { "C:/x/NONE.CKM", 0 };
    reset();
    CHECK(kmod_read_candidates(&vfs, missing, 2, 100, sha_current, &buf, &size, &why) == -FS_ENOENT && why == KMOD_R_FILE_OPEN);
    closed();
    reset();
    CHECK(kmod_read_candidates(0, paths, 2, 100, sha_current, &buf, &size, &why) && why == KMOD_R_FILE_OPEN);
    reset(); fail_table = 1;
    CHECK(kmod_read_candidates(&vfs, paths, 2, sizeof(current), sha_current, &buf, &size, &why) && !buf);
    closed();
    CHECK(kmod_read_candidates(&vfs, paths, 2, KMOD_FILE_MAX_BYTES + 1, sha_current, &buf, &size, &why) && why == KMOD_R_FILE_SIZE);
    printf("kmod_read: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
