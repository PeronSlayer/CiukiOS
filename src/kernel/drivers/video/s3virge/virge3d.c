/* S3d CPU MMIO candidate. See f7-family-s3-virge.md for register citations
 * and explicit restrictions. Never nominated as qualified without an owner.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "virge3d.h"
/* fx-trust-hw: off by default (diagnostics only), as savage3d_precision_gate. */
bool virge3d_precision_gate;

uint32_t virge3d_rgb565(uint32_t p)
{
    unsigned r=(p>>19)&31,g=(p>>10)&63,b=(p>>3)&31;
    return 0xff000000u|((r*8+r/4)<<16)|((g*4+g/16)<<8)|(b*8+b/4);
}
static unsigned bpp(const struct render3d_resource *r)
{ return r->kind==R3D_D16 ? 2 : r->kind==R3D_TEXTURE ? 4 : 3; }
static uint32_t pitch(const struct render3d_resource *r)
{ return (r->width*bpp(r)+7)&~7u; }
static uint32_t storage(const struct render3d_resource *r)
{ return (pitch(r)*r->height+4095)&~4095u; }
static int layout(void *ctx,struct render3d_resource *r)
{
    (void)ctx;
    if (!r || !r->width || !r->height || r->width>1024 || r->height>1024 ||
        r->kind>R3D_LINEAR_COLOR || r->kind<R3D_COLOR) return -EOPNOTSUPP;
    if (r->kind==R3D_TEXTURE && (render3d_texture_shape(r) || r->levels!=1 ||
        r->format!=R3D_RGB565 || r->width!=r->height || r->width<2 || r->width>256)) return -EOPNOTSUPP;
    r->reserved=storage(r)+2*V3D_PAGE;
    return 0;
}
static bool qualified(void *ctx,uint32_t g)
{
    const struct virge3d_device *d=ctx;
    return d && g && d->generation==g && d->device==0x5631 && !d->lost &&
        d->qualified && d->fullsize_qualified && d->precision_qualified;
}
static int extent(const struct virge3d_device *d,const struct render3d_resource *r)
{
    struct render3d_resource check=*r;
    if (layout(0,&check) || !r->shadow || r->reserved!=check.reserved ||
        !r->offset || (r->offset&4095) || r->offset<d->heap.first ||
        (uint64_t)r->offset+r->reserved>(uint64_t)d->heap.first+d->heap.bytes ||
        r->bytes!=r->width*r->height*(r->kind==R3D_D16 ? 2u : 4u) ||
        r->pitch!=r->width*(r->kind==R3D_D16 ? 2u : 4u)) return -EOPNOTSUPP;
    return 0;
}
/* The restricted coverage proof avoids exact diagonal sample ties: integral
 * right triangle, vertical left/horizontal top edges, width=2*height. */
static int shape(const struct render3d_request *q,unsigned order[3])
{
    if (!q->count) return 0;
    if (q->count!=3) return -EOPNOTSUPP;
    for (unsigned a=0;a<3;a++) {
        unsigned b=(a+1)%3,c=(a+2)%3;
        if (q->vertices[b].x==q->vertices[a].x && q->vertices[c].y==q->vertices[a].y) {
            order[0]=b; order[1]=c; order[2]=a; break;
        }
        if (a==2) return -EOPNOTSUPP;
    }
    const struct render3d_vertex *bottom=&q->vertices[order[0]],*right=&q->vertices[order[1]],*top=&q->vertices[order[2]];
    if (top->x<65536 || top->y<65536 || bottom->y<=top->y || right->x<=top->x ||
        (int64_t)right->x-top->x>64*65536 ||
        (int64_t)right->x-top->x!=2*((int64_t)bottom->y-top->y)) return -EOPNOTSUPP;
    for (unsigned i=0;i<3;i++) {
        const struct render3d_vertex *v=&q->vertices[i];
        if ((v->x&65535) || (v->y&65535) || v->x>1024*65536 || v->y>1024*65536 ||
            v->x<0 || v->y<0 || v->z>65535 || v->z!=top->z || !v->rhw || v->rhw>256*65536u)
            return -EOPNOTSUPP;
        if ((q->flags&R3D_TEXTURED) && (v->u<0 || v->v<0 || v->u>=65536 || v->v>=65536 ||
            v->u!=top->u || v->v!=top->v)) return -EOPNOTSUPP;
    }
    return 0;
}
static uint32_t pair(int a,int b)
{ return ((uint32_t)(uint16_t)a<<16)|(uint16_t)b; }
int virge3d_encode(const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS],
                   struct virge3d_word words[V3D_WORDS],unsigned *count)
{
    if (!q || !r || !words || !count || !r[0] || q->flags&~R3D_FEATURES || render3d_validate_state(q)) return -EOPNOTSUPP;
    *count=0;
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) {
        struct render3d_resource check=*r[i];
        if (layout(0,&check)) return -EOPNOTSUPP;
    }
    if (q->count>3 || q->count%3 || q->state.alpha_test ||
        (q->state.blend && (q->state.source!=R3D_SRC_ALPHA || q->state.destination!=R3D_INV_SRC_ALPHA)) ||
        ((q->flags&R3D_TEXTURED) && (q->state.blend || !r[2] || r[2]->kind!=R3D_TEXTURE ||
            r[2]->format!=R3D_RGB565 || r[2]->levels!=1 ||
            q->state.sampler[0].combine!=R3D_REPLACE || q->state.sampler[0].filter!=R3D_NEAREST ||
            q->state.sampler[0].repeat_u || q->state.sampler[0].repeat_v))) return -EOPNOTSUPP;
    if ((q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE)) && !r[1]) return -EOPNOTSUPP;
    unsigned order[3]={0};
    if (shape(q,order)) return -EOPNOTSUPP;
    if (!q->count) return 0;
    const struct render3d_vertex *a=&q->vertices[order[0]],*b=&q->vertices[order[1]],*c=&q->vertices[order[2]];
    unsigned height=(unsigned)(a->y-c->y)/65536,width=(unsigned)(b->x-c->x)/65536;
    if (a->y>(int64_t)r[0]->height*65536 || b->x>(int64_t)r[0]->width*65536 ||
        (uint64_t)width*height>65536) return -EOPNOTSUPP;
    static const unsigned compare[8]={4,0,7,2,6,1,5,3};
    uint32_t command=0x8000000au; /* 3D, clipping, RGB888, no autoexecute */
    if (q->flags&R3D_DEPTH_TEST) command|=compare[q->state.depth_func]<<20;
    else command|=7u<<20;
    if (!(q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE))) command|=3u<<24;
    if (q->flags&R3D_DEPTH_WRITE) command|=1u<<23;
    if (q->state.blend) command|=3u<<18;
    if (q->flags&R3D_TEXTURED) command|=(2u<<27)|(4u<<12);
    unsigned n=0;
#define EMIT(reg_, value_) do { words[n++]=(struct virge3d_word){reg_,value_}; } while (0)
    EMIT(0xb4d4,r[1] ? r[1]->offset+V3D_PAGE : 0);
    EMIT(0xb4d8,r[0]->offset+V3D_PAGE);
    EMIT(0xb4dc,r[0]->width-1); EMIT(0xb4e0,r[0]->height-1);
    EMIT(0xb4e4,(pitch(r[0])<<16)|((q->flags&R3D_TEXTURED) ? pitch(r[2]) : 0));
    EMIT(0xb4e8,r[1] ? pitch(r[1]) : 0);
    EMIT(0xb4ec,(q->flags&R3D_TEXTURED) ? r[2]->offset+V3D_PAGE : 0);
    if (q->flags&R3D_TEXTURED) {
        unsigned s=0; while ((1u<<s)<r[2]->width) s++;
        command|=s<<8;
    }
    for (unsigned reg=0xb504;reg<=0xb538;reg+=4) {
        uint32_t value=0;
        if ((q->flags&R3D_TEXTURED) && (reg==0xb534 || reg==0xb538))
            value=(uint32_t)(reg==0xb534 ? a->v : a->u)*r[2]->width*8;
        EMIT(reg,value);
    }
    int delta_x[4],delta_y[4],start[4];
    for (unsigned i=0;i<4;i++) {
        unsigned shift=i*8;
        int ca=(a->color>>shift)&255,cb=(b->color>>shift)&255,cc=(c->color>>shift)&255;
        if (q->state.flat) ca=cb=cc=(q->flat_color[0]>>shift)&255;
        delta_x[i]=(cb-cc)*128/(int)width;
        delta_y[i]=(cc-ca)*128/(int)height;
        start[i]=ca*128+delta_y[i]/2;
    }
    EMIT(0xb53c,pair(delta_x[1],delta_x[0])); EMIT(0xb540,pair(delta_x[3],delta_x[2]));
    EMIT(0xb544,pair(delta_y[1],delta_y[0])); EMIT(0xb548,pair(delta_y[3],delta_y[2]));
    EMIT(0xb54c,pair(start[1],start[0])); EMIT(0xb550,pair(start[3],start[2]));
    EMIT(0xb554,0); EMIT(0xb558,0); EMIT(0xb55c,a->z*32768u);
    EMIT(0xb560,0); EMIT(0xb564,(uint32_t)b->x*16-524288u);
    EMIT(0xb568,width*1048576u/height);
    EMIT(0xb56c,(uint32_t)a->x*16-524288u+width*524288u/height);
    EMIT(0xb570,0); EMIT(0xb574,(uint32_t)a->x*16-524288u);
    EMIT(0xb578,(uint32_t)a->y/65536-1);
    EMIT(0xb57c,0x80000000u|(height<<16));
    EMIT(V3D_CMD,command);
#undef EMIT
    *count=n;
    return 0;
}
static int validate(void *ctx,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    struct virge3d_device *d=ctx;
    if (!d || !q || !r || d->lost || d->device!=0x5631 || !d->generation ||
        !d->heap.first || (d->heap.first&4095) || (d->heap.bytes&4095) ||
        d->heap.bytes<256*1024 || (uint64_t)d->heap.first+d->heap.bytes>V3D_LIMIT ||
        !r[0] || r[0]->kind!=R3D_COLOR || q->clear_depth>65535 ||
        (q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_CLEAR_DEPTH) && (!r[1] || r[1]->kind!=R3D_D16)) ||
        (q->flags&R3D_COPY && (!r[3] || r[3]->kind!=R3D_LINEAR_COLOR))) return -EOPNOTSUPP;
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) {
        if (i==4 || extent(d,r[i])) return -EOPNOTSUPP;
        if (i!=2 && (r[i]->width!=r[0]->width || r[i]->height!=r[0]->height)) return -EOPNOTSUPP;
        for (unsigned j=0;j<i;j++) if (r[j] &&
            (uint64_t)r[j]->offset+r[j]->reserved>r[i]->offset &&
            (uint64_t)r[i]->offset+r[i]->reserved>r[j]->offset) return -EOPNOTSUPP;
    }
    struct virge3d_word words[V3D_WORDS]; unsigned n;
    return virge3d_encode(q,r,words,&n);
}
/* fx-3dquar: the fx-savage3d2 rule (render3d_contained). The 2D owner is
 * charged only when the job left 3D registers unrestored (a faulting engine
 * is never blindly restored), overwrote a guard, has no idle proof, or the
 * 2D check failed; otherwise 3D alone is refused (probe) or lost. */
void virge3d_fault(struct virge3d_device *d,bool charge)
{
    if (!d || d->lost || (d->refused && !charge)) return;
    d->qualified=d->fullsize_qualified=d->precision_qualified=false;
    d->contained=!charge && render3d_contained(d->dirty,d->guard_offset!=0,!d->unproved);
    enum render3d_fault fault=render3d_fault_decide(d->contained,d->probing);
    if (fault==R3D_FAULT_REFUSED) { d->refused=true; return; }
    d->refused=false; d->lost=true;
    if (fault==R3D_FAULT_CHARGED && d->io.quarantine) { d->charged=true; d->io.quarantine(d->io.ctx); }
}
static void quarantine(void *ctx) { virge3d_fault(ctx,false); }
static int wait_for(struct virge3d_device *d,bool idle)
{
    uint64_t start=d->io.now(d->io.ctx);
    for (unsigned n=0;n<4096;n++) {
        uint32_t status=d->io.read(d->io.ctx,0x8504);
        if (status==UINT32_MAX) return -EIO;
        if (idle ? (status&0x3f00)==0x3000 : ((status>>8)&31)>=1) return 0;
        if (d->io.now(d->io.ctx)-start>=20000) break;
    }
    return -ETIMEDOUT;
}
static int write_word(struct virge3d_device *d,uint32_t reg,uint32_t v)
{
    int e=wait_for(d,false);
    if (!e) { d->io.write(d->io.ctx,reg,v); d->packets++; }
    return e;
}
/* Reserved read bits are undefined, and the databook permits only zero
 * writes to them. Restore documented fields, compare only those fields.
 * Start-register sign bits must also be zero (section 19.4). */
static uint32_t register_mask(uint32_t reg)
{
    switch (reg) {
    case 0xb4d4: case 0xb4d8: case 0xb4ec: return 0x003ffff8;
    case 0xb4dc: case 0xb4e0: return 0x07ff07ff;
    case 0xb4e4: return 0x0ff80ff8;
    case 0xb4e8: return 0x00000ff8;
    case 0xb504: case 0xb508: return 0x000fffff;
    case 0xb514: case 0xb530: case 0xb534: case 0xb538:
    case 0xb55c: case 0xb564: case 0xb56c: case 0xb574: return 0x7fffffff;
    case 0xb54c: case 0xb550: return 0x7fff7fff;
    case 0xb578: return 0x000007ff;
    case 0xb57c: return 0x87ff07ff;
    default: return UINT32_MAX;
    }
}
static uint32_t required_zero(uint32_t reg)
{
    switch (reg) {
    case 0xb514: case 0xb530: case 0xb534: case 0xb538:
    case 0xb55c: case 0xb564: case 0xb56c: case 0xb574: return 0x80000000;
    case 0xb54c: case 0xb550: return 0x80008000;
    default: return 0;
    }
}
static bool restorable_command(uint32_t command)
{
    unsigned op=(command>>27)&15;
    /* NOP or documented 3D operations only. Reserved field encodings are
     * unsafe to re-emit even when the saved command uses autoexecute. */
    if (op!=0 && op!=1 && op!=2 && op!=5 && op!=6 && op!=8 && op!=15) return false;
    if (((command>>2)&7)>2 || ((command>>8)&15)>9 ||
        ((command>>12)&7)==7 || ((command>>15)&3)==3) return false;
    return (command&1) || op==15;
}
static int enter(void *ctx)
{
    struct virge3d_device *d=ctx;
    if (!d || d->lost || d->locked || !d->io.read || !d->io.write || !d->io.now ||
        !d->io.read_memory || !d->io.write_memory || !d->io.enter || !d->io.leave) return -ENODEV;
    int e=d->io.enter(d->io.ctx);
    if (!e) d->locked=true;
    return e;
}
static void leave(void *ctx)
{
    struct virge3d_device *d=ctx;
    if (d && d->locked) { d->locked=false; d->io.leave(d->io.ctx); }
}
static int idle(void *ctx)
{
    struct virge3d_device *d=ctx;
    if (!d || d->lost || !d->locked) return -EIO;
    int e=wait_for(d,true);
    if (e) d->unproved=true;
    return e;
}
static int guards(struct virge3d_device *d,const struct render3d_resource *r,bool initialize)
{
    uint8_t bytes[128]; memset(bytes,0xa7,sizeof(bytes));
    for (unsigned side=0;side<2;side++) for (unsigned n=0;n<V3D_PAGE;n+=sizeof(bytes)) {
        uint32_t at=r->offset+(side ? r->reserved-V3D_PAGE : 0)+n;
        int e=initialize ? d->io.write_memory(d->io.ctx,at,bytes,sizeof(bytes)) :
            d->io.read_memory(d->io.ctx,at,bytes,sizeof(bytes));
        if (e) return e;
        if (!initialize) for (unsigned i=0;i<sizeof(bytes);i++) if (bytes[i]!=0xa7) {
            d->guard_offset=at+i; return -EIO;
        }
    }
    return 0;
}
static int upload(struct virge3d_device *d,const struct render3d_resource *r)
{
    uint8_t row[3072];
    for (unsigned y=0;y<r->height;y++) {
        memset(row,0,pitch(r));
        for (unsigned x=0;x<r->width;x++) {
            if (r->kind==R3D_D16) memcpy(row+x*2,(const uint8_t *)r->shadow+(y*r->width+x)*2,2);
            else {
                uint32_t p=((const uint32_t *)r->shadow)[y*r->width+x];
                if (r->kind!=R3D_TEXTURE) p=virge3d_rgb565(p);
                memcpy(row+x*bpp(r),&p,bpp(r));
            }
        }
        int e=d->io.write_memory(d->io.ctx,r->offset+V3D_PAGE+y*pitch(r),row,pitch(r));
        if (e) return e;
    }
    return 0;
}
/* RGB565 is an attachment conversion, not a guessed engine command bit. */
static int download(struct virge3d_device *d,const struct render3d_resource *r)
{
    uint8_t row[3072];
    for (unsigned y=0;y<r->height;y++) {
        int e=d->io.read_memory(d->io.ctx,r->offset+V3D_PAGE+y*pitch(r),row,pitch(r));
        if (e) return e;
        for (unsigned x=0;x<r->width;x++) {
            if (r->kind==R3D_D16) memcpy((uint8_t *)r->shadow+(y*r->width+x)*2,row+x*2,2);
            else {
                uint32_t p=0; memcpy(&p,row+x*3,3);
                ((uint32_t *)r->shadow)[y*r->width+x]=virge3d_rgb565(p);
            }
        }
    }
    return 0;
}
static int execute(void *ctx,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    struct virge3d_device *d=ctx;
    int e=validate(ctx,q,r); if (e) return e;
    if (!d->locked || d->lost || d->refused) return -EIO;
    struct virge3d_word words[V3D_WORDS]; unsigned n=0;
    e=virge3d_encode(q,r,words,&n); if (e) return e;
    d->unproved=false;
    uint32_t saved[V3D_WORDS],saved_command=d->io.read(d->io.ctx,V3D_CMD);
    if (saved_command==UINT32_MAX) { d->unproved=true; quarantine(d); return -EIO; }
    if (!restorable_command(saved_command))
        return -EOPNOTSUPP; /* restoring this command could trigger a draw */
    if ((e=wait_for(d,true))) { d->unproved=true; quarantine(d); return e; }
    for (unsigned i=0;i<n;i++) {
        uint32_t value=d->io.read(d->io.ctx,words[i].reg);
        if (value==UINT32_MAX) { d->unproved=true; quarantine(d); return -EIO; }
        if (value&required_zero(words[i].reg)) return -EOPNOTSUPP;
        saved[i]=value&register_mask(words[i].reg);
    }
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) {
        e=guards(d,r[i],!r[i]->resident);
        if (e) { quarantine(d); return e; }
    }
    /* Clear/read/copy use guarded CPU transfers. No hidden engine opcodes. */
    if (q->flags&R3D_CLEAR_COLOR) for (unsigned i=0;i<r[0]->width*r[0]->height;i++)
        ((uint32_t *)r[0]->shadow)[i]=virge3d_rgb565(q->clear_color);
    if (q->flags&R3D_CLEAR_DEPTH) for (unsigned i=0;i<r[1]->width*r[1]->height;i++)
        ((uint16_t *)r[1]->shadow)[i]=(uint16_t)q->clear_depth;
    for (unsigned i=0;i<R3D_REFS && !e;i++) if (r[i]) e=upload(d,r[i]);
    bool changed=false;
    if (!e && n) { d->dirty|=VIRGE3D_DIRTY_STATE; e=write_word(d,V3D_CMD,V3D_NOP); changed=true; }
    for (unsigned i=0;i<n && !e;i++) e=write_word(d,words[i].reg,words[i].value);
    if (!e) e=wait_for(d,true);
    /* Do not blindly restore an executing or dead engine on a fault. The
     * retained claim/marker and quarantine are the only safe recovery. */
    if (e) { quarantine(d); return e; }
    if (changed) {
        e=write_word(d,V3D_CMD,V3D_NOP);
        for (unsigned i=0;i<n && !e;i++) if (words[i].reg!=V3D_CMD)
            e=write_word(d,words[i].reg,saved[i]);
        if (!e) e=write_word(d,V3D_CMD,saved_command);
        if (!e) e=wait_for(d,true);
        for (unsigned i=0;i<n && !e;i++) if ((d->io.read(d->io.ctx,words[i].reg)&register_mask(words[i].reg))!=saved[i]) {
            d->failed_reg=words[i].reg; d->expected=saved[i];
            d->actual=d->io.read(d->io.ctx,words[i].reg); e=-EIO;
        }
        if (!e) d->dirty=0; /* rewritten and read back on an idle engine */
    }
    for (unsigned i=0;i<R3D_REFS && !e;i++) if (r[i]) e=guards(d,r[i],false);
    if (e) { quarantine(d); return e; }
    if ((e=download(d,r[0]))) { quarantine(d); return e; }
    if (r[1] && (e=download(d,r[1]))) { quarantine(d); return e; }
    if (q->flags&R3D_COPY) {
        memcpy(r[3]->shadow,r[0]->shadow,r[0]->bytes);
        if ((e=upload(d,r[3]))) { quarantine(d); return e; }
        d->copies++;
    }
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) r[i]->resident=true;
    d->triangles+=q->count/3;
    return 0;
}
/* The real RGB565 attachment owner is still missing for this family.
 * Refuse native use; a fake engine is never a positive reservation producer. */
static int attach(struct render3d_service *s,const struct render3d_host *h,uint32_t g)
{ (void)s; (void)h; (void)g; return -EOPNOTSUPP; }
static void query_caps(void *ctx,struct ciuki_r3d_caps *caps)
{
    (void)ctx; *caps=(struct ciuki_r3d_caps){0};
}
const struct render3d_backend *virge3d_backend(void)
{
    static const struct render3d_backend backend={.features=R3D_FEATURES,
        .qualified=qualified,.layout=layout,.validate=validate,.enter=enter,.leave=leave,
        .execute=execute,.idle=idle,.quarantine=quarantine,.attach=attach,.max_size=1024,
        .query_caps=query_caps,.whole_context_fallback=true};
    return &backend;
}
