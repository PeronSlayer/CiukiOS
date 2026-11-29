/* Ordinary same-account stage IO. The independently retained manifest, not
 * pathname ownership or Unix mode bits, binds the bytes. SPDX-License-Identifier: MIT */
#include "pointprint_package.h"
#include "pointprint_stage.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct local {
    struct pp_stage stage;
    void *ctx;
    uint64_t (*now)(void *);
    int (*poll)(void *);
    int fd;
};
static uint64_t now(void *v) { struct local *l = v; return l->now(l->ctx); }
static int pp_package_stage_poll(void *v) { struct local *l = v; return l->poll(l->ctx); }
static int ready(struct local *l, uint64_t end)
{
    int e = l->poll(l->ctx);
    return e ? e : l->now(l->ctx) >= end ? -ETIMEDOUT : 0;
}
static int inspect(void *v, uint32_t fd, uint64_t end, uint32_t *bytes, uint64_t *generation)
{
    struct local *l = v;
    if (l->fd < 0 || (unsigned)l->fd != fd) return -EBADF;
    int e = ready(l, end); if (e) return e;
    struct stat st;
    if (fstat(l->fd, &st)) return -errno;
    if (!S_ISREG(st.st_mode)) return -EOPNOTSUPP;
    if (st.st_size < 0 || (uint64_t)st.st_size > PP_FILE_BYTES) return -EFBIG;
    *bytes = (uint32_t)st.st_size; *generation = (uint64_t)st.st_mtime;
    return ready(l, end);
}
static int source_close(void *v, uint32_t fd)
{
    struct local *l = v;
    if (l->fd < 0 || (unsigned)l->fd != fd) return -EBADF;
    int held = l->fd; l->fd = -1;
    return close(held) ? -errno : 0;
}
static int source_open(void *v, const char *name, uint64_t end, uint32_t *handle,
                        uint32_t *bytes, uint64_t *generation)
{
    struct local *l = v; if (l->fd >= 0) return -EBUSY;
    int e = ready(l, end); if (e) return e;
    unsigned i = 0;
    for (; i < l->stage.count; i++) if (!strcmp(name, l->stage.names[i])) break;
    if (i == l->stage.count) return -EACCES;
    char path[PP_PATH + PP_NAME];
    int n = snprintf(path, sizeof(path), "%s/%s", l->stage.path, name);
    if (n < 0 || (unsigned)n >= sizeof(path)) return -ENAMETOOLONG;
    int flags = O_RDONLY | O_CLOEXEC | O_NONBLOCK;
#ifdef O_NOFOLLOW
    /* Native FAT has no symlinks; refuse final-component links on host POSIX. */
    flags |= O_NOFOLLOW;
#endif
    l->fd = open(path, flags); if (l->fd < 0) return -errno;
    e = inspect(l, (unsigned)l->fd, end, bytes, generation);
    if (e) { (void)source_close(l, (unsigned)l->fd); return e; }
    *handle = (unsigned)l->fd; return 0;
}
static int source_read(void *v, uint32_t fd, uint32_t offset, void *p, unsigned n, uint64_t end)
{
    struct local *l = v;
    if (l->fd < 0 || (unsigned)l->fd != fd) return -EBADF;
    for (;;) {
        int e = ready(l, end); if (e) return e;
        ssize_t got = pread(l->fd, p, n, (off_t)offset);
        if (got < 0 && errno == EINTR) continue;
        return got < 0 ? -errno : (int)got;
    }
}
int pp_stage_package(const struct pp_stage *stage, const struct pp_metadata *metadata,
                     const uint8_t binding[32], const struct pp_manifest *manifest, void *ctx,
                     uint64_t (*clock_fn)(void *), int (*poll_fn)(void *), struct pp_package **out)
{
    if (!out) return -EINVAL;
    *out = NULL;
    if (!stage || !metadata || !manifest || !clock_fn || !poll_fn) return -EINVAL;
    /* No callbacks before all input records and expected digests are pinned. */
    struct local *l = calloc(1, sizeof(*l)); if (!l) return -ENOMEM;
    l->stage = *stage; l->ctx = ctx; l->now = clock_fn; l->poll = poll_fn; l->fd = -1;
    int e = pp_manifest_check(metadata, binding, manifest);
    if (!e && (!l->stage.owned || !l->stage.sealed || l->stage.fd >= 0 ||
        l->stage.count != metadata->count || !memchr(l->stage.path, 0, sizeof(l->stage.path)) ||
        l->stage.path[0] != '/')) e = -EINVAL;
    for (unsigned i = 0; !e && i < l->stage.count; i++)
        if (!memchr(l->stage.names[i], 0, PP_NAME) || strcmp(l->stage.names[i], metadata->files[i].name)) e = -ESTALE;
    const struct pp_package_ops ops = {l, now, pp_package_stage_poll, source_open, source_read, inspect, source_close};
    if (!e) e = pp_package_open(metadata, binding, manifest, &ops, out);
    if (l->fd >= 0) (void)source_close(l, (unsigned)l->fd);
    free(l); return e;
}
