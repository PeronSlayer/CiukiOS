/* End-to-end service, MMIO model and independent scalar differential. GPL-2.0-only. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <ciuki/kernel.h>
#include "sis3d_model.h"
static struct render3d_service hardware,reference;
static struct render3d_request request;
static unsigned cases;
static const struct render3d_host host={0,sis_model_alloc,sis_model_free,sis_model_now,0};
static void resources(struct render3d_service *s,struct render3d_resource *r[5])
{for(unsigned i=0;i<5;i++) r[i]=s->contexts[0].resources && s->contexts[0].resources[i].shadow ? &s->contexts[0].resources[i] : 0;}
static void compare(void)
{
    uint32_t *a=hardware.contexts[0].resources[0].shadow,*b=reference.contexts[0].resources[0].shadow;
    uint16_t *az=hardware.contexts[0].resources[1].shadow,*bz=reference.contexts[0].resources[1].shadow;
    unsigned n=hardware.contexts[0].resources[0].width*hardware.contexts[0].resources[0].height;
    for(unsigned i=0;i<n;i++) {
        for(unsigned s=0;s<32;s+=8) {int delta=(int)(a[i]>>s&255)-(int)(b[i]>>s&255);
            if(delta < -2 || delta>2) {fprintf(stderr,"case %u at %u shift %u %08x != %08x\n",cases,i,s,a[i],b[i]);abort();}}
        assert(abs((int)az[i]-bz[i])<=1);
    }
}
static void run_case(void)
{
    struct render3d_resource *hw[5],*ref[5];resources(&hardware,hw);resources(&reference,ref);
    uint32_t saved[0x10000/4];memcpy(saved,sis_model.regs,sizeof(saved));
    const struct render3d_backend *b=sis3d_backend();
    int valid=b->validate(&sis_model.device,&request,hw);
    if(valid) {fprintf(stderr,"case %u validate=%d\n",cases,valid);abort();}
    assert(!b->enter(&sis_model.device));
    int e=b->execute(&sis_model.device,&request,hw);b->leave(&sis_model.device);
    if(e) {fprintf(stderr,"case %u execute=%d phase=%u\n",cases,e,sis_model.device.failed_phase);abort();}
    assert(!memcmp(saved,sis_model.regs,sizeof(saved)));
    assert(sis_model.module==0x40);
    struct render3d_job job={0};while(!render3d_scalar_slice(&request,ref,&job,&host)) {}
    compare();cases++;
}
static void differential(void)
{
    sis_model_init(64,64);sis_model.device.qualified=sis_model.device.minimum_passed=true;
    sis_model.device.fullsize_qualified=sis_model.device.perspective_qualified=true;
    sis_model_resources(&hardware,16,16,true,true);sis_model_resources(&reference,16,16,false,true);
    request=(struct render3d_request){.flags=SIS3D_FEATURES,.count=3,.clear_color=0x80604020,.clear_depth=65535};
    for(unsigned i=0;i<3;i++) {request.vertices[i]=(struct render3d_vertex){i==1 ? 16<<16 : 0,i==2 ? 16<<16 : 0,
        16384,65536,0xc0806040,i==1 ? 65536 : 0,i==2 ? 65536 : 0};request.uv1[i][0]=request.vertices[i].v;request.uv1[i][1]=request.vertices[i].u;}
    struct render3d_resource *hw[5];resources(&hardware,hw);
    struct ciuki_r3d_caps caps;sis3d_backend()->query_caps(&sis_model.device,&caps);
    assert(caps.features==SIS3D_FEATURES && sis3d_backend()->features==SIS3D_FEATURES);
    uint64_t writes=sis_model.writes;
    for(unsigned flag=R3D_STENCIL_TEST;flag<=R3D_CLEAR_STENCIL;flag<<=1) {
        request.flags=SIS3D_FEATURES|flag;
        assert(sis3d_backend()->validate(&sis_model.device,&request,hw)==-EINVAL);
        assert(sis_model.writes==writes);
    }
    request.flags=SIS3D_FEATURES;
    for(unsigned filter=0;filter<5;filter++) for(unsigned mode=0;mode<4;mode++) {
        if(mode==R3D_ADD) continue;
        for(unsigned stage=0;stage<2;stage++) request.state.sampler[stage]=(struct render3d_sampler){mode,filter,1,1};
        run_case();
    }

    for(unsigned fmt=0;fmt<6;fmt++) for(unsigned fmt1=0;fmt1<6;fmt1++) {
        for(unsigned side=0;side<2;side++) for(unsigned stage=0;stage<2;stage++) {
            struct render3d_resource *r=&(side ? reference : hardware).contexts[0].resources[stage ? 4 : 2];
            unsigned format=stage ? fmt1 : fmt;r->format=format;r->resident=false;
            for(unsigned i=0;i<r->bytes/4;i++) {
                uint32_t c=0x80906030u;
                if(format==R3D_RGB565) c=0xff946131u;
                if(format==R3D_ARGB4444) c=0x88996633u;
                if(format==R3D_A8) c=0x80ffffffu;
                if(format==R3D_L8) c=0xff606060u;
                ((uint32_t *)r->shadow)[i]=c;
            }
        }
        for(unsigned mode=0;mode<4;mode++) {
            if(mode==R3D_ADD || (mode==R3D_DECAL && (fmt==R3D_A8 || fmt1==R3D_A8))) continue;
            for(unsigned stage=0;stage<2;stage++) request.state.sampler[stage]=(struct render3d_sampler){mode,R3D_BILINEAR,0,0};
            run_case();
        }
    }
    request.state.sampler[0]=(struct render3d_sampler){R3D_MODULATE,R3D_BILINEAR,0,0};
    request.state.sampler[1]=request.state.sampler[0];
    for(unsigned depth=0;depth<8;depth++) for(unsigned alpha=0;alpha<8;alpha++) {
        request.state.depth_func=depth;request.state.alpha_test=1;request.state.alpha_func=alpha;request.state.alpha_ref=128;
        run_case();
    }
    request.state.alpha_test=0;request.state.depth_func=R3D_LESS;
    for(unsigned src=0;src<10;src++) for(unsigned dst=0;dst<10;dst++) {
        request.state.blend=1;request.state.source=src;request.state.destination=dst;
        if(!render3d_validate_state(&request)) run_case();
    }
    request.state.blend=0;request.state.flat=1;request.flat_color[0]=0xff80a0c0;run_case();
    request.state.flat=0;
    for(unsigned i=0;i<3;i++) request.vertices[i].rhw=32768u<<i;
    run_case();
    assert(!render3d_close(&hardware));assert(!render3d_close(&reference));sis_model_destroy();
    printf("PASS SiS MMIO differential: %u state cases, two stages, filters/mips, depth/alpha, 64 blend pairs, flat, perspective; exact restore\n",cases);
}
static void qualification(bool expire)
{
    sis_model_init(256,64);sis_model_resources(&hardware,64,64,true,false);sis_model.device.consumer=&hardware;
    assert(!sis3d_backend()->qualified(&sis_model.device,42));
    assert(!sis3d_probe(&sis_model.device));assert(!sis3d_backend()->qualified(&sis_model.device,42));
    assert(!render3d_close(&hardware));
    sis_model.device.fullsize_testing=true;sis_model_resources(&hardware,256,64,true,true);sis_model_resources(&reference,256,64,false,true);
    sis_model.device.fullsize_testing=false;sis_model.device.consumer=&hardware;
    uint64_t writes=sis_model.writes;
    if(expire) sis_model.clock+=SIS3D_QUALIFY_US;
    int e=sis3d_fullsize_probe(&sis_model.device,&reference);
    if(e && !expire) fprintf(stderr,"qualification error=%d precision=%d phase=%u expected=%08x actual=%08x samples=%u\n",e,sis_model.device.precision_error,sis_model.device.precision_phase,sis_model.device.expected,sis_model.device.actual,sis_model.device.precision_samples);
    if(expire) {
        assert(e==-ETIMEDOUT && !sis_model.device.lost && sis_model.engine.active);
        assert(!sis3d_backend()->qualified(&sis_model.device,42) && writes==sis_model.writes);
    } else { assert(!e);assert(sis3d_backend()->qualified(&sis_model.device,42)); }
    assert(!sis3d_backend()->qualified(&sis_model.device,43));
    assert(!render3d_close(&hardware));assert(!render3d_close(&reference));sis_model_destroy();
    puts(expire ? "PASS SiS qualification budget: clean refusal, no new emission, healthy 2D retained" :
        "PASS SiS Q1, Q2, 23 Q3 precision phases, Q4 generation admission, guarded readback and restore");
}

static void faults(unsigned variant)
{
    sis_model_init(64,64);sis_model_resources(&hardware,64,64,true,false);sis_model.device.consumer=&hardware;
    uint32_t before[0x10000/4];memcpy(before,sis_model.regs,sizeof(before));
    if(variant==0) sis_model.drop=true;
    if(variant==1) sis_model.corrupt_guard=true;
    if(variant==2) sis_model.dead=true;
    if(variant==3) {sis_model.full=true;sis_model.stuck=true;}
    if(variant==4) {sis_model.hang_after_fire=true;sis_model.stuck=true;}
    if(variant==5) sis_model.bad_restore=true;
    int e=sis3d_probe(&sis_model.device);assert(e);
    assert(!sis3d_backend()->qualified(&sis_model.device,42));assert(!sis_model.locks);
    if(variant<2) assert(!memcmp(before,sis_model.regs,sizeof(before)));
    /* fx-3dquar: a restored numeric miss is a contained refusal (2D kept);
     * a guard overrun, dead MMIO, no idle proof or a failed restore charges. */
    if(variant==0) assert(!sis_model.device.lost && sis_model.engine.active && sis_model.device.refused &&
        sis_model.device.contained && !sis_model.device.dirty && !sis_model.engine.quarantined);
    else assert(sis_model.device.lost && sis_model.engine.quarantined && !sis_model.engine.active && !sis_model.device.contained);
    if(variant==2 || variant==3) assert(!sis_model.writes && !sis_model.memory_writes);
    if(variant==3 || variant==4) assert(sis_model.reads<=3*SIS3D_READ_LIMIT+1000);
    assert(!render3d_close(&hardware));sis_model_destroy();
    if(variant==0) {
        /* fx-3dquar: a run-time loss of an idle, untouched engine is
         * contained (3D lost, 2D kept); without an idle proof it charges. */
        sis_model_init(64,64); sis3d_backend()->quarantine(&sis_model.device);
        assert(sis_model.device.lost && sis_model.device.contained && sis_model.engine.active && !sis_model.engine.quarantined);
        sis_model_destroy();
        sis_model_init(64,64); sis_model.engine.cpu_safe=false; sis3d_backend()->quarantine(&sis_model.device);
        assert(sis_model.device.lost && !sis_model.device.contained && sis_model.engine.quarantined && !sis_model.engine.active);
        sis_model_destroy();
    }
    printf("PASS SiS probe fault %u: error=%d; bounded waits, admission closed, restoration or retained busy engine\n",variant,e);
}
static unsigned random_word(unsigned *s) {*s=*s*1664525u+1013904223u;return *s;}
static void fuzz(void)
{
    sis_model_init(64,64);sis_model_resources(&hardware,64,64,true,false);struct render3d_resource *r[5];resources(&hardware,r);
    const struct render3d_backend *b=sis3d_backend();
    request=(struct render3d_request){.flags=R3D_FEATURES,.count=3,.clear_depth=65535};
    for(unsigned i=0;i<3;i++) request.vertices[i]=(struct render3d_vertex){i==1 ? 64<<16 : 0,i==2 ? 64<<16 : 0,16384,65536,0xffffffff,0,0};
    struct render3d_request *clean=malloc(sizeof(request));assert(clean);*clean=request;
    unsigned seed=0x300630,refused=0;
    for(unsigned i=0;i<20000;i++) {
        request=*clean;unsigned value=random_word(&seed);
        switch(i%12) {
        case 0:request.flags=value;break;case 1:request.count=value;break;
        case 2:request.vertices[0].x=(int32_t)value;break;case 3:request.vertices[0].rhw=value;break;
        case 4:request.vertices[0].u=(int32_t)value;break;case 5:request.state.source=value;break;
        case 6:request.state.sampler[0].filter=value;break;case 7:request.state.sampler[0].combine=value;break;
        case 8:request.clear_depth=value;break;case 9:request.vertices[0].z=value;break;
        case 10:request.state.alpha_ref=value;break;default:request.uv1[0][0]=(int32_t)value;break;
        }
        uint64_t writes=sis_model.writes,memory=sis_model.memory_writes;
        int e=b->validate(&sis_model.device,&request,r);
        if(e) {refused++;assert(b->execute(&sis_model.device,&request,r)==e);}
        assert(writes==sis_model.writes && memory==sis_model.memory_writes);
        struct sis3d_write words[27];(void)sis3d_triangle(&request,0,words);
    }
    request=*clean;
    for(unsigned i=0;i<2000;i++) {
        struct render3d_resource saved=*r[0];r[0]->offset=random_word(&seed);r[0]->reserved=random_word(&seed);
        assert(b->validate(&sis_model.device,&request,r));assert(!sis_model.writes);*r[0]=saved;
    }
    assert(refused>19000);free(clean);assert(!render3d_close(&hardware));sis_model_destroy();
    printf("PASS SiS validator/encoder fuzz: 20000 states (%u refusals), 2000 malformed extents, zero invalid emission\n",refused);
}
static void service(void)
{
    sis_model_init(64,64);const struct render3d_backend *b=sis3d_backend();
    render3d_init(&hardware,&host,42,b,&sis_model.device,sis_model.device.heap);
    uint32_t c,t,z,tex;
    assert(render3d_create_context(&hardware,7,R3D_HARDWARE_REQUIRED,&c)==-EOPNOTSUPP);
    assert(!render3d_create_context(&hardware,7,R3D_AUTO,&c));assert(!hardware.contexts[0].hardware);
    assert(!render3d_close(&hardware));
    sis_model.device.qualified=sis_model.device.minimum_passed=sis_model.device.fullsize_qualified=sis_model.device.perspective_qualified=true;
    for(unsigned i=0;i<7;i++) {
        sis_model.engine.generation=SIS_315;
        assert(!b->qualified(&sis_model.device,42));
    }
    sis_model.engine.generation=SIS_300;
    render3d_init(&hardware,&host,42,b,&sis_model.device,sis_model.device.heap);
    assert(!render3d_create_context(&hardware,7,R3D_AUTO,&c));assert(hardware.contexts[0].hardware);
    assert(!render3d_create_resource(&hardware,7,c,R3D_COLOR,16,16,0,0,&t));
    assert(!render3d_create_resource(&hardware,7,c,R3D_D16,16,16,0,0,&z));
    uint32_t pixels[16];for(unsigned i=0;i<16;i++) pixels[i]=0xff4080c0;
    assert(!render3d_create_resource(&hardware,7,c,R3D_TEXTURE,4,4,pixels,sizeof(pixels),&tex));
    for(unsigned flags=1;flags<=63;flags++) {
        request=(struct render3d_request){.flags=flags,.target=t,.clear_depth=65535,.count=3};
        if(flags&(R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE)) request.depth=z;
        if(flags&R3D_TEXTURED) request.texture=tex;
        if(flags&R3D_COPY) {unsigned copy;assert(!render3d_create_resource(&hardware,7,c,R3D_LINEAR_COLOR,16,16,0,0,&copy));request.copy_target=copy;}
        for(unsigned i=0;i<3;i++) request.vertices[i]=(struct render3d_vertex){i==1 ? 16<<16 : 0,i==2 ? 16<<16 : 0,16384,65536,0xffffffff,0,0};
        struct render3d_fence f;assert(!render3d_submit(&hardware,7,c,&request,sizeof(request),&f));
        while(hardware.queued) assert(render3d_step(&hardware)==1);
        assert(!render3d_wait(&hardware,7,c,f,0));
        if(flags&R3D_COPY) assert(!render3d_destroy_resource(&hardware,7,c,request.copy_target));
    }
    uint64_t writes=sis_model.writes;
    request.state.sampler[0].combine=R3D_ADD;request.flags=R3D_TEXTURED|R3D_CLEAR_COLOR;request.depth=request.copy_target=0;
    struct render3d_fence f;assert(!render3d_submit(&hardware,7,c,&request,sizeof(request),&f));
    while(hardware.queued) assert(render3d_step(&hardware)==1);
    assert(!render3d_wait(&hardware,7,c,f,0) && sis_model.writes==writes);
    /* fx-gl-fallback: the refused ADD job ran on the scalar path only; the
     * context keeps the hardware and the next MODULATE job reaches the model. */
    assert(hardware.contexts[0].hardware);
    request.state.sampler[0].combine=R3D_MODULATE;
    assert(!render3d_submit(&hardware,7,c,&request,sizeof(request),&f));
    while(hardware.queued) assert(render3d_step(&hardware)==1);
    assert(!render3d_wait(&hardware,7,c,f,0) && sis_model.writes>writes && hardware.contexts[0].hardware);
    assert(!render3d_close(&hardware));sis_model_destroy();
    puts("PASS SiS service: unqualified/315 software, 63 flag combinations, fenced execution, unsupported ADD emits zero writes");
}

static void layouts(void)
{
    unsigned cases=0;
    for(unsigned w=1;w<=1024;w*=2) for(unsigned h=1;h<=1024;h*=2) for(unsigned f=0;f<6;f++) {
        struct render3d_resource r={.kind=R3D_TEXTURE,.width=w,.height=h,.pitch=w*4,.format=f};
        unsigned width=w,height=h;
        do {
            r.level_offset[r.levels++]=r.bytes;r.bytes+=width*height*4;
            if(width==1 && height==1) break;
            width=width>1 ? width/2 : 1;height=height>1 ? height/2 : 1;
        }while(r.levels<11);
        unsigned offset=0;
        for(unsigned l=0;l<r.levels;l++) {
            width=w>>l;if(!width) width=1;height=h>>l;if(!height) height=1;
            struct sis3d_level result;assert(!sis3d_mip_layout(&r,l,&result));
            assert(result.offset==offset && result.pitch==width*4 && result.width==width && result.height==height);
            offset=(offset+width*height*4+15)/16*16;cases++;
        }
        assert(sis3d_texture_bytes(&r)==(offset+4095)/4096*4096);
    }
    sis_model_init(640,480);
    struct render3d_extent heap;uint32_t required;
    sis_model.engine.fb.size=3*1024*1024;sis_model.engine.cursor_offset=8*1024*1024-4096;
    assert(!sis3d_mode_heap(&sis_model.engine,&sis_model.engine.fb,8*1024*1024,&heap,&required));
    assert(heap.first==3*1024*1024 && heap.first+heap.bytes==sis_model.engine.cursor_offset);
    assert(sis3d_mode_heap(&sis_model.engine,&sis_model.engine.fb,4*1024*1024,&heap,&required)==-EOPNOTSUPP);
    /* fx-gpuhist round 25 (lead decision 3): an R5G6B5 16 bpp desktop plans the same heap (Mesa 7.11.2 sisFillInModes
     * builds 5:6:5 visuals at 16 bpp) and the qualified owner stays qualified on it; a 5:5:5 desktop (no upstream
     * visual, refused by sis_mode_supported) is refused by both. */
    uint32_t required32=required;
    assert(!sis3d_mode_heap(&sis_model.engine,&sis_model.engine.fb,8*1024*1024,&heap,&required32));
    struct fb_device fb32=sis_model.engine.fb;
    sis_model.engine.fb=(struct fb_device){.present=true,.mapped=fb32.mapped,.generation=42,.width=640,.height=480,.bpp=16,
        .pitch=1280,.size=3*1024*1024,.red_size=5,.red_pos=11,.green_size=6,.green_pos=5,.blue_size=5};
    uint32_t required16=0;
    assert(!sis3d_mode_heap(&sis_model.engine,&sis_model.engine.fb,8*1024*1024,&heap,&required16));
    assert(heap.first==3*1024*1024 && heap.first+heap.bytes==sis_model.engine.cursor_offset && required16==required32);
    sis_model.device.qualified=sis_model.device.minimum_passed=sis_model.device.fullsize_qualified=sis_model.device.perspective_qualified=true;
    assert(sis3d_backend()->qualified(&sis_model.device,42));
    struct fb_device rgb565=sis_model.engine.fb;
    sis_model.engine.fb.green_size=5;sis_model.engine.fb.red_pos=10;
    assert(sis3d_mode_heap(&sis_model.engine,&sis_model.engine.fb,8*1024*1024,&heap,&required16)==-EOPNOTSUPP);
    assert(!sis3d_backend()->qualified(&sis_model.device,42));
    sis_model.engine.fb=rgb565;sis_model.engine.fb.bpp=24;sis_model.engine.fb.pitch=1920;
    assert(!sis3d_backend()->qualified(&sis_model.device,42));
    sis_model.engine.fb=fb32;assert(sis3d_backend()->qualified(&sis_model.device,42));
    sis_model.device.qualified=sis_model.device.minimum_passed=sis_model.device.fullsize_qualified=sis_model.device.perspective_qualified=false;
    sis_model_destroy();printf("PASS SiS layout: %u independent mip/pitch fixtures through 1024, six formats, measured 2D reserve and UMA bounds; "
        "R5G6B5 16 bpp desktop planned and qualified as 32 bpp, 5:5:5 and 24 bpp refused (round 25)\n",cases);
}
static void eviction(void)
{
    sis_model_init(64,64);sis_model.device.texture_bytes=SIS3D_TEXTURE_MIN;
    sis_model.device.qualified=sis_model.device.minimum_passed=sis_model.device.fullsize_qualified=sis_model.device.perspective_qualified=true;
    render3d_init(&hardware,&host,42,sis3d_backend(),&sis_model.device,sis_model.device.heap);
    unsigned c,target,tex[8];assert(!render3d_create_context(&hardware,7,R3D_HARDWARE_REQUIRED,&c));
    assert(!render3d_create_resource(&hardware,7,c,R3D_COLOR,16,16,0,0,&target));
    uint32_t *pixels=calloc(128*128,4);assert(pixels);
    for(unsigned i=0;i<8;i++) {for(unsigned p=0;p<128*128;p++) pixels[p]=0xff000000u|i*0x10203;
        assert(!render3d_create_resource(&hardware,7,c,R3D_TEXTURE,128,128,pixels,128*128*4,&tex[i]));}
    free(pixels);
    for(unsigned i=0;i<16;i++) {
        request=(struct render3d_request){.flags=R3D_TEXTURED|R3D_CLEAR_COLOR,.target=target,.texture=tex[i%8],.count=3};
        for(unsigned j=0;j<3;j++) request.vertices[j]=(struct render3d_vertex){j==1 ? 16<<16 : 0,j==2 ? 16<<16 : 0,0,65536,0xffffffff,0,0};
        struct render3d_fence f;assert(!render3d_submit(&hardware,7,c,&request,sizeof(request),&f));
        struct render3d_resource *r=&hardware.contexts[0].resources[1+i%8];
        assert(r->references==1 && !r->resident);
        if(i==15) assert(!render3d_destroy_resource(&hardware,7,c,tex[i%8]));
        while(hardware.queued) assert(render3d_step(&hardware)==1);
        assert(!render3d_wait(&hardware,7,c,f,0));
        assert(((uint32_t *)hardware.contexts[0].resources[0].shadow)[0]==(0xff000000u|(i%8)*0x10203));
    }
    assert(!render3d_close(&hardware));sis_model_destroy();puts("PASS SiS 256 KiB pool: immutable upload, LRU eviction/reupload, queued pin and pending-free fence");
}
/* fx-trust-hw, owner decision 2026-11-10: with sis3d_precision_gate off a
 * numeric difference from the scalar model is diagnostics (3D and
 * perspective stay qualified); with it on the same difference refuses; a
 * guard overrun or a hung engine still disables 3D. */
static void nogate(void)
{
    for(unsigned variant=0;variant<4;variant++) {
        sis3d_precision_gate=variant==1;
        sis_model_init(256,64);sis_model_resources(&hardware,64,64,true,false);sis_model.device.consumer=&hardware;
        assert(!sis3d_probe(&sis_model.device));assert(!render3d_close(&hardware));
        sis_model.device.fullsize_testing=true;sis_model_resources(&hardware,256,64,true,true);sis_model_resources(&reference,256,64,false,true);
        sis_model.device.fullsize_testing=false;sis_model.device.consumer=&hardware;
        if(variant<2) sis_model.color_bias=6;
        if(variant==2) sis_model.corrupt_guard=true;
        if(variant==3) {sis_model.hang_after_fire=true;sis_model.stuck=true;}
        int e=sis3d_fullsize_probe(&sis_model.device,&reference);
        printf("SiS nogate variant=%u: e=%d qualified=%u perspective=%u mismatches=%u channel_error=%u lost=%u\n",variant,e,
            sis3d_backend()->qualified(&sis_model.device,42),sis_model.device.perspective_qualified,
            sis_model.device.oracle_mismatches,sis_model.device.max_channel_error,sis_model.device.lost);
        if(variant==0) assert(!e && sis3d_backend()->qualified(&sis_model.device,42) && sis_model.device.oracle_mismatches &&
            sis_model.device.max_channel_error>2 && !sis_model.device.precision_samples);
        else assert(e && !sis3d_backend()->qualified(&sis_model.device,42));
        if(variant>=2) assert(sis_model.device.lost);
        assert(!sis_model.locks);
        assert(!render3d_close(&hardware));assert(!render3d_close(&reference));sis_model_destroy();
    }
    puts("PASS SiS owner decision 2026-11-10: reference mismatch is diagnostics, guard/hang faults still disable 3D");
}
int main(int argc,char **argv)
{
    /* The existing cases test the oracle itself (fx-trust-hw). */
    sis3d_precision_gate=!(argc>1 && !strcmp(argv[1],"nogate"));
    if(argc>1 && !strcmp(argv[1],"nogate")) nogate(); else
    if(argc>1 && !strcmp(argv[1],"qualification")) qualification(false);
    else if(argc>1 && !strcmp(argv[1],"budget")) qualification(true);
    else if(argc>1 && !strcmp(argv[1],"layouts")) layouts();
    else if(argc>1 && !strcmp(argv[1],"eviction")) eviction();
    else if(argc>1 && !strcmp(argv[1],"fuzz")) fuzz();
    else if(argc>1 && !strcmp(argv[1],"service")) service();
    else if(argc>2 && !strcmp(argv[1],"fault")) faults((unsigned)atoi(argv[2]));
    else differential();
    return 0;
}
