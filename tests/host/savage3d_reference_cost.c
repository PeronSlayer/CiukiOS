/* Actual qualification scenes and scalar code. LLVM lowering in the runner
 * routes i64 division through the kernel helper, as i386 does. No GPU model
 * or host timing is passed off as T23 throughput. GPL-2.0-only. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../src/kernel/drivers/video/s3savage/savage3d.c"
void cost_reset(void);
void cost_report(unsigned, unsigned, unsigned, unsigned);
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
    printf("REFERENCE hash=%08x\n",hash);
    return 0;
}
