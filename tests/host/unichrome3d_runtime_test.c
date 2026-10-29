/* Production transport/probe/service to independent fake VIA silicon.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "unichrome3d_fake.h"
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
static void differential(void)
{
    uint32_t refs[]={draw.target,draw.depth,draw.texture,draw.copy_target,draw.texture1};
    struct render3d_resource expected[R3D_REFS],*oracle[R3D_REFS]={0};
    for (unsigned i=0;i<R3D_REFS;i++) if (refs[i]) {
        expected[i]=*lookup(refs[i]); expected[i].shadow=malloc(expected[i].bytes); assert(expected[i].shadow);
        memcpy(expected[i].shadow,lookup(refs[i])->shadow,expected[i].bytes); oracle[i]=&expected[i];
    }
    struct render3d_job job={0}; while (!render3d_scalar_slice(&draw,oracle,&job,0)) {}
    struct render3d_fence fence;
    unsigned before=uc_fake.draws;
    assert(!render3d_submit(&service,7,context,&draw,sizeof(draw),&fence));
    while (service.queued) assert(render3d_step(&service)>=0);
    assert(!render3d_wait(&service,7,context,fence,100));
    assert(service.contexts[0].hardware && uc_fake.draws==before+draw.count/3);
    for (unsigned i=0;i<R3D_REFS;i++) if (oracle[i]) {
        if (i!=2 && i!=4) for (unsigned at=0;at<expected[i].bytes;at+=i==1 ? 2 : 4) {
            uint32_t a=0,b=0; unsigned bytes=i==1 ? 2 : 4;
            memcpy(&a,(uint8_t *)lookup(refs[i])->shadow+at,bytes); memcpy(&b,(uint8_t *)expected[i].shadow+at,bytes);
            for (unsigned shift=0;shift<bytes*8;shift+=i==1 ? 16 : 8) {
                int delta=(int)((a>>shift)&(i==1 ? 65535 : 255))-(int)((b>>shift)&(i==1 ? 65535 : 255));
                if (abs(delta)>(i==1 ? 1 : 2)) fprintf(stderr,"differential case=%u attachment=%u pixel=%u got=%08x expected=%08x\n",differential_cases,i,at/bytes,a,b);
                assert(abs(delta)<=(i==1 ? 1 : 2));
            }
        }
        free(expected[i].shadow);
    }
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
        request(R3D_ALL_FEATURES & (units==1 ? ~R3D_TEXTURE1 : UINT32_MAX));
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
    request(R3D_ALL_FEATURES);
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
    request(R3D_CLEAR_COLOR|R3D_COPY); differential();
    request(R3D_ALL_FEATURES);
    /* Documented numeric refusal, after a real hardware draw: current
     * shadows must survive, and later easy jobs must stay in software. */
    draw.vertices[0].rhw=256; draw.vertices[1].rhw=16777216;
    unsigned before=uc_fake.writes;
    assert(!render3d_submit(&service,7,context,&draw,sizeof(draw),&receipt));
    assert(!service.contexts[0].hardware && uc_fake.writes==before);
    while (service.queued) assert(render3d_step(&service)>=0);
    assert(!render3d_wait(&service,7,context,receipt,100));
    request(R3D_CLEAR_COLOR); draw.count=0; memset(draw.vertices,0,sizeof(draw.vertices));memset(draw.uv1,0,sizeof(draw.uv1));
    assert(!render3d_submit(&service,7,context,&draw,sizeof(draw),&receipt));
    while (service.queued) assert(render3d_step(&service)>=0);
    assert(uc_fake.writes==before && !render3d_close(&service)); uc_finish();
    puts("PASS unqualified AUTO/required policy, qualified numeric refusal before emission, whole-context software latch after a completed hardware job");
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
            assert(err==-ETIMEDOUT && !uc_device.lost && uc_engine.cpu_safe && uc_engine.active && uc_fake.selfchecks==1);
            assert(!(uc_fake.state[0]&(UC3D_TEXTURE|UC3D_ZWRITE|2|0x800)));
        } else if (fault==2) assert(!uc_device.lost && !uc_fake.writes && !uc_fake.memory_writes);
        else if (fault>=8) assert(!uc_device.lost && uc_engine.active && uc_fake.selfchecks);
        else { if (!uc_device.lost) fprintf(stderr,"fault=%u err=%d phase=%u\n",fault,err,uc_device.failed_phase); assert(uc_device.lost && uc_engine.quarantined); }
        if (fault<3) assert(!uc_fake.writes && !uc_fake.memory_writes);
        if (fault==4) assert(uc_device.guard_offset && uc_fake.selfchecks);
        uc_finish();
    }
    puts("PASS probe containment: stopped clock/read cap, dead MMIO, revocation, restored budget refusal, guards, restore mismatch, failed 2D handoff, in-flight hang; all writes owner-bounded");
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
int main(void)
{
    qualification();
    states();
    fallback(); failures();
    return 0;
}
