/* Production Cirrus DDX owner on the GD5446 model. SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/display_driver.h>
#include <ciuki/dos_video_modes.h>
#include "../../src/kernel/drivers/video/cirrus/ddx.h"
#include "../../src/kernel/fs/vfs.h"
#include "cirrus_ddx_model.h"
#include "folder_fixture.h"
#define CHECK(c) do{if(!(c)){fprintf(stderr,"FAIL %u [%s] %s\n",__LINE__,scenario,#c);exit(1);}}while(0)
static const char *scenario;
struct ciuki_boot_info g_boot;
const struct ciuki_boot_info *bootinfo_get(void) { return &g_boot; } /* core/main.c's accessor */
volatile uint64_t g_ticks;
static struct cir_model hw;
static struct fb_device fb;
static struct pci_func pci[3];
static unsigned functions=1;
#define NRES 16
static struct resource resources[NRES];
static struct fat_volume volume;
static struct vfs disk;
static size_t marker_durable,marker_pending;
static unsigned probes,aliases;
static bool fail_claim_tail,fail_map_regs,in_probe;
const struct dos_video_mode *dos_video_hardware_mode(uint16_t id)
{
    static const struct dos_video_mode extra[]={
        {0x180,800,600,1024,8,40000,0},{0x181,800,600,2048,16,40000,0},
        {0x182,640,480,1920,24,25175,0},{0x183,1024,768,3072,24,65000,0},
        {0x184,1280,1024,2048,8,108000,0},{0x185,1024,768,2560,16,65000,0}};
    for(unsigned i=0;i<sizeof(extra)/sizeof(extra[0]);i++)if(extra[i].number==id)return &extra[i];
    return NULL;
}
unsigned pci_count(void) { return functions; }
const struct pci_func *pci_get(unsigned i) { return i < functions ? &pci[i] : 0; }
const struct resource *registry_get(unsigned i) { return i < NRES ? &resources[i] : 0; }
bool registry_valid(int h, gen_t g) { return h >= 0 && h < NRES && resources[h].generation == g && resources[h].state == RS_ACTIVE; }
int registry_claim(enum res_type t, uint32_t s, uint32_t end, const char *owner, bool share)
{
    CHECK(!share && s < end && owner);
    if (fail_claim_tail && t == RES_MMIO && s == CIR_FB + fb.size) return -EBUSY;
    for (unsigned i = 0; i < NRES; i++)
        if (resources[i].owner && resources[i].state != RS_RELEASED && resources[i].type == t &&
            resources[i].start < end && resources[i].end > s) return -EBUSY;
    for (unsigned i = 1; i < NRES; i++) if (!resources[i].owner || resources[i].state == RS_RELEASED) {
        resources[i] = (struct resource){.type = t, .start = s, .end = end, .owner = owner, .state = RS_CLAIMED,
                                         .generation = resources[i].generation + 100 + i};
        return (int)i;
    }
    return -ENOSPC;
}
int registry_activate(int h, gen_t g)
{ CHECK(h > 0 && h < NRES && resources[h].generation == g && resources[h].state == RS_CLAIMED); resources[h].state = RS_ACTIVE; return 0; }
int registry_quiesce(int h, gen_t g, registry_idle_proof_fn proof)
{
    CHECK(h > 0 && h < NRES && resources[h].generation == g && resources[h].state == RS_ACTIVE);
    resources[h].state = RS_QUIESCING;
    if (proof(h, g)) return 0;
    resources[h].state = RS_QUARANTINED;
    return -EIO;
}
int registry_release(int h, gen_t g)
{
    CHECK(h > 0 && h < NRES && resources[h].generation == g &&
          (resources[h].state == RS_QUIESCING || resources[h].state == RS_CLAIMED));
    resources[h].state = RS_RELEASED;
    return 0;
}
int registry_quarantine(int h, gen_t g) { CHECK(h > 0 && h < NRES && resources[h].generation == g); resources[h].state = RS_QUARANTINED; return 0; }
static unsigned live_claims(void)
{
    unsigned n = 0;
    for (unsigned i = 1; i < NRES; i++) if (resources[i].owner && resources[i].state != RS_RELEASED) n++;
    return n;
}

static unsigned reserves,released;static uint32_t released_bytes;
void *vmm_reserve_mmio(uint32_t n)
{reserves++;if(n==CIR_VRAM)return hw.vram;if(n==0x1000 || n==0x4000)return hw.regs;if(n==0x10000)return hw.vga;return NULL;}
void vmm_release_mmio(void *w,uint32_t n)
{
    CHECK(!aliases);   /* every alias was revoked by the stop first */
    CHECK((w==hw.vram && n==CIR_VRAM) || (w==hw.regs && (n==0x1000 || n==0x4000)) || (w==hw.vga && n==0x10000));
    released++;released_bytes+=n;
}
void *vmm_replace_mmio(void *w,uint32_t cap,uint32_t phys,uint32_t bytes)
{
    CHECK(cap==bytes);
    if(phys==CIR_REG){if(fail_map_regs)return NULL;CHECK(w==hw.regs);}
    else CHECK(phys==0xa0000 && w==hw.vga);
    aliases++;return w;
}
void *vmm_replace_framebuffer(void *w,uint32_t cap,uint32_t phys,uint32_t bytes)
{CHECK(w==hw.vram && phys==CIR_FB && cap==CIR_VRAM && bytes==cap);aliases++;return w;}
void vmm_revoke_mmio(void *p,uint32_t bytes){(void)p;(void)bytes;CHECK(aliases);aliases--;}
bool vmm_cache_alias_ok(uint32_t p,uint32_t bytes,uint32_t flags){(void)p;(void)bytes;(void)flags;return true;}
const struct fb_device *fbdev_get(void){return &fb;}
bool fbdev_cpu_ready(void){return true;}
unsigned fbdev_native_capabilities(void){return 0;}
int fbdev_accel_probe(const struct fb_device *f,int (*fn)(void *),void *arg)
{CHECK(f==&fb && marker_durable && !in_probe);probes++;in_probe=true;int e=fn(arg);in_probe=false;return e;}
void framebuffer_write_drain(void){}
void klog(const char *fmt,...)
{
    CHECK(!in_probe);
    if(strstr(fmt,"pool_peak=")){
        va_list a;va_start(a,fmt);vfprintf(stderr,fmt,a);va_end(a);fputc('\n',stderr);
    }
}
int vfs_table_init(struct vfs *v,struct vfs_table *t,unsigned drive)
{CHECK(v==&disk && drive==2);memset(t,0,sizeof(*t));marker_pending=marker_durable;return 0;}
void vfs_table_destroy(struct vfs_table *t){(void)t;}
int vfs_stat(struct vfs_table *t,const char *path,struct fat_entry *e)
{(void)t;CHECK(!strcmp(path,fixture_settings("accel.cfg")));e->size=marker_durable;return 0;}
int vfs_open(struct vfs_table *t,const char *path,unsigned flags,enum vfs_share share,uint8_t attr)
{(void)t;CHECK(!strcmp(path,fixture_settings("accel.cfg")) && flags==(VFS_WRITE|VFS_CREATE) && share==VFS_DENY_ALL && !attr);return 7;}
int vfs_write(struct vfs_table *t,int fd,const void *p,size_t n,size_t *done)
{(void)t;CHECK(fd==7 && n==strlen("accel=attempt\ndriver=cirrus\n") && !memcmp(p,"accel=attempt\ndriver=cirrus\n",n));*done=n;marker_pending=n;return 0;}
int vfs_truncate(struct vfs_table *t,int fd,uint64_t bytes){(void)t;CHECK(fd==7 && !bytes);marker_pending=0;return 0;}
int vfs_commit(struct vfs_table *t,int fd){(void)t;CHECK(fd==7);marker_durable=marker_pending;return 0;}
int vfs_close(struct vfs_table *t,int fd){(void)t;CHECK(fd==7);return 0;}
uint8_t cirrus_host_in(uint16_t p){return cm_in(&hw,p);}
void cirrus_host_out(uint16_t p,uint8_t v){cm_out(&hw,p,v);}
uint32_t cirrus_host_read(uint32_t at,unsigned w){return cm_reg_read(&hw,at,w);}
void cirrus_host_write(uint32_t at,unsigned w,uint32_t v){cm_reg_write(&hw,at,w,v);}
uint64_t cirrus_host_now(void){return cm_now(&hw);}
void cirrus_host_delay(unsigned us){cm_delay(&hw,us);}
static void setup(unsigned bpp,unsigned width,unsigned height)
{
    unsigned device=!strcmp(scenario,"laguna_cursor_hang")?0xd6:0xb8;
    cm_init(&hw,device);(void)cm_services(&hw);(void)cm_pci(device,true);
    if(device==0xd6){
        memcpy(hw.regs+0xc0,&(uint16_t){0x1400},2);
        memcpy(hw.regs+0x3fc,&(uint32_t){0x10000000},4);
    }
    unsigned bytes=bpp/8;hw.sr[7]=(uint8_t)(bpp==8?1:bpp==16?7:5);
    unsigned pitch=width*bytes;hw.cr[0x13]=(uint8_t)(pitch/8);hw.cr[0x1b]=(uint8_t)(((pitch/8)>>4)&0x10);
    hw.cr[1]=(uint8_t)(width/8-1);hw.cr[0x12]=(uint8_t)(height-1);
    hw.cr[7]=(uint8_t)(((height-1)&0x100)>>7 | ((height-1)&0x200)>>3);
    fb=(struct fb_device){.present=true,.width=width,.height=height,.pitch=pitch,.size=pitch*height,.phys=CIR_FB,
        .mapped=hw.vram,.bpp=(uint8_t)bpp,.handle=0,.generation=42,
        .red_pos=bpp==16?11:16,.red_size=bpp==16?5:8,.green_pos=bpp==16?5:8,.green_size=bpp==16?6:8,
        .blue_size=bpp==16?5:8};
    resources[0]=(struct resource){.type=RES_MMIO,.start=fb.phys,.end=fb.phys+fb.size,.state=RS_ACTIVE,.generation=42,.owner="fbdev"};
    pci[0]=(struct pci_func){.vendor=0x1013,.device=(uint16_t)device,.dev=1,.class_code=3,.command=3,.bar={CIR_FB|8,CIR_REG}};
    g_boot.display.vram_bytes=CIR_VRAM;volume.mounted=true;disk.volumes[2]=&volume;
}
/* fx-kmod K1 (fx-xddxinteg round 4): cirrus is a manifest stub until CIRRUS.CKM (the DDX
 * driver, its port and module.c) is loaded. The loader is faked: the manifest carries
 * module.c's thirteen ids in matches[] order with the Laguna framebuffer BAR per device,
 * and a nominated stub is committed to the real provider as fbdev's marker worker does
 * after kmod_bind (kmod_display_test.c covers the worker itself). */
#include <ciuki/kmod.h>
static const struct { uint16_t device; uint8_t bar; } module_ids[]={
    {0x0038,0},{0x0040,0},{0x004c,0},{0x00a0,0},{0x00a4,0},{0x00a8,0},{0x00ac,0},
    {0x00b8,0},{0x00bc,0},{0x00d0,1},{0x00d4,1},{0x00d5,1},{0x00d6,0}};
#define MODULE_IDS (sizeof(module_ids)/sizeof(module_ids[0]))
static struct {
    struct kmod_manifest_header header;
    struct kmod_manifest_module module;
    struct kmod_manifest_provider provider;
    struct kmod_manifest_device devices[MODULE_IDS];
} cirrus_mf;
static struct kmod_manifest cirrus_view;
const struct kmod_manifest *kmod_manifest(void)
{
    if(!cirrus_view.header){
        cirrus_mf.header=(struct kmod_manifest_header){.magic=KMOD_MANIFEST_MAGIC,.version=KMOD_MANIFEST_VERSION,
            .module_count=1,.provider_count=1,.device_count=MODULE_IDS};
        strcpy(cirrus_mf.provider.id,"cirrus");strcpy(cirrus_mf.provider.name,"Cirrus Logic GD54xx (X.Org DDX)");
        strcpy(cirrus_mf.provider.attempt_files[0],"accel.cfg");cirrus_mf.provider.class_id=CKM_DISPLAY;
        for(unsigned i=0;i<MODULE_IDS;i++)
            cirrus_mf.devices[i]=(struct kmod_manifest_device){.kind=CKM_META_PCI,.vendor=0x1013,
                .device=module_ids[i].device,.class_code=3,.class_mask=255,.subvendor=CKM_ANY16,.subdevice=CKM_ANY16,
                .framebuffer_bar=module_ids[i].bar?CKM_FB_BAR(module_ids[i].bar):CKM_FB_BAR_PROVIDER};
        cirrus_view=(struct kmod_manifest){.header=&cirrus_mf.header,.modules=&cirrus_mf.module,
            .providers=&cirrus_mf.provider,.devices=cirrus_mf.devices};
    }
    return &cirrus_view;
}
bool kmod_enter(struct kmod_binding b){return b.generation==3;}
void kmod_leave(struct kmod_binding b){CHECK(b.generation==3);}
static const struct display_driver *bind_cirrus(const struct fb_device *f)
{
    const struct display_driver *d=display_driver_bind(f);
    if(d && display_driver_is_stub(d)){
        CHECK(!strcmp(d->id,"cirrus") && !d->probe && !d->start); /* nominated from declarative data alone */
        CHECK(!display_driver_commit(d,&cirrus_driver,(struct display_binding_ref){1,3}));
        d=display_driver_bind(f);
    }
    return d;
}
/* The manifest's records are the driver's: ids in matches[] order and the
 * framebuffer BAR its framebuffer_bar_for answers (upstream lg_driver.c:
 * the GD5465 keeps the frame buffer in BAR 0, the other Lagunas in BAR 1). */
static void declarations(void)
{
    CHECK(cirrus_driver.match_count==MODULE_IDS);
    for(unsigned i=0;i<MODULE_IDS;i++){
        const struct display_match *m=&cirrus_driver.matches[i];
        CHECK(m->vendor==0x1013 && m->device==module_ids[i].device && m->class_code==3 && m->class_mask==255);
        struct pci_func p={.vendor=0x1013,.device=module_ids[i].device,.class_code=3};
        CHECK(cirrus_driver.framebuffer_bar_for(&p)==module_ids[i].bar);
    }
    CHECK(!strcmp(cirrus_driver.id,"cirrus") && !strcmp(cirrus_driver.name,"Cirrus Logic GD54xx (X.Org DDX)") &&
          !cirrus_driver.framebuffer_bar && !strcmp(cirrus_driver.attempt_files[0],"accel.cfg") &&
          !cirrus_driver.attempt_3d_mask);
}
static const struct accel_ops *activate(void)
{
    CHECK(cirrus_driver.eligible(&fb));CHECK(bind_cirrus(&fb)==&cirrus_driver);
    CHECK(!cirrus_driver.attempt_begin(&disk));CHECK(marker_durable);
    return cirrus_driver.start(&fb,&disk);
}
int main(int argc,char **argv)
{
    CHECK(argc==2);scenario=argv[1];bool boot=!strcmp(scenario,"boot24") || !strcmp(scenario,"mode_cache");
    unsigned bpp=!strcmp(scenario,"activation24") || boot?24:16;
    setup(bpp,boot?1024:640,boot?768:480);
    if(!strcmp(scenario,"identity")){
        CHECK(cirrus_driver.probe(&pci[0]));struct pci_func p=pci[0];p.device=0xb0;CHECK(!cirrus_driver.probe(&p));
        p=pci[0];p.command=0;CHECK(!cirrus_driver.probe(&p));
        functions=2;pci[1]=pci[0];CHECK(!cirrus_driver.eligible(&fb));CHECK(!aliases);free(hw.vram);
    }else if(!strcmp(scenario,"stub_bar")){
        /* The stub nominates from the manifest alone, with the per-device
         * framebuffer BAR: a Laguna GD5464 decodes its frame in BAR 1. */
        declarations();
        pci[0]=(struct pci_func){.vendor=0x1013,.device=0xd4,.dev=1,.class_code=3,.command=3,.bar={CIR_REG,CIR_FB|8}};
        const struct display_driver *d=display_driver_bind(&fb);
        CHECK(d && display_driver_is_stub(d) && d->match_count==MODULE_IDS);
        pci[0].bar[0]=CIR_FB|8;pci[0].bar[1]=CIR_REG;   /* the frame in the wrong BAR: no stub owns it */
        CHECK(!display_driver_bind(&fb));
        pci[0].bar[0]=CIR_REG;pci[0].bar[1]=CIR_FB|8;
        CHECK(bind_cirrus(&fb)==&cirrus_driver && !display_driver_is_stub(&cirrus_driver));
        CHECK(!hw.reads && !hw.writes && !aliases && !live_claims());free(hw.vram);
    }else if(!strcmp(scenario,"module_exit")){
        /* CIRRUS.CKM's exit gives the three windows of this load back, once,
         * and only after the stop settled; the next load reserves again. */
        const struct accel_ops *ops=activate();CHECK(ops && reserves==3 && aliases==3);
        cirrus_module_exit();CHECK(!released);                 /* a live binding: nothing released */
        cirrus_driver.record();CHECK(!cirrus_driver.attempt_end(&disk));
        CHECK(!ops->stop(ops->ctx) && !aliases && !live_claims());
        cirrus_module_exit();CHECK(released==3 && released_bytes==CIR_VRAM+0x1000+0x10000);
        cirrus_module_exit();CHECK(released==3);               /* nothing left to give back */
        CHECK(!cirrus_driver.attempt_begin(&disk));ops=cirrus_driver.start(&fb,&disk);
        CHECK(ops && reserves==6 && aliases==3);
        CHECK(!cirrus_driver.attempt_end(&disk) && !ops->stop(ops->ctx) && !aliases && !live_claims());
        free(hw.vram);
    }else if(!strcmp(scenario,"previous_attempt")){
        marker_durable=3;CHECK(cirrus_driver.attempt_begin(&disk)<0);CHECK(!aliases);free(hw.vram);
    }else if(!strcmp(scenario,"claim_tail") || !strcmp(scenario,"map_regs") || !strcmp(scenario,"refused_frame")){
        fail_claim_tail=!strcmp(scenario,"claim_tail");fail_map_regs=!strcmp(scenario,"map_regs");
        if(!strcmp(scenario,"refused_frame"))hw.cr[0x13]++;
        CHECK(!activate());CHECK(!cirrus_driver.fallback());CHECK(!aliases && !live_claims());CHECK(marker_durable);free(hw.vram);
    }else if(!strcmp(scenario,"mode_provider") || !strcmp(scenario,"mode_cache")){
        const struct display_mode_provider *m=cirrus_driver.modes;
        CHECK(m && m->supported(&fb,0x111));CHECK(!m->prepare(&fb,0x111));
        resources[0].state=RS_QUIESCING;
        CHECK(!m->begin(0x111));struct display_lfb l;CHECK(!m->lfb(&l));CHECK(l.physical==CIR_FB && l.pitch==1280);
        uint8_t pixels[4]={1,2,3,4};CHECK(!m->write(0,pixels,sizeof(pixels)));CHECK(!memcmp(hw.vram,pixels,4));
        CHECK(!m->set_mode(0x101));
        if(boot){
            const uint16_t ids[]={0x180,0x181,0x182,0x183,0x111,0x101,0x180,0x184,0x185};
            for(unsigned i=0;i<sizeof(ids)/sizeof(ids[0]);i++)CHECK(!m->set_mode(ids[i]));
            cirrus_driver.record();
        }
        CHECK(!m->end());CHECK(!aliases && !live_claims());
        CHECK(hw.sr[7]==(boot?5:7) && hw.cr[0x13]==(boot?128:160));free(hw.vram);
    }else{
        const struct accel_ops *ops=activate();CHECK(ops && probes==1 && aliases==3);
        cirrus_driver.record();
        CHECK(!cirrus_driver.attempt_end(&disk) && !marker_durable);
        struct fb_rect r={4,5,7,8};CHECK(!ops->fill_rect(ops->ctx,&r,0x5367));
        if(!strcmp(scenario,"hang") || !strcmp(scenario,"laguna_cursor_hang")){
            hw.hang=true;
            if(!strcmp(scenario,"laguna_cursor_hang")){
                struct accel_cursor cursor={0};CHECK(ops->cursor_set(ops->ctx,&cursor)==-ETIMEDOUT);
            }else CHECK(ops->sync(ops->ctx)<0);
            CHECK(!ops->cpu_ready(ops->ctx));
            /* KM10.4 step 3: a failed stop is settled, never transient (-EBUSY,
             * -EAGAIN, -EINTR would promise a running, usable engine). */
            int stopped=ops->stop(ops->ctx);CHECK(stopped<0 && stopped!=-EBUSY && stopped!=-EAGAIN && stopped!=-EINTR);
            CHECK(cirrus_driver.fallback()==ops);CHECK(aliases==3 && live_claims()==5);
            /* The rejecting guard intentionally retains the faulted owner for
             * this boot. The lead reruns leak checking for healthy scenarios. */
            return 0;
        }
        CHECK(ops->capabilities(ops->ctx)&2);
        struct accel_cursor cursor={.foreground=0xffff};cursor.mask[0]=0xffffffffu;cursor.image[0]=0x80000000u;
        CHECK(!ops->cursor_set(ops->ctx,&cursor));CHECK(!ops->cursor_move(ops->ctx,20,30));CHECK(!ops->cursor_show(ops->ctx,true));
        CHECK(!ops->dpms(ops->ctx,3));CHECK(!ops->dpms(ops->ctx,0));
        CHECK(!ops->stop(ops->ctx));CHECK(!aliases && !live_claims());CHECK(hw.sr[7]==(bpp==24?5:7));free(hw.vram);
    }
    CHECK(!hw.bad);fprintf(stderr,"cirrus driver %s: PASS\n",scenario);return 0;
}
