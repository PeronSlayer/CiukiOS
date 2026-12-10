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
#include <ciuki/agp.h>
#include <ciuki/cpu.h>
#include <ciuki/ledger.h>
#include <ciuki/system_settings.h>
#include <ciuki/task.h>
#include "gl3d.h"
#include "i740_3d_drm.h"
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
/* fx-i740 round 3: the Mesa 6.5.3 i740 renderer reaches the 3D session through the
 * CiukiOS DRM transport (i740_3d_drm.c, private DRM driver id 19), as the Riva 128
 * provider's Utah client does (riva128/driver.c). */
static const struct render3d_family render_family={.status=R3D_UNQUALIFIED,.potential_units=1,.potential_texture_size=1024,
    .backend=i740_3d_backend};
static int gl3d_yield(void);
static int gl3d_yield_2d(void);
static struct task *gl3d_entering;
static struct vfs *gl3d_vfs;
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
    /* A 3D session never overlaps the 2D engine; the task that enters the 3D
     * section proves the engine idle through this sync and keeps its session.
     * fx-i740win: a windowed session is not ended by the desktop (gl3d_yield_2d). */
    int y=gl3d_entering && gl3d_entering==task_current() ? 0 : gl3d_yield_2d();
    if(y)return y;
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
    /* fx-gpuedges E1: the 3D planes lie past the port's offscreen end, which does
     * not count the resident band (i740_port_offscreen_end): while a session holds
     * them no band is allocated, else the framebuffer manager's largest area would
     * reach over them. The band an OPEN retired is planned again after its CLOSE. */
    if(!owner->resident_end && i740_3d_active())return 0;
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
{struct video_native *s=ctx;int g=gl3d_yield_2d();if(g)return g;return s->ready && !s->quarantined?resident_rect(s,r)?result(s,i740_port_fill(owner->ddx.port,r->x,r->y,r->width,r->height,c)):-EOPNOTSUPP:-EIO;}
static int copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{
    struct video_native *s=ctx;int g=gl3d_yield_2d();if(g)return g;struct fb_rect dst={x,y,r?r->width:0,r?r->height:0};
    return s->ready && !s->quarantined?resident_rect(s,r) && resident_rect(s,&dst)?
        result(s,i740_port_copy(owner->ddx.port,r->x,r->y,x,y,r->width,r->height)):-EOPNOTSUPP:-EIO;
}
static int pattern(void *ctx,const struct fb_rect *r,const uint8_t b[8],uint32_t fg,uint32_t bg)
{struct video_native *s=ctx;int g=gl3d_yield_2d();if(g)return g;return s->ready && !s->quarantined?result(s,i740_ddx_pattern(&owner->ddx,r,b,fg,bg)):-EIO;}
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
    /* The DRM client (if any) ends as its CLOSE ends it, then the service; the
     * session, its batch pages and texture range end before the 2D stop. */
    int d=i740_3d_drm_stop();
    if(d)return fault(s,"gl3d_drm_stop_failed",d);
    int y=gl3d_yield();
    if(y)return fault(s,"gl3d_handback_failed",y);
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
/* ---- Intel740 3D session (fx-i740 round 3) --------------------------------
 * One trusted client (the Mesa 6.5.3 renderer behind the DRM frontend), the
 * verifier/executor of i740_3d_owner.c, under the display reservation the caller
 * holds. The 2D owner stays the mode/cursor owner; every 2D engine entry first
 * ends the 3D session (idle proof, 2D hand-back), so the two writers never
 * overlap. Streams run from kernel batch buffers in contiguous system pages, as
 * Intel's driver feeds the chip (GFX.vxd _PageAllocate PAGECONTIG|PAGEFIXED,
 * docs/design/i740-3d-commands.md "Transport"); textures live in an AGP range
 * the owner takes from the agpgart port (ciuki_agp_drm_*), the only memory the
 * i740 textures from (Intel 290617/290618; MPR 1998-02-16). Round 4: the range
 * is the aperture window of Intel's texture budget (i740_agp_texture_budget),
 * reserved at open and committed in I740_AGP_COMMIT_BYTES pieces on the first
 * write into each, as VGARTD's _GARTReserve/_GARTCommit split does; unbound
 * entries keep agpgart's scratch page. */
/* Host fixtures (tests/host/i740_platform_test.c) supply the direct map and
 * the cache write-back, which user space cannot execute. */
#ifdef I740_OWNER_3D_HOST_TEST
void *i740_test_p2v(uint32_t phys);
void i740_test_wbinvd(void);
#define GL3D_P2V(p) i740_test_p2v(p)
#define GL3D_WBINVD() i740_test_wbinvd()
#else
#define GL3D_P2V(p) P2V(p)
#define GL3D_WBINVD() wbinvd()
#endif
static struct i740_3d_owner *gl3d_rec;  /* NORMAL pages from attempt_begin to attempt_end */
static unsigned gl3d_floor;
static uint32_t gl3d_fence_floor;
static bool gl3d_marker;
static struct i740_3d_client gl3d_client;
static const struct i740_3d_client *gl3d_copy_scope;
#define gl3d_state() (gl3d_rec ? gl3d_rec->state : I740_3D_CLOSED)
#define GL3D_DMA_PAGES (I740_3D_BATCH_BYTES / 4096u + 1u)   /* the 128 KiB run and the fence page */
#define GL3D_AGP_CHUNKS (I740_AGP_TEXTURE_MAX / I740_AGP_COMMIT_BYTES)
static struct { uint32_t phys; uint32_t *cpu; struct mm_pin pin; } gl3d_dma;
static struct {
    bool tried, up, open;      /* screened once per boot; open: the range belongs to a session */
    const char *reason;
    uint32_t bytes, aperture, mode, committed, peak, last;
    uint32_t handle[GL3D_AGP_CHUNKS];   /* agpgart handle of each committed piece, 0 = scratch */
    bool checked[GL3D_AGP_CHUNKS];      /* ciuki_agp_ready passed since the commit */
} gl3d_agp;
static const char *gl3d_reason = "closed";
int i740_3d_active(void) { return gl3d_state() != I740_3D_CLOSED; }
/* fx-i740win: a window drawable's session (private planes, the screen written only by the kernel's window present).
 * The desktop keeps drawing around the window with the 2D engine and the CPU: every request of the session ended
 * with its fence and the idle proof (i740_3d_execute), the 2D packets of the XFree86 DDX load every BR register they
 * use (i740_accel.c: twelve dwords per operation) and the verifier assumes nothing of the 2D engine between streams,
 * so a 2D operation does not end it, as the Riva 128 and ViRGE windowed sessions (fx-gpuhist round 19). The owner's
 * stop (a mode change, DOS full screen, shutdown) still ends it. */
static bool gl3d_windowed(void) { return gl3d_state() == I740_3D_OPEN && gl3d_rec->layout.windowed; }
static bool gl3d_cpu_ready(void *ctx) { return (gl3d_state() == I740_3D_CLOSED || gl3d_windowed()) && video_cpu_ready(ctx); }

static void gl3d_requester(const struct xddx_pci *x, struct ciuki_agp_pci *r)
{
    const struct pci_func *p = display_driver_owner();
    *r = (struct ciuki_agp_pci){.bus = x->bus, .dev = x->dev, .fn = x->func, .vendor = x->vendor, .device = x->device,
        .class_code = 3, .revision = x->revision};
    if (p && p->vendor == x->vendor && p->device == x->device && p->bus == x->bus && p->dev == x->dev && p->fn == x->func) {
        r->header_type = p->header_type; r->sub_vendor = p->sub_vendor; r->sub_device = p->sub_device;
        r->subclass = p->subclass; r->prog_if = p->prog_if;
    }
    for (unsigned i = 0; i < 6; ++i) r->bar[i] = (uint32_t)x->bar[i];
}
/* Once per boot: the AGP i740 (8086:7800) as the requester of the agpgart port,
 * under display3d.cfg agp with the family default on (agp=auto: Intel's driver
 * always textures from AGP; agp=0 turns it off). The PCI i740 (00d1) textures
 * from the on-card memory behind its board's own PCI-to-AGP bridge, which
 * agpgart does not drive: no range (ledger exact-chip item, lead decision
 * 2026-11-28 round 4). */
static bool gl3d_agp_screen(void)
{
    if (gl3d_agp.tried) return gl3d_agp.up;
    gl3d_agp.tried = true; gl3d_agp.reason = "absent";
    const struct xddx_pci *x = &owner->ddx.platform.pci;
    if (x->device != 0x7800) { gl3d_agp.reason = "pci_board_bridge_memory"; return false; }
    if (!system_agp_family(true)) { gl3d_agp.reason = "switch_off"; return false; }
    if (!ciuki_agp_bringup || !ciuki_agp_drm_acquire || !ciuki_agp_drm_info || !ciuki_agp_drm_enable ||
        !ciuki_agp_drm_alloc || !ciuki_agp_drm_bind || !ciuki_agp_drm_free || !ciuki_agp_write ||
        !ciuki_agp_read || !ciuki_agp_ready) return false;
    struct ciuki_agp_pci requester;
    struct ciuki_agp_status status = {0};
    struct ciuki_agp_info info;
    gl3d_requester(x, &requester);
    if (ciuki_agp_bringup(&requester, &status)) { gl3d_agp.reason = status.reason ? status.reason : "bringup"; return false; }
    if (ciuki_agp_set_master) (void)ciuki_agp_set_master();
    if (ciuki_agp_drm_acquire()) { gl3d_agp.reason = "acquire"; return false; }
    if (ciuki_agp_drm_info(&info)) { gl3d_agp.reason = "info"; return false; }
    /* VGARTD's command (i740_agp_mode): 2x where both sides report it, else 1x;
     * display3d.cfg agp_rate=1x is VGARTD's Force1XRate (fx-i740 round 5). */
    gl3d_agp.mode = i740_agp_mode(info.mode, info.device_mode, system_agp_force_1x());
    gl3d_agp.bytes = i740_agp_texture_budget(pmm_total_usable(), info.aperture_bytes, info.memory_allowed);
    gl3d_agp.aperture = info.aperture_base;
    if (!gl3d_agp.mode || !gl3d_agp.bytes || (info.aperture_base & 4095u)) {
        if (ciuki_agp_drm_release) (void)ciuki_agp_drm_release();
        gl3d_agp.reason = !gl3d_agp.mode ? "rate" : "aperture"; return false;
    }
    if (ciuki_agp_drm_enable(gl3d_agp.mode)) {
        if (ciuki_agp_drm_release) (void)ciuki_agp_drm_release();
        gl3d_agp.reason = "enable"; return false;
    }
    klog("[3d] i740 agp mode=%08x rate=%ux agp_rate=%s bridge=%08x device=%08x aperture=%08x bytes=%u ram_pages=%u allowed=%u texture_bytes=%u",
         gl3d_agp.mode, gl3d_agp.mode & 2u ? 2u : 1u, system_agp_rate_name(system_agp_force_1x() ? SYSTEM_AGP_RATE_1X : SYSTEM_AGP_RATE_AUTO),
         info.mode, info.device_mode, info.aperture_base,
         info.aperture_bytes, pmm_total_usable(), info.memory_allowed, gl3d_agp.bytes);
    gl3d_agp.up = true; gl3d_agp.reason = "on";
    return true;
}
/* After the idle proof only: the chip fetches no texture any more. */
static void gl3d_agp_put(void)
{
    if (gl3d_agp.committed || gl3d_agp.open)
        klog("[3d] i740 agp release committed=%u peak=%u", gl3d_agp.committed, gl3d_agp.peak);
    for (unsigned i = 0; i < GL3D_AGP_CHUNKS; ++i) {
        if (gl3d_agp.handle[i] && ciuki_agp_drm_free) (void)ciuki_agp_drm_free(gl3d_agp.handle[i]);
        gl3d_agp.handle[i] = 0; gl3d_agp.checked[i] = false;
    }
    gl3d_agp.committed = 0; gl3d_agp.peak = 0; gl3d_agp.last = 0; gl3d_agp.open = false;
}
/* _GARTCommit of one piece: pages allocated and bound at their place in the
 * window, so the bus address the client computed from the range base holds. */
static int gl3d_agp_commit(unsigned piece)
{
    uint32_t handle = 0, bus = 0, want = gl3d_agp.aperture + piece * I740_AGP_COMMIT_BYTES;
    if (gl3d_agp.handle[piece]) return 0;
    if (ciuki_agp_drm_alloc(I740_AGP_COMMIT_BYTES, &handle)) return -ENOMEM;
    if (ciuki_agp_drm_bind(handle, piece * I740_AGP_COMMIT_BYTES, &bus) || bus != want) {
        (void)ciuki_agp_drm_free(handle); return -EIO;
    }
    gl3d_agp.handle[piece] = handle; gl3d_agp.checked[piece] = false; gl3d_agp.last = handle;
    if (++gl3d_agp.committed > gl3d_agp.peak) gl3d_agp.peak = gl3d_agp.committed;
    return 0;
}
/* Before a stream: every piece committed since the last stream is bound and
 * pinned, and no CPU write is unpublished (one handle answers that for all). */
static int gl3d_agp_ready(void)
{
    for (unsigned i = 0; i < GL3D_AGP_CHUNKS; ++i)
        if (gl3d_agp.handle[i] && !gl3d_agp.checked[i]) {
            if (ciuki_agp_ready(gl3d_agp.handle[i])) return -EIO;
            gl3d_agp.checked[i] = true;
        }
    return gl3d_agp.last && ciuki_agp_ready(gl3d_agp.last) ? -EIO : 0;
}
/* CIUKI_DRM_AGP_TEXTURE: writes commit the pieces they touch; reads of a piece
 * never written return zeros (no commit). */
static int gl3d_agp_transfer(unsigned offset, void *buffer, unsigned bytes, bool write)
{
    uint8_t *data = buffer;
    while (bytes) {
        unsigned piece = offset / I740_AGP_COMMIT_BYTES, at = offset % I740_AGP_COMMIT_BYTES;
        unsigned n = I740_AGP_COMMIT_BYTES - at < bytes ? I740_AGP_COMMIT_BYTES - at : bytes;
        int e = 0;
        if (write && !gl3d_agp.handle[piece]) e = gl3d_agp_commit(piece);
        if (!e && gl3d_agp.handle[piece])
            e = write ? ciuki_agp_write(gl3d_agp.handle[piece], at, data, n)
                      : ciuki_agp_read(gl3d_agp.handle[piece], at, data, n);
        else if (!e) memset(data, 0, n);
        if (e) return e;
        data += n; offset += n; bytes -= n;
    }
    return 0;
}
/* The kernel's batch run and fence page: pinned for the device while it may fetch. */
static void gl3d_dma_put(void)
{
    if (!gl3d_dma.cpu) return;
    if (gl3d_dma.pin.ticket && mm_unpin) (void)mm_unpin(&gl3d_dma.pin, gl3d_dma.pin.generation);
    for (unsigned i = 0; i < GL3D_DMA_PAGES; ++i) mm_free(gl3d_dma.phys + i * 4096u, MM_DMA);
    gl3d_dma.phys = 0; gl3d_dma.cpu = 0; gl3d_dma.pin = (struct mm_pin){0};
}
static int gl3d_dma_get(uint32_t generation)
{
    uint32_t phys;
    if (gl3d_dma.cpu) return 0;
    if (!mm_pin || !mm_unpin) return -ENOMEM;
    phys = pmm_alloc_contig(GL3D_DMA_PAGES);
    if (!phys) return -ENOMEM;
    mm_claim(phys, GL3D_DMA_PAGES, MM_DMA);
    gl3d_dma.phys = phys; gl3d_dma.cpu = GL3D_P2V(phys);
    gl3d_dma.pin = (struct mm_pin){.generation = generation, .first_pfn = phys / 4096u, .pages = GL3D_DMA_PAGES,
        .address_mask = UINT32_MAX, .alignment = 4096, .direction = MM_PIN_BIDIRECTIONAL};
    if (mm_pin(&gl3d_dma.pin)) { gl3d_dma.pin.ticket = 0; gl3d_dma_put(); return -ENOMEM; }
    memset(gl3d_dma.cpu, 0, GL3D_DMA_PAGES * 4096u);
    return 0;
}
/* The same retained I/O the 2D owner uses: the platform's lease-checked
 * register transport (the DDX's own physical_read/physical_write) and the
 * DDX's idle proof. */
static uint8_t gl3d_read8(void *c, uint32_t off)
{
    struct i740_platform *p = &owner->ddx.platform;
    uint32_t v = 0xffu;
    (void)c;
    if (off >= I740_REGISTER_BYTES || p->services.physical_read(p, p->pci.bar[1] + off, 8, &v)) return 0xffu;
    return (uint8_t)v;
}
static void gl3d_write32(void *c, uint32_t off, uint32_t v)
{
    struct i740_platform *p = &owner->ddx.platform;
    (void)c;
    if (off <= I740_REGISTER_BYTES - 4u) (void)p->services.physical_write(p, p->pci.bar[1] + off, 32, v);
}
static uint64_t gl3d_now(void *c) { (void)c; return owner->ddx.platform.services.now_us(&owner->ddx.platform); }
static void gl3d_pause(void *c) { (void)c; owner->ddx.platform.services.delay_us(&owner->ddx.platform, 2); }
static int gl3d_idle(void *c)
{
    (void)c;
    return owner->ddx.port && i740_platform_live(&owner->ddx.platform) ? i740_port_idle(owner->ddx.port) : -EIO;
}
/* The uniprocessor cache write-back before the chip fetches system memory
 * (as i810_dma_publish and asm/agp.h flush_agp_cache); the fence is read after
 * the same write-back, so a cached copy of the fence line cannot hide the store. */
static void gl3d_publish(void *c) { (void)c; GL3D_WBINVD(); }
static uint32_t gl3d_fence(void *c)
{ (void)c; GL3D_WBINVD(); return gl3d_rec ? *gl3d_rec->ops.batch.fence_cpu : 0; }
static int gl3d_copy(void *c, void *kernel, const void *client, unsigned bytes)
{
    (void)c;
    return gl3d_copy_scope && gl3d_copy_scope->copy_from ?
        gl3d_copy_scope->copy_from(gl3d_copy_scope->ctx, kernel, client, bytes) : -EFAULT;
}
/* The XFree86 2D path programs every BLT register in each packet (i740_accel.c),
 * so the hand-back is the engine's idle proof. */
static int gl3d_reset_graphics(void *c) { return gl3d_idle(c); }
static void gl3d_quarantine(void *c, const char *why) { (void)c; gl3d_reason = why; if (owner) (void)fault(&owner->native, why, -EIO); }
static int gl3d_end(void)
{
    if (gl3d_state() == I740_3D_CLOSED) return 0;
    int e = i740_3d_owner_revoke(gl3d_rec);
    if (!e) e = i740_3d_owner_restore2d(gl3d_rec);
    if (!e) e = i740_3d_owner_close(gl3d_rec);
    if (e) return e;
    /* The idle proof is done: the chip fetches neither the batch nor the textures. */
    gl3d_agp_put();
    gl3d_dma_put();
    gl3d_fence_floor = gl3d_rec->fence_seq;
    gl3d_client = (struct i740_3d_client){0};
    gl3d_reason = "closed";
    return 0;
}
static int gl3d_yield(void) { return gl3d_state() == I740_3D_CLOSED ? 0 : gl3d_end(); }
static int gl3d_yield_2d(void) { return gl3d_windowed() ? 0 : gl3d_yield(); }
/* Durable attempt marker of the 3D session (a hang of the chip in a stream must
 * not be retried by the next boot); file I/O never under the reservation. */
static int gl3d_marker_io(struct vfs *vfs, bool clear, bool *previous)
{
    const struct xddx_pci *x = &owner->ddx.platform.pci;
    return display_attempt_marker(vfs, "i740-3d", x->vendor, x->device, NULL, clear, previous, NULL);
}
int i740_3d_attempt_begin(struct vfs *vfs)
{
    bool previous = false;
    if (!vfs || !owner || gl3d_marker || gl3d_state() != I740_3D_CLOSED) return -EBUSY;
    if (!owner->ddx.port || !owner->native.ready || owner->native.quarantined) return -EOPNOTSUPP;
    int e = gl3d_marker_io(vfs, false, &previous);
    if (e || previous) { gl3d_reason = previous ? "previous_attempt" : "marker_unavailable"; return e ? e : -EIO; }
    gl3d_rec = kpages_alloc(sizeof(*gl3d_rec));
    if (!gl3d_rec) { bool cleared = false; (void)gl3d_marker_io(vfs, true, &cleared); return -ENOMEM; }
    gl3d_rec->last_generation = gl3d_floor;
    gl3d_rec->fence_seq = gl3d_fence_floor;
    gl3d_marker = true;
    return 0;
}
int i740_3d_attempt_end(struct vfs *vfs)
{
    bool previous = false;
    if (!gl3d_marker) return 0;
    if (gl3d_state() != I740_3D_CLOSED) return -EBUSY;
    int e = gl3d_marker_io(vfs, true, &previous);
    if (e) return e;
    gl3d_marker = false;
    if (gl3d_rec) {
        gl3d_floor = gl3d_rec->last_generation; gl3d_fence_floor = gl3d_rec->fence_seq;
        kpages_free(gl3d_rec, sizeof(*gl3d_rec)); gl3d_rec = 0;
    }
    return 0;
}
static bool gl3d_scanout(const struct fb_device *f)
{
    return f->bpp == 16 && f->red_size == 5 && f->green_size == 6 && f->blue_size == 5 &&
        f->red_pos == 11 && f->green_pos == 5 && !f->blue_pos;
}
/* The lease layout (width 0) or, fx-i740win, a window drawable's (its client area of width x height). */
static int gl3d_plan(unsigned width, unsigned height, struct i740_3d_layout *out)
{
    if (!out) return -EINVAL;
    if (!owner || !owner->ddx.port || !owner->native.ready || owner->native.quarantined || owner->provider ||
        owner->published) return -EOPNOTSUPP;
    const struct fb_device *f = &owner->native.fb;
    uint32_t frame = (uint32_t)owner->ddx.platform.pci.bar0, end = i740_port_offscreen_end(owner->ddx.port);
    if (!gl3d_scanout(f) || f->phys < frame || !end) return -EOPNOTSUPP;
    bool agp = gl3d_agp_screen();
    /* QUERY plans with the aperture base; OPEN binds the range and reports its bus address. */
    uint32_t bus = gl3d_state() == I740_3D_OPEN ? gl3d_rec->layout.texture_bus : agp ? (gl3d_agp.aperture & ~4095u) : 0;
    if (width) {
        const struct i740_3d_screen screen = {.offset = f->phys - frame, .pitch = f->pitch, .width = f->width,
                                              .height = f->height};
        return i740_3d_plan_window(width, height, &screen, 16, end, owner->ddx.platform.vram, bus,
                                   agp ? gl3d_agp.bytes : 0, out);
    }
    return i740_3d_plan(f->width, f->height, 16, f->pitch, f->phys - frame, end, owner->ddx.platform.vram,
                        bus, agp ? gl3d_agp.bytes : 0, out);
}
int i740_3d_query(struct i740_3d_layout *out) { return gl3d_plan(0, 0, out); }
int i740_3d_query_window(unsigned width, unsigned height, struct i740_3d_layout *out)
{
    if (!width || !height) return -EOPNOTSUPP;
    return gl3d_plan(width, height, out);
}
bool i740_3d_available(uint32_t generation)
{
    return owner && generation && generation == owner->native.fb.generation && owner->native.ready &&
        !owner->native.quarantined && !owner->provider && !owner->published && gl3d_scanout(&owner->native.fb);
}
void i740_3d_bound_vfs(struct vfs **out) { *out = gl3d_vfs; }
int i740_3d_open(unsigned process, const struct i740_3d_client *client, unsigned window_width, unsigned window_height,
                 struct i740_3d_lease *out)
{
    struct i740_3d_layout l;
    unsigned generation = 0;
    if (!process || !client || !client->copy_from || !out || (window_width && !window_height)) return -EINVAL;
    if (gl3d_state() != I740_3D_CLOSED) return -EBUSY;
    if (!gl3d_marker || !gl3d_rec) return -EPERM; /* i740_3d_attempt_begin first */
    /* fx-gpuedges E1: the plan does not count the resident band; the presenter's
     * prepare step (i740_3d_drm.c) retired it. A band still held is refused, never
     * overlapped. */
    if (owner && owner->resident_end) return -EBUSY;
    int e = gl3d_plan(window_width, window_height, &l);
    if (e) return e;
    e = gl3d_idle(0);          /* the 3D owner takes the engine from here */
    if (!e) e = gl3d_dma_get(owner->native.fb.generation);
    if (e) return e;
    /* _GARTReserve: the window is the session's; pages come on first write. */
    if (gl3d_agp.up) gl3d_agp.open = true;
    if (!gl3d_agp.up) {
        /* Bus mastering for the batch fetch without an agpgart bring-up. */
        struct ciuki_agp_pci requester;
        gl3d_requester(&owner->ddx.platform.pci, &requester);
        if (ciuki_agp_pci_master) (void)ciuki_agp_pci_master(&requester);
    }
    struct i740_3d_owner_ops ops = {.ctx = 0,
        .io = {.ctx = 0, .read8 = gl3d_read8, .write32 = gl3d_write32, .now_us = gl3d_now, .idle = gl3d_idle,
               .publish = gl3d_publish, .fence = gl3d_fence, .pause = gl3d_pause},
        .batch = {.cpu = gl3d_dma.cpu, .bus = gl3d_dma.phys,
                  .fence_cpu = (volatile uint32_t *)(gl3d_dma.cpu + I740_3D_BATCH_BYTES / 4u),
                  .fence_bus = gl3d_dma.phys + I740_3D_BATCH_BYTES},
        .copy_from = gl3d_copy, .reset_graphics = gl3d_reset_graphics, .quarantine = gl3d_quarantine};
    e = i740_3d_owner_open(gl3d_rec, &l, &ops, process, &generation);
    if (e) { gl3d_agp_put(); gl3d_dma_put(); return e; }
    gl3d_client = *client;
    gl3d_reason = "open";
    out->layout = l; out->generation = generation;
    return 0;
}
static int gl3d_check(unsigned process, unsigned generation)
{
    if (gl3d_state() != I740_3D_OPEN) return -ESTALE;
    if (process != gl3d_rec->client || generation != gl3d_rec->generation) return -EPERM;
    if (!owner->native.ready || owner->native.quarantined || gl3d_rec->quarantined) return -EIO;
    return 0;
}
int i740_3d_submit(unsigned process, unsigned generation, const void *words, unsigned dwords)
{
    int e = gl3d_state() != I740_3D_OPEN ? -ESTALE : !owner->native.ready || owner->native.quarantined ? -EIO : 0;
    if (e) return e;
    /* Textures the CPU wrote reach memory before the chip may fetch them. */
    /* (every CPU write went through ciuki_agp_write, which writes the caches back) */
    if (gl3d_agp.open && gl3d_agp_ready()) return -EIO;
    gl3d_copy_scope = &gl3d_client;
    e = i740_3d_owner_submit(gl3d_rec, process, generation, words, dwords);
    gl3d_copy_scope = 0;
    return e;
}
int i740_3d_close(unsigned process, unsigned generation)
{
    if (gl3d_state() == I740_3D_CLOSED) return 0;
    if (process != gl3d_rec->client || (gl3d_rec->generation && generation != gl3d_rec->generation)) return -EPERM;
    return gl3d_end();
}
int i740_3d_enter(uint32_t generation)
{
    gl3d_entering = task_current();
    int e = fbdev_render3d_enter(generation);
    gl3d_entering = 0;
    return e;
}
void i740_3d_leave(void) { fbdev_render3d_leave(); }
int i740_3d_transfer(unsigned process, unsigned generation, unsigned region, unsigned offset,
                     void *buffer, unsigned bytes, bool write)
{
    const struct i740_3d_layout *l;
    int e = gl3d_check(process, generation);
    if (e) return e;
    l = &gl3d_rec->layout;
    if (!buffer || !bytes || bytes > 65536u) return -EINVAL;
    if (region == CIUKI_DRM_AGP_TEXTURE) {
        if (!gl3d_agp.open || offset > l->texture_bytes || bytes > l->texture_bytes - offset) return -EINVAL;
        /* The engine may be reading textures of the last stream: it is idle after
         * every stream (i740_3d_execute's proof), so a CPU write cannot race it. */
        return gl3d_agp_transfer(offset, buffer, bytes, write);
    }
    unsigned base, row = l->width * 2u, total = row * l->height;
    switch (region) {
    case CIUKI_DRM_FRONT: base = l->front; break;
    case CIUKI_DRM_BACK: base = l->back; break;
    case CIUKI_DRM_DEPTH: base = l->depth; break;
    default: return -EINVAL;
    }
    if (((offset | bytes) & 1u) || offset > total || bytes > total - offset) return -EINVAL;
    if (!i740_platform_live(&owner->ddx.platform) || !owner->ddx.platform.frame) return -EIO;
    e = gl3d_idle(0);
    if (e) return e;
    volatile uint8_t *vram = owner->ddx.platform.frame;
    uint8_t *data = buffer;
    /* Packed rows of width*2 bytes onto the planes' pitch (sdk/mesa/device.c spans). */
    for (unsigned n = 0; n < bytes;) {
        unsigned at = offset + n, y = at / row, x = at % row, run = row - x;
        if (run > bytes - n) run = bytes - n;
        volatile uint8_t *v = vram + base + y * l->pitch + x;
        if (base + y * l->pitch + x + run > l->local_bytes) return -EIO;
        if (write) for (unsigned i = 0; i < run; ++i) v[i] = data[n + i];
        else for (unsigned i = 0; i < run; ++i) data[n + i] = v[i];
        n += run;
    }
    if (write) owner->native.io.drain(owner->native.io.ctx);
    return 0;
}
int i740_3d_idle(unsigned process, unsigned generation)
{
    int e = gl3d_check(process, generation);
    return e ? e : gl3d_idle(0);
}
static int kernel_copy(void *c, void *kernel, const void *client, unsigned bytes)
{ (void)c; memcpy(kernel, client, bytes); return 0; }
int i740_3d_present_plane(unsigned process, unsigned generation, unsigned plane)
{
    int e = gl3d_check(process, generation);
    if (e) return e;
    if (gl3d_rec->layout.windowed) return -EOPNOTSUPP;  /* fx-i740win: a window's frame reaches the screen by its present */
    if (plane == CIUKI_DRM_FRONT) return gl3d_idle(0); /* the front plane is the scanout */
    if (plane != CIUKI_DRM_BACK) return -EINVAL;
    /* The client's own swap packet (docs: 2D packet; C:swap), built by the kernel
     * and taken through the same verifier and batch path. */
    const struct i740_3d_layout *l = &gl3d_rec->layout;
    const uint32_t words[14] = {I740_3D_FLUSH, I740_3D_BLT, (l->pitch << 16) | l->pitch, 0, 0, 0, I740_3D_BLT_COPY,
        0, l->back, l->front, 0, 0, (l->height << 16) | (l->width * 2u), I740_3D_FLUSH};
    static const struct i740_3d_client kernel_scope = {.ctx = 0, .copy_from = kernel_copy};
    gl3d_copy_scope = &kernel_scope;
    e = i740_3d_owner_submit(gl3d_rec, process, generation, words, 14);
    gl3d_copy_scope = 0;
    return e;
}
/* fx-i740win: the window present (gl3d.h). The screen the caller placed the boxes on must be the scanout this
 * session was planned on (a mode change ends the session before the screen changes; another generation is not this
 * session's screen). The copy itself is the owner's (i740_3d_owner_present_window): checked, executed from the batch
 * buffers up to the fence and the idle proof; nothing reaches the chip when it refuses. */
int i740_3d_present_window(unsigned process, unsigned generation, unsigned plane, const struct fb_device *fb,
                           const int32_t (*boxes)[4], unsigned count, int32_t origin_x, int32_t origin_y)
{
    int e = gl3d_check(process, generation);
    if (e) return e;
    const struct i740_3d_layout *l = &gl3d_rec->layout;
    const struct fb_device *f = &owner->native.fb;
    if (!l->windowed) return -EOPNOTSUPP;
    if (!fb || fb->generation != f->generation) return -EOPNOTSUPP;
    if (!gl3d_scanout(fb) || fb->phys != f->phys || fb->pitch != l->screen.pitch || fb->width != l->screen.width ||
        fb->height != l->screen.height) return -EINVAL;
    if (!i740_platform_live(&owner->ddx.platform)) return -EIO;
    return i740_3d_owner_present_window(gl3d_rec, process, generation, plane, boxes, count, origin_x, origin_y);
}
/* attempt_retire (display_driver.h): the runtime marker of a session a mode change
 * or the client's death closed while the presenter was held. */
static int i740_attempt_retire(struct vfs *vfs)
{
    if (!gl3d_marker || gl3d_state() != I740_3D_CLOSED || !owner || owner->native.quarantined) return 0;
    return i740_3d_attempt_end(vfs);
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
        .capabilities=caps,.cpu_ready=gl3d_cpu_ready,.set_pause=video_pause,.dpms=dpms,
        .offscreen=offscreen,.write_rect=write_rect,.flip=flip,.wait_vblank=wait_vblank,
        .panic_home=panic_home,.resident_release=resident_release};
}
static const struct accel_ops *start(const struct fb_device *f,struct vfs *vfs)
{
    gl3d_vfs=vfs; /* the volume the 3D session's marker steps use (outside the presenter) */
    struct i740_owner *o=bind();if(!o)return NULL;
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
static void record(void)
{
    static const char *logged_reason,*logged_agp;
    if(!owner)return;
    video_record(&owner->native);
    /* fx-i740 round 3: the 3D session's state, once per change. */
    if(gl3d_reason!=logged_reason || gl3d_agp.reason!=logged_agp) {
        klog("[3d] i740 session=%s agp=%s texture_bytes=%u",gl3d_reason,gl3d_agp.reason?gl3d_agp.reason:"untried",
             gl3d_agp.up?gl3d_agp.bytes:0u);
        logged_reason=gl3d_reason;logged_agp=gl3d_agp.reason;
    }
}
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
    if(o->provider || gl3d_state()!=I740_3D_CLOSED)return -EBUSY;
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
    if(owner && owner->published){
        /* fx-modeseam round 2: adopt only the presenter's next change lease of the frame fbdev
         * committed after this publication (fbdev_change_begin: not presented, quiescing, a new
         * claim); any other call is refused before the DDX reacquires anything. */
        const struct fb_device *f=fbdev_get();
        if(!f || f->present || f->phys!=owner->borrowed.phys ||
           (f->handle==owner->borrowed.handle && f->generation==owner->borrowed.generation))return -EIO;
        struct fb_device kept=owner->borrowed;
        owner->borrowed.handle=f->handle;owner->borrowed.generation=f->generation;
        if(!frame_leased()){owner->borrowed=kept;return -EIO;}
        int e=i740_ddx_reacquire(&owner->ddx,&owner->adapter,f,true);
        if(e)return e;
        owner->published=false;
    }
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
    .attempt_begin=begin,.attempt_end=end,.attempt_failed=failed,.attempt_retire=i740_attempt_retire,.record=record,.quarantine=quarantine,.summary=summary,.snapshot=snapshot,
    .modes=&modes,.mode_adapter=probe,.cursor_test=video_cursor_test,.render3d=&render_family};

/* The display class has stopped the engine, destroyed its X server run and
 * returned the firmware display before module exit. Retain all state if any
 * claim, borrowed frame or port remains; core's retained-reference scan then
 * quarantines the module instead of freeing live resources. */
void i740_module_release(void)
{
    if (!owner || owner->native.touched || owner->provider || owner->published ||
        owner->ddx.port || owner->ddx.platform.acquired || gl3d_rec || gl3d_dma.cpu || gl3d_agp.open || gl3d_agp.committed) return;
    struct i740_platform *p=&owner->ddx.platform;
    for (unsigned i=0;i<I740_LEASES;i++) if (p->initialized && p->handle[i]>=0) return;
    if (p->register_window) vmm_release_mmio(p->register_window,I740_REGISTER_BYTES);
    if (p->frame_window) vmm_release_mmio(p->frame_window,16u*1024u*1024u);
    if (p->font_window) vmm_release_mmio(p->font_window,I740_FONT_BYTES);
    xddx_pool_trim(&p->pool);
    kpages_free(owner,sizeof(*owner)); owner=NULL;
}
