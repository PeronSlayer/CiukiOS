#include <ciuki/kpages.h>
#include <ciuki/boot_buffers.h>
/* F5-08: revocable present capability; no framebuffer mapping or BIOS authority.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/display.h>
#include <ciuki/present_abi.h>
#include <ciuki/supervisor.h>
#include <ciuki/win32.h>
#include <ciuki/selftest.h>
#include <ciuki/fbdev.h>
#include <ciuki/mtrr.h>
#include <ciuki/timing.h>
#include "../vm/vga_presenter.h"
#include "lease_perf.h"
#include <ciuki/session_events.h>
#include <ciuki/display_driver.h>
#include <ciuki/dos_video_modes.h>
#include <ciuki/pointer_track.h>   /* fx-hlcursor: the tracker's counters in the lease record */
extern void w32_paint_store(struct proc_thread *,uint64_t,bool) __attribute__((weak));
/* fx-gtamenu: a granted lease ends a secdrv program's protection-trace window
 * (proc/win32/diagnostics.c); host lease harnesses link no Win32 layer. */
extern void w32_trace_lease(uint32_t) __attribute__((weak));
extern bool w32_service_desktop_client(struct process *, uint32_t);
extern bool channel_connected(const struct process *, const struct process *);
/* f7-14: a Win32 client holds a desktop service link; a native client holds
 * a channel with the desktop (libdeskui). Both may be granted the lease. */
static bool present_client(struct process *desktop, uint32_t pid)
{
    struct process *p=proc_find(pid);
    if (!p || p->state!=PROC_LIVE || !desktop) return false;
    if (p->personality==PROC_WIN32) return w32_service_desktop_client(desktop,pid);
    return p->personality==PROC_NATIVE && desktop->pid==supervisor_desktop_pid() &&
        desktop->state==PROC_LIVE && channel_connected(desktop,p);
}

/* Lock order: lease -> framebuffer presenter. Mode transactions NEVER hold
 * either mutex across firmware. transfer excludes all new operations there.
 * fx-5 follow-up: the presenter lives in drivers/fbdev.c, so the lease is an
 * outer level rather than an address that only the link order puts below it. */
static struct kmutex lease_lock = KMUTEX_CLASS("display.lease", KMUTEX_LEVEL_OUTER);
static bool active, transfer, composing, blacked; /* held mode, desktop presentation authority */
static uint64_t black_deadline;
/* fx-modeseam round 2 (L4): kernel watchdog margin past the desktop's grace. */
#define BLACK_WATCHDOG_MARGIN_MS 500u
/* fx-modeseam round 2 (L3): bounded wait for an in-flight frame/DAC load. */
#define REPLACE_BUSY_WAIT_MS 50u
/* Invalid presentation and unfinished desktop restoration are separate states.
 * Keep the tuple across a failed restore; a retry must never become EACCES. */
static bool restore_pending;
static int compose_colormap(unsigned);
#pragma weak grants_display_busy
static unsigned restore_attempts;
static bool restore_transient(int error)
{
    return error==-ETIMEDOUT || error==-EAGAIN || error==-EINTR || error==-EBUSY;
}
static uint64_t restore_retry_after;
/* fx-sessionr2 (fx-shutdownfix gap 3): a restore whose desktop has exited
 * (reaped: proc_find fails, or no longer the supervisor's desktop) used to
 * answer -ESRCH/-EPERM and retry every second for ever. restore_pending
 * kept display_present_active() true, grants.c user_draining() never
 * cleared, and a closing session's console fence never completed: Log Off
 * stayed on "Logging off". Windows 98 ends a DirectDraw exclusive mode with
 * its owner (the display returns to the registry mode when the owning
 * process or its desktop goes away). The kernel now returns the display
 * itself (display_return_orphaned).
 * fx-sessionr3 (review finding 3, contract "A failed fence keeps a neutral
 * kernel-owned screen"): the lease is released only when that return has
 * proven a neutral picture on the real screen (display.c: the desktop or a
 * safe firmware mode painted black and read back, or VGA text with the
 * kernel's notice read back). Every failure, hard or transient, keeps the
 * lease and with it the suspended grants and the closing session's fence:
 * the screen stays the kernel's and no later owner draws over the game's
 * last frame. It retries every second for ORPHAN_ATTEMPTS attempts, then
 * every ORPHAN_SLOW_MS. The old desktop's mode is the target only while no
 * later desktop is registered; otherwise the return programs no desktop
 * mode at all (mode 0: safe mode or text). */
#pragma weak display_return_orphaned /* host lease harnesses link no display.c */
#define ORPHAN_ATTEMPTS 3u
#define ORPHAN_SLOW_MS 5000u
static uint64_t orphan_since;
static unsigned orphan_attempts;
static uint32_t retired_holder;
static uint32_t holder, desktop_pid, token, fb_generation, scale;
static uint16_t saved_mode;
static struct ciuki_present_surface layout;
static uint32_t palette[256];
static struct ciuki_present_gamma gamma;
/* fx-ddraw8: a palettised (INDEX8) lease on an 8-bpp mode is the Windows 98
 * 8-bit primary: the program's indices are the scanout's indices and
 * IDirectDrawPalette::SetEntries loads the DAC (DirectX 6 SDK,
 * IDirectDrawSurface::SetPalette "on a primary surface ... the palette of
 * the display hardware"; xf86cmap.c LoadPalette for a PseudoColor screen).
 * Frames then pass the indices through the fbdev index encoding unchanged
 * (index_identity, under lease_lock) and the palette goes to the video BIOS
 * (biosvm_video_palette, VBE 4F09h). The RGB332 quantisation through the
 * desktop palette is kept only for direct-colour sources on 8-bpp modes. */
static uint32_t index_identity[256];
static int palette_result=1; /* last DAC load result of this lease (1: none) */
/* fx-d3dsav round 2 (lead decision 4): the lease's device gamma ramp is in
 * the display hardware (W32_DISPLAY_GAMMA_HARDWARE, display_present_gamma):
 * CPU frames of this lease are no longer corrected in software, so GPU and
 * CPU frames show the same ramp once. gamma_result: the last hardware load
 * result of this lease (1: none), for one record per outcome. */
static bool gamma_hw;
static uint8_t gamma_dac[1024]; /* last successfully installed hardware ramp */
static int gamma_result=1;
extern int biosvm_video_palette(unsigned, unsigned, const uint8_t *) __attribute__((weak));
extern unsigned biosvm_video_dac_bits(void) __attribute__((weak));
/* fx-ddraw8b: the route of the DAC load (display.c): the native provider's
 * registers for a lease it set, VBE 4F09h for a BIOS lease. Weak: the host
 * lease harnesses link no display.c and keep the VBE route. */
#pragma weak display_present_palette
#pragma weak display_present_dac_bits
#pragma weak display_present_gamma
/* fx-ddraw8b: one DAC loader at a time. A SetEntries that arrives while a
 * load runs only widens the dirty range; the running loader takes it on its
 * next pass, from the current table. Loads therefore reach the DAC in
 * update order, the last table always reaches it (round 1 left two
 * concurrent callers free to load out of order), and a burst of calls
 * collapses into fewer loads. Under lease_lock. */
static unsigned dac_dirty_first=256, dac_dirty_end;
static bool dac_loading;
static uint32_t dac_loads; /* DAC loads of this lease (host model, records) */
/* fx-gamesquit item 5 (trial upd12n, Worms Armageddon intro shot): the
 * colours the DAC shows for an indexed lease, XRGB8888 per index, for the
 * screen read-backs. The scanout of an INDEX8 lease holds the program's
 * indices; the capture expanded them through the fbdev RGB332 index encoding
 * (the desktop's system palette), so every 8-bit game screenshot came out as
 * colour noise. The grant starts from the palette the mode transaction
 * installed (the system palette, which that encoding describes); each
 * successful DAC load then overwrites its entries with the bytes it sent
 * (after gamma), in load order: what the panel shows, not the program's
 * pending table. Under lease_lock. */
static uint32_t dac_shown[256];
static unsigned capture_component(uint32_t value, unsigned bits)
{
    if (bits==5) return (value<<3)|(value>>2);
    if (bits==6) return (value<<2)|(value>>4);
    return value*255/((1u<<bits)-1);
}
/* fx-gamesquit round 3 (lead decision 3): an 8-bit component as a DAC of
 * `bits` precision shows it. Both loaders scale it to the DAC's six
 * significant bits with rounding, (c*63+127)/255 (s3savage platform.c
 * load_indexed/dac_scale, vesa ddx.c vesa_ddx_palette); the VGA DAC turns a
 * 6-bit value into one of 64 levels per gun (18-bit colour, 6 bits per
 * channel), which the read-back reports as the 8-bit value of the same
 * level by bit replication, (v<<2)|(v>>4) (0 -> 0, 63 -> 255; within one
 * step of v*255/63: the expansion the VGA window presenter, vga_presenter.c
 * pack, and the RGB565 read-back already use). 8 (or unknown) keeps the byte. */
static unsigned dac_component_shown(unsigned c, unsigned bits)
{
    if (bits!=6) return c&255u;
    return capture_component((c*63u+127u)/255u,6);
}
static uint32_t dac_entry_shown(const uint8_t *bgr0, unsigned bits)
{
    return (uint32_t)dac_component_shown(bgr0[2],bits)<<16 | (uint32_t)dac_component_shown(bgr0[1],bits)<<8 |
        dac_component_shown(bgr0[0],bits);
}
/* A native pixel value through the mode's colour masks, as XRGB8888. */
static uint32_t capture_masked(const struct fb_device *f, uint32_t v)
{
    unsigned r=capture_component((v>>f->red_pos)&((1u<<f->red_size)-1),f->red_size);
    unsigned g=capture_component((v>>f->green_pos)&((1u<<f->green_size)-1),f->green_size);
    unsigned bl=capture_component((v>>f->blue_pos)&((1u<<f->blue_size)-1),f->blue_size);
    return (r<<16)|(g<<8)|bl;
}
static bool lease_indexed(const struct ciuki_present_surface *s, const struct fb_device *f)
{
    return s->format==CIUKI_PRESENT_INDEX8 && f->bpp==8;
}
/* RGB values that the 8-bpp layout's channel encoding maps back to index i. */
static void indexed_identity(const struct fb_device *f, uint32_t out[256])
{
    for (unsigned i=0;i<256;i++) {
        unsigned r=(i>>f->red_pos)&((1u<<f->red_size)-1u), g=(i>>f->green_pos)&((1u<<f->green_size)-1u),
            b=(i>>f->blue_pos)&((1u<<f->blue_size)-1u);
        out[i]=(uint32_t)(r<<(8-f->red_size))<<16 | (uint32_t)(g<<(8-f->green_size))<<8 | (b<<(8-f->blue_size));
    }
}
static uint64_t next_frame;
static bool frame_running;
static bool awaiting_first_frame;
static uint64_t first_frame_deadline;
/* fx-q3vise: the grant's tick, for the first frame's record. On the T23
 * (image 6c3b7800) a Quake III lease was granted and the log ended three
 * seconds later with no trace of whether any frame had reached the panel. */
static uint64_t granted_ticks;
static void first_frame_record(uint32_t pid, uint32_t lease, const char *path)
{
    klog("[display] present_lease=first-frame pid=%u token=%u ms=%llu path=%s",
         pid,lease,(unsigned long long)(g_ticks-granted_ticks),path);
}
/* fx-q3native item 3: one record per lease naming how its first GPU frame
 * reached the screen. blit: an engine copy inside VRAM to the leased scanout
 * (render3d_scanout, or the DRM client's present: Mesa savageSwapBuffers'
 * SAVAGE_CMD_SWAP then the copy to the scanout); copy: the frame was read
 * back from VRAM and written by the CPU, with the reason the direct path was
 * refused. Decided under lease_lock, logged after it. */
static bool method_recorded;
struct method_record { const char *method, *reason; uint32_t pid, token, generation; int error; };
static bool method_take(struct method_record *out, const char *method, const char *reason,
                        uint32_t pid, int error)
{
    if (method_recorded || !active) return false;
    method_recorded=true;
    *out=(struct method_record){method,reason,pid,token,fb_generation,error};
    return true;
}
static void method_log(const struct method_record *m)
{
    klog("[3d] present method=%s reason=%s pid=%u token=%u generation=%u error=%d",
         m->method,m->reason,m->pid,m->token,m->generation,m->error);
}

/* fx-swpresent: the CPU copy present works in bands of whole native rows.
 * acc-quake3 61ad9735 (beta-img10, TCG) measured 290-305 ms per 640x480x32
 * Display call, ~200 ms of it kernel CPU: frame() made 1,440 tiles of 256
 * pixels, each with its own ua_read, lease and presenter hold, per-pixel byte
 * conversion and one volatile byte store per framebuffer byte.
 * A band is at most FBDEV_NATIVE_BAND_BYTES of native rows: one user read per
 * contiguous source run, one table-driven conversion pass (none beyond
 * clearing X for XRGB8888 on x8r8g8b8 with identity gamma, where the source
 * is read straight into the band), then one lease hold spanning one
 * presenter hold and one rep movsd write. Between bands the frame yields
 * with no lock held (R1 of win98-class-resource-management.md).
 * The buffers belong to the frame_running owner: frame() and the
 * render3d CPU copy exclude each other through that flag. */
static uint8_t *band_source, *band_native;
int display_bands_reserve(void)
{
    if (band_source) return 0;
    uint8_t *storage=kpages_alloc(2u*FBDEV_NATIVE_BAND_BYTES);
    if (!storage) return -ENOMEM;
    band_source=storage;band_native=storage+FBDEV_NATIVE_BAND_BYTES;
    return 0;
}
static struct cvp_surface_lut band_lut;
/* The next copy frame covers the whole surface and its borders whatever its
 * damage: set by a grant and by PALETTE/GAMMA, cleared by a complete frame. */
static bool whole_frame;
/* fx-hlblack2: resident storage began while a RAM page flip was running:
 * row 0 is shown again and may be a frame old. Only a whole RAM FRAME ends
 * it (a resident SHOW ends whole_frame, but shows whatever its consumers
 * wrote, not the program's RAM picture). */
static bool flip_stale;
struct band_plan {
    struct ciuki_present_surface s;
    cvp_format fmt;
    unsigned n, ox, oy, w, h, x0, y0, x1, y1, band_rows;
    uint32_t stride, bytes, reads, bands;
    struct uaddr *memory;
    uint32_t address;
    const uint8_t *pixels;
    /* fx-hlplay round 3: the frame's pinned rows, read in place (scale 1,
     * pixel-aligned address and pitch); NULL reads them with ua_read. */
    const struct ua_pin *pin;
};
static cvp_format band_format(const struct fb_device *f)
{
    return (cvp_format){.pitch=f->pitch,.width=(uint16_t)f->width,.height=(uint16_t)f->height,
        .bytes=f->bpp/8,.red_size=f->red_size,.red_pos=f->red_pos,.green_size=f->green_size,
        .green_pos=f->green_pos,.blue_size=f->blue_size,.blue_pos=f->blue_pos};
}
/* damage: source rectangle x,y,w,h, or NULL for the whole native screen. */
static void band_plan_init(struct band_plan *b, const struct ciuki_present_surface *s,
                           const struct fb_device *f, unsigned n, const unsigned *damage)
{
    *b=(struct band_plan){.s=*s,.fmt=band_format(f),.n=n};
    b->w=s->width*n; b->h=s->height*n; b->ox=(f->width-b->w)/2; b->oy=(f->height-b->h)/2;
    if (damage) {
        b->x0=b->ox+damage[0]*n; b->x1=b->ox+(damage[0]+damage[2])*n;
        b->y0=b->oy+damage[1]*n; b->y1=b->oy+(damage[1]+damage[3])*n;
    } else { b->x1=f->width; b->y1=f->height; }
    b->stride=((b->x1-b->x0)*b->fmt.bytes+3u)&~3u;
    /* Native rows per band, and no more source rows than band_source holds:
     * rows <= k*n reads at most k source rows. */
    unsigned k=FBDEV_NATIVE_BAND_BYTES/(s->width*cvp_surface_bytes(s->format));
    b->band_rows=FBDEV_NATIVE_BAND_BYTES/b->stride;
    if (b->band_rows>k*n) b->band_rows=k*n;
}
static int band_read(struct band_plan *b, uint8_t *dst, uint32_t offset, uint32_t bytes)
{
    b->reads++;
    return ua_read(b->memory,dst,b->address+offset,bytes);
}
/* fx-hlplay round 4: BYTES pinned user bytes from VA: in place when they
 * lie in one page, else gathered into BOUNCE (which holds a row). NULL when
 * a page is outside the pin. Never yields. Weak: see frame_direct below. */
#pragma weak ua_pinned_view
static const uint8_t *pinned_run(const struct band_plan *b, uint32_t va, uint32_t bytes, uint8_t *bounce)
{
    uint32_t got=0;
    const uint8_t *p=ua_pinned_view(b->memory,b->pin,va,&got);
    if (!p) return 0;
    if (got>=bytes) return p;
    for (uint32_t at=0;at<bytes;) {
        if (at) p=ua_pinned_view(b->memory,b->pin,va+at,&got);
        if (!p || !got) return 0;
        if (got>bytes-at) got=bytes-at;
        memcpy(bounce+at,p,got);
        at+=got;
    }
    return bounce;
}
/* Native rows [y, y+rows) x [x0, x1) into band_native; may yield in ua_read. */
static int band_fill(struct band_plan *b, unsigned y, unsigned rows)
{
    if (!band_native) return -ENOMEM;
    unsigned fb=b->fmt.bytes, span=(b->x1-b->x0)*fb;
    unsigned l=b->x0>b->ox ? b->x0 : b->ox, r=b->x1<b->ox+b->w ? b->x1 : b->ox+b->w;
    unsigned ya=y>b->oy ? y : b->oy, yb=y+rows<b->oy+b->h ? y+rows : b->oy+b->h;
    bool visible=l<r && ya<yb;
    for (unsigned i=0;i<rows;i++) {
        uint8_t *row=band_native+i*b->stride;
        if (!visible || y+i<ya || y+i>=yb) memset(row,0,span);
        else {
            if (l>b->x0) memset(row,0,(l-b->x0)*fb);
            if (r<b->x1) memset(row+(r-b->x0)*fb,0,(b->x1-r)*fb);
        }
    }
    if (!visible) return 0;
    unsigned n=b->n, sb=cvp_surface_bytes(b->s.format), first=(l-b->ox)/n, count=(r-b->ox+n-1)/n-first;
    unsigned s0=(ya-b->oy)/n, s1=(yb-1-b->oy)/n+1, run=count*sb, pitch=b->s.pitch;
    int e=0;
    if (b->pin) {
        /* fx-hlplay round 3-4: convert straight from the pinned pages: no
         * ua_read into band_source. A source row that lies in one page is
         * converted where it is; one that crosses a page boundary (any
         * pitch, odd ones included) is gathered first into band_source,
         * a cached copy of one row. At scale 2-3 the n native rows of one
         * source row are converted once and copied. */
        uint32_t last_source=UINT32_MAX;
        uint8_t *last_row=0;
        unsigned out=(b->x1-l)*fb;
        for (unsigned yy=ya;yy<yb && !e;yy++) {
            uint8_t *row=band_native+(yy-y)*b->stride+(l-b->x0)*fb;
            uint32_t sy=(yy-b->oy)/n;
            if (sy==last_source && last_row) { memcpy(row,last_row,(r-l)*fb); continue; }
            const uint8_t *src=pinned_run(b,b->address+sy*pitch+first*sb,run,band_source);
            if (!src) { e=-EFAULT; break; }
            /* Same layout (exact): the bytes as they are (a flipped frame). */
            if (band_lut.exact && n==1) memcpy(row,src,run);
            else if (cvp_surface_convert(&band_lut,src,n,(l-b->ox)%n,r-l,row,out)) e=-EINVAL;
            last_source=sy; last_row=row;
        }
        return e;
    }
    if (!b->pixels && band_lut.identity && n==1) {
        /* Same format: the user rows land at their native place; the only
         * pass left is clearing X, in place. */
        uint8_t *dst=band_native+(ya-y)*b->stride+(l-b->x0)*4;
        if (b->stride==run && pitch==run) e=band_read(b,dst,s0*pitch+first*4,(s1-s0)*run);
        else for (unsigned k=s0;k<s1 && !e;k++) e=band_read(b,dst+(k-s0)*b->stride,k*pitch+first*4,run);
        for (unsigned k=s0;k<s1 && !e;k++) {
            uint8_t *row=dst+(k-s0)*b->stride;
            if (cvp_surface_convert(&band_lut,row,1,0,count,row,run)) e=-EINVAL;
        }
        return e;
    }
    const uint8_t *source; uint32_t source_pitch;
    if (b->pixels) { source=b->pixels+s0*pitch+first*sb; source_pitch=pitch; }
    else {
        if (pitch==run) e=band_read(b,band_source,s0*pitch,(s1-s0)*run);
        else for (unsigned k=s0;k<s1 && !e;k++) e=band_read(b,band_source+(k-s0)*run,k*pitch+first*sb,run);
        source=band_source; source_pitch=run;
    }
    for (unsigned yy=ya;yy<yb && !e;yy++) {
        uint8_t *row=band_native+(yy-y)*b->stride+(l-b->x0)*fb;
        if (cvp_surface_convert(&band_lut,source+((yy-b->oy)/n-s0)*source_pitch,n,(l-b->ox)%n,r-l,
            row,(b->x1-l)*fb)) e=-EINVAL;
    }
    return e;
}
/* fx-scperf round 2: the lease's frame cadence over the record's window
 * (the frames since the previous at=first/periodic record): intervals
 * between completed frames (min/avg/max, over20: intervals above 20 ms,
 * hist: <=17, <=20, <=34, <=50, >50 ms), FRAME calls that slept in the
 * pacing wait below (paced, the longest in ms) and calls refused busy
 * while another frame was in flight. Its own line: klog keeps 256 bytes. */
struct present_cadence {
    uint64_t last_cycles, last_ticks, gap_total_us;
    uint32_t gaps, gap_min_us, gap_max_us, over20, hist[5], paced, paced_max_ms, busy;
    bool have_last;
};
/* fx-swpresent evidence: [display] present at=first|periodic|revoke. us is
 * the wall time from the first user read to the last band write of the
 * frame, preemption included; bytes, bands and reads are per frame; frames,
 * avg_us and max_us cover the lease so far. */
/* fx-wormsflick: an indexed lease's DAC loads in the record window.
 * with_frame: loads made in a FRAME's own turn (after the retrace wait,
 * before the copy); alone: loads made without a frame (a PALETTE call while
 * no frame flows, or the display worker's fallback, also counted in
 * fallback); deferred: PALETTE calls left to the next frame; retrace /
 * no_retrace / retrace_errors: loads after a successful retrace wait,
 * without one (no provider wait), after a failed one; wait_max_us: the
 * longest retrace wait (the predicted sleep included); skew_max_us: the
 * longest time from the end of a DAC load to the end of its frame's copy
 * (how long the new colours can show over rows of the previous frame);
 * period_us: the measured refresh.
 * fx-wormsflick round 2 (its own line, present-palette-sync, when any is
 * non-zero): timeouts / crtc_off: retrace waits that saw no transition
 * within the driver's bound / found the CRTC stopped (CR17 bit 7 clear);
 * backoff: loads made without a wait while a timeout's backoff ran;
 * load_err: failed DAC loads (their entries stay dirty for the next turn);
 * cancelled: loads dropped because the lease ended or changed during the
 * wait; frame_waits / frame_wait_max_us: frames held behind a standalone
 * load in flight, and the longest hold; frame_busy: frames refused busy
 * after DAC_LOADER_WAIT_MS of that hold. */
struct present_palette {
    uint32_t with_frame, alone, fallback, deferred, retrace, no_retrace, retrace_errors;
    uint32_t wait_max_us, skew_max_us, period_us;
    uint32_t timeouts, crtc_off, backoff, load_errors, cancelled, frame_waits, frame_wait_max_us, frame_busy;
};
static struct present_record {
    const char *path;
    uint32_t us, bytes, bands, reads, frames, max_us, scale, width, height, bpp;
    uint64_t total_us, logged;
    struct present_cadence cadence;
    struct present_palette palette;
} record;
static uint64_t present_cycles(void) { return g_cpu_tsc && g_tsc_per_ms ? framebuffer_cycles() : 0; }
static uint32_t present_us(uint64_t start_cycles, uint64_t start_ticks)
{
    if (g_cpu_tsc && g_tsc_per_ms) return (uint32_t)((present_cycles()-start_cycles)*1000/g_tsc_per_ms);
    return (uint32_t)((g_ticks-start_ticks)*1000);
}
static void present_log(const struct present_record *r, const char *at, bool periodic)
{
    (periodic ? klog_periodic : klog)("[display] present at=%s path=%s us=%u bytes=%u bands=%u reads=%u frames=%u avg_us=%u max_us=%u scale=%u dst=%ux%ux%u",
        at,r->path ? r->path : "none",r->us,r->bytes,r->bands,r->reads,r->frames,
        r->frames ? (uint32_t)(r->total_us/r->frames) : 0u,r->max_us,r->scale,r->width,r->height,r->bpp);
    const struct present_cadence *c=&r->cadence;
    if (strncmp(at,"first",6) && (c->gaps || c->paced || c->busy))
        (periodic ? klog_periodic : klog)("[display] present-cadence at=%s gaps=%u min_us=%u avg_us=%u max_us=%u over20=%u hist=%u/%u/%u/%u/%u paced=%u paced_max_ms=%u busy=%u",
            at,c->gaps,c->gaps ? c->gap_min_us : 0u,c->gaps ? (uint32_t)(c->gap_total_us/c->gaps) : 0u,c->gap_max_us,
            c->over20,c->hist[0],c->hist[1],c->hist[2],c->hist[3],c->hist[4],c->paced,c->paced_max_ms,c->busy);
    /* fx-wormsflick: the indexed lease's DAC loads of the window. */
    const struct present_palette *l=&r->palette;
    if (l->with_frame || l->alone || l->deferred)
        (periodic ? klog_periodic : klog)("[display] present-palette at=%s with_frame=%u alone=%u fallback=%u deferred=%u retrace=%u no_retrace=%u retrace_err=%u wait_max_us=%u skew_max_us=%u period_us=%u",
            at,l->with_frame,l->alone,l->fallback,l->deferred,l->retrace,l->no_retrace,l->retrace_errors,
            l->wait_max_us,l->skew_max_us,l->period_us);
    /* fx-wormsflick round 2: how the window's retrace waits, loads and
     * frames went when anything did not go at an observed retrace. */
    if (l->timeouts || l->crtc_off || l->backoff || l->load_errors || l->cancelled || l->frame_waits || l->frame_busy)
        (periodic ? klog_periodic : klog)("[display] present-palette-sync at=%s timeouts=%u crtc_off=%u backoff=%u load_err=%u cancelled=%u frame_waits=%u frame_wait_max_us=%u frame_busy=%u",
            at,l->timeouts,l->crtc_off,l->backoff,l->load_errors,l->cancelled,l->frame_waits,l->frame_wait_max_us,
            l->frame_busy);
}
/* Lease lock held: one completed frame's interval from the previous one. */
static void cadence_frame(struct present_cadence *c)
{
    uint64_t cycles=present_cycles(), ticks=g_ticks;
    if (c->have_last) {
        uint64_t us=cycles && c->last_cycles ? (cycles-c->last_cycles)*1000/g_tsc_per_ms : (ticks-c->last_ticks)*1000;
        uint32_t v=us>UINT32_MAX ? UINT32_MAX : (uint32_t)us;
        if (!c->gaps || v<c->gap_min_us) c->gap_min_us=v;
        if (v>c->gap_max_us) c->gap_max_us=v;
        c->gaps++; c->gap_total_us+=v;
        c->over20+=v>20000u;
        c->hist[v<=17000u ? 0 : v<=20000u ? 1 : v<=34000u ? 2 : v<=50000u ? 3 : 4]++;
    }
    c->have_last=true; c->last_cycles=cycles; c->last_ticks=ticks;
}
/* Lease lock held. Returns 1 for the first record, 2 for a periodic one. */
static int present_account(const char *path, const struct band_plan *b, uint32_t us, struct present_record *out)
{
    record.path=path; record.us=us; record.bytes=b->bytes; record.bands=b->bands; record.reads=b->reads;
    record.frames++; record.total_us+=us; if (us>record.max_us) record.max_us=us;
    record.scale=b->n; record.width=b->fmt.width; record.height=b->fmt.height; record.bpp=b->fmt.bytes*8u;
    cadence_frame(&record.cadence);
    *out=record;
    int log=0;
    if (record.frames==1) { record.logged=g_ticks; log=1; }
    else if (g_ticks-record.logged>=2000) { record.logged=g_ticks; log=2; }
    if (log) { /* the next window starts at this frame */
        struct present_cadence *c=&record.cadence;
        *c=(struct present_cadence){.have_last=true,.last_cycles=c->last_cycles,.last_ticks=c->last_ticks};
        record.palette=(struct present_palette){.period_us=record.palette.period_us}; /* fx-wormsflick */
    }
    return log;
}

/* fx-wormsflick (trial upd12t boot 81, Worms Armageddon's intro on the T23
 * Savage, 640x480x8 lease set by the native driver, path=direct): the DAC
 * was loaded at SetEntries time, mid-scan, while the frame drawn with those
 * entries reached the visible page later through the copy, and neither
 * waited for the vertical retrace. Windows 98 shows a flipped frame from a
 * retrace ("Flip is always synchronized with the vertical blank",
 * IDirectDrawSurface7::Flip) and a driver honouring DDPCAPS_VSYNC loads the
 * palette in the blank (xf86-video-savage 2.3.9 SavageLoadPaletteSavage4
 * waits for the retrace before each entry). On a lease whose native
 * provider has a retrace wait (display_present_vblank_ready):
 * - PALETTE while the lease's frames flow (one completed within
 *   DAC_FLOW_MS) updates the table and leaves the load to the next FRAME
 *   (deferred); the program draws and presents the frame those entries
 *   belong to next (DirectDraw sends pending entries right before it);
 * - that FRAME waits for the retrace, loads the DAC, then copies at once:
 *   the copy runs ahead of the scan (about 4 us a row against 33 us), so
 *   entries and pixels reach the panel in the same refresh. Its next slot
 *   follows the slot it started in (W32_DISPLAY_FRAME_RETRACE): the 60 Hz
 *   grid and the panel's 59.988 Hz drift through every phase, and a wait
 *   counted against the next slot would halve the rate for seconds;
 * - a deferred load no frame takes within DAC_DEFER_MS goes alone from the
 *   display worker (display_present_poll), and a PALETTE while no frame
 *   flows loads at once; both wait for the retrace first.
 * The wait sleeps until VBLANK_EARLY_US before the predicted retrace (the
 * last one seen plus whole measured refreshes), so the driver's polling
 * loop runs about that long, not a whole refresh with the kernel held. */
#pragma weak display_present_vblank
#pragma weak display_present_vblank_ready
#define DAC_FLOW_MS 50u
#define DAC_DEFER_MS 34u
#define VBLANK_EARLY_US 2500u
/* fx-wormsflick round 2 (Codex review of round 1, findings 1-4):
 * - one loader at a time (dac_loading, set by its caller); its entries are
 *   taken from the table only after its retrace wait, under the lease lock,
 *   once the lease is proven unchanged (dac_lease_live), into the loader's
 *   own buffer, and loaded with no yield in between (ring 0 is voluntarily
 *   scheduled, execution-abi.md): a revoke or a later grant during the wait
 *   cancels the load, and no other loader can rewrite its bytes;
 * - a revoke waits (at most DAC_REVOKE_WAIT_MS, lock not held) for a loader
 *   in flight before it changes the mode: the loader ends at its next check,
 *   and its register access (the retrace poll) never overlaps the mode
 *   transaction; the loader state belongs to the lease it started for: a
 *   stale loader touches no state of a later grant;
 * - a FRAME waits (at most DAC_LOADER_WAIT_MS, lock not held) for a
 *   standalone load in flight (PALETTE of another thread, the display
 *   worker's fallback) before it writes pixels, else it is refused busy
 *   (DDERR_WASSTILLDRAWING: DirectDraw keeps the damage and retries);
 * - a failed DAC load puts its entries back into the dirty range and ends
 *   the drain; the next frame's turn (or the fallback, DAC_DEFER_MS later
 *   when no frame comes) retries them, at most DAC_FAIL_MAX times in a row,
 *   then they wait for the next PALETTE, which loads them with its own;
 * - a retrace counts only when the driver observed the transition into it
 *   (its checked wait answers -ETIMEDOUT / -ENODEV otherwise), and a FRAME
 *   answers W32_DISPLAY_FRAME_RETRACE only after such a retrace and a
 *   successful load of all its entries. After a timed-out wait (the
 *   driver's full poll bound), loads go without a wait for
 *   DAC_VBLANK_BACKOFF_MS, so a CRTC that never shows a retrace costs one
 *   poll a second, not one a frame. */
#define DAC_LOADER_WAIT_MS 50u
#define DAC_REVOKE_WAIT_MS 100u
#define DAC_FAIL_MAX 4u
#define DAC_VBLANK_BACKOFF_MS 1000u
static bool dac_deferred;          /* lease lock: entries wait for the next FRAME */
static uint64_t dac_deferred_at;   /* g_ticks of the first deferred PALETTE */
static uint64_t frame_done_ticks;  /* g_ticks of the lease's last completed frame (0: none) */
static unsigned dac_fail_streak;   /* failed loads in a row (a PALETTE or a success resets) */
static uint64_t vblank_backoff_until; /* g_ticks: no retrace wait before (a wait timed out) */
/* The lease's retrace timing (lease lock; the loader works on a copy). */
static uint64_t vblank_at_us;      /* present clock when the last observed retrace began (0: none) */
static uint32_t vblank_period_us;  /* one refresh, measured once per lease (0: not yet) */
struct vblank_timing { uint64_t at_us; uint32_t period_us; };
/* What one drain did, for its caller (FRAME: the answer and the skew). */
struct dac_outcome {
    unsigned loads;
    int wait;           /* 0: observed retrace; 1: no wait; else its error */
    bool failed, cancelled, retraced;
    uint64_t loaded_us; /* present clock after the last successful load */
};
static uint64_t present_now_us(void)
{
    uint64_t c=present_cycles();
    return c ? c*1000u/g_tsc_per_ms : g_ticks*UINT64_C(1000);
}
static bool dac_retrace_ready(void)
{
    return display_present_vblank && display_present_vblank_ready && display_present_vblank_ready();
}
/* Lease lock held: the lease a loader started for is still the screen's. */
static bool dac_lease_live(uint32_t lease_token)
{
    const struct fb_device *f=fbdev_get();
    return token==lease_token && active && !transfer && !composing && !blacked && f->present && f->generation==fb_generation;
}
/* Lease lock not held, the caller owns the loader of LEASE_TOKEN and passes
 * a copy of the lease's retrace timing (updated here when a retrace is
 * observed). 0: a retrace start was observed (t->at_us); -EOPNOTSUPP: no
 * provider wait; -ECANCELED: the lease ended during the predicted sleep;
 * else the provider's error (-ETIMEDOUT: no transition within the driver's
 * bound; -ENODEV: the CRTC is stopped). */
static int vblank_wait(uint32_t lease_token, struct vblank_timing *t, uint32_t *waited_us)
{
    *waited_us=0;
    if (!display_present_vblank) return -EOPNOTSUPP;
    uint64_t start=present_now_us();
    if (t->period_us && t->at_us && start>t->at_us) {
        /* One tick at a time, as the pacing wait: at most one refresh, the
         * lease proven at every tick (a revoke waits for this loader). */
        uint64_t next=t->at_us+((start-t->at_us)/t->period_us+1u)*t->period_us;
        for (unsigned n=0;n<64u && present_now_us()+VBLANK_EARLY_US+1000u<=next;n++) {
            task_sleep_ms(1);
            kmutex_lock(&lease_lock);
            bool live=dac_lease_live(lease_token);
            kmutex_unlock(&lease_lock);
            if (!live) {
                uint64_t now=present_now_us();
                *waited_us=now-start>UINT32_MAX ? UINT32_MAX : (uint32_t)(now-start);
                return -ECANCELED;
            }
        }
    }
    int e=display_present_vblank();
    uint64_t end=present_now_us();
    uint32_t period=t->period_us;
    if (!e && !period) {
        /* Once per lease: the next retrace start is one refresh later. */
        e=display_present_vblank();
        uint64_t second=present_now_us();
        if (!e && second-end>=5000u && second-end<=50000u) period=(uint32_t)(second-end);
        end=second;
    } else if (!e && t->at_us && end>t->at_us) {
        /* A whole number of refreshes since the last one seen: refine. */
        uint64_t d=end-t->at_us, k=(d+period/2u)/period;
        uint64_t off=k ? (d>k*period ? d-k*period : k*period-d) : d;
        if (k && k<=8u && off<period/8u) period=(uint32_t)((7u*(uint64_t)period+d/k)/8u);
    }
    if (!e) { t->at_us=end; t->period_us=period; }
    *waited_us=end-start>UINT32_MAX ? UINT32_MAX : (uint32_t)(end-start);
    return e;
}
/* fx-ddraw8b: one DAC loader at a time (dac_loading, set by the caller for
 * LEASE_TOKEN), shared by PALETTE, FRAME and the display worker
 * (fx-wormsflick). Lease lock held on entry and on return. RETRACE: wait for
 * the lease CRTC's retrace first (not during a timeout's backoff). Then it
 * drains the dirty range, one load per pass, each from the current table
 * with the current gamma, while the lease is the one it started for; a
 * failed load puts its entries back and ends the drain. The loader releases
 * itself (and the deferral once nothing is dirty) only for its own lease: a
 * later grant owns the loader state. Its DAC bytes are its own (stack). */
static void dac_drain(uint32_t lease_token, bool retrace, struct dac_outcome *o)
{
    uint8_t dac[256*4];
    *o=(struct dac_outcome){.wait=1};
    struct present_palette *l=&record.palette;
    bool backoff=false;
    if (retrace && !deadline_passed(vblank_backoff_until)) { retrace=false; backoff=true; }
    if (retrace) {
        struct vblank_timing t={vblank_at_us,vblank_period_us};
        uint32_t wait_us=0;
        kmutex_unlock(&lease_lock);
        int vb=vblank_wait(lease_token,&t,&wait_us);
        kmutex_lock(&lease_lock);
        o->wait=vb;
        if (token==lease_token) {
            if (!vb) { vblank_at_us=t.at_us; vblank_period_us=t.period_us; }
            if (vb==-ETIMEDOUT) {
                l->timeouts++;
                vblank_backoff_until=g_ticks+DAC_VBLANK_BACKOFF_MS;
            } else if (vb==-ENODEV) l->crtc_off++;
            if (wait_us>l->wait_max_us) l->wait_max_us=wait_us;
            l->period_us=vblank_period_us;
        }
    }
    for (;;) {
        if (!dac_lease_live(lease_token)) {
            /* A revoke or a later grant came during the wait: no load. */
            if (token==lease_token && dac_dirty_first<dac_dirty_end) l->cancelled++;
            o->cancelled=true;
            break;
        }
        if (dac_dirty_first>=dac_dirty_end) break;
        unsigned dac_first=dac_dirty_first, dac_count=dac_dirty_end-dac_dirty_first;
        dac_dirty_first=256; dac_dirty_end=0;
        for (unsigned i=0;i<dac_count;i++) {
            uint32_t v=palette[dac_first+i];
            dac[i*4]=(uint8_t)(gamma.blue[v&255]>>8); dac[i*4+1]=(uint8_t)(gamma.green[(v>>8)&255]>>8);
            dac[i*4+2]=(uint8_t)(gamma.red[(v>>16)&255]>>8); dac[i*4+3]=0;
        }
        kmutex_unlock(&lease_lock);
        const char *route="vbe-4f09";
        int loaded=display_present_palette ? display_present_palette(dac_first,dac_count,dac,&route)
            : biosvm_video_palette ? biosvm_video_palette(dac_first,dac_count,dac) : -ENOSYS;
        uint64_t end=present_now_us();
        /* fx-gamesquit round 3: the precision that load used. */
        unsigned dac_bits=display_present_dac_bits ? display_present_dac_bits()
            : biosvm_video_dac_bits ? biosvm_video_dac_bits() : 8;
        kmutex_lock(&lease_lock);
        if (token!=lease_token) { o->cancelled=true; break; }
        bool report=loaded!=palette_result;
        dac_loads++; o->loads++;
        if (!o->wait) l->retrace++;
        else if (o->wait==1 || o->wait==-EOPNOTSUPP) { l->no_retrace++; l->backoff+=backoff; }
        else l->retrace_errors++;
        if (loaded) {
            /* Review finding 4: the entries stay dirty (merged with any
             * that arrived meanwhile) for the next frame, the fallback or
             * the next PALETTE; the drain ends here. */
            if (dac_first<dac_dirty_first) dac_dirty_first=dac_first;
            if (dac_first+dac_count>dac_dirty_end) dac_dirty_end=dac_first+dac_count;
            l->load_errors++;
            o->failed=true;
            dac_fail_streak++;
            if (dac_retrace_ready()) { dac_deferred=true; dac_deferred_at=g_ticks; } /* the fallback: DAC_DEFER_MS from now */
        } else {
            o->loaded_us=end;
            dac_fail_streak=0;
            /* fx-gamesquit item 5: what this load put on the DAC; round 3:
             * as a six-bit DAC shows it. */
            if (active)
                for (unsigned i=0;i<dac_count;i++) dac_shown[dac_first+i]=dac_entry_shown(dac+i*4,dac_bits);
        }
        if (report) {
            /* One record per lease and outcome: first load, then changes. */
            palette_result=loaded;
            kmutex_unlock(&lease_lock);
            klog("[display] present_lease=palette token=%u path=%s first=%u count=%u result=%d",
                lease_token,route,dac_first,dac_count,loaded);
            kmutex_lock(&lease_lock);
            if (token!=lease_token) { o->cancelled=true; break; }
        }
        if (loaded) break;
    }
    if (token==lease_token) {
        dac_loading=false;
        if (dac_dirty_first>=dac_dirty_end) dac_deferred=false;
    }
    o->retraced=!o->wait && o->loads && !o->failed && !o->cancelled;
}
/* fx-wormsflick: display worker, every 10 ms while a lease is active. */
static void dac_fallback(void)
{
    kmutex_lock(&lease_lock);
    uint32_t key=token;
    if (active && dac_deferred && dac_dirty_first>=dac_dirty_end) dac_deferred=false;
    /* fx-modeseam round 2 (L1): never during the black hold; resume reloads. */
    if (active && !transfer && !composing && !blacked && dac_deferred && !frame_running && !dac_loading && g_ticks-dac_deferred_at>=DAC_DEFER_MS &&
        dac_fail_streak<DAC_FAIL_MAX) {
        dac_loading=true;
        struct dac_outcome o;
        dac_drain(key,dac_retrace_ready(),&o);
        if (token==key) { record.palette.alone+=o.loads; record.palette.fallback+=o.loads; }
    }
    kmutex_unlock(&lease_lock);
}
/* fx-wormsflick round 2, lease lock not held, after the revoke made the
 * lease invalid: a loader of that lease ends at its next check; wait for it
 * before the mode changes (the retrace poll holds the provider's registers).
 * Bounded: a loader still in flight after DAC_REVOKE_WAIT_MS is recorded and
 * cancels itself when it resumes (dac_lease_live). */
static void dac_revoke_wait(uint32_t lease_token)
{
    unsigned waited=0;
    for (;;) {
        kmutex_lock(&lease_lock);
        bool busy=dac_loading && token==lease_token;
        kmutex_unlock(&lease_lock);
        if (!busy) break;
        if (waited>=DAC_REVOKE_WAIT_MS) {
            klog("[display] present_lease=revoke-loader token=%u waited_ms=%u",lease_token,waited);
            break;
        }
        task_sleep_ms(1); waited++;
    }
}
/* fx-hlplay round 4: page flip (fbdev.h fbdev_flip_page). Each page keeps
 * the source rectangle changed since it was last written; a frame writes
 * its own damage plus the hidden page's pending one, then shows that page
 * from the next retrace. The first flipped frame, and the first after the
 * flip stopped, write both pages whole. A lease that used the 3D path
 * (display_present_render3d) never flips: its scanout is row 0. */
#pragma weak fbdev_flip_page
#pragma weak fbdev_flip_rows
#pragma weak fbdev_flip_settle
#pragma weak fbdev_flip_show
#pragma weak fbdev_flip_home
#pragma weak fbdev_flip_timing
#pragma weak fbdev_resident_info
#pragma weak fbdev_resident_admit
#pragma weak fbdev_resident_command
#pragma weak fbdev_resident_can_flip
#pragma weak fbdev_scanout_home
struct flip_damage { bool whole, any; unsigned x0, y0, x1, y1; };
static struct flip_damage flip_pending[2]; /* lease lock; [0] row 0, [1] the second page */
static bool flip_on, lease_render3d;
/* A display start the family refused: this lease copies into row 0 from
 * the next frame on (written whole), never flips again. */
static bool flip_refused;
struct resident_surface { uint32_t id, row, width, height; };
static struct resident_surface resident[32];
static uint32_t resident_epoch, resident_next, resident_end;
static bool resident_ready;
static uint32_t lease_origin_generation;
static bool session_leased;
static unsigned resident_gpu_opens;
/* No pointer into these allocations escapes the kernel. A 3D takeover,
 * composition, revoke or cache-epoch change makes old handles unusable. */
static void resident_forget(void)
{
    memset(resident,0,sizeof(resident));
    resident_ready=false;
}
static void flip_add(struct flip_damage *p, bool whole, const unsigned d[4])
{
    if (whole || p->whole) { *p=(struct flip_damage){.whole=true}; return; }
    unsigned x1=d[0]+d[2], y1=d[1]+d[3];
    if (!p->any) { *p=(struct flip_damage){.any=true,.x0=d[0],.y0=d[1],.x1=x1,.y1=y1}; return; }
    if (d[0]<p->x0) p->x0=d[0];
    if (d[1]<p->y0) p->y0=d[1];
    if (x1>p->x1) p->x1=x1;
    if (y1>p->y1) p->y1=y1;
}
/* Lease lock not held: the scanout back at row 0 (lease end, 3D frames). */
static bool flip_stop(const char *why)
{
    kmutex_lock(&lease_lock);
    bool was=flip_on;
    flip_on=false; flip_pending[0]=flip_pending[1]=(struct flip_damage){0};
    kmutex_unlock(&lease_lock);
    if (fbdev_flip_home) fbdev_flip_home();
    if (fbdev_scanout_home) fbdev_scanout_home();
    if (was) klog("[display] present flip=stop reason=%s",why);
    return was;
}
bool display_present_active(void) { return active || transfer || restore_pending; }
/* fx-dinputdirect: the routed mouse input (proc/lease_input.c) belongs to the
 * holder of the active lease only; a single-word read of the current tuple. */
bool display_present_holder(uint32_t pid) { return pid && active && !transfer && !composing && holder==pid; }
/* fx-gamecursor: the system pointer over a leased screen (f5-presenter-display.md
 * "Lease pointer"). Windows 98 keeps the display driver's cursor over an
 * exclusive DirectDraw primary while the program's ShowCursor count is >= 0
 * (Microsoft ShowCursor, SetCursor; Wine 10.0 server/queue.c set_cursor:
 * new_cursor = cursor_count < 0 ? 0 : cursor; DirectDraw never hides it, Wine
 * 10.0 ddraw.c ddraw_set_cooperative_level only clips it). While the lease
 * suspends the desktop's display grant, proc/grants.c admits the desktop's
 * three cursor requests (CIUKI_ACCEL_CURSOR_SET, _MOVE, _SHOW) only when the
 * caller is the desktop that granted the active lease and names the lease's
 * framebuffer generation; every other display request stays EBUSY. A revoke
 * invalidates the tuple (active=false) before it changes the mode, and fbdev
 * refuses any request whose generation is no longer the device's. */
bool display_present_cursor_admit(uint32_t desktop, uint32_t generation)
{
    kmutex_lock(&lease_lock);
    bool ok=desktop && generation && active && !transfer && !composing && !blacked && desktop==desktop_pid && generation==fb_generation;
    kmutex_unlock(&lease_lock);
    return ok;
}
extern void pointer_track_disarm(void) __attribute__((weak));
#pragma weak pointer_track_snapshot
extern void lease_input_disarm(const char *) __attribute__((weak));
/* fx-gamecursor2: the software lease pointer lives in fbdev.c; weak for the
 * presenter fixtures that model fbdev without it. */
#pragma weak fbdev_lease_cursor_begin
#pragma weak fbdev_lease_cursor_end
#pragma weak fbdev_lease_cursor_palette
#pragma weak fbdev_lease_cursor_exclude
#pragma weak fbdev_lease_cursor_include
static bool owner_live(uint32_t pid)
{
    struct process *p=proc_find(pid);
    return p && p->state==PROC_LIVE;
}
static bool valid_tuple(struct process *p, const struct ciuki_w32_display_args *a)
{
    return active && p && p->state==PROC_LIVE && p->pid==holder &&
        a->token==token && a->generation==fb_generation && owner_live(desktop_pid) &&
        grants_display_owner(proc_find(desktop_pid)) &&
        fbdev_get()->present && fbdev_get()->generation==fb_generation;
}
static bool valid(struct process *p, const struct ciuki_w32_display_args *a)
{
    return !transfer && !composing && !blacked && valid_tuple(p,a);
}
static int admission(struct process *p, const struct ciuki_w32_display_args *a)
{
    return !valid_tuple(p,a) ? -EACCES : transfer || composing || blacked ? -EAGAIN : 0;
}
#include "../drivers/video/display_session.h"
int display_present_session_begin(void)
{
    kmutex_lock(&lease_lock);
    int result=0;
    if (session_leased || transfer || restore_pending || frame_running || dac_loading) result=-EBUSY;
    else if (active) {
        struct ciuki_w32_display_args tuple={.token=token,.generation=fb_generation};
        if (!valid_tuple(proc_find(holder),&tuple)) result=-EACCES;
        else {
            session_leased=true;transfer=true;
            if (!lease_origin_generation) lease_origin_generation=fb_generation;
            result=composing?2:1;
        }
    }
    kmutex_unlock(&lease_lock);
    return result;
}
int display_present_session_end(bool restored)
{
    kmutex_lock(&lease_lock);
    if (!session_leased) {kmutex_unlock(&lease_lock);return 0;}
    if (restored) {
        const struct fb_device *fb=fbdev_get();
        if (!fb->present || !registry_valid(fb->handle,fb->generation)) {kmutex_unlock(&lease_lock);return -ESTALE;}
        fb_generation=fb->generation;
        resident_forget();
        whole_frame=true;flip_stale=true;
        awaiting_first_frame=true;first_frame_deadline=deadline_after_ms(10000);
        if (blacked) black_deadline=deadline_after_ms(W32_DISPLAY_GRACE_MS+BLACK_WATCHDOG_MARGIN_MS);
    }
    session_leased=false;transfer=false;
    int retired=!owner_live(holder) || !owner_live(desktop_pid);
    kmutex_unlock(&lease_lock);
    return retired;
}
bool display_present_drm_kept(unsigned pid,unsigned key)
{
    kmutex_lock(&lease_lock);
    bool kept=active && holder==pid && token==key && owner_live(holder) && owner_live(desktop_pid) &&
        grants_display_owner(proc_find(desktop_pid));
    kmutex_unlock(&lease_lock);
    return kept;
}
#include <ciuki/display_addin.h>
#pragma weak display_addin_display_event   /* fx-integfix6 (DM12): 3D add-in boards */
static int revoke(uint32_t expected_token, uint32_t expected_generation, uint32_t expected_holder)
{
    kmutex_lock(&lease_lock);
    if (expected_token && (token!=expected_token || fb_generation!=expected_generation ||
        (active || restore_pending ? holder : retired_holder)!=expected_holder)) {
        kmutex_unlock(&lease_lock); return -EACCES;
    }
    if (transfer) { kmutex_unlock(&lease_lock); return -EBUSY; }
    if (!active && !restore_pending) { kmutex_unlock(&lease_lock); return expected_token ? 1 : 0; }
    if (restore_pending && !deadline_passed(restore_retry_after)) {
        int e=-EAGAIN;
        kmutex_unlock(&lease_lock); return e;
    }
    bool retiring=active;
    if (active) { restore_attempts=0; restore_pending=true; }
    active=false; transfer=true; /* invalid before a parked pin/copy can resume */
    resident_forget();
    /* fx-dinputdirect: input returns to the desktop with the lease, at once. */
    if (lease_input_disarm) lease_input_disarm("revoke");
    if (lease_perf_end) lease_perf_end(token);
    bool drain_desktop=composing, was_blacked=blacked;
    bool fallback=restore_attempts>=3;
    if (restore_attempts<3) restore_attempts++;
    uint32_t pid=desktop_pid, key=token, holder_pid=holder;
    uint32_t before_sets=display_present_mode_sets ? display_present_mode_sets() : 0;
    uint16_t mode=saved_mode;
    struct present_record summary=record;
    uint32_t dac_total=dac_loads; int dac_result=palette_result;
    kmutex_unlock(&lease_lock);
    if (drain_desktop) {
        /* Composition admitted desktop frames in the held mode. Drain them
         * before the ordinary restore transaction touches scanout. */
        /* Once the old USER grant is concealed/reaped, it cannot admit new
         * work. Only its already admitted frames must finish; suspending
         * an inactive grant would otherwise retry EBUSY forever. */
        bool owned=grants_display_owner(proc_find(pid));
        int drain=owned ? grants_display_suspend(true) :
            grants_display_busy && grants_display_busy() ? -EBUSY : 0;
        kmutex_lock(&lease_lock);
        if (drain) {
            transfer=false;
            kmutex_unlock(&lease_lock);
            return drain;
        }
        composing=false;
        kmutex_unlock(&lease_lock);
    }
    /* fx-wormsflick round 2: a DAC loader in flight ends before the mode
     * changes (it sees the lease invalid and loads nothing). */
    if (retiring) {
        dac_revoke_wait(key);
        /* A loader that slept through the revoke counts its cancellation in
         * record.palette after the snapshot above: take the palette counters
         * again (only while no later grant owns the record). */
        kmutex_lock(&lease_lock);
        if (token==key) { summary.palette=record.palette; dac_total=dac_loads; dac_result=palette_result; }
        kmutex_unlock(&lease_lock);
    }
    /* fx-gamecursor: a lease pointer never outlives its lease. The tuple is
     * invalid now, so no further cursor request is admitted; hide the one
     * the desktop may have shown and stop the motion-time mover before the
     * desktop's mode (a same-mode return keeps the cursor registers). */
    struct fbdev_lease_cursor_stats pointer={0};
    if (retiring) {
        if (pointer_track_disarm) pointer_track_disarm();
        fbdev_cursor_hide();
        /* fx-gamecursor2: the software pointer's save-under goes back too. */
        if (fbdev_lease_cursor_end) fbdev_lease_cursor_end(&pointer);
    }
    /* fx-hlcursor: every lease whose pointer was asked for, also one the
     * hardware cursor showed alone (no record before); a second line (klog
     * keeps 256 bytes) with the hardware cursor's share, the requests
     * answered through a parked 3D claim, those refused busy, the software
     * changes left for a later draw and the pointer showing it at the end. */
    static const char *const final_names[]={"none","sw","hw"};
    /* ptrack=: the motion-time tracker since boot (publications, motions,
     * moves, refused, disarms): no T23 log has its own "[pointer] track"
     * record (fx-nsresponsive), so the lease says where it stops.
     * fx-hlmenu4 round 4 (review F7): the fields fx-hlmenu4 added go on a
     * line of their own, lease-cursor-kept (the -hw line of a long session
     * reached about 240 of klog's 256 bytes and its tail was cut):
     * routed= the publications that took the lease route's position instead
     * of the desktop's (pointer_track_publish); queued=Q/R, the requests and
     * tracker moves kept during the accelerator's start (Q) and the times
     * the kept state was applied (R), refused ones still counting in busy=;
     * busy=, lost=, stale=: replays refused busy and kept, refused
     * otherwise, and desktop requests answered -ESTALE to resend the
     * pointer (fbdev.c lsc_queue_apply). */
    struct ciuki_pointer_track_stats track={0};
    if (pointer_track_snapshot) pointer_track_snapshot(&track);
    if (retiring && (pointer.shapes || pointer.colour || pointer.hw_shapes || pointer.busy || pointer.queued)) {
        klog("[display] lease-cursor token=%u software=%d shapes=%u colour=%u shows=%u hides=%u moves=%u tracked=%u draws=%u restores=%u excludes=%u errors=%u last_error=%d",
             key,(int)pointer.software,pointer.shapes,pointer.colour,pointer.shows,pointer.hides,pointer.moves,
             pointer.tracked,pointer.draws,pointer.restores,pointer.excludes,pointer.errors,pointer.last_error);
        klog("[display] lease-cursor-hw token=%u hw_shapes=%u hw_shows=%u hw_hides=%u hw_moves=%u hw_tracked=%u parked=%u busy=%u deferred=%u final=%s ptrack=%u/%u/%u/%u/%u promoted=%u same=%u",
             key,pointer.hw_shapes,pointer.hw_shows,pointer.hw_hides,pointer.hw_moves,pointer.hw_tracked,pointer.parked,
             pointer.busy,pointer.deferred,final_names[pointer.final<3u ? pointer.final : 0u],
             track.publications,track.motions,track.moves,track.refused,track.disarms,pointer.promoted,pointer.hw_same);
        klog("[display] lease-cursor-kept token=%u routed=%u queued=%u/%u busy=%u lost=%u stale=%u",
             key,track.routed,pointer.queued,pointer.replayed,pointer.kept_busy,pointer.kept_lost,pointer.kept_stale);
    }
    /* fx-glqual: the waits of the pointer under a parked 3D claim, and how
     * many a later draw settled (its own line: klog keeps 256 bytes). */
    if (retiring && pointer.deferred)
        klog("[display] lease-cursor-owed token=%u deferred=%u paid=%u",key,pointer.deferred,pointer.paid);
    if (summary.frames && retiring) present_log(&summary,"revoke",false);
    /* fx-ddraw8b: how many DAC loads the indexed lease cost (coalesced). */
    if (dac_total && retiring)
        klog("[display] present_lease=palette-summary token=%u loads=%u result=%d",key,dac_total,dac_result);
    flip_stop("revoke"); /* fx-hlplay round 4: row 0 before the desktop's mode */
    if (was_blacked) {
        int colour=compose_colormap(1);
        if (colour && colour!=-EOPNOTSUPP) klog("[display] mode-colormap call=return error=%d",colour);
    }
    struct process *d=proc_find(pid);
    uint32_t current_desktop=supervisor_desktop_pid();
    bool orphan=!d || d->pid!=current_desktop;
    /* A later desktop owns the display configuration now: never set the
     * old desktop's saved mode under it. */
    uint16_t orphan_mode=current_desktop && current_desktop!=pid ? 0 : mode;
    int e;
    if (orphan) {
        e=display_return_orphaned ? display_return_orphaned(orphan_mode) : -ENODEV;
    } else {
        e=display_return_for_present(d,mode,fallback);
        /* Admission did not program a mode. Keep its retry outside the budget
         * reserved for failed hardware transactions. */
        if (!fallback && restore_transient(e)) restore_attempts--;
        if (e && !fallback && restore_attempts>=3) e=display_return_for_present(d,mode,true);
    }
    if (!e) e=grants_display_suspend(false);
    if (!e && !orphan) {
        struct ciuki_display_recovery q={.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(q)};
        if (display_recovery_query(&q) || q.state!=CIUKI_DISPLAY_RECOVERY_TEXT) display_present_returned();
    }
    unsigned attempts=0; uint64_t orphan_ms=0;
    kmutex_lock(&lease_lock);
    if (orphan) {
        if (!orphan_since) orphan_since=g_ticks ? g_ticks : 1;
        attempts=++orphan_attempts; orphan_ms=g_ticks-orphan_since;
    }
    if (!e) {
        composing=false; retired_holder=holder; holder=desktop_pid=0; restore_pending=false;
        lease_origin_generation=0;
        orphan_since=0; orphan_attempts=0;
    } else {
        restore_retry_after=deadline_after_ms(orphan ? (attempts>=ORPHAN_ATTEMPTS ? ORPHAN_SLOW_MS : 1000u) :
                                              restore_attempts>=3 ? 1000u : 50u*(restore_attempts ? restore_attempts : 1u));
    }
    transfer=false;
    if (session_event_recheck) session_event_recheck();   /* fx-idlework2: saver inhibition */
    kmutex_unlock(&lease_lock);
    /* Record every attempt up to the slow cadence, then one in ten. */
    bool record=!orphan || !e || attempts<=ORPHAN_ATTEMPTS || !(attempts%10);
    if (orphan && record)
        klog("[display] present_lease=revoke-orphan token=%u desktop=%u target_mode=%u result=%d attempts=%u ms=%llu released=%d%s",
             key,pid,orphan_mode,e,attempts,(unsigned long long)orphan_ms,(int)!e,
             e ? " fence=kept screen=kernel" : "");
    if (record) klog("[display] present_lease=revoke token=%u result=%d",key,e);
    if (record) klog("[display] mode-transition pid=%u call=revoke token=%u mode=%u mode_sets=%u desktop_composes=0 result=%d",
        holder_pid,key,mode,display_present_mode_sets ? display_present_mode_sets()-before_sets : 0,e);
    /* fx-voodoo12: the screen changes hands; a 3D add-in board's relay goes
     * back to the VGA (its session continues windowed). */
    if (display_addin_display_event) display_addin_display_event(0,"revoke");
    return e ? e : 1;
}
int display_present_revoke_kernel(void) { return revoke(0,0,0); }
#pragma weak display_drawable_process_exit
void display_present_process_exit(struct process *p)
{
    if (display_drawable_process_exit) display_drawable_process_exit(p);
    kmutex_lock(&lease_lock);
    uint32_t key=token, generation=fb_generation, pid=holder;
    bool needed=p && (active || restore_pending) && (p->pid==holder || p->pid==desktop_pid);
    kmutex_unlock(&lease_lock);
    if (needed) (void)revoke(key,generation,pid);
}
/* fx-q3front: Windows 98/XP end an exclusive full-screen mode on the secure
 * attention sequence (the display returns to the desktop before Winlogon's
 * desktop or the Close Program dialog appears). The keyboard IRQ only
 * counts the request; this worker revokes and records it, independently of
 * PID 1 reaching secure_console_poll. */
static volatile uint32_t attention_requests;
static uint32_t attention_seen;
static bool attention_revoke; /* lease lock */
void display_present_attention(void) { attention_requests++; }
/* fx-ddraw8: a lease holder that faulted. Its process stays live until the
 * user closes "has performed an illegal operation" (W32_REPORT_CLOSE), but
 * the desktop draws that dialog and is suspended by the lease: on T23 upd12f
 * Worms Armageddon (wa.exe+1F31, C0000094) left a black 640x480x8 screen
 * until the process was killed over SSH. Under Windows 98 the fault dialog
 * is GDI output on the screen; here the lease is returned at once, as for
 * Ctrl+Alt+Delete, so the desktop and its dialog appear. The faulting
 * thread only records the PID (no mode set in its exception path). */
static volatile uint32_t faulted_holder;
void display_present_holder_fault(uint32_t pid)
{
    if (!pid) return;
    /* The display worker polls every 10 ms while a lease is active. */
    __atomic_store_n(&faulted_holder,pid,__ATOMIC_RELEASE);
}
void display_present_poll(void)
{
    kmutex_lock(&lease_lock);
    bool parked=session_leased;
    kmutex_unlock(&lease_lock);
    if (parked) return;
    uint32_t attention_now=attention_requests;
    bool attention=attention_now!=attention_seen;
    attention_seen=attention_now;
    uint32_t faulted=__atomic_load_n(&faulted_holder,__ATOMIC_ACQUIRE);
    kmutex_lock(&lease_lock);
    uint32_t key=token, generation=fb_generation, pid=holder;
    bool leased=active || restore_pending, was_active=active, was_pending=restore_pending;
    if (attention && leased) attention_revoke=true;
    /* A fault during a grant transaction waits for its publication. */
    bool fault=false;
    if (faulted && !transfer) {
        uint32_t expected=faulted;
        fault=active && holder==faulted;
        (void)__atomic_compare_exchange_n(&faulted_holder,&expected,0,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    bool expired=active && blacked && deadline_passed(black_deadline);
    /* fx-gtad3d round 3 (item 2): the watchdog names why it ends a lease
     * (T23 boot 187: a revoke with no request from the program or the
     * desktop; only its timing, ten seconds after the grant with no frame,
     * pointed at the first-frame deadline). The first cause found, in the
     * order of the test below. */
    const char *cause=fault ? "holder-fault" : expired ? "grace-expire" :
        attention_revoke && active ? "attention" :
        restore_pending && deadline_passed(restore_retry_after) ? "restore-retry" : 0;
    if (!cause && active) {
        struct process *desktop=proc_find(desktop_pid);
        cause=!owner_live(holder) ? "holder-exit" : !owner_live(desktop_pid) ? "desktop-exit" :
            !grants_display_owner(desktop) ? "desktop-grant" : !present_client(desktop,holder) ? "not-client" :
            !composing && !blacked && awaiting_first_frame && deadline_passed(first_frame_deadline) ? "first-frame" : 0;
    }
    bool needed=cause!=0;
    if (!active && !restore_pending) attention_revoke=false;
    kmutex_unlock(&lease_lock);
    if (attention) klog("[display] present_lease=attention holder=%u active=%d restore_pending=%d",pid,(int)was_active,(int)was_pending);
    if (attention && display_addin_display_event) display_addin_display_event(0,"attention"); /* fx-voodoo12: Ctrl+Alt+Del shows the desktop */
    if (fault) klog("[display] present_lease=holder-fault pid=%u token=%u",pid,key);
    if (expired) klog("[display] mode-hold call=grace-expire pid=%u token=%u grace_ms=%u",pid,key,W32_DISPLAY_GRACE_MS);
    if (needed) klog("[display] present_lease=revoke-cause pid=%u token=%u cause=%s granted_ms=%llu",
                     pid,key,cause,(unsigned long long)(g_ticks-granted_ticks));
    if (needed) (void)revoke(key,generation,pid);
    else dac_fallback(); /* fx-wormsflick */
}
/* fx-hlplay round 4: a 16-bit source leases the mode's own layout, as a
 * Windows 98 primary surface has the mode's pixel format (DDPIXELFORMAT
 * masks 7C00h/3E0h/1Fh on a 5:5:5 mode, F800h/7E0h/1Fh on 5:6:5): the
 * program then draws what the scanout shows and FRAME goes direct. */
static unsigned native16_format(const struct fb_device *f, unsigned format)
{
    if (f->bpp!=16 || (format!=CIUKI_PRESENT_RGB565 && format!=CIUKI_PRESENT_XRGB1555) ||
        f->blue_pos!=0 || f->blue_size!=5) return format;
    if (f->red_pos==10 && f->red_size==5 && f->green_pos==5 && f->green_size==5) return CIUKI_PRESENT_XRGB1555;
    if (f->red_pos==11 && f->red_size==5 && f->green_pos==5 && f->green_size==6) return CIUKI_PRESENT_RGB565;
    return format;
}
extern int render3d_native_prepare(void) __attribute__((weak));
static int compose(struct process *, const struct ciuki_w32_display_args *);
static int grant(struct process *d, struct ciuki_w32_display_args *a)
{
    uint32_t requested_mode=a->mode;
    struct ciuki_display_recovery q={.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(q)};
    if (display_recovery_query(&q) || q.state!=CIUKI_DISPLAY_RECOVERY_NORMAL) return -EBUSY;
    struct process *p=proc_find(a->pid);
    if (!p || (p->personality!=PROC_WIN32 && p->personality!=PROC_NATIVE) || p->state!=PROC_LIVE) return -ESRCH;
    if (!cvp_surface_valid(&a->surface) || a->scale>3 || a->mode>UINT16_MAX) return -EINVAL;
    /* A replacement is authenticated by both identities and the old tuple.
     * Black and fence it before retiring any resources. Other holders never
     * get this path, even if they can guess a live token. */
    bool replacing=a->token && a->generation;
    if (replacing) {
        struct ciuki_w32_display_args hold=*a;
        hold.first=W32_DISPLAY_BLACK;
        int held=compose(d,&hold);
        /* fx-modeseam round 2 (review L3): the holder's render thread may
         * have a frame or DAC load in flight while another of its windows
         * asks for the next mode. Wait for it, bounded (a few frames), as
         * the revoke waits for a DAC loader; then refuse as before. */
        for (unsigned waited=0;held==-EBUSY && waited<REPLACE_BUSY_WAIT_MS;waited++) {
            task_sleep_ms(1);
            held=compose(d,&hold);
        }
        if (held) return held;
    }
    kmutex_lock(&lease_lock);
    if ((active && !replacing) || (replacing && (!active || holder!=a->pid || desktop_pid!=d->pid ||
        token!=a->token || fb_generation!=a->generation)) || transfer || restore_pending || frame_running ||
        (replacing && dac_loading) || (!replacing && display_fullscreen_active())) {
        uint32_t owner=holder;
        bool held=active, moving=transfer, frame=frame_running, fullscreen=display_fullscreen_active();
        kmutex_unlock(&lease_lock);
        klog("[display] present_lease=refused pid=%u holder=%u active=%u transfer=%u frame=%u fullscreen=%u",
            a->pid,owner,held,moving,frame,fullscreen);
        return -EBUSY;
    }
    /* Reserve a never-reused interval before entering a sleeping transaction. */
    uint32_t fresh=gen_alloc();
    if (!fresh) { kmutex_unlock(&lease_lock); return -EOVERFLOW; }
    transfer=true;
    if (!replacing) saved_mode=fbdev_get()->mode_id;
    else {
        active=false;
        resident_forget();
        if (lease_perf_end) lease_perf_end(token);
    }
    kmutex_unlock(&lease_lock);
    uint32_t before_sets=display_present_mode_sets ? display_present_mode_sets() : 0;
    struct fb_device application=*fbdev_get();
    const char *stage="worker";
    int e=display_worker_start();
    bool suspended=false;
    if (!e) { stage="suspend"; e=replacing ? 0 : grants_display_suspend(true); suspended=!e; }
    if (!e) fbdev_cursor_hide();
    if (!e && !replacing) { stage="black"; e=fbdev_present_black(); }
    bool mode_set=false;
    if (!e) {
        stage="mode";
        /* fx-modeseam round 2 (review H1): a replacement is always the
         * application's next mode, never the return, also when it equals
         * the desktop's mode. */
        e=supervisor_interactive_test(&g_boot) ? -EIO : replacing ?
            display_switch_for_present(d,(uint16_t)a->mode) : display_set_for_present(d,(uint16_t)a->mode,true);
        mode_set=!e;
    }
    if (!e && replacing) {
        /* Neutralisation may have blackened the old DAC. Row zero is now
         * black in the new mode; establish its system colormap before the
         * fresh tuple starts accepting the application's palette/ramp. */
        int colour=compose_colormap(1);
        if (colour && colour!=-EOPNOTSUPP) { stage="colormap"; e=colour; }
    }
    const struct fb_device *f=fbdev_get();
    unsigned chosen=cvp_surface_scale(&a->surface,f->width,f->height,a->scale);
    if (!e && (!chosen || (f->bpp!=8 && f->bpp!=16 && f->bpp!=32))) { stage="layout"; e=-EOPNOTSUPP; }
    /* fx-hlplay round 4: the mode's own 16-bit layout (present_abi.h). */
    struct ciuki_present_surface leased=a->surface;
    if (!e && a->first==W32_DISPLAY_GRANT_NATIVE16) leased.format=native16_format(f,leased.format);
    /* Qualification belongs to its background worker. GL QUERY/OPEN can
     * wait for admission and rebind retained evidence after this lease is
     * published; the desktop must not wait for CPU probes while suspended. */
    /* Transactions can yield; re-prove both process identities on publication. */
    if (!e && (!owner_live(a->pid) || !owner_live(d->pid))) { stage="identity"; e=-ESRCH; }
    if (!e && !present_client(d,a->pid)) { stage="peer"; e=-EPERM; }
    if (e && replacing && mode_set && owner_live(a->pid) && present_client(d,a->pid)) {
        int rollback=display_switch_for_present(d,application.mode_id);
        klog("[display] present_lease=rollback-application mode=%u result=%d failed=%d",application.mode_id,rollback,e);
    }
    if (e && !replacing) {
        /* A failed grant also returns from an entry into the desktop's own
         * mode: a provider may have begun for it (fx-modeseam round 2). */
        if (suspended && (mode_set || f->mode_id!=saved_mode)) {
            int rollback=display_return_for_present(d,saved_mode,false);
            if (rollback) {
                klog("[display] present_lease=rollback mode=%u error=%d",saved_mode,rollback);
                e=rollback;
            }
        }
        if (suspended) (void)grants_display_suspend(false);
        /* Even a failed preflight may follow the initial neutral clear. */
        if (suspended && f->present) display_present_returned();
    }
    kmutex_lock(&lease_lock);
    if (!e) {
        resident_forget();
        resident_gpu_opens=0;
        holder=a->pid; desktop_pid=d->pid; token=fresh; fb_generation=f->generation;
        scale=chosen; layout=leased; next_frame=0;
        awaiting_first_frame=true; first_frame_deadline=deadline_after_ms(10000); granted_ticks=g_ticks;
        method_recorded=false;
        whole_frame=true; flip_stale=false; record=(struct present_record){0};
        flip_on=lease_render3d=flip_refused=false; flip_pending[0]=flip_pending[1]=(struct flip_damage){0};
        for (unsigned i=0;i<256;++i) {
            palette[i]=0;
            gamma.red[i]=gamma.green[i]=gamma.blue[i]=(uint16_t)(i*257);
        }
        palette_result=1;
        gamma_hw=false; gamma_result=1; /* fx-d3dsav round 2: the mode's own colormap */
        dac_dirty_first=256; dac_dirty_end=0; dac_loads=0; dac_loading=false;
        dac_deferred=false; frame_done_ticks=0; vblank_at_us=0; vblank_period_us=0; /* fx-wormsflick */
        /* Round 2: a loader of an earlier lease that outlived the revoke's
         * wait no longer owns anything here (it cancels on resuming). */
        dac_fail_streak=0; vblank_backoff_until=0;
        /* The mode transaction's system palette, which the fbdev index
         * encoding describes, is on the DAC until the first load. */
        for (unsigned i=0;i<256;++i) dac_shown[i]=f->bpp==8 ? capture_masked(f,i) : 0;
        composing=blacked=false;
        active=true;lease_origin_generation=fb_generation;
        if (lease_perf_begin) lease_perf_begin(holder,desktop_pid,token,fb_generation);
        a->token=token; a->generation=fb_generation; a->scale=scale; a->surface=leased;
        /* fx-gamecursor2: the software pointer's state for this lease. */
        if (fbdev_lease_cursor_begin) fbdev_lease_cursor_begin(fb_generation,lease_indexed(&leased,f));
    } else if (replacing && f->present && f->mode_id==application.mode_id &&
        f->width==application.width && f->height==application.height &&
        f->bpp==application.bpp && f->pitch==application.pitch && !restore_pending) {
        /* A refusal before scanout changed, or recovery of the previous
         * application after ownership changed. Its mode and tuple stay, held
         * black and fenced: the desktop resumes it (COMPOSE first=0) and the
         * application keeps its mode, as a failed ChangeDisplaySettings or
         * SetDisplayMode keeps the current one; or the hold expires. */
        active=true; blacked=true;
        fb_generation=f->generation;
        lease_origin_generation=fb_generation;
        a->token=token; a->generation=fb_generation; a->mode=f->mode_id;
        a->surface=layout; a->scale=scale;
        whole_frame=true; flip_stale=false;
        if (fbdev_lease_cursor_begin) fbdev_lease_cursor_begin(fb_generation,lease_indexed(&layout,f));
        black_deadline=deadline_after_ms(W32_DISPLAY_GRACE_MS+BLACK_WATCHDOG_MARGIN_MS);
        if (lease_perf_begin) lease_perf_begin(holder,desktop_pid,token,fb_generation);
    } else if (replacing) {
        /* Retain the original return target and recovery fence. No failed
         * replacement may resume the desktop over the application's mode. */
        restore_pending=true;
        restore_attempts=0;
        restore_retry_after=0;
    }
    transfer=false;
    if (session_event_recheck) session_event_recheck();   /* fx-idlework2: saver inhibition */
    kmutex_unlock(&lease_lock);
    klog("[display] present_lease=grant pid=%u token=%u generation=%u scale=%u result=%d stage=%s mode=%u desktop_mode=%u format=%u",
        a->pid,fresh,fb_generation,chosen,e,e ? stage : "published",requested_mode,saved_mode,leased.format);
    a->count=display_present_mode_sets ? display_present_mode_sets()-before_sets : 0;
    klog("[display] mode-transition pid=%u call=grant token=%u mode=%u replace=%u mode_sets=%u desktop_composes=0 result=%d retained_mode=%u",
        a->pid,fresh,requested_mode,(unsigned)replacing,a->count,e,e && active ? f->mode_id : 0);
    if (!e && display_addin_display_event) display_addin_display_event(a->pid,"grant"); /* fx-voodoo12: another program's mode */
    if (!e && w32_trace_lease) w32_trace_lease(a->pid);
    return e;
}
/* fx-selftest2: the display half of a Win32 lease without a client (the
 * Quake III Demo leases of T23 74f361b1 failed here): grant's suspend,
 * cursor hide, delegated mode set and 3D preparation, a hold, then revoke's
 * restore, resume and repaint request. transfer excludes a real lease. */
int display_present_selftest(uint16_t mode, uint32_t hold_ms, struct display_lease_selftest *out)
{
    *out=(struct display_lease_selftest){.mode=mode};
    struct process *d=proc_find(supervisor_desktop_pid());
    if (!d || d->state!=PROC_LIVE) return -ESRCH;
    kmutex_lock(&lease_lock);
    if (active || transfer || restore_pending || frame_running || display_fullscreen_active()) {
        kmutex_unlock(&lease_lock); return -EBUSY;
    }
    transfer=true;
    uint16_t desktop_mode=fbdev_get()->mode_id;
    out->desktop_mode=desktop_mode; out->before_generation=fbdev_get()->generation;
    kmutex_unlock(&lease_lock);
    int e=display_worker_start();
    bool suspended=false;
    /* The grant reserves admission before draining existing presenters. */
    if (!e) e=grants_display_suspend(true);
    out->suspend=e; suspended=!e;
    if (!e) fbdev_cursor_hide();
    uint64_t t0=g_ticks;
    if (!e) e=out->set=display_set_for_present(d,mode,true);
    out->set_ms=(uint32_t)(g_ticks-t0);
    const struct fb_device *f=fbdev_get();
    out->width=f->width; out->height=f->height; out->bpp=f->bpp; out->lease_generation=f->generation;
    if (!e && render3d_native_prepare) out->prepare=render3d_native_prepare();
    if (!e) task_sleep_ms(hold_ms);
    t0=g_ticks;
    if (suspended) out->restore=display_return_for_present(d,desktop_mode,false);
    out->restore_ms=(uint32_t)(g_ticks-t0);
    out->restored_mode=fbdev_get()->mode_id;
    if (suspended) out->resume=grants_display_suspend(false);
    if (suspended && !out->restore && !out->resume && fbdev_get()->present) display_present_returned();
    kmutex_lock(&lease_lock);
    transfer=false;
    if (session_event_recheck) session_event_recheck();   /* fx-idlework2: saver inhibition */
    kmutex_unlock(&lease_lock);
    klog("[display] present_selftest mode=%u suspend=%d set=%d prepare=%d restore=%d resume=%d set_ms=%u restore_ms=%u",
        mode,out->suspend,out->set,out->prepare,out->restore,out->resume,out->set_ms,out->restore_ms);
    return e ? e : out->restore ? out->restore : out->resume;
}
struct frame_operation { struct uaddr *memory; struct ua_pin pin; uint32_t page; bool pinned, running; };
static void frame_cleanup(void *arg)
{
    struct frame_operation *op=arg;
    if (op->pinned) ua_unpin(op->memory,&op->pin);
    if (op->page) pmm_free(op->page);
    if (op->running) {
        kmutex_lock(&lease_lock); frame_running=false; kmutex_unlock(&lease_lock);
    }
}
static struct resident_surface *resident_find(uint32_t id)
{
    for (unsigned i=0;i<32;i++) if (id && resident[i].id==id) return &resident[i];
    return NULL;
}
static bool resident_rect(const struct resident_surface *s, int32_t x, int32_t y, uint32_t w, uint32_t h)
{
    return s && x>=0 && y>=0 && w && h && (uint64_t)(uint32_t)x+w<=s->width &&
        (uint64_t)(uint32_t)y+h<=s->height;
}
/* Lease lock and frame_running held. A former primary may still own row 0
 * after a hardware flip. Preserve that complete surface in an unused part
 * of the driver's claimed row interval before another operation writes it. */
static int resident_preserve_row0(const struct ciuki_w32_display_args *a, const struct fb_device *f,
                                  uint32_t except_id, uint32_t epoch)
{
    struct resident_surface *owner=NULL;
    for (unsigned i=0;i<32;i++) if (resident[i].id && resident[i].id!=except_id &&
        resident[i].row<f->height && resident[i].height) {
        if (owner || resident[i].row || resident[i].width!=f->width || resident[i].height!=f->height)
            return -EBUSY;
        owner=&resident[i];
    }
    if (!owner) return 0;
    uint32_t row=(resident_next+31u)&~31u;
    bool collision=true;
    while (collision) {
        collision=false;
        for (unsigned i=0;i<32;i++) if (resident[i].id && row<resident[i].row+resident[i].height &&
            (uint64_t)row+f->height>resident[i].row) {
            row=(resident[i].row+resident[i].height+31u)&~31u;collision=true;break;
        }
    }
    if (row<f->height || (uint64_t)row+f->height>resident_end) return -ENOMEM;
    struct fb_rect r={0,0,(int32_t)f->width,(int32_t)f->height};
    int e=fbdev_resident_command ? fbdev_resident_command(a->generation,epoch,CIUKI_PRESENT2D_COPY,
        &r,0,(int32_t)row,0,NULL,0) : -EOPNOTSUPP;
    /* The source remains intact even after a partial engine failure. */
    if (!e) owner->row=row;
    return e;
}
static bool resident_gamma_identity(const struct ciuki_present_gamma *g)
{
    for (unsigned i=0;i<256;i++)
        if (g->red[i]!=i*257u || g->green[i]!=i*257u || g->blue[i]!=i*257u) return false;
    return true;
}
/* Preserve software gamma when the mode has no programmable gamma ramp.
 * Ordinary resident frames never take this read/convert/write path. */
static int resident_gamma_show(struct proc_thread *t, const struct ciuki_w32_display_args *a,
                               const struct fb_device *f, const struct resident_surface *s, uint32_t epoch, uint32_t flags)
{
    struct process *p=t->process;
    int e=display_bands_reserve();
    cvp_format fmt=band_format(f);
    if (!e && cvp_surface_lut_init(&band_lut,&layout,palette,&gamma,&fmt)) e=-EINVAL;
    kmutex_lock(&lease_lock);
    if (!e) e=admission(p,a);
    if (!e) {
        /* Converted bands target row 0. Use the checked SHOW boundary so
         * a refused or unsettled home cannot be mistaken for success. */
        struct fb_rect home={0,0,(int32_t)f->width,(int32_t)f->height};
        e=fbdev_resident_command ? fbdev_resident_command(a->generation,epoch,
            CIUKI_PRESENT2D_SHOW,&home,0,0,flags,NULL,0) : -EOPNOTSUPP;
    }
    kmutex_unlock(&lease_lock);
    uint32_t stride=f->width*(f->bpp/8);
    uint32_t band=FBDEV_NATIVE_BAND_BYTES/stride;
    if (!band) return -EINVAL;
    for (uint32_t y=0;!e && y<f->height;y+=band) {
        uint32_t rows=f->height-y<band ? f->height-y : band;
        struct fb_rect r={0,(int32_t)(s->row+y),(int32_t)f->width,(int32_t)rows};
        kmutex_lock(&lease_lock);
        e=admission(p,a);
        if (!e) e=fbdev_resident_command ? fbdev_resident_command(f->generation,epoch,CIUKI_PRESENT2D_READ,&r,0,0,0,band_source,stride) : -EOPNOTSUPP;
        for (uint32_t i=0;!e && i<rows;i++)
            if (cvp_surface_convert(&band_lut,band_source+i*stride,1,0,f->width,band_native+i*stride,stride)) e=-EINVAL;
        if (!e) e=fbdev_present_native_rows(f->generation,0,y,f->width,rows,band_native,stride);
        if (!e && w32_paint_store) w32_paint_store(t,(uint64_t)rows*stride,false);
        kmutex_unlock(&lease_lock);
    }
    return e;
}
static int resident_call(struct proc_thread *t, struct ciuki_w32_display_args *a)
{
    struct ciuki_present2d q;
    int e=copy_from_user(&q,a->address,sizeof(q));
    if (e) return e;
    if (q.size!=sizeof(q) || q.operation<CIUKI_PRESENT2D_CREATE || q.operation>CIUKI_PRESENT2D_SHOW) return -EINVAL;
    if (q.flags & ~(CIUKI_PRESENT2D_NOVSYNC|CIUKI_PRESENT2D_DONOTWAIT) ||
        (q.flags && q.operation!=CIUKI_PRESENT2D_SHOW)) return -EINVAL;
    kmutex_lock(&lease_lock);
    e=admission(t->process,a);
    if (!e && frame_running) e=-EBUSY;
    /* The lookup and this request can straddle another thread's Flip.
     * Prove the shared front under the lock before publishing frame_running;
     * that flag excludes another resident request until this one finishes. */
    if (!e && q.primary && (!resident_ready || q.primary!=resident[0].id)) e=-EAGAIN;
    if (!e && q.operation==CIUKI_PRESENT2D_SHOW && dac_loading) e=-EBUSY;
    const struct fb_device f=*fbdev_get();
    bool native=scale==1 && layout.width==f.width && layout.height==f.height &&
        cvp_surface_bytes(layout.format)==f.bpp/8 &&
        (f.bpp!=16 || layout.format==native16_format(&f,layout.format));
    if (f.bpp==32 && (f.red_size!=8 || f.red_pos!=16 || f.green_size!=8 || f.green_pos!=8 ||
        f.blue_size!=8 || f.blue_pos!=0)) native=false;
    if (f.bpp==16 && (f.blue_size!=5 || f.blue_pos || f.red_size!=5 || f.green_pos!=5 ||
        (layout.format==CIUKI_PRESENT_RGB565 ? f.red_pos!=11 || f.green_size!=6 :
         layout.format!=CIUKI_PRESENT_XRGB1555 || f.red_pos!=10 || f.green_size!=5))) native=false;
    if (!e && (!native || resident_gpu_opens)) e=-EOPNOTSUPP;
    bool creating=q.operation==CIUKI_PRESENT2D_CREATE;
    bool initialize=!resident_ready && creating;
    if (!e && !resident_ready && !creating) e=-EACCES;
    if (!e) frame_running=true;
    kmutex_unlock(&lease_lock);
    if (e) return e;
    struct frame_operation op={.memory=t->process->memory,.running=true};
    t->cleanup=frame_cleanup; t->operation=&op;
    uint32_t first=0, end=0, epoch=0;
    bool epoch_lost=false;
    if (creating) {
        /* fx-hlblack2: row 0 is shown again and may be a frame old (the
         * last RAM frame was on the other page). The frame path writes its
         * next frame whole after a stopped flip; under resident state it
         * takes the handoff branch instead, so say so here. */
        if (initialize && flip_stop("resident-primary")) {
            kmutex_lock(&lease_lock); flip_stale=true; kmutex_unlock(&lease_lock);
        }
        e=fbdev_resident_info ? fbdev_resident_info(a->generation,initialize,&first,&end,&epoch) : -EOPNOTSUPP;
    }
    kmutex_lock(&lease_lock);
    if (!e) e=admission(t->process,a);
    if (!e && creating) {
        if (resident_ready && epoch!=resident_epoch) { resident_forget(); epoch_lost=true; }
        resident_ready=true; resident_epoch=epoch;
        resident_next=first>f.height ? first : f.height; resident_end=end;
    }
    struct resident_surface *s=NULL, *src=NULL;
    bool created=false;
    if (!e && q.operation==CIUKI_PRESENT2D_CREATE) {
        if (q.id || q.source>CIUKI_PRESENT2D_OFFSCREEN || !q.width || !q.height ||
            q.width>f.width || q.height>f.height || q.x || q.y || q.source_x || q.source_y ||
            q.colour || q.address || q.pitch || (!q.source && (q.width!=f.width || q.height!=f.height))) e=-EINVAL;
        /* GDI and DirectDraw ask for the same primary, not two copies. */
        if (!e && !q.source && resident[0].id) s=&resident[0];
        else if (!e) {
            unsigned i=q.source ? 1u : 0u;
            while (i<32 && resident[i].id) i++;
            bool visible=!q.source && !resident_end;
            uint32_t row=visible ? 0u : (resident_next+31u)&~31u;
            bool collision=true;
            while (collision) {
                collision=false;
                for (unsigned j=0;j<32;j++) if (resident[j].id && row<resident[j].row+resident[j].height &&
                    (uint64_t)row+q.height>resident[j].row) {
                    row=(resident[j].row+resident[j].height+31u)&~31u; collision=true; break;
                }
            }
            if (i==32 || (!visible && (uint64_t)row+q.height>resident_end)) e=-ENOMEM;
            else {
                uint32_t id=gen_alloc();
                if (!id) e=-EOVERFLOW;
                else {
                    s=&resident[i]; *s=(struct resident_surface){id,row,q.width,q.height};
                    created=true;
                }
            }
        }
        if (!e) { q.id=s->id; q.pitch=f.pitch; }
    } else if (!e) {
        s=resident_find(q.id);
        if (!s) e=-EACCES;
        else if (q.operation==CIUKI_PRESENT2D_DESTROY) {
            /* The primary belongs to the lease; one consumer releasing it
             * cannot destroy another GDI/DDraw consumer's primary. */
            if (s!=resident) s->id=0;
        } else if (!resident_rect(s,q.x,q.y,q.width,q.height)) e=-EINVAL;
        else if (q.operation==CIUKI_PRESENT2D_SHOW && (q.x || q.y || q.width!=f.width || q.height!=f.height)) e=-EINVAL;
        else if (q.operation==CIUKI_PRESENT2D_COPY) {
            src=resident_find(q.source);
            if (!resident_rect(src,q.source_x,q.source_y,q.width,q.height)) e=-EINVAL;
        }
    }
    struct resident_surface dst=s ? *s : (struct resident_surface){0}, source=src ? *src : (struct resident_surface){0};
    epoch=resident_epoch;
    /* Removing a drawn software pointer synchronously drains the engine.
     * Refuse a busy DONOTWAIT before that or any other SHOW preparation;
     * the command boundary still rechecks before submitting the flip. */
    if (!e && q.operation==CIUKI_PRESENT2D_SHOW && (q.flags&CIUKI_PRESENT2D_DONOTWAIT))
        e=fbdev_resident_admit ? fbdev_resident_admit(a->generation,epoch) : -EOPNOTSUPP;
    kmutex_unlock(&lease_lock);
    bool io=q.operation==CIUKI_PRESENT2D_WRITE || q.operation==CIUKI_PRESENT2D_READ;
    bool software_gamma=!e && q.operation==CIUKI_PRESENT2D_SHOW && f.bpp!=8 && !gamma_hw && !resident_gamma_identity(&gamma);
    uint64_t started_cycles=present_cycles(), started_ticks=g_ticks;
    uint32_t row_bytes=q.width*(f.bpp/8);
    bool cursor_excluded=!e && (created || q.operation>CIUKI_PRESENT2D_DESTROY) && fbdev_lease_cursor_exclude;
    if (cursor_excluded) fbdev_lease_cursor_exclude(a->generation);
    if (!e && q.operation==CIUKI_PRESENT2D_SHOW) {
        kmutex_lock(&lease_lock);
        e=admission(t->process,a);
        /* A blit-only present and software gamma write row 0. Hardware
         * flips need no extra page and keep a row-zero back buffer intact. */
        if (!e && (software_gamma || !fbdev_resident_can_flip ||
            !fbdev_resident_can_flip(a->generation,epoch)))
            e=resident_preserve_row0(a,&f,software_gamma ? 0u : dst.id,epoch);
        if (!e && software_gamma) dst=*s;
        kmutex_unlock(&lease_lock);
    }
    if (!e && created) {
        struct fb_rect clear={0,(int32_t)dst.row,(int32_t)dst.width,(int32_t)dst.height};
        /* fx-hlblack2: the primary is the lease's screen. One allocated in
         * the offscreen rows after frames already reached row 0 (the
         * accelerator finished its initialisation after the first RAM
         * FRAME) starts as a copy of what the screen shows, so its first
         * SHOW changes nothing a consumer did not draw: a DirectDraw
         * program that blits only parts of its primary, or GDI output over
         * a program's frames, kept cleared rows around them. Row 0 is the
         * scan-out here: no resident SHOW can have run without a primary
         * (it would own slot 0), flip_stop homed a RAM flip, and a RAM
         * FRAME under resident state homes it too (resident_frame_home).
         * Not after an epoch loss inside this call (the old scan-out row is
         * unknown here) and not under software gamma (row 0 then holds
         * converted pixels, the primary raw ones): those keep the clear. */
        bool seed=!q.source && dst.row && !epoch_lost && dst.width==f.width && dst.height==f.height &&
            (f.bpp==8 || gamma_hw || resident_gamma_identity(&gamma));
        struct fb_rect screen={0,0,(int32_t)f.width,(int32_t)f.height};
        kmutex_lock(&lease_lock);
        e=admission(t->process,a);
        /* fx-hlquit: the same holds for a primary placed on the visible
         * rows (no offscreen rows for it: the engine offers none, a 3D
         * owner holds them, or their proof is still owed). Once this lease
         * has shown a frame, row 0 is the screen's picture and the primary
         * simply is that picture; clearing it blanked the whole screen
         * between the last RAM FRAME and the consumer's first upload, which
         * then redrew the screen band by band in view (trial upd13m, boot
         * 137: Half-Life's launcher after the game, "first-frame ...
         * path=direct", the accelerator ready 1.4 s later, "present2d
         * method=visible ... row=0"; the owner: "the menu keeps drawing
         * itself, flashing, then settles"). Before the first frame the rows
         * hold the mode set's neutral picture and the clear defines them. */
        bool kept=!seed && !q.source && !dst.row && !awaiting_first_frame && !epoch_lost &&
            dst.width==f.width && dst.height==f.height &&
            (f.bpp==8 || gamma_hw || resident_gamma_identity(&gamma));
        if (!e && !q.source)
            klog("[display] present2d primary generation=%u row=%u first=%u end=%u start=%s",
                 a->generation,dst.row,resident_next,resident_end,seed ? "seed" : kept ? "kept" : "clear");
        if (!e && !kept) e=!fbdev_resident_command ? -EOPNOTSUPP : seed ?
            fbdev_resident_command(a->generation,epoch,CIUKI_PRESENT2D_COPY,&screen,0,(int32_t)dst.row,0,NULL,0) :
            fbdev_resident_command(a->generation,epoch,CIUKI_PRESENT2D_FILL,&clear,0,0,0,NULL,0);
        kmutex_unlock(&lease_lock);
    }
    struct dac_outcome dac={.wait=1};
    if (!e && q.operation==CIUKI_PRESENT2D_SHOW && f.bpp==8) {
        kmutex_lock(&lease_lock);
        if (dac_dirty_first<dac_dirty_end && dac_retrace_ready() && dac_fail_streak<DAC_FAIL_MAX) {
            dac_loading=true;
            dac_drain(a->token,!q.flags,&dac);
            if (token==a->token) record.palette.with_frame+=dac.loads;
        }
        if (!valid(t->process,a)) e=-EACCES;
        kmutex_unlock(&lease_lock);
    }
    if (!e && io) {
        uint64_t bytes=(uint64_t)(q.height-1)*q.pitch+row_bytes;
        if (q.pitch<row_bytes || bytes>UINT32_MAX || (uint64_t)q.address+bytes>UINT32_MAX) e=-EINVAL;
        else { e=ua_pin(op.memory,&op.pin,q.address,(uint32_t)bytes,q.operation==CIUKI_PRESENT2D_READ); op.pinned=!e; }
        if (!e) e=display_bands_reserve();
    }
    if (!e && software_gamma) e=resident_gamma_show(t,a,&f,&dst,epoch,q.flags);
    if (!e && q.operation>CIUKI_PRESENT2D_DESTROY && !software_gamma) {
        uint32_t step=io ? FBDEV_NATIVE_BAND_BYTES/row_bytes : q.height;
        if (!step) e=-EINVAL;
        for (uint32_t y=0;!e && y<q.height;y+=step) {
            uint32_t rows=q.height-y<step ? q.height-y : step;
            struct fb_rect r={q.operation==CIUKI_PRESENT2D_COPY ? q.source_x : q.x,
                (int32_t)((q.operation==CIUKI_PRESENT2D_COPY ? source.row+(uint32_t)q.source_y : dst.row+(uint32_t)q.y)+y),
                (int32_t)q.width,(int32_t)rows};
            if (!e && q.operation==CIUKI_PRESENT2D_WRITE)
                for (uint32_t i=0;!e && i<rows;i++) e=ua_read(op.memory,band_native+i*row_bytes,q.address+(y+i)*q.pitch,row_bytes);
            kmutex_lock(&lease_lock);
            if (!e) e=admission(t->process,a);
            if (!e) e=fbdev_resident_command ? fbdev_resident_command(a->generation,epoch,q.operation,&r,q.x,
                (int32_t)(dst.row+(uint32_t)q.y),q.operation==CIUKI_PRESENT2D_SHOW ?
                    q.flags|(!dac.wait ? CIUKI_PRESENT2D_NOVSYNC:0) : q.colour,band_native,row_bytes) : -EOPNOTSUPP;
            kmutex_unlock(&lease_lock);
            if (!e && q.operation==CIUKI_PRESENT2D_READ)
                for (uint32_t i=0;!e && i<rows;i++) e=ua_write(op.memory,q.address+(y+i)*q.pitch,band_native+i*row_bytes,row_bytes);
        }
    }
    if (!e && q.operation==CIUKI_PRESENT2D_CREATE) e=copy_to_user(a->address,&q,sizeof(q));
    if (e && created) {
        kmutex_lock(&lease_lock);
        struct resident_surface *failed=resident_find(dst.id);
        if (failed) failed->id=0;
        kmutex_unlock(&lease_lock);
    }
    struct present_record summary={0}; int log=0;
    if (!e && q.operation==CIUKI_PRESENT2D_SHOW) {
        kmutex_lock(&lease_lock);
        e=admission(t->process,a);
        struct resident_surface *shown=resident_find(dst.id);
        if (!e && (!resident_ready || resident_epoch!=epoch || !shown)) e=-EAGAIN;
        if (!e) {
            /* DirectDraw rotates the resident IDs of a flip chain. The
             * shared GDI/DDraw primary follows the successfully shown full
             * surface; swapping records preserves every ID and VRAM row. */
            if (shown!=resident) {
                struct resident_surface previous=resident[0];
                resident[0]=*shown; *shown=previous;
            }
            const char *path=software_gamma ? "resident-gamma" : "resident";
            if (awaiting_first_frame) { awaiting_first_frame=false; first_frame_record(holder,token,path); }
            frame_done_ticks=g_ticks; whole_frame=false;
            struct band_plan plan={.n=1,.fmt=band_format(&f)};
            if (software_gamma) {
                plan.bytes=f.width*f.height*(f.bpp/8);
                uint32_t rows=FBDEV_NATIVE_BAND_BYTES/(f.width*(f.bpp/8));
                plan.bands=(f.height+rows-1)/rows;
            }
            log=present_account(path,&plan,present_us(started_cycles,started_ticks),&summary);
        }
        kmutex_unlock(&lease_lock);
    }
    if (cursor_excluded && fbdev_lease_cursor_include) fbdev_lease_cursor_include(a->generation);
    frame_cleanup(&op); t->cleanup=NULL; t->operation=NULL;
    if (log) present_log(&summary,log==1 ? "first" : "periodic",log!=1);
    return e;
}
/* FRAME damage (present_abi.h): count=0 is the whole surface; otherwise
 * first=y<<16|x and count=height<<16|width in surface pixels. */
static int frame_damage(const struct ciuki_present_surface *s, const struct ciuki_w32_display_args *a, unsigned d[4])
{
    if (!a->count) return 0;
    d[0]=a->first&0xffffu; d[1]=a->first>>16; d[2]=a->count&0xffffu; d[3]=a->count>>16;
    if (!d[2] || !d[3] || d[0]>=s->width || d[2]>s->width-d[0] || d[1]>=s->height || d[3]>s->height-d[1]) return -EINVAL;
    return 1;
}
/* fx-hlplay round 2-4: when the program's pixels are already the native
 * pixels (RGB565, XRGB1555 or XRGB8888 on the same mode layout, identity
 * gamma, no scaling) and the band lies wholly inside the surface, the band is
 * written from the pinned user pages straight to the screen: one copy per
 * frame, at any pitch. Any other frame (a gamma ramp, a format conversion,
 * a palette, a border, scale 2-3) is converted from the pinned pages into
 * the band (frame_pinned, "convert"), without the ua_read pass into
 * band_source.
 * Wine 10.0 does the same for a DIB whose format matches the destination
 * (dlls/win32u/dibdrv/bitblt.c dibdrv_PutImage: matching_color_info, then
 * copy_rect; primitives.c copy_rect_16: one memmove per row for
 * R2_COPYPEN). The band path read the rows into band_source and converted
 * them into band_native first. */
/* Weak so the presenter fixtures that model uaddr and fbdev without them
 * keep the band path; the kernel always links both (uaddr.c, fbdev.c). */
#pragma weak fbdev_present_native_spans
struct direct_rows {
    struct uaddr *memory; const struct ua_pin *pin; uint32_t address, pitch, column, first, sb;
    uint8_t straddle[4]; /* one pixel split by a page boundary (odd pitch) */
};
/* Whole pixels only: a piece ending inside a pixel is cut at the pixel
 * before it, and a pixel split by the page boundary is assembled from both
 * pages in straddle (fx-hlplay round 4: any pitch goes direct). */
static const void *direct_span(void *ctx, unsigned row, uint32_t at, uint32_t *bytes)
{
    struct direct_rows *d=ctx;
    uint32_t va=d->address+(d->first+row)*d->pitch+d->column+at, got=0;
    const uint8_t *p=ua_pinned_view(d->memory,d->pin,va,&got);
    if (!p) return 0;
    if (got>=d->sb) { *bytes=got-got%d->sb; return p; }
    uint32_t more=0;
    const uint8_t *q=ua_pinned_view(d->memory,d->pin,va+got,&more);
    if (!q || more<d->sb-got) return 0;
    memcpy(d->straddle,p,got); memcpy(d->straddle+got,q,d->sb-got);
    *bytes=d->sb;
    return d->straddle;
}
static bool frame_pinned(const struct band_plan *b)
{
    return ua_pinned_view && b->n>=1 && b->n<=3 && b->s.width*cvp_surface_bytes(b->s.format)<=FBDEV_NATIVE_BAND_BYTES;
}
static bool frame_direct(const struct band_plan *b)
{
    return frame_pinned(b) && b->n==1 && fbdev_present_native_spans && band_lut.exact &&
        b->x0>=b->ox && b->x1<=b->ox+b->w && b->y0>=b->oy && b->y1<=b->oy+b->h;
}
/* A RAM FRAME and resident GDI/DDraw share the lease's primary. Keep its
 * handle and the other allocations. Software gamma keeps its raw pixels
 * offscreen; otherwise its location changes to row 0. frame_running excludes
 * another resident request throughout this handoff. */
static int resident_frame_home(struct proc_thread *t, const struct ciuki_w32_display_args *a,
                               const struct fb_device *f, bool keep_raw,
                               struct resident_surface *raw, uint32_t *epoch)
{
    bool excluded=fbdev_lease_cursor_exclude!=NULL;
    if (excluded) fbdev_lease_cursor_exclude(a->generation);
    kmutex_lock(&lease_lock);
    int e=admission(t->process,a);
    if (!e && !resident_ready) e=-EAGAIN;
    if (!e) e=resident_preserve_row0(a,f,keep_raw ? 0u : resident[0].id,resident_epoch);
    struct resident_surface *s=&resident[0];
    if (!e && !keep_raw && s->id && s->row) {
        struct fb_rect r={0,(int32_t)s->row,(int32_t)f->width,(int32_t)f->height};
        e=fbdev_resident_command ? fbdev_resident_command(a->generation,resident_epoch,
            CIUKI_PRESENT2D_COPY,&r,0,0,0,NULL,0) : -EOPNOTSUPP;
    }
    if (!e) {
        /* An offscreen handle can be shown before a primary exists. Home
         * either case, and wait until row 0 is latched before releasing the
         * primary's former scanout rows to another resident allocation. */
        struct fb_rect r={0,0,(int32_t)f->width,(int32_t)f->height};
        e=fbdev_resident_command ? fbdev_resident_command(a->generation,resident_epoch,
            CIUKI_PRESENT2D_SHOW,&r,0,0,0,NULL,0) : -EOPNOTSUPP;
    }
    if (!e) {
        /* A partial engine failure is returned without replay or publishing
         * a new location. The offscreen source remains owned by this ID. */
        if (!keep_raw && s->id) s->row=0;
        if (keep_raw) { *raw=*s;*epoch=resident_epoch; }
        flip_on=false;
        flip_pending[0]=flip_pending[1]=(struct flip_damage){0};
    }
    kmutex_unlock(&lease_lock);
    if (excluded && fbdev_lease_cursor_include) fbdev_lease_cursor_include(a->generation);
    return e;
}
/* A chosen RAM FRAME updates the raw resident primary and its gamma
 * scanout from the same bounded input snapshot. Re-reading application
 * memory for conversion could produce a different raw/displayed image. */
static int resident_frame_band(struct process *p, const struct ciuki_w32_display_args *a,
                               struct band_plan *b, unsigned y, unsigned rows,
                               const struct resident_surface *raw, uint32_t epoch)
{
    uint32_t width=b->x1-b->x0,bytes=cvp_surface_bytes(b->s.format),stride=width*bytes;
    if (!band_source || !band_native) return -ENOMEM;
    if (!raw->row || b->n!=1 || b->ox || b->oy ||
        b->w!=b->fmt.width || b->h!=b->fmt.height || bytes!=b->fmt.bytes ||
        !stride || (uint64_t)rows*stride>FBDEV_NATIVE_BAND_BYTES ||
        (uint64_t)rows*b->stride>FBDEV_NATIVE_BAND_BYTES) return -EINVAL;
    int e=0;
    for (unsigned i=0;!e && i<rows;i++)
        e=band_read(b,band_source+i*stride,(y+i)*b->s.pitch+b->x0*bytes,stride);
    for (unsigned i=0;!e && i<rows;i++)
        if (cvp_surface_convert(&band_lut,band_source+i*stride,1,0,width,
            band_native+i*b->stride,b->stride)) e=-EINVAL;
    struct fb_rect r={(int32_t)b->x0,(int32_t)(raw->row+y),(int32_t)width,(int32_t)rows};
    kmutex_lock(&lease_lock);
    if (!e) e=admission(p,a);
    if (!e && (!resident_ready || resident_epoch!=epoch || resident[0].id!=raw->id ||
        resident[0].row!=raw->row)) e=-EAGAIN;
    if (!e) e=fbdev_resident_command ? fbdev_resident_command(a->generation,epoch,CIUKI_PRESENT2D_WRITE,
        &r,0,0,0,band_source,stride) : -EOPNOTSUPP;
    kmutex_unlock(&lease_lock);
    return e;
}
static int frame(struct proc_thread *t, struct ciuki_w32_display_args *a, bool *retraced)
{
    *retraced=false;
    struct process *p=t->process;
    unsigned damage[4]={0};
    kmutex_lock(&lease_lock);
    if ((composing || transfer || blacked) && valid_tuple(p,a)) { kmutex_unlock(&lease_lock); return -EAGAIN; }
    if (!valid(p,a)) { kmutex_unlock(&lease_lock); return -EACCES; }
    if (frame_running) { record.cadence.busy++; kmutex_unlock(&lease_lock); return -EBUSY; }
    bool resident_handoff=resident_ready;
    struct ciuki_present_surface s=layout;
    struct fb_device f=*fbdev_get();
    unsigned n=scale;
    int partial=frame_damage(&s,a,damage);
    if (partial<0 || (uint64_t)a->address+s.size>UINT32_MAX) {
        kmutex_unlock(&lease_lock); return partial<0 ? partial : -EFAULT;
    }
    if (whole_frame || flip_stale) partial=0;
    uint64_t deadline=next_frame;
    cvp_format fmt=band_format(&f);
    /* PALETTE/GAMMA are refused while frame_running: the tables stay exact. */
    bool indexed=lease_indexed(&s,&f);
    bool keep_raw=resident_handoff && f.bpp!=8 && !gamma_hw && !resident_gamma_identity(&gamma);
    if (indexed) indexed_identity(&f,index_identity);
    int e=cvp_surface_lut_init(&band_lut,&s,indexed ? index_identity : palette,indexed ? NULL : &gamma,&fmt) ? -EINVAL : 0;
    if (!e) frame_running=true;
    bool flip_was=flip_on, render3d=lease_render3d || flip_refused;
    struct flip_damage pending[2]={flip_pending[0],flip_pending[1]};
    kmutex_unlock(&lease_lock);
    if (e) return e;
    struct frame_operation op={.memory=p->memory,.running=true};
    t->cleanup=frame_cleanup; t->operation=&op;
    struct resident_surface raw={0};uint32_t raw_epoch=0;
    if (resident_handoff) {
        e=resident_frame_home(t,a,&f,keep_raw,&raw,&raw_epoch);
        if (!e) flip_was=false;
    }
    /* fx-scperf round 2: a call that arrives before the lease's next slot
     * sleeps here; the record counts it (present-cadence paced=). The
     * authored DirectDraw keeps its slots on this grid and never does. */
    uint64_t paced_from=g_ticks;
    bool paced=false;
    while (g_ticks*UINT64_C(1000000)<deadline) {
        paced=true;
        task_sleep_ms(1);
        kmutex_lock(&lease_lock);
        bool ok=valid(p,a);
        kmutex_unlock(&lease_lock);
        if (!ok) { e=-EACCES; break; }
    }
    uint32_t paced_ms=paced ? (uint32_t)(g_ticks-paced_from) : 0u;
    /* fx-wormsflick: the slot this frame belongs to (its next one follows
     * it even when the retrace wait below runs into the next). */
    uint64_t slot_ns=g_ticks*UINT64_C(1000000);
    /* fx-hlplay round 4: two pages when the mode and its family allow. */
    uint32_t page_row=0, hidden=0;
    const char *method=0;
    /* Resident handles retain these rows; legacy double buffering must not
     * borrow them or advance their cache epoch during a RAM FRAME. */
    if (!e && !resident_handoff && !render3d && fbdev_flip_page)
        page_row=fbdev_flip_page(a->generation,&method,&hidden);
    bool flipping=page_row!=0;
    unsigned slot=hidden ? 1u : 0u, own[4]={damage[0],damage[1],damage[2],damage[3]};
    int own_partial=partial;
    if (flipping) {
        struct flip_damage want=flip_was ? pending[slot] : (struct flip_damage){.whole=true};
        if (want.whole) partial=0;
        else if (partial && want.any) {
            unsigned x1=damage[0]+damage[2], y1=damage[1]+damage[3];
            if (want.x0<damage[0]) damage[0]=want.x0;
            if (want.y0<damage[1]) damage[1]=want.y0;
            if (want.x1>x1) x1=want.x1;
            if (want.y1>y1) y1=want.y1;
            damage[2]=x1-damage[0]; damage[3]=y1-damage[1];
        }
    } else if (flip_was) {
        /* The flip stopped (another family, a 3D pin): row 0 is shown again
         * and may be a frame old, so this frame is written whole. */
        flip_stop("unavailable");
        partial=0;
    }
    unsigned sb=cvp_surface_bytes(s.format);
    if (!e) {
        /* Only the damaged source rows are pinned. */
        uint32_t base=partial ? a->address+damage[1]*s.pitch : a->address;
        uint32_t bytes=partial ? (damage[3]-1)*s.pitch+(damage[0]+damage[2])*sb : s.size;
        e=ua_pin(p->memory,&op.pin,base,bytes,false);
        op.pinned=!e;
    }
    struct band_plan plan;
    band_plan_init(&plan,&s,&f,n,partial ? damage : NULL);
    plan.memory=p->memory; plan.address=a->address;
    bool direct=!e && !raw.id && op.pinned && !flipping && frame_direct(&plan);
    if (!e && op.pinned && !direct && frame_pinned(&plan)) plan.pin=&op.pin;
    struct direct_rows rows_at={.memory=p->memory,.pin=&op.pin,.address=a->address,.pitch=s.pitch,
        .column=(plan.x0-plan.ox)*sb,.sb=sb};
    /* fx-wormsflick: entries left by PALETTE go now, in this frame's own
     * turn: the lease CRTC's retrace, the DAC load, then the copy at once.
     * Round 2 (review finding 2): a standalone load in flight (PALETTE of
     * another thread, the display worker's fallback) is waiting for its
     * retrace or loading: this frame's pixels follow it, never overtake it.
     * The wait is outside the locks, one tick at a time with the lease
     * proven, at most DAC_LOADER_WAIT_MS; then the frame is refused busy. */
    bool dac_turn=false;
    struct dac_outcome dac={.wait=1};
    if (!e && indexed) {
        uint64_t hold_from=g_ticks, hold_us=present_now_us();
        bool held=false;
        for (;;) {
            kmutex_lock(&lease_lock);
            bool ok=valid(p,a), busy=ok && dac_loading;
            if (!busy && held && ok) {
                uint64_t us=present_now_us()-hold_us;
                record.palette.frame_waits++;
                if (us>record.palette.frame_wait_max_us) record.palette.frame_wait_max_us=us>UINT32_MAX ? UINT32_MAX : (uint32_t)us;
            }
            if (ok && !busy && !flipping && dac_dirty_first<dac_dirty_end && dac_retrace_ready() &&
                dac_fail_streak<DAC_FAIL_MAX) {
                dac_loading=true; dac_turn=true;
                dac_drain(a->token,true,&dac);
                if (token==a->token) record.palette.with_frame+=dac.loads;
            }
            bool expired=busy && g_ticks-hold_from>=DAC_LOADER_WAIT_MS;
            if (expired) { record.palette.frame_busy++; record.cadence.busy++; }
            kmutex_unlock(&lease_lock);
            if (!ok) { e=-EACCES; break; }
            if (!busy) break;
            if (expired) { e=-EBUSY; break; }
            held=true;
            task_sleep_ms(1);
        }
    }
    uint64_t start_cycles=present_cycles(), start_ticks=g_ticks;
    /* The hidden page was on screen until the last flip: wait until that
     * flip is latched (at most one refresh) before writing it. */
    if (!e && flipping) e=fbdev_flip_settle(a->generation);
    for (unsigned y=plan.y0;y<plan.y1 && !e;) {
        unsigned rows=plan.y1-y<plan.band_rows ? plan.y1-y : plan.band_rows;
        if (raw.id) e=resident_frame_band(p,a,&plan,y,rows,&raw,raw_epoch);
        else if (!direct) e=band_fill(&plan,y,rows);
        /* Pin and reads may yield. The final proof is under the same lock
         * as revocation and spans the complete bounded native write. */
        kmutex_lock(&lease_lock);
        if (!e && !valid(p,a)) e=-EACCES;
        if (!e && flipping)
            e=fbdev_flip_rows(a->generation,hidden,plan.x0,y,plan.x1-plan.x0,rows,band_native,plan.stride);
        else if (!e && direct) {
            rows_at.first=y-plan.oy;
            e=fbdev_present_native_spans(a->generation,plan.x0,y,plan.x1-plan.x0,rows,direct_span,&rows_at);
        } else if (!e) e=fbdev_present_native_rows(a->generation,plan.x0,y,plan.x1-plan.x0,rows,band_native,plan.stride);
        kmutex_unlock(&lease_lock);
        if (!e) {
            uint32_t bytes=rows*(plan.x1-plan.x0)*plan.fmt.bytes;
            if (w32_paint_store) w32_paint_store(t,bytes,false);
            plan.bands++; plan.bytes+=bytes;
        }
        y+=rows;
        kpreempt_point();
    }
    if (flipping) {
        kmutex_lock(&lease_lock);
        if (!e && !valid(p,a)) e=-EACCES;
        kmutex_unlock(&lease_lock);
        /* Outside the lease lock: without an accelerator the display start
         * is a BIOS call (VBE 4F07h BL=80h). */
        if (!e) {
            e=fbdev_flip_show(a->generation,hidden);
            if (e) {
                kmutex_lock(&lease_lock);
                flip_refused=true; whole_frame=true;
                kmutex_unlock(&lease_lock);
                klog("[display] present flip=refused method=%s error=%d",method,e);
                flip_stop("refused");
                flipping=false; /* the pending pages are gone with the flip */
            }
        }
    }
    uint32_t us=present_us(start_cycles,start_ticks);
    uint64_t copied_us=dac_turn && dac.loaded_us ? present_now_us() : 0;
    kmutex_lock(&lease_lock);
    if (!e && !valid(p,a)) e=-EACCES;
    if (copied_us) { /* fx-wormsflick: new colours over rows not yet copied */
        uint64_t skew=copied_us>dac.loaded_us ? copied_us-dac.loaded_us : 0;
        if (skew>record.palette.skew_max_us) record.palette.skew_max_us=skew>UINT32_MAX ? UINT32_MAX : (uint32_t)skew;
    }
    if (paced) {
        record.cadence.paced++;
        if (paced_ms>record.cadence.paced_max_ms) record.cadence.paced_max_ms=paced_ms;
    }
    bool first=false, started=false;
    int log=0;
    struct present_record snapshot;
    if (flipping) {
        /* The other page lacks this frame's own change; a page whose write
         * failed is rewritten whole. */
        started=!flip_was;
        flip_on=true;
        if (!flip_was) flip_pending[0]=flip_pending[1]=(struct flip_damage){.whole=true};
        if (e) flip_pending[slot]=(struct flip_damage){.whole=true};
        else flip_pending[slot]=(struct flip_damage){0};
        flip_add(&flip_pending[slot^1u],!flip_was || !own_partial,own);
    }
    if (!e) {
        /* fx-wormsflick: a frame held for the retrace keeps its own slot.
         * Round 2 (review findings 3, 4): the answer needs a retrace the
         * driver observed and every entry of the turn loaded. */
        *retraced=dac_turn && dac.retraced;
        next_frame=cvp_present_deadline(dac_turn && !dac.wait ? slot_ns : g_ticks*UINT64_C(1000000));
        frame_done_ticks=g_ticks ? g_ticks : 1;
        first=awaiting_first_frame;
        awaiting_first_frame=false;
        if (!partial) whole_frame=flip_stale=false;
        log=present_account(flipping ? partial ? "flip-damage" : "flip" :
                            direct ? partial ? "direct-damage" : "direct" :
                            plan.pin ? partial ? "convert-damage" : "convert" :
                            partial ? "copy-damage" : "copy",&plan,us,&snapshot);
    }
    kmutex_unlock(&lease_lock);
    if (started) {
        /* fx-hlplay round 5: the refresh period the next frames wait out. */
        const char *timing=0;
        uint32_t period=fbdev_flip_timing ? fbdev_flip_timing(a->generation,&timing) : 0;
        klog("[display] present flip=start method=%s row=%u pid=%u token=%u refresh_mhz=%u timing=%s",method,page_row,
             p->pid,a->token,period ? (uint32_t)(1000000000ull/period) : 0u,timing ? timing : "none");
    }
    if (first) first_frame_record(p->pid,a->token,flipping ? "flip" : direct ? "direct" : plan.pin ? "convert" : "copy");
    if (log) present_log(&snapshot,log==1 ? "first" : "periodic",log==2);
    t->cleanup=0; t->operation=0; frame_cleanup(&op);
    return e;
}
/* Completed owned-copy presentation. A matching tiled receipt can go
 * directly to the authorized native scanout; conversion/gamma uses CPU. */
struct render3d_service;
extern int render3d_scanout(struct render3d_service *,uint32_t,const struct ciuki_w32_render3d_args *,
                           const struct fb_device *) __attribute__((weak));
int display_present_render3d(void *service, uint32_t pid,
    const struct ciuki_w32_render3d_args *r, const void *pixels, uint32_t bytes)
{
    struct ciuki_w32_display_args a={.token=r->token,.generation=r->generation};
    struct process *p=proc_find(pid);
    /* NULL pixels: the frame is GPU-resident; only the direct native path
     * may run, -EOPNOTSUPP asks the caller for the read-back CPU copy. */
    kmutex_lock(&lease_lock);
    int e=admission(p,&a);
    if (!e && frame_running) e=-EBUSY;
    /* fx-hlplay round 4: a lease that presents through the 3D path keeps
     * its scanout at row 0 (the engine's buffers live in the offscreen
     * rows); a flip in progress ends first. */
    bool stop_flip=!e && (flip_on || resident_ready);
    if (!e) { resident_forget(); lease_render3d=true; }
    kmutex_unlock(&lease_lock);
    if (stop_flip) flip_stop("3d");
    kmutex_lock(&lease_lock);
    if (!e) e=admission(p,&a);
    if (!e && frame_running) e=-EBUSY;
    struct ciuki_present_surface s=layout;
    struct fb_device f=*fbdev_get();
    unsigned n=scale;
    if (!e && (s.format!=CIUKI_PRESENT_XRGB8888 || s.width!=r->width ||
        s.height!=r->height || s.pitch!=r->pitch || s.size!=bytes)) e=-EOPNOTSUPP;
    bool direct=n==1 && s.width<=f.width && s.height<=f.height && service && render3d_scanout;
    const char *how="render3d-copy";
    struct method_record method={0}; bool method_log_now=false;
    if (!e && !pixels && !direct)
        method_log_now=method_take(&method,"copy",n!=1 ? "scale" : !service || !render3d_scanout ?
            "no-scanout" : "size",pid,-EOPNOTSUPP);
    if (!e && !pixels && !direct) e=-EOPNOTSUPP;
    cvp_format fmt=band_format(&f);
    if (!e && pixels && cvp_surface_lut_init(&band_lut,&s,palette,&gamma,&fmt)) e=-EINVAL;
    if (!e) frame_running=true;
    kmutex_unlock(&lease_lock);
    if (method_log_now) method_log(&method);
    if (e) return e;
    struct band_plan plan;
    band_plan_init(&plan,&s,&f,n,NULL);
    plan.pixels=pixels;
    uint64_t start_cycles=present_cycles(), start_ticks=g_ticks;
    if (direct) {
        /* A passing presenter/drawing conflict (2D activation, a cursor or
         * console write) is retried briefly outside the lease lock: one busy
         * moment must not fail SwapBuffers, which Quake III treats as fatal. */
        for (unsigned attempt=0;attempt<20;attempt++) {
            if (attempt) task_sleep_ms(1);
            kmutex_lock(&lease_lock);
            bool identity=true;
            for (unsigned i=0;i<256 && identity;i++)
                if (gamma.red[i]!=i*257u || gamma.green[i]!=i*257u || gamma.blue[i]!=i*257u) identity=false;
            /* fx-gamecursor2: the engine writes the scanout; the software
             * pointer leaves it first and returns after. */
            bool excluded=identity && valid(proc_find(pid),&a) && fbdev_lease_cursor_exclude;
            if (excluded) fbdev_lease_cursor_exclude(a.generation);
            e=!valid(proc_find(pid),&a) ? -EACCES : !identity ? -EOPNOTSUPP : render3d_scanout(service,pid,r,&f);
            if (excluded && fbdev_lease_cursor_include) fbdev_lease_cursor_include(a.generation);
            /* A non-identity device gamma ramp (Quake III's overbright bits
             * on SetDeviceGammaRamp) has no hardware LUT service here: the
             * frame is read back and the CPU copy applies the ramp. */
            if (!e) method_log_now=method_take(&method,"blit","render3d-scanout",pid,0);
            else if (e==-EOPNOTSUPP)
                method_log_now=method_take(&method,"copy",!identity ? "gamma" : "scanout-refused",pid,e);
            kmutex_unlock(&lease_lock);
            if (e!=-EBUSY) break;
        }
        if (method_log_now) { method_log(&method); method_log_now=false; }
        if (e!=-EOPNOTSUPP || !pixels) { how="render3d"; goto complete; }
        e=0;
    }
    /* fx-swpresent: the same bands as frame(), reading the owned copy. */
    for (unsigned y=0;y<plan.y1 && !e;) {
        unsigned rows=plan.y1-y<plan.band_rows ? plan.y1-y : plan.band_rows;
        e=band_fill(&plan,y,rows);
        kmutex_lock(&lease_lock);
        if (!e && !valid(proc_find(pid),&a)) e=-EACCES;
        if (!e) e=fbdev_present_native_rows(a.generation,0,y,plan.x1,rows,band_native,plan.stride);
        kmutex_unlock(&lease_lock);
        if (!e) { plan.bands++; plan.bytes+=rows*plan.x1*plan.fmt.bytes; }
        y+=rows;
        kpreempt_point();
    }
complete:;
    uint32_t us=present_us(start_cycles,start_ticks);
    kmutex_lock(&lease_lock);
    if (!e && !valid(proc_find(pid),&a)) e=-EACCES;
    bool first=false;
    int log=0;
    struct present_record snapshot;
    if (!e) {
        next_frame=cvp_present_deadline(g_ticks*UINT64_C(1000000));
        first=awaiting_first_frame;
        awaiting_first_frame=false;
        whole_frame=false;
        log=present_account(how,&plan,us,&snapshot);
    }
    frame_running=false;
    kmutex_unlock(&lease_lock);
    if (first) first_frame_record(pid,a.token,how);
    if (log) present_log(&snapshot,log==1 ? "first" : "periodic",log==2);
    return e;
}
bool display_present_drm_live(uint32_t pid,uint32_t t,uint32_t generation)
{
    struct ciuki_w32_display_args a={.token=t,.generation=generation};
    kmutex_lock(&lease_lock);
    bool live=valid_tuple(proc_find(pid),&a);
    kmutex_unlock(&lease_lock); return live;
}
/* Static Mesa control shares the present lease and frame exclusion. The
 * device callback receives only copied RAM while mode/revoke is excluded. */
int display_present_drm_control(void *opaque,uint32_t pid,struct ciuki_w32_render3d_args *r,
    void *data,uint32_t bytes,int (*dispatch)(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *))
{
    struct ciuki_w32_display_args lease={.token=r->token,.generation=r->generation};
    bool lifecycle=r->kind==CIUKI_DRM_CLOSE || r->kind==CIUKI_DRM_OPEN;
    kmutex_lock(&lease_lock);
    /* Opening/closing a retained context is not a scanout submission.
     * Keep tuple authentication and frame/transfer exclusion while GDI owns
     * presentation; Mesa must be able to release its private DRM client. */
    int e=lifecycle && !transfer ?
        (valid_tuple(proc_find(pid),&lease) ? 0 : -EACCES) : admission(proc_find(pid),&lease);
    if (!e && frame_running) e=-EBUSY;
    struct fb_device fb=*fbdev_get();
    if(!e && (scale!=1 || layout.width!=r->width || layout.height!=r->height)) e=-EOPNOTSUPP;
    if(!e) frame_running=true;
    bool resident_handoff=!e && resident_ready && r->kind==CIUKI_DRM_OPEN;
    if (resident_handoff) resident_forget();
    kmutex_unlock(&lease_lock);
    if(e) return e;
    if (resident_handoff) flip_stop("3d-open");
    /* fx-gamecursor2: a Mesa swap writes the scanout with the engine. */
    bool excluded=(r->kind==CIUKI_DRM_PRESENT || r->kind==CIUKI_DRM_PRESENT_PLANE) && fbdev_lease_cursor_exclude;
    if (excluded) fbdev_lease_cursor_exclude(lease.generation);
    e=dispatch(opaque,pid,r,data,bytes,&fb);
    if (excluded && fbdev_lease_cursor_include) fbdev_lease_cursor_include(lease.generation);
    kmutex_lock(&lease_lock);
    if(!e && (lifecycle ? transfer || !valid_tuple(proc_find(pid),&lease) : !valid(proc_find(pid),&lease))) e=-EACCES;
    if (!e && r->kind==CIUKI_DRM_OPEN) resident_gpu_opens++;
    if (!e && r->kind==CIUKI_DRM_CLOSE && resident_gpu_opens) resident_gpu_opens--;
    bool first=false;
    struct method_record method={0}; bool method_log_now=false;
    if(!e && r->kind==CIUKI_DRM_PRESENT) {
        lease_render3d=true;
        first=awaiting_first_frame; awaiting_first_frame=false; whole_frame=false;
        next_frame=cvp_present_deadline(g_ticks*UINT64_C(1000000));
    }
    if(!e && (r->kind==CIUKI_DRM_PRESENT || r->kind==CIUKI_DRM_PRESENT_PLANE))
        method_log_now=method_take(&method,"blit","drm-swap",pid,0);
    frame_running=false;
    kmutex_unlock(&lease_lock);
    if(method_log_now) method_log(&method);
    if(first) first_frame_record(pid,lease.token,"mesa");
    return e;
}
struct capture_operation { struct uaddr *memory; struct ua_pin pin; uint32_t base, pages; bool pinned; };
static void capture_cleanup(void *arg)
{
    struct capture_operation *op=arg;
    if (op->pinned) ua_unpin(op->memory,&op->pin);
    for (unsigned i=0;i<op->pages;i++) pmm_free(op->base+i*PAGE_SIZE);
}
static int capture_valid(struct process *p, const struct ciuki_w32_display_args *a)
{
    if (p->pid!=supervisor_desktop_pid() || p->pid!=desktop_pid || !grants_display_owner(p)) return -EPERM;
    if (!active || transfer || a->pid!=holder || a->token!=token || a->generation!=fb_generation ||
        !valid(proc_find(holder),a) || !present_client(p,holder)) return -EACCES;
    return frame_running || awaiting_first_frame ? -EAGAIN : 0;
}
/* fx-gamesquit item 5: the read-back palette of the scanout described by f,
 * or 0 when its pixels are direct colour (or the desktop's 8-bit system
 * palette, which the masks describe). An INDEX8 lease on this very scanout
 * (same fbdev generation) reads through the DAC shadow. Under lease_lock. */
static bool capture_indexed_lut(const struct fb_device *f, uint32_t out[256])
{
    if (!active || transfer || f->generation!=fb_generation || !lease_indexed(&layout,f)) return false;
    memcpy(out,dac_shown,sizeof(dac_shown));
    return true;
}
/* fx-hlplay round 4: every screen read-back (the desktop's CAPTURE and the
 * SSH snapshot) expands native pixels through the mode's colour masks only:
 * the reserved bits (VBE RsvdFieldPosition: byte 3 of x8r8g8b8, bit 15 of
 * x1r5g5b5), where the direct present leaves a program's spare bits, never
 * reach the XRGB8888 result, whose X byte is 0. In place, backwards (the
 * output is never smaller than the native pixels). */
static void capture_expand(const struct fb_device *f, uint8_t *raw, unsigned pixels, const uint32_t *lut, bool preempt)
{
    uint32_t *rgb=(void *)raw;
    unsigned bytes=f->bpp/8;
    for (unsigned i=pixels;i--;) {
        uint32_t v=0;
        for (unsigned b=0;b<bytes;b++) v|=(uint32_t)raw[i*bytes+b]<<(b*8);
        rgb[i]=lut && bytes==1 ? lut[v]&0xffffffu : capture_masked(f,v);
        if (preempt && !(i&4095)) kpreempt_point();
    }
}
static int capture(struct proc_thread *t, struct ciuki_w32_display_args *a)
{
    kmutex_lock(&lease_lock);
    int e=capture_valid(t->process,a);
    struct fb_device f=*fbdev_get();
    if (!e && (!f.width || !f.height || f.width>2048 || f.height>2048 ||
        !f.red_size || f.red_size>8 || !f.green_size || f.green_size>8 || !f.blue_size || f.blue_size>8 ||
        f.red_pos+f.red_size>f.bpp || f.green_pos+f.green_size>f.bpp || f.blue_pos+f.blue_size>f.bpp)) e=-EINVAL;
    uint32_t bytes=!e ? f.width*f.height*4 : 0;
    if (!e) a->surface=(struct ciuki_present_surface){f.width,f.height,f.width*4,bytes,CIUKI_PRESENT_XRGB8888};
    kmutex_unlock(&lease_lock);
    if (e || !a->address) return e;
    if (a->count<bytes) return -ENOSPC;
    struct capture_operation op={.memory=t->process->memory};
    t->cleanup=capture_cleanup; t->operation=&op;
    e=ua_pin(op.memory,&op.pin,a->address,bytes,true); op.pinned=!e;
    /* fx-gamesquit item 5: on an 8-bit mode one page past the pixels holds
     * the indexed read-back palette. */
    unsigned pages=(bytes+PAGE_SIZE-1)/PAGE_SIZE, lut_page=f.bpp==8;
    if (!e) {
        op.base=pmm_alloc_contig(pages+lut_page);
        if (!op.base) e=-ENOMEM;
        else op.pages=pages+lut_page;
    }
    uint32_t *lut=0;
    kmutex_lock(&lease_lock);
    if (!e) e=capture_valid(t->process,a);
    if (!e) e=fbdev_capture(a->generation,P2V(op.base),bytes);
    if (!e && lut_page && capture_indexed_lut(&f,(uint32_t *)((uint8_t *)P2V(op.base)+pages*PAGE_SIZE)))
        lut=(uint32_t *)((uint8_t *)P2V(op.base)+pages*PAGE_SIZE);
    kmutex_unlock(&lease_lock);
    /* Expand the immutable native snapshot outside both display locks.
     * Backwards traversal lets RGB565 expand in place without a second copy. */
    if (!e) capture_expand(&f,P2V(op.base),f.width*f.height,lut,true);
    /* User copies may fault/yield: all display locks have been released. */
    if (!e) e=ua_write(op.memory,a->address,P2V(op.base),bytes);
    t->cleanup=0; t->operation=0; capture_cleanup(&op);
    return e;
}
/* fx-ota ssh: the panel snapshot for the SSH service lineage (ciuki-screenshot).
 * The same native-byte capture as the desktop's W32_DISPLAY_CAPTURE, without a
 * present lease: it reads what the panel shows (desktop, fullscreen program or
 * DOS session) at that instant. Authorization is the caller's (file_dispatch). */
#define CAPTURE_BUSY_MS 500u
/* fx-gamesquit round 3 (lead decision 3): a full-screen DOS session holds
 * the display (display.c fullscreen_display) while the desktop's fbdev is
 * stopped (fbdev_change_begin: every read-back answered -EIO). In a packed
 * VBE mode the linear transport keeps the session's picture in the
 * display's framebuffer (display_fullscreen_lfb, kernel mapping) and, at
 * 8 bpp, its colours are what the session's DAC loads put on the adapter
 * (dosvm_fullscreen_capture_info): the shot reads those, as the window
 * presenter shows the same session. 1 when no DOS session holds the
 * display; 0 with the source (and, when lut, the 8-bit table); or the
 * refusal: -EOPNOTSUPP for a VGA mode (the adapter's planes: dos_vga_capture
 * below, round 4) or a banked mode (no kernel mapping), -EBUSY during a
 * transition. Round 4: a session holding the DAC ports has its table read
 * from the adapter (dosvm_fullscreen_dac_snapshot). Weak: lease harnesses link
 * neither display.c nor the DOS VM. */
#pragma weak display_dos_fullscreen_active
#pragma weak display_monitor_asleep
#pragma weak display_fullscreen_lfb
extern int dosvm_fullscreen_capture_info(uint16_t *, uint32_t *) __attribute__((weak));
/* fx-gamesquit round 4 (lead decision 2): the full screens whose picture
 * only the adapter holds, read with the session parked for the read
 * (dosvm_fullscreen.c): an 8-bit VBE owner holding the DAC ports
 * (capture_info answers 1: dac_snapshot fills the table) and the VGA modes
 * (13h, Mode X, the planar layouts: dos_vga_capture). */
struct dosvm_vga_snapshot;
extern int dosvm_fullscreen_dac_snapshot(uint32_t *) __attribute__((weak));
extern size_t dosvm_vga_snapshot_bytes(void) __attribute__((weak));
extern int dosvm_fullscreen_vga_snapshot(struct dosvm_vga_snapshot *, unsigned *, unsigned *) __attribute__((weak));
extern int dosvm_vga_snapshot_row(struct dosvm_vga_snapshot *, unsigned, uint32_t *) __attribute__((weak));
static int dos_capture_source(struct display_lfb *lfb, uint16_t *mode, uint32_t *lut)
{
    if (!display_dos_fullscreen_active || !display_dos_fullscreen_active()) return 1;
    if (!dosvm_fullscreen_capture_info || !display_fullscreen_lfb) return -EOPNOTSUPP;
    int e=dosvm_fullscreen_capture_info(mode,lut);
    if (e==1) {
        e=dosvm_fullscreen_dac_snapshot ? dosvm_fullscreen_dac_snapshot(lut) : -EBUSY;
        /* Reclaimed while parking: the table is the model's again. */
        if (e==-EAGAIN) e=dosvm_fullscreen_capture_info(mode,lut);
        if (e==1) e=-EBUSY;
    }
    if (e) return e;
    const struct dos_video_mode *m=dos_video_mode(*mode);
    if (!m) return -EOPNOTSUPP;
    if (display_fullscreen_lfb(lfb)) return -EBUSY;
    unsigned bytes=(lfb->bpp+7u)/8u;
    if (!lfb->mapped) return -EOPNOTSUPP;
    if (lfb->width!=m->width || lfb->height!=m->height || lfb->bpp!=m->bpp ||
        (lfb->bpp!=8 && lfb->bpp!=15 && lfb->bpp!=16 && lfb->bpp!=32) || !lfb->width || !lfb->height ||
        lfb->width>2048 || lfb->height>2048 || lfb->pitch<lfb->width*bytes ||
        (uint64_t)lfb->pitch*lfb->height>lfb->bytes) return -EOPNOTSUPP;
    return 0;
}
/* The session's pixel layout as an fbdev description for capture_expand
 * (display.c fullscreen_rgb_layout admits only these: x1r5g5b5, r5g6b5,
 * x8r8g8b8; 8 bpp reads through the table). */
static struct fb_device dos_capture_format(const struct display_lfb *l)
{
    struct fb_device f={.present=true,.width=l->width,.height=l->height,.pitch=l->pitch,.bpp=l->bpp==15 ? 16 : l->bpp};
    if (l->bpp==15) { f.red_size=f.green_size=f.blue_size=5; f.red_pos=10; f.green_pos=5; }
    else if (l->bpp==16) { f.red_size=f.blue_size=5; f.green_size=6; f.red_pos=11; f.green_pos=5; }
    else if (l->bpp==32) { f.red_size=f.green_size=f.blue_size=8; f.red_pos=16; f.green_pos=8; }
    else { f.red_size=f.green_size=3; f.blue_size=2; f.red_pos=5; f.green_pos=2; }
    return f;
}
static int dos_capture(struct process *p, uint32_t record, struct ciuki_display_capture *q,
                       const struct display_lfb *first, uint16_t mode)
{
    uint32_t width=first->width, height=first->height, bytes=width*height*4;
    q->width=width; q->height=height; q->pitch=width*4; q->format=CIUKI_DISPLAY_CAPTURE_XRGB8888; q->bytes=bytes;
    if (!q->address) return copy_to_user(record,q,sizeof(*q));
    if (q->capacity<bytes) return -ENOSPC;
    struct proc_thread *t=proc_thread_for(g_current);
    if (!t || t->process!=p) return -EPERM;
    struct fb_device f=dos_capture_format(first);
    unsigned native=f.bpp/8;
    unsigned band_rows=65536u/(width*4);
    if (!band_rows) band_rows=1;
    unsigned band_bytes=band_rows*width*4, band_pages=(band_bytes+PAGE_SIZE-1)/PAGE_SIZE;
    bool lut_page=first->bpp==8;
    struct capture_operation op={.memory=p->memory};
    t->cleanup=capture_cleanup; t->operation=&op;
    int e=ua_pin(op.memory,&op.pin,q->address,bytes,true); op.pinned=!e;
    if (!e) {
        op.base=pmm_alloc_contig(band_pages+lut_page);
        if (!op.base) e=-ENOMEM;
        else op.pages=band_pages+lut_page;
    }
    uint32_t *lut=0;
    if (!e && lut_page) {
        lut=(uint32_t *)((uint8_t *)P2V(op.base)+band_pages*PAGE_SIZE);
        struct display_lfb now; uint16_t again=0;
        e=dos_capture_source(&now,&again,lut);
        if (e>0 || (!e && (again!=mode || now.mapped!=first->mapped))) e=-EAGAIN;
    }
    for (unsigned y=0;!e && y<height;y+=band_rows) {
        unsigned rows=y+band_rows<=height ? band_rows : height-y;
        uint8_t *raw=P2V(op.base);
        /* The mapping is valid until the session leaves; any earlier band's
         * user copy or preemption point may have let it go: check again,
         * then copy the rows without a yield. */
        struct display_lfb now; uint16_t again=0;
        e=dos_capture_source(&now,&again,0);
        if (e>0 || (!e && (again!=mode || now.mapped!=first->mapped || now.pitch!=first->pitch ||
            now.width!=width || now.height!=height || now.bpp!=first->bpp))) e=-EAGAIN;
        if (e) break;
        for (unsigned r=0;r<rows;r++) {
            volatile const uint8_t *src=now.mapped+(size_t)(y+r)*now.pitch;
            uint8_t *dst=raw+(size_t)r*width*native;
            unsigned n=width*native, b=0;
            if (!((uintptr_t)src&3u))
                for (;b+4<=n;b+=4) {
                    uint32_t v=*(volatile const uint32_t *)(src+b);
                    dst[b]=(uint8_t)v; dst[b+1]=(uint8_t)(v>>8); dst[b+2]=(uint8_t)(v>>16); dst[b+3]=(uint8_t)(v>>24);
                }
            for (;b<n;b++) dst[b]=src[b];
        }
        capture_expand(&f,raw,width*rows,lut,false);
        kpreempt_point();
        e=ua_write(op.memory,q->address+y*width*4,raw,width*rows*4);
    }
    t->cleanup=0; t->operation=0; capture_cleanup(&op);
    return e ? e : copy_to_user(record,q,sizeof(*q));
}
/* A VGA-mode full screen (dosvm_fullscreen_vga_snapshot): the geometry's
 * pixels (320x200 for mode 13h, 320x240 for Mode X), colours as the DAC
 * shows them. A size query (no address) parks the session too: only the
 * adapter knows a register-programmed raster. */
static int dos_vga_capture(struct process *p, uint32_t record, struct ciuki_display_capture *q)
{
    if (!dosvm_fullscreen_vga_snapshot || !dosvm_vga_snapshot_bytes || !dosvm_vga_snapshot_row) return -EOPNOTSUPP;
    struct proc_thread *t=proc_thread_for(g_current);
    if (!t || t->process!=p) return -EPERM;
    unsigned row_pages=(2048u*4u+PAGE_SIZE-1)/PAGE_SIZE;
    unsigned pages=(unsigned)((dosvm_vga_snapshot_bytes()+PAGE_SIZE-1)/PAGE_SIZE)+row_pages;
    struct capture_operation op={.memory=p->memory};
    t->cleanup=capture_cleanup; t->operation=&op;
    int e=0;
    op.base=pmm_alloc_contig(pages);
    if (!op.base) e=-ENOMEM;
    else op.pages=pages;
    unsigned width=0, height=0;
    struct dosvm_vga_snapshot *s=e ? 0 : (struct dosvm_vga_snapshot *)P2V(op.base);
    uint32_t *row=e ? 0 : (uint32_t *)((uint8_t *)P2V(op.base)+(size_t)(pages-row_pages)*PAGE_SIZE);
    if (!e) e=dosvm_fullscreen_vga_snapshot(s,&width,&height);
    if (!e && (!width || !height || width>2048 || height>2048)) e=-EOPNOTSUPP;
    if (!e) {
        q->width=width; q->height=height; q->pitch=width*4; q->format=CIUKI_DISPLAY_CAPTURE_XRGB8888;
        q->bytes=width*height*4;
        if (q->address && q->capacity<q->bytes) e=-ENOSPC;
    }
    if (!e && q->address) {
        e=ua_pin(op.memory,&op.pin,q->address,q->bytes,true); op.pinned=!e;
        for (unsigned y=0;!e && y<height;y++) {
            e=dosvm_vga_snapshot_row(s,y,row);
            if (!e) e=ua_write(op.memory,q->address+y*width*4,row,width*4);
            if (!(y&15)) kpreempt_point();
        }
    }
    t->cleanup=0; t->operation=0; capture_cleanup(&op);
    return e ? e : copy_to_user(record,q,sizeof(*q));
}
int display_capture_system(struct process *p, uint32_t record)
{
    struct ciuki_display_capture q;
    int e=copy_from_user(&q,record,sizeof(q));
    if (e) return e;
    if (q.version!=CIUKI_DISPLAY_CAPTURE_VERSION || q.size!=sizeof(q) || q.bytes ||
        q.reserved[0] || q.reserved[1] || q.reserved[2]) return -EINVAL;
    {   /* fx-gamesquit round 3: a full-screen DOS session (dos_capture_source). */
        struct display_lfb dos; uint16_t dos_mode=0;
        int source=dos_capture_source(&dos,&dos_mode,0);
        if (source==-EOPNOTSUPP) {   /* fx-gamesquit round 4: not a linear full screen; a VGA mode? */
            int vga=dos_vga_capture(p,record,&q);
            return vga==-EOPNOTSUPP ? source : vga;
        }
        if (source<0) return source;
        if (!source) return dos_capture(p,record,&q,&dos,dos_mode);
    }
    struct fb_device f=*fbdev_get();
    /* fx-areafix item 1: no framebuffer because the monitor sleeps (the
     * firmware DPMS change stays open until the wake, display.c
     * monitor_power_run): its own error, not "no such device". */
    if (!f.present && display_monitor_asleep && display_monitor_asleep()) return -CIUKI_DISPLAY_CAPTURE_ASLEEP;
    if (!f.present || !f.width || !f.height || f.width>2048 || f.height>2048 ||
        !f.red_size || f.red_size>8 || !f.green_size || f.green_size>8 || !f.blue_size || f.blue_size>8 ||
        f.red_pos+f.red_size>f.bpp || f.green_pos+f.green_size>f.bpp || f.blue_pos+f.blue_size>f.bpp ||
        (f.bpp!=8 && f.bpp!=16 && f.bpp!=32)) return -ENODEV;
    uint32_t bytes=f.width*f.height*4;
    q.width=f.width; q.height=f.height; q.pitch=f.width*4; q.format=CIUKI_DISPLAY_CAPTURE_XRGB8888; q.bytes=bytes;
    if (!q.address) return copy_to_user(record,&q,sizeof(q));
    if (q.capacity<bytes) return -ENOSPC;
    struct proc_thread *t=proc_thread_for(g_current);
    if (!t || t->process!=p) return -EPERM;
    /* Bands of rows: the band buffer holds the XRGB8888 output of its rows
     * (4 bytes a pixel, at most 64 KiB; 2048 px = 8 KiB a row) and the native
     * rows are captured into the same buffer first (8, 16 or 32 bits a pixel:
     * never larger than the output), then expanded in place backwards. The
     * user buffer is pinned for the whole copy. */
    unsigned band_rows=65536u/(f.width*4);
    if (!band_rows) band_rows=1;
    unsigned band_bytes=band_rows*f.width*4;
    unsigned band_pages=(band_bytes+PAGE_SIZE-1)/PAGE_SIZE;
    /* fx-gamesquit item 5: an 8-bit scanout may be an INDEX8 lease whose
     * indices mean the colours on the DAC; their table goes in one more page
     * after the band. Taken once, at the start: a SetEntries during the
     * capture shows in the next one (the bands are not one instant either). */
    bool lut_page=f.bpp==8;
    struct capture_operation op={.memory=p->memory};
    t->cleanup=capture_cleanup; t->operation=&op;
    e=ua_pin(op.memory,&op.pin,q.address,bytes,true); op.pinned=!e;
    if (!e) {
        op.base=pmm_alloc_contig(band_pages+lut_page);
        if (!op.base) e=-ENOMEM;
        else op.pages=band_pages+lut_page;
    }
    uint32_t *lut=0;
    if (!e && lut_page) {
        uint32_t *table=(uint32_t *)((uint8_t *)P2V(op.base)+band_pages*PAGE_SIZE);
        kmutex_lock(&lease_lock);
        if (capture_indexed_lut(&f,table)) lut=table;
        kmutex_unlock(&lease_lock);
    }
    /* fx-q3stab (trial d44cde08, shot_err=11 "No more processes"): a band
     * meets the presenter busy (a full-screen game's frame or 3D job in
     * flight) and fbdev answers -EAGAIN; the capture waits for a gap between
     * two frames, at most CAPTURE_BUSY_MS for the whole capture, instead of
     * failing the screenshot. */
    uint64_t busy_since=g_ticks; unsigned busy_waits=0;
    for (unsigned y=0;!e && y<f.height;y+=band_rows) {
        unsigned rows=y+band_rows<=f.height ? band_rows : f.height-y;
        uint8_t *raw=P2V(op.base);
        e=fbdev_capture_rows(f.generation,y,rows,raw,band_bytes);
        while (e==-EAGAIN && g_ticks-busy_since<CAPTURE_BUSY_MS) {
            busy_waits++; task_sleep_ms(1);
            e=fbdev_capture_rows(f.generation,y,rows,raw,band_bytes);
        }
        if (e) break;
        /* Expand the native rows in place, backwards (RGB565 grows). */
        capture_expand(&f,raw,f.width*rows,lut,false);
        kpreempt_point();
        e=ua_write(op.memory,q.address+y*f.width*4,raw,f.width*rows*4);
    }
    t->cleanup=0; t->operation=0; capture_cleanup(&op);
    if (busy_waits) klog("[display] capture presenter_waits=%u ms=%llu result=%d",
        busy_waits,(unsigned long long)(g_ticks-busy_since),e);
    return e ? e : copy_to_user(record,&q,sizeof(q));
}
#pragma weak display_drawable_call
/* Desktop RGB encoding uses the mode's identity colormap. Preserve the
 * application's indexed palette/hardware ramp across composition too. */
static int compose_colormap(unsigned pause)
{
    const struct fb_device *f=fbdev_get();
    bool indexed=f->bpp==8;
    if (!indexed && !gamma_hw) return 0;
    uint8_t dac[1024];
    for (unsigned i=0;i<256;i++) {
        uint32_t v=pause==W32_DISPLAY_BLACK ? 0 : indexed ? (pause ? capture_masked(f,i) : palette[i]) : i*0x010101u;
        dac[i*4]=(uint8_t)(pause ? v : gamma.blue[v&255]>>8);
        dac[i*4+1]=(uint8_t)(pause ? v>>8 : gamma.green[(v>>8)&255]>>8);
        dac[i*4+2]=(uint8_t)(pause ? v>>16 : gamma.red[(v>>16)&255]>>8);
        dac[i*4+3]=0;
    }
    if (!indexed && !pause) memcpy(dac,gamma_dac,sizeof(dac));
    const char *path="none";
    int e=indexed ? (display_present_palette ? display_present_palette(0,256,dac,&path) : -EOPNOTSUPP) :
        (display_present_gamma ? display_present_gamma(dac,&path) : -EOPNOTSUPP);
    if (!e && indexed) {
        unsigned bits=display_present_dac_bits ? display_present_dac_bits() : 6;
        kmutex_lock(&lease_lock);
        for (unsigned i=0;i<256;i++) dac_shown[i]=dac_entry_shown(dac+i*4,bits);
        if (!pause) { dac_dirty_first=256; dac_dirty_end=0; dac_deferred=false; }
        kmutex_unlock(&lease_lock);
    }
    return e>0 ? -EIO : e;
}
/* Keep the mode and tuple, exchange only presentation authority. Refuse an
 * in-flight frame/DAC operation and let the desktop retry; transfer excludes
 * new lease work while the grant layer drains desktop work on resume. */
static int compose(struct process *p, const struct ciuki_w32_display_args *a)
{
    kmutex_lock(&lease_lock);
    int e=0;
    if (p->pid!=supervisor_desktop_pid() || p->pid!=desktop_pid || !grants_display_owner(p)) e=-EPERM;
    else if (!active || a->pid!=holder || a->token!=token || a->generation!=fb_generation) e=-EACCES;
    else if (transfer || frame_running || dac_loading) e=-EBUSY;
    else if (a->first==W32_DISPLAY_BLACK ? blacked :
             !blacked && composing==!!a->first) { kmutex_unlock(&lease_lock); return 0; }
    if (e) { kmutex_unlock(&lease_lock); return e; }
    bool was_composing=composing, was_blacked=blacked;
    transfer=true;
    kmutex_unlock(&lease_lock);
    bool neutral=a->first==W32_DISPLAY_BLACK, suspended_here=false;
    if (neutral && was_composing) {
        e=grants_display_suspend(true);
        if (e) {
            kmutex_lock(&lease_lock);transfer=false;kmutex_unlock(&lease_lock);
            return e;
        }
        suspended_here=true;
    }
    if (a->first) {
        /* fx-hlblack3: the screen keeps its picture across the handover.
         * A resident primary shown by a display-start flip lives in the
         * offscreen rows; row 0 holds whatever was there before the first
         * resident SHOW (black after the lease's mode set: trial upd13g,
         * "present2d method=flip ... row=480", every frame "path=resident
         * ... bytes=0"). flip_stop below shows row 0 again, so the picture
         * went black until the desktop's first frame. One engine copy of the
         * primary to row 0 first, as resident_frame_home does for a RAM
         * FRAME; the transfer flag excludes every other request of the
         * lease. Not under software gamma (row 0 then holds converted
         * pixels, the primary raw ones). A refused copy changes nothing:
         * the desktop's frame follows. */
        const struct fb_device f=*fbdev_get();
        kmutex_lock(&lease_lock);
        if (!neutral && resident_ready && resident[0].id && resident[0].row && resident[0].width==f.width &&
            resident[0].height==f.height && fbdev_resident_command &&
            (f.bpp==8 || gamma_hw || resident_gamma_identity(&gamma))) {
            struct fb_rect r={0,(int32_t)resident[0].row,(int32_t)f.width,(int32_t)f.height};
            int copied=fbdev_resident_command(fb_generation,resident_epoch,CIUKI_PRESENT2D_COPY,&r,0,0,0,NULL,0);
            klog("[display] present_lease=compose-home pid=%u token=%u row=%u result=%d",a->pid,a->token,resident[0].row,copied);
        }
        resident_forget();
        kmutex_unlock(&lease_lock);
        /* A black transition retains this process's screen and input. Only
         * handing the screen to the desktop changes the input authority. */
        if (!neutral && lease_input_disarm) lease_input_disarm("compose");
        if (pointer_track_disarm) pointer_track_disarm();
        fbdev_cursor_hide();
        if (fbdev_lease_cursor_end) fbdev_lease_cursor_end(NULL);
        /* Black the actual DAC too: index zero, or gamma entry zero, need
         * not be black in the application's colormap. */
        if (neutral) e=compose_colormap(W32_DISPLAY_BLACK);
        /* Clear row zero before selecting it; a resident flip may currently
         * scan another row. Never expose a stale row during this handover. */
        if (neutral && !e) e=fbdev_present_black();
        if (!e) flip_stop("compose");
    }
    if (neutral) {
        /* fx-modeseam round 2 (L7): row zero was cleared once above, before
         * flip_stop selected it. (L2): a failed hold keeps the previous
         * state; give it back its colormap and, when the desktop was
         * composing, the desktop grants this call suspended. */
        if (e) {
            (void)compose_colormap(was_composing ? 1u : 0u);
            if (suspended_here) (void)grants_display_suspend(false);
            klog("[display] mode-hold call=black pid=%u token=%u error=%d composing=%u",
                 a->pid,a->token,e,(unsigned)was_composing);
        }
    } else if (a->first) {
        e=compose_colormap(true);
        if (!e) e=grants_display_suspend(false);
    } else {
        e=was_blacked ? 0 : grants_display_suspend(true);
        if (!e) {
            e=compose_colormap(false);
            if (e && !was_blacked) (void)grants_display_suspend(false);
        }
    }
    kmutex_lock(&lease_lock);
    if (e && neutral && !was_composing) {
        /* The old direct frame may be partly cleared: the next is whole. */
        whole_frame=true;
        if (fbdev_lease_cursor_begin) fbdev_lease_cursor_begin(fb_generation,lease_indexed(&layout,fbdev_get()));
    }
    if (!e) {
        composing=a->first==1;
        blacked=neutral;
        /* fx-modeseam round 2 (L4): the desktop ends the hold at
         * W32_DISPLAY_GRACE_MS from its own clock; this deadline is only the
         * watchdog for a desktop that stopped answering. It starts before the
         * desktop's, so a margin keeps the desktop the normal expirer and a
         * same-application request in the gap still finds its tuple. */
        if (neutral) black_deadline=deadline_after_ms(W32_DISPLAY_GRACE_MS+BLACK_WATCHDOG_MARGIN_MS);
        if (!composing && !blacked) {
            first_frame_deadline=deadline_after_ms(10000);
            next_frame=0;
            whole_frame=true; /* the desktop overwrote the old direct frame */
            if (fbdev_lease_cursor_begin) fbdev_lease_cursor_begin(fb_generation,lease_indexed(&layout,fbdev_get()));
        }
    }
    transfer=false;
    kmutex_unlock(&lease_lock);
    if (!e) klog("[display] present_lease=compose pid=%u token=%u desktop=%u now_ms=%llu black=%u",
                  a->pid,a->token,a->first==1,(unsigned long long)g_ticks,(unsigned)neutral);
    return e;
}
uint32_t w32_display_call(struct proc_thread *t, struct ciuki_w32_display_args *a)
{
    struct process *p=t->process;
    kmutex_lock(&lease_lock);
    if (active && !session_leased && a->token==token && a->generation==lease_origin_generation &&
        (p->pid==holder || (p->pid==desktop_pid && a->pid==holder))) a->generation=fb_generation;
    kmutex_unlock(&lease_lock);
    int e=0;
    if (a->action==W32_DISPLAY_GRANT || a->action==W32_DISPLAY_REVOKE) {
        if (p->pid!=supervisor_desktop_pid() || !grants_display_owner(p)) e=-EPERM;
        else if (a->action==W32_DISPLAY_GRANT && !present_client(p,a->pid)) e=-EPERM;
        else if (a->action==W32_DISPLAY_GRANT) e=grant(p,a);
        else {
            uint32_t before=display_present_mode_sets ? display_present_mode_sets() : 0;
            e=a->token ? revoke(a->token,a->generation,a->pid) : -EACCES;
            a->count=display_present_mode_sets ? display_present_mode_sets()-before : 0;
            if (e>0) e=0;
        }
    } else if (a->action==W32_DISPLAY_COMPOSE) e=compose(p,a);
    else if (a->action==W32_DISPLAY_SURFACE) e=resident_call(t,a);
    else if (a->action==W32_DISPLAY_DRAWABLE) {
        /* fx-glwindow: the desktop publishes a client's GPU window region;
         * the client must be its connected peer (as for a lease grant). A
         * destroy needs no live peer: the client may already be gone. */
        if (p->pid!=supervisor_desktop_pid() || !grants_display_owner(p)) e=-EPERM;
        else if (a->first!=CIUKI_DRAWABLE_DESTROY && !present_client(p,a->pid)) e=-EPERM;
        else e=display_drawable_call ? display_drawable_call(p,a) : -ENOSYS;
    } else if (a->action==W32_DISPLAY_CAPTURE) e=capture(t,a);
    else if (a->action==W32_DISPLAY_FRAME) {
        bool retraced=false;
        e=frame(t,a,&retraced);
        if (!e && retraced) { /* fx-wormsflick */
            a->error=0; a->result=W32_DISPLAY_FRAME_RETRACE;
            return 0;
        }
    }
    else if (a->action==W32_DISPLAY_PALETTE || a->action==W32_DISPLAY_GAMMA) {
        /* One page is larger than either LUT; copy user bytes outside the lock. */
        unsigned bytes=a->action==W32_DISPLAY_GAMMA ? sizeof(gamma) : a->count*4;
        if (a->action==W32_DISPLAY_PALETTE && (!a->count || a->first>=256 || a->count>256-a->first)) e=-EINVAL;
        kmutex_lock(&lease_lock);
        if (!e) e=admission(p,a);
        kmutex_unlock(&lease_lock);
        struct frame_operation op={.memory=p->memory};
        t->cleanup=frame_cleanup; t->operation=&op;
        if (!e) {
            e=ua_pin(p->memory,&op.pin,a->address,bytes,false);
            op.pinned=!e;
        }
        if (!e && !(op.page=pmm_alloc())) e=-ENOMEM;
        if (!e) e=copy_from_user(P2V(op.page),a->address,bytes);
        kmutex_lock(&lease_lock);
        if (!e) e=admission(p,a);
        if (!e && frame_running) e=-EBUSY;
        bool indexed=false, loader=false, hardware=false, shown=false;
        uint8_t *dac=op.page ? (uint8_t *)P2V(op.page)+2048 : 0; /* B,G,R,0 x 256 after the user bytes */
        if (!e) {
            /* fx-d3dsav round 2: a hardware request, or any ramp once this
             * lease's ramp is in the colormap, goes to the hardware below. */
            hardware=a->action==W32_DISPLAY_GAMMA && (a->first==W32_DISPLAY_GAMMA_HARDWARE || gamma_hw);
            if (hardware) {}
            else if (a->action==W32_DISPLAY_GAMMA) {
                const struct ciuki_present_gamma *incoming=P2V(op.page);
                if (resident_ready && resident[0].id && !resident[0].row && fbdev_get()->bpp!=8 &&
                    !resident_gamma_identity(incoming)) e=-EOPNOTSUPP;
                else memcpy(&gamma,incoming,sizeof(gamma));
            }
            else cvp_palette_update(palette,a->first,a->count,P2V(op.page));
            indexed=lease_indexed(&layout,fbdev_get());
            if (hardware && indexed) e=-EOPNOTSUPP; /* the DAC holds palette and ramp (fx-ddraw8b) */
        }
        if (!e && !hardware) {
            unsigned first=a->action==W32_DISPLAY_GAMMA ? 0 : a->first, count=a->action==W32_DISPLAY_GAMMA ? 256 : a->count;
            /* fx-gamecursor2: the software pointer's colours are entries of
             * this palette on an indexed lease. */
            if (indexed && a->action==W32_DISPLAY_PALETTE && fbdev_lease_cursor_palette)
                fbdev_lease_cursor_palette(fb_generation,palette);
            /* fx-ddraw8: an indexed scanout shows a palette change through
             * the DAC; its pixels (the indices) do not change. */
            if (!indexed) whole_frame=true; /* every visible pixel may change */
            else {
                /* fx-wormsmatch round 2: the caller learns it needs no frame. */
                if (a->action==W32_DISPLAY_PALETTE) shown=true;
                if (first<dac_dirty_first) dac_dirty_first=first;
                if (first+count>dac_dirty_end) dac_dirty_end=first+count;
                dac_fail_streak=0; /* round 2: new entries, a failed load is retried with them */
                /* fx-wormsflick: while frames flow, the next FRAME loads
                 * these entries at its retrace, just before its copy. */
                if (a->action==W32_DISPLAY_PALETTE && frame_done_ticks && g_ticks-frame_done_ticks<=DAC_FLOW_MS &&
                    dac_retrace_ready()) {
                    if (!dac_deferred) { dac_deferred=true; dac_deferred_at=g_ticks; }
                    record.palette.deferred++;
                } else {
                    loader=!dac_loading;
                    if (loader) dac_loading=true;
                }
            }
        }
        uint32_t lease_token=token;
        if (!e && hardware) {
            frame_running=true; op.running=true; /* exclude pause until the CLUT load completes */
            const struct ciuki_present_gamma *ramp=P2V(op.page);
            for (unsigned i=0;i<256;i++) {
                dac[i*4]=(uint8_t)(ramp->blue[i]>>8); dac[i*4+1]=(uint8_t)(ramp->green[i]>>8);
                dac[i*4+2]=(uint8_t)(ramp->red[i]>>8); dac[i*4+3]=0;
            }
            kmutex_unlock(&lease_lock);
            const char *route="none";
            int loaded=display_present_gamma ? display_present_gamma(dac,&route) : -EOPNOTSUPP;
            kmutex_lock(&lease_lock);
            if (token!=lease_token || !active) e=-EACCES; /* a later grant owns the colormap */
            else if (loaded) e=loaded<0 ? loaded : -EIO;
            else {
                memcpy(gamma_dac,dac,sizeof(gamma_dac));
                if (!gamma_hw) {
                    /* The software ramp of earlier CPU frames gives way to
                     * the colormap; the next frame is whole. */
                    for (unsigned i=0;i<256;i++) gamma.red[i]=gamma.green[i]=gamma.blue[i]=(uint16_t)(i*257);
                    gamma_hw=true; whole_frame=true;
                }
            }
            if (token==lease_token && loaded!=gamma_result) {
                gamma_result=loaded;
                kmutex_unlock(&lease_lock);
                klog("[display] present_lease=gamma token=%u path=%s result=%d",lease_token,route,loaded);
                kmutex_lock(&lease_lock);
            }
        }
        /* fx-ddraw8b: the loader drains the dirty range, one load per pass,
         * each from the current table with the current gamma (dac_drain);
         * fx-wormsflick: at the lease CRTC's retrace when it has a wait. */
        if (loader) {
            struct dac_outcome o;
            dac_drain(lease_token,dac_retrace_ready(),&o);
            if (token==lease_token) record.palette.alone+=o.loads;
        }
        kmutex_unlock(&lease_lock);
        t->cleanup=0; t->operation=0; frame_cleanup(&op);
        if (!e && shown) {
            a->error=0; a->result=W32_DISPLAY_PALETTE_SHOWN;
            return 0;
        }
    } else e=-EINVAL;
    a->error=e<0 ? (uint32_t)-e : 0; a->result=!e;
    return 0;
}
