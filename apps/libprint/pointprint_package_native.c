/* Redirector source -> sealed staging -> immutable inspection, no installer.
 * SPDX-License-Identifier: MIT */
#include "pointprint_package.h"
#include "pointprint_native.h"
#include "pointprint_stage.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct pipeline {
    struct pp_native_ops source;
    struct pp_metadata metadata;
    struct pp_manifest manifest;
    char target[PP_PATH];
    uint64_t last, end;
};
static uint64_t now(void *v)
{ struct pipeline *p = v; return p->source.now(p->source.ctx); }
static int poll(void *v)
{
    struct pipeline *p = v;
    uint64_t current = now(p);
    if (current < p->last || current >= p->end) return -ETIMEDOUT;
    p->last = current;
    int e = p->source.poll(p->source.ctx); return e > 0 ? -EINVAL : e;
}
static int control(void *v, unsigned op, void *q, unsigned bytes)
{
    struct pipeline *p = v; int e = poll(p);
    if (!e) e = p->source.control(p->source.ctx, op, q, bytes);
    return e > 0 ? -EINVAL : e;
}
static int source_close(void *v, int fd)
{
    struct pipeline *p = v;
    int e = p->source.close(p->source.ctx, fd); return e > 0 ? -EINVAL : e;
}
int pp_native_package(const struct pp_metadata *metadata, const char *target,
                       const struct pp_native_ops *ops, struct pp_stage *stage, struct pp_package **out)
{
    if (!out) return -EINVAL;
    *out = NULL;
    if (!metadata || !target || !ops || !ops->now || !ops->poll ||
        (!!ops->control != !!ops->close) || !stage || stage->owned) return -EINVAL;
    size_t n = strlen(target); if (n >= PP_PATH) return -ENAMETOOLONG;
    struct pipeline *p = calloc(1, sizeof(*p)); if (!p) return -ENOMEM;
    p->source = *ops; p->metadata = *metadata; memcpy(p->target, target, n + 1);
    int e = pp_metadata_valid(&p->metadata);
    struct pp_package *package = NULL;
    if (!e) {
        p->last = now(p);
        if (p->last > UINT64_MAX - PP_WORK_MS) e = -ETIMEDOUT;
        else p->end = p->last + PP_WORK_MS;
    }
    struct pp_native_ops native = {p, now, poll, p->source.control ? control : NULL,
                                               p->source.close ? source_close : NULL};
    if (!e) e = poll(p);
    if (!e) e = pp_native_download(&p->metadata, p->target, &native, stage, &p->manifest);
    if (!e) e = pp_stage_package(stage, &p->metadata, NULL, &p->manifest, p, now, poll, &package);
    /* stage was unowned on entry. Both success and failure dispose only the
     * new attempt; an unexpected foreign file is left for ordinary recovery. */
    if (stage->owned) { pp_stage_abort(stage); if (!e && stage->owned) e = -EIO; }
    if (!e) e = poll(p);
    if (e) pp_package_close(package); else *out = package;
    free(p); return e;
}
