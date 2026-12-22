/* Independent implementation from pinned sources cited in the F7 contract.
 * No upstream code is vendored. See the pinned-source amendment for registers.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/mm.h>
#include <ciuki/display_driver.h>
#include "savage3d.h"
#include "savage_family.h"
#include "mesa_drm.h"
#include "texture_stage.h"
#include "../drm/drm.h"
uint32_t savage3d_fixed_ieee(uint32_t value, unsigned fractional)
{
    if (!value || fractional>31) return 0;
    unsigned bit=31; while (!(value&(1u<<bit))) bit--;
    uint32_t mantissa;
    if (bit<=23) mantissa=value<<(23-bit);
    else {
        unsigned shift=bit-23;
        mantissa=value>>shift;
        uint32_t rem=value&((1u<<shift)-1), half=1u<<(shift-1);
        if (rem>half || (rem==half && (mantissa&1))) mantissa++;
        if (mantissa==0x1000000u) { mantissa>>=1; bit++; }
    }
    return ((bit+127-fractional)<<23)|(mantissa&0x7fffffu);
}
int savage3d_triangle_packet(const struct render3d_vertex v[3], uint32_t words[22])
{
    if (!v || !words) return -EINVAL;
    for (unsigned i=0;i<3;i++) {
        if (v[i].x<0 || v[i].y<0 || v[i].x>(1024<<16) || v[i].y>(1024<<16) || v[i].z>65535 ||
            v[i].rhw<256 || v[i].rhw>16777216 || v[i].u<0 || v[i].u>65536 || v[i].v<0 || v[i].v>65536) return -EINVAL;
    }
    /* Linux savage_drv.h DRAW_PRIM/TRILIST, NO_CS|NO_UV1. Mesa
     * savageChooseVertexFormat_s4: X,Y,Z,W, diffuse, U0,V0, no vertex DMA. */
    words[0]=0x800300c8u;
    for (unsigned i=0;i<3;i++) {
        uint32_t *p=words+1+i*7;
        p[0]=savage3d_fixed_ieee((uint32_t)v[i].x,16);
        p[1]=savage3d_fixed_ieee((uint32_t)v[i].y,16);
        /* Canonical Z fixture, not an invented Savage viewport conversion. */
        p[2]=savage3d_fixed_ieee(v[i].z,16);
        p[3]=savage3d_fixed_ieee(v[i].rhw,16);
        p[4]=v[i].color;
        p[5]=savage3d_fixed_ieee((uint32_t)v[i].u,16);
        p[6]=savage3d_fixed_ieee((uint32_t)v[i].v,16);
    }
    return 0;
}
/* Owner decision 2026-11-10: off by default (diagnostic only). */
bool savage3d_precision_gate;
static uint32_t texture_pool_bytes(void *owner);
/* fx-q3-savage: Mesa 7.11.2 savage_xmesa.c 424-434 advertises
 * driCalculateMaxTextureLevels(heaps, ..., 4 bytes per texel, log2 11
 * (2048x2048), no 3D/cube/rect, 12 mipmaps at once, GL_FALSE, 0), and
 * Mesa 7.7 dri/common/texmem.c fill_in_maximums/get_max_size picks the
 * largest power of two whose whole mip chain (texels_this_map_size:
 * 4/3 of level 0, 4 bytes per texel, rounded to the heap granularity)
 * fits once per texture unit (MaxTextureUnits 2 on Savage4 and later) in
 * the card heap. CiukiOS's tiled layout and wire stop at 1024 (R3D_MIPS),
 * and the f7-11 qualified 256 stays the floor: texture_reserve pins both
 * bound textures and evicts the others, as before. */
uint32_t savage3d_texture_limit(uint32_t pool)
{
    for (unsigned log2=SAVAGE3D_TEXTURE_LOG2_MAX;log2>8;log2--) {
        uint64_t texels=((((uint64_t)1<<(2*log2))*4+2)/3);
        uint64_t bytes=(texels*4+4095)&~(uint64_t)4095;
        if ((uint64_t)pool/bytes>=2) return 1u<<log2;
    }
    return 256;
}
static unsigned texture_bpp(const struct render3d_resource *r)
{ return r->format==R3D_RGB565 || r->format==R3D_ARGB4444 ? 2 : 4; }
static uint32_t mip_size(unsigned w,unsigned h,unsigned bpp)
{
    if (w<=4 && h<=4) return 0;
    return (w<8 ? 8 : w)*(h<8 ? 8 : h)*bpp;
}
uint32_t savage3d_texture_bytes(const struct render3d_resource *r)
{
    if (render3d_texture_shape(r)) return 0;
    unsigned w=r->width,h=r->height,bpp=texture_bpp(r),total=0;
    for (unsigned i=0;i<r->levels;i++) {
        unsigned n=mip_size(w,h,bpp); total+=n;
        if (!n && i+1==r->levels) total+=64*bpp;
        w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
    }
    return (total+4095)&~4095u;
}
int savage3d_mip_offset(const struct render3d_resource *r,unsigned level,unsigned x,unsigned y,uint32_t *out)
{
    if (!out || render3d_texture_shape(r) || level>=r->levels) return -EINVAL;
    unsigned w=r->width,h=r->height,bpp=texture_bpp(r),at=0;
    for (unsigned i=0;i<level;i++) {
        at+=mip_size(w,h,bpp); w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
    }
    if (x>=w || y>=h) return -EINVAL;
    if (w<=4 && h<=4) {
        unsigned size=w>h ? w : h;
        *out=at+(size==1 ? 36 : size==2 ? 4 : 0)*bpp+(y*8+x)*bpp;
    } else {
        unsigned pw=w<8 ? 8 : w,ph=h<8 ? 8 : h,tw=bpp==2 ? 64 : 32;
        if (tw>pw) tw=pw;
        unsigned th=ph<16 ? ph : 16;
        *out=at+(y/th*(pw/tw)+x/tw)*tw*th*bpp+
            ((y%th/8)*(tw/8)+x%tw/8)*64*bpp+((y%8)*8+x%8)*bpp;
    }
    return *out<savage3d_texture_bytes(r) ? 0 : -EINVAL;
}
int savage3d_texture_offset(uint32_t w,uint32_t h,uint32_t x,uint32_t y,uint32_t *out)
{
    struct render3d_resource r={.kind=R3D_TEXTURE,.width=w,.height=h,.pitch=w*4,.bytes=w*h*4,.levels=1};
    return savage3d_mip_offset(&r,0,x,y,out);
}
int savage3d_pack_texture(void *dest,size_t bytes,const uint32_t *src,uint32_t w,uint32_t h)
{
    uint32_t offset;
    if (!dest || !src || w<32 || h<16 || savage3d_texture_offset(w,h,0,0,&offset) || bytes!=(uint64_t)w*h*4) return -EINVAL;
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
        (void)savage3d_texture_offset(w,h,x,y,&offset);
        memcpy((uint8_t *)dest+offset,src+y*w+x,4);
    }
    return 0;
}
static bool overlaps(struct render3d_extent a, struct render3d_extent b)
{ return (uint64_t)a.first+a.bytes>b.first && (uint64_t)b.first+b.bytes>a.first; }
int savage3d_plan_vram(uint32_t vram, const struct render3d_extent *reserved, unsigned count,
                      uint32_t w, uint32_t h, struct savage3d_plan *out)
{
    if (!out || !reserved || !count || count>32 || vram<4096 || vram>16u*1024*1024 ||
        !w || !h || w>1024 || h>1024) return -EINVAL;
    struct render3d_extent allocations[36];
    for (unsigned i=0;i<count;i++) {
        if (!reserved[i].bytes || reserved[i].first>vram || reserved[i].bytes>vram-reserved[i].first) return -EINVAL;
        allocations[i]=reserved[i];
        for (unsigned j=0;j<i;j++) if (overlaps(allocations[i],allocations[j])) return -EINVAL;
    }
    struct savage3d_plan plan={0};
    plan.color_pitch=((w+31)&~31u)*4; plan.depth_pitch=((w+63)&~63u)*2;
    uint32_t height=(h+15)&~15u;
    struct render3d_extent *a[4]={&plan.color[0],&plan.color[1],&plan.depth,&plan.texture};
    const uint32_t sizes[4]={plan.color_pitch*height,plan.color_pitch*height,plan.depth_pitch*height,4u*1024*1024};
    for (unsigned n=0;n<4;n++) {
        uint32_t size=(sizes[n]+4095)&~4095u;
        if (size>vram) return -ENOMEM;
        bool found=false;
        for (uint32_t at=0;at<=vram-size;at+=4096) {
            struct render3d_extent candidate={at,size}; bool hit=false;
            for (unsigned i=0;i<count+n;i++) if (overlaps(candidate,allocations[i])) { hit=true; break; }
            if (!hit) { *a[n]=candidate; allocations[count+n]=candidate; found=true; break; }
        }
        if (!found) return -ENOMEM;
    }
    uint32_t run=0;
    for (uint32_t at=0;at+4096<=vram;at+=4096) {
        bool used=false; struct render3d_extent page={at,4096};
        for (unsigned i=0;i<count+4;i++) if (overlaps(page,allocations[i])) { used=true; break; }
        if (used) run=0;
        else { run+=4096; plan.free_bytes+=4096; if (run>plan.largest_bytes) plan.largest_bytes=run; }
    }
    *out=plan; return 0;
}

/* fx-t31: the 24-bit word the SuperSavage stores keeps this many significant
 * bits of the float it was sent (T23 img31c: 3EFFFFFF -> 7FFF80; RE046-B
 * p. 202 documents no conversion width). One place for the gate, the
 * polygon-offset unit (query_caps) and the host fixtures. */
uint32_t savage3d_d24_truncate(uint32_t word)
{
    if (word<(1u<<SAVAGE3D_D24_SIGNIFICANT_BITS)) return word;
    unsigned top=31-(unsigned)__builtin_clz(word);
    uint32_t mask=(1u<<(top+1-SAVAGE3D_D24_SIGNIFICANT_BITS))-1;
    return word&~mask;
}
/* Correctly rounded positive rational <= 1, no floating point. The largest
 * remainder is <2^24; the 24-bit mantissa never needs a wide division. */
static uint32_t normalized_depth_ieee(uint32_t numerator,uint32_t maximum)
{
    if (!numerator) return 0;
    uint32_t n=numerator, exponent=127;
    while (n<maximum) { n*=2; exponent--; }
    uint32_t mantissa=1, remainder=n-maximum;
    for (unsigned i=0;i<23;i++) {
        remainder*=2; mantissa<<=1;
        if (remainder>=maximum) { remainder-=maximum; mantissa++; }
    }
    if (remainder*2>maximum || (remainder*2==maximum && (mantissa&1))) mantissa++;
    if (mantissa==0x1000000) { exponent++; mantissa>>=1; }
    return (exponent<<23)|(mantissa&0x7fffff);
}
int savage3d_hw_triangle_packet(const struct render3d_vertex v[3], uint32_t words[22])
{
    int e=savage3d_triangle_packet(v,words);
    if (!e) for (unsigned i=0;i<3;i++) {
        /* Mesa savagecontext.h/savageCalcViewport: hardware sample bias. */
        int32_t x=v[i].x-32768,y=v[i].y-24576;
        words[1+i*7]=savage3d_fixed_ieee((uint32_t)(x<0 ? -x : x),16)|(x<0 ? 0x80000000u : 0);
        words[2+i*7]=savage3d_fixed_ieee((uint32_t)(y<0 ? -y : y),16)|(y<0 ? 0x80000000u : 0);
        words[3+i*7]=normalized_depth_ieee(65535-v[i].z,65535);
    }
    return e;
}

int savage3d_mode_heap(const struct savage2d *s, const struct fb_device *fb,
                      uint32_t vram, struct render3d_extent *heap, uint32_t *required)
{
    if (!s || !fb || !heap || !required || !fb->width || !fb->height ||
        fb->width>1024 || fb->height>1024 || (fb->bpp!=32 && fb->bpp!=16) || fb->pitch<fb->width*(fb->bpp/8) ||
        s->chip!=SAVAGE_SUPER || s->rows<s->height || s->rows>2048 ||
        vram<4096 || vram>16u*1024*1024 || !s->cursor_offset || s->cursor_offset>vram-4096u)
        return -EOPNOTSUPP;
    uint64_t first=(uint64_t)s->rows*fb->pitch;
    if (first<fb->size) first=fb->size;
    first=(first+4095)&~4095ull;
    uint32_t end=s->cursor_offset&~4095u;
    if (first>=end) return -ENOMEM;
    uint32_t height=(fb->height+15)&~15u;
    uint32_t cp=((fb->width+31)&~31u)*4, dp=((fb->width+63)&~63u)*2;
    *required=2*((cp*height+4095)&~4095u)+((dp*height+4095)&~4095u)+
        SAVAGE3D_TEXTURE_MIN+4*8192u+24576u; /* guards + linear probe scratch */
    *heap=(struct render3d_extent){(uint32_t)first,end-(uint32_t)first};
    return heap->bytes<*required ? -ENOMEM : 0;
}

/* fx-savagefam: X.Org SavageCheckAvailableRamFor3D (savage_driver.c
 * 3122-3152) asks for the cursor, the COB and three tiled buffers of the
 * screen; CiukiOS keeps its scanout and puts private front, back and depth
 * planes (cpp = zpp, savage_dri.c 1102-1103), each page-rounded with a guard
 * page on both sides (savage3d_owner.c mesa_open), and Mesa's minimum
 * texture pool in the off-screen heap between the scanout rows and the
 * cursor. The plane offsets must fit the register fields the chip has: the
 * Savage3D series' tiled-surface offset is 24 bits (SAVAGEDRISetupTiledSurfaceRegs),
 * DestCtrl/ZBufOffset carry 14 bits of 2 KiB (32 MiB). */
int savage3d_family_heap(const struct savage2d *s, const struct fb_device *fb,
                         uint32_t vram, struct render3d_extent *heap, uint32_t *required)
{
    if (!s || !fb || !heap || !required) return -EOPNOTSUPP;
    uint32_t limit=savage_family_s3d(s->chip) ? 16u*1024*1024 : 32u*1024*1024;
    if (!savage_family_dri(s->chip) || s->chip==SAVAGE_SUPER || !fb->width || !fb->height ||
        fb->width>2048 || fb->height>2048 || (fb->bpp!=32 && fb->bpp!=16) || fb->pitch<fb->width*(fb->bpp/8) ||
        s->rows<s->height || s->rows>2048 || vram<4096 || vram>limit ||
        !s->cursor_offset || s->cursor_offset>vram-4096u)
        return -EOPNOTSUPP;
    uint64_t first=(uint64_t)s->rows*fb->pitch;
    if (first<fb->size) first=fb->size;
    first=(first+4095)&~4095ull;
    uint32_t end=s->cursor_offset&~4095u;
    if (first>=end) return -ENOMEM;
    unsigned cpp=fb->bpp/8u;
    uint32_t plane=((((fb->width*cpp+127u)&~127u)*((fb->height+15u)&~15u))+4095u)&~4095u;
    *required=3u*(plane+8192u)+4096u+SAVAGE3D_TEXTURE_MIN+4096u;
    *heap=(struct render3d_extent){(uint32_t)first,end-(uint32_t)first};
    return heap->bytes<*required ? -ENOMEM : 0;
}

/* BCI selectors and MMIO addresses: Mesa 7.7 savage_3d_reg.h, RE046-B §10.
 * The latter starts local control at MM48584; selectors are NOT MMIO/4.
 * No palette/fog-table, stream, PLL, GBD, DMA or COB programming.
 *
 * fx-savage3d: the 3D state block is written through the BCI only, never
 * read back. On the T23 SuperSavage IX/C (5333:8C2E rev 5) MM48584 read
 * FFFFFFFFh on images 712f000a and 93d20d3f while MM48C60/64/18 read
 * normally. No reference reads it: Linux savage_state.c keeps a software
 * copy (SAVE_STATE), Mesa re-emits the complete state after a lost context
 * (savage_xmesa.c, "we don't care about 2d contexts"), and S3's own
 * SuperSavage display driver and ICD contain no MMIO access to MM485xx at
 * all. RE046-B MM48C24 turns an idle engine's clock off under automatic
 * clock management, which S3's driver enables. state() emits all 17
 * registers before every triangle, and the 2D engine never uses them, so
 * the job saves and restores only the registers the 2D owner shares. */
static const uint8_t selectors[]={0x1e,0x20,0x21,0x22,0x23,0x24,0x25,0x27,
                                 0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,0x38};
#define SWEEP_DP_OFF 1u
#define SWEEP_RGB_MASK 2u
#define SWEEP_Z_ONLY 4u
#define SWEEP_LINEAR_COPY 8u
#define SWEEP_DEST_BIT7 16u
#define SWEEP_DITHER 32u
static bool sweeping(const struct savage3d_device *d)
{ return d->probing && d->diagnosing && d->sweep_active && d->sweep_active<=SAVAGE3D_SWEEP_CASES; }
/* fx-savage3d2: no MM850C. RE046-B (Savage4, printed p. 134) lists bit 15
 * as reserved; X.Org 2.3.9 sets it (MS-1 tile mode) only for Savage4/
 * Twister/ProSavage and Savage3D (savage_accel.c SavageSetGBD_Twister and
 * _3D), never in SavageSetGBD_PM, its S3_SUPERSAVAGE path, and says of its
 * DRI write "I don't think this does anything on 3D/MX/IX" (savage_dri.c
 * line 1030). S3's SuperSavage driver (s3ssav.dll 6.13.10.1290/1270) has no
 * MM850C access at all. On the T23 (e53ffd38) MM850C read 0 although CR66_0
 * and CR58_4, which a Savage4 mirrors there, were set, and the verified
 * write of bit 15 failed: the -5 of phase 2. The tiled aperture is set by
 * MM48C40 alone, with the SuperSavage offset shift of 6 (X.Org). */
static uint32_t mmio_read(struct savage3d_device *d,uint32_t reg)
{ return d->engine->io.read32(d->engine->io.ctx,reg); }
static uint64_t now_us(struct savage3d_device *d)
{ return d->engine->io.now_us(d->engine->io.ctx); }
static bool runtime_job(const struct savage3d_device *d);
/* fx-savprobe (trial machine, package upd13d, boots 116 and 117: every
 * qualification ended -110 with the engine idle, FIFO empty, the event
 * counter advanced and the drawn and copied pixels right; upd13c boot 113
 * failed the same way at boot and passed only its second run). A CPU
 * window of at most 128 aperture or guard reads on a proven-idle engine
 * was refused when its wall time reached 1 ms. Those reads had completed:
 * the time belongs to interrupt, SMI or bus work beside them, not to the
 * device (AGENTS.md driver rule 1). Upstream has no clock on CPU access:
 * EXA waits for the engine (xf86-video-savage 2.3.9 savage_exa.c
 * SavageEXASync -> WaitIdleEmpty) and then reads; the Linux DRM bounds
 * only waits for the device itself (v6.1 savage_bci.c
 * SAVAGE_DEFAULT_USEC_TIMEOUT 1 s, SAVAGE_EVENT_USEC_TIMEOUT 5 s). A late
 * completed window is therefore counted (the probe record names it) and
 * the work goes on from the next window; the caller's checkpoint, taken
 * between windows with every borrowed register restored, yields and keeps
 * the phase and total budgets. Only a single window that used a whole
 * hardware phase allowance (SAVAGE3D_PROBE_PHASE_US) is a bus that does
 * not answer. Every value check (guards, tile register, restore) stays. */
static int cpu_window(struct savage3d_device *d,uint64_t start)
{
    uint64_t us=now_us(d)-start;
    if (us<1000) return 0;
    d->late_windows++;
    if (us>d->late_window_us) d->late_window_us=us;
    if (us<SAVAGE3D_PROBE_PHASE_US) return 0;
    /* fx-savprobe3: the window measures the CPU time between two of the
     * probe's own steps; a refusal here is the probe task not running
     * (trial upd13h boot 128: 749 ms at boot), which the owner classifies
     * as an overrun of the phase budget, never as a device timeout. */
    d->window_refused=true;
    return -ETIMEDOUT;
}
/* The engine window of a job before its next command: 20 ms for a runtime
 * job, which holds the presenter. A qualification packet has completed
 * with its event observed before the next one is sent (packet() restarts
 * the window then), so its window holds only the CPU time between two
 * commands: the hardware phase allowance, as the 3D waits themselves
 * (owner.c RENDER3D_WAIT_US). Boot 116 at the game's start: phase=3,
 * packets=4, engine idle, engine_us=25104, -110 from this gate. */
static bool slice_expired(struct savage3d_device *d)
{ return now_us(d)-d->slice_started>=(runtime_job(d) ? 20000u : SAVAGE3D_PROBE_PHASE_US); }
/* fx-savage3d2 trial evidence: the first qualification job, step by step.
 * Status/event are the 2D owner's own last reads (MM48C60/MM48C64), so the
 * trace adds no MMIO access; nothing is logged under the presenter. */
static bool tracing(const struct savage3d_device *d)
{ return d->probing && d->evidence.valid && !d->evidence.job_done; }
static void trace(struct savage3d_device *d,const char *name,uint32_t reg,uint32_t value,
                  uint32_t before,uint64_t started,int error)
{
    if (!tracing(d) || d->evidence.step_count>=SAVAGE3D_STEPS) return;
    uint64_t us=now_us(d)-started;
    d->evidence.steps[d->evidence.step_count++]=(struct savage3d_step){name,reg,value,before,
        d->engine->status,d->engine->event_status,us>UINT32_MAX ? UINT32_MAX : (uint32_t)us,error};
}
static int packet(struct savage3d_device *d,const uint32_t *words,unsigned n)
{
    /* fx-glperf2: a native ring job records its words through the same
     * encoders; nothing reaches the engine (and nothing is dirty) until
     * native_queue posts the whole job. */
    if (d->recording) {
        if (n>ARRAY_SIZE(d->commands)-d->record_count) return -EINVAL;
        memcpy(d->commands+d->record_count,words,n*sizeof(*words));
        d->record_count+=n;
        return 0;
    }
    if (slice_expired(d)) return -ETIMEDOUT;
    d->dirty|=SAVAGE3D_DIRTY_BCI; /* write mask and PBD/SBD may change */
    int e=savage2d_render3d_packet(d->engine,words,n);
    if (!e) d->packets++;
    /* fx-savprobe: a completed packet is the engine's proof of progress. */
    if (!e && !runtime_job(d)) d->slice_started=now_us(d);
    return e;
}
static int setreg(struct savage3d_device *d,unsigned selector,uint32_t value)
{
    uint32_t words[2]={0x96010000u|selector,value};
    return packet(d,words,2);
}
static int checked_mmio(struct savage3d_device *d,uint32_t reg,uint32_t value)
{
    d->engine->io.write32(d->engine->io.ctx,reg,value);
    d->engine->io.drain(d->engine->io.ctx);
    uint32_t read=mmio_read(d,reg);
    if (read==value) return 0;
    if (!d->refusal) { d->expected=value; d->actual=read; }
    return -EIO;
}
/* MM48C40 is the only MMIO register a job borrows besides MM48C24. */
static int tile_restore(struct savage3d_device *d,uint32_t value)
{
    int e=checked_mmio(d,0x48c40,value);
    if (!e) d->dirty&=~SAVAGE3D_DIRTY_TILE;
    return e;
}
static uint32_t bitmap_read(struct savage3d_device *d,uint32_t reg)
{
    struct savage_io *io=&d->engine->io;
    return io->read16(io->ctx,reg)|((uint32_t)io->read16(io->ctx,reg+2)<<16);
}
/* fx-accellost: an all-ones read of a register this path must restore is a
 * refusal before the first write, never an engine fault: name the register
 * and value, write nothing. */
static int unreadable(struct savage3d_device *d,uint32_t reg,uint32_t value)
{ d->expected=reg; d->actual=value; d->refusal="state_unreadable"; return -ENXIO; }
static int save_state(struct savage3d_device *d,struct savage3d_saved_state *saved)
{
    d->dirty=0;
    saved->write_mask=bitmap_read(d,0x8128);
    /* MM48C40: X.Org SAVAGEDRISetupTiledSurfaceRegs and savage_accel.c
     * read/write it through MMIO; S3's driver writes MM48C40/44 directly.
     * MM48C24 shares the readable MM48Cxx bank. */
    saved->tile=mmio_read(d,0x48c40);
    if (saved->tile==UINT32_MAX) return unreadable(d,0x48c40,saved->tile);
    /* fx-savagefam: no upstream driver reads or writes MM48C24; only the
     * SuperSavage job borrows it (S3's value, power_on). */
    saved->power=0;
    if (savage_family_power_write(d->engine->chip)) {
        saved->power=mmio_read(d,SAVAGE3D_BCI_POWER);
        if (saved->power==UINT32_MAX) return unreadable(d,SAVAGE3D_BCI_POWER,saved->power);
    }
    /* PBD/SBD are the only 2D descriptors this path modifies. Halfword
     * readback is mandatory for this bank (existing owner rule). */
    for (unsigned i=0;i<4;i++) saved->bitmap[i]=bitmap_read(d,0x8170+i*4);
    return 0;
}
static bool power_matches(uint32_t value,uint32_t expected)
{ return (value&SAVAGE3D_POWER_DOCUMENTED)==(expected&SAVAGE3D_POWER_DOCUMENTED); }
/* fx-savage3d: a triangle job runs the 3D engine in the configuration S3's
 * SuperSavage driver establishes (SAVAGE3D_VENDOR_POWER). A firmware value
 * that differs in the documented bits is replaced before the first command
 * of the job and given back by restore_state, so outside a 3D job the 2D
 * owner and the firmware keep what the video BIOS left. An unverifiable
 * write is undone and refused before any BCI command. */
/* fx-t30 review H3: RE046-B p. 2 allows an MMIO write to 8C20h-8C24h only
 * while the command interface is idle. Every MM48C24 write first takes one
 * status observation and requires the driver's idle proof (the last wait
 * completed, no event pending) and the idle signature on that read; a busy
 * engine refuses the write (-EBUSY, refusal "power_busy", the raw status
 * in actual) instead of writing. */
static int power_write(struct savage3d_device *d,uint32_t value)
{
    struct savage2d *s=d->engine;
    uint32_t raw=s->io.read32(s->io.ctx,s->status_reg);
    /* Review: the waits' own idle test (never a vacuous mask of 0). */
    bool idle=savage2d_status_idle(s,raw) && s->cpu_safe && !s->event_pending;
    if (!idle) {
        d->expected=s->idle_value; d->actual=raw; d->refusal="power_busy";
        return -EBUSY;
    }
    s->io.write32(s->io.ctx,SAVAGE3D_BCI_POWER,value);
    s->io.drain(s->io.ctx);
    return 0;
}
static int power_on(struct savage3d_device *d,const struct savage3d_saved_state *saved)
{
    if (!savage_family_power_write(d->engine->chip)) return 0;   /* fx-savagefam: upstream leaves it */
    if (power_matches(saved->power,SAVAGE3D_VENDOR_POWER)) return 0;
    if (power_write(d,SAVAGE3D_VENDOR_POWER)) return -ENXIO; /* a clean refusal: nothing written */
    d->dirty|=SAVAGE3D_DIRTY_POWER;
    uint32_t check=mmio_read(d,SAVAGE3D_BCI_POWER);
    if (tracing(d) && !d->evidence.power_written) {
        d->evidence.power_written=SAVAGE3D_VENDOR_POWER; d->evidence.power_readback=check;
    }
    if (power_matches(check,SAVAGE3D_VENDOR_POWER)) return 0;
    if (power_write(d,saved->power)) return -EIO;
    if (!power_matches(mmio_read(d,SAVAGE3D_BCI_POWER),saved->power)) return -EIO;
    d->dirty&=~SAVAGE3D_DIRTY_POWER;
    d->expected=SAVAGE3D_VENDOR_POWER; d->actual=check; d->refusal="power_unverified";
    return -ENXIO;
}
/* fx-savage3d2: restore exactly what the job changed. The BCI part needs the
 * engine (its event fence is the idle proof); the MMIO part (MM48C40,
 * MM48C24) follows it, or runs alone when no command was submitted (a
 * phase-2 failure used to leave MM48C24 in S3's configuration and charge
 * the 2D engine: T23 e53ffd38 "restored=ffffffff"). */
static int restore_state(struct savage3d_device *d,const struct savage3d_saved_state *saved)
{
    uint32_t before=d->engine->status; uint64_t started=now_us(d);
    if (d->dirty&SAVAGE3D_DIRTY_DIAGNOSTIC) {
        /* The lead-authorized bit-7 experiment is never persistent. These
         * registers cannot be read: reset the emitted candidate to the
         * normal encoder's value, with the ordinary completion fence.
         * This also runs after a contained sampling/deadline failure. */
        struct savage3d_sweep_result *s=&d->evidence.sweep[d->sweep_active-1];
        int e=0;
        if (d->sweep_options&SWEEP_DEST_BIT7) {
            e=setreg(d,0x34,s->state[12]&~0x80u);
            if (!e) s->reset|=1;
        }
        if (!e && (d->sweep_options&SWEEP_DITHER)) {
            e=setreg(d,0x36,s->state[14]&~0x01000000u);
            if (!e) s->reset|=2;
        }
        if (e) return e;
        d->dirty&=~SAVAGE3D_DIRTY_DIAGNOSTIC;
    }
    if (d->dirty&SAVAGE3D_DIRTY_BCI) {
        int mask_error=setreg(d,0xd7,saved->write_mask);
        uint32_t mask=mask_error ? 0 : bitmap_read(d,0x8128);
        if (mask_error || mask!=saved->write_mask) {
            if (!mask_error && !d->refusal) { d->expected=saved->write_mask; d->actual=mask; }
            trace(d,"restore_bci",0x8128,mask,before,started,mask_error ? mask_error : -EIO);
            return mask_error ? mask_error : -EIO;
        }
        uint32_t bitmap[5]={0x960400e2u,saved->bitmap[0],saved->bitmap[1],saved->bitmap[2],saved->bitmap[3]};
        int e=packet(d,bitmap,5);
        for (unsigned i=0;!e && i<4;i++) {
            uint32_t value=bitmap_read(d,0x8170+i*4);
            if (value!=saved->bitmap[i]) {
                if (!d->refusal) { d->expected=saved->bitmap[i]; d->actual=value; }
                e=-EIO;
            }
        }
        trace(d,"restore_bci",0x8128,mask,before,started,e);
        if (e) return e;
        d->dirty&=~SAVAGE3D_DIRTY_BCI;
        before=d->engine->status; started=now_us(d);
    }
    int e=0;
    if (d->dirty&SAVAGE3D_DIRTY_TILE) e=tile_restore(d,saved->tile);
    if (!e && (d->dirty&SAVAGE3D_DIRTY_POWER)) {
        /* Engine idle: the last event fence, or no command at all. A busy
         * (refused) write keeps DIRTY_POWER whatever the readback shows. */
        if (power_write(d,saved->power)) e=-EBUSY;
        uint32_t read=mmio_read(d,SAVAGE3D_BCI_POWER);
        if (e) { /* refused: nothing written, the register stays dirty */ }
        else if (!power_matches(read,saved->power)) {
            if (!d->refusal) { d->expected=saved->power; d->actual=read; }
            e=-EIO;
        } else d->dirty&=~SAVAGE3D_DIRTY_POWER;
        trace(d,"restore_mmio",SAVAGE3D_BCI_POWER,read,before,started,e);
    } else trace(d,"restore_mmio",0x48c40,saved->tile,before,started,e);
    return e;
}
/* fx-t26 (lead decision 2026-11-06): the 2D owner's reset hook. A command
 * of this job never completed; the CR66 reset has just proved the engine
 * idle and the MMIO enable is still ours (presenter held, before fault()).
 * Give back the MMIO registers the job borrowed (MM48C40, MM48C24) with
 * readback. The BCI part needs no packet: the bounded 2D recovery rewrites
 * the write mask (MM8128 = ~0) and GBD in its activation, and PBD/SBD
 * (MM8170-MM817C) are used only by 3D jobs, each of which saves and
 * restores them itself. A diagnostic register stays dirty: never contained. */
static int restore_borrowed(struct savage3d_device *d,uint32_t tile,uint32_t power)
{
    d->dirty&=~SAVAGE3D_DIRTY_BCI;
    int e=0;
    if (d->dirty&SAVAGE3D_DIRTY_TILE) e=tile_restore(d,tile);
    if (!e && (d->dirty&SAVAGE3D_DIRTY_POWER)) {
        if (power_write(d,power)) e=-EBUSY;
        else if (power_matches(mmio_read(d,SAVAGE3D_BCI_POWER),power)) d->dirty&=~SAVAGE3D_DIRTY_POWER;
        else e=-EIO;
    }
    return e ? e : d->dirty ? -EIO : 0;
}
static int hang_restore(void *ctx)
{
    struct savage3d_device *d=ctx;
    const struct savage3d_saved_state *saved=d->job_saved;
    if (!saved) return -EIO;
    return restore_borrowed(d,saved->tile,saved->power);
}
/* fx-t29: the same give-back, deferred: the job ended under savage2d's
 * 3D-only containment (no whole-engine proof, so nothing was written then);
 * the re-initialised engine has now proven strict idle and passed its BCI
 * self-test (the 2D owner is active and CPU-safe again). */
int savage3d_pending_restore(struct savage3d_device *d)
{
    if (!d || !d->ge_pending) return 0;
    const struct savage2d *s=d->engine;
    if (!d->locked || !s->active || s->quarantined || !s->cpu_safe || s->event_pending ||
        (d->dirty&SAVAGE3D_DIRTY_DIAGNOSTIC) || (!d->pending_valid && (d->dirty&(SAVAGE3D_DIRTY_TILE|SAVAGE3D_DIRTY_POWER))))
        return -EIO;
    int e=restore_borrowed(d,d->pending_tile,d->pending_power);
    if (!e) { d->ge_pending=false; d->pending_valid=false; }
    return e;
}
/* fx-t26 lead decision: publish the VRAM range every target of this job
 * lies in (attachments with their guard pages, textures included), so a
 * lockup can be proven offscreen; 0/0 when unknown or unhooked. */
static void hook_job(struct savage3d_device *d,const struct savage3d_saved_state *saved,
                     struct render3d_resource *const r[R3D_REFS])
{
    d->job_saved=saved;
    d->engine->render3d_restore=saved ? hang_restore : 0;
    d->engine->render3d_restore_ctx=saved ? d : 0;
    uint32_t first=UINT32_MAX,end=0;
    for (unsigned i=0;saved && r && i<R3D_REFS;i++) if (r[i]) {
        if (!r[i]->reserved || r[i]->offset>UINT32_MAX-r[i]->reserved) { first=UINT32_MAX; end=0; break; }
        if (r[i]->offset<first) first=r[i]->offset;
        if (r[i]->offset+r[i]->reserved>end) end=r[i]->offset+r[i]->reserved;
    }
    d->engine->render3d_first=end ? first : 0; d->engine->render3d_end=end;
}
/* fx-savage3d trial evidence: the firmware register values before the first
 * write of the first qualification job. Reads only; the MM485xx reads are
 * the ones the T23 already answered with FFFFFFFFh without side effects, and
 * MM850C is read here only, never written (fx-savage3d2). */
static void evidence_before(struct savage3d_device *d,const struct savage3d_saved_state *saved)
{
    if (!d->probing || d->evidence.valid) return;
    struct savage3d_evidence *v=&d->evidence;
    *v=(struct savage3d_evidence){.valid=true,.bci_power=saved->power,.tile0=saved->tile};
    /* BCI status/event: the 2D owner's last idle-proof reads (MM48C60/64). */
    v->bci_control=mmio_read(d,0x48c18); v->status=d->engine->status; v->event=d->engine->event_status;
    v->agd=mmio_read(d,0x850c);
    v->local_ctrl=mmio_read(d,0x48584); v->zbuf_ctrl=mmio_read(d,0x485d4);
}
static unsigned pixel_bytes(const struct render3d_resource *r)
{ return r->kind==R3D_D16 || r->kind==R3D_COLOR565 || r->kind==R3D_LINEAR565 ? 2u : 4u; }
static uint32_t padded_bytes(const struct render3d_resource *r)
{
    uint32_t bpp=pixel_bytes(r);
    if (r->kind==R3D_TEXTURE) return savage3d_texture_bytes(r);
    if (r->kind==R3D_LINEAR_COLOR || r->kind==R3D_LINEAR565) return (r->width*r->height*bpp+4095)&~4095u;
    uint32_t pitch=(r->width*bpp+127)&~127u;
    return (pitch*((r->height+15)&~15u)+4095)&~4095u;
}
static bool fullsize(const struct savage3d_device *d)
{ return d && (d->fullsize_qualified || d->fullsize_testing) && d->mode_width && d->mode_height; }
static bool dimensions(const struct savage3d_device *d,const struct render3d_resource *r)
{ return fullsize(d) ? r->width<=d->mode_width && r->height<=d->mode_height : r->width<=64 && r->height<=64; }
static int layout(void *device,struct render3d_resource *r)
{
    const struct savage3d_device *d=device;
    if (!r || !r->width || !r->height || (r->kind==R3D_TEXTURE ? (r->width>1024 || r->height>1024) : !dimensions(d,r)) ||
        r->kind<R3D_COLOR || r->kind>R3D_LINEAR565) return -EOPNOTSUPP;
    if ((r->kind==R3D_COLOR565 || r->kind==R3D_LINEAR565) && (!d || (!d->color565_testing && !d->color565_qualified))) return -EOPNOTSUPP;
    if (r->kind==R3D_D24S8 && (!d || (!d->depth24_testing && !d->depth24_qualified))) return -EOPNOTSUPP;
    if (r->kind==R3D_TEXTURE && render3d_texture_shape(r)) return -EINVAL;
    r->reserved=padded_bytes(r)+8192;
    return 0;
}
static bool extent(const struct savage3d_device *d,const struct render3d_resource *r)
{
    uint32_t pool=d->heap.first+d->heap.bytes-(d->texture_bytes ? d->texture_bytes : SAVAGE3D_TEXTURE_MIN);
    return r && r->kind>=R3D_COLOR && r->kind<=R3D_LINEAR565 &&
        r->hardware && r->shadow && r->width && r->height && (r->kind==R3D_TEXTURE ? !render3d_texture_shape(r) : dimensions(d,r)) &&
        r->offset>=d->heap.first && !(r->offset&4095u) &&
        (uint64_t)r->offset+r->reserved<=(uint64_t)d->heap.first+d->heap.bytes &&
        (r->kind==R3D_TEXTURE ? r->offset>=pool : (uint64_t)r->offset+r->reserved<=pool) &&
        r->reserved==padded_bytes(r)+8192 && r->pitch==r->width*(r->kind==R3D_D16 ? 2u : 4u) &&
        (r->kind==R3D_TEXTURE || r->bytes==r->pitch*r->height);
}
static uint32_t signed_ieee(int32_t v)
{ return savage3d_fixed_ieee((uint32_t)(v<0 ? -v : v),16)|(v<0 ? 0x80000000u : 0); }
static int draw_packet(const struct render3d_request *q,uint32_t zmax,unsigned first,uint32_t out[28],unsigned *count)
{
    struct render3d_vertex v[3]; memcpy(v,q->vertices+first,sizeof(v));
    for (unsigned i=0;i<3;i++) {
        if (v[i].u < -16*65536 || v[i].u>16*65536 || v[i].v < -16*65536 || v[i].v>16*65536 ||
            q->uv1[first+i][0] < -16*65536 || q->uv1[first+i][0]>16*65536 ||
            q->uv1[first+i][1] < -16*65536 || q->uv1[first+i][1]>16*65536) return -EINVAL;
        v[i].u=v[i].v=0;
        if (v[i].z>zmax) return -EINVAL;
        v[i].z=0; /* The legacy serializer validates only D16; replace Z below. */
        if (q->state.flat) v[i].color=q->flat_color[first/3];
    }
    uint32_t minimum[22]; int e=savage3d_hw_triangle_packet(v,minimum); if (e) return e;
    unsigned stride=q->flags&R3D_TEXTURE1 ? 9 : 7;
    out[0]=stride==9 ? 0x80030008u : 0x800300c8u;
    for (unsigned i=0;i<3;i++) {
        memcpy(out+1+i*stride,minimum+1+i*7,5*4);
        out[3+i*stride]=normalized_depth_ieee(zmax-q->vertices[first+i].z,zmax);
        out[1+i*stride+5]=signed_ieee(q->vertices[first+i].u);
        out[1+i*stride+6]=signed_ieee(q->vertices[first+i].v);
        if (stride==9) {
            out[1+i*stride+7]=signed_ieee(q->uv1[first+i][0]);
            out[1+i*stride+8]=signed_ieee(q->uv1[first+i][1]);
        }
    }
    *count=1+3*stride; return 0;
}
/* Same sample/LOD proof as the GL encoder, evaluated on native packet inputs.
 * Work in Q4 screen units: qualified coordinates are multiples of 1/16 pixel.
 * At <=1024 pixels, W<=256 and |UV|<=16 all products fit signed 64 bits. */
static bool mip_gradient(const struct render3d_request *q,unsigned first,unsigned stage,
                         const struct render3d_resource *t)
{
    const struct render3d_vertex *v=q->vertices+first;
    int64_t x[3],y[3],lo=UINT32_MAX,hi=0,perimeter=0;
    unsigned magnitude=0;
    for (unsigned i=0;i<3;i++) {
        if ((v[i].x&4095) || (v[i].y&4095) || v[i].rhw<32768 || v[i].rhw>16777216) return false;
        x[i]=v[i].x/4096; y[i]=v[i].y/4096;
        if (v[i].rhw<lo) lo=v[i].rhw;
        if (v[i].rhw>hi) hi=v[i].rhw;
        for (unsigned axis=0;axis<2;axis++) {
            int64_t uv=stage ? q->uv1[first+i][axis] : axis ? v[i].v : v[i].u;
            if (uv < -16*65536 || uv>16*65536) return false;
            unsigned n=(unsigned)(((uv<0 ? -uv : uv)+65535)/65536);
            if (n>magnitude) magnitude=n;
        }
    }
    if (hi>4*lo) return false;
    int64_t dx=x[1]-x[0],dy=y[1]-y[0],ex=x[2]-x[0],ey=y[2]-y[0];
    int64_t area=dx*ey-dy*ex;
    if (!area) return true; /* No fragments or LOD samples. */
    int64_t gx=((int64_t)v[1].rhw-v[0].rhw)*ey-((int64_t)v[2].rhw-v[0].rhw)*dy;
    int64_t gy=((int64_t)v[2].rhw-v[0].rhw)*dx-((int64_t)v[1].rhw-v[0].rhw)*ex;
    if (area<0) area=-area;
    if (gx<0) gx=-gx;
    if (gy<0) gy=-gy;
    if ((gx+gy)*16*32>area*lo) return false;
    for (unsigned i=0;i<3;i++) {
        int64_t a=x[(i+1)%3]-x[i],b=y[(i+1)%3]-y[i];
        perimeter+=(a<0 ? -a : a)+(b<0 ? -b : b);
    }
    unsigned size=t->width>t->height ? t->width : t->height;
    int64_t ratio=(hi+lo-1)/lo;
    return (int64_t)size*(33+2*magnitude)*(512*ratio*perimeter+area)<=262144*area;
}
/* fx-t34: the refusing line, logged by render3d's AUTO fallback. */
#define R3D_REFUSE() do { render3d_note_refusal(__LINE__); return -EOPNOTSUPP; } while (0)
static int validate(void *device,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    struct savage3d_device *d=device;
    if (!d || !d->engine || !d->heap.first || !d->heap.bytes ||
        d->heap.first>UINT32_MAX-d->heap.bytes || (d->heap.first&4095u) || (d->heap.bytes&4095u) ||
        (uint64_t)d->heap.first+d->heap.bytes>16u*1024*1024 || d->heap.bytes<=SAVAGE3D_TEXTURE_MIN ||
        (d->texture_bytes && ((d->texture_bytes&4095u) || d->texture_bytes<SAVAGE3D_TEXTURE_MIN || d->texture_bytes>=d->heap.bytes)) ||
        !q || !r || !q->flags || (q->flags&~R3D_WIRE_FEATURES) ||
        render3d_validate_state(q) || q->count>(fullsize(d) ? R3D_VERTICES : 3u) || q->count%3 || !extent(d,r[0]) || (r[0]->kind!=R3D_COLOR && r[0]->kind!=R3D_COLOR565)) return -EINVAL;
    if ((q->flags&R3D_SCISSOR) ? !q->scissor.width || !q->scissor.height ||
        q->scissor.x>=r[0]->width || q->scissor.y>=r[0]->height ||
        q->scissor.width>r[0]->width-q->scissor.x || q->scissor.height>r[0]->height-q->scissor.y :
        (q->scissor.x || q->scissor.y || q->scissor.width || q->scissor.height)) return -EINVAL;
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) {
        if (!extent(d,r[i])) return -EINVAL;
        for (unsigned j=0;j<i;j++) if (r[j] && r[i]!=r[j] && overlaps((struct render3d_extent){r[i]->offset,r[i]->reserved},
            (struct render3d_extent){r[j]->offset,r[j]->reserved})) return -EINVAL;
    }
    if ((q->flags&R3D_DEPTH_FLAGS) &&
        (!r[1] || (r[1]->kind!=R3D_D16 && r[1]->kind!=R3D_D24S8) || r[1]->width!=r[0]->width || r[1]->height!=r[0]->height)) return -EINVAL;
    if ((q->flags&R3D_TEXTURED) && (!r[2] || render3d_texture_shape(r[2]))) return -EINVAL;
    if ((q->flags&R3D_TEXTURE1) && (!(q->flags&R3D_TEXTURED) || !r[4] || render3d_texture_shape(r[4]))) return -EINVAL;
    if (!(q->flags&R3D_DEPTH_FLAGS) && r[1]) return -EINVAL;
    if (!(q->flags&R3D_TEXTURED) && r[2]) return -EINVAL;
    if (!(q->flags&R3D_COPY) && r[3]) return -EINVAL;
    if (!(q->flags&R3D_TEXTURE1) && r[4]) return -EINVAL;
    /* RE046-B pp. 203-204: MM485DC colour and MM485D8 Z formats are
     * independent. RGB565 can use qualified D16 or D24S8 attachments. */
    if (r[0]->kind==R3D_COLOR565 && !d->color565_testing && !d->color565_qualified) R3D_REFUSE();
    uint32_t zmax=r[1] && r[1]->kind==R3D_D24S8 ? 16777215u : 65535u;
    if (q->clear_depth>zmax || (r[1] && r[1]->kind==R3D_D24S8 &&
        !d->depth24_testing && !d->depth24_qualified) ||
        ((q->flags&(R3D_STENCIL_TEST|R3D_CLEAR_STENCIL)) && (!r[1] || r[1]->kind!=R3D_D24S8))) R3D_REFUSE();
    /* fx-t30 review H4: RE046-B p. 201 (MM485D0, stencil control) forbids
     * the stencil test together with the alpha test. Refused as unsupported
     * state: render3d.c falls back to the scalar path under R3D_AUTO. */
    if ((q->flags&R3D_STENCIL_TEST) && q->state.alpha_test) R3D_REFUSE();
    for (unsigned stage=0;stage<2;stage++) if (q->flags&(stage ? R3D_TEXTURE1 : R3D_TEXTURED)) {
        const struct render3d_resource *t=r[stage ? 4 : 2];
        unsigned limit=d->perspective_qualified || d->fullsize_testing ? savage3d_texture_limit(texture_pool_bytes(d)) : 64;
        if (t->width>limit || t->height>limit) R3D_REFUSE();
        /* DECAL of alpha-only textures has no GL-defined hardware meaning. */
        if (q->state.sampler[stage].combine==R3D_DECAL && t->format==R3D_A8) R3D_REFUSE();
    }
    if ((q->flags&R3D_COPY) && (!r[3] || (r[0]->kind==R3D_COLOR565 ? r[3]->kind!=R3D_LINEAR565 :
        (r[3]->kind!=R3D_LINEAR_COLOR && r[3]->kind!=R3D_COLOR)) ||
        r[3]->width!=r[0]->width || r[3]->height!=r[0]->height)) return -EINVAL;
    if ((q->flags&R3D_COPY) && r[3]->kind==R3D_COLOR) R3D_REFUSE();
    for (unsigned i=0;i<q->count;i++) if (q->vertices[i].x<0 || q->vertices[i].y<0 ||
        q->vertices[i].x>(int32_t)(r[0]->width<<16) || q->vertices[i].y>(int32_t)(r[0]->height<<16)) return -EINVAL;
    if (!d->fullsize_testing && !d->perspective_qualified && q->state.blend &&
        (q->state.source>R3D_INV_SRC_ALPHA || q->state.destination>R3D_INV_SRC_ALPHA)) R3D_REFUSE();
    /* Owner decision 2026-11-10 (AGENTS.md "Driver method"): the vertex
     * grid, the 4x 1/w range and the mip-gradient envelope existed only
     * because the precision oracle qualified that envelope. Mesa's savage
     * driver sends any vertex; without the oracle the chip draws it (T23
     * a442412b: Quake III's first draws were refused, 0 triangles drawn). */
    if (savage3d_precision_gate && d->fullsize_qualified && !d->fullsize_testing && (q->flags&R3D_TEXTURED))
      for (unsigned first=0;first<q->count;first+=3) {
        bool varying=q->vertices[first].rhw!=q->vertices[first+1].rhw ||
                     q->vertices[first].rhw!=q->vertices[first+2].rhw;
        if (!varying) continue;
        if (!d->perspective_qualified) R3D_REFUSE();
        unsigned lo=UINT32_MAX,hi=0;
        for (unsigned i=first;i<first+3;i++) {
            const struct render3d_vertex *v=&q->vertices[i];
            if (v->rhw<32768 || v->rhw>16777216 || (v->x&4095) || (v->y&4095)) R3D_REFUSE();
            if (v->rhw<lo) lo=v->rhw;
            if (v->rhw>hi) hi=v->rhw;
        }
        if (hi>4*lo) R3D_REFUSE();
      }
    if (savage3d_precision_gate && d->fullsize_qualified && !d->fullsize_testing)
      for (unsigned stage=0;stage<2;stage++) if ((q->flags&(stage ? R3D_TEXTURE1 : R3D_TEXTURED)) &&
          q->state.sampler[stage].filter>=R3D_NEAREST_MIP)
        for (unsigned first=0;first<q->count;first+=3)
            if (!mip_gradient(q,first,stage,r[stage ? 4 : 2])) R3D_REFUSE();
    uint32_t words[28]; unsigned count;
    for (unsigned first=0;first<q->count;first+=3) {
        int e=draw_packet(q,zmax,first,words,&count); if (e) return e;
    }
    return 0;
}
static uint32_t base(const struct render3d_resource *r) { return r->offset+4096; }
static int probe_checkpoint(struct savage3d_device *d)
{ return d->probe_checkpoint ? d->probe_checkpoint(d->probe_ctx) : 0; }
static void probe_phase(struct savage3d_device *d,const char *name,unsigned index,bool begin,int error)
{ if (d->probe_phase) d->probe_phase(d->probe_ctx,name,index,begin,error); }
static uint64_t probe_clock(struct savage3d_device *d)
{ return d->engine->io.now_us(d->engine->io.ctx); }
static int probe_work_begin(struct savage3d_device *d,enum savage3d_probe_work_kind kind)
{
    d->probe_work.kind=kind; d->probe_work.active=true;
    return d->probe_slice ? d->probe_slice(d->probe_ctx,kind,true) : 0;
}
static int probe_work_stop(struct savage3d_device *d)
{
    if (!d->probe_work.active) return 0;
    d->probe_work.active=false;
    return d->probe_slice ? d->probe_slice(d->probe_ctx,d->probe_work.kind,false) : 0;
}
/* Only after progressing a finite CPU/bus window, NEVER from probe_enter
 * or a hardware wait. The worker stack and device cursors survive the yield. */
static int probe_work_pause(struct savage3d_device *d)
{
    if (!d->probe_work.kind) return probe_checkpoint(d);
    int e=probe_work_stop(d);
    if (!e) e=probe_checkpoint(d);
    if (!e) e=probe_work_begin(d,d->probe_work.kind);
    return e;
}
static int probe_work_end(struct savage3d_device *d,int error)
{
    int e=probe_work_stop(d);
    d->probe_work.kind=SAVAGE3D_PROBE_NONE;
    return error ? error : e;
}
static int probe_cpu_checkpoint(void *ctx)
{ return probe_work_pause(ctx); }
static uint32_t memory_read(struct savage3d_device *d,bool alias,uint32_t off,unsigned bytes)
{ return d->memory.read(d->memory.ctx,alias,off,bytes); }
static void memory_write(struct savage3d_device *d,bool alias,uint32_t off,uint32_t value,unsigned bytes)
{ d->memory.write(d->memory.ctx,alias,off,value,bytes); }
static int tile(struct savage3d_device *d,const struct render3d_resource *r)
{
    unsigned depth=pixel_bytes(r)==2;
    unsigned tiles=(r->width+(depth ? 63 : 31))>>(depth ? 6 : 5);
    d->dirty|=SAVAGE3D_DIRTY_TILE;
    return checked_mmio(d,0x48c40,(depth ? 0x80000000u : 0xc0000000u)|(tiles<<20)|(base(r)>>6));
}
static int guards(struct savage3d_device *d,struct render3d_resource *r,bool initialize)
{
    uint64_t start=0;
    for (unsigned side=0;side<2;side++) for (unsigned i=0;i<4096;i+=4) {
        if (!(i%512) && d->probe_checkpoint && !d->locked) {
            int e=d->probe_work.kind==SAVAGE3D_PROBE_READ ? probe_work_pause(d) : probe_checkpoint(d);
            if (e) return e;
        }
        if (!(i%512)) start=d->engine->io.now_us(d->engine->io.ctx);
        uint32_t off=r->offset+(side ? r->reserved-4096 : 0)+i;
        if (initialize) memory_write(d,false,off,0xa55ac33cu,4);
        else {
            uint32_t value=memory_read(d,false,off,4);
            if (value!=0xa55ac33cu) { d->expected=0xa55ac33cu; d->actual=value; d->guard_offset=off; return -EIO; }
            if (i%512==508) {
                uint64_t now=d->engine->io.now_us(d->engine->io.ctx);
                /* A completed read is proof of progress, even if IRQ/SMI
                 * work interrupted it (fx-savprobe: qualification counts
                 * the late window, cpu_window, and goes on); runtime uses
                 * its resumable absolute transfer budget. Guard mismatches
                 * still fail. */
                if ((!runtime_job(d) && cpu_window(d,start)) ||
                    (d->readback_until && now>=d->readback_until)) return -ETIMEDOUT;
            }
        }
    }
    return 0;
}
static bool initialized_by(const struct render3d_request *,const struct render3d_resource *);
/* fx-t26: both guard pages in full, without checkpoints (a budget expiry is
 * not evidence about an overrun). Engine idle is already proven. */
static int guards_verify(struct savage3d_device *d,const struct render3d_resource *r)
{
    for (unsigned side=0;side<2;side++) for (unsigned i=0;i<4096;i+=4) {
        uint32_t off=r->offset+(side ? r->reserved-4096 : 0)+i;
        uint32_t value=memory_read(d,false,off,4);
        if (value!=0xa55ac33cu) { d->expected=0xa55ac33cu; d->actual=value; d->guard_offset=off; return -EIO; }
    }
    return 0;
}
/* Runtime CPU transfers (a job's uploads, an on-demand download) keep the
 * job's drawing claim and accel_inflight and yield only the presenter mutex
 * between 128-access windows (fbdev_render3d_yield, the f2-92 slice rule),
 * under the transfer's one absolute deadline. Qualification never yields
 * here: its paced checkpoints run outside engine ownership. */
static int transfer_window(struct savage3d_device *d,unsigned *count)
{
    if (++*count%128) return 0;
    if (d->readback_until && d->engine->io.now_us(d->engine->io.ctx)>=d->readback_until) return -ETIMEDOUT;
    if (d->locked && d->job_yield && !d->probe_checkpoint) d->job_yield(d->memory.ctx);
    return 0;
}
/* Runtime frames (COPY jobs) sample each guard page every 256 bytes: an
 * engine overrun of a whole span is caught once per frame without 2048
 * uncached reads per attachment per job. Downloads and every qualification
 * read check the complete guard pages; native scanout sources are sampled
 * (fx-glperf, below). */
static int guards_sample(struct savage3d_device *d,const struct render3d_resource *r)
{
    for (unsigned side=0;side<2;side++) for (unsigned i=0;i<4096;i+=256) {
        uint32_t off=r->offset+(side ? r->reserved-4096 : 0)+i;
        uint32_t value=memory_read(d,false,off,4);
        if (value!=0xa55ac33cu) { d->expected=0xa55ac33cu; d->actual=value; d->guard_offset=off; return -EIO; }
    }
    return 0;
}
/* fx-q3-savage: a runtime transfer slice that reached SAVAGE3D_READBACK_US
 * keeps its progress in r->transferred and answers -EAGAIN (back-pressure):
 * render3d keeps the job queued, or the READ is retried, and the next slice
 * resumes. T23 982b2c54: the first Quake III job had to upload a 640x480
 * colour and D24S8 attachment (614400 aperture writes, uploads=2
 * upload_pixels=614400) under the one 200 ms bound; the timeout failed the
 * context and opengl32 took it as a permanent loss. Qualification keeps
 * its own budgets and errors. */
static bool runtime_job(const struct savage3d_device *d)
{ return !d->probing && !d->fullsize_testing && !d->depth24_testing && !d->color565_testing && !d->probe_checkpoint; }
static int transfer_slice(struct savage3d_device *d,struct render3d_resource *r,unsigned done,int e)
{
    if (e!=-ETIMEDOUT || !runtime_job(d) || !d->readback_until ||
        d->engine->io.now_us(d->engine->io.ctx)<d->readback_until) return e;
    d->engine->io.drain(d->engine->io.ctx);
    r->transferred=done; d->transfer_slices++;
    return -EAGAIN;
}
static int upload(struct savage3d_device *d,struct render3d_resource *r,const struct render3d_request *q)
{
    /* Resident runtime attachments are already in VRAM: no per-job reads. */
    if (r->resident) return q ? 0 : guards(d,r,false);
    unsigned done=r->transferred,n=0;
    int e=0;
    if (!done) {
        e=guards(d,r,true); if (e) return e;
        /* A job whose first engine operation overwrites the whole attachment (a
         * complete clear, or the copy into the linear target) never uploads the
         * previous contents: a frame that starts with a full clear is GPU-only. */
        if (q && r->kind!=R3D_TEXTURE && initialized_by(q,r)) { r->resident=true; d->upload_skips++; return 0; }
        if (q && r->kind!=R3D_TEXTURE) { d->uploads++; d->upload_pixels+=r->width*r->height; }
    }
    unsigned window=0;
    if (r->kind==R3D_COLOR || r->kind==R3D_D16 || r->kind==R3D_D24S8 || r->kind==R3D_COLOR565) {
        e=tile(d,r); if (e) return e;
        unsigned bytes=pixel_bytes(r), pitch=bytes==2 ? 4096 : 8192;
        for (unsigned y=done/r->width;y<r->height;y++) for (unsigned x=y==done/r->width ? done%r->width : 0;x<r->width;x++) {
            n=y*r->width+x;
            e=transfer_window(d,&window); if (e) return transfer_slice(d,r,n,e);
            uint32_t value=0; memcpy(&value,(uint8_t *)r->shadow+y*r->pitch+x*(r->kind==R3D_D16 ? 2 : 4),r->kind==R3D_D16 ? 2 : 4);
            if (r->kind==R3D_D16) value=65535-value;
            else if (r->kind==R3D_COLOR565) value=render3d_pack565(value);
            else if (r->kind==R3D_D24S8) value^=0xffffffu;
            memory_write(d,true,y*pitch+x*bytes,value,bytes);
        }
    } else if (r->kind==R3D_TEXTURE) {
        unsigned w=r->width,h=r->height,at=0,bpp=texture_bpp(r);
        for (unsigned level=0;level<r->levels;level++) {
            bool tail=w<=4 && h<=4;
            unsigned pw=tail ? 4 : w<8 ? 8 : w,ph=tail ? 4 : h<8 ? 8 : h;
            uint32_t first; (void)savage3d_mip_offset(r,level,0,0,&first);
            for (unsigned y=0;y<ph;y++) for (unsigned x=0;x<pw;x++) {
                if (n++<done) continue; /* resumed slice: already written */
                if (!((y*pw+x)%128) && d->probe_checkpoint && !d->locked) {
                    int e=probe_checkpoint(d); if (e) return e;
                }
                e=transfer_window(d,&window); if (e) return transfer_slice(d,r,n-1,e);
                uint32_t off,value=((uint32_t *)((uint8_t *)r->shadow+r->level_offset[level]))[(y%h)*w+x%w];
                if (tail) off=first+(y*8+x)*bpp;
                else {
                    /* Offset formula with the padded dimensions for repeats. */
                    unsigned tw=bpp==2 ? 64 : 32; if (tw>pw) tw=pw;
                    unsigned th=ph<16 ? ph : 16;
                    off=at+(y/th*(pw/tw)+x/tw)*tw*th*bpp+
                        ((y%th/8)*(tw/8)+x%tw/8)*64*bpp+((y%8)*8+x%8)*bpp;
                }
                if (r->format==R3D_RGB565) value=((value>>8)&0xf800)|((value>>5)&0x7e0)|((value>>3)&31);
                else if (r->format==R3D_ARGB4444) value=((value>>16)&0xf000)|((value>>12)&0xf00)|((value>>8)&0xf0)|((value>>4)&15);
                memory_write(d,false,base(r)+off,value,bpp);
            }
            at+=mip_size(w,h,bpp); w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
        }
    } else for (unsigned y=0;y<r->height;y++) for (unsigned x=0;x<r->width;x++) {
        if (n++<done) continue;
        e=transfer_window(d,&window); if (e) return transfer_slice(d,r,n-1,e);
        uint32_t off=y*r->pitch+x*4,value;
        memcpy(&value,(uint8_t *)r->shadow+off,4);
        if (r->kind==R3D_TEXTURE) (void)savage3d_texture_offset(r->width,r->height,x,y,&off);
        if (r->kind==R3D_LINEAR565) { off=y*r->width*2+x*2; value=render3d_pack565(value); }
        memory_write(d,false,base(r)+off,value,pixel_bytes(r));
    }
    d->engine->io.drain(d->engine->io.ctx); r->resident=true; r->transferred=0; return 0;
}
static uint32_t descriptor(const struct render3d_resource *r,bool tiled)
{
    unsigned bytes=pixel_bytes(r);
    uint32_t stride=tiled ? ((r->width*bytes+127)&~127u)/bytes : r->width;
    /* SuperSavage TILE_DESTINATION=1 (not Savage4 TILE_16/32=2/3). */
    return 0x10000000u|(tiled ? 0x01000000u : 0)|(bytes*8u<<16)|stride;
}
/* X.Org EXA: E2/E3=PBD destination, E4/E5=SBD source; retained selectors.
 * Inline descriptors are source then destination, NOT PBD then SBD (S3
 * display driver 275bd/27717). Both old inline copies erased the source.
 * One transport packet retains the existing both-engine WAIT/event bound.
 * This is also the native scanout path: no second copy encoder to drift. */
/* fx-glwindow: one rectangle of that copy; source and destination XY are
 * independent (Linux v6.1 savage_dispatch_swap sends BCI_X_Y(x1,y1) for
 * both, its back buffer being screen-sized; a CiukiOS drawable's buffers are
 * drawable-sized, so the source XY is the box minus the drawable origin). */
static int copy_area(struct savage3d_device *d,const struct render3d_resource *source,
                     uint32_t destination,uint32_t bd,uint32_t source_xy,uint32_t xy,uint32_t wh)
{
    uint32_t words[]={0x960400e2u,destination,bd,base(source),
        descriptor(source,!(sweeping(d) && (d->sweep_options&SWEEP_LINEAR_COPY))),
        0x4bcc0900u,source_xy,xy,wh};
    if (tracing(d)) memcpy(d->evidence.copy_words,words,sizeof(words));
    return packet(d,words,ARRAY_SIZE(words));
}
static int copy_resource(struct savage3d_device *d,const struct render3d_resource *source,
                         uint32_t destination,uint32_t bd,uint32_t xy)
{ return copy_area(d,source,destination,bd,0,xy,(source->height<<16)|source->width); }
/* fx-q3-savage: the rectangle a clear fills. Linux v6.1 savage_dispatch_clear
 * fills each clip box (BCI_X_Y(x1,y1), BCI_W_H(x2-x1,y2-y1)); Mesa 7.11.2
 * savageioctl.c intersects the cliprects with the GL scissor first. */
static uint32_t clear_xy(const struct render3d_request *q)
{ return q && (q->flags&R3D_SCISSOR) ? ((q->scissor.y<<16)|q->scissor.x)&0x0fff0fffu : 0; }
static uint32_t clear_wh(const struct render3d_request *q,const struct render3d_resource *r)
{
    return q && (q->flags&R3D_SCISSOR) ? ((q->scissor.height<<16)|q->scissor.width)&0x0fff0fffu :
        (r->height<<16)|r->width;
}
static int clear_resource(struct savage3d_device *d,struct render3d_resource *r,uint32_t value,
                          const struct render3d_request *q)
{
    if (r->kind==R3D_COLOR565) value=render3d_pack565(value);
    if (r->kind==R3D_D16) value=65535-value;
    /* RECT + XP/YP, ROP copy, SEND_COLOR, DEST_PBD_NEW. Linux clear and
     * X.Org SAVAGESelectBuffer supply the inline PBD and destination layout. */
    uint32_t words[]={0x4bcc8c00u,base(r),descriptor(r,true),value,clear_xy(q),clear_wh(q,r)};
    return packet(d,words,6);
}
/* Linux v6.1 savage_dispatch_clear: BITPLANEWTMASK gates rectangle writes.
 * Integer depth is reversed; stencil retains its native high-byte encoding. */
static int clear_depth_stencil(struct savage3d_device *d,const struct render3d_request *q,
                              struct render3d_resource *r)
{
    if (r->kind==R3D_D16) return clear_resource(d,r,q->clear_depth,q);
    uint32_t mask=(q->flags&R3D_CLEAR_DEPTH) ? 0xffffffu : 0;
    if (q->flags&R3D_CLEAR_STENCIL) mask|=(uint32_t)q->stencil.write_mask<<24;
    int e=setreg(d,0xd7,mask);
    if (!e) e=clear_resource(d,r,(q->stencil.clear<<24)|(q->clear_depth^0xffffffu),q);
    if (!e) e=setreg(d,0xd7,UINT32_MAX);
    return e;
}
static int state(struct savage3d_device *d,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    static const uint8_t depth_func[]={4,0,7,2,6,1,5,3},alpha_func[]={1,0,7,2,3,4,5,6},factors[]={1,0,4,5,2,2,3,3,6,7};
    /* Mesa savageDDInitState_s4 and ICD 6957d9e7 enable texture alpha
     * (ETT bit 21) on BOTH units. CC bit 20 stays off: no colour key. */
    uint32_t ctrl[2]={0x25f040,0x25f040},blend[2]={0x00850405,0x00870407},desc=0x60000000;
    for (unsigned stage=0;stage<2;stage++) if (q->flags&(stage ? R3D_TEXTURE1 : R3D_TEXTURED)) {
        const struct render3d_resource *t=r[stage ? 4 : 2];
        const struct render3d_sampler *s=&q->state.sampler[stage];
        unsigned tw=0,th=0;
        while ((1u<<tw)<t->width) tw++;
        while ((1u<<th)<t->height) th++;
        unsigned format=t->format==R3D_RGB565 ? 6 : t->format==R3D_ARGB4444 ? 5 : 3;
        desc|=(tw|(th<<4)|(format<<8))<<(stage*12);
        desc|=1u<<(25+stage);
        if (stage) desc|=1u<<24; /* Mesa texBLoopEn: feed stage 0 to stage 1. */
        unsigned filter=s->filter==R3D_NEAREST || s->filter==R3D_NEAREST_MIP ? 0 : s->filter==R3D_TRILINEAR ? 3 : 1;
        bool mips=s->filter>=R3D_NEAREST_MIP;
        /* Mesa savage4_set_filter_mode + SAVAGE4_LOD_OFFSET=10 for
         * mipmapped sampling; retain the pinned minimum's bias 8 otherwise.
         * fx-t34: MAX D LEVEL (bits 15-12, RE046-B p. 190-191) is the
         * last sampled level. Mesa 7.7 programs dMax = lastLevel -
         * firstLevel (savagetex.c 1388/1575), and for GL_NEAREST and
         * GL_LINEAR driCalculateTextureFirstLastLevel (dri/common/texmem.c
         * 1267-1271) sets both to the base level, so dMax is 0 for every
         * non-mipmapped filter. CiukiOS wrote 15 there, relying on EML=0
         * alone ("treat texture as a single map level"). The T23 does not
         * honour EML=0 under minification: img34's precision profiles
         * (kind=perspective/affine, 640/800/1024) read the level-2 ramp
         * (x*255/63, four base texels per step) wherever the footprint is
         * at least one texel per pixel, and level 0 only when magnified
         * (kind=centre); the phase-0 refusals at 72:0, 227:0 and 286:0 and
         * img31c's "position deviations" are that level, not a sample
         * position. dMax 0 leaves level 0 as the only level. */
        ctrl[stage]=0x00200000u|(mips ? SAVAGE3D_MIP_DBIAS<<3 : 0x40u)|filter|(mips ? 4u : 0u)|((mips ? t->levels-1 : 0u)<<12)|
            (s->repeat_u ? 0u : 1u<<16)|(s->repeat_v ? 0u : 1u<<18);
        bool rgb=t->format==R3D_RGB565 || t->format==R3D_L8,alpha=t->format==R3D_A8;
        /* RE046-B MM485A0: stage 1 preserves CURRENT, not diffuse (or
         * the expanded white RGB of an alpha-only texture). */
        if (s->combine==R3D_REPLACE) blend[stage]=alpha ? (stage ? 0x00900403 : 0x00900405) :
            rgb ? (stage ? 0x00870410 : 0x00850410) : 0x00840410;
        else if (s->combine==R3D_DECAL) blend[stage]=rgb ? (stage ? 0x00870410 : 0x00850410) : (stage ? 0x00832a00 : 0x00852a04);
        else if (s->combine==R3D_ADD && !alpha) blend[stage]=stage ? 0x18130c13 : 0x18110c11;
        else blend[stage]=stage ? 0x00130013 : 0x00110011;
    }
    uint32_t local=0xc4000000u|((q->flags&R3D_DEPTH_WRITE) ? 0x08000000u : 0)|
        (q->state.flat ? 1u<<28 : 0)|(q->state.alpha_test ? 1u<<25 : 0)|
        (q->state.blend ? (uint32_t)(factors[q->state.source]<<4)|factors[q->state.destination] : 0x10u);
    const struct ciuki_r3d_stencil *st=&q->stencil;
    uint32_t stencil=0x000ffff7u;
    if (q->flags&R3D_STENCIL_TEST) stencil=alpha_func[st->function]|8u|
        (st->read_mask<<4)|(st->write_mask<<12)|(st->fail<<20)|(st->zfail<<23)|(st->zpass<<26);
    bool d24=r[1] && r[1]->kind==R3D_D24S8;
    /* fx-q3-savage: Linux v6.1 savage_emit_clip_rect_s4 (savage_state.c
     * 62-86): DrawCtrl0 (0x35) bits 10-0 / 23-12 = x1 / y1, DrawCtrl1 (0x36)
     * the inclusive x2-1 / y2-1 (SAVAGE_SCISSOR_MASK_S4 00FFF7FF); Mesa
     * 7.11.2 savage_3d_reg.h savageRegDrawCtrl0/1. Without a scissor the box
     * is the whole target, the value every earlier job programmed. */
    uint32_t sx0=0,sy0=0,sx1=r[0]->width-1,sy1=r[0]->height-1;
    if (q->flags&R3D_SCISSOR) {
        sx0=q->scissor.x; sy0=q->scissor.y;
        sx1=q->scissor.x+q->scissor.width-1; sy1=q->scissor.y+q->scissor.height-1;
    }
    uint32_t values[]={local,
        ctrl[0],ctrl[1],r[2] ? base(r[2])|2u : base(r[0])|2u,
        r[4] ? base(r[4])|2u : base(r[0])|2u,blend[0],blend[1],desc,
        0,stencil,0x80000000u|((q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_STENCIL_TEST)) ? 0x20u : 0u)|
            ((q->flags&R3D_STENCIL_TEST) ? st->reference<<16 : 0)|
            ((q->flags&R3D_DEPTH_TEST) ? depth_func[q->state.depth_func] : 7u),
        r[1] ? (base(r[1])>>11)|(((r[1]->width+(d24 ? 31 : 63))>>(d24 ? 5 : 6))<<25)|(d24 ? 0x80000000u : 0) : 0,
        /* RE046-B MM485DC and S3 ICD 6957f2a3: format is bit 31.
         * Bit 7 is reserved in the manual (p. 204) despite both ICD/Mesa
         * init values (Mesa 7.7 savagestate.c 1429, an uncommented
         * `destCtrl.ui = 1<<7` under `#if 1`). fx-t30 review H5: kept at 0,
         * the value the T23 minimum and full-size indexes 1-3 drew with
         * (img30 BOOT.LOG 386-429); the sweep's SWEEP_DEST_BIT7 case stays
         * the bounded hardware trial of the alternative. */
        (r[0]->kind==R3D_COLOR565 ? 0 : 0x80000000u)|((base(r[0])>>11)<<8)|
            ((r[0]->width+(r[0]->kind==R3D_COLOR565 ? 63 : 31))>>(r[0]->kind==R3D_COLOR565 ? 6 : 5)),
        0x800u|(q->state.alpha_ref<<24)|(sx0&0x7ffu)|((sy0<<12)&0xfff000u),
        (1u<<26)|(sx1&0x7ffu)|((sy1<<12)&0xfff000u)|
        (q->state.alpha_test ? 0x80000000u|((uint32_t)alpha_func[q->state.alpha_func]<<28) : 0),0x1818u,0x4f000000u};
    if (sweeping(d)) {
        if (d->sweep_options&SWEEP_DP_OFF) values[13]&=~0x800u;
        if (d->sweep_options&SWEEP_Z_ONLY) values[0]&=~0x04000000u;
        /* RE046-B reserves bit 7; both ICD 6957d948 and Mesa initialize
         * it. The lead permits only this bounded diagnostic exception. */
        if (d->sweep_options&SWEEP_DEST_BIT7) values[12]|=0x80u;
        if (d->sweep_options&SWEEP_DITHER) values[14]|=0x01000000u;
        memcpy(d->evidence.sweep[d->sweep_active-1].state,values,sizeof(values));
    }
    for (unsigned i=0;i<17;i++) {
        if (sweeping(d) && ((i==12 && (d->sweep_options&SWEEP_DEST_BIT7)) ||
                           (i==14 && (d->sweep_options&SWEEP_DITHER))))
            d->dirty|=SAVAGE3D_DIRTY_DIAGNOSTIC;
        int e=setreg(d,selectors[i],values[i]); if (e) return e;
        if (tracing(d)) { d->evidence.state[i]=values[i]; d->evidence.state_count=i+1; }
    }
    if (tracing(d)) {
        memcpy(d->evidence.minimum_state,values,sizeof(values));
        d->evidence.minimum_state_valid=true;
    }
    return 0;
}
/* Physical layout and canonical shadow conversion shared by the ordinary
 * job readback and the paced qualification readback (one definition). */
static bool aliased(const struct render3d_resource *r)
{ return r->kind!=R3D_LINEAR_COLOR && r->kind!=R3D_LINEAR565; }
static uint32_t physical_pitch(const struct render3d_resource *r)
{
    unsigned bytes=pixel_bytes(r);
    return aliased(r) ? (bytes==2 ? 4096u : 8192u) : r->width*bytes;
}
static void read_pixel(struct savage3d_device *d,struct render3d_resource *r,unsigned x,unsigned y)
{
    bool alias=aliased(r);
    unsigned bytes=pixel_bytes(r);
    uint32_t value=memory_read(d,alias,(alias ? 0 : base(r))+y*physical_pitch(r)+x*bytes,bytes);
    if (r->kind==R3D_D16) value=65535-(value&65535);
    else if (r->kind==R3D_COLOR565 || r->kind==R3D_LINEAR565) value=render3d_expand565(value);
    else if (r->kind==R3D_D24S8) value^=0xffffffu;
    memcpy((uint8_t *)r->shadow+y*r->pitch+x*(r->kind==R3D_D16 ? 2 : 4),&value,r->kind==R3D_D16 ? 2 : 4);
}
static int read_resource(struct savage3d_device *d,struct render3d_resource *r)
{
    if (r->kind==R3D_TEXTURE) return guards(d,r,false);
    int e=aliased(r) ? tile(d,r) : 0; if (e) return e;
    /* fx-q3-savage: a download resumes at the first window it has not read. */
    unsigned total=r->width*r->height,resume=r->transferred<=total ? r->transferred : 0;
    for (unsigned y=resume/r->width;y<r->height;y++) {
        /* On-demand downloads publish complete canonical attachments
         * (qualification samples in probe_read, never here). */
        for (unsigned first=y==resume/r->width ? resume%r->width : 0;first<r->width;first+=128) {
            /* Runtime download: yield the presenter between windows. */
            if ((y || first) && d->locked && d->job_yield && !d->probe_checkpoint) d->job_yield(d->memory.ctx);
            uint64_t start=d->engine->io.now_us(d->engine->io.ctx);
            unsigned end=first+128; if (end>r->width) end=r->width;
            for (unsigned x=first;x<end;x++) read_pixel(d,r,x,y);
            uint64_t now=d->engine->io.now_us(d->engine->io.ctx);
            /* X.Org/DRM wait on incomplete engine status/events. These
             * CPU reads have already completed on a proven-idle engine;
             * elapsed wall time includes IRQ/SMI work and is not a device
             * fault (fx-savprobe: qualification counts a late window,
             * cpu_window). Runtime retains every completed window at its
             * transfer deadline. */
            if (!runtime_job(d) && cpu_window(d,start)) return -ETIMEDOUT;
            if (d->readback_until && now>=d->readback_until && y*r->width+end<r->width*r->height)
                return transfer_slice(d,r,y*r->width+end,-ETIMEDOUT);
        }
    }
    /* Every pixel is read; a guard check cut by the bound resumes alone. */
    e=guards(d,r,false);
    if (e==-ETIMEDOUT) return transfer_slice(d,r,total,e);
    r->transferred=0;
    return e;
}
static void quarantine(void *device);
/* Staged diagnostic samples are taken only under the existing engine claim
 * and idle proof, and restore the aperture before any subsequent command.
 * Raw linear samples are explicitly a VIEW, not a guessed physical tile map. */
static int sweep_sample(struct savage3d_device *d,struct render3d_resource *const r[R3D_REFS],bool after)
{
    if (!sweeping(d)) return 0;
    if (!d->locked || !d->engine->cpu_safe || d->engine->event_pending || d->engine->quarantined) return -EIO;
    struct savage3d_sweep_result *s=&d->evidence.sweep[d->sweep_active-1];
    uint64_t start=now_us(d);
    uint32_t saved=mmio_read(d,0x48c40),dirty=d->dirty&SAVAGE3D_DIRTY_TILE;
    int e=saved==UINT32_MAX ? -EIO : tile(d,r[0]);
    static const unsigned xy[4][2]={{16,16},{48,12},{12,48},{63,63}};
    unsigned bytes=pixel_bytes(r[0]);
    for (unsigned i=0;!e && i<4;i++) {
        unsigned x=xy[i][0],y=xy[i][1];
        uint32_t c=memory_read(d,true,y*(bytes==2 ? 4096u : 8192u)+x*bytes,bytes);
        if (bytes==2) c=render3d_expand565(c);
        (after ? s->after : s->before)[i]=c;
        if (after) {
            c=memory_read(d,false,base(r[3])+(y*64+x)*bytes,bytes);
            s->copy[i]=bytes==2 ? render3d_expand565(c) : c;
            s->linear[i]=memory_read(d,false,base(r[0])+(y*64+x)*bytes,bytes);
        }
    }
    if (!e && after) e=tile(d,r[1]);
    for (unsigned i=0;!e && after && i<4;i++) {
        s->depth[i]=65535-(memory_read(d,true,xy[i][1]*4096+xy[i][0]*2,2)&65535);
    }
    if (saved!=UINT32_MAX) {
        int restored=tile_restore(d,saved);
        if (!restored) d->dirty|=dirty;
        else e=restored;
    }
    if (!e) e=cpu_window(d,start);
    if (!e) s->valid|=after ? 2u : 1u;
    s->status=d->engine->status; s->event=d->engine->event_status;
    return e;
}
/* Observe only the first 64x64 minimum, on the existing idle proof. At most
 * 20 VRAM loads and three tile writes, with the same 1 ms readback bound.
 * Restore the borrowed tile before any command, error return or owner yield.
 * No logging, allocation, shadow mutation or new engine command here. */
static int probe_sample(struct savage3d_device *d,struct render3d_resource *const r[R3D_REFS],const char *stage)
{
    if (d->minimum_round!=1 || !tracing(d) || d->evidence.sample_count>=SAVAGE3D_PROBE_STAGES) return 0;
    if (!d->locked || !d->engine->cpu_safe || d->engine->event_pending || d->engine->quarantined) return -EIO;
    struct savage3d_evidence *v=&d->evidence;
    struct savage3d_probe_sample *s=&v->samples[v->sample_count++];
    s->stage=stage; s->status=d->engine->status; s->event=d->engine->event_status;
    uint64_t start=now_us(d);
    uint32_t saved=mmio_read(d,0x48c40),dirty=d->dirty&SAVAGE3D_DIRTY_TILE;
    int e=saved==UINT32_MAX ? -EIO : 0;
    static const uint8_t xy[SAVAGE3D_PROBE_POINTS][2]={{16,16},{48,12},{12,48},{63,63}};
    for (unsigned i=0;i<4;i++) v->bases[i]=base(r[i]);
    for (unsigned n=0;!e && n<3;n++) {
        struct render3d_resource *target=r[n==0 ? 0 : n==1 ? 3 : 1];
        if (n!=1) {
            e=tile(d,target);
            uint32_t read=mmio_read(d,0x48c40);
            if (n==0) s->tile_color=read; else s->tile_depth=read;
        }
        for (unsigned i=0;!e && i<SAVAGE3D_PROBE_POINTS;i++) {
            unsigned x=xy[i][0],y=xy[i][1];
            if (n==0) {
                s->color[i]=memory_read(d,true,y*8192+x*4,4);
                /* Fixed 64x64 ARGB probe: 32x16-pixel tiles containing
                 * four by two 8x8 subtiles (Mesa 7.7 tileInfo_pro[4],
                 * corroborated by the T23 img23 physical readings).
                 * A 128-byte-row layout reads different pixels inside
                 * each tile; see docs/validation/fx-25-savage-oracle.md. */
                uint32_t off=((y/16)*2+x/32)*2048+
                    ((y%16)/8*4+(x%32)/8)*256+((y%8)*8+x%8)*4;
                s->physical_color[i]=memory_read(d,false,base(target)+off,4);
                if (v->sample_count==1) {
                    uint32_t texture_offset;
                    e=savage3d_mip_offset(r[2],0,i*8,(i&1)*8,&texture_offset);
                    if (!e) v->texture[i]=memory_read(d,false,base(r[2])+texture_offset,4);
                }
            } else if (n==1) s->copy[i]=memory_read(d,false,base(target)+(y*64+x)*4,4);
            else s->depth[i]=memory_read(d,true,y*4096+x*2,2);
        }
        if (!e) s->valid|=1u<<n;
    }
    /* Even a failed tile readback may have changed the register. */
    if (saved!=UINT32_MAX) {
        int restored=tile_restore(d,saved);
        if (!restored) d->dirty|=dirty;
        else e=restored;
    }
    uint64_t elapsed=now_us(d)-start;
    s->us=elapsed>UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed;
    if (!e) e=cpu_window(d,start);
    s->error=e;
    return e;
}
/* fx-t29 (T23 img29: the 256-triangle full-size scene ended in the old
 * single 20 ms budget, cut inside a triangle). The list goes in fenced,
 * completed windows of whole commands; between windows the runtime job
 * yields only the presenter mutex (fbdev_render3d_yield keeps its drawing
 * claim), qualification keeps it like its other engine windows. A window
 * that completes nothing is impossible (its first command always goes); a
 * list needing more than SAVAGE3D_STREAM_WINDOWS is refused, engine idle. */
static void stream_note(struct savage3d_device *d,const struct savage_stream_record *t,bool always)
{
    /* fx-t30 (T23 img30 BOOT.LOG 352): the 640x480 two-window record hid
     * the 1024x768 hang's own stream. A failed stream replaces a kept
     * successful one; the first failure is then final. */
    if (d->stream_gate && (d->stream_final || !always)) return;
    if (!d->stream_gate && !always && d->stream_windows<=1) return;
    if (!d->probing && !d->fullsize_testing && !d->depth24_testing && !d->color565_testing) return;
    d->stream_evidence=*t; d->stream_final=always;
    d->stream_gate=d->probing ? "minimum" : d->depth24_testing ? "d24s8" :
        d->color565_testing ? "rgb565" : "fullsize";
    d->stream_width=d->mode_width; d->stream_height=d->mode_height; d->stream_noted_windows=d->stream_windows;
}
static void stream_yield_hook(void *ctx)
{ struct savage3d_device *d=ctx; d->job_yield(d->memory.ctx); }
/* fx-q3disp: the runtime job's sleep (engine->stream_sleep). */
static int stream_sleep_hook(void *ctx)
{ struct savage3d_device *d=ctx; return d->job_sleep(d->memory.ctx); }
/* fx-gq3: the runtime job's notice (engine->stream_notice). */
static void stream_notice_hook(void *ctx,const char *line,unsigned flush_ms)
{ struct savage3d_device *d=ctx; d->job_notice(d->memory.ctx,line,flush_ms); }
static int draw_stream(struct savage3d_device *d,unsigned total)
{
    unsigned done=0;
    int e=0;
    struct savage_stream_record closed={0};
    d->stream_windows=0;
    d->dirty|=SAVAGE3D_DIRTY_BCI;
    /* fx-t30 review F2: a runtime job yields the presenter in slices once
     * a window's wait has passed 20 ms (claim and accel_inflight kept);
     * qualification keeps its engine windows unyielded as before. */
    bool runtime=d->locked && d->job_yield && !d->probe_checkpoint;
    d->engine->stream_yield=runtime ? stream_yield_hook : 0;
    d->engine->stream_yield_arg=d;
    d->engine->stream_sleep=runtime && d->job_sleep ? stream_sleep_hook : 0;
    d->engine->stream_sleep_arg=d;
    d->engine->stream_notice=runtime && d->job_notice ? stream_notice_hook : 0;   /* fx-gq3 */
    d->engine->stream_notice_arg=d;
    while (!e && done<total) {
        if (slice_expired(d)) { e=-ETIMEDOUT; break; }
        if (d->stream_windows>=SAVAGE3D_STREAM_WINDOWS) { e=-ETIMEDOUT; break; }
        unsigned consumed=0;
        d->stream_windows++;
        e=savage2d_render3d_stream(d->engine,d->commands+done,total-done,&consumed);
        if (!e && !consumed) e=-EIO; /* never: the first command always goes */
        done+=consumed;
        if (!e && done<total && !closed.stage) closed=d->engine->stream;
        if (!e && done<total) {
            if (d->locked && d->job_yield && !d->probe_checkpoint) d->job_yield(d->memory.ctx);
            d->slice_started=now_us(d);
        }
    }
    d->engine->stream_yield=0; d->engine->stream_yield_arg=0;
    d->engine->stream_sleep=0; d->engine->stream_sleep_arg=0;
    d->engine->stream_notice=0; d->engine->stream_notice_arg=0;   /* fx-gq3 */
    /* The failing window, else the first one that closed early. */
    stream_note(d,e || !closed.stage ? &d->engine->stream : &closed,e!=0);
    if (!e) d->packets++;
    /* fx-t30: the last window is fenced and proven complete like the ones
     * before it (fx-t29 decision 2), so the job's 2D packets that follow
     * (the copy, the restore) start a new 20 ms engine window; a fence that
     * legitimately drew for 25 ms (1024x768 index 3) must not make packet()
     * refuse the copy with -ETIMEDOUT. */
    if (!e) d->slice_started=now_us(d);
    return e;
}
/* fx-glperf2 native ring (docs/design/savage-async-submission.md,
 * Decision 2); defined after the Mesa ring functions they share. */
static bool native_eligible(const struct savage3d_device *,struct render3d_resource *const [R3D_REFS]);
static int execute_native(struct savage3d_device *,const struct render3d_request *,struct render3d_resource *const [R3D_REFS]);
static int native_drain(struct savage3d_device *);
static int scanout_native(struct savage3d_device *,const struct render3d_resource *,const struct fb_device *,
                          const struct render3d_window *);
static int sample_attachments(struct savage3d_device *,const struct render3d_resource *);
static int execute(void *device,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    struct savage3d_device *d=device;
    int e=validate(d,q,r); if (e) return e; /* no write on invalid extents */
    if (!d->locked || (!d->qualified && !d->probing) || d->lost || d->refused) return -ENODEV;
    /* fx-glperf2: a resident runtime job is one batch on the retained ring;
     * anything else first drains it and runs synchronously as before. */
    if (native_eligible(d,r)) return execute_native(d,q,r);
    e=native_drain(d); if (e) return e;
    d->slice_started=now_us(d);
    struct savage3d_saved_state saved;
    uint64_t job_start=d->slice_started,started;
    d->failed_phase=1; e=save_state(d,&saved); if (e) return e;
    hook_job(d,&saved,r);
    evidence_before(d,&saved);
    trace(d,"save",SAVAGE3D_BCI_POWER,saved.power,d->engine->status,job_start,0);
    /* Only triangles need the 3D engine; clears and copies are 2D. */
    d->failed_phase=2;
    if (q->count) {
        uint32_t before=d->engine->status; started=now_us(d);
        e=power_on(d,&saved);
        trace(d,"power",SAVAGE3D_BCI_POWER,d->evidence.power_written ? d->evidence.power_readback : saved.power,
            before,started,e);
    }
    if (!e && !d->probe_transfers) {
        uint32_t before=d->engine->status; started=now_us(d);
        d->readback_until=started+SAVAGE3D_READBACK_US;
        for (unsigned i=0;!e && i<R3D_REFS;i++) if (r[i]) e=upload(d,r[i],q);
        d->readback_until=0;
        trace(d,"upload",0x48c40,0,before,started,e);
    }
    /* CPU transfers are separate bounded work from the engine's unchanged
     * execution window. No command has been submitted by upload(). */
    d->slice_started=now_us(d);
    if (!e) e=probe_sample(d,r,"before_clear");
    if (!e) d->failed_phase=3;
    if (!e) {
        uint32_t before=d->engine->status; started=now_us(d);
        uint32_t mask=sweeping(d) && (d->sweep_options&SWEEP_RGB_MASK) ? 0x00ffffffu : UINT32_MAX;
        if (sweeping(d)) d->evidence.sweep[d->sweep_active-1].mask=mask;
        e=setreg(d,0xd7,mask);
        trace(d,"write_mask",0x960100d7u,2,before,started,e);
    }
    if (!e && (q->flags&R3D_CLEAR_COLOR)) {
        uint32_t before=d->engine->status; started=now_us(d);
        e=clear_resource(d,r[0],q->clear_color,q);
        trace(d,"clear_color",0x4bcc8c00u,6,before,started,e);
    }
    if (!e && (q->flags&(R3D_CLEAR_DEPTH|R3D_CLEAR_STENCIL))) {
        uint32_t before=d->engine->status; started=now_us(d);
        e=clear_depth_stencil(d,q,r[1]);
        trace(d,"clear_depth",0x4bcc8c00u,6,before,started,e);
    }
    if (!e) e=probe_sample(d,r,"after_clear");
    if (!e) d->failed_phase=4;
    if (!e && q->count) {
        uint32_t before=d->engine->status; started=now_us(d);
        e=state(d,q,r);
        trace(d,"state",0x96010000u|selectors[0],17,before,started,e);
        unsigned total=0;
        for (unsigned first=0;!e && first<q->count;first+=3) {
            unsigned count=0;
            e=draw_packet(q,r[1] && r[1]->kind==R3D_D24S8 ? 16777215u : 65535u,first,d->commands+total,&count); total+=count;
        }
        if (!e && tracing(d) && total==22) {
            memcpy(d->evidence.vertex,d->commands,sizeof(d->evidence.vertex));
            d->evidence.vertex_count=22;
            memcpy(d->evidence.minimum_draw,d->commands,22*4);
            d->evidence.minimum_draw_valid=true;
        }
        before=d->engine->status; started=now_us(d);
        if (!e && q->count<=3) e=packet(d,d->commands,total);
        else if (!e) e=draw_stream(d,total);
        trace(d,"draw",d->commands[0],total,before,started,e);
        if (!e) d->triangles+=q->count/3;
    }
    if (!e) e=probe_sample(d,r,"after_draw");
    if (!e) e=sweep_sample(d,r,false);
    if (!e) d->failed_phase=5;
    if (!e && (q->flags&R3D_COPY)) {
        uint32_t before=d->engine->status; started=now_us(d);
        e=copy_resource(d,r[0],base(r[3]),descriptor(r[3],false),0); if (!e) d->copies++;
        trace(d,"copy",0x4bcc0900u,9,before,started,e);
        if (!e) e=probe_sample(d,r,"after_copy");
        if (!e) e=sweep_sample(d,r,true);
        /* One sampled guard check per presented frame (see guards_sample). */
        for (unsigned i=0;!e && !d->probe_transfers && i<R3D_REFS;i++) if (r[i]) e=guards_sample(d,r[i]);
    }
    /* No readback here (f7-15 lead decision): attachments stay resident in
     * VRAM; render3d marks their shadows stale and downloads one only when
     * the CPU needs its pixels (READ, a scalar job, a CPU presentation). */
    /* fx-savage3d2: whatever failed, give back every shared register this
     * job changed once the engine is proven idle (a completed event, or no
     * command at all). Never write again without that proof; a job that
     * cannot restore stays dirty and its loss charges the 2D engine. */
    int restored=0;
    if (d->dirty && d->engine->cpu_safe && !d->engine->event_pending && !d->engine->quarantined) {
        uint32_t phase=d->failed_phase;
        d->slice_started=now_us(d);
        d->failed_phase=6;
        restored=restore_state(d,&saved);
        if (!restored) d->failed_phase=phase;
    }
    if (tracing(d)) {
        d->evidence.job_done=true;
        d->evidence.job_us=now_us(d)-job_start;
        d->evidence.power_left=d->dirty&SAVAGE3D_DIRTY_POWER;
        d->evidence.power_restored=mmio_read(d,SAVAGE3D_BCI_POWER);
    }
    /* fx-t29: keep what this job borrowed when it ended under the 3D-only
     * containment; savage3d_pending_restore gives it back later. */
    if (d->dirty && savage2d_render3d_contained(d->engine)) {
        d->pending_tile=saved.tile; d->pending_power=saved.power; d->pending_valid=true;
    }
    hook_job(d,0,0);
    if (restored) { quarantine(d); return restored; }
    if (!e) d->failed_phase=0;
    return e;
}
/* Authorized 1:1 native presentation. Use the same EXA destination
 * PBD, source SBD copy as offscreen COPY. The current framebuffer supplies
 * the linear destination stride, never the old scanout mode. */
/* fx-q3mesa3: the Mesa lease presentation checks the copied front buffer's
 * guard pages with the per-frame sample (16 words per page, both pages:
 * 32 uncached reads instead of 2048). The scanout destination ends where the
 * private heap begins (front guard side 0 is heap_first when the leased
 * mode fills the framebuffer), so a destination overrun reaches the first
 * sampled word of that page; the whole pages are checked at open/close. */
static int sampled_guards(struct savage3d_device *d,const struct render3d_resource *r)
{
    for (unsigned side=0;side<2;side++) for (unsigned i=0;i<4096;i+=256) {
        uint32_t off=r->offset+(side ? r->reserved-4096 : 0)+i;
        uint32_t value=memory_read(d,false,off,4);
        if (value!=0xa55ac33cu) { d->expected=0xa55ac33cu; d->actual=value; d->guard_offset=off; return -EIO; }
    }
    return 0;
}
/* The lease and format proof of a presentation: the framebuffer of the
 * device generation this owner was qualified for, the engine's own scanout,
 * the client's pixel format, and a source inside the private heap. */
/* fx-gpuhist round 26: the geometry, lease and generation part of the proof; the pixel layout is the other part. */
static int scanout_geometry(const struct savage3d_device *d,const struct render3d_resource *source,
                            const struct fb_device *fb)
{
    unsigned bytes=pixel_bytes(source);
    if (!d || d->lost || !fb || !fb->present || fb->generation!=d->generation ||
        source->width>fb->width || source->height>fb->height || fb->bpp!=bytes*8 ||
        fb->pitch%bytes || fb->pitch/bytes>65535 || fb->pitch<fb->width*bytes ||
        (uint64_t)fb->pitch*fb->height>fb->size || fb->size>d->heap.first ||
        !d->engine->fb || fb->phys!=d->engine->fb->phys || !extent(d,source)) return -EOPNOTSUPP;
    return 0;
}
static int scanout_valid(const struct savage3d_device *d,const struct render3d_resource *source,
                         const struct fb_device *fb)
{
    unsigned bytes=pixel_bytes(source);
    if (scanout_geometry(d,source,fb) ||
        fb->green_size!=(bytes==2 ? 6 : 8) || fb->green_pos!=(bytes==2 ? 5 : 8) ||
        fb->red_size!=(bytes==2 ? 5 : 8) || fb->red_pos!=(bytes==2 ? 11 : 16) ||
        fb->blue_size!=(bytes==2 ? 5 : 8) || fb->blue_pos) return -EOPNOTSUPP;
    return 0;
}
static int scanout_checked(struct savage3d_device *d,const struct render3d_resource *source,
                           const struct fb_device *fb,bool sampled)
{
    unsigned bytes=pixel_bytes(source);
    if (!d || !d->locked || scanout_valid(d,source,fb)) return -EOPNOTSUPP;
    struct savage3d_saved_state saved;
    d->slice_started=d->engine->io.now_us(d->engine->io.ctx);
    int e=save_state(d,&saved); if (e) return e;
    e=setreg(d,0xd7,UINT32_MAX);
    uint32_t bd=0x10000000u|(fb->bpp<<16)|(fb->pitch/bytes);
    unsigned ox=(fb->width-source->width)/2,oy=(fb->height-source->height)/2;
    if (!e && (ox || oy || fb->width!=source->width || fb->height!=source->height)) {
        uint32_t border[]={0x4bcc8c00u,0,bd,0,0,(fb->height<<16)|fb->width};
        e=packet(d,border,6);
    }
    if (!e) e=copy_resource(d,source,0,bd,(oy<<16)|ox);
    if (!e) {
        d->copies++; d->scanouts++;
        struct render3d_resource checked=*source;
        e=sampled ? sampled_guards(d,&checked) : guards(d,&checked,false);
    }
    if (d->dirty && d->engine->cpu_safe && !d->engine->event_pending && !d->engine->quarantined) {
        d->slice_started=d->engine->io.now_us(d->engine->io.ctx);
        int restored=restore_state(d,&saved);
        if (restored) { quarantine(d); return restored; }
    }
    return e;
}
/* fx-glperf: the native presentation samples its source's guard pages like
 * the Mesa lease presentation (fx-q3mesa3), instead of 2048 uncached reads
 * per frame. The scanout copy only reads the source; its destination ends
 * at heap_first, where the first resource's front guard page starts, so a
 * destination overrun reaches a sampled word. Full guard pages are still
 * checked by every download (read_resource). */
/* fx-glperf2: the guard sample of every presented frame covers each
 * resident attachment of the presenting service (the COPY job that used to
 * sample them is now deferred, render3d.c). On the retained ring the
 * presentation queues its copy behind the frame (scanout_native). */
static int scanout(void *owner,const struct render3d_resource *source,const struct fb_device *fb)
{
    struct savage3d_device *d=owner;
    if (!d || !d->locked) return -EOPNOTSUPP;
    if (native_eligible(d,0)) return scanout_native(d,source,fb,0);
    int e=native_drain(d); if (e) return e;
    e=scanout_checked(d,source,fb,true);
    if (!e) e=sample_attachments(d,source);
    return e;
}
/* fx-glwindow: every box inside the framebuffer and inside the source
 * placed at the window origin (the copy reads and writes nowhere else). */
static bool window_boxes_valid(const struct render3d_window *w,const struct render3d_resource *source,
                               const struct fb_device *fb)
{
    for (unsigned i=0;i<w->count;i++) {
        int64_t x1=w->box[i].x1, y1=w->box[i].y1, x2=w->box[i].x2, y2=w->box[i].y2;
        if (x1<0 || y1<0 || x1>=x2 || y1>=y2 || x2>fb->width || y2>fb->height ||
            x1<w->x || y1<w->y || x2-w->x>source->width || y2-w->y>source->height) return false;
    }
    return true;
}
/* fx-glwindow: the windowed swap. The X.Org DRI1 model (Mesa 7.11.2
 * savageSwapBuffers queues SAVAGE_CMD_SWAP with the drawable's cliprects;
 * Linux v6.1 savage_dispatch_swap emits one ROP 0xCC rectangle copy per
 * box from the back buffer to the front): the completed colour target is
 * copied to the framebuffer box by box at the window's position. No border
 * fill (the desktop owns every pixel outside the boxes); the same register
 * save/restore and sampled guards as the full-screen scanout_checked (the
 * Mesa client's synchronous windowed swap calls it directly). */
static int scanout_window_checked(struct savage3d_device *d,const struct render3d_resource *source,
                                  const struct fb_device *fb,const struct render3d_window *w)
{
    unsigned bytes=pixel_bytes(source);
    if (!d || !d->locked || scanout_valid(d,source,fb) || !w || w->count>R3D_WINDOW_BOXES) return -EOPNOTSUPP;
    if (!window_boxes_valid(w,source,fb)) return -EINVAL;
    struct savage3d_saved_state saved;
    d->slice_started=d->engine->io.now_us(d->engine->io.ctx);
    int e=save_state(d,&saved); if (e) return e;
    e=setreg(d,0xd7,UINT32_MAX);
    uint32_t bd=0x10000000u|(fb->bpp<<16)|(fb->pitch/bytes);
    for (unsigned i=0;i<w->count && !e;i++) {
        uint32_t x=(uint32_t)w->box[i].x1, y=(uint32_t)w->box[i].y1;
        uint32_t width=(uint32_t)(w->box[i].x2-w->box[i].x1), height=(uint32_t)(w->box[i].y2-w->box[i].y1);
        e=copy_area(d,source,0,bd,((y-(uint32_t)w->y)<<16)|(x-(uint32_t)w->x),(y<<16)|x,(height<<16)|width);
        if (!e) d->window_copies++;
    }
    if (!e) {
        d->copies++; d->scanouts++;
        struct render3d_resource checked=*source;
        e=sampled_guards(d,&checked);
    }
    if (d->dirty && d->engine->cpu_safe && !d->engine->event_pending && !d->engine->quarantined) {
        d->slice_started=d->engine->io.now_us(d->engine->io.ctx);
        int restored=restore_state(d,&saved);
        if (restored) { quarantine(d); return restored; }
    }
    return e;
}
/* fx-glwindow with fx-glperf2: the render3d windowed swap takes the lease
 * scanout's route. On the retained ring (present_overlap) its per-box copies
 * are queued behind the frame and waited for (scanout_native); otherwise the
 * ring is drained and the boxes are copied synchronously. Either way every
 * resident attachment's guards are sampled (the deferred COPY job no longer
 * samples them). */
static int scanout_window(void *owner,const struct render3d_resource *source,const struct fb_device *fb,
                          const struct render3d_window *w)
{
    struct savage3d_device *d=owner;
    if (!d || !d->locked) return -EOPNOTSUPP;
    if (native_eligible(d,0)) return scanout_native(d,source,fb,w);
    int e=native_drain(d); if (e) return e;
    e=scanout_window_checked(d,source,fb,w);
    if (!e) e=sample_attachments(d,source);
    return e;
}
/* On-demand download of one resident attachment into its canonical shadow
 * (render3d sync, inside enter/leave on proven-idle engines). Only the tile
 * register is borrowed, restored and verified at the end; the job
 * keeps its drawing claim across the presenter yields between windows, so
 * no other register user can observe them. One absolute deadline. */
static int download(void *device,struct render3d_resource *r)
{
    struct savage3d_device *d=device;
    if (!d || !d->locked || d->lost || !r || !r->hardware || !r->resident || r->kind==R3D_TEXTURE ||
        !extent(d,r)) return -EINVAL;
    int drained=native_drain(d); if (drained) return drained; /* fx-glperf2: CPU access drains */
    if (!d->engine->cpu_safe || d->engine->event_pending) return -EINVAL;
    struct savage_io *io=&d->engine->io;
    uint32_t saved_tile=mmio_read(d,0x48c40);
    if (saved_tile==UINT32_MAX) return -EIO;
    d->failed_phase=8;
    d->readback_until=io->now_us(io->ctx)+SAVAGE3D_READBACK_US;
    int e=read_resource(d,r);
    d->readback_until=0;
    if (tile_restore(d,saved_tile)) { quarantine(d); return -EIO; }
    if (!e) { d->failed_phase=0; d->downloads++; d->download_pixels+=r->width*r->height; }
    else if (e==-EAGAIN) d->failed_phase=0; /* a resumable slice, not a fault */
    return e;
}
static bool qualified(void *device,uint32_t generation)
{
    struct savage3d_device *d=device;
    return d && d->qualified && !d->lost && d->generation==generation && d->engine && d->engine->chip==SAVAGE_SUPER &&
        d->engine->active && !d->engine->quarantined && d->engine->render3d_qualified;
}
/* fx-savagefam: the Mesa/DRM helpers below serve every chip the X.Org DDX
 * runs DRI on (docs/design/savage-family-3d.md section 3); the native
 * encoder and probe (qualified above) stay the SuperSavage's. */
static bool mesa_qualified(const struct savage3d_device *d,uint32_t generation)
{
    return d && d->qualified && !d->lost && d->generation==generation && d->engine &&
        savage_family_dri(d->engine->chip) && d->engine->active && !d->engine->quarantined &&
        d->engine->render3d_qualified;
}
/* The source descriptor of a private tiled colour plane: the tile format
 * Linux savage_do_init_bci gives the 3D buffers on this chip (TILE_DEST on
 * the SuperSavage, the value used before; TILE_16BPP/32BPP through the
 * Savage4). */
static uint32_t mesa_descriptor(const struct savage3d_device *d,const struct render3d_resource *r)
{
    unsigned bytes=pixel_bytes(r);
    uint32_t stride=((r->width*bytes+127)&~127u)/bytes;
    return 0x10000000u|(savage_family_bd_tile(d->engine->chip,bytes*8u)<<24)|(bytes*8u<<16)|stride;
}
static int enter(void *device)
{
    struct savage3d_device *d=device;
    if (!d || d->locked || d->lost || !d->memory.enter) return -EBUSY;
    int e=d->memory.enter(d->memory.ctx,d->generation);
    if (!e) d->locked=true;
    return e;
}
static void leave(void *device)
{
    struct savage3d_device *d=device;
    d->locked=false; d->memory.leave(d->memory.ctx);
}
static int idle(void *device)
{
    struct savage3d_device *d=device;
    /* fx-glperf2: a native job completes when its batch is posted; the
     * retained claim owns completion, deadlines and containment. */
    if (d->mesa_active && d->native_ring)
        return d->engine->active && !d->engine->quarantined && !d->lost ? 0 : -EIO;
    return d->engine->cpu_safe && !d->engine->quarantined ? 0 : -EIO;
}
/* The 2D owner (owner.c) hides its cursor before release and records the
 * quarantine; host backend fixtures that model only the engine omit it. */
extern void savage2d_render3d_fault(struct savage2d *,bool locked) __attribute__((weak));
/* fx-savage3d2 (T23 e53ffd38: a phase-2 failure with writes=0 quarantined
 * the 2D BCI path for the boot and, through the retained 3D marker, for the
 * next boots). The 2D engine is charged only when the shared engine is not
 * proven intact: a shared register still changed (dirty), an engine write
 * outside its attachment (guard), no idle proof, or an existing 2D
 * quarantine. Otherwise 3D alone is refused (qualification) or lost
 * (runtime), and the 2D engine keeps the state the job began with. */
static bool contained(const struct savage3d_device *d)
{
    const struct savage2d *s=d->engine;
    return render3d_contained(d->dirty,d->guard_offset!=0,
        s->active && !s->quarantined && s->cpu_safe && !s->event_pending);
}
/* fx-t26: the 2D owner reset the engine after this owner's command never
 * completed and proved it idle again (render3d_hang), and the job gave back
 * every register it borrowed with no guard damage: nothing of it can still
 * write and nothing it changed is left. The 2D engine stays quarantined
 * until its bounded recovery re-initialises it. */
static bool reset_contained(const struct savage3d_device *d)
{
    const struct savage2d *s=d->engine;
    return s->render3d_hang && s->render3d_reset && s->cpu_safe && !s->event_pending &&
        !d->dirty && !d->guard_offset;
}
static bool qualifying(const struct savage3d_device *d)
{ return d->probing || d->fullsize_testing || d->depth24_testing || d->color565_testing; }
/* Cancellation at a restored checkpoint is not evidence of broken 3D.
 * Never exempt a dirty register, damaged guard or unproven writer. */
static bool cancelled_safe(const struct savage3d_device *d,int error)
{ return error==-EINTR && contained(d); }
static void quarantine(void *device)
{
    struct savage3d_device *d=device;
    if (!d || d->lost || d->refused) return;
    bool optional=d->fullsize_testing || d->depth24_testing || d->color565_testing;
    /* Optional admission cannot revoke an already qualified minimum for
     * a local failure after verified restoration. The caller still returns
     * the gate's error and withholds its new capability. A live writer,
     * dirty shared register or damaged guard fails contained() and keeps
     * the ordinary loss path; runtime and minimum failures are unchanged. */
    if (d->qualified && !d->probing && optional && contained(d)) return;
    /* fx-t26 (lead decision 2026-11-06): a command that never completed.
     * Name the gate once for the owner's single engine_hang record. */
    if (d->engine->render3d_hang && !d->hang_gate) {
        d->hang_gate=d->probing ? "minimum" : d->depth24_testing ? "d24s8" :
            d->color565_testing ? "rgb565" : d->fullsize_testing ? "fullsize" : "runtime";
        d->hang_width=d->mode_width; d->hang_height=d->mode_height;
    }
    /* The reset proved idle and the job gave back what it borrowed: an
     * optional gate's hang never takes the qualified minimum away; it stops
     * the optional gates for this boot and the minimum is re-validated on
     * the re-initialised engine (owner). A qualifying hang is a contained
     * refusal for this boot; a runtime one loses 3D, never charges 2D. */
    bool reset=reset_contained(d);
    if (reset && d->qualified && !d->probing && optional) { d->optional_hang=true; d->contained=true; return; }
    /* fx-t29 (lead decision, review item 6): the reset met only X.Org
     * SavageGEReset's test with the job proven offscreen (savage2d 3D-only
     * containment). An optional failure never removes the qualified
     * minimum: keep it pending the 2D recovery and a re-run minimum. */
    bool ge=savage2d_render3d_contained(d->engine) && !d->guard_offset &&
        !(d->dirty&SAVAGE3D_DIRTY_DIAGNOSTIC) &&
        (d->pending_valid || !(d->dirty&(SAVAGE3D_DIRTY_TILE|SAVAGE3D_DIRTY_POWER)));
    if (ge && d->qualified && !d->probing && optional) {
        d->optional_hang=d->ge_pending=true; d->contained=true; return;
    }
    d->qualified=d->fullsize_qualified=d->perspective_qualified=false;
    d->depth24_qualified=d->color565_qualified=false;
    d->engine->render3d_qualified=false;
    d->contained=contained(d) || reset;
    enum render3d_fault fault=render3d_fault_decide(d->contained,qualifying(d));
    if (fault==R3D_FAULT_REFUSED) { d->refused=true; return; }
    d->lost=true;
    if (fault==R3D_FAULT_CHARGED) {
        if (savage2d_render3d_fault) savage2d_render3d_fault(d->engine,d->locked);
        else {
            d->engine->quarantined=true; d->engine->active=false;
            d->engine->reason="render3d_fault";
            if (d->engine->io.fault) d->engine->io.fault(d->engine->io.ctx);
        }
    }
    if (d->lost_notify) d->lost_notify(d->memory.ctx);
}
/* A qualification owns disjoint offscreen extents and pins their generation.
 * Linear texture/guard transfers need no shared register. Alias reads borrow
 * only AGD/tile registers for <=128 pixels, then restore before a CPU yield.
 * No scalar work, allocation, persistence or logging runs under presenter. */
static int probe_enter(struct savage3d_device *d)
{
    for (unsigned attempt=0;attempt<4096;attempt++) {
        int e=enter(d);
        if (e!=-EBUSY || !d->probe_checkpoint) return e;
        e=probe_checkpoint(d); if (e) return e;
    }
    return -ETIMEDOUT;
}
/* Paced qualification reads linear VRAM without engine ownership; a
 * trusted unpaced caller (no checkpoint) holds it for every window. */
static int probe_guards(struct savage3d_device *d,struct render3d_resource *r)
{
    if (d->probe_checkpoint) return guards(d,r,false);
    int e=probe_enter(d); if (e) return e;
    e=guards(d,r,false);
    leave(d);
    return e;
}
static int probe_read(struct savage3d_device *d,struct render3d_resource *r)
{
    if (r->kind==R3D_TEXTURE) return probe_guards(d,r);
    bool alias=aliased(r),lock=alias || !d->probe_checkpoint;
    struct savage3d_probe_work *work=&d->probe_work;
    for (work->row=0;work->row<r->height;work->row++) {
        unsigned y=work->row;
        if (d->fullsize_testing && y%16 && y!=r->height-1) continue;
        for (work->column=0;work->column<r->width;work->column+=128) {
            unsigned first=work->column;
            int e=probe_checkpoint(d); if (e) return e;
            uint32_t saved_tile=0;
            if (lock) { e=probe_enter(d); if (e) return e; }
            if (alias) {
                saved_tile=mmio_read(d,0x48c40);
                e=saved_tile==UINT32_MAX ? -EIO : tile(d,r);
            }
            uint64_t start=d->engine->io.now_us(d->engine->io.ctx);
            unsigned end=first+128; if (end>r->width) end=r->width;
            for (unsigned x=first;!e && x<end;x++) read_pixel(d,r,x,y);
            if (!e) e=cpu_window(d,start);
            if (alias && (d->dirty&SAVAGE3D_DIRTY_TILE) && tile_restore(d,saved_tile)) { quarantine(d); e=-EIO; }
            if (lock) leave(d);
            if (e) return e;
            e=probe_work_pause(d); if (e) return e;
        }
    }
    return probe_guards(d,r);
}
/* First use of a qualification attachment: a complete engine clear (both
 * D24/S8 components, every stencil bit) or the copy; never a CPU upload. */
static bool initialized_by(const struct render3d_request *q,const struct render3d_resource *r)
{
    /* fx-q3-savage: a scissored clear leaves the pixels outside its box. */
    if ((q->flags&R3D_SCISSOR) && r->kind!=R3D_LINEAR_COLOR && r->kind!=R3D_LINEAR565 &&
        (q->scissor.x || q->scissor.y || q->scissor.width<r->width || q->scissor.height<r->height)) return false;
    switch (r->kind) {
    case R3D_COLOR: case R3D_COLOR565: return q->flags&R3D_CLEAR_COLOR;
    case R3D_D16: return q->flags&R3D_CLEAR_DEPTH;
    case R3D_D24S8: return (q->flags&(R3D_CLEAR_DEPTH|R3D_CLEAR_STENCIL))==(R3D_CLEAR_DEPTH|R3D_CLEAR_STENCIL) &&
        q->stencil.write_mask==255;
    default: return q->flags&R3D_COPY;
    }
}
static int probe_draw(struct savage3d_device *d,const struct render3d_request *q,
                      struct render3d_resource *const r[R3D_REFS])
{
    int e=probe_checkpoint(d); if (e) return e;
    uint64_t cost=probe_clock(d);
    if (d->probe_checkpoint) {
        /* First use clears complete color/depth targets and overwrites copy.
         * Later phases preserve resident attachments. No CPU target upload. */
        for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) {
            if (r[i]->kind==R3D_TEXTURE) e=upload(d,r[i],0);
            else if (r[i]->resident) e=guards(d,r[i],false);
            else {
                if (!initialized_by(q,r[i])) { d->probe_cost[1]+=probe_clock(d)-cost; return -EINVAL; }
                e=guards(d,r[i],true);
                if (!e) r[i]->resident=true;
            }
            if (e) { d->probe_cost[1]+=probe_clock(d)-cost; if (e!=-ETIMEDOUT && !cancelled_safe(d,e)) quarantine(d); return e; }
        }
        d->engine->io.drain(d->engine->io.ctx);

    }
    d->probe_cost[1]+=probe_clock(d)-cost;
    /* fx-t30 review F1: the wait for engine ownership (a drawing claim or
     * display batch held while a game starts; probe_enter retries through
     * the checkpoint, whose yields can last 86 ms each) is charged to its
     * own counter, never to the engine windows that bound the cached
     * re-validation (probe_cost[2]). */
    cost=probe_clock(d);
    e=probe_enter(d);
    d->probe_cost[5]+=probe_clock(d)-cost;
    if (e) return e;
    cost=probe_clock(d);
    d->probe_transfers=d->probe_checkpoint!=0;
    uint64_t start=d->engine->io.now_us(d->engine->io.ctx);
    e=execute(d,q,r);
    if (d->fullsize_testing) d->fullsize_us+=d->engine->io.now_us(d->engine->io.ctx)-start;
    d->probe_transfers=false;
    /* -ENXIO: unreadable state before any write (Mach64 policy as well). */
    if (e && e!=-ENXIO && !cancelled_safe(d,e) && (e!=-ETIMEDOUT || idle(d))) quarantine(d);
    leave(d);
    /* fx-t26: a reset-contained hang is kept only if no engine write left
     * the job's attachments: every guard page is read back now, outside
     * engine ownership and before the owner releases anything. */
    if (e && d->hang_gate && d->contained && (d->optional_hang || d->refused))
        for (unsigned i=0;i<R3D_REFS;i++) if (r[i] && r[i]->resident && guards_verify(d,r[i])) {
            d->optional_hang=d->refused=d->contained=false; d->ge_pending=false;
            quarantine(d);
            break;
        }
    d->probe_cost[2]+=probe_clock(d)-cost;
    cost=probe_clock(d);
    /* execute leaves attachments in VRAM; every qualification compares the
     * restored-window readback, paced or not (trusted unpaced callers). */
    if (!e) {
        d->failed_phase=8;
        /* The failed-minimum sweep already sampled its four points under
         * the completion proof. Keep complete guards, but avoid 40 KiB of
         * pixel reads per job and hundreds of extra owner yields.
         * Admission still downloads and compares its ordinary shadows. */
        if (d->fullsize_testing) e=probe_work_begin(d,SAVAGE3D_PROBE_READ);
        for (unsigned i=0;i<R3D_REFS && !e;i++) if (r[i]) {
            d->probe_work.resource=i;
            e=sweeping(d) ? probe_guards(d,r[i]) : probe_read(d,r[i]);
        }
        if (d->fullsize_testing) e=probe_work_end(d,e);
        if (e && e!=-ETIMEDOUT && e!=-EBUSY && !cancelled_safe(d,e)) quarantine(d);
    }
    d->probe_cost[3]+=probe_clock(d)-cost;
    if (!e) e=probe_checkpoint(d);
    return e;
}
extern int savage3d_owner_prepare(uint32_t) __attribute__((weak));
extern int savage3d_owner_attach(struct render3d_service *,const struct render3d_host *,uint32_t) __attribute__((weak));
extern bool savage3d_owner_admission_pending(uint32_t) __attribute__((weak));
static void native_sync(struct savage3d_device *);
static void detach(struct render3d_service *s,void *owner)
{
    struct savage3d_device *d=owner;
    native_sync(d);
    if (d && d->consumer==s) {
        d->consumer=0;
        if (d->detach_owner) d->detach_owner(d);
    }
}
static int reserve_context(void *owner)
{
    struct savage3d_device *d=owner;
    return d && d->reserve ? d->reserve(d) : 0;
}
static void unreserve_context(void *owner)
{
    struct savage3d_device *d=owner;
    native_sync(d); /* fx-glperf2: the heap is returned idle and restored */
    if (d && d->unreserve) d->unreserve(d);
}
static void query_caps(void *owner,struct ciuki_r3d_caps *out)
{
    const struct savage3d_device *d=owner;
    *out=*savage3d_backend()->capabilities;
    if (d && d->color565_qualified && !d->lost) out->color_formats|=CIUKI_R3D_RGB565;
    if (d && d->depth24_qualified && !d->lost) {
        out->depth_formats|=CIUKI_R3D_D24S8;
        /* fx-t31 review: the polygon-offset unit r of the D24S8 target
         * (OpenGL 1.1 section 4.1.4: "the minimum resolvable difference")
         * is the largest truncation step of the stored word, 2^(24-16):
         * glPolygonOffset units are scaled by it so decals and marks
         * (Quake III -1,-2; Half-Life) separate near the camera too. */
        out->polygon_offset=1u<<(24-SAVAGE3D_D24_SIGNIFICANT_BITS);
    } else out->features&=~(R3D_STENCIL_TEST|R3D_CLEAR_STENCIL);
    if (d && d->fullsize_qualified && !d->lost) {
        out->max_size=d->mode_width>d->mode_height ? d->mode_width : d->mode_height;
        out->max_width=d->mode_width; out->max_height=d->mode_height;
        out->max_vertices=R3D_VERTICES;
        out->max_pixel_work=4*d->mode_width*d->mode_height;
        out->sampling_features=CIUKI_R3D_AFFINE_EXACT;
        if (d->perspective_qualified) {
            out->sampling_features|=CIUKI_R3D_PROJECTIVE_BILINEAR;
            out->max_texture_size=savage3d_texture_limit(texture_pool_bytes((void *)d)); out->blend_factors=1023;
            /* Owner decision 2026-11-10 (AGENTS.md Driver method): without the
             * oracle gate the chip draws what Mesa's savage driver sends. */
            if (!savage3d_precision_gate) out->sampling_features|=CIUKI_R3D_TRUSTED_SAMPLING;
        }
    }
}
static uint32_t texture_pool_bytes(void *owner)
{
    const struct savage3d_device *d=owner;
    return d && d->texture_bytes ? d->texture_bytes : SAVAGE3D_TEXTURE_MIN;
}
static int backend_enter(void *);
static void backend_leave(void *);
static int present_copy(void *,const struct render3d_resource *,struct render3d_resource *);
static int capture(void *,struct render3d_resource *);
static int maintain(void *);
extern const struct drm_driver savage_mesa_drm_driver __attribute__((weak));
/* fx-savagefam: the DRM client path admits every DRI chip (mesa_qualified);
 * native contexts keep qualified (the SuperSavage's encoder). */
static bool drm_qualified(void *device,uint32_t generation)
{ return mesa_qualified(device,generation); }
const struct render3d_backend *savage3d_backend(void)
{
    static const struct ciuki_r3d_caps capabilities={
        .version=CIUKI_R3D_VERSION,.features=R3D_WIRE_FEATURES,.max_size=64,
        .max_vertices=3,.texture_units=2,.max_texture_size=64,
        .depth_formats=CIUKI_R3D_D16,.color_formats=CIUKI_R3D_ARGB8888,
        .texture_formats=63,.depth_functions=255,.alpha_functions=255,
        .blend_factors=15,.combine_modes=15,.filters=31,.max_pixel_work=4096};
    static const struct render3d_backend backend={.drm=&savage_mesa_drm_driver,.features=R3D_WIRE_FEATURES,.qualified=qualified,
        .drm_qualified=drm_qualified,
        .layout=layout,.validate=validate,.enter=backend_enter,.leave=backend_leave,.execute=execute,
        .idle=idle,.quarantine=quarantine,.attach=savage3d_owner_attach,.max_size=64,.detach=detach,
        .texture_pool_bytes=texture_pool_bytes,.capabilities=&capabilities,.query_caps=query_caps,
        .resident_bytes=(sizeof(struct savage3d_device)+4095u)&~4095u,
        .reserve=reserve_context,.unreserve=unreserve_context,.prepare=savage3d_owner_prepare,.admission_pending=savage3d_owner_admission_pending,
        .scanout=scanout,.scanout_window=scanout_window,
        .download=download,.present_copy=present_copy,.capture=capture,.maintain=maintain};
    return &backend;
}

/* Constant probe texels do not need a UV/LOD search. Apply the measured
 * Savage scalar/full-size RGB bound, never to COPY equality or cleared pixels. */
static bool probe_color_matches(uint32_t actual,uint32_t expected)
{
    for (unsigned shift=0;shift<24;shift+=8) {
        unsigned a=actual>>shift&255,b=expected>>shift&255;
        if (a+SAVAGE3D_COLOR_ERROR<b || a>b+SAVAGE3D_COLOR_ERROR) return false;
    }
    return true;
}
/* Preserve the independent samples and a bit for every failed predicate.
 * expected/actual names the first failure, never an overwritten copy value. */
static int minimum_result(struct savage3d_device *d,struct render3d_resource *const r[R3D_REFS],unsigned round)
{
    struct savage3d_probe_result *s=&d->evidence.results[round-1];
    *s=(struct savage3d_probe_result){.valid=true,
        .color=((uint32_t *)r[0]->shadow)[16*64+16]&0xffffffu,
        .copy=((uint32_t *)r[3]->shadow)[16*64+16]&0xffffffu,
        .depth=((uint16_t *)r[1]->shadow)[16*64+16],
        .edge=((uint32_t *)r[0]->shadow)[12*64+48]&0xffffffu,
        .outside_color=((uint32_t *)r[0]->shadow)[63*64+63]&0xffffffu,
        .outside_depth=((uint16_t *)r[1]->shadow)[63*64+63]};
    uint32_t expected=round==3 ? 0x291722u : 0x4080c0u;
    bool color_valid=probe_color_matches(s->color,expected);
    if (!color_valid)
        s->failures|=round==3 ? SAVAGE3D_CHECK_GOURAUD : SAVAGE3D_CHECK_COLOR;
    if (round!=3 && (!probe_color_matches(s->copy,expected) ||
        (color_valid && s->copy!=s->color))) s->failures|=SAVAGE3D_CHECK_COPY;
    if (s->depth<16383 || s->depth>16385) s->failures|=SAVAGE3D_CHECK_DEPTH;
    if (round==1 && !probe_color_matches(s->edge,0xc04080u)) s->failures|=SAVAGE3D_CHECK_EDGE;
    if (s->outside_color) s->failures|=SAVAGE3D_CHECK_OUTSIDE_COLOR;
    if (s->outside_depth!=65535) s->failures|=SAVAGE3D_CHECK_OUTSIDE_DEPTH;
    for (unsigned i=0;i<64*64;i++) {
        uint32_t color=((uint32_t *)r[0]->shadow)[i]&0xffffffu,copy=((uint32_t *)r[3]->shadow)[i]&0xffffffu;
        if (color==copy) continue;
        s->failures|=SAVAGE3D_CHECK_FULL_COPY;
        /* Keep a useful pair even if the center pixel happens to match. */
        if (!(s->failures&~SAVAGE3D_CHECK_FULL_COPY)) { d->expected=color; d->actual=copy; }
        break;
    }
    if (!s->failures) return 0;
    if (s->failures&(SAVAGE3D_CHECK_COLOR|SAVAGE3D_CHECK_GOURAUD)) { d->expected=expected; d->actual=s->color; }
    else if (s->failures&SAVAGE3D_CHECK_COPY) { d->expected=color_valid ? s->color : expected; d->actual=s->copy; }
    else if (s->failures&SAVAGE3D_CHECK_DEPTH) { d->expected=16384; d->actual=s->depth; }
    else if (s->failures&SAVAGE3D_CHECK_EDGE) { d->expected=0xc04080u; d->actual=s->edge; }
    else if (s->failures&SAVAGE3D_CHECK_OUTSIDE_COLOR) { d->expected=0; d->actual=s->outside_color; }
    else if (s->failures&SAVAGE3D_CHECK_OUTSIDE_DEPTH) { d->expected=65535; d->actual=s->outside_depth; }
    return savage3d_precision_gate ? -EIO : 0;
}
static uint32_t sweep_pattern(unsigned x,unsigned y)
{ return 0xff000000u|((16+x)<<16)|((32+y)<<8)|(64+(x^y)); }
static int sweep_seed(struct savage3d_device *d,struct render3d_resource *r,bool linear)
{
    int e=probe_checkpoint(d); if (e) return e;
    for (unsigned y=0;y<64;y++) for (unsigned x=0;x<64;x++)
        ((uint32_t *)r->shadow)[y*64+x]=sweep_pattern(x,y);
    r->resident=false;
    if (d->probe_checkpoint) e=guards(d,r,true);
    else {
        e=probe_enter(d); if (e) return e;
        e=guards(d,r,true); leave(d);
    }
    /* Both layouts occupy the same owned 16 KiB payload. Like probe_read,
     * borrow the tile for one 64-pixel row, at most 1 ms, then restore it
     * before yielding. No runtime-sized 200 ms upload under this claim. */
    for (unsigned y=0;!e && y<64;y++) {
        e=probe_checkpoint(d); if (e) break;
        e=probe_enter(d); if (e) break;
        uint64_t start=now_us(d);
        uint32_t saved=UINT32_MAX;
        if (!d->engine->cpu_safe || d->engine->event_pending) e=-EIO;
        if (!e && !linear) {
            saved=mmio_read(d,0x48c40);
            e=saved==UINT32_MAX ? -EIO : tile(d,r);
        }
        for (unsigned x=0;!e && x<64;x++)
            memory_write(d,!linear,linear ? base(r)+(y*64+x)*4 : y*8192+x*4,sweep_pattern(x,y),4);
        d->engine->io.drain(d->engine->io.ctx);
        if (saved!=UINT32_MAX && tile_restore(d,saved)) { quarantine(d); e=-EIO; }
        if (!e) e=cpu_window(d,start);
        leave(d);
    }
    if (!e) r->resident=true;
    if (!e) e=probe_checkpoint(d);
    return e;
}
/* Once per failed minimum, only on a restored engine. No candidate grants
 * admission or mutates client state. Bounds: 14 cases, at most 14 triangles,
 * the owner's unchanged phase/total deadline and marker-clear reserve.
 * Only the lead-authorized, driver-backed bit-7 exception is tried. No
 * guessed base scaling, Savage4 tile 2/3 on SuperSavage, or nonexistent
 * linear-3D destination mode is programmed. */
static int diagnostic_sweep(struct savage3d_device *d,struct render3d_request *q,
                            struct render3d_resource *const r[R3D_REFS])
{
    struct savage3d_evidence *v=&d->evidence;
    if (v->sweep_ran || !contained(d) || d->lost || d->refused) return 0;
    v->sweep_ran=true;
    static const char *const names[SAVAGE3D_SWEEP_CASES]={
        "texture_modulate", "texture_replace", "vertex_color_z", "vertex_color_no_z",
        "flat_color", "dp_disabled", "rgb_plane_mask", "vertex_alpha",
        "z_then_color", "rgb565", "cpu_dest_read3d", "cpu_linear_copy",
        "dest_bit7", "dither_enabled"};
    uint32_t expected=d->expected,actual=d->actual,phase=d->failed_phase,round=d->minimum_round;
    uint32_t kinds[2]={r[0]->kind,r[3]->kind},sizes[2]={r[0]->reserved,r[3]->reserved};
    bool testing=d->color565_testing;
    int e=0;
    d->diagnosing=true; d->minimum_round=0;
    for (unsigned n=0;n<SAVAGE3D_SWEEP_CASES;n++) {
        e=probe_checkpoint(d); if (e) break;
        struct savage3d_sweep_result *s=&v->sweep[n];
        s->name=names[n]; s->format=n==9 ? 16 : 32;
        v->sweep_count=n+1; d->sweep_active=n+1;
        d->sweep_options=n==5 ? SWEEP_DP_OFF : n==6 ? SWEEP_RGB_MASK : n==11 ? SWEEP_LINEAR_COPY :
            n==12 ? SWEEP_DEST_BIT7 : n==13 ? SWEEP_DITHER : 0;
        uint64_t start=now_us(d);
        memset(&q->state,0,sizeof(q->state));
        q->count=n==11 ? 0 : 3;
        q->flags=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_COPY|R3D_DEPTH_TEST|R3D_DEPTH_WRITE;
        q->clear_color=0; q->clear_depth=65535;
        bool textured=n<2 || n==12;
        for (unsigned j=0;j<3;j++) { q->vertices[j].z=16384; q->vertices[j].color=textured ? 0xffffffffu : 0xff4080c0u; }
        struct render3d_resource *targets[R3D_REFS]; memcpy(targets,r,sizeof(targets));
        if (textured) q->flags|=R3D_TEXTURED;
        else targets[2]=0;
        if (n==1) q->state.sampler[0].combine=R3D_REPLACE;
        if (n==3 || n==11) q->flags&=~(R3D_DEPTH_TEST|R3D_DEPTH_WRITE);
        if (n==4) { q->state.flat=1; q->flat_color[0]=0xff4080c0u; }
        if (n==7) for (unsigned j=0;j<3;j++) q->vertices[j].color=0x804080c0u;
        if (n==9) {
            d->color565_testing=true;
            r[0]->kind=R3D_COLOR565; r[3]->kind=R3D_LINEAR565;
            e=layout(d,r[0]); if (!e) e=layout(d,r[3]);
            r[0]->resident=r[3]->resident=false;
        }
        if (n==10 || n==11) {
            q->flags&=~R3D_CLEAR_COLOR;
            if (n==10) {
                /* Nonzero ONE/ONE addition proves a destination-dependent
                 * colour update, unlike an optimizable ZERO/ONE identity. */
                q->state.blend=1; q->state.source=q->state.destination=R3D_ONE;
                for (unsigned j=0;j<3;j++) q->vertices[j].color=0xff102030u;
            }
            e=sweep_seed(d,r[0],n==11);
        }
        if (!e && n==8) {
            d->sweep_options=SWEEP_Z_ONLY;
            e=probe_draw(d,q,targets);
            /* Same depth, EQUAL: colour now depends on the preceding Z-only
             * job. Preserve colour clear and the depth written by that job. */
            d->sweep_options=0;
            q->flags&=~(R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_DEPTH_WRITE);
            q->state.depth_func=R3D_EQUAL;
            s->valid=0;
        }
        if (!e) e=probe_draw(d,q,targets);
        if (!e) {
            for (unsigned j=0;j<4;j++) {
                static const uint8_t xy[4][2]={{16,16},{48,12},{12,48},{63,63}};
                uint32_t color=(n==10 || n==11) ? sweep_pattern(xy[j][0],xy[j][1]) :
                    j==3 ? 0 : textured && j==1 ? 0xffc04080u : 0xff4080c0u;
                if (n==10 && j!=3) color+=0x102030u; /* no channel can overflow */
                if (n==9) color=render3d_expand565(render3d_pack565(color));
                uint32_t before=n==11 ? s->linear[j] : s->before[j];
                /* CPU-only data and untouched outside pixels remain exact.
                 * Rendered colour uses the minimum's precision policy. */
                if (n==11 || j==3 ? (before&0xffffffu)!=(color&0xffffffu) :
                    !probe_color_matches(before,color)) s->failures|=1;
                if (n!=11 && (s->after[j]&0xffffffu)!=(before&0xffffffu)) s->failures|=2;
                if ((s->copy[j]&0xffffffu)!=(before&0xffffffu)) s->failures|=4;
                unsigned depth=(j==3 || n==3 || n==11) ? 65535 : 16384;
                if (s->depth[j]+1<depth || s->depth[j]>depth+1) s->failures|=8;
            }
            if (s->valid!=3) s->failures|=16;
            if (!s->failures) v->sweep_working|=1u<<n;
        }
        s->error=e; s->us=(uint32_t)(now_us(d)-start);
        /* Restore resource metadata even on an interrupted RGB565 case.
         * Its smaller guards were wholly inside the original allocation. */
        r[0]->kind=kinds[0]; r[3]->kind=kinds[1];
        r[0]->reserved=sizes[0]; r[3]->reserved=sizes[1];
        if (n==9) r[0]->resident=r[3]->resident=false;
        d->color565_testing=testing;
        if (e || !contained(d)) break;
    }
    d->sweep_active=d->sweep_options=0;
    d->diagnosing=false; d->minimum_round=round;
    v->sweep_error=e;
    d->expected=expected; d->actual=actual;
    if (contained(d)) d->failed_phase=phase;
    return e;
}
int savage3d_probe(struct savage3d_device *d)
{
    if (!d || !d->engine || !d->memory.read || !d->memory.write || !d->memory.enter ||
        !d->memory.leave || !d->generation || !d->heap.bytes || (d->heap.first&4095u) ||
        d->heap.first>UINT32_MAX-d->heap.bytes || d->heap.bytes<SAVAGE3D_TEXTURE_MIN+96*1024u ||
        !d->engine->active || d->engine->quarantined || d->engine->chip!=SAVAGE_SUPER) return -ENODEV;
    /* Small shadows are allocated by the owner before locks, not on the
     * kernel stack. Consumer is a scratch service with four typed resources. */
    if (!d->consumer) return -ENOMEM;
    struct render3d_context *c=&d->consumer->contexts[0];
    if (!c->resources) return -ENOMEM;
    struct render3d_resource *r[R3D_REFS]={0};
    for (unsigned i=0;i<4;i++) r[i]=&c->resources[i];
    struct render3d_request *q=(void *)d->consumer->ring[0];
    memset(q,0,sizeof(*q)); q->flags=R3D_FEATURES; q->count=3; q->clear_depth=65535;
    q->vertices[0]=(struct render3d_vertex){8<<16,8<<16,16384,65536,0xffffffffu,0,0};
    q->vertices[1]=(struct render3d_vertex){56<<16,8<<16,16384,65536,0xffffffffu,65536,0};
    q->vertices[2]=(struct render3d_vertex){8<<16,56<<16,16384,65536,0xffffffffu,0,65536};
    int e=validate(d,q,r); if (e) return e;
    d->probing=true; d->engine->render3d_qualified=true;
    d->minimum_round=1;
    e=probe_draw(d,q,r);
    if (!e) {
        d->failed_phase=7;
        e=minimum_result(d,r,1);
        const struct savage3d_probe_result *result=&d->evidence.results[0];
        struct savage3d_evidence *v=&d->evidence;
        v->minimum_read=true; v->minimum_color=result->color; v->minimum_copy=result->copy; v->minimum_depth=result->depth;
        v->minimum_second=result->edge;
        v->minimum_outside=result->outside_color;
        v->minimum_depth_outside=result->outside_depth;
        for (unsigned i=0;i<4;i++) v->minimum_base[i]=base(r[i]);
        v->minimum_texel=((uint32_t *)r[2]->shadow)[0];
        if (e) {
            /* A clean pixel failure has already restored the shared engine.
             * Diagnose texture/Z independently within the same 64x64 owned
             * targets and unchanged worker budget. The original mismatch
             * stays a refusal even if either diagnostic triangle succeeds. */
            uint32_t expected=d->expected,actual=d->actual;
            struct render3d_resource *diagnostic[R3D_REFS];
            memcpy(diagnostic,r,sizeof(diagnostic)); diagnostic[2]=0;
            d->diagnosing=true;
            for (unsigned i=0;i<2;i++) {
                q->flags=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_COPY|
                    (i ? R3D_DEPTH_TEST|R3D_DEPTH_WRITE : 0);
                for (unsigned j=0;j<3;j++) q->vertices[j].color=0xff4080c0u;
                int error=probe_draw(d,q,diagnostic);
                v->diagnostic[i].error=error; v->diagnostic_count=i+1;
                if (error) {
                    /* Expiry after restored CPU work adds no admission
                     * evidence. Keep the original mismatch; an uncontained
                     * hardware failure still takes the ordinary fault path. */
                    if (error!=-ETIMEDOUT || !contained(d)) e=error;
                    break;
                }
                v->diagnostic[i].color=((uint32_t *)r[0]->shadow)[16*64+16]&0xffffffu;
                v->diagnostic[i].copy=((uint32_t *)r[3]->shadow)[16*64+16]&0xffffffu;
                v->diagnostic[i].depth=((uint16_t *)r[1]->shadow)[16*64+16];
            }
            d->diagnosing=false;
            d->expected=expected; d->actual=actual;
            if (e==-EIO && !d->dirty && !d->lost) d->failed_phase=7;
        }
    }
    /* A farther triangle must fail LESS without altering the previous pixel. */
    if (!e) {
        q->flags=R3D_TEXTURED|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY;
        for (unsigned i=0;i<3;i++) { q->vertices[i].z=49152; q->vertices[i].color=0xffff0000u; }
        d->minimum_round=2;
        e=probe_draw(d,q,r);
        if (!e) d->failed_phase=7;
        if (!e) e=minimum_result(d,r,2);
    }
    if (!e) {
        q->flags=R3D_FEATURES;
        for (unsigned i=0;i<3;i++) { q->vertices[i].z=16384; q->vertices[i].color=0xff000000u|(0xffu<<(16-i*8)); }
        d->minimum_round=3;
        e=probe_draw(d,q,r);
        if (!e) {
            d->failed_phase=7;
            e=minimum_result(d,r,3);
        }
    }
    if (e==-EIO && d->failed_phase==7 && contained(d) && !d->refused) {
        int diagnostic=diagnostic_sweep(d,q,r);
        if (diagnostic && (diagnostic!=-ETIMEDOUT || !contained(d))) e=diagnostic;
    }
    if (!e) e=idle(d);
    /* A clean -ENXIO refusal keeps its phase and register for the record.
     * Still probing: a contained failure is a refusal (fx-savage3d2). */
    if (e && e!=-EBUSY && e!=-ENXIO && !cancelled_safe(d,e) && (e!=-ETIMEDOUT || idle(d))) quarantine(d);
    else if (!e) { d->qualified=true; d->failed_phase=0; }
    d->minimum_round=0;
    d->probing=false;
    if (e) d->qualified=false;
    return e;
}

/* Trusted boot-only scene. All storage is allocated by the owner before entry.
 * The scalar and packet engines share input, never rasterization or sampling. */
static void fullsize_scene(struct render3d_request *q,unsigned w,unsigned h,unsigned phase)
{
    memset(q,0,sizeof(*q));
    q->flags=R3D_TEXTURED|R3D_TEXTURE1|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY;
    if (!phase) q->flags|=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH;
    q->clear_color=0xff102030; q->clear_depth=65535; q->count=6;
    q->state.sampler[0]=(struct render3d_sampler){R3D_MODULATE,R3D_BILINEAR,0,0};
    q->state.sampler[1]=(struct render3d_sampler){R3D_MODULATE,R3D_BILINEAR,0,0};
    if (phase==2) {
        q->state.blend=1; q->state.source=R3D_SRC_ALPHA; q->state.destination=R3D_INV_SRC_ALPHA;
        q->state.sampler[0].filter=R3D_BILINEAR_MIP;
        q->state.sampler[1].filter=R3D_TRILINEAR;
        q->state.sampler[0].repeat_u=q->state.sampler[0].repeat_v=1;
        q->state.sampler[1].repeat_u=q->state.sampler[1].repeat_v=1;
    }
    static const unsigned corners[6][2]={{0,0},{1,0},{0,1},{1,0},{1,1},{0,1}};
    for (unsigned i=0;i<6;i++) {
        unsigned x=corners[i][0],y=corners[i][1];
        q->vertices[i]=(struct render3d_vertex){(int32_t)(x*w<<16),(int32_t)(y*h<<16),
            phase==1 ? 49152u : phase==2 ? 8192u : 32768u,
            65536,phase==1 ? 0xffff0000u : phase==2 ? 0x8090b0d0u : 0xffe0c0a0u,
            (int32_t)(x*(phase==2 ? 16 : 1)*65536),(int32_t)(y*(phase==2 ? 16 : 1)*65536)};
        q->uv1[i][0]=q->vertices[i].v; q->uv1[i][1]=q->vertices[i].u;
    }
    if (phase==3) {
        q->count=R3D_VERTICES;
        for (unsigned triangle=0;triangle<256;triangle++) for (unsigned v=0;v<3;v++) {
            unsigned i=triangle*3+v;
            unsigned x=(triangle%16)*(w-17)/15,y=(triangle/16)*(h-17)/15; /* corners within [0,w]x[0,h] */
            /* fx-t30 (T23 img30 BOOT.LOG 343-345: refused at sample 15:0,
             * reference bf1e2935 untouched, hardware ff23372a drawn). With
             * integer corners the hypotenuse x+y=16 ran exactly through the
             * centre of one pixel per row (15.5+0.5). The scalar reference
             * applies the top-left rule to that tie; the SuperSavage samples
             * where Mesa 7.7 savagecontext.h puts its window coordinates,
             * SUBPIXEL_X -0.5 and SUBPIXEL_Y -0.375 (savageCalcViewport),
             * an eighth of a pixel above the centre, and drew it. No
             * document fixes the chip's tie rule, so a gate must not sample
             * on an edge: the hypotenuse corners lie half a pixel further
             * out (x+y=16.5), every sampled centre at least 0.375 px away
             * in the sum from either convention; the grid pitch keeps the
             * last corners inside the validated [0,w]x[0,h] extent. */
            uint32_t xq=(x<<16)+(v==1 ? 16u*65536u+32768u : 0),yq=(y<<16)+(v==2 ? 16u*65536u+32768u : 0);
            q->vertices[i]=(struct render3d_vertex){(int32_t)xq,(int32_t)yq,4096,65536,0xffc0e0a0u,
                v==1 ? 49152 : 16384,v==2 ? 49152 : 16384};
            q->uv1[i][0]=q->vertices[i].v; q->uv1[i][1]=q->vertices[i].u;
        }
    }
}
static int fullsize_compare(struct savage3d_device *d,struct render3d_resource *const hw[R3D_REFS],
                            struct render3d_resource *const ref[R3D_REFS])
{
    const uint32_t *a=hw[0]->shadow,*b=ref[0]->shadow,*copy=hw[3]->shadow;
    bool d24=hw[1]->kind==R3D_D24S8;
    const uint16_t *az=hw[1]->shadow,*bz=ref[1]->shadow;
    const uint32_t *az24=hw[1]->shadow,*bz24=ref[1]->shadow;
    struct savage3d_probe_work *work=&d->probe_work;
    work->hardware_hash=work->reference_hash=2166136261u;
    uint32_t clear=hw[0]->kind==R3D_COLOR565 ? render3d_expand565(render3d_pack565(0xff102030u)) : 0xff102030u;
    for (work->row=0;work->row<hw[0]->height;work->row++) {
        unsigned row=work->row;
        if (row%16 && row!=hw[0]->height-1) continue;
        for (work->column=0;work->column<hw[0]->width;work->column++) {
            unsigned x=work->column;
            unsigned i=row*hw[0]->width+x;
            if (!(x%128)) { int e=probe_work_pause(d); if (e) return e; }
            /* fx-t30: a refused sample names its position (fail_x/fail_y). */
#define FULLSIZE_REFUSE(E,A) do { d->expected=(E); d->actual=(A); d->fail_x=x; d->fail_y=row; d->fail_valid=true; return -EILSEQ; } while (0)
            if (a[i]!=copy[i] || (a[i]==clear)!=(b[i]==clear)) FULLSIZE_REFUSE(b[i],a[i]);
            if (hw[0]->kind==R3D_COLOR565) {
                /* fx-t31 (T23 img31c BOOT.LOG 357, 490: expected ff212429,
                 * actual ff182429 at 0:0): an RGB565 destination (RE046-B
                 * p. 204, DestCtrl DPF=0) holds 5/6/5 bits; both sides pack
                 * by truncation (Mesa 7.7 spantmp2.h PACK_COLOR_565, the
                 * scalar reference's render3d_pack565; dither off, DrawCtrl1
                 * bit 24 as Mesa's non-dither option). The reference's 8-bit
                 * red was exactly 32, a 5-bit boundary: the chip's accepted
                 * deviation (up to three levels, SAVAGE3D_COLOR_ERROR, less
                 * than one 6-bit quantum of four) moves a boundary value to
                 * the neighbouring packed field, nine expanded levels. The
                 * packed fields are compared, one quantum apart at most. */
                uint32_t pa=render3d_pack565(a[i]),pb=render3d_pack565(b[i]);
                unsigned fields[3][2]={{pa>>11,pb>>11},{pa>>5&63,pb>>5&63},{pa&31,pb&31}};
                for (unsigned f=0;f<3;f++) {
                    unsigned delta=fields[f][0]>fields[f][1] ? fields[f][0]-fields[f][1] : fields[f][1]-fields[f][0];
                    unsigned expanded=delta*(f==1 ? 4 : 8);
                    if (expanded>d->max_channel_error) d->max_channel_error=expanded;
                    if (delta>1) FULLSIZE_REFUSE(b[i],a[i]);
                }
            } else for (unsigned shift=0;shift<32;shift+=8) {
                unsigned ac=a[i]>>shift&255,bc=b[i]>>shift&255,delta=ac>bc ? ac-bc : bc-ac;
                if (delta>d->max_channel_error) d->max_channel_error=delta;
                if (delta>SAVAGE3D_COLOR_ERROR) FULLSIZE_REFUSE(b[i],a[i]);
            }
            unsigned za=d24 ? az24[i]&0xffffffu : az[i],zb=d24 ? bz24[i]&0xffffffu : bz[i];
            if (d24 && (az24[i]>>24)!=(bz24[i]>>24)) FULLSIZE_REFUSE(bz24[i],az24[i]);
            unsigned delta=za>zb ? za-zb : zb-za;
            if (delta>d->max_depth_error) d->max_depth_error=delta;
            /* fx-t31 (T23 img31c BOOT.LOG 352, 485: expected 00800000, actual
             * 0080007f, depth_error=127 at 0:0, both modes): with ZBufCtrl
             * bit 31 set the chip stores the Z it is sent (RE046-B p. 202:
             * Rev. A "Z is not inverted by the hardware", Rev. B "Use Z
             * Buffer"; fixed Z, FZ=0, exponent offset 0, as Mesa 7.7
             * savagestate.c 1432-1440 without float_depth). The float sent
             * was 0.5-2^-25 (3EFFFFFF, normalized_depth_ieee of 7FFFFF/
             * FFFFFF); the stored 24-bit word was 7FFF80: the float's
             * mantissa truncated to SAVAGE3D_D24_SIGNIFICANT_BITS (16),
             * exactly. RE046-B p. 202 documents the Z32 fixed storage and
             * the exponent offset, not the conversion width; Mesa's
             * float_depth commit e3748eb1 records the fixed format's "loss
             * of accuracy". D16 is exact to one level because 16 bits are
             * all it stores. The D24 comparison models that truncation
             * exactly (review of 4e554abb4): the stored word must equal the
             * reference's reversed word with every bit below 2^(e-15)
             * cleared, for the reference word or its neighbours (the
             * reference rounds its own interpolation to one step), or the
             * untruncated word itself (a device storing all 24 bits). The
             * truncated fraction scaled back by 2^24 gives the cleared word
             * itself, by 2^24-1 one step less; the one sample (7FFF80, where
             * both agree) does not separate them, so the cleared word and
             * the word one below it are both accepted. A 15- or 17-bit chip,
             * a rounding chip or a wrong plane fails; the stencil byte, the
             * compare and the clear stay exact. */
            if (d24) {
                uint32_t raw=az24[i]&0xffffffu; /* the stored word, before the readback XOR */
                raw^=0xffffffu; /* read_pixel XORs the whole 24 bits; undo */
                bool fits=false;
                /* fx-t34 (T23 img34 5310/6068/6255: D24S8 phase 5 refused at
                 * 0:0, expected 00119586 actual 001158df, depth_error 15527):
                 * the vertices are sent with Mesa 7.7's SUBPIXEL_Y -0.375
                 * (savagecontext.h 319, savageCalcViewport savagestate.c 698;
                 * savage3d_hw_triangle_packet), against -0.5 for x, so the
                 * chip evaluates the attributes 1/8 pixel above the pixel
                 * centre the reference uses. That phase's plane rises
                 * 0x700003 over 59 rows: 124407/8 = 15551, the recorded
                 * difference within one 16-bit-significand step. D16 and
                 * colours absorb it in their tolerance; the exact D24 model
                 * accepts the reference word at the centre or at that sample
                 * point (depth24_shift, per triangle plane, attachment_probe). */
                for (unsigned k=0;k<3 && !fits;k++) {
                    int32_t shift=k==0 ? 0 : k==1 ? d->depth24_shift[0] : d->depth24_shift[1];
                    if (k && !shift) continue;
                    for (int n=-1;n<=1 && !fits;n++) {
                        int64_t candidate=(int64_t)(0xffffffu^zb)+shift+n;
                        if (candidate<0 || candidate>0xffffff) continue;
                        uint32_t cleared=savage3d_d24_truncate((uint32_t)candidate);
                        fits=raw==(uint32_t)candidate || raw==cleared || (cleared && raw==cleared-1);
                    }
                }
                /* Owner decision 2026-11-10 (Windows 98 / Mesa model): without
                 * the precision gate a D24 word within SAVAGE3D_D24_TOLERANCE
                 * of the reference is the chip's own sample point (T23
                 * f2304bfa: expected 00119586, actual 001158df, 15527 apart
                 * at 0:0 in every mode), not a depth fault. */
                if (!fits && !savage3d_precision_gate) {
                    int64_t diff=(int64_t)raw-(int64_t)(0xffffffu^zb);
                    fits=(diff<0 ? -diff : diff)<=SAVAGE3D_D24_TOLERANCE;
                }
                if (!fits) FULLSIZE_REFUSE(zb,za);
            } else if (delta>1) FULLSIZE_REFUSE(zb,za);
#undef FULLSIZE_REFUSE
            /* Sampled rows cover every column, tile boundaries and corners.
             * Raw hashes are evidence; tolerance comparisons above are normative. */
            work->hardware_hash=(work->hardware_hash^a[i])*16777619u;
            work->hardware_hash=(work->hardware_hash^(d24 ? az24[i] : az[i]))*16777619u;
            work->reference_hash=(work->reference_hash^b[i])*16777619u;
            work->reference_hash=(work->reference_hash^(d24 ? bz24[i] : bz[i]))*16777619u;
            d->sample_count++;
        }
    }
    d->hardware_checksum=work->hardware_hash; d->reference_checksum=work->reference_hash; return 0;
}
static int fullsize_reference(struct savage3d_device *d,const struct render3d_request *q,
    struct render3d_resource *const ref[R3D_REFS],const struct render3d_host *host)
{
    struct render3d_job *job=&d->probe_work.scalar;
    memset(job,0,sizeof(*job));
    int e=probe_work_begin(d,SAVAGE3D_PROBE_REFERENCE);
    while (!e) {
        int done=render3d_scalar_sample_slice(q,ref,job,host);
        d->probe_reference[0]=job->phase; d->probe_reference[1]=job->triangle;
        d->probe_reference[2]=job->row; d->probe_reference[3]=job->column;
        if (done) break;
        e=probe_work_pause(d);
    }
    return probe_work_end(d,e);
}
#include "savage3d_precision.h"
static int precision_scene(struct savage3d_device *d,struct render3d_request *q,struct render3d_resource *const r[R3D_REFS],unsigned phase)
{
    fullsize_scene(q,r[0]->width,r[0]->height,0);
    for (unsigned stage=0;stage<2;stage++) {
        struct render3d_resource *t=r[stage ? 4 : 2];
        for (unsigned level=0;level<t->levels;level++) {
            unsigned width=t->width>>level,height=t->height>>level;
            if (!width) width=1;
            if (!height) height=1;
            uint32_t *pixels=(void *)((uint8_t *)t->shadow+t->level_offset[level]);
            for (unsigned y=0;y<height;y++) for (unsigned x=0;x<width;x++) {
                if (!((y*width+x)%128)) { int e=probe_work_pause(d); if (e) return e; }
                unsigned ramp=phase&1 ? ((x+y+level)&1)*255 : width>1 ? x*255/(width-1) : level*37;
                unsigned cross=phase&1 ? ((x/2+y/3+level)&1)*255 : height>1 ? y*255/(height-1) : level*29;
                unsigned alpha=phase>=9 ? ((x*17+y*29+level*37)&255) : 255;
                pixels[y*width+x]=(alpha<<24)|(stage ? 0xff0000u|(ramp<<8)|cross : 0x00ff00u|(ramp<<16)|cross);
                if (phase==6) pixels[y*width+x]=stage ? 0xffff00ffu|(((x&1)*255)<<8) : 0xff00ffffu|(((x&1)*255)<<16);
                /* fx-t31 phase 23 (lead decision): level-coded flat levels,
                 * red 16*level+8 in both units, so the sampled colour is
                 * the LOD itself wherever the sample lands: mip selection
                 * and the LOD bias are checked independently of the
                 * sample-position allowance (TRILINEAR, 16 repeats, W 1). */
                if (phase==23) pixels[y*width+x]=0xff00ffffu|((16*level+8)<<16);
            }
        }
        t->resident=false;
        q->state.sampler[stage]=(struct render3d_sampler){R3D_MODULATE,
            phase==23 ? R3D_TRILINEAR : phase<4 || (phase>=6 && phase<10) || phase>=21 ? R3D_BILINEAR : phase==4 || phase==10 ? R3D_BILINEAR_MIP : R3D_TRILINEAR,
            phase<21 || phase==23,phase<21 || phase==23};
    }
    for (unsigned i=0;i<6;i++) {
        struct render3d_vertex *v=&q->vertices[i];
        unsigned x=v->x!=0,y=v->y!=0;
        v->rhw=phase<2 ? (x ? 131072 : 32768) : (y ? 32768 : 131072);
        v->color=0xffffffffu;
        v->u=(int32_t)(x*4*65536)-2*65536+1385;
        v->v=(int32_t)(y*2*65536)-65536+1190;
        q->uv1[i][0]=(int32_t)(y*3*65536)-65536+3522;
        q->uv1[i][1]=(int32_t)(x*2*65536)-65536+3570;
        if (phase==4 || phase==5) {
            v->u=(int32_t)(x*30*65536)-15*65536+1385;
            v->v=(int32_t)(y*28*65536)-14*65536+1190;
            q->uv1[i][0]=(int32_t)(y*28*65536)-14*65536+3522;
            q->uv1[i][1]=(int32_t)(x*30*65536)-15*65536+3570;
        }
        if (phase==6) {
            v->rhw=65536;
            v->u=(32768+x*65536)/r[2]->width; v->v=32768/r[2]->height;
            q->uv1[i][0]=(32768+(1-x)*65536)/r[4]->width; q->uv1[i][1]=32768/r[4]->height;
        }
        if (phase>=7) {
            v->rhw=(x ? 256u : 64u)*65536;
            v->u=(int32_t)(x*30*65536)-15*65536+1385;
            v->v=(int32_t)(y*28*65536)-14*65536+1190;
            q->uv1[i][0]=(int32_t)(y*28*65536)-14*65536+3522;
            q->uv1[i][1]=(int32_t)(x*30*65536)-15*65536+3570;
        }
        if (phase>=21 && phase<23) {
            /* Constant extreme coordinates isolate address overflow before
             * CLAMP_TO_EDGE; REPEAT alone can hide lost high address bits. */
            v->u=(phase==21 ? -16 : 16)*65536; v->v=-v->u;
            q->uv1[i][0]=-v->u; q->uv1[i][1]=v->u;
        }
        if (phase==23) {
            v->rhw=65536;
            v->u=(int32_t)(x*16*65536); v->v=(int32_t)(y*16*65536);
            q->uv1[i][0]=v->v; q->uv1[i][1]=v->u;
        }
    }
    if (phase>=9 && phase<21) {
        q->state.alpha_test=1; q->state.alpha_func=R3D_GEQUAL; q->state.alpha_ref=64;
    }
    if (phase>=11 && phase<21) {
        static const unsigned src[]={R3D_ONE,R3D_SRC_ALPHA,R3D_ONE,R3D_DST_COLOR,R3D_ZERO,R3D_ONE,
            R3D_INV_DST_COLOR,R3D_DST_ALPHA,R3D_INV_DST_ALPHA,R3D_INV_SRC_ALPHA};
        static const unsigned dst[]={R3D_ONE,R3D_INV_SRC_ALPHA,R3D_INV_SRC_ALPHA,R3D_ZERO,R3D_SRC_COLOR,R3D_ZERO,
            R3D_INV_SRC_COLOR,R3D_INV_DST_ALPHA,R3D_DST_ALPHA,R3D_SRC_ALPHA};
        q->state.blend=1; q->state.source=src[phase-11]; q->state.destination=dst[phase-11];
    }
    return 0;
}
static int precision_probe(struct savage3d_device *d,struct render3d_request *q,
    struct render3d_resource *const hardware[R3D_REFS])
{
    d->sample_delta_q16=CIUKI_R3D_SAMPLE_DELTA_Q16;
    d->filter_fraction_bits=CIUKI_R3D_FILTER_FRACTION_BITS;
    d->precision_steps=d->precision_pixel_steps=0; d->precision_capped=false;
    int e=0;
    for (unsigned phase=0;phase<24 && !e;phase++) {
        probe_phase(d,"precision",phase+1,true,0);
        struct render3d_resource *hw[R3D_REFS];
        for (unsigned i=0;i<R3D_REFS;i++) hw[i]=hardware[i];
        /* Qualify 256-square addressing and mip selection in EACH unit while
         * reusing the same two allocations and their guard extents. */
        if (phase==8 || phase==10 || phase>=16) {
            hw[2]=hardware[4]; hw[4]=hardware[2];
        }
        memset(d->probe_work.levels,0,sizeof(d->probe_work.levels));
        struct precision_work work={.ctx=d,.checkpoint=probe_cpu_checkpoint};
        d->precision_phase=phase+1;
        uint64_t cost=probe_clock(d);
        e=probe_work_begin(d,SAVAGE3D_PROBE_REFERENCE);
        if (!e) e=precision_scene(d,q,hw,phase);
        e=probe_work_end(d,e);
        d->probe_cost[0]+=probe_clock(d)-cost;
        if (!e) e=validate(d,q,hw);
        if (!e) e=probe_draw(d,q,hw);
        cost=probe_clock(d);
        const uint32_t *a=hw[0]->shadow,*copy=hw[3]->shadow;
        const uint16_t *az=hw[1]->shadow;
        if (!e) e=probe_work_begin(d,SAVAGE3D_PROBE_COMPARE);
        for (d->probe_work.row=0;d->probe_work.row<hw[0]->height && !e;d->probe_work.row++) {
            unsigned y=d->probe_work.row;
            if (y%16 && y!=hw[0]->height-1) continue;
            for (d->probe_work.column=0;d->probe_work.column<hw[0]->width;d->probe_work.column++) {
                unsigned x=d->probe_work.column;
                if (!(x%16)) { e=probe_work_pause(d); if (e) break; }
                unsigned at=y*hw[0]->width+x;
                /* fx-t34: the per-pixel step bound (savage3d_precision.h);
                 * it ends the search as a refusal of this pixel, reported
                 * capped=1. */
                work.pixel_start=work.steps; work.pixel_cap=PRECISION_PIXEL_STEPS;
                /* Full rectangle has no holes; D16/coverage/copy are separate
                 * from colour envelopes and never inherit their tolerance. */
                bool explained=a[at]==copy[at] &&
                    precision_pixel_controlled(q,hw,x,y,a[at],az[at],d->sample_delta_q16,d->filter_fraction_bits,&work);
                if (work.steps-work.pixel_start>d->precision_pixel_steps) d->precision_pixel_steps=work.steps-work.pixel_start;
                if (!explained) {
                    d->expected=0; d->actual=a[at]; d->fail_x=x; d->fail_y=y; d->fail_valid=true;
                    d->precision_capped=work.capped;
                    e=work.error ? work.error : -EILSEQ; break;
                }
                d->precision_samples++;
                if (phase==6) { /* One-dimensional white/black transitions
                                * isolate the two units' filter fractions. */
                    unsigned r=a[at]>>16&255,g=a[at]>>8&255;
                    d->probe_work.levels[0][r/32]|=1u<<(r%32);
                    d->probe_work.levels[1][g/32]|=1u<<(g%32);
                }
            }
        }
        if (phase==6 && !e) for (unsigned stage=0;stage<2;stage++) {
            unsigned count=0;
            for (unsigned i=0;i<8;i++) for (unsigned bit=0;bit<32;bit++) count+=(d->probe_work.levels[stage][i]>>bit)&1;
            d->measured_filter_levels[stage]=count;
            /* Seven fractional bits produce at most 129 colours on a
             * one-dimensional black/white edge; eight produce >=255. */
            if (count<192) e=-EILSEQ;
        }
        e=probe_work_end(d,e);
        d->precision_steps=UINT32_MAX-d->precision_steps<work.steps ? UINT32_MAX : d->precision_steps+work.steps;
        d->probe_cost[4]+=probe_clock(d)-cost;
        probe_phase(d,"precision",phase+1,false,e);
    }
    if (!e) d->precision_phase=0;
    return e;
}
/* fx-t31 review: hardware sampling profile, drawn (fx-t34: before) the
 * precision gate on the same allocations and never a decision input. Row 0
 * red at profile_x (clamped to the mode width) of six draws:
 *   0 perspective ramp: precision phase 0 as drawn (W 0.5 -> 2.0);
 *   1 the same ramp affine (every W 1): a difference between 0 and 1 is
 *     the chip's perspective interpolation, a shared deviation is its
 *     sample position or texel address;
 *   2 mip level: stage 0 is a texture whose level l is red 16*l+8,
 *     TRILINEAR, sixteen repeats, so red = 16*LOD+8 on the chip; the GL
 *     LOD is log2(16*256/height) (3.09 at 480, 2.77 at 600, 2.42 at 768)
 *     and dBias 10 is +0.625 level if RE046-B's S4.4 (p. 190-191) holds,
 *     +0.3125 if Mesa's x32 (savagetex.c 1374) does; the readout decides;
 *   3 texel centre: stage 0 level 0 has 0/255 columns (x&1), bilinear,
 *     one texel every sixteen pixels: with the OpenGL centre u*w-0.5 the
 *     pixel centres sample texel -0.47 at x=0 (red 120), 0.03 at x=8 (8)
 *     and 0.53 at x=16 (135); a half-texel convention moves that profile
 *     by eight pixels (0 or 255 at x=0).
 *   4 fx-t34 mip_persp: kind 2's level-coded texture and sixteen repeats
 *     under kind 0's perspective W (0.5 -> 2.0), TRILINEAR: the GL LOD
 *     falls along row 0 (about 4 at x=0 to 2.5 at x=256 at 1024x768), so
 *     a blending chip gives red 16*LOD+8 changing smoothly and one that
 *     only selects a level gives steps of 16. img34's kind 2 read 56 (level
 *     3) at all three modes, where GL+0.625 blends to 57/62/67;
 *   5 fx-t34 mip_nearest: kind 4 with BILINEAR_MIP: where the chip's level
 *     steps (floor(LOD+b) or the GL nearest level) for the bias it was
 *     given (dBias 10).
 * Stage 1 keeps red 255 (MODULATE passes stage 0's red). */
static const uint16_t profile_x[SAVAGE3D_PROFILE_POINTS]={0,1,2,3,4,5,6,7,8,12,16,32,64,128,256,0xffff};
static int precision_profile(struct savage3d_device *d,struct render3d_request *q,
    struct render3d_resource *const hw[R3D_REFS])
{
    struct savage3d_precision_profile *pf=&d->profile;
    uint64_t start=probe_clock(d);
    memset(pf,0,sizeof(*pf));
    unsigned w=hw[0]->width;
    for (unsigned i=0;i<SAVAGE3D_PROFILE_POINTS;i++) pf->x[i]=profile_x[i]>=w ? (uint16_t)(w-1) : profile_x[i];
    d->diagnosing=true;
    int e=0;
    for (unsigned kind=0;kind<SAVAGE3D_PROFILE_KINDS && !e;kind++) {
        e=probe_work_begin(d,SAVAGE3D_PROBE_REFERENCE);
        if (!e) e=precision_scene(d,q,hw,0);
        e=probe_work_end(d,e);
        if (e) break;
        struct render3d_resource *t=hw[2];
        if (kind && kind<4) for (unsigned i=0;i<6;i++) q->vertices[i].rhw=65536;
        bool coded=kind==2 || kind>=4;
        if (kind>=2) {
            for (unsigned level=0;level<t->levels;level++) {
                unsigned side=t->width>>level; if (!side) side=1;
                uint32_t *pixels=(void *)((uint8_t *)t->shadow+t->level_offset[level]);
                for (unsigned y=0;y<side;y++) for (unsigned x=0;x<side;x++)
                    pixels[y*side+x]=coded ? 0xff000000u|((16*level+8)<<16) : (x&1) ? 0xffff0000u : 0xff000000u;
            }
            t->resident=false;
            q->state.sampler[0]=(struct render3d_sampler){R3D_MODULATE,
                kind==5 ? R3D_BILINEAR_MIP : coded ? R3D_TRILINEAR : R3D_BILINEAR,1,1};
            for (unsigned i=0;i<6;i++) {
                unsigned x=q->vertices[i].x!=0,y=q->vertices[i].y!=0;
                /* kinds 2, 4, 5: sixteen repeats; kind 3: one texel per
                 * sixteen pixels (u spans width/16 texels of 256), v on row 0. */
                q->vertices[i].u=coded ? (int32_t)(x*16*65536) : (int32_t)(x*w*16);
                q->vertices[i].v=coded ? (int32_t)(y*16*65536) : 0;
            }
        }
        if (!e) e=validate(d,q,hw);
        if (!e) e=probe_draw(d,q,hw);
        if (e) { pf->error=e; pf->failed_kind=kind; break; }
        const uint32_t *a=hw[0]->shadow;
        for (unsigned i=0;i<SAVAGE3D_PROFILE_POINTS;i++) pf->red[kind][i]=(uint8_t)(a[pf->x[i]]>>16);
        pf->valid[kind]=true;
        e=probe_checkpoint(d);
        if (e) { pf->error=e; pf->failed_kind=kind; }
    }
    d->diagnosing=false;
    pf->elapsed_us=probe_clock(d)-start;
    return e;
}
int savage3d_fullsize_probe(struct savage3d_device *d,struct render3d_service *reference)
{
    if (!d || !d->qualified || d->lost || d->fullsize_qualified || !d->consumer || !reference ||
        d->mode_width<64 || d->mode_height<64 || d->mode_width>1024 || d->mode_height>1024 ||
        !d->consumer->contexts[0].resources || !reference->contexts[0].resources) return -ENODEV;
    struct render3d_resource *hw[R3D_REFS],*ref[R3D_REFS];
    for (unsigned i=0;i<R3D_REFS;i++) {
        hw[i]=&d->consumer->contexts[0].resources[i]; ref[i]=&reference->contexts[0].resources[i];
        if (!hw[i]->shadow || !ref[i]->shadow || hw[i]->bytes!=ref[i]->bytes) return -EINVAL;
    }
    if (hw[0]->width!=d->mode_width || hw[0]->height!=d->mode_height) return -EINVAL;
    d->fullsize_testing=true;
    struct render3d_request *q=(void *)d->consumer->ring[0];
    int e=0;
    for (unsigned phase=0;phase<4 && !e;phase++) {
        probe_phase(d,"fullsize",phase+1,true,0);
        fullsize_scene(q,d->mode_width,d->mode_height,phase);
        e=validate(d,q,hw);
        uint64_t cost=probe_clock(d);
        if (!e) e=fullsize_reference(d,q,ref,&reference->host);
        d->probe_cost[0]+=probe_clock(d)-cost;
        if (!e) e=probe_draw(d,q,hw);
        cost=probe_clock(d);
        if (!e) {
            d->failed_phase=9; e=probe_work_begin(d,SAVAGE3D_PROBE_COMPARE);
            if (!e) e=fullsize_compare(d,hw,ref);
            e=probe_work_end(d,e);
        }
        d->probe_cost[4]+=probe_clock(d)-cost;
        if (!e) e=probe_checkpoint(d);
        probe_phase(d,"fullsize",phase+1,false,e);
    }
    d->fullsize_testing=false;
    if (!e) {
        d->fullsize_qualified=true; d->failed_phase=0;
        d->fullsize_testing=true;
        /* fx-t34: the profile is never a decision input, but it is the only
         * record of the chip's sampling. Drawn after the gate (fx-t31) it
         * was lost whenever the gate was interrupted: img34's first two
         * boots spent 31.7 s and 20.6 s in precision phase 1 before a
         * full-screen DOS session and Quake III's mode change (-EINTR), and
         * the four records stayed valid=0. It now runs first (six draws;
         * the first four took 0.48-0.85 s on the T23). Its own failure is
         * reported in the profile record and, as before, never decides:
         * only an engine loss, -EIO/-ENXIO or a cancellation or timeout
         * (which the gate's first checkpoint would meet) end the attempt
         * here; any other error leaves the gate to run. */
        uint64_t before=d->fullsize_us;
        int pe=precision_profile(d,q,hw);
        d->profile.us=d->fullsize_us-before; d->fullsize_us=before; /* reported apart */
        bool stop=pe && (d->lost || pe==-EIO || pe==-ENXIO || pe==-EINTR || pe==-ETIMEDOUT);
        /* Owner decision 2026-11-10 (Windows 98 S3 driver / Mesa savage
         * model): the chip's texture sampling is trusted once the functional
         * gates (minimum, full-size pixels, depth, copies, guards, restore)
         * pass. The precision oracle is not a gate by default; the profile
         * above stays as diagnostics. savage3d_precision_gate re-enables it
         * (host tests, investigations). */
        d->precision_error=stop ? pe : savage3d_precision_gate ? precision_probe(d,q,hw) : 0;
        d->perspective_qualified=!d->precision_error;
        d->fullsize_testing=false;
        /* A restored numeric mismatch refuses perspective only. Integrity,
         * engine and restoration failures keep their existing containment. */
        if (d->lost || (d->precision_error && d->precision_error!=-EILSEQ &&
            (d->probe_checkpoint || d->precision_error!=-ETIMEDOUT)))
            e=d->precision_error;
    }
    if (!e) d->failed_phase=0;
    else if (!d->precision_error) d->precision_error=e;
    return e;
}

/* Separate current-mode RGB565 and D24/S8 gates; D16 remains qualified after
 * a restored numeric or local-timeout refusal. Callers allocate disjoint
 * scratch before entering here. Every phase uses the paced helpers of the
 * full-size gate: phase records, sampled reference slices separated by
 * checkpoints, uploads and partial clears outside the engine window, and
 * windowed readback. Only hardware/preparation deadlines refuse a gate;
 * progressing CPU reference/compare work can resume for as long as needed. */
static int attachment_probe(struct savage3d_device *d,struct render3d_service *reference,bool depth24)
{
    if (!d || !d->qualified || !d->fullsize_qualified || d->lost || (depth24 ? d->depth24_qualified : d->color565_qualified) ||
        !d->consumer || !reference || !d->consumer->contexts[0].resources || !reference->contexts[0].resources) return -ENODEV;
    struct render3d_resource *hw[R3D_REFS],*ref[R3D_REFS];
    for (unsigned i=0;i<R3D_REFS;i++) {
        hw[i]=&d->consumer->contexts[0].resources[i]; ref[i]=&reference->contexts[0].resources[i];
        if (!hw[i]->shadow || !ref[i]->shadow || hw[i]->bytes!=ref[i]->bytes) return -EINVAL;
    }
    if ((depth24 ? hw[1]->kind!=R3D_D24S8 || ref[1]->kind!=R3D_D24S8 :
        hw[0]->kind!=R3D_COLOR565 || ref[0]->kind!=R3D_COLOR565) ||
        hw[0]->width!=d->mode_width || hw[0]->height!=d->mode_height) return -EINVAL;
    d->depth24_testing=depth24; d->color565_testing=!depth24; d->fullsize_testing=true;
    struct render3d_request *q=(void *)d->consumer->ring[0];
    const char *name=depth24 ? "d24s8" : "rgb565";
    int e=0;
    /* fx-t30 review H4: the former phase 33 (stencil test with alpha NEVER)
     * is a combination RE046-B p. 201 forbids; 33 D24/S8 phases remain. */
    for (unsigned phase=0;phase<(depth24 ? 33u : 4u) && !e;phase++) {
        probe_phase(d,name,phase+1,true,0);
        fullsize_scene(q,d->mode_width,d->mode_height,phase<4 ? phase : 0);
        if (depth24) {
            q->clear_depth=16777215;
            for (unsigned i=0;i<q->count;i++) q->vertices[i].z=q->vertices[i].z*256u;
            /* The first clear initializes both components with the engine,
             * like D16; a CPU upload of the canonical zero stencil is gone. */
            if (!phase) {
                q->flags|=R3D_CLEAR_STENCIL;
                q->stencil.write_mask=255; q->stencil.clear=0;
            }
        }
        if (phase>=4) {
            q->flags|=R3D_CLEAR_STENCIL|R3D_STENCIL_TEST;
            q->flags&=~(R3D_TEXTURED|R3D_TEXTURE1);
            /* Attachment semantics need no texture sampling. Cover a bounded
             * 64-square patch at every mode; clears/copy/guards still cover
             * the full mode, including its final row and tile boundaries. */
            for (unsigned i=0;i<q->count;i++) {
                q->vertices[i].x=q->vertices[i].x ? 63*65536 : 0;
                q->vertices[i].y=q->vertices[i].y ? 59*65536 : 0;
            }
            q->stencil=(struct ciuki_r3d_stencil){.function=R3D_ALWAYS,.reference=165,
                .read_mask=255,.write_mask=phase&1 ? 0x5a : 255,.clear=phase&1 ? 255 : 0};
            unsigned op=(phase-4)%6,branch=(phase-4)/6;
            q->stencil.fail=op; q->stencil.zfail=(op+1)%6; q->stencil.zpass=(op+2)%6;
            if (branch==1) q->stencil.function=R3D_NEVER;
            if (branch==2) q->state.depth_func=R3D_NEVER;
            if (phase>=22 && phase<30) {
                q->stencil.function=phase-22; q->stencil.read_mask=0x5a;
                q->stencil.reference=85; q->stencil.clear=85;
            }
            if (phase==30) q->flags&=~(R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE); /* stencil only */
            if (phase==31) q->flags&=~R3D_CLEAR_STENCIL; /* depth-only clear preserves stencil */
            if (phase==32) { q->flags&=~R3D_STENCIL_TEST; q->state.alpha_test=1; q->state.alpha_func=R3D_NEVER; }
            /* Vary the D24 plane below D16 resolution, away from endpoints. */
            for (unsigned i=0;i<q->count;i++) {
                q->vertices[i].z=0x123450u+(i%3)*7;
                /* Non-binary edge slopes expose Q16 barycentric truncation
                 * at D24 precision; a D16-scaled fixture would miss it. */
                if (phase==4) q->vertices[i].z=0x100000u+
                    (q->vertices[i].x ? 0x500001u : 0)+(q->vertices[i].y ? 0x700003u : 0);
            }
        }
        /* fx-t34: the depth change from the pixel centre to the chip's
         * sample point 1/8 pixel above it (SUBPIXEL_Y, fullsize_compare),
         * for the lowest and highest plane of the scene. */
        d->depth24_shift[0]=d->depth24_shift[1]=0;
        if (depth24) for (unsigned t=0;t+2<q->count;t+=3) {
            const struct render3d_vertex *v=&q->vertices[t];
            int64_t x1=(v[1].x-v[0].x)/256,y1=(v[1].y-v[0].y)/256,x2=(v[2].x-v[0].x)/256,y2=(v[2].y-v[0].y)/256;
            int64_t z1=(int64_t)v[1].z-v[0].z,z2=(int64_t)v[2].z-v[0].z,den=x1*y2-x2*y1;
            if (!den) continue;
            /* dz per Q8 row step is (x1*z2-x2*z1)/den; times 256/8. */
            int64_t shift=(x1*z2-x2*z1)*32/den;
            if (shift<-0xffffff) shift=-0xffffff;
            if (shift>0xffffff) shift=0xffffff;
            if (shift<d->depth24_shift[0]) d->depth24_shift[0]=(int32_t)shift;
            if (shift>d->depth24_shift[1]) d->depth24_shift[1]=(int32_t)shift;
        }
        struct render3d_resource *selected[R3D_REFS]; memcpy(selected,hw,sizeof(selected));
        if (!(q->flags&R3D_TEXTURED)) selected[2]=0;
        if (!(q->flags&R3D_TEXTURE1)) selected[4]=0;
        e=validate(d,q,selected);
        uint64_t cost=probe_clock(d);
        if (!e) e=fullsize_reference(d,q,ref,&reference->host);
        d->probe_cost[0]+=probe_clock(d)-cost;
        if (!e) e=probe_draw(d,q,selected);
        cost=probe_clock(d);
        if (!e) {
            d->failed_phase=9; e=probe_work_begin(d,SAVAGE3D_PROBE_COMPARE);
            if (!e) e=fullsize_compare(d,hw,ref);
            e=probe_work_end(d,e);
        }
        d->probe_cost[4]+=probe_clock(d)-cost;
        if (!e) e=probe_checkpoint(d);
        probe_phase(d,name,phase+1,false,e);
    }
    d->depth24_testing=d->color565_testing=d->fullsize_testing=false;
    if (depth24) d->depth24_qualified=!e; else d->color565_qualified=!e;
    return e;
}

int savage3d_depth24_probe(struct savage3d_device *d,struct render3d_service *r)
{ return attachment_probe(d,r,true); }
int savage3d_color565_probe(struct savage3d_device *d,struct render3d_service *r)
{ return attachment_probe(d,r,false); }

/* Whole Mesa streams enter the same bounded PIO owner and use its qualified
 * power, shared-state restore, hang containment and quarantine sequences. */
static int mesa_restore_state(struct savage3d_device *d,const struct savage3d_saved_state *saved)
{
    if (d->dirty&SAVAGE3D_DIRTY_BCI) {
        /* Ordered BCI register writes need one completion proof for the
         * complete restore, rather than one proof for each register block.
         * Keep every halfword readback and the original failure/dirty path. */
        int e=savage2d_drm_restore(d->engine,saved->write_mask,saved->bitmap);
        if (!e) d->packets++;
        for (unsigned i=0;!e && i<5;i++) {
            uint32_t expected=i ? saved->bitmap[i-1] : saved->write_mask;
            uint32_t read=bitmap_read(d,i ? 0x8170+(i-1)*4 : 0x8128);
            if (read!=expected) {
                if (!d->refusal) { d->expected=expected; d->actual=read; }
                e=-EIO;
            }
        }
        if (e) return e;
        d->dirty&=~SAVAGE3D_DIRTY_BCI;
    }
    return restore_state(d,saved);
}
static int mesa_resume(struct savage3d_device *d)
{
    if (!d->mesa_active || !d->mesa_parked || d->locked || !d->mesa_resume) return -EBUSY;
    int e=d->mesa_resume(d->memory.ctx,d->generation);
    if (!e) { d->mesa_parked=false; d->locked=true; }
    return e;
}
static void mesa_park(struct savage3d_device *d)
{
    d->mesa_parked=true; d->locked=false; d->mesa_park(d->memory.ctx);
}
/* The retained claim's give-back without the drawing claim itself
 * (fx-glperf2: a native job that needs the CPU keeps its entered claim). */
static int release_state(struct savage3d_device *d,int e)
{
    if (d->dirty && d->engine->cpu_safe && !d->engine->event_pending && !d->engine->quarantined) {
        d->slice_started=now_us(d);
        int restored=mesa_restore_state(d,&d->mesa_saved);
        if (restored) e=restored;
    }
    if (d->dirty && savage2d_render3d_contained(d->engine)) {
        d->pending_tile=d->mesa_saved.tile; d->pending_power=d->mesa_saved.power; d->pending_valid=true;
    }
    if (e || d->dirty) quarantine(d);
    if ((!d->dirty && d->engine->cpu_safe && !d->engine->event_pending) ||
        savage2d_render3d_contained(d->engine) ||
        (d->lost && d->engine->render3d_reset && d->engine->cpu_safe && !d->engine->event_pending)) {
        d->engine->stream_yield=0; d->engine->stream_yield_arg=0;
        d->engine->stream_sleep=0; d->engine->stream_sleep_arg=0;
        d->engine->stream_notice=0; d->engine->stream_notice_arg=0;   /* fx-gq3 */
        hook_job(d,0,0); d->mesa_active=false; d->native_ring=false;
    }
    return e ? e : d->dirty ? -EIO : 0;
}
static int mesa_release(struct savage3d_device *d,int e)
{
    e=release_state(d,e);
    if (!d->mesa_active) leave(d);
    else mesa_park(d); /* unproven writer/state retains exclusion */
    return e;
}
int savage3d_mesa_sync(struct savage3d_device *d)
{
    if (!d || !d->engine) return -EIO;
    if (!d->mesa_active) return d->dirty || !d->engine->cpu_safe || d->engine->event_pending ? -EIO : 0;
    int e=mesa_resume(d); if (e) return e;
    e=savage2d_drm_finish(d->engine);
    return mesa_release(d,e);
}
/* owner.c; weak like savage2d_render3d_fault: host backend fixtures that
 * model only the engine omit the 2D owner. */
extern int savage2d_shadow_enable(struct savage2d *,volatile uint32_t *,uint32_t) __attribute__((weak));
int savage3d_mesa_shadow(struct savage3d_device *d,volatile uint32_t *page,uint32_t phys)
{
    if (!savage2d_shadow_enable) return -ENODEV;
    if (!d || !d->engine || d->lost || d->mesa_active) return -EBUSY;
    int e=enter(d); if (e) return e;
    e=savage2d_shadow_enable(d->engine,page,phys);
    leave(d);
    return e;
}
extern int savage2d_shadow_disable(struct savage2d *,const char *) __attribute__((weak));
int savage3d_mesa_shadow_off(struct savage3d_device *d,const char *reason)
{
    if (!savage2d_shadow_disable) return -ENODEV;
    if (!d || !d->engine || d->lost || d->mesa_active) return -EBUSY;
    int e=enter(d); if (e) return e;
    e=savage2d_shadow_disable(d->engine,reason);
    leave(d);
    return e;
}
int savage3d_mesa_wait(struct savage3d_device *d,uint64_t ticket)
{
    if (!d || !d->engine || ticket>d->engine->drm_tail) return -EINVAL;
    if (d->lost || d->engine->quarantined) return -EIO;
    if (ticket<=d->engine->drm_done) return 0;
    int e=mesa_resume(d); if (e) return e;
    e=savage2d_drm_wait(d->engine,ticket);
    if (e) return mesa_release(d,e);
    mesa_park(d); return 0;
}
int savage3d_mesa_poll_held(struct savage3d_device *d,bool keep)
{
    if (!d || !d->mesa_active) return 0;
    int e=mesa_resume(d); if (e) return e;
    e=savage2d_drm_poll(d->engine);
    if (e) return mesa_release(d,e);
    /* fx-q3mesa3: the display worker polls before every job and every
     * 10 ms. A drained stream used to be released at once: the 2D state
     * restored, the 3D engine power returned, and the client's next
     * control (Quake III makes ~22 a frame, a few ms apart) entered, saved
     * and powered everything again. Completed tickets are still retired
     * here on every poll; the claim itself is kept until the client has
     * submitted nothing for SAVAGE3D_MESA_HOLD_US. Presentation, CPU
     * transfers, close and lease loss synchronize and release as before. */
    if (!d->engine->drm_count && now_us(d)-d->mesa_queued_us>=SAVAGE3D_MESA_HOLD_US) {
        /* fx-hllight Part 2 (review r1 section 6 step 6e): the caller still
         * has words of its own for the ring (a client's pending staged
         * copies); it queues them first, which starts a new hold. */
        if (keep) { mesa_park(d); return 1; }
        e=savage2d_drm_finish(d->engine);
        return mesa_release(d,e);
    }
    mesa_park(d); return 0;
}
int savage3d_mesa_poll(struct savage3d_device *d) { return savage3d_mesa_poll_held(d,false); }
/* fx-q3submit: the deferred words that fit the engine now, between the
 * client's requests (the display worker, drm.h drm_driver drain). As
 * savage3d_mesa_poll without the idle release: resume the parked claim,
 * retire observed events, hand the words over without a wait, park. 1 while
 * words still wait, 0 when none do, or the fault's error. */
int savage3d_mesa_drain(struct savage3d_device *d)
{
    if (!d || !d->engine || !d->mesa_active || !drm_submitq_pending(&d->engine->defer)) return 0;
    int e=mesa_resume(d); if (e) return e;
    e=savage2d_drm_poll(d->engine);
    if (e) return mesa_release(d,e);
    mesa_park(d);
    return drm_submitq_pending(&d->engine->defer) ? 1 : 0;
}
/* fx-q3cpu round 4: fence=false continues the control's stream without a
 * fence (savage2d_drm_queue_more); the control's last flush is fenced. */
extern int savage2d_drm_validate_chip(const struct savage2d *,const uint32_t *,unsigned) __attribute__((weak));
/* The words into the retained ring, the claim already entered or resumed;
 * a failure releases the claim (mesa_release), success leaves it resumed. */
static int mesa_feed(struct savage3d_device *d,const uint32_t *p,unsigned n,bool fence,bool setup)
{
    int e=0;
    unsigned at=0;
    while (!e && at<n) {
        unsigned done=0;
        d->dirty|=SAVAGE3D_DIRTY_BCI;
        e=fence ? savage2d_drm_queue(d->engine,p+at,n-at,&done,setup && !at) :
            savage2d_drm_queue_more(d->engine,p+at,n-at,&done,setup && !at);
        if (!e && !done) e=-EIO;
        at+=done;
        if (!e && at<n && d->job_yield) d->job_yield(d->memory.ctx);
    }
    if (e) return mesa_release(d,e);
    d->mesa_queued_us=now_us(d);
    return 0;
}
/* fx-hllight Part 2 (review r1 section 6 step 4): `pre` (np words, may be
 * none) goes on the ring right in front of the words, without a fence of its
 * own and under the same resumed claim, so nothing else is written between
 * them; *ticket (optional) is the tail right after the words were taken,
 * read before the claim is parked (review r1 finding 6). */
static int mesa_queue(struct savage3d_device *d,const struct mesa_drm_config *c,const uint32_t *pre,unsigned np,
                      const uint32_t *p,unsigned n,bool fence,uint64_t *ticket)
{
    if (!d || !mesa_qualified(d,d->generation) || !c || !p || !n || (np && !pre)) return -ENODEV;
    if (!d->mesa_park || !d->mesa_resume) return -EOPNOTSUPP;
    /* fx-savagefam: the owner's register-set framing (weak, as the other
     * owner hooks: backend fixtures without owner.c frame as the Savage4 set). */
    int valid=savage2d_drm_validate_chip ? savage2d_drm_validate_chip(d->engine,p,n) : savage2d_drm_validate(p,n);
    if (!valid && np) valid=savage2d_drm_validate_chip ? savage2d_drm_validate_chip(d->engine,pre,np) : savage2d_drm_validate(pre,np);
    if (valid) return valid;
    bool setup=!d->mesa_active;
    int e=setup ? enter(d) : mesa_resume(d); if (e) return e;
    if (setup) {
        e=save_state(d,&d->mesa_saved);
        if (e) { leave(d); return e; }
        d->mesa_active=true;
        d->engine->stream_yield=d->job_yield ? stream_yield_hook : 0;
        d->engine->stream_yield_arg=d;
        d->engine->stream_sleep=d->job_yield && d->job_sleep ? stream_sleep_hook : 0;
        d->engine->stream_sleep_arg=d;
        d->engine->stream_notice=d->job_yield && d->job_notice ? stream_notice_hook : 0;   /* fx-gq3 */
        d->engine->stream_notice_arg=d;
        hook_job(d,&d->mesa_saved,0);
        d->engine->render3d_first=c->heap_first; d->engine->render3d_end=c->heap_first+c->heap_bytes;
        e=power_on(d,&d->mesa_saved);
    }
    if (e) return mesa_release(d,e);   /* power_on failed, as before */
    if (np) { e=mesa_feed(d,pre,np,false,setup); if (e) return e; }
    e=mesa_feed(d,p,n,fence,setup && !np);
    if (e) return e;
    if (ticket) *ticket=d->engine->drm_tail;
    mesa_park(d); return 0;
}
int savage3d_mesa_queue(struct savage3d_device *d,const struct mesa_drm_config *c,const uint32_t *p,unsigned n)
{ return mesa_queue(d,c,0,0,p,n,true,0); }
int savage3d_mesa_queue_more(struct savage3d_device *d,const struct mesa_drm_config *c,const uint32_t *p,unsigned n)
{ return mesa_queue(d,c,0,0,p,n,false,0); }
int savage3d_mesa_queue_prefixed(struct savage3d_device *d,const struct mesa_drm_config *c,const uint32_t *pre,unsigned np,
                                 const uint32_t *p,unsigned n,bool fence,uint64_t *ticket)
{ return mesa_queue(d,c,pre,np,p,n,fence,ticket); }
int savage3d_mesa_submit(struct savage3d_device *d,const struct mesa_drm_config *c,const uint32_t *p,unsigned n)
{
    if(!d || !mesa_qualified(d,d->generation) || !c || !p || !n) return -ENODEV;
    int e=enter(d); if(e) return e;
    struct savage3d_saved_state saved;
    d->slice_started=now_us(d);
    e=save_state(d,&saved);
    if(e) { leave(d); return e; }
    hook_job(d,&saved,0);
    d->engine->render3d_first=c->heap_first; d->engine->render3d_end=c->heap_first+c->heap_bytes;
    e=power_on(d,&saved);
    if(!e) d->dirty|=SAVAGE3D_DIRTY_BCI;
    unsigned at=0;
    while(!e && at<n) {
        unsigned done=0;
        e=at ? savage2d_drm_continue(d->engine,p+at,n-at,&done) :
            savage2d_drm_stream(d->engine,p+at,n-at,&done);
        if(!e && !done) e=-EIO;
        at+=done;
        if(!e && at<n && d->job_yield) d->job_yield(d->memory.ctx);
    }
    if(d->dirty && d->engine->cpu_safe && !d->engine->event_pending && !d->engine->quarantined) {
        d->slice_started=now_us(d);
        int restored=mesa_restore_state(d,&saved);
        if(restored) { quarantine(d); e=restored; }
    }
    if(d->dirty && savage2d_render3d_contained(d->engine)) {
        d->pending_tile=saved.tile; d->pending_power=saved.power; d->pending_valid=true;
    }
    hook_job(d,0,0);
    if(e && (!d->engine->cpu_safe || d->dirty)) quarantine(d);
    leave(d); return e;
}
static int mesa_transfer(struct savage3d_device *d,const struct mesa_drm_config *c,unsigned region,
    uint32_t first,void *data,uint32_t bytes,bool write,bool ordered,uint64_t ticket)
{
    if(!d || !c || !mesa_qualified(d,d->generation) || !data || !bytes || bytes>262144u) return -EINVAL;
    bool texture=region==CIUKI_DRM_TEXTURE;
    unsigned bpp=region==CIUKI_DRM_DEPTH ? (c->depth_bits==16?2:4) : c->color_bits/8;
    unsigned step=texture?4:bpp;
    if((first|bytes)&(step-1u)) return -EINVAL;
    uint32_t count=texture ? c->texture_bytes : c->width*c->height*bpp;
    uint32_t offset=texture ? c->texture : region==CIUKI_DRM_FRONT ? c->front : region==CIUKI_DRM_BACK ? c->back : c->depth;
    if(region<CIUKI_DRM_TEXTURE || region>CIUKI_DRM_DEPTH || first>count || bytes>count-first) return -EINVAL;
    int barrier=ordered ? savage3d_mesa_wait(d,ticket) : savage3d_mesa_sync(d);
    if (barrier) return barrier;
    bool retained=ordered && d->mesa_active;
    int e=retained ? mesa_resume(d) : enter(d); if(e) return e;
    uint32_t saved=mmio_read(d,0x48c40);
    if(saved==UINT32_MAX) {
        if(retained) mesa_park(d); else leave(d);
        return -EIO;
    }
    /* fx-savagefam: the tiled surface register and aperture pitch the X.Org
     * DDX programs on this chip (savage_family.h: SAVAGEDRISetupTiledSurfaceRegs,
     * GetTileAperturePitch); the SuperSavage value is the one used before. */
    enum savage_chip chip=d->engine->chip;
    uint32_t aperture_pitch=savage_family_aperture_pitch(chip,bpp);
    if(!texture) {
        unsigned pitch=region==CIUKI_DRM_DEPTH ? c->depth_pitch : c->color_pitch;
        d->dirty|=SAVAGE3D_DIRTY_TILE;
        e=checked_mmio(d,0x48c40,savage_family_tiled_surface(chip,bpp,c->width,pitch,offset));
    }
    unsigned char *ram=data;
    /* fx-anim3d round 2 (lead decision 2026-11-22 item 1): a texture upload
     * is one CPU copy through the owner's write-combined alias of the heap,
     * as Linux v6.1 savage_driver_firstopen maps the frame buffer
     * (_DRM_WRITE_COMBINING) and Mesa's savageUploadTexLevel then stores
     * through that map. An ordered texture write has retired every verified
     * overlapping reader, while unrelated work may still run. The alias
     * is drained before the next command can read it. 64 KiB
     * windows with the same yields as the word stores below; without an
     * alias (no MTRR range over the heap) the uncached word stores. */
    if(texture && write && d->write_block) {
        unsigned done=0;
        while(!e && done<bytes) {
            uint32_t n=bytes-done>65536u ? 65536u : bytes-done;
            e=d->write_block(d->memory.ctx,offset+first+done,ram+done,n);
            if(e==-EOPNOTSUPP && !done) break;
            if(!e) done+=n;
            if(!e && done<bytes && d->job_yield) d->job_yield(d->memory.ctx);
        }
        if(e!=-EOPNOTSUPP || done) {
            if(!e) d->texture_wc_bytes+=bytes;
            if(retained) mesa_park(d); else leave(d);
            return e;
        }
        e=0;
    }
    if(texture) {
        /* Linear, dword-aligned heap. RAM may be unaligned. Keep the
         * device accesses in order and the original service cadence. */
        if(write) d->texture_uc_bytes+=bytes;
        for(unsigned i=0;i<bytes;i+=4) {
            uint32_t word;
            if(write) {
                __builtin_memcpy(&word,ram+i,4);
                memory_write(d,false,offset+first+i,word,4);
            } else {
                word=memory_read(d,false,offset+first+i,4);
                __builtin_memcpy(ram+i,&word,4);
            }
            if(i && !(i&4095u) && d->job_yield) d->job_yield(d->memory.ctx);
        }
        if(retained) mesa_park(d); else leave(d);
        return 0;
    }
    for(unsigned i=0;!e && i<bytes;i+=step) {
        uint32_t pos=first+i;
        uint32_t address=texture ? offset+pos : (pos/(c->width*bpp))*aperture_pitch+pos%(c->width*bpp);
        uint32_t value=0;
        if(write) { memcpy(&value,ram+i,step); memory_write(d,!texture,address,value,step); }
        else { value=memory_read(d,!texture,address,step); memcpy(ram+i,&value,step); }
        if(i && !(i&4095u) && d->job_yield) d->job_yield(d->memory.ctx);
    }
    if(!texture) { int restored=tile_restore(d,saved); if(restored) { quarantine(d); e=restored; } }
    leave(d); return e;
}
int savage3d_mesa_transfer(struct savage3d_device *d,const struct mesa_drm_config *c,unsigned region,
    uint32_t first,void *data,uint32_t bytes,bool write)
{ return mesa_transfer(d,c,region,first,data,bytes,write,false,0); }
/* Private owner entry: ticket is mesa_drm_texture_ticket's checked last
 * reader. No client can supply it. Reads and framebuffer access still use
 * the full barrier above. */
int savage3d_mesa_upload(struct savage3d_device *d,const struct mesa_drm_config *c,
    uint32_t first,void *data,uint32_t bytes,uint64_t ticket)
{ return mesa_transfer(d,c,CIUKI_DRM_TEXTURE,first,data,bytes,true,true,ticket); }
/* fx-hllight (texture_stage.h; owner decision 2026-12-22): a texture upload
 * whose pages still have a reader in flight, without waiting for it. The
 * bytes go through the heap's write-combined alias (or the uncached word
 * stores) into a free part of the client's staging ring, which no batch
 * reads any more (its slots retire with their copies' tickets). Part 2
 * (review r1 section 6 step 2, the fold): nothing is queued here; the 2D
 * copy's words join the client's pending prefix (savage_stage_prefix_add)
 * and its slot is committed unemitted (ticket 0). The owner feeds the prefix
 * in front of the client's next control's words, or as its own fenced batch
 * when something needs the copy first, and gives the slots their ticket then
 * (savage_stage_emit).
 * 0: stored. -EAGAIN, nothing written (the caller keeps the reader-ticket
 * wait): no ring, no retained claim, a lost or quarantined engine
 * (stage->skip), a range the copy cannot take (stage->unaligned).
 * -ENOSPC, nothing written or counted: the prefix holds
 * SAVAGE_STAGE_PREFIX_COPIES copies, or the ring has no room or slot after
 * one poll of the engine and retirement (review r1 finding 4); the owner
 * sends the prefix, retries once and counts stage->full. Otherwise the
 * engine's error. */
int savage3d_mesa_stage_upload(struct savage3d_device *d,const struct mesa_drm_config *c,struct savage_stage *stage,
    uint32_t first,const void *data,uint32_t bytes)
{
    if(!d || !c || !stage || !data || !bytes) return -EINVAL;
    if(!mesa_qualified(d,d->generation)) return -EINVAL;
    if(first>c->texture_bytes || bytes>c->texture_bytes-first || ((first|bytes)&3u)) return -EINVAL;
    if(!stage->bytes) return -EAGAIN;
    if(!d->mesa_active || !d->mesa_parked || !d->mesa_park || !d->mesa_resume || d->lost || d->engine->quarantined) {
        stage->skip++; return -EAGAIN;
    }
    if(!savage_stage_shape(stage,c->texture+first,bytes)) { stage->unaligned++; return -EAGAIN; }
    if(stage->pending>=SAVAGE_STAGE_PREFIX_COPIES) return -ENOSPC;
    savage_stage_retire(stage,d->engine->drm_done,d->engine->drm_tail);
    uint32_t src=0,words[SAVAGE_STAGE_WORDS];
    if(savage_stage_reserve(stage,bytes,&src)) {
        /* The engine may have passed older copies since drm_done was last
         * read: one poll (it never waits), then one more try. */
        int e=mesa_resume(d); if(e) return e;
        e=savage2d_drm_poll(d->engine);
        if(e) return mesa_release(d,e);
        mesa_park(d);
        savage_stage_retire(stage,d->engine->drm_done,d->engine->drm_tail);
        if(savage_stage_reserve(stage,bytes,&src)) return -ENOSPC;
    }
    unsigned n=savage_stage_words(words,stage,c->texture,c->texture_bytes,c->color_bits,src,c->texture+first,bytes);
    if(!n) { stage->unaligned++; return -EAGAIN; }
    /* The owner's framing check (as mesa_queue), before any device access. */
    int e=savage2d_drm_validate_chip ? savage2d_drm_validate_chip(d->engine,words,n) : savage2d_drm_validate(words,n);
    if(e) return e;
    e=mesa_resume(d); if(e) return e;
    /* Device liveness, as every card texture transfer (mesa_transfer). */
    if(mmio_read(d,0x48c40)==UINT32_MAX) { mesa_park(d); return -EIO; }
    const unsigned char *ram=data;
    unsigned done=0;
    bool stores=!d->write_block;
    if(d->write_block) {
        while(!e && done<bytes) {
            uint32_t part=bytes-done>65536u ? 65536u : bytes-done;
            e=d->write_block(d->memory.ctx,src+done,ram+done,part);
            if(e==-EOPNOTSUPP && !done) break;
            if(!e) done+=part;
            if(!e && done<bytes && d->job_yield) d->job_yield(d->memory.ctx);
        }
        if(!e) d->texture_wc_bytes+=bytes;
        if(e==-EOPNOTSUPP && !done) { e=0; stores=true; }
    }
    if(stores) {
        for(unsigned i=0;i<bytes;i+=4) {
            uint32_t word;
            __builtin_memcpy(&word,ram+i,4);
            memory_write(d,false,src+i,word,4);
            if(i && !(i&4095u) && d->job_yield) d->job_yield(d->memory.ctx);
        }
        d->texture_uc_bytes+=bytes;
    }
    /* (memory_write_block drains the write-combined alias itself.) */
    mesa_park(d);
    if(e) return e;
    /* Room for the words was proven before the stores (pending below the
     * cap, at most SAVAGE_STAGE_WORDS a copy). */
    if(savage_stage_prefix_add(stage,words,n,first,bytes)) return -EIO;
    savage_stage_commit(stage,src,bytes,0);
    d->staged_copies++;
    return 0;
}
static int mesa_guards(struct savage3d_device *,const struct mesa_drm_config *,bool,bool,unsigned);
/* fx-agpport Part B: the per-frame guard sample at the moment the previous
 * presentation is proven complete, with later work possibly still in the
 * ring. mesa_guards() records the damaged word and quarantines at once,
 * which is right on an idle engine. Here the quarantine is deferred so the
 * caller first drains the ring (savage2d_drm_finish) and gives back the
 * shared 2D state (mesa_release), exactly the state in which the old
 * synchronous presentation detected an overrun; mesa_release then
 * quarantines with guard_offset set (not contained: charged, as before).
 * `refused` only suppresses quarantine() for the duration of the sample. */
static int present_guards(struct savage3d_device *d,const struct mesa_drm_config *c)
{
    bool refused=d->refused;
    d->refused=true;
    int e=mesa_guards(d,c,false,false,256);
    d->refused=refused;
    return e;
}
/* fx-agpport Part B: presentation with one frame in flight, as upstream.
 *
 * Mesa 7.11.2 src/mesa/drivers/dri/savage/savageioctl.c savageSwapBuffers
 * (440-474): FLUSH_BATCH; wait for the previous swap's event only
 * (460-461, `savageWaitEvent(imesa, imesa->lastSwap)`); queue
 * SAVAGE_CMD_SWAP in the command stream (463-469); emit a new event
 * without waiting for it (471-473, "don't sync, but limit the lag to one
 * frame"). Linux v6.1.100 drivers/gpu/drm/savage/savage_state.c
 * savage_dispatch_swap (877) emits that copy into the same ordered BCI stream as
 * the drawing commands. The presentation never drains the engine.
 *
 * CiukiOS renders into a private front buffer, so its lease presentation
 * is a second copy, private front -> scanout. It now follows the same
 * sequence instead of a barrier (savage3d_mesa_sync drained the whole ring
 * and the copy ran synchronously, so CPU and GPU never overlapped across
 * frames):
 *   1. lease, generation and format proof (scanout_valid), before any wait;
 *   2. wait for the previous presentation's ticket only (present_ticket,
 *      the lastSwap of this copy), with the ring's own deadline and hang
 *      containment (savage2d_drm_wait);
 *   3. at that proven moment sample the guard pages of every plane: the
 *      previous copy and everything before it have completed, so an
 *      overrun is caught at most one frame after it happened (the whole
 *      pages stay checked at open and close);
 *   4. queue the write mask, the border fill when the mode is smaller than
 *      the framebuffer, and the copy into the Mesa ring, behind the frame's
 *      own SAVAGE_CMD_SWAP and before anything the client queues next: the
 *      engine executes in order, so the copy reads the complete frame N and
 *      SWAP N+1 cannot touch the front buffer before it;
 *   5. remember the copy's ticket and return without waiting for it.
 * The words are the ones scanout_checked/copy_resource send (X.Org
 * xf86-video-savage 2.3.9 EXA copy: 0x960400e2 E2-E5 descriptors and the
 * 0x4bcc0900 blit; the 0x4bcc8c00 fill to an explicit PBD of Linux
 * savage_dispatch_clear), in the shapes savage2d_drm_validate accepts.
 * The ring's shared-state restore (mesa_restore_state at mesa_release)
 * already covers the write mask and E2-E5, which Mesa's own swap changes.
 * CPU transfers, close, lease loss and the idle hold still synchronize
 * (savage3d_mesa_sync). With the present_overlap switch off
 * (display3d.cfg, the default) or without the retained ring (no
 * park/resume hooks) the synchronous sequence of before runs unchanged. */
/* fx-gpuhist round 26 (lead decision 2): a 16-bit frame whose layout is not the desktop's (the owner computes the
 * conversion, drm.h drm_frame_conversion) is read by the CPU and handed, one row piece at a time, to `sink`, which
 * writes it converted onto the screen (the owner's sink is drm_convert_copy); the 2D engine's rectangle copy is not
 * issued, so no unconverted pixel reaches the screen. The CPU view of the plane is the one the CPU transfers use,
 * savage3d_mesa_transfer: linear pixel rows through the tiled aperture, with that call's own barrier (the ring is
 * drained and the shared 2D state given back, savage3d_mesa_sync, the previous presentation's copy included) before
 * the first read, the Savage counterpart of the X server's sync before CPU access (xorg-server exa/exa.c
 * ExaDoPrepareAccess -> exaWaitSync; xf86-video-savage 2.3.9 savage_exa.c SavageEXASync, its WaitMarker). The lease, the boxes
 * and the plane's guards are proven first, as for the engine copy (mesa_present_from); an error of the barrier, a
 * guard or a read is that call's own containment, and -EOPNOTSUPP/-EINVAL from the proofs touch nothing. The
 * rectangles are the engine copy's (a window's boxes at the window's origin; the lease's whole plane centred, with the
 * border cleared to black, which is layout independent). The copy completes before this returns, so
 * R3D_WINDOW_ASYNC reports 0 (nothing queued). A piece is at most 1024 pixels (savage3d_mesa_transfer reads each
 * pixel with one uncached 16-bit access: the source plane is read once by the CPU, the screen never). */
#define SAVAGE_CPU_PIECE 1024u
static int mesa_present_cpu(struct savage3d_device *d,const struct mesa_drm_config *c,const struct fb_device *fb,
                            uint32_t source,const struct render3d_window *w,const struct render3d_resource *r,
                            savage3d_cpu_sink sink,void *ctx)
{
    int e=scanout_geometry(d,r,fb); if(e) return e;
    if(!fb->mapped || fb->windowed || c->color_bits!=16) return -EOPNOTSUPP;
    if(w && !window_boxes_valid(w,r,fb)) return -EINVAL;
    uint32_t rect[R3D_WINDOW_BOXES][6];
    unsigned count=0;
    unsigned ox=(fb->width-r->width)/2,oy=(fb->height-r->height)/2;
    if(w) for(unsigned i=0;i<w->count;i++) {
        uint32_t x=(uint32_t)w->box[i].x1,y=(uint32_t)w->box[i].y1;
        rect[count][0]=x-(uint32_t)w->x; rect[count][1]=y-(uint32_t)w->y; rect[count][2]=x; rect[count][3]=y;
        rect[count][4]=(uint32_t)(w->box[i].x2-w->box[i].x1); rect[count][5]=(uint32_t)(w->box[i].y2-w->box[i].y1);
        count++;
    } else {
        rect[0][0]=rect[0][1]=0; rect[0][2]=ox; rect[0][3]=oy; rect[0][4]=r->width; rect[0][5]=r->height; count=1;
    }
    /* the barrier, then the plane guards at that proven moment (the synchronous path's order) */
    e=savage3d_mesa_sync(d); if(e) return e;
    e=enter(d); if(e) return e;
    e=mesa_guards(d,c,false,false,256);
    leave(d); if(e) return e;
    if(!w && (ox || oy || fb->width!=r->width || fb->height!=r->height)) {
        /* the border the engine path fills with 0x4bcc8c00 colour 0 (black is the same in both layouts) */
        for(unsigned y=0;y<fb->height;y++) {
            volatile uint16_t *row=(volatile uint16_t *)(void *)(fb->mapped+(size_t)y*fb->pitch);
            for(unsigned x=0;x<fb->width;x++)
                if(y<oy || y>=oy+r->height || x<ox || x>=ox+r->width) row[x]=0;
        }
    }
    unsigned region=source==c->back ? CIUKI_DRM_BACK : CIUKI_DRM_FRONT;
    uint32_t row_bytes=c->width*2u;
    uint16_t piece[SAVAGE_CPU_PIECE];
    for(unsigned i=0;!e && i<count;i++)
        for(uint32_t j=0;!e && j<rect[i][5];j++)
            for(uint32_t done=0;!e && done<rect[i][4];) {
                uint32_t n=rect[i][4]-done<SAVAGE_CPU_PIECE ? rect[i][4]-done : SAVAGE_CPU_PIECE;
                uint32_t first=(rect[i][1]+j)*row_bytes+(rect[i][0]+done)*2u;
                e=savage3d_mesa_transfer(d,c,region,first,piece,n*2u,false);
                const uint32_t one[6]={0,0,rect[i][2]+done,rect[i][3]+j,n,1};
                if(!e) e=sink(ctx,piece,n*2u,one);
                done+=n;
            }
    return e;
}
/* `source` is the heap base of the colour plane to show: the private front
 * for the ordinary presentation, either drawable plane for the round-5
 * plane presentation (savage3d_mesa_present_plane). Both planes have the
 * same geometry, tiling and guard pages (mesa_guards), so the sequence and
 * its words are the same; only the source base word differs. */
/* fx-glwindow: `w` (optional) is a windowed swap: the plane is copied box
 * by box at the window's position (no border fill), with the same ordering,
 * ticket and guard sampling as the lease presentation. */
static int mesa_present_from(struct savage3d_device *d,const struct mesa_drm_config *c,const struct fb_device *fb,
                             uint32_t source,const struct render3d_window *w)
{
    if(!d || !mesa_qualified(d,d->generation) || !fb || c->color_bits!=fb->bpp) return -EOPNOTSUPP;
    if(w && (w->count>R3D_WINDOW_BOXES)) return -EINVAL;
    /* fx-anim3d round 3: the desktop's finish (render3d.h R3D_WINDOW_FINISH). */
    if(w && !w->count) return (w->flags&R3D_WINDOW_FINISH) ? savage3d_mesa_sync(d) : 0;
    struct render3d_resource r={.kind=c->color_bits==16?R3D_COLOR565:R3D_COLOR,.format=c->color_bits==16?R3D_RGB565:R3D_RGBA8888,
        .width=c->width,.height=c->height,.pitch=c->width*4u,.offset=source-4096u,
        .reserved=((c->color_pitch*((c->height+15)&~15u)+4095u)&~4095u)+8192u,
        .bytes=c->width*c->height*4u,.shadow=(void *)c,.hardware=true,.resident=true};
    struct savage2d *s=d->engine;
    /* fx-savagefam: the synchronous sequence uses the SuperSavage's native
     * packet path (scanout_checked); every other chip presents through the
     * Mesa ring, as upstream's swap does (one frame in flight). */
    if((!d->present_overlap && s->chip==SAVAGE_SUPER) || !d->mesa_park || !d->mesa_resume) {
        if(s->chip!=SAVAGE_SUPER) return -EOPNOTSUPP;
        /* fx-q3mesa3 synchronous sequence: one barrier and one claim per
         * frame, the plane guards sampled before the copy and the front
         * buffer's own pages after it. */
        int barrier=savage3d_mesa_sync(d); if (barrier) return barrier;
        if(w && !window_boxes_valid(w,&r,fb)) return -EINVAL;
        int e=enter(d); if(e) return e;
        e=mesa_guards(d,c,false,false,256);
        if(!e) e=w ? scanout_window_checked(d,&r,fb,w) : scanout_checked(d,&r,fb,true);
        leave(d); return e;
    }
    int e=scanout_valid(d,&r,fb); if(e) return e;
    if(w && !window_boxes_valid(w,&r,fb)) return -EINVAL;
    if(d->mesa_active) {
        e=mesa_resume(d); if(e) return e;
        /* Tickets never decrease; one from before an engine restart is void. */
        uint64_t previous=d->present_ticket<=s->drm_tail ? d->present_ticket : 0;
        if(previous>s->drm_done) {
            e=savage2d_drm_wait(s,previous);
            if(e) return mesa_release(d,e);
        }
        e=present_guards(d,c);
        if(e) {
            int drained=savage2d_drm_finish(s);
            return mesa_release(d,drained ? drained : e);
        }
        mesa_park(d);
    } else {
        /* Nothing retained: the engine is idle and its state given back. */
        e=savage3d_mesa_sync(d); if(e) return e;
        e=enter(d); if(e) return e;
        e=mesa_guards(d,c,false,false,256);
        leave(d); if(e) return e;
    }
    unsigned bytes=pixel_bytes(&r),n=0;
    uint32_t bd=0x10000000u|(fb->bpp<<16)|(fb->pitch/bytes);
    unsigned ox=(fb->width-r.width)/2,oy=(fb->height-r.height)/2;
    uint32_t words[2+6+9*R3D_WINDOW_BOXES];
    words[n++]=0x960100d7u; words[n++]=UINT32_MAX; /* setreg(0xd7): full write mask */
    if(!w && (ox || oy || fb->width!=r.width || fb->height!=r.height)) {
        const uint32_t border[]={0x4bcc8c00u,0,bd,0,0,(fb->height<<16)|fb->width};
        memcpy(words+n,border,sizeof(border)); n+=6;
    }
    /* copy_resource(d,&r,0,bd,xy): inline descriptors source then
     * destination, from the selected tiled colour plane; a window's copy
     * per box reads at the box minus the window origin (copy_area). */
    for(unsigned i=0;i<(w ? w->count : 1);i++) {
        uint32_t sxy=0,dxy=(oy<<16)|ox,wh=(r.height<<16)|r.width;
        if(w) {
            uint32_t x=(uint32_t)w->box[i].x1,y=(uint32_t)w->box[i].y1;
            sxy=((y-(uint32_t)w->y)<<16)|(x-(uint32_t)w->x); dxy=(y<<16)|x;
            wh=((uint32_t)(w->box[i].y2-w->box[i].y1)<<16)|(uint32_t)(w->box[i].x2-w->box[i].x1);
        }
        const uint32_t copy[]={0x960400e2u,0,bd,base(&r),mesa_descriptor(d,&r),0x4bcc0900u,sxy,dxy,wh};
        memcpy(words+n,copy,sizeof(copy)); n+=9;
    }
    /* The batch about to be written targets the scanout (savage2d.h). */
    uint64_t visible=s->drm_visible;
    s->drm_visible=s->drm_tail+1;
    e=savage3d_mesa_queue(d,c,words,n);
    if(e) {
        /* Refused before any word (a written batch that fails is a hang,
         * already classified with the scanout as its target). */
        if(!s->quarantined) s->drm_visible=visible;
        return e;
    }
    s->drm_visible=d->present_ticket=s->drm_tail;
    d->copies++; d->scanouts++;
    if(w) {
        d->window_copies+=w->count;
        /* fx-anim3d round 3: the desktop's asynchronous frame (render3d.h
         * R3D_WINDOW_ASYNC): the copy stays queued behind the frame's draw,
         * the claim parked; the desktop's finish (or its next presentation,
         * which waits for this ticket above) completes it. */
        if(w->flags&R3D_WINDOW_ASYNC) return 1;
        /* A window's boxes may be withdrawn as soon as this returns (the
         * desktop then draws there with the CPU): the copy completes first,
         * as the render3d windowed swap does (it waits for idle). Round 3:
         * the desktop's synchronous copy gives the engine back as well, or
         * its own CPU presents would find the drawing claim parked. */
        e=(w->flags&R3D_WINDOW_RELEASE) ? savage3d_mesa_sync(d) : savage3d_mesa_wait(d,d->present_ticket);
        if(e) return e;
    }
    return 0;
}
int savage3d_mesa_present(struct savage3d_device *d,const struct mesa_drm_config *c,const struct fb_device *fb)
{ return c ? mesa_present_from(d,c,fb,c->front,0) : -EOPNOTSUPP; }
/* fx-glwindow: the named intact plane into a window's visible boxes. */
int savage3d_mesa_present_window(struct savage3d_device *d,const struct mesa_drm_config *c,const struct fb_device *fb,
                                 uint32_t plane,const struct render3d_window *w)
{
    if(!c || !w || (plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK)) return -EINVAL;
    return mesa_present_from(d,c,fb,plane==CIUKI_DRM_BACK ? c->back : c->front,w);
}
/* Round-5 GPU plane presentation (CIUKI_DRM_PRESENT_PLANE): a DirectDraw /
 * Direct3D 6/7 flip chain keeps two intact drawable planes and names the
 * one that became visible; opengl32 finishes the stream (no
 * SAVAGE_CMD_SWAP is queued, so neither plane is copied onto the other)
 * and this shows the named plane with the same plane -> scanout copy as
 * the presentation above. The copy only reads the source plane.
 *
 * Upstream names the copied plane by the source base alone: Linux v6.1.100
 * drivers/gpu/drm/savage/savage_state.c savage_dispatch_swap (877-911, in
 * the CiukiOS port third_party/linux-savage-drm) writes E2/E3 = destination
 * offset and descriptor, E4/E5 = source offset and descriptor
 * (back_offset, back_bd) and one RECT|DEST_PBD|SRC_SBD_COLOR ROP-copy
 * blit, the xf86-video-savage 2.3.9 src/savage_exa.c
 * SavagePrepareCopy/SavageCopy form (0x960400e2 + 0x4bcc0900), where the
 * source pixmap offset is the only per-pixmap word. Mesa 7.11.2
 * src/mesa/drivers/dri/savage/savageioctl.c savageSwapBuffers (440-474)
 * supplies the ordering (wait for the previous swap event only).
 * The contract is the one of i8103d_mesa_present_plane,
 * uc3d_mesa_present_plane and the Matrox present_plane. */
int savage3d_mesa_present_plane(struct savage3d_device *d,const struct mesa_drm_config *c,const struct fb_device *fb,
                                uint32_t plane)
{
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) return -EINVAL;
    return c ? mesa_present_from(d,c,fb,plane==CIUKI_DRM_BACK ? c->back : c->front,0) : -EOPNOTSUPP;
}

/* fx-q3scanout (savage3d.h; owner decision 2026-12-04). CiukiOS kept
 * upstream's swap away from the screen (third_party/linux-savage-drm
 * PATCHES.md item 5: a private front plane) and then copied that plane to
 * the scanout: two full-screen engine copies a frame where Linux makes one
 * (savage_state.c savage_dispatch_swap: back plane -> BCI_CMD_DEST_GBD, the
 * screen; the DDX's front buffer is the screen, savage_accel.c 1322). For
 * the client of an exclusive full-screen lease at the display mode the
 * swap's destination is the scanout again: the words are upstream's EXA
 * copy with the presentation copy's destination PBD (offset 0, the linear
 * descriptor of mesa_present_from), and the source SBD the back plane, the
 * very words CIUKI_DRM_PRESENT_PLANE of the back plane sends. */
static struct render3d_resource mesa_plane_resource(const struct mesa_drm_config *c,uint32_t source)
{
    return (struct render3d_resource){.kind=c->color_bits==16?R3D_COLOR565:R3D_COLOR,.format=c->color_bits==16?R3D_RGB565:R3D_RGBA8888,
        .width=c->width,.height=c->height,.pitch=c->width*4u,.offset=source-4096u,
        .reserved=((c->color_pitch*((c->height+15)&~15u)+4095u)&~4095u)+8192u,
        .bytes=c->width*c->height*4u,.shadow=(void *)c,.hardware=true,.resident=true};
}
int savage3d_mesa_scanout_front(struct savage3d_device *d,const struct mesa_drm_config *c,const struct fb_device *fb,
                                uint32_t *offset,uint32_t *bd)
{
    if(!d || !c || !fb || !mesa_qualified(d,d->generation) || c->color_bits!=fb->bpp) return -EOPNOTSUPP;
    struct render3d_resource r=mesa_plane_resource(c,c->back);
    if(scanout_valid(d,&r,fb) || fb->width!=c->width || fb->height!=c->height || !fb->mapped || fb->windowed)
        return -EOPNOTSUPP;
    /* Mesa's stream reaches the engine through the retained ring only
     * (mesa_queue); without its park/resume hooks no swap is ever queued. */
    if(!d->mesa_park || !d->mesa_resume) return -EOPNOTSUPP;
    if(offset) *offset=0;
    if(bd) *bd=0x10000000u|(fb->bpp<<16)|(fb->pitch/pixel_bytes(&r));
    return 0;
}
int savage3d_mesa_queue_scanout(struct savage3d_device *d,const struct mesa_drm_config *c,const uint32_t *p,unsigned n,bool fence)
{ return savage3d_mesa_queue_scanout_prefixed(d,c,0,0,p,n,fence); }
/* fx-hllight Part 2: with the client's pending staged copies in front
 * (savage3d_mesa_queue_prefixed); they become part of the visible batch. */
int savage3d_mesa_queue_scanout_prefixed(struct savage3d_device *d,const struct mesa_drm_config *c,const uint32_t *pre,
                                         unsigned np,const uint32_t *p,unsigned n,bool fence)
{
    if (!d || !mesa_qualified(d,d->generation) || !c || !p || !n) return -ENODEV;
    struct savage2d *s=d->engine;
    /* The batch about to be written targets the scanout (savage2d.h), as
     * the presentation copy's (mesa_present_from). */
    uint64_t visible=s->drm_visible;
    s->drm_visible=s->drm_tail+1;
    /* After drm_visible: from here no park carries the proof that lets the
     * lease's pointer be drawn, until this batch is proven complete; the
     * owner's park (inside the claim mesa_queue takes) tells the pointer. */
    d->scanout_written=true;
    int e=mesa_queue(d,c,pre,np,p,n,fence,0);
    if(e) {
        if(!s->quarantined) s->drm_visible=visible;
        return e;
    }
    /* Words continued without a fence are covered by the control's later
     * fence, ticket drm_tail+1: drm_visible already names it. */
    if(fence) {
        d->present_previous=d->present_ticket;
        s->drm_visible=d->present_ticket=s->drm_tail;
    }
    return 0;
}
int savage3d_mesa_publish(struct savage3d_device *d,const struct mesa_drm_config *c,const struct fb_device *fb)
{
    int e=savage3d_mesa_scanout_front(d,c,fb,0,0); if(e) return e;
    struct savage2d *s=d->engine;
    /* The SuperSavage with present_overlap off keeps its synchronous
     * presentation (mesa_present_from: one barrier and one claim a frame,
     * the plane guards sampled on the drained engine): the frame, its swap
     * included, is complete when this returns. */
    const bool synchronous=!d->present_overlap && s->chip==SAVAGE_SUPER;
    if(d->mesa_active && !synchronous) {
        e=mesa_resume(d); if(e) return e;
        /* The swap of the frame before (Mesa 7.11.2 savageSwapBuffers waited
         * for it already, savageioctl.c 460-461): the moment the guard
         * samples are proven for, one frame in flight. */
        uint64_t previous=d->present_previous<=s->drm_tail ? d->present_previous : 0;
        if(previous>s->drm_done) {
            e=savage2d_drm_wait(s,previous);
            if(e) return mesa_release(d,e);
        }
        e=present_guards(d,c);
        if(e) {
            int drained=savage2d_drm_finish(s);
            return mesa_release(d,drained ? drained : e);
        }
        mesa_park(d);
    } else {
        /* Nothing retained, or the synchronous sequence: the engine is
         * drained and its state given back. */
        e=savage3d_mesa_sync(d); if(e) return e;
        e=enter(d); if(e) return e;
        e=mesa_guards(d,c,false,false,256);
        leave(d); if(e) return e;
    }
    d->publishes++;
    return 0;
}
int savage3d_mesa_capture(struct savage3d_device *d,const struct mesa_drm_config *c,const struct fb_device *fb)
{
    uint32_t bd=0;
    int e=savage3d_mesa_scanout_front(d,c,fb,0,&bd); if(e) return e;
    struct render3d_resource r=mesa_plane_resource(c,c->front);
    /* capture()'s words (destination PBD the tiled front plane, source SBD
     * the linear scanout, X.Org savage_exa.c SavagePrepareCopy/SavageCopy)
     * behind the full write mask the presentation copy sets. */
    const uint32_t words[]={0x960100d7u,UINT32_MAX,
        0x960400e2u,base(&r),mesa_descriptor(d,&r),0,bd,0x4bcc0900u,0,0,(r.height<<16)|r.width};
    e=savage3d_mesa_queue(d,c,words,sizeof(words)/sizeof(words[0]));
    if(!e) { d->copies++; d->front_captures++; }
    return e;
}
int savage3d_mesa_transfer_scanout(struct savage3d_device *d,const struct mesa_drm_config *c,const struct fb_device *fb,
                                   uint32_t first,void *data,uint32_t bytes,bool write)
{
    if(!d || !c || !data || !bytes || bytes>262144u) return -EINVAL;
    unsigned bpp=c->color_bits/8;
    uint32_t row_bytes=c->width*bpp, count=row_bytes*c->height;
    if(((first|bytes)&(bpp-1u)) || first>count || bytes>count-first) return -EINVAL;
    int e=savage3d_mesa_scanout_front(d,c,fb,0,0); if(e) return e;
    /* The engine's barrier before CPU access, as savage3d_mesa_transfer. */
    e=savage3d_mesa_sync(d); if(e) return e;
    e=enter(d); if(e) return e;
    if(write) d->scanout_written=true;   /* the owner's leave tells the lease's pointer */
    unsigned char *ram=data;
    for(uint32_t done=0;done<bytes;) {
        uint32_t pos=first+done, in_row=pos%row_bytes, n=row_bytes-in_row;
        if(n>bytes-done) n=bytes-done;
        uint8_t *line=fb->mapped+(size_t)(pos/row_bytes)*fb->pitch+in_row;
        if(write) memcpy(line,ram+done,n); else memcpy(ram+done,line,n);
        done+=n;
    }
    leave(d);
    return 0;
}

/* fx-gpuhist round 26 (lead decision 2): the CPU copy of mesa_present_cpu for PRESENT (plane FRONT, no window),
 * PRESENT_PLANE (either plane) and PRESENT_WINDOW (w, its boxes). A window with no box is the desktop's finish and
 * is not a copy: it stays with savage3d_mesa_present_window. */
int savage3d_mesa_present_cpu(struct savage3d_device *d,const struct mesa_drm_config *c,const struct fb_device *fb,
                              uint32_t plane,const struct render3d_window *w,savage3d_cpu_sink sink,void *ctx)
{
    if(!c || !sink || (plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) || (w && (!w->count || w->count>R3D_WINDOW_BOXES)))
        return -EINVAL;
    if(!d || !mesa_qualified(d,d->generation) || !fb || c->color_bits!=fb->bpp) return -EOPNOTSUPP;
    uint32_t source=plane==CIUKI_DRM_BACK ? c->back : c->front;
    struct render3d_resource r={.kind=R3D_COLOR565,.format=R3D_RGB565,
        .width=c->width,.height=c->height,.pitch=c->width*4u,.offset=source-4096u,
        .reserved=((c->color_pitch*((c->height+15)&~15u)+4095u)&~4095u)+8192u,
        .bytes=c->width*c->height*4u,.shadow=(void *)c,.hardware=true,.resident=true};
    return mesa_present_cpu(d,c,fb,source,w,&r,sink,ctx);
}
/* fx-q3mesa2: `step` is 4 for the complete pages (open, close) and 256 for
 * the per-frame sample, the same 16 words per page as guards_sample: an
 * engine overrun of a span is still caught on the frame it happens without
 * 8192 uncached reads before every presentation. */
static int mesa_guards(struct savage3d_device *d,const struct mesa_drm_config *c,bool initialize,bool yield,unsigned step)
{
    uint32_t base[4]={c->front,c->back,c->depth,c->texture};
    uint32_t count[4]={c->color_pitch*((c->height+15)&~15u),c->color_pitch*((c->height+15)&~15u),
        c->depth_pitch*((c->height+15)&~15u),c->texture_bytes};
    int e=0;
    for(unsigned plane=0;plane<4 && !e;plane++) for(unsigned side=0;side<2 && !e;side++) {
        uint32_t at=side ? base[plane]+((count[plane]+4095u)&~4095u) : base[plane]-4096u;
        if(at<d->heap.first || (uint64_t)at+4096>(uint64_t)d->heap.first+d->heap.bytes) { e=-EINVAL; break; }
        for(unsigned i=0;i<4096;i+=step) {
            if(initialize) memory_write(d,false,at+i,0xa55ac33cu,4);
            else if(memory_read(d,false,at+i,4)!=0xa55ac33cu) {
                d->guard_offset=at+i; quarantine(d); e=-EIO; break;
            }
        }
        if(yield && d->job_yield) d->job_yield(d->memory.ctx);
    }
    return e;
}
int savage3d_mesa_guards(struct savage3d_device *d,const struct mesa_drm_config *c,bool initialize)
{
    if(!d || !mesa_qualified(d,d->generation)) return -ENODEV;
    int barrier=savage3d_mesa_sync(d); if (barrier) return barrier;
    int e=enter(d); if(e) return e;
    e=mesa_guards(d,c,initialize,true,4);
    leave(d);return e;
}
int savage3d_mesa_guards_sample(struct savage3d_device *d,const struct mesa_drm_config *c)
{
    if(!d || !mesa_qualified(d,d->generation)) return -ENODEV;
    int barrier=savage3d_mesa_sync(d); if (barrier) return barrier;
    int e=enter(d); if(e) return e;
    e=mesa_guards(d,c,false,false,256);
    leave(d);return e;
}
/* fx-q3mesa2 diagnostics: one colour pixel of the private front or back
 * buffer through the tiled alias (the transfer path), engine idle. */
int savage3d_mesa_pixel(struct savage3d_device *d,const struct mesa_drm_config *c,unsigned region,uint32_t *value)
{
    unsigned bpp=c->color_bits/8;
    uint32_t at=((c->height/2)*c->width+c->width/2)*bpp;
    *value=0;
    return savage3d_mesa_transfer(d,c,region,at,value,bpp,false);
}
int savage3d_mesa_retire(struct savage3d_device *d,const struct mesa_drm_config *c)
{
    /* The display worker serializes client close and mode teardown. Its
     * private linear mapping/heap still exist, but drawing admission and
     * qualification may already be revoked. Read only after idle proof;
     * never enter/yield the drawing domain or submit another command. */
    if(!d || !c || !d->engine || d->locked || d->lost || d->dirty || !d->engine->active ||
        !d->engine->cpu_safe || d->engine->event_pending || d->engine->quarantined) return -EIO;
    return mesa_guards(d,c,false,false,4);
}

/* fx-glperf2: native render3d jobs on the retained ring (Decision 2 of
 * docs/design/savage-async-submission.md). Linux v6.1.100 savage_state.c
 * savage_bci_cmdbuf (997-1185) dispatches a whole command buffer into the
 * BCI stream and ends with DMA_FLUSH(), and savage_bci.c waits only for
 * FIFO space (savage_bci_wait_fifo_s4, 102-121) or an event tag
 * (savage_bci_wait_event_reg, 157-177); Mesa 7.11.2 savageSwapBuffers
 * (savageioctl.c 434-468) waits only for the previous swap's event. With
 * the present_overlap switch the native client does the same through the
 * Mesa client's ring: one batch per job (FIFO credit, WAIT_2D|WAIT_3D and an
 * event tag per bounded window), the presentation waits for the previous
 * presentation's ticket, CPU access drains. Containment is the ring's:
 * 500 ms per batch, dead or unexpected tags, guard samples, verified
 * restoration (savage2d_drm_* and release_state). */
static bool native_eligible(const struct savage3d_device *d,struct render3d_resource *const r[R3D_REFS])
{
    if (!d->present_overlap || !d->mesa_park || !d->mesa_resume || !runtime_job(d) || d->diagnosing ||
        d->sweep_active || d->probe_transfers || tracing(d) || (d->consumer && d->consumer->drm) ||
        (d->mesa_active && !d->native_ring)) return false;
    if (r) for (unsigned i=0;i<R3D_REFS;i++) if (r[i] && !r[i]->resident) return false;
    return true;
}
/* Caller entered (locked). The first batch saves the shared state into the
 * retained claim, powers the 3D clock on the drained engine and publishes
 * the private heap as the hang range, as savage3d_mesa_queue does. */
static int native_queue(struct savage3d_device *d,const uint32_t *p,unsigned n)
{
    int e=0;
    if (!d->mesa_active) {
        e=save_state(d,&d->mesa_saved); if (e) return e;
        d->mesa_active=d->native_ring=true; d->mesa_parked=false;
        d->engine->stream_yield=d->job_yield ? stream_yield_hook : 0;
        d->engine->stream_yield_arg=d;
        d->engine->stream_sleep=d->job_yield && d->job_sleep ? stream_sleep_hook : 0;
        d->engine->stream_sleep_arg=d;
        d->engine->stream_notice=d->job_yield && d->job_notice ? stream_notice_hook : 0;   /* fx-gq3 */
        d->engine->stream_notice_arg=d;
        hook_job(d,&d->mesa_saved,0);
        d->engine->render3d_first=d->heap.first; d->engine->render3d_end=d->heap.first+d->heap.bytes;
        e=power_on(d,&d->mesa_saved);
    }
    unsigned at=0;
    while (!e && at<n) {
        unsigned done=0;
        d->dirty|=SAVAGE3D_DIRTY_BCI;
        e=savage2d_drm_queue(d->engine,p+at,n-at,&done,false);
        if (!e && !done) e=-EIO;
        at+=done;
        if (!e && at<n && d->job_yield) d->job_yield(d->memory.ctx);
    }
    if (e) return release_state(d,e);
    d->mesa_queued_us=now_us(d); d->native_batches++;
    return 0;
}
/* Caller entered (locked): finish the ring and give the shared state back
 * before any CPU access to VRAM or a synchronous job (contract item 7). The
 * drawing claim stays entered; backend_leave releases or, when restoration
 * is unproven, parks it (retained exclusion). */
static int native_drain(struct savage3d_device *d)
{
    if (!d->mesa_active) return 0;
    if (!d->native_ring) return -EBUSY; /* a Mesa client's claim, never ours */
    d->native_drains++;
    int e=savage2d_drm_finish(d->engine);
    return release_state(d,e);
}
static void native_sync(struct savage3d_device *d)
{
    if (d && d->mesa_active && d->native_ring && !d->locked) (void)savage3d_mesa_sync(d);
}
static int execute_native(struct savage3d_device *d,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    d->recording=true; d->record_count=0;
    int e=setreg(d,0xd7,UINT32_MAX);
    if (!e && (q->flags&R3D_CLEAR_COLOR)) e=clear_resource(d,r[0],q->clear_color,q);
    if (!e && (q->flags&(R3D_CLEAR_DEPTH|R3D_CLEAR_STENCIL))) e=clear_depth_stencil(d,q,r[1]);
    if (!e && q->count) {
        e=state(d,q,r);
        unsigned total=d->record_count;
        uint32_t zmax=r[1] && r[1]->kind==R3D_D24S8 ? 16777215u : 65535u;
        for (unsigned first=0;!e && first<q->count;first+=3) {
            unsigned count=0;
            if (ARRAY_SIZE(d->commands)-total<28) { e=-EINVAL; break; }
            e=draw_packet(q,zmax,first,d->commands+total,&count); total+=count;
        }
        d->record_count=total;
    }
    if (!e && (q->flags&R3D_COPY)) e=copy_resource(d,r[0],base(r[3]),descriptor(r[3],false),0);
    unsigned n=d->record_count;
    d->recording=false; d->record_count=0;
    if (e) return e; /* refused while recording: nothing was written */
    e=native_queue(d,d->commands,n);
    if (!e) {
        d->packets++;
        if (q->count) d->triangles+=q->count/3;
        if (q->flags&R3D_COPY) d->copies++;
    }
    return e;
}
/* The per-frame guard sample (16 words per page, both pages) of every
 * resident attachment of the presenting service except `skip`. Textures are
 * never an engine destination; their pages are checked by every upload. */
static int sample_attachments(struct savage3d_device *d,const struct render3d_resource *skip)
{
    const struct render3d_service *s=d->consumer;
    if (!s) return 0;
    for (unsigned i=0;i<R3D_CONTEXTS;i++) {
        const struct render3d_context *c=&s->contexts[i];
        if (!c->live || !c->hardware || !c->resources) continue;
        for (unsigned j=0;j<R3D_RESOURCES;j++) {
            const struct render3d_resource *r=&c->resources[j];
            if (!r->live || !r->hardware || !r->resident || r->kind==R3D_TEXTURE || !r->reserved ||
                (skip && r->offset==skip->offset) || !extent(d,r)) continue;
            int e=sampled_guards(d,r); if (e) return e;
        }
    }
    return 0;
}
/* Mesa 7.11.2 savageSwapBuffers on the retained ring, as mesa_present_from:
 * wait for the previous presentation's ticket only, sample the guards at
 * that proven point, queue mask, border and copy with the scanout marked
 * visible for hang classification, return without waiting.
 * fx-glwindow: `w` (optional) is the render3d windowed swap, as
 * mesa_present_from's: one copy per visible box at the window's position
 * (copy_area words, no border fill), then a wait for this ticket, because
 * the desktop may draw where a withdrawn box was as soon as this returns. */
static int scanout_native(struct savage3d_device *d,const struct render3d_resource *source,const struct fb_device *fb,
                          const struct render3d_window *w)
{
    int e=scanout_valid(d,source,fb); if (e) return e;
    if (w && w->count>R3D_WINDOW_BOXES) return -EOPNOTSUPP;
    if (w && !window_boxes_valid(w,source,fb)) return -EINVAL;
    if (w && !w->count) return 0;
    struct savage2d *s=d->engine;
    if (d->mesa_active) {
        /* Tickets never decrease; one from before an engine restart is void. */
        uint64_t previous=d->present_ticket<=s->drm_tail ? d->present_ticket : 0;
        if (previous>s->drm_done) {
            e=savage2d_drm_wait(s,previous);
            if (e) return release_state(d,e);
        }
        e=sampled_guards(d,source);
        if (!e) e=sample_attachments(d,source);
        if (e) {
            int drained=savage2d_drm_finish(s);
            return release_state(d,drained ? drained : e);
        }
    } else {
        e=sampled_guards(d,source);
        if (!e) e=sample_attachments(d,source);
        if (e) return e;
    }
    unsigned bytes=pixel_bytes(source),n=0;
    uint32_t bd=0x10000000u|(fb->bpp<<16)|(fb->pitch/bytes);
    unsigned ox=(fb->width-source->width)/2,oy=(fb->height-source->height)/2;
    uint32_t words[2+6+9*R3D_WINDOW_BOXES];
    words[n++]=0x960100d7u; words[n++]=UINT32_MAX;
    if (!w && (ox || oy || fb->width!=source->width || fb->height!=source->height)) {
        const uint32_t border[]={0x4bcc8c00u,0,bd,0,0,(fb->height<<16)|fb->width};
        memcpy(words+n,border,sizeof(border)); n+=6;
    }
    for (unsigned i=0;i<(w ? w->count : 1u);i++) {
        uint32_t sxy=0,dxy=(oy<<16)|ox,wh=(source->height<<16)|source->width;
        if (w) {
            uint32_t x=(uint32_t)w->box[i].x1,y=(uint32_t)w->box[i].y1;
            sxy=((y-(uint32_t)w->y)<<16)|(x-(uint32_t)w->x); dxy=(y<<16)|x;
            wh=((uint32_t)(w->box[i].y2-w->box[i].y1)<<16)|(uint32_t)(w->box[i].x2-w->box[i].x1);
        }
        const uint32_t copy[]={0x960400e2u,0,bd,base(source),descriptor(source,true),0x4bcc0900u,sxy,dxy,wh};
        memcpy(words+n,copy,sizeof(copy)); n+=9;
    }
    uint64_t visible=s->drm_visible;
    s->drm_visible=s->drm_tail+1;
    e=native_queue(d,words,n);
    if (e) {
        if (!s->quarantined) s->drm_visible=visible;
        return e;
    }
    s->drm_visible=d->present_ticket=s->drm_tail;
    d->copies++; d->scanouts++;
    if (w) {
        d->window_copies+=w->count;
        e=savage2d_drm_wait(s,d->present_ticket);
        if (e) return release_state(d,e);
    }
    return 0;
}
/* fx-glperf2 Decision 1: one synchronous EXA copy (the copy_resource words)
 * on the drained engine, with both offscreen ranges as the hang target,
 * the guards of what it touched sampled and the shared state restored. */
static int copy_sync(struct savage3d_device *d,const uint32_t words[9],
                     const struct render3d_resource *a,const struct render3d_resource *b)
{
    struct savage3d_saved_state saved;
    d->slice_started=now_us(d);
    int e=save_state(d,&saved); if (e) return e;
    hook_job(d,&saved,0);
    uint32_t first=a->offset,end=a->offset+a->reserved;
    if (b && b->offset<first) first=b->offset;
    if (b && b->offset+b->reserved>end) end=b->offset+b->reserved;
    d->engine->render3d_first=first; d->engine->render3d_end=end;
    e=setreg(d,0xd7,UINT32_MAX);
    if (!e) e=packet(d,words,9);
    if (!e) d->copies++;
    if (!e) e=guards_sample(d,a);
    if (!e && b) e=guards_sample(d,b);
    int restored=0;
    if (d->dirty && d->engine->cpu_safe && !d->engine->event_pending && !d->engine->quarantined) {
        d->slice_started=now_us(d);
        restored=restore_state(d,&saved);
    }
    if (d->dirty && savage2d_render3d_contained(d->engine)) {
        d->pending_tile=saved.tile; d->pending_power=saved.power; d->pending_valid=true;
    }
    hook_job(d,0,0);
    if (restored) { quarantine(d); return restored; }
    return e;
}
/* The deferred presentation copy, executed on demand (render3d.c). */
static int present_copy(void *device,const struct render3d_resource *source,struct render3d_resource *front)
{
    struct savage3d_device *d=device;
    if (!d || !d->locked || d->lost || !source || !front || !source->resident || !front->resident ||
        !extent(d,source) || !extent(d,front)) return -EINVAL;
    int e=native_drain(d); if (e) return e;
    const uint32_t words[]={0x960400e2u,base(front),descriptor(front,false),base(source),descriptor(source,true),
        0x4bcc0900u,0,0,(source->height<<16)|source->width};
    e=copy_sync(d,words,source,front);
    if (!e) d->materialized++;
    return e;
}
/* A front presented directly: its pixels are the leased scanout rectangle
 * (Linux DRI1 front buffer; Mesa 7.11.2 savage_xmesa.c 608-613 maps GL_FRONT
 * at the screen's frontOffset). Copy them back, framebuffer to front, with
 * the scanout's own words reversed. -EOPNOTSUPP: not this generation's. */
static int capture(void *device,struct render3d_resource *front)
{
    struct savage3d_device *d=device;
    if (!d || !d->locked || d->lost || !front || !front->resident || !extent(d,front)) return -EINVAL;
    const struct fb_device *fb=d->engine->fb;
    if (!fb || scanout_valid(d,front,fb)) return -EOPNOTSUPP;
    int e=native_drain(d); if (e) return e;
    unsigned bytes=pixel_bytes(front);
    uint32_t bd=0x10000000u|(fb->bpp<<16)|(fb->pitch/bytes);
    unsigned ox=(fb->width-front->width)/2,oy=(fb->height-front->height)/2;
    const uint32_t words[]={0x960400e2u,base(front),descriptor(front,false),0,bd,
        0x4bcc0900u,(oy<<16)|ox,0,(front->height<<16)|front->width};
    e=copy_sync(d,words,front,0);
    if (!e) d->captures++;
    return e;
}
/* render3d's engine claim: a retained native claim is resumed, never
 * re-entered; leaving parks it while batches are pending. */
static int backend_enter(void *device)
{
    struct savage3d_device *d=device;
    if (d && d->mesa_active) return d->native_ring ? mesa_resume(d) : -EBUSY;
    return enter(device);
}
static void backend_leave(void *device)
{
    struct savage3d_device *d=device;
    if (!d || !d->locked) return;
    if (d->mesa_active) mesa_park(d);
    else leave(d);
}
/* The display worker's maintenance (render3d_step): retire tickets, and
 * release an idle claim after SAVAGE3D_MESA_HOLD_US (savage3d_mesa_poll).
 * A passing claim conflict is retried at the next step. */
static int maintain(void *device)
{
    struct savage3d_device *d=device;
    if (!d || !d->mesa_active || !d->native_ring || d->locked) return 0;
    int e=savage3d_mesa_poll(d);
    return e==-EBUSY || e==-EAGAIN ? 0 : e;
}
