/* SPDX-License-Identifier: GPL-2.0-only
 * Production native provider against the real display/fbdev transaction.
 * Hardware/allocator/adapter boundaries are models. The original v3.3
 * BO/TTM/render path and real adapter partition have separate fixtures. */
#include <assert.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#define CIUKI_CPU_H
static uint16_t command=2;
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) { (void)f; }
static void outl(uint16_t port,uint32_t v) { (void)port;(void)v; }
static uint32_t inl(uint16_t port) { return port==0xcfc ? 0x011010deu : 0; }
static void outb(uint16_t port,uint8_t v) { (void)port;(void)v; }
static uint16_t cpu_inw(uint16_t port) { (void)port;return command; }
static void cpu_outw(uint16_t port,uint16_t v) { (void)port;command=v; }
_Alignas(4096) static uint8_t ram[8u<<20];
#define P2V(p) (ram+((p)-0x100000u))
#define V2P(p) ((uint32_t)((uint8_t *)(p)-ram)+0x100000u)
#define task_create_kernel nvvieux_boot_create
#define task_start nvvieux_boot_start
#define task_reap nvvieux_boot_reap
#include "src/kernel/drivers/video/nv2d/mesa_platform.c"
static struct task boot_task;
static void (*boot_entry)(void *);
static void *boot_arg;
static unsigned boot_starts, boot_reaps;
static bool boot_oom;
struct task *nvvieux_boot_create(const char *name,void (*entry)(void *),void *arg,enum task_prio priority)
{
    assert(!strcmp(name,"nouveau-ddx") && entry && !arg && priority==P_IDLE);
    if (boot_oom) return NULL;
    assert(!boot_entry);
    boot_entry=entry;boot_arg=arg;boot_task.state=T_READY;
    return &boot_task;
}
void nvvieux_boot_start(struct task *task) { assert(task==&boot_task);boot_starts++; }
void nvvieux_boot_reap(struct task *task)
{ assert(task==&boot_task && task->state==T_ZOMBIE);boot_reaps++;boot_entry=NULL; }
void nvvieux_display_boot_oom(bool fail) { boot_oom=fail; }
unsigned nvvieux_display_boot_queued(void) { return boot_starts; }
unsigned nvvieux_display_boot_reaped(void) { return boot_reaps; }
void nvvieux_display_boot_run(void)
{
    assert(boot_entry && boot_task.state==T_READY);
    struct task *previous=g_current;g_current=&boot_task;boot_task.state=T_RUNNING;
    boot_entry(boot_arg);
    nv2d_mesa_maintain(); /* finished does not yet mean a reapable zombie */
    assert(boot_adoption.task==&boot_task);
    boot_task.state=T_ZOMBIE;g_current=previous;
    nv2d_mesa_maintain();
}
void *(kmalloc)(size_t bytes) { return malloc(bytes); }
void kfree(void *p) { free(p); }
int ksnprintf(char *buf,size_t bytes,const char *format,...)
{ va_list args;va_start(args,format);int n=vsnprintf(buf,bytes,format,args);va_end(args);return n; }

/* Existing kernel services, modelled cache-only; no firmware call. */
void power_source_snapshot(struct power_source_snapshot *out)
{ *out = (struct power_source_snapshot){.provider = POWER_SOURCE_ACPI, .active = true, .status = {.ac = 1}}; }
void backlight_snapshot(struct ciuki_backlight *out)
{ *out = (struct ciuki_backlight){.version = CIUKI_BACKLIGHT_VERSION, .size = sizeof(*out),
    .method = CIUKI_BACKLIGHT_ACPI, .levels = 8, .current = 3, .percent = 43, .sequence = 1}; }
uint32_t power_source_lid(void) { return 1; }

static struct nv2d model;
static struct fb_device saved;
static uint8_t *vram;
static uint32_t regs[NV2D_MMIO_BYTES/4];
static unsigned grant, pages, pins, instances, borrowed;
/* fx-gpunv render minor: the render files open on the native device (nv_mesa.h nv_mesa_render_*). */
unsigned nvvieux_render_files;
static bool drm_reserved;
static bool front_alias;
static struct nv_mesa_scanout ddx_frame;
uint32_t nvvieux_display_pixel(unsigned x,unsigned y)
{ uint32_t pixel=0;memcpy(&pixel,(const void *)(ddx_frame.pixels[0]+y*ddx_frame.pitch+x*ddx_frame.cpp),ddx_frame.cpp);return pixel; }
static int create_error, pm_refuse;
void nvvieux_display_pm_refuse(int e) { pm_refuse=e; }
uint16_t nvvieux_display_command(void);
uint16_t nvvieux_display_command(void) { return command; }   /* fx-gpunv review r1: the owner's PCI Command */
bool nvvieux_display_contained(void);
bool nvvieux_display_contained(void) { return platform.lost && !platform.master; }
/* The model's nv_mesa does not enable bus mastering at load (nouveau's
 * pci_set_master runs in the real port): the fault case turns it on through
 * the platform's own seam first, as a live device has it. */
void nvvieux_display_master_on(void);
void nvvieux_display_master_on(void) { assert(!bus_master(NULL,1) && platform.master && (command&4u)); }
static bool bios_restore_required;
void nvvieux_display_create_error(int e) { create_error=e; }
void nvvieux_display_bios_restore(bool needed) { bios_restore_required=needed; }
static uint32_t model_read(void *ctx,uint32_t reg) { (void)ctx;return regs[reg/4]; }
static void model_write(void *ctx,uint32_t reg,uint32_t v) { (void)ctx;regs[reg/4]=v; }
static uint8_t model_read8(void *ctx,uint32_t reg) { return model_read(ctx,reg&~3u); }
static void model_write8(void *ctx,uint32_t reg,uint8_t v) { model_write(ctx,reg&~3u,v); }
static uint64_t model_now(void *ctx) { (void)ctx;static uint64_t time;return ++time; }
static void model_delay(void *ctx,unsigned us) { (void)ctx;(void)us; }
static bool model_valid(void *ctx) { (void)ctx;return grant!=0; }

void nvvieux_display_setup(const struct fb_device *f,struct vfs *fs)
{
    saved=*f;
    vram=calloc(1,32u<<20);assert(vram);
    model=(struct nv2d){.device=0x0110,.cpu_safe=true,.io={.read=model_read,.write=model_write,
        .read8=model_read8,.write8=model_write8,.now=model_now,.delay=model_delay,.valid=model_valid}};
    nv2d_mesa_bind_vfs(fs);
}
void nvvieux_display_cleanup(void)
{
    nv2d_mesa_maintain();
    assert(!grant && !pages && !pins && !instances && !borrowed && !(command&4));
    assert(!nv2d_mesa_fini());free(vram);vram=NULL;
}
int nv2d_mesa_view(struct nv2d_mesa_view *v)
{
    if(grant || !fbdev_get()->present)return -ENODEV;
    *v=(struct nv2d_mesa_view){.engine=&model,.fb=*fbdev_get(),.bar0=0xfd000000,.bar1=0xe0000000,
        .bar1_bytes=32u<<20,.vram_bytes=32u<<20,.device=0x0110};return 0;
}
unsigned nv2d_architecture(uint16_t id) { (void)id;return 0x10; }
int nv2d_mesa_lend(int (*stop)(void *),void *ctx) { (void)stop;(void)ctx;return -EOPNOTSUPP; }
int nv2d_mesa_restart(void) { return -EOPNOTSUPP; }
void nv2d_mesa_unlend(void) { }
bool nv2d_mesa_native_ready(const struct fb_device *f)
{ if(grant || !f->present)return false;saved=*f;return true; }
int nv2d_mesa_native_begin(struct nv2d_mesa_view *out)
{
    const struct fb_device *f=fbdev_get();
    assert(drm_reserved && !grant && !f->present && fbdev_firmware_ready());
    const struct resource *r=registry_get(f->handle);
    assert(r && r->state==RS_QUIESCING && r->generation==saved.generation);
    assert(!registry_release(f->handle,f->generation));
    *out=(struct nv2d_mesa_view){.engine=&model,.fb=saved,.bar0=0xfd000000,.bar1=0xe0000000,
        .bar1_bytes=32u<<20,.vram_bytes=32u<<20,.device=0x0110};
    grant=1;return 0;
}
int nv2d_mesa_native_heap(uint32_t first,uint32_t bytes) { assert(grant==1 && first && bytes);grant=2;return 0; }
volatile uint8_t *nv2d_mesa_heap(uint32_t first,uint32_t bytes) { assert(grant==2 && first+bytes<=(32u<<20));return vram+first; }
int nv2d_mesa_heap_release(void) { assert(!instances || (drm_reserved && !native.published && !borrowed));return 0; }
int nv2d_mesa_native_publish(uint32_t first,uint32_t bytes) { assert(grant==2 && first && bytes);return 0; }
int nv2d_mesa_native_cpu_begin(const struct fb_device *f)
{ assert(grant==2 && f->present && f->phys==saved.phys+(4u<<20));front_alias=true;return 0; }
int nv2d_mesa_native_cpu_end(void) { front_alias=false;return 0; }
int nv2d_mesa_native_reclaim(void)
{
    const struct fb_device *f=fbdev_get();
    assert(!f->present && fbdev_firmware_ready() && registry_get(f->handle)->state==RS_QUIESCING);
    return registry_release(f->handle,f->generation);
}
int nv2d_mesa_native_pause(void) { assert(drm_reserved && grant==2 && instances==1);grant=1;return 0; }
int nv2d_mesa_native_end(void) { assert(drm_reserved && grant && !instances && !pages && !pins);grant=0;return 0; }
uint32_t pci_bar_bytes(const struct pci_func *f,unsigned bar) { (void)f;return bar==1?32u<<20:0; }
void *desktop_buffer_alloc(uint32_t n,enum mm_owner o) { (void)o;return calloc(1,n); }
void desktop_buffer_free(void *p,uint32_t n,enum mm_owner o) { (void)n;(void)o;free(p); }
uint32_t pmm_alloc_contig(uint32_t n) { assert(!pages && n==sizeof(ram)/PAGE_SIZE);pages=n;return 0x100000; }
void pmm_free(uint32_t phys) { (void)phys;assert(pages);pages--; }
void pmm_free_owned(uint32_t phys,enum mm_owner o) { (void)o;pmm_free(phys); }
int mm_pin(struct mm_pin *p) { p->ticket=++pins;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t gen) { assert(gen==p->generation && pins);p->ticket=0;pins--;return 0; }
void vmm_release_mmio(void *p,uint32_t bytes) { assert(bytes==(16u<<20));free(p); }
uint32_t vmm_kernel_pte(uint32_t address) { (void)address;abort(); }
int vmm_replace_frames(void *p,uint32_t bytes,const uint32_t *frames,uint32_t count,uint32_t cache)
{ (void)p;(void)bytes;(void)frames;(void)count;(void)cache;abort(); }
void *vmm_ioremap(uint32_t phys,uint32_t bytes,int requested,int *applied)
{ (void)phys;(void)bytes;(void)requested;(void)applied;abort(); }
void vmm_iounmap(void *p,uint32_t bytes) { (void)p;(void)bytes;abort(); }
int nv2d_rom_copy(const struct pci_func *p,void *out,uint32_t cap) { (void)p;(void)out;(void)cap;return -ENOENT; }
int nv2d_rom_unload_ready(void) { return 0; }
void *pci_bios_aperture_map(const struct pci_func *p,unsigned bar,uint32_t n) { (void)p;(void)bar;(void)n;return NULL; }
int pci_bios_aperture_unmap(const struct pci_func *p,void *v,uint32_t n) { (void)p;(void)v;(void)n;return -EINVAL; }
int pci_bios_aperture_status(const struct pci_func *p) { (void)p;return 0; }
int pci_bios_aperture_idle(void) { return 0; }
int linuxdrm_kernel_agp_bind(const struct pci_func *p,struct linuxdrm_kernel_agp_binding *b) { (void)p;(void)b;return -ENODEV; }
int linuxdrm_kernel_agp_unbind(struct linuxdrm_kernel_agp_binding *b) { (void)b;return 0; }
int linuxdrm_kernel_irq_personality_bind(const struct pci_func *p,const char *name,const struct linuxdrm_irq_personality *h)
{ (void)p;(void)name;(void)h;return -ENODEV; }
int linuxdrm_kernel_irq_personality_unbind(void *ctx) { (void)ctx;return 0; }
int linuxdrm_kernel_irq_personality_status(void *ctx) { (void)ctx;return 0; }
void fs_request_enter(struct fs_request_scope *s,const struct vfs_request *r) { (void)s;(void)r;assert(!fbdev_render3d_claimed()); }
void fs_request_leave(struct fs_request_scope *s) { (void)s; }
int w32_render3d_locked(int (*fn)(void *),void *arg)
{ if(drm_reserved)return fn(arg);drm_reserved=true;int e=fn(arg);drm_reserved=false;return e; }
int display_attempt_session(struct vfs *fs,const char *key,const struct pci_func *p,bool clear,bool *previous)
{ assert(fs && p && !strcmp(key,"3d-nvvieux"));if(!clear)*previous=false;return 0; }

/* Upstream seam model: all original device/BO/TTM semantics run separately
 * in test_nouveau_port.py --mesa, including native drawable reuse. */
struct nv_mesa { const struct nv_mesa_io *io; struct nv_mesa_config cfg; bool asleep, paused; };
const struct xddx_drm_ops nv2d_vieux_drm_ops={0}; /* transport exercised by the complete DDX fixture */
int nouveau_ddx_start(const struct xddx_pci *pci,const struct xddx_services *services,
    const struct xddx_layout *l,const struct xddx_mode *m,struct xddx **out,struct nouveau_ddx_surface *front)
{
    assert(instances && !borrowed && pci->device==0x0110 && services->drm==&nv2d_vieux_drm_ops);
    ddx_frame=(struct nv_mesa_scanout){.pixels={vram+(4u<<20)},.offset={4u<<20},.width=m->width,
        .height=m->height,.cpp=l->bpp/8,.pitch=m->width*(l->bpp/8),.bytes=m->width*m->height*(l->bpp/8),.connector_id=1};
    *front=(struct nouveau_ddx_surface){.pixels=(void *)ddx_frame.pixels[0],.offset=ddx_frame.offset[0],
        .width=m->width,.height=m->height,.bpp=l->bpp,.depth=l->depth,.pitch=ddx_frame.pitch,.bytes=ddx_frame.bytes};
    *out=(struct xddx *)&ddx_frame;return 0;
}
int nouveau_ddx_sync(struct xddx *p) { assert(p && !native.nv->paused && !native.nv->asleep);return 0; }
int nouveau_ddx_destroy(struct xddx *p) { assert(p && !borrowed && !front_alias && !native.nv->paused);return 0; }
const char *nouveau_ddx_fault(const struct xddx *p) { (void)p;return NULL; }
int nouveau_ddx_fill(struct xddx *p,int x,int y,int w,int h,uint32_t color)
{
    assert(!nouveau_ddx_sync(p) && front_alias);
    for(int row=0;row<h;row++)for(int col=0;col<w;col++)
        memcpy((void *)(ddx_frame.pixels[0]+(y+row)*ddx_frame.pitch+(x+col)*ddx_frame.cpp),&color,ddx_frame.cpp);
    return 0;
}
int nouveau_ddx_copy(struct xddx *p,int sx,int sy,int dx,int dy,int w,int h)
{
    assert(!nouveau_ddx_sync(p) && front_alias);
    for(int j=0;j<h;j++){int row=dy>sy?h-j-1:j;memmove((void *)(ddx_frame.pixels[0]+(dy+row)*ddx_frame.pitch+dx*ddx_frame.cpp),
        (const void *)(ddx_frame.pixels[0]+(sy+row)*ddx_frame.pitch+sx*ddx_frame.cpp),w*ddx_frame.cpp);}
    return 0;
}
bool nouveau_ddx_cursor_capable(const struct xddx *p) { return p!=NULL; }
int nouveau_ddx_cursor_image(struct xddx *p,const uint8_t source[512],const uint8_t mask[512],uint32_t bg,uint32_t fg)
{
    assert(!nouveau_ddx_sync(p) && front_alias && source[0]==1 && mask[0]==3);
    assert((bg==0x123456 && fg==0xabcdef) || (!bg && fg==0xffffff));
    struct fb_device packed={.red_size=5,.red_pos=11,.green_size=6,.green_pos=5,.blue_size=5};
    assert(nv2d_ddx_cursor_rgb(0xf800,&packed)==0xff0000 && nv2d_ddx_cursor_rgb(0x7e0,&packed)==0xff00);
    assert(nv2d_ddx_cursor_rgb(0x1f,&packed)==0xff && nv2d_ddx_cursor_rgb(0xffff,&packed)==0xffffff);
    packed.red_pos=10;packed.green_size=5;
    assert(nv2d_ddx_cursor_rgb(0x7c00,&packed)==0xff0000 && nv2d_ddx_cursor_rgb(0x3e0,&packed)==0xff00);
    for(unsigned y=0;y<64;y++)for(unsigned x=0;x<8;x++)if(y || x)assert(!source[y*8+x] && !mask[y*8+x]);
    return 0;
}
int nouveau_ddx_cursor_move(struct xddx *p,int x,int y) { assert(!nouveau_ddx_sync(p) && x==-1 && y==7);return 0; }
int nouveau_ddx_cursor_show(struct xddx *p,bool show) { assert(!nouveau_ddx_sync(p));(void)show;return 0; }
int nv_mesa_display_scanout(struct nv_mesa *nv,struct nv_mesa_scanout *out)
{ assert(nv && !nv->asleep);*out=ddx_frame;out->pixels[0]=NULL;return 0; }
int nv_mesa_display_cpu(struct nv_mesa *nv,int acquire)
{ assert(nv && !borrowed && !nv->asleep && nv->paused==!!acquire);nv->paused=!acquire;return 0; }
int nv_mesa_create(const struct nv_mesa_io *ops,const struct nv_mesa_config *c,struct nv_mesa **out)
{
    assert(!instances && !c->heap && ops->heap_acquire);
    struct nv_mesa_environment env;
    assert(ops->environment && !ops->environment(NULL, &env));
    assert(env.power_provider == POWER_SOURCE_ACPI && env.ac == 1 &&
        env.backlight_method == CIUKI_BACKLIGHT_ACPI && env.backlight_current == 3 && env.backlight_percent == 43 &&
        env.lid == 1);
    /* The LVDS _DDC copy comes from the real core/display.c cache (none published here). */
    uint8_t panel[128];
    assert(ops->acpi_panel_edid && ops->acpi_panel_edid(NULL, panel, sizeof(panel)) == -ENODEV);
    if(create_error)return create_error;
    volatile uint8_t *heap=NULL;assert(!ops->heap_acquire(NULL,c->heap_first,c->heap_bytes,&heap));
    *out=calloc(1,sizeof(**out));assert(*out);(*out)->io=ops;(*out)->cfg=*c;instances++;return 0;
}
int nv_mesa_destroy(struct nv_mesa *nv) { assert(instances==1 && !borrowed && !nvvieux_render_files);free(nv);instances--;return 0; }
int nv_mesa_unload_ready(void) { return instances ? -EBUSY : 0; }
void nv_mesa_get_stats(const struct nv_mesa *nv,struct nv_mesa_stats *s)
{ (void)nv;memset(s,0,sizeof(*s));s->kms_connectors=1;s->bios_restore_required=bios_restore_required; }
int nv_mesa_kms_set(struct nv_mesa *nv,uint32_t output,uint32_t w,uint32_t h,uint32_t cpp,struct nv_mesa_scanout *out)
{
    (void)nv;assert(!output && !borrowed);
    *out=(struct nv_mesa_scanout){.pixels={vram+(4u<<20),vram+(8u<<20)},.offset={4u<<20,8u<<20},
        .width=w,.height=h,.cpp=cpp,.pitch=w*cpp,.bytes=w*cpp*h,.connector_id=1};return 0;
}
int nv_mesa_kms_cpu(struct nv_mesa *nv,int acquire,struct nv_mesa_scanout *out)
{ (void)nv;assert(!borrowed);*out=native.scanout;if(!acquire)out->pixels[0]=out->pixels[1]=NULL;return 0; }
int nv_mesa_kms_restore(struct nv_mesa *nv) { (void)nv;assert(!borrowed);return 0; }
int nv_mesa_kms_output(struct nv_mesa *nv,uint32_t index,struct linuxdrm_kms_output *o,struct linuxdrm_kms_mode *m,uint32_t n)
{ (void)nv;(void)index;(void)o;(void)m;(void)n;return -ENOENT; }
int nv_mesa_idle(struct nv_mesa *nv) { assert(nv && instances);return 0; }
int nv_mesa_poll(struct nv_mesa *nv) { assert(nv && instances);return 0; }
int nv_mesa_swap(struct nv_mesa *nv) { (void)nv;return 0; }
/* fx-gpunv A9: this model's device has no vblank interrupt line (Linux v3.3
 * drm_wait_vblank: !dev->irq_enabled -> -EINVAL); no client here waits. */
int nv_mesa_wait_vblank(struct nv_mesa *nv,struct nv_mesa_vblank *v,int poll)
{ (void)nv;(void)v;(void)poll;return -EINVAL; }
int nv_mesa_present(struct nv_mesa *nv) { assert(nv && borrowed);return 0; }
/* fx-gpuhist rounds 24 and 26: mesa_owner.c's window present and its 16-bit CPU conversion; this NV04-NV2x
 * display test never presents a window, so both only check that a drawable is borrowed. */
int nv_mesa_present_window(struct nv_mesa *nv,uint32_t back,const uint32_t (*rect)[6],unsigned count)
{ (void)back;(void)rect;(void)count;assert(nv && borrowed);return 0; }
int nv_mesa_present_cpu(struct nv_mesa *nv,uint32_t back,const uint32_t (*rect)[6],unsigned count,nv_mesa_cpu_copy copy,void *ctx)
{ (void)back;(void)rect;(void)count;(void)copy;(void)ctx;assert(nv && borrowed);return 0; }
int nv_mesa_drawable_acquire(struct nv_mesa *nv,struct nv_mesa_config *c)
{ assert(nv && !borrowed);borrowed=1;c->scanout_pitch=native.scanout.pitch;return 0; }
int nv_mesa_drawable_release(struct nv_mesa *nv) { assert(nv && borrowed);borrowed=0;return 0; }
int nv_mesa_wire(struct nv_mesa *nv,uint32_t cmd,void *data,uint32_t bytes)
{ (void)cmd;(void)data;(void)bytes;assert(nv && borrowed);return 0; }
int nv_mesa_control_ref(struct nv_mesa *nv,uint32_t cmd,void *arg,uint32_t bytes,uint32_t address,
    uint32_t n,const struct nv_mesa_user *user)
{ (void)address;(void)n;(void)user;return nv_mesa_wire(nv,cmd,arg,bytes); }
uint32_t nv_mesa_reply_bytes(uint32_t cmd,const void *data,uint32_t bytes)
{ (void)cmd;(void)data;(void)bytes;return 0; }
/* fx-gpunv render minor: a render file opens on the published native device beside a borrowed client, never
 * while the display is paused or asleep (the production port answers -EBUSY there), and the owner stop closes it
 * before the port may be suspended or destroyed (asserted in nv_mesa_suspend and nv_mesa_destroy). */
struct nv_mesa_render { struct nv_mesa *nv; };
int nv_mesa_render_open(struct nv_mesa *nv,struct nv_mesa_render **out)
{
    assert(nv && instances==1 && native.published && nv==native.nv);
    if (nv->asleep || nv->paused) return -EBUSY;
    struct nv_mesa_render *r=calloc(1,sizeof(*r));if(!r)return -ENOMEM;
    r->nv=nv;nvvieux_render_files++;*out=r;return 0;
}
int nv_mesa_render_close(struct nv_mesa_render *r)
{ assert(r && r->nv==native.nv && nvvieux_render_files);nvvieux_render_files--;free(r);return 0; }
int nv_mesa_render_wire(struct nv_mesa_render *r,uint32_t cmd,void *data,uint32_t bytes)
{ (void)cmd;(void)data;(void)bytes;assert(r && r->nv==native.nv && instances);return 0; }
int nv_mesa_render_control_ref(struct nv_mesa_render *r,uint32_t cmd,void *arg,uint32_t bytes,uint32_t address,
    uint32_t n,const struct nv_mesa_user *user)
{ (void)address;(void)n;(void)user;return nv_mesa_render_wire(r,cmd,arg,bytes); }

int nv_mesa_suspend(struct nv_mesa *nv)
{
    assert(drm_reserved && instances==1 && !borrowed && !nvvieux_render_files && !nv->asleep && nv->paused && !front_alias);
    if (pm_refuse) return pm_refuse;
    assert(!nv->io->bus_master(NULL,0));
    assert(!nv->io->heap_release(NULL)); nv->asleep=true; return 0;
}
int nv_mesa_resume(struct nv_mesa *nv, struct nv_mesa_scanout *out)
{
    assert(drm_reserved && instances==1 && nv->asleep && grant==1);
    volatile uint8_t *heap=NULL;
    assert(!nv->io->heap_acquire(NULL,nv->cfg.heap_first,nv->cfg.heap_bytes,&heap) && heap);
    assert(!nv->io->bus_master(NULL,1));nv->asleep=false;*out=native.scanout;return 0;
}

int nv_mesa_attribute_next(struct nv_mesa *nv, uint32_t after, struct nv_mesa_attribute *out)
{ (void)nv; (void)after; (void)out; return -ENOENT; }
int nv_mesa_attribute_read(struct nv_mesa *nv, uint32_t id, char *out, uint32_t bytes)
{ (void)nv; (void)id; (void)out; (void)bytes; return -ENOENT; }
