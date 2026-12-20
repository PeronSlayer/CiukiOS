/* fx-bc-st2: the FILES participant of System Recovery on local volumes.
 * A plain POSIX struct fm_vfs (no network shares, no shell views) for the
 * SYSTEM services that run the existing archive engine (apps/files/backup.c):
 * the registry broker's capture of every profile root and Setup's restore
 * with the account uid map. CiukiOS has no symbolic links; the host build
 * uses lstat so a link is never followed.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "../../sdk/private/namespace_walk.h"
#include "recovery_files.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#if defined(__CIUKIOS__) && !defined(__linux__)
#include <ciuki/fileinfo.h>
#endif

static int meta_of(const char *path, struct fm_meta *m)
{
    struct stat s;
#if defined(__linux__)
    if (lstat(path, &s)) return -errno;
#else
    if (stat(path, &s)) return -errno;
#endif
    memset(m, 0, sizeof(*m));
    m->type = S_ISDIR(s.st_mode) ? FM_DIR : S_ISREG(s.st_mode) ? FM_FILE : FM_OTHER;
    m->size = (uint64_t)s.st_size; m->ino = (uint64_t)s.st_ino; m->dev = (uint32_t)s.st_dev;
    m->mode = (uint32_t)s.st_mode; m->modified = (int64_t)s.st_mtime;
    return 0;
}
static int v_stat(void *c, const char *p, struct fm_meta *m) { (void)c; return meta_of(p, m); }
static int v_list(void *c, const char *path, unsigned flags, fm_emit emit, void *arg)
{
    (void)c; (void)flags;
    DIR *d = opendir(path);
    if (!d) return -errno;
    int e = 0; struct dirent *entry;
    char full[FM_PATH];
    while (!e && (entry = readdir(d))) {
        if(ciuki_walk_entry_view(entry))continue;
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        int n = snprintf(full, sizeof(full), "%s%s%s", path, path[strlen(path) - 1] == '/' ? "" : "/", entry->d_name);
        if (n < 0 || (size_t)n >= sizeof(full)) { e = -ENAMETOOLONG; break; }
        struct fm_meta m;
        e = meta_of(full, &m);
        if (!e) e = emit(entry->d_name, &m, arg);
    }
    closedir(d);
    return e;
}
static int v_mkdir(void *c, const char *p) { (void)c; return mkdir(p, 0700) ? -errno : 0; }
static int v_rename(void *c, const char *a, const char *b)
{
    (void)c;
    /* CiukiOS rename refuses an existing target. fx-sfix-r7: on every
     * build, so the host harness (tests/host/rename_noreplace.c) runs the
     * code CiukiOS runs. */
    if (unlink(b) && errno != ENOENT) return -errno;
    return rename(a, b) ? -errno : 0;
}
static int v_unlink(void *c, const char *p) { (void)c; return unlink(p) ? -errno : 0; }
static int v_rmdir(void *c, const char *p) { (void)c; return rmdir(p) ? -errno : 0; }
static int v_open(void *c, const char *p, int create)
{
    (void)c;
    int fd = open(p, create ? O_WRONLY | O_CREAT | O_EXCL : O_RDONLY, 0600);
    return fd < 0 ? -errno : fd;
}
static int v_read(void *c, int fd, void *p, unsigned n) { (void)c; ssize_t r = read(fd, p, n); return r < 0 ? -errno : (int)r; }
static int v_write(void *c, int fd, const void *p, unsigned n) { (void)c; ssize_t r = write(fd, p, n); return r < 0 ? -errno : (int)r; }
static int v_sync(void *c, int fd) { (void)c; return fsync(fd) ? -errno : 0; }
static int v_close(void *c, int fd) { (void)c; return close(fd) ? -errno : 0; }
static int v_metadata(void *c, const char *path, const struct fm_meta *m)
{
    (void)c;
#if defined(__CIUKIOS__) && !defined(__linux__)
    struct ciuki_file_info info = {.modified = m->modified};
    return ciuki_file_info_set(path, CIUKI_FILE_INFO_MODIFIED, &info) ? -errno : 0;
#else
    const struct timespec times[2] = {{.tv_nsec = UTIME_OMIT}, {.tv_sec = (time_t)m->modified}};
    return utimensat(AT_FDCWD, path, times, AT_SYMLINK_NOFOLLOW) ? -errno : 0;
#endif
}
const struct fm_vfs *sr_files_vfs(void)
{
    static const struct fm_vfs fs = {NULL, v_list, v_stat, v_mkdir, v_rename, v_unlink, v_rmdir, v_open,
                                     v_read, v_write, v_sync, v_close, v_metadata, NULL, NULL, NULL, NULL, .link_target = NULL};
    return &fs;
}

/* The capture: one archive of every profile root (prefix + root). Roots
 * that do not exist (an account never logged on) are skipped. */
int sr_profiles_archive(const char *prefix, char (*roots)[64], unsigned count, const char *spool,
                        const struct bk_callbacks *cb)
{
    if (!prefix || !roots || !count || count > 32 || !spool) return -EINVAL;
    char (*paths)[FM_PATH] = calloc(count, FM_PATH);
    const char **sources = calloc(count, sizeof(*sources));
    unsigned used = 0; int e = paths && sources ? 0 : -ENOMEM;
    for (unsigned i = 0; !e && i < count; i++) {
        int n = snprintf(paths[used], FM_PATH, "%s%s", prefix, roots[i]);
        if (n < 0 || n >= FM_PATH) { e = -ENAMETOOLONG; break; }
        struct stat st;
        if (stat(paths[used], &st)) { if (errno != ENOENT) e = -errno; continue; }
        if (!S_ISDIR(st.st_mode)) { e = -ENOTDIR; break; }
        sources[used] = paths[used]; used++;
    }
    struct bk_result result;
    if (!e && !used) e = -ENOENT;
    if (!e) e = bk_create(sr_files_vfs(), spool, sources, used, NULL, cb, &result);
    free(paths); free(sources);
    return e;
}
/* The restore: the archive into the destination root, each source profile
 * root mapped to its destination root (the account import's uid map). */
int sr_profiles_restore(const char *archive, const char *root, const char *prefix,
                        const struct sr_profile_map *map, unsigned count, const struct bk_callbacks *cb)
{
    if (!archive || !root || !prefix || count > 32 || (count && !map)) return -EINVAL;
    struct bk_map *maps = count ? calloc(count, sizeof(*maps)) : NULL;
    if (count && !maps) return -ENOMEM;
    int e = 0;
    for (unsigned i = 0; !e && i < count; i++) {
        int a = snprintf(maps[i].from, sizeof(maps[i].from), "%s%s", prefix, map[i].from);
        int b = snprintf(maps[i].to, sizeof(maps[i].to), "%s%s", prefix, map[i].to);
        if (a < 0 || b < 0 || (size_t)a >= sizeof(maps[i].from) || (size_t)b >= sizeof(maps[i].to)) e = -ENAMETOOLONG;
    }
    struct bk_result result;
    if (!e) e = bk_restore_mapped(sr_files_vfs(), archive, *root ? root : NULL, BK_ALWAYS, maps, count, cb, &result);
    free(maps);
    return e;
}
