#include "../pixel_diagnostic.h"
/* Adapted packet layout and ring publication from Haiku r1beta5,
 * a1f00118db8b858feb73f64ac4dc3d038b82bf9b:
 * src/add-ons/accelerants/intel_extreme/{engine.cpp,commands.h},
 * headers/private/graphics/intel_extreme/intel_extreme.h.
 * engine.cpp: Copyright 2006-2007, Haiku, Inc. All Rights Reserved.
 * commands.h: Copyright 2006-2008, Haiku, Inc. All Rights Reserved.
 * Distributed under the terms of the MIT License.
 * Authors: Axel Dörfler, axeld@pinc-software.de
 * Private register-header notice: Copyright 2006-2016, Haiku, Inc.
 * All Rights Reserved. Distributed under the terms of the MIT License.
 * Authors: Axel Dörfler; Alexander von Gluck, kallisti5@unixzen.com
 *
 * Breadcrumb sequence adapted from Linux v6.7
 * drivers/gpu/drm/i915/gt/gen2_engine_cs.c (gen2_emit_flush,
 * gen3_emit_breadcrumb; also selected for gen2 by intel_ring_submission.c).
 * Copyright © 2020 Intel Corporation. SPDX-License-Identifier: MIT
 * Full permissions and origins: docs/licenses/intel2d-NOTICES.txt.
 * Ciuki ownership, validation and bounded lifecycle code: GPL-2.0-only.
 */
#include <ciuki/kernel.h>
#include "intel2d.h"

#define MI_FLUSH 0x02000000u
#define MI_STORE_INDEX 0x10800001u
#define XY_FILL 0x54000004u
#define XY_COPY 0x54c00006u
#define RING_END (INTEL_RING_BYTES - 64u)

static const struct intel_chip chips[]={
    /* fx-i915 round 3, lead decision 7: the 830M and the 865G are admitted
     * (the 2001-2004 baseline has them; Linux v6.1.100 drives both with the
     * same i830_chipset_flush, intel-gtt.c 700-735, and decodes their stolen
     * memory in early-quirks.c, driver.c). Amendment 2's refusal is
     * superseded; the flush completion is still proven at every
     * publication (intel_hic_flush). */
    {0x3577,0x3575,true,0x01ffffc0u,0},
    {0x2562,0x2560,true,0x01ffffc0u,0},
    {0x3582,0x3580,true,0x01ffffc0u,0},
    {0x2572,0x2570,true,0x01ffffc0u,0},
    {0x2582,0x2580,false,INTEL_IDLE,0},
    /* fx-i915 round 5 (gen3 production wiring; owner/lead decision of
     * 2026-11-25: admission follows upstream): the other gen3 chips Linux
     * v6.1.100 drives with the same ring and BLT code (i915_pci.c
     * INTEL_I915G/I915GM/I945G/I945GM_IDS, include/drm/i915_pciids.h 71-83;
     * intel-gtt.c 1289-1300 i915_gtt_driver): E7221, 915GM, 945G, 945GM,
     * 945GME, with their host bridges (PCI_DEVICE_ID_INTEL_*_HB,
     * intel-agp.h). The display owner is the precondition of the i915
     * module's hand-over on these boards. */
    {0x258a,0x2588,false,INTEL_IDLE,0},
    {0x2592,0x2590,false,INTEL_IDLE,0},
    {0x2772,0x2770,false,INTEL_IDLE,0},
    {0x27a2,0x27a0,false,INTEL_IDLE,0},
    {0x27ae,0x27ac,false,INTEL_IDLE,0}
};
const struct intel_chip *intel_chip_lookup(uint16_t device)
{
    for (unsigned i=0;i<ARRAY_SIZE(chips);i++) if (chips[i].device==device) return &chips[i];
    return 0;
}
/* Linux v6.7 intel-gtt.c:698-731. Caller has completed WBINVD first.
 * A pre-existing flush must finish before we issue ours; never clear HIC. */
int intel_hic_flush(const struct intel_io *io, struct intel_wait *b,
                    int (*pause)(void *), void *pause_arg)
{
    for (unsigned phase=0;phase<2;phase++) {
        while (io->read(io->ctx,INTEL_HIC)&(1u<<31)) {
            uint64_t now=io->now(io->ctx);
            if ((int64_t)(now-b->deadline)>=0 || ++b->polls>=INTEL_POLL_LIMIT)
                return -ETIMEDOUT;
            if (!io->valid(io->ctx)) return -EIO;
            if (pause && now-b->slice>=1000) {
                int e=pause(pause_arg);
                if (e) return e;
                b->slice=io->now(io->ctx);
                if (!io->valid(io->ctx)) return -EIO;
                if ((int64_t)(b->slice-b->deadline)>=0) return -ETIMEDOUT;
            }
            io->relax(io->ctx);
        }
        if (!phase) {
            if (!io->valid(io->ctx)) return -EIO;
            if ((int64_t)(io->now(io->ctx)-b->deadline)>=0) return -ETIMEDOUT;
            io->write(io->ctx,INTEL_HIC,io->read(io->ctx,INTEL_HIC)|(1u<<31));
        }
    }
    return 0;
}
static uint32_t rd(struct intel_engine *s, uint32_t reg) { return s->io.read(s->io.ctx,reg); }
static void wr(struct intel_engine *s, uint32_t reg, uint32_t value)
{ s->io.write(s->io.ctx,reg,value); }
static bool valid(struct intel_engine *s)
{
    if (!s->io.valid(s->io.ctx) || rd(s,INTEL_PGTBL)!=s->pgtbl) return false;
    if (s->mapped) for (unsigned i=0;i<INTEL_DMA_PAGES;i++)
        if (s->io.pte(s->io.ctx,s->first+i)!=(s->physical+i*4096u+1u)) return false;
    if (s->resident_pages) for(unsigned i=0;i<s->resident_pages;i++)
        if(s->io.pte(s->io.ctx,s->resident_gtt+i)!=((s->resident_pfn+i)*4096u|1u))return false;
    if (s->touched && (rd(s,INTEL_START)!=s->gpu ||
        rd(s,INTEL_HWS)!=s->physical+INTEL_RING_BYTES ||
        rd(s,INTEL_CTL)!=((INTEL_RING_BYTES-4096u)|1u))) return false;
    return true;
}
bool intel_mode_valid(const struct fb_device *d)
{
    if (!d || !d->present || !d->mapped || !d->width || !d->height ||
        d->width>32767 || d->height>32767 || !d->pitch || d->pitch>32767 ||
        (d->pitch&3) || (d->bpp!=16 && d->bpp!=32) ||
        (uint64_t)d->width*(d->bpp/8)>d->pitch ||
        (uint64_t)d->pitch*d->height>d->size) return false;
    return d->bpp==16 ? d->red_size==5 && d->red_pos==11 &&
        d->green_size==6 && d->green_pos==5 && d->blue_size==5 && !d->blue_pos :
        d->red_size==8 && d->red_pos==16 && d->green_size==8 && d->green_pos==8 &&
        d->blue_size==8 && !d->blue_pos;
}
void intel_engine_quarantine(struct intel_engine *s, const char *why)
{
    if (!s->quarantined) s->reason=why;
    s->quarantined=true; s->active=false;
    /* Quarantine never manufactures a CPU-safety proof. */
}
static int fault(struct intel_engine *s, int error, const char *why)
{ s->cpu_safe=false; intel_engine_quarantine(s,why); return error; }

static struct intel_wait budget(struct intel_engine *s)
{
    uint64_t now=s->io.now(s->io.ctx);
    return (struct intel_wait){now+INTEL_WAIT_US,now,0};
}
static int checkpoint(struct intel_engine *s, struct intel_wait *b)
{
    uint64_t now=s->io.now(s->io.ctx);
    if ((int64_t)(now-b->deadline)>=0 || ++b->polls>=INTEL_POLL_LIMIT)
        return -ETIMEDOUT;
    if (s->pause && now-b->slice>=1000) {
        int e=s->pause(s->pause_arg);
        if (e) return e;
        b->slice=s->io.now(s->io.ctx);
        if (!valid(s)) return -EIO;
        if ((int64_t)(b->slice-b->deadline)>=0) return -ETIMEDOUT;
    }
    s->io.relax(s->io.ctx);
    return 0;
}
static bool chip_idle(struct intel_engine *s)
{
    if (s->chip->gen2) return !(rd(s,INTEL_HIC)&(1u<<31)) &&
        (rd(s,INTEL_INSTDONE)&s->chip->idle_mask)==s->chip->idle_mask;
    return (rd(s,INTEL_MODE)&s->chip->idle_mask)==s->chip->idle_mask;
}
static bool empty_idle(struct intel_engine *s)
{
    uint32_t head=rd(s,INTEL_HEAD), tail=rd(s,INTEL_TAIL);
    return !(head&3u) && !(tail&~0x001ffff8u) &&
        (head&0x001ffffcu)<INTEL_RING_BYTES && tail==s->tail &&
        (head&0x001ffffcu)==tail && chip_idle(s);
}
static int completion(struct intel_engine *s, struct intel_wait *b)
{
    s->waits++;
    for (;;) {
        if (!valid(s)) return fault(s,-EIO,"ownership_changed");
        bool seen=!s->pending || s->io.status(s->io.ctx,
            (volatile uint32_t *)(s->memory+INTEL_RING_BYTES/4+INTEL_SEQ))==s->seq;
        if (seen && empty_idle(s)) {
            s->pending=false; s->cpu_safe=true; return 0;
        }
        int e=checkpoint(s,b);
        if (e) return fault(s,e,"completion_timeout");
    }
}
/* Linux v6.7 gen2_emit_flush: full write flush, twelve store/flush pairs,
 * full write flush. No user-controlled addresses or interrupts. */
static unsigned gen2_flush(uint32_t *p)
{
    unsigned n=0;
    p[n++]=MI_FLUSH;
    for (unsigned i=0;i<12;i++) {
        p[n++]=MI_STORE_INDEX; p[n++]=INTEL_SCRATCH*4u; p[n++]=0;
        p[n++]=MI_FLUSH|4u; /* MI_NO_WRITE_FLUSH */
    }
    p[n++]=MI_FLUSH;
    return n;
}
static int publish(struct intel_engine *s, const void *p, unsigned bytes,
                   struct intel_wait *b)
{
    int e=s->io.publish(s->io.ctx,p,bytes,b);
    if (e) return fault(s,e,e==-ETIMEDOUT ? "chipset_flush_timeout" : "chipset_flush_failed");
    if (!valid(s)) return fault(s,-EIO,"ownership_changed");
    if ((int64_t)(s->io.now(s->io.ctx)-b->deadline)>=0)
        return fault(s,-ETIMEDOUT,"submission_deadline");
    return 0;
}
/* Reserve all words before any tail write; never overwrite the 8-byte gap.
 * The last cacheline stays NOOP, including when the packet wraps. */
static int submit(struct intel_engine *s, const uint32_t *words, unsigned n,
                  struct intel_wait *b)
{
    uint32_t packet[256];
    if (!s->active || s->quarantined) return -EIO;
    unsigned overhead=s->chip->gen2 ? 124u : 74u;
    if (n>ARRAY_SIZE(packet)-overhead || (n&1)) return -EINVAL;
    if (!valid(s)) return fault(s,-EIO,"ownership_changed");
    if ((int64_t)(s->io.now(s->io.ctx)-b->deadline)>=0)
        return fault(s,-ETIMEDOUT,"submission_deadline");
    if (n) memcpy(packet,words,n*4);
    unsigned used=n;
    if (s->chip->gen2) used+=gen2_flush(packet+used);
    packet[used++]=MI_FLUSH;
    uint32_t sequence=s->seq+1u;
    if (!sequence) sequence=1; /* synchronous: no older request can alias */
    for (unsigned i=0;i<24;i++) {
        packet[used++]=MI_STORE_INDEX;
        packet[used++]=(i<16 ? INTEL_SCRATCH : INTEL_SEQ)*4u;
        packet[used++]=sequence;
    }
    packet[used++]=0; /* polling replaces donor's MI_USER_INTERRUPT */
    unsigned bytes=used*4, pad=s->tail+bytes>RING_END ? INTEL_RING_BYTES-s->tail : 0;
    for (;;) {
        uint32_t raw=rd(s,INTEL_HEAD), head=raw&0x001ffffcu;
        if ((raw&3u) || head>=INTEL_RING_BYTES || rd(s,INTEL_TAIL)!=s->tail)
            return fault(s,-EIO,"ring_pointer_invalid");
        unsigned free=(head+INTEL_RING_BYTES-s->tail-8u)%INTEL_RING_BYTES;
        if (free>=pad+bytes) break;
        int e=checkpoint(s,b);
        if (e) return fault(s,e,"ring_space_timeout");
    }
    if (!valid(s)) return fault(s,-EIO,"ownership_changed");
    if (!s->active || s->quarantined) return -EIO;
    if (pad) {
        memset((uint8_t *)s->memory+s->tail,0,pad);
        int e=publish(s,(uint8_t *)s->memory+s->tail,pad,b);
        if (e) return e;
    }
    unsigned tail=pad ? 0 : s->tail;
    memcpy((uint8_t *)s->memory+tail,packet,bytes);
    int e=publish(s,(uint8_t *)s->memory+tail,bytes,b);
    if (e) return e;
    if (!s->active || s->quarantined) return -EIO;
    s->seq=sequence; s->pending=true; s->cpu_safe=false;
    s->tail=tail+bytes;
    wr(s,INTEL_TAIL,s->tail);
    if (rd(s,INTEL_TAIL)!=s->tail) return fault(s,-EIO,"tail_readback_failed");
    return completion(s,b);
}
static int sync_engine(void *ctx)
{
    struct intel_engine *s=ctx;
    const struct accel_ops *delegate = __atomic_load_n(&s->delegate, __ATOMIC_ACQUIRE);
    if (s->handed && delegate) return delegate->sync(delegate->ctx);
    if (!s->active || s->quarantined) return s->cpu_safe ? 0 : -EIO;
    struct intel_wait b=budget(s);
    return submit(s,0,0,&b);
}
int intel_engine_idle(struct intel_engine *s,uint64_t deadline)
{
    if (!s || !s->active || s->quarantined) return -ENODEV;
    struct intel_wait b=budget(s); b.deadline=deadline;
    return completion(s,&b);
}
#define INTEL_HWSTAM 0x2098u
/* fx-i915 round 3, lead decision 2: the window of the Linux v6.1.100 i915
 * port is the part of the aperture Linux's GEM would manage
 * (gt/intel_ggtt.c init_ggtt 549-560: "Let GEM Manage all of the
 * aperture"; xf86-video-intel 2.21.15 sizes its working set from the
 * kernel's answer, src/sna/kgem.c 1261-1286 with DRM_IOCTL_I915_GEM_GET_APERTURE,
 * i915_gem.c 92-112) less what the display owner keeps: the firmware's and
 * the scanout's entries (valid PTEs this owner never adopts) and its own
 * ring, status page and DMA entries from `first` on. It is the longest run of
 * invalid entries below `first`, found after the stop (so nothing of a
 * running 2D owner is taken), reserved while handed and given back at
 * take-back. */
static void free_run(struct intel_engine *s, unsigned *first, unsigned *count)
{
    unsigned best=0,best_first=0,run=0;
    for (unsigned i=0;i<s->first;i++) {
        if (s->io.pte(s->io.ctx,i)&1u) { run=0; continue; }
        if (++run>best) { best=run; best_first=i+1-run; }
    }
    *first=best_first; *count=best;
}
/* HWSTAM: 16 bits on gen2, 32 on gen3 (Linux v6.1.100
 * gt/intel_engine_cs.c intel_engine_set_hwsp_writemask 360-373: the 16-bit
 * write for GRAPHICS_VER 2). */
static uint32_t hwstam(struct intel_engine *s)
{ uint32_t v=rd(s,INTEL_HWSTAM); return s->chip->gen2 ? v&0xffffu : v; }
int intel_engine_handover(struct intel_engine *s, struct intel_handover *out)
{
    /* fx-i915 round 5: gen3 too (the 915/945 2D ring; its window is the
     * free run of the GTTADR table below the owner's entries). */
    if (!s || !out || !s->chip || !s->active || s->quarantined || s->handed) return -EINVAL;
    /* Entries below `first` are never this owner's: the scan needs no stop,
     * and a board without a free run keeps its 2D ring running. */
    if(s->ops.resident_release){int e=s->ops.resident_release(s);if(e)return e;}
    unsigned first,count;
    free_run(s,&first,&count);
    if (!count) return -ENOSPC;
    int e=intel_engine_stop(s); /* idle proof, ring disabled, registers and PTEs restored */
    if (e) return e;
    s->handed=true;
    s->handed_hws=rd(s,INTEL_HWS);
    s->handed_hwstam=hwstam(s);
    s->handed_first=first; s->handed_pages=count;
    *out=(struct intel_handover){.window_first=first,.window_pages=count,
        .hws=s->handed_hws,.hwstam=s->handed_hwstam,.pgtbl=s->pgtbl};
    return 0;
}
static int takeback_proof(struct intel_engine *s)
{
    if (!s->io.valid(s->io.ctx) || rd(s,INTEL_PGTBL)!=s->pgtbl) return -EIO;
    /* The port's destroy put back what it found (i915_port.h): the window
     * is invalid entries again, the owner's own entries are untouched. */
    for (unsigned i=0;i<s->handed_pages;i++)
        if (s->io.pte(s->io.ctx,s->handed_first+i)&1u) return -EBUSY;
    for (unsigned i=0;i<INTEL_DMA_PAGES;i++)
        if (s->io.pte(s->io.ctx,s->first+i)!=s->saved_ptes[i]) return -EBUSY;
    if (rd(s,INTEL_HWS)!=s->handed_hws || hwstam(s)!=s->handed_hwstam ||
        (rd(s,INTEL_CTL)&1u) || rd(s,INTEL_TAIL) || (rd(s,INTEL_HEAD)&0x001ffffcu) || !chip_idle(s)) return -EBUSY;
    return 0;
}
int intel_engine_takeback(struct intel_engine *s, uint64_t deadline)
{
    if (!s || !s->handed) return -EINVAL;
    int e=takeback_proof(s);
    if (e) return e;
    s->handed=false; s->stopped=false;
    e=intel_engine_start(s);
    if (e) { if (!s->mapped) s->handed=true; return e; }
    return intel_engine_selfcheck(s,deadline);
}
/* fx-intelops round 2 addendum: the owner's stop takes the engine back
 * stopped (a mode change ends with intel_engine_stop): the take-back's
 * proofs without the restart and the self-check. */
int intel_engine_release(struct intel_engine *s)
{
    if (!s || !s->handed) return -EINVAL;
    int e=takeback_proof(s);
    if (!e) s->handed=false;
    return e;
}
static bool rect_valid(struct intel_engine *s, const struct fb_rect *r)
{
    return r && r->x>=0 && r->y>=0 && r->width>0 && r->height>0 &&
        (uint64_t)(uint32_t)r->x+(uint32_t)r->width<=s->fb.width &&
        ((uint64_t)(uint32_t)r->y+(uint32_t)r->height<=s->fb.height ||
         (s->resident_end && (uint32_t)r->y>=s->resident_first &&
          (uint64_t)(uint32_t)r->y+(uint32_t)r->height<=s->resident_end));
}
static uint32_t command(struct intel_engine *s, uint32_t opcode)
{ return opcode | (s->fb.bpp==32 ? 0x00300000u : 0); }
static uint32_t control(struct intel_engine *s, unsigned rop, unsigned pitch)
{ return (s->fb.bpp==32 ? 3u : 1u)<<24 | rop<<16 | pitch; }
static int fill(void *ctx, const struct fb_rect *r, uint32_t color)
{
    struct intel_engine *s=ctx;
    const struct accel_ops *delegate = __atomic_load_n(&s->delegate, __ATOMIC_ACQUIRE);
    if (s->handed && delegate) return delegate->fill_rect(delegate->ctx,r,color);
    if (!s->active || s->quarantined) return -EIO;
    if (!rect_valid(s,r)) { s->fallbacks++; return -EOPNOTSUPP; }
    uint32_t p[]={command(s,XY_FILL),control(s,0xf0,s->fb.pitch),
        (uint32_t)r->y<<16 | (uint32_t)r->x,
        (uint32_t)(r->y+r->height)<<16 | (uint32_t)(r->x+r->width),0,color};
    struct intel_wait b=budget(s);
    int e=submit(s,p,ARRAY_SIZE(p),&b);
    if (!e) s->operations++;
    return e;
}
static void copy_packet(struct intel_engine *s, uint32_t p[8], uint32_t dest,
                        unsigned dpitch, uint32_t source, unsigned spitch, unsigned width)
{
    /* Address origins rather than negative pitch/direction control. */
    p[0]=command(s,XY_COPY); p[1]=control(s,0xcc,dpitch);
    p[2]=0; p[3]=1u<<16 | width; p[4]=dest;
    p[5]=0; p[6]=spitch; p[7]=source;
}
static int copy(void *ctx, const struct fb_rect *r, int32_t dx, int32_t dy)
{
    struct intel_engine *s=ctx;
    const struct accel_ops *delegate = __atomic_load_n(&s->delegate, __ATOMIC_ACQUIRE);
    if (s->handed && delegate) return delegate->copy_rect(delegate->ctx,r,dx,dy);
    if (!s->active || s->quarantined) return -EIO;
    struct fb_rect dst={dx,dy,r ? r->width : 0,r ? r->height : 0};
    if (!rect_valid(s,r) || !rect_valid(s,&dst)) { s->fallbacks++; return -EOPNOTSUPP; }
    struct intel_wait b=budget(s);
    unsigned bytes=s->fb.bpp/8;
    unsigned scratch_pitch=((unsigned)r->width*bytes+3u)&~3u;
    /* The row's address origins must meet the donor's dword alignment. */
    if (((unsigned)r->x*bytes | (unsigned)dx*bytes)&3u) {
        s->fallbacks++; return -EOPNOTSUPP;
    }
    for (int row=0;row<r->height;row++) {
        int y=dy>r->y ? r->height-1-row : row;
        uint32_t p[66];
        uint32_t scratch=s->gpu+INTEL_RING_BYTES+4096u;
        copy_packet(s,p,scratch,scratch_pitch,
            (uint32_t)(r->y+y)*s->fb.pitch+(uint32_t)r->x*bytes,s->fb.pitch,(unsigned)r->width);
        unsigned n=8;
        if (s->chip->gen2) n+=gen2_flush(p+n);
        else { p[n++]=MI_FLUSH; p[n++]=0; }
        copy_packet(s,p+n,(uint32_t)(dy+y)*s->fb.pitch+(uint32_t)dx*bytes,
            s->fb.pitch,scratch,scratch_pitch,(unsigned)r->width);
        int e=submit(s,p,n+8,&b);
        /* A submitted overlapping copy requires reconstruction, never replay. */
        if (e) return -EAGAIN;
        if (row+1<r->height) {
            e=checkpoint(s,&b);
            if (e) { fault(s,e,"copy_deadline"); return -EAGAIN; }
        }
    }
    s->operations++; return 0;
}
/* Gen2/3 PIPESTAT bit 1 is the saved-vblank latch; preserve interrupt
 * enables while acknowledging it. DSPABASE latches the new linear GGTT
 * origin at vblank (i9xx_plane.c i9xx_update_plane, i915_reg.h). */
static int wait_vblank(void *ctx)
{
    struct intel_engine *s=ctx;
    if(!s->active || s->quarantined || s->handed || !valid(s))return -EOPNOTSUPP;
    uint32_t reg=0x70024u+s->scanout_pipe*0x1000u,v=rd(s,reg);
    if(v==UINT32_MAX)return -EIO;
    wr(s,reg,(v&0xffff0000u)|2u);
    struct intel_wait b=budget(s);
    for(;;) {
        v=rd(s,reg);if(v==UINT32_MAX)return -EIO;
        if(v&2u) {
            /* i830/i845 ALM026: reads report the last latched address.
             * Do not compare the new origin before its vblank latch. */
            if(s->scanout_pending) {
                if(rd(s,0x70184u)!=s->scanout_row*s->fb.pitch)return -EIO;
                s->scanout_pending=false;
            }
            return 0;
        }
        int e=checkpoint(s,&b);if(e)return e;
        s->io.relax(s->io.ctx);
    }
}
static void panic_home(void *ctx)
{
    struct intel_engine *s=ctx;
    if(!s || !s->touched || !s->io.write)return;
    s->scanout_previous_row=s->scanout_row;
    wr(s,0x70184u,0);s->scanout_row=0;s->scanout_pending=true;
}
static int flip(void *ctx,uint32_t row,bool wait)
{
    struct intel_engine *s=ctx;
    if(!s->active || s->quarantined || s->handed || !valid(s))return -EOPNOTSUPP;
    if(row && (!s->resident_end || row<s->resident_first ||
        (uint64_t)row+s->fb.height>s->resident_end))return -EINVAL;
    uint64_t offset=(uint64_t)row*s->fb.pitch;
    if((offset&4095u) || offset>UINT32_MAX)return -EINVAL;
    int e=sync_engine(s);if(e)return e;
    if(s->scanout_pending){e=wait_vblank(s);if(e)return e;}
    s->scanout_previous_row=s->scanout_row;s->scanout_pending=true;
    wr(s,0x70184u,(uint32_t)offset);s->scanout_row=row;
    return wait?wait_vblank(s):0;
}
static bool cpu_ready(void *ctx)
{
    struct intel_engine *s=ctx;
    const struct accel_ops *delegate = __atomic_load_n(&s->delegate, __ATOMIC_ACQUIRE);
    return s->handed && delegate ? delegate->cpu_ready(delegate->ctx) : s->cpu_safe;
}

int intel_engine_selfcheck(struct intel_engine *s,uint64_t deadline)
{
    if (!s || !s->active || s->quarantined || !intel_mode_valid(&s->fb) || s->fb.width<8)
        return -ENODEV;
    struct intel_wait b=budget(s);
    if ((int64_t)(deadline-b.deadline)<0) b.deadline=deadline;
    if ((int64_t)(s->io.now(s->io.ctx)-b.deadline)>=0) return -ETIMEDOUT;
    int e=completion(s,&b);
    if (e) return e;
    unsigned bytes=s->fb.bpp/8,count=8*bytes;
    uint32_t row=(s->fb.height-1)*s->fb.pitch;
    uint8_t *pixels=s->fb.mapped+row,saved[32],expected[32];
    memcpy(saved,pixels,count);
    uint32_t color=0;
    memcpy(&color,saved,bytes); color^=bytes==2 ? 0x5aa5u : 0x005aa53cu;
    for (unsigned i=0;i<8;i++) for (unsigned j=0;j<bytes;j++)
        expected[i*bytes+j]=(uint8_t)(color>>(8*j));
    uint32_t words[66]={command(s,XY_FILL),control(s,0xf0,s->fb.pitch),
        (s->fb.height-1)<<16,s->fb.height<<16|4u,0,color};
    e=submit(s,words,6,&b);
    if (!e) {
        uint32_t scratch=s->gpu+INTEL_RING_BYTES+4096;
        copy_packet(s,words,scratch,16,row,s->fb.pitch,4);
        unsigned n=8;
        if (s->chip->gen2) n+=gen2_flush(words+n);
        else { words[n++]=MI_FLUSH; words[n++]=0; }
        copy_packet(s,words+n,row+4*bytes,s->fb.pitch,scratch,16,4);
        e=submit(s,words,n+8,&b);
    }
    if (!e && memcmp(pixels,expected,count)) video_pixel_mismatch();
    if (!s->cpu_safe) {
        /* A transport failure may still retire. Never restore CPU bytes into
         * a potentially live writer, even when this was just a diagnostic. */
        struct intel_wait recovery=budget(s);
        int proof=completion(s,&recovery);
        if (proof) return proof;
    }
    memcpy(pixels,saved,count);
    /* Publish CPU restoration before any later engine access. */
    struct intel_wait recovery=budget(s);
    int publication=publish(s,0,0,&recovery);
    if (publication) return publication;
    if (e) intel_engine_quarantine(s,"pixel_probe_failed");
    return e;
}

static unsigned caps(void *ctx)
{
    struct intel_engine *s=ctx;
    const struct accel_ops *delegate = __atomic_load_n(&s->delegate, __ATOMIC_ACQUIRE);
    if (s->handed && delegate) return delegate->capabilities(delegate->ctx)&1u;
    return s->active && !s->quarantined ? 1u : 0;
}
static void set_pause(void *ctx, int (*pause)(void *), void *arg)
{ struct intel_engine *s=ctx; s->pause=pause; s->pause_arg=arg; }
static int stop(void *ctx) { return intel_engine_stop(ctx); }

int intel_reserve(struct intel_engine *s, const struct fb_device *fb, const struct intel_io *io,
                  uint32_t *memory, uint32_t physical, unsigned entries, uint16_t device)
{
    const struct intel_chip *chip=intel_chip_lookup(device);
    if (!chip || chip->refusal) return -ENODEV;
    if (!s || s->quarantined || s->mapped || !intel_mode_valid(fb) || !io ||
        !io->read || !io->write || !io->pte || !io->set_pte || !io->publish ||
        !io->status || !io->now || !io->relax || !io->valid || !memory ||
        !physical || (physical&4095u) || physical>UINT32_MAX-INTEL_DMA_BYTES ||
        entries<INTEL_DMA_PAGES || entries>65536) return -EINVAL;
    memset(s,0,sizeof(*s)); s->chip=chip; s->io=*io; s->fb=*fb; s->memory=memory;
    s->physical=physical; s->entries=entries; s->cpu_safe=true;
    s->first=entries-INTEL_DMA_PAGES; s->gpu=s->first*4096u;
    if (fb->size>s->gpu || !io->valid(io->ctx)) return -ENODEV;
    s->pgtbl=rd(s,INTEL_PGTBL);
    if (!(s->pgtbl&1u)) return -ENODEV;
    for (unsigned i=0;i<entries;i++) {
        uint32_t p=io->pte(io->ctx,i), address=p&~4095u;
        if ((p&1u) && address>=physical && address<physical+INTEL_DMA_BYTES)
            return -EBUSY;
    }
    /* Invalid PTEs only. A repeated valid address is not a scratch identity. */
    for (unsigned i=s->first;i<entries;i++) {
        uint32_t p=io->pte(io->ctx,i);
        if (p&1u) return -ENOSPC;
        s->saved_ptes[i-s->first]=p;
    }
    s->ops=(struct accel_ops){.ctx=s,.sync=sync_engine,.copy_rect=copy,.fill_rect=fill,
        .stop=stop,.capabilities=caps,.cpu_ready=cpu_ready,.set_pause=set_pause,.flip=flip,.wait_vblank=wait_vblank,.panic_home=panic_home};
    return 0;
}
int intel_engine_start(struct intel_engine *s)
{
    if (s && s->handed) return -EBUSY;        /* fx-i915: the i915 port owns the engine */
    if (!s || s->quarantined || s->active || s->mapped || !valid(s)) return -ENODEV;
    for (unsigned i=0;i<4;i++) s->saved_ring[i]=rd(s,INTEL_TAIL+i*4);
    s->saved_hws=rd(s,INTEL_HWS);
    /* No adoption, drain or reset of a foreign engine. */
    if ((s->saved_ring[3]&1u) || !chip_idle(s) ||
        s->saved_ring[1] || s->saved_ring[0]) return -EBUSY;
    for (unsigned i=0;i<INTEL_DMA_PAGES;i++)
        if (s->io.pte(s->io.ctx,s->first+i)!=s->saved_ptes[i]) return -EBUSY;
    memset(s->memory,0,INTEL_DMA_BYTES);
    /* The ring and status page start empty again (also after a stop or the
     * i915 port's take-back): the software TAIL and breadcrumb follow. */
    s->tail=0; s->seq=0; s->pending=false;
    struct intel_wait b=budget(s);
    int e=publish(s,s->memory,INTEL_DMA_BYTES,&b);
    if (e) return e;
    s->mapped=true;
    for (unsigned i=0;i<INTEL_DMA_PAGES;i++)
        s->io.set_pte(s->io.ctx,s->first+i,s->physical+i*4096u+1u);
    /* Linux v6.1 intel-gtt.c:844-880: post GTT stores before the chipset
     * flush, not merely after it. Never enable a partially verified map. */
    if (!valid(s)) return fault(s,-EIO,"gtt_readback_failed");
    e=publish(s,0,0,&b);
    if (e) return e;
    if (!valid(s)) return fault(s,-EIO,"gtt_readback_failed");
    wr(s,INTEL_HWS,s->physical+INTEL_RING_BYTES);
    wr(s,INTEL_TAIL,0); wr(s,INTEL_HEAD,0); wr(s,INTEL_START,s->gpu);
    s->touched=true; s->cpu_safe=false;
    if (rd(s,INTEL_HWS)!=s->physical+INTEL_RING_BYTES || rd(s,INTEL_START)!=s->gpu ||
        rd(s,INTEL_TAIL) || rd(s,INTEL_HEAD) || (rd(s,INTEL_CTL)&1u))
        return fault(s,-EIO,"ring_prepare_failed");
    wr(s,INTEL_CTL,(INTEL_RING_BYTES-4096u)|1u);
    if (!valid(s)) return fault(s,-EIO,"ring_setup_failed");
    s->active=true;
    return submit(s,0,0,&b);
}
int intel_engine_stop(struct intel_engine *s)
{
    if(s && s->ops.resident_release) {int e=s->ops.resident_release(s);if(e)return e;}
    if (!s || !s->mapped) return 0;
    struct intel_wait b=budget(s);
    /* Even a partial GTT setup may be rolled back only while the original
     * disabled engine and its display ownership are still observable. */
    if (!s->touched && (!s->io.valid(s->io.ctx) || rd(s,INTEL_PGTBL)!=s->pgtbl ||
        rd(s,INTEL_CTL)!=s->saved_ring[3] || (rd(s,INTEL_CTL)&1u) ||
        rd(s,INTEL_HEAD)!=s->saved_ring[1] || rd(s,INTEL_TAIL)!=s->saved_ring[0] ||
        !chip_idle(s))) return fault(s,-EIO,"setup_rollback_unsafe");
    if (s->touched) {
        int e;
        if (!s->quarantined) e=submit(s,0,0,&b);
        else e=completion(s,&b);
        if (e) return e; /* Everything stays pinned; no blind disable/reset. */
        wr(s,INTEL_CTL,0);
        if ((rd(s,INTEL_CTL)&1u) || !chip_idle(s))
            return fault(s,-EIO,"ring_disable_failed");
        wr(s,INTEL_HWS,s->saved_hws);
        wr(s,INTEL_START,s->saved_ring[2]);
        wr(s,INTEL_HEAD,s->saved_ring[1]); wr(s,INTEL_TAIL,s->saved_ring[0]);
        wr(s,INTEL_CTL,s->saved_ring[3]);
        for (unsigned i=0;i<4;i++) if (rd(s,INTEL_TAIL+i*4)!=s->saved_ring[i])
            return fault(s,-EIO,"ring_restore_failed");
        if (rd(s,INTEL_HWS)!=s->saved_hws) return fault(s,-EIO,"hws_restore_failed");
        s->touched=false;
    }
    for (unsigned i=0;i<INTEL_DMA_PAGES;i++)
        s->io.set_pte(s->io.ctx,s->first+i,s->saved_ptes[i]);
    for (unsigned i=0;i<INTEL_DMA_PAGES;i++)
        if (s->io.pte(s->io.ctx,s->first+i)!=s->saved_ptes[i]) return fault(s,-EIO,"gtt_restore_failed");
    int e=s->io.publish(s->io.ctx,0,0,&b);
    if (e) return fault(s,e,e==-ETIMEDOUT ? "chipset_flush_timeout" : "chipset_flush_failed");
    if (!s->io.valid(s->io.ctx)) return fault(s,-EIO,"ownership_changed");
    for (unsigned i=0;i<INTEL_DMA_PAGES;i++)
        if (s->io.pte(s->io.ctx,s->first+i)!=s->saved_ptes[i])
            return fault(s,-EIO,"gtt_restore_failed");
    s->mapped=false; s->active=false; s->stopped=true; s->cpu_safe=true;
    s->pause=0; s->pause_arg=0; return 0;
}
