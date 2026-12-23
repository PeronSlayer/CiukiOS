/* Host composition boundary; no public ABI. SPDX-License-Identifier: MIT */
#ifndef OPENCHROME_DOS_BROKER_H
#define OPENCHROME_DOS_BROKER_H
#include <ciuki/registry.h>
#include <ciuki/fbdev.h>
#include <ciuki/accel.h>
void chrome_bios_init(unsigned bpp);
void chrome_bios_finish(void);
int chrome_bios_begin(bool owner_live, uint16_t mode);
int chrome_bios_end(void);
unsigned chrome_bios_calls(void);
unsigned chrome_bios_leases(void);
void chrome_bios_refuse_session_claim(void);
struct resource *chrome_bios_registry_entries(void);
unsigned chrome_bios_registry_count(void);
int chrome_bios_registry_claim(enum res_type, uint32_t, uint32_t, const char *, bool);
int chrome_bios_registry_claim_reserved(int, gen_t, const char *);
int chrome_bios_registry_activate(int, gen_t);
int chrome_bios_registry_quiesce_cancel(int, gen_t);
int chrome_bios_registry_quiesce(int, gen_t, registry_idle_proof_fn);
int chrome_bios_registry_release(int, gen_t);
int chrome_bios_registry_quarantine(int, gen_t);
bool chrome_bios_registry_valid(int, gen_t);
int chrome_bios_prepare(void);
int chrome_bios_begin_info(bool, uint16_t, uint8_t [256]);
int chrome_bios_end_info(uint16_t, uint8_t [256]);
int chrome_bios_switch(uint16_t, uint8_t [256]);
/* fx-chromerec Part 8 (review r5 finding 2). */
int chrome_bios_text(void);
bool chrome_bios_vga_free(void);
bool chrome_bios_video_quarantined(void);
void chrome_display_bind(const struct fb_device *, const struct accel_ops *);
int chrome_display_begin(void);
int chrome_display_begin_vbe(void);
int chrome_display_end(struct fb_device *);
int chrome_display_try_render(void);
int chrome_display_recover(void);
void chrome_display_repaint(void);
void chrome_display_cpu_present(void);
void chrome_display_finish(void);
/* fx-chromerec Part 7 (review r4 finding 4). */
unsigned chrome_display_watchdog(unsigned polls, int *error);
unsigned chrome_display_abandon_failures(void);
bool chrome_display_held(void);
int chrome_display_retry(struct fb_device *);
/* fx-chromerec Part 8 (review r5 findings 1-2). */
unsigned chrome_display_text_calls(void);
unsigned chrome_display_contract_records(void);
bool chrome_display_session_parked(void);
const struct fb_device *chrome_display_front(void);
bool chrome_display_suspended(void);
bool chrome_display_console(void);
/* fx-chromerec Part 10 (review r7 findings 1-2, 4). */
int chrome_display_begin_held(void);
unsigned chrome_display_frame_notices(void);
const char *chrome_display_frame_notice(void);
unsigned chrome_display_text_refusals(void);
bool chrome_display_partial(void);
#endif
