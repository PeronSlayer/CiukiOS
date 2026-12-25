/* Standard VGA state transport. The caller owns/quiesces the adapter.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VGA_HARDWARE_H
#define CIUKI_VGA_HARDWARE_H
#include <stdbool.h>
#include "virtual_vga.h"
struct vga_hardware_bus {
    void *arg;
    uint8_t (*in)(void *, uint16_t);
    void (*out)(void *, uint16_t, uint8_t);
    uint8_t (*read)(void *, unsigned);
    void (*write)(void *, unsigned, uint8_t);
    /* Adapter capability: 3C3h returns the Video Subsystem Enable bit.
     * False for generic/unqualified adapters (including QEMU std VGA).
     * Capture then preserves the caller's initialized model enable state. */
    bool readable_enable;
};
void vga_hardware_capture(cvga_state *, const struct vga_hardware_bus *);
/* fx-22: registers plus the selected 4 KiB plane pages (bit n = offsets
 * n*4096.., all planes); `expired` is polled between pages. Returns the
 * pages captured. */
#define VGA_HARDWARE_ALL_PAGES 0xFFFFu
uint16_t vga_hardware_capture_pages(cvga_state *, const struct vga_hardware_bus *, uint16_t pages,
                                    bool (*expired)(void *), void *);
/* fx-egablank: capture_pages before a full-screen BIOS service while the
 * guest's display stays up. The internal palette (attribute 00h-0Fh) reads
 * back only with the display disabled (IBM VGA: Palette Address Source
 * clear), so it is read only with `palette`; otherwise the model keeps its
 * own values for those sixteen registers. */
uint16_t vga_hardware_capture_service(cvga_state *, const struct vga_hardware_bus *, uint16_t pages, bool palette);
/* fx-t30-dosvga: capture_service for a direct VGA owner (nothing shadowed:
 * indexes, attribute address/flip-flop and DAC cursor from the adapter),
 * reading the 256 DAC entries only when `dac` (the service returns them). */
uint16_t vga_hardware_capture_owner(cvga_state *, const struct vga_hardware_bus *, uint16_t pages, bool palette, bool dac);
/* fx-egavideo: the registers alone (read_registers: no plane page, no
 * latch-loading read, the guest's latches stay in the adapter), for a
 * full-screen BIOS service that touches no video memory. shadow and dac as
 * capture_shadow/capture_owner. */
void vga_hardware_capture_registers(cvga_state *, const struct vga_hardware_bus *, bool palette, bool shadow, bool dac);
/* fx-egavideo: the selected plane pages alone (as capture_pages reads them,
 * without the registers or the latch-loading read), under the model's
 * registers, which are restored afterwards with the indexes. */
void vga_hardware_read_pages(cvga_state *, const struct vga_hardware_bus *, uint16_t pages);
/* fx-egavideo: DAC entries first..first+count-1 from the adapter into the
 * model (six or eight bits as the model's dac_bits), then the indexes and
 * the DAC cursor as the model holds them. */
void vga_hardware_read_dac(cvga_state *, const struct vga_hardware_bus *, unsigned first, unsigned count);
/* The DOS owner traps AC/status and DAC transactions: its model holds the
 * exact unreadable flip-flop and component cursor. Never infer them from
 * destructive hardware reads. Native providers use the unshadowed API. */
uint16_t vga_hardware_capture_shadow(cvga_state *, const struct vga_hardware_bus *, uint16_t pages,
                                    bool (*expired)(void *), void *, bool palette);
/* fx-gamesquit round 4: a screen snapshot of a full-screen VGA owner that
 * keeps running on the adapter afterwards (the caller has parked it, as a
 * VGA state save does; Windows 98's VDD reads the state back the same way,
 * Microsoft Q75008). snapshot_registers: capture_owner's register read
 * (shadow: the filtered owner's exact model cursors, no DAC read), the
 * internal palette only with `palette` (it reads back only while the
 * display is disabled), and the indexes left as found. snapshot_bytes: only
 * the plane bytes marked in `used` (cvga_scanout_bytes), through capture's
 * CPU-plane window, which it then restores with the indexes; returns the
 * bytes read. Unmarked plane bytes keep the caller's model values. */
void vga_hardware_snapshot_registers(cvga_state *, const struct vga_hardware_bus *, bool shadow, bool dac8,
                                     bool palette);
uint32_t vga_hardware_snapshot_bytes(cvga_state *, const struct vga_hardware_bus *,
                                     const uint8_t used[4][CVGA_PLANE_SIZE/8]);
/* fx-fstext: the model into an adapter that may keep text cells in its own
 * layout (QEMU's std VGA): with the CRTC in word mode, planes 0/1 are also
 * stored through the guest's odd/even window after the sequential transfer,
 * and capture_pages/capture_service read them back the same way. On IBM VGA
 * that pass touches the bytes the sequential one did. */
void vga_hardware_load(const cvga_state *, const struct vga_hardware_bus *);
/* Native providers bracket the planar transfer with their chipset aperture
 * controls and keep scanout blank until panel/streams have been restored.
 * Their save and restore of one adapter stay physical (no odd/even pass). */
void vga_hardware_read_registers(cvga_state *, const struct vga_hardware_bus *, bool dac8);
void vga_hardware_capture_planes(cvga_state *, const struct vga_hardware_bus *);
void vga_hardware_load_blanked(const cvga_state *, const struct vga_hardware_bus *);
void vga_hardware_unblank(const cvga_state *, const struct vga_hardware_bus *);
/* Bit 0: misc/enable, 1: sequencer, 2: GC, 3: CRTC, 4: attribute. */
unsigned vga_hardware_verify(const cvga_state *, const struct vga_hardware_bus *);
/* fx-trust-hw, owner decision 2026-11-10 (AGENTS.md "Driver method"): a
 * register that reads back differently from the model is diagnostics unless
 * vga_readback_gate is set (host tests): Windows 98's VDD and Linux vgacon
 * program the VGA without verifying reads, and SVGA chips define reserved
 * and extension bits their own way. Two outcomes are real faults and always
 * decide: a floating bus (3CCh and the sequencer index both read FFh:
 * nothing decodes the VGA ports, bit 7) and a display the adapter keeps off
 * (SR00 synchronous/asynchronous reset or SR01 Screen Off reading back
 * differently from the model: the screen would stay black, bit 6). Returns
 * the bits that refuse the transfer. */
#define VGA_HARDWARE_FLOATING 0x80u
#define VGA_HARDWARE_DISPLAY_OFF 0x40u
extern bool vga_readback_gate;
unsigned vga_hardware_verify_decide(unsigned bad, const cvga_state *, const struct vga_hardware_bus *);
/* fx-egablank: the adapter registers one full-screen BIOS transfer began
 * from (the capture's model), compared with the model when it ends. */
struct vga_hardware_regs {
    uint8_t misc, feature, seq[5], gc[9], crtc[25], attr[21];
    uint8_t dac_mask, dac[256][3], latch[4];
};
/* Inline (fx-egavideo round 2): the DOS VM's window paths use it without
 * the transport (host guest-CPU runner tests/host/dosvm_guest.c). */
static inline void vga_hardware_regs_save(struct vga_hardware_regs *r, const cvga_state *v)
{
    r->misc=v->misc; r->feature=v->feature; r->dac_mask=v->dac_mask;
    for (unsigned i=0;i<5;i++) r->seq[i]=v->seq[i];
    for (unsigned i=0;i<9;i++) r->gc[i]=v->gc[i];
    for (unsigned i=0;i<25;i++) r->crtc[i]=v->crtc[i];
    for (unsigned i=0;i<21;i++) r->attr[i]=v->attr[i];
    for (unsigned i=0;i<256;i++) for (unsigned k=0;k<3;k++) r->dac[i][k]=v->dac[i][k];
    for (unsigned p=0;p<4;p++) r->latch[p]=v->latch[p];
}
/* fx-egavideo: the mode registers a firmware mode set left (Miscellaneous,
 * feature, SR00-SR04, GR00-GR08, CR00-CR18, AR10h-AR14h read with the
 * Palette Address Source set, DAC mask); the internal palette and the DAC
 * are not read (attr[0..15] are zero). The attribute flip-flop is left in
 * its index state with the source set. Diagnostics before a load. */
void vga_hardware_read_mode(struct vga_hardware_regs *, const struct vga_hardware_bus *);
/* fx-egavideo round 2 (lead decision 2026-11-29, driver rule 1): the
 * standard register bits a guest programmed since its last BIOS mode set,
 * so a full-screen entry keeps what the real BIOS's mode set left in every
 * other bit, as Windows 98 runs such a game on the hardware the BIOS set
 * up. One mask byte per register (bit n: that register bit), one bit per
 * DAC entry. vga_written_port is called BEFORE cvga_write_port with the
 * same port and byte and marks the bits that write stores (a CRTC write
 * under the CR11 protect bit stores CR07 bit 4 only; an internal palette
 * write with the Palette Address Source set stores nothing; a DAC entry
 * when its third component commits). vga_written_changes marks the bits
 * that differ between `before` and the model: a synthetic BIOS service
 * (which writes the model directly) or a capture of an adapter the guest
 * programmed directly. */
struct vga_written {
    uint8_t misc, feature, dac_mask, seq[5], gc[9], crtc[25], attr[21];
    uint32_t dac[8];
};
/* The bits each standard register stores (the model's masks: virtual_vga.c
 * seq_mask/gc_mask and cvga_write_port's attribute, Miscellaneous Output and
 * feature masks). Inline, as vga_hardware_regs_save. */
static inline uint8_t vga_written_seq_mask(unsigned i) { return i<4 ? (uint8_t)(0x3f0f3d03UL>>(i*8)) : 0x0e; }
static inline uint8_t vga_written_gc_mask(unsigned i)
{ return i<4 ? (uint8_t)(0x1f0f0f0fUL>>(i*8)) : i<8 ? (uint8_t)(0x0f0f7b03UL>>((i-4)*8)) : 0xff; }
static inline uint8_t vga_written_attr_mask(unsigned i)
{ return i<16 || i==18 ? 0x3F : i==16 ? 0xEF : i==17 ? 0xFF : 0x0F; }
static inline void vga_written_port(struct vga_written *w, const cvga_state *v, uint16_t port, uint8_t value)
{
    (void)value;
    if (((port&0xFFF0)==0x3B0 && (v->misc&1)) || ((port&0xFFF0)==0x3D0 && !(v->misc&1))) return;
    switch (port) {
    case 0x3C0:
        if (v->attr_data_phase) {
            unsigned i=v->attr_index&31;
            if (i<21 && (i>=16 || !(v->attr_index&32))) w->attr[i]|=vga_written_attr_mask(i);
        }
        break;
    case 0x3C2: w->misc|=0xEF; break;
    case 0x3C5: if (v->seq_index<5) w->seq[v->seq_index]|=vga_written_seq_mask(v->seq_index); break;
    case 0x3C6: w->dac_mask=0xFF; break;
    case 0x3C9: if (v->dac_component==2) w->dac[v->dac_index>>5]|=1u<<(v->dac_index&31); break;
    case 0x3CF: if (v->gc_index<9) w->gc[v->gc_index]|=vga_written_gc_mask(v->gc_index); break;
    case 0x3B5: case 0x3D5:
        if (v->crtc_index<25) {
            /* IBM VGA CR11 bit 7 protects CR00-CR07 except CR07 bit 4. */
            if ((v->crtc[0x11]&0x80) && v->crtc_index<8) { if (v->crtc_index==7) w->crtc[7]|=0x10; }
            else w->crtc[v->crtc_index]=0xFF;
        }
        break;
    case 0x3BA: case 0x3DA: w->feature|=0x0B; break;
    default: break;
    }
}
static inline void vga_written_changes(struct vga_written *w, const struct vga_hardware_regs *r, const cvga_state *v)
{
    w->misc|=r->misc^v->misc; w->feature|=r->feature^v->feature; w->dac_mask|=r->dac_mask^v->dac_mask;
    for (unsigned i=0;i<5;i++) w->seq[i]|=r->seq[i]^v->seq[i];
    for (unsigned i=0;i<9;i++) w->gc[i]|=r->gc[i]^v->gc[i];
    for (unsigned i=0;i<25;i++) w->crtc[i]|=r->crtc[i]^v->crtc[i];
    for (unsigned i=0;i<21;i++) w->attr[i]|=r->attr[i]^v->attr[i];
    for (unsigned i=0;i<256;i++)
        if (r->dac[i][0]!=v->dac[i][0] || r->dac[i][1]!=v->dac[i][1] || r->dac[i][2]!=v->dac[i][2])
            w->dac[i>>5]|=1u<<(i&31);
}
/* After the firmware's mode set (`firmware`: vga_hardware_read_mode of the
 * adapter): every register bit the guest did not program takes the
 * firmware's value in the model (within the bits the model stores; SR00
 * and SR01 bit 5, the display controls, always stay the model's), the
 * internal palette registers 00h-0Fh and the DAC entries the guest did not
 * program are read from the adapter (the palette with the display disabled,
 * which the full load that follows ends). The load then writes the
 * firmware's values back unchanged and the guest's own over them. Returns
 * bit 0 when a CRTC/sequencer/GC/attribute/misc/feature/DAC-mask value the
 * model held changed, bit 1 an internal palette register, bit 2 a DAC
 * entry. */
unsigned vga_written_adopt(cvga_state *, const struct vga_written *, const struct vga_hardware_regs *firmware,
                           const struct vga_hardware_bus *);
/* What a synthetic VGA BIOS service changed since `was`, written as the
 * service writes it on a real VGA: only changed registers, each attribute
 * register behind its own Palette Address Source gap, and only the plane
 * granules set in `damage` (CVGA_DIRTY_GRANULE bytes per bit) with scanout
 * left as programmed. No synchronous reset, screen-off or full reload, so
 * a page flip (AH=05h: CRTC 0Ch/0Dh) or palette load (AH=10h) keeps the
 * display. Returns false, writing nothing, when Miscellaneous Output or
 * the sequencer reset/clocking registers changed (IBM VGA: those changes
 * need a synchronous reset), or the CRTC's byte/word/doubleword addressing
 * (fx-fstext); the caller then loads everything. In word mode the changed
 * cells of planes 0/1 are also stored through odd/even addressing, as
 * vga_hardware_load does. */
bool vga_hardware_update(const struct vga_hardware_regs *was, const cvga_state *,
                         const uint8_t damage[4][CVGA_DIRTY_BYTES], const struct vga_hardware_bus *);
/* Internal palette registers `which` (bit n: 0nh) from the adapter whose
 * registers are `was`, for a full load that follows; the display is
 * disabled while they are read and stays so until that load. */
void vga_hardware_read_palette(cvga_state *, const struct vga_hardware_regs *was, uint16_t which,
                               const struct vga_hardware_bus *);
/* fx-egablank: the Attribute Address register (3C0h: index and Palette
 * Address Source), read after the Input Status 1 read (`status`, 3BAh or
 * 3DAh) that selects the flip-flop's index state. IBM VGA returns it from
 * 3C0h in either state; QEMU's std VGA returns 00h while the flip-flop
 * selects data (hw/display/vga.c vga_ioport_read, VGA_ATT_W), which a
 * restore wrote back as source clear: a display disabled until the guest
 * wrote an index again. *data: the first read differed, so the flip-flop
 * was in its data state (visible only where the adapter hides the address
 * there). The flip-flop is left in its index state. */
static inline uint8_t vga_attr_address(const struct vga_hardware_bus *b, uint16_t status, bool *data)
{
    uint8_t seen=b->in(b->arg,0x3C0);
    (void)b->in(b->arg,status);
    uint8_t index=b->in(b->arg,0x3C0);
    *data=seen!=index;
    return index;
}
#endif
