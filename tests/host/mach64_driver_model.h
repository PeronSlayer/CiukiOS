/* Bridge to the Mach64 register model (mach64_driver_model.c) for the
 * kernel driver fixture. SPDX-License-Identifier: MIT */
#ifndef MACH64_DRIVER_MODEL_H
#define MACH64_DRIVER_MODEL_H
#include <stdbool.h>
#include <stdint.h>
enum { FX_CONFIG_CHIP_ID, FX_CRTC_OFF_PITCH, FX_CRTC_GEN_CNTL, FX_MEM_CNTL, FX_SCRATCH_REG1, FX_CONFIG_CNTL, FX_BUS_CNTL };
/* An E500-like chip in the firmware's 1024x768 mode (chip_init); the entry
 * picture is the reference of fx_picture_kept. */
void fx_chip_init(uint16_t device, bool panel, unsigned bpp, uint8_t rev, unsigned mem_cntl, bool no_bar2);
void fx_chip_free(void);
uint8_t fx_inb(uint16_t);
void fx_outb(uint16_t, uint8_t);
uint32_t fx_inl(uint16_t);
void fx_outl(uint16_t, uint32_t);
uint32_t fx_reg_read(uint32_t page_offset);
void fx_reg_write(uint32_t page_offset, uint32_t);
uint8_t *fx_vram(void);
uint8_t *fx_vga(void);
void fx_set_reg(unsigned which, uint32_t); /* also retakes the entry picture */
uint32_t fx_get_reg(unsigned which);
void fx_hang(bool);
bool fx_picture_kept(void);
unsigned fx_scanout_events(void);
void fx_clear_events(void);
unsigned fx_writes(void);
unsigned fx_accesses(void);
bool fx_panel_stretched(void);
bool fx_bad(const char **what);
void fx_report(const char *when);
#endif
