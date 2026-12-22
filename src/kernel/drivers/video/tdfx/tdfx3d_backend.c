/* Original direct-register backend. See f7-family-3dfx-voodoo.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "tdfx3d.h"
static uint32_t page(uint32_t bytes) { return (bytes+4095u)&~4095u; }
static unsigned texbytes(const struct render3d_resource *r)
{ return r->format==R3D_RGB565 || r->format==R3D_ARGB4444 ? 2 : 4; }
int tdfx3d_layout(void *ctx,struct render3d_resource *r)
{
    const struct tdfx3d_experiment *d=ctx;
    if (!d || !r || !r->width || !r->height || r->width>R3D_MAX_SIZE || r->height>R3D_MAX_SIZE) return -EINVAL;
    if (r->kind==R3D_TEXTURE) {
        if (render3d_texture_shape(r) || r->width!=r->height ||
            r->width<4 || r->width>256 || (r->format!=R3D_RGB565 && r->format!=R3D_ARGB4444 &&
            !(d->chip==TDFX3D_VSA100 && (r->format==R3D_ARGB8888 || r->format==R3D_RGBA8888)))) return -EOPNOTSUPP;
        /* One guarded copy per texture unit (fx-tdfxold: one on Banshee). */
        r->reserved=tdfx3d_tmus(d->chip)*(page((r->bytes/4)*texbytes(r))+8192u);
        return 0;
    }
    if (r->kind!=R3D_COLOR && r->kind!=R3D_COLOR565 && r->kind!=R3D_D16 &&
        r->kind!=R3D_LINEAR_COLOR && r->kind!=R3D_LINEAR565) return -EOPNOTSUPP;
    unsigned b=(r->kind==R3D_LINEAR_COLOR || r->kind==R3D_LINEAR565) ? 4 : tdfx3d_h3(d->chip) ? 2 : 4;
    r->reserved=page(((r->width*b+15u)&~15u)*r->height)+8192;
    return 0;
}
/* Mirrored reservations split into one half per TMU (8 KiB alignment); a
 * Banshee reservation is its single copy (page alignment). */
uint32_t tdfx3d_texture_address(const struct tdfx3d_experiment *d,const struct render3d_resource *r,unsigned unit)
{
    unsigned units=d ? tdfx3d_tmus(d->chip) : 1u;
    uint32_t align=units==2 ? 8191u : 4095u;
    if (!d || !r || unit>=units || !d->texture_first || (d->texture_first&8191u) ||
        !d->texture_bytes || d->texture_first<d->heap.first || (d->texture_bytes&8191u) || r->offset<d->texture_first ||
        ((r->offset-d->texture_first)&align) || (r->reserved&align) || r->reserved<units*12288u ||
        (uint64_t)r->offset+r->reserved>(uint64_t)d->texture_first+d->texture_bytes ||
        (uint64_t)d->texture_first+d->texture_bytes>(uint64_t)d->heap.first+d->heap.bytes ||
        (uint64_t)d->texture_first+d->texture_bytes>0x1000000u) return 0;
    return d->texture_first+unit*(d->texture_bytes/units)+(r->offset-d->texture_first)/units+4096;
}
static bool qualified(void *ctx,uint32_t generation)
{
    const struct tdfx3d_experiment *d=ctx;
    return d && generation==d->generation && d->qualified && !d->marker_fresh && !d->lost &&
        (d->claimed || d->parked) && d->shadow_valid && (!d->owner_ready || d->owner_ready(d->memory.ctx)) && d->phase_pass[0] && d->phase_pass[1] &&
        d->phase_pass[2] && d->phase_pass[3];
}
static int validate(void *ctx,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    struct tdfx3d_experiment *d=ctx;
    if (!qualified(d,d->generation)) return -ENODEV;
    if (r[0]->width>d->mode_width || r[0]->height>d->mode_height) return -EOPNOTSUPP;
    if (tdfx3d_h3(d->chip) && (r[0]->kind!=R3D_COLOR565 ||
        (r[3] && r[3]->kind!=R3D_LINEAR565))) return -EOPNOTSUPP;
    if (d->chip==TDFX3D_VSA100 && (r[0]->kind!=R3D_COLOR ||
        (r[3] && r[3]->kind!=R3D_LINEAR_COLOR))) return -EOPNOTSUPP;
    /* No vendor bound for varying nearest addresses/filter/LOD rounding
     * was found. The production envelope is exact constant sampling, also
     * represented by sampling_features==0 in the GL capability contract.
     * Varying planes remain private qualification experiments. */
    for (unsigned first=0;first<q->count;first+=3) if (q->flags&R3D_TEXTURED)
        for (unsigned i=first+1;i<first+3;i++) {
            if (q->vertices[i].rhw!=q->vertices[first].rhw ||
                q->vertices[i].u!=q->vertices[first].u || q->vertices[i].v!=q->vertices[first].v ||
                ((q->flags&R3D_TEXTURE1) && (q->uv1[i][0]!=q->uv1[first][0] || q->uv1[i][1]!=q->uv1[first][1]))) return -EOPNOTSUPP;
        }
    struct tdfx3d_commands image;
    return tdfx3d_encode(d,q,r,&image);
}
static int enter(void *ctx)
{ struct tdfx3d_experiment *d=ctx; return d && d->claimed && !d->parked && qualified(d,d->generation) ? 0 : -ENODEV; }
static int reserve_context(void *ctx)
{ struct tdfx3d_experiment *d=ctx; return d && d->reserve ? d->reserve(d->memory.ctx) : 0; }
static void unreserve_context(void *ctx)
{ struct tdfx3d_experiment *d=ctx; if (d && d->unreserve) d->unreserve(d->memory.ctx); }
static void leave(void *ctx) { (void)ctx; }
static int idle(void *ctx)
{ struct tdfx3d_experiment *d=ctx; return d->lost || !d->restored ? -EIO : 0; }
/* fx-3dquar: the fx-savage3d2 rule (render3d_contained). The 2D owner is
 * charged (and the claims quarantined) only when the last job left the
 * baseline unrestored, overwrote a guard or has no idle/2D proof; otherwise
 * 3D alone is refused (qualification) or lost (run time). */
void tdfx3d_fault(struct tdfx3d_experiment *d,bool charge)
{
    if (!d || d->lost || (d->refused && !charge)) return;
    d->qualified=false;
    d->contained=!charge && render3d_contained(d->dirty,d->guard_offset!=0,!d->unproved);
    enum render3d_fault fault=render3d_fault_decide(d->contained,d->probing);
    if (fault==R3D_FAULT_REFUSED) { d->refused=true; return; }
    d->refused=false; d->lost=true;
    if (fault==R3D_FAULT_CHARGED && d->memory.quarantine) { d->charged=true; d->memory.quarantine(d->memory.ctx); }
}
static void quarantine(void *ctx) { tdfx3d_fault(ctx,false); }
static uint32_t pool(void *ctx) { return ((struct tdfx3d_experiment *)ctx)->texture_bytes; }
static void detach(struct render3d_service *s,void *ctx)
{ struct tdfx3d_experiment *d=ctx; if (d->consumer==s) { d->consumer=0; if (d->detach_notify) d->detach_notify(d->memory.ctx); } }
/* fx-d3d89 round 3: the depth buffers of the family's OpenGL (the Mesa tdfx
 * DRI driver through tdfx_mesa_drm_driver, the GL that gdi32 ranks these caps
 * for: provider.inc query_caps, render3d_filter_caps) at the mode's depth,
 * copied from upstream: Mesa 7.11.2 src/mesa/drivers/dri/tdfx/tdfx_screen.c
 * tdfxFillInModes gives a 16 bpp screen depth 0 or 16 without stencil and a
 * 32 bpp screen depth 0 or 24 with stencil 0 or 8; xf86-video-tdfx
 * src/tdfx_dri.c runs DRI at 32 bpp only above Voodoo3 (the VSA-100), as
 * tdfx_mesa_layout admits (16/16, or 32/24 on Napalm). So a 32 bpp mode on
 * the VSA-100 offers D24S8 and not D16; every other mode D16.
 * fx-d3d89 round 4 (lead decision 2): these are the system OpenGL's formats
 * (system_gl_caps below, the QUERY with CIUKI_R3D_QUERY_SYSTEM_GL that
 * gdi32 ranks pixel formats with), not the native encoder's: the encoder
 * renders D16 only (tdfx3d_layout) and caps advertises just that. */
static uint32_t gl_depth_formats(const struct tdfx3d_experiment *d)
{
    return d->chip==TDFX3D_VSA100 && d->mode_bpp==32 ? CIUKI_R3D_D24S8 : CIUKI_R3D_D16;
}
/* fx-d3d89 round 3 (item 4): the colour buffer of the same GL follows the
 * mode as well: tdfxFillInModes offers cpp 2 (r5g6b5) on a 16 bpp screen,
 * so a 16 bpp mode on the VSA-100 is RGB565, as on the H3 chips. The native
 * encoder's targets are RGB565 on the H3 chips and ARGB8888 on the VSA-100
 * (validate), whatever the mode: encoder_color_formats, round 4. */
static uint32_t gl_color_formats(const struct tdfx3d_experiment *d)
{
    return tdfx3d_h3(d->chip) || d->mode_bpp==16 ? CIUKI_R3D_RGB565 : CIUKI_R3D_ARGB8888;
}
static uint32_t encoder_color_formats(const struct tdfx3d_experiment *d)
{
    return tdfx3d_h3(d->chip) ? CIUKI_R3D_RGB565 : CIUKI_R3D_ARGB8888;
}
/* fx-gap61 (G5): the Mesa tdfx/Glide3 port's DRM module (mesa_owner.c);
 * weak so the 3D fixtures that do not link the port keep a NULL DRM. */
struct drm_driver;
extern const struct drm_driver tdfx_mesa_drm_driver __attribute__((weak));
/* fx-d3d89 round 4 (lead decision 2): the formats of the family's system
 * OpenGL. Where the Mesa port is linked that is Mesa's tdfx driver
 * (gl_depth_formats, gl_color_formats); without it, the encoder's. */
static void system_gl_caps(void *ctx,struct ciuki_r3d_caps *out)
{
    const struct tdfx3d_experiment *d=ctx;
    if (!&tdfx_mesa_drm_driver) return;
    out->depth_formats=gl_depth_formats(d); out->color_formats=gl_color_formats(d);
}
static void caps(void *ctx,struct ciuki_r3d_caps *out)
{
    struct tdfx3d_experiment *d=ctx;
    *out=(struct ciuki_r3d_caps){.version=CIUKI_R3D_VERSION,.generation=d->generation};
    if (!qualified(d,d->generation)) return;
    *out=(struct ciuki_r3d_caps){.version=CIUKI_R3D_VERSION,.generation=d->generation,
        .features=tdfx3d_backend_chip(d->chip)->features,.max_size=R3D_MAX_SIZE,.max_width=d->mode_width,.max_height=d->mode_height,
        .max_vertices=R3D_VERTICES,.max_pixel_work=4*d->mode_width*d->mode_height,
        .texture_units=tdfx3d_tmus(d->chip),.texture_bytes=d->texture_bytes,.max_texture_size=256,
        .depth_formats=CIUKI_R3D_D16,.color_formats=encoder_color_formats(d),
        .texture_formats=CIUKI_R3D_RGB565|CIUKI_R3D_ARGB4444|
            (d->chip==TDFX3D_VSA100 ? CIUKI_R3D_ARGB8888|(1u<<R3D_RGBA8888) : 0),
        .depth_functions=255,.alpha_functions=255,
        .blend_factors=d->chip==TDFX3D_VSA100 ? (1u<<R3D_ONE)|(1u<<R3D_ZERO) : 0xffu,
        .combine_modes=(1u<<R3D_MODULATE)|(1u<<R3D_REPLACE),.filters=1u<<R3D_NEAREST};
}
static int execute(void *ctx,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{ return tdfx3d_experiment_run(ctx,q,r); }
#define TDFX3D_BACKEND(mask) {.drm=&tdfx_mesa_drm_driver,.features=(mask),.qualified=qualified, \
        .layout=tdfx3d_layout,.validate=validate,.enter=enter,.leave=leave, \
        .execute=execute, \
        .idle=idle,.quarantine=quarantine,.max_size=R3D_MAX_SIZE,.texture_pool_bytes=pool, \
        .query_caps=caps,.system_gl_caps=system_gl_caps,.detach=detach,.attach=tdfx3d_owner_attach,.reserve=reserve_context,.unreserve=unreserve_context, \
        .recover_service=tdfx3d_owner_recover,.admission_pending=tdfx3d_owner_pending}
const struct render3d_backend *tdfx3d_backend(void)
{
    static const struct render3d_backend b=TDFX3D_BACKEND(TDFX3D_FEATURES);
    return &b;
}
/* fx-tdfxold: Banshee has one TMU, so the second texture stage is not a
 * hardware feature (render3d.c runtime filter, wire capability mask). */
const struct render3d_backend *tdfx3d_backend_chip(enum tdfx3d_chip chip)
{
    static const struct render3d_backend single=TDFX3D_BACKEND(TDFX3D_FEATURES&~R3D_TEXTURE1);
    return tdfx3d_tmus(chip)==1 ? &single : tdfx3d_backend();
}
