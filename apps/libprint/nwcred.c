/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 21: see nwcred.h. */
#include "nwcred.h"
#include "userqueue.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define PWL_MAGIC 0x57504e43u        /* "CNPW" */
#define WANT_MAGIC 0x54574e43u       /* "CNWT" */
#define PATH_MAX_CP 256
struct pwl_file { uint32_t magic, count; struct cp_nwcred entry[CP_NWCRED_MAX]; };
struct want_file { uint32_t magic, count; struct cp_nwwant entry[CP_NWWANT_MAX]; };

const char *cp_nwcred_dir(char *out, size_t cap)
{
    char spool[PATH_MAX_CP];
    if (!out || !cp_user_queue(getenv("USERPROFILE"), spool, sizeof(spool))) return NULL;
    size_t n = strlen(spool);
    if (n < 6 || strcmp(spool + n - 5, "Spool")) return NULL;
    spool[n - 5] = 0;
    return snprintf(out, cap, "%sSecurity", spool) < (int)cap ? out : NULL;
}
static void wipe(void *p, size_t n) { volatile uint8_t *v = p; while (n--) *v++ = 0; }
static int name_ok(const char *s)
{
    size_t n = s ? strnlen(s, CP_NWCRED_NAME) : 0;
    if (!n || n >= CP_NWCRED_NAME) return 0;
    for (size_t i = 0; i < n; i++) { unsigned c = (unsigned char)s[i]; if (c < 33 || c >= 127 || c == '\\' || c == '/' || c == '*' || c == '?') return 0; }
    return 1;
}
static void upper(char *dst, const char *src)
{ size_t i = 0; for (; src[i]; i++) dst[i] = src[i] >= 'a' && src[i] <= 'z' ? (char)(src[i] - 32) : src[i]; dst[i] = 0; }
static int path_of(const char *dir, const char *leaf, char *out, size_t cap)
{
    if (!dir || *dir != '/') return -EINVAL;
    int n = snprintf(out, cap, "%s/%s", dir, leaf);
    return n < 0 || (size_t)n >= cap ? -ENAMETOOLONG : 0;
}
static int read_file(const char *path, void *buf, size_t size)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return errno == ENOENT ? -ENOENT : -errno;
    size_t at = 0; int e = 0;
    while (at < size) { ssize_t k = read(fd, (uint8_t *)buf + at, size - at); if (k < 0 && errno == EINTR) continue; if (k <= 0) { e = k < 0 ? -errno : -EIO; break; } at += (size_t)k; }
    char extra; if (!e && read(fd, &extra, 1) != 0) e = -EIO;       /* trailing bytes: not our file */
    close(fd);
    return e;
}
static int write_file(const char *dir, const char *leaf, const void *buf, size_t size)
{
    char path[PATH_MAX_CP + 16], tmp[PATH_MAX_CP + 24];
    int e = path_of(dir, leaf, path, sizeof(path)); if (e) return e;
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) return -ENAMETOOLONG;
    if (mkdir(dir, 0700) && errno != EEXIST) return -errno;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -errno;
    size_t at = 0;
    while (at < size) { ssize_t k = write(fd, (const uint8_t *)buf + at, size - at); if (k < 0 && errno == EINTR) continue; if (k <= 0) { e = k < 0 ? -errno : -EIO; break; } at += (size_t)k; }
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    if (!e) { unlink(path); if (rename(tmp, path)) e = -errno; }        /* FAT rename does not replace */
    if (e) unlink(tmp);
    return e;
}
static int load_pwl(const char *dir, struct pwl_file *f)
{
    char path[PATH_MAX_CP + 16]; int e = path_of(dir, "netware.pwl", path, sizeof(path)); if (e) return e;
    memset(f, 0, sizeof(*f));
    e = read_file(path, f, sizeof(*f));
    if (e) { memset(f, 0, sizeof(*f)); return e; }
    if (f->magic != PWL_MAGIC || f->count > CP_NWCRED_MAX) { wipe(f, sizeof(*f)); return -EIO; }
    return 0;
}
int cp_nwcred_find(const char *dir, const char *server, struct cp_nwcred *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!name_ok(server)) return -EINVAL;
    char s[CP_NWCRED_NAME]; upper(s, server);
    struct pwl_file *f = malloc(sizeof(*f)); if (!f) return -ENOMEM;
    int e = load_pwl(dir, f);
    if (!e) {
        e = -ENOENT;
        for (unsigned i = 0; i < f->count; i++) if (!strcasecmp(f->entry[i].server, s)) { *out = f->entry[i]; e = 0; break; }
    }
    wipe(f, sizeof(*f)); free(f);
    return e;
}
int cp_nwcred_save(const char *dir, const struct cp_nwcred *in)
{
    if (!in || !name_ok(in->server) || !name_ok(in->user) || (in->flags & ~CP_NWCRED_GUEST)) return -EINVAL;
    struct pwl_file *f = malloc(sizeof(*f)); if (!f) return -ENOMEM;
    int e = load_pwl(dir, f);
    if (e == -ENOENT) { memset(f, 0, sizeof(*f)); f->magic = PWL_MAGIC; e = 0; }
    if (!e) {
        struct cp_nwcred rec = *in; upper(rec.server, in->server);
        unsigned at = f->count;
        for (unsigned i = 0; i < f->count; i++) if (!strcasecmp(f->entry[i].server, rec.server)) { at = i; break; }
        if (at == CP_NWCRED_MAX) e = -ENOSPC;
        else { f->entry[at] = rec; if (at == f->count) f->count++; e = write_file(dir, "netware.pwl", f, sizeof(*f)); }
    }
    wipe(f, sizeof(*f)); free(f);
    return e;
}
int cp_nwcred_forget(const char *dir, const char *server)
{
    if (!name_ok(server)) return -EINVAL;
    char s[CP_NWCRED_NAME]; upper(s, server);
    struct pwl_file *f = malloc(sizeof(*f)); if (!f) return -ENOMEM;
    int e = load_pwl(dir, f);
    if (!e) {
        e = -ENOENT;
        for (unsigned i = 0; i < f->count; i++) if (!strcasecmp(f->entry[i].server, s)) {
            memmove(&f->entry[i], &f->entry[i + 1], (f->count - i - 1) * sizeof(f->entry[0]));
            memset(&f->entry[--f->count], 0, sizeof(f->entry[0]));
            e = 0; break;
        }
        if (!e) {
            if (f->count) e = write_file(dir, "netware.pwl", f, sizeof(*f));
            else { char path[PATH_MAX_CP + 16]; e = path_of(dir, "netware.pwl", path, sizeof(path)); if (!e && unlink(path)) e = -errno; }
        }
    }
    wipe(f, sizeof(*f)); free(f);
    return e;
}
static int load_want(const char *dir, struct want_file *f)
{
    char path[PATH_MAX_CP + 16]; int e = path_of(dir, "netware.want", path, sizeof(path)); if (e) return e;
    memset(f, 0, sizeof(*f));
    e = read_file(path, f, sizeof(*f));
    if (e == -ENOENT) { memset(f, 0, sizeof(*f)); f->magic = WANT_MAGIC; return 0; }
    if (e) { memset(f, 0, sizeof(*f)); return e; }
    if (f->magic != WANT_MAGIC || f->count > CP_NWWANT_MAX) { memset(f, 0, sizeof(*f)); return -EIO; }
    return 0;
}
int cp_nwwant_add(const char *dir, const char *server, uint32_t printer)
{
    if (!name_ok(server)) return -EINVAL;
    struct want_file f; int e = load_want(dir, &f);
    if (e == -EIO) { memset(&f, 0, sizeof(f)); f.magic = WANT_MAGIC; e = 0; }    /* a damaged want list is only a hint: start it again */
    if (e) return e;
    char s[CP_NWCRED_NAME]; upper(s, server);
    for (unsigned i = 0; i < f.count; i++) if (!strcmp(f.entry[i].server, s)) { if (f.entry[i].printer == printer) return 0; f.entry[i].printer = printer; e = write_file(dir, "netware.want", &f, sizeof(f)); return e ? e : 1; }
    if (f.count == CP_NWWANT_MAX) return -ENOSPC;
    memcpy(f.entry[f.count].server, s, sizeof(s)); f.entry[f.count].printer = printer; f.count++;
    e = write_file(dir, "netware.want", &f, sizeof(f));
    return e ? e : 1;
}
int cp_nwwant_list(const char *dir, struct cp_nwwant out[CP_NWWANT_MAX])
{
    struct want_file f; int e = load_want(dir, &f);
    if (e) return e;
    memcpy(out, f.entry, f.count * sizeof(out[0]));
    return (int)f.count;
}
int cp_nwwant_remove(const char *dir, const char *server)
{
    if (!name_ok(server)) return -EINVAL;
    struct want_file f; int e = load_want(dir, &f);
    if (e) return e;
    char s[CP_NWCRED_NAME]; upper(s, server);
    for (unsigned i = 0; i < f.count; i++) if (!strcmp(f.entry[i].server, s)) {
        memmove(&f.entry[i], &f.entry[i + 1], (f.count - i - 1) * sizeof(f.entry[0]));
        memset(&f.entry[--f.count], 0, sizeof(f.entry[0]));
        return write_file(dir, "netware.want", &f, sizeof(f));
    }
    return -ENOENT;
}
