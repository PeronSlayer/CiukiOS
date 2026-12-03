/* INTEL.CKM i740 DDX owner (fx-kmod integration), replacing driver.c.
 * Platform glue only; SPDX-License-Identifier: GPL-2.0-only */
#include "ddx.h"
#include "../native.h"
#include "../render3d.h"
#include <ciuki/display.h>
#include <ciuki/dos_video_modes.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/swdib.h>
#include <ciuki/kpages.h>
extern const struct display_driver i740_driver;
struct i740_owner {
    struct video_native native;
    struct i740_ddx ddx;
    struct pci_func adapter;
    struct fb_device borrowed;
    uint16_t mode;
    unsigned strikes;
    uint32_t resident_first,resident_end;
    bool prepared, provider, published, restore_failed;
};
static struct i740_owner *owner;
static void setup_ops(struct i740_owner *);
static const struct video_native initial={.id="i740",.name="Intel i740",.marker="accel-i740.cfg",
    .reason="pending",.cpu_safe=true};
static const struct render3d_family render_family={.status=R3D_NOT_IMPLEMENTED,.potential_units=1,.potential_texture_size=1024};
static struct i740_owner *bind(void)
{
    if(!owner) {
        owner=kpages_alloc(sizeof(*owner));
        if(owner) {owner->native=initial;i740_ddx_init(&owner->ddx);setup_ops(owner);}
    }
    return owner;
}
static bool probe(const struct pci_func *p)
{
    return p && (p->vendor==0x8086 || p->vendor==0x003d) && (p->device==0x7800 || p->device==0x00d1) &&
        p->class_code==3 && !p->subclass && !(p->header_type&0x7f) && (p->command&3)==3 &&
        !(p->bar[0]&7) && !(p->bar[1]&7) && (p->bar[0]&~15u) && (p->bar[1]&~15u);
}
static unsigned caps(void *ctx)
{struct video_native *s=ctx;return s->ready && !s->quarantined && owner?i740_port_capabilities(owner->ddx.port):0;}
static int fault(struct video_native *s,const char *why,int error)
{
    s->quarantined=true;s->ready=false;s->cpu_safe=false;s->pending_record=true;
    s->reason=owner && owner->ddx.port && i740_port_fault(owner->ddx.port)?i740_port_fault(owner->ddx.port):why;
    return error;
}
static int result(struct video_native *s,int e)
{
    if(!e) {s->operations++;s->cpu_safe=true;return 0;}
    if(e==-EOPNOTSUPP || e==-EINVAL)return -EOPNOTSUPP;
    return fault(s,"ddx_fault",e);
}
static void drain(void *ctx) {(void)ctx;__asm__ volatile("" ::: "memory");}
static uint64_t now(void *ctx)
{(void)ctx;return owner->ddx.platform.services.now_us(&owner->ddx.platform);}
static int sync_engine(void *ctx)
{
    struct video_native *s=ctx;
    if(!s->touched)return s->cpu_safe?0:-EIO;
    s->waits++;
    if(!owner->ddx.port || !i740_platform_live(&owner->ddx.platform))return fault(s,"lease_stale",-EIO);
    /* Quarantine cannot grant software access. A new idle/hide proof can;
     * it never re-enables drawing or retries an outstanding primitive. */
    if(s->quarantined)i740_port_fault_clear(owner->ddx.port);
    int e=i740_port_idle(owner->ddx.port);
    if(!e && s->quarantined && s->cursor_available)e=i740_port_cursor_show(owner->ddx.port,false);
    if(e)return fault(s,"idle_unproved",e);
    s->cpu_safe=true;return 0;
}
static uint32_t offscreen(void *ctx,uint32_t *first)
{
    struct video_native *s=ctx;if(first)*first=0;
    if(!s->ready || s->quarantined || !i740_platform_live(&owner->ddx.platform))return 0;
    unsigned begin=0,end=0;
    if(i740_port_resident_band(owner->ddx.port,&begin,&end))return 0;
    owner->resident_first=begin;owner->resident_end=end;
    if(first)*first=begin;return end;
}
static bool resident_rect(const struct video_native *s,const struct fb_rect *r)
{
    return r && r->x>=0 && r->y>=0 && r->width>0 && r->height>0 &&
        (uint64_t)(uint32_t)r->x+(uint32_t)r->width<=s->fb.width &&
        ((uint64_t)(uint32_t)r->y+(uint32_t)r->height<=s->fb.height ||
         (owner->resident_end && (uint32_t)r->y>=owner->resident_first &&
          (uint64_t)(uint32_t)r->y+(uint32_t)r->height<=owner->resident_end));
}
static int wait_vblank(void *ctx)
{struct video_native *s=ctx;return s->ready && !s->quarantined?i740_port_wait_vblank(owner->ddx.port):-EOPNOTSUPP;}
static void panic_home(void *ctx)
{(void)ctx;if(owner)i740_port_home(owner->ddx.port);}
static int flip(void *ctx,uint32_t row,bool wait)
{
    struct video_native *s=ctx;
    if(!s->ready || s->quarantined)return -EIO;
    if(row && (!owner->resident_end || row<owner->resident_first ||
        (uint64_t)row+s->fb.height>owner->resident_end || ((uint64_t)row*s->fb.pitch&7u)))return -EINVAL;
    int e=i740_port_adjust_frame(owner->ddx.port,row);
    return !e && wait?wait_vblank(ctx):e;
}
static int resident_release(void *ctx)
{
    if(!owner->resident_end)return 0;
    int e=sync_engine(ctx);
    if(!e)e=i740_port_adjust_frame(owner->ddx.port,0);
    if(!e)e=wait_vblank(ctx);
    if(!e)e=i740_port_resident_rows(owner->ddx.port,0);
    if(!e)owner->resident_first=owner->resident_end=0;
    return e;
}
static int write_rect(void *ctx,const struct fb_rect *dst,const struct fb_rect *clip,const void *rows,uint32_t stride)
{
    struct video_native *s=ctx;
    if(!s->ready || s->quarantined)return -EIO;
    if(!rows || !resident_rect(s,dst) || !resident_rect(s,clip) || clip->x<dst->x || clip->y<dst->y ||
        (uint64_t)(uint32_t)clip->x+(uint32_t)clip->width>(uint32_t)dst->x+(uint32_t)dst->width ||
        (uint64_t)(uint32_t)clip->y+(uint32_t)clip->height>(uint32_t)dst->y+(uint32_t)dst->height ||
        stride<(uint64_t)(uint32_t)dst->width*(s->fb.bpp/8))return -EOPNOTSUPP;
    int e=sync_engine(ctx);if(e)return e;
    volatile uint8_t *frame=owner->ddx.platform.frame;
    if(!frame)return -EIO;
    for(int32_t y=0;y<clip->height;y++)
        memcpy((void *)(frame+(size_t)(clip->y+y)*s->fb.pitch+(size_t)clip->x*(s->fb.bpp/8)),
            (const uint8_t *)rows+(size_t)(clip->y-dst->y+y)*stride+(size_t)(clip->x-dst->x)*(s->fb.bpp/8),
            (size_t)clip->width*(s->fb.bpp/8));
    framebuffer_write_drain();return 0;
}
static int fill(void *ctx,const struct fb_rect *r,uint32_t c)
{struct video_native *s=ctx;return s->ready && !s->quarantined?resident_rect(s,r)?result(s,i740_port_fill(owner->ddx.port,r->x,r->y,r->width,r->height,c)):-EOPNOTSUPP:-EIO;}
static int copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{
    struct video_native *s=ctx;struct fb_rect dst={x,y,r?r->width:0,r?r->height:0};
    return s->ready && !s->quarantined?resident_rect(s,r) && resident_rect(s,&dst)?
        result(s,i740_port_copy(owner->ddx.port,r->x,r->y,x,y,r->width,r->height)):-EOPNOTSUPP:-EIO;
}
static int pattern(void *ctx,const struct fb_rect *r,const uint8_t b[8],uint32_t fg,uint32_t bg)
{struct video_native *s=ctx;return s->ready && !s->quarantined?result(s,i740_ddx_pattern(&owner->ddx,r,b,fg,bg)):-EIO;}
static int cursor_set(void *ctx,const struct accel_cursor *c)
{struct video_native *s=ctx;return s->ready && !s->quarantined?result(s,i740_ddx_cursor_set(&owner->ddx,c)):-EIO;}
static int cursor_move(void *ctx,int32_t x,int32_t y)
{struct video_native *s=ctx;return s->ready && !s->quarantined?result(s,i740_ddx_cursor_move(&owner->ddx,x,y)):-EIO;}
static int cursor_show(void *ctx,bool show)
{struct video_native *s=ctx;return s->ready && !s->quarantined?result(s,i740_ddx_cursor_show(&owner->ddx,show)):-EIO;}
static int dpms(void *ctx,int mode)
{struct video_native *s=ctx;return s->ready && !s->quarantined?result(s,i740_ddx_dpms(&owner->ddx,mode)):-EIO;}
static int stop(void *ctx)
{
    struct video_native *s=ctx;
    int e=resident_release(ctx);if(e)return e;
    e=owner->published?i740_ddx_suspend(&owner->ddx):i740_ddx_stop(&owner->ddx);
    if(e)return fault(s,"stop_unproved",e);
    s->ready=s->touched=s->shape=false;s->cpu_safe=true;s->pending_record=true;
    if(!s->quarantined) {s->attempted=s->armed=false;s->reason="stopped";}
    return 0;
}
static int idle_native(struct video_native *s)
{
    (void)s;
    return owner->ddx.port && i740_platform_live(&owner->ddx.platform)?i740_port_idle(owner->ddx.port):-EIO;
}
static int hide_native(struct video_native *s)
{
    if(!s->cursor_available)return 0;
    return owner->ddx.port?i740_port_cursor_show(owner->ddx.port,false):-EIO;
}
static bool eligible(const struct fb_device *f)
{
    struct i740_owner *o=bind();const char *why;
    if(!o)return false;
    if(display_accel_disabled(&why)) {o->native.reason=why;return false;}
    struct xddx_layout l;struct xddx_mode m;const struct pci_func *p=display_driver_owner();
    return !o->native.attempted && !o->native.quarantined && (!o->provider || o->published) && probe(p) && f && f->mapped &&
        i740_ddx_describe(p->device,f,bootinfo_get()->display.vram_bytes,&l,&m);
}
static void setup_ops(struct i740_owner *o)
{
    struct video_native *s=&o->native;
    s->io=(struct video_io){.now=now,.drain=drain};
    s->idle=idle_native;s->hide=hide_native;
    s->ops=(struct accel_ops){.ctx=s,.sync=sync_engine,.fill_rect=fill,.copy_rect=copy,.pattern_rect=pattern,
        .cursor_set=cursor_set,.cursor_move=cursor_move,.cursor_show=cursor_show,.stop=stop,
        .capabilities=caps,.cpu_ready=video_cpu_ready,.set_pause=video_pause,.dpms=dpms,
        .offscreen=offscreen,.write_rect=write_rect,.flip=flip,.wait_vblank=wait_vblank,
        .panic_home=panic_home,.resident_release=resident_release};
}
static const struct accel_ops *start(const struct fb_device *f,struct vfs *vfs)
{
    (void)vfs;struct i740_owner *o=bind();if(!o)return NULL;
    struct video_native *s=&o->native;const struct pci_func *p=display_driver_owner(),*proved=NULL;const char *why;
    const struct display_driver *table[]={&i740_driver};
    if(display_accel_disabled(&why) || !s->armed || s->quarantined || (o->provider && !o->published) || f!=fbdev_get() || !f || !f->mapped ||
        !probe(p) || display_driver_select(f,table,1,&proved)!=&i740_driver || proved!=p)return NULL;
    s->fb=*f;s->reason="transport_refused";s->pending_record=true;
    int e=o->published?i740_ddx_reacquire(&o->ddx,p,f,false):i740_ddx_start(&o->ddx,p,f,bootinfo_get()->display.vram_bytes,false);
    if(e) {
        s->touched=o->ddx.port!=NULL || o->ddx.platform.acquired;
        s->reason=o->ddx.reason;
        if(s->touched || o->ddx.quarantined)(void)fault(s,"start_unproved",e);
        return NULL;
    }
    s->touched=s->ready=s->cpu_safe=true;s->cursor_available=(caps(s)&2)!=0;
    if(!(caps(s)&1) || fbdev_accel_probe(f,video_probe_pixels,s)) {
        if(!s->quarantined)(void)stop(s);
        return NULL;
    }
    return &s->ops;
}
static const struct accel_ops *fallback(void)
{if(!owner || !owner->native.touched)return NULL;(void)sync_engine(&owner->native);return &owner->native.ops;}
static int begin(struct vfs *v) {struct i740_owner *o=bind();return o?video_marker_begin(&o->native,v):-ENOMEM;}
static int end(struct vfs *v) {return owner?video_marker_end(&owner->native,v):-EIO;}
static int failed(struct vfs *v) {return owner?video_marker_failed(&owner->native,v):0;}
static void record(void) {if(owner)video_record(&owner->native);}
static void quarantine(const char *why) {if(owner)(void)fault(&owner->native,why,-EIO);}
static bool summary(bool *r,bool *used,const char **why)
{if(owner)return video_summary(&owner->native,r,used,why);*r=*used=false;*why="pending";return true;}
static void snapshot(struct ciuki_accel_info *out)
{if(owner) {video_snapshot(&owner->native,out);out->capabilities=caps(&owner->native);}else memset(out,0,sizeof(*out));}
static const struct pci_func *single_adapter(void)
{
    const struct pci_func *p=NULL;unsigned count=0;
    for(unsigned i=0;i<pci_count();i++) {const struct pci_func *at=pci_get(i);if(at && at->class_code==3) {p=at;count++;}}
    return count==1 && probe(p)?p:NULL;
}
static bool supported(const struct fb_device *f,uint16_t mode)
{
    const char *why;
    if(display_accel_disabled(&why))return false;
    const struct pci_func *p=single_adapter();const struct dos_video_mode *m=dos_video_mode(mode);
    struct xddx_layout l;struct xddx_mode want;
    return p && m && dos_video_native_legacy(mode) && f && f->present && f->phys==(p->bar[0]&~15u) &&
        f->size>=DOS_VBE_LEGACY_BYTES && (!owner || (!owner->native.quarantined && owner->strikes<3 &&
            (!owner->native.attempted || owner->native.ready))) &&
        !i740_port_mode_valid(p->device,&(struct xddx_layout){m->bpp,m->bpp,m->pitch/(m->bpp/8)},
            &(struct xddx_mode){m->width,m->height,0},bootinfo_get()->display.vram_bytes/1024) &&
        i740_ddx_describe(p->device,f,bootinfo_get()->display.vram_bytes,&l,&want);
}
static int prepare(const struct fb_device *f,uint16_t mode)
{
    if(!supported(f,mode))return -EOPNOTSUPP;
    struct i740_owner *o=bind();if(!o)return -ENOMEM;
    if(o->provider)return -EBUSY;
    o->adapter=*single_adapter();o->borrowed=*f;o->prepared=true;return 0;
}
static bool frame_leased(void)
{
    if(!owner || !owner->prepared)return false;
    const struct resource *r=registry_get((unsigned)owner->borrowed.handle);
    return r && r->generation==owner->borrowed.generation && r->state==RS_QUIESCING && r->type==RES_MMIO &&
        r->start==owner->borrowed.phys && r->end-r->start>=DOS_VBE_LEGACY_BYTES;
}
static struct fb_device app_frame(const struct dos_video_mode *m)
{
    struct fb_device f=owner->borrowed;
    f.width=m->width;f.height=m->height;f.pitch=m->pitch;f.bpp=m->bpp;f.size=m->pitch*m->height;
    f.red_size=m->bpp==16?5:0;f.red_pos=m->bpp==16?11:0;
    f.green_size=m->bpp==16?6:0;f.green_pos=m->bpp==16?5:0;f.blue_size=m->bpp==16?5:0;f.blue_pos=0;
    return f;
}
static int provider_begin(uint16_t mode)
{
    const char *why;
    if(display_accel_disabled(&why))return -EOPNOTSUPP;
    if(!frame_leased() || owner->provider || owner->ddx.port)return -EIO;
    const struct dos_video_mode *m=dos_video_mode(mode);
    if(!m || !dos_video_native_legacy(mode))return -EOPNOTSUPP;
    int e=display_fullscreen_checkpoint("native-claim",0);if(e)return e;
    struct fb_device f=app_frame(m);owner->provider=true;owner->mode=0;
    e=i740_ddx_start(&owner->ddx,&owner->adapter,&f,bootinfo_get()->display.vram_bytes,true);
    if(e) {owner->strikes++;return e;}
    owner->mode=mode;return 0;
}
static int provider_set_mode(uint16_t mode)
{
    const char *why;
    if(display_accel_disabled(&why))return -EOPNOTSUPP;
    if(!frame_leased() || !owner->provider || owner->published || !owner->mode)return -EIO;
    const struct dos_video_mode *m=dos_video_mode(mode);
    if(!m || !dos_video_native_legacy(mode))return -EOPNOTSUPP;
    struct fb_device f=app_frame(m);owner->mode=0;
    int e=i740_ddx_set_mode(&owner->ddx,&f);
    if(e) {owner->strikes++;return e;}
    owner->mode=mode;return 0;
}
static int provider_end(void)
{
    if(!owner || !owner->provider)return 0;
    owner->mode=0;int e=0;
    if(i740_port_suspended(owner->ddx.port)) {
        /* publish may have committed a new fbdev generation, or failed
         * before commit. Borrow only the presenter's current lease. */
        const struct fb_device *f=fbdev_get();
        const struct resource *r=f && f->handle>=0?registry_get((unsigned)f->handle):NULL;
        if(!r || r->generation!=f->generation || r->state!=RS_QUIESCING)e=-EIO;
        else e=i740_ddx_reacquire(&owner->ddx,&owner->adapter,f,true);
    }
    if(!e)e=i740_ddx_stop(&owner->ddx);
    owner->restore_failed=e!=0;
    if(e) {owner->native.touched=true;return fault(&owner->native,"provider_restore",e);}
    owner->provider=owner->published=false;owner->native.touched=owner->native.ready=false;
    owner->native.cpu_safe=true;owner->native.pending_record=true;return 0;
}
static void complete(bool recovered)
{if(owner && recovered && !owner->ddx.port && !owner->ddx.platform.acquired) {owner->prepared=false;owner->restore_failed=false;}}
static int provider_write(uint32_t offset,const void *data,uint32_t bytes)
{
    if(!frame_leased() || !owner->provider || owner->published || !owner->mode || !i740_platform_live(&owner->ddx.platform) ||
        (!data && bytes) || offset>DOS_VBE_LEGACY_BYTES || bytes>DOS_VBE_LEGACY_BYTES-offset)return -EIO;
    const uint8_t *src=data;for(unsigned i=0;i<bytes;i++)owner->ddx.platform.frame[offset+i]=src[i];return 0;
}
static int provider_lfb(struct display_lfb *out)
{
    if(!out || !frame_leased() || !owner->provider || owner->published || !owner->mode || !i740_platform_live(&owner->ddx.platform))return -EIO;
    const struct dos_video_mode *m=dos_video_mode(owner->mode);uint32_t cache=0;
    if(!vmm_cache_alias_ok(owner->borrowed.phys,DOS_VBE_LEGACY_BYTES,cache)) {
        cache=PTE_PCD|PTE_PWT;
        if(!vmm_cache_alias_ok(owner->borrowed.phys,DOS_VBE_LEGACY_BYTES,cache))return -EOPNOTSUPP;
    }
    *out=(struct display_lfb){.physical=owner->borrowed.phys,.bytes=DOS_VBE_LEGACY_BYTES,
        .width=m->width,.height=m->height,.pitch=m->pitch,.bpp=m->bpp,.cache_flags=cache,.mapped=owner->ddx.platform.frame};return 0;
}
static int provider_publish(struct fb_device *out)
{
    if(!out || !owner || !owner->provider || owner->published)return -EOPNOTSUPP;
    const struct dos_video_mode *m=dos_video_mode(owner->mode);
    struct display_lfb lfb;
    if(!m || m->bpp!=16 || provider_lfb(&lfb))return -EOPNOTSUPP;
    int e=i740_ddx_suspend(&owner->ddx);
    if(e)return e;
    *out=app_frame(m);out->mapped=NULL;out->present=false;out->handle=-1;out->generation=0;out->mode_id=m->number;
    owner->published=true;
    return 0;
}
static const struct display_mode_provider modes={.supported=supported,.prepare=prepare,.begin=provider_begin,.set_mode=provider_set_mode,
    .end=provider_end,.complete=complete,.write=provider_write,.lfb=provider_lfb,.publish=provider_publish,.indexed_dac_bits=8};
static const struct display_match matches[]={{0x8086,0x7800,3,255},{0x8086,0x00d1,3,255},{0x003d,0x7800,3,255},{0x003d,0x00d1,3,255}};
const struct display_driver i740_driver={.id="i740",.name="Intel i740",.attempt_files={"accel.cfg","accel-i740.cfg"},
    .matches=matches,.match_count=ARRAY_SIZE(matches),.framebuffer_bar=0,.probe=probe,.eligible=eligible,.start=start,.fallback=fallback,
    .attempt_begin=begin,.attempt_end=end,.attempt_failed=failed,.record=record,.quarantine=quarantine,.summary=summary,.snapshot=snapshot,
    .modes=&modes,.mode_adapter=probe,.cursor_test=video_cursor_test,.render3d=&render_family};

/* The display class has stopped the engine, destroyed its X server run and
 * returned the firmware display before module exit. Retain all state if any
 * claim, borrowed frame or port remains; core's retained-reference scan then
 * quarantines the module instead of freeing live resources. */
void i740_module_release(void)
{
    if (!owner || owner->native.touched || owner->provider || owner->published ||
        owner->ddx.port || owner->ddx.platform.acquired) return;
    struct i740_platform *p=&owner->ddx.platform;
    for (unsigned i=0;i<I740_LEASES;i++) if (p->initialized && p->handle[i]>=0) return;
    if (p->register_window) vmm_release_mmio(p->register_window,I740_REGISTER_BYTES);
    if (p->frame_window) vmm_release_mmio(p->frame_window,16u*1024u*1024u);
    if (p->font_window) vmm_release_mmio(p->font_window,I740_FONT_BYTES);
    xddx_pool_trim(&p->pool);
    kpages_free(owner,sizeof(*owner)); owner=NULL;
}
