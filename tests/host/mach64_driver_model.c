/* The Mach64 register model of mach64_ddx_model.h behind the kernel
 * driver's leases, for mach64_driver_test.c (a separate translation unit:
 * the model's service names would collide with driver.c's).
 * SPDX-License-Identifier: MIT */
#include "mach64_ddx_model.h"
#include "mach64_driver_model.h"

static struct chip chip;
static struct chip_display entry;

void fx_chip_init(uint16_t device, bool panel, unsigned bpp, uint8_t rev, unsigned mem_cntl, bool no_bar2)
{
    chip_init(&chip, device, panel, bpp);
    chip.no_bar2 = no_bar2;
    chip.mirror_ok = true; /* driver.c's registers.h view: block 0 at page + C00h */
    chip.regs[DW(CONFIG_CHIP_ID)] = (uint32_t)device | (uint32_t)rev << 24;
    chip.regs[DW(MEM_CNTL)] = mem_cntl;
    chip.tracing = true;
    chip.events = 0;
    chip_display(&chip, &entry);
}
void fx_chip_free(void) { chip_free_all(&chip); }
uint8_t fx_inb(uint16_t port) { return chip_services_template.port_in(&chip, port); }
void fx_outb(uint16_t port, uint8_t v) { chip_services_template.port_out(&chip, port, v); }
uint32_t fx_inl(uint16_t port) { return chip_services_template.port_in32(&chip, port); }
void fx_outl(uint16_t port, uint32_t v) { chip_services_template.port_out32(&chip, port, v); }
uint32_t fx_reg_read(uint32_t offset) { return chip_services_template.reg_read(&chip, offset, 32); }
void fx_reg_write(uint32_t offset, uint32_t v) { chip_services_template.reg_write(&chip, offset, 32, v); }
uint8_t *fx_vram(void) { return chip.vram; }
uint8_t *fx_vga(void) { return chip.vga; }
void fx_set_reg(unsigned which, uint32_t v)
{
    static const unsigned tags[] = {CONFIG_CHIP_ID, CRTC_OFF_PITCH, CRTC_GEN_CNTL, MEM_CNTL, SCRATCH_REG1, CONFIG_CNTL, BUS_CNTL};
    chip.regs[DW(tags[which])] = v;
    chip_display(&chip, &entry);
}
uint32_t fx_get_reg(unsigned which)
{
    static const unsigned tags[] = {CONFIG_CHIP_ID, CRTC_OFF_PITCH, CRTC_GEN_CNTL, MEM_CNTL, SCRATCH_REG1, CONFIG_CNTL, BUS_CNTL};
    return chip.regs[DW(tags[which])];
}
void fx_hang(bool hang) { chip.hang_engine = hang; }
bool fx_picture_kept(void)
{
    struct chip_display now;
    chip_display(&chip, &now);
    return !memcmp(&now, &entry, sizeof(now));
}
unsigned fx_scanout_events(void)
{ return chip.crtc_resets + chip.blanks + chip.pll_writes + chip.dac_data_writes + chip.panel_offs + chip.crtc_timing_writes; }
void fx_clear_events(void)
{ chip.crtc_resets = chip.blanks = chip.pll_writes = chip.dac_data_writes = chip.panel_offs = chip.crtc_timing_writes = 0; }
unsigned fx_writes(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < chip.events; i++) n += chip.trace[i].kind == T_PORT_W || chip.trace[i].kind == T_MMIO_W;
    return n;
}
unsigned fx_accesses(void) { return chip.events; }
bool fx_panel_stretched(void) { return (chip.lcd[LCD_HORZ_STRETCHING] & HORZ_STRETCH_EN) && (chip.lcd[LCD_VERT_STRETCHING] & VERT_STRETCH_EN); }
bool fx_bad(const char **what) { *what = chip.bad_what; return chip.bad_access || chip.out_of_bounds; }
void fx_report(const char *when)
{
    struct chip_display now;
    chip_display(&chip, &now);
    fprintf(stderr, "  %s: resets %u blanks %u pll %u dac %u panel_off %u crtc/dsp %u\n", when, chip.crtc_resets,
            chip.blanks, chip.pll_writes, chip.dac_data_writes, chip.panel_offs, chip.crtc_timing_writes);
    for (unsigned i = 0; i < 6; i++) if (now.crtc[i] != entry.crtc[i]) fprintf(stderr, "    crtc[%u] %08x / %08x\n", i, now.crtc[i], entry.crtc[i]);
    for (unsigned i = 0; i < 8; i++) if (now.lcd[i] != entry.lcd[i]) fprintf(stderr, "    lcd[%u] %08x / %08x\n", i, now.lcd[i], entry.lcd[i]);
    for (unsigned i = 0; i < 64; i++) if (now.pll[i] != entry.pll[i]) fprintf(stderr, "    pll[%u] %02x / %02x\n", i, now.pll[i], entry.pll[i]);
    if (memcmp(now.dac, entry.dac, sizeof(now.dac))) fprintf(stderr, "    palette differs\n");
    if (now.dsp[0] != entry.dsp[0] || now.dsp[1] != entry.dsp[1] || now.mem_cntl != entry.mem_cntl || now.dac_8bit != entry.dac_8bit) fprintf(stderr, "    dsp/mem/dac width\n");
}
