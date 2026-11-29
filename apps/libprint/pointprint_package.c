/* No executable allocations, privileged writes or source path reopen at use.
 * SPDX-License-Identifier: MIT */
#include "pointprint_package.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct pp_package {
    struct pp_metadata metadata;
    struct pp_manifest manifest;
    uint8_t *bytes[PP_FILES];
    struct pp_binary *images[PP_FILES];
};
struct work { struct pp_package_ops ops; uint64_t last, end; };
static int status(int e) { return e > 0 ? -EINVAL : e; }
static int pp_package_poll(struct work *w)
{
    uint64_t now = w->ops.now(w->ops.ctx);
    if (now < w->last || now >= w->end) return -ETIMEDOUT;
    w->last = now;
    return status(w->ops.poll(w->ops.ctx));
}
static int before(struct work *w, uint64_t *deadline)
{
    int e = pp_package_poll(w);
    if (!e) *deadline = w->end - w->last < PP_OPERATION_MS ? w->end : w->last + PP_OPERATION_MS;
    return e;
}
static int after(struct work *w, uint64_t deadline, int e)
{
    if (e) return status(e);
    e = pp_package_poll(w);
    return !e && w->last >= deadline ? -ETIMEDOUT : e;
}
void pp_package_close(struct pp_package *p)
{
    if (!p) return;
    for (unsigned i = 0; i < PP_FILES; i++) { pp_binary_close(p->images[i]); free(p->bytes[i]); }
    free(p);
}
static int read_file(struct pp_package *p, unsigned i, struct work *w)
{
    const struct pp_package_ops *o = &w->ops;
    uint64_t deadline, generation = 0; uint32_t handle = 0, bytes = 0;
    int e = before(w, &deadline);
    if (e) return e;
    e = status(o->open(o->ctx, p->metadata.files[i].name, deadline, &handle, &bytes, &generation));
    if (e) return e;
    /* Every exit below retires the successful open, even after cancellation. */
    e = after(w, deadline, 0);
    if (!e && bytes != p->manifest.files[i].bytes) e = -ESTALE;
    if (!e) { p->bytes[i] = malloc(bytes ? bytes : 1); if (!p->bytes[i]) e = -ENOMEM; }
    for (uint32_t off = 0; !e && off < bytes;) {
        unsigned n = bytes - off < PP_COPY_BYTES ? bytes - off : PP_COPY_BYTES;
        e = before(w, &deadline); if (e) break;
        int got = o->read(o->ctx, handle, off, p->bytes[i] + off, n, deadline);
        e = after(w, deadline, got < 0 ? got : 0);
        if (!e && (got <= 0 || (unsigned)got > n)) e = got ? -EPROTO : -EIO;
        if (!e) off += (unsigned)got;
    }
    if (!e) {
        uint8_t extra; e = before(w, &deadline);
        if (!e) {
            int got = o->read(o->ctx, handle, bytes, &extra, 1, deadline);
            e = after(w, deadline, got < 0 ? got : 0);
            if (!e && got) e = got > 1 ? -EPROTO : -ESTALE;
        }
    }
    if (!e) {
        uint32_t actual = 0; uint64_t gen = 0; e = before(w, &deadline);
        if (!e) e = after(w, deadline, o->inspect(o->ctx, handle, deadline, &actual, &gen));
        if (!e && (actual != bytes || gen != generation)) e = -ESTALE;
    }
    int closed = status(o->close(o->ctx, handle));
    if (!e) e = closed;
    if (!e) e = pp_package_poll(w);
    if (!e) {
        struct sha256_ctx h; uint8_t digest[32]; sha256_init(&h);
        sha256_update(&h, p->bytes[i], bytes); sha256_final(&h, digest);
        if (memcmp(digest, p->manifest.files[i].digest, 32)) e = -ESTALE;
    }
    return e;
}
static int image_required(const struct pp_package *p, unsigned i)
{
    const char *name = p->metadata.files[i].name, *suffix = strrchr(name, '.');
    return !strcmp(name, p->metadata.driver) || !strcmp(name, p->metadata.config) ||
           (suffix && (!strcmp(suffix, ".dll") || !strcmp(suffix, ".drv") || !strcmp(suffix, ".exe")));
}
int pp_package_open(const struct pp_metadata *metadata, const uint8_t binding[32],
                    const struct pp_manifest *manifest, const struct pp_package_ops *ops, struct pp_package **out)
{
    if (!out) return -EINVAL;
    *out = NULL;
    if (!metadata || !manifest || !ops || !ops->now || !ops->poll || !ops->open ||
        !ops->read || !ops->inspect || !ops->close) return -EINVAL;
    struct pp_package *p = calloc(1, sizeof(*p)); if (!p) return -ENOMEM;
    p->metadata = *metadata; p->manifest = *manifest;
    struct work w = {.ops = *ops};
    int e = pp_manifest_check(&p->metadata, binding, &p->manifest);
    if (e) goto done;
    w.last = w.ops.now(w.ops.ctx);
    if (w.last > UINT64_MAX - PP_WORK_MS) { e = -ETIMEDOUT; goto done; }
    w.end = w.last + PP_WORK_MS;
    for (unsigned i = 0; !e && i < p->metadata.count; i++) e = read_file(p, i, &w);
    /* Parse only after the entire expected byte set has been retained. */
    uint32_t views = 0;
    for (unsigned i = 0; !e && i < p->metadata.count; i++) {
        e = pp_package_poll(&w); if (e) break;
        uint32_t n = p->manifest.files[i].bytes;
        if (image_required(p, i) || (n >= 2 && p->bytes[i][0] == 'M' && p->bytes[i][1] == 'Z')) {
            e = pp_binary_open_limit(p->bytes[i], n, PP_PACKAGE_BYTES - views, &p->images[i], NULL);
            if (!e) {
                struct pp_binary_info info; e = pp_binary_info(p->images[i], &info);
                if (!e && memcmp(info.digest, p->manifest.files[i].digest, 32)) e = -ESTALE;
                if (!e) views += info.view_bytes;
            }
        }
    }
    if (!e) e = pp_package_poll(&w);
done:
    if (e) pp_package_close(p); else *out = p;
    return e;
}
int pp_package_records(const struct pp_package *p, struct pp_metadata *metadata, struct pp_manifest *manifest)
{
    if (metadata) memset(metadata, 0, sizeof(*metadata));
    if (manifest) memset(manifest, 0, sizeof(*manifest));
    if (!p || (!metadata && !manifest)) return -EINVAL;
    if (metadata) *metadata = p->metadata;
    if (manifest) *manifest = p->manifest;
    return 0;
}
int pp_package_read(const struct pp_package *p, unsigned file, uint32_t offset, void *out, unsigned n)
{
    if (!p || file >= p->metadata.count || (!out && n) || n > PP_COPY_BYTES) return -EINVAL;
    uint32_t bytes = p->manifest.files[file].bytes;
    if (offset > bytes) return -EINVAL;
    if (n > bytes - offset) n = bytes - offset;
    if (n) memcpy(out, p->bytes[file] + offset, n);
    return (int)n;
}
int pp_package_binary(const struct pp_package *p, unsigned file, struct pp_binary_info *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!p || file >= p->metadata.count) return -EINVAL;
    return p->images[file] ? pp_binary_info(p->images[file], out) : -ENOEXEC;
}
int pp_package_export(const struct pp_package *p, unsigned file, const char *name, uint32_t ordinal,
                      struct pp_binary_export *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!p || file >= p->metadata.count) return -EINVAL;
    return p->images[file] ? pp_binary_export(p->images[file], name, ordinal, out) : -ENOEXEC;
}
int pp_package_link(const struct pp_package *p, void *ctx,
                    int (*host)(void *, enum pp_binary_kind, const char *, const char *, uint32_t),
                    struct pp_binary_links *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out)); if (!p) return -EINVAL;
    struct pp_binary_module *modules = calloc(p->metadata.count, sizeof(*modules));
    if (!modules) return -ENOMEM;
    unsigned count = 0;
    for (unsigned i = 0; i < p->metadata.count; i++) if (p->images[i]) {
        strcpy(modules[count].file, p->metadata.files[i].name); modules[count++].image = p->images[i];
    }
    int e = pp_binary_link(modules, count, ctx, host, out);
    free(modules); return e;
}
