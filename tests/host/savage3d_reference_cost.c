/* Actual qualification scenes and scalar code. LLVM lowering in the runner
 * routes i64 division through the kernel helper, as i386 does. No GPU model
 * or host timing is passed off as T23 throughput. GPL-2.0-only. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../src/kernel/drivers/video/s3savage/savage3d.c"
void cost_reset(void);
void cost_report(unsigned, unsigned, unsigned, unsigned);
uint64_t cost_calls(void);
static struct render3d_request request;
struct resume_model {
    uint64_t us, start, maximum;
    unsigned slices, frames;
};
static uint64_t resume_now(void *ctx)
{
    struct resume_model *m=ctx;
    /* Force the real raster's 1 ms cursor path on every clock check. */
    m->us+=1000; return m->us;
}
static int resume_pause(void *ctx)
{
    struct resume_model *m=ctx;
    m->us+=1171; /* img25 640x480 mean explicit scheduler wait */
    m->frames++; return 0;
}
static int resume_slice(void *ctx,enum savage3d_probe_work_kind kind,bool begin)
{
    struct resume_model *m=ctx;
    assert(kind==SAVAGE3D_PROBE_REFERENCE);
    if (begin) m->start=m->us;
    else {
        uint64_t elapsed=m->us-m->start;
        assert(elapsed<SAVAGE3D_PROBE_PHASE_US);
        if (elapsed>m->maximum) m->maximum=elapsed;
        m->slices++;
    }
    return 0;
}
static void resources(struct render3d_resource storage[R3D_REFS],
                      struct render3d_resource *r[R3D_REFS],unsigned w,unsigned h,unsigned format)
{
    for (unsigned i=0;i<R3D_REFS;i++) {
        r[i]=&storage[i];
        *r[i]=(struct render3d_resource){.width=w,.height=h,.pitch=w*4,.bytes=w*h*4,
            .kind=i==1 ? (format==1 ? R3D_D24S8 : R3D_D16) :
                format==2 ? R3D_COLOR565 : R3D_COLOR};
        if (i==1 && format!=1) { r[i]->pitch=w*2; r[i]->bytes=w*h*2; }
        if (i==2 || i==4) {
            unsigned base=i==2 ? 256 : 128;
            *r[i]=(struct render3d_resource){.width=base,.height=base,.pitch=base*4,
                .kind=R3D_TEXTURE,.format=R3D_ARGB8888,.levels=i==2 ? 9 : 8};
            for (unsigned level=0,side=base;level<r[i]->levels;level++,side=side>1 ? side/2 : 1) {
                r[i]->level_offset[level]=r[i]->bytes; r[i]->bytes+=side*side*4;
            }
        }
        r[i]->shadow=calloc(1,r[i]->bytes); assert(r[i]->shadow);
        if (i==2 || i==4) for (unsigned level=0;level<r[i]->levels;level++) {
            unsigned side=r[i]->width>>level; if (!side) side=1;
            uint32_t *p=(void *)((uint8_t *)r[i]->shadow+r[i]->level_offset[level]);
            /* fx-t31: the owner's seamless triangle-wave ramps (gate_ramp). */
            for (unsigned y=0;y<side;y++) for (unsigned x=0;x<side;x++) {
                unsigned tx=x*64/side,ty=y*64/side;
                unsigned rx=side<8 ? 16 : tx<32 ? tx : 64-tx,ry=side<8 ? 16 : ty<32 ? ty : 64-ty;
                p[y*side+x]=0xff000000u|((96+rx+level*4)<<16)|((112+ry+level*4)<<8)|(128+level*4+i);
            }
        }
    }
}
/* fx-t34 (T23 img34): the precision oracle's work on the T23's own words.
 * With MAX D LEVEL 15 the chip read the level-2 texels of the stage-0 ramp
 * (the img34 precision profiles); its 1024x768 refusal was phase 1 at
 * 227:0, red 0x24, after 210847 compare slices (16 oracle steps each,
 * 3.37M steps, 20.5 s of CPU) under the fx-t31 position allowance, and
 * img31c's, before it, at 0:0 with ff040d00. The chip here is the scalar
 * reference with stage 0's level 0 replaced by its level-2 texels (point
 * lookup), which reproduces both; "exact" is the reference itself (dMax 0). */
static struct precision_counter { unsigned checkpoints; } counter;
static int count_checkpoint(void *ctx) { ((struct precision_counter *)ctx)->checkpoints++; return 0; }
static uint64_t frozen_now(void *ctx) { (void)ctx; return 0; }
static void precision_t23(bool level2)
{
    const unsigned w=1024,h=768;
    struct render3d_resource gate[R3D_REFS],chip_storage[R3D_REFS],*r[R3D_REFS],*chip[R3D_REFS];
    resources(gate,r,w,h,0); resources(chip_storage,chip,w,h,0);
    struct savage3d_device d={0};
    assert(!precision_scene(&d,&request,r,0));
    assert(!precision_scene(&d,&request,chip,0));
    if (level2) {
        struct render3d_resource *t=chip[2];
        uint32_t *base=t->shadow,*level=(void *)((uint8_t *)t->shadow+t->level_offset[2]);
        for (unsigned y=0;y<256;y++) for (unsigned x=0;x<256;x++) base[y*256+x]=level[(y/4)*64+x/4];
    }
    struct render3d_host host={.now_us=frozen_now};
    struct render3d_job job={0};
    while (!render3d_scalar_sample_slice(&request,chip,&job,&host)) {}
    const uint32_t *a=chip[0]->shadow; const uint16_t *az=chip[1]->shadow;
    struct precision_work work={.ctx=&counter,.checkpoint=count_checkpoint};
    unsigned refused=w,max_pixel=0; uint32_t word=0;
    cost_reset();
    bool capped=false;
    for (unsigned x=0;x<w && refused==w;x++) {
        unsigned start=work.steps;
#ifndef FX_T34_BEFORE
        work.pixel_start=start; work.pixel_cap=PRECISION_PIXEL_STEPS;
#endif
        if (!precision_pixel_controlled(&request,r,x,0,a[x],az[x],CIUKI_R3D_SAMPLE_DELTA_Q16,CIUKI_R3D_FILTER_FRACTION_BITS,&work)) {
            refused=x; word=a[x];
        }
        if (work.steps-start>max_pixel) max_pixel=work.steps-start;
    }
#ifndef FX_T34_BEFORE
    capped=work.capped;
#endif
    printf("PRECISION model=%s width=%u refused_x=%u actual=%08x steps=%u max_pixel_steps=%u capped=%u divides=%llu\n",
        level2 ? "t23_level2" : "exact",w,refused==w ? 9999 : refused,word,work.steps,max_pixel,capped,
        (unsigned long long)cost_calls());
    for (unsigned i=0;i<R3D_REFS;i++) { free(r[i]->shadow); free(chip[i]->shadow); }
}
int main(void)
{
    const unsigned sizes[][2]={{640,480},{1024,768},{800,600}};
    uint32_t hash=2166136261u;
    for (unsigned mode=0;mode<3;mode++) for (unsigned format=0;format<3;format++) {
        unsigned w=sizes[mode][0],h=sizes[mode][1];
        struct render3d_resource storage[R3D_REFS],*r[R3D_REFS];
        resources(storage,r,w,h,format);
        for (unsigned phase=0;phase<4;phase++) {
            fullsize_scene(&request,w,h,phase);
            if (format==1) {
                request.clear_depth=0xffffff;
                for (unsigned i=0;i<request.count;i++) request.vertices[i].z*=256;
                if (!phase) { request.flags|=R3D_CLEAR_STENCIL; request.stencil.write_mask=255; }
            }
            struct resume_model model={0};
            struct savage3d_device d={.probe_ctx=&model,.probe_checkpoint=resume_pause,.probe_slice=resume_slice};
            struct render3d_host host={.ctx=&model,.now_us=resume_now};
            cost_reset();
            assert(!fullsize_reference(&d,&request,r,&host));
            assert(d.probe_work.scalar.phase==3 && !d.probe_work.active && !d.probe_work.kind);
            assert(model.slices>1 && model.frames==model.slices-1);
            printf("RESUME width=%u format=%u phase=%u elapsed_us=%llu slices=%u max_slice_us=%llu frames=%u\n",
                w,format,phase,(unsigned long long)model.us,model.slices,(unsigned long long)model.maximum,model.frames);
            cost_report(w,h,format,phase);
            for (unsigned i=0;i<R3D_REFS;i++) for (unsigned j=0;j<r[i]->bytes;j++)
                hash=(hash^((uint8_t *)r[i]->shadow)[j])*16777619u;
        }
        if (!format) for (unsigned phase=0;phase<23;phase++) {
            struct savage3d_device d={0};
            assert(!precision_scene(&d,&request,r,phase));
            cost_reset();
            for (unsigned y=0;y<h;y++) if (!(y%16) || y==h-1)
                for (unsigned x=0;x<w;x++) {
                    int64_t xx=2*x+1,yy=2*y+1,area=4*(int64_t)w*h,weights[3];
                    unsigned first=0;
                    if (xx*h+yy*w<=area/2) {
                        weights[1]=xx*2*h; weights[2]=yy*2*w;
                        weights[0]=area-weights[1]-weights[2];
                    } else {
                        first=3; weights[0]=(2*(int64_t)h-yy)*2*w;
                        weights[2]=(2*(int64_t)w-xx)*2*h;
                        weights[1]=area-weights[0]-weights[2];
                    }
                    for (unsigned stage=0;stage<2;stage++) for (unsigned axis=0;axis<2;axis++)
                        hash=(hash^(uint32_t)precision_coordinate(&request,first,weights,stage,axis))*16777619u;
                }
            /* Coordinate recovery only; not the complete witness search. */
            cost_report(w,h,3,phase);
        }
        for (unsigned i=0;i<R3D_REFS;i++) free(r[i]->shadow);
    }
    precision_t23(true); precision_t23(false);
    printf("REFERENCE hash=%08x\n",hash);
    return 0;
}
