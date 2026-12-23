/* SPDX-License-Identifier: GPL-2.0-only
 * arch/x86/include/asm/vga.h (Linux 6.1.100) for include/video/vga.h: the
 * legacy VGA memory window as plain accesses. The chrome9 module uses only
 * the port accessors of video/vga.h (vga_io_*), which reach the display
 * owner's port lease through the overlay's inb/outb. */
#ifndef CIUKI_CHROME9_ASM_VGA_H
#define CIUKI_CHROME9_ASM_VGA_H
#include <ciuki_chrome9_overlay.h>
#define VGA_MAP_MEM(x, s) ((unsigned long)phys_to_virt(x))
#define vga_readb(x) (*(x))
#define vga_writeb(x, y) (*(y) = (x))
#endif
