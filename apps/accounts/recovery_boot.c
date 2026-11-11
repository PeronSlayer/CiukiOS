/* SPDX-License-Identifier: GPL-2.0-only
 * fx-bc-st2: the part of System Recovery the first normal start finishes.
 * Setup restored the installation offline but cannot reach the kernel OWNER
 * of a system it does not run, so it left the verified ACCOUNT, OWNER and
 * FILES streams in /System/Recovery with a sealed PENDING marker (as ScanReg
 * leaves a registry restore for the next start). The account service runs
 * this when it opens, before it admits any logon (the logon gate refuses a
 * logon while PENDING exists):
 *   1. every stream is checked against the marker's manifest;
 *   2. the ACCOUNT/OWNER import commits through the batch transaction
 *      (acct_recovery_plan: destination G/uid watermarks, live credentials
 *      kept, retired uids remapped); the planned G and uid map are durable in
 *      UIDMAP first, so a restart never imports twice;
 *   3. the profile files are restored with the uid map;
 *   4. the streams, UIDMAP and finally PENDING are removed.
 * A transient failure stays pending (logon closed, retried at the next
 * start); damaged streams are abandoned before anything is committed, so the
 * installation keeps its accounts. Nothing is ever half-applied. */
#include "accounts.h"
#include "wire.h"
#include "../sysrecovery/recovery_set.h"
#include "../sysrecovery/recovery_files.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAP_MAGIC "CIUKIUMP"
static int path_of(char *out, size_t cap, const char *root, const char *rel)
{
    int n = snprintf(out, cap, "%s%s", root, rel);
    return n < 0 || (size_t)n >= cap ? -ENAMETOOLONG : 0;
}
static int read_small(const char *path, uint8_t *out, size_t cap, size_t *n)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -errno;
    size_t used = 0; int e = 0;
    for (;;) {
        if (used == cap) { uint8_t extra; ssize_t k = read(fd, &extra, 1); if (k) e = k < 0 ? -errno : -EFBIG; break; }
        ssize_t k = read(fd, out + used, cap - used);
        if (k < 0) { e = -errno; break; }
        if (!k) break;
        used += (size_t)k;
    }
    close(fd);
    *n = used;
    return e;
}
static int write_durable(const char *path, const void *p, size_t n)
{
    char temp[SR_PATH];
    if (snprintf(temp, sizeof(temp), "%s.new", path) >= (int)sizeof(temp)) return -ENAMETOOLONG;
    int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -errno;
    int e = write(fd, p, n) == (ssize_t)n ? 0 : -EIO;
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    unlink(path);                      /* CiukiOS rename never replaces */
    if (!e && rename(temp, path)) e = -errno;
    if (e) unlink(temp);
    return e;
}
/* UIDMAP: magic, version, count, G, then count x {source uid, uid, root[64]}, SHA-256. */
static int map_write(const char *path, uint64_t g, const struct acct_recovery_map *map, unsigned count)
{
    uint8_t b[24 + ACCT_MAX * 72 + 32]; size_t n = 24 + (size_t)count * 72;
    memset(b, 0, sizeof(b)); memcpy(b, MAP_MAGIC, 8); w32(b + 8, 1); w32(b + 12, count); w64(b + 16, g);
    for (unsigned i = 0; i < count; i++) {
        uint8_t *r = b + 24 + 72 * i; w32(r, map[i].source_uid); w32(r + 4, map[i].uid); memcpy(r + 8, map[i].root, 64);
    }
    sha256(b, n, b + n);
    return write_durable(path, b, n + 32);
}
static int map_read(const char *path, uint64_t *g, struct acct_recovery_map *map, unsigned *count)
{
    uint8_t b[24 + ACCT_MAX * 72 + 32]; size_t n = 0;
    int e = read_small(path, b, sizeof(b), &n);
    if (e) return e;
    if (n < 56 || memcmp(b, MAP_MAGIC, 8) || a32(b + 8) != 1 || a32(b + 12) > ACCT_MAX || n != 24 + 72u * a32(b + 12) + 32)
        return -EILSEQ;
    uint8_t sum[32]; sha256(b, n - 32, sum);
    if (!acct_equal_secret(sum, b + n - 32, 32)) return -EILSEQ;
    *count = a32(b + 12); *g = a64(b + 16);
    for (unsigned i = 0; i < *count; i++) {
        const uint8_t *r = b + 24 + 72 * i;
        map[i].source_uid = a32(r); map[i].uid = a32(r + 4); memcpy(map[i].root, r + 8, 64); map[i].root[63] = 0;
    }
    return 0;
}
static void wipe_remove(const char *path)
{
    int fd = open(path, O_WRONLY);
    if (fd >= 0) {
        struct stat st; uint8_t zero[512]; memset(zero, 0, sizeof(zero));
        if (!fstat(fd, &st)) for (off_t at = 0; at < st.st_size; at += (off_t)sizeof(zero))
            if (write(fd, zero, st.st_size - at < (off_t)sizeof(zero) ? (size_t)(st.st_size - at) : sizeof(zero)) < 0) break;
        fsync(fd); close(fd);
    }
    unlink(path);
}

int acct_recovery_boot(struct acct_service *s, const char *root, struct acct_recovery_report *report)
{
    if (!s || !root || !report) return -EINVAL;
    memset(report, 0, sizeof(*report));
    struct sr_manifest m;
    int pending = sr_boot_pending_read(root, &m);
    if (pending <= 0) return pending;
    report->pending = 1; report->transaction = m.identity.transaction;
    if (!s->available || s->faulted) return -EAGAIN;
    char account_path[SR_PATH], owner_path[SR_PATH], files_path[SR_PATH], map_path[SR_PATH];
    int e = path_of(account_path, sizeof(account_path), root, "/System/Recovery/" SR_ACCOUNT_STREAM);
    if (!e) e = path_of(owner_path, sizeof(owner_path), root, "/System/Recovery/" SR_OWNER_STREAM);
    if (!e) e = path_of(files_path, sizeof(files_path), root, "/System/Recovery/" SR_FILES_STREAM);
    if (!e) e = path_of(map_path, sizeof(map_path), root, SR_UID_MAP);
    if (e) return e;
    struct acct_kernel *k = &s->store.kernel;
    struct frame { uint8_t account[ACCT_FILE_MAX], owner[ACCT_RECOVERY_OWNER_MAX];
                   struct acct_db next; struct acct_recovery_map map[ACCT_MAX];
                   struct acct_recovery_owner source; struct sr_profile_map moves[ACCT_MAX]; } *f;
    f = acct_frame_alloc(k, sizeof(*f));
    if (!f) return -ENOMEM;
    size_t account_bytes = 0, owner_bytes = 0; unsigned count = 0; uint64_t g = 0;
    struct stat st;
    int files = !stat(files_path, &st);
    e = sr_stream_check(account_path, &m.stream[SR_ACCOUNTS]);
    if (!e) e = sr_stream_check(owner_path, &m.stream[SR_OWNERS]);
    if (!e && files) e = sr_stream_check(files_path, &m.stream[SR_FILES]);
    if (!e) e = read_small(account_path, f->account, sizeof(f->account), &account_bytes);
    if (!e) e = read_small(owner_path, f->owner, sizeof(f->owner), &owner_bytes);
    if (!e) e = acct_recovery_owner_decode(f->owner, owner_bytes, &f->source);
    if (!e && (f->source.account_generation != m.identity.account_generation ||
               f->source.owner_generation != m.identity.owner_generation)) e = -EILSEQ;
    /* An import already committed before a restart is not repeated. */
    int done = 0;
    if (!e) {
        int r = map_read(map_path, &g, f->map, &count);
        if (!r && s->db.generation == g) done = 1;
        else if (r && r != -ENOENT) e = r;
    }
    if (!e && !done) {
        e = acct_recovery_plan(&s->store, &s->db, f->account, account_bytes, &f->next, f->map, &count);
        if (!e) e = map_write(map_path, f->next.generation, f->map, count);
        if (!e) e = acct_store_commit(&s->store, &s->db, &f->next, NULL, 0);
        if (!e) s->db = f->next;
    }
    /* Profile files: every source root to the root its account now has. */
    unsigned moves = 0;
    for (unsigned i = 0; !e && i < count; i++)
        for (unsigned j = 0; j < f->source.count; j++)
            if (f->source.uid[j] == f->map[i].source_uid && strcmp(f->source.root[j], f->map[i].root)) {
                snprintf(f->moves[moves].from, 64, "%s", f->source.root[j]);
                snprintf(f->moves[moves].to, 64, "%s", f->map[i].root);
                moves++;
            }
    if (!e && files) e = sr_profiles_restore(files_path, "", root, f->moves, moves, NULL);
    if (!e) {
        if (files) wipe_remove(files_path);
        wipe_remove(account_path); wipe_remove(owner_path); unlink(map_path);
        e = sr_boot_pending_clear(root);
    } else if (e == -EILSEQ && !done && s->db.generation != f->next.generation) {
        /* A damaged or mismatched stream can never be imported: retrying at
         * every start would keep logon closed for good. Nothing of the import
         * was committed, so the installation keeps its accounts; the recovery
         * is abandoned and reported (Windows 98 ScanReg likewise drops a
         * damaged backup instead of looping). */
        if (files) wipe_remove(files_path);
        wipe_remove(account_path); wipe_remove(owner_path); unlink(map_path);
        if (!sr_boot_pending_clear(root)) report->abandoned = 1;
    }
    report->imported = count; report->moved = moves; report->generation = s->db.generation; report->files = files;
    acct_frame_free(k, f, sizeof(*f));
    return e ? e : 1;
}
