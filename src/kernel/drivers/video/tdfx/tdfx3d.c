/* Original CiukiOS helpers using the register facts in pinned Glide3.
 * See docs/design/f7-family-3dfx-voodoo.md for provenance and limitations.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "tdfx3d.h"
#include "registers.h"

static bool valid_chip(enum tdfx3d_chip chip)
{ return chip==TDFX3D_VOODOO3 || chip==TDFX3D_VSA100 || chip==TDFX3D_BANSHEE; }

int tdfx3d_chip_of(uint16_t vendor,uint16_t device,enum tdfx3d_chip *out)
{
    if (!out) return -EINVAL;
    /* Authoritative match stays in driver.c.
     * fx-tdfxall: 0007 is the DDX's PCI_CHIP_VOODOO4 (tdfx.h:81) and lies in
     * Glide's Napalm range (fxhal.h:51-55, minihwc.h:520-524), as 0009.
     * fx-tdfxold: 0003 Banshee (fxhal.h:48 SST_DEVICE_ID_H3; one TMU,
     * gpci.c:1168-1171); 0004 the DDX's PCI_CHIP_VELOCITY (tdfx.h:79,
     * card type Voodoo3_Unknown, tdfx_driver.c:157), Glide's
     * SST_DEVICE_ID_H4 "Avenger low speed" (fxhal.h:49; two TMUs,
     * gpci.c:1172-1179; GR_HARDWARE "Voodoo3", diget.c:906-908). */
    switch (vendor==0x121a ? device : 0) {
    case 3: *out=TDFX3D_BANSHEE; return 0;
    case 4: case 5: *out=TDFX3D_VOODOO3; return 0;
    case 7: case 9: *out=TDFX3D_VSA100; return 0;
    default: return -EOPNOTSUPP;
    }
}

int tdfx3d_chip_limits(uint16_t vendor,uint16_t device,struct tdfx3d_limits *out)
{
    enum tdfx3d_chip chip;
    if (!out) return -EINVAL;
    /* Mesa 7.11.2 tdfx_context.h:187-203, tdfx_context.c:267-289 (Banshee:
     * one texture unit). Glide H3 h3defs.h:515-532, H5 h3defs.h:1027-1044. */
    if (tdfx3d_chip_of(vendor,device,&chip)) return -EOPNOTSUPP;
    bool h3=tdfx3d_h3(chip);
    *out=(struct tdfx3d_limits){
        .address_bytes=h3 ? 16u*1024*1024 : 64u*1024*1024,
        .texture_size=h3 ? 256u : 2048u,
        .texture_levels=h3 ? 9u : 12u,
        .color_bytes=h3 ? 2u : 4u,
        .depth_bytes=h3 ? 2u : 4u,.texture_units=tdfx3d_tmus(chip)};
    return 0;
}

bool tdfx3d_framebuffer_format(enum tdfx3d_chip chip,const struct fb_device *fb)
{
    if (!fb || !valid_chip(chip) || fb->blue_pos) return false;
    if (tdfx3d_h3(chip))
        return fb->bpp==16 && fb->red_pos==11 && fb->green_pos==5 &&
            fb->red_size==5 && fb->green_size==6 && fb->blue_size==5;
    return fb->bpp==32 && fb->red_pos==16 && fb->green_pos==8 &&
        fb->red_size==8 && fb->green_size==8 && fb->blue_size==8;
}

static uint64_t page_up(uint64_t n)
{ return (n+TDFX3D_PAGE-1)&~(uint64_t)(TDFX3D_PAGE-1); }

static void region(struct tdfx3d_region *r,uint32_t *cursor,uint32_t bytes)
{
    uint32_t padded=(uint32_t)page_up(bytes);
    *r=(struct tdfx3d_region){.reserved={*cursor,padded+2*TDFX3D_PAGE},
        .payload={*cursor+TDFX3D_PAGE,bytes}};
    *cursor+=r->reserved.bytes;
}

int tdfx3d_plan_vram(enum tdfx3d_chip chip,struct render3d_extent heap,
    const struct render3d_extent *excluded,unsigned count,uint32_t w,uint32_t h,
    struct tdfx3d_plan *out)
{
    if (!out || !valid_chip(chip) || count>TDFX3D_EXCLUSIONS || (count && !excluded) ||
        !w || !h || w>R3D_MAX_SIZE || h>R3D_MAX_SIZE || !heap.first || !heap.bytes ||
        (heap.first&(TDFX3D_PAGE-1)) || (heap.bytes&(TDFX3D_PAGE-1)) ||
        heap.first>UINT32_MAX-heap.bytes) return -EINVAL;
    for (unsigned i=0;i<count;i++)
        if (!excluded[i].bytes || excluded[i].first>UINT32_MAX-excluded[i].bytes) return -EINVAL;

    /* Hardware address fields, not a replacement for measured VRAM.
     * Linear strides: H3 h3defs.h:525-532; H5:1039-1044. */
    uint32_t limit=tdfx3d_h3(chip) ? 16u*1024*1024 : 64u*1024*1024;
    uint32_t end=heap.first+heap.bytes;
    if (end>limit) end=limit;
    if (heap.first>=end) return -ENOMEM;
    uint32_t first=0,bytes=0;
    /* Every maximal free interval starts at heap.first or after an
     * exclusion. This works for unsorted, overlapping and unaligned holes,
     * without a page-by-page walk or a large stack array. */
    for (unsigned candidate=0;candidate<=count;candidate++) {
        uint64_t start=candidate ? page_up((uint64_t)excluded[candidate-1].first+
            excluded[candidate-1].bytes) : heap.first;
        if (start<heap.first || start>=end) continue;
        uint32_t stop=end;
        bool inside=false;
        for (unsigned i=0;i<count;i++) {
            uint64_t a=excluded[i].first,b=a+excluded[i].bytes;
            if (start>=a && start<b) { inside=true; break; }
            if (a>start && a<stop) stop=(uint32_t)a&~(TDFX3D_PAGE-1u);
        }
        if (!inside && stop>start && stop-start>bytes) {
            first=(uint32_t)start; bytes=stop-first;
        }
    }
    unsigned bpp=tdfx3d_h3(chip) ? 2u : 4u,units=tdfx3d_tmus(chip);
    struct tdfx3d_plan p={.heap={first,bytes},
        .color_pitch=(w*bpp+15u)&~15u,.depth_pitch=(w*bpp+15u)&~15u,
        .linear_pitch=(w*4u+15u)&~15u};
    uint64_t color=page_up((uint64_t)p.color_pitch*h),depth=page_up((uint64_t)p.depth_pitch*h);
    uint64_t linear=page_up((uint64_t)p.linear_pitch*h);
    uint64_t surfaces=2*color+depth+linear+8*TDFX3D_PAGE;
    uint64_t minimum=surfaces+units*(TDFX3D_TMU_MIN+2*TDFX3D_PAGE);
    if (minimum>bytes) return -ENOMEM;
    uint32_t at=first;
    region(&p.color[0],&at,p.color_pitch*h);
    region(&p.color[1],&at,p.color_pitch*h);
    region(&p.depth,&at,p.depth_pitch*h);
    region(&p.linear,&at,p.linear_pitch*h);
    /* Non-UMA partition model: H3 gsst.c:1171-1195. Each TMU gets a
     * disjoint, guarded pool. This does not implement resource residency.
     * fx-tdfxold: Banshee's single TMU takes the whole pool; tmu[1] stays
     * empty. */
    uint32_t available=bytes-(at-first)-2*units*TDFX3D_PAGE;
    uint32_t half=units==1 ? available : (available/2)&~(TDFX3D_PAGE-1u);
    region(&p.tmu[0],&at,half);
    if (units==2) region(&p.tmu[1],&at,available-half);
    *out=p;
    return 0;
}

int tdfx3d_fixed_ieee(int32_t value,unsigned fractional,uint32_t *out)
{
    if (!out || fractional>30) return -EINVAL;
    if (!value) { *out=0; return 0; }
    uint32_t sign=value<0 ? 0x80000000u : 0;
    uint32_t magnitude=value<0 ? 0u-(uint32_t)value : (uint32_t)value;
    unsigned top=31;
    while (!(magnitude&(1u<<top))) top--;
    uint32_t exponent=127u+top-fractional, significand;
    if (top<=23) significand=magnitude<<(23-top);
    else {
        unsigned shift=top-23;
        significand=magnitude>>shift;
        uint32_t remainder=magnitude&((1u<<shift)-1u),half=1u<<(shift-1);
        if (remainder>half || (remainder==half && (significand&1u))) {
            significand++;
            if (significand==0x1000000u) { significand>>=1; exponent++; }
        }
    }
    *out=sign|(exponent<<23)|(significand&0x7fffffu);
    return 0;
}

uint16_t tdfx3d_rgb565(uint32_t c)
{ return (uint16_t)(((c>>8)&0xf800u)|((c>>5)&0x7e0u)|((c>>3)&31u)); }

uint32_t tdfx3d_xrgb8888(uint16_t c)
{
    uint32_t r=c>>11,g=(c>>5)&63u,b=c&31u;
    return 0xff000000u|(((r<<3)|(r>>2))<<16)|(((g<<2)|(g>>4))<<8)|((b<<3)|(b>>2));
}

static bool valid_io(const struct tdfx_io *io)
{ return io && io->read && io->now && io->delay; }

int tdfx3d_wait(const struct tdfx_io *io,unsigned slots,bool idle,struct tdfx3d_wait_result *out)
{
    if (!out || !valid_io(io) || slots>31) return -EINVAL;
    struct tdfx3d_wait_result r={0};
    uint64_t start=io->now(io->ctx),previous=start;
    unsigned stable=0;
    for (unsigned i=0;i<TDFX_POLL_LIMIT;i++) {
        r.status=io->read(io->ctx,STATUS); r.reads++;
        uint64_t now=io->now(io->ctx);
        if (now<previous || r.status==UINT32_MAX) { *out=r; return -EIO; }
        previous=now; r.elapsed_us=now-start;
        if (r.elapsed_us>=TDFX_WAIT_US) { *out=r; return -ETIMEDOUT; }
        if ((r.status&31u)>=slots && (!idle || !(r.status&STATUS_BUSY))) {
            if (!idle || ++stable==3) { *out=r; return 0; }
        } else stable=0;
        if (io->delay(io->ctx,5)) { *out=r; return -EIO; }
    }
    *out=r;
    return -ETIMEDOUT;
}

int tdfx3d_fence(const struct tdfx_io *io,struct tdfx3d_wait_result *out)
{
    if (!out || !valid_io(io) || !io->write || !io->drain) return -EINVAL;
    io->drain(io->ctx);
    struct tdfx3d_wait_result room={0},idle={0};
    int e=tdfx3d_wait(io,1,false,&room);
    if (e) { *out=room; return e; }
    /* H3/H5 h3regs.h nopCMD, offset 0x120 in SST_3D_OFFSET.
     * Exactly the existing owner's ordered fence, never a draw/reset. */
    io->write(io->ctx,CMD_3D,CMD_3D_NOP);
    e=tdfx3d_wait(io,0,true,&idle);
    idle.touched=true; idle.reads+=room.reads;
    idle.elapsed_us+=room.elapsed_us;
    *out=idle;
    if (!e) io->drain(io->ctx);
    return e;
}
