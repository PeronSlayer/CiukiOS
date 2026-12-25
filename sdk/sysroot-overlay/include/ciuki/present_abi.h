/* Delegated-present transport. SPDX-License-Identifier: MIT */
#ifndef CIUKI_PRESENT_ABI_H
#define CIUKI_PRESENT_ABI_H
#include <ciuki/abi.h>
#include <ciuki/present.h>
#define W32_DISPLAY 0x201u
#define W32_DISPLAY_GRANT 1u
#define W32_DISPLAY_REVOKE 2u
#define W32_DISPLAY_FRAME 3u
#define W32_DISPLAY_PALETTE 4u
#define W32_DISPLAY_GAMMA 5u
#define W32_DISPLAY_CAPTURE 6u
/* fx-glwindow: the desktop's GPU-owned window regions (DRI1 drawables).
 * DRAWABLE: desktop only (the supervisor desktop holding the display grant).
 * pid is the connected client that renders the region; generation is the
 * framebuffer generation. first=0 creates (token=0) or updates (token=the
 * handle) the drawable from the ciuki_present_drawable record at address;
 * first=CIUKI_DRAWABLE_DESTROY with the handle and address=0 destroys it.
 * Returns token=handle and count=the drawable's new stamp. X.Org DRI1
 * (xserver 1.7 hw/xfree86/dri/dri.c DRIClipNotify / DRIGetDrawableInfo)
 * publishes the window's clipList and bumps the drawable's stamp the same
 * way; the kernel then blits each GPU swap only to the published boxes. */
#define W32_DISPLAY_DRAWABLE 7u
/* fx-u13glerror: desktop only, authenticated by pid/token/generation.
 * first=1 pauses direct presentation and admits desktop composition in the
 * held mode; first=0 resumes. No mode or tuple change. Busy work is retried.
 * All other payload fields must be zero. Reset/exit still REVOKE normally. */
#define W32_DISPLAY_COMPOSE 8u
/* Desktop only: fence the holder and clear scanout without admitting desktop
 * composition. Used during a same-application mode handover. first=0 resumes. */
#define W32_DISPLAY_BLACK 2u
#define W32_DISPLAY_GRACE_MS 1500u
/* Holder only: address names one ciuki_present2d, count is its size. */
#define W32_DISPLAY_SURFACE 9u
#define CIUKI_DRAWABLE_VERSION 1u
#define CIUKI_DRAWABLE_BOXES 32u
#define CIUKI_DRAWABLE_DESTROY 1u
/* Screen pixels, half-open [x1,x2) x [y1,y2) (drm_clip_rect order). */
struct ciuki_drawable_box {
    int32_t x1;
    int32_t y1;
    int32_t x2;
    int32_t y2;
};
_Static_assert(sizeof(struct ciuki_drawable_box)==16,"drawable box");
/* x/y: the drawable's top-left pixel on the screen (it may lie partly off
 * screen); width/height: its size; count: visible boxes, each inside both
 * the drawable and the screen, pairwise disjoint (0: nothing visible, a
 * minimised, covered or hidden window). stamp is output only (zero in). */
struct ciuki_present_drawable {
    uint32_t version;
    uint32_t size;
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
    uint32_t count;
    uint32_t stamp;
    struct ciuki_drawable_box boxes[CIUKI_DRAWABLE_BOXES];
};
_Static_assert(sizeof(struct ciuki_present_drawable)==544,"drawable record");
/* fx-glwindow: the DRAWABLE record's geometry rule, shared by the kernel
 * (core/display_drawable.c) and the desktop's publisher: boxes inside the
 * drawable and the screen, pairwise disjoint, so the kernel never copies a
 * pixel twice or outside the window. 0 or -EINVAL. */
static inline int ciuki_present_drawable_valid(const struct ciuki_present_drawable *r,
                                               uint32_t screen_w, uint32_t screen_h)
{
    if (r->version!=CIUKI_DRAWABLE_VERSION || r->size!=sizeof(*r) || r->stamp ||
        !r->width || !r->height || r->width>4096 || r->height>4096 ||
        r->x<-4096 || r->x>4096 || r->y<-4096 || r->y>4096 || r->count>CIUKI_DRAWABLE_BOXES) return -EINVAL;
    for (unsigned i=0;i<r->count;i++) {
        const struct ciuki_drawable_box *b=&r->boxes[i];
        if (b->x1>=b->x2 || b->y1>=b->y2 || b->x1<0 || b->y1<0 ||
            (uint32_t)b->x2>screen_w || (uint32_t)b->y2>screen_h ||
            b->x1<r->x || b->y1<r->y || (int64_t)b->x2>(int64_t)r->x+r->width ||
            (int64_t)b->y2>(int64_t)r->y+r->height) return -EINVAL;
        for (unsigned j=0;j<i;j++) {
            const struct ciuki_drawable_box *o=&r->boxes[j];
            if (b->x1<o->x2 && o->x1<b->x2 && b->y1<o->y2 && o->y1<b->y2) return -EINVAL;
        }
    }
    return 0;
}
/* fx-hlplay round 4: GRANT with first=W32_DISPLAY_GRANT_NATIVE16 and a 16-bit
 * source (RGB565 or XRGB1555) leases the mode's own 16-bit layout: the
 * returned surface.format is CIUKI_PRESENT_XRGB1555 on an x1r5g5b5 mode and
 * CIUKI_PRESENT_RGB565 on an r5g6b5 mode, so every 16-bit mode presents
 * without conversion. first=0 keeps the requested format. */
#define W32_DISPLAY_GRANT_NATIVE16 1u
/* fx-d3dsav round 2: GAMMA with first=W32_DISPLAY_GAMMA_HARDWARE asks for the
 * ramp in the display hardware: the native provider that set the lease mode
 * loads it into its colormap (S3 Savage at 32 bpp, as xf86-video-savage's
 * LoadPalette with CMAP_PALETTED_TRUECOLOR does), so frames the GPU scans out
 * directly show it and CPU frames of the lease are no longer corrected in
 * software (no double correction). EOPNOTSUPP (error) when the lease has no
 * such path: no native provider, an indexed or 16-bpp lease, or a provider
 * without the colormap load. first=0 keeps the software correction of CPU
 * frames, unless the lease's ramp is already in hardware. */
#define W32_DISPLAY_GAMMA_HARDWARE 1u
/* fx-wormsmatch round 2: PALETTE returns result=W32_DISPLAY_PALETTE_SHOWN
 * when the lease's scanout is indexed (an INDEX8 surface on an 8-bpp mode):
 * the DAC shows the change and no frame need follow (its pixels, the
 * indices, did not change). result=1: the scanout converts the indices, so
 * the next frame, which is whole, shows it. */
#define W32_DISPLAY_PALETTE_SHOWN 2u
/* fx-wormsflick: FRAME returns result=W32_DISPLAY_FRAME_RETRACE when the
 * kernel held the frame for the vertical retrace of an indexed lease's CRTC
 * and loaded the palette entries sent since the last frame into the DAC in
 * that retrace, just before the copy (both reach the screen in the same
 * refresh). The wait belongs to the frame's own refresh: the caller takes
 * its next 60 Hz slot from the frame's start, as the kernel's pacing does.
 * result=1: shown without a retrace wait. PALETTE on such a lease while its
 * frames flow returns W32_DISPLAY_PALETTE_SHOWN and leaves the entries to
 * the next FRAME (or to the display worker when no frame follows). */
#define W32_DISPLAY_FRAME_RETRACE 2u
/* CAPTURE: desktop only, exact holder pid/token/generation. address=0 queries
 * the visible XRGB8888 layout in surface; otherwise count is destination byte
 * capacity at address. Copies one completed visible frame, including borders.
 * EAGAIN means a frame is in flight or the first frame has not completed.
 * No mode switch, render-loop hook or retained screenshot buffer.
 * GRANT/REVOKE: desktop only; pid is the connected Win32 client. GRANT
 * supplies listed mode and source layout; scale=0 chooses largest <=3.
 * FRAME/PALETTE/GAMMA: holder only, with exact token and framebuffer generation.
 * address: frame bytes / count RGB u32 entries / ciuki_present_gamma.
 * PALETTE updates [first, first+count), 1..256 entries. FRAME with count=0
 * presents the whole surface; otherwise first=y<<16|x and count=height<<16|width
 * name one damaged rectangle in surface pixels (EINVAL outside the surface)
 * and only its native pixels are written. The first frame of a lease and the
 * frame after PALETTE or GAMMA are whole whatever their damage.
 * GRANT returns token/generation/scale and the leased surface (its format
 * may change only with W32_DISPLAY_GRANT_NATIVE16). PALETTE returns result=1
 * or W32_DISPLAY_PALETTE_SHOWN, FRAME result=1 or W32_DISPLAY_FRAME_RETRACE;
 * other operations return result=1.
 * GRANT/REVOKE return count=mode-programming calls (including recovery).
 * Their input count remains zero. error is native positive errno.
 * No framebuffer mapping or display grant. */
struct ciuki_w32_display_args {
    struct ciuki_w32_header header;
    uint32_t action, pid, token, generation, mode, scale, address;
    struct ciuki_present_surface surface;
    uint32_t first, count, result, error;
};
_Static_assert(sizeof(struct ciuki_w32_display_args)==80,"display wire");
/* fx-hlfix: the copied-record rule for W32_DISPLAY, shared by the kernel's
 * w32_record_validate (proc/win32/records.c) and the user-mode presenters'
 * host fixtures, so a presenter can never emit a record the kernel refuses
 * before dispatch. A damaged FRAME (count!=0, first=y<<16|x,
 * count=height<<16|width) is a valid record; its bounds against the leased
 * surface are checked by the FRAME handler (display_present.c frame_damage,
 * EINVAL outside the surface). Before fx-hlfix the validator refused every
 * damaged FRAME although fx-swpresent had implemented it, so USER's GDI
 * presenter (fx-hlvideo) never reached the screen after its first frame.
 * Returns 1 for a well-formed record, 0 otherwise. */
static inline int ciuki_w32_display_record_valid(const struct ciuki_w32_display_args *a)
{
    if (a->result || a->error || a->action<W32_DISPLAY_GRANT || a->action>W32_DISPLAY_SURFACE) return 0;
    if (a->action==W32_DISPLAY_GRANT)
        return !((!a->token != !a->generation) || a->address || a->count ||
                 (a->first && a->first!=W32_DISPLAY_GRANT_NATIVE16));
    if (a->mode || a->scale) return 0;
    const unsigned char *surface=(const unsigned char *)&a->surface;
    for (unsigned i=0;i<sizeof(a->surface);i++) if (surface[i]) return 0;
    if (a->action==W32_DISPLAY_SURFACE)
        return !a->pid && a->token && a->generation && !a->first && a->address && a->count==sizeof(struct ciuki_present2d);
    if (a->action==W32_DISPLAY_COMPOSE)
        return a->pid && a->token && a->generation && a->first<=W32_DISPLAY_BLACK && !a->address && !a->count;
    if (a->action==W32_DISPLAY_DRAWABLE)
        return a->pid && !a->count && (a->first==CIUKI_DRAWABLE_DESTROY ? a->token && !a->address :
            !a->first && a->address && a->generation);
    if (a->action==W32_DISPLAY_CAPTURE) return !(a->first || (!a->address && a->count));
    if (a->action==W32_DISPLAY_FRAME)
        return !a->count ? !a->first : (a->count&0xffffu) && (a->count>>16);
    if (a->action==W32_DISPLAY_GAMMA)
        return !a->count && (!a->first || a->first==W32_DISPLAY_GAMMA_HARDWARE);
    if (a->action!=W32_DISPLAY_PALETTE && (a->first || a->count)) return 0;
    return !(a->action==W32_DISPLAY_REVOKE && a->address);
}
/* Desktop mode-selection helper: exact dimensions/depth, then exact integer
 * multiples, then the smallest enclosing 16/32-bit mode; an enclosing 8-bit
 * mode only when no direct-colour mode fits (fx-ddrawfix: a scaled 320x200x8
 * DirectDraw guest on 640x480x8 lost its desktop connection, while img44's
 * 640x480x16 conversion worked). Returns list index or -ENODEV. It does not
 * switch hardware or confer authority. */
static inline int ciuki_present_choose_mode(const struct ciuki_display_info *info,
                                            const struct ciuki_present_surface *s)
{
    if (!info || !s || !s->width || !s->height || info->mode_count>CIUKI_DISPLAY_MAX_MODES ||
        s->format<1 || s->format>4) return -ENODEV;
    unsigned depth=s->format==CIUKI_PRESENT_INDEX8 ? 8 :
        s->format==CIUKI_PRESENT_XRGB8888 ? 32 : 16;
    int best=-1; unsigned rank=4, area=0;
    for (unsigned i=0;i<info->mode_count;++i) {
        const struct ciuki_display_mode *m=&info->modes[i];
        if (!m->linear || (m->bpp!=8 && m->bpp!=16 && m->bpp!=32) || m->width<s->width ||
            m->height<s->height || m->pitch<(uint32_t)m->width*(m->bpp/8)) continue;
        unsigned r=2, a=(unsigned)m->width*m->height;
        if (m->width==s->width && m->height==s->height && m->bpp==depth) r=0;
        else if (m->width%s->width==0 && m->height%s->height==0 &&
            m->width/s->width==m->height/s->height && m->width/s->width<=3) r=1;
        if (r && m->bpp==8) r=3;
        if (best<0 || r<rank || (r==rank && a<area)) {best=(int)i;rank=r;area=a;}
    }
    return best<0 ? -ENODEV : best;
}
#endif
