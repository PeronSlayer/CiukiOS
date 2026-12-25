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
    if (v->dac_read_mode) hw_wr(b,0x3C8,v->dac_write_index);
    hw_wr(b,v->dac_read_mode ? 0x3C7 : 0x3C8,v->dac_index);
    /* Restore a partial DAC transaction by replaying its preceding components. */
    for (unsigned k=0;k<v->dac_component && k<3;k++) {
        if (v->dac_read_mode) hw_rd(b,0x3C9);
        else hw_wr(b,0x3C9,v->dac_pending[k]);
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
/* fx-egavideo: the screen is off during the transfer (SR01 bit 5) with the
 * model's clocking otherwise kept. SR01 bits 0 and 3 (8/9-dot clock, dot
 * clock divided by two) change only under a synchronous reset (IBM VGA
 * Technical Reference 2-48, 2-100), which registers() applies; the former
 * fixed 21h cleared bit 3 of mode 0Dh and the 40-column text modes (SR01
 * 09h) in the middle of every load, a dot clock change with the sequencer
 * running. */
static void planar(const cvga_state *v, const struct vga_hardware_bus *b)
{
    indexed(b,0x3C4,1,v->seq[1]|0x20); /* blank during transfer */
    indexed(b,0x3C4,4,6); /* extended, sequential, chain-4 off */
    indexed(b,0x3CE,0,0); indexed(b,0x3CE,1,0); indexed(b,0x3CE,3,0);
    indexed(b,0x3CE,5,0); indexed(b,0x3CE,6,5); indexed(b,0x3CE,8,0xFF);
}
/* fx-fstext (acc-t23 acc-dos-games war2, runs 07899f25 and f99b6aab: a full
 * screen on QEMU's std VGA showed "E.R.R.O.R.:."). A CRTC in word mode
 * (CR17 bit 6 clear, CR14 bit 6 clear) scans planes 0 and 1 as odd/even
 * cells: the text modes and the CGA-compatible ones, whose guests and VGA
 * BIOS store a cell through odd/even CPU addressing (SR04 bit 2 clear, GR05
 * bit 4, GR06 bit 1): the character at an even CPU address in plane 0, the
 * attribute at the next odd one in plane 1. IBM VGA keeps the cell at the
 * CPU offset with A0 replaced by a higher address bit (A16 in the 128 KiB
 * map, the Misc Output page bit in the others) and its CRTC rotates the
 * display address in word mode (d<<1, MA13 or MA15 into MA0): cell n at
 * plane offset 2n, the model's layout (virtual_vga.c memory_address,
 * scan_address). QEMU's std VGA instead shifts the CPU offset of these
 * accesses right by one and its text scanout reads one cell per character
 * (hw/display/vga.c v11.1.2, vga_mem_writeb/vga_mem_readb, vga_draw_text):
 * cell n at plane offset n. The sequential transfer below (SR04 bit 2 set,
 * which QEMU does not shift in word mode) is exact on IBM VGA and put
 * character n at QEMU cell 2n. Every such transfer therefore also stores, and the capture also
 * reads, the cells of planes 0 and 1 through the guest's own odd/even
 * window (its GR06 map, its Misc Output page bit), as the guest and the
 * BIOS address them: each adapter then holds the cells where its scanout
 * and the guest's next access look. On IBM VGA that pass rewrites, or
 * reads, the bytes the sequential one did. The font in plane 2 stays
 * sequential: QEMU and IBM VGA read glyphs from consecutive plane 2
 * offsets. A disabled memory decode (Misc Output bit 1, 3C3h) has no
 * window. The native providers' own save and restore of one adapter
 * (capture_planes, load_blanked) stay physical: same adapter both ways.
 * docs/validation/fx-fstext.md. */
/* Word mode with a text scanout (GR06 bit 0 clear, whatever addressing a
 * font load in progress has set) or with the guest's odd/even stores (SR04
 * bit 2 clear: the CGA-compatible modes). A word-mode tweak of unchained
 * 256-colour memory (sequential stores) keeps the sequential layout, which
 * its own stores leave on QEMU too. */
static bool cells_odd_even(const cvga_state *v, uint8_t cr14, uint8_t cr17)
{
    return !(cr14&0x40) && !(cr17&0x40) && (!(v->gc[6]&1) || !(v->seq[4]&4)) &&
           (v->misc&2) && v->enable;
}
/* The CPU offset (from A0000h) that odd/even addressing with GR06 bit 1
 * maps to plane p (0 or 1) byte k, as virtual_vga.c memory_address does:
 * A0 selects the plane, A16 replaces it, the map bounds the window. */
static bool cell_address(const cvga_state *v, unsigned p, unsigned k, unsigned *at)
{
    static const uint32_t base[4]={0,0,0x10000,0x18000}, size[4]={0x20000,0x10000,0x8000,0x8000};
    unsigned map=(v->gc[6]>>2)&3, o=(k&0xFFFEu)|p|((k&1u)<<16);
    if (o>=size[map]) return false;
    *at=base[map]+o;
    return true;
}
/* The guest's odd/even CPU addressing for planes 0 and 1: write mode 0
 * without set/reset, rotation, logical function or bit mask, read mode 0
 * with GR04 0 (A0 selects the plane), the guest's map and shift mode. The
 * caller restores the transfer's own addressing afterwards. */
static void odd_even(const cvga_state *v, const struct vga_hardware_bus *b)
{
    indexed(b,0x3C4,2,3); indexed(b,0x3C4,4,2);
    indexed(b,0x3CE,1,0); indexed(b,0x3CE,3,0); indexed(b,0x3CE,4,0);
    indexed(b,0x3CE,5,(v->gc[5]&0x60)|0x10); indexed(b,0x3CE,6,(v->gc[6]&0x0D)|2);
    indexed(b,0x3CE,8,0xFF);
}
static unsigned cells_store(const cvga_state *v, const struct vga_hardware_bus *b,
                            unsigned p, unsigned from, unsigned to, unsigned n)
{
    for (unsigned k=from,at;k<to;k++) {
        if (!cell_address(v,p,k,&at)) continue;
        b->write(b->arg,at,v->plane[p][k]);
        if (!(++n&255)) kpreempt_point();
    }
    return n;
}
/* The model byte of plane p that the guest's odd/even offset 2c+p holds:
 * the cell c an adapter that keeps cells compacted (QEMU) stores at plane
 * offset c, where a sequential store to plane offset c also lands. */
static unsigned cell_of(unsigned c) { return ((2u*c)&0xFFFEu)|((c>>15)&1u); }
static void cells_load(cvga_state *v, const struct vga_hardware_bus *b, unsigned p, unsigned from, unsigned to)
{
    for (unsigned k=from,at;k<to;k++) {
        if (!cell_address(v,p,k,&at)) continue;
        v->plane[p][k]=b->read(b->arg,at);
        if ((k&255)==255) kpreempt_point();
    }
}
/* fx-t30-dosvga: dac=false keeps the model's 256 DAC entries (768 adapter
 * reads) for a non-shadow read whose caller does not need them. */
static void read_registers(cvga_state *v, const struct vga_hardware_bus *b, bool dac8, bool palette, bool shadow, bool dac)
{
    v->misc=hw_rd(b,0x3CC); v->feature=hw_rd(b,0x3CA);
    if (b->readable_enable) v->enable=hw_rd(b,0x3C3);
    if (!shadow) {
        v->seq_index=hw_rd(b,0x3C4); v->gc_index=hw_rd(b,0x3CE); v->crtc_index=hw_rd(b,crport(v));
        bool data;
        v->attr_index=vga_attr_address(b,crport(v)+6,&data); v->attr_data_phase=data;
        v->dac_index=hw_rd(b,0x3C8); v->dac_write_index=v->dac_index; v->dac_component=0; v->dac_read_mode=0;
    }
    v->dac_mask=hw_rd(b,0x3C6);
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
    if (!shadow && dac) {
        v->dac_bits=dac8 ? 8 : 6;
        hw_wr(b,0x3C7,0);
        for (unsigned i=0;i<256;i++) {
            for (unsigned k=0;k<3;k++) v->dac[i][k]=hw_rd(b,0x3C9)&(dac8 ? 255 : 63);
            if (!(i&15)) kpreempt_point();
        }
    }
    indexes(v,b);
}
void vga_hardware_read_registers(cvga_state *v, const struct vga_hardware_bus *b, bool dac8)
{ read_registers(v,b,dac8,true,false,true); }
void vga_hardware_capture_planes(cvga_state *v, const struct vga_hardware_bus *b)
{
    planar(v,b);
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
/* The selected pages, under cpu_planes() addressing (the caller brackets). */
static uint16_t read_pages(cvga_state *v, const struct vga_hardware_bus *b, uint16_t pages,
                           bool (*expired)(void *), void *ctx)
{
    /* fx-fstext: the adapter's own CRTC addressing (the model's copy). */
    bool cells=cells_odd_even(v,v->crtc[0x14],v->crtc[0x17]);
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
        if (cells) {
            /* The page's cells as the guest's odd/even reads see them. */
            odd_even(v,b);
            for (unsigned p=0;p<2;p++) cells_load(v,b,p,page*4096u,(page+1)*4096u);
            cpu_planes(v,b);
        }
        done|=(uint16_t)(1u<<page);
    }
    return done;
}
static uint16_t capture(cvga_state *v, const struct vga_hardware_bus *b, uint16_t pages,
                        bool (*expired)(void *), void *ctx, bool palette, bool shadow, bool dac)
{
    read_registers(v,b,false,palette,shadow,dac);
    cpu_planes(v,b);
    uint16_t done=read_pages(v,b,pages,expired,ctx);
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
{ return capture(v,b,pages,expired,ctx,true,false,true); }
uint16_t vga_hardware_capture_service(cvga_state *v, const struct vga_hardware_bus *b, uint16_t pages, bool palette)
{ return capture(v,b,pages,0,0,palette,false,true); }
uint16_t vga_hardware_capture_owner(cvga_state *v, const struct vga_hardware_bus *b, uint16_t pages, bool palette, bool dac)
{ return capture(v,b,pages,0,0,palette,false,dac); }
uint16_t vga_hardware_capture_shadow(cvga_state *v, const struct vga_hardware_bus *b, uint16_t pages,
                                    bool (*expired)(void *), void *ctx, bool palette)
{ return capture(v,b,pages,expired,ctx,palette,true,true); }
void vga_hardware_capture_registers(cvga_state *v, const struct vga_hardware_bus *b, bool palette, bool shadow, bool dac)
{
    read_registers(v,b,false,palette,shadow,dac);
    v->changes++; v->display_changes++;
}
void vga_hardware_read_pages(cvga_state *v, const struct vga_hardware_bus *b, uint16_t pages)
{
    if (!pages) return;
    cpu_planes(v,b);
    (void)read_pages(v,b,pages,0,0);
    v->changes++;
    cpu_planes_end(v,b); indexes(v,b);
}
void vga_hardware_read_dac(cvga_state *v, const struct vga_hardware_bus *b, unsigned first, unsigned count)
{
    if (first>255) return;
    if (count>256-first) count=256-first;
    if (!count) return;
    uint8_t mask=v->dac_bits==8 ? 255 : 63;
    hw_wr(b,0x3C7,(uint8_t)first);
    for (unsigned i=0;i<count;i++) for (unsigned k=0;k<3;k++) v->dac[first+i][k]=hw_rd(b,0x3C9)&mask;
    indexes(v,b); /* the DAC cursor (and every index) as the capture left them */
}
void vga_hardware_read_mode(struct vga_hardware_regs *r, const struct vga_hardware_bus *b)
{
    uint16_t c;
    r->misc=hw_rd(b,0x3CC); r->feature=hw_rd(b,0x3CA);
    c=r->misc&1 ? 0x3D4 : 0x3B4;
    for (unsigned i=0;i<5;i++) { hw_wr(b,0x3C4,i); r->seq[i]=hw_rd(b,0x3C5); }
    for (unsigned i=0;i<9;i++) { hw_wr(b,0x3CE,i); r->gc[i]=hw_rd(b,0x3CF); }
    for (unsigned i=0;i<25;i++) { hw_wr(b,c,i); r->crtc[i]=hw_rd(b,c+1); }
    for (unsigned i=0;i<16;i++) r->attr[i]=0;
    /* 10h-14h with the Palette Address Source set: the display stays on. */
    for (unsigned i=16;i<21;i++) { hw_rd(b,c+6); hw_wr(b,0x3C0,(uint8_t)(i|0x20)); r->attr[i]=hw_rd(b,0x3C1); }
    hw_rd(b,c+6); hw_wr(b,0x3C0,0x20); hw_rd(b,c+6);
    r->dac_mask=hw_rd(b,0x3C6);
}
static bool adopt_byte(uint8_t *model, uint8_t firmware, uint8_t written, uint8_t mask)
{
    uint8_t value=(uint8_t)(((*model&written)|(firmware&~written))&mask);
    if (value==*model) return false;
    *model=value;
    return true;
}
unsigned vga_written_adopt(cvga_state *v, const struct vga_written *w, const struct vga_hardware_regs *f,
                           const struct vga_hardware_bus *b)
{
    bool regs=false;
    regs|=adopt_byte(&v->misc,f->misc,w->misc,0xEF);
    regs|=adopt_byte(&v->feature,f->feature,w->feature,0x0B);
    regs|=adopt_byte(&v->dac_mask,f->dac_mask,w->dac_mask,0xFF);
    /* The display controls stay the model's: SR00's reset bits (the
     * sequencer runs) and SR01 bit 5, Screen Off (the entry shows the
     * guest's screen; vga_hardware_verify_decide refuses an adapter that
     * keeps either off, which an adopted value would hide). */
    for (unsigned i=1;i<5;i++) {
        uint8_t keep=i==1 ? 0x20 : 0;
        regs|=adopt_byte(&v->seq[i],f->seq[i],(uint8_t)(w->seq[i]|keep),vga_written_seq_mask(i));
    }
    for (unsigned i=0;i<9;i++) regs|=adopt_byte(&v->gc[i],f->gc[i],w->gc[i],vga_written_gc_mask(i));
    for (unsigned i=0;i<25;i++) regs|=adopt_byte(&v->crtc[i],f->crtc[i],w->crtc[i],0xFF);
    for (unsigned i=16;i<21;i++) regs|=adopt_byte(&v->attr[i],f->attr[i],w->attr[i],vga_written_attr_mask(i));
    /* AR00h-0Fh read back only with the Palette Address Source clear: the
     * display stays disabled until the load's attribute writes end. */
    bool palette=false,read=false;
    uint16_t status=f->misc&1 ? 0x3DA : 0x3BA;
    for (unsigned i=0;i<16;i++) if ((w->attr[i]&0x3F)!=0x3F) {
        hw_rd(b,status); hw_wr(b,0x3C0,(uint8_t)i);
        palette|=adopt_byte(&v->attr[i],hw_rd(b,0x3C1),w->attr[i],0x3F);
        read=true;
    }
    if (read) hw_rd(b,status); /* the flip-flop back in its index state */
    /* The DAC entries the guest did not store, read in runs (the load that
     * follows rewrites the whole DAC and the model's DAC cursor). */
    bool dac=false;
    for (unsigned i=0;i<256;) {
        if (w->dac[i>>5]&(1u<<(i&31))) { i++; continue; }
        unsigned first=i;
        while (i<256 && !(w->dac[i>>5]&(1u<<(i&31)))) i++;
        uint8_t mask=v->dac_bits==8 ? 255 : 63;
        hw_wr(b,0x3C7,(uint8_t)first);
        for (unsigned n=first;n<i;n++) {
            for (unsigned k=0;k<3;k++) {
                uint8_t c=hw_rd(b,0x3C9)&mask;
                if (c!=v->dac[n][k]) { v->dac[n][k]=c; dac=true; }
            }
            if (!(n&15)) kpreempt_point();
        }
    }
    return (regs ? 1u : 0u)|(palette ? 2u : 0u)|(dac ? 4u : 0u);
}
/* fx-gamesquit round 4: a screen snapshot of a full-screen owner. */
void vga_hardware_snapshot_registers(cvga_state *v, const struct vga_hardware_bus *b, bool shadow, bool dac8,
                                     bool palette)
{
    read_registers(v,b,dac8,palette,shadow,true);
}
uint32_t vga_hardware_snapshot_bytes(cvga_state *v, const struct vga_hardware_bus *b,
                                     const uint8_t used[4][CVGA_PLANE_SIZE/8])
{
    uint32_t bytes=0;
    cpu_planes(v,b);
    for (unsigned p=0;p<4;p++) {
        bool selected=false;
        for (unsigned i=0;i<CVGA_PLANE_SIZE/8;i++) {
            uint8_t bits=used[p][i];
            if (!bits) continue;
            if (!selected) { indexed(b,0x3CE,4,p); selected=true; }
            for (unsigned k=0;k<8;k++) if (bits&(1u<<k)) {
                v->plane[p][i*8+k]=b->read(b->arg,i*8+k);
                if (!(++bytes&255)) kpreempt_point();
            }
        }
    }
    /* What cpu_planes changed, and the indexes (capture's own epilogue).
     * The latches now hold the bytes of the last address read; no standard
     * readback of the guest's latches exists (see capture above). */
    cpu_planes_end(v,b); indexes(v,b);
    return bytes;
}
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
static void load(const cvga_state *v, const struct vga_hardware_bus *b, int blank, bool cells)
{
    registers(v,b,1); planar(v,b);
    bool dw=(v->crtc[0x14]&0x40)!=0;    /* registers() loaded the model's CRTC */
    for (unsigned p=0;p<4;p++) {
        indexed(b,0x3C4,2,1u<<p);
        for (unsigned a=0;a<CVGA_PLANE_SIZE;a+=4) {
            put_group(v,b,p,a,dw);
            if ((a&255)==252) kpreempt_point();
        }
    }
    if (cells && cells_odd_even(v,v->crtc[0x14],v->crtc[0x17])) {
        /* fx-fstext: after the sequential stores, which they override on
         * an adapter that keeps cells apart from plane offsets. */
        odd_even(v,b);
        for (unsigned p=0,n=0;p<2;p++) n=cells_store(v,b,p,0,CVGA_PLANE_SIZE,n);
        planar(v,b);
    }
    latch_load(v,b,dw);
    registers(v,b,blank); indexes(v,b);
}
void vga_hardware_load(const cvga_state *v, const struct vga_hardware_bus *b) { load(v,b,0,true); }
void vga_hardware_load_blanked(const cvga_state *v, const struct vga_hardware_bus *b) { load(v,b,1,false); }
void vga_hardware_unblank(const cvga_state *v, const struct vga_hardware_bus *b)
{ indexed(b,0x3C4,1,v->seq[1]); indexes(v,b); }

bool vga_hardware_update(const struct vga_hardware_regs *was, const cvga_state *v,
                         const uint8_t damage[4][CVGA_DIRTY_BYTES], const struct vga_hardware_bus *b)
{
    if (was->misc!=v->misc || was->seq[0]!=v->seq[0] || ((was->seq[1]^v->seq[1])&~0x20u)) return false;
    /* fx-fstext: a service that changes the CRTC's byte, word or doubleword
     * addressing (CR14 bit 6, CR17 bit 6; a mode set such as 13h to 0Eh
     * with the same clocks) changes where an adapter that compacts by
     * display address (QEMU, put_group and cells_store) keeps every byte;
     * stores made under the old CRTC would stay in the old layout. A VGA
     * BIOS mode set reprograms with the sequencer in reset and the screen
     * off: load everything under the new CRTC. */
    if (((was->crtc[0x14]^v->crtc[0x14])|(was->crtc[0x17]^v->crtc[0x17]))&0x40) return false;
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
        if (cells_odd_even(v,was->crtc[0x14],was->crtc[0x17])) {
            /* fx-fstext: the changed cells as the guest's odd/even stores
             * write them, as load() does; then the cells at the plane
             * offsets just stored sequentially, which a compacting adapter
             * shows as cells (on IBM VGA both rewrite stored bytes). */
            odd_even(v,b);
            for (unsigned p=0;p<2;p++)
                for (unsigned i=0;i<CVGA_DIRTY_BYTES;i++) for (unsigned bit=0;bit<8;bit++) {
                    if (!(damage[p][i]&(1u<<bit))) continue;
                    unsigned a=(i*8u+bit)*CVGA_DIRTY_GRANULE;
                    n=cells_store(v,b,p,a,a+CVGA_DIRTY_GRANULE,n);
                    for (unsigned cell=a;cell<a+CVGA_DIRTY_GRANULE;cell++) n=cells_store(v,b,p,cell_of(cell),cell_of(cell)+1,n);
                }
            cpu_planes(v,b);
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
bool vga_readback_gate;
unsigned vga_hardware_verify_decide(unsigned bad, const cvga_state *v, const struct vga_hardware_bus *b)
{
    if (!bad) return 0;
    if (vga_readback_gate) return bad;
    uint8_t misc=hw_rd(b,0x3CC),index=hw_rd(b,0x3C4);
    if (misc==0xFF && index==0xFF) return bad|VGA_HARDWARE_FLOATING;
    hw_wr(b,0x3C4,0); uint8_t reset=hw_rd(b,0x3C5);
    hw_wr(b,0x3C4,1); uint8_t clocking=hw_rd(b,0x3C5);
    hw_wr(b,0x3C4,v->seq_index);
    if (((reset^v->seq[0])&3) || ((clocking^v->seq[1])&0x20)) return bad|VGA_HARDWARE_DISPLAY_OFF;
    return 0;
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
