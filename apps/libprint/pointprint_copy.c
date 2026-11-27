/* Streaming copy and consistency checks; staging never grants execution or
 * installation authority. SPDX-License-Identifier: MIT */
#include "pointprint.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct work {
    const struct pp_copy_ops *ops;
    uint64_t start, last, end;
};
static int poll(struct work *w)
{
    uint64_t now = w->ops->now(w->ops->ctx);
    if (now < w->last || now > w->end) return -ETIMEDOUT;
    w->last = now;
    return w->ops->poll(w->ops->ctx);
}
static int before(struct work *w, uint64_t *deadline)
{
    int e = poll(w);
    if (!e) *deadline = w->end - w->last < PP_OPERATION_MS ? w->end : w->last + PP_OPERATION_MS;
    return e;
}
static int after(struct work *w, uint64_t deadline, int e)
{
    if (e) return e;
    e = poll(w);
    return !e && w->last > deadline ? -ETIMEDOUT : e;
}
static int snapshot(struct work *w, struct pp_metadata *scratch, const uint8_t expected[32])
{
    uint64_t deadline;
    int e = before(w, &deadline);
    if (e) return e;
    memset(scratch, 0, sizeof(*scratch));
    e = after(w, deadline, w->ops->snapshot(w->ops->ctx, deadline, scratch));
    uint8_t digest[32];
    if (!e) e = pp_metadata_digest(scratch, digest);
    if (!e && memcmp(digest, expected, sizeof(digest))) e = -ESTALE;
    return e;
}
static int read_source(struct work *w, uint32_t handle, uint32_t offset, void *p, unsigned n)
{
    uint64_t deadline;
    int e = before(w, &deadline);
    if (e) return e;
    int got = w->ops->read(w->ops->ctx, handle, offset, p, n, deadline);
    e = after(w, deadline, got < 0 ? got : 0);
    return e ? e : (unsigned)got > n ? -EPROTO : got;
}
static int inspect(struct work *w, uint32_t handle, uint32_t bytes, uint64_t generation)
{
    uint64_t deadline, actual_generation = 0;
    uint32_t actual_bytes = 0;
    int e = before(w, &deadline);
    if (e) return e;
    e = after(w, deadline, w->ops->inspect(w->ops->ctx, handle, deadline, &actual_bytes, &actual_generation));
    if (!e && (actual_bytes != bytes || actual_generation != generation)) e = -ESTALE;
    return e;
}
static int copy_file(struct work *w, const char *name, uint8_t *buffer, struct pp_manifest *m, unsigned index)
{
    const struct pp_copy_ops *o = w->ops;
    uint32_t handle = 0, bytes = 0;
    uint64_t generation = 0, deadline;
    int e = before(w, &deadline);
    if (e) return e;
    e = o->open(o->ctx, name, deadline, &handle, &bytes, &generation);
    if (e) return e;
    /* From here every exit closes the source handle, including timeout. */
    e = after(w, deadline, 0);
    if (!e && bytes > PP_FILE_BYTES) e = -EFBIG;
    if (!e && bytes > PP_PACKAGE_BYTES - m->bytes) e = -EFBIG;
    if (!e) e = o->sink_open(o->ctx, name);
    struct sha256_ctx hash; sha256_init(&hash);
    for (uint32_t offset = 0; !e && offset < bytes;) {
        unsigned n = bytes - offset < PP_COPY_BYTES ? bytes - offset : PP_COPY_BYTES;
        int got = read_source(w, handle, offset, buffer, n);
        if (got <= 0) { e = got ? got : -EIO; break; }
        sha256_update(&hash, buffer, (unsigned)got);
        e = o->sink_write(o->ctx, buffer, (unsigned)got);
        if (!e) e = poll(w);
        offset += (unsigned)got;
    }
    if (!e) {
        int got = read_source(w, handle, bytes, buffer, 1);
        if (got) e = got < 0 ? got : -ESTALE;
    }
    if (!e) e = inspect(w, handle, bytes, generation);
    uint8_t digest[32]; sha256_final(&hash, digest);
    /* A second read on the held handle detects in-place changes even when a
     * peer's file timestamp has coarse granularity. This is consistency, not
     * proof of publisher identity or a substitute for signature verification. */
    sha256_init(&hash);
    for (uint32_t offset = 0; !e && offset < bytes;) {
        unsigned n = bytes - offset < PP_COPY_BYTES ? bytes - offset : PP_COPY_BYTES;
        int got = read_source(w, handle, offset, buffer, n);
        if (got <= 0) { e = got ? got : -EIO; break; }
        sha256_update(&hash, buffer, (unsigned)got);
        offset += (unsigned)got;
    }
    uint8_t again[32]; sha256_final(&hash, again);
    if (!e && memcmp(again, digest, 32)) e = -ESTALE;
    if (!e) e = inspect(w, handle, bytes, generation);
    int closed = o->close(o->ctx, handle);
    if (!e) e = closed;
    if (!e) e = o->sink_finish(o->ctx);
    if (!e) e = poll(w);
    if (!e) {
        m->files[index].bytes = bytes;
        memcpy(m->files[index].digest, digest, 32);
        m->bytes += bytes;
    }
    return e;
}
static void hash32(struct sha256_ctx *h, uint32_t n)
{
    uint8_t p[4] = {(uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16), (uint8_t)(n >> 24)};
    sha256_update(h, p, sizeof(p));
}
int pp_copy_package(const struct pp_metadata *metadata, const struct pp_copy_ops *o, struct pp_manifest *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    int e = pp_metadata_valid(metadata);
    if (e) return e;
    if (!o || !o->now || !o->poll || !o->snapshot || !o->open || !o->read || !o->inspect || !o->close ||
        !o->sink_begin || !o->sink_open || !o->sink_write || !o->sink_finish || !o->sink_seal || !o->sink_abort) return -EINVAL;
    /* Pin the validated description; callbacks cannot change the file set
     * midway by mutating the caller's source record. */
    struct pp_metadata *m = malloc(sizeof(*m)), *scratch = malloc(sizeof(*scratch));
    struct pp_manifest *manifest = calloc(1, sizeof(*manifest));
    uint8_t *buffer = malloc(PP_COPY_BYTES);
    if (!m || !scratch || !manifest || !buffer) { e = -ENOMEM; goto done; }
    *m = *metadata;
    e = pp_metadata_digest(m, manifest->metadata);
    if (e) goto done;
    struct work w = {.ops = o};
    w.start = w.last = o->now(o->ctx);
    if (w.start > UINT64_MAX - PP_WORK_MS) { e = -ETIMEDOUT; goto done; }
    w.end = w.start + PP_WORK_MS;
    e = snapshot(&w, scratch, manifest->metadata);
    if (e) goto done;
    /* begin may have partially created staging when it returns an error. */
    e = o->sink_begin(o->ctx);
    for (unsigned i = 0; !e && i < m->count; i++) e = copy_file(&w, m->files[i].name, buffer, manifest, i);
    if (!e) e = snapshot(&w, scratch, manifest->metadata);
    if (!e) {
        manifest->count = m->count;
        struct sha256_ctx hash; sha256_init(&hash);
        static const char domain[] = "CiukiOS Point and Print package 1";
        sha256_update(&hash, domain, sizeof(domain) - 1);
        sha256_update(&hash, manifest->metadata, 32);
        hash32(&hash, manifest->count); hash32(&hash, manifest->bytes);
        for (unsigned i = 0; i < manifest->count; i++) {
            hash32(&hash, manifest->files[i].bytes);
            sha256_update(&hash, manifest->files[i].digest, 32);
        }
        sha256_final(&hash, manifest->digest);
        e = o->sink_seal(o->ctx, manifest);
    }
    if (!e) e = poll(&w);
    if (e) o->sink_abort(o->ctx);
    else *out = *manifest;
done:
    free(buffer); free(manifest); free(scratch); free(m);
    return e;
}
