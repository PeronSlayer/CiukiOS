/* Production transport/probe/service to independent fake VIA silicon.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "unichrome3d_fake.h"
#include "../../src/kernel/drivers/video/render3d_transport.h"
static const struct render3d_host host={&uc_fake,uc_alloc,uc_free,uc_clock,0};
static struct render3d_service service;
static struct render3d_request draw;
static uint32_t handles[R3D_REFS],context;
static unsigned differential_cases;
static void setup_service(void)
{
    render3d_init(&service,&host,42,uc3d_backend(),&uc_device,uc_device.heap);
    assert(!render3d_create_context(&service,7,R3D_AUTO,&context));
    const unsigned kinds[]={R3D_COLOR,R3D_D16,R3D_TEXTURE,R3D_LINEAR_COLOR,R3D_TEXTURE};
    for (unsigned i=0;i<R3D_REFS;i++) {
        if (i==2 || i==4) {
            uint32_t data[32*32+16*16+8*8+4*4+2*2+1];
            for (unsigned k=0;k<sizeof(data)/4;k++) data[k]=0x90486080+(k%8)*0x010201;
            struct render3d_texture_desc desc={.format=R3D_ARGB8888,.width=32,.height=32,.levels=6};
            unsigned offset=0;
            for (unsigned l=0,w=32;l<6;l++,w=w>1 ? w/2 : 1) {
                desc.image[l]=(struct render3d_texture_image){data+offset,w*w*4,w*4}; offset+=w*w;
            }
            assert(!render3d_create_texture(&service,7,context,&desc,&handles[i]));
        } else assert(!render3d_create_resource(&service,7,context,kinds[i],32,32,0,0,&handles[i]));
    }
}
static void request(unsigned flags)
{
    draw=(struct render3d_request){.flags=flags,.target=handles[0],.count=3,.clear_color=0x806080a0,.clear_depth=40000};
    if (flags&(R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE)) draw.depth=handles[1];
    if (flags&R3D_TEXTURED) draw.texture=handles[2];
    if (flags&R3D_TEXTURE1) draw.texture1=handles[4];
    if (flags&R3D_COPY) draw.copy_target=handles[3];
    draw.vertices[0]=(struct render3d_vertex){2*65536,2*65536,24000,65536,0x80904060,0,0};
    draw.vertices[1]=(struct render3d_vertex){30*65536,2*65536,24000,65536,0xc0509060,65536,0};
    draw.vertices[2]=(struct render3d_vertex){2*65536,30*65536,24000,65536,0xa0604090,0,65536};
    for (unsigned i=0;i<3;i++) { draw.uv1[i][0]=draw.vertices[i].u;draw.uv1[i][1]=draw.vertices[i].v; }
}
static struct render3d_resource *lookup(uint32_t handle)
{
    for (unsigned i=0;i<R3D_RESOURCES;i++) if (service.contexts[0].resources[i].handle==handle)
        return &service.contexts[0].resources[i];
    return 0;
}
/* Independent expectation: canonical (synchronized) shadows of the job's
 * references, advanced by the scalar oracle; textures are never stale. */
struct oracle {
    uint32_t refs[R3D_REFS];
    struct render3d_resource expected[R3D_REFS],*refs_cpu[R3D_REFS];
};
static void oracle_begin(struct oracle *o)
{
    uint32_t refs[]={draw.target,draw.depth,draw.texture,draw.copy_target,draw.texture1};
    memcpy(o->refs,refs,sizeof(refs));
    for (unsigned i=0;i<R3D_REFS;i++) {
        o->refs_cpu[i]=0;
        if (!refs[i]) continue;
        const struct render3d_resource *r=lookup(refs[i]);
        assert(r && !r->stale);
        o->expected[i]=*r; o->expected[i].shadow=malloc(r->bytes); assert(o->expected[i].shadow);
        memcpy(o->expected[i].shadow,r->shadow,r->bytes); o->refs_cpu[i]=&o->expected[i];
    }
}
static void oracle_draw(struct oracle *o)
{ struct render3d_job job={0}; while (!render3d_scalar_slice(&draw,o->refs_cpu,&job,0)) {} }
/* Every attachment through render3d_readback: a stale one is downloaded
 * on demand, a fresh one is returned from its shadow without device reads. */
static void oracle_check(struct oracle *o,const char *what)
{
    for (unsigned i=0;i<R3D_REFS;i++) if (o->refs_cpu[i]) {
        if (i!=2 && i!=4) {
            uint8_t *actual=malloc(o->expected[i].bytes); assert(actual);
            assert(!render3d_readback(&service,7,context,o->refs[i],actual,o->expected[i].bytes) && !lookup(o->refs[i])->stale);
            for (unsigned at=0;at<o->expected[i].bytes;at+=i==1 ? 2 : 4) {
                uint32_t a=0,b=0; unsigned bytes=i==1 ? 2 : 4;
                memcpy(&a,actual+at,bytes); memcpy(&b,(uint8_t *)o->expected[i].shadow+at,bytes);
                for (unsigned shift=0;shift<bytes*8;shift+=i==1 ? 16 : 8) {
                    int delta=(int)((a>>shift)&(i==1 ? 65535 : 255))-(int)((b>>shift)&(i==1 ? 65535 : 255));
                    if (abs(delta)>(i==1 ? 1 : 2)) fprintf(stderr,"%s case=%u attachment=%u pixel=%u got=%08x expected=%08x\n",what,differential_cases,i,at/bytes,a,b);
                    assert(abs(delta)<=(i==1 ? 1 : 2));
                }
            }
            free(actual);
        }
        free(o->expected[i].shadow);
    }
}
static int run_job(struct render3d_fence *fence)
{
    int e=render3d_submit(&service,7,context,&draw,sizeof(draw),fence);
    if (e) return e;
    while (service.queued) { int step=render3d_step(&service); if (step<0) break; }
    return render3d_wait(&service,7,context,*fence,100);
}
static void differential(void)
{
    struct oracle o; oracle_begin(&o); oracle_draw(&o);
    struct render3d_fence fence;
    unsigned before=uc_fake.draws;
    assert(!run_job(&fence));
    assert(service.contexts[0].hardware && uc_fake.draws==before+draw.count/3);
    oracle_check(&o,"differential");
    differential_cases++;
}
static void states(void)
{
    uc_prepare(64,64); assert(!uc3d_probe(&uc_device,&host)); setup_service();
    for (unsigned flags=1;flags<=R3D_FEATURES;flags++) { request(flags); differential(); }
    for (unsigned compare=0;compare<8;compare++) {
        request(R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY);
        draw.state.depth_func=compare; differential();
        draw.clear_depth=24000; differential();
    }
    const uint8_t sf[]={0,1,2,3,4,6,8,9},df[]={0,1,2,3,5,7,8,9};
    for (unsigned s=0;s<8;s++) for (unsigned t=0;t<8;t++) {
        request(R3D_CLEAR_COLOR|R3D_COPY); draw.state.blend=1; draw.state.source=sf[s];draw.state.destination=df[t];differential();
    }
    for (unsigned compare=0;compare<8;compare++) for (unsigned ref=0;ref<5;ref++) {
        request(R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_DEPTH_WRITE|R3D_COPY);
        draw.state.alpha_test=1;draw.state.alpha_func=compare;draw.state.alpha_ref=ref*63;differential();
    }
    for (unsigned units=1;units<=2;units++) for (unsigned filter=0;filter<5;filter++)
    for (unsigned combine=0;combine<4;combine++) for (unsigned repeat=0;repeat<4;repeat++) {
        request(UC3D_FEATURES & (units==1 ? ~R3D_TEXTURE1 : UINT32_MAX));
        draw.state.sampler[0]=(struct render3d_sampler){.filter=filter,.combine=combine,.repeat_u=repeat&1,.repeat_v=repeat>>1};
        draw.state.sampler[1]=draw.state.sampler[0];
        for (unsigned i=0;i<3;i++) {
            /* Exact representable affine UV for byte-differential nearest;
             * projective/envelope cases are independently covered by probe. */
            draw.vertices[i].u=4*draw.vertices[i].u+8192;
            draw.vertices[i].v=4*draw.vertices[i].v+8192;
            draw.uv1[i][0]=draw.vertices[i].u; draw.uv1[i][1]=draw.vertices[i].v;
        }
        differential();
    }
    request(R3D_CLEAR_COLOR|R3D_COPY);draw.state.flat=1;draw.flat_color[0]=0x9a123456;differential();
    request(UC3D_FEATURES);
    struct render3d_resource *probe_refs[R3D_REFS];
    for (unsigned i=0;i<R3D_REFS;i++) probe_refs[i]=lookup(handles[i]);
    int32_t delta[2][3]={{0}};uint32_t pixel,z;
    assert(!render3d_scalar_probe_pixel(&draw,probe_refs,4,4,delta,&pixel,&z));
    delta[0][0]=4096/32+1;
    assert(render3d_scalar_probe_pixel(&draw,probe_refs,4,4,delta,&pixel,&z)==-EINVAL);
    delta[0][0]=0;delta[1][2]=17;
    assert(render3d_scalar_probe_pixel(&draw,probe_refs,4,4,delta,&pixel,&z)==-EINVAL);
    delta[1][2]=0;draw.vertices[0].x++;
    assert(render3d_scalar_probe_pixel(&draw,probe_refs,4,4,delta,&pixel,&z)==-EOPNOTSUPP);
    /* Two 512-square chains cannot coexist in the 2 MiB pool. Completed,
     * unbound textures must be evicted and reuploaded from canonical RAM. */
    uint32_t *pixels=malloc(512*512*4);assert(pixels);
    for (unsigned i=0;i<512*512;i++) pixels[i]=0xff608090;
    uint32_t large[2];
    for (unsigned i=0;i<2;i++) assert(!render3d_create_resource(&service,7,context,R3D_TEXTURE,512,512,
        pixels,512*512*4,&large[i]));
    free(pixels);
    for (unsigned i=0;i<3;i++) {
        request(R3D_CLEAR_COLOR|R3D_TEXTURED|R3D_COPY);draw.texture=large[i%2];differential();
        assert(lookup(large[i%2])->resident && lookup(large[i%2])->offset);
        if (i) assert(!lookup(large[(i+1)%2])->resident && !lookup(large[(i+1)%2])->offset);
    }
    /* Refused streams must reach neither the transmission setter nor VRAM,
     * including an unsafe address later followed by valid baseline words. */
    unsigned writes=uc_fake.writes;uint64_t memory_writes=uc_fake.memory_writes;
    uint32_t words[160];memcpy(words,uc_device.baseline,sizeof(words));
    for (unsigned bit=0;bit<32;bit++) {
        words[3]=uc_device.baseline[3]^(1u<<bit);
        struct uc3d_verified proof;
        assert(uc3d_verify(words,uc_device.baseline_words,&uc_device.baseline_bindings,&proof)<0);
        assert(uc3d_dispatch(&uc_device,words,uc_device.baseline_words,&uc_device.baseline_bindings)<0);
        assert(uc_fake.writes==writes && uc_fake.memory_writes==memory_writes);
    }
    assert(!render3d_close(&service));
    printf("PASS VIA service/scalar differential: %u cases; 63 flag masks, all depth/alpha functions, 64 valid blend pairs, flat/Gouraud, both samplers/filters/combiners/REPEAT; real receipts\n",differential_cases);
    uc_finish();
}
static void fallback(void)
{
    uc_prepare(64,64); setup_service();
    struct ciuki_r3d_caps caps; render3d_backend_caps(&service,&caps); assert(!caps.version);
    uint32_t required;
    assert(render3d_create_context(&service,7,R3D_HARDWARE_REQUIRED,&required)==-EOPNOTSUPP);
    request(R3D_CLEAR_COLOR); draw.count=0; memset(draw.vertices,0,sizeof(draw.vertices));memset(draw.uv1,0,sizeof(draw.uv1));
    struct render3d_fence receipt;
    assert(!render3d_submit(&service,7,context,&draw,sizeof(draw),&receipt));
    while (service.queued) assert(render3d_step(&service)>=0);
    assert(!uc_fake.writes && !uc_fake.memory_writes && !render3d_wait(&service,7,context,receipt,100));
    assert(!render3d_close(&service)); uc_finish();
    uc_prepare(64,64); assert(!uc3d_probe(&uc_device,&host)); setup_service();
    /* A real hardware draw whose attachments stay device-resident (stale
     * shadows): the oracle advances independently, nothing is read back. */
    request(R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY);
    struct oracle o; oracle_begin(&o); oracle_draw(&o);
    unsigned draws=uc_fake.draws;
    assert(!run_job(&receipt) && service.contexts[0].hardware && uc_fake.draws==draws+1);
    assert(lookup(handles[0])->stale && lookup(handles[1])->stale && lookup(handles[3])->stale);
    /* Documented numeric refusal (fx-gl-fallback): the service draws this
     * job on the scalar path only, after downloading the job's own
     * hardware-rendered attachments; the context keeps the hardware. The
     * second draw has no clear, so every pixel of the first one is visible
     * outside its triangle and below it through the depth test. */
    request(R3D_TEXTURED|R3D_DEPTH_TEST|R3D_COPY);
    draw.vertices[0].rhw=256; draw.vertices[1].rhw=16777216;
    draw.vertices[0].z=draw.vertices[1].z=draw.vertices[2].z=8000;
    unsigned before=uc_fake.writes;
    uint64_t downloads=uc_device.downloads,reads=uc_fake.cpu_reads;
    assert(!render3d_submit(&service,7,context,&draw,sizeof(draw),&receipt));
    assert(service.contexts[0].hardware && uc_fake.writes==before);
    o.refs[2]=draw.texture; o.refs_cpu[2]=&o.expected[2];
    o.expected[2]=*lookup(handles[2]); o.expected[2].shadow=malloc(o.expected[2].bytes); assert(o.expected[2].shadow);
    memcpy(o.expected[2].shadow,lookup(handles[2])->shadow,o.expected[2].bytes);
    oracle_draw(&o);
    while (service.queued) assert(render3d_step(&service)>=0);
    assert(!render3d_wait(&service,7,context,receipt,100));
    assert(uc_fake.writes==before && uc_fake.draws==draws+1 && service.contexts[0].hardware);
    assert(uc_device.downloads==downloads+3 && uc_fake.cpu_reads>=reads+3*32*32);
    for (unsigned i=0;i<4;i++) if (i!=2)
        assert(!lookup(handles[i])->stale && lookup(handles[i])->hardware && !lookup(handles[i])->resident);
    oracle_check(&o,"per-job");
    request(R3D_CLEAR_COLOR); draw.count=0; memset(draw.vertices,0,sizeof(draw.vertices));memset(draw.uv1,0,sizeof(draw.uv1));
    assert(!render3d_submit(&service,7,context,&draw,sizeof(draw),&receipt));
    while (service.queued) assert(render3d_step(&service)>=0);
    assert(uc_fake.writes>before && service.contexts[0].hardware && !render3d_close(&service)); uc_finish();
    puts("PASS unqualified AUTO/required policy, qualified numeric refusal before emission, per-job scalar draw after a completed hardware job (its attachments downloaded first), hardware resumed");
}
/* Finding 4: the backend measures work exactly as the service does. A
 * fractional batch packed to max_pixel_work stays hardware; one more pixel
 * is a split request (-EAGAIN) that never latches the context. */
static void triangle_at(unsigned at,int32_t x0,int32_t y0,int32_t x1,int32_t y1)
{
    draw.vertices[at]=(struct render3d_vertex){x0,y0,24000,65536,0xff808080,0,0};
    draw.vertices[at+1]=(struct render3d_vertex){x1,y0,24000,65536,0xff808080,0,0};
    draw.vertices[at+2]=(struct render3d_vertex){x0,y1,24000,65536,0xff808080,0,0};
}
static uint64_t service_work(void)
{
    uint64_t work=0;
    for (unsigned i=0;i<draw.count;i+=3) {
        int32_t minx=draw.vertices[i].x,maxx=minx,miny=draw.vertices[i].y,maxy=miny;
        for (unsigned j=i+1;j<i+3;j++) {
            if (draw.vertices[j].x<minx) minx=draw.vertices[j].x;
            if (draw.vertices[j].x>maxx) maxx=draw.vertices[j].x;
            if (draw.vertices[j].y<miny) miny=draw.vertices[j].y;
            if (draw.vertices[j].y>maxy) maxy=draw.vertices[j].y;
        }
        work+=(uint64_t)((maxx-minx+65535)>>16)*((maxy-miny+65535)>>16);
    }
    return work;
}
static void work_bound(void)
{
    uc_prepare(64,64); assert(!uc3d_probe(&uc_device,&host)); setup_service();
    struct ciuki_r3d_caps caps; render3d_backend_caps(&service,&caps);
    assert(caps.max_pixel_work==uc_device.job_work && caps.max_pixel_work==4*64*64);
    /* 16 boxes x0.5..31.5 (31x31 by the service, 32x32 by ceil(max)-
     * floor(min)), one 32x31 and one 16x1: exactly 16384. */
    request(R3D_CLEAR_COLOR|R3D_COPY); draw.count=54;
    for (unsigned i=0;i<16;i++) triangle_at(3*i,32768,32768,31*65536+32768,31*65536+32768);
    triangle_at(48,0,0,32*65536,31*65536);
    triangle_at(51,0,0,16*65536,65536);
    for (unsigned i=0;i<draw.count;i++) { draw.uv1[i][0]=draw.uv1[i][1]=0; }
    assert(service_work()==caps.max_pixel_work && uc3d_request_work(&draw)==caps.max_pixel_work);
    uint64_t legacy=0;
    for (unsigned i=0;i<draw.count;i+=3) {
        int32_t minx=draw.vertices[i].x,maxx=draw.vertices[i+1].x,miny=draw.vertices[i].y,maxy=draw.vertices[i+2].y;
        legacy+=(uint64_t)((maxx+65535)/65536-minx/65536)*((maxy+65535)/65536-miny/65536);
    }
    assert(legacy>caps.max_pixel_work); /* the round-1 measure would have latched */
    differential();
    assert(service.contexts[0].hardware);
    triangle_at(51,0,0,17*65536,65536);
    assert(service_work()==caps.max_pixel_work+1 && uc3d_request_work(&draw)==caps.max_pixel_work+1);
    struct render3d_fence fence; unsigned writes=uc_fake.writes;
    assert(render3d_submit(&service,7,context,&draw,sizeof(draw),&fence)==-EAGAIN);
    assert(service.contexts[0].hardware && uc_fake.writes==writes);
    /* The backend's own predicate refuses with -EAGAIN as well. */
    struct render3d_resource *refs[R3D_REFS]={lookup(handles[0]),0,0,lookup(handles[3]),0};
    assert(uc3d_backend()->validate(&uc_device,&draw,refs)==-EAGAIN);
    /* Random fractional triangles: one formula on both sides. */
    uint32_t seed=0x1234567u;
    for (unsigned trial=0;trial<20000;trial++) {
        draw.count=3*(1+trial%8);
        for (unsigned i=0;i<draw.count;i++) {
            seed=seed*1103515245u+12345u; draw.vertices[i].x=(int32_t)((seed>>8)%(32*16+1))*4096;
            seed=seed*1103515245u+12345u; draw.vertices[i].y=(int32_t)((seed>>8)%(32*16+1))*4096;
        }
        assert(uc3d_request_work(&draw)==service_work());
    }
    assert(!render3d_close(&service)); uc_finish();
    puts("PASS service work measure: fractional batch packed to max_pixel_work stays hardware, +1 pixel is -EAGAIN without a latch, 20000 random batches agree");
}
/* Finding 2: GPU-resident attachments, read back only on demand. */
static void resident(void)
{
    uc_prepare(64,64); assert(!uc3d_probe(&uc_device,&host)); setup_service();
    request(R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY);
    struct render3d_fence fence;
    uint64_t skips=uc_device.upload_skips,uploads=uc_device.uploads,downloads=uc_device.downloads;
    assert(!run_job(&fence));
    /* Full clears and the copy initialize all three attachments: no upload. */
    assert(uc_device.upload_skips==skips+3 && uc_device.uploads==uploads && uc_device.downloads==downloads);
    for (unsigned frame=0;frame<3;frame++) {
        uint64_t reads=uc_fake.cpu_reads,writes=uc_fake.cpu_writes;
        assert(!run_job(&fence));
        /* Sampled guards and the one-word 2D self-check only. */
        assert(uc_fake.cpu_reads-reads<512 && uc_fake.cpu_writes-writes<16);
        assert(uc_device.downloads==downloads && lookup(handles[0])->stale);
    }
    uint32_t *pixels=malloc(32*32*4); assert(pixels);
    uint64_t reads=uc_fake.cpu_reads;
    assert(!render3d_readback(&service,7,context,handles[3],pixels,32*32*4));
    assert(uc_device.downloads==downloads+1 && uc_fake.cpu_reads-reads>=32*32 && !lookup(handles[3])->stale);
    assert(lookup(handles[0])->stale && lookup(handles[1])->stale);
    reads=uc_fake.cpu_reads;
    assert(!render3d_readback(&service,7,context,handles[3],pixels,32*32*4));
    assert(uc_device.downloads==downloads+1 && uc_fake.cpu_reads==reads);
    /* A CPU upload replaces the device copy; the next job uploads it. */
    for (unsigned i=0;i<32*32;i++) pixels[i]=0xff102030u;
    assert(!render3d_upload(&service,7,context,handles[0],pixels,32*32*4) && !lookup(handles[0])->resident);
    request(R3D_COPY); draw.count=0; memset(draw.vertices,0,sizeof(draw.vertices)); memset(draw.uv1,0,sizeof(draw.uv1));
    uploads=uc_device.uploads;
    assert(!run_job(&fence) && uc_device.uploads==uploads+1);
    memset(pixels,0,32*32*4);
    assert(!render3d_readback(&service,7,context,handles[3],pixels,32*32*4));
    for (unsigned i=0;i<32*32;i++) assert(pixels[i]==0xff102030u);
    free(pixels);
    assert(!render3d_close(&service)); uc_finish();
    puts("PASS GPU-resident attachments: cleared frames upload nothing, jobs read sampled guards only, READ downloads one attachment once, CPU upload reaches the next job");
}
/* Finding 6: Q2's measured fill rate drives max_pixel_work and the engine
 * deadline; a job past that deadline that later proves idle is a clean
 * context failure, never a quarantine. */
static void budgets(void)
{
    uc_prepare(64,64); uc_fake.pixel_ns=1000;
    assert(!uc3d_probe(&uc_device,&host));
    assert(uc_device.fill_ns>=1000 && uc_device.fill_ns<1100);
    uint64_t frame=64*64,work=(uint64_t)UC3D_JOB_US*1000/uc_device.fill_ns;
    uint64_t wait=(uint64_t)uc_device.fill_ns*(work+3*frame)*UC3D_MARGIN/1000+1000;
    assert(work<4*frame && uc_device.job_work==work && uc_device.wait_us==wait && wait>UC_WAIT_US);
    setup_service();
    struct ciuki_r3d_caps caps; render3d_backend_caps(&service,&caps);
    assert(caps.max_pixel_work==uc_device.job_work);
    /* Exactly the derived bound: hardware. One more pixel: split request. */
    request(R3D_CLEAR_COLOR|R3D_COPY); draw.count=0;
    uint64_t left=work;
    while (left>=32*32) { triangle_at(draw.count,0,0,32*65536,32*65536); draw.count+=3; left-=32*32; }
    if (left>=32) { triangle_at(draw.count,0,0,32*65536,(int32_t)(left/32)*65536); draw.count+=3; left%=32; }
    if (left) { triangle_at(draw.count,0,0,(int32_t)left*65536,65536); draw.count+=3; }
    assert(service_work()==work);
    differential();
    triangle_at(draw.count,0,0,65536,65536); draw.count+=3;
    struct render3d_fence fence; unsigned writes=uc_fake.writes;
    assert(render3d_submit(&service,7,context,&draw,sizeof(draw),&fence)==-EAGAIN && uc_fake.writes==writes);
    assert(service.contexts[0].hardware);
    /* The next engine command stays busy past the derived deadline but
     * finishes before a second bounded wait: restored, idle, no quarantine. */
    request(R3D_CLEAR_COLOR|R3D_COPY);
    uc_fake.slow_us=UC_WAIT_US+UC_WAIT_US/2;
    assert(render3d_submit(&service,7,context,&draw,sizeof(draw),&fence)==0);
    while (service.queued) (void)render3d_step(&service);
    assert(render3d_wait(&service,7,context,fence,100)==-ETIMEDOUT);
    assert(!uc_device.lost && !service.quarantined && !uc_engine.quarantined && uc_engine.cpu_safe);
    assert(!(uc_fake.state[0]&(UC3D_TEXTURE|UC3D_ZWRITE|2|0x800)));
    assert(!render3d_close(&service)); uc_finish();
    unsigned measured=uc_device.fill_ns;
    /* A chip too slow for UC3D_WORK_MIN pixels under the deadline cap
     * refuses Q4 cleanly after a restored probe. */
    uc_prepare(64,64);
    uc_device.fill_ns=UC3D_WAIT_MAX_US*1000/UC3D_MARGIN/(3*64*64);
    assert(uc3d_budgets(&uc_device)==-ETIMEDOUT);
    uc_finish();
    printf("PASS Q2-derived budgets: fill=%u ns/pixel, max_pixel_work=%u (ceiling %u), deadline=%u us; exact bound admitted, +1 split, late job a clean context failure\n",
        measured,(unsigned)work,(unsigned)(4*frame),(unsigned)wait);
}
static void failures(void)
{
    for (unsigned fault=0;fault<11;fault++) {
        uc_prepare(64,64);
        if (fault==0) uc_fake.busy=uc_fake.stopped_clock=true;
        if (fault==1) uc_fake.dead=true;
        if (fault==2) uc_fake.invalid=true;
        if (fault==3) uc_fake.budget_jump=true;
        if (fault==4) uc_fake.corrupt_guard=true;
        if (fault==5) uc_fake.drop_restore=true;
        if (fault==6) uc_fake.break_2d=true;
        if (fault==7) uc_fake.hang_after_draw=true;
        if (fault==8) uc_fake.force_nearest=true;
        if (fault==9) uc_fake.force_level0=true;
        if (fault==10) uc_fake.force_affine=true;
        int err=uc3d_probe(&uc_device,&host); assert(err<0 && !uc_device.qualified);
        if (fault==3) {
            assert(err==-ETIMEDOUT && !uc_device.lost && uc_engine.cpu_safe && uc_engine.active && !uc_fake.selfchecks);
            assert(!(uc_fake.state[0]&(UC3D_TEXTURE|UC3D_ZWRITE|2|0x800)));
        } else if (fault==2) assert(!uc_device.lost && !uc_fake.writes && !uc_fake.memory_writes);
        else if (fault>=8) assert(!uc_device.lost && uc_engine.active && uc_fake.selfchecks);
        else { if (!uc_device.lost) fprintf(stderr,"fault=%u err=%d phase=%u\n",fault,err,uc_device.failed_phase); assert(uc_device.lost && uc_engine.quarantined && !uc_device.contained); }
        if (fault<3) assert(!uc_fake.writes && !uc_fake.memory_writes);
        if (fault==4) assert(uc_device.guard_offset && uc_fake.selfchecks);
        uc_finish();
    }
    puts("PASS probe containment: stopped clock/read cap, dead MMIO, revocation, restored budget refusal, guards, restore mismatch, failed 2D handoff, in-flight hang; all writes owner-bounded");
}
static void cumulative_clear_timeout(void)
{
    uc_prepare(64,64); assert(!uc3d_probe(&uc_device,&host)); setup_service();
    request(R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_COPY);
    draw.count=0; memset(draw.vertices,0,sizeof(draw.vertices)); memset(draw.uv1,0,sizeof(draw.uv1));
    /* Each clear/copy alone fits 20 ms, their cumulative time does not. */
    uc_device.wait_us=UC_WAIT_US; uc_fake.pixel_ns=8000;
    uint64_t before=uc_fake.clock;
    struct render3d_fence fence;
    assert(run_job(&fence)==-ETIMEDOUT);
    assert(uc_fake.clock-before>UC_WAIT_US && uc_fake.clock-before<2*UC_WAIT_US);
    assert(uc_engine.cpu_safe && !uc_engine.quarantined && !uc_device.lost && !service.quarantined);
    assert(uc_fake.regs[UC_MODE/4]==0x12340000 && !uc_device.execution_until && !uc_device.restore_until);
    assert(!render3d_close(&service));
    /* fx-3dquar: a run-time loss of the restored, idle device is contained:
     * 3D lost for the boot, the 2D engine keeps running. */
    uc3d_backend()->quarantine(&uc_device);
    assert(uc_device.lost && uc_device.contained && !uc_device.refused && !uc_device.dirty);
    assert(uc_engine.active && !uc_engine.quarantined && uc_engine.cpu_safe);
    uc_finish();
    puts("PASS absolute execution deadline: cumulative clear/depth-clear/copy timeout without triangles; separate bounded restoration, clean context failure");
}
static void qualification(void)
{
    uc_prepare(64,64);
    struct ciuki_r3d_caps caps;
    uc3d_backend()->query_caps(&uc_device,&caps); assert(!caps.version);
    uc_framebuffer.blue_pos=16;
    assert(uc3d_probe(&uc_device,&host)==-EINVAL && !uc_fake.writes && !uc_fake.memory_writes);
    uc_framebuffer.blue_pos=0;
    int err=uc3d_probe(&uc_device,&host);
    if (err) fprintf(stderr,"probe error=%d phase=%u channel=%u depth=%u expected=%08x actual=%08x guard=%x lost=%d\n",
        err,uc_device.precision_phase,uc_device.channel_error,uc_device.depth_error,uc_device.expected,uc_device.actual,uc_device.guard_offset,uc_device.lost);
    assert(!err && uc_device.qualified && uc_device.fullsize_qualified && uc_device.perspective_qualified);
    assert(uc_fake.draws>=28 && uc_fake.selfchecks==28 && uc_fake.copies==28);
    uc3d_backend()->query_caps(&uc_device,&caps); assert(caps.texture_units==2 && caps.max_texture_size==512);
    assert(uc3d_backend()->qualified(&uc_device,42) && !uc3d_backend()->qualified(&uc_device,43));
    uc_framebuffer.generation++; assert(!uc3d_backend()->qualified(&uc_device,42));
    printf("PASS VIA Q1-Q4 fake qualification: 28 scenes, %u pixels, max channel=%u depth=%u, filter levels=%u/%u; baseline and offscreen 2D check after each scene\n",
        uc_device.samples,uc_device.channel_error,uc_device.depth_error,uc_device.filter_levels[0],uc_device.filter_levels[1]);
    uc_finish();
}
/* fx-trust-hw, owner decision 2026-11-10: with uc3d_precision_gate off the
 * Q3 precision oracle does not run and a Q2 numeric difference from the
 * scalar model is diagnostics (the sampling faults of failures() included);
 * with it on the same difference refuses; Q1 (the minimum), a hang or a guard
 * overrun still refuse 3D. */
static void nogate(void)
{
    for (unsigned variant=0;variant<6;variant++) {
        uc3d_precision_gate=variant==1 || variant==5;
        uc_prepare(64,64);
        int err=uc3d_probe_minimum(&uc_device,&host); assert(!err);
        if (variant<2) uc_fake.color_bias=6;
        if (variant==2) uc_fake.hang_after_draw=true;
        if (variant==3) uc_fake.corrupt_guard=true;
        if (variant==4) uc_fake.force_affine=true;
        if (variant==5) uc_fake.color_bias=6; /* before Q1, gate on: the minimum refuses (gate off it is a diagnostic, checked below) */
        if (variant==5) err=uc3d_probe(&uc_device,&host);
        else err=uc3d_probe_fullsize(&uc_device,&host,64,64);
        printf("VIA nogate variant=%u: err=%d mismatches=%u lost=%u expected=%08x actual=%08x\n",variant,err,
            uc_device.oracle_mismatches,uc_device.lost,uc_device.expected,uc_device.actual);
        if (variant==0 || variant==4) assert(!err && !uc_device.lost && (variant || uc_device.oracle_mismatches));
        else assert(err<0);
        if (variant==2 || variant==3) assert(uc_device.lost && uc_engine.quarantined);
        uc_finish();
    }
    /* Gate off (driver rule 1): a Q1 colour difference from the scalar model is
     * a diagnostic; the minimum still refuses a hang or a guard overrun above. */
    uc3d_precision_gate=false;
    uc_prepare(64,64); uc_fake.color_bias=6;
    assert(!uc3d_probe_minimum(&uc_device,&host) && !uc_device.lost && uc_device.oracle_mismatches);
    uc_finish();
    /* The whole probe with the gate off: Q1, Q2 and Q4 qualify, no Q3. */
    uc3d_precision_gate=false;
    uc_prepare(64,64); uc_fake.force_affine=true;
    assert(!uc3d_probe(&uc_device,&host) && uc_device.qualified && uc_device.perspective_qualified);
    uc_finish();
    uc3d_precision_gate=true;
    puts("PASS VIA owner decision 2026-11-10: Q2/Q3 reference mismatch is diagnostics, Q1/hang/guard faults still disable 3D");
}
int main(void)
{
    /* The existing cases test the oracle itself (fx-trust-hw). */
    uc3d_precision_gate=true;
    nogate();
    qualification();
    states();
    fallback(); work_bound(); resident(); budgets(); failures(); cumulative_clear_timeout();
    return 0;
}
