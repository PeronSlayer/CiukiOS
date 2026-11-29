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
void vga_hardware_regs_save(struct vga_hardware_regs *, const cvga_state *);
/* fx-egavideo: the mode registers a firmware mode set left (Miscellaneous,
 * feature, SR00-SR04, GR00-GR08, CR00-CR18, AR10h-AR14h read with the
 * Palette Address Source set, DAC mask); the internal palette and the DAC
 * are not read (attr[0..15] are zero). The attribute flip-flop is left in
 * its index state with the source set. Diagnostics before a load. */
void vga_hardware_read_mode(struct vga_hardware_regs *, const struct vga_hardware_bus *);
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
