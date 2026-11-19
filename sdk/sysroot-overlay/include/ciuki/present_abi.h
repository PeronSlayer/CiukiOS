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
/* fx-hlplay round 4: GRANT with first=W32_DISPLAY_GRANT_NATIVE16 and a 16-bit
 * source (RGB565 or XRGB1555) leases the mode's own 16-bit layout: the
 * returned surface.format is CIUKI_PRESENT_XRGB1555 on an x1r5g5b5 mode and
 * CIUKI_PRESENT_RGB565 on an r5g6b5 mode, so every 16-bit mode presents
 * without conversion. first=0 keeps the requested format. */
#define W32_DISPLAY_GRANT_NATIVE16 1u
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
 * may change only with W32_DISPLAY_GRANT_NATIVE16). Other operations return
 * result=1.
 * error is native positive errno. No framebuffer mapping or display grant. */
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
    if (a->result || a->error || a->action<W32_DISPLAY_GRANT || a->action>W32_DISPLAY_CAPTURE) return 0;
    if (a->action==W32_DISPLAY_GRANT)
        return !(a->token || a->generation || a->address || a->count ||
                 (a->first && a->first!=W32_DISPLAY_GRANT_NATIVE16));
    if (a->mode || a->scale) return 0;
    const unsigned char *surface=(const unsigned char *)&a->surface;
    for (unsigned i=0;i<sizeof(a->surface);i++) if (surface[i]) return 0;
    if (a->action==W32_DISPLAY_CAPTURE) return !(a->first || (!a->address && a->count));
    if (a->action==W32_DISPLAY_FRAME)
        return !a->count ? !a->first : (a->count&0xffffu) && (a->count>>16);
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
