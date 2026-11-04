/* Task-local VGA permissions, Intel SDM I/O bitmap (0 permits, 1 denies).
 * The caller initializes the whole map and sentinel to FFh once.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VGA_IO_H
#define CIUKI_VGA_IO_H
#include <stdint.h>
#include <stdbool.h>
#include <ciuki/vga_ports.h>
static inline void arch_vga_bitmap(uint8_t *bitmap, bool enabled)
{
    /* Per-port bits: 3BCh-3BFh is a parallel port and stays denied. */
    for (unsigned port=CIUKI_VGA_MONO_FIRST;port<CIUKI_VGA_COLOR_END;port++) {
        /* fx-dosvga: only the standard read-only feature/misc aliases have
         * no hidden cursor or shared indexed extensions. AC/status, DAC,
         * scanout and all indexed pairs stay trapped even for the owner. */
        bool direct=port==0x3CA || port==0x3CC;
        if (direct && enabled) bitmap[port/8]&=(uint8_t)~(1u<<(port%8));
        else bitmap[port/8]|=(uint8_t)(1u<<(port%8));
    }
}
/* fx-war2ret: deny Input Status 1 (3BAh mono, 3DAh colour) again after
 * arch_vga_bitmap(..., true), so its reads exit to the monitor. */
static inline void arch_vga_status_bitmap(uint8_t *bitmap)
{
    bitmap[0x3BA/8]|=(uint8_t)(1u<<(0x3BA%8));
    bitmap[0x3DA/8]|=(uint8_t)(1u<<(0x3DA%8));
}
#endif
