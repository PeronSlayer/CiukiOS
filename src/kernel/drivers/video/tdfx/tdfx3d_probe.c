/* Per-boot differential qualification. CPU oracle never supplies GPU pixels.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "tdfx3d.h"
struct scratch { struct render3d_service *s; struct render3d_resource *r[R3D_REFS]; };
static void destroy(struct scratch *p,const struct render3d_host *h)
{
    if (!p->s) return;
    /* Scratch is detached from the possibly running device: all CPU shadows
     * can be freed; physical claims/mappings are retained by the owner. */
    (void)render3d_close(p->s); h->free(h->ctx,p->s); p->s=0;
}
static int create(struct scratch *p,struct tdfx3d_experiment *d,const struct render3d_host *h,
                  unsigned w,unsigned ht,bool hardware)
{
    p->s=h->alloc(h->ctx,sizeof(*p->s)); if (!p->s) return -ENOMEM;
    render3d_init(p->s,h,d->generation,0,0,(struct render3d_extent){0});
    uint32_t context,id;
    int e=render3d_create_context(p->s,1,R3D_SOFTWARE,&context);
    const enum render3d_kind kinds[]={tdfx3d_h3(d->chip) ? R3D_COLOR565 : R3D_COLOR,
        R3D_D16,R3D_TEXTURE,tdfx3d_h3(d->chip) ? R3D_LINEAR565 : R3D_LINEAR_COLOR,R3D_TEXTURE};
    uint16_t pixels[64];
    for (unsigned i=0;i<64;i++) pixels[i]=(i/8<4 ? (i%8<4 ? 0xf38b : 0xfc57) : (i%8<4 ? 0xf6d4 : 0xfbea));
    uint32_t at=d->heap.first,tex=d->texture_first;
    for (unsigned i=0;!e && i<R3D_REFS;i++) {
        if (i==2 || i==4) {
            struct render3d_texture_desc t={.format=R3D_ARGB4444,.width=8,.height=8,.levels=1,
                .image={{pixels,sizeof(pixels),16}}};
            e=render3d_create_texture(p->s,1,context,&t,&id);
        } else e=render3d_create_resource(p->s,1,context,kinds[i],w,ht,0,0,&id);
        if (e) break;
        p->r[i]=&p->s->contexts[0].resources[i];
        if (hardware) {
            struct render3d_resource *r=p->r[i];
            r->hardware=true;
            e=tdfx3d_layout(d,r); if (e) break;
            r->offset=i==2 || i==4 ? tex : at;
            if (i==2 || i==4) tex+=r->reserved; else at+=r->reserved;
            if ((i==2 || i==4) ? tex>d->texture_first+d->texture_bytes : at>d->texture_first) e=-ENOMEM;
        }
    }
    if (e) destroy(p,h);
    return e;
}
static int compare(struct tdfx3d_experiment *d,const struct scratch *gpu,const struct scratch *cpu,bool oracle)
{
    /* Q1/Q2/Q3 raster differences are diagnostics by default. */
    for (unsigned i=0;i<R3D_REFS;i++) if (i!=2 && i!=4) {
        const struct render3d_resource *a=gpu->r[i],*b=cpu->r[i];
        for (unsigned n=0;n<a->width*a->height;n++) {
            if (n && n%(a->width*4)==0) {
                int e=r3d_probe_checkpoint(d->qualification); if (e) return e;
                if (d->yield) d->yield(d->memory.ctx);
            }
            if (i==1) {
                d->actual=((const uint16_t *)a->shadow)[n]; d->expected=((const uint16_t *)b->shadow)[n];
                int delta=(int)d->actual-(int)d->expected;
                if (delta < -1 || delta>1) { if (oracle) return -EIO; d->oracle_mismatches++; }
            } else {
                d->actual=((const uint32_t *)a->shadow)[n]; d->expected=((const uint32_t *)b->shadow)[n];
                for (unsigned shift=0;shift<32;shift+=8) {
                    int a=(d->actual>>shift)&255,b=(d->expected>>shift)&255;
                    if (tdfx3d_h3(d->chip) && shift<24) { unsigned bits=shift==8 ? 2 : 3; a>>=bits; b>>=bits; }
                    if (a-b < -1 || a-b>1) { if (oracle) return -EIO; d->oracle_mismatches++; break; }
                }
            }
            d->samples++;
        }
    }
    return 0;
}
int tdfx3d_qualify(struct tdfx3d_experiment *d,const struct render3d_host *host)
{
    if (!d || !host || !host->alloc || !host->free || !host->now_us || !d->claimed ||
        !d->marker_fresh || !d->shadow_valid || d->lost || d->locked || d->probing ||
        !d->mode_width || !d->mode_height || d->mode_width>R3D_MAX_SIZE || d->mode_height>R3D_MAX_SIZE) return -ENODEV;
    d->qualified=false; memset(d->phase_pass,0,sizeof(d->phase_pass)); d->samples=0; d->probing=true;
    d->oracle_mismatches=0;
    struct render3d_request *q=host->alloc(host->ctx,sizeof(*q));
    if (!q) { d->probing=false; return -ENOMEM; }
    uint64_t start=host->now_us(host->ctx);
    int e=0;
    for (unsigned phase=0;!e && phase<3;phase++) {
        struct scratch gpu={0},cpu={0};
        unsigned w=phase ? d->mode_width : 64,h=phase ? d->mode_height : 64;
        d->qualification_phase=phase+1;
        uint64_t phase_start=host->now_us(host->ctx);
        e=r3d_probe_gate(d->qualification,phase==0 ? "Q1" : phase==1 ? "Q2" : "Q3");
        if (!e) e=create(&gpu,d,host,w,h,true);
        if (!e) e=create(&cpu,d,host,w,h,false);
        unsigned scenes=phase==0 ? 2 : phase==1 ? 4 : 23;
        for (unsigned scene=0;!e && scene<scenes;scene++) {
            uint64_t now=host->now_us(host->ctx);
            if (now<start || now-start>5000000u) { e=-ETIMEDOUT; break; }
            memset(q,0,sizeof(*q));
            q->flags=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY;
            q->target=gpu.r[0]->handle; q->depth=gpu.r[1]->handle; q->copy_target=gpu.r[3]->handle;
            q->clear_color=0xff204060; q->clear_depth=65535; q->count=3;
            q->vertices[0]=(struct render3d_vertex){0,0,12000,65536,0xff4080c0,8192,8192};
            q->vertices[1]=(struct render3d_vertex){(int32_t)(w<<16),0,12000,65536,0xffc04080,57344,8192};
            q->vertices[2]=(struct render3d_vertex){0,(int32_t)(h<<16),12000,65536,0xff80c040,8192,57344};
            q->state.depth_func=R3D_LESS;
            if (scene) { q->flags|=R3D_TEXTURED; q->texture=gpu.r[2]->handle; }
            /* fx-tdfxold: Banshee has no second TMU; its Q2/Q3 scenes keep
             * the single-unit texture (the encoder refuses TEXTURE1 there). */
            if (scene>=2 && tdfx3d_tmus(d->chip)==2) {
                q->flags|=R3D_TEXTURE1; q->texture1=gpu.r[4]->handle;
                for (unsigned i=0;i<3;i++) { q->uv1[i][0]=q->vertices[i].u; q->uv1[i][1]=q->vertices[i].v; }
            }
            if (phase==2) {
                if (scene>=3 && scene<=10) q->state.depth_func=scene-3;
                if (scene==11) { q->state.alpha_test=1; q->state.alpha_func=R3D_ALWAYS; }
                if (scene==12) { q->state.blend=1; q->state.source=R3D_ONE; q->state.destination=R3D_ZERO; }
                if (scene==13) for (unsigned unit=0;unit<2;unit++) {
                    q->state.sampler[unit].repeat_u=q->state.sampler[unit].repeat_v=1;
                    for (unsigned i=0;i<3;i++) { q->vertices[i].u-=65536; q->uv1[i][0]-=65536; }
                }
                /* Q3 explicitly measures refusal of the unqualified filters,
                 * mip chains, destination alpha and combiners before writes. */
                if (scene>=14) {
                    q->state.sampler[0].filter=scene<18 ? scene-13 : R3D_NEAREST;
                    if (scene==18) q->state.sampler[0].combine=R3D_ADD;
                    if (scene==19) q->state.sampler[0].combine=R3D_DECAL;
                    if (scene==20) { q->state.blend=1; q->state.source=R3D_DST_ALPHA; }
                    if (scene==21) q->vertices[0].u=5*65536;
                    if (scene==22) q->vertices[0].rhw=256;
                    struct tdfx3d_commands image;
                    uint64_t writes=d->register_writes,uploads=d->uploads;
                    if (!tdfx3d_encode(d,q,gpu.r,&image) || writes!=d->register_writes || uploads!=d->uploads) e=-EIO;
                    continue;
                }
            }
            if (scene==3 && phase==1) q->vertices[0].rhw=32768;
            struct render3d_resource *gr[R3D_REFS],*cr[R3D_REFS];
            for (unsigned i=0;i<R3D_REFS;i++) {
                gr[i]=(i==2 && !q->texture) || (i==4 && !q->texture1) ? 0 : gpu.r[i];
                cr[i]=gr[i] ? cpu.r[i] : 0;
            }
            e=r3d_probe_scalar(d->qualification,q,cr,host);
            if (e) break;
            e=tdfx3d_experiment_run(d,q,gr);
            if (!e) e=compare(d,&gpu,&cpu,tdfx3d_precision_gate);
            if (host->yield) host->yield(host->ctx);
        }
        destroy(&cpu,host); destroy(&gpu,host);
        if (!e) d->phase_pass[phase]=true;
        if (d->record_phase) {
            uint64_t end=host->now_us(host->ctx);
            d->record_phase(d->memory.ctx,phase+1,e,end>=phase_start ? end-phase_start : 0);
        }
    }
    /* fx-3dquar: still probing, so a failure the last job contained (a
     * restored numeric mismatch included) is a refusal with 2D kept. */
    if (e && !d->lost) tdfx3d_fault(d,false);
    host->free(host->ctx,q); d->probing=false;
    if (!e) d->qualification_phase=4;
    return e;
}
