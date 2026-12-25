/* SPDX-License-Identifier: GPL-2.0-only
 * mesalock: serialisation of the NV04-NV2x engines between the presenter's
 * users (the nv2d 2D owner's stop/LeaveVT and setup, its cursor, the DOS mode
 * provider: all under the fbdev presenter) and the Linux v3.3 nouveau port
 * (nv2d/mesa_owner.c over mesa_platform.c), whose DRM operations the display
 * worker issues without the presenter and whose hardware probe runs from the
 * self-test. The real platform, client and dispatcher run against one host
 * register file; the nouveau port is replaced by a model that programs PFIFO
 * and PGRAPH through the platform's io where the port does (load, ioctl,
 * present, poll, unload). The 2D owner's hand-off (nv2d_mesa_stop) and
 * take-back (nv2d_mesa_restart, which probes under the presenter itself, as
 * fbdev_accel_probe does) are modelled as in adapter.c.
 *
 * Every register access must come from the thread holding the presenter; a
 * presenter-serialised request must find the registers it wrote unchanged
 * until it ends. Scenarios: concurrent (one presenter user and two Mesa
 * submitters), refused (a refused section touches nothing: no quarantine, a
 * refused poll is skipped), probe (the probe's hand-off, load, swap and
 * unload run in one section and the take-back after it).
 *
 * fx-nv30 round 6 (the DOS hand-off adopted by this port, design
 * f7-family-nvidia-nv30.md 18.1): nv2d's stop under the presenter, while the
 * engines are lent, runs the port's owner stop (nv2d_mesa_owner_stop) as
 * engine.c does (the real engine.c lent stop is tested in nv2d_test.c
 * lent_stop). The real render3d.c serves the service close. Scenarios:
 * handoff (a mode change against two live Mesa submitters: refused while a
 * request is at work, then the client closed and the port unloaded under the
 * stop's presenter with no re-entry and no take-back; pages, bus mastering
 * and the heap claim released; the qualification ended; a fresh probe in the
 * new generation qualifies, claims the heap of the new mode and serves a new
 * client), handoff_refused (a request or a teardown at work: refusal,
 * nothing touched), handoff_lost (a lost port: the engines given back with
 * nothing of the port called, its memory and claims retained, the client
 * quarantined and retained). No guest, no image. */
#undef NDEBUG
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdk/mesa/drivers/nouveau/protocol.h"
#undef CLOCKS_PER_SEC
#include <ciuki/kernel.h>
#define CIUKI_CPU_H
_Alignas(4096) static unsigned char physical_ram[10u*1024u*1024u];
#define V2P(p) ((uint32_t)((unsigned char *)(p)-physical_ram)+0x100000u)
#define P2V(p) ((void *)(physical_ram+((p)-0x100000u)))
static uint16_t pci_command=2;
struct ciuki_boot_info g_boot;
static int fail_disable, fail_create, fail_destroy, fail_swap, fail_heap, fail_unpin;
static int rom_result, rom_retained, aperture_retained;
void klog(const char *fmt,...) { (void)fmt; }
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t flags) { (void)flags; }
static void outl(uint16_t port,uint32_t value) { (void)port;(void)value; }
static uint32_t inl(uint16_t port) { return port==0xcfc ? 0x011010deu : 0; }
static void outb(uint16_t port,uint8_t value) { (void)port;(void)value; }
static uint16_t cpu_inw(uint16_t port) { (void)port;return pci_command; }
static void cpu_outw(uint16_t port,uint16_t value) { (void)port;if (!fail_disable || (value&4u)) pci_command=value; }
/* round 6: test_mesa_lock.py's mutants compile a changed scratch copy */
#ifndef NV2D_MESA_PLATFORM_SOURCE
#define NV2D_MESA_PLATFORM_SOURCE "src/kernel/drivers/video/nv2d/mesa_platform.c"
#endif
#include NV2D_MESA_PLATFORM_SOURCE
#include <ciuki/agp.h>

/* Existing kernel services, modelled cache-only; no firmware call. */
void power_source_snapshot(struct power_source_snapshot *out)
{ *out = (struct power_source_snapshot){.provider = POWER_SOURCE_ACPI, .active = true, .status = {.ac = 1}}; }
void backlight_snapshot(struct ciuki_backlight *out)
{ *out = (struct ciuki_backlight){.version = CIUKI_BACKLIGHT_VERSION, .size = sizeof(*out),
    .method = CIUKI_BACKLIGHT_ACPI, .levels = 8, .current = 3, .percent = 43, .sequence = 1}; }
uint32_t power_source_lid(void) { return 1; }
int display_monitor_acpi_panel_edid(uint8_t *out, unsigned bytes) { (void)out; (void)bytes; return -ENODEV; }

/* Actual console adoption is composed in nvvieux_display_test.c. */
int display_render3d_adopt(uint32_t generation) { (void)generation;return -EOPNOTSUPP; }

/* This fixture models the owner/serializer; the shared DRI1 route and
 * original v3.3 IRQ dispatch have separate production-code fixtures. */
int linuxdrm_kernel_irq_personality_bind(const struct pci_func *p, const char *name,
    const struct linuxdrm_irq_personality *hooks) { (void)p;(void)name;(void)hooks;return -ENODEV; }
int linuxdrm_kernel_irq_personality_unbind(void *ctx) { (void)ctx;return 0; }
int linuxdrm_kernel_irq_personality_status(void *ctx) { (void)ctx;return 0; }
void *pci_bios_aperture_map(const struct pci_func *p, unsigned bar, uint32_t bytes)
{ (void)p;(void)bar;(void)bytes;return NULL; }
int pci_bios_aperture_unmap(const struct pci_func *p, void *mapping, uint32_t bytes)
{ (void)p;(void)mapping;(void)bytes;return -EINVAL; }
int pci_bios_aperture_status(const struct pci_func *p) { (void)p;return 0; }
int pci_bios_aperture_idle(void) { return aperture_retained ? -EBUSY : 0; }

#define GEN 7u
#define ITERATIONS 200u
#define VRAM (32u*1024u*1024u)
#define PFIFO_CACHES 0x2500u
#define PFIFO_PUSH0 0x3200u
#define PGRAPH_STATUS 0x400700u
static struct nv2d engine_model;
static struct pci_func pci_model={.vendor=0x10de,.device=0x0110,.irq_line=11};
uint32_t pci_bar_bytes(const struct pci_func *p, unsigned bar)
{ assert(p==&pci_model);return bar==1 ? VRAM*2 : 0; }
static uint8_t *heap_model;
static uint32_t registers_model[NV2D_MMIO_BYTES/4];
static _Thread_local int me;
static _Atomic int holder,section_owner;
static atomic_uint unlocked,overlaps,accesses,sections_entered,restarts;
static pthread_mutex_t presenter=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t chip=PTHREAD_MUTEX_INITIALIZER;
static int refuse;
static unsigned next_pfn;
static unsigned heap_claims,heap_releases,port_live;
static bool heap_live;
static unsigned native_granted, native_generation=3;
static unsigned native_drm_depth;
static uint32_t native_connector=13, native_connection=1;
static int native_set_error, native_restore_error;
static bool native_transaction;
static bool native_cpu_external, native_exported;
static unsigned native_display_cpu_acquires;
static int native_reclaim_error;
static unsigned marker_begins,marker_ends;
static int marker_live,marker_previous,marker_failure;
static const struct vfs_request *marker_request;
void fs_request_enter(struct fs_request_scope *scope,const struct vfs_request *r)
{
    (void)scope;assert(holder!=me && !marker_request);marker_request=r;
    assert(r->background && r->deadline>r->now(r->arg) && r->pause);
}
void fs_request_leave(struct fs_request_scope *scope) { (void)scope;assert(marker_request);marker_request=NULL; }
void task_sleep_ms(uint32_t ms) { (void)ms; }
struct task *g_current;
struct task *task_create_kernel(const char *n,void (*fn)(void *),void *a,enum task_prio p)
{ (void)n;(void)fn;(void)a;(void)p;return NULL; }
void task_start(struct task *t) { (void)t;abort(); }
void task_reap(struct task *t) { (void)t;abort(); }
bool display_driver_enter(struct display_binding_ref *r) { (void)r;return false; }
void display_driver_leave(const struct display_binding_ref *r) { (void)r;abort(); }
const struct display_driver *display_driver_bound(void) { return NULL; }
int display_attempt_session(struct vfs *vfs,const char *key,const struct pci_func *p,bool clear,bool *previous)
{
    assert(vfs && p->vendor==0x10de && p->device==0x0110 && !strcmp(key,"3d-nvvieux"));
    assert(marker_request && holder!=me);
    if (clear) { marker_ends++;if(marker_failure==2)return -EIO;assert(marker_live);marker_live=0; }
    else {
        marker_begins++;
        if(marker_failure==1)return -EIO;
        assert(previous);*previous=marker_previous;
        if(!*previous) { assert(!marker_live);marker_live=1; }
    }
    return 0;
}

static void access_check(void) { accesses++; if(holder!=me && !native_transaction)unlocked++; }
static uint32_t read_model(void *ctx,uint32_t reg) {
    (void)ctx;access_check();
    pthread_mutex_lock(&chip);uint32_t v=registers_model[reg/4];pthread_mutex_unlock(&chip);return v;
}
static void write_model(void *ctx,uint32_t reg,uint32_t value) {
    (void)ctx;access_check();
    pthread_mutex_lock(&chip);registers_model[reg/4]=value;pthread_mutex_unlock(&chip);
    sched_yield();
}
static uint8_t read8_model(void *ctx,uint32_t reg) { return (uint8_t)read_model(ctx,reg&~3u); }
static void write8_model(void *ctx,uint32_t reg,uint8_t v) { write_model(ctx,reg&~3u,v); }
static atomic_ullong clock_model;
static uint64_t now_model(void *ctx) { (void)ctx;return ++clock_model; }
static void delay_model(void *ctx,unsigned us) { (void)ctx;(void)us; }
static void drain_model(void *ctx) { (void)ctx; }
static bool valid_model(void *ctx) { (void)ctx;return true; }

/* ---- adapter.c, as the platform calls it ---- */
int nv2d_mesa_view(struct nv2d_mesa_view *v) {
    if(!engine_model.active || engine_model.quarantined)return -ENODEV;
    *v=(struct nv2d_mesa_view){.engine=&engine_model,.fb=engine_model.fb,.bar0=0xfd000000u,.bar1=0xe0000000u,
        .bar1_bytes=VRAM,.vram_bytes=VRAM,.device=0x0110};
    return 0;
}
bool nv2d_mesa_native_ready(const struct fb_device *f)
{ return !native_granted && engine_model.active && f->present; }
int nv2d_mesa_native_begin(struct nv2d_mesa_view *v)
{
    assert(native_drm_depth && !native_granted && !engine_model.active && !engine_model.lent && !heap_live);
    *v=(struct nv2d_mesa_view){.engine=&engine_model,.fb=engine_model.fb,.bar0=0xfd000000u,
        .bar1=0xe0000000u,.bar1_bytes=VRAM,.vram_bytes=VRAM,.device=0x0110};
    native_granted=1;return 0;
}
int nv2d_mesa_native_heap(uint32_t first,uint32_t bytes) {
    assert(native_granted==1 && !heap_live && first && bytes);native_granted=2;return 0;
}
int nv2d_mesa_native_end(void) { assert(native_drm_depth && native_granted && !heap_live && !port_live);native_granted=0;return 0; }
int nv2d_mesa_native_publish(uint32_t offset,uint32_t bytes)
{ assert(native_granted==2 && native_cpu_external && !native_exported && offset==(2u<<20) && bytes);native_exported=true;return 0; }
int nv2d_mesa_native_reclaim(void)
{ assert(native_exported && native_cpu_external);if(native_reclaim_error)return native_reclaim_error;native_exported=false;return 0; }
void framebuffer_write_drain(void) { }
/* engine.c stop: cursor hide, idle, PFIFO caches off; then lent with the
 * port's owner stop (adapter.c nv2d_mesa_lend, round 6). */
int nv2d_mesa_lend(int (*port_stop)(void *),void *ctx) {
    assert(port_stop);
    write_model(NULL,PFIFO_PUSH0,0);write_model(NULL,PFIFO_CACHES,0);
    engine_model.active=false;engine_model.cpu_safe=true;engine_model.lent=true;
    engine_model.port_stop=port_stop;engine_model.port_ctx=ctx;return 0;
}
void nv2d_mesa_unlend(void) { engine_model.lent=false;engine_model.port_stop=NULL;engine_model.port_ctx=NULL; }
/* fbdev_accel_probe: the take-back probes under the presenter itself. */
int nv2d_mesa_restart(void) {
    engine_model.lent=false;engine_model.port_stop=NULL;engine_model.port_ctx=NULL;
    assert(holder!=me); /* never from inside a section: the presenter is not recursive */
    pthread_mutex_lock(&presenter);holder=me;
    write_model(NULL,PFIFO_CACHES,1);write_model(NULL,PFIFO_PUSH0,1);
    engine_model.active=true;restarts++;
    holder=0;pthread_mutex_unlock(&presenter);
    return 0;
}
/* adapter.c: the heap claim lives from a begin to its clean end (round 6). */
volatile uint8_t *nv2d_mesa_heap(uint32_t first,uint32_t bytes) {
    (void)first;(void)bytes;assert(!heap_live);heap_live=true;heap_claims++;return heap_model;
}
int nv2d_mesa_heap_release(void) {
    assert(heap_live && !port_live); /* only once nouveau is unloaded */
    if (fail_heap) return -EIO;
    heap_live=false;heap_releases++;return 0;
}
unsigned nv2d_architecture(uint16_t device) { (void)device;return 0x10; }
const struct pci_func *display_driver_owner(void) { return &pci_model; }
int nv2d_rom_copy(const struct pci_func *p,void *out,uint32_t capacity) {
    assert(p==&pci_model && out && capacity==65536 && holder==me && engine_model.lent);
    return rom_result ? rom_result : -ENODEV;
}
int nv2d_rom_unload_ready(void) { return rom_retained ? -EBUSY : 0; }
/* Real requester binder over the OS GART service boundary. */
unsigned pci_count(void) { return 1; }
const struct pci_func *pci_get(unsigned i) { return i ? NULL : &pci_model; }
struct linuxdrm_device *linuxdrm_active(void) { abort(); } /* forbidden for v3.3 */
const struct linuxdrm_owner *linuxdrm_owner_of(const struct linuxdrm_device *d) { (void)d;abort(); }
static unsigned agp_acquires,agp_releases,agp_maps,agp_unmaps;
static int agp_map_refused;
static uint8_t agp_mapping[8192];
int ciuki_agp_bringup(const struct ciuki_agp_pci *r,struct ciuki_agp_status *out) {
    assert(r->vendor==0x10de && r->device==0x0110);
    *out=(struct ciuki_agp_status){.up=true,.reason="up"};return 0;
}
int ciuki_agp_set_master(void) { return 0; }
int ciuki_agp_drm_acquire(void) { agp_acquires++;return 0; }
int ciuki_agp_drm_release(void) { agp_releases++;return 0; }
int ciuki_agp_drm_info(struct ciuki_agp_info *out) {
    *out=(struct ciuki_agp_info){.aperture_base=0x80000000,.aperture_bytes=16u<<20,.mode=0x207};return 0;
}
int ciuki_agp_drm_enable(uint32_t mode) { (void)mode;return 0; }
int ciuki_agp_user_alloc(uint32_t n,bool c,uint32_t *h) { (void)n;(void)c;*h=1;return 0; }
int ciuki_agp_user_bind(uint32_t h,uint32_t s,const uint32_t *b,uint32_t n) { (void)h;(void)s;(void)b;(void)n;return 0; }
int ciuki_agp_user_unbind(uint32_t h) { (void)h;return 0; }
int ciuki_agp_user_free(uint32_t h) { (void)h;return 0; }
int ciuki_agp_flush(void) { return 0; }
void *vmm_ioremap(uint32_t bus,uint32_t bytes,int mode,int *applied) {
    assert(bus==0x80003000 && bytes==sizeof(agp_mapping) && mode==VMM_CACHE_WC);
    if(agp_map_refused)return NULL;
    agp_maps++;*applied=VMM_CACHE_UC;return agp_mapping; /* legitimate WC -> UC fallback */
}
void vmm_iounmap(void *p,uint32_t bytes) { assert(p==agp_mapping && bytes==sizeof(agp_mapping));agp_unmaps++; }
static unsigned live_pages;
uint32_t pmm_alloc_contig(uint32_t pages) {
    if(next_pfn+pages>2304)return 0;
    unsigned first=next_pfn;next_pfn+=pages;live_pages+=pages;return 0x100000+first*4096;
}
void pmm_free(uint32_t phys) { (void)phys;assert(live_pages);if(!--live_pages)next_pfn=0; }
void pmm_free_owned(uint32_t phys,enum mm_owner owner) { (void)owner;pmm_free(phys); }
bool vmm_cache_alias_ok(uint32_t phys,uint32_t bytes,uint32_t flags) { (void)phys;(void)bytes;(void)flags;return true; }
static unsigned held_pins;
int mm_pin(struct mm_pin *p) { p->ticket=++held_pins;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t generation) { assert(generation==p->generation);if (fail_unpin) return -EBUSY;p->ticket=0;held_pins--;return 0; }
static char cookie[16];
static unsigned cookie_reserves,cookie_releases;
void *vmm_reserve_mmio(uint32_t bytes) { (void)bytes;cookie_reserves++;return cookie; }
void vmm_release_mmio(void *p,uint32_t bytes) { assert(p==cookie && bytes==(16u<<20));cookie_releases++; }
uint32_t vmm_kernel_pte(uint32_t address) { (void)address;abort(); }
void vmm_revoke_mmio(void *p,uint32_t bytes) { (void)p;(void)bytes;abort(); }
int vmm_replace_frames(void *p,uint32_t bytes,const uint32_t *frames,uint32_t count,uint32_t cache)
{ (void)p;(void)bytes;(void)frames;(void)count;(void)cache;abort(); }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner) { (void)owner;return malloc(bytes); }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner) { (void)bytes;(void)owner;free(p); }
/* render3d.c is linked (round 6); the DRM-only service runs no software job. */
int render3d_scalar_slice(const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS],
                          struct render3d_job *j,const struct render3d_host *h) { (void)q;(void)r;(void)j;(void)h;abort(); }
/* drivers/fbdev.c: the presenter mutex; refused sections return before it. */
int fbdev_render3d_enter(uint32_t generation) {
    if(refuse || generation!=engine_model.fb.generation)return -EBUSY;
    assert(holder!=me);
    pthread_mutex_lock(&presenter);holder=me;sections_entered++;return 0;
}
void fbdev_render3d_leave(void) { assert(holder==me);holder=0;pthread_mutex_unlock(&presenter); }
static unsigned native_reservations;
int w32_render3d_locked(int (*fn)(void *),void *arg)
{ native_reservations++;native_drm_depth++;int e=fn(arg);native_drm_depth--;return e; }

/* ---- the Linux v3.3 nouveau port (mesa/port.c), modelled through its io ---- */
struct nv_mesa { const struct nv_mesa_io *io; uint32_t sequence; };
int nv_mesa_create(const struct nv_mesa_io *io,const struct nv_mesa_config *c,struct nv_mesa **out) {
    assert(marker_live);
    assert(c->bar1_bytes==VRAM*2 && c->vram_bytes==VRAM); /* measured BAR, separately bounded VRAM */
    if (native_granted) {
        volatile uint8_t *heap=NULL;
        assert(!c->heap && !heap_live && native_granted==1);
        assert(!io->heap_acquire(io->ctx,c->heap_first,c->heap_bytes,&heap) && heap==heap_model && native_granted==2);
    }
    struct nv_mesa *m=io->alloc(io->ctx,sizeof(*m));if(!m)return -ENOMEM;
    m->io=io;m->sequence=0;
    /* nouveau_load: PFIFO reinitialised with its own channels, PGRAPH reset. */
    io->write(io->ctx,PFIFO_CACHES,0x11);io->write(io->ctx,PFIFO_PUSH0,0x11);
    (void)io->bus_master(io->ctx,1);
    if (fail_create) { io->free(io->ctx,m); return fail_create; }
    port_live++;
    *out=m;return 0;
}
int nv_mesa_destroy(struct nv_mesa *m) {
    if (fail_destroy) return fail_destroy;
    if (native_granted && native_restore_error) return native_restore_error;
    m->io->write(m->io->ctx,PFIFO_CACHES,0);m->io->write(m->io->ctx,PFIFO_PUSH0,0);
    m->io->free(m->io->ctx,m);assert(port_live);port_live--;return 0;
}
int nv_mesa_unload_ready(void) { return port_live ? -EBUSY : 0; }
static bool drawable_borrowed;
static unsigned drawable_acquires, drawable_returns;
int nv_mesa_drawable_acquire(struct nv_mesa *m, struct nv_mesa_config *c)
{
    assert(m==native.nv && native_exported && !native.ddx_paused && holder==me);
    assert(!drawable_borrowed && c->cpp==native.scanout.cpp);
    c->scanout_pitch=native.scanout.pitch;c->scanout_offset=0;
    drawable_borrowed=true;drawable_acquires++;return 0;
}
int nv_mesa_drawable_release(struct nv_mesa *m)
{
    assert(m==native.nv && drawable_borrowed && holder==me);
    drawable_borrowed=false;drawable_returns++;return 0;
}
int nv_mesa_idle(struct nv_mesa *m) { return m->io->read(m->io->ctx,0x100u)==UINT32_MAX ? -EIO : 0; }
static int submit(struct nv_mesa *m,uint32_t word) {
    /* A pushbuf through the port's channel: the DMA put, then the fence. */
    m->io->write(m->io->ctx,PFIFO_PUSH0,0x11u|(word<<8));
    m->io->write(m->io->ctx,PFIFO_CACHES,0x11u|(++m->sequence<<8));
    if(m->io->read(m->io->ctx,PFIFO_CACHES)!=(0x11u|(m->sequence<<8)))return -EIO;
    return m->io->read(m->io->ctx,PGRAPH_STATUS)?-EBUSY:0;
}
int nv_mesa_wire(struct nv_mesa *m,uint32_t command,void *record,uint32_t bytes) {
    if(command==CM_NOUVEAU_ADMISSION) {
        struct cm_nouveau_wire *w=record;
        if(bytes!=sizeof(*w)+sizeof(int32_t) || w->version!=CM_NOUVEAU_WIRE_VERSION || w->command!=command ||
            w->bytes!=sizeof(int32_t) || *(int32_t *)(w+1)>0)return -EINVAL;
    }
    return submit(m,command);
}
int nv_mesa_control(struct nv_mesa *m,uint32_t command,void *payload,uint32_t bytes) { return nv_mesa_wire(m,command,payload,bytes); }
/* fx-q3cpu round 5: CONTROL_REF and the reply size reach the same model. */
int nv_mesa_control_ref(struct nv_mesa *m,uint32_t command,void *argument,uint32_t argument_bytes,uint32_t data_address,
                        uint32_t data_bytes,const struct nv_mesa_user *user) {
    (void)data_address;(void)data_bytes;(void)user;return nv_mesa_wire(m,command,argument,argument_bytes);
}
/* fx-gpunv render minor (nv_mesa.h nv_mesa_render_*): render files of the modelled device. Every entry runs in the
 * presenter section the owner takes (mesa_owner.c section), on the native device mesa_platform.c publishes; requests
 * reach the same channel model as the lease holder's. */
struct nv_mesa_render { struct nv_mesa *m; };
static unsigned render_opens, render_closes, render_requests;
int nv_mesa_render_open(struct nv_mesa *m,struct nv_mesa_render **out) {
    assert(holder==me && m==native.nv && native.published && native_exported && !native.ddx_paused);
    struct nv_mesa_render *r=calloc(1,sizeof(*r));if(!r)return -ENOMEM;
    r->m=m;render_opens++;*out=r;return 0;
}
int nv_mesa_render_close(struct nv_mesa_render *r) {
    assert(holder==me && r && r->m==native.nv);
    free(r);render_closes++;return 0;
}
int nv_mesa_render_wire(struct nv_mesa_render *r,uint32_t command,void *record,uint32_t bytes) {
    assert(holder==me && r->m==native.nv);render_requests++;return nv_mesa_wire(r->m,command,record,bytes);
}
int nv_mesa_render_control_ref(struct nv_mesa_render *r,uint32_t command,void *argument,uint32_t argument_bytes,
                               uint32_t data_address,uint32_t data_bytes,const struct nv_mesa_user *user) {
    (void)data_address;(void)data_bytes;(void)user;
    assert(holder==me && r->m==native.nv);render_requests++;return nv_mesa_wire(r->m,command,argument,argument_bytes);
}
uint32_t nv_mesa_reply_bytes(uint32_t command,const void *record,uint32_t bytes) { (void)command;(void)record;(void)bytes;return 0; }
int nv_mesa_swap(struct nv_mesa *m) { return fail_swap ? fail_swap : submit(m,0xa); }
/* fx-gpunv A9: this model's device has no vblank interrupt line (Linux v3.3
 * drm_wait_vblank: !dev->irq_enabled -> -EINVAL); no client here waits. */
int nv_mesa_wait_vblank(struct nv_mesa *nv,struct nv_mesa_vblank *v,int poll)
{ (void)nv;(void)v;(void)poll;return -EINVAL; }
int nv_mesa_present(struct nv_mesa *m) { return submit(m,0xb); }
/* fx-gpuhist round 24: the window present (nv2d/mesa_owner.c present_window) reaches the same model. */
int nv_mesa_present_window(struct nv_mesa *m,uint32_t back,const uint32_t (*rect)[6],unsigned count) {
    (void)back;(void)rect;(void)count;return submit(m,0xc);
}
/* fx-gpuhist round 26: the CPU copy of a 16-bit frame of the other layout (nv2d/mesa_owner.c convert_present); the model has
 * no 5:5:5 desktop, so only the link is needed. */
int nv_mesa_present_cpu(struct nv_mesa *m,uint32_t back,const uint32_t (*rect)[6],unsigned count,nv_mesa_cpu_copy copy,void *ctx) {
    (void)back;(void)rect;(void)count;(void)copy;(void)ctx;return submit(m,0xd);
}
int nv_mesa_poll(struct nv_mesa *m) { return m->io->read(m->io->ctx,0x100u)==UINT32_MAX?-EIO:0; /* NV03_PMC_INTR_0 */ }
void nv_mesa_get_stats(const struct nv_mesa *m,struct nv_mesa_stats *s) {
    (void)m;memset(s,0,sizeof(*s));s->kms_connectors=1;s->kms_hotplug_generation=native_generation;
}
int nv_mesa_kms_set(struct nv_mesa *m,uint32_t output,uint32_t w,uint32_t h,uint32_t cpp,struct nv_mesa_scanout *s)
{
    (void)m;assert(native_granted==2 && !output && heap_live);
    if (native_set_error) return native_set_error;
    *s=(struct nv_mesa_scanout){.pixels={heap_model,heap_model+(4u<<20)},.offset={2u<<20,6u<<20},
        .pitch=w*cpp,.bytes=w*cpp*h,.width=w,.height=h,.cpp=cpp,.connector_id=13,.hotplug_generation=native_generation};
    return 0;
}
int nv_mesa_kms_restore(struct nv_mesa *m) { (void)m;return native_restore_error; }
int nv_mesa_kms_cpu(struct nv_mesa *m,int acquire,struct nv_mesa_scanout *out)
{
    /* Production's private scanout API refuses a retained DDX device. */
    if (native.ddx) return -EBUSY;
    (void)m;assert(native_cpu_external==!!acquire);
    *out=native.scanout;
    if (acquire) { assert(!native_exported);out->pixels[0]=heap_model;out->pixels[1]=heap_model+(4u<<20); }
    else out->pixels[0]=out->pixels[1]=NULL;
    native_cpu_external=!acquire;return 0;
}
int nv_mesa_kms_output(struct nv_mesa *m,uint32_t index,struct linuxdrm_kms_output *out,struct linuxdrm_kms_mode *modes,uint32_t max)
{
    (void)m;(void)modes;assert(!index && !max);
    *out=(struct linuxdrm_kms_output){.connector_id=native_connector,.status=native_connection};return 0;
}

/* ---- a presenter user: LeaveVT/setup or the cursor of the 2D owner ---- */
static void presenter_request(unsigned i) {
    pthread_mutex_lock(&presenter);holder=me;
    if(section_owner)overlaps++;
    section_owner=me;
    uint32_t saved[2]={registers_model[PFIFO_CACHES/4],registers_model[PFIFO_PUSH0/4]};
    for(unsigned k=0;k<3;k++) {
        uint32_t v=0xd0000000u|(i<<8)|k;
        write_model(NULL,PFIFO_CACHES,v);
        sched_yield();
        if(read_model(NULL,PFIFO_CACHES)!=v)overlaps++;
    }
    write_model(NULL,PFIFO_CACHES,saved[0]);write_model(NULL,PFIFO_PUSH0,saved[1]);
    section_owner=0;holder=0;pthread_mutex_unlock(&presenter);
}
static void *desktop(void *arg) { (void)arg;me=1;for(unsigned i=0;i<ITERATIONS;i++)presenter_request(i);return NULL; }

static struct render3d_service *service;
static bool alive(uint32_t pid,uint32_t token,uint32_t generation) { (void)pid;(void)token;(void)generation;return true; }
static struct fb_device fb;
const struct fb_device *fbdev_get(void) { return &fb; }
static struct ciuki_w32_render3d_args base={.action=CIUKI_R3D_DRM,.width=64,.height=64,.format=32,.levels=24,.generation=GEN,.token=4};
static int dispatch(unsigned kind,void *data,uint32_t bytes) {
    struct ciuki_w32_render3d_args a=base;a.kind=kind;a.format=0;a.resource=kind==CIUKI_DRM_CONTROL?5u:0;a.bytes=bytes;
    return drm_dispatch(service,10,&a,data,bytes,&fb,true);
}
static void *mesa(void *arg) {
    me=(int)(intptr_t)arg;
    for(unsigned i=0;i<ITERATIONS;i++) {
        uint32_t record[4]={i,(unsigned)me,0,0};
        assert(!dispatch(CIUKI_DRM_CONTROL,record,sizeof(record)));
        assert(!dispatch(CIUKI_DRM_PRESENT,NULL,0));
        drm_reap(service,alive); /* the dispatcher's poll of the live client */
        assert(!service->quarantined);
    }
    return NULL;
}
/* fx-gpunv render minor: the reap's liveness answer when process 12 has exited. */
static bool only_pid_11_alive(uint32_t pid,uint32_t token,uint32_t generation) {
    (void)token;(void)generation;return pid==11;
}
static bool presenter_free(void) {
    if(pthread_mutex_trylock(&presenter))return false;
    pthread_mutex_unlock(&presenter);return holder==0;
}
static void *host_alloc(void *ctx,size_t n) { (void)ctx;return calloc(1,n); }
static void host_free(void *ctx,void *p) { (void)ctx;free(p); }
static uint64_t host_now(void *ctx) { (void)ctx;return ++clock_model; }
static void model_init(void) {
    heap_model=calloc(1,VRAM);assert(heap_model);
    engine_model=(struct nv2d){.active=true,.cpu_safe=true,.touched=true,.device=0x0110,.architecture=0x10};
    engine_model.io=(struct nv2d_io){0,read_model,write_model,read8_model,write8_model,now_model,delay_model,drain_model,valid_model};
    engine_model.fb=(struct fb_device){.generation=GEN,.width=640,.height=480,.bpp=32,.pitch=2560,.size=640*480*4};
    fb=engine_model.fb;
    me=9;
    nv2d_mesa_bind_vfs((struct vfs *)&pci_model); /* policy stand-in; never dereferenced */
}
static int admission(int result) {
    struct { struct cm_nouveau_wire header; int32_t result; } record={
        {CM_NOUVEAU_WIRE_VERSION,CM_NOUVEAU_ADMISSION,sizeof(int32_t),0},result};
    struct ciuki_w32_render3d_args a=base;
    a.kind=CIUKI_DRM_CONTROL;a.format=0;a.resource=CM_NOUVEAU_ADMISSION;a.bytes=sizeof(record);
    return drm_dispatch(service,10,&a,&record,sizeof(record),&fb,true);
}
static void setup(bool admit) {
    model_init();
    /* A fresh first OPEN has no self-test/probe prerequisite. */
    assert(!platform.probed && !accesses && !marker_begins);
    service=calloc(1,sizeof(*service));assert(service);
    struct render3d_host h={.alloc=host_alloc,.free=host_free,.now_us=host_now};
    assert(!render3d_nouveau_backend()->attach(service,&h,GEN));
    /* Isolated legacy cleanup regression: production OPEN now always
     * borrows the native device (composed in nvvieux_display_test.c). */
    platform.owner.borrow=NULL;platform.owner.return_device=NULL;
    unlocked=overlaps=accesses=sections_entered=0;
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a=base;a.kind=CIUKI_DRM_OPEN;a.bytes=sizeof(info);
    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true) && service->drm && a.context);
    base.context=a.context;
    assert(sections_entered==1 && !unlocked && engine_model.lent && platform.loaded && presenter_free());
    assert(nv2d_mesa_unload_ready()==-EBUSY && nv2d_mesa_fini()==-EBUSY && !cookie_releases);
    assert(!platform.qualified && marker_live && marker_begins==1 && !marker_ends);
    if(admit) { assert(!admission(0) && platform.qualified); }
    unlocked=overlaps=accesses=sections_entered=0;
}
static void teardown(void) {
    me=9;unsigned before=restarts;
    /* K2 exit cannot release an attached provider, even after a clean DRM close. */
    nv2d_mesa_module_release();assert(!cookie_releases);
    assert(!drm_close_service(service) && !service->drm && !platform.loaded && !engine_model.lent);
    assert(restarts==before+1 && !unlocked && presenter_free());
    /* round 6: the clean close released the heap claim, the pages and bus mastering */
    assert(!heap_live && heap_releases==heap_claims && !live_pages && !held_pins && !(pci_command&4u));
    assert(!engine_model.port_stop);
    assert(nv2d_mesa_unload_ready()==-EBUSY); /* an attached provider still refers to module state */
    nv2d_mesa_module_release();assert(!cookie_releases && platform.consumer==service);
    assert(!render3d_close(service) && !platform.consumer);
    assert(!nv2d_mesa_unload_ready());
    aperture_retained=1; /* a shared full-BAR lease must veto the private stop proof */
    assert(nv2d_mesa_unload_ready()==-EBUSY && nv2d_mesa_fini()==-EBUSY && !cookie_releases);
    aperture_retained=0;
    nv2d_mesa_module_release();
    assert(cookie_releases==cookie_reserves && cookie_releases==1 && !platform.cookie && !platform.owner.ready);
    nv2d_mesa_module_release();assert(cookie_releases==1); /* no double release */
    free(service);free(heap_model);
}
static void concurrent(void) {
    pthread_t t[3];
    assert(!pthread_create(&t[0],0,desktop,0));
    assert(!pthread_create(&t[1],0,mesa,(void *)(intptr_t)2));
    assert(!pthread_create(&t[2],0,mesa,(void *)(intptr_t)3));
    for(unsigned i=0;i<3;i++)assert(!pthread_join(t[i],0));
    fprintf(stderr,"concurrent: accesses=%u sections=%u unlocked=%u overlaps=%u\n",accesses,sections_entered,unlocked,overlaps);
    assert(!unlocked && !overlaps);
    assert(sections_entered==2u*3u*ITERATIONS);
    assert(!service->quarantined && platform.owner.ready && !platform.lost && presenter_free());
}
static void refused(void) {
    me=2;uint32_t record[4]={0};
    refuse=1;
    assert(dispatch(CIUKI_DRM_CONTROL,record,sizeof(record))==-EBUSY);
    assert(dispatch(CIUKI_DRM_PRESENT,NULL,0)==-EBUSY);
    drm_reap(service,alive); /* a refused poll is skipped */
    assert(!service->quarantined);
    me=9;assert(drm_close_service(service)==-EBUSY && service->drm && platform.loaded && engine_model.lent);
    assert(!accesses && !sections_entered && !service->quarantined && service->admission && platform.owner.ready &&
        !platform.lost && presenter_free());
    refuse=0;me=2;
    assert(!dispatch(CIUKI_DRM_PRESENT,NULL,0));
    assert(sections_entered==1 && !unlocked && presenter_free());
}

/* ---- round 6: the DOS hand-off ---- */
/* engine.c stop while lent (nv2d_test.c lent_stop runs the real one): the
 * port's owner stop under the presenter, then the PFIFO-off proof. */
static int mode_change_stop(void) {
    pthread_mutex_lock(&presenter);holder=me;
    int e=0;
    if(engine_model.lent) {
        if(!engine_model.port_stop || engine_model.port_stop(engine_model.port_ctx) || engine_model.lent) e=-EBUSY;
        else {
            engine_model.port_stop=NULL;engine_model.port_ctx=NULL;
            write_model(NULL,PFIFO_PUSH0,0);write_model(NULL,PFIFO_CACHES,0);
            if(read_model(NULL,PFIFO_PUSH0) || read_model(NULL,PFIFO_CACHES) || read_model(NULL,PGRAPH_STATUS)) e=-EIO;
        }
    }
    holder=0;pthread_mutex_unlock(&presenter);
    return e;
}
/* The mode set's 2D start in the new generation (nv2d_engine_init, DM9). */
static void mode_set(uint32_t generation) {
    pthread_mutex_lock(&presenter);holder=me;
    assert(!engine_model.lent && !engine_model.active);
    engine_model.fb.generation=generation;fb.generation=generation;
    write_model(NULL,PFIFO_CACHES,1);write_model(NULL,PFIFO_PUSH0,1);
    engine_model.active=true;
    holder=0;pthread_mutex_unlock(&presenter);
}
static atomic_int stop_done;
static atomic_uint mesa_ok,mesa_refused;
static void *mesa_until_stopped(void *arg) {
    me=(int)(intptr_t)arg;
    for(unsigned i=0;i<4u*ITERATIONS;i++) {
        uint32_t record[4]={i,(unsigned)me,0,0};
        int a=dispatch(CIUKI_DRM_CONTROL,record,sizeof(record)),b=dispatch(CIUKI_DRM_PRESENT,NULL,0);
        drm_reap(service,alive);
        if(!a && !b) mesa_ok++; else mesa_refused++;
        assert(!service->quarantined);
        if(stop_done && i>=ITERATIONS) break;
    }
    return NULL;
}
static void *mode_changer(void *arg) {
    (void)arg;me=4;
    unsigned refusals=0;
    while(mesa_ok<ITERATIONS/4u) sched_yield();   /* the clients are drawing */
    for(;;) {
        int e=mode_change_stop();
        if(!e) break;
        assert(e==-EBUSY);refusals++;               /* a request at work: the mode set retries */
        if(refusals>100000u) { fprintf(stderr,"handoff: the stop never succeeded\n"); abort(); }
        assert(engine_model.lent && platform.loaded && heap_live && service->drm);
        sched_yield();
    }
    stop_done=1;
    fprintf(stderr,"handoff: stop refused %u times while a request was at work\n",refusals);
    return NULL;
}
static void handoff(void) {
    unsigned restarts_before=restarts;
    pthread_t t[3];
    assert(!pthread_create(&t[0],0,mesa_until_stopped,(void *)(intptr_t)2));
    assert(!pthread_create(&t[1],0,mesa_until_stopped,(void *)(intptr_t)3));
    assert(!pthread_create(&t[2],0,mode_changer,0));
    for(unsigned i=0;i<3;i++)assert(!pthread_join(t[i],0));
    fprintf(stderr,"handoff: accesses=%u sections=%u unlocked=%u overlaps=%u ok=%u refused=%u\n",accesses,
            sections_entered,unlocked,overlaps,mesa_ok,mesa_refused);
    /* No register access outside the presenter, no presenter re-entry (the
     * model's presenter asserts it), no take-back inside the stop. */
    assert(!unlocked && !overlaps && restarts==restarts_before && presenter_free());
    /* The client closed, the port unloaded, everything of it released. */
    assert(!service->drm && !service->admission && !service->quarantined && !platform.consumer);
    assert(!platform.loaded && !port_live && !engine_model.lent && !engine_model.port_stop);
    assert(!heap_live && heap_releases==heap_claims && !live_pages && !held_pins && !(pci_command&4u));
    assert(!platform.qualified && platform.ended && !platform.owner.ready && !platform.lost);
    /* PFIFO off as the 2D stop's proof left it. */
    assert(!registers_model[PFIFO_PUSH0/4] && !registers_model[PFIFO_CACHES/4]);
    /* Restore: nothing of the old generation is reused. */
    struct render3d_host h={.alloc=host_alloc,.free=host_free,.now_us=host_now};
    me=9;
    mode_set(GEN+1u);
    unsigned claims_before=heap_claims;
    assert(render3d_nouveau_backend()->attach(service,&h,GEN)==-ENODEV);
    assert(!render3d_nouveau_backend()->attach(service,&h,GEN+1u) && platform.consumer==service);
    platform.owner.borrow=NULL;platform.owner.return_device=NULL; /* isolated legacy cleanup */
    assert(heap_claims==claims_before && !heap_live && !platform.qualified);
    base.generation=GEN+1u;
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a=base;a.kind=CIUKI_DRM_OPEN;a.bytes=sizeof(info);
    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true) && service->drm && a.context);
    base.context=a.context;
    assert(!admission(0) && platform.qualified);
    assert(platform.loaded && heap_live && engine_model.lent && engine_model.port_stop);
    me=2;assert(!dispatch(CIUKI_DRM_PRESENT,NULL,0));
    assert(!unlocked && presenter_free());
}
static void handoff_refused(void) {
    me=4;unsigned before=accesses;
    /* A request at work (drm.c drm_use passed, its section not entered). */
    __atomic_add_fetch(&service->drm_users,1,__ATOMIC_SEQ_CST);
    assert(mode_change_stop()==-EBUSY);
    __atomic_sub_fetch(&service->drm_users,1,__ATOMIC_SEQ_CST);
    /* A CLOSE, an OPEN or a teardown holds the service's exclusion. */
    assert(render3d_drm_exclude(service));
    assert(mode_change_stop()==-EBUSY);
    render3d_drm_unexclude(service);
    /* The probe at work. */
    platform.probing=true;assert(mode_change_stop()==-EBUSY);platform.probing=false;
    /* Nothing touched: the client and the port live, lent, the heap held. */
    assert(accesses==before && service->drm && service->admission && platform.loaded && port_live && heap_live);
    assert(engine_model.lent && engine_model.port_stop && (pci_command&4u) && !platform.lost && presenter_free());
    /* The qualification of the generation ended with the first stop. */
    assert(!platform.qualified && platform.ended && !platform.owner.ready);
    /* The retry once nothing is at work succeeds. */
    assert(!mode_change_stop() && !service->drm && !platform.loaded && !heap_live && !engine_model.lent);
}
static void handoff_lost(void) {
    me=2;
    /* The poll finds the device gone: quarantine, the port is lost. */
    registers_model[0x100u/4]=UINT32_MAX;
    drm_reap(service,alive);
    registers_model[0x100u/4]=0;
    assert(service->quarantined && platform.lost && service->drm && platform.loaded && engine_model.lent);
    me=4;unsigned before=accesses,pages=live_pages;
    assert(!mode_change_stop());
    /* The engines back to the 2D owner, nothing of the port called: only
     * the 2D stop's PFIFO-off proof touched registers. */
    assert(accesses==before+5u && !engine_model.lent && !(pci_command&4u));
    /* Retained for the boot: the client, the port's memory, the heap claim. */
    assert(service->drm && service->quarantined && !service->admission && platform.loaded && port_live);
    assert(heap_live && live_pages==pages && held_pins && !platform.qualified);
    struct render3d_host h={.alloc=host_alloc,.free=host_free,.now_us=host_now};
    me=9;mode_set(GEN+1u);
    assert(nv2d_mesa_probe(GEN+1u)==-EACCES && render3d_nouveau_backend()->attach(service,&h,GEN+1u)==-ENODEV);
    assert(!unlocked && presenter_free());
}

/* A request refusal is followed by lost teardown or an unconfirmed PCI
 * disable. The original refusal must never authorize freeing DMA backing. */
static void probe_cleanup_fault(int dma)
{
    model_init();
    fail_swap=-EINVAL;
    if (dma) fail_disable=1; else fail_destroy=-EIO;
    assert(probe_board(GEN)==-EIO); /* isolated pre-native cleanup regression */
    assert(platform.lost && !platform.qualified && !platform.loaded && !engine_model.lent);
    assert(live_pages && held_pins && heap_live && !heap_releases && !restarts);
    assert(dma ? (platform.master && (pci_command&4u) && !port_live) : (!platform.master && port_live));
    bool master_before=platform.master;uint16_t command_before=pci_command;
    assert(bus_master(NULL,1)==-EIO && platform.master==master_before && pci_command==command_before);
    assert(!unlocked && presenter_free());
    assert(nv2d_mesa_probe(GEN)==-EACCES);
    assert(nv2d_mesa_unload_ready()==-EBUSY && nv2d_mesa_fini()==-EBUSY && !cookie_releases);
}
static void open_cleanup_fault(void)
{
    assert(!drm_close_service(service));
    unsigned before=restarts;
    fail_create=-ENOMEM; fail_disable=1;
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a=base;
    a.context=0; a.kind=CIUKI_DRM_OPEN; a.bytes=sizeof(info);
    assert(drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true)==-EIO);
    assert(service->quarantined && !service->admission && platform.lost && !platform.owner.ready);
    assert(live_pages && held_pins && heap_live && platform.master && (pci_command&4u));
    assert(!port_live && restarts==before && !unlocked && presenter_free());
    platform.consumer=NULL; /* loader has drained/detached provider entries; retained owner backing still vetoes */
    assert(!nv_mesa_unload_ready() && nv2d_mesa_unload_ready()==-EBUSY && nv2d_mesa_fini()==-EBUSY && !cookie_releases);
}
static void close_cleanup_fault(int heap)
{
    unsigned before=restarts;
    if (heap) fail_heap=1; else fail_unpin=1;
    assert(drm_close_service(service)==-EIO);
    assert(service->quarantined && !service->admission && platform.lost && !platform.owner.ready);
    assert(!port_live && heap_live && restarts==before && !engine_model.lent);
    assert(heap ? (!live_pages && !held_pins) : (live_pages && held_pins));
    assert(!(pci_command&4u) && !unlocked && presenter_free());
    platform.consumer=NULL; /* a clean port unload is insufficient after owner cleanup loss */
    assert(!nv_mesa_unload_ready() && nv2d_mesa_unload_ready()==-EBUSY && nv2d_mesa_fini()==-EBUSY && !cookie_releases);
}

static void provisional_admission(int fail)
{
    assert(!platform.probed && !platform.qualified && marker_live);
    platform.binding=true;
    struct render3d_host h=service->host;
    assert(nv2d_mesa_probe(GEN)==-EBUSY && render3d_nouveau_backend()->attach(service,&h,GEN)==-EBUSY);
    platform.binding=false;
    assert(dispatch(CIUKI_DRM_PRESENT,NULL,0)==-EACCES && !accesses);
    struct ciuki_w32_render3d_args saved=base;
    base.context++;
    assert(admission(0)==-EACCES && !platform.qualified);
    base=saved;base.generation++;
    assert(admission(0)==-EACCES && !platform.qualified);
    base=saved;
    assert(admission(1)==-EINVAL && !platform.qualified); /* malformed success */
    assert(!admission(fail ? -EIO : 0));
    assert(platform.qualified==!fail && platform.failed==!!fail);
    assert(admission(0)==-EINVAL); /* same-client replay never changes result */
    assert(!marker_ends && marker_live); /* no durable success before idle/close */
    if(fail) {
        assert(dispatch(CIUKI_DRM_PRESENT,NULL,0)==-EACCES);
        uint32_t payload[4]={0};
        assert(dispatch(CIUKI_DRM_CONTROL,payload,sizeof(payload))==-EACCES);
        assert(!dispatch(CIUKI_DRM_CLOSE,NULL,0)); /* failed client may close */
        assert(!platform.loaded && !port_live && !live_pages && !heap_live);
        assert(platform.failed && marker_live && !marker_ends);
        struct ciuki_drm_info info;
        struct ciuki_w32_render3d_args a=base;a.context=0;a.kind=CIUKI_DRM_OPEN;a.bytes=sizeof(info);
        assert(drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true)==-EACCES);
        assert(marker_begins==1 && nv2d_mesa_unload_ready()==-EBUSY); /* cannot reload away boot refusal */
    } else {
        assert(!dispatch(CIUKI_DRM_PRESENT,NULL,0));
        teardown();
        assert(marker_begins==marker_ends && !marker_live);
    }
}
static void cancelled_marker(void)
{
    assert(!drm_close_service(service) && !marker_live);
    unsigned before=accesses,begins=marker_begins,ends=marker_ends;
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a=base;a.context=0;a.kind=CIUKI_DRM_OPEN;a.bytes=sizeof(info);
    refuse=1;
    assert(drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true)==-EBUSY);
    assert(marker_begins==begins+1 && marker_ends==ends+1 && !marker_live && !platform.failed);
    assert(accesses==before && !platform.loaded && !service->drm);
    refuse=0;
    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true));
    base.context=a.context;
    assert(!admission(0));
    teardown();
}
static void unreported_admission(void)
{
    assert(!platform.qualified && !platform.failed && marker_live);
    assert(!dispatch(CIUKI_DRM_CLOSE,NULL,0));
    assert(platform.failed && marker_live && !marker_ends && !platform.loaded && !port_live);
    assert(!live_pages && !heap_live && !service->drm);
    assert(nv2d_mesa_fini()==-EBUSY); /* a new module instance cannot bypass the boot refusal */
}
static void marker_refusal(int previous)
{
    model_init();
    marker_previous=previous;marker_failure=previous ? 0 : 1;
    service=calloc(1,sizeof(*service));assert(service);
    struct render3d_host h={.alloc=host_alloc,.free=host_free,.now_us=host_now};
    assert(!render3d_nouveau_backend()->attach(service,&h,GEN));
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a=base;a.kind=CIUKI_DRM_QUERY;a.bytes=sizeof(info);a.context=0;
    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true));
    assert(!marker_begins && !accesses && !heap_claims); /* metadata has no attempt */
    a.kind=CIUKI_DRM_OPEN;
    assert(drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true)<0);
    assert(platform.failed && !accesses && !heap_claims && !platform.loaded && !port_live);
    marker_previous=marker_failure=0;
    assert(drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true)<0 && marker_begins==1);
    assert(!marker_ends && nv2d_mesa_unload_ready()==-EBUSY);
}
static void deferred_marker(bool failure)
{
    unsigned before=marker_ends;
    assert(!mode_change_stop() && !service->drm && !platform.loaded);
    assert(platform.pending_end && platform.attempt && marker_live && marker_ends==before);
    assert(!platform.failed && !live_pages && !heap_live);
    assert(nv2d_mesa_unload_ready()==-EBUSY); /* clean pending END is retired before K2's proof */
    if (failure) marker_failure=2;
    nv2d_mesa_maintain(); /* same entry as the outside-presenter desktop notification */
    if (failure) {
        assert(!platform.pending_end && platform.failed && platform.attempt && marker_live);
        assert(!platform.consumer && !port_live && nv2d_mesa_unload_ready()==-EBUSY);
        nv2d_mesa_module_release();assert(!cookie_releases && platform.cookie);
        assert(nv2d_mesa_fini()==-EBUSY);
        free(service);free(heap_model);return;
    }
    assert(!platform.pending_end && !platform.attempt && !marker_live && marker_ends==before+1);
    assert(!nv2d_mesa_fini());
    free(service);free(heap_model);
}
static void failed_marker_end(void)
{
    marker_failure=2;
    assert(drm_close_service(service)==-EIO);
    assert(platform.failed && platform.lost && platform.attempt && marker_live);
    assert(!platform.loaded && !port_live && !live_pages && !heap_live);
    assert(service->quarantined && !service->admission && nv2d_mesa_fini()==-EBUSY);
}

static void agp_platform(const char *mode) {
    setup(true);
    const struct linuxdrm_agp *a=io.agp;
    assert(a->ctx==&platform.agp && !platform.agp.acquired);
    assert(!io.agp_map(io.ctx,0x80003000,sizeof(agp_mapping)));
    assert(!a->acquire(a->ctx) && agp_acquires==1);
    assert(!io.agp_map(io.ctx,0x7fffffff,1));
    assert(!io.agp_map(io.ctx,0x80ffffff,2));
    assert(!io.agp_map(io.ctx,0x80003000,0));
    agp_map_refused=!strcmp(mode,"agp_map_refused");
    void *p=io.agp_map(io.ctx,0x80003000,sizeof(agp_mapping));
    if(agp_map_refused)assert(!p && !platform.agp_maps && !agp_maps);
    else {
        assert(p==agp_mapping && platform.agp_maps==1 && agp_maps==1);
        io.agp_unmap(io.ctx,p,sizeof(agp_mapping));
        assert(!platform.agp_maps && agp_unmaps==1);
    }
    if(!strcmp(mode,"agp_retained")) {
        platform.agp.error=-EIO;
        assert(io.agp_status(io.ctx)==-EIO && end(NULL,0)==-EIO);
        assert(platform.lost && heap_live && held_pins && live_pages && !restarts);
        assert(nv2d_mesa_unload_ready()==-EBUSY);
    } else {
        a->release(a->ctx);assert(agp_releases==1 && !platform.agp.acquired);
        teardown();
    }
}
static void rom_platform(bool lost) {
    setup(true);
    uint8_t *buffer=malloc(65536);assert(buffer);
    me=9;assert(!fbdev_render3d_enter(GEN));
    assert(io.rom_copy && io.rom_copy(io.ctx,buffer,65536)==-ENODEV);
    assert(!platform.lost && (pci_command&4u));
    if(lost) {
        rom_result=-EIO;rom_retained=1;
        assert(io.rom_copy(io.ctx,buffer,65536)==-EIO);
        assert(platform.lost && !platform.master && !(pci_command&4u));
        assert(io.rom_copy(io.ctx,buffer,65536)==-ENODEV);
        assert(nv2d_mesa_unload_ready()==-EBUSY);
    }
    fbdev_render3d_leave();free(buffer);
    if(!lost)teardown();
}
static int native_irq_model(void *ctx)
{
    assert(ctx==&native && holder==me && platform.binding);
    write_model(NULL,0x100,0);return 1;
}
static void native_platform(const char *scenario)
{
    model_init();
    fb.present=true;
    assert(!native_supported(&fb,0x101)); /* indexed mode remains with firmware */
    assert(!native_prepare(&fb,0x111) && !marker_begins && !accesses && !heap_live);
    engine_model.active=false;fb.present=false;
    native_transaction=true; /* revoked display transaction, outside presenter/VFS locks */
    if (!strcmp(scenario,"native_load")) fail_create=-ENOMEM;
    if (!strcmp(scenario,"native_nomode")) native_set_error=-ENOENT;
    int e=native_begin(0x111);
    if (fail_create) {
        assert(e==-ENOMEM && platform.native && heap_live && !native.nv);
        assert(native_end()==-ENODEV && !platform.native && !native_granted);
    } else if (native_set_error) {
        assert(e==-ENOENT && !native_end());
    } else {
        assert(!e && platform.native && native.nv && !engine_model.active && heap_live);
        struct display_lfb lfb;
        assert(!native_lfb(&lfb) && lfb.physical==0xe0200000u && lfb.pitch==1280 && lfb.bpp==16);
        assert(!native_write(0,"abc",3) && lfb.mapped[0]=='a' && lfb.mapped[1]=='b' && lfb.mapped[2]=='c');
        assert(native_write(lfb.bytes,"x",1)==-EINVAL);
        native_generation++;
        assert(!native_write(10,"x",1) && native.generation==native_generation);
        native_generation++;native_connection=2;
        assert(native_write(10,"y",1)==-ENODEV && lfb.mapped[10]=='x' && !platform.lost);
        native_connection=1;native_connector++;
        assert(native_write(10,"y",1)==-ENODEV && lfb.mapped[10]=='x');
        native_connector--;
        assert(!native_write(10,"y",1) && lfb.mapped[10]=='y');
        assert(!native_set(0x114) && native.scanout.width==800);
        assert(nv2d_mesa_unload_ready()==-EBUSY);
        if (!strcmp(scenario,"native_publish") || !strcmp(scenario,"native_reclaim") ||
            !strcmp(scenario,"native_irq") || !strncmp(scenario,"native_gl",9) || !strcmp(scenario,"native_render")) {
            struct fb_device published;
            assert(!native_publish(&published) && native.published && native_exported && native_cpu_external);
            assert(published.phys==0xe0200000u && published.pitch==1600 && published.bpp==16);
            assert(published.size>=800u*600u*2u && !(published.size&4095u));
            assert(native_write(0,"x",1)==-EBUSY && native_lfb(&lfb)==-EBUSY);
            struct nv_mesa_scanout private_view;
            assert(nv_mesa_kms_cpu(native.nv,1,&private_view)==-EBUSY && native_cpu_external);
            unsigned acquired=native_display_cpu_acquires;
            assert(!native_set(0x111) && !native.published && !native_exported && !native_cpu_external);
            assert(native_display_cpu_acquires==acquired+1 && !native.ddx_paused);
            assert(native.scanout.width==640 && !native_publish(&published));
            assert(native.published && native_exported && native_cpu_external && published.width==640);
            if (!strcmp(scenario,"native_reclaim")) native_reclaim_error=-EIO;
            if (!strcmp(scenario,"native_irq")) {
                native_transaction=false;
                fb=published;fb.present=true;fb.generation=GEN+1;engine_model.fb=fb;
                assert(nv2d_mesa_native_guard() && platform.owner.generation==GEN+1);
                assert(!platform.consumer);
                platform.irq_attached=true;platform.irq_service=native_irq_model;platform.irq_context=&native;
                unsigned before=accesses;
                platform.binding=true;assert(irq_service(NULL)==-EAGAIN && platform.binding && accesses==before);
                platform.binding=false;refuse=1;assert(irq_service(NULL)==-EAGAIN && accesses==before);
                refuse=0;assert(irq_service(NULL)==1 && !platform.binding && !unlocked && presenter_free());
                platform.irq_attached=false;platform.irq_service=NULL;platform.irq_context=NULL;
                native_transaction=true;fb.present=false;
            }
            if (!strncmp(scenario,"native_gl",9)) {
                native_transaction=false;
                fb=published;fb.present=true;fb.generation=GEN+1;
                engine_model.fb=fb;
                assert(!fbdev_render3d_enter(GEN+1));
                const struct accel_ops *ops=nv2d_mesa_native_accel(&fb);
                assert(ops && ops->cpu_ready(NULL) && ops->capabilities(NULL)==3);
                fbdev_render3d_leave();
                for (unsigned attempt=0; attempt<2; attempt++) {
                    service=calloc(1,sizeof(*service));assert(service);
                    struct render3d_host h={.alloc=host_alloc,.free=host_free,.now_us=host_now};
                    assert(!render3d_nouveau_backend()->attach(service,&h,GEN+1));
                    assert(native_end()==-EBUSY); /* never unmap underneath a GL consumer */
                    struct ciuki_w32_render3d_args a=base;
                    a.generation=GEN+1;a.format=16;a.context=0;a.kind=CIUKI_DRM_OPEN;
                    struct ciuki_drm_info info;a.bytes=sizeof(info);
                    refuse=!strcmp(scenario,"native_gl_refused") && !attempt;
                    if (refuse) {
                        assert(drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true)==-EBUSY);
                        assert(!drawable_acquires && !platform.failed && platform.attempt);
                        refuse=0;
                    }
                    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true));
                    base=a;assert(drawable_borrowed && native.nv && port_live==1 && !engine_model.lent);
                    assert(dispatch(CIUKI_DRM_PRESENT,NULL,0)==-EACCES && !platform.qualified);
                    assert(!admission(0) && platform.qualified);
                    assert(!dispatch(CIUKI_DRM_PRESENT,NULL,0));
                    if (!strcmp(scenario,"native_gl_stop") && attempt==1) {
                        assert(!fbdev_render3d_enter(GEN+1));
                        assert(!ops->stop(NULL) && !platform.consumer && !drawable_borrowed);
                        fbdev_render3d_leave();
                    } else {
                        assert(!drm_close_service(service) && !drawable_borrowed && platform.loaded);
                        assert(!render3d_close(service) && !platform.consumer);
                    }
                    free(service);service=NULL;
                    assert(marker_live && marker_begins==1 && !marker_ends && port_live==1 && heap_live);
                }
                assert(drawable_acquires==2 && drawable_returns==2 && !unlocked && !overlaps && !restarts);
                native_transaction=true;fb.present=false;
            }
            if (!strcmp(scenario,"native_render")) {
                /* fx-gpunv render minor: mesa_platform.c native_render_device gives a render client's file the
                 * published native device, inside the owner's presenter section, with no drawable, borrow, load,
                 * hand-over or provisional session; process exit reaps it, and the owner stop closes the render
                 * files with the service before the native display may end. */
                native_transaction=false;
                fb=published;fb.present=true;fb.generation=GEN+1;
                engine_model.fb=fb;
                assert(!fbdev_render3d_enter(GEN+1));
                const struct accel_ops *ops=nv2d_mesa_native_accel(&fb);
                assert(ops && ops->stop);
                fbdev_render3d_leave();
                service=calloc(1,sizeof(*service));assert(service);
                struct render3d_host h={.alloc=host_alloc,.free=host_free,.now_us=host_now};
                assert(!render3d_nouveau_backend()->attach(service,&h,GEN+1));
                assert(platform.owner.render_device);
                struct ciuki_w32_render3d_args r=base;
                r.generation=GEN+1;r.format=16;r.context=0;r.kind=CIUKI_DRM_OPEN;r.token=CIUKI_DRM_RENDER_TOKEN;
                struct ciuki_drm_info info;r.bytes=sizeof(info);
                unsigned begins=marker_begins;
                /* No published device: ENODEV, nothing opened or left reserved. */
                native.published=false;
                assert(drm_dispatch(service,11,&r,&info,sizeof(info),&fb,true)==-ENODEV);
                native.published=true;
                assert(!render_opens && !drm_render_count(service) && presenter_free());
                for (uint32_t pid=11; pid<=12; pid++) {
                    struct ciuki_w32_render3d_args o=r;
                    memset(&info,0xa5,sizeof(info));
                    assert(!drm_dispatch(service,pid,&o,&info,sizeof(info),&fb,true));
                    assert(o.context && !info.front && !info.back && !info.color_pitch && !info.flags);
                    if (pid==11) r.context=o.context;
                }
                assert(render_opens==2 && drm_render_count(service)==2 && presenter_free());
                assert(!drawable_borrowed && !drawable_acquires && marker_begins==begins && port_live==1 && !engine_model.lent);
                assert(native_end()==-EBUSY); /* never unmap underneath a render file */
                /* A request reaches the file in the presenter section; a present is the lease holder's. */
                struct ciuki_w32_render3d_args q=r;
                uint32_t record[4]={1,2,3,4};
                q.kind=CIUKI_DRM_CONTROL;q.format=0;q.resource=5;q.bytes=sizeof(record);
                assert(!drm_dispatch(service,11,&q,record,sizeof(record),&fb,true) && render_requests==1);
                q.kind=CIUKI_DRM_PRESENT;q.bytes=0;
                assert(drm_dispatch(service,11,&q,NULL,0,&fb,true)==-EACCES && render_requests==1);
                /* Process 12 exits: the reap closes only its file. */
                drm_reap(service,only_pid_11_alive);
                assert(render_closes==1 && drm_render_count(service)==1 && presenter_free());
                /* The owner stop (a DOS session, a mode change, the desktop stop) closes the last file with the
                 * service, then the native display may end. */
                assert(!fbdev_render3d_enter(GEN+1));
                assert(!ops->stop(NULL) && !platform.consumer && render_closes==2);
                fbdev_render3d_leave();
                free(service);service=NULL;
                assert(render_opens==render_closes && !drawable_acquires && marker_begins==begins);
                assert(!unlocked && !overlaps && !restarts);
                native_transaction=true;fb.present=false;
            }
        }
        if (!strcmp(scenario,"native_restore")) native_restore_error=-EIO;
        e=native_end();
        if (native_restore_error || native_reclaim_error) {
            assert(e==-EIO && platform.native && platform.lost && heap_live && held_pins && live_pages);
            assert(native.nv && port_live && native_granted && nv2d_mesa_unload_ready()==-EBUSY);
            assert(!platform.master && !(pci_command&4u));
        } else assert(!e);
    }
    if (!platform.lost) {
        assert(!platform.native && !native.nv && !native_granted && !heap_live && !live_pages && !held_pins);
        assert(!port_live && !platform.master && !unlocked && !overlaps && !restarts);
        assert(!native_cpu_external && !native_exported);
        native_complete(true);assert(!native.prepared);
        free(heap_model);
    }
    native_transaction=false;
    assert(native_reservations>=2); /* native begin/end use the IRQ/DRM reservation */
}
int main(int argc,char **argv) {
    assert(argc==2);
    if (!strncmp(argv[1],"native",6)) {
        native_platform(argv[1]);fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]);return 0;
    }
    if(!strncmp(argv[1],"rom",3)) {
        rom_platform(!strcmp(argv[1],"rom_lost"));fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]);return 0;
    }
    if(!strncmp(argv[1],"agp",3)) {
        agp_platform(argv[1]);fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]);return 0;
    }
    if(!strcmp(argv[1],"marker_store") || !strcmp(argv[1],"marker_previous")) {
        marker_refusal(!strcmp(argv[1],"marker_previous"));
        fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]);return 0;
    }
    if(!strcmp(argv[1],"probe_teardown") || !strcmp(argv[1],"probe_dma")) {
        probe_cleanup_fault(!strcmp(argv[1],"probe_dma"));
        fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]); return 0;
    }
    bool unreported=!strcmp(argv[1],"admission_missing");
    bool provisional=!strcmp(argv[1],"admission") || !strcmp(argv[1],"admission_fail") || unreported;
    setup(!provisional);
    if (!strcmp(argv[1], "bridge_identity")) {
        unsigned before = accesses, claims = heap_claims;
        pci_model.device = 0x00f1;
        struct nv_mesa_config config = {0};
        assert(!layout(&config));
        assert(config.pci_device == 0x00f1 && config.engine_device == 0x0110);
        assert(config.bar1_bytes == VRAM * 2 && !config.pci_bdf);
        assert(accesses == before && heap_claims == claims);
        pci_model.device = 0x0110;
        teardown();
        fprintf(stderr, "nv2d mesa lock bridge_identity: PASS (real requester/resolved GPU remain separate, no hardware mutation)\n");
        return 0;
    }
    if(unreported || !strcmp(argv[1],"marker_cancel")) {
        if(unreported) unreported_admission(); else cancelled_marker();
        fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]);return 0;
    }
    if(provisional || !strcmp(argv[1],"marker_deferred") || !strcmp(argv[1],"marker_deferred_fail") || !strcmp(argv[1],"marker_end")) {
        if(provisional) provisional_admission(!strcmp(argv[1],"admission_fail"));
        else if(!strcmp(argv[1],"marker_deferred") || !strcmp(argv[1],"marker_deferred_fail"))
            deferred_marker(!strcmp(argv[1],"marker_deferred_fail"));
        else failed_marker_end();
        fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]);return 0;
    }
    if(!strcmp(argv[1],"open_cleanup") || !strcmp(argv[1],"close_heap") || !strcmp(argv[1],"close_unpin")) {
        if(!strcmp(argv[1],"open_cleanup")) open_cleanup_fault();
        else close_cleanup_fault(!strcmp(argv[1],"close_heap"));
        fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]); return 0;
    }
    if(!strcmp(argv[1],"concurrent"))concurrent();
    else if(!strcmp(argv[1],"refused"))refused();
    else if(!strcmp(argv[1],"probe")) {
        assert(nv2d_mesa_probe(GEN)==-EBUSY && platform.owner.session_begin==session_begin);
        assert(!accesses && marker_begins==1 && !platform.probed);
    }
    else if(!strcmp(argv[1],"handoff"))handoff();
    else if(!strcmp(argv[1],"handoff_refused")) { handoff_refused(); fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]); return 0; }
    else if(!strcmp(argv[1],"handoff_lost")) { handoff_lost(); fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]); return 0; }
    else return 2;
    teardown();
    fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]);
    return 0;
}

int nv2d_mesa_native_pause(void) { return -EOPNOTSUPP; }
int nv_mesa_suspend(struct nv_mesa *nv) { (void)nv; return -EOPNOTSUPP; }
int nv_mesa_resume(struct nv_mesa *nv, struct nv_mesa_scanout *out) { (void)nv; (void)out; return -EOPNOTSUPP; }

int nv_mesa_attribute_next(struct nv_mesa *nv, uint32_t after, struct nv_mesa_attribute *out)
{ (void)nv; (void)after; (void)out; return -ENOENT; }
int nv_mesa_attribute_read(struct nv_mesa *nv, uint32_t id, char *out, uint32_t bytes)
{ (void)nv; (void)id; (void)out; (void)bytes; return -ENOENT; }

/* The original DDX/DRM/Mesa composition is exercised separately. This
 * fixture models the same callback lifetimes while checking presenter and
 * device serialization of the production platform against concurrent use. */
const struct xddx_drm_ops nv2d_vieux_drm_ops={0};
void *(kmalloc)(size_t bytes) { return malloc(bytes); }
void kfree(void *p) { free(p); }
int ksnprintf(char *buf,size_t bytes,const char *format,...)
{ va_list args;va_start(args,format);int n=vsnprintf(buf,bytes,format,args);va_end(args);return n; }
static struct nv_mesa_scanout ddx_front_model;
int nouveau_ddx_start(const struct xddx_pci *pci,const struct xddx_services *services,
    const struct xddx_layout *l,const struct xddx_mode *mode,struct xddx **out,struct nouveau_ddx_surface *front)
{
    (void)pci;assert(services->drm==&nv2d_vieux_drm_ops);
    int e=nv_mesa_kms_set(native.nv,0,mode->width,mode->height,l->bpp/8,&ddx_front_model);
    if(e)return e;
    *front=(struct nouveau_ddx_surface){.pixels=(void *)ddx_front_model.pixels[0],.offset=ddx_front_model.offset[0],
        .pitch=ddx_front_model.pitch,.width=mode->width,.height=mode->height,.bpp=l->bpp,.depth=l->depth,
        .bytes=ddx_front_model.bytes};
    *out=(struct xddx *)&ddx_front_model;return 0;
}
int nouveau_ddx_sync(struct xddx *p) { assert(p && !native.ddx_paused);return nv_mesa_idle(native.nv); }
int nouveau_ddx_destroy(struct xddx *p) { assert(p && !native.ddx_paused);return 0; }
const char *nouveau_ddx_fault(const struct xddx *p) { (void)p;return NULL; }
int nouveau_ddx_fill(struct xddx *p,int x,int y,int w,int h,uint32_t color)
{ (void)p;(void)x;(void)y;(void)w;(void)h;(void)color;abort(); }
int nouveau_ddx_copy(struct xddx *p,int x,int y,int dx,int dy,int w,int h)
{ (void)p;(void)x;(void)y;(void)dx;(void)dy;(void)w;(void)h;abort(); }
bool nouveau_ddx_cursor_capable(const struct xddx *p) { return p!=NULL; }
int nouveau_ddx_cursor_image(struct xddx *p,const uint8_t s[512],const uint8_t m[512],uint32_t bg,uint32_t fg)
{ (void)p;(void)s;(void)m;(void)bg;(void)fg;abort(); }
int nouveau_ddx_cursor_move(struct xddx *p,int x,int y) { (void)p;(void)x;(void)y;abort(); }
int nouveau_ddx_cursor_show(struct xddx *p,bool show) { (void)p;(void)show;abort(); }
int nv_mesa_display_scanout(struct nv_mesa *m,struct nv_mesa_scanout *out)
{ (void)m;*out=ddx_front_model;out->hotplug_generation=native_generation;out->pixels[0]=out->pixels[1]=NULL;return 0; }
int nv_mesa_display_cpu(struct nv_mesa *m,int acquire)
{
    (void)m;assert(native_cpu_external==!!acquire && !drawable_borrowed);
    if (acquire) native_display_cpu_acquires++;
    native_cpu_external=!acquire;return 0;
}
int nv2d_mesa_native_cpu_begin(const struct fb_device *f) { assert(f->present && native_exported);return 0; }
int nv2d_mesa_native_cpu_end(void) { return 0; }
