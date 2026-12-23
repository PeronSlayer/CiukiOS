/* SPDX-License-Identifier: MIT
 * Actual Mesa buffers -> production VIA module -> independent regulator
 * model. The model is shared with the unit suite, not copied/reimplemented. */
#include <ciuki/abi.h>
#define AGP_BYTES (32u << 20)
#define RING_OFFSET (30u << 20)
#define main uc_replay_unit_main
#include "via_drm_module_test.c"
#undef main
#include "via_drm_replay.h"
#include "../../src/kernel/drivers/video/unichrome/via_drm/master.h"
static struct rig replay;
static struct uc_via_master *owner;
static unsigned agp_phase, use_agp, use_irq, mapped;
static int acquire_agp(void *ctx) { (void)ctx; if(!use_agp) return -ENODEV;assert(!agp_phase);agp_phase=1;return 0; }
static int release_agp(void *ctx) { (void)ctx;assert(agp_phase==1);agp_phase=0;return 0; }
static int agp_info(void *ctx,uint32_t *mode,uint32_t *base,uint16_t *vendor,uint16_t *device)
{ (void)ctx;*mode=0x1f;*base=AGP_BASE;*vendor=0x1106;*device=0x3123;return 0; }
static int enable_agp(void *ctx,uint32_t mode) { (void)ctx;assert(agp_phase==1 && (mode&0x17)==0x12);return 0; }
static int alloc_agp(void *ctx,uint32_t bytes,uint32_t *handle)
{ (void)ctx;assert(agp_phase==1 && bytes==AGP_BYTES);*handle=1;agp_phase=2;return 0; }
static int bind_agp(void *ctx,uint32_t handle,uint32_t offset)
{ (void)ctx;assert(agp_phase==2 && handle==1 && !offset);agp_phase=3;return 0; }
static int unbind_agp(void *ctx,uint32_t handle)
{ (void)ctx;assert(agp_phase==3 && handle==1);agp_phase=2;return 0; }
static int free_agp(void *ctx,uint32_t handle)
{ (void)ctx;assert(agp_phase==2 && handle==1);agp_phase=1;return 0; }
void uc_replay_start(struct uc_mesa_config *c,int agp,int irq)
{
    model_reset(); expected_n=0;use_agp=agp;use_irq=irq;H.line_mode=irq;
    *c=layout();
    struct uc_via_platform p=platform_template;p.mmio=H.mmio;p.mmio_bus=0xf0000000;p.mmio_bytes=MMIO_BYTES;
    p.fb_bus=0xd0000000;p.fb_bytes=VRAM_BYTES;
    struct uc_via_master_config config={.platform=p,.device=c->chipset,.heap_first=c->heap_first,.heap_bytes=c->heap_bytes,
        .irq=irq?11:0,.agp={NULL,acquire_agp,release_agp,agp_info,enable_agp,alloc_agp,bind_agp,unbind_agp,free_agp}};
    owner=uc_via_master_start(&config);assert(owner);
    memset(&replay,0,sizeof(replay));replay.d=uc_via_master_device(owner);assert(replay.d);
    struct uc_mesa_host host={replay.d,o_alloc,o_free,o_submit};
    replay.pio=uc_mesa_create(&host,c);assert(replay.pio);
    replay.client=uc_via_open(replay.d,replay.pio);assert(replay.client);
    struct uc_via_stats s;uc_via_stats_get(replay.d,&s);
    assert(s.maps_ready && s.irq_installed && s.irq_line==!!irq && s.ring_up==!!agp);
    assert(uc_via_master_stop(owner)==-EBUSY); /* live client keeps owner */
    H.exec_n=0;H.vblank_on=true;H.next_vblank_us=H.now_us+16667;
}
int uc_replay_command(unsigned command,void *data,size_t bytes)
{
    uint32_t wire_record[4]={0};void *record=wire_record;uint32_t n=0,address=0,data_n=0;
    uint32_t prologue[2048];int pn=0;
    switch(command) {
    case 0xc0086420u: case 0x4008642au: case 0x4008642bu:
        return uc_via_wire(replay.client,command,data,(uint32_t)bytes,0,0,NULL);
    case CIUKI_DRM_IOCTL_MAP: {
        assert(bytes==sizeof(struct ciuki_drm_map) && !mapped);
        struct ciuki_drm_map *m=data;assert(!m->offset && m->bytes==8192 && m->prot==3);
        m->address=(uintptr_t)uc_via_sarea(replay.d);mapped=1;return 0;
    }
    case CIUKI_DRM_IOCTL_UNMAP: {
        assert(bytes==sizeof(struct ciuki_drm_unmap) && mapped);
        struct ciuki_drm_unmap *m=data;assert(m->address==(uintptr_t)uc_via_sarea(replay.d) && m->bytes==8192);
        mapped=0;return 0;
    }
    case DRM_VIA_PCICMD:case DRM_VIA_CMDBUFFER: {
        if(bytes!=sizeof(drm_via_cmdbuffer_t)) return -EINVAL;
        drm_via_cmdbuffer_t *b=data;
        if(!b->buf || b->size>USER_BYTES) return -EINVAL;
        memcpy(H.user,b->buf,b->size);address=USER_BASE;data_n=b->size;
        if(command==DRM_VIA_CMDBUFFER && uc_via_ring_ready(replay.d))
            pn=uc_mesa_prologue(replay.pio,prologue,ARRAY_SIZE(prologue));
        break;
    }
    case DRM_VIA_DMA_INIT: {
        assert(bytes==sizeof(drm_via_dma_init_t));drm_via_dma_init_t *i=data;
        wire_record[0]=i->func;wire_record[1]=i->offset;wire_record[2]=i->size;wire_record[3]=i->reg_pause_addr;n=16;break;
    }
    case DRM_VIA_CMDBUF_SIZE: {
        assert(bytes==sizeof(drm_via_cmdbuf_size_t));drm_via_cmdbuf_size_t *z=data;
        wire_record[0]=z->func;wire_record[1]=z->wait;wire_record[2]=z->size;n=12;break;
    }
    case DRM_VIA_ALLOCMEM:case DRM_VIA_FREEMEM: {
        assert(bytes==sizeof(drm_via_mem_t));drm_via_mem_t *m=data;
        wire_record[0]=m->type;wire_record[1]=m->size;wire_record[2]=m->index;wire_record[3]=m->offset;n=16;break;
    }
    case DRM_VIA_FLUSH:assert(!bytes);break;
    default:return -EOPNOTSUPP; /* MAP capability refusal on this host bridge */
    }
    struct uc_via_stats before,after;uc_via_stats_get(replay.d,&before);
    int e=uc_via_wire(replay.client,command,n?record:NULL,n,address,data_n,&user);
    uc_via_stats_get(replay.d,&after);
    if(!e && after.ring_submissions>before.ring_submissions) {
        assert(pn>0);expect(prologue,pn);expect((const uint32_t *)H.user,data_n/4);
    }
    if(command==DRM_VIA_CMDBUF_SIZE) ((drm_via_cmdbuf_size_t *)data)->size=wire_record[2];
    if(!e && command==DRM_VIA_ALLOCMEM) {
        ((drm_via_mem_t *)data)->index=wire_record[2];((drm_via_mem_t *)data)->offset=wire_record[3];
    }
    return e;
}
int uc_replay_vblank(uint32_t wire[4]) { return uc_via_wait_vblank(replay.client,wire); }
void uc_replay_finish(int require_ring)
{
    assert(!uc_via_engine_claim(replay.d));uc_via_engine_release(replay.d);
    tick(10000);
    /* The regulator model omits protocol NOPs, including the padding
     * emitted by Mesa viaFlushDma (via_ioctl.c 832-862). Compare every
     * executed command word; remove that same specified padding from the
     * submitted stream, independently of the kernel's packet boundaries. */
    size_t normalized=0;
    for(size_t i=0;i<expected_n;i++) {
        if(i+2<expected_n && expected[i]==HC_HEADER2 && expected[i+1]==(HC_ParaType_NotTex<<16) &&
           expected[i+2]==HC_DUMMY) { i++;continue; }
        if(expected[i]!=HC_DUMMY) expected[normalized++]=expected[i];
    }
    expected_n=normalized;
    size_t count=0;
    for(size_t i=0;i<H.exec_n;i++) {
        if(i+5<H.exec_n && H.exec[i]==0xf0000003u && !H.exec[i+1] && H.exec[i+2]==0xf0000004u &&
           !H.exec[i+3] && H.exec[i+4]==0xf0000000u && H.exec[i+5]==0xaa002001u) { i+=5;continue; }
        if(count>=expected_n || H.exec[i]!=expected[count]) {
            fprintf(stderr,"Mesa ring mismatch at command %zu raw %zu: %08x != %08x (exec=%zu expected=%zu)\n",
                count,i,H.exec[i],count<expected_n?expected[count]:0,H.exec_n,expected_n);assert(0);
        }
        count++;
    }
    assert(count==expected_n && !H.overflow);
    struct uc_via_stats s;uc_via_stats_get(replay.d,&s);
    fprintf(stderr,"VIA replay counters: ring=%llu fallbacks=%llu pio=%u wraps=%u vblank=%llu words=%zu\n",
        (unsigned long long)s.ring_submissions,(unsigned long long)s.ring_fallbacks,H.pio_submits,H.jumps,(unsigned long long)s.vblanks,count);
    if(require_ring) assert(s.ring_submissions>1000 && H.jumps>=2 && !H.pio_submits && s.vblanks);
    else assert(!s.ring_submissions && H.pio_submits && !agp_phase);
    assert(!mapped);
    assert(!uc_via_close(replay.client));uc_mesa_destroy(replay.pio);
    assert(!uc_via_master_stop(owner));owner=NULL;
    assert(!agp_phase && !H.allocations && !H.pages && !H.pins && !H.nregions && !H.line_attached);
    printf("VIA actual Mesa replay: ring=%d irq=%u submissions=%llu executed=%zu wraps=%u vblanks=%llu, exact stream and clean DDX master teardown PASS\n",
           require_ring,use_irq,(unsigned long long)s.ring_submissions,count,H.jumps,(unsigned long long)s.vblanks);
    free(expected);expected=NULL;expected_cap=expected_n=0;free(H.exec);H.exec=NULL;
}

struct uc_via_device *uc_replay_owner_start(uint32_t first,uint32_t bytes)
{
    struct uc_mesa_config c;uc_replay_start(&c,1,1);
    assert(first==c.heap_first && bytes==c.heap_bytes);
    assert(!uc_via_close(replay.client));uc_mesa_destroy(replay.pio);replay.client=NULL;replay.pio=NULL;
    return replay.d;
}
int uc_replay_owner_stop(void)
{
    int e=uc_via_master_stop(owner);if(e) return e;owner=NULL;
    assert(!agp_phase && !H.allocations && !H.pages && !H.pins && !H.nregions && !H.line_attached);
    free(H.exec);H.exec=NULL;free(expected);expected=NULL;expected_cap=expected_n=0;return 0;
}
int uc_replay_native_command(unsigned command,void *data)
{ return uc_via_ioctl(replay.d->master_file,command,data); }
struct uc_via_master *uc_replay_native_master(void) { return owner; }
void uc_replay_native_fail_allocation(unsigned countdown) { H.fail_allocation=countdown; }
void uc_replay_recovery_hang(bool recover_on_start)
{ H.dead=true;H.running=true;H.stalled=false;H.recover_on_start=recover_on_start; }
void uc_replay_recovery_drop_marker(bool drop) { H.drop_marker=drop; }
static bool park_pin_obstruction;
void uc_replay_park_obstruction(unsigned kind)
{
    assert(kind<=2);
    if (kind==1) {assert(!park_pin_obstruction);replay.d->stats.pinned_pages++;park_pin_obstruction=true;}
    else if (!kind && park_pin_obstruction) {
        assert(replay.d->stats.pinned_pages);replay.d->stats.pinned_pages--;park_pin_obstruction=false;
    }
    detach_refusal=kind==2 ? -EBUSY : 0;
}
void uc_replay_ensure_irq(void)
{
    if (!replay.d->dev.irq_enabled) assert(!uc_via_irq_install(replay.d->master_file,11));
    assert(replay.d->dev.irq_enabled && replay.d->irq_line && H.line_attached);
}
void *uc_replay_native_alloc(size_t bytes) { return p_alloc(&H,bytes); }
void uc_replay_native_free(void *p) { p_free(&H,p); }
void *uc_replay_native_vram(void) { return H.vram; }
uint64_t uc_replay_native_now(void) { return H.now_us; }
void uc_replay_sleep_hook(void (*hook)(void)) { provider_sleep_hook=hook; }
void uc_replay_native_drain(void)
{
    for(unsigned i=0;i<4;i++){tick(5000);uc_via_poll(replay.d);}
    assert(!H.pins && !H.pages && !replay.d->staging);
}
int uc_replay_native_ring_ready(void) { return uc_via_ring_ready(replay.d); }
struct uc_via_device *uc_replay_display_start(uint16_t device,uint32_t fb_bus,
    uint32_t mmio_bus,uint32_t vram,uint32_t first,uint32_t bytes)
{
    assert(!owner && vram<=VRAM_BYTES);
    model_reset();expected_n=0;use_agp=use_irq=H.line_mode=1;H.execute_2d=true;
    if(device==0x3118)H.reader_reg=0x40c; /* actual VT3259 regulator read pointer */
    struct uc_via_platform p=platform_template;
    p.mmio=H.mmio;p.mmio_bus=mmio_bus;p.mmio_bytes=MMIO_BYTES;
    p.fb_bus=fb_bus;p.fb_bytes=vram;
    struct uc_via_master_config c={.platform=p,.device=device,.heap_first=first,.heap_bytes=bytes,.defer_engine=true,
        .irq=11,.agp={NULL,acquire_agp,release_agp,agp_info,enable_agp,alloc_agp,bind_agp,unbind_agp,free_agp}};
    owner=uc_via_master_start(&c);assert(owner);
    memset(&replay,0,sizeof(replay));replay.d=uc_via_master_device(owner);assert(replay.d);
    H.exec_n=0;H.vblank_on=true;H.next_vblank_us=H.now_us+16667;
    return replay.d;
}
void uc_replay_client_open(const struct uc_mesa_config *c)
{
    assert(owner && !replay.client && !replay.pio);
    struct uc_mesa_host host={replay.d,o_alloc,o_free,o_submit};
    replay.pio=uc_mesa_create(&host,c);assert(replay.pio);
    replay.client=uc_via_open(replay.d,replay.pio);assert(replay.client);
}
void uc_replay_client_close(void)
{
    assert(!mapped && replay.client);
    assert(!uc_via_close(replay.client));replay.client=NULL;
    uc_mesa_destroy(replay.pio);replay.pio=NULL;
}
uint32_t uc_replay_register_read(uint32_t reg) { return model_read(reg); }
void uc_replay_register_write(uint32_t reg,uint32_t value) { model_write(reg,value); }
void uc_replay_progress(unsigned microseconds) { tick(microseconds); }
/* Hardware only: the production via_platform.c creates its own master. */
void uc_replay_platform_init(void) { model_reset(); }
void uc_replay_platform_memory(void *ptr,size_t bytes,uint32_t bus)
{
    assert(H.nregions<ARRAY_SIZE(H.regions));
    H.regions[H.nregions++]=(struct region){ptr,bytes,bus};
}
void uc_replay_platform_finish(void) { free(H.exec);H.exec=NULL;H.exec_n=H.exec_cap=0; }
