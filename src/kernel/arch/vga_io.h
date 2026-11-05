/* Task-local VGA permissions, Intel SDM I/O bitmap (0 permits, 1 denies).
 * The caller initializes the whole map and sentinel to FFh once.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VGA_IO_H
#define CIUKI_VGA_IO_H
#include <stdint.h>
#include <stdbool.h>
#include <ciuki/vga_ports.h>
/* fx-claude-dosperf: the ports the VGA full-screen owner accesses directly.
 * T23 img23 (04876b555): each trapped sequencer cycle cost 9-14 us; DOOM
 * (OUT DX,AL to 3C5h per column, the index left at SR02) spent 2.4 s of
 * every 5 s in 3C5h exits, up to 43 % of the wall clock. Windows 3.x/9x's
 * VDD does "not trap the I/O ports when the VM that owns the display is
 * running" and re-traps when it "loses control" (Microsoft Q75008). The
 * sequencer and graphics controller DATA ports (3C5h/3CFh) are direct
 * while the monitor's shadow index selects a standard register (SR00h-
 * SR04h, GR00h-GR08h); the INDEX ports (3C4h/3CEh) stay trapped, so the
 * S3 extension indexes (SR08h unlock, SR09h-SR1Fh clocks and panel
 * controls, RE046-B pp. 5-6, which the native provider's restore list
 * does not cover completely) never reach the adapter, exactly as before:
 * arch_vga_extension_bitmap re-traps the data port whenever the shadow
 * index is an extension (dosvm_fullscreen_switch, dosvm_fullscreen_port).
 * An OUT DX,AX to 3C4h still traps (both bytes' bits are tested, Intel
 * SDM Vol. 1, 19.5.2): standard word writes use the monitor's trap-entry
 * path (fx-img25-a); extension indexes keep the filtered lean exit.
 * The AC (hidden flip-flop), DAC (RGB latch), status, misc/enable and CRTC
 * (scanout timing, S3 CR38h/CR39h unlocks) keep their trapped shadow. */
static inline bool arch_vga_direct_port(unsigned port)
{
    return port==0x3C5 || port==0x3CA || port==0x3CC || port==0x3CF;
}
static inline void arch_vga_bitmap(uint8_t *bitmap, bool enabled)
{
    /* Per-port bits: 3BCh-3BFh is a parallel port and stays denied. */
    for (unsigned port=CIUKI_VGA_MONO_FIRST;port<CIUKI_VGA_COLOR_END;port++) {
        bool direct=arch_vga_direct_port(port);
        if (direct && enabled) bitmap[port/8]&=(uint8_t)~(1u<<(port%8));
        else bitmap[port/8]|=(uint8_t)(1u<<(port%8));
    }
}
/* After arch_vga_bitmap(..., true): deny a data port again while its
 * shadow index selects an S3 extension register (the trapped index write
 * never reaches the adapter, and neither may the data that follows it). */
static inline void arch_vga_extension_bitmap(uint8_t *bitmap, bool seq_extension, bool gc_extension)
{
    if (seq_extension) bitmap[0x3C5/8]|=(uint8_t)(1u<<(0x3C5%8));
    if (gc_extension) bitmap[0x3CF/8]|=(uint8_t)(1u<<(0x3CF%8));
}
/* fx-war2ret: deny Input Status 1 (3BAh mono, 3DAh colour) again after
 * arch_vga_bitmap(..., true), so its reads exit to the monitor. */
static inline void arch_vga_status_bitmap(uint8_t *bitmap)
{
    bitmap[0x3BA/8]|=(uint8_t)(1u<<(0x3BA%8));
    bitmap[0x3DA/8]|=(uint8_t)(1u<<(0x3DA%8));
}
#endif
