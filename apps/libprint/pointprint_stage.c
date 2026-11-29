/* No privileged writes and no executable callbacks. SPDX-License-Identifier: MIT */
#include "pointprint_stage.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int path_of(struct pp_stage *s, const char *name, char path[PP_PATH + PP_NAME])
{
    if (!s || !s->owned || !name) return -EINVAL;
    int n = snprintf(path, PP_PATH + PP_NAME, "%s/%s", s->path, name);
    if (n < 0 || (unsigned)n >= PP_PATH + PP_NAME) return -ENAMETOOLONG;
    return 0;
}
int pp_stage_init(struct pp_stage *s, const char *parent, const uint8_t nonce[16])
{
    if (!s || !parent || !nonce) return -EINVAL;
    memset(s, 0, sizeof(*s)); s->fd = -1;
    size_t n = strlen(parent);
    if (!n || parent[0] != '/' || n + 42 >= PP_PATH) return -EINVAL;
    memcpy(s->path, parent, n);
    if (s->path[n - 1] != '/') s->path[n++] = '/';
    memcpy(s->path + n, "pp-", 3); n += 3;
    static const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < 16; i++) { s->path[n++] = hex[nonce[i] >> 4]; s->path[n++] = hex[nonce[i] & 15]; }
    s->path[n] = 0;
    return 0;
}
int pp_stage_begin(struct pp_stage *s)
{
    if (!s || !s->path[0] || s->owned) return -EINVAL;
    if (mkdir(s->path, 0700)) return -errno;
    s->owned = 1; s->fd = -1; s->count = s->sealed = 0;
    return 0;
}
int pp_stage_open(struct pp_stage *s, const char *name)
{
    if (!s || !name || !s->owned || s->fd >= 0 || s->sealed || s->count >= PP_FILES) return -EINVAL;
    char canonical[PP_NAME], path[PP_PATH + PP_NAME];
    int e = pp_filename(name, canonical);
    if (e) return e;
    if (strcmp(name, canonical) || !strcmp(name, "manifest.pp")) return -EINVAL;
    for (unsigned i = 0; i < s->count; i++) if (!strcmp(name, s->names[i])) return -EEXIST;
    e = path_of(s, name, path);
    if (e) return e;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return -errno;
    s->fd = fd;
    memcpy(s->names[s->count++], name, strlen(name) + 1);
    return 0;
}
static int write_all(int fd, const void *p, size_t n)
{
    const uint8_t *bytes = p;
    while (n) {
        ssize_t done = write(fd, bytes, n);
        if (done < 0 && errno == EINTR) continue;
        if (done <= 0) return done < 0 ? -errno : -EIO;
        bytes += done; n -= (size_t)done;
    }
    return 0;
}
int pp_stage_write(struct pp_stage *s, const void *p, unsigned n)
{
    if (!s || !s->owned || s->fd < 0 || (!p && n)) return -EINVAL;
    return write_all(s->fd, p, n);
}
int pp_stage_finish(struct pp_stage *s)
{
    if (!s || !s->owned || s->fd < 0) return -EINVAL;
    int e = fsync(s->fd) ? -errno : 0;
    if (close(s->fd) && !e) e = -errno;
    s->fd = -1;
    return e;
}
static int write32(int fd, uint32_t n)
{
    const uint8_t bytes[4] = {(uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16), (uint8_t)(n >> 24)};
    return write_all(fd, bytes, sizeof(bytes));
}
int pp_stage_seal(struct pp_stage *s, const struct pp_manifest *m)
{
    if (!s || !m || !s->owned || s->fd >= 0 || s->sealed || !m->count || s->count != m->count) return -EINVAL;
    char path[PP_PATH + PP_NAME];
    int e = path_of(s, "manifest.pp", path);
    if (e) return e;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return -errno;
    /* Mark ownership immediately, even if a write/fsync fails. */
    s->sealed = 1;
    e = write_all(fd, "PPST\1\0\0\0", 8); /* l10n-ignore: file magic */
    if (!e) e = write32(fd, m->count);
    if (!e) e = write32(fd, m->bytes);
    if (!e) e = write_all(fd, m->metadata, 32);
    if (!e) e = write_all(fd, m->digest, 32);
    for (unsigned i = 0; !e && i < m->count; i++) {
        e = write_all(fd, s->names[i], PP_NAME);
        if (!e) e = write32(fd, m->files[i].bytes);
        if (!e) e = write_all(fd, m->files[i].digest, 32);
    }
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    if (!e) {
        fd = open(s->path, O_RDONLY);
        if (fd < 0) e = -errno;
        else { if (fsync(fd)) e = -errno; if (close(fd) && !e) e = -errno; }
    }
    return e;
}
void pp_stage_abort(struct pp_stage *s)
{
    if (!s || !s->owned) return;
    if (s->fd >= 0) { close(s->fd); s->fd = -1; }
    char path[PP_PATH + PP_NAME];
    for (unsigned i = 0; i < s->count; i++) if (!path_of(s, s->names[i], path)) (void)unlink(path);
    if (s->sealed && !path_of(s, "manifest.pp", path)) (void)unlink(path);
    if (!rmdir(s->path)) { s->owned = s->count = s->sealed = 0; }
}
