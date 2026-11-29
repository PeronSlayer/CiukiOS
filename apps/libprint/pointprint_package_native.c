/* Redirector source -> sealed staging -> immutable inspection, no installer.
 * SPDX-License-Identifier: MIT */
#include "pointprint_package.h"
#include "pointprint_native.h"
#include "pointprint_stage.h"
#include "pointprint_media.h"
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
static int pp_package_native_poll(void *v)
{
    struct pipeline *p = v;
    uint64_t current = now(p);
    if (current < p->last || current >= p->end) return -ETIMEDOUT;
    p->last = current;
    int e = p->source.poll(p->source.ctx);
    current = now(p);
    if (current < p->last || current >= p->end) return -ETIMEDOUT;
    p->last = current;
    return e > 0 ? -EINVAL : e;
}
static int control(void *v, unsigned op, void *q, unsigned bytes)
{
    struct pipeline *p = v; int e = pp_package_native_poll(p);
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
    struct pp_native_ops native = {p, now, pp_package_native_poll, p->source.control ? control : NULL,
                                               p->source.close ? source_close : NULL};
    if (!e) e = pp_package_native_poll(p);
    if (!e) e = pp_native_download(&p->metadata, p->target, &native, stage, &p->manifest);
    if (!e) e = pp_stage_package(stage, &p->metadata, NULL, &p->manifest, p, now, pp_package_native_poll, &package);
    /* stage was unowned on entry. Both success and failure dispose only the
     * new attempt; an unexpected foreign file is left for ordinary recovery. */
    if (stage->owned) { pp_stage_abort(stage); if (!e && stage->owned) e = -EIO; }
    if (!e) e = pp_package_native_poll(p);
    if (e) pp_package_close(package); else *out = package;
    free(p); return e;
}
struct media_pipeline {
    struct pipeline common;
    struct pp_inf_plan plan;
    struct pp_inf_input inf, layout;
    char inf_name[PP_NAME], layout_name[PP_NAME], model[128];
    uint8_t bytes[PP_METADATA_BYTES], binding[32];
};
int pp_native_media_package(const struct pp_inf_input *inf, const struct pp_inf_input *layout,
                             const char *model, enum pp_peer peer, const char *root,
                             const struct pp_native_ops *ops, struct pp_stage *stage, struct pp_package **out)
{
    if (!out) return -EINVAL; *out=NULL;
    if (!inf || !inf->bytes || !inf->name || !model || !root || !ops || !ops->now || !ops->poll ||
        (!!ops->control!=!!ops->close) || !stage || stage->owned ||
        (layout && (!layout->bytes || !layout->name))) return -EINVAL;
    if (inf->size>PP_METADATA_BYTES || (layout && layout->size>PP_METADATA_BYTES-inf->size)) return -E2BIG;
    if (strlen(inf->name)>=PP_NAME || (layout && strlen(layout->name)>=PP_NAME) ||
        strlen(model)>=128 || strlen(root)>=PP_PATH) return -ENAMETOOLONG;
    struct media_pipeline *c=calloc(1,sizeof(*c)); if (!c) return -ENOMEM;
    struct pipeline *p=&c->common; p->source=*ops; strcpy(p->target,root); strcpy(c->model,model);
    strcpy(c->inf_name,inf->name); memcpy(c->bytes,inf->bytes,inf->size);
    c->inf=(struct pp_inf_input){c->bytes,inf->size,c->inf_name};
    if (layout) {
        strcpy(c->layout_name,layout->name); memcpy(c->bytes+inf->size,layout->bytes,layout->size);
        c->layout=(struct pp_inf_input){c->bytes+inf->size,layout->size,c->layout_name};
    }
    int e=pp_inf_resolve(&c->inf,layout ? &c->layout : NULL,c->model,&c->plan);
    if (!e) e=pp_media_describe(&c->plan,peer,p->target,&p->metadata,c->binding);
    if (!e) {
        p->last=now(p);
        if (p->last>UINT64_MAX-PP_WORK_MS) e=-ETIMEDOUT; else p->end=p->last+PP_WORK_MS;
    }
    const struct pp_native_ops native={p,now,pp_package_native_poll,p->source.control ? control : NULL,
                                                  p->source.close ? source_close : NULL};
    struct pp_package *package=NULL;
    if (!e) e=pp_package_native_poll(p);
    if (!e) e=pp_native_media_download(&c->inf,layout ? &c->layout : NULL,c->model,peer,p->target,
                                       &native,stage,&p->manifest);
    if (!e) e=pp_stage_package(stage,&p->metadata,c->binding,&p->manifest,p,now,pp_package_native_poll,&package);
    if (stage->owned) { pp_stage_abort(stage); if (!e && stage->owned) e=-EIO; }
    if (!e) e=pp_package_native_poll(p);
    if (e) pp_package_close(package); else *out=package;
    free(c); return e;
}
