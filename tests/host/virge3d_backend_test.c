/* S3d candidate differential, refusal, extent and frozen-engine evidence.
 * GPL-2.0-only */
#include <ciuki/kernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include "virge3d_model.h"
static struct virge_model model;
static struct virge3d_device device;
static struct render3d_request request;
static struct render3d_resource resources[4],reference[4];
static struct render3d_resource *refs[R3D_REFS],*oracle[R3D_REFS];
static uint32_t colors[8192],copies[8192],expected[8192],expected_copy[8192],texture[16];
static uint16_t depths[8192],expected_depth[8192];
static const struct render3d_backend *backend;
void klog(const char *format,...) { (void)format; }
static unsigned probe_allocations,marker_begins,marker_ends,self_checks;
static bool marker_retained,claim_ok,fail_2d,fail_clear;
static unsigned fail_allocation,allocation_calls;
static uint32_t random_state=0x172f8931;
static uint32_t rnd(void) { random_state^=random_state<<13; random_state^=random_state>>17; return random_state^=random_state<<5; }
static void setup(void)
{
    vm_init(&model,&device);
    memset(resources,0,sizeof(resources)); memset(refs,0,sizeof(refs)); memset(oracle,0,sizeof(oracle));
    memset(colors,0,sizeof(colors)); memset(copies,0,sizeof(copies));
    for (unsigned i=0;i<8192;i++) colors[i]=expected[i]=0xff315578,depths[i]=expected_depth[i]=40000;
    for (unsigned i=0;i<16;i++) texture[i]=0xff000000|((i*13)<<16)|((255-i*11)<<8)|(i*7);
    void *data[]={colors,depths,texture,copies},*refdata[]={expected,expected_depth,texture,expected_copy};
    unsigned kinds[]={R3D_COLOR,R3D_D16,R3D_TEXTURE,R3D_LINEAR_COLOR};
    uint32_t at=model.first;
    for (unsigned i=0;i<4;i++) {
        unsigned side=i==2 ? 4 : 64;
        resources[i]=(struct render3d_resource){.live=true,.hardware=true,.kind=kinds[i],.width=side,.height=side,
            .pitch=side*(i==1 ? 2 : 4),.bytes=side*side*(i==1 ? 2 : 4),.shadow=data[i],
            .format=i==2 ? R3D_RGB565 : 0,.levels=i==2 ? 1 : 0};
        assert(!backend->layout(&device,&resources[i])); resources[i].offset=at; at+=resources[i].reserved;
        reference[i]=resources[i]; reference[i].shadow=refdata[i];
        refs[i]=&resources[i]; oracle[i]=&reference[i];
    }
    for (unsigned i=0;i<8192;i++) colors[i]=expected[i]=virge3d_rgb565(colors[i]);
    for (unsigned i=0;i<16;i++) texture[i]=virge3d_rgb565(texture[i]);
    request=(struct render3d_request){.flags=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY,
        .count=3,.clear_color=0xff31557b,.clear_depth=40000};
    request.vertices[0]=(struct render3d_vertex){.x=4*65536,.y=4*65536,.z=20000,.rhw=65536,.color=0xff1040f0,.u=24576,.v=40960};
    request.vertices[1]=(struct render3d_vertex){.x=4*65536,.y=28*65536,.z=20000,.rhw=65536,.color=0x8020d030,.u=24576,.v=40960};
    request.vertices[2]=(struct render3d_vertex){.x=52*65536,.y=4*65536,.z=20000,.rhw=65536,.color=0x40e02060,.u=24576,.v=40960};
}
static unsigned quantized_channel(uint32_t p,unsigned c)
{ return c==0 ? (p>>3)&31 : c==1 ? (p>>10)&63 : (p>>19)&31; }
static void differential(void)
{
    assert(!backend->validate(&device,&request,refs));
    uint32_t before[0x10000/4]; memcpy(before,model.reg,sizeof(before));
    assert(!backend->enter(&device)); assert(!backend->execute(&device,&request,refs));
    assert(!backend->idle(&device)); backend->leave(&device);
    struct render3d_job job={0};
    while (!render3d_scalar_slice(&request,oracle,&job,0)) {}
    for (unsigned i=0;i<resources[0].width*resources[0].height;i++) {
        uint32_t want=virge3d_rgb565(expected[i]);
        for (unsigned c=0;c<3;c++) {
            int error=(int)quantized_channel(colors[i],c)-(int)quantized_channel(want,c);
            if (error>1 || error< -1) {
                fprintf(stderr,"pixel %u c%u got=%08x expected=%08x error=%d flags=%u flat=%u blend=%u\n",i,c,colors[i],want,error,request.flags,request.state.flat,request.state.blend);
                abort();
            }
        }
        assert(depths[i]==expected_depth[i]);
        if (request.flags&R3D_COPY) assert(copies[i]==colors[i]);
    }
    assert(!memcmp(before,model.reg,sizeof(before)));
    assert(!device.lost && !model.quarantines && !model.locked);
    assert(model.ram[model.first-1]==0x59);
    /* The page beyond each allocated surface is untouched. */
    assert(model.ram[resources[3].offset+resources[3].reserved]==0x59);
}
static void refused(void)
{
    unsigned writes=model.writes,memory=model.memory_writes;
    assert(backend->validate(&device,&request,refs)==-EOPNOTSUPP);
    assert(!backend->enter(&device));
    assert(backend->execute(&device,&request,refs)==-EOPNOTSUPP);
    backend->leave(&device);
    assert(writes==model.writes && memory==model.memory_writes);
}
static void *alloc_mem(void *ctx,size_t n) { (void)ctx; return calloc(1,n); }
static void free_mem(void *ctx,void *p) { (void)ctx; free(p); }
static void fallback(void)
{
    setup(); struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    struct render3d_host host={&model,alloc_mem,free_mem,vm_now,0};
    render3d_init(s,&host,42,backend,&device,device.heap);
    uint32_t id;
    assert(render3d_create_context(s,7,R3D_HARDWARE_REQUIRED,&id)==-EOPNOTSUPP);
    assert(!render3d_create_context(s,7,R3D_AUTO,&id)); assert(!s->contexts[0].hardware);
    struct ciuki_r3d_caps caps; render3d_backend_caps(s,&caps); assert(!caps.features);
    assert(backend->attach(s,&host,42)==-EOPNOTSUPP);
    assert(!render3d_close(s)); free(s); assert(!model.writes && !model.memory_writes);
}
static void *probe_alloc(void *ctx,size_t n)
{
    (void)ctx;
    if (++allocation_calls==fail_allocation) return 0;
    void *p=calloc(1,n); if (p) probe_allocations++; return p;
}
static void probe_free(void *ctx,void *p)
{ (void)ctx; assert(p && probe_allocations); probe_allocations--; free(p); }
static bool claim_valid(void *ctx,struct render3d_extent heap,uint32_t generation)
{
    struct virge_model *m=ctx;
    return claim_ok && heap.first==m->first && heap.bytes==m->end-m->first && generation==42;
}
static int marker_begin(void *ctx,const char *key,uint16_t vendor,uint16_t chip)
{ (void)ctx; assert(!strcmp(key,"3d-s3virge") && vendor==0x5333 && chip==0x5631);
  marker_begins++; if (marker_retained) return -EEXIST; marker_retained=true; return 0; }
static int marker_end(void *ctx,const char *key,uint16_t vendor,uint16_t chip)
{ (void)ctx; assert(!strcmp(key,"3d-s3virge") && vendor==0x5333 && chip==0x5631);
  marker_ends++; if (fail_clear) return -EIO; marker_retained=false; return 0; }
static int check_2d(void *ctx)
{ (void)ctx; self_checks++; assert(!model.locked); return fail_2d ? -EIO : 0; }
static void probe_tests(void)
{
    for (unsigned variant=0;variant<14;variant++) {
        setup(); assert(!probe_allocations);
        marker_begins=marker_ends=self_checks=allocation_calls=fail_allocation=0;
        marker_retained=fail_2d=fail_clear=false; claim_ok=true;
        struct virge3d_probe_host p={.host={&model,probe_alloc,probe_free,vm_now,0},
            .claim_valid=claim_valid,.marker_begin=marker_begin,.marker_end=marker_end,
            .check_2d=check_2d,.rgb565_attachment=true};
        switch (variant) {
        case 0:break;
        case 1:device.mode_width=640;device.mode_height=480;break;
        case 2:p.rgb565_attachment=false;break;
        case 3:claim_ok=false;break;
        case 4:marker_retained=true;break;
        case 5:model.fifo_stuck=model.clock_stuck=true;break;
        case 6:p.budget_us=1;break;
        case 7:model.damage=true;break;
        case 8:model.restore_fault=true;break;
        case 9:fail_2d=true;break;
        case 10:fail_clear=true;break;
        case 11:fail_allocation=7;break;
        case 12:device.mode_width=device.mode_height=1024;break;
        case 13:model.drop=true;break; /* restored, idle, wrong pixels */
        }
        int e=virge3d_probe(&device,&p);
        if (variant<2 || variant==4 || variant==10) {
            assert(!e && backend->qualified(&device,42) && !backend->qualified(&device,43));
            assert(device.fullsize_qualified && device.precision_qualified && (variant==10 || !marker_retained));
            assert(marker_begins==1 && marker_ends==1 && self_checks==1 && model.draws==32);
        } else {
            assert(e && !backend->qualified(&device,42));
            if (variant==2 || variant==3 || variant==4 || variant==11 || variant==12)
                assert(!model.writes && !model.memory_writes);
            if (variant==5 || variant==7 || variant==8 || variant==9)
                assert(device.lost && marker_retained && !marker_ends);
            if (variant==6) assert(!device.lost && !marker_retained && marker_ends==1);
            /* fx-3dquar: no idle proof, a guard overrun, a failed restore or
             * 2D check charge the 2D owner; wrong pixels or a spent budget on
             * a restored, idle engine refuse 3D only and clear the marker. */
            if (variant==5 || variant==7 || variant==8 || variant==9)
                assert(device.charged && model.quarantines==1 && !device.contained);
            if (variant==6 || variant==13) assert(device.refused && device.contained && !device.charged &&
                !model.quarantines && !device.lost && !marker_retained && marker_ends==1 && !device.dirty);
            if (variant==10) assert(marker_retained && marker_ends==1);
        }
        assert(!probe_allocations && !model.locked);
    }
}
/* fx-trust-hw, owner decision 2026-11-10: with virge3d_precision_gate off a
 * Q2/Q3 numeric difference from the scalar model is diagnostics (the
 * candidate qualifies); with it on it refuses; a Q1 difference, a stuck FIFO
 * or a damaged guard still refuse. */
static void nogate_tests(void)
{
    for (unsigned variant=0;variant<5;variant++) {
        virge3d_precision_gate=variant==1;
        setup(); assert(!probe_allocations);
        marker_begins=marker_ends=self_checks=allocation_calls=fail_allocation=0;
        marker_retained=fail_2d=fail_clear=false; claim_ok=true;
        struct virge3d_probe_host p={.host={&model,probe_alloc,probe_free,vm_now,0},
            .claim_valid=claim_valid,.marker_begin=marker_begin,.marker_end=marker_end,
            .check_2d=check_2d,.rgb565_attachment=true};
        model.color_bias=variant<2 || variant==4 ? 24 : 0; model.bias_after=variant==4 ? 0 : 2;
        if (variant==2) model.fifo_stuck=model.clock_stuck=true;
        if (variant==3) model.damage=true;
        int e=virge3d_probe(&device,&p);
        printf("ViRGE nogate variant=%u: e=%d qualified=%u mismatches=%u lost=%u\n",variant,e,
            backend->qualified(&device,42),device.oracle_mismatches,device.lost);
        if (!variant || variant==4) assert(!e && backend->qualified(&device,42) && device.oracle_mismatches && !device.lost);
        else assert(e && !backend->qualified(&device,42));
        if (variant==2 || variant==3) assert(device.lost);
        assert(!probe_allocations && !model.locked);
    }
    virge3d_precision_gate=true;
    puts("ViRGE owner decision 2026-11-10: Q2/Q3 reference mismatch is diagnostics, Q1/FIFO/guard faults still refuse PASS");
}
int main(void)
{
    /* The existing cases test the oracle itself (fx-trust-hw). */
    virge3d_precision_gate=true;
    backend=virge3d_backend();
    nogate_tests();
    for (unsigned word=0;word<65536;word++) {
        unsigned r=(word>>11)*255/31,g=((word>>5)&63)*255/63,b=(word&31)*255/31;
        uint32_t result=virge3d_rgb565(0xff000000u|(r<<16)|(g<<8)|b);
        unsigned packed=((result>>19)<<11)|(((result>>10)&63)<<5)|((result>>3)&31);
        assert((packed&65535)==word && (result>>24)==255);
    }
    for (unsigned flags=1;flags<=63;flags++) {
        setup(); request.flags=flags;
        if (flags&R3D_TEXTURED) request.state.sampler[0].combine=R3D_REPLACE;
        differential();
    }
    for (unsigned i=0;i<240;i++) {
        setup(); request.state.flat=i%2; request.flat_color[0]=rnd();
        for (unsigned j=0;j<3;j++) request.vertices[j].color=rnd();
        request.state.depth_func=i%8; request.state.blend=(i/8)%2;
        request.state.source=R3D_SRC_ALPHA; request.state.destination=R3D_INV_SRC_ALPHA;
        differential();
    }
    for (unsigned compare=0;compare<8;compare++) for (unsigned z=39999;z<=40001;z++) {
        setup(); request.state.depth_func=compare;
        for (unsigned i=0;i<3;i++) request.vertices[i].z=z;
        differential();
    }
    for (unsigned height=1;height<=32;height++) {
        setup(); uint32_t at=model.first;
        for (unsigned i=0;i<4;i++) {
            if (i!=2) {
                resources[i].width=reference[i].width=128;
                resources[i].pitch=reference[i].pitch=128*(i==1 ? 2 : 4);
                resources[i].bytes=reference[i].bytes=128*64*(i==1 ? 2 : 4);
            }
            assert(!backend->layout(&device,&resources[i]));
            resources[i].offset=at; at+=resources[i].reserved;
        }
        request.vertices[0].x=request.vertices[1].x=65536;
        request.vertices[1].y=(4+height)*65536;
        request.vertices[2].x=(1+2*height)*65536;
        for (unsigned i=0;i<3;i++) request.vertices[i].color=rnd();
        differential();
    }
    for (unsigned coordinate=0;coordinate<18;coordinate++) {
        setup(); request.flags|=R3D_TEXTURED; request.state.sampler[0].combine=R3D_REPLACE;
        for (unsigned i=0;i<3;i++) {
            request.vertices[i].u=coordinate<16 ? ((coordinate%4)*2+1)*8192 : coordinate==16 ? 0 : 65535;
            request.vertices[i].v=coordinate<16 ? ((coordinate/4)*2+1)*8192 : coordinate==16 ? 65535 : 0;
            request.vertices[i].rhw=i ? 256 : 256*65536;
        }
        differential();
    }
    for (unsigned fuzz=0;fuzz<200;fuzz++) {
        setup();
        for (unsigned reg=0xb4d4;reg<=0xb57c;reg+=4) if (reg!=V3D_CMD) model.reg[reg/4]=rnd();
        /* Host read noise only occupies reserved fields here; sign bits in
         * start fields are constrained to zero by the source. */
        for (unsigned reg=0xb504;reg<=0xb57c;reg+=4) model.reg[reg/4]&=0x7fff7fff;
        differential();
    }
    for (unsigned i=0;i<12;i++) {
        setup();
        switch(i) {
        case 0:request.flags|=R3D_TEXTURE1;break;
        case 1:request.flags|=R3D_TEXTURED;request.state.sampler[0].filter=R3D_TRILINEAR;break;
        case 2:request.state.alpha_test=1;break;
        case 3:request.state.blend=1;request.state.source=R3D_DST_ALPHA;break;
        case 4:resources[0].offset=model.first-4096;break;
        case 5:resources[1].offset=resources[0].offset;break;
        case 6:request.vertices[1].rhw=0;break;
        case 7:request.vertices[1].z++;break;
        case 8:request.vertices[2].x+=65536;break;
        case 9:device.device=0x8a01;break;
        case 10:request.flags|=R3D_TEXTURED;request.state.sampler[0].combine=R3D_REPLACE;request.vertices[1].u++;break;
        default:request.flags|=R3D_TEXTURED;request.state.sampler[0].combine=R3D_REPLACE;resources[2].levels=2;break;
        }
        refused();
    }
    for (unsigned i=0;i<4000;i++) {
        setup();
        switch(i%5) {
        case 0:request.flags=rnd();break;
        case 1:request.state.depth_func=rnd();break;
        case 2:resources[0].offset=rnd();break;
        case 3:resources[0].reserved=rnd();break;
        default:request.vertices[rnd()%3].x=(int32_t)rnd();break;
        }
        if (backend->validate(&device,&request,refs)) refused();
    }
    for (unsigned i=0;i<6;i++) {
        setup(); assert(!backend->enter(&device));
        if (i==0) model.fifo_stuck=true;
        if (i==1) model.dead=true;
        if (i==2) model.fifo_stuck=model.clock_stuck=true;
        if (i==3) model.busy=true;
        if (i==4) model.damage=true;
        if (i==5) model.restore_fault=true;
        assert(backend->execute(&device,&request,refs)<0);
        assert(device.lost || (!model.writes && !model.memory_writes));
        /* fx-3dquar: none of these has an idle proof or a restored state. */
        assert(!device.lost || (device.charged && model.quarantines==1 && !device.contained));
        assert(model.reads<20000); backend->leave(&device);
    }
    /* fx-3dquar: a run-time loss of a restored, idle engine is contained. */
    setup(); backend->quarantine(&device);
    assert(device.lost && device.contained && !device.refused && !device.charged && !model.quarantines);
    for (unsigned i=1;i<81;i++) {
        setup(); model.fifo_after=i; assert(!backend->enter(&device));
        int e=backend->execute(&device,&request,refs);
        assert(!e || device.lost); assert(model.reads<20000); backend->leave(&device);
    }
    setup(); model.reg[0xb500/4]=0x8000000a;
    assert(!backend->enter(&device)); assert(backend->execute(&device,&request,refs)==-EOPNOTSUPP);
    backend->leave(&device); assert(!model.writes && !model.memory_writes);
    setup(); model.reg[0xb500/4]=0x8000000b; differential();
    setup(); model.reg[0xb550/4]=0x80000000;
    assert(!backend->enter(&device)); assert(backend->execute(&device,&request,refs)==-EOPNOTSUPP);
    backend->leave(&device); assert(!model.writes && !model.memory_writes);
    setup(); model.reg[0xb500/4]=0x9800000b; /* reserved opcode 3, AE=1 */
    assert(!backend->enter(&device)); assert(backend->execute(&device,&request,refs)==-EOPNOTSUPP);
    backend->leave(&device); assert(!model.writes && !model.memory_writes);
    fallback();
    probe_tests();
    puts("PASS ViRGE candidate: 63 feature combinations, 240 colour/blend cases, 24 D16 boundaries, 200 register snapshots; 4000 validator/extent mutations; FIFO starvation at 80 write boundaries, dead MMIO, frozen clock, guard/restore faults; 13 qualification paths; zero native admission");
    return 0;
}
