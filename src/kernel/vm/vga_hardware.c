/* VGA indexed registers, palette and planar memory transport. See the dated
 * f3-20 firmware ownership amendment for latch/readback limitations.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "vga_hardware.h"
#include <ciuki/task.h>
/* Keep indexed register pairs and latch replay
 * indivisible; service the slow UC aperture every 256 bytes instead. */
static uint8_t hw_rd(const struct vga_hardware_bus *b, uint16_t p) { return b->in(b->arg,p); }
static void hw_wr(const struct vga_hardware_bus *b, uint16_t p, uint8_t v) { b->out(b->arg,p,v); }
static void indexed(const struct vga_hardware_bus *b, uint16_t p, unsigned i, uint8_t v)
{ hw_wr(b,p,(uint8_t)i); hw_wr(b,p+1,v); }
static uint16_t crport(const cvga_state *v) { return v->misc & 1 ? 0x3D4 : 0x3B4; }
static void registers(const cvga_state *v, const struct vga_hardware_bus *b, int blank)
{
    uint16_t c=crport(v);
    hw_wr(b,0x3C3,1);
    indexed(b,0x3C4,0,1); /* synchronous reset before changing clocks */
    hw_wr(b,0x3C2,v->misc);
    for (unsigned i=1;i<5;i++) indexed(b,0x3C4,i,v->seq[i] | (i==1 && blank ? 0x20 : 0));
    indexed(b,0x3C4,0,v->seq[0]);
    indexed(b,c,0x11,v->crtc[0x11]&0x7F);
    for (unsigned i=0;i<25;i++) if (i!=0x11) indexed(b,c,i,v->crtc[i]);
    indexed(b,c,0x11,v->crtc[0x11]);
    for (unsigned i=0;i<9;i++) indexed(b,0x3CE,i,v->gc[i]);
    for (unsigned i=0;i<21;i++) {
        hw_rd(b,c+6); hw_wr(b,0x3C0,(uint8_t)i); hw_wr(b,0x3C0,v->attr[i]);
    }
    hw_wr(b,c+6,v->feature);
    hw_wr(b,0x3C6,v->dac_mask); hw_wr(b,0x3C8,0);
    for (unsigned i=0;i<256;i++) {
        for (unsigned k=0;k<3;k++) hw_wr(b,0x3C9,v->dac[i][k]);
        if (!(i&15)) kpreempt_point();
    }
}
static void indexes(const cvga_state *v, const struct vga_hardware_bus *b)
{
    hw_wr(b,0x3C4,v->seq_index); hw_wr(b,0x3CE,v->gc_index); hw_wr(b,crport(v),v->crtc_index);
    hw_rd(b,crport(v)+6); hw_wr(b,0x3C0,v->attr_index);
    if (!v->attr_data_phase) hw_rd(b,crport(v)+6);
    hw_wr(b,v->dac_read_mode ? 0x3C7 : 0x3C8,v->dac_index);
    /* Restore a partial DAC transaction by replaying its preceding components. */
    for (unsigned k=0;k<v->dac_component && k<3;k++) {
        if (v->dac_read_mode) hw_rd(b,0x3C9);
        else hw_wr(b,0x3C9,v->dac[v->dac_index][k]);
    }
    hw_wr(b,0x3C3,v->enable);
}
/* fx-egablank: CPU access to the four planes that leaves scanout as the
 * guest programmed it: A0000h 64 KiB map, sequential addressing, read and
 * write mode 0 without set/reset, rotation, logical function or bit mask.
 * SR04, GR04, GR05 bits 0-4 and GR06 bits 1-3 select CPU addressing only
 * (IBM VGA Technical Reference, Sequencer Memory Mode, Graphics Mode and
 * Miscellaneous registers); the shift-register mode (GR05 bits 5-6), the
 * graphics/alphanumeric select (GR06 bit 0), the screen-off bit (SR01 bit
 * 5) and the clocks keep their values. planar() below blanks instead, for
 * the full loads that reprogram everything. */
static void cpu_planes(const cvga_state *v, const struct vga_hardware_bus *b)
{
    indexed(b,0x3C4,4,6);
    indexed(b,0x3CE,1,0); indexed(b,0x3CE,3,0);
    indexed(b,0x3CE,5,v->gc[5]&0x60); indexed(b,0x3CE,6,(v->gc[6]&1)|4); indexed(b,0x3CE,8,0xFF);
}
static void cpu_planes_end(const cvga_state *v, const struct vga_hardware_bus *b)
{
    static const uint8_t gc[]={1,3,4,5,6,8};
    indexed(b,0x3C4,2,v->seq[2]); indexed(b,0x3C4,4,v->seq[4]);
    for (unsigned i=0;i<sizeof(gc);i++) indexed(b,0x3CE,gc[i],v->gc[gc[i]]);
}
static void planar(const struct vga_hardware_bus *b)
{
    indexed(b,0x3C4,1,0x21); /* blank during transfer */
    indexed(b,0x3C4,4,6); /* extended, sequential, chain-4 off */
    indexed(b,0x3CE,0,0); indexed(b,0x3CE,1,0); indexed(b,0x3CE,3,0);
    indexed(b,0x3CE,5,0); indexed(b,0x3CE,6,5); indexed(b,0x3CE,8,0xFF);
}
static void read_registers(cvga_state *v, const struct vga_hardware_bus *b, bool dac8, bool palette)
{
    v->misc=hw_rd(b,0x3CC); v->feature=hw_rd(b,0x3CA);
    if (b->readable_enable) v->enable=hw_rd(b,0x3C3);
    v->seq_index=hw_rd(b,0x3C4); v->gc_index=hw_rd(b,0x3CE); v->crtc_index=hw_rd(b,crport(v));
    bool data;
    v->attr_index=vga_attr_address(b,crport(v)+6,&data); v->attr_data_phase=data;
    v->dac_mask=hw_rd(b,0x3C6); v->dac_index=hw_rd(b,0x3C8); v->dac_component=0; v->dac_read_mode=0;
    for (unsigned i=0;i<5;i++) { hw_wr(b,0x3C4,i); v->seq[i]=hw_rd(b,0x3C5); }
    for (unsigned i=0;i<9;i++) { hw_wr(b,0x3CE,i); v->gc[i]=hw_rd(b,0x3CF); }
    for (unsigned i=0;i<25;i++) { hw_wr(b,crport(v),i); v->crtc[i]=hw_rd(b,crport(v)+1); }
    /* The internal palette reads back only with the source clear, a
     * disabled display (IBM VGA, Attribute Address register bit 5); 10h-14h
     * and the DAC transfer below (with its safe points) keep the guest's. */
    for (unsigned i=palette ? 0 : 16;i<21;i++) {
        hw_rd(b,crport(v)+6); hw_wr(b,0x3C0,(uint8_t)(i<16 ? i : i|(v->attr_index&0x20u))); v->attr[i]=hw_rd(b,0x3C1);
    }
    hw_rd(b,crport(v)+6); hw_wr(b,0x3C0,v->attr_index);
    hw_wr(b,0x3C7,0);
    for (unsigned i=0;i<256;i++) {
        for (unsigned k=0;k<3;k++) v->dac[i][k]=hw_rd(b,0x3C9)&(dac8 ? 255 : 63);
        if (!(i&15)) kpreempt_point();
    }
    indexes(v,b);
}
void vga_hardware_read_registers(cvga_state *v, const struct vga_hardware_bus *b, bool dac8)
{ read_registers(v,b,dac8,true); }
void vga_hardware_capture_planes(cvga_state *v, const struct vga_hardware_bus *b)
{
    planar(b);
    for (unsigned p=0;p<4;p++) {
        indexed(b,0x3CE,4,p);
        for (unsigned a=0;a<CVGA_PLANE_SIZE;a++) {
            v->plane[p][a]=b->read(b->arg,a);
            if ((a&255)==255) kpreempt_point();
        }
    }
    /* No standard latch readback exists. Preserve every VRAM byte, and make
     * the model agree with the latches loaded by the final capture read. */
    for (unsigned p=0;p<4;p++) v->latch[p]=v->plane[p][CVGA_PLANE_SIZE-1];
    for (unsigned p=0;p<4;p++) for (unsigned i=0;i<CVGA_DIRTY_BYTES;i++) v->dirty[p][i]=0xFF;
    v->changes++; v->display_changes++;
}
void vga_hardware_capture(cvga_state *v, const struct vga_hardware_bus *b)
{
    (void)vga_hardware_capture_pages(v,b,VGA_HARDWARE_ALL_PAGES,0,0);
}
/* fx-22: the registers, then only the 4 KiB plane pages in `pages` (bit n:
 * offsets n*4096..n*4096+4095 of all four planes), page by page so that an
 * expiry leaves whole pages. The final read of offset FFFFh loads the
 * latches as the full capture does; the model keeps that byte's value. */
static uint16_t capture(cvga_state *v, const struct vga_hardware_bus *b, uint16_t pages,
                        bool (*expired)(void *), void *ctx, bool palette)
{
    read_registers(v,b,false,palette);
    cpu_planes(v,b);
    uint16_t done=0;
    for (unsigned page=0;page<CVGA_PLANE_SIZE/4096u;page++) {
        if (!(pages&(1u<<page))) continue;
        if (expired && expired(ctx)) break;
        for (unsigned p=0;p<4;p++) {
            indexed(b,0x3CE,4,p);
            for (unsigned a=page*4096u;a<(page+1)*4096u;a++) {
                v->plane[p][a]=b->read(b->arg,a);
                if ((a&255)==255) kpreempt_point();
            }
            for (unsigned i=page*4096u/(CVGA_DIRTY_GRANULE*8u);i<(page+1)*4096u/(CVGA_DIRTY_GRANULE*8u);i++)
                v->dirty[p][i]=0xFF;
        }
        done|=(uint16_t)(1u<<page);
    }
    indexed(b,0x3CE,4,3); (void)b->read(b->arg,CVGA_PLANE_SIZE-1);
    for (unsigned p=0;p<4;p++) v->latch[p]=v->plane[p][CVGA_PLANE_SIZE-1];
    v->changes++; v->display_changes++; /* the registers may differ even without pages */
    /* fx-egablank: restore what cpu_planes changed. Rewriting every register
     * (synchronous reset, attribute loads with the source clear) disabled
     * the display the guest still shows. */
    cpu_planes_end(v,b); indexes(v,b);
    return done;
}
uint16_t vga_hardware_capture_pages(cvga_state *v, const struct vga_hardware_bus *b, uint16_t pages,
                                    bool (*expired)(void *), void *ctx)
{ return capture(v,b,pages,expired,ctx,true); }
uint16_t vga_hardware_capture_service(cvga_state *v, const struct vga_hardware_bus *b, uint16_t pages, bool palette)
{ return capture(v,b,pages,0,0,palette); }
/* fx-modex: QEMU's std VGA keeps the planes compacted by display address:
 * while CRTC 14h bit 6 (doubleword addressing) is set it shifts a CPU plane
 * offset right by two (hw/display/vga.c v11.1.2, vga_mem_writeb/readb), so
 * plane bytes 4n..4n+3 are one QEMU cell and the last store wins. QEMU's
 * scanout shows that cell as display address n, which the model's physical
 * layout keeps in plane byte 4n (virtual_vga.h). On IBM VGA the CRTC mode
 * changes only the scan address (Technical Reference 2-72, 2-74) and the
 * four bytes are distinct, so their order is free. Storing byte 4n of each
 * group last gives both adapters the model's displayed byte. a is a
 * multiple of four; dw is the adapter's CR14 bit 6 while the stores run. */
static void put_group(const cvga_state *v, const struct vga_hardware_bus *b, unsigned p, unsigned a, bool dw)
{
    for (unsigned k=1;k<=4;k++) {
        unsigned at=dw ? a+(k&3) : a+k-1;
        b->write(b->arg,at,v->plane[p][at]);
    }
}
/* Load latches through a temporary byte, then restore the original byte
 * with mode-0 writes (writes do not load latches). No reserved guest byte.
 * With doubleword addressing the temporary byte shares QEMU's cell with
 * byte FFFCh, which goes back last (put_group). */
static void latch_load(const cvga_state *v, const struct vga_hardware_bus *b, bool dw)
{
    for (unsigned p=0;p<4;p++) {
        indexed(b,0x3C4,2,1u<<p); b->write(b->arg,0xFFFF,v->latch[p]);
    }
    b->read(b->arg,0xFFFF);
    for (unsigned p=0;p<4;p++) {
        indexed(b,0x3C4,2,1u<<p); b->write(b->arg,0xFFFF,v->plane[p][0xFFFF]);
        if (dw) b->write(b->arg,0xFFFC,v->plane[p][0xFFFC]);
    }
}
static void load(const cvga_state *v, const struct vga_hardware_bus *b, int blank)
{
    registers(v,b,1); planar(b);
    bool dw=(v->crtc[0x14]&0x40)!=0;    /* registers() loaded the model's CRTC */
    for (unsigned p=0;p<4;p++) {
        indexed(b,0x3C4,2,1u<<p);
        for (unsigned a=0;a<CVGA_PLANE_SIZE;a+=4) {
            put_group(v,b,p,a,dw);
            if ((a&255)==252) kpreempt_point();
        }
    }
    latch_load(v,b,dw);
    registers(v,b,blank); indexes(v,b);
}
void vga_hardware_load(const cvga_state *v, const struct vga_hardware_bus *b) { load(v,b,0); }
void vga_hardware_load_blanked(const cvga_state *v, const struct vga_hardware_bus *b) { load(v,b,1); }
void vga_hardware_unblank(const cvga_state *v, const struct vga_hardware_bus *b)
{ indexed(b,0x3C4,1,v->seq[1]); indexes(v,b); }

void vga_hardware_regs_save(struct vga_hardware_regs *r, const cvga_state *v)
{
    r->misc=v->misc; r->feature=v->feature; r->dac_mask=v->dac_mask;
    for (unsigned i=0;i<5;i++) r->seq[i]=v->seq[i];
    for (unsigned i=0;i<9;i++) r->gc[i]=v->gc[i];
    for (unsigned i=0;i<25;i++) r->crtc[i]=v->crtc[i];
    for (unsigned i=0;i<21;i++) r->attr[i]=v->attr[i];
    for (unsigned i=0;i<256;i++) for (unsigned k=0;k<3;k++) r->dac[i][k]=v->dac[i][k];
    for (unsigned p=0;p<4;p++) r->latch[p]=v->latch[p];
}
bool vga_hardware_update(const struct vga_hardware_regs *was, const cvga_state *v,
                         const uint8_t damage[4][CVGA_DIRTY_BYTES], const struct vga_hardware_bus *b)
{
    if (was->misc!=v->misc || was->seq[0]!=v->seq[0] || ((was->seq[1]^v->seq[1])&~0x20u)) return false;
    uint16_t c=crport(v);
    bool memory=false;
    for (unsigned p=0;p<4;p++) {
        memory|=was->latch[p]!=v->latch[p];
        for (unsigned i=0;i<CVGA_DIRTY_BYTES && !memory;i++) memory=damage[p][i]!=0;
    }
    if (memory) {
        cpu_planes(v,b);
        /* The stores run before the registers below: the adapter's CRTC is
         * still the one the transfer began with. */
        bool dw=(was->crtc[0x14]&0x40)!=0;
        unsigned n=0;
        for (unsigned p=0;p<4;p++) {
            indexed(b,0x3C4,2,1u<<p);
            for (unsigned i=0;i<CVGA_DIRTY_BYTES;i++) for (unsigned bit=0;bit<8;bit++) {
                if (!(damage[p][i]&(1u<<bit))) continue;
                unsigned a=(i*8u+bit)*CVGA_DIRTY_GRANULE;
                for (unsigned k=0;k<CVGA_DIRTY_GRANULE;k+=4) {
                    put_group(v,b,p,a+k,dw);
                    if (!((n+=4)&255)) kpreempt_point();
                }
            }
        }
        bool latches=false;
        for (unsigned p=0;p<4;p++) latches|=was->latch[p]!=v->latch[p];
        if (latches) latch_load(v,b,dw); /* as load() */
        cpu_planes_end(v,b);
    }
    for (unsigned i=1;i<5;i++) if (was->seq[i]!=v->seq[i]) indexed(b,0x3C4,i,v->seq[i]);
    /* CR00-CR07 are written only with CR11 bit 7 (protect) clear. */
    bool locked=was->crtc[0x11]!=v->crtc[0x11];
    for (unsigned i=0;i<8;i++) locked|=was->crtc[i]!=v->crtc[i];
    if (locked) indexed(b,c,0x11,v->crtc[0x11]&0x7F);
    for (unsigned i=0;i<25;i++) if (i!=0x11 && was->crtc[i]!=v->crtc[i]) indexed(b,c,i,v->crtc[i]);
    if (locked) indexed(b,c,0x11,v->crtc[0x11]);
    for (unsigned i=0;i<9;i++) if (was->gc[i]!=v->gc[i]) indexed(b,0x3CE,i,v->gc[i]);
    if (was->feature!=v->feature) hw_wr(b,c+6,v->feature);
    if (was->dac_mask!=v->dac_mask) hw_wr(b,0x3C6,v->dac_mask);
    for (unsigned i=0,next=256,n=0;i<256;i++) {
        if (was->dac[i][0]==v->dac[i][0] && was->dac[i][1]==v->dac[i][1] && was->dac[i][2]==v->dac[i][2]) continue;
        if (next!=i) hw_wr(b,0x3C8,(uint8_t)i);
        for (unsigned k=0;k<3;k++) hw_wr(b,0x3C9,v->dac[i][k]);
        next=i+1;
        if (!(++n&15)) kpreempt_point();
    }
    /* Palette registers 00h-0Fh load only with the source clear (IBM VGA,
     * Attribute Address register bit 5): the display is disabled from that
     * index to the restore of the guest's address, as by the VGA BIOS's own
     * AX=1000h. No safe point, port wait or memory cycle in between. */
    bool palette=false;
    for (unsigned i=0;i<16;i++) if (was->attr[i]!=v->attr[i]) {
        hw_rd(b,c+6); hw_wr(b,0x3C0,(uint8_t)i); hw_wr(b,0x3C0,v->attr[i]); palette=true;
    }
    if (palette) hw_wr(b,0x3C0,v->attr_index);
    for (unsigned i=16;i<21;i++) if (was->attr[i]!=v->attr[i]) {
        hw_rd(b,c+6); hw_wr(b,0x3C0,(uint8_t)(i|(v->attr_index&0x20))); hw_wr(b,0x3C0,v->attr[i]);
    }
    indexes(v,b);
    return true;
}
void vga_hardware_read_palette(cvga_state *v, const struct vga_hardware_regs *was, uint16_t which,
                               const struct vga_hardware_bus *b)
{
    uint16_t status=was->misc&1 ? 0x3DA : 0x3BA;
    for (unsigned i=0;i<16;i++) if (which&(1u<<i)) {
        hw_rd(b,status); hw_wr(b,0x3C0,(uint8_t)i); v->attr[i]=hw_rd(b,0x3C1);
    }
}
unsigned vga_hardware_verify(const cvga_state *v, const struct vga_hardware_bus *b)
{
    static const uint8_t sr_mask[]={3,0x3D,15,0x3F,14};
    static const uint8_t gr_mask[]={15,15,15,31,3,0x7B,15,15,255};
    unsigned bad=0;
    /* 3C3h (Video Subsystem Enable) is written by load but never verified: its
     * readback is adapter-defined (add-in cards decode 46E8h instead; QEMU's
     * VGA has no 3C3h handler and reads 00h, hw/display/vga.c vga_ioport_read).
     * self-test dos.fullscreen_13h 2026-10-29: registers=1 on QEMU std VGA. */
    if ((hw_rd(b,0x3CC)^v->misc)&0xEF) bad|=1;
    for (unsigned i=0;i<5;i++) {
        hw_wr(b,0x3C4,i);
        if ((hw_rd(b,0x3C5)^v->seq[i])&sr_mask[i]) bad|=2;
    }
    for (unsigned i=0;i<9;i++) {
        hw_wr(b,0x3CE,i);
        if ((hw_rd(b,0x3CF)^v->gc[i])&gr_mask[i]) bad|=4;
    }
    uint16_t c=crport(v);
    for (unsigned i=0;i<25;i++) {
        hw_wr(b,c,i);
        if (hw_rd(b,c+1)!=v->crtc[i]) bad|=8;
    }
    for (unsigned i=0;i<21;i++) {
        hw_rd(b,c+6); hw_wr(b,0x3C0,i);
        if (hw_rd(b,0x3C1)!=v->attr[i]) bad|=16;
    }
    indexes(v,b);
    return bad;
}
