/* SPDX-License-Identifier: MIT
 * Real owner/pool/family DMA/server/transport AND original native DDX.
 * Only the lower page allocator and physical GPU/lease services are models. */
#define _POSIX_C_SOURCE 200112L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/historical/dri_owner.h"
#include "../../src/kernel/drivers/video/historical/s3v_dma.h"
#include "../../src/kernel/drivers/video/historical/trident_submit.h"
#include "../../src/kernel/drivers/video/historical/trident_3d_owner.h"
#include "../../src/kernel/drivers/video/linuxdrm/linuxdrm.h"
static struct gpuhist_dri_owner owner;
static struct model {
    unsigned heap, runs, allocations, fail_alloc, lives, fail_live;
    unsigned idles, revokes, detaches, closes, restores, verifies, master;
    uint32_t bus;
    bool alive, s3, retain_oom, probe;
    int idle_error, revoke_error, detach_error, family_error, restore_error;
} model;
static unsigned char registers[131072];
static unsigned char user_bytes[64];
static struct gpuhist_dri_owner_config *transient_config;
extern unsigned gpuhist_owner_private_offset(void);
extern void gpuhist_owner_native_failure(unsigned);
extern void gpuhist_owner_native_format(unsigned);
extern unsigned gpuhist_owner_native_attempts(void);
extern unsigned gpuhist_owner_native_allocations(void);
extern int gpuhist_owner_native_attach(struct dri1_server *, struct gpuhist_dri_transport *);
extern int gpuhist_owner_native_detach(void);
void gpuhist_owner_native_oom(void) { if (model.retain_oom) model.idle_error=-16; }
static unsigned references(const void *p)
{
    uint32_t lo=(uint32_t)(uintptr_t)p;
    assert(lo && lo != UINT32_MAX);
    return gpuhist_dri_owner_references(lo,lo+1);
}
static void probe(void)
{
    if (!owner.generation) return;
    assert(references(&owner) && references(&model) && references((const void *)probe) == 0);
    if (!model.probe) return;
    assert(gpuhist_dri_owner_close(&owner) == -16);
    assert(gpuhist_dri_owner_open(&owner, &(struct gpuhist_dri_owner_config){0}) == -16);
}
static void *allocate(void *ctx, size_t bytes)
{
    assert(ctx == &model); probe();
    if (++model.allocations == model.fail_alloc) return NULL;
    void *p=malloc(bytes); assert(p); ++model.heap; return p;
}
static void release(void *ctx, void *p)
{ assert(ctx == &model && p && model.heap); probe(); --model.heap; free(p); }
static void *pages(void *ctx, uint32_t count, uint32_t limit, uint32_t *bus)
{
    assert(ctx == &model && count && limit == UINT32_MAX); probe();
    if (++model.allocations == model.fail_alloc) return NULL;
    void *p=NULL;
    assert(!posix_memalign(&p, 65536, (size_t)count*4096));
    model.bus+=(count+16u)*65536u;
    *bus=model.bus; ++model.runs; return p;
}
static void free_pages(void *ctx, void *p, uint32_t bus, uint32_t count)
{ assert(ctx == &model && p && bus && count && model.runs); probe(); --model.runs; free(p); }
static const struct linuxdrm_platform storage={.ctx=&model, .alloc=allocate, .free=release,
    .dma_alloc_run=pages, .dma_free_run=free_pages};
const struct linuxdrm_platform *linuxdrm_kernel_platform(void) { return &storage; }
static int live(void *ctx, unsigned generation)
{
    assert(ctx == &model && generation == 7); probe();
    if (transient_config) {
        /* The first provider entry reuses the caller's transient record;
         * the already admitted transaction must use its own snapshot. */
        memset(transient_config,0,sizeof(*transient_config)); transient_config=NULL;
    }
    if (++model.lives == model.fail_live) {
        model.alive=false;
        if (model.retain_oom) model.idle_error=-16;
    }
    return model.alive ? 0 : -13;
}
static uint64_t now(void *ctx) { assert(ctx == &model); probe(); return model.lives; }
static int delay(void *ctx, unsigned us) { assert(ctx == &model && us); probe(); return 0; }
static int read32(void *ctx, unsigned off, uint32_t *v)
{ assert(ctx == &model && off < sizeof(registers)); probe(); *v=0; return 0; }
static int write32(void *ctx, unsigned off, uint32_t v)
{ (void)ctx; (void)off; (void)v; assert(!"owner lifecycle must not submit"); return -5; }
static int port_read(void *ctx, uint16_t port, uint8_t *v)
{ (void)ctx; (void)port; (void)v; assert(!"lifecycle must not read ports"); return -5; }
static int port_write(void *ctx, uint16_t port, uint8_t v)
{ (void)ctx; (void)port; (void)v; assert(!"lifecycle must not write ports"); return -5; }
static void log_message(void *ctx, const char *fmt, va_list args) { (void)ctx; (void)fmt; (void)args; probe(); }
static int idle(void *ctx) { assert(ctx == &model); probe(); ++model.idles; return model.idle_error; }
static int revoke(void *ctx, unsigned token)
{ assert(ctx == &model); (void)token; probe(); ++model.revokes; return model.revoke_error; }
static int verify(void *ctx, unsigned token, unsigned generation, const uint32_t *words,
                  unsigned count, const void *sarea, unsigned bytes)
{
    assert(ctx == &model && token && generation == 7 && words && count && sarea && bytes);
    probe(); ++model.verifies; return -95;
}
static int pin_resources(void *ctx, unsigned token, unsigned generation, const uint32_t *words,
                         unsigned count, const void *sarea, unsigned bytes, void **pin)
{
    (void)ctx; (void)token; (void)generation; (void)words; (void)count;
    (void)sarea; (void)bytes; (void)pin;
    assert(!"owner lifecycle must not pin render resources"); return -5;
}
static int unpin_resources(void *ctx, void *pin)
{ (void)ctx; (void)pin; assert(!"owner lifecycle has no render resource pins"); return -5; }
static int family_open(drm_device_t *d, const struct dri1_dma_platform *p,
                       const struct dri1_dma_config *c, const void *init)
{ return model.s3 ? gpuhist_s3v_owner_family.open(d,p,c,init) : gpuhist_trident_owner_family.open(d,p,c,init); }
static int family_close(drm_device_t *d)
{
    probe(); ++model.closes;
    assert(!d->server && !owner.native_pending && !gpuhist_owner_native_allocations());
    return model.family_error ? model.family_error : model.s3 ? gpuhist_s3v_owner_family.close(d) :
        gpuhist_trident_owner_family.close(d);
}
static int family_reclaim(drm_device_t *d, unsigned token)
{ probe(); return model.s3 ? gpuhist_s3v_owner_family.reclaim(d,token) : gpuhist_trident_owner_family.reclaim(d,token); }
static int family_command(drm_device_t *d, unsigned op, const void *r, size_t bytes)
{ return gpuhist_s3v_owner_family.command(d,op,r,bytes); }
static int master(void *ctx) { assert(ctx == &model); probe(); ++model.master; return 0; }
static int attach(void *ctx, struct dri1_server *s, struct gpuhist_dri_transport *t)
{ assert(ctx == &model); probe(); return gpuhist_owner_native_attach(s,t); }
static int detach(void *ctx)
{
    assert(ctx == &model); probe(); ++model.detaches;
    assert(!owner.transport.server && owner.server.device && owner.device.platform && owner.pool.count);
    return model.detach_error ? model.detach_error : gpuhist_owner_native_detach();
}
static int restore(void *ctx)
{
    assert(ctx == &model); probe(); ++model.restores;
    assert(!owner.native_pending && !owner.server.device && !owner.device.platform &&
        owner.pool.platform && !owner.pool.count && !model.heap && !model.runs);
    return model.restore_error;
}
static int user_read(void *ctx, void *out, uint32_t address, uint32_t bytes)
{
    assert(ctx == &model && address >= 0x10000 && address-0x10000 <= sizeof(user_bytes) &&
        bytes <= sizeof(user_bytes)-(address-0x10000));
    assert(gpuhist_dri_owner_close(&owner) == -16);
    memcpy(out,user_bytes+(address-0x10000),bytes); return 0;
}
static int user_write(void *ctx, uint32_t address, const void *in, uint32_t bytes)
{
    assert(ctx == &model && address >= 0x10000 && address-0x10000 <= sizeof(user_bytes) &&
        bytes <= sizeof(user_bytes)-(address-0x10000));
    assert(gpuhist_dri_owner_close(&owner) == -16);
    memcpy(user_bytes+(address-0x10000),in,bytes); return 0;
}
static int forbidden_copy(void *ctx, void *out, const void *in, size_t bytes)
{ (void)ctx; (void)out; (void)in; (void)bytes; assert(!"alternate copy authority"); return -5; }
static int forbidden_auth(void *ctx, uint32_t magic)
{ (void)ctx; (void)magic; assert(!"alternate authentication authority"); return -5; }
static struct gpuhist_dri_owner_config config(bool s3)
{
    assert(!owner.generation && !model.heap && !model.runs);
    memset(&model,0,sizeof(model)); model.s3=s3; model.alive=true; model.bus=0x1000000;
    static const struct dri1_server_version s3_version={2,0,0,"20020630","ViRGE"};
    static const struct dri1_server_version trident_version={1,0,0,"20030403","Trident CyberBladeXP"};
    struct gpuhist_dri_owner_config c={.budget=4u*1024u*1024u,
        .hardware={.ctx=&model, .live=live, .now_us=now, .delay_us=delay,
            .read32=read32, .write32=write32, .port_read8=port_read, .port_write8=port_write,
            .log=log_message, .idle=idle, .revoke=revoke, .verify=verify,
            .pin_resources=pin_resources, .unpin_resources=unpin_resources,
            .copy_from=forbidden_copy, .copy_to=forbidden_copy},
        .dma={.generation=7, .buffers=s3 ? 16 : 4, .bytes=s3 ? 65536 : 4096,
            .sarea_offset=gpuhist_owner_private_offset(), .sarea_bytes=616,
            .register_token=registers, .register_bytes=s3 ? 65536 : 131072, .register_handle=0x1000},
        .server={.generation=7, .owner=91, .framebuffer=0xe0000000, .framebuffer_bytes=4*1024*1024,
            .registers=0xe1000000, .register_bytes=s3 ? 65536 : 131072,
            .driver=s3 ? "s3v" : "trident_dri", .busid="PCI:1:0:0",
            .version=s3 ? &s3_version : &trident_version, .ctx=&model, .bus_master=master,
            .auth=forbidden_auth},
        .family={.open=family_open, .close=family_close, .reclaim=family_reclaim,
            .command=s3 ? family_command : NULL},
        .native={.ctx=&model, .attach=attach, .detach=detach, .restore2d=restore}};
    static drm_s3v_init_t init;
    init=(drm_s3v_init_t){.func=S3V_INIT_DMA, .pcimode=1, .mmio_offset=0x1000,
        .sarea_priv_offset=c.dma.sarea_offset, .front_width=64, .front_height=64, .front_pitch=128,
        .back_offset=8192, .back_width=64, .back_height=64, .back_pitch=128,
        .depth_offset=16384, .depth_width=64, .depth_height=64, .depth_pitch=128, .texture_offset=24576};
    c.init=s3 ? &init : NULL;
    gpuhist_owner_native_failure(0);
    return c;
}
static void closed(void)
{
    assert(!owner.generation && !owner.pool.platform && !owner.device.platform &&
        !owner.server.device && !owner.transport.server && !model.heap && !model.runs &&
        !gpuhist_owner_native_allocations());
    assert(!gpuhist_dri_owner_close(&owner));
    assert(!references(&owner) && !references(&model) && !references((const void *)family_open));
    assert(!gpuhist_dri_owner_references(1,1) && !gpuhist_dri_owner_references(2,1));
}
static void retained(unsigned heap, unsigned runs)
{
    assert(owner.generation == 7 && owner.closing && model.heap == heap && model.runs == runs);
    assert(references(&owner) && references(&model) && references((const void *)family_open) &&
        references((const void *)restore) && references((const void *)verify) &&
        references((const void *)pin_resources) && references((const void *)unpin_resources) &&
        references((const void *)attach) && references((const void *)pages));
    assert(gpuhist_dri_owner_open(&owner,&(struct gpuhist_dri_owner_config){0}) == -16);
    assert(dri1_dma_begin(&owner.device,91) < 0);
}
static void lifecycle(bool s3)
{
    struct gpuhist_dri_owner_config c=config(s3);
    model.probe=true;
    assert(!gpuhist_dri_owner_open(&owner,&c));
    assert(owner.generation == 7 && owner.native_pending && owner.server.open && owner.server.bus_set);
    assert(!owner.transport.current && model.master == (unsigned)s3);
    /* Round 18: the Trident owner's measured pool budget is exactly what the real core charged (this
     * configuration's family has no private allocation: 4 buffers of 4 KiB). */
    if (!s3) assert(owner.pool.charged == gpuhist_trident_3d_budget(4, 4096) && owner.pool.count == 1 + 5 + 4);
    uint32_t token=0, magic=0, context_id=0;
    assert(!gpuhist_dri_file_open(&owner.transport,&model,123,&token));
    assert(!gpuhist_dri_file_magic(&owner.transport,&model,123,&magic));
    assert(!gpuhist_dri_transport_enter_server(&owner.transport));
    assert(!dri1_server_auth(&owner.server,magic));
    assert(!gpuhist_dri_transport_leave(&owner.transport));
    const struct drm_user_copy user={.ctx=&model, .read=user_read, .write=user_write};
    assert(!gpuhist_dri_transport_enter(&owner.transport,&model,123,&user));
    assert(gpuhist_dri_transport_caller(&owner.transport) == token);
    assert(!dri1_server_context_create(&owner.server,token,&context_id));
    assert(!owner.platform.context(owner.platform.ctx,token,(int)context_id));
    assert(owner.platform.context(owner.platform.ctx,token+1,(int)context_id) < 0);
    memset(user_bytes,0xa7,sizeof(user_bytes));
    unsigned char copy[4]={0};
    assert(!owner.platform.copy_from(owner.platform.ctx,copy,(void *)0x10000,4) && copy[0] == 0xa7);
    memset(copy,0xb8,sizeof(copy));
    assert(!owner.platform.copy_to(owner.platform.ctx,(void *)0x10004,copy,4) && user_bytes[4] == 0xb8);
    assert(!dri1_dma_begin(&owner.device,token));
    int index=-1, bytes=-1;
    drm_dma_t request={.request_count=1, .request_size=(int)owner.device.buffer_bytes,
        .request_indices=&index, .request_sizes=&bytes};
    assert(!dri1_dma_grant(&owner.device,&request) && index >= 0);
    assert(!gpuhist_dri_transport_upload(&owner.transport,(int)context_id,(unsigned)index,0,0x10000,8));
    assert(!memcmp(owner.device.buffers[index].staging,user_bytes,8));
    assert(!gpuhist_dri_transport_leave(&owner.transport));
    assert(owner.platform.copy_from(owner.platform.ctx,copy,(void *)0x10000,4) < 0);
    assert(!dri1_server_context_destroy(&owner.server,context_id));
    unsigned heap=model.heap, runs=model.runs;
    assert(!gpuhist_dri_transport_enter_server(&owner.transport));
    assert(gpuhist_dri_owner_close(&owner) == -16 && !owner.closing && model.heap == heap);
    assert(!gpuhist_dri_transport_leave(&owner.transport));
    owner.server.resource_depth=1;
    assert(gpuhist_dri_owner_close(&owner) == -16 && !owner.closing);
    owner.server.resource_depth=0;
    owner.device.submitting=true;
    assert(gpuhist_dri_owner_close(&owner) == -16 && !owner.closing);
    owner.device.submitting=false;
    owner.device.preparing=true;
    assert(gpuhist_dri_owner_close(&owner) == -16 && !owner.closing);
    owner.device.preparing=false;
    owner.device.resource_callback=true;
    assert(gpuhist_dri_owner_close(&owner) == -16 && !owner.closing);
    owner.device.resource_callback=false;
    model.idle_error=1;
    assert(gpuhist_dri_owner_close(&owner) == -5); retained(heap,runs);
    assert(owner.transport.server && owner.native_pending && !model.detaches && !model.closes);
    model.idle_error=0; model.revoke_error=-5; model.alive=false;
    assert(gpuhist_dri_owner_close(&owner) == -5); retained(heap,runs);
    model.revoke_error=0; model.detach_error=1;
    assert(gpuhist_dri_owner_close(&owner) == -5); retained(heap,runs);
    assert(!owner.transport.server && owner.native_pending && !model.closes);
    model.detach_error=0; model.family_error=-16;
    assert(gpuhist_dri_owner_close(&owner) == -16); retained(heap,runs);
    assert(!owner.native_pending && !owner.server.device && owner.device.platform && !model.restores);
    model.family_error=0; model.restore_error=1;
    assert(gpuhist_dri_owner_close(&owner) == -5);
    assert(owner.generation && !owner.device.platform && !owner.pool.count && owner.restore_pending);
    unsigned closes=model.closes, detaches=model.detaches;
    model.restore_error=0; model.fail_alloc=model.allocations+1;
    assert(!gpuhist_dri_owner_close(&owner)); closed();
    assert(model.closes == closes && model.detaches == detaches && model.restores == 2);
    assert(model.allocations+1 == model.fail_alloc); /* no cleanup allocation */
}
static int fail_open(drm_device_t *d, const struct dri1_dma_platform *p,
                     const struct dri1_dma_config *c, const void *init)
{ (void)d; (void)p; (void)c; (void)init; return -EIO; }
static bool second_busy;
static int second_restore(void *ctx) { assert(ctx == &second_busy); return second_busy ? -EBUSY : 0; }
static void multiple_retained(void)
{
    static struct gpuhist_dri_owner second;
    struct gpuhist_dri_owner_config c=config(false);
    assert(!gpuhist_dri_owner_open(&owner,&c));
    c.family.open=fail_open;
    c.native.ctx=&second_busy;
    c.native.restore2d=second_restore;
    second_busy=true;
    assert(gpuhist_dri_owner_open(&second,&c) == -EIO);
    assert(second.generation && second.restore_pending && second.pool.platform && !second.device.platform);
    assert(references(&owner) && references(&second) && references(&second_busy));
    assert(references((const void *)fail_open) && references((const void *)second_restore));
    assert(!gpuhist_dri_owner_close(&owner));
    assert(!references(&owner) && references(&second) && references((const void *)fail_open));
    second_busy=false;
    assert(!gpuhist_dri_owner_close(&second));
    assert(!references(&second) && !references((const void *)second_restore));
    closed();
}
void gpuhist_owner_tests(void)
{
    multiple_retained();
    struct gpuhist_dri_owner_config bad=config(false);
    bad.hardware.verify=NULL;
    assert(gpuhist_dri_owner_open(&owner,&bad) == -22); closed();
    bad=config(false); bad.hardware.pin_resources=NULL;
    assert(gpuhist_dri_owner_open(&owner,&bad) == -22); closed();
    bad=config(false); bad.hardware.unpin_resources=NULL;
    assert(gpuhist_dri_owner_open(&owner,&bad) == -22); closed();
    bad=config(false); bad.native.restore2d=NULL;
    assert(gpuhist_dri_owner_open(&owner,&bad) == -22); closed();
    bad=config(false); bad.server.generation++;
    assert(gpuhist_dri_owner_open(&owner,&bad) == -22); closed();
    bad=config(false); bad.server.driver="";
    assert(gpuhist_dri_owner_open(&owner,&bad) == -22); closed();
    bad=config(false); bad.server.framebuffer_bytes=1;
    assert(gpuhist_dri_owner_open(&owner,&bad) == -22); closed();
    bad=config(false); bad.storage=&(const struct linuxdrm_platform){0};
    assert(gpuhist_dri_owner_open(&owner,&bad) == -22); closed();
    bad=config(false);
    char driver[]="trident_dri", busid[]="PCI:1:0:0", date[]="20030403", description[]="Trident CyberBladeXP";
    struct dri1_server_version version={1,0,0,date,description};
    bad.server.driver=driver; bad.server.busid=busid; bad.server.version=&version;
    transient_config=&bad;
    assert(!gpuhist_dri_owner_open(&owner,&bad));
    assert(!transient_config && !bad.dma.generation);
    memset(driver,'x',sizeof(driver)-1); memset(busid,'x',sizeof(busid)-1);
    memset(date,'x',sizeof(date)-1); memset(description,'x',sizeof(description)-1); version.major=99;
    assert(!strcmp(owner.server.config.driver,"trident_dri") && !strcmp(owner.server.config.busid,"PCI:1:0:0"));
    assert(!strcmp(owner.version.date,"20030403") && !strcmp(owner.version.description,"Trident CyberBladeXP"));
    assert(owner.server.config.version == &owner.version && owner.version.major == 1);
    assert(!gpuhist_dri_owner_close(&owner)); closed();
    lifecycle(false); lifecycle(true);
    for (unsigned profile=0; profile<3; ++profile) {
        bool s3=profile == 2;
        gpuhist_owner_native_format(profile == 1 ? 32 : 16);
        struct gpuhist_dri_owner_config c=config(s3);
        assert(!gpuhist_dri_owner_open(&owner,&c));
        unsigned native_stages=gpuhist_owner_native_attempts(), allocations=model.allocations, lives=model.lives;
        assert(!gpuhist_dri_owner_close(&owner)); closed();
        for (unsigned at=1; at<=allocations; ++at) {
            c=config(s3); model.fail_alloc=at;
            assert(gpuhist_dri_owner_open(&owner,&c) < 0); closed();
        }
        for (unsigned at=1; at<=native_stages; ++at) {
            c=config(s3); model.retain_oom=true; gpuhist_owner_native_failure(at);
            assert(gpuhist_dri_owner_open(&owner,&c) == -12);
            assert(owner.generation && owner.native_pending && owner.pool.count);
            unsigned count=model.allocations;
            gpuhist_owner_native_failure(0); model.idle_error=0; model.fail_alloc=count+1;
            assert(!gpuhist_dri_owner_close(&owner)); closed(); assert(count == model.allocations);
        }
        for (unsigned at=1; at<=lives; ++at) {
            c=config(s3); model.fail_live=at; model.retain_oom=true;
            assert(gpuhist_dri_owner_open(&owner,&c) < 0);
            if (owner.generation) {
                model.idle_error=0;
                assert(!gpuhist_dri_owner_close(&owner));
            }
            closed();
        }
        printf("Retained %s owner: %u lower OOM, %u original-native OOM and %u generation-loss boundaries PASS\n",
            s3 ? "ViRGE" : profile == 1 ? "Trident 32 bpp" : "Trident 16 bpp", allocations,native_stages,lives);
    }
    puts("Owner transaction: real original DDX/DMA/shared server/pool/transport, idle/revoke/native/family/2D retry, allocation-free cleanup and K2 retained callback/list scans PASS");
}
