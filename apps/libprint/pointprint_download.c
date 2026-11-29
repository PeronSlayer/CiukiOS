/* Actual discovery + disk-share reads + attempt-owned staging.
 * SPDX-License-Identifier: MIT */
#include "pointprint_download.h"
#include "pointprint_smb.h"
#include "pointprint_stage.h"
#include "../files/smb_client.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>

struct download {
    const struct pp_smb_download_ops *ops;
    struct smb_client *ipc, *disk;
    struct pp_stage *stage;
    struct pp_metadata metadata;
    struct smb_path root;
    char server[128], queue[128];
    void *lease;
    uint64_t deadline;
    uint16_t fid;
    int opened;
};
static int before(struct download *d, struct smb_client *c, uint64_t deadline, int cleanup)
{
    if (!cleanup) {
        int e = d->ops->poll(d->ops->ctx);
        if (e) return e;
    }
    d->deadline = deadline;
    return d->ops->arm(d->ops->ctx, c, deadline, cleanup);
}
static uint64_t now(void *v) { struct download *d = v; return d->ops->now(d->ops->ctx); }
static int pp_download_poll(void *v) { struct download *d = v; return d->ops->poll(d->ops->ctx); }
static int rpc_poll(void *v)
{
    struct download *d = v;
    if (now(d) > d->deadline) return -ETIMEDOUT;
    return before(d, d->ipc, d->deadline, 0);
}
static int snapshot(void *v, uint64_t deadline, struct pp_metadata *out)
{
    struct download *d = v;
    int e = before(d, d->ipc, deadline, 0);
    if (e) return e;
    if (d->metadata.peer == PP_NT)
        e = pp_smb_discover_nt(d->ipc, d->server, d->queue, rpc_poll, d, out);
    else e = pp_smb_discover98(d->ipc, d->queue, out);
    /* A downloadable package becoming model-only is a changed snapshot. */
    return e == PP_MODEL_ONLY ? -ESTALE : e;
}
static int inspect(void *v, uint32_t handle, uint64_t deadline, uint32_t *bytes, uint64_t *generation)
{
    struct download *d = v;
    if (!d->opened || handle != d->fid) return -EBADF;
    int e = before(d, d->disk, deadline, 0);
    uint64_t size = 0, stamp = 0;
    uint32_t attributes = 0;
    if (!e) e = smb_file_snapshot(d->disk, d->fid, &size, &stamp, &attributes);
    /* No directories, reparse points, devices or offline/recalled objects. */
    if (!e && (attributes & (0x10u | 0x40u | 0x400u | 0x1000u))) e = -EOPNOTSUPP;
    if (!e && size > PP_FILE_BYTES) e = -EFBIG;
    if (!e) { *bytes = (uint32_t)size; *generation = stamp; }
    return e;
}
static int close_source(void *v, uint32_t handle)
{
    struct download *d = v;
    if (!d->opened || handle != d->fid) return -EBADF;
    /* Cleanup is attempted even when the initiating poll is now cancelled.
     * The lease owner must retire any handle left after a failed close. */
    uint64_t t = now(d);
    uint64_t end = t > UINT64_MAX - PP_OPERATION_MS ? UINT64_MAX : t + PP_OPERATION_MS;
    int e = before(d, d->disk, end, 1);
    if (!e) e = d->disk->dead ? -ENOTCONN : smb_close(d->disk, d->fid);
    if (!e) d->opened = 0;
    return e;
}
static int open_source(void *v, const char *name, uint64_t deadline,
                        uint32_t *handle, uint32_t *bytes, uint64_t *generation)
{
    struct download *d = v;
    if (d->opened) return -EBUSY;
    unsigned i = 0;
    for (; i < d->metadata.count; i++) if (!strcmp(name, d->metadata.files[i].name)) break;
    if (i == d->metadata.count) return -EACCES;
    if (!d->lease) {
        int e = d->ops->poll(d->ops->ctx);
        if (!e) e = d->ops->acquire(d->ops->ctx, d->metadata.source, deadline, &d->disk, &d->lease);
        if (e) return e;
        if (!d->disk || !d->lease) return -EPROTO;
        if (d->disk == d->ipc || !d->disk->connected || d->disk->dead ||
            d->disk->ipc || d->disk->printer || d->disk->dfs) return -EOPNOTSUPP;
    }
    char path[PP_PATH + PP_NAME];
    size_t n = strlen(d->root.path);
    memcpy(path, d->root.path, n);
    if (n != 1) path[n++] = '\\';
    size_t k = strlen(name); memcpy(path + n, name, k + 1);
    int e = before(d, d->disk, deadline, 0);
    struct smb_info info;
    if (!e) e = smb_open(d->disk, path, O_RDONLY | SMB_OPEN_SHARE_VALID | (1u << SMB_OPEN_SHARE_SHIFT), &d->fid, &info);
    if (e) return e;
    d->opened = 1;
    e = inspect(d, d->fid, deadline, bytes, generation);
    if (e) { (void)close_source(d, d->fid); return e; }
    *handle = d->fid;
    return 0;
}
static int read_source(void *v, uint32_t handle, uint32_t offset, void *out, unsigned n, uint64_t deadline)
{
    struct download *d = v;
    if (!d->opened || handle != d->fid) return -EBADF;
    int e = before(d, d->disk, deadline, 0);
    return e ? e : smb_read(d->disk, d->fid, offset, out, n);
}
static int sink_begin(void *v) { return pp_stage_begin(((struct download *)v)->stage); }
static int sink_open(void *v, const char *name) { return pp_stage_open(((struct download *)v)->stage, name); }
static int sink_write(void *v, const void *p, unsigned n) { return pp_stage_write(((struct download *)v)->stage, p, n); }
static int sink_finish(void *v) { return pp_stage_finish(((struct download *)v)->stage); }
static int sink_seal(void *v, const struct pp_manifest *m) { return pp_stage_seal(((struct download *)v)->stage, m); }
static void sink_abort(void *v) { pp_stage_abort(((struct download *)v)->stage); }
static int origin_name(const char *s, char out[128])
{
    if (!s || !*s || strlen(s) >= 128 || !strcmp(s, ".") || !strcmp(s, "..")) return -EINVAL;
    for (const char *p = s; *p; p++) if ((unsigned char)*p < 33 || (unsigned char)*p >= 127 || strchr("\\/:*?\"<>|%", *p)) return -EINVAL;
    memcpy(out, s, strlen(s) + 1);
    return 0;
}
int pp_smb_download(const struct pp_metadata *m, const struct pp_smb_origin *origin,
                    const struct pp_smb_download_ops *ops, struct pp_stage *stage, struct pp_manifest *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    int e = pp_metadata_valid(m);
    if (e) return e;
    if (!origin || !origin->ipc || !origin->ipc->ipc || origin->ipc->printer ||
        !origin->ipc->connected || origin->ipc->dead || !ops || !ops->now || !ops->poll || !ops->arm ||
        !ops->acquire || !ops->release || !stage || stage->owned) return -EINVAL;
    struct download *d = calloc(1, sizeof(*d));
    if (!d) return -ENOMEM;
    d->ops = ops; d->stage = stage; d->ipc = origin->ipc; d->metadata = *m;
    e = origin_name(origin->server, d->server);
    if (!e) e = origin_name(origin->queue, d->queue);
    if (!e) e = smb_parse_unc(m->source, &d->root);
    if (!e) {
        const struct pp_copy_ops copy = {d, now, pp_download_poll, snapshot, open_source, read_source, inspect, close_source,
            sink_begin, sink_open, sink_write, sink_finish, sink_seal, sink_abort};
        e = pp_copy_package(&d->metadata, &copy, out);
    }
    /* Normally closed per-file; this retries an unsuccessful cleanup once,
     * before the owner finally releases the independent source lease. */
    if (d->opened) {
        int closed = close_source(d, d->fid);
        if (!e) e = closed;
    }
    if (d->lease) ops->release(ops->ctx, d->lease);
    if (e) { pp_stage_abort(stage); memset(out, 0, sizeof(*out)); }
    free(d);
    return e;
}
