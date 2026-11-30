/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-sis315 rounds 2-3): SiS 315/330 3D session and DRM frontend. See sis315_3d_gl.h.
 * The same platform pattern as the Riva 128 session (riva128/driver.c "Utah-GLX 3D session",
 * riva128/nv3_3d_drm.c): one copied, verified stream per CONTROL, a durable attempt marker, the
 * 3D video memory claimed and viewed only by the kernel, and the presenter section. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/system_settings.h>
#include <ciuki/mm.h>
#include <ciuki/kpages.h>
#include <ciuki/mtrr.h>
#include <ciuki/display.h>
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"
#include "../render3d.h"
#include "../drm/drm.h"
#include "sis.h"
#include "sis315_3d_gl.h"

unsigned sis315_3d_class(uint16_t device)
{
    /* sisgr.inf (A0400) and the ICD's chip-type table (docs/design/sis315-3d-commands.md Section 2). */
    switch (device) {
    case 0x0325: case 0x6325: return SIS315_3D_CLASS_325;
    case 0x0330: case 0x6330: return SIS315_3D_CLASS_330;
    default: return 0;
    }
}

/* ---- the session ------------------------------------------------------------------------- */

struct client_scope { const uint8_t *data; unsigned bytes; };
static struct sis315_3d_owner *rec;      /* NORMAL pages from attempt_begin to attempt_end */
static unsigned floor_generation;
static bool marker_held;
static struct vfs *bound_vfs;
static int claim_handle=-1;
static gen_t claim_gen;
static void *view_window;
static uint32_t view_capacity;
static volatile uint8_t *view;           /* kernel alias of video memory [0, layout.free_end) */
/* Round 3: the 3D path alone is out for this boot (a failed first-use functional test, a
 * retained marker of an earlier attempt, a marker that cannot be written). The 2D provider keeps
 * running: the engine was proved idle or never touched. */
static bool lost3d;
static struct client_scope scope;
static struct vfs_table *marker_table;
#define STATE() (rec ? rec->state : SIS315_3D_CLOSED)

void sis315_3d_bind_vfs(struct vfs *vfs) { bound_vfs=vfs; }

static int q_write(void *ctx,const uint32_t *w,unsigned n)
{
    (void)ctx;
    struct sis_engine *e=sis315_3d_engine();
    return e && e->ddx_queue3d ? e->ddx_queue3d(e,w,n) : -EIO;
}
static int q_idle(void *ctx)
{
    (void)ctx;
    struct sis_engine *e=sis315_3d_engine();
    if (!e) return -EIO;
    int r=sis_sync(e); /* the DDX's SiSIdle: Q_STATUS bit 31, every engine and queue */
    return r ? r : e->cpu_safe ? 0 : -EIO;
}
static int q_copy(void *ctx,void *kernel,const void *client,unsigned bytes)
{
    (void)ctx;
    const uint8_t *p=client;
    if (!scope.data || p<scope.data || bytes>scope.bytes || (unsigned)(p-scope.data)>scope.bytes-bytes) return -EFAULT;
    memcpy(kernel,p,bytes);
    return 0;
}
static int q_reset(void *ctx) { return q_idle(ctx); }
static int q_read(void *ctx,unsigned offset,unsigned bytes,uint32_t *value)
{
    (void)ctx;
    if (!view || !rec || (bytes!=2 && bytes!=4) || offset<rec->layout.back || offset>rec->layout.free_end-bytes) return -EIO;
    if (bytes==4) *value=*(volatile uint32_t *)(view+offset);
    else *value=*(volatile uint16_t *)(view+offset);
    return 0;
}
static void lose3d(const char *why)
{
    if (!lost3d) klog("[3d] sis315 3D path quarantined reason=%s (2D provider unaffected)",why);
    lost3d=true;
}
static void q_quarantine(void *ctx,const char *why) { (void)ctx; sis315_3d_quarantine(why); }

static bool view_proof(int handle,gen_t generation) { (void)handle; (void)generation; return view==0; }

static void unmap_view(void)
{
    if (view) { vmm_revoke_mmio((void *)view,view_capacity); view=0; }
}
static int release_claim(void)
{
    if (claim_handle<0) return 0;
    const struct resource *r=registry_get(claim_handle);
    int e=r && r->generation==claim_gen && r->state==RS_CLAIMED ? 0 : registry_quiesce(claim_handle,claim_gen,view_proof);
    if (!e) e=registry_release(claim_handle,claim_gen);
    if (!e) claim_handle=-1;
    return e;
}

/* The provider's facts: the scanout offset inside video memory and the free region below the
 * DDX's queue/cursor reservation (the same rule as the SiS 300 owner, sis3d_mode_heap), capped
 * at 32 MiB: the client's copied device keeps a RAM image of [0, heap end) and accepts at most
 * that (sdk/mesa/device.c device_open). depth_bits is the client's request (16, 24 or 32). */
#define SIS315_3D_HEAP_END (32u<<20)
static int plan(unsigned depth_bits,struct sis315_3d_layout *out)
{
    struct sis_engine *e=sis315_3d_engine();
    const struct pci_func *p=sis315_3d_pci();
    if (!e || !p || !e->active || e->quarantined || sis315_3d_blocked() || lost3d || !e->ddx_queue3d) return -EOPNOTSUPP;
    if (depth_bits!=16 && depth_bits!=24 && depth_bits!=32) return -EOPNOTSUPP;
    const struct fb_device *fb=&e->fb;
    uint32_t frame=p->bar[0]&~15u, vram=bootinfo_get()->display.vram_bytes;
    unsigned cls=sis315_3d_class(p->device);
    if (!cls || fb->phys<frame || fb->phys-frame>vram || !sis_mode_supported(fb)) return -EOPNOTSUPP;
    uint32_t front=fb->phys-frame, first=(front+fb->size+4095u)&~4095u;
    uint32_t end=e->cursor_offset&~4095u;
    if (end>SIS315_3D_HEAP_END) end=SIS315_3D_HEAP_END;
    if (fb->size>vram-front || first>=end) return -ENOSPC;
    return sis315_3d_plan(cls,fb->width,fb->height,fb->bpp,depth_bits==16 ? 16u : 32u,fb->pitch,front,first,end,vram,out);
}

static int marker(struct vfs *vfs,bool clear,bool *previous)
{
    const struct pci_func *p=sis315_3d_pci();
    char file[80], leaf[40];
    *previous=false;
    if (!p || !vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    /* The provider's declared 3D attempt file (attempt_files[2]), keyed by the PCI device. */
    int n=ksnprintf(leaf,sizeof(leaf),"accel-3d-sis315-1039-%04x.cfg",p->device);
    if (n<0 || (unsigned)n>=sizeof(leaf) || !system_settings_path(file,sizeof(file),"C:",leaf)) return -EINVAL;
    int e=vfs_table_open(vfs,&marker_table,2);
    if (e) return e;
    if (!clear) {
        struct fat_entry entry;
        e=vfs_stat(marker_table,file,&entry);
        if (!e && entry.size) { *previous=true; e=0; goto out; }
        if (e && e!=-FS_ENOENT) goto out;
    }
    if (vfs->volumes[2]->readonly) { e=-FS_EROFS; goto out; }
    int fd=vfs_open(marker_table,file,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    if (fd<0) { e=fd; goto out; }
    if (clear) e=vfs_truncate(marker_table,fd,0);
    else {
        char text[80];
        int n=ksnprintf(text,sizeof(text),"driver=sis315-3d\npci=%04x:%04x\nstate=attempt\n",p->vendor,p->device);
        size_t done=0;
        e=n<0 || (unsigned)n>=sizeof(text) ? -FS_EIO : vfs_write(marker_table,fd,text,(size_t)n,&done);
        if (!e && done!=(size_t)n) e=-FS_EIO;
    }
    if (!e) e=vfs_commit(marker_table,fd);
    int closed=vfs_close(marker_table,fd);
    if (!e) e=closed;
out:
    vfs_table_close(&marker_table);
    return e;
}

/* File I/O outside the presenter: begin before open, end after the session was handed back. */
static int attempt_begin(struct vfs *vfs)
{
    bool previous=false;
    if (!vfs || marker_held || STATE()!=SIS315_3D_CLOSED) return -EBUSY;
    int e=marker(vfs,false,&previous);
    /* An earlier boot's attempt that never ended (or a marker that cannot be written) keeps the
     * 3D path out; the provider's 2D work is not affected (attempt_3d_mask, round 3). */
    if (e || previous) { lose3d(previous ? "sis315_3d_previous_attempt" : "sis315_3d_marker"); return e ? e : -EIO; }
    rec=kpages_alloc(sizeof(*rec));
    if (!rec) { (void)marker(vfs,true,&previous); return -ENOMEM; }
    rec->last_generation=floor_generation;
    marker_held=true;
    return 0;
}
static int attempt_end(struct vfs *vfs)
{
    bool previous=false;
    if (!marker_held) return 0;
    if (STATE()!=SIS315_3D_CLOSED) return -EBUSY;
    int e=marker(vfs,true,&previous);
    if (e) return e;
    marker_held=false;
    if (rec) { floor_generation=rec->last_generation; kpages_free(rec,sizeof(*rec)); rec=0; }
    return 0;
}
int sis315_3d_attempt_retire(struct vfs *vfs)
{
    struct sis_engine *e=sis315_3d_engine();
    /* A lost 3D path or a quarantined engine keeps the marker: a cold retained attempt. */
    if (!marker_held || STATE()!=SIS315_3D_CLOSED || !e || e->quarantined || lost3d) return 0;
    return attempt_end(vfs);
}

static int session_end(void);
static int session_open(unsigned process,unsigned depth_bits,struct sis315_3d_layout *out,unsigned *generation)
{
    const struct pci_func *p=sis315_3d_pci();
    struct sis315_3d_layout l;
    if (!process || STATE()!=SIS315_3D_CLOSED || claim_handle>=0) return -EBUSY;
    if (!marker_held || !rec) return -EPERM;
    int e=plan(depth_bits,&l);
    if (e) return e;
    e=q_idle(0);
    if (e) return e;
    uint32_t frame=p->bar[0]&~15u;
    claim_handle=registry_claim(RES_MMIO,frame+l.back,frame+l.free_end,"sis315-3d-vram",false);
    if (claim_handle<0) { claim_handle=-1; return -EBUSY; }
    const struct resource *r=registry_get((unsigned)claim_handle);
    e=r ? registry_activate(claim_handle,claim_gen=r->generation) : -EIO;
    if (!e) {
        /* The kernel's alias starts at video-memory offset 0 (as the Riva 128 session's): the
         * front buffer is the leased scanout, transfers address it by its offset. */
        uint32_t span=(l.free_end+4095u)&~4095u;
        if (!view_window || view_capacity<span) {
            if (view_window) vmm_release_mmio(view_window,view_capacity);
            view_capacity=span;
            view_window=vmm_reserve_mmio(view_capacity);
        }
        view=view_window ? vmm_replace_mmio(view_window,view_capacity,frame,view_capacity) : 0;
        if (!view) e=-ENOMEM;
    }
    if (!e) {
        struct sis315_3d_owner_ops ops={.ctx=0,.io={.ctx=0,.queue=q_write,.idle=q_idle},.copy_from=q_copy,
            .reset_2d=q_reset,.quarantine=q_quarantine,.read=q_read};
        e=sis315_3d_owner_open(rec,&l,&ops,process,generation);
    }
    if (e) { unmap_view(); (void)release_claim(); return e; }
    /* Round 3: the first-use functional test of every session (sis315_3d_owner_selftest). A hang
     * quarantined the provider (the shared queue is in an unknown state); wrong pixels from an
     * idle engine lose only the 3D path: the session is handed back and closed. */
    e=sis315_3d_owner_selftest(rec);
    if (e==-ENODEV) {
        lose3d("sis315_3d_functional_test");
        if (!session_end()) return -ENODEV;
        sis315_3d_quarantine("sis315_3d_functional_test_handback");
        return -EIO;
    }
    if (e) return e==-EIO ? -EIO : e;
    *out=l;
    return 0;
}
static int session_end(void)
{
    if (STATE()==SIS315_3D_CLOSED) return 0;
    int e=sis315_3d_owner_revoke(rec);
    if (!e) e=sis315_3d_owner_restore2d(rec);
    if (!e) e=sis315_3d_owner_close(rec);
    if (e) return e;
    unmap_view();
    return release_claim();
}
static int transfer(unsigned process,unsigned generation,unsigned region,unsigned offset,void *buffer,
                    unsigned bytes,bool write)
{
    const struct sis315_3d_layout *l;
    unsigned base,extent;
    if (STATE()!=SIS315_3D_OPEN || !view) return -ESTALE;
    if (process!=rec->client || generation!=rec->generation) return -EPERM;
    if (rec->quarantined) return -EIO;
    l=&rec->layout;
    switch (region) {
    case 1: base=l->texture; extent=l->texture_bytes; break;   /* CIUKI_DRM_TEXTURE */
    case 2: base=l->front; extent=l->pitch*l->height; break;   /* CIUKI_DRM_FRONT: the leased scanout */
    case 3: base=l->back; extent=l->pitch*l->height; break;    /* CIUKI_DRM_BACK */
    case 4: base=l->depth; extent=l->depth_pitch*l->height; break; /* CIUKI_DRM_DEPTH */
    default: return -EINVAL;
    }
    if (!buffer || !bytes || offset>extent || bytes>extent-offset || base>l->free_end || extent>l->free_end-base)
        return -EINVAL;
    uint8_t *data=buffer;
    if (region==1) { /* the texture heap: linear */
        volatile uint8_t *v=view+base+offset;
        if (write) { for (unsigned i=0;i<bytes;i++) v[i]=data[i]; framebuffer_write_drain(); }
        else for (unsigned i=0;i<bytes;i++) data[i]=v[i];
        return 0;
    }
    /* A plane: the client's records hold packed rows (width * bytes per pixel, sdk/mesa/device.c
     * spans); the surface rows are pitch apart. */
    unsigned bpp=region==4 ? l->depth_bpp/8u : l->bpp/8u, row=l->width*bpp,
             pitch=region==4 ? l->depth_pitch : l->pitch;
    if (offset>row*l->height || bytes>row*l->height-offset) return -EINVAL;
    for (unsigned done=0;done<bytes;) {
        unsigned at=offset+done, y=at/row, x=at%row, n=row-x<bytes-done ? row-x : bytes-done;
        volatile uint8_t *v=view+base+y*pitch+x;
        if (write) for (unsigned i=0;i<n;i++) v[i]=data[done+i];
        else for (unsigned i=0;i<n;i++) data[done+i]=v[i];
        done+=n;
    }
    if (write) framebuffer_write_drain();
    return 0;
}

/* The swap: the back buffer onto the leased scanout once the engine is idle. The DDX's own
 * screen-to-screen copy (xf86-video-sis's SiS310 2D path through sis_port_copy) with the back
 * buffer as rows below the screen (sis315_3d_plan aligns it); a CPU copy through the kernel's
 * view when the DDX refuses the rectangle. */
static int present_back(void)
{
    struct sis_engine *eng=sis315_3d_engine();
    const struct sis315_3d_layout *l;
    int e;
    if (STATE()!=SIS315_3D_OPEN || !view || !eng) return -ESTALE;
    if (rec->quarantined) return -EIO;
    l=&rec->layout;
    e=q_idle(0);
    if (e) { sis315_3d_quarantine("sis315_3d_present_idle"); return -EIO; }
    if (l->back>l->front && !((l->back-l->front)%l->pitch) && eng->ddx_ops.copy_rect) {
        struct fb_rect r={0,(int32_t)((l->back-l->front)/l->pitch),(int32_t)l->width,(int32_t)l->height};
        e=eng->ddx_ops.copy_rect(eng->ddx_ops.ctx,&r,0,0);
        if (!e && eng->ddx_ops.sync) e=eng->ddx_ops.sync(eng->ddx_ops.ctx);
        if (!e) return 0;
        /* An engine fault after the copy was queued: the shared queue is in an unknown state. A
         * refusal (rectangle, busy DDX) falls through to the CPU copy below. */
        if (e==-EIO || e==-ETIMEDOUT) { sis315_3d_quarantine("sis315_3d_present_copy"); return -EIO; }
    }
    for (unsigned y=0;y<l->height;y++) {
        volatile const uint32_t *s=(volatile const uint32_t *)(view+l->back+y*l->pitch);
        volatile uint32_t *d=(volatile uint32_t *)(view+l->front+y*l->pitch);
        for (unsigned i=0;i<l->width*(l->bpp/8u)/4u;i++) d[i]=s[i];
    }
    framebuffer_write_drain();
    return 0;
}

/* ---- the DRM frontend -------------------------------------------------------------------- */

struct drm_client { struct render3d_service *service; unsigned token, generation; bool open, marker; };
static struct drm_client client;
static struct { struct render3d_service *consumer; uint32_t generation; bool lost, stopping; } plat;

static bool available(uint32_t generation)
{
    struct sis_engine *e=sis315_3d_engine();
    return e && generation && generation==e->fb.generation && e->active && !e->quarantined && !sis315_3d_blocked() &&
        !lost3d;
}
static int settle(int e)
{
    if (e==-EIO && plat.consumer) { plat.lost=true; render3d_device_lost(plat.consumer); }
    return e;
}

static int drm_open(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *info,void **priv)
{
    struct sis315_3d_layout l;
    const struct pci_func *p=sis315_3d_pci();
    *priv=0;
    if (a->token==CIUKI_DRM_DESKTOP_TOKEN) return -EOPNOTSUPP;
    int e=plan(a->levels,&l);
    if (e) return e;
    if (a->width!=l.width || a->height!=l.height || a->format!=l.bpp) return -EOPNOTSUPP;
    /* depth_bits answers the request (16, 24 with or without stencil, 32); aperture_pitch is the
     * row of the client's RAM image of each plane (sdk/mesa/device.c spans). */
    *info=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=SIS315_DRM_DRIVER_ID,.chipset=p->device,
        .generation=s->generation,.width=l.width,.height=l.height,.color_bits=l.bpp==32 ? 32u : 16u,
        .depth_bits=a->levels,.heap_first=l.back,.heap_bytes=l.free_end-l.back,.front=l.front,.back=l.back,
        .depth=l.depth,.color_pitch=l.pitch,.depth_pitch=l.depth_pitch,.texture=l.texture,
        .texture_bytes=l.texture_bytes,.aperture_pitch=l.width*4u};
    if (a->kind==CIUKI_DRM_QUERY) return 0;
    if (client.open || plat.consumer!=s || plat.lost || !bound_vfs) return -EBUSY;
    e=attempt_begin(bound_vfs);
    if (e) return e;
    e=fbdev_render3d_enter(s->generation);
    if (!e) {
        client=(struct drm_client){.service=s,.token=a->token};
        e=session_open(a->token,a->levels,&l,&client.generation);
        fbdev_render3d_leave();
    }
    if (e) {
        client=(struct drm_client){0};
        /* A lost 3D path keeps its marker (a retained 3D attempt, attempt_3d_mask); a refused
         * end while a session still exists stays owed to stop/attempt_retire. */
        if (!lost3d) (void)attempt_end(bound_vfs);
        return e;
    }
    client.open=client.marker=true;
    *priv=&client;
    return 0;
}
static int drm_close(void *priv)
{
    struct drm_client *c=priv;
    int e;
    if (c!=&client) return -EINVAL;
    if (!c->open) return 0;
    if (plat.stopping) e=session_end();
    else {
        e=fbdev_render3d_enter(c->service->generation);
        if (!e) { e=session_end(); fbdev_render3d_leave(); }
    }
    if (e) return e;
    c->open=false;
    if (c->marker && !plat.stopping && bound_vfs && !attempt_end(bound_vfs)) c->marker=false;
    return 0;
}
static int drm_control(void *priv,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes)
{
    struct drm_client *c=priv;
    int e;
    if (c!=&client || !c->open) return -EACCES;
    switch (a->resource) {
    case SIS315_DRM_CMD_SUBMIT:
        if (!data || !bytes || bytes%4u || bytes/4u>SIS315_3D_MAX_WORDS) return -EINVAL;
        e=fbdev_render3d_enter(c->service->generation);
        if (e) return settle(e);
        scope=(struct client_scope){data,bytes};
        e=STATE()==SIS315_3D_OPEN ? sis315_3d_owner_submit(rec,c->token,c->generation,data,bytes/4u) : -ESTALE;
        scope=(struct client_scope){0};
        fbdev_render3d_leave();
        return settle(e);
    case SIS315_DRM_CMD_IDLE:
        if (bytes) return -EINVAL;
        e=fbdev_render3d_enter(c->service->generation);
        if (e) return settle(e);
        e=STATE()!=SIS315_3D_OPEN ? -ESTALE : c->token!=rec->client || c->generation!=rec->generation ? -EPERM : q_idle(0);
        fbdev_render3d_leave();
        return settle(e);
    default:
        return -ENOTTY;
    }
}
static int drm_transfer(void *priv,uint32_t region,uint32_t offset,void *data,uint32_t bytes,bool write)
{
    struct drm_client *c=priv;
    if (c!=&client || !c->open) return -EACCES;
    int e=fbdev_render3d_enter(c->service->generation);
    if (e) return settle(e);
    e=transfer(c->token,c->generation,region,offset,data,bytes,write);
    fbdev_render3d_leave();
    return e;
}
static int drm_present(void *priv,const struct fb_device *fb)
{
    struct drm_client *c=priv;
    if (c!=&client || !c->open) return -EACCES;
    if (!fb || fb->generation!=c->service->generation) return -ESTALE;
    int e=fbdev_render3d_enter(c->service->generation);
    if (e) return settle(e);
    e=STATE()!=SIS315_3D_OPEN ? -ESTALE : c->token!=rec->client || c->generation!=rec->generation ? -EPERM :
      present_back();
    fbdev_render3d_leave();
    return settle(e);
}

static const struct drm_driver sis315_drm_driver={
    .id=SIS315_DRM_DRIVER_ID,.open=drm_open,.close=drm_close,.control=drm_control,.transfer=drm_transfer,
    .present=drm_present,
};

static bool backend_qualified(void *device,uint32_t generation)
{ (void)device; return plat.consumer && !plat.lost && plat.generation==generation && available(generation); }
static void backend_quarantine(void *device) { (void)device; plat.lost=true; }
static int backend_attach(struct render3d_service *s,const struct render3d_host *host,uint32_t generation)
{
    struct sis315_3d_layout l;
    if (!available(generation) || plan(16,&l)) return -ENODEV;
    if (plat.consumer && plat.consumer!=s && client.open) return -ENODEV;
    plat.generation=generation;
    plat.lost=false;
    render3d_init(s,host,generation,sis315_3d_backend(),&plat,(struct render3d_extent){0,0});
    plat.consumer=s;
    return 0;
}
static void backend_detach(struct render3d_service *s,void *device)
{ (void)device; if (plat.consumer==s) plat.consumer=0; }
const struct render3d_backend *sis315_3d_backend(void)
{
    static const struct render3d_backend backend={
        .drm=&sis315_drm_driver,.features=0,.qualified=backend_qualified,.quarantine=backend_quarantine,
        .attach=backend_attach,.detach=backend_detach};
    return &backend;
}

int sis315_3d_stop(void)
{
    struct render3d_service *s=plat.consumer;
    int e=0;
    plat.generation=0;
    if (s) {
        if (!render3d_drm_exclude(s)) return -EBUSY;
        if (__atomic_load_n(&s->drm_users,__ATOMIC_SEQ_CST)) e=-EBUSY;
        else { plat.stopping=true; e=drm_close_excluded(s); plat.stopping=false; }
        render3d_drm_unexclude(s);
        if (e) {
            if (!render3d_close_retained(s,e)) return e;
            s->admission=false;
        } else {
            int closed=render3d_close(s);
            if (closed && render3d_close_retained(s,closed)) s->admission=false;
        }
    }
    return session_end();
}

/* SIS.CKM's exit (KM10.5): the kernel view's reservation, once no session holds it. */
void sis315_3d_module_release(void)
{
    if (view || claim_handle>=0 || STATE()!=SIS315_3D_CLOSED) return;
    if (view_window) vmm_release_mmio(view_window,view_capacity);
    view_window=0;
    view_capacity=0;
    /* A retained marker's record (lost 3D path): the marker itself stays on disk. */
    if (rec) { kpages_free(rec,sizeof(*rec)); rec=0; marker_held=false; }
}
