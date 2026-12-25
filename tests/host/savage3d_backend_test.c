/* Packet interpreter independent of the producer and scalar renderer. Uses
 * the unchanged 2D fixture's production owner, status/event and fbdev locks.
 * Host floating point decodes IEEE fixtures; kernel objects remain FP-free.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "savage2d_fixture.inc"
#include <math.h>
#include "../../src/kernel/drivers/video/s3savage/savage3d.h"
#include "../../src/kernel/drivers/video/s3savage/mesa_drm.h"
#include "../../sdk/win32/opengl32/encode.h"
static struct savage3d_device gpu3d;
static struct render3d_service scratch3d;
static struct render3d_service reference3d;
static uint8_t ram3d[0x7ff000];
static uint8_t *ram_storage3d;
static uint32_t batch3d[32], count3d, need3d;
static unsigned draw3d, copy3d, writes3d, memory3d, corruption3d, allocations3d;
/* fx-q3-savage: scissored triangles and clears the model executed. */
static unsigned scissored3d, scissored_clears3d;
static bool dropping3d, bad_restore3d, black_texture3d;
static uint32_t restore_pbd3d[2];
static unsigned restore_drops3d;
static void restore_fixture3d(void)
{
    /* Upstream SetGBD initializes PBD; it is no longer implicitly zero. */
    restore_pbd3d[0]=m.reg[0x8170/4];restore_pbd3d[1]=m.reg[0x8174/4];
    restore_drops3d=0;
}
/* fx-savage3d: the T23 answers FFFFFFFFh for the 3D state block (MM485xx);
 * power_stuck3d ignores MM48C24 writes; power_writes3d counts them. */
static bool state_block_dead3d, power_stuck3d;
static unsigned power_writes3d, probe_power_writes3d;
static uint32_t firmware_power3d;
static unsigned probe_fault3d,probe_packets3d;
static bool sweep_expire3d,sweep_seed_expire3d,sweep_seed_expired3d;
static bool sweep_bit7_works3d,sweep_bit7_expire3d;
static bool sweep_reset_fail3d,probe_img23_colors3d;
static int probe_color_bias3d;
static unsigned fullsize_color_fault3d;
/* fx-t31 (T23 img31c BOOT.LOG 345/352/357/475/485/490/499): the chip's
 * accepted colour deviation (fx-t24 round 3, up to three levels) applied
 * to the precision phases (precision_bias3d) and to the full-size/attachment
 * gates (gate_bias3d), and the 24-bit Z the chip stores with 16 significant
 * bits of the float it was sent (d24_significant_bits3d; img31c 0080007f). */
static int precision_bias3d, gate_bias3d;
static unsigned d24_significant_bits3d;
static long double gate_lod_bias3d; /* mip LOD offset in the full-size phases */
static unsigned clear_busy_us3d, clear_busy_count3d;
static uint64_t clear_busy_until3d;
static uint32_t clear_event3d;
/* fx-t26 lead decision: the first clear never completes (MM48C60 stays
 * 07400000, the img26 value) until a CR66 reset, which may or may not end
 * it (m.clear_on_reset). */
static bool clear_hang3d;
/* fx-t30 (img30): the engine draws a fenced triangle list for fence_busy_us3d
 * after its EVENT word (MM48C60 07800000 meanwhile: 3D busy, 2D idle). */
static uint64_t fence_busy_us3d,fence_busy_until3d;
static uint32_t fence_event3d;
static unsigned fence_busy_count3d;
static bool triangles_pending3d;
/* fx-t29 (img29): a CPU stall of stall_us3d after triangle stall_triangle3d
 * of the gate (6 in the three two-triangle phases, then the 256-list). */
static unsigned stall_triangle3d,triangles3d;
static uint64_t stall_us3d;
/* fx-t29 review item 6: from triangle ge_triangle3d the engine stops
 * publishing events and MM48C60 reads 07c00000 (FIFO count kept), also after
 * the CR66 reset (img29): the 3D-only containment. */
static unsigned ge_triangle3d;
static bool ge_hung3d;
static unsigned sweep_alias_reads3d;
static bool probe_capture3d;
static uint32_t probe_stream3d[25][30];
static unsigned probe_sizes3d[25];
static void probe2_no_texture3d(void);
/* fx-savage3d2, T23 beta-img13 (e53ffd38): MM48C24 reads bit 13 back as 1
 * whatever is written (firmware 3F00h, 1F17h -> 3F17h); MM850C reads 0 and
 * keeps no write (bit 15 of the old AGD write failed its readback, -5 in
 * phase 2); tile_dead3d: an MM48C40 write that does not stick. */
static uint32_t power_reserved3d;
static bool agd_dead3d, tile_dead3d;
static uint32_t read_t23_3d(void *ctx,uint32_t reg)
{
    if (state_block_dead3d && reg>=0x48500 && reg<0x48600) return UINT32_MAX;
    if (agd_dead3d && reg==0x850c) return 0;
    if (reg==SAVAGE3D_BCI_POWER) return model_read(ctx,reg)|power_reserved3d;
    return model_read(ctx,reg);
}
static unsigned read_delay3d,attachment_fault3d,scanout_copies3d,memory_writes3d;
/* A completed aperture read interrupted by firmware/IRQ work. */
static unsigned read_stall_us3d,guard_stall_us3d;
/* fx-savprobe (savage3d_savprobe.inc): the case, and time that passes after a completed clear. */
static unsigned savprobe_case3d,savprobe_gap_us3d;
/* fx-q3-savage: aperture/linear write cost in ns (the T23's estimated
 * ~0.4 us per uncached VRAM write), accumulated into the fake clock. */
static unsigned write_delay_ns3d,write_carry_ns3d;
static uint64_t fragments3d;
static bool slow_guard3d;
static bool background_minimum3d;
/* fx-t30 (T23 img30): integer_center samples each pixel where Mesa 7.7's
 * savage SUBPIXEL_X -0.5 / SUBPIXEL_Y -0.375 (savagecontext.h) put the
 * hardware's point in window coordinates, (x+0.5, y+0.375): an eighth of
 * a pixel above the centre the scalar reference uses, so a centre exactly
 * on a hypotenuse x+y=c is inside for the hardware and a top-left-rule
 * tie for the reference. Raster gates only (precision_phase==0). */
/* fx-t31 review: span_reciprocal N models a perspective divide that takes
 * the reciprocal of 1/W once per N-pixel span (hardware x multiple of N)
 * and multiplies each pixel's interpolated U/W by it. With N=2 the 640x480
 * ramp of precision phase 0 gives the T23's ff0c0d00 at 1:0 (texel 12.1
 * against the reference's 14.4) while 0:0 stays exact, as recorded
 * (img31c BOOT.LOG 345). No single such model also gives the 1024x768
 * ff040d00 at 0:0 (475); the hardware profile records decide. */
/* fx-t34 (T23 img34 precision profiles): eml_level N models what the chip
 * did with EML=0 (RE046-B p. 190: "treat texture as a single map level")
 * and MAX D LEVEL 15: wherever a stage-0 sample's normalized coordinate
 * lay outside [0,1] (the precision ramps, u -2..2) it read level min(N,
 * MAX D LEVEL) by point lookup (1024x768 perspective row 0: 4,8,12,...,68,
 * the level-2 texels x*255/63); in-range samples (the full-size phases,
 * the magnified centre profile) read level 0. A fixture model of the
 * recorded words, not a claim about the silicon's rule. */
struct sampling_model3d { unsigned interpolant_bits, address_bits, filter_bits; bool round_weights, affine, integer_center; long double bias; unsigned address_integer_bits; unsigned span_reciprocal; long double position_px; unsigned eml_level; bool savage_mip; };
static struct sampling_model3d sampling3d={24,12,8,false,false,false,0,14,0,0,0,false};
static unsigned probe_filter_bits3d;
static unsigned probe_address_bits3d;
static long double probe_lod_bias3d;
static uint32_t physical3d(uint32_t address,unsigned bytes)
{
    CHECK(address>=gpu3d.heap.first && (uint64_t)address+bytes<=gpu3d.heap.first+gpu3d.heap.bytes);
    return address-gpu3d.heap.first;
}
/* Independent destination tile model: 128 bytes wide x 16 rows / tile,
 * with row-major 8x8-pixel subtiles (Mesa tileInfo_pro; T23 img23 samples).
 * A tiled aperture is an alias, and its 4/8 KiB pitch is not physical pitch. */
static uint32_t destination3d(uint32_t base,unsigned pitch,unsigned bytes,unsigned x,unsigned y)
{
    unsigned byte_x=x*bytes, tiles=pitch/128, sub=8*bytes;
    return base+(y/16*tiles+byte_x/128)*2048+
        ((y%16)/8*(128/sub)+byte_x%128/sub)*(sub*8)+(y%8)*sub+byte_x%sub;
}
static uint32_t load3d(uint32_t address,unsigned bytes)
{
    uint32_t value=0; memcpy(&value,(ram_storage3d ? ram_storage3d : ram3d)+physical3d(address,bytes),bytes); return value;
}
static void store3d(uint32_t address,uint32_t value,unsigned bytes)
{ memcpy((ram_storage3d ? ram_storage3d : ram3d)+physical3d(address,bytes),&value,bytes); }
static long double ieee3d(uint32_t word)
{ float v; memcpy(&v,&word,4); return v; }
/* f7-15: attachments stay resident in VRAM; a fixture that inspects shadows
 * first downloads the stale ones through the production READ path. */
static void sync3d(struct render3d_service *s)
{
    for (unsigned i=0;i<R3D_CONTEXTS;i++) {
        struct render3d_context *c=&s->contexts[i];
        if (!c->live || !c->resources) continue;
        for (unsigned j=0;j<R3D_RESOURCES;j++) {
            struct render3d_resource *r=&c->resources[j];
            if (!r->live || !r->stale) continue;
            void *copy=malloc(r->bytes); CHECK(copy);
            CHECK(!render3d_readback(s,c->process,c->handle,r->handle,copy,r->bytes) && !r->stale);
            free(copy);
        }
    }
}
#include "savage3d_sampling.inc"
static uint32_t expand_color565_3d(uint32_t p) {
    unsigned r=p>>11&31,g=p>>5&63,b=p&31;
    return 0xff000000u|((r<<3|r>>2)<<16)|((g<<2|g>>4)<<8)|(b<<3|b>>2);
}
static void raster3d(void)
{
    CHECK(batch3d[0]==0x800300c8u || batch3d[0]==0x80030008u);
    unsigned stride=batch3d[0]==0x80030008u ? 9 : 7;
    uint32_t zctrl=m.reg[0x485d4/4],local=m.reg[0x48584/4];
    /* Triangles run only in S3's SuperSavage clock configuration (MM48C24). */
    CHECK((m.reg[0x48c24/4]&SAVAGE3D_POWER_DOCUMENTED)==(SAVAGE3D_VENDOR_POWER&SAVAGE3D_POWER_DOCUMENTED));
    bool depth_enabled=zctrl&0x20u,depth_write=local&0x08000000u;
    unsigned comparison=zctrl&7u;
    CHECK((zctrl&~0x00ff0027u)==0x80000000u); /* integer D16, W-to-Z */
    CHECK(m.reg[0x48578/4]==0); /* not the actual local-control address */
    CHECK(!(local&~0xde000077u) && (local&0xc0000000u)==0xc0000000u);
    CHECK(!depth_write || depth_enabled);
    CHECK(m.reg[0x485e8/4]==0x00001818u && m.reg[0x485ec/4]==0x4f000000u);
    uint32_t dc=m.reg[0x485dc/4],zc=m.reg[0x485d8/4],td=m.reg[0x485a8/4];
    bool d24=zc&0x80000000u;
    unsigned zbytes=d24 ? 4 : 2,zmax=d24 ? 16777215u : 65535u;
    uint32_t stencil=m.reg[0x485d0/4];
    bool stencil_enabled=stencil&8u;
    CHECK(!stencil_enabled || (d24 && depth_enabled));
    bool textured=td&0x02000000u,second=td&0x04000000u;
    CHECK(second==(stride==9));
    CHECK(!!(td&0x01000000u)==second); /* required texture blending loop */
    uint32_t cb=((dc>>8)&0x3fff)*2048,zb=(zc&0x3fff)*2048;
    unsigned cp=(dc&127)*128,zp=((zc>>25)&63)*128;
    /* RE046-B p. 204, Mesa savageRegDestCtrl, vendor ICD 6957f2a3:
     * bit 31 is DPF. Bit 7 is reserved, never a format selector. */
    CHECK(!(dc&0x7fc00000u));
    CHECK(!!(dc&0x80u)==(gpu3d.sweep_active==13));
    bool color565=!(dc&0x80000000u); unsigned colorbytes=color565 ? 2 : 4;
    /* fx-q3-savage: DrawCtrl0/DrawCtrl1 carry the inclusive scissor box
     * (Linux savage_emit_clip_rect_s4); nothing outside it is written. */
    uint32_t scissor=m.reg[0x485e4/4],scissor0=m.reg[0x485e0/4];
    unsigned sx0=scissor0&0x7ff,sy0=(scissor0>>12)&0xfff;
    unsigned width=(scissor&0x7ff)+1,height=((scissor>>12)&0xfff)+1;
    CHECK(width<=1024 && height<=1024 && sx0<width && sy0<height && width*colorbytes<=cp && cp<=1024*4);
    CHECK(!depth_enabled || width*zbytes<=zp);
    long double x[3],y[3],z[3],u[3],v[3],u1[3],v1[3],rw[3]; uint32_t colors[3];
    for (unsigned i=0;i<3;i++) {
        const uint32_t *p=batch3d+1+i*stride;
        x[i]=ieee3d(p[0])+0.5L; y[i]=ieee3d(p[1])+0.375L;
        z[i]=ieee3d(p[2]); rw[i]=ieee3d(p[3]); colors[i]=p[4]; u[i]=ieee3d(p[5]); v[i]=ieee3d(p[6]);
        u1[i]=second ? ieee3d(p[7]) : 0; v1[i]=second ? ieee3d(p[8]) : 0;
    }
    long double area=(x[1]-x[0])*(y[2]-y[0])-(y[1]-y[0])*(x[2]-x[0]);
    if (!area) { draw3d++; return; }
    if (area<0) {
        /* Culling is disabled. Normalize winding together with attributes. */
        long double *attributes[]={x,y,z,u,v,rw,u1,v1};
        for (unsigned i=0;i<8;i++) {
            long double tmp=attributes[i][1]; attributes[i][1]=attributes[i][2]; attributes[i][2]=tmp;
        }
        uint32_t tmp=colors[1]; colors[1]=colors[2]; colors[2]=tmp; area=-area;
    }
    bool inclusive[3];
    for (unsigned i=0;i<3;i++) {
        unsigned from=(i+1)%3,to=(i+2)%3;
        inclusive[i]=y[to]<y[from] || (y[to]==y[from] && x[to]>x[from]);
    }
    unsigned left=(unsigned)fmaxl(sx0,floorl(fminl(x[0],fminl(x[1],x[2]))));
    unsigned right=(unsigned)fminl(width,ceill(fmaxl(x[0],fmaxl(x[1],x[2]))));
    unsigned top=(unsigned)fmaxl(sy0,floorl(fminl(y[0],fminl(y[1],y[2]))));
    unsigned bottom=(unsigned)fminl(height,ceill(fmaxl(y[0],fmaxl(y[1],y[2]))));
    if (sx0 || sy0) scissored3d++;
    for (unsigned yy=top;yy<bottom;yy++) for (unsigned xx=left;xx<right;xx++) {
        long double px=xx+0.5L,py=yy+(sampling3d.integer_center && !gpu3d.precision_phase ? 0.375L : 0.5L);
        /* Keep exact edge numerators until the last division. Normalizing
         * each weight first can move an exact nearest-sampling boundary. */
        long double a=(x[1]-px)*(y[2]-py)-(y[1]-py)*(x[2]-px);
        long double b=(x[2]-px)*(y[0]-py)-(y[2]-py)*(x[0]-px);
        long double c=(x[0]-px)*(y[1]-py)-(y[0]-py)*(x[1]-px);
        if (a<0 || b<0 || c<0 || (!a && !inclusive[0]) || (!b && !inclusive[1]) || (!c && !inclusive[2])) continue;
        long double zsent=(a*z[0]+b*z[1]+c*z[2])/area;
        if (d24_significant_bits3d && d24) {
            /* The stored 24-bit Z keeps only the top significant bits of
             * the float the vertex carried (T23 img31c: 3EFFFFFF -> 7FFF80). */
            int exponent; long double mantissa=frexpl(zsent,&exponent),scale=ldexpl(1,d24_significant_bits3d);
            zsent=ldexpl(floorl(mantissa*scale)/scale,exponent);
        }
        unsigned depth=(unsigned)(zsent*zmax+0.5L);
        uint32_t da=depth_enabled ? destination3d(zb,zp,zbytes,xx,yy) : 0;
        uint32_t old=depth_enabled ? load3d(da,zbytes) : 0;
        bool zpass=!depth_enabled || compare3d(depth,old&zmax,comparison);
        bool spass=!stencil_enabled || compare3d((zctrl>>16&255)&(stencil>>4&255),
            (old>>24)&(stencil>>4&255),stencil&7);
        if (!dropping3d && !stencil_enabled && !zpass) continue;
        /* fx-t31 (lead decision): position_px moves the attribute sample
         * along x by a sub-pixel amount while coverage keeps the centre,
         * the deviation class img31c showed (0.4/0.7 px at the left edge). */
        if (sampling3d.position_px) {
            long double sx=px+sampling3d.position_px;
            a=(x[1]-sx)*(y[2]-py)-(y[1]-py)*(x[2]-sx);
            b=(x[2]-sx)*(y[0]-py)-(y[2]-py)*(x[0]-sx);
            c=area-a-b;
        }
        long double rhw=a*rw[0]+b*rw[1]+c*rw[2];
        uint32_t color=0;
        for (unsigned shift=0;shift<32;shift+=8) {
            long double diffuse=(a*((colors[0]>>shift)&255)+b*((colors[1]>>shift)&255)+c*((colors[2]>>shift)&255))/area;
            color|=(uint32_t)(diffuse+.5L)<<shift;
        }
        uint32_t diffuse=color;
        for (unsigned stage=0;stage<2;stage++) {
            if (!(stage ? second : textured)) continue;
            long double *us=stage ? u1 : u,*vs=stage ? v1 : v;
            long double denom=interpolant3d(rhw/area);
            if (sampling3d.span_reciprocal) {
                long double sx=floorl((long double)xx/sampling3d.span_reciprocal)*sampling3d.span_reciprocal+0.5L;
                long double sa=(x[1]-sx)*(y[2]-py)-(y[1]-py)*(x[2]-sx);
                long double sb=(x[2]-sx)*(y[0]-py)-(y[2]-py)*(x[0]-sx);
                long double sc=area-sa-sb;
                denom=interpolant3d((sa*rw[0]+sb*rw[1]+sc*rw[2])/area);
            }
            long double uu=interpolant3d((a*interpolant3d(us[0]*rw[0])+b*interpolant3d(us[1]*rw[1])+c*interpolant3d(us[2]*rw[2]))/area)/denom;
            long double vv=interpolant3d((a*interpolant3d(vs[0]*rw[0])+b*interpolant3d(vs[1]*rw[1])+c*interpolant3d(vs[2]*rw[2]))/area)/denom;
            if (sampling3d.affine) { uu=(a*us[0]+b*us[1]+c*us[2])/area; vv=(a*vs[0]+b*vs[1]+c*vs[2])/area; }
            uu=interpolant3d(uu); vv=interpolant3d(vv);
            long double rho=0;
            for (unsigned axis=0;axis<2;axis++) {
                long double aa=a+(axis ? x[2]-x[1] : y[1]-y[2]);
                long double bb=b+(axis ? x[0]-x[2] : y[2]-y[0]);
                long double cc=area-aa-bb,den=aa*rw[0]+bb*rw[1]+cc*rw[2];
                long double un=(aa*us[0]*rw[0]+bb*us[1]*rw[1]+cc*us[2]*rw[2])/den;
                long double vn=(aa*vs[0]*rw[0]+bb*vs[1]*rw[1]+cc*vs[2]*rw[2])/den;
                unsigned desc=td>>(stage*12),tw=1u<<(desc&15),th=1u<<(desc>>4&15);
                long double du=fabsl(un-uu)*tw,dv=fabsl(vn-vv)*th;
                if (du>rho) rho=du;
                if (dv>rho) rho=dv;
            }
            color=combine3d(diffuse,color,sample3d(stage,uu,vv,rho),stage);
        }
        if (black_texture3d && textured && !(sweep_bit7_works3d && (dc&0x80u))) color&=0xff000000u;
        fragments3d++;
        uint32_t dc1=m.reg[0x485e4/4];
        if ((dc1&0x80000000u) && !compare3d(color>>24,m.reg[0x485e0/4]>>24,dc1>>28&7)) continue;
        CHECK(!(dc1&0x80000000u) || (local&0x02000000u));
        if (stencil_enabled) {
            unsigned op=stencil>>(!spass ? 20 : !zpass ? 23 : 26)&7;
            unsigned value=old>>24;
            if (op==1) value=0;
            else if (op==2) value=zctrl>>16&255;
            else if (op==3 && value<255) value++;
            else if (op==4 && value) value--;
            else if (op==5) value^=255;
            unsigned mask=stencil>>12&255;
            value=((old>>24)&~mask)|(value&mask);
            old=(old&0xffffffu)|(value<<24);
            store3d(da,old,zbytes);
        }
        if (!spass || (!dropping3d && !zpass)) continue;
        uint32_t ca=destination3d(cb,cp,colorbytes,xx,yy);
        uint32_t dest=load3d(ca,colorbytes);
        if (color565) dest=expand_color565_3d(dest);
        color=blend3d(color,dest,local);
        /* fx-t31: the chip's accepted RGB deviation on the gate scenes. */
        int gate_bias=gpu3d.precision_phase ? precision_bias3d : gpu3d.fullsize_testing ? gate_bias3d : 0;
        if (gate_bias) {
            uint32_t adjusted=color&0xff000000u;
            for (unsigned shift=0;shift<24;shift+=8) {
                int c=(int)(color>>shift&255)+gate_bias;
                adjusted|=(uint32_t)(c<0 ? 0 : c>255 ? 255 : c)<<shift;
            }
            color=adjusted;
        }
        /* Quantize produced RGB before COPY. No coordinate/depth or
         * cleared-outside pixel is changed by this independent fixture. */
        if (gpu3d.probing && !gpu3d.diagnosing && probe_color_bias3d) {
            /* Pin the scalar Gouraud center before applying the boundary
             * error; the rest of the packet interpreter is independent. */
            if (gpu3d.minimum_round==3 && xx==16 && yy==16) color=0xff291722u;
            uint32_t adjusted=color&0xff000000u;
            for (unsigned shift=0;shift<24;shift+=8) {
                int c=(int)(color>>shift&255)+probe_color_bias3d;
                adjusted|=(uint32_t)(c<0 ? 0 : c>255 ? 255 : c)<<shift;
            }
            color=adjusted;
        }
        if (probe_img23_colors3d && gpu3d.minimum_round==1 && !gpu3d.diagnosing) {
            if (color==0xff4080c0u) color=0xff4181c3u;
            else if (color==0xffc04080u) color=0xffc34082u;
        }
        if (color565) color=((color>>8)&0xf800)|((color>>5)&0x7e0)|((color>>3)&31);
        if (local&0x04000000u) store3d(ca,color,colorbytes);
        if (depth_write) store3d(da,((d24 ? old&0xff000000u : 0)|depth)^(attachment_fault3d==1 ? 0x100u : attachment_fault3d==2 ? 0x1000000u : 0),zbytes);
    }
    draw3d++;
}
static void interpret3d(void)
{
    uint32_t cmd=batch3d[0];
    if (probe_capture3d && probe_packets3d<25) {
        memcpy(probe_stream3d[probe_packets3d],batch3d,need3d*sizeof(uint32_t));
        probe_sizes3d[probe_packets3d++]=need3d;
    }
    if ((cmd&0xff000000)==0x96000000) {
        unsigned n=(cmd>>16)&255,reg=cmd&65535;
        CHECK(n+1==need3d);
        for (unsigned i=0;i<n;i++) {
            uint32_t addr=reg+i==0xd7 ? 0x8128 : reg+i>=0xe2 ? 0x8170+(reg+i-0xe2)*4 : 0x4850c+(reg+i)*4;
            CHECK(addr!=0x8168 && addr!=0x816c); /* retained GBD */
            /* A dropped PBD/SBD restore (the shared 2D descriptors). */
            bool drop=bad_restore3d && reg==0xe2 && draw3d &&
                batch3d[1]==restore_pbd3d[0] && batch3d[2]==restore_pbd3d[1];
            if (drop) restore_drops3d++;
            else m.reg[addr/4]=batch3d[i+1];
            if (sweep_reset_fail3d && gpu3d.sweep_active==13 && reg==0x34 && !(batch3d[i+1]&0x80u))
                m.event_dead=true; /* reset submitted, no completion proof */
        }
    } else if (cmd==0x4bcc8c00) {
        CHECK(need3d==6);
        uint32_t bd=batch3d[2]; unsigned bytes=(bd>>16&255)/8,w=batch3d[5]&65535,h=batch3d[5]>>16;
        unsigned x0=batch3d[4]&0xfff,y0=batch3d[4]>>16&0xfff;
        bool front=batch3d[1]==0;
        CHECK((bd&0x13000000u)==(front ? 0x10000000u : 0x11000000u) && !(batch3d[4]&0xf000f000u));
        CHECK(!front || !batch3d[4]);
        if (batch3d[4]) scissored_clears3d++;
        m.reg[0x8170/4]=batch3d[1]; m.reg[0x8174/4]=bd;
        uint32_t mask=m.reg[0x8128/4];
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
            if (front) {
                CHECK(w==device.width && h==device.height && bytes==device.bpp/8 && mask==UINT32_MAX);
                memcpy(device.mapped+y*device.pitch+x*bytes,&batch3d[3],bytes);
            } else {
                CHECK(x0+x<(bd&65535));
                uint32_t address=destination3d(batch3d[1],(bd&65535)*bytes,bytes,x0+x,y0+y);
                store3d(address,(load3d(address,bytes)&~mask)|(batch3d[3]&mask),bytes);
            }
        }
    } else if (cmd==0x4bcc0d40 || cmd==0x4bcc14c0 || cmd==0x4bcc0900) {
        /* S3 display driver 275bd programs 656e4 as its 3D target;
         * 27717 then supplies that tiled SOURCE first, linear DEST second.
         * XAA's identical operands cannot prove PBD-first ordering. EXA
         * avoids inline ordering by explicitly programming E2/E4. */
        bool retained=cmd==0x4bcc0900;
        CHECK(need3d==(retained ? 4u : 8u));
        unsigned dr=cmd==0x4bcc14c0 ? 0x8178 : 0x8170,sr=dr^8;
        if (!retained) {
            m.reg[sr/4]=batch3d[1]; m.reg[(sr+4)/4]=batch3d[2];
            m.reg[dr/4]=batch3d[3]; m.reg[(dr+4)/4]=batch3d[4];
        }
        uint32_t db=m.reg[dr/4],dd=m.reg[(dr+4)/4],sb=m.reg[sr/4],sd=m.reg[(sr+4)/4];
        unsigned xy=retained ? 1 : 5;
        unsigned w=batch3d[xy+2]&65535,h=batch3d[xy+2]>>16;
        unsigned bytes=(dd>>16&255)/8,sp=(sd&65535)*bytes,dp=(dd&65535)*bytes;
        unsigned sx=batch3d[xy]&65535,sy=batch3d[xy]>>16,dx=batch3d[xy+1]&65535,dy=batch3d[xy+1]>>16;
        CHECK((bytes==2 || bytes==4) && (sd>>16&255)==bytes*8 && sp && dp);
        CHECK((dd&0xff000000u)==0x10000000u || (dd&0xff000000u)==0x11000000u);
        CHECK((sd&0xff000000u)==0x10000000u || (sd&0xff000000u)==0x11000000u);
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
            uint32_t sa=(sd&0x01000000u) ? destination3d(sb,sp,bytes,x+sx,y+sy) : sb+(y+sy)*sp+(x+sx)*bytes;
            uint32_t da=(dd&0x01000000u) ? destination3d(db,dp,bytes,x+dx,y+dy) : db+(y+dy)*dp+(x+dx)*bytes;
            uint32_t value=0;
            if (!sb) {
                CHECK(!(sd&0x01000000u) && sx+w<=device.width && sy+h<=device.height && sp==device.pitch);
                memcpy(&value,device.mapped+sa,bytes);
            } else value=load3d(sa,bytes);
            /* Inject a known error in one sampled pixel of the first
             * full-size phase. The reference is ready before GPU execution.
             * Change both buffers except for the exact-COPY regression. */
            if (fullsize_color_fault3d && !copy3d && x==16 && y==16) {
                uint32_t expected=((uint32_t *)reference3d.contexts[0].resources[0].shadow)[y*w+x];
                unsigned delta=fullsize_color_fault3d==14 ? 3 : 4;
                value=(expected&255)>127 ? expected-delta : expected+delta;
                if (fullsize_color_fault3d==16) value=0;
                if (fullsize_color_fault3d==17) value=load3d(sa,bytes)^1u;
                else store3d(sa,value,bytes);
            }
            if (!db) {
                CHECK(!(dd&0x01000000u) && dx+w<=device.width && dy+h<=device.height &&
                    bytes==device.bpp/8 && dp==device.pitch);
                memcpy(device.mapped+da,&value,bytes);
            } else store3d(da,value^(corruption3d==2 ? 1u : 0u),bytes);
        }
        copy3d++; if (!db) scanout_copies3d++;
        if (probe_fault3d==8) store3d(db+(16*64+16)*4,0,4);
        if (probe_fault3d==13) store3d(db,1,4);
        if (probe_fault3d==14) store3d(destination3d(0x801000,256,4,16,16),0,4);
    } else if ((cmd==0x800300c8 || cmd==0x80030008)) {
        raster3d();
        if (probe_fault3d==7 || (probe_fault3d==16 && draw3d==3))
            store3d(destination3d(0x801000,256,4,16,16),0,4);
        if (probe_fault3d==9 || (probe_fault3d==15 && draw3d==2))
            store3d(destination3d(0x807000,128,2,16,16),65000,2);
        if (probe_fault3d==10) store3d(destination3d(0x801000,256,4,63,63),1,4);
        if (probe_fault3d==11) store3d(destination3d(0x807000,128,2,63,63),1,2);
        if (probe_fault3d==12) store3d(destination3d(0x801000,256,4,48,12),0,4);
    }
    else CHECK(false);
    if (corruption3d==1 && draw3d) ram3d[0]=0;
    if (corruption3d==3 && draw3d) ram3d[508]=0;
}
static void write_engine3d(void *ctx,uint32_t off,uint32_t value)
{
    CHECK(locks==1);
    if(m.ddx_reprogramming){model_write(ctx,off,value);return;}
    if (off<SAVAGE_BCI || off>=SAVAGE_BCI+128) {
        /* fx-savage3d2: never MM850C (no SuperSavage driver writes it). */
        CHECK(off==0x48c40 || off==SAVAGE3D_BCI_POWER || test_engine.quarantined);
        if (off==SAVAGE3D_BCI_POWER) { power_writes3d++; if (power_stuck3d) return; }
        if (off==0x48c40 && tile_dead3d) return;
        if (off==0x48c40 && probe_fault3d==18 && gpu3d.evidence.sample_count==1 && value) return;
        model_write(ctx,off,value); return;
    }
    CHECK(off>=SAVAGE_BCI && off<SAVAGE_BCI+128 && !(off&3));
    if (m.fifo_model) {
        m.fifo_used++;
        if (m.fifo_used>m.fifo_peak) m.fifo_peak=m.fifo_used;
        CHECK(m.fifo_used<=32);
    }
    writes3d++;
    if (!count3d && value==0xc0030000u) return;
    if (!count3d && (value&0xffff0000u)==0x98000000u) {
        CHECK(value&65535);
        if (clear_busy_until3d) clear_event3d=value&65535;
        else if (fence_busy_us3d && triangles_pending3d) {
            fence_busy_until3d=m.us+fence_busy_us3d; fence_event3d=value&65535; fence_busy_count3d++;
        }
        else if (!ge_hung3d) m.reg[SAVAGE_EVENT_STATUS/4]=value&65535;
        triangles_pending3d=false;
        return;
    }
    if (!count3d) {
        need3d=(value&0xff000000)==0x96000000 ? ((value>>16)&255)+1 :
            value==0x80030008 ? 28 : value==0x800300c8 ? 22 : value==0x4bcc8c00 ? 6 :
            (value==0x4bcc0d40 || value==0x4bcc14c0) ? 8 : value==0x4bcc0900 ? 4 : 0;
        CHECK(need3d && need3d<=30);
    }
    CHECK(count3d<32); batch3d[count3d++]=value;
    if (count3d==need3d) {
        interpret3d(); count3d=0;
        if (clear_busy_us3d && batch3d[0]==0x4bcc8c00) {
            clear_busy_until3d=m.us+clear_busy_us3d; clear_busy_count3d++;
        }
        if (clear_hang3d && batch3d[0]==0x4bcc8c00) { m.stuck=true; clear_hang3d=false; clear_busy_count3d++; }
        /* fx-savprobe: time passes after a clear that the engine completed at once. */
        if (savprobe_gap_us3d && batch3d[0]==0x4bcc8c00) { m.us+=savprobe_gap_us3d; savprobe_gap_us3d=0; }
        if (batch3d[0]==0x80030008u || batch3d[0]==0x800300c8u) triangles_pending3d=true;
        if ((batch3d[0]==0x80030008u || batch3d[0]==0x800300c8u) && (stall_triangle3d || ge_triangle3d)) {
            ++triangles3d;
            if (stall_triangle3d && triangles3d==stall_triangle3d) m.us+=stall_us3d;
            if (ge_triangle3d && triangles3d==ge_triangle3d) ge_hung3d=true;
        }
    }

}
static uint32_t memory_read3d(void *ctx,bool alias,uint32_t offset,unsigned bytes)
{
    (void)ctx; CHECK(locks==1 || (gpu3d.probe_checkpoint && !alias)); memory3d++;
    if (alias && gpu3d.sweep_active) sweep_alias_reads3d++;
    m.us+=read_delay3d;
    if (alias && read_stall_us3d) { m.us+=read_stall_us3d; read_stall_us3d=0; }
    if (!alias && guard_stall_us3d) { m.us+=guard_stall_us3d; guard_stall_us3d=0; }
    /* fx-savprobe: a CPU window is refused only when it used a whole
     * hardware phase allowance (a bus that does not answer); the 1.1 ms and
     * 300 us models of before were late windows, which now complete
     * (savage3d_savprobe.inc). */
    if (sweep_expire3d && gpu3d.sweep_active==2) m.us+=SAVAGE3D_PROBE_PHASE_US+100;
    if (sweep_bit7_expire3d && gpu3d.sweep_active==13) m.us+=SAVAGE3D_PROBE_PHASE_US+100;
    if (probe_fault3d==17 && gpu3d.evidence.sample_count==1) m.us+=SAVAGE3D_PROBE_PHASE_US/8;
    if (slow_guard3d && !alias && offset>=gpu3d.heap.first && offset<gpu3d.heap.first+4096) m.us+=9;
    if (alias) {
        uint32_t desc=m.reg[0x48c40/4]; unsigned bpp=desc>>30,physical_pitch=(desc>>20&63)*128;
        CHECK(bpp==2 || bpp==3);
        unsigned pitch=bpp==2 ? 4096 : 8192;
        offset=destination3d((desc&0xfffffu)<<6,physical_pitch,bytes,(offset%pitch)/bytes,offset/pitch);
    }
    return load3d(offset,bytes);
}
static void memory_write3d(void *ctx,bool alias,uint32_t offset,uint32_t value,unsigned bytes)
{
    (void)ctx; CHECK(locks==1 || (gpu3d.probe_checkpoint && !alias)); memory3d++; memory_writes3d+=alias;
    if (write_delay_ns3d) { write_carry_ns3d+=write_delay_ns3d; m.us+=write_carry_ns3d/1000; write_carry_ns3d%=1000; }
    if (alias && gpu3d.sweep_active==11 && sweep_seed_expire3d && !sweep_seed_expired3d) {
        m.us+=SAVAGE3D_PROBE_PHASE_US+100; sweep_seed_expired3d=true;
    }
    if (alias) {
        uint32_t desc=m.reg[0x48c40/4]; unsigned bpp=desc>>30,pitch=bpp==2 ? 4096 : 8192;
        offset=destination3d((desc&0xfffffu)<<6,(desc>>20&63)*128,bytes,(offset%pitch)/bytes,offset/pitch);
    }
    store3d(offset,value,bytes);
}
static unsigned transient_busy3d;
/* fx-t30 review F1: a refused engine entry whose retry checkpoint yields
 * enter_yield_us3d (an 86 ms scheduler yield while a game starts). */
static uint64_t enter_yield_us3d;
static bool enter_refused3d;
static int lock3d(void *ctx,uint32_t generation) {
    (void)ctx;
    if (transient_busy3d) { transient_busy3d--; enter_refused3d=true; return -EBUSY; }
    return fbdev_render3d_enter(generation);
}
static void unlock3d(void *ctx) { (void)ctx; fbdev_render3d_leave(); }
static void *allocate3d(void *ctx,size_t bytes)
{ (void)ctx; void *p=malloc(bytes); if (p) allocations3d++; return p; }
static void free3d(void *ctx,void *p) { (void)ctx; CHECK(p && allocations3d); allocations3d--; free(p); }
static uint64_t clock3d(void *ctx) { (void)ctx; return m.us; }
/* The owner attachment is a hardware-boundary fixture. The native bridge,
 * registry nomination, service and actual executing backend are production. */
int savage3d_owner_attach(struct render3d_service *s,const struct render3d_host *h,uint32_t generation)
{
    if (!gpu3d.qualified || generation!=gpu3d.generation) return -ENODEV;
    if (gpu3d.consumer) return -EBUSY;
    render3d_init(s,h,generation,savage3d_backend(),&gpu3d,gpu3d.heap);
    gpu3d.consumer=s; return 0;
}
static const struct render3d_family native_family3d={.status=R3D_UNQUALIFIED,.backend=savage3d_backend};
static const struct display_driver native_driver3d={.render3d=&native_family3d};
static void native_consumer3d(const struct render3d_host *host,const uint32_t *texture)
{
    CHECK(!render3d_close(&scratch3d)); gpu3d.consumer=0;
    bound=&native_driver3d;
    gpu3d.qualified=false;
    CHECK(!render3d_native_init(&scratch3d,host));
    uint32_t software;
    CHECK(!render3d_native_refresh(&scratch3d) && !scratch3d.backend);
    CHECK(!render3d_create_context(&scratch3d,7,R3D_SOFTWARE,&software));
    gpu3d.qualified=true;
    CHECK(!render3d_native_refresh(&scratch3d) && !scratch3d.backend);
    CHECK(!render3d_destroy_context(&scratch3d,7,software));
    /* Attachment contention has not settled admission. The production
     * native adapter must preserve EBUSY for the worker's publication. */
    static struct render3d_service other_consumer;
    gpu3d.consumer=&other_consumer;
    CHECK(render3d_native_refresh(&scratch3d)==-EBUSY && !scratch3d.backend);
    gpu3d.consumer=0;
    uint32_t previous_handle=scratch3d.next_handle;
    scratch3d.sequence=123;
    CHECK(!render3d_native_refresh(&scratch3d) && scratch3d.backend &&
        scratch3d.next_handle==previous_handle && scratch3d.sequence==123);
    struct render3d_caps caps; render3d_query_caps(&scratch3d,&caps);
    CHECK(caps.hardware_features==R3D_WIRE_FEATURES && caps.hardware_max_size==64);
    uint32_t c,handles[4]; CHECK(!render3d_create_context(&scratch3d,7,R3D_HARDWARE_REQUIRED,&c));
    enum render3d_kind kind[]={R3D_COLOR,R3D_D16,R3D_TEXTURE,R3D_LINEAR_COLOR};
    for (unsigned i=0;i<4;i++) CHECK(!render3d_create_resource(&scratch3d,7,c,kind[i],i==2 ? 32 : 64,i==2 ? 16 : 64,
        i==2 ? texture : 0,i==2 ? 2048 : 0,&handles[i]));
    struct render3d_request q={.flags=R3D_FEATURES,.count=3,.clear_depth=65535,.target=handles[0],
        .depth=handles[1],.texture=handles[2],.copy_target=handles[3]};
    q.vertices[0]=(struct render3d_vertex){8<<16,8<<16,16384,65536,0xffffffffu,0,0};
    q.vertices[1]=(struct render3d_vertex){56<<16,8<<16,16384,65536,0xffffffffu,65536,0};
    q.vertices[2]=(struct render3d_vertex){8<<16,56<<16,16384,65536,0xffffffffu,0,65536};
    struct render3d_fence fence;
    unsigned before=writes3d;
    CHECK(render3d_submit(&scratch3d,8,c,&q,sizeof(q),&fence)==-ENOENT && writes3d==before);
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence));
    CHECK(render3d_step(&scratch3d)==1 && !render3d_wait(&scratch3d,7,c,fence,0));
    uint32_t pixels[64*64]; CHECK(!render3d_readback(&scratch3d,7,c,handles[3],pixels,sizeof(pixels)));
    CHECK((pixels[16*64+16]&0xffffffu)==0x4080c0u && (pixels[12*64+48]&0xffffffu)==0xc04080u);
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence));
    before=writes3d; CHECK(!render3d_close(&scratch3d) && !gpu3d.consumer && writes3d==before);
    CHECK(!allocations3d && !scratch3d.ram_bytes);
    CHECK(render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence)<0 && writes3d==before);
    bound=0;
    puts("native late admission: live software context retained, empty service attached, handles/fence sequence preserved PASS");
}
static void variants3d(const struct render3d_host *host)
{
    CHECK(!render3d_close(&scratch3d)); gpu3d.consumer=0;
    render3d_init(&scratch3d,host,42,savage3d_backend(),&gpu3d,gpu3d.heap);
    const unsigned sizes[][2]={{1,1},{7,19},{31,17},{32,16},{33,31},{63,47},{64,64}};
    const unsigned textures[][2]={{32,16},{32,32},{32,64},{64,16},{64,32},{64,64}};
    unsigned cases=0,texture_sizes=0;
    for (unsigned size=0;size<7;size++) for (unsigned flags=1;flags<=R3D_FEATURES;flags++)
    for (unsigned draw=0;draw<2;draw++) {
        if (!draw && (flags&R3D_TEXTURED)) continue;
        unsigned w=sizes[size][0],h=sizes[size][1],t=(size+flags/2)%6;
        unsigned tw=textures[t][0],th=textures[t][1];
        uint32_t texture[64*64];
        for (unsigned y=0;y<th;y++) for (unsigned x=0;x<tw;x++)
            texture[y*tw+x]=0xff000000u|((x*3+1)<<16)|((y*3+2)<<8)|((x+y)*2+3);
        uint32_t c,handles[4]; CHECK(!render3d_create_context(&scratch3d,7,R3D_HARDWARE_REQUIRED,&c));
        const enum render3d_kind kinds[]={R3D_COLOR,R3D_D16,R3D_TEXTURE,R3D_LINEAR_COLOR};
        struct render3d_resource *r[R3D_REFS]={0};
        for (unsigned i=0;i<4;i++) {
            CHECK(!render3d_create_resource(&scratch3d,7,c,kinds[i],i==2 ? tw : w,i==2 ? th : h,
                i==2 ? texture : 0,i==2 ? tw*th*4 : 0,&handles[i]));
            r[i]=&scratch3d.contexts[0].resources[i];
        }
        for (unsigned i=0;i<w*h;i++) {
            ((uint32_t *)r[0]->shadow)[i]=0xff203040;
            ((uint16_t *)r[1]->shadow)[i]=32768;
            ((uint32_t *)r[3]->shadow)[i]=0xff010101;
        }
        unsigned depth=flags&R3D_CLEAR_COLOR ? 49152 : 16384;
        struct render3d_request q={.flags=flags,.target=handles[0],.count=draw ? 3 : 0,
            .depth=flags&(R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE) ? handles[1] : 0,
            .texture=flags&R3D_TEXTURED ? handles[2] : 0,.copy_target=flags&R3D_COPY ? handles[3] : 0,
            .clear_color=0xff102030,.clear_depth=40000};
        bool perspective=flags&R3D_COPY;
        if (draw) {
            q.vertices[0]=(struct render3d_vertex){0,0,depth,65536,0xff804020,0,0};
            q.vertices[1]=(struct render3d_vertex){w<<16,0,depth,perspective ? 4*65536 : 65536,0xff804020,65536,0};
            q.vertices[2]=(struct render3d_vertex){0,h<<16,depth,65536,0xff804020,0,65536};
            if (flags&R3D_DEPTH_WRITE) {
                struct render3d_vertex tmp=q.vertices[1]; q.vertices[1]=q.vertices[2]; q.vertices[2]=tmp;
            }
        }
        unsigned old_draws=draw3d,old_copies=copy3d;
        struct render3d_fence fence;
        CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence));
        CHECK(render3d_step(&scratch3d)==1 && !render3d_wait(&scratch3d,7,c,fence,0));
        CHECK(draw3d==old_draws+draw && copy3d==old_copies+!!(flags&R3D_COPY));
        sync3d(&scratch3d);
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
            uint32_t expected=flags&R3D_CLEAR_COLOR ? q.clear_color : 0xff203040;
            unsigned expected_z=flags&R3D_CLEAR_DEPTH ? q.clear_depth : 32768;
            /* Analytic right triangle; strict hypotenuse, inclusive top/left.
             * Exact rational UV avoids sharing the packet interpreter's FP
             * barycentric implementation or the production scalar renderer. */
            if (draw && (2*x+1)*h+(2*y+1)*w<2*w*h && (!(flags&R3D_DEPTH_TEST) || depth<expected_z)) {
                expected=0xff804020;
                if (flags&R3D_TEXTURED) {
                    unsigned denom=2*w+(perspective ? 3*(2*x+1) : 0);
                    unsigned tx=tw*(2*x+1)*(perspective ? 4 : 1)/denom;
                    unsigned ty=th*(2*y+1)*w/(h*denom);
                    uint32_t texel=texture[ty*tw+tx]; expected=0;
                    for (unsigned channel=0;channel<4;channel++) {
                        unsigned shift=channel*8;
                        expected|=((((0xff804020u>>shift)&255)*((texel>>shift)&255)+127)/255)<<shift;
                    }
                    texture_sizes|=1u<<t;
                }
                if (flags&R3D_DEPTH_WRITE) expected_z=depth;
            }
            if (((uint32_t *)r[0]->shadow)[y*w+x]!=expected)
                fprintf(stderr,"variant %ux%u tex=%ux%u flags=%x draw=%u pixel=%u,%u color=%08x expected=%08x\n",
                    w,h,tw,th,flags,draw,x,y,((uint32_t *)r[0]->shadow)[y*w+x],expected);
            CHECK(((uint32_t *)r[0]->shadow)[y*w+x]==expected);
            CHECK(((uint16_t *)r[1]->shadow)[y*w+x]==expected_z);
            CHECK(((uint32_t *)r[3]->shadow)[y*w+x]==(flags&R3D_COPY ? expected : 0xff010101u));
            if (failures) exit(1);
        }
        CHECK(!render3d_destroy_context(&scratch3d,7,c) && !allocations3d && !scratch3d.ram_bytes);
        CHECK(!locks && !drawing && !accel_inflight && !count3d);
        CHECK(!m.reg[0x48c40/4] && !m.reg[0x48c24/4]);
        cases++;
    }
    CHECK(cases==658 && texture_sizes==63);
    CHECK(!render3d_close(&scratch3d) && !allocations3d && !scratch3d.ram_bytes);
    printf("Savage variants: %u cases, 7 target sizes, 6 texture sizes, all 63 flag combinations, empty lists, perspective, depth masks and conversion PASS\n",cases);
}
#include "savage3d_fixed_function.inc"
#include "savage3d_fullsize.inc"
#include "savage3d_background.inc"
#include "savage3d_savprobe.inc"
static void backend3d(unsigned fault,bool variants)
{
    CHECK(!allocations3d);
    prepare(32); m.exact_clock=true; m.reg[0x48578/4]=0;
    m.reg[SAVAGE3D_BCI_POWER/4]=firmware_power3d; test_engine.io.read32=read_t23_3d;
    power_stuck3d=fault==6; power_writes3d=0;
    restore_fixture3d();
    uint32_t old_gbd[2]={m.reg[0x8168/4],m.reg[0x816c/4]};
    memset(ram3d,0x7a,sizeof(ram3d)); draw3d=copy3d=writes3d=memory3d=count3d=0;
    corruption3d=fault==1 || fault==2 ? fault : 0; dropping3d=fault==3; bad_restore3d=fault==4;
    probe_fault3d=fault>=7 ? fault : 0; probe_packets3d=0;
    sweep_alias_reads3d=0; sweep_seed_expired3d=false;
    gpu3d=(struct savage3d_device){.engine=&test_engine,.heap={0x800000,sizeof(ram3d)},.generation=42,
        .memory={0,memory_read3d,memory_write3d,lock3d,unlock3d}};
    struct render3d_host host={0,allocate3d,free3d,clock3d,0};
    render3d_init(&scratch3d,&host,42,0,0,(struct render3d_extent){0});
    uint32_t c,h; CHECK(!render3d_create_context(&scratch3d,1,R3D_SOFTWARE,&c));
    uint32_t texture[512]; for (unsigned i=0;i<512;i++) texture[i]=(i%32)<16 ? 0xff4080c0 : 0xffc04080;
    enum render3d_kind kind[]={R3D_COLOR,R3D_D16,R3D_TEXTURE,R3D_LINEAR_COLOR};
    uint32_t at=gpu3d.heap.first;
    for (unsigned i=0;i<4;i++) {
        CHECK(!render3d_create_resource(&scratch3d,1,c,kind[i],i==2 ? 32 : 64,i==2 ? 16 : 64,
            i==2 ? texture : 0,i==2 ? sizeof(texture) : 0,&h));
        struct render3d_resource *r=&scratch3d.contexts[0].resources[i];
        r->hardware=true; r->offset=i==2 ? gpu3d.heap.first+gpu3d.heap.bytes-SAVAGE3D_TEXTURE_MIN : at;
        CHECK(!savage3d_backend()->layout(&gpu3d,r)); if (i!=2) at+=r->reserved;
    }
    gpu3d.consumer=&scratch3d; test_engine.io.write32=write_engine3d;
    if (background_minimum3d) {
        gpu3d.probe_checkpoint=background_checkpoint3d;
        background_start3d=background_phase_start3d=m.us;
        background_reset3d();
        background_cpu3d=0; background_frames3d=0; m.exact_clock=true;
    }
    CHECK(!fbdev_render3d_prepare(42));
    uint64_t before_mode_wait=g_ticks;
    int mode_wait_result=fbdev_change_begin();
    if(mode_wait_result!=-ETIMEDOUT || g_ticks-before_mode_wait!=5000)fprintf(stderr,"mode_wait result=%d elapsed=%llu\n",mode_wait_result,(unsigned long long)(g_ticks-before_mode_wait));
    CHECK(mode_wait_result==-ETIMEDOUT && g_ticks-before_mode_wait==5000);
    CHECK(render3d_preparing && !changing && !render3d_mode_waiting && device.present);
    if (fault==5) scratch3d.contexts[0].resources[1].offset=gpu3d.heap.first-4096;
    if (savprobe_case3d) savprobe_arm3d();
    int e=savage3d_probe(&gpu3d);
    CHECK(fault!=4 || restore_drops3d);
    probe_power_writes3d=power_writes3d;
    gpu3d.probe_checkpoint=0;
    if (background_minimum3d) {
        CHECK(background_frames3d>0);
        printf("background minimum: desktop_frames=%u, three restored draws/copies PASS\n",background_frames3d);
    }
    fbdev_render3d_prepared();
    if (savprobe_case3d) {
        savprobe_check3d(e);
        CHECK(!render3d_close(&scratch3d) && !allocations3d && !scratch3d.ram_bytes); finish();
        return;
    }
    bool color_refusal=probe_color_bias3d>3 || probe_color_bias3d< -3;
    if (!savage3d_precision_gate && !fault && color_refusal) {
        CHECK(!e && gpu3d.qualified && test_engine.render3d_qualified && !gpu3d.lost && !gpu3d.refused);
        CHECK(!test_engine.quarantined && test_engine.cpu_safe && draw3d==3 && copy3d==3);
        CHECK(gpu3d.evidence.results[0].failures && !gpu3d.evidence.sweep_ran);
        CHECK(m.reg[0x8168/4]==old_gbd[0] && m.reg[0x816c/4]==old_gbd[1]);
        CHECK(!render3d_close(&scratch3d) && !allocations3d); finish();
        puts("fx-3dgate: minimum pixel mismatch is diagnostic; completed draws/copies/guards/restore qualify PASS");
        return;
    }
    CHECK((e==0)==(fault==0 && !black_texture3d && !color_refusal)); CHECK(!locks && !drawing && !accel_inflight);
    CHECK(m.reg[0x8168/4]==old_gbd[0] && m.reg[0x816c/4]==old_gbd[1]);
    if (!fault && sweep_reset_fail3d) {
        const struct savage3d_evidence *v=&gpu3d.evidence;
        CHECK(e && gpu3d.lost && !gpu3d.contained && !gpu3d.qualified && test_engine.quarantined && !test_engine.active);
        CHECK(v->sweep_count==13 && v->sweep_error && v->sweep[12].error && !v->sweep[12].reset && !v->sweep[13].name);
        CHECK(gpu3d.dirty&SAVAGE3D_DIRTY_DIAGNOSTIC);
        puts("sweep bit-7 reset completion failure: quarantine, dirty proof retained, no later candidate PASS");
    } else if (!fault && black_texture3d) {
        const struct savage3d_evidence *v=&gpu3d.evidence;
        CHECK(e==-EIO && !gpu3d.qualified && gpu3d.refused && gpu3d.contained && !gpu3d.lost &&
            !gpu3d.dirty && test_engine.active && !test_engine.quarantined && test_engine.cpu_safe &&
            v->minimum_read && v->minimum_state_valid && v->minimum_draw_valid &&
            v->minimum_color==0 && v->minimum_copy==0 && v->minimum_depth>=16383 && v->minimum_depth<=16385 &&
            v->minimum_texel==0xff4080c0 && v->minimum_outside==0 && v->minimum_depth_outside==65535 &&
            v->diagnostic_count==2 && m.reg[0x48c24/4]==firmware_power3d);
        /* Both evidence formats must still describe the failed textured
         * job after the two successful solid diagnostics have run. */
        CHECK(v->results[0].valid && v->results[0].failures==
            (SAVAGE3D_CHECK_COLOR|SAVAGE3D_CHECK_COPY|SAVAGE3D_CHECK_EDGE) &&
            !v->results[0].color && !v->results[0].copy && v->results[0].depth==16384 &&
            !v->results[1].valid && !v->results[2].valid &&
            gpu3d.expected==0x4080c0 && !gpu3d.actual);
        CHECK(v->state_count==17 && v->vertex_count==22 && v->sample_count==4 &&
            !memcmp(v->state,v->minimum_state,sizeof(v->state)) &&
            !memcmp(v->vertex,v->minimum_draw,sizeof(v->vertex)) &&
            !memcmp(v->bases,v->minimum_base,sizeof(v->bases)) && v->texture[0]==v->minimum_texel);
        CHECK(v->samples[2].color[0]==0xff000000 && v->samples[3].copy[0]==0xff000000);
        for (unsigned i=0;i<2;i++) CHECK(!v->diagnostic[i].error &&
            v->diagnostic[i].color==0x4080c0 && v->diagnostic[i].copy==0x4080c0 &&
            (i ? v->diagnostic[i].depth>=16383 && v->diagnostic[i].depth<=16385 : v->diagnostic[i].depth==65535));
        CHECK(v->sweep_ran && !gpu3d.sweep_active && !gpu3d.sweep_options);
        if (sweep_expire3d) {
            CHECK(v->sweep_error==-ETIMEDOUT && v->sweep_count==2 && !v->sweep_working);
            CHECK(v->sweep[1].error==-ETIMEDOUT && v->sweep[1].valid!=3);
            puts("sweep deadline: stop at second candidate, restored/contained, original refusal retained PASS");
        } else if (sweep_seed_expire3d) {
            CHECK(sweep_seed_expired3d && v->sweep_error==-ETIMEDOUT && v->sweep_count==11);
            CHECK(v->sweep[10].error==-ETIMEDOUT && !v->sweep[10].valid && v->sweep_working==0x3fcu);
            CHECK(m.reg[0x48c40/4]==0 && !gpu3d.color565_testing);
            puts("sweep CPU seed: stopped-bus window timeout, tile/claim restored, no draw or later candidate PASS");
        } else if (sweep_bit7_expire3d) {
            CHECK(v->sweep_error==-ETIMEDOUT && v->sweep_count==13 && v->sweep_working==0xffcu);
            CHECK(v->sweep[12].error==-ETIMEDOUT && v->sweep[12].reset==1 && !v->sweep[13].name);
            CHECK(!(m.reg[0x485dc/4]&0x80u) && !gpu3d.dirty);
            puts("sweep bit 7: sampling timeout resets destination before release, no later candidate PASS");
        } else {
            CHECK(!v->sweep_error && v->sweep_count==14 && v->sweep_working==(sweep_bit7_works3d ? 0x3ffcu : 0x2ffcu));
            CHECK(sweep_alias_reads3d>0 && sweep_alias_reads3d<=256); /* samples, never full shadows */
            for (unsigned i=0;i<14;i++) {
                const struct savage3d_sweep_result *s=&v->sweep[i];
                CHECK(s->valid==3 && !s->error && s->name && s->event);
                CHECK((!s->failures)==(i>=2 && (i!=12 || sweep_bit7_works3d)));
                CHECK(!(s->state[12]&0x7fc00000u));
                CHECK(!!(s->state[12]&0x80u)==(i==12));
                CHECK(!!(s->state[14]&0x01000000u)==(i==13));
                CHECK(s->reset==(i==12 ? 1u : i==13 ? 2u : 0u));
                CHECK(s->mask==(i==6 ? 0x00ffffffu : UINT32_MAX));
                for (unsigned j=0;j<4;j++) if (i!=11)
                    CHECK((s->before[j]&0xffffffu)==(s->after[j]&0xffffffu) &&
                          (s->after[j]&0xffffffu)==(s->copy[j]&0xffffffu));
            }
            CHECK(!(v->sweep[5].state[13]&0x800u) && v->sweep[9].format==16);
            CHECK(v->sweep[10].before[0]==0xff305070 && v->sweep[10].depth[0]==16384);
            CHECK(v->sweep[10].before[3]==0xff4f5f40 && (v->sweep[10].state[0]&0x7f)==0x11);
            CHECK(v->sweep[11].copy[0]==0xff203040 && v->sweep[11].depth[0]==65535);
            CHECK(!(m.reg[0x485dc/4]&0x80u) && !(m.reg[0x485e4/4]&0x01000000u));
            puts("sweep: 14 bounded cases, named working alternatives, source/copy preserved, RGB565/CPU3D/linear/bit7/dither, controls reset, no admission PASS");
        }
    } else if (!fault && !color_refusal) {
        CHECK(gpu3d.qualified && test_engine.render3d_qualified && draw3d==3 && copy3d==3);
        CHECK(!m.reg[0x48c40/4] && !m.reg[0x850c/4] && m.reg[0x48c24/4]==firmware_power3d);
        if (probe_color_bias3d || probe_img23_colors3d) for (unsigned i=0;i<3;i++)
            CHECK(gpu3d.evidence.results[i].valid && !gpu3d.evidence.results[i].failures && !gpu3d.evidence.sweep_ran);
        if (probe_img23_colors3d) CHECK(gpu3d.evidence.results[0].color==0x4181c3 &&
            gpu3d.evidence.results[0].copy==0x4181c3 && gpu3d.evidence.results[0].edge==0xc34082);
        struct render3d_resource *r[R3D_REFS]={0}; for (unsigned i=0;i<4;i++) r[i]=&scratch3d.contexts[0].resources[i];
        struct render3d_request q={.flags=R3D_CLEAR_COLOR,.clear_color=0,.count=0};
        unsigned before=writes3d; r[0]->offset-=4096;
        CHECK(savage3d_backend()->validate(&gpu3d,&q,r)==-EINVAL && writes3d==before);
        r[0]->offset+=4096;
        /* fx-t30 review H4: RE046-B p. 201 forbids stencil with alpha test;
         * refused as unsupported state (scalar fallback under R3D_AUTO). */
        {
            struct render3d_resource *d24[R3D_REFS]={0}; d24[0]=r[0];
            struct render3d_resource depth=*r[1]; depth.kind=R3D_D24S8; d24[1]=&depth;
            depth.pitch=depth.width*4; depth.bytes=depth.pitch*depth.height; depth.reserved=depth.bytes+8192;
            uint32_t pool=gpu3d.heap.first+gpu3d.heap.bytes-(gpu3d.texture_bytes ? gpu3d.texture_bytes : SAVAGE3D_TEXTURE_MIN);
            depth.offset=(pool-0x10000u)&~4095u; /* free, below the texture pool */
            struct render3d_request t={.flags=R3D_DEPTH_TEST|R3D_STENCIL_TEST,.count=3,
                .stencil={.function=R3D_ALWAYS,.read_mask=255,.write_mask=255}};
            t.vertices[1].x=8<<16; t.vertices[2].y=8<<16;
            for (unsigned i=0;i<3;i++) t.vertices[i].rhw=65536;
            bool was=gpu3d.depth24_qualified; gpu3d.depth24_qualified=true; /* a D24/S8 target is admitted */
            CHECK(savage3d_backend()->validate(&gpu3d,&t,d24)==0);
            t.state.alpha_test=1; t.state.alpha_func=R3D_GEQUAL;
            CHECK(savage3d_backend()->validate(&gpu3d,&t,d24)==-EOPNOTSUPP && writes3d==before);
            t.flags&=~R3D_STENCIL_TEST;
            CHECK(savage3d_backend()->validate(&gpu3d,&t,d24)==0);
            gpu3d.depth24_qualified=was;
            puts("review H4: stencil test with alpha test refused as unsupported state PASS");
        }
        if (probe_capture3d) probe2_no_texture3d();
        if (variants) { variants3d(&host); fixed_function3d(&host); texture_security3d(&host); texture_lru3d(&host); mip_addresses3d(); }
        native_consumer3d(&host,texture);
        test_engine.io.write32=model_write;
        struct fb_rect pixel={0,0,1,1}; CHECK(!test_engine.ops.fill_rect(&test_engine,&pixel,0xabcdef));
    } else if (fault==5) CHECK(!writes3d && !memory3d && !gpu3d.lost);
    else if (fault==17) {
        CHECK(e==-ETIMEDOUT && !gpu3d.refused && !gpu3d.lost && !gpu3d.qualified && !gpu3d.dirty &&
            test_engine.active && !test_engine.quarantined && test_engine.cpu_safe &&
            !m.reg[0x48c40/4] && m.reg[0x48c24/4]==firmware_power3d);
    }
    else if (fault==2 || fault==3 || fault>=7 || color_refusal) {
        /* fx-savage3d2: wrong pixels inside the attachments from a restored,
         * idle engine are a contained failure: 3D refused, nothing lost, the
         * 2D engine active with every shared register as it began. */
        CHECK(e==-EIO && gpu3d.refused && gpu3d.contained && !gpu3d.lost && !gpu3d.qualified && !gpu3d.dirty &&
            !test_engine.render3d_qualified && test_engine.active && !test_engine.quarantined && test_engine.cpu_safe &&
            !m.reg[0x48c40/4] && m.reg[0x48c24/4]==firmware_power3d && m.reg[0x8128/4]==UINT32_MAX);
        if (color_refusal) {
            const struct savage3d_probe_result *r=&gpu3d.evidence.results[0];
            CHECK(r->valid && r->failures==(SAVAGE3D_CHECK_COLOR|SAVAGE3D_CHECK_COPY|SAVAGE3D_CHECK_EDGE));
            CHECK(r->color==r->copy && !r->outside_color && r->outside_depth==65535 && !gpu3d.evidence.results[1].valid);
        }
        if (fault==2) {
            const struct savage3d_evidence *v=&gpu3d.evidence;
            CHECK(v->minimum_read && v->minimum_color==0x4080c0 && v->minimum_copy==0x4080c1 &&
                v->diagnostic_count==2 && gpu3d.expected==0x4080c0 && gpu3d.actual==0x4080c1);
            for (unsigned i=0;i<2;i++) CHECK(!v->diagnostic[i].error &&
                v->diagnostic[i].color==0x4080c0 && v->diagnostic[i].copy==0x4080c1);
        }
        struct fb_rect pixel={0,0,1,1};
        test_engine.io.write32=model_write;
        CHECK(!test_engine.ops.fill_rect(&test_engine,&pixel,0xabcdef) && !test_engine.quarantined);
    }
    else if (fault==6) {
        /* An MM48C24 write that does not read back is undone before any
         * BCI command: a clean refusal, the 2D engine untouched. */
        CHECK(e==-ENXIO && !gpu3d.lost && !test_engine.quarantined && test_engine.active && !writes3d &&
            gpu3d.refusal && !strcmp(gpu3d.refusal,"power_unverified") && gpu3d.expected==SAVAGE3D_VENDOR_POWER &&
            gpu3d.actual==firmware_power3d && probe_power_writes3d==2 && m.reg[0x48c24/4]==firmware_power3d);
    }
    else CHECK(gpu3d.lost && !gpu3d.contained && test_engine.quarantined && !test_engine.active && !gpu3d.evidence.sweep_ran);
    /* Engine destroyed before fixture frees (models reboot, no recovery API). */
    CHECK(!render3d_close(&scratch3d) && !allocations3d && !scratch3d.ram_bytes); finish();
    probe_fault3d=0;
}
static int cache_rows3d(void *ctx,bool take)
{
    struct savage2d *s=ctx;
    s->rows=take ? s->height : s->height+16;
    return 0;
}
static void cache_epoch3d(void)
{
    prepare(32); m.exact_clock=true;
    test_engine.rows=test_engine.height+16; test_engine.offscreen_first=test_engine.height;
    test_engine.write_state=1; test_engine.offscreen_ok=true;
    /* fx-fixa: the batch preflight reads only rows an operation proved under
     * the presenter (fx-hlaccel: presenter_unlock no longer asks the owner,
     * which could claim a heap outside a request's admission). The client's
     * own OFFSCREEN query publishes them, as the desktop's does. */
    struct ciuki_accel_request rows={.size=sizeof(rows),.generation=42,.operation=CIUKI_ACCEL_OFFSCREEN};
    uint32_t band=((test_engine.height+16u)<<16)|test_engine.height;
    struct swdib_target old;
    CHECK(fbdev_batch_video_target(42,&old)==-EAGAIN);
    CHECK(fbdev_accel_request(&rows)==(int)band);
    CHECK(!fbdev_batch_video_target(42,&old));
    struct display_batch *b=calloc(1,sizeof(*b)); CHECK(b);
    b->header.generation=42; b->header.target_count=1; b->targets[0]=old;
    CHECK(!batch_begin(0,b));
    uint32_t epoch=video_cache_epoch;
    CHECK(fbdev_render3d_cache(42,cache_rows3d,&test_engine,true)==-EBUSY && video_cache_epoch==epoch);
    batch_end(b);
    CHECK(!fbdev_render3d_cache(42,cache_rows3d,&test_engine,true));
    CHECK(!fbdev_render3d_cache(42,cache_rows3d,&test_engine,false));
    CHECK(video_cache_epoch==epoch+1 && batch_begin(0,b)==-EAGAIN && !drawing);
    struct ciuki_accel_request q={.size=sizeof(q),.generation=42,.operation=CIUKI_ACCEL_COPY,
        .rect={0,(int32_t)test_engine.height,0,0,8,1},.background=epoch};
    unsigned packets=m.packets;
    CHECK(fbdev_accel_request(&q)==-EAGAIN && m.packets==packets);
    uint32_t pixels[8]={0}; struct fb_rect dst={0,(int32_t)test_engine.height,8,1};
    CHECK(fbdev_accel_write_epoch(42,&dst,&dst,pixels,sizeof(pixels),epoch)==-EAGAIN && m.packets==packets);
    /* The refused COPY above republished the rows under the new epoch. */
    CHECK(!fbdev_batch_video_target(42,&b->targets[0]) && !batch_begin(0,b)); batch_end(b);
    free(b); finish();
    puts("cache epoch: active batch excludes transfer; old batch/COPY/WRITE refused before pixels; fresh generation admits PASS");
}
static bool scanout_rgb3d(unsigned x,unsigned y,uint32_t rgb)
{ uint32_t value; memcpy(&value,device.mapped+y*device.pitch+x*4,4); return (value&0xffffffu)==rgb; }
static void scanout_receipt3d(void)
{
    prepare(32); m.exact_clock=true; device.width=64;
    gpu3d=(struct savage3d_device){.engine=&test_engine,.heap={0x800000,sizeof(ram3d)},.generation=42,
        .qualified=true,.memory={0,memory_read3d,memory_write3d,lock3d,unlock3d}};
    test_engine.render3d_qualified=true; test_engine.io.write32=write_engine3d;
    struct render3d_host host={0,allocate3d,free3d,clock3d,0};
    render3d_init(&scratch3d,&host,42,savage3d_backend(),&gpu3d,gpu3d.heap); gpu3d.consumer=&scratch3d;
    unsigned c,color,linear;
    CHECK(!render3d_create_context(&scratch3d,7,R3D_HARDWARE_REQUIRED,&c));
    CHECK(!render3d_create_resource(&scratch3d,7,c,R3D_COLOR,64,64,0,0,&color));
    CHECK(!render3d_create_resource(&scratch3d,7,c,R3D_LINEAR_COLOR,64,64,0,0,&linear));
    struct render3d_request q={.target=color,.copy_target=linear,.flags=R3D_CLEAR_COLOR|R3D_COPY,.clear_color=0xff123456};
    struct render3d_fence fence;
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1);
    struct ciuki_w32_render3d_args a={.context=c,.resource=linear,.width=64,.height=64,.generation=42};
    unsigned before=scanout_copies3d;
    m.reg[0x8128/4]=0x0f0f0f0f;
    CHECK(!render3d_scanout(&scratch3d,7,&a,&device) && scanout_copies3d==before+1);
    CHECK(m.reg[0x8128/4]==0x0f0f0f0f && scanout_rgb3d(63,63,0x123456));
    a.generation=41; CHECK(render3d_scanout(&scratch3d,7,&a,&device)==-EOPNOTSUPP); a.generation=42;
    CHECK(render3d_scanout(&scratch3d,8,&a,&device)==-EOPNOTSUPP && scanout_copies3d==before+1);
    /* A later draw invalidates the old tiled receipt, but preserves the
     * independently owned linear copy for CPU/gamma presentation. */
    q.flags=R3D_CLEAR_COLOR; q.copy_target=0; q.clear_color=0xffabcdef;
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1);
    CHECK(render3d_scanout(&scratch3d,7,&a,&device)==-EOPNOTSUPP && scanout_rgb3d(0,0,0x123456));
    q.flags=R3D_COPY; q.copy_target=linear;
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1);
    CHECK(!render3d_scanout(&scratch3d,7,&a,&device) && scanout_rgb3d(0,0,0xabcdef));
    device.width=96; /* desktop-mode lease with a smaller drawable */
    CHECK(!render3d_scanout(&scratch3d,7,&a,&device));
    CHECK(scanout_rgb3d(0,0,0) && scanout_rgb3d(15,63,0) && scanout_rgb3d(16,0,0xabcdef) &&
        scanout_rgb3d(79,63,0xabcdef) && scanout_rgb3d(80,0,0));
    CHECK(!render3d_destroy_resource(&scratch3d,7,c,color));
    CHECK(render3d_scanout(&scratch3d,7,&a,&device)==-EOPNOTSUPP);
    CHECK(!render3d_close(&scratch3d) && !allocations3d); finish();
    puts("GPU scanout: padded current pitch, tiled copy, exact inherited mask restore, stale generation/owner refusal, modified/freed source receipt refusal PASS");
}
/* fx-glwindow: the windowed swap of Linux v6.1 savage_dispatch_swap. One
 * retained-selector copy per visible box, the drawable-sized tiled source
 * read at (box - drawable origin), written at the box on the scanout. No
 * border fill and no pixel outside the boxes; boxes are clipped to the
 * source and the framebuffer; the inherited write mask is restored. */
static uint32_t scanout_raw3d(unsigned x,unsigned y)
{ uint32_t value; memcpy(&value,device.mapped+y*device.pitch+x*4,4); return value; }
static void scanout_window3d(void)
{
    prepare(32); m.exact_clock=true; device.width=96;
    gpu3d=(struct savage3d_device){.engine=&test_engine,.heap={0x800000,sizeof(ram3d)},.generation=42,
        .qualified=true,.memory={0,memory_read3d,memory_write3d,lock3d,unlock3d}};
    test_engine.render3d_qualified=true; test_engine.io.write32=write_engine3d;
    struct render3d_host host={0,allocate3d,free3d,clock3d,0};
    render3d_init(&scratch3d,&host,42,savage3d_backend(),&gpu3d,gpu3d.heap); gpu3d.consumer=&scratch3d;
    unsigned c,color,linear;
    CHECK(!render3d_create_context(&scratch3d,7,R3D_HARDWARE_REQUIRED,&c));
    CHECK(!render3d_create_resource(&scratch3d,7,c,R3D_COLOR,32,32,0,0,&color));
    CHECK(!render3d_create_resource(&scratch3d,7,c,R3D_LINEAR_COLOR,32,32,0,0,&linear));
    /* Columns 0..15 A, 16..31 B: the source offset of every box shows. */
    struct render3d_request q={.target=color,.flags=R3D_CLEAR_COLOR,.clear_color=0xff112233};
    struct render3d_fence fence;
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1);
    q.flags=R3D_CLEAR_COLOR|R3D_SCISSOR|R3D_COPY; q.copy_target=linear; q.clear_color=0xff445566;
    q.scissor.x=16; q.scissor.y=0; q.scissor.width=16; q.scissor.height=32;
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1);
    for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++) {
        uint32_t sentinel=0x00777777; memcpy(device.mapped+y*device.pitch+x*4,&sentinel,4);
    }
    struct ciuki_w32_render3d_args a={.context=c,.resource=linear,.width=32,.height=32,.generation=42};
    /* Window at (40,8); its lower right quarter is covered by another window. */
    struct render3d_window w={.x=40,.y=8,.count=2,.box={{40,8,56,40},{56,8,72,20}}};
    unsigned before=scanout_copies3d,copied=0,window_before=gpu3d.window_copies;
    m.reg[0x8128/4]=0x0f0f0f0f;
    CHECK(!render3d_scanout_window(&scratch3d,7,&a,&device,&w,&copied) && copied==2);
    CHECK(scanout_copies3d==before+2 && gpu3d.window_copies==window_before+2 && m.reg[0x8128/4]==0x0f0f0f0f);
    CHECK(scanout_rgb3d(40,8,0x112233) && scanout_rgb3d(55,39,0x112233) && scanout_rgb3d(56,8,0x445566) &&
        scanout_rgb3d(71,19,0x445566));
    CHECK(scanout_raw3d(60,30)==0x00777777 && scanout_raw3d(39,8)==0x00777777 && scanout_raw3d(72,8)==0x00777777 &&
        scanout_raw3d(40,40)==0x00777777 && scanout_raw3d(0,0)==0x00777777 && scanout_raw3d(95,63)==0x00777777);
    /* A window partly off the left edge: its boxes start at the screen. */
    w=(struct render3d_window){.x=-8,.y=0,.count=1,.box={{0,0,24,32}}};
    CHECK(!render3d_scanout_window(&scratch3d,7,&a,&device,&w,&copied) && copied==1);
    CHECK(scanout_rgb3d(0,0,0x112233) && scanout_rgb3d(7,31,0x112233) && scanout_rgb3d(8,0,0x445566) &&
        scanout_rgb3d(23,31,0x445566) && scanout_raw3d(24,0)==0x00777777 && scanout_raw3d(0,32)==0x00777777);
    /* A drawable larger than the frame (a resize in flight) and boxes past
     * the framebuffer are clipped to the frame and to the screen. */
    w=(struct render3d_window){.x=80,.y=40,.count=2,.box={{80,40,120,80},{-5,-5,0,0}}};
    CHECK(!render3d_scanout_window(&scratch3d,7,&a,&device,&w,&copied) && copied==1);
    CHECK(scanout_rgb3d(80,40,0x112233) && scanout_rgb3d(95,63,0x112233));
    /* Nothing visible: success, no copy. */
    before=scanout_copies3d; w=(struct render3d_window){.x=0,.y=0,.count=0};
    CHECK(!render3d_scanout_window(&scratch3d,7,&a,&device,&w,&copied) && !copied && scanout_copies3d==before);
    /* Same authority as the lease scanout: generation, owner, receipt. */
    w=(struct render3d_window){.x=40,.y=8,.count=1,.box={{40,8,72,40}}};
    a.generation=41; CHECK(render3d_scanout_window(&scratch3d,7,&a,&device,&w,&copied)==-EOPNOTSUPP); a.generation=42;
    CHECK(render3d_scanout_window(&scratch3d,8,&a,&device,&w,&copied)==-EOPNOTSUPP && scanout_copies3d==before);
    q=(struct render3d_request){.target=color,.flags=R3D_CLEAR_COLOR,.clear_color=0xff000000};
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1);
    CHECK(render3d_scanout_window(&scratch3d,7,&a,&device,&w,&copied)==-EOPNOTSUPP && scanout_copies3d==before);
    CHECK(!render3d_destroy_resource(&scratch3d,7,c,color));
    CHECK(!render3d_close(&scratch3d) && !allocations3d); finish();
    puts("GPU window swap: per-box retained copy at the box minus origin, no border, covered pixels untouched, off-screen and oversize clipping, stale generation/owner/receipt refusal PASS");
}
/* f7-15 lead decision: render targets stay GPU-resident. A frame that
 * starts with a full clear uploads nothing; jobs read nothing back; the CPU
 * gets the pixels only on demand (READ, a scalar job, a CPU presentation). */
static void resident3d(void)
{
    prepare(32); m.exact_clock=true; device.width=64;
    gpu3d=(struct savage3d_device){.engine=&test_engine,.heap={0x800000,sizeof(ram3d)},.generation=42,
        .qualified=true,.memory={0,memory_read3d,memory_write3d,lock3d,unlock3d}};
    test_engine.render3d_qualified=true; test_engine.io.write32=write_engine3d;
    struct render3d_host host={0,allocate3d,free3d,clock3d,0};
    render3d_init(&scratch3d,&host,42,savage3d_backend(),&gpu3d,gpu3d.heap); gpu3d.consumer=&scratch3d;
    unsigned c,color,depth,linear;
    CHECK(!render3d_create_context(&scratch3d,7,R3D_AUTO,&c));
    CHECK(!render3d_create_resource(&scratch3d,7,c,R3D_COLOR,64,64,0,0,&color));
    CHECK(!render3d_create_resource(&scratch3d,7,c,R3D_D16,64,64,0,0,&depth));
    CHECK(!render3d_create_resource(&scratch3d,7,c,R3D_LINEAR_COLOR,64,64,0,0,&linear));
    struct render3d_resource *rc=&scratch3d.contexts[0].resources[0],*rd=&scratch3d.contexts[0].resources[1],
        *rl=&scratch3d.contexts[0].resources[2];
    struct render3d_request q={.target=color,.depth=depth,.copy_target=linear,.count=3,
        .flags=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY,
        .clear_color=0xff102030,.clear_depth=65535};
    q.vertices[0]=(struct render3d_vertex){0,0,16384,65536,0xff804020,0,0};
    q.vertices[1]=(struct render3d_vertex){0,64<<16,16384,65536,0xff804020,0,65536};
    q.vertices[2]=(struct render3d_vertex){64<<16,0,16384,65536,0xff804020,65536,0};
    struct render3d_fence fence;
    unsigned writes=memory_writes3d,accesses=memory3d;
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1);
    /* Full clears and the copy initialize all three: only guard pages were
     * written (linear, 3 x 2048 words) and 3 x 32 guard words sampled. */
    CHECK(memory_writes3d==writes && memory3d-accesses==3*2048+3*32);
    CHECK(rc->resident && rd->resident && rl->resident && rc->stale && rd->stale && rl->stale);
    uint32_t pixels[64*64]; uint16_t z[64*64];
    accesses=memory3d;
    CHECK(!render3d_readback(&scratch3d,7,c,color,pixels,sizeof(pixels)) && !rc->stale && rd->stale);
    CHECK(memory3d-accesses==64*64+2048);
    CHECK(pixels[0]==0xff804020 && pixels[63*64+63]==0xff102030);
    /* An unchanged attachment reads nothing again. */
    accesses=memory3d;
    CHECK(!render3d_readback(&scratch3d,7,c,color,pixels,sizeof(pixels)) && memory3d==accesses);
    /* A depth-only clear (Quake III's frame start) leaves colour resident. */
    q=(struct render3d_request){.target=color,.depth=depth,.flags=R3D_CLEAR_DEPTH,.clear_depth=40000};
    accesses=memory3d;
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1);
    CHECK(memory3d==accesses && !rc->stale && rd->stale);
    CHECK(!render3d_readback(&scratch3d,7,c,depth,z,sizeof(z)) && z[5]==40000 && !rd->stale);
    /* A scalar job of this hardware context (an AUTO fallback for a feature
     * the backend lacks would do the same) synchronizes stale shadows first. */
    q=(struct render3d_request){.target=color,.flags=R3D_CLEAR_COLOR,.clear_color=0xff0000ff};
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1 && rc->stale);
    q=(struct render3d_request){.target=color,.copy_target=linear,.flags=R3D_COPY};
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence));
    scratch3d.jobs[scratch3d.head].software=true; /* fixture-forced scalar slice */
    accesses=memory3d;
    while (scratch3d.queued) CHECK(render3d_step(&scratch3d)>=0);
    CHECK(!rc->stale && !rc->resident && !rl->resident && memory3d-accesses>=64*64);
    CHECK(!render3d_readback(&scratch3d,7,c,linear,pixels,sizeof(pixels)) && pixels[100]==0xff0000ff);
    /* After the CPU wrote shadows, the next hardware job uploads them. */
    writes=memory_writes3d;
    q=(struct render3d_request){.target=color,.count=3,.flags=R3D_DEPTH_TEST|R3D_DEPTH_WRITE,.depth=depth};
    q.vertices[0]=(struct render3d_vertex){0,0,16384,65536,0xff00ff00,0,0};
    q.vertices[1]=(struct render3d_vertex){0,8<<16,16384,65536,0xff00ff00,0,65536};
    q.vertices[2]=(struct render3d_vertex){8<<16,0,16384,65536,0xff00ff00,65536,0};
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1);
    CHECK(memory_writes3d-writes==64*64 && rc->resident && rc->stale);
    CHECK(!render3d_readback(&scratch3d,7,c,color,pixels,sizeof(pixels)) && pixels[0]==0xff00ff00 && pixels[64*64-1]==0xff0000ff);
    CHECK(!render3d_close(&scratch3d) && !allocations3d); finish();
    puts("GPU-resident targets: full-clear frame uploads nothing, jobs read nothing back, READ downloads once, depth-only clear keeps colour resident, scalar job syncs, CPU writes reupload PASS");
}
static void scanout_5653d(void)
{
    prepare(16); m.exact_clock=true; device.width=64;
    gpu3d=(struct savage3d_device){.engine=&test_engine,.heap={0x800000,sizeof(ram3d)},.generation=42,
        .qualified=true,.color565_qualified=true,.memory={0,memory_read3d,memory_write3d,lock3d,unlock3d}};
    test_engine.render3d_qualified=true; test_engine.io.write32=write_engine3d;
    struct render3d_host host={0,allocate3d,free3d,clock3d,0};
    render3d_init(&scratch3d,&host,42,savage3d_backend(),&gpu3d,gpu3d.heap); gpu3d.consumer=&scratch3d;
    unsigned c,color,linear;
    CHECK(!render3d_create_context(&scratch3d,7,R3D_HARDWARE_REQUIRED,&c));
    CHECK(!render3d_create_resource(&scratch3d,7,c,R3D_COLOR565,64,64,0,0,&color));
    CHECK(!render3d_create_resource(&scratch3d,7,c,R3D_LINEAR565,64,64,0,0,&linear));
    struct render3d_request q={.target=color,.copy_target=linear,.flags=R3D_CLEAR_COLOR|R3D_COPY,.clear_color=0xff123456};
    struct render3d_fence fence;
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1);
    struct ciuki_w32_render3d_args a={.context=c,.resource=linear,.width=64,.height=64,.generation=42};
    unsigned before=scanout_copies3d;
    CHECK(!render3d_scanout(&scratch3d,7,&a,&device) && scanout_copies3d==before+1);
    uint16_t pixel; memcpy(&pixel,device.mapped+63*device.pitch+63*2,2); CHECK(pixel==0x11aa);
    CHECK(!render3d_close(&scratch3d) && !allocations3d); finish();
    puts("GPU scanout RGB565: native packed pixels, padded current stride, guards and restoration PASS");
}
#include "savage3d_review4.inc"
/* fx-savage3d: T23 images 712f000a/93d20d3f read FFFFFFFFh at MM48584. The
 * minimum no longer reads the 3D state block; it qualifies, records the
 * firmware registers, and runs triangles in S3's clock configuration. */
static void t23_power3d(void)
{
    const uint32_t firmware[]={0,SAVAGE3D_VENDOR_POWER,0x00000300u};
    for (unsigned i=0;i<3;i++) {
        state_block_dead3d=true; firmware_power3d=firmware[i];
        backend3d(0,false);
        const struct savage3d_evidence *v=&gpu3d.evidence;
        bool vendor=firmware[i]==SAVAGE3D_VENDOR_POWER;
        CHECK(v->valid && v->job_done && v->local_ctrl==UINT32_MAX && v->zbuf_ctrl==UINT32_MAX &&
            v->bci_power==firmware[i] && v->bci_control==8 && v->power_restored==firmware[i]);
        CHECK(vendor ? !v->power_written && !probe_power_writes3d :
            v->power_written==SAVAGE3D_VENDOR_POWER && v->power_readback==SAVAGE3D_VENDOR_POWER && probe_power_writes3d==6);
        printf("T23 state block FFFFFFFFh firmware MM48C24=%08x: minimum qualified, %u MM48C24 writes, restored PASS\n",
            firmware[i],probe_power_writes3d);
    }
    firmware_power3d=0; backend3d(6,false);
    puts("T23 MM48C24 write not verified: undone, clean power_unverified refusal before any BCI command PASS");
    state_block_dead3d=false; firmware_power3d=0;
}
/* fx-savage3d2: the T23 beta-img13 trial (e53ffd38). Firmware MM48C24=3F00h
 * (3D clock off, RE046-B p. 228 bit 8), bit 13 reads back set (1F17h ->
 * 3F17h), MM850C reads 0 and keeps nothing, MM485xx all ones. The old code
 * failed phase 2 at the MM850C readback (-5, packets 0), left MM48C24 in
 * S3's configuration and quarantined the 2D engine. */
static void t23_img13_3d(void)
{
    static const char *const names[]={"save","power","upload","write_mask","clear_color","clear_depth",
        "state","draw","copy","restore_bci","restore_mmio"};
    state_block_dead3d=agd_dead3d=true; power_reserved3d=0x2000; firmware_power3d=0x3f00;
    backend3d(0,false);
    const struct savage3d_evidence *v=&gpu3d.evidence;
    CHECK(v->valid && v->job_done && v->bci_power==0x3f00 && !v->agd && v->local_ctrl==UINT32_MAX &&
        v->power_written==SAVAGE3D_VENDOR_POWER && v->power_readback==0x3f17 && v->power_restored==0x3f00 &&
        !v->power_left && probe_power_writes3d==6 && v->step_count==11);
    for (unsigned i=0;i<v->step_count && i<11;i++) CHECK(v->steps[i].name && !strcmp(v->steps[i].name,names[i]) && !v->steps[i].error);
    CHECK(v->steps[1].reg==SAVAGE3D_BCI_POWER && v->steps[1].value==0x3f17 &&
        v->steps[10].reg==SAVAGE3D_BCI_POWER && v->steps[10].value==0x3f00 && v->steps[7].reg==0x800300c8u);
    puts("T23 img13 firmware MM48C24=3F00h, bit 13 sticky, MM850C dead, MM485xx all ones: minimum qualified without MM850C, 11 traced steps, 3F00h restored PASS");
    /* The same chip with a minimum that draws wrong pixels: refused, the 2D
     * engine and MM48C24 exactly as the probe began (no render3d_fault). */
    backend3d(3,false);
    puts("T23 img13 contained minimum failure: 3D refused, 2D BCI kept, MM48C24 back to 3F00h PASS");
    black_texture3d=true; backend3d(0,false); black_texture3d=false;
    puts("T23 img18 black textured pixels: exact state/vertex/readback evidence, solid/no-Z and solid/LESS diagnostics, admission refused and 2D kept PASS");
    state_block_dead3d=agd_dead3d=false; power_reserved3d=0; firmware_power3d=0;
}
/* fx-savage3d2: a runtime job that fails in phase 2 (no BCI command; here
 * the MM48C40 write of an upload does not stick) after MM48C24 was set.
 * MM48C24 and MM48C40 are restored through MMIO, the 3D device is lost for
 * the boot, and the 2D engine is not charged. */
static void t23_phase2_3d(void)
{
    prepare(32); m.exact_clock=true; device.width=64;
    m.reg[SAVAGE3D_BCI_POWER/4]=0x3f00; power_reserved3d=0x2000; agd_dead3d=tile_dead3d=true;
    gpu3d=(struct savage3d_device){.engine=&test_engine,.heap={0x800000,sizeof(ram3d)},.generation=42,
        .qualified=true,.memory={0,memory_read3d,memory_write3d,lock3d,unlock3d}};
    test_engine.render3d_qualified=true; test_engine.io.write32=write_engine3d; test_engine.io.read32=read_t23_3d;
    struct render3d_host host={0,allocate3d,free3d,clock3d,0};
    render3d_init(&scratch3d,&host,42,savage3d_backend(),&gpu3d,gpu3d.heap); gpu3d.consumer=&scratch3d;
    unsigned c,color,depth;
    CHECK(!render3d_create_context(&scratch3d,7,R3D_HARDWARE_REQUIRED,&c));
    CHECK(!render3d_create_resource(&scratch3d,7,c,R3D_COLOR,64,64,0,0,&color));
    CHECK(!render3d_create_resource(&scratch3d,7,c,R3D_D16,64,64,0,0,&depth));
    struct render3d_request q={.target=color,.depth=depth,.count=3,.flags=R3D_DEPTH_TEST|R3D_DEPTH_WRITE};
    q.vertices[0]=(struct render3d_vertex){0,0,16384,65536,0xff00ff00,0,0};
    q.vertices[1]=(struct render3d_vertex){0,8<<16,16384,65536,0xff00ff00,0,65536};
    q.vertices[2]=(struct render3d_vertex){8<<16,0,16384,65536,0xff00ff00,65536,0};
    struct render3d_fence fence; unsigned before=writes3d,powers=power_writes3d;
    CHECK(!render3d_submit(&scratch3d,7,c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==-EIO);
    CHECK(render3d_wait(&scratch3d,7,c,fence,0)<0 && scratch3d.quarantined);
    CHECK(gpu3d.lost && gpu3d.contained && !gpu3d.dirty && gpu3d.failed_phase==2 && writes3d==before &&
        power_writes3d==powers+2 && m.reg[SAVAGE3D_BCI_POWER/4]==0x3f00 && !m.reg[0x48c40/4]);
    CHECK(test_engine.active && !test_engine.quarantined && test_engine.cpu_safe && !test_engine.render3d_qualified);
    test_engine.io.write32=model_write;
    struct fb_rect pixel={0,0,1,1}; CHECK(!test_engine.ops.fill_rect(&test_engine,&pixel,0xabcdef));
    CHECK(render3d_close(&scratch3d)==-EIO); /* lost device: resources retained for the boot */
    agd_dead3d=tile_dead3d=false; power_reserved3d=0; finish();
    puts("T23 runtime phase-2 failure: MM48C24 3F00h and MM48C40 restored by MMIO, 3D lost, 2D engine kept PASS");
}
#include "savage3d_probe2.inc"
#include "savage3d_q3.inc"
static void mesa_transfers3d(void)
{
    prepare(32);m.exact_clock=true;
    gpu3d=(struct savage3d_device){.engine=&test_engine,.qualified=true,.generation=42,
        .heap={0x800000,sizeof(ram3d)},.memory={0,memory_read3d,memory_write3d,lock3d,unlock3d}};
    test_engine.render3d_qualified=true;
    for(unsigned color=16;color<=32;color+=16) for(unsigned depth=16;depth<=24;depth+=8) {
        struct mesa_drm_config c={.width=64,.height=32,.color_bits=color,.depth_bits=depth,
            .front=0x801000,.back=0x811000,.depth=0x821000,.texture=0x831000,.texture_bytes=4096};
        c.color_pitch=64*(color/8);c.depth_pitch=64*(depth==16?2:4);
        /* fx-hlperf4. Linear texture fallback with deliberately unaligned
         * CPU buffers. Only the device offset and size must be dwords.
         * The mock RAM measures host dispatch and callbacks, never PCI. */
        if(color==16 && depth==16) {
            uint8_t input[4097], output[4097];
            for(unsigned i=0;i<sizeof(input);i++) input[i]=(uint8_t)(i*17u);
            memset(output,0x55,sizeof(output));
            memset(ram3d,0x7a,sizeof(ram3d));
            const unsigned loops=512;
            uint64_t before=gpu3d.texture_uc_bytes;
            clock_t start=clock();
            for(unsigned i=0;i<loops;i++)
                CHECK(!savage3d_mesa_transfer(&gpu3d,&c,CIUKI_DRM_TEXTURE,0,input+1,4096,true));
            double us=1e6*(clock()-start)/CLOCKS_PER_SEC/loops;
            CHECK(gpu3d.texture_uc_bytes==before+loops*4096u);
            CHECK(!savage3d_mesa_transfer(&gpu3d,&c,CIUKI_DRM_TEXTURE,0,output+1,4096,false));
            CHECK(output[0]==0x55 && !memcmp(input+1,output+1,4096));
            CHECK(load3d(c.texture-4,4)==0x7a7a7a7au && load3d(c.texture+4096,4)==0x7a7a7a7au);
            CHECK(savage3d_mesa_transfer(&gpu3d,&c,CIUKI_DRM_TEXTURE,1,input,4,true)==-EINVAL);
            CHECK(savage3d_mesa_transfer(&gpu3d,&c,CIUKI_DRM_TEXTURE,4,input,4096,true)==-EINVAL);
            CHECK(!locks && !gpu3d.dirty && !m.reg[0x48c40/4]);
            printf("HL texture-UC mock upload bytes=4096 calls=%u cpu_us=%.3f readback and guards PASS\n",loops,us);
        }
        for(unsigned region=CIUKI_DRM_FRONT;region<=CIUKI_DRM_DEPTH;region++) {
            unsigned bpp=region==CIUKI_DRM_DEPTH ? (depth==16?2:4) : color/8;
            uint32_t base=region==CIUKI_DRM_FRONT ? c.front : region==CIUKI_DRM_BACK ? c.back : c.depth;
            unsigned pitch=64*bpp,bytes=pitch*c.height;
            unsigned char input[8192],output[8192];
            memset(ram3d,0x7a,sizeof(ram3d));
            for(unsigned i=0;i<bytes;i++) input[i]=(unsigned char)(i*13+i/pitch);
            CHECK(!savage3d_mesa_transfer(&gpu3d,&c,region,0,input,bytes,true));
            for(unsigned y=0;y<c.height;y++) for(unsigned x=0;x<c.width;x++) {
                uint32_t value=0;memcpy(&value,input+(y*c.width+x)*bpp,bpp);
                CHECK(load3d(destination3d(base,pitch,bpp,x,y),bpp)==value);
            }
            CHECK(load3d(base+bytes,4)==0x7a7a7a7au);
            /* Seed the physical target independently of the transfer loop. */
            for(unsigned y=0;y<c.height;y++) for(unsigned x=0;x<c.width;x++)
                store3d(destination3d(base,pitch,bpp,x,y),0x12345678u+y,bpp);
            CHECK(!savage3d_mesa_transfer(&gpu3d,&c,region,0,output,bytes,false));
            for(unsigned y=0;y<c.height;y++) for(unsigned x=0;x<c.width;x++) {
                uint32_t value=0;memcpy(&value,output+(y*c.width+x)*bpp,bpp);
                CHECK(value==((0x12345678u+y)&(bpp==2?65535u:UINT32_MAX)));
            }
            CHECK(!locks && !gpu3d.dirty && !m.reg[0x48c40/4]);
        }
    }
    puts("Mesa attachment transfers: full-height front/back/depth, RGB565/RGBA8888 x D16/D24, physical rows and guard sentinel PASS");
}
static int u13_recovery_timing3d;
static void mesa_submit3d(void)
{
    for (unsigned variant=0;variant<3;variant++) {
        prepare(32);m.exact_clock=true;count3d=need3d=writes3d=0;
        gpu3d=(struct savage3d_device){.engine=&test_engine,.qualified=true,.generation=42,
            .heap={0x800000,sizeof(ram3d)},.memory={0,memory_read3d,memory_write3d,lock3d,unlock3d}};
        test_engine.render3d_qualified=true;test_engine.io.write32=write_engine3d;
        struct mesa_drm_config c={.width=64,.height=32,.color_bits=32,.depth_bits=16,
            .heap_first=0x800000,.heap_bytes=sizeof(ram3d),.front=0x801000};
        m.reg[0x8128/4]=0x12345678u;m.reg[SAVAGE3D_BCI_POWER/4]=0x3f00u;
        const uint32_t words[]={0x4bcc8c00,c.front,0x11200040,0xffabcdef,0,0x00020002};
        memset(ram3d,0x71,sizeof(ram3d));
        uint32_t saved_descriptors[4];for(unsigned i=0;i<4;i++)saved_descriptors[i]=m.reg[(0x8170+i*4)/4];
        restore_fixture3d();
        bad_restore3d=variant==1;draw3d=bad_restore3d ? 1 : 0;
        m.event_wrong=variant==2;
        unsigned before=m.event_reads;
        uint64_t submit_begin=m.us;
        int e=savage3d_mesa_submit(&gpu3d,&c,words,ARRAY_SIZE(words));
        if (u13_recovery_timing3d) {
            uint64_t elapsed=m.us-submit_begin;
            /* Normal display cadence is distinct from fault containment.
             * Existing production policy: one 500 ms stream deadline plus
             * four 20 ms idle/reset allowances, never a restarted stream. */
            uint64_t budget=variant ? RENDER3D_WAIT_US+4ull*WAIT_US : 16667ull;
            printf("U13_SAVAGE_RECOVERY variant=%u error=%d elapsed_us=%llu reset_us=%llu budget_us=%llu locks=%u dirty=%u quarantined=%u\n",
                   variant,e,(unsigned long long)elapsed,(unsigned long long)test_engine.reset_us,
                   (unsigned long long)budget,locks,gpu3d.dirty,test_engine.quarantined);
            CHECK(elapsed<=budget);
        }
        CHECK(variant!=1 || restore_drops3d);
        if (!variant) {
            CHECK(!e && !gpu3d.dirty && !gpu3d.lost && !locks);
            CHECK(m.reg[0x8128/4]==0x12345678u && m.reg[SAVAGE3D_BCI_POWER/4]==0x3f00u);
            for (unsigned i=0;i<4;i++) CHECK(m.reg[(0x8170+i*4)/4]==saved_descriptors[i]);
            CHECK(load3d(destination3d(c.front,256,4,0,0),4)==0xffabcdefu);
            CHECK(load3d(c.front-4,4)==0x71717171u);
            printf("Q3PERF_OWNER payload_words=6 mmio_words=%u completion_event_reads=%u mask_restored=1 descriptors_restored=1 power_restored=1\n",
                writes3d,m.event_reads-before);
        } else {
            CHECK(e && test_engine.quarantined && !locks);
            if (variant==2) CHECK(test_engine.reset3d_done && !test_engine.reset3d_error &&
                !strcmp(test_engine.reset3d_step,"upstream_ge_cr66") &&
                !(test_engine.reset_cr66_after&2u) && test_engine.cpu_safe);
            CHECK(variant==2 || gpu3d.lost); /* a proven reset may contain the 3D fault */
            unsigned emitted=writes3d;
            CHECK(savage3d_mesa_submit(&gpu3d,&c,words,ARRAY_SIZE(words))==-ENODEV && writes3d==emitted);
        }
        bad_restore3d=false;finish();
    }
    puts("Mesa submission: shared mask/descriptors/power restored after completion, failed restore and wrong event quarantine, lost-device no-write PASS");
}
#ifdef SAVAGE_ASYNC_TEST
#include "savage3d_async.inc"
#include "savage3d_glperf2.inc"
#endif
int main(int argc,char **argv)
{
    setvbuf(stdout,0,_IONBF,0);
    shard_parse3d();   /* fx-followups7: SAVAGE3D_SHARD, see savage3d_fullsize.inc */
#ifdef SAVAGE_ASYNC_TEST
    if(argc==2 && !strcmp(argv[1],"mesa-async")) { mesa_async3d();return failures?1:0; }
    if(argc==2 && !strcmp(argv[1],"glperf2")) { glperf23d();return failures?1:0; }
#endif
    if(argc==2 && !strcmp(argv[1],"mesa-transfer")) { mesa_transfers3d();return failures?1:0; }
    if(argc==2 && !strcmp(argv[1],"mesa-submit")) { mesa_submit3d();return failures?1:0; }
    if (argc==2 && !strcmp(argv[1],"u13anim-recovery")) {
        u13_recovery_timing3d=1; mesa_submit3d();
        puts("fx-u13anim existing connected Savage owner/MMIO/restore recovery timing PASS");
        return failures ? 1 : 0;
    }
    if (argc==2 && !strcmp(argv[1],"gate-policy")) {
        savage3d_precision_gate=false; probe_color_bias3d=24; backend3d(0,false);
        probe_color_bias3d=0; backend3d(1,false); backend3d(4,false);
        puts("fx-3dgate: production minimum diagnostics, real guard/restore faults still quarantine PASS");
        return failures ? 1 : 0;
    }
    /* The existing cases test the precision oracle itself; "nogate" runs the
     * owner's 2026-11-10 default (oracle off, diagnostics only). */
    savage3d_precision_gate=!(argc==2 && !strcmp(argv[1],"nogate"));
    if (argc==2 && !strcmp(argv[1],"nogate")) {
        fullsize3d(640,480,0); for (unsigned f=8;f<=13;f++) fullsize3d(640,480,f);
        attachments3d(640,480,true,10,false); attachments3d(640,480,true,0,false);
        puts("owner decision 2026-11-10: precision mismatches are diagnostics, perspective stays qualified PASS");
        return 0;
    }
    if (argc==2 && !strcmp(argv[1],"savprobe")) {
        background_minimum3d=true;
        for (savprobe_case3d=SAVPROBE_GUARD_LATE;savprobe_case3d<=SAVPROBE_BUS_STOPPED;savprobe_case3d++) backend3d(0,false);
        savprobe_case3d=0;
        /* The full-size gate's readback: slow completed reads qualify (5),
         * a bus that stops answering is refused at phase 8, engine kept (6). */
        fullsize3d(64,64,5); fullsize3d(64,64,6);
        return failures ? 1 : 0;
    }
    if (argc==2 && !strcmp(argv[1],"background")) {
        background_suite3d(); background_minimum3d=true; backend3d(0,false);
    }
    else if (argc==2 && !strcmp(argv[1],"scanout")) { scanout_receipt3d(); scanout_window3d(); scanout_5653d(); resident3d(); }
    else if (argc==2 && !strcmp(argv[1],"cache")) cache_epoch3d();
    else if (argc==2 && !strcmp(argv[1],"power")) { t23_power3d(); t23_img13_3d(); t23_phase2_3d(); }
    else if (argc==2 && !strcmp(argv[1],"probe2")) { probe2_destination3d(); probe2_golden3d(); probe2_decisions3d(); probe2_subtiles3d(); }
    else if (argc==2 && !strcmp(argv[1],"color-boundary")) { for (unsigned f=14;f<=17;f++) fullsize3d(64,64,f); }
    else if (argc==2 && !strcmp(argv[1],"img26")) {
        fullsize3d(640,480,18); fullsize3d(640,480,19);
        /* fx-t26 review: a clear completing near the 20 ms deadline, then a
         * genuine hang ended by the CR66 reset and one the reset cannot end. */
        fullsize3d(640,480,20); fullsize3d(640,480,21); fullsize3d(640,480,22);
    }
    /* fx-t29 (img29): the 256-triangle phase meets a 25 ms CPU stall. */
    else if (argc==2 && !strcmp(argv[1],"img29")) { fullsize3d(640,480,23); fullsize3d(640,480,24); }
    /* fx-t30 (img30): the hardware's sample point on the 256-triangle
     * hypotenuses (25), and a 1024x768 full-screen list drawn in 24 ms (26). */
    else if (argc==2 && !strcmp(argv[1],"img30")) { fullsize3d(640,480,25); fullsize3d(1024,768,25); fullsize3d(1024,768,26); fullsize3d(64,64,27); }
    /* fx-t30 review F1: engine entry refused three times, each retry's
     * checkpoint yielding 86 ms: charged to enter_us, not engine_us. */
    else if (argc==2 && !strcmp(argv[1],"img30-enter")) fullsize3d(64,64,27);
    /* fx-t34 round 2: the T23's 1/8-pixel depth sample point alone. */
    else if (argc==2 && !strcmp(argv[1],"img34-d24")) attachments3d(640,480,true,10,false);
    /* fx-t31 position class, refused since the fx-t34 lead decision. */
    else if (argc==2 && !strcmp(argv[1],"img31-position")) { fullsize3d(640,480,35); fullsize3d(1024,768,35); }
    /* fx-t31 (img31c): the chip's RGB deviation under the precision phases
     * (30), its 16-significant-bit 24-bit Z (attachment 7), its deviation at
     * an RGB565 boundary (attachment 8) and the 800x600 REPEAT seam (33). */
    else if (argc==2 && !strcmp(argv[1],"img31")) {
        fullsize3d(640,480,30);
        fullsize3d(640,480,34); fullsize3d(1024,768,34);
        fullsize3d(640,480,35); fullsize3d(1024,768,35);
        attachments3d(640,480,true,7,false); attachments3d(1024,768,true,7,false);
        attachments3d(640,480,true,9,false);
        attachments3d(640,480,false,8,false); attachments3d(1024,768,false,8,false);
        fullsize3d(800,600,33);
    }
    /* fx-t34 (img34): a cancellation inside precision phase 1 keeps the
     * profile (37); the chip's level choice under EML=0 with MAX D LEVEL
     * 15 (fault 36), on Mesa's dMax 0 for a non-mipmapped sampler. */
    else if (argc==2 && !strcmp(argv[1],"img34")) { fullsize3d(1024,768,37); fullsize3d(640,480,36); fullsize3d(1024,768,36); fullsize3d(800,600,36); attachments3d(640,480,true,10,false); }
    /* fx-t30 review H3: a busy command interface at the MM48C24 write. */
    else if (argc==2 && !strcmp(argv[1],"img30-power")) { fullsize3d(64,64,28); fullsize3d(64,64,29); }
    else if (argc==2 && !strcmp(argv[1],"probe2-format")) backend3d(0,false);
    /* fx-q3-savage (T23 982b2c54): Mesa texture limit, hardware scissor,
     * sliced 640x480 colour + D24S8 transfers instead of a context failure. */
    else if (argc==2 && !strcmp(argv[1],"q3")) q3_suite3d();
    else if (argc==2 && !strcmp(argv[1],"probe2-decisions")) probe2_decisions3d();
    else if (argc==2 && !strcmp(argv[1],"t23")) {
        attachments3d(1024,768,true,0,false); attachments3d(1024,768,true,0,true);
    }
    else if (argc==2 && !strcmp(argv[1],"formats")) attachment_suite3d();
    else if (argc==2 && !strcmp(argv[1],"fullsize")) fullsize_suite3d();
    else if (argc==2 && !strcmp(argv[1],"restore-faults")) {
        fullsize3d(64,64,3);
        attachments3d(64,64,false,5,false);
        attachments3d(64,64,true,5,false);
    }
    else if (argc==2 && !strcmp(argv[1],"batch")) large_batch3d();
    else if (argc==2 && !strcmp(argv[1],"review4")) review4_suite3d();
    else if (argc==2 && !strcmp(argv[1],"shader")) shader_precision3d();
    else if (argc==2 && !strcmp(argv[1],"variants")) backend3d(0,true);
    else for (unsigned i=0;i<6;i++) backend3d(i,i==0);
    shard_report3d();
    printf("Savage shaded fragments=%llu\n",(unsigned long long)fragments3d);
    printf("Savage production packets/owner: positive textured Gouraud D16 probe, conversion, guards, restoration, rejection/fault containment: %s\n",failures ? "FAIL" : "PASS");
    fflush(stdout); return failures ? 1 : 0;
}
