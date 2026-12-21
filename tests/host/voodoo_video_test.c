/* SPDX-License-Identifier: GPL-2.0-only
 * Actual Glide2/3 init adapters, copied transport and complete original
 * kernel video entries on the independent register model, native ASan/UBSan. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "voodoo_model.h"
#include "src/kernel/drivers/video/voodoo/voodoo_owner.h"
#include "sdk/voodoo/glide/glue_internal.h"
#ifdef CIUKI_GLIDE_SST1
#define CVG 0
#define PREFIX "SST"
#define FILE_ENV "VOODOO_FILE"
#define SECTION "[CFG]\n"
#else
#define CVG 1
#define PREFIX "SSTV2"
#define FILE_ENV "VOODOO2_FILE"
#define SECTION "[Voodoo2]\n"
#endif
extern int test_video(unsigned, unsigned, const struct cm_voodoo_timing *);
extern int test_video_counts(unsigned, unsigned, const struct cm_voodoo_timing *, unsigned, unsigned);
#if CVG
extern int test_buffers(unsigned,unsigned);
extern int test_buffers_invalid_base(void);
extern int test_pair_identity(void),test_pair_video(void),test_pair_ready(void);
#endif
static struct vm model;
static struct voodoo_owner owner;
static unsigned allocations, calls, fail_at, video_calls, query_calls, registry_on, capture_only;
static const struct cm_voodoo_timing *expected_timing;
static void *allocate(void *ctx, size_t bytes)
{
    (void)ctx;
    if (++calls==fail_at) return NULL;
    void *p=malloc(bytes); if (p) allocations++; return p;
}
static void free_memory(void *ctx, void *p) { (void)ctx; assert(p && allocations); allocations--; free(p); }
static const struct cg_ini_memory memory={NULL,allocate,free_memory};
static int acquire(void *p) { (void)p; return 0; }
static void release(void *p) { (void)p; }
static int exchange(unsigned cmd, void *p, uint32_t bytes)
{
    if (cmd==CM_VOODOO_QUERY_VIDEO) { query_calls++; return voodoo_owner_query_video(&owner,7,p,bytes,&memory); }
    if (cmd==CM_VOODOO_PAIR_VIDEO) return voodoo_owner_pair_video(&owner,7,p,bytes);
    if (cmd==CM_VOODOO_OPEN_VIDEO) {
        struct cm_voodoo_video *v=p;
        video_calls++;
        if (capture_only) {
            uint32_t at=0;
            for (unsigned i=0;i<CM_VOODOO_VIDEO_SETTINGS;i++) {
                char want[32]; snprintf(want,sizeof(want),"value-%u",i);
                assert(v->setting_bytes[i]==strlen(want)+1u);
                assert(!strcmp(v->data+at,want)); at+=v->setting_bytes[i];
            }
            assert(sizeof(*v)+at+v->text_bytes==bytes);
            return -22; /* inspect serialization without executing invalid numeric settings */
        }
        if (expected_timing) assert(!memcmp(&v->timing,expected_timing,sizeof(v->timing)));
        int e=voodoo_owner_control_video(&owner,7,p,bytes,&memory);
        if (!e) assert(owner.video && owner.video!=p && owner.board.video==owner.video);
        return e;
    }
    if (cmd==CM_VOODOO_QUERY_INI || cmd==CM_VOODOO_OPEN_INI) {
        if (cmd==CM_VOODOO_QUERY_INI) query_calls++;
        return voodoo_owner_control_ini(&owner,7,cmd,p,bytes,&memory);
    }
    return voodoo_owner_control(&owner,7,cmd,p,bytes);
}
static unsigned registry(const char *path,const char *name,char *out,unsigned size)
{
    (void)path;
    if (!registry_on) return 0;
    const char *value=!strcmp(name,"SSTV2_HSYNC") ? "0x02100062" :
        !strcmp(name,"SSTV2_VSYNC") ? "0x02000003" :
        !strcmp(name,"SSTV2_BACKPORCH") ? "0x0021002f" : NULL;
    if (!value) return 0;
    assert(size>strlen(value)); strcpy(out,value); return (unsigned)strlen(value);
}
static uint32_t bits(float n) { uint32_t r; memcpy(&r,&n,4); return r; }
static void closed(void);
static void paired(unsigned char *window)
{
    struct vm peer;
    vm_init(&model,CVG,DAC_ICS,4,2,4,4);
    vm_init(&peer,CVG,DAC_ICS,4,2,4,4);
    model.sli_cable=peer.sli_cable=1;
    const uint32_t phys[2]={0xd0000000u,0xd1000000u};
    model.cfg[4]=phys[0]; peer.cfg[4]=phys[1];
    if (!CVG) {
        model.tmu_config_word=(model.tmu_config_word & ~63u)|(3u<<3)|2u;
        peer.tmu_config_word=(peer.tmu_config_word & ~63u)|(2u<<3)|2u;
    }
    struct vm_pair_endpoint p[2]={{&model,&peer,0},{&model,&peer,1}};
    struct voodoo_io io={p,vm_pair_cfg_read,vm_pair_cfg_write,vm_pair_read,vm_pair_write,
        vm_pair_write16,vm_pair_now,vm_pair_delay},slave=io;
    slave.ctx=p+1;
    const struct voodoo_display display={NULL,acquire,release};
    assert(!voodoo_owner_claim(&owner,&io,CVG ? 2 : 1,2,&display));
    assert(!voodoo_owner_claim_peer(&owner,&slave,2,phys));
    struct cm_voodoo_glide_io client={exchange,window,0,registry};
    cm_voodoo_glide_bind(&client);
    assert(!cm_voodoo_glide_board());
    assert(cm_voodoo_glide_info()->sli && cm_voodoo_glide_info()->boards==2);
#if CVG
    assert(test_pair_identity());
#endif
    assert(test_video(7,0,NULL));
    assert(owner.board.sli_enabled && owner.board.mode->mem_offset==vm_pages(&model));
    assert(owner.peer_ini && owner.ini && owner.peer_ini!=owner.ini);
#if CVG
    assert(test_pair_video() && test_pair_ready());
#endif
    closed();
    assert(!owner.peer_ini && !owner.peer_board.video && !vm_enable(&peer) && peer.cfg[4]==phys[1]);
    assert(!allocations && !owner.pair_retained);
    cm_voodoo_glide_bind(NULL);
    vm_free(&model); vm_free(&peer);
    printf("original paired video client %s: discovery, separate INI state, original setup, peer result, full cleanup PASS\n",CVG ? "cvg" : "sst1");
}
static void closed(void)
{
    assert(!cm_voodoo_glide_close());
    assert(!allocations && !owner.video && !owner.ini && !owner.board.video);
    assert(owner.state==VOODOO_IDLE && owner.board.vga && !vm_enable(&model));
}
static void malformed(void)
{
    struct cm_voodoo_video *v=calloc(1,sizeof(*v)+8); assert(v);
    v->resolution=7; v->ncol=2; v->naux=1;
    uint64_t reads=model.reads,writes=model.writes;
    #define BAD() assert(voodoo_owner_control_video(&owner,7,v,sizeof(*v),&memory)==-22)
    assert(voodoo_owner_control_video(&owner,0,v,sizeof(*v),&memory)==-22);
    assert(voodoo_owner_control_video(&owner,7,v,sizeof(*v)-1,&memory)==-22);
    v->flags=2; BAD(); v->flags=0;
    v->ncol=4; BAD(); v->ncol=2;
    v->naux=2; BAD(); v->naux=1;
    v->timing_present=2; BAD(); v->timing_present=0;
    v->setting_bytes[0]=UINT32_MAX; BAD();
    v->setting_bytes[0]=4; memcpy(v->data,"abxc",4);
    assert(voodoo_owner_control_video(&owner,7,v,sizeof(*v)+4,&memory)==-22);
    memcpy(v->data,"a\0b\0",4);
    assert(voodoo_owner_control_video(&owner,7,v,sizeof(*v)+4,&memory)==-22);
    v->setting_bytes[0]=0; v->text_bytes=1; BAD(); v->text_bytes=0;
    v->timing_present=1; BAD(); v->timing_present=0;
    fail_at=calls+1;
    assert(voodoo_owner_control_video(&owner,7,v,sizeof(*v),&memory)==-12);
    fail_at=0;
    assert(model.reads==reads && model.writes==writes && !allocations);
    #undef BAD
    free(v);
}
static void configuration_allocation_failures(void)
{
    const char text[]=SECTION PREFIX "_HSYNC=0x02100062\n";
    const uint32_t count=sizeof(text)-1u, bytes=sizeof(struct cm_voodoo_video)+count;
    struct cm_voodoo_video *v=calloc(1,bytes); assert(v);
    v->resolution=7; v->ncol=2; v->naux=1; v->text_bytes=count;
    memcpy(v->data,text,count);
    struct cg_ini *parsed=NULL;
    unsigned before=calls;
    assert(!voodoo_ini_parse(&memory,!CVG,text,count,&parsed));
    unsigned parser_allocations=calls-before;
    voodoo_ini_destroy(parsed); assert(!allocations);
    for (unsigned i=1;i<=parser_allocations+1;i++) {
        uint64_t reads=model.reads,writes=model.writes;
        fail_at=calls+i;
        assert(voodoo_owner_control_video(&owner,7,v,bytes,&memory)==-12);
        fail_at=0;
        assert(!allocations && !owner.video && !owner.ini);
        assert(model.reads==reads && model.writes==writes && owner.state==VOODOO_IDLE);
    }
    free(v);
}
#if CVG
static void buffers(void)
{
    assert(test_video_counts(3,0,NULL,3,1)); /* 512x384: four allocated slots */
    assert(owner.board.buffer_capacity==4);
    uint32_t fifo=owner.board.fifo_start;
    model.check=1;
    for (unsigned colors=2;colors<=3;colors++) for (unsigned aux=0;aux<=1;aux++) {
        uint32_t shadow[3][256]; memcpy(shadow,owner.verifier.cur,sizeof(shadow));
        assert(test_buffers(colors,aux));
        unsigned value=colors==2 ? 0u : aux ? 2u : 1u;
        assert(((model.fbi[VR_FBIINIT5]>>9)&3u)==value);
        assert(owner.board.ncol==colors && owner.board.naux==aux);
        assert(owner.verifier.l.ncol==colors && owner.verifier.l.naux==aux);
        assert(cm_voodoo_glide_info()->ncol==colors && cm_voodoo_glide_info()->naux==aux);
        assert(owner.board.fifo_start==fifo && owner.board.buffer_capacity==4);
        assert(!memcmp(shadow,owner.verifier.cur,sizeof(shadow)));
        /* Read the actual newly selected aux base; no FIFO page is exposed. */
        if (aux) {
            uint32_t at=colors*owner.board.mode->mem_offset*4096u;
            model.fb[at]=0x34; model.fb[at+1]=0x12;
            const struct cm_voodoo_read r={0,0,1,1}; uint16_t pixel=0;
            assert(!voodoo_owner_read_buffer(&owner,7,&r,CM_VOODOO_READ_AUX,&pixel,1));
            assert(pixel==0x1234);
        }
    }
    struct cm_voodoo_buffers a={2,0};
    uint64_t reads=model.reads,writes=model.writes;
    assert(voodoo_owner_control(&owner,8,CM_VOODOO_ALLOC_BUFFERS,&a,sizeof(a))==-13);
    assert(voodoo_owner_control(&owner,7,CM_VOODOO_ALLOC_BUFFERS,&a,sizeof(a)-1)==-22);
    a.ncol=UINT32_MAX;
    assert(voodoo_owner_control(&owner,7,CM_VOODOO_ALLOC_BUFFERS,&a,sizeof(a))==-22);
    a.ncol=2; a.naux=2;
    assert(voodoo_owner_control(&owner,7,CM_VOODOO_ALLOC_BUFFERS,&a,sizeof(a))==-22);
    assert(!test_buffers_invalid_base() && !test_buffers(1,0) && !test_buffers(2,2));
    assert(reads==model.reads && writes==model.writes && !model.fifo_hits && !model.beyond);
    closed(); model.check=0;
    assert(test_video_counts(3,0,NULL,2,1));
    reads=model.reads; writes=model.writes; a=(struct cm_voodoo_buffers){3,1};
    assert(voodoo_owner_control(&owner,7,CM_VOODOO_ALLOC_BUFFERS,&a,sizeof(a))==-22);
    assert(reads==model.reads && writes==model.writes && owner.board.buffer_capacity==3);
    closed();
    assert(test_video_counts(3,0,NULL,2,1));
    model.hang=1;
    a=(struct cm_voodoo_buffers){2,1};
    assert(voodoo_owner_control(&owner,7,CM_VOODOO_ALLOC_BUFFERS,&a,sizeof(a))==-32);
    assert(owner.state==VOODOO_LOST && owner.board.vga);
    model.hang=0;
    /* A lost writer retains its configuration authority. CLOSE only makes
     * the relay safe; it cannot claim a completed hardware shutdown. */
    assert(!cm_voodoo_glide_close());
    assert(!allocations && owner.state==VOODOO_IDLE && owner.board.vga && !owner.board.mapped);
    assert(test_video_counts(3,0,NULL,2,1));
    closed();
    printf("original CVG live buffer caller: all four selectors, copied ownership, retained shadow/FIFO, aux mapping, malformed/foreign/capacity refusal and bounded lost relay PASS\n");
}
#endif
int main(void)
{
    char file[]="/tmp/ciuki-video-XXXXXX";
    int fd=mkstemp(file); assert(fd>=0);
    FILE *f=fdopen(fd,"w"); assert(f);
    assert(fputs(SECTION PREFIX "_HSYNC=0x02000060\n" PREFIX "_SCREENREFRESH=75\n",f)>=0);
    assert(!fclose(f)); assert(!setenv(FILE_ENV,file,1));
    vm_init(&model,CVG,DAC_ICS,4,2,2,2);
    struct voodoo_io io={&model,vm_cfg_read,vm_cfg_write,vm_read,vm_write,vm_write16,vm_now,vm_delay};
    struct voodoo_display display={NULL,acquire,release};
    assert(!voodoo_owner_claim(&owner,&io,CVG ? 2 : 1,2,&display));
    unsigned char *window=calloc(1,CM_VOODOO_GLIDE_WINDOW_BYTES); assert(window);
    struct cm_voodoo_glide_io client={exchange,window,0,registry};
    cm_voodoo_glide_bind(&client);
    uint64_t reads=model.reads,writes=model.writes;
    for (unsigned i=0;i<CM_VOODOO_VIDEO_SETTINGS;i++) {
        char value[32]; snprintf(value,sizeof(value),"value-%u",i);
        assert(!setenv(cm_voodoo_video_settings[i],value,1));
    }
    capture_only=1;
    assert(cm_voodoo_glide_video(7,0,2,1,NULL)==-22);
    capture_only=0;
    for (unsigned i=0;i<CM_VOODOO_VIDEO_SETTINGS;i++) assert(!unsetenv(cm_voodoo_video_settings[i]));
    assert(model.reads==reads && model.writes==writes);
    malformed();
    configuration_allocation_failures();
    assert(!cm_voodoo_glide_board() && query_calls==1 && !allocations);
#if CVG
    buffers();
#endif
    assert(test_video(7,0,NULL));
    assert(owner.board.dac==VOODOO_DAC_ICS && owner.board.mode->refresh==75);
    assert(model.fbi[VR_HSYNC]==0x02000060);
    uint32_t previous[32]; memcpy(previous,model.clut,sizeof(previous));
    const uint32_t red=17,green=18,blue=19;
    assert(!cm_voodoo_glide_gamma_entries(1,&red,&green,&blue));
    assert(model.clut[0]==0x111213);
    for (unsigned i=1;i<32;i++) assert(model.clut[i]==previous[i]);
    closed();
    assert(!setenv(PREFIX "_HSYNC","0x02200064",1));
    assert(!setenv(PREFIX "_SCREENREFRESH","85",1));
    registry_on=1;
    assert(test_video(7,0,NULL));
    assert(owner.board.mode->refresh==85 && model.fbi[VR_HSYNC]==0x02200064);
    if (CVG) {
        assert(model.fbi[VR_VSYNC]==0x02000003);
        assert(model.fbi[VR_BACKPORCH]==0x0021002f);
    }
    closed(); registry_on=0;
    assert(!unsetenv(PREFIX "_HSYNC")); assert(!unsetenv(PREFIX "_SCREENREFRESH"));
    /* A fresh binding sees the changed CFG-only file, without keeping any
     * caller-owned text or global timing mutation from the preceding OPEN. */
    cm_voodoo_glide_bind(NULL);
    f=fopen(file,"w"); assert(f); assert(fputs(SECTION,f)>=0); assert(!fclose(f));
    cm_voodoo_glide_bind(&client);
    struct cm_voodoo_timing timing={.mem_offset=150,.hsync_on=97,.hsync_off=511,.vsync_on=3,.vsync_off=516,
        .hback=43,.vback=33,.width=640,.height=480,.ok16=1,.ok24=1,
        .clock16_bits=bits(50.5f),.clock24_bits=bits(25.25f),.vfifo=23};
    if (CVG) { timing.tiles_x=20; timing.refresh=77; }
    else { timing.tiles_x_over2=10; timing.memfifo[0]=0xffff; timing.memfifo[1]=0x100; timing.memfifo[2]=0x100; }
    expected_timing=&timing;
    assert(test_video(7,0,&timing));
    assert(model.fbi[VR_HSYNC]==(97u|(511u<<16)));
    assert(owner.board.mode->hback==43 && owner.board.mode->vfifo==23);
    assert(owner.board.mode->refresh==(CVG ? 77 : 60));
    assert(owner.board.vid_pll.khz==50500 || owner.board.vid_pll.khz==25250);
    closed(); expected_timing=NULL;
    timing.ok16=0; timing.clock16_bits=0;
    assert(test_video(7,0,&timing));
    assert(!owner.board.video16 && owner.board.vid_pll.khz==25250);
    closed(); timing.ok16=1; timing.clock16_bits=bits(50.5f);
#if CVG
    /* With an alternate, original CVG ignores the enum values altogether;
     * NONE is a legitimate caller input, not a malformed copied record. */
    assert(test_video(0xff,0xff,&timing));
    assert(owner.board.mode->refresh==77 && model.fbi[VR_HSYNC]==(97u|(511u<<16)));
    closed();
#endif
    assert(test_video(7,0,NULL));
    assert(owner.board.mode->hback!=43 && owner.board.mode->refresh==60);
    closed();
    /* Exercise settings beyond the former normalized mode surface. The
     * original bodies retain their per-chip DAC/memory-FIFO policy. */
    assert(!setenv(PREFIX "_VIDEO_24BPP","0",1));
    assert(!setenv(PREFIX "_MEMFIFO","0",1));
    assert(!setenv(PREFIX "_VIDCLK2X","63.125",1));
    assert(test_video(7,0,NULL));
    assert(owner.board.video16 && !owner.board.memory_fifo && owner.board.vid_pll.khz==63125);
    closed();
    assert(!unsetenv(PREFIX "_VIDEO_24BPP")); assert(!unsetenv(PREFIX "_MEMFIFO"));
    assert(!unsetenv(PREFIX "_VIDCLK2X"));
#if CVG
    assert(!setenv("SSTV2_ALLOC_COLOR","3",1)); assert(!setenv("SSTV2_ALLOC_AUX","0",1));
    assert(!setenv("SSTV2_IGNORE_CLKDELAYS","1",1));
    assert(test_video(7,0,NULL));
    assert(owner.board.ncol==3 && !owner.board.naux);
    assert(owner.verifier.l.ncol==3 && !owner.verifier.l.naux);
    assert(((model.fbi[VR_FBIINIT5]>>9)&3u)==1u);
    closed();
    assert(!unsetenv("SSTV2_ALLOC_COLOR")); assert(!unsetenv("SSTV2_ALLOC_AUX"));
    assert(!unsetenv("SSTV2_IGNORE_CLKDELAYS"));
    /* Monitor sensing happens after OPEN's caller copy has been freed. */
    assert(!setenv("SSTV2_MDETECT","0",1)); assert(test_video(7,0,NULL));
    assert(!cm_voodoo_glide_relay(1) && owner.board.monitor==0);
    closed(); assert(!unsetenv("SSTV2_MDETECT"));
#endif
    assert(!setenv(PREFIX "_IGNORE_INIT_VIDEO","1",1));
    assert(!setenv(PREFIX "_VIDEO_NOCLEAR","1",1));
    assert(test_video(7,0,NULL));
    assert(owner.board.mode->width==640 && owner.board.video_on);
    closed();
    assert(!unsetenv(PREFIX "_IGNORE_INIT_VIDEO")); assert(!unsetenv(PREFIX "_VIDEO_NOCLEAR"));
    /* Original override priority suppresses the complete alternate timing. */
    assert(!setenv(PREFIX "_SCREENREZ","800",1));
    assert(test_video(7,0,&timing));
    assert(owner.board.mode->width==800 && owner.board.mode->height==600);
    closed(); assert(!unsetenv(PREFIX "_SCREENREZ"));
    /* Check storage after overrides, before programming an unsafe mapper. */
    assert(!setenv(PREFIX "_MEMOFFSET","1",1));
    assert(!test_video(7,0,NULL));
    assert(!allocations && owner.state==VOODOO_IDLE && owner.board.vga);
    assert(!unsetenv(PREFIX "_MEMOFFSET"));
    assert(test_video(7,0,NULL)); closed();
    cm_voodoo_glide_bind(NULL); vm_free(&model);
    /* A small owned mode must not be refused using the diagnostic seed's
     * 640x480 memory requirement on the 1 MiB FBI configuration. */
    vm_init(&model,CVG,DAC_ICS,1,1,1,0);
    assert(!voodoo_owner_claim(&owner,&io,CVG ? 2 : 1,2,&display));
    cm_voodoo_glide_bind(&client);
    assert(test_video(0xb,0,NULL));
    assert(owner.board.fbi_mem_mb==1 && owner.board.mode->width==512 && owner.board.mode->height==256);
    assert((owner.board.ncol+owner.board.naux)*owner.board.mode->mem_offset<=256);
    closed();
    cm_voodoo_glide_bind(NULL); vm_free(&model);
    paired(window);
    free(window); assert(!unlink(file));
    printf("original video client %s: CFG-only DAC fallback, environment/registry/file precedence, raw ordinals, complete alternate record, mutation isolation, malformed payloads, allocation failure, storage refusal/retry and owned cleanup PASS (%u opens)\n",CVG ? "cvg" : "sst1",video_calls);
    return 0;
}
