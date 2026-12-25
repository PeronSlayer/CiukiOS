/* f1-23: real display service and framebuffer transaction, fake firmware,
 * registry/MMIO hardware boundaries. ASan/UBSan; no QEMU.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <stdarg.h>
#include <ciuki/kernel.h>
#include <ciuki/display.h>
#include <ciuki/registry.h>
#include <ciuki/biosvm.h>
#include <ciuki/panel.h> /* fx-panelbios round 2: the boot sync fixture fills ciuki_panel_fix */
#pragma weak biosvm_video_prepare
#pragma weak biosvm_video_switch
#include <ciuki/supervisor.h>
#include <ciuki/bootlog.h>
#include <ciuki/cpu.h>
#include "../../src/kernel/drivers/video/s3savage/platform.h"
#include <ciuki/display_driver.h>
#include <ciuki/dos_video_modes.h>
#undef irq_save
#undef irq_restore
#define irq_save() 0x200u
#define irq_restore(flags) ((void)(flags))

struct ciuki_boot_info g_boot;
struct task *g_current;
volatile uint64_t g_ticks;
static struct process desktop = {.pid = 2}, other = {.pid = 3};
static struct process *current = &desktop;
static struct task timer;
static struct resource resources[16];
static unsigned resource_count, generation, frames, switches, copies;
static bool prepare_failure, suspended, fs_begin_failure, fs_end_failure;
static int prepare_error;
static bool accel_ports_owned;
static unsigned accel_stops;
static int accel_stop_error;
static bool accel_safe=true,reset_repairs;
static int hardware_reset_error,broker_reset_error;
static unsigned hardware_reset_calls;
static char revoke_record[256], recover_record_line[256];
static const char *entry_steps[32];
static int entry_results[32];
static unsigned entry_step_count,failed_revoke_commits;
static bool is_supersavage,log_active=true;
static int log_sync_error;
static unsigned log_syncs;
static unsigned log_requests,log_errors;
static unsigned blackbox_syncs;
static int blackbox_error;
int blackbox_checkpoint(void) { blackbox_syncs++; return blackbox_error; }
static bool native_supported;
static int native_begin_error,native_end_error;
static bool ddx_fixture;
static unsigned ddx_timings,ddx_vbe_calls;
static unsigned native_prepares,native_begins,native_ends,native_completes,native_publishes,native_mode_sets;
static int native_publish_error;
static bool native_recovered;
static char native_results[256],return_timing[256],frame_timing[256],mode_paths[256],transition_costs[256];
static char mode_failure_record[256];
/* fx-hlcursor: the lease's [display] lease-cursor-hw record (display_present.c revoke). */
static char lease_cursor_hw_record[256];
static char lease_cursor_kept_record[256];   /* fx-hlmenu4 round 4: [display] lease-cursor-kept */
static char present_cadence_record[256]; /* fx-scperf round 2 */
static char present_palette_record[256]; /* fx-wormsflick */
static char present_palette_sync_record[256], revoke_loader_record[256]; /* fx-wormsflick round 2 */
void bootlog_snapshot(struct bootlog_stats *s) { memset(s,0,sizeof(*s));s->active=log_active; }
int bootlog_sync(bool (*cancel)(void *),void (*pause)(void *),void *arg)
{
    assert(cancel && pause && !cancel(arg)); log_syncs++;
    if (!log_sync_error && entry_step_count &&
        !strcmp(entry_steps[entry_step_count-1],"desktop-revoke") && entry_results[entry_step_count-1]<0)
        failed_revoke_commits++;
    return log_sync_error;
}
int bootlog_try_sync(void) { log_requests++; return log_sync_error; }
extern bool display_present_active(void) __attribute__((weak));
extern void display_present_poll(void) __attribute__((weak));
extern int display_present_revoke_kernel(void) __attribute__((weak));
extern void dosvm_fullscreen_poll(void) __attribute__((weak));
static bool delegated_test, delegated_dos_request;
static unsigned delegated_revokes;
#ifndef DISPLAY_PRESENT_MODE_TEST
bool display_present_active(void){return delegated_test;}
void display_present_poll(void){}
static int revoke_kernel_error; /* fx-chromerec Part 8 (review r5 finding 3) */
int display_present_revoke_kernel(void){
    if(revoke_kernel_error)return revoke_kernel_error;
    if(!delegated_test)return 0;
    delegated_test=false;delegated_revokes++;display_present_returned();return 1;
}
#endif
void dosvm_fullscreen_poll(void){
    if(delegated_dos_request){delegated_dos_request=false;assert(!display_fullscreen_begin(0x13));}
}
static bool owner = true, busy, fail_firmware, fail_restore, bad_info, fail_window, check_boot;
static bool fail_framebuffer_claim,fail_desktop_only,fail_safe_only;
static uint16_t fail_selected_mode;
static uint8_t *aperture, *window, *bank_aperture;
static uint8_t *firmware_window;
static uint32_t window_size;
static uint16_t called[64];
/* Resident readback also records each bounded mapping/revocation. Keep a
 * complete scenario trace, including several full-height gamma readbacks. */
static unsigned sequence[8192], sequence_count;
static unsigned char user[8192];
static void event(unsigned n) { assert(sequence_count < ARRAY_SIZE(sequence)); sequence[sequence_count++] = n; }
bool savage_display_supported(const struct fb_device *f,uint16_t mode)
{ (void)f;return is_supersavage && native_supported && (!ddx_fixture || (mode>=0x100 && native_begins==native_ends)) && (mode==3 || mode==0x13 || dos_video_native_legacy(mode)); }
int savage_display_write(uint32_t offset,const void *p,uint32_t bytes)
{ (void)offset;(void)p;(void)bytes;return 0; }
int savage_display_prepare(const struct fb_device *f,uint16_t mode)
{
    assert(f->present && (mode==3 || mode==0x13 || dos_video_mode(mode))); native_prepares++;
    /* The DDX provider (platform.c) prepares only through its supported()
     * check: standard VGA modes belong to the video BIOS. */
    if (ddx_fixture && !savage_display_supported(f,mode)) return -EOPNOTSUPP;
    return native_supported ? 0 : -EOPNOTSUPP;
}
int savage_display_begin(uint16_t mode)
{ (void)mode; assert(suspended && !fbdev_get()->present && !accel_ports_owned); native_begins++; event(11); return native_begin_error; }
int savage_display_end(void)
{ assert(suspended && !fbdev_get()->present); native_ends++; event(12); return native_end_error; }
void savage_display_complete(bool recovered)
{ native_completes++;native_recovered=recovered; }
static int native_publish(struct fb_device *out)
{
    assert(suspended && !fbdev_get()->present); native_publishes++;
    if (native_publish_error) return native_publish_error;
    *out=(struct fb_device){.mode_id=0x111,.phys=0xE0000000,.size=640*480*2,
        .width=640,.height=480,.pitch=1280,.bpp=16,
        .red_size=5,.red_pos=11,.green_size=6,.green_pos=5,.blue_size=5};
    return 0;
}
static int native_set_mode(uint16_t mode)
{ assert(suspended && !fbdev_get()->present && (mode==3 || mode==0x13 || dos_video_mode(mode))); native_mode_sets++; return 0; }
static int ddx_timing(uint16_t mode,const uint8_t crtc[59])
{assert(crtc);ddx_timings++;return native_set_mode(mode);}
static int ddx_vbe(struct biosvm_regs *r,void *data,unsigned bytes)
{(void)data;(void)bytes;ddx_vbe_calls++;r->eax=0x004f;return 0;}
/* fx-modeset round 2: the provider's return window (display_mode_provider
 * return_open): opened just before the framebuffer stop of a native
 * return, closed after its end or when the transaction failed before it. */
static unsigned return_opens,return_closes,return_open_stops,return_open_ends;
static bool return_is_open;
static void fixture_return_open(bool open); /* after display.c (its state) */
static const struct display_mode_provider ddx_modes={
    savage_display_supported,savage_display_prepare,savage_display_begin,
    savage_display_write,savage_display_end,savage_display_complete,NULL,native_publish,8,native_set_mode,true,ddx_timing,ddx_vbe,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL}; /* fx-d3dsav round 2: no lease_gamma; fx-wormsflick: no lease_vblank; fx-modeset round 2: no return_open; fx-modeseam round 2: no switch_supported */
static const struct display_mode_provider fixture_modes = {
    savage_display_supported,savage_display_prepare,savage_display_begin,
    savage_display_write,savage_display_end,savage_display_complete,NULL,native_publish,8,native_set_mode,false,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,fixture_return_open,NULL,NULL,NULL,NULL
};
/* fx-ddraw8b: a provider with the 8-bpp lease hooks (Savage platform.c). */
static bool indexed_fixture;
static unsigned lease_prepares,lease_palettes,lease_palette_first,lease_palette_count;
static int lease_prepare_error,lease_palette_error;
static uint16_t indexed_begun;
static bool indexed_supported(const struct fb_device *f,uint16_t mode)
{ (void)f;return is_supersavage && native_supported && mode>=0x100; }
static int indexed_prepare(const struct fb_device *f,uint16_t mode)
{ assert(f->present && mode==0x105 && !native_prepares);lease_prepares++;return lease_prepare_error; }
static int indexed_begin(uint16_t mode)
{ indexed_begun=mode;return savage_display_begin(mode); }
static int indexed_publish(struct fb_device *out)
{
    if (indexed_begun!=0x105) return native_publish(out);
    assert(suspended && !fbdev_get()->present); native_publishes++;
    *out=(struct fb_device){.mode_id=0x105,.phys=0xE0000000,.size=640*480,.width=640,.height=480,.pitch=640,.bpp=8,
        .red_size=3,.red_pos=5,.green_size=3,.green_pos=2,.blue_size=2};
    return 0;
}
static int indexed_palette(unsigned first,unsigned count,const uint8_t *bgr0)
{ assert(bgr0 && suspended && fbdev_get()->present);lease_palettes++;lease_palette_first=first;lease_palette_count=count;return lease_palette_error; }
/* fx-gamesquit round 3: the lease's DAC precision (Savage: SR1B at begin). */
static unsigned indexed_dac_now=6;
static unsigned indexed_dac_bits(void) { return indexed_dac_now; }
/* fx-wormsflick: the lease CRTC's retrace wait (Savage platform.c lease_vblank). */
static unsigned lease_vblanks;
static int lease_vblank_error;
static int indexed_vblank(void)
{ assert(suspended && fbdev_get()->present);lease_vblanks++;return lease_vblank_error; }
static const struct display_mode_provider indexed_modes={
    indexed_supported,savage_display_prepare,indexed_begin,savage_display_write,savage_display_end,savage_display_complete,
    NULL,indexed_publish,8,native_set_mode,false,NULL,NULL,indexed_prepare,indexed_palette,indexed_dac_bits,NULL,indexed_vblank,NULL,NULL,NULL,NULL,NULL,NULL,NULL};
/* fx-m64true: a display driver with its own desktop modes (the Mach64
 * DDX's 32 bpp desktops on a BIOS without them). Its mode is in force
 * between a successful desktop_set and desktop_leave; the video BIOS never
 * runs meanwhile (the fx-q3vbe rule). */
static struct display_native_desktop desk_list[3];
static unsigned desk_count,desk_sets,desk_leaves,desk_releases;
static uint16_t desk_preferred,desk_in_force,desk_struck;
static int desk_set_error,desk_leave_error;
static uint16_t desk_fail_id;   /* when set, only this ID fails with desk_set_error */
static bool desk_supported(const struct fb_device *f,uint16_t mode) { (void)f;(void)mode;return false; }
static unsigned desk_modes(struct display_native_desktop *out,unsigned cap,uint16_t *preferred)
{
    unsigned n=0;
    for (unsigned i=0;i<desk_count && n<cap;i++) if (desk_list[i].id!=desk_struck) out[n++]=desk_list[i];
    *preferred=desk_preferred; return n;
}
static int desk_set(uint16_t id,struct fb_device *out)
{
    assert(!fbdev_get()->present && !fbdev_get()->mapped && !accel_ports_owned);
    desk_sets++;
    /* A failed set leaves the firmware mode in force, also from another
     * native mode (driver.c provider_desktop_set: LeaveVT first). */
    if (desk_set_error && (!desk_fail_id || desk_fail_id==id)) { int e=desk_set_error; if (e==-EIO) desk_struck=id; desk_in_force=0; return e; }
    for (unsigned i=0;i<desk_count;i++) if (desk_list[i].id==id) {
        const struct display_native_desktop *d=&desk_list[i];
        *out=(struct fb_device){.phys=0xE0000000,.width=d->width,.height=d->height,.pitch=d->pitch,.bpp=(uint8_t)d->bpp,
            .size=(uint32_t)d->pitch*d->height,.red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8,
            .rsvd_size=8,.rsvd_pos=24};
        desk_in_force=id; return 0;
    }
    return -EINVAL;
}
static int desk_leave(void)
{
    assert(desk_in_force && !fbdev_get()->present);
    desk_leaves++;
    if (desk_leave_error) return desk_leave_error;
    desk_in_force=0; return 0;
}
static int desk_prepare(const struct fb_device *f,uint16_t mode) { (void)f;(void)mode;return -EOPNOTSUPP; }
static const struct display_mode_provider desk_provider={.supported=desk_supported,.prepare=desk_prepare,
    .desktop_modes=desk_modes,.desktop_set=desk_set,.desktop_leave=desk_leave};
void vmm_release_mmio(void *w,uint32_t cap) { assert(w && cap); desk_releases++; }
static const struct display_mode_provider *provider_override;
const struct display_mode_provider *display_driver_modes(const struct fb_device *fb)
{ (void)fb; return provider_override ? provider_override : is_supersavage ? indexed_fixture ? &indexed_modes : ddx_fixture?&ddx_modes:&fixture_modes : NULL; }
static const struct display_driver *fixture_bound_driver;
static int mode_bind_error;
const struct display_driver *display_driver_bound(void) { return fixture_bound_driver; }
int display_driver_mode_bind(const struct fb_device *fb,const struct display_mode_provider **out)
{ *out=display_driver_modes(fb); return mode_bind_error; }
static void wr16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static void wr32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = v >> (8 * i); }
static void mode_info(uint16_t id, uint8_t m[256])
{
    memset(m, 0, 256); wr16(m, 0x91); m[24] = 1; m[27] = 6;
    uint16_t w = id == 0x118 || id == 0x117 ? 1024 : 640, h = id == 0x118 || id == 0x117 ? 768 : 480;
    if (id==0x115) { w=800;h=600; }
    m[25] = id == 0x118 || id == 0x112 || id==0x115 ? 32 : 16;
    wr16(m + 18, w); wr16(m + 20, h); wr16(m + 50, w * (m[25] / 8) + (id==0x117 ? 0 : 16));
    wr32(m + 40, id == 0x118 ? 0xE0000000 : 0xE1000003);
    if (m[25] == 32) { m[54] = m[56] = m[58] = m[60] = 8; m[55] = 16; m[57] = 8; m[61] = 24; }
    else { m[54] = 5; m[55] = 11; m[56] = 6; m[57] = 5; m[58] = 5; }
    /* fx-hlplay round 3: a 640x480 RGB555 mode (5:10 5:5 5:0, 16 bpp). */
    if (id==0x110) { m[55] = 10; m[56] = 5; }
    if (id==0x105) {
        m[25]=8;m[27]=4;wr16(m+50,640);memset(m+54,0,8);
    }
}
static int text_error;
static unsigned text_calls;
void console_init_text(void) { assert(!fbdev_get()->present && !accel_ports_owned); }
static unsigned console_writes __attribute__((unused)); /* fx-chromerec Part 8: the recovery notice was written (read by display_session_test.c) */
/* fx-chromerec Part 10 (owner decision 2026-12-22): the notice in the
 * system's UI language, English or Italian (recovery_text.h). */
void console_write(const char *s,size_t n)
{ assert(n && (strstr(s,"session is still running") || strstr(s,"ancora in esecuzione"))); console_writes++; }
/* The held session's notice in either language: exact texts, lines of at
 * most 80 columns, no capital accented letter (not in code page 437). */
static bool recovery_notice_text(const char *s)
{
    bool english=strstr(s,"session is still running"),italian=strstr(s,"ancora in esecuzione");
    if (!english && !italian) return false;
    if (english) assert(strstr(s,"Graphics could not be restored") && strstr(s,"Press F5 to retry graphics"));
    else assert(strstr(s,"Impossibile ripristinare la grafica") && strstr(s,"Premere F5 per riprovare") &&
                strstr(s,"La sessione \xe8 ancora"));
    for (const char *c=s;*c;c++) assert((unsigned char)*c<0xc0 || (unsigned char)*c>=0xe0);
    return true;
}
/* fx-sessionr3: the orphaned lease's neutral text screen (console.c).
 * fx-chromerec Part 9 (review r6 finding 2): also the notice of the
 * ladder's non-orphan text step and of the held DOS session's text step,
 * written and read back while the desktop holds its grant; the last notice
 * is kept for the rows. */
static int text_neutral_error;
unsigned text_neutral_calls; /* read by display_present_modes_test.c */
static char text_neutral_last[512] __attribute__((unused)); /* read by display_session_test.c */
int console_text_neutral(const char *s)
{
    assert(!fbdev_get()->present);
    if (recovery_notice_text(s)) {}
    else /* fx-sessionr3 H: English and Italian together, Latin-1 e grave. */
        assert(strstr(s,"The session has ended") && strstr(s,"La sessione \xe8 terminata") &&
               strstr(s,"power or reset button"));
    for (const char *l=s,*n;*l;l=*n ? n+1 : n) { n=strchr(l,'\n'); if (!n) n=l+strlen(l); assert(n-l<=80); }
    snprintf(text_neutral_last,sizeof(text_neutral_last),"%s",s);
    text_neutral_calls++; return text_neutral_error;
}
/* fx-sessionr3: VRAM keeps the last frame across a mode set; a fresh
 * aperture starts with this byte instead of zero when set. */
static uint8_t aperture_fill;
/* fx-chromerec Part 10 (review r7 finding 8): the broker refuses a text
 * call while firmware is not admitted (biosvm.c video_owner, -EBUSY); the
 * model counts the refusal and the rows assert none, so a reverted fix fails
 * at its own row, not here. The cap only bounds a runaway: every row's poll
 * loop is at most 200 polls and asserts its text-step count after it. */
#define TEXT_CALL_CAP 1024u
static unsigned text_refusals;
int biosvm_video_text(void)
{
    if (!fbdev_firmware_ready()) { text_refusals++; return -EBUSY; }
    assert(text_calls<TEXT_CALL_CAP); text_calls++; return text_error;
}
/* fx-chromerec Part 11 (review r8 finding 3): the counting stub keeps Low 8
 * (a reverted fix fails at its own row), and the global invariant "no
 * firmware text call while firmware is not admitted" is checked again at
 * exit, for the last row of every includer and for compositions that never
 * call fixture() (the VIA one). A row that expects a refusal resets the
 * count itself; today none does. */
static void text_refusal_exit_check(void)
{
    if (!text_refusals) return;
    fprintf(stderr,"display_test: %u firmware text call(s) refused while firmware was not admitted\n",text_refusals);
    abort();
}
__attribute__((constructor)) static void text_refusal_exit_guard(void) { atexit(text_refusal_exit_check); }
/* fx-chromerec Part 8: a foreign owner still holds a VGA port range (a
 * retained owner whose return failed after it took its ports back). */
static bool vga_ports_held;
bool biosvm_video_vga_free(void) { return !vga_ports_held; }
static int dpms_error;
static int dpms_off_error;
static unsigned dpms_state, dpms_calls;
int biosvm_video_dpms(unsigned state) { assert(suspended); dpms_calls++; dpms_state=state; return state && dpms_off_error ? dpms_off_error : dpms_error; }
/* fx-panelbios: the boot's BIOS synchronization runs inside a firmware
 * display transaction (accelerator stopped, scanout revoked). */
static unsigned panel_sync_calls;
static int panel_sync_error,panel_sync_transport;
int biosvm_video_panel_sync(bool stale, struct ciuki_panel_fix *out)
{
    assert(stale && out && fbdev_firmware_ready() && !fbdev_get()->present);
    panel_sync_calls++;
    /* Round 2: a 4F14h that did not complete is the transaction's result,
     * the register fallback has run (biosvm.c). */
    out->transport_error=panel_sync_transport;
    out->method=panel_sync_transport ? CIUKI_PANEL_METHOD_REGISTER : CIUKI_PANEL_METHOD_BIOS;
    return panel_sync_transport ? panel_sync_transport : panel_sync_error;
}
/* fbdev's optional firmware entry points are weak in the included source.
 * Declare the same attributes before these fixture definitions. */
int biosvm_video_prepare(void) __attribute__((weak));
int biosvm_video_switch(uint16_t id, uint8_t m[256]) __attribute__((weak));
int biosvm_video_prepare(void) { return prepare_error ? prepare_error : prepare_failure ? -EPERM : 0; }
int biosvm_video_reset(const char *successor,int (*reset)(void),bool *reset_done)
{
    assert(!strcmp(successor,"test-reset") && reset);
    int e=reset();
    if(reset_done)*reset_done=!e;
    if (!e && reset_repairs) prepare_failure=fail_desktop_only=fail_safe_only=false;
    if(!e && broker_reset_error) {
        prepare_failure=fail_desktop_only=fail_safe_only=true;text_error=-EIO;
        return broker_reset_error;
    }
    return e;
}
static int power_state_error;
static unsigned power_state_saves,power_state_restores;
static unsigned power_failed_rollbacks;
void power_devices_resume_failed(void) __attribute__((weak));
void power_devices_resume_failed(void) { power_failed_rollbacks++; }
static bool kept_firmware_check; /* fx-legacydrm round 5: firmware video allowed by the power transaction */
bool fbdev_firmware_ready(void);
int biosvm_video_power_state(bool restore) {
    assert(!desk_in_force);
    assert(suspended);if(kept_firmware_check)assert(fbdev_firmware_ready());
    if(restore)power_state_restores++;else power_state_saves++;return power_state_error;
}
int biosvm_video_switch(uint16_t id, uint8_t m[256])
{
    assert(!accel_ports_owned);
    assert(!desk_in_force); /* fx-m64true: LeaveVT before INT 10h */
    /* The video BIOS never runs under a native provider that still holds
     * the head (a mode no provider implements never began one). */
    if (is_supersavage) assert(native_ends>=native_begins && suspended);
    event(4); assert(!fbdev_get()->present && !fbdev_get()->mapped);
    assert(resources[fbdev_get()->handle].state == RS_QUIESCING || resources[fbdev_get()->handle].state == RS_RELEASED);
    /* fx-chromerec Part 10 (review r7 finding 8): the stub keeps the first
     * ARRAY_SIZE(called) modes and counts every switch, so a row that
     * asserts its switch count fails there; the cap only bounds a runaway
     * (every poll loop is at most 200 polls). */
    assert(switches < TEXT_CALL_CAP);
    if (switches < ARRAY_SIZE(called)) called[switches] = id;
    switches++;
    if (id==fail_selected_mode) return -EIO;
    if ((fail_desktop_only && id==0x118) || (fail_safe_only && id!=0x118)) return -EIO;
    if (fail_restore || fail_firmware) { fail_firmware = false; return -EIO; }
    mode_info(id, m);
    if (bad_info) { bad_info = false; wr32(m + 40, 0x100000); }
    return 0;
}
static uint8_t programmed_timing[59];
static uint32_t programmed_rate, normalized_rate;
int biosvm_video_switch_timing(uint16_t id,const uint8_t crtc[59],uint8_t m[256],uint32_t *rate)
{
    assert(crtc && rate);memcpy(programmed_timing,crtc,59);programmed_rate=*rate;
    if(normalized_rate)*rate=normalized_rate;
    return biosvm_video_switch(id,m);
}
/* fx-panelbios round 2: the boot sync's records (panel_detect.c
 * display_panel_record is the success record; display.c writes the
 * failure, commit and recovery lines). */
static unsigned panel_power_successes;
static char panel_failure_line[256],panel_commit_line[256],panel_recovery_line[256];
/* fx-kmod K1: the [kmod] records of the display class (kmod_display_test.c). */
static char kmod_records[8][200];
static unsigned kmod_record_count;
static char mode_in_force_record[256]; /* fx-e500vid: the last mode-in-force restore */
static char native_leave_record[256], native_dpms_record[256];   /* fx-m64true round 3 */
/* fx-followups8 (m64true review R4): the driver's own monitor power-off, an accelerator's dpms hook that fbdev.c's
 * display_monitor_power_native reaches (it answers -EBUSY while a change or a 2D operation is in flight). */
static int native_dpms_result, native_dpms_calls, native_dpms_mode;
static unsigned abandon_records __attribute__((unused));   /* read by display_session_test.c */
static unsigned contract_records __attribute__((unused));   /* fx-chromerec Part 9: read by display_session_test.c and openchrome_dos_display.c */
static unsigned held_text_records __attribute__((unused));   /* fx-chromerec Part 11: read by display_session_test.c */
void klog(const char *fmt, ...) {
    if(strstr(fmt,"fullscreen_abandon policy=")) abandon_records++;
    if(strstr(fmt,"session_contract step=return-unwind")) contract_records++;
    if(strstr(fmt,"fullscreen_restore step=held-text legacy=held")) held_text_records++;
    if (!strncmp(fmt,"[kmod] ",7)) {
        va_list ap;va_start(ap,fmt);
        vsnprintf(kmod_records[kmod_record_count++%8],sizeof(kmod_records[0]),fmt,ap);va_end(ap);
    }
    if (strstr(fmt,"fullscreen_log error=")) log_errors++;
    if (strstr(fmt,"panel_power phase=%s source=savage-registers")) panel_power_successes++;
    if (strstr(fmt,"fullscreen_step=%s")) {
        va_list ap;va_start(ap,fmt);
        const char *step=va_arg(ap,const char *); int result=va_arg(ap,int);
        va_end(ap);
        if (entry_step_count<ARRAY_SIZE(entry_steps)) {
            entry_steps[entry_step_count]=step; entry_results[entry_step_count++]=result;
        }
    }
    char *out=strstr(fmt,"phase=boot-bios step=recovery") ? panel_recovery_line :
        strstr(fmt,"phase=boot-bios step=commit") ? panel_commit_line :
        strstr(fmt,"panel_power phase=boot-bios method=") ? panel_failure_line :
        strstr(fmt,"mode_failure mode=") ? mode_failure_record :
        strstr(fmt,"lease-cursor-hw ") ? lease_cursor_hw_record :
        strstr(fmt,"lease-cursor-kept ") ? lease_cursor_kept_record :
        strstr(fmt,"present-cadence ") ? present_cadence_record :
        strstr(fmt,"present-palette ") ? present_palette_record :
        strstr(fmt,"present-palette-sync ") ? present_palette_sync_record :
        strstr(fmt,"present_lease=revoke-loader ") ? revoke_loader_record :
        strstr(fmt,"revoke_failed ") ? revoke_record : strstr(fmt,"[accel] recover ") ? recover_record_line :
        strstr(fmt,"native_result=") ? native_results : strstr(fmt,"mode_path ") ? mode_paths :
        strstr(fmt,"transition-cost ") ? transition_costs :
        strstr(fmt,"lease_return_ms=") ? return_timing :
        strstr(fmt,"desktop_frame_ms=") ? frame_timing :
        strstr(fmt,"fullscreen_restore provider=mode-in-force") ? mode_in_force_record :
        strstr(fmt,"native_desktop phase=leave ") ? native_leave_record :
        strstr(fmt,"provider=native-desktop result=") ? native_dpms_record : NULL;
    if (out) { va_list ap;va_start(ap,fmt);vsnprintf(out,256,fmt,ap);va_end(ap); }
}
void klog_periodic(const char *fmt, ...) __attribute__((alias("klog")));
void kmutex_init(struct kmutex *m) { m->owner = 0; }
/* fx-swpresent: display_present_frames_test.c counts lock holds per frame. */
static void (*lock_observer)(struct kmutex *);
void kmutex_lock(struct kmutex *m) { assert(!m->owner); m->owner = &timer; if (lock_observer) lock_observer(m); }
void kmutex_unlock(struct kmutex *m) { assert(m->owner == &timer); m->owner = 0; }
unsigned registry_check_leaks(const char *owner_name) { (void)owner_name; return 0; }
unsigned registry_count(void) { return resource_count; }
const struct resource *registry_get(unsigned i) { return i < resource_count ? &resources[i] : 0; }
bool registry_valid(int h, gen_t g) { return h >= 0 && (unsigned)h < resource_count && resources[h].generation == g && resources[h].state != RS_QUARANTINED && resources[h].state != RS_RELEASED; }
int registry_claim_reserved(int h, gen_t g, const char *o) { assert(registry_valid(h, g)); resources[h].generation = ++generation; resources[h].owner = o; resources[h].state = RS_CLAIMED; return 0; }
int registry_activate(int h, gen_t g) { assert(registry_valid(h, g) && resources[h].state == RS_CLAIMED); resources[h].state = RS_ACTIVE; return 0; }
int registry_quarantine(int h, gen_t g) { assert(registry_valid(h, g)); resources[h].state = RS_QUARANTINED; return 0; }
int registry_quiesce(int h, gen_t g, registry_idle_proof_fn proof) {
    assert(registry_valid(h, g) && resources[h].state == RS_ACTIVE); event(1);
    resources[h].state = RS_QUIESCING; return proof(h, g) ? 0 : -EIO;
}
int registry_quiesce_cancel(int h, gen_t g) {
    assert(registry_valid(h,g) && resources[h].state==RS_QUIESCING);
    resources[h].state=RS_ACTIVE; return 0;
}
int registry_release(int h, uint32_t g) { assert(registry_valid(h, g) && resources[h].state == RS_QUIESCING); event(5); resources[h].state = RS_RELEASED; return 0; }
/* Native aperture transfer is covered with the real registry by
 * fbdev_aperture_test.c; this firmware-only boundary refuses that service.
 * fx-r300 continuation 19: display_kms_test.c (DISPLAY_TEST_KMS) brings a
 * model of the transfer and of the delegated views for the KMS scanout's
 * hand-over/hand-back through the display transaction. */
#ifndef DISPLAY_TEST_KMS
int registry_replace_mmio(int h, gen_t g, uint32_t s, uint32_t e, const char *o, gen_t *next)
{
    if(strcmp(o,"fbdev"))return -EOPNOTSUPP;
    assert(h>=0 && (unsigned)h<resource_count && resources[h].generation==g && resources[h].state==RS_QUIESCING);
    for(unsigned i=0;i<resource_count;i++)if(i!=(unsigned)h && resources[i].type==RES_MMIO &&
        resources[i].state!=RS_RELEASED && s<resources[i].end && resources[i].start<e)return -EBUSY;
    resources[h].start=s;resources[h].end=e;resources[h].generation=++generation;
    resources[h].state=RS_CLAIMED;*next=resources[h].generation;return 0;
}
/* fbdev.c's native publication (unreachable here: the view below is refused)
 * names gen_alloc. The present-mode includers (display_present_modes_test.c,
 * display_present_frames_test.c, display_capture_system_test.c) define their
 * own counting allocator for the present service, so only the others get
 * this stub. */
#ifndef DISPLAY_PRESENT_MODE_TEST
gen_t gen_alloc(void) { return 0; }
#endif
int registry_mmio_view_open(int h, gen_t g, uint32_t s, uint32_t e, struct registry_mmio_view *out)
{ (void)h; (void)g; (void)s; (void)e; (void)out; return -EOPNOTSUPP; }
bool registry_mmio_view_valid(const struct registry_mmio_view *view) { (void)view; return false; }
int registry_mmio_view_close(const struct registry_mmio_view *view, registry_mmio_view_proof_fn fn, void *ctx)
{ (void)view; (void)fn; (void)ctx; return -EOPNOTSUPP; }
#endif
int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *owner_name, bool share) {
    assert(!share && resource_count < 16); event(6);
    if (fail_framebuffer_claim) { fail_framebuffer_claim=false;return -ENOMEM; }
    for (unsigned i = 0; i < resource_count; i++)
        assert(resources[i].state == RS_RELEASED || resources[i].end <= start || resources[i].start >= end);
    int h = (int)resource_count++;
    resources[h] = (struct resource){type, start, end, owner_name, ++generation, RS_CLAIMED, false}; return h;
}
void *vmm_map_mmio(uint32_t phys, uint32_t bytes, bool uncached) {
    assert(uncached);
    if (phys==0xA0000 && bytes==0x20000) {
        if (!bank_aperture) bank_aperture=calloc(1,bytes);
        assert(bank_aperture);return bank_aperture;
    }
    aperture = calloc(1, bytes); assert(aperture);
    if (aperture_fill) memset(aperture, aperture_fill, bytes);
    return aperture;
}
bool g_cpu_tsc;
uint64_t g_tsc_per_ms;
static unsigned drain_calls;
void framebuffer_write_drain(void) { drain_calls++; }
uint64_t framebuffer_cycles(void) { return 0; }
void *vmm_map_framebuffer(uint32_t phys, uint32_t bytes) { return vmm_map_mmio(phys, bytes, true); }
/* fx-hlplay round 4: a flip fixture's own window (the second page's alias). */
static void *(*reserve_hook)(uint32_t cap);
static void *(*replace_hook)(void *p, uint32_t cap, uint32_t phys, uint32_t bytes);
void *vmm_reserve_mmio(uint32_t cap) {
    if (fail_window) return 0;
    if (reserve_hook) { void *r=reserve_hook(cap); if (r) return r; }
    if (cap==DOS_VBE_BYTES) { assert(!firmware_window); firmware_window=calloc(1,cap); assert(firmware_window); return firmware_window; }
    window_size = cap; window = calloc(1, cap); assert(window); return window;
}
void vmm_revoke_mmio(void *p, uint32_t bytes) { assert(p && bytes); event(3); }
void *vmm_replace_framebuffer(void *p, uint32_t cap, uint32_t phys, uint32_t bytes) {
    if (replace_hook) { void *r=replace_hook(p,cap,phys,bytes); if (r) return r; }
    if (p==firmware_window) { assert(cap==DOS_VBE_BYTES && bytes==g_boot.display.vram_bytes && phys==0xE0000000); event(7); return p; }
    assert(p == window && cap == window_size && (uint64_t)bytes + (phys & 4095) <= cap); event(7); return window + (phys & 4095);
}
static bool (*cache_alias_hook)(uint32_t,uint32_t,uint32_t);
bool vmm_cache_alias_ok(uint32_t phys,uint32_t bytes,uint32_t flags)
{
    if(cache_alias_hook)return cache_alias_hook(phys,bytes,flags);
    const struct fb_device *fb=fbdev_get();
    uint64_t limit=PAGE_ALIGN_UP(g_boot.display.vram_bytes);
    bool boot=phys>=0xE0000000 && (uint64_t)phys+bytes<=UINT64_C(0xE0000000)+limit;
    bool current=fb->phys && phys>=PAGE_ALIGN_DOWN(fb->phys) && (uint64_t)phys+bytes<=fb->phys+limit;
    assert(!(phys&4095u) && bytes && !(bytes&4095u) && phys>=0xE0000000 &&
        (boot || current));
    return flags==(PTE_PCD|PTE_PWT);
}
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks + ms; }
void kwait_init(struct kwait *q) { memset(q, 0, sizeof(*q)); }
bool kwait_wait_until(struct kwait *q, kwait_cond_fn cond, void *arg, uint64_t deadline)
{
#ifdef DISPLAY_WORKER_SCHEDULING
    extern bool scheduling_wait(struct kwait *,kwait_cond_fn,void *,uint64_t);
    return scheduling_wait(q,cond,arg,deadline);
#else
    (void)q; (void)deadline; return cond(arg);
#endif
}
void kwait_wake_all(struct kwait *q) {
#ifdef DISPLAY_WORKER_SCHEDULING
    extern void scheduling_wake(struct kwait *);
    scheduling_wake(q);
#else
    (void)q;
#endif
}
bool deadline_passed(uint64_t d) { return g_ticks - d < (UINT64_C(1) << 63); }
/* fx-acc4: the full-screen entry may wait (bounded) for a desktop present
 * in flight; present_sleeps counts those 1 ms waits and busy_sleeps ends the
 * modelled present after that many. Any other sleep is still a test bug. */
static unsigned present_sleeps, busy_sleeps, present_step;
static const unsigned irregular_steps[]={3,17,90,4,136};
static bool present_wait;
static void (*probe_sleep)(void);
void task_sleep_ms(uint32_t ms) {
    if (probe_sleep) { assert(ms==1); g_ticks++; probe_sleep(); return; }
#ifdef DISPLAY_WORKER_SCHEDULING
    extern void scheduling_sleep(uint32_t);
    if (!present_wait) { scheduling_sleep(ms); return; }
#endif
    assert(present_wait && ms == 1);
    g_ticks += present_step==UINT32_MAX ? irregular_steps[present_sleeps%5] : present_step ? present_step : ms;
    present_sleeps++;
    if (busy_sleeps && !--busy_sleeps) busy = false;
}
static unsigned workers_created, workers_started;
static bool worker_create_failure;
struct task *task_create_kernel(const char *n, void (*fn)(void *), void *a, enum task_prio p) { assert(!strcmp(n, "display-watchdog") && fn && !a && p == P_NORMAL); workers_created++; return worker_create_failure ? NULL : &timer; }
void task_start(struct task *t) { assert(t == &timer); workers_started++; }
struct process *proc_current(void) { return current; }
struct process *proc_find(uint32_t pid) { return pid==desktop.pid ? &desktop : pid==other.pid ? &other : 0; }
int grants_display_suspend(bool on) {
    if (on && suspended) return -EBUSY;
    suspended=on;
    if (!on) return 0;
    uint64_t start=g_ticks; unsigned sleeps=0;
    while (busy && sleeps<250 && g_ticks-start<250) { task_sleep_ms(1); sleeps++; }
    if (busy) { suspended=false; return -EBUSY; }
    return 0;
}
static unsigned firmware_bad_layout;
static bool firmware_banked;
static unsigned banked_writes;
static int banked_write_error;
static void banked_reply(uint8_t info[256])
{
    wr16(info,0x1b);info[2]=7;wr16(info+4,16);wr16(info+6,64);wr16(info+8,0xa000);
    wr16(info+16,(uint16_t)(info[50]|(unsigned)info[51]<<8));
    memcpy(info+31,info+54,8);wr32(info+40,0);
}
int biosvm_video_fullscreen_write(uint32_t offset,const void *data,uint32_t bytes)
{
    assert(suspended && firmware_banked && !fbdev_get()->present && firmware_window);
    assert(offset<=DOS_VBE_BYTES && bytes<=DOS_VBE_BYTES-offset);banked_writes++;
    if (banked_write_error) return banked_write_error;
    if (data) memcpy(firmware_window+offset,data,bytes);
    else memset(firmware_window+offset,0,bytes);
    return 0;
}
int biosvm_video_fullscreen_begin(uint16_t mode,uint8_t info[256]) {
    assert(!desk_in_force);
    assert(suspended && !fbdev_get()->present && !accel_ports_owned && (mode==3 || mode==0x13 || dos_video_mode(mode)));
    const struct dos_video_mode *m=dos_video_mode(mode);
    if (m) {
        memset(info,0,256); wr16(info,0x91); info[24]=1; info[25]=m->bpp; info[27]=m->bpp==8 ? 4 : 6;
        wr16(info+18,m->width); wr16(info+20,m->height); wr16(info+50,m->pitch); wr32(info+40,0xE0000000);
        for (unsigned i=0;i<g_boot.display.mode_count;i++)
            if (g_boot.display.modes[i].id==mode && !g_boot.display.modes[i].linear) {
                wr16(info,0x1B);info[2]=7;wr16(info+4,16);wr16(info+6,64);
                wr16(info+8,0xA000);wr16(info+16,m->pitch);
            }
        if (m->bpp==16) { info[54]=5; info[55]=11; info[56]=6; info[57]=5; info[58]=5; }
        if (firmware_bad_layout==1) wr16(info+50,m->pitch+16);
        if (firmware_bad_layout==2) wr32(info+40,0x100000);
        if (firmware_bad_layout==3) info[25]=32;
        if (firmware_bad_layout==4) info[24]=2;
        if (firmware_bad_layout==5) info[54]=8;
        if (firmware_banked) {
            banked_reply(info);
            if (firmware_bad_layout==6) info[9]=0xc0;
            if (firmware_bad_layout==7) info[2]=3;
            if (firmware_bad_layout==8) wr16(info+6,128);
        }
    }
    event(9); return fs_begin_failure ? -EIO : 0;
}
int biosvm_video_fullscreen_set_mode(uint16_t mode,uint8_t info[256])
{ return biosvm_video_fullscreen_begin(mode,info); }
int biosvm_video_fullscreen_timing(uint16_t mode,const uint8_t crtc[59],uint8_t info[256])
{ (void)crtc;return biosvm_video_fullscreen_set_mode(mode,info); }
int biosvm_video_fullscreen_vbe(struct biosvm_regs *r,void *data,unsigned bytes)
{
    (void)data;(void)bytes;
    r->eax=0x004F;return 0;
}
static int fs_end_error;
static uint16_t fs_end_mode=0x118;   /* fx-m64true round 3: the BIOS mode a native desktop replaced */
int biosvm_video_fullscreen_end(uint16_t mode,uint8_t info[256]) {
    assert(!desk_in_force);
    assert(suspended && !fbdev_get()->present && mode==fs_end_mode); event(10);
    if (fs_end_error) return fs_end_error;
    if (fs_end_failure) return -EIO;
    mode_info(mode,info); if (firmware_banked) banked_reply(info); return 0;
}
int biosvm_video_handoff_finish(uint16_t mode)
{ uint8_t info[256]; return biosvm_video_fullscreen_end(mode,info); }
/* fx-e500vid: the broker's answer that a failed entry left the desktop's
 * mode in force, untouched or (round 2) put back from its register journal
 * (one answer per failed entry, as biosvm.c). */
static bool fs_intact;
static unsigned fs_intact_reads;
int biosvm_video_fullscreen_reapply(void) __attribute__((weak)); /* display.c's declaration */
int biosvm_video_fullscreen_reapply(void) { bool v=fs_intact; fs_intact=false; fs_intact_reads++; return v ? 0 : -EIO; }
uint32_t supervisor_desktop_pid(void) { return 2; }
/* sec-k04: display.c asks the retained subject (security_device.h). The
 * fixture models the k01 interim desktop: one interactive session, no roles. */
static struct ciuki_credential desktop_credential = {.uid = 1000, .session_id = 1, .flags = CIUKI_CRED_INTERACTIVE};
static struct ciuki_credential other_credential = {.uid = 1000, .session_id = 1, .flags = CIUKI_CRED_INTERACTIVE};
const struct ciuki_credential *security_credential(const struct process *p)
{ return p == &desktop ? &desktop_credential : p == &other ? &other_credential : 0; }
bool security_process_live(const struct process *p) { return p == &desktop || p == &other; }
bool security_system(const struct process *p) { (void)p; return false; }
/* Programs the desktop starts inherit its subject (same user and session). */
bool security_same(const struct process *a, const struct process *b)
{
    const struct ciuki_credential *x = security_credential(a), *y = security_credential(b);
    return x && y && x->uid == y->uid && x->session_id == y->session_id;
}
uint32_t security_role(const struct process *p) { (void)p; return 0; }
bool security_roles_active(void) { return false; }
struct process *security_session_desktop(uint32_t session) { return session == 1 ? &desktop : 0; }
bool grants_display_owner(const struct process *p) { return owner && p == &desktop; }
bool grants_display_busy(void) { return busy; }
bool grants_display_presentable(const struct process *p) { return p && owner && !suspended; }
uint32_t grants_display_pid(void) { return check_boot ? 0 : desktop.pid; }
static const struct pci_func gpu = {.vendor = 0x5333, .device = 0x8C2E, .class_code = 3};
static const struct pci_func standard_gpu = {.vendor=0x1234,.device=0x1111,.class_code=3};
unsigned pci_count(void) { return 1; }
const struct pci_func *pci_get(unsigned i) { return i ? 0 : is_supersavage ? &gpu : &standard_gpu; }
int copy_from_user(void *dst, uint32_t src, uint32_t n) { copies++; if (src > sizeof(user) || n > sizeof(user) - src) return -EFAULT; memcpy(dst, user + src, n); return 0; }
int copy_to_user(uint32_t dst, const void *src, uint32_t n) { copies++; if (dst > sizeof(user) || n > sizeof(user) - dst) return -EFAULT; memcpy(user + dst, src, n); return 0; }

#include "../../src/kernel/drivers/video/swdib.c"
#include "../../src/kernel/drivers/video/batch.c"
#include "../../src/kernel/drivers/fbdev.c"
#include "display_driver_software_fixture.h"
#include "../../src/kernel/core/display.c"
/* fx-chromerec Part 10 (review r7 finding 2): the CPU notice drawn into the
 * committed frame of a held session that cannot be parked
 * (fbdev_session_notice). console.c's production drawing, glyphs and
 * read-back are proven by console_latency_test.c; this model checks the
 * caller's state (presenter and drawing claim held, frame committed and on
 * screen, no accelerator operation in flight), keeps the notice and writes
 * a marker into the frame's first line, the bytes the rows read back. */
#define FRAME_NOTICE_MARK 0xa5
static unsigned frame_notice_calls __attribute__((unused));   /* read by display_session_test.c */
static int frame_notice_error __attribute__((unused));
static char frame_notice_last[512] __attribute__((unused));
int console_frame_neutral(const struct fb_device *d,const char *notice)
{
    assert(d==&device && presenter.owner && drawing==CONSOLE_BUSY && !accel_inflight && changing);
    /* Only names every fbdev.c revision has: test_modeseam builds this
     * fixture over earlier revisions (fbdev_session_notice itself checks
     * session_committed; the rows assert fbdev_session_committed()). */
    assert(d->present && d->mapped && !d->windowed && notice && recovery_notice_text(notice));
    for (const char *l=notice,*n;*l;l=*n ? n+1 : n) { n=strchr(l,'\n'); if (!n) n=l+strlen(l); assert(n-l<=80); }
    snprintf(frame_notice_last,sizeof(frame_notice_last),"%s",notice);
    frame_notice_calls++;
    if (frame_notice_error) return frame_notice_error;
    memset((void *)d->mapped,FRAME_NOTICE_MARK,d->pitch);
    return 0;
}
static void fixture_return_open(bool open)
{
    assert(open!=return_is_open && switching && present_provider);
    return_is_open=open;
    if(open){assert(fbdev_get()->present);return_opens++;return_open_stops=accel_stops;return_open_ends=native_ends;event(13);}
    else{return_closes++;event(14);}
}
/* The base panel-port fix made monitor logging use this metadata helper.
 * The early physical detector is never called by this host fixture. */
#include "../../src/kernel/drivers/video/panelprobe/panel_detect.c"

static int stop_accel(void *ctx)
{
    assert(ctx==&accel_ports_owned && changing && presenter.owner && accel_ports_owned);
    event(0); accel_stops++;
    if (accel_stop_error) return accel_stop_error;
    accel_ports_owned=false;
    return 0;
}
static unsigned test_accel_caps(void *ctx) { (void)ctx;return 0; }
static int test_accel_sync(void *ctx) { assert(ctx==&accel_ports_owned);return 0; }
static bool test_accel_ready(void *ctx) { assert(ctx==&accel_ports_owned);return accel_safe; }
static const struct accel_ops test_acceleration={.ctx=&accel_ports_owned,.stop=stop_accel,
    .capabilities=test_accel_caps,.sync=test_accel_sync,.cpu_ready=test_accel_ready};
/* fx-legacydrm round 5 (mesa-drm-port.md L.11): an accelerator with
 * accel_ops.power. It runs under the presenter inside the transaction, never
 * while firmware video is allowed. */
static unsigned kept_suspends,kept_resumes;
static int kept_suspend_error,kept_resume_error;
/* fx-nvops round A6: an accelerator whose own front is the scanout (nv2d's
 * NV30/NV40 KMS DDX) withdraws it in power(false) and publishes it again in
 * power(true), inside the transaction under the presenter. */
static bool kept_front;
static int kept_front_result;
static uint8_t kept_front_pixels[640*480*4];
static int kept_power(void *ctx,bool resume)
{
    assert(ctx==&accel_ports_owned && changing && presenter.owner && accel_ports_owned && !fbdev_firmware_ready());
    if(resume){
        kept_resumes++;
        if(kept_front && !kept_resume_error){
            struct fb_device front=*fbdev_get();front.mapped=kept_front_pixels;front.phys+=0x100000u;
            kept_front_result=fbdev_accel_scanout(front.generation,&front);
        }
        return kept_resume_error;
    }
    kept_suspends++;
    if(kept_front && !kept_suspend_error)kept_front_result=fbdev_accel_scanout(fbdev_get()->generation,NULL);
    return kept_suspend_error;
}
static int test_accel_dpms(void *ctx,int mode) { assert(ctx==&accel_ports_owned); native_dpms_calls++; native_dpms_mode=mode; return native_dpms_result; }
static const struct accel_ops dpms_acceleration={.ctx=&accel_ports_owned,.stop=stop_accel,
    .capabilities=test_accel_caps,.sync=test_accel_sync,.cpu_ready=test_accel_ready,.dpms=test_accel_dpms};
static const struct accel_ops kept_acceleration={.ctx=&accel_ports_owned,.stop=stop_accel,
    .capabilities=test_accel_caps,.sync=test_accel_sync,.cpu_ready=test_accel_ready,.power=kept_power};
static int test_hardware_reset(const struct fb_device *fb)
{
    assert(fb==fbdev_get() && changing && presenter.owner);
    assert(++hardware_reset_calls<=2);
    if (hardware_reset_error) return hardware_reset_error;
    accel_ports_owned=false;accel_stop_error=0;accel_safe=true;return 0;
}
static const struct display_driver reset_driver __attribute__((unused))={.id="test-reset",.reset_access="test-reset",
    .display_reset=test_hardware_reset};

void console_framebuffer_revoke(void) { event(2); }
void console_framebuffer_changed(const struct fb_device *f) { assert(f->mapped && f->present); event(8); }


static void fixture(void)
{
    render_console_provider=NULL;
    provider_override=NULL;cache_alias_hook=NULL;
    fixture_bound_driver = NULL;
    mode_bind_error=0;
    kms=0; kms_fullscreen=false;
    power_kms=false;
    kms_changing=kms_locked=kms_drawing=kms_view=kms_blocked=kms_firmware=false;
    monitor_acpi_blocks=monitor_acpi_panel_blocks=0;dos_mode_cache_ready=false;memset(dos_mode_cache,0,sizeof(dos_mode_cache));
    free(aperture); free(window); aperture = window = 0;
    free(bank_aperture);bank_aperture=NULL;
    free(firmware_window); firmware_window=0; fullscreen_window=0;
    memset(&fullscreen_lfb,0,sizeof(fullscreen_lfb)); firmware_bad_layout=0;
    fullscreen_banked=firmware_banked=false;banked_writes=0;banked_write_error=0;
    fullscreen_display=fullscreen_native=awaiting_native_frame=suspended=fs_begin_failure=fs_end_failure=false;
    native_supported=false;native_begin_error=native_end_error=native_publish_error=0;
    ddx_fixture=false;ddx_timings=ddx_vbe_calls=0;fs_end_error=0;fs_intact=false;fs_intact_reads=0;
    indexed_fixture=false;lease_prepares=lease_palettes=lease_palette_first=lease_palette_count=0;
    lease_prepare_error=lease_palette_error=0;indexed_begun=0;
    present_provider=0; native_publishes=0;
    return_opens=return_closes=return_open_stops=return_open_ends=0;return_is_open=false; /* fx-modeset round 2 */
    fullscreen_return_timed=false;fullscreen_return_tick=0;
    fullscreen_recovering=fullscreen_log_failed=false;
    native_prepares=native_begins=native_ends=native_completes=blackbox_syncs=0;native_recovered=false;blackbox_error=0;
    native_results[0]=return_timing[0]=frame_timing[0]=mode_paths[0]=0;
    mode_failure_record[0]=0;
    is_supersavage=false;log_active=true;log_sync_error=0;log_syncs=0;
    log_requests=log_errors=0;
    awaiting_restored_frame=awaiting_present_frame=false;
    current_refresh=current_refresh_request=requested_refresh=previous_refresh=0;programmed_rate=0;
    normalized_rate=0;power_state_error=0;power_state_saves=power_state_restores=0;
    power_failed_rollbacks=0;
    dpms_error=dpms_off_error=0;
    delegated_saved=false;delegated_mode=0;delegated_refresh=0;
    recovery=(struct ciuki_display_recovery){.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(recovery)};
    text_error=0;text_calls=0;fail_selected_mode=0;console_writes=0;vga_ports_held=false;
    text_neutral_error=0;text_neutral_calls=0;aperture_fill=0;
    /* fx-chromerec Part 10: a row that expects a refused text call resets
     * the count itself; any other refusal fails at the next row. */
    assert(!text_refusals);
    frame_notice_calls=0;frame_notice_error=0;frame_notice_last[0]=0;
    recovery_retry_pending=recovery_retry_running=false;recovery_retry_after=0;
    initialized = changing = switching = awaiting_frame = check_display = check_boot = check_sweeping = false;
    check_result=0; check_deadline=0;
    acceleration=0; accel_ports_owned=false; accel_stops=0; accel_stop_error=0;
    accel_safe=true;reset_repairs=false;hardware_reset_error=broker_reset_error=0;hardware_reset_calls=0;adapter=NULL;
    entry_step_count=failed_revoke_commits=0; revoke_record[0]=0;
    delegated_test=delegated_dos_request=false;delegated_revokes=0;
    change_window = 0; change_capacity = changes = drawing = 0; watchdog = 0;
    resource_count = generation = 1; sequence_count = switches = copies = frames = 0;
    g_ticks = 100; current = &desktop; owner = true;
    prepare_failure = busy = fail_firmware = fail_restore = bad_info = fail_window = false;
    fail_framebuffer_claim=fail_desktop_only=fail_safe_only=false;
    g_boot = (struct ciuki_boot_info){.version = 2, .flags = CBI_F_VBE_CTRL_VALID, .vbe_mode = 0x118,
        .fb_phys = 0xE0000000, .fb_width = 1024, .fb_height = 768, .fb_bpp = 32, .fb_pitch = 4112,
        .fb_red_size = 8, .fb_red_pos = 16, .fb_green_size = 8, .fb_green_pos = 8, .fb_blue_size = 8, .fb_rsvd_size = 8,
        .kernel_start = 0x100000, .kernel_end = 0x400000, .e820_count = 1};
    g_boot.e820[0] = (struct ciuki_e820){0x100000, 0x7F00000, CBI_E820_RAM, 1};
    g_boot.vbe_ctrl[5] = 3; mode_info(0x118, g_boot.vbe_mode_info);
    g_boot.display = (struct ciuki_boot_display){.tag = CBI_DISPLAY_TAG, .size = sizeof(g_boot.display),
        .vbe_version = 0x300, .vram_bytes = 16 * 1024 * 1024, .oem = "S3 BIOS", .vendor = "S3", .product = "SuperSavage", .mode_count = 2,
        .modes = {{0x118, 1024, 768, 32, 4112, 1, 0}, {0x111, 640, 480, 16, 1296, 1, 0}}};
    resources[0] = (struct resource){RES_MMIO, g_boot.fb_phys, g_boot.fb_phys + g_boot.fb_pitch * g_boot.fb_height, "boot-framebuffer", 1, RS_FIRMWARE, false};
    assert(!fbdev_init());
}
static void dos_physical_fixture(void)
{
    const uint16_t modes[]={0x101,0x103,0x111,0x114};
    for (unsigned i=0;i<ARRAY_SIZE(modes);i++) {
        const struct dos_video_mode *m=dos_video_mode(modes[i]);
        g_boot.display.modes[g_boot.display.mode_count++]=(struct ciuki_boot_display_mode){m->number,m->width,m->height,m->bpp,m->pitch,1,0};
    }
}
static void query_tests(void)
{
    fixture();
    is_supersavage=true;
    struct ciuki_display_info q = {.version = CIUKI_DISPLAY_VERSION, .size = sizeof(q)};
    assert(!display_query(&q) && q.mode_count == 2 && q.width == 1024 && q.bpp == 32 && q.pitch == 4112);
    assert(q.modes[0].current && !q.modes[1].current && q.pci_vendor == 0x5333 && q.pci_device == 0x8C2E);
    assert(!strcmp(q.oem, "S3 BIOS") && q.vram_bytes == 16 * 1024 * 1024 && q.vbe_version == 0x300);
    q.version = 99; assert(display_query(&q) == -EINVAL);
    q.version = CIUKI_DISPLAY_VERSION; q.size--; assert(display_query(&q) == -EINVAL);
    struct trap_frame t = {.ebx = CIUKI_DISPLAY_QUERY, .ecx = 16};
    memset(user, 0xA5, sizeof(user)); q.size = sizeof(q); memcpy(user + 16, &q, 8);
    current = &other; assert(!display_syscall(&t)); memcpy(&q, user + 16, sizeof(q)); assert(q.mode_count == 2);
    t.ecx = sizeof(user) - 4; assert(display_syscall(&t) == -EFAULT);
    t.ecx = sizeof(user) - 8; memcpy(user + t.ecx, &q, 8); assert(display_syscall(&t) == -EFAULT);
    t.ebx = 99; assert(display_syscall(&t) == -EINVAL);
    t.ebx = CIUKI_DISPLAY_SET; t.ecx = 0x10000; assert(display_syscall(&t) == -EINVAL);
    t.ecx = 0x111; assert(display_syscall(&t) == -EPERM);
    current = &desktop; t.edx = 1; assert(display_syscall(&t) == -EINVAL);
    g_boot.version = 1; q.version = CIUKI_DISPLAY_VERSION; q.size = sizeof(q); assert(!display_query(&q) && !q.mode_count && !q.oem[0]);
    /* G23: real copied boot EDID, independently decoded, no invented scanout rate. */
    fixture();
    struct ciuki_monitor_info monitor={.version=CIUKI_MONITOR_VERSION,.size=sizeof(monitor)};
    assert(!display_monitor_query(&monitor) && !monitor.flags && !monitor.timing_count);
    uint8_t *edid=g_boot.edid;
    memset(edid,0,128); edid[1]=edid[2]=edid[3]=edid[4]=edid[5]=edid[6]=255;
    edid[8]=0x4c; edid[9]=0x2d; edid[10]=0x34; edid[11]=0x12; edid[12]=0x78;
    edid[17]=10; edid[18]=1; edid[19]=3; edid[24]=2;
    uint8_t *dt=edid+54;
    /* 65 MHz, 1024+320 by 768+38: 60.004 Hz. */
    dt[0]=0x64;dt[1]=0x19;dt[2]=0;dt[3]=0x40;dt[4]=0x41;dt[5]=0;dt[6]=38;dt[7]=0x30;
    edid[75]=0xfc; memcpy(edid+77,"Test Monitor\n",13);
    edid[93]=0xfd; edid[95]=50; edid[96]=85;
    unsigned sum=0; for(unsigned i=0;i<127;i++) sum+=edid[i]; edid[127]=(uint8_t)-sum;
    g_boot.flags|=CBI_F_EDID_VALID;
    assert(!display_monitor_query(&monitor) && monitor.flags==3 && !strcmp(monitor.manufacturer,"SAM"));
    assert(!strcmp(monitor.name,"Test Monitor") && monitor.product==0x1234 && monitor.serial==0x78);
    assert(monitor.minimum_hz==50 && monitor.maximum_hz==85 && monitor.manufacture_year==2000);
    assert(monitor.timing_count==1 && monitor.timings[0].width==1024 && monitor.timings[0].height==768);
    assert(monitor.timings[0].refresh_millihz==60004 && monitor.timings[0].flags==CIUKI_TIMING_PREFERRED);
    struct ciuki_display_refresh refresh={.version=CIUKI_MONITOR_VERSION,.size=sizeof(refresh),.mode_id=0x118};
    assert(!display_refresh_query(&refresh) && !refresh.current_millihz && refresh.supported_count==1 && refresh.rates_millihz[0]==60004);
    refresh.mode_id=0x777; assert(display_refresh_query(&refresh)==-EINVAL);
    monitor.version=99; assert(display_monitor_query(&monitor)==-EINVAL); monitor.version=CIUKI_MONITOR_VERSION;
    edid[127]^=1; assert(!display_monitor_query(&monitor) && !monitor.flags && !monitor.timing_count);
    edid[127]^=1;
    edid[0]=1; edid[127]--; /* Wrong header with a valid checksum. */
    assert(!display_monitor_query(&monitor) && !monitor.flags);
    edid[0]=0; edid[127]++;
    edid[19]=5; edid[127]-=2; /* Unsupported EDID revision. */
    assert(!display_monitor_query(&monitor) && !monitor.flags);
    edid[19]=3; edid[127]+=2;
    memcpy(edid+72,edid+54,18); /* A duplicate DTD is not a duplicate rate. */
    sum=0; for(unsigned i=0;i<127;i++) sum+=edid[i]; edid[127]=(uint8_t)-sum;
    refresh.mode_id=0x118;
    assert(!display_refresh_query(&refresh) && refresh.supported_count==1);
    edid[71]|=128; edid[89]|=128;
    sum=0; for(unsigned i=0;i<127;i++) sum+=edid[i]; edid[127]=(uint8_t)-sum;
    assert(!display_monitor_query(&monitor) && monitor.timing_count==1);
    assert(monitor.timings[0].height==1536 && monitor.timings[0].vertical_total==1613);
    assert(monitor.timings[0].flags==(CIUKI_TIMING_PREFERRED|CIUKI_TIMING_INTERLACED));
    t=(struct trap_frame){.ebx=CIUKI_DISPLAY_MONITOR,.ecx=16};
    memcpy(user+16,&monitor,8); assert(!display_syscall(&t));
    t.ecx=sizeof(user)-8; memcpy(user+t.ecx,&monitor,8); assert(display_syscall(&t)==-EFAULT);
    puts("PASS G23 EDID: absent/bad checksum/header, copied monitor identity/ranges/DTD, exact rate, unknown scanout, invalid mode/version and syscall bounds");
    puts("PASS display query/syscall: v1/v2 bootinfo, PCI, exact wire layout, header/pointers/operation/rights");
}
static void present_mode_tests(void)
{
    fixture(); prepare_failure=true;
    uint32_t original=fbdev_get()->generation;
    g_boot.display.mode_count=3;
    g_boot.display.modes[2]=g_boot.display.modes[0];
    g_boot.display.modes[2].id=0x112; /* T23: alias of boot mode 0x118 */
    assert(!display_set_for_present(&desktop,0x112,true));
    assert(!switches && !sequence_count && fbdev_get()->generation==original);
    assert(fbdev_get()->mode_id==0x118 && !watchdog);
    /* Every geometry component matters, including pitch and depth. */
    for (unsigned part=0;part<4;part++) {
        g_boot.display.modes[2]=g_boot.display.modes[0];g_boot.display.modes[2].id=0x112;
        if (part==0) g_boot.display.modes[2].width++;
        if (part==1) g_boot.display.modes[2].height++;
        if (part==2) g_boot.display.modes[2].bpp=16;
        if (part==3) g_boot.display.modes[2].pitch+=16;
        assert(display_set_for_present(&desktop,0x112,true)==-EIO && !switches);
    }
    fixture(); is_supersavage=native_supported=prepare_failure=suspended=true;
    g_boot.display.modes[1].pitch=1280;
    acceleration=&test_acceleration;accel_ports_owned=true;
    assert(!display_set_for_present(&desktop,0x111,true));
    assert(!switches && native_prepares==1 && native_begins==1 && native_publishes==1 && !native_ends);
    assert(present_provider && fbdev_get()->present && fbdev_get()->pitch==1280 && !awaiting_frame);
    assert(!display_set_for_present(&desktop,0x118,true));
    assert(!switches && native_ends==1 && native_completes==1 && native_recovered && !present_provider);
    assert(fbdev_get()->present && fbdev_get()->mode_id==0x118 && fbdev_get()->pitch==4112);
    /* fx-modeset round 2: the grant opens no return window; the return
     * opens it before the accelerator stop and closes it after the end; a
     * stop the owner refuses closes it with no end; a recovery or power
     * stop never opens it. */
    {
        fixture(); is_supersavage=native_supported=prepare_failure=suspended=true;
        g_boot.display.modes[1].pitch=1280;
        acceleration=&test_acceleration;accel_ports_owned=true;
        assert(!display_set_for_present(&desktop,0x111,true) && present_provider && !return_opens);
        /* The desktop's owner re-activated on the lease scanout. */
        acceleration=&test_acceleration;accel_ports_owned=true;accel_stop_error=-EBUSY;
        sequence_count=0;
        assert(display_set_for_present(&desktop,0x118,true) && present_provider && native_ends==0);
        assert(return_opens==1 && return_closes==1 && !return_is_open && accel_stops==2);
        assert(sequence_count>=3 && sequence[0]==13 && sequence[1]==0 && sequence[sequence_count-1]==14);
        accel_stop_error=0;sequence_count=0;
        assert(!display_set_for_present(&desktop,0x118,true) && !present_provider && native_ends==1);
        assert(return_opens==2 && return_closes==2 && !return_is_open && return_open_stops==2 && return_open_ends==0);
        int open_at=-1,stop_at=-1,end_at=-1,close_at=-1;
        for(unsigned i=0;i<sequence_count;i++){
            if(sequence[i]==13 && open_at<0)open_at=(int)i;
            if(sequence[i]==0 && stop_at<0)stop_at=(int)i;
            if(sequence[i]==12 && end_at<0)end_at=(int)i;
            if(sequence[i]==14 && close_at<0)close_at=(int)i;
        }
        assert(open_at>=0 && open_at<stop_at && stop_at<end_at && end_at<close_at);
        puts("PASS fx-modeset round 2 display: a native return opens the provider's return window before the accelerator stop and closes it after the end (or at once when the stop is refused); the grant opens none");
    }
    /* Entry/readback and publication failures restore natively with BIOS off. */
    for (unsigned publish=0;publish<2;publish++) {
        fixture(); is_supersavage=native_supported=prepare_failure=suspended=true;
        g_boot.display.modes[1].pitch=1280;
        if (publish) native_publish_error=-EIO; else native_begin_error=-EIO;
        assert(display_set_for_present(&desktop,0x111,true)==-EIO);
        assert(!switches && native_ends==1 && native_recovered && fbdev_get()->present && !present_provider);
        assert(display_change_counter()); /* desktop must learn the rollback mapping's generation */
    }
    /* fx-q3lease item 4: with the video BIOS available, a native entry or
     * publication failure that the driver rolled back cleanly is not a
     * refused request: the firmware sets the same app mode at once. */
    for (unsigned publish=0;publish<2;publish++) {
        fixture(); is_supersavage=native_supported=suspended=true;
        g_boot.display.modes[1].pitch=1280;
        if (publish) native_publish_error=-EIO; else native_begin_error=-EIO;
        assert(!display_set_for_present(&desktop,0x111,true));
        assert(switches==1 && called[0]==0x111 && native_ends==1 && native_recovered && !present_provider);
        assert(fbdev_get()->present && fbdev_get()->mode_id==0x111 && strstr(mode_paths,"native-failed-firmware-vbe"));
        assert(!display_set_for_present(&desktop,0x118,true) && switches==2 && called[1]==0x118 && native_ends==1);
    }
    puts("PASS fx-q3lease present: a cleanly rolled-back native failure falls back to firmware VBE for the same request");
    puts("PASS fx-biosvm present: layout alias skips all mode sets; geometry/pitch changes require transactions; native packed grant/restore and failed-entry rollback with BIOS unavailable");
}
/* fx-ddraw8b: an 8-bpp present lease goes to the native provider only
 * through its own lease_prepare; the DAC route follows the lease's owner. */
static void indexed_lease_setup(void)
{
    fixture(); is_supersavage=native_supported=suspended=true;
    g_boot.display.modes[1].pitch=1280;
    g_boot.display.modes[g_boot.display.mode_count++]=(struct ciuki_boot_display_mode){0x105,640,480,8,640,1,0};
}
static void present_indexed_tests(void)
{
    uint8_t dac[16]={0};const char *route=NULL;
    /* A provider without the hooks: the video BIOS sets the 8-bpp lease. */
    indexed_lease_setup();
    assert(!display_set_for_present(&desktop,0x105,true));
    assert(switches==1 && called[0]==0x105 && !native_prepares && !native_begins && !present_provider);
    assert(fbdev_get()->bpp==8 && strstr(mode_paths,"mode=261 path=firmware-vbe"));
    assert(display_present_palette(0,4,dac,&route)==-ENOSYS && !strcmp(route,"vbe-4f09"));
    /* fx-wormsflick: a BIOS lease has no retrace wait here. */
    assert(display_present_vblank()==-EOPNOTSUPP && !display_present_vblank_ready() && !lease_vblanks);
    /* fx-gamesquit round 3: the VBE route's precision is the VESA driver's
     * DAC width (biosvm_video_dac_bits; absent here: unknown). */
    assert(display_present_dac_bits()==0);
    assert(!display_set_for_present(&desktop,0x118,true) && fbdev_get()->mode_id==0x118);
    /* The hooks: lease_prepare, begin, publish of the 8-bpp layout; the DAC
     * goes through the provider while it holds the lease, never during a
     * mode transaction; the return is the ordinary native return. */
    indexed_lease_setup();indexed_fixture=true;
    assert(!display_set_for_present(&desktop,0x105,true));
    assert(!switches && lease_prepares==1 && !native_prepares && native_begins==1 && native_publishes==1);
    assert(present_provider==&indexed_modes && fbdev_get()->bpp==8 && fbdev_get()->pitch==640);
    assert(strstr(mode_paths,"mode=261 path=native-driver result=0"));
    /* fx-hlshell: every transition records its phases (begin, provider, the
     * neutral clear, end) after its mode_path record. */
    assert(strstr(transition_costs,"[display] transition-cost mode=261 path=native-driver result=0 begin_ms=") &&
           strstr(transition_costs," total_ms="));
    assert(!display_present_palette(16,4,dac,&route) && !strcmp(route,"native-dac"));
    assert(lease_palettes==1 && lease_palette_first==16 && lease_palette_count==4);
    /* fx-gamesquit round 3: the provider's lease precision, else its packed one. */
    indexed_dac_now=6;assert(display_present_dac_bits()==6);
    indexed_dac_now=8;assert(display_present_dac_bits()==8);
    indexed_dac_now=0;assert(display_present_dac_bits()==0);indexed_dac_now=6;
    switching=true;assert(display_present_palette(0,1,dac,&route)==-EBUSY && lease_palettes==1);switching=false;
    /* fx-wormsflick: the provider's retrace wait while it holds the lease,
     * never during a mode transaction; its error is the caller's. */
    assert(display_present_vblank_ready() && !display_present_vblank() && lease_vblanks==1);
    switching=true;assert(display_present_vblank()==-EBUSY && lease_vblanks==1);switching=false;
    lease_vblank_error=-ETIMEDOUT;assert(display_present_vblank()==-ETIMEDOUT && lease_vblanks==2);lease_vblank_error=0;
    lease_palette_error=-EIO;assert(display_present_palette(0,1,dac,&route)==-EIO);
    assert(!display_set_for_present(&desktop,0x118,true));
    assert(native_ends==1 && native_recovered && !present_provider && fbdev_get()->mode_id==0x118);
    assert(display_present_palette(0,1,dac,&route)==-ENOSYS && !strcmp(route,"vbe-4f09"));
    assert(display_present_vblank()==-EOPNOTSUPP && !display_present_vblank_ready() && lease_vblanks==2);
    /* The provider's 8-bpp path is disabled (or refuses): clean refusal,
     * the video BIOS sets the same request. */
    indexed_lease_setup();indexed_fixture=true;lease_prepare_error=-EOPNOTSUPP;
    assert(!display_set_for_present(&desktop,0x105,true));
    assert(switches==1 && lease_prepares==1 && !native_begins && !present_provider);
    assert(strstr(mode_paths,"mode=261 path=firmware-vbe"));
    assert(!display_set_for_present(&desktop,0x118,true));
    /* 16-bpp leases on the same provider keep the ordinary prepare. */
    indexed_lease_setup();indexed_fixture=true;
    assert(!display_set_for_present(&desktop,0x111,true));
    assert(!lease_prepares && native_prepares==1 && native_begins==1 && present_provider==&indexed_modes);
    assert(!display_set_for_present(&desktop,0x118,true) && !present_provider);
    puts("PASS fx-ddraw8b present: 8-bpp leases reach a native provider only through lease_prepare, DAC loads follow the lease owner (native-dac / vbe-4f09), refusal falls back to the video BIOS, 16-bpp leases unchanged");
    puts("PASS fx-wormsflick present: the lease CRTC's retrace wait goes to the native provider that set the 8-bpp lease (never during a mode transaction), none on a BIOS lease");
}
static void switch_tests(void)
{
    fixture(); assert(display_set(&other, 0x111) == -EPERM);
    owner = false; assert(display_set(&desktop, 0x111) == -EPERM); owner = true;
    assert(display_set(&desktop, 0x4111) == -EINVAL && !switches);
    busy = true; assert(display_set(&desktop, 0x111) == -EBUSY && !switches); busy = false;
    assert(!display_set(&desktop, 0x118) && !switches);
    assert(!display_set(&desktop, 0x111) && switches == 1 && called[0] == 0x111);
    const unsigned expected[] = {1,2,3,4,5,6,7,8};
    assert(sequence_count == 8 && !memcmp(sequence, expected, sizeof(expected)));
    assert(fbdev_get()->mode_id == 0x111 && fbdev_get()->phys == 0xE1000003 && fbdev_get()->bpp == 16 && display_change_counter() == 1);
    struct ciuki_display_info q = {.version = CIUKI_DISPLAY_VERSION, .size = sizeof(q)}; assert(!display_query(&q) && q.modes[1].current);
    assert(display_set(&desktop, 0x118) == -EBUSY);
    display_frame_complete(fbdev_get()->generation - 1, true); assert(awaiting_frame);
    display_frame_complete(fbdev_get()->generation, false); assert(awaiting_frame);
    display_frame_complete(fbdev_get()->generation, true); assert(!awaiting_frame);
    g_ticks += 10001; display_watchdog_poll(); assert(switches == 1);
    uint32_t rgb = 0x00FF8000;
    struct fb_surface s = {&rgb, 1, 1, 4, 4}; struct fb_rect r = {0,0,1,1};
    assert(!fbdev_present(&s, &r)); assert(fbdev_get()->mapped[0] == 0 && fbdev_get()->mapped[1] == 0xFC);
    fixture(); fail_firmware = true;
    assert(display_set(&desktop, 0x111) == -EIO && switches == 2 && called[1] == 0x118);
    assert(strstr(mode_failure_record,"stage=bios-switch error=-5"));
    assert(fbdev_get()->present && fbdev_get()->mode_id == 0x118 && display_change_counter() == 1 && !awaiting_frame);
    fixture(); bad_info = true;
    assert(display_set(&desktop, 0x111) == -EIO && switches == 2 && fbdev_get()->mode_id == 0x118);
    assert(strstr(mode_failure_record,"stage=mode-decode"));
    fixture(); fail_restore = true;
    assert(display_set(&desktop, 0x111) == -EIO && switches == 2 && !fbdev_get()->present && !fbdev_get()->mapped);
    fixture(); prepare_failure = true;
    assert(display_set(&desktop, 0x111) == -EIO && !switches && !sequence_count && fbdev_get()->present);
    assert(strstr(mode_failure_record,"stage=bios-prepare error=-1"));
    fixture(); fail_window = true;
    assert(display_set(&desktop, 0x111) == -EIO && !switches && fbdev_get()->present);
    assert(strstr(mode_failure_record,"stage=framebuffer-begin error=-12"));
    const int transient[]={-ETIMEDOUT,-EAGAIN,-EINTR,-EBUSY};
    for(unsigned i=0;i<ARRAY_SIZE(transient);i++) {
        fixture(); prepare_error=transient[i];
        assert(display_set_for_present(&desktop,0x111,true)==transient[i]);
        assert(!switches && fbdev_get()->mode_id==0x118 && fbdev_get()->present);
        prepare_error=0;
        fixture(); acceleration=&test_acceleration;accel_ports_owned=true;accel_stop_error=transient[i];accel_safe=false;
        assert(display_set_for_present(&desktop,0x111,true)==transient[i]);
        assert(!switches && fbdev_get()->mode_id==0x118 && fbdev_get()->present);
    }
    puts("PASS fx-hlmode admission: delegated BIOS/framebuffer transient errors preserved before programming scanout");
    fixture(); acceleration=&test_acceleration; accel_ports_owned=true;
    assert(!display_set(&desktop,0x111) && accel_stops==1 && !accel_ports_owned);
    const unsigned with_accel[]={0,1,2,3,4,5,6,7,8};
    assert(sequence_count==ARRAY_SIZE(with_accel) && !memcmp(sequence,with_accel,sizeof(with_accel)));
    puts("PASS display switch: desktop-only, ids/busy, revoke-before-firmware, changed base/pitch, RGB565, rollback and failed restore");
}
static void watchdog_tests(void)
{
    fixture(); assert(!display_set(&desktop, 0x111));
    g_ticks += 9999; display_watchdog_poll(); assert(switches == 1);
    g_ticks++; display_frame_complete(fbdev_get()->generation, true); assert(awaiting_frame);
    display_watchdog_poll(); assert(switches == 2 && fbdev_get()->mode_id == 0x118 && display_change_counter() == 2);
    display_watchdog_poll(); assert(switches == 2);
    fixture(); g_ticks = UINT64_MAX - 5000; assert(!display_set(&desktop, 0x111));
    g_ticks += 10000; display_watchdog_poll(); assert(switches == 2 && fbdev_get()->present);
    puts("PASS display watchdog: independent 10 s rollback, stale/late frame refusal, successful frame cancellation, tick wrap");
}
static void panel_firmware_tests(void)
{
    fixture();dos_physical_fixture();is_supersavage=native_supported=suspended=true;native_begin_error=-EOPNOTSUPP;
    assert(!display_set_for_present(&desktop,0x111,true));
    assert(switches==1 && called[0]==0x111 && native_begins==1 && !native_publishes && !present_provider);
    assert(native_ends==1 && native_recovered && fbdev_get()->present);
    assert(strstr(mode_paths,"mode_path mode=273 path=native-refused-firmware-vbe result=0"));
    /* fx-q3vise: Quake III's lease on the T23 panel, 112h (640x480x32), which
     * no native SuperSavage path implements: the video BIOS sets it (4F02)
     * without a native provider ever touching the head, and the record says
     * so (biosvm_video_switch itself records nothing when it succeeds). */
    fixture();dos_physical_fixture();is_supersavage=native_supported=suspended=true;
    g_boot.display.mode_count=3;
    g_boot.display.modes[2]=(struct ciuki_boot_display_mode){0x112,640,480,32,2576,1,0};
    assert(!display_set_for_present(&desktop,0x112,true));
    assert(switches==1 && called[0]==0x112 && !native_prepares && !native_begins && !present_provider);
    assert(fbdev_get()->present && fbdev_get()->width==640 && fbdev_get()->bpp==32 && fbdev_get()->pitch==2576);
    assert(strstr(mode_paths,"mode_path mode=274 path=firmware-vbe result=0"));
    assert(!display_set_for_present(&desktop,0x118,true) && switches==2 && called[1]==0x118);
    assert(strstr(mode_paths,"mode_path mode=280 path=firmware-vbe result=0"));
    fixture();dos_physical_fixture();is_supersavage=native_supported=suspended=true;fail_firmware=true;
    g_boot.display.mode_count=3;
    g_boot.display.modes[2]=(struct ciuki_boot_display_mode){0x112,640,480,32,2576,1,0};
    assert(display_set_for_present(&desktop,0x112,true)==-EIO && fbdev_get()->present && fbdev_get()->mode_id==0x118);
    assert(strstr(mode_paths,"mode_path mode=274 path=firmware-vbe result=-5"));

    const uint16_t modes[]={0x101,0x103,0x111,0x114};
    for (unsigned i=0;i<ARRAY_SIZE(modes);i++) {
        fixture();dos_physical_fixture();is_supersavage=native_supported=true;native_begin_error=-EOPNOTSUPP;
        acceleration=&test_acceleration;accel_ports_owned=true;
        assert(!display_fullscreen_begin(modes[i]) && !fullscreen_native && suspended);
        assert(display_fullscreen_dac_bits()==6);
        assert(!native_begins && !native_ends && !native_completes);
        struct display_lfb lfb;
        assert(!display_fullscreen_lfb(&lfb) && lfb.mapped==firmware_window);
        assert(lfb.pitch==dos_video_mode(modes[i])->pitch && lfb.cache_flags==(PTE_PCD|PTE_PWT));
        uint8_t pixel=0xAB;
        assert(!display_fullscreen_write(lfb.bytes-1,&pixel,1) && firmware_window[lfb.bytes-1]==pixel);
        assert(display_fullscreen_write(lfb.bytes,&pixel,1)==-EINVAL);
        assert(display_fullscreen_write(UINT32_MAX,&pixel,2)==-EINVAL);
        assert(!display_fullscreen_end() && fbdev_get()->present && !suspended && !fullscreen_lfb.mapped);
        assert(!display_fullscreen_dac_bits());
        assert(display_fullscreen_lfb(&lfb)==-EOPNOTSUPP && display_fullscreen_write(0,&pixel,1)==-EIO);
        /* The temporary LFB alias is revoked before firmware restores. */
        unsigned restore_at=0;
        while (restore_at<sequence_count && sequence[restore_at]!=10) restore_at++;
        assert(restore_at>=3 && restore_at<sequence_count && sequence[restore_at-3]==3 && sequence[restore_at-2]==1 && sequence[restore_at-1]==5);
    }
    for (unsigned bad=1;bad<=5;bad++) {
        fixture();dos_physical_fixture();is_supersavage=native_supported=true;native_begin_error=-EOPNOTSUPP;firmware_bad_layout=bad;
        assert(display_fullscreen_begin(0x111)==DISPLAY_FULLSCREEN_WINDOWED && fbdev_get()->present && !suspended);
        assert(!fullscreen_lfb.mapped && !native_begins && !native_ends);
    }
    fixture();dos_physical_fixture();is_supersavage=native_supported=true;native_begin_error=-EOPNOTSUPP;fs_begin_failure=true;
    assert(display_fullscreen_begin(0x101)==DISPLAY_FULLSCREEN_WINDOWED && fbdev_get()->present);
    assert(!native_begins && !native_ends); /* BIOS path is selected before native programming. */
    fixture();dos_physical_fixture();is_supersavage=native_supported=true;native_begin_error=-EOPNOTSUPP;native_end_error=-EIO;
    assert(!display_fullscreen_begin(0x101) && fullscreen_lfb.mapped);
    assert(!display_fullscreen_end());
    puts("PASS Review round 1 panel routing: Win32 firmware fallback, fx-q3vise 112h lease by the video BIOS with its mode_path record; DOS physical BIOS VBE 101/103/111/114, checked aperture/format, bounded copies, direct LFB metadata, revoke-before-restore, bad layouts and firmware failure stay windowed");
}
/* fx-accellost: the bound driver decides whether the resumed window may
 * re-run its activation; this one records the trigger and refuses. */
static const char *recover_trigger;
static unsigned recover_asks;
static bool test_recoverable(const char *trigger,const char **why)
{ recover_trigger=trigger; recover_asks++; *why="test_refused"; return false; }
static int test_recover(const char **why) { *why="unexpected"; assert(0); return -EIO; }
static const struct display_driver recover_driver={.id="test",.recoverable=test_recoverable,.recover=test_recover};
/* fx-accellost (b): a driver abandoned after an unprovable stop gives up its
 * VGA port lease in its quarantine hook (savage2d_quarantine, hw_fault). */
static unsigned t23_quarantines;
static void t23_quarantine(const char *reason)
{ assert(!strcmp(reason,"stop_failed") && presenter.owner); t23_quarantines++; accel_ports_owned=false; }
static const struct display_driver t23_driver={.id="s3savage",.quarantine=t23_quarantine};
static void savage_revoke_tests(void)
{
    static const char *steps[]={"vm-park","vga-save","request","grant-suspend","desktop-revoke","desktop-revoke"};
    /* fx-accellost (b)(c), T23 74f361b1 disk log: after the runtime 3D probe
     * failed at its minimum phase (capabilities 0), the lost-device owner
     * refused every accelerator stop with EIO, so the Warcraft II full screen
     * and every later Win32 lease (Quake III 274/273) failed at
     * framebuffer-begin for three hours. Both the fixed driver (its stop
     * succeeds) and a driver that still refuses (abandoned, recorded) now
     * enter and leave the full screen and then set 274 and 273. */
    for (unsigned refusing=0;refusing<2;refusing++) {
        fixture();dos_physical_fixture(); is_supersavage=native_supported=true; native_begin_error=-EOPNOTSUPP;
        g_boot.display.mode_count=3;
        g_boot.display.modes[2]=(struct ciuki_boot_display_mode){0x112,640,480,32,2576,1,0};
        acceleration=&test_acceleration; accel_ports_owned=true; accel_stop_error=refusing ? -EIO : 0;
        adapter=&t23_driver; t23_quarantines=0;
        display_fullscreen_entry_request();
        assert(!display_fullscreen_checkpoint("vm-park",0));
        assert(!display_fullscreen_checkpoint("vga-save",0));
        assert(!display_fullscreen_begin(0x13));
        assert(fullscreen_display && !accel_ports_owned && accel_stops==1 && !acceleration);
        if (refusing) assert(strstr(revoke_record,"step=accel-stop driver=s3savage error=-5 continuation=abandon") &&
                             accel_blocked && t23_quarantines==1);
        else assert(!revoke_record[0] && !t23_quarantines);
        assert(!display_fullscreen_end() && fbdev_get()->present);
        display_frame_complete(fbdev_get()->generation,true);
        suspended=true; /* the Win32 present lease holds the grants */
        assert(!display_set_for_present(&desktop,0x112,true) && fbdev_get()->width==640 && fbdev_get()->bpp==32);
        assert(strstr(mode_paths,"mode_path mode=274 path=firmware-vbe result=0"));
        assert(!display_set_for_present(&desktop,0x118,true) && fbdev_get()->width==1024);
        assert(!display_set_for_present(&desktop,0x111,true) && fbdev_get()->width==640 && fbdev_get()->bpp==16);
        assert(!mode_failure_record[0] && accel_stops==1);
        adapter=0;
    }
    puts("PASS fx-accellost T23 sequence: 3D-faulted accelerator, refused or fixed stop, full screen 13h in and out, Win32 274 and 273 set");
    /* fx-accellost (b): only a busy owner still refuses the revoke; an EIO
     * stop is abandoned (the T23 sequence above). */
    const int errors[]={-EBUSY};
    for (unsigned failure=0;failure<ARRAY_SIZE(errors);failure++) {
        fixture();dos_physical_fixture(); is_supersavage=native_supported=true;
        acceleration=&test_acceleration; accel_ports_owned=true; accel_stop_error=errors[failure];
        adapter=&recover_driver; recover_asks=0; recover_trigger=0; recover_record_line[0]=0;
        gen_t original=fbdev_get()->generation;
        display_fullscreen_entry_request();
        assert(!display_fullscreen_checkpoint("vm-park",0));
        assert(!display_fullscreen_checkpoint("vga-save",0));
        assert(display_fullscreen_begin(0x13)==-EBUSY);
        assert(entry_step_count==ARRAY_SIZE(steps));
        for (unsigned i=0;i<entry_step_count;i++) {
            assert(!strcmp(entry_steps[i],steps[i]));
            assert(entry_results[i]==(i+1==entry_step_count ? errors[failure] : 0));
        }
        assert(failed_revoke_commits==1 && blackbox_syncs==entry_step_count);
        assert(!fullscreen_refusals && !native_begins && !native_ends && !switches);
        assert(!fullscreen_display && !switching && !changing && !suspended);
        assert(fbdev_get()->present && fbdev_get()->mapped && fbdev_get()->generation==original);
        assert(acceleration==&test_acceleration && accel_ports_owned && accel_stops==1);
        assert(strstr(revoke_record,"step=accel-stop"));
        assert(strstr(revoke_record,"error=-16 continuation=refused"));
        /* fx-accellost: the resumed window asks the driver to recover once. */
        assert(recover_asks==1 && !strcmp(recover_trigger,"refused_stop"));
        assert(strstr(recover_record_line,"[accel] recover trigger=refused_stop driver=test result=refused reason=test_refused"));
        struct fb_rect pixel={16,16,1,1};
        assert(!fbdev_fill(&pixel,0x123456)); /* window drawing resumes */
        accel_stop_error=0; native_begin_error=-EOPNOTSUPP;
        assert(!display_fullscreen_begin(0x13)); /* no poisoned entry state */
        assert(!display_fullscreen_end());
        display_frame_complete(fbdev_get()->generation,true);
        adapter=0;
    }
    fixture();dos_physical_fixture(); is_supersavage=native_supported=true; native_begin_error=-EOPNOTSUPP;
    const uint16_t modes[]={0x13,0x101,0x13,0x101};
    for (unsigned i=0;i<ARRAY_SIZE(modes);i++) {
        entry_step_count=sequence_count=0;
        acceleration=&test_acceleration; accel_ports_owned=true;
        display_fullscreen_entry_request();
        assert(!display_fullscreen_checkpoint("vm-park",0));
        assert(!display_fullscreen_checkpoint("vga-save",0));
        assert(!display_fullscreen_begin(modes[i]));
        assert(entry_step_count==5);
        for (unsigned step=0;step<entry_step_count;step++)
            assert(!strcmp(entry_steps[step],steps[step]) && !entry_results[step]);
        assert(fullscreen_display && !fullscreen_native && !fbdev_get()->present && !accel_ports_owned);
        assert(native_begins==i/2+1 && native_ends==i/2+1 && fullscreen_last_provider==2);
        if (modes[i]==0x101) {
            struct display_lfb lfb;
            assert(!display_fullscreen_lfb(&lfb) && lfb.width==640 && lfb.height==480 && lfb.bpp==8);
            const uint8_t pixels[]={1,2,3,4};
            assert(!display_fullscreen_write(0,pixels,sizeof(pixels)));
            for (unsigned p=0;p<sizeof(pixels);p++) assert(lfb.mapped[p]==pixels[p]);
        }
        assert(!display_fullscreen_end() && !suspended && fbdev_get()->present);
        display_frame_complete(fbdev_get()->generation,true);
        assert(!awaiting_frame && !fullscreen_display && !fullscreen_lfb.mapped);
    }
    puts("PASS fx-war2fs recorded revoke sequence: raw stop errno and durable failure, drawing/retry, repeated firmware 13h/101h entry/copy/return");
}
static void fullscreen_tests(void)
{
    fixture();dos_physical_fixture();is_supersavage=true;
    acceleration=&test_acceleration;accel_ports_owned=true;
    assert(!display_fullscreen_begin(0x13) && suspended && fullscreen_display && !fullscreen_native);
    assert(!switches && accel_stops==1 && !accel_ports_owned && !fbdev_get()->present);
    assert(!display_fullscreen_end());
    fixture();dos_physical_fixture();log_active=false;
    assert(display_fullscreen_begin(3)==DISPLAY_FULLSCREEN_WINDOWED && !sequence_count && fbdev_get()->present);
    fixture();dos_physical_fixture();log_sync_error=-EIO;
    assert(display_fullscreen_begin(3)==DISPLAY_FULLSCREEN_WINDOWED && !sequence_count && fbdev_get()->present);
    fixture();dos_physical_fixture();blackbox_error=-EIO;
    assert(display_fullscreen_begin(3)==DISPLAY_FULLSCREEN_WINDOWED && !sequence_count && blackbox_syncs==1 && fbdev_get()->present);
    fixture();dos_physical_fixture();g_boot.flags|=CBI_F_SMBIOS_QEMU;log_active=false;
    assert(!display_fullscreen_begin(3) && !log_syncs);
    assert(!display_fullscreen_end());
    puts("PASS f3-26 display: SuperSavage refusal before hardware mutation, durable hardware checkpoints, missing/failed log refusal, QEMU serial-only timing");
    fixture();dos_physical_fixture();is_supersavage=native_supported=prepare_failure=true;
    acceleration=&test_acceleration;accel_ports_owned=true;
    assert(!display_fullscreen_begin(0x13) && suspended && fullscreen_native && native_prepares==1 && native_begins==1);
    assert(!switches && accel_stops==1 && !fbdev_get()->present);
    display_fullscreen_return_request();
    g_ticks+=10;display_fullscreen_return_request();assert(fullscreen_return_tick==100);
    /* A disabled BIOS and failed persistence do not prevent native success. */
    log_sync_error=-EIO;
    assert(!display_fullscreen_end() && !suspended && fbdev_get()->present && native_ends==1 && !switches);
    const unsigned native_sequence[]={0,1,2,3,11,12,5,6,7,8};
    assert(sequence_count==ARRAY_SIZE(native_sequence) && !memcmp(sequence,native_sequence,sizeof(native_sequence)));
    g_ticks+=10000; display_watchdog_poll(); assert(!switches && fbdev_get()->present);
    fixture();dos_physical_fixture();is_supersavage=native_supported=true;native_begin_error=-EOPNOTSUPP;
    assert(!display_fullscreen_begin(3) && suspended && !fullscreen_native && native_ends==1 && !switches);
    assert(!display_fullscreen_end() && fbdev_get()->present);
    fixture();dos_physical_fixture();is_supersavage=native_supported=true;
    assert(!display_fullscreen_begin(0x13));
    assert(fullscreen_native && display_fullscreen_dac_bits()==8);
    native_end_error=-EIO;
    display_fullscreen_return_request();g_ticks+=1180;
    assert(!display_fullscreen_end() && fbdev_get()->present && fbdev_get()->mapped && switches==1);
    assert(!suspended && !fullscreen_display && !changing && !switching && awaiting_frame);
    assert(strstr(native_results,"native_result=-5 fallback_attempted=1 fallback_result=0 result=0"));
    assert(native_completes==1 && native_recovered);
    assert(strstr(return_timing,"lease_return_ms=1180 budget_ms=2000 overrun=0 result=0"));
    uint32_t rgb=0x00123456;
    struct fb_surface frame={&rgb,1,1,4,4};struct fb_rect rect={0,0,1,1};
    assert(!fbdev_present(&frame,&rect) && fbdev_get()->mapped[0]==0x56 && fbdev_get()->mapped[2]==0x12);
    display_frame_complete(fbdev_get()->generation, true);
    assert(!awaiting_frame && strstr(frame_timing,"budget_ms=2000 overrun=0"));
    g_ticks+=10000;display_watchdog_poll();assert(switches==1);
    fixture();dos_physical_fixture();is_supersavage=native_supported=true;
    assert(!display_fullscreen_begin(0x13));native_end_error=-EIO;fail_restore=true;
    /* fx-e500vid round 2 (no frozen screen in any failure case): with the
     * native end and the firmware restore refused, the desktop's frame is
     * committed again, unverified; the provider hears no recovery. */
    assert(!display_fullscreen_end() && fbdev_get()->present && fbdev_get()->mapped && switches==1);
    assert(!suspended && !fullscreen_display && awaiting_frame);
    assert(native_completes==1 && !native_recovered);
    assert(strstr(native_results,"native_result=-5 fallback_attempted=1 fallback_result=-5 result=0"));
    display_frame_complete(fbdev_get()->generation, true);
    g_ticks+=10000;display_watchdog_poll();assert(switches==1);
    fixture();dos_physical_fixture();is_supersavage=native_supported=true;
    assert(!display_fullscreen_begin(0x13));native_end_error=-EIO;bad_info=true;
    assert(!display_fullscreen_end() && fbdev_get()->present && switches==1 && !suspended);
    fixture();dos_physical_fixture();is_supersavage=native_supported=true;native_begin_error=-EIO;native_end_error=-EIO;
    assert(display_fullscreen_begin(0x13)==DISPLAY_FULLSCREEN_WINDOWED && fbdev_get()->present && !suspended && switches==1);
    fixture();dos_physical_fixture();is_supersavage=native_supported=true;
    assert(!display_fullscreen_begin(0x13));display_fullscreen_return_request();g_ticks+=1180;
    assert(!display_fullscreen_end() && strstr(return_timing,"budget_ms=2000 overrun=0 result=0"));
    g_ticks+=821;display_frame_complete(fbdev_get()->generation, true);
    assert(strstr(frame_timing,"desktop_frame_ms=2001 budget_ms=2000 overrun=1") && !awaiting_frame);
    fixture();dos_physical_fixture();is_supersavage=native_supported=true;
    assert(!display_fullscreen_begin(0x13));fail_framebuffer_claim=true;
    assert(!display_fullscreen_end() && fbdev_get()->present && switches==1 && !suspended);
    assert(strstr(native_results,"native_result=0 fallback_attempted=1 fallback_result=0 result=0"));
    const unsigned packed_modes[]={0x101,0x103,0x111,0x114};
    for (unsigned i=0;i<ARRAY_SIZE(packed_modes);i++) for (unsigned failure=0;failure<2;failure++) {
        fixture();dos_physical_fixture();is_supersavage=native_supported=true;
        assert(display_fullscreen_supported(packed_modes[i]));
        assert(display_fullscreen_write(0,"x",1)==-EIO);
        assert(!display_fullscreen_begin(packed_modes[i]));
        assert(!display_fullscreen_write(0,"x",1));
        fs_end_failure=failure;
        assert(!display_fullscreen_end() && fbdev_get()->present && fbdev_get()->mapped && !suspended);
        assert(switches==failure && !native_ends);
        assert(display_fullscreen_write(0,"x",1)==-EIO);
        display_frame_complete(fbdev_get()->generation, true);
        assert(!awaiting_frame && !awaiting_native_frame);
    }
    puts("PASS f3-37 display: all four packed modes use physical VBE and retain firmware restoration, returned grant and first desktop frame; writes confined to active transaction");
    puts("PASS f3-39 display: safe refusal/recovered entry returns windowed; final recovery result reaches native strike policy");
    puts("PASS f3-36 display: native failure -> bounded mediated VBE fallback, both results logged, lease/remap/presents/frame resume, invalid/failed fallback stays unavailable without retry, entry rollback, measured return/frame budgets");
    fixture();dos_physical_fixture(); acceleration=&test_acceleration; accel_ports_owned=true;
    assert(!display_fullscreen_begin(0x13) && suspended && display_fullscreen_active());
    assert(!fbdev_get()->present && !fbdev_get()->mapped && accel_stops==1);
    assert(display_set(&desktop,0x111)==-EBUSY && display_fullscreen_begin(3)==-EBUSY);
    assert(!display_fullscreen_end() && !suspended && fbdev_get()->present && awaiting_frame);
    const unsigned expected[]={0,1,2,3,9,10,5,6,7,8};
    assert(sequence_count==ARRAY_SIZE(expected) && !memcmp(sequence,expected,sizeof(expected)));
    assert(!display_fullscreen_end());
    display_frame_complete(fbdev_get()->generation, true); assert(!awaiting_frame);
    fixture();dos_physical_fixture(); fs_begin_failure=true;
    assert(display_fullscreen_begin(3)==DISPLAY_FULLSCREEN_WINDOWED && !suspended && fbdev_get()->present);
    fixture();dos_physical_fixture(); assert(!display_fullscreen_begin(3)); fs_end_failure=true;
    assert(!display_fullscreen_end() && !suspended && fbdev_get()->present && switches==1);
    fixture();dos_physical_fixture(); assert(!display_fullscreen_begin(3)); fs_end_failure=fail_restore=true;
    assert(!display_fullscreen_end() && fbdev_get()->present && fbdev_get()->mapped); /* round 2: unverified frame */
    /* fx-e500vid (Armada E500 boot 138): the entry's BIOS faulted before any
     * mode set or port write, which quarantined the family; the firmware
     * return and the restore through the same BIOS fail. The desktop's
     * mode is still in force: it is committed again, the desktop gets its
     * frame back and the DOS session continues windowed. Without the
     * broker's record the old outcome stays: no frame (the frozen image). */
    fixture();dos_physical_fixture(); fs_begin_failure=fs_end_failure=fail_restore=fs_intact=true;
    struct fb_device desktop_frame=*fbdev_get();
    assert(display_fullscreen_begin(3)==DISPLAY_FULLSCREEN_WINDOWED && fs_intact_reads==1 && !fs_intact);
    assert(!suspended && !fullscreen_display && fbdev_get()->present && fbdev_get()->mapped && awaiting_frame);
    assert(fbdev_get()->mode_id==desktop_frame.mode_id && fbdev_get()->pitch==desktop_frame.pitch &&
           fbdev_get()->phys==desktop_frame.phys && fbdev_get()->bpp==desktop_frame.bpp);
    assert(fullscreen_refusal==-EIO);
    display_frame_complete(fbdev_get()->generation, true); assert(!awaiting_frame);
    assert(strstr(mode_in_force_record,"fullscreen_restore provider=mode-in-force mode="));
    /* Round 2: an entry the broker cannot put back (fs_intact false: a
     * write outside its journal) tries the firmware restore first; that
     * failing too, the desktop's frame is committed unverified, so the
     * desktop draws again and the DOS session continues windowed. */
    fixture();dos_physical_fixture(); fs_begin_failure=fs_end_failure=fail_restore=true;
    assert(display_fullscreen_begin(3)==DISPLAY_FULLSCREEN_WINDOWED && fs_intact_reads==1 && fbdev_get()->present);
    assert(fbdev_get()->phys==desktop_frame.phys && fbdev_get()->pitch==desktop_frame.pitch && awaiting_frame && !suspended);
    assert(strstr(mode_in_force_record,"fullscreen_restore provider=mode-in-force verified=0"));
    display_frame_complete(fbdev_get()->generation, true);
    /* A successful entry whose return fails is never the mode in force
     * (no journal question), and still never leaves the desktop frameless. */
    fixture();dos_physical_fixture(); assert(!display_fullscreen_begin(3)); fs_end_failure=fail_restore=true;
    assert(!display_fullscreen_end() && fs_intact_reads==1 && fbdev_get()->present);
    /* Combined round, review VID-1: a broker timeout on the return
     * (-V86_ETIMEDOUT, a holder that never released) skips the reapply,
     * which needs the same broker, and goes to the restore() fallback. */
    fixture();dos_physical_fixture(); assert(!display_fullscreen_begin(3)); fs_end_error=-V86_ETIMEDOUT;fail_restore=true;fs_intact=true;
    assert(!display_fullscreen_end() && !fs_intact_reads && fs_intact && fbdev_get()->present);
    assert(strstr(mode_in_force_record,"fullscreen_restore provider=mode-in-force verified=0"));
    fs_intact=false;fs_end_error=0;
    puts("PASS combined VID-1 display: a broker timeout on the DOS return skips the mode-in-force step and reaches the restore fallback");
    puts("PASS fx-e500vid display: a failed entry that left the adapter in the desktop mode (untouched or journal put back) restores it without the BIOS, returns windowed and resumes presents; any other failure tries the firmware restore, then commits the desktop frame unverified (never frozen)");
    /* fx-acc4: a desktop present still in flight after 250 ms refuses as before
     * (one 1 ms wait per check); one that ends meanwhile is waited for. */
    fixture();dos_physical_fixture(); busy=true; present_wait=true; present_sleeps=0;
    assert(display_fullscreen_begin(3)==-EBUSY && !suspended && present_sleeps==250);
    fixture();dos_physical_fixture(); busy=true; busy_sleeps=3; present_sleeps=0;
    assert(!display_fullscreen_begin(3) && suspended && fullscreen_display && present_sleeps==3);
    assert(!display_fullscreen_end() && !suspended);
    /* An oversleep must consume elapsed time, not 250 scheduler turns. */
    fixture();dos_physical_fixture();busy=true;present_step=300;present_sleeps=0;
    uint64_t began=g_ticks;
    assert(display_fullscreen_begin(3)==-EBUSY && present_sleeps==1 && g_ticks-began==300);
    fixture();dos_physical_fixture();busy=true;present_step=UINT32_MAX;present_sleeps=0;began=g_ticks;
    assert(display_fullscreen_begin(3)==-EBUSY && present_sleeps==5 && g_ticks-began==250);
    fixture();dos_physical_fixture();busy=true;busy_sleeps=3;present_sleeps=0;
    assert(!display_fullscreen_begin(3) && present_sleeps==3);
    assert(!display_fullscreen_end());
    present_wait=false;busy_sleeps=present_step=0;
    puts("PASS full-screen lease: accelerator stop, grant suspend, LFB revoke, firmware save, restore/remap/repaint, rollback and failed restore");
}
/* f3-21: the worker that polls queued DOS full-screen requests must exist
 * before any mode switch (a window VM start calls it); one worker only. */
static void worker_tests(void)
{
    fixture(); workers_created = workers_started = 0;
    assert(!display_worker_start() && workers_created == 1 && workers_started == 1);
    assert(!display_worker_start() && workers_created == 1);
    assert(!display_fullscreen_begin(0x13) && workers_created == 1);
    assert(!display_fullscreen_end());
    puts("PASS display worker: started once before any mode switch, reused by full-screen entry");
}
static void refused_retry_tests(void)
{
    fixture(); is_supersavage=true; prepare_failure=true;
    uint32_t old_generation=fbdev_get()->generation;
    assert(display_fullscreen_begin(0x13)==DISPLAY_FULLSCREEN_WINDOWED);
    assert(!awaiting_frame && !awaiting_restored_frame && !changing && !suspended);
    assert(fbdev_get()->generation==old_generation && !sequence_count);
    g_ticks+=50; native_supported=true;
    assert(!display_fullscreen_begin(0x13));
    assert(!display_fullscreen_end() && awaiting_frame && awaiting_restored_frame);
    assert(fbdev_get()->generation!=old_generation);
    display_frame_complete(old_generation,false); assert(awaiting_frame);
    g_ticks+=16;
    /* Successful strip upload after a verified restore acknowledges the new
     * lease. display_set still requires a full frame (switch_tests). */
    display_frame_complete(fbdev_get()->generation,false);
    assert(!awaiting_frame && !awaiting_restored_frame && !awaiting_native_frame);
    assert(!display_fullscreen_begin(0x13));
    assert(!display_fullscreen_end());
    fixture(); is_supersavage=native_supported=true; native_begin_error=-EINVAL;
    assert(display_fullscreen_begin(0x13)==DISPLAY_FULLSCREEN_WINDOWED);
    assert(awaiting_frame && awaiting_restored_frame && !suspended && fbdev_get()->present);
    g_ticks+=16; display_frame_complete(fbdev_get()->generation,false);
    native_begin_error=0;
    assert(!display_fullscreen_begin(0x13) && native_begins==2);
    assert(!display_fullscreen_end());
    puts("PASS f3-43 display: refusal without revoke retries in 50ms; failed-entry restore accepts first new-generation strip in 16ms, stale frame refused, immediate retry");
}
static void return_logging_tests(void)
{
    for (unsigned failure=0;failure<3;failure++) {
        fixture();is_supersavage=native_supported=true;
        assert(!display_fullscreen_begin(0x13));
        unsigned syncs=log_syncs,raws=blackbox_syncs;
        /* A busy worker queues, a failed/inactive sink reports once. */
        log_sync_error=failure==0 ? -EAGAIN : -EIO;
        if (failure==2) log_active=false;
        display_fullscreen_return_request();
        uint64_t start=g_ticks;
        assert(display_fullscreen_checkpoint("watchdog-return",0)==(failure ? -EIO : 0));
        assert(display_fullscreen_checkpoint("guest-revoke",0)==(failure ? -EIO : 0));
        assert(!display_fullscreen_end() && fbdev_get()->present && !suspended);
        assert(!fullscreen_recovering && !fullscreen_display);
        /* fx-22: return steps wait (bounded) for the FAT watermark the
         * storage worker commits; still no raw-trail sync on the caller. */
        assert(blackbox_syncs==raws);
        /* watchdog-return, guest-revoke, desktop-restore, native-restore
         * (fx-q3lease item 6) and desktop-restored. */
        assert(log_syncs-syncs==(failure==2 ? 0u : 5u) && !log_requests);
        assert(log_errors==(failure ? 1u : 0u));
        assert(g_ticks-start<=50 && g_ticks-start<=NATIVE_RETURN_MS);
        printf("F1-80 display return log failure=%u watchdog-return->desktop-restored=%llums synchronous_io=0 errors=%u PASS\n",
               failure,(unsigned long long)(g_ticks-start),log_errors);
        /* The next entry must regain its synchronous durability gate. */
        log_sync_error=0;log_active=true;
        unsigned returned=log_syncs;
        assert(!display_fullscreen_checkpoint("vm-park",0));
        assert(log_syncs==returned+1 && blackbox_syncs==raws+1);
    }
}
static int native_sync(void *p) { return *(bool *)p ? -EIO : 0; }
static bool native_ready(void *ctx) { return !*(bool *)ctx; }
static void delegated_takeover_tests(void)
{
    fixture();delegated_test=delegated_dos_request=true;
    display_watchdog_poll();
    assert(!delegated_test&&delegated_revokes==1&&fullscreen_display&&suspended);
    assert(!display_fullscreen_end());
    display_frame_complete(device.generation,false);
    delegated_test=true;
    assert(!display_set(&desktop,device.mode_id));
    assert(!delegated_test&&delegated_revokes==2&&awaiting_frame&&awaiting_restored_frame);
    display_frame_complete(device.generation,false);
    delegated_test=true;owner=false;
    assert(display_set(&other,device.mode_id)==-EPERM&&delegated_test);
    puts("PASS delegated takeover: DOS requests serviced while leased; synchronous revoke, restored repaint watchdog, native authority");
}
static void native_upload_tests(void)
{
    fixture();
    uint8_t pixels[8]={1,2,3,0,4,5,6,0};unsigned drains=drain_calls;
    assert(fbdev_present_native(device.generation+1,0,0,pixels,2)==-EIO);
    assert(fbdev_present_native(device.generation,1023,0,pixels,2)==-EINVAL);
    assert(fbdev_present_native(device.generation,0,768,pixels,2)==-EINVAL);
    assert(fbdev_present_native(device.generation,0,0,pixels,257)==-EINVAL);
    assert(!drain_calls||drain_calls==drains);
    assert(!fbdev_present_native(device.generation,0,0,pixels,2));
    assert(!memcmp(device.mapped,pixels,8)&&device.mapped[8]==0&&drain_calls==drains+1);
    bool fail=true;const struct accel_ops ops={.ctx=&fail,.sync=native_sync,.cpu_ready=native_ready};acceleration=&ops;
    memset(device.mapped,0,8);
    assert(fbdev_present_native(device.generation,0,0,pixels,2)==-EIO&&!device.mapped[0]);
    fail=false;assert(!fbdev_present_native(device.generation,0,0,pixels,2));
    assert(!memcmp(device.mapped,pixels,8));acceleration=NULL;
    resources[device.handle].state=RS_QUARANTINED;
    assert(fbdev_present_native(device.generation,0,0,pixels,2)==-EIO);
    puts("PASS bounded native upload: generation/registry/extent validation, acceleration sync and write drain");
}
static void screen_policy_test(void)
{
    struct ciuki_screen_control q={.version=1,.size=sizeof(q)};
    fixture(); current=&other;
    assert(!screen_control(current,&q) && q.timeout==600 && !q.enabled);
    q.action=CIUKI_SCREEN_CONFIG;
    assert(screen_control(current,&q)==-EPERM);
    q.action=15; q.value=30; q.flags=CIUKI_SCREEN_PERSIST;
    assert(!screen_control(current,&q) && q.timeout==30 && q.flags==1);
    q.action=17; q.value=1; assert(!screen_control(current,&q) && q.enabled);
    q.action=97; q.value=1; assert(!screen_control(current,&q) && !q.value && q.running);
    q.action=97; q.value=0; assert(!screen_control(current,&q) && q.value && !q.running);
    q.action=15; q.value=-1; assert(screen_control(current,&q)==-EINVAL);
    q.action=CIUKI_SCREEN_CONFIG; q.timeout=0x80000000u;
    current=&desktop; assert(screen_control(current,&q)==-EINVAL); current=&other;
    q.action=0xf170; q.value=0; assert(screen_control(current,&q)==-EINVAL);
    q.value=2; assert(!screen_control(current,&q) && q.command==0xf170 && q.argument==2);
    q.action=CIUKI_SCREEN_STATUS; q.value=0;
    assert(screen_control(current,&q)==-EPERM);
    current=&desktop;
    assert(!screen_control(current,&q) && !q.command && !q.flags);
    struct trap_frame t={.ebx=CIUKI_DISPLAY_SCREEN,.ecx=16};
    q.action=0; memcpy(user+16,&q,sizeof(q)); assert(!display_syscall(&t));
    t.ecx=sizeof(user)-4; assert(display_syscall(&t)==-EFAULT);
    q.version=2; assert(screen_control(current,&q)==-EINVAL);
    puts("PASS G10 shared policy: cross-process SPI state, validation, authority, persistence acknowledgement, syscall copy bounds");
}
static void monitor_test(void)
{
    fixture(); current=&desktop; dpms_calls=0; dpms_error=0;
    assert(monitor_power(&other,2)==-EPERM);
    assert(monitor_power(&desktop,0)==-EINVAL);
    assert(!monitor_power(&desktop,-1) && !dpms_calls);
    assert(!monitor_power(&desktop,2) && dpms_state==4 && monitor_asleep && switching && suspended);
    assert(display_set(&desktop,0x111)==-EBUSY);
    dpms_error=-EIO; assert(monitor_power(&desktop,-1)==-EIO && monitor_asleep && switching);
    dpms_error=0; assert(!monitor_power(&desktop,-1) && !monitor_asleep && !switching && !suspended);
    fixture(); dpms_error=-EOPNOTSUPP;
    assert(monitor_power(&desktop,2)==-EOPNOTSUPP && !monitor_asleep && !switching && !suspended);
    dpms_error=0;
    assert(!monitor_power(&desktop,1) && dpms_state==1);
    assert(!monitor_power(&desktop,-1) && dpms_state==0);
    fixture();dpms_error=dpms_off_error=-EIO;
    assert(monitor_power(&desktop,2)==-EIO && monitor_asleep && switching && suspended && changing);
    assert(!fbdev_get()->present && !fbdev_get()->mapped);
    dpms_error=dpms_off_error=0;
    assert(!monitor_power(&desktop,-1) && !monitor_asleep && !switching && !suspended && !changing);
    assert(fbdev_get()->present && fbdev_get()->mapped);
    fixture();dpms_off_error=-EIO;
    assert(monitor_power(&desktop,2)==-EIO && !monitor_asleep && !switching && !suspended && !changing);
    assert(fbdev_get()->present && fbdev_get()->mapped);
    fixture();
    delegated_test=true;
    struct ciuki_screen_control delegated={.version=1,.size=sizeof(delegated)};
    assert(!screen_control(&desktop,&delegated) && delegated.inhibited);
    assert(monitor_power(&desktop,2)==-EBUSY);
    delegated_test=false;
    assert(!display_fullscreen_begin(0x13));
    assert(monitor_power(&desktop,2)==-EBUSY);
    struct ciuki_screen_control q={.version=1,.size=sizeof(q)};
    assert(!screen_control(&desktop,&q) && q.inhibited);
    q.action=0xf140; q.value=-1; assert(screen_control(&desktop,&q)==-EBUSY);
    assert(!display_fullscreen_end());
    q.action=0; assert(!screen_control(&desktop,&q) && !q.inhibited);
    puts("PASS G10 monitor: DPMS off/on/low-power, serialized ownership, failed-wake retry, unsupported entry rollback, fullscreen exclusion");
}
static void refresh_fixture(void)
{
    fixture();
    uint8_t *e=g_boot.edid;
    memset(e,0,128);for(unsigned i=1;i<7;i++)e[i]=255;
    e[8]=0x4c;e[9]=0x2d;e[18]=1;e[19]=3;
    e[35]=0x20; /* This fixture also switches to the supported 640x480@60 mode. */
    uint8_t *d=e+54;d[0]=0x64;d[1]=0x19;d[3]=0x40;d[4]=0x41;d[6]=38;d[7]=0x30;
    d[8]=24;d[9]=136;d[10]=0x36;d[17]=0x18;
    unsigned sum=0;for(unsigned i=0;i<127;i++)sum+=e[i];e[127]=(uint8_t)-sum;
    g_boot.flags|=CBI_F_EDID_VALID;
}
static void refresh_programming_tests(void)
{
    refresh_fixture();
    assert(display_set_refresh(&other,0x118,60004)==-EPERM);
    assert(display_set_refresh(&desktop,0x118,75000)==-EOPNOTSUPP && !switches);
    g_boot.display.vbe_version=0x200;
    assert(display_set_refresh(&desktop,0x118,60004)==-EOPNOTSUPP && !switches);
    g_boot.display.vbe_version=0x300;
    assert(!display_set_refresh(&desktop,0x118,60004) && switches==1 && programmed_rate==60004);
    assert(programmed_timing[0]==0x40 && programmed_timing[1]==5 && programmed_timing[12]==12);
    assert(vbe_timing_u32(programmed_timing+13)==65000000);
    struct ciuki_display_refresh q={.version=CIUKI_MONITOR_VERSION,.size=sizeof(q),.mode_id=0x118};
    assert(!display_refresh_query(&q) && q.current_millihz==60004);
    assert(display_set_refresh(&desktop,0x118,0)==-EBUSY);
    display_frame_complete(fbdev_get()->generation,true);
    assert(!display_set_for_present(&desktop,0x111,true) && !current_refresh);
    assert(!display_set_for_present(&desktop,0x118,true) && current_refresh==60004 && programmed_rate==60004);
    assert(!display_set_refresh(&desktop,0x118,0) && switches==4);
    assert(!display_refresh_query(&q) && !q.current_millihz);
    display_frame_complete(fbdev_get()->generation,true);
    fail_firmware=true;
    assert(display_set_refresh(&desktop,0x118,60004)==-EIO && fbdev_get()->present && !current_refresh);
    puts("PASS refresh: real EDID CRTC encoding, same-layout programming, VBE2/foreign/unsupported refusal, frame barrier, default and failed-set rollback");
}
static void rounded_refresh_tests(void)
{
    refresh_fixture();normalized_rate=60013;
    assert(!display_set_refresh(&desktop,0x118,60004) && current_refresh==60013);
    struct ciuki_display_refresh query={.version=CIUKI_MONITOR_VERSION,.size=sizeof(query),.mode_id=0x118};
    memcpy(user+16,&query,sizeof(query));
    struct trap_frame tf={.ebx=CIUKI_DISPLAY_REFRESH_REQUEST,.ecx=16};
    assert(!display_syscall(&tf));memcpy(&query,user+16,sizeof(query));
    assert(query.current_millihz==60004 && current_refresh==60013);
    tf.ebx=CIUKI_DISPLAY_REFRESH;assert(!display_syscall(&tf));memcpy(&query,user+16,sizeof(query));
    assert(query.current_millihz==60013);
    tf.ebx=CIUKI_DISPLAY_REFRESH_REQUEST;tf.ecx=sizeof(user)-8;assert(display_syscall(&tf)==-EFAULT);
    display_frame_complete(fbdev_get()->generation,true);
    assert(!display_set_for_present(&desktop,0x111,true));
    assert(!display_set_for_present(&desktop,0x118,true));
    assert(current_refresh==60013 && programmed_rate==60004 && fbdev_get()->present && fbdev_get()->mapped);
    /* Set/preview rollback, frame timeout, hardware-check restore and DOS
     * native/firmware fallback all save the same validated request. */
    power_state_error=0;
    sequence_count=0;
    fail_firmware=true;
    assert(display_set(&desktop,0x111)==-EIO && current_refresh==60013 && programmed_rate==60004);
    assert(!display_set(&desktop,0x111));
    g_ticks=frame_deadline;display_watchdog_poll();
    assert(fbdev_get()->mode_id==0x118 && current_refresh==60013 && programmed_rate==60004);
    sequence_count=0;
    g_boot.flags|=CBI_F_HW_CHECK;check_boot=true;
    assert(!display_check_begin(0x111) && !display_check_end());check_boot=false;
    assert(current_refresh==60013 && programmed_rate==60004);
    assert(!display_fullscreen_begin(0x13));fs_end_failure=true;
    assert(!display_fullscreen_end() && current_refresh==60013 && programmed_rate==60004);
    display_frame_complete(fbdev_get()->generation,true);
    refresh_fixture();normalized_rate=60013;
    assert(!display_set_refresh(&desktop,0x118,60004));
    display_frame_complete(fbdev_get()->generation,true);
    is_supersavage=native_supported=prepare_failure=suspended=true;
    g_boot.display.modes[1].pitch=1280;
    assert(!display_set_for_present(&desktop,0x111,true) && present_provider);
    assert(!current_refresh && !current_refresh_request);
    assert(!display_set_for_present(&desktop,0x118,true) && !present_provider);
    assert(current_refresh==60013 && current_refresh_request==60004 && fbdev_get()->present);
    prepare_failure=suspended=is_supersavage=false;
    power_state_error=-EOPNOTSUPP;
    assert(!display_power_suspend() && !display_power_resume());
    assert(current_refresh==60013 && programmed_rate==60004 && fbdev_get()->present && fbdev_get()->mapped);
    puts("PASS rounded refresh: delegated return and sleep fallback reuse EDID request, retain actual rate and mapping");
}
/* fx-m64true: native desktop modes through the display driver. */
static void desk_fixture(void)
{
    fixture(); provider_override=&desk_provider;
    desk_list[0]=(struct display_native_desktop){0x7c00,1280,1024,32,5120,0x111};
    desk_list[1]=(struct display_native_desktop){0x7c01,800,600,32,3200,0x111};
    desk_count=2; desk_preferred=0x7c00; desk_struck=0; desk_in_force=0;
    desk_sets=desk_leaves=desk_releases=0; desk_set_error=desk_leave_error=0; desk_fail_id=0;
    native_provider=native_cached=0; native_count=0; native_capacity=0; native_base=0; native_preferred=0;
    memset(&native_last,0,sizeof(native_last)); power_native_desktop=false;
}
static void desk_frame(void) { display_frame_complete(fbdev_get()->generation,true); assert(!awaiting_frame); }
static void native_desktop_tests(void)
{
    /* Inventory: firmware modes first, then the driver's, flagged. */
    desk_fixture();
    struct ciuki_display_info q={.version=CIUKI_DISPLAY_VERSION,.size=sizeof(q)};
    assert(!display_query(&q) && q.mode_count==4);
    assert(q.modes[0].id==0x118 && q.modes[0].linear==CIUKI_DISPLAY_MODE_LINEAR && q.modes[0].current);
    assert(q.modes[2].id==0x7c00 && q.modes[2].width==1280 && q.modes[2].height==1024 && q.modes[2].bpp==32 &&
           q.modes[2].pitch==5120 && !q.modes[2].current &&
           q.modes[2].linear==(CIUKI_DISPLAY_MODE_LINEAR|CIUKI_DISPLAY_MODE_NATIVE|CIUKI_DISPLAY_MODE_PREFERRED));
    assert(q.modes[3].id==0x7c01 && q.modes[3].linear==(CIUKI_DISPLAY_MODE_LINEAR|CIUKI_DISPLAY_MODE_NATIVE));
    desk_preferred=0x111; assert(!display_query(&q) && q.modes[1].linear==(CIUKI_DISPLAY_MODE_LINEAR|CIUKI_DISPLAY_MODE_PREFERRED));
    desk_preferred=0x7c00;
    struct ciuki_display_refresh refresh={.version=CIUKI_MONITOR_VERSION,.size=sizeof(refresh),.mode_id=0x7c01};
    assert(!display_refresh_query(&refresh) && !refresh.supported_count);
    /* A boot-listed or invalid ID never enters the native inventory. */
    desk_list[2]=(struct display_native_desktop){0x111,640,480,32,2560,0}; desk_count=3;
    assert(!display_query(&q) && q.mode_count==4); desk_count=2;
    puts("PASS fx-m64true inventory: native desktops after the firmware list, NATIVE/PREFERRED flags, no alias of a firmware ID");

    /* Set from a firmware mode whose change window was reserved before the
     * inventory: the window grows at commit, no INT 10h for the native set. */
    desk_fixture();
    assert(!display_set(&desktop,0x111) && switches==1 && fbdev_get()->mode_id==0x111); desk_frame();
    uint32_t small=change_capacity;
    assert(!display_set(&desktop,0x7c00) && switches==1 && desk_sets==1 && desk_in_force==0x7c00);
    assert(fbdev_get()->mode_id==0x7c00 && fbdev_get()->width==1280 && fbdev_get()->bpp==32 && fbdev_get()->pitch==5120);
    assert(fbdev_get()->present && fbdev_get()->mapped && change_capacity>small && desk_releases==1 && native_base==0x111);
    assert(!display_query(&q) && q.modes[2].current && !q.modes[1].current); desk_frame();
    /* Native to native: the driver switches itself, the BIOS base stays. */
    assert(!display_set(&desktop,0x7c01));
    assert(switches==1 && desk_sets==2 && desk_in_force==0x7c01 && native_base==0x111);
    assert(fbdev_get()->width==800 && fbdev_get()->pitch==3200); desk_frame();
    /* Back to a firmware mode: LeaveVT first (the switch asserts it). */
    assert(!display_set(&desktop,0x118) && desk_leaves==1 && !desk_in_force && switches==2 && called[1]==0x118);
    assert(!native_provider && fbdev_get()->mode_id==0x118); desk_frame();
    puts("PASS fx-m64true set: native set without the BIOS, change window grown for a larger native frame, LeaveVT before INT 10h");

    /* A failing native set falls back to the firmware 16 bpp mode. */
    desk_fixture(); desk_set_error=-EIO;
    assert(!display_set(&desktop,0x7c00) && desk_sets==1 && switches==1 && called[0]==0x111);
    assert(fbdev_get()->mode_id==0x111 && fbdev_get()->bpp==16 && !native_provider);
    assert(strstr(mode_failure_record,"stage=native-set error=-5"));
    assert(!display_query(&q) && q.mode_count==3); /* the driver struck it */
    desk_frame(); desk_set_error=-ENOMEM;
    assert(display_set(&desktop,0x7c00)==-EINVAL && desk_sets==1);
    assert(!display_set(&desktop,0x7c01) && desk_sets==2 && switches==2 && fbdev_get()->mode_id==0x111);
    /* A requested refresh rate is not a native mode's (driver timings). */
    desk_fixture(); requested_refresh=60000;
    assert(native_set(&desk_list[0],&(struct fb_device){0},0)==-EOPNOTSUPP && !desk_sets); requested_refresh=0;
    puts("PASS fx-m64true fallback: failed native set to the firmware 16 bpp mode, struck mode gone from the list");

    /* DOS full screen: LeaveVT before the BIOS, then the BIOS's base and
     * the native set again. */
    desk_fixture(); dos_physical_fixture();
    assert(!display_set(&desktop,0x7c00) && native_base==0x118 && !switches); desk_frame();
    assert(!display_fullscreen_begin(0x13) && suspended && desk_leaves==1 && !desk_in_force);
    assert(!display_fullscreen_end() && desk_sets==2 && desk_in_force==0x7c00 && fbdev_get()->mode_id==0x7c00);
    assert(fbdev_get()->present && fbdev_get()->width==1280); desk_frame();
    /* The driver withdrew the mode while DOS ran: the BIOS base, then the fallback. */
    assert(!display_fullscreen_begin(0x13) && desk_leaves==2);
    desk_struck=0x7c00;
    assert(!display_fullscreen_end() && desk_sets==2 && fbdev_get()->mode_id==0x111 && called[switches-1]==0x111);
    puts("PASS fx-m64true DOS full screen: LeaveVT before the BIOS session, BIOS base then native set on return, withdrawn mode to its fallback");

    /* Suspend/resume: never kept by the firmware save; set again. */
    desk_fixture();
    assert(!display_set(&desktop,0x7c00)); desk_frame();
    assert(!display_power_suspend() && suspended && desk_leaves==1 && !desk_in_force && power_state_saves==1);
    assert(!display_power_resume() && !suspended && desk_sets==2 && desk_in_force==0x7c00 && fbdev_get()->mode_id==0x7c00);
    desk_frame();
    assert(!display_power_suspend() && desk_leaves==2); desk_struck=0x7c00;
    assert(!display_power_resume() && fbdev_get()->mode_id==0x111 && !desk_in_force && desk_sets==2);
    /* A refused LeaveVT refuses the suspend and keeps the native desktop. */
    desk_fixture();
    assert(!display_set(&desktop,0x7c00)); desk_frame(); desk_leave_error=-EBUSY;
    assert(display_power_suspend()==-EBUSY && !suspended && !switching && desk_in_force==0x7c00);
    assert(fbdev_get()->present && fbdev_get()->mode_id==0x7c00 && power_state_saves==0);
    desk_leave_error=0;
    puts("PASS fx-m64true power: LeaveVT before the firmware save, native set on resume, withdrawn mode to its fallback, refused LeaveVT keeps the desktop");

    /* Round 3 (review F6): the BIOS mode a native desktop replaced is
     * remembered across a DOS session and a suspend: the user's firmware
     * 640x480x16 (111h), not the loader's boot mode 118h. */
    desk_fixture(); dos_physical_fixture();
    assert(!display_set(&desktop,0x111)); desk_frame();
    assert(!display_set(&desktop,0x7c00) && native_base==0x111); desk_frame();
    assert(!display_fullscreen_begin(0x13) && !desk_in_force && !native_provider);
    fs_end_mode=0x111;   /* the BIOS returns to 111h, not the boot mode */
    assert(!display_fullscreen_end() && desk_in_force==0x7c00 && native_base==0x111); desk_frame();
    fs_end_mode=0x118;
    assert(!display_power_suspend() && !desk_in_force);
    assert(!display_power_resume() && desk_in_force==0x7c00 && native_base==0x111); desk_frame();
    assert(!display_set(&desktop,0x118) && !native_provider && fbdev_get()->mode_id==0x118); desk_frame();
    assert(!display_set(&desktop,0x7c00) && native_base==0x118); desk_frame();
    puts("PASS fx-m64true round 3 BIOS base: the firmware mode a native desktop replaced survives a DOS session and a suspend");

    /* Round 3 (review F3): no firmware DPMS (VBE 4F10h) on a natively set
     * desktop; without the driver's own DPMS the monitor stays on. */
    desk_fixture(); current=&desktop; dpms_calls=0; dpms_error=0; native_dpms_record[0]=0;
    assert(!display_set(&desktop,0x7c00)); desk_frame();
    assert(monitor_power(&desktop,2)==-EOPNOTSUPP && !dpms_calls && !monitor_asleep && !switching && !suspended);
    assert(desk_in_force==0x7c00 && !desk_leaves && fbdev_get()->present && fbdev_get()->mode_id==0x7c00);
    assert(strstr(native_dpms_record,"provider=native-desktop result=-95 reason=no_firmware_dpms"));
    assert(!monitor_power(&desktop,-1) && !dpms_calls);   /* awake already */
    /* A firmware desktop keeps the firmware DPMS. */
    assert(!display_set(&desktop,0x118)); desk_frame();
    assert(!monitor_power(&desktop,2) && dpms_calls==1 && monitor_asleep);
    assert(!monitor_power(&desktop,-1) && !monitor_asleep);
    puts("PASS fx-m64true round 3 DPMS: no VBE 4F10h while a native desktop is in force");

    /* fx-followups8 (review R4): a driver that is busy for a moment (a 2D operation or a change in flight) answers
     * -EBUSY. On a natively set desktop that is the answer (no VBE 4F10h) and the caller asks again; the retry
     * that finds the driver idle switches the monitor off. Without a DPMS hook the answer stays final. */
    desk_fixture(); current=&desktop; dpms_calls=0; dpms_error=0; native_dpms_record[0]=0; native_dpms_calls=0;
    native_dpms_result=0;
    assert(!display_set(&desktop,0x7c00)); desk_frame();
    acceleration=&dpms_acceleration; accel_ports_owned=true;               /* the mode set resets the engine: install the hook after */
    accel_inflight=true;                                                   /* a 2D operation in flight */
    assert(monitor_power(&desktop,2)==-EBUSY && !dpms_calls && !native_dpms_calls && !monitor_asleep && !switching && !suspended);
    assert(strstr(native_dpms_record,"provider=native-desktop result=-16 reason=busy"));
    assert(monitor_power(&desktop,2)==-EBUSY && !dpms_calls && !native_dpms_calls);   /* every retry is refused while busy */
    assert(desk_in_force==0x7c00 && !desk_leaves && fbdev_get()->present && fbdev_get()->mode_id==0x7c00);
    accel_inflight=false;                                                  /* the engine went idle */
    assert(!monitor_power(&desktop,2) && !dpms_calls && native_dpms_calls==1 && monitor_asleep && switching && native_dpms_mode==3);
    assert(!monitor_power(&desktop,-1) && !monitor_asleep && !switching && native_dpms_mode==0);
    native_dpms_result=-EOPNOTSUPP;                                        /* the driver has no DPMS: final, as before */
    assert(monitor_power(&desktop,2)==-EOPNOTSUPP && !dpms_calls && !monitor_asleep);
    /* A desktop the firmware set keeps its fall-through to the firmware DPMS whatever the driver says. */
    assert(!display_set(&desktop,0x118)); desk_frame();
    acceleration=&dpms_acceleration; accel_ports_owned=true; native_dpms_result=-EBUSY; dpms_calls=0;
    assert(!monitor_power(&desktop,2) && dpms_calls==1 && monitor_asleep);
    assert(!monitor_power(&desktop,-1) && !monitor_asleep);
    accel_inflight=false; acceleration=NULL; accel_ports_owned=false;
    puts("PASS fx-followups8 DPMS: a busy driver on a native desktop answers -EBUSY (no firmware DPMS), the retry succeeds; other desktops keep the firmware path");

    /* Round 3 (review F5): a failed LeaveVT, then a leave with nothing in
     * force is recorded as such (the recovery ladder's containment). */
    desk_fixture(); native_leave_record[0]=0;
    assert(!display_set(&desktop,0x7c00)); desk_frame();
    desk_leave_error=-EIO;
    assert(display_set(&desktop,0x118) && native_provider && strstr(native_leave_record,"result=-5"));
    desk_leave_error=0;
    /* the next change's leave: the driver has nothing in force (it
     * quarantined its engine) and answers 0 */
    assert(!display_set(&desktop,0x118) && !native_provider && fbdev_get()->mode_id==0x118);
    assert(strstr(native_leave_record,"result=0 after=failed restored=none")); desk_frame();
    native_leave_record[0]=0;
    assert(!display_set(&desktop,0x7c00)); desk_frame();
    assert(!display_set(&desktop,0x118) && strstr(native_leave_record,"result=0") &&
           !strstr(native_leave_record,"after=failed"));   /* an ordinary leave again */
    puts("PASS fx-m64true round 3 hand-back: a leave after a failed LeaveVT is recorded");
    /* fx-followups8 (review R5): a busy refusal is no failed LeaveVT. */
    desk_fixture(); native_leave_record[0]=0;
    assert(!display_set(&desktop,0x7c00)); desk_frame();
    desk_leave_error=-EBUSY;
    assert(display_set(&desktop,0x118) && native_provider && strstr(native_leave_record,"result=-16"));
    desk_leave_error=0; native_leave_record[0]=0;
    assert(!display_set(&desktop,0x118) && !native_provider && fbdev_get()->mode_id==0x118);
    assert(strstr(native_leave_record,"result=0") && !strstr(native_leave_record,"after=failed"));   /* an ordinary leave */
    desk_frame();
    /* A real failure, then a busy refusal, then the successful leave: the failure is still reported. */
    desk_fixture(); native_leave_record[0]=0;
    assert(!display_set(&desktop,0x7c00)); desk_frame();
    desk_leave_error=-EIO;
    assert(display_set(&desktop,0x118) && native_provider && strstr(native_leave_record,"result=-5"));
    desk_leave_error=-EBUSY;
    assert(display_set(&desktop,0x118) && native_provider && strstr(native_leave_record,"result=-16"));
    desk_leave_error=0; native_leave_record[0]=0;
    assert(!display_set(&desktop,0x118) && !native_provider);
    assert(strstr(native_leave_record,"result=0 after=failed restored=none")); desk_frame();
    puts("PASS fx-followups8 hand-back: a busy refusal of LeaveVT is not recorded as a failed one, and does not hide a real failure");
}
static void power_display_tests(void)
{
    fixture();unsigned before=display_change_counter();
    assert(!display_power_suspend() && suspended && switching && power_state_saves);
    assert(display_power_suspend()==-EBUSY && display_set(&desktop,0x111)==-EBUSY);
    assert(!display_power_resume() && !suspended && !switching && power_state_restores);
    assert(display_change_counter()!=before && !display_power_resume());
    fixture();power_state_error=-EOPNOTSUPP;
    assert(!display_power_suspend() && !display_power_resume() && !suspended && switches==1);
    fixture();power_state_error=-EIO;before=display_change_counter();
    uint32_t old_generation=fbdev_get()->generation;
    assert(display_power_suspend()==-EIO && !suspended && !switching);
    assert(fbdev_get()->present && fbdev_get()->mapped && !changing);
    assert(display_change_counter()!=before && fbdev_get()->generation!=old_generation);
    assert(!fbdev_fill(&(struct fb_rect){.width=1,.height=1},0x123456));
    fixture();power_state_error=-EIO;fail_framebuffer_claim=true;
    assert(display_power_suspend()<0 && !suspended && !switching && !changing && !fbdev_get()->present);
    assert(power_failed_rollbacks==1);
    assert(!power_display_saved && !display_power_resume());
    fixture();power_state_error=-EOPNOTSUPP;
    assert(!display_power_suspend());fail_restore=true;
    assert(display_power_resume()==-EIO && !suspended && !switching && !changing && !fbdev_get()->present);
    unsigned attempts=switches;assert(!display_power_resume() && switches==attempts);
    power_state_error=0;
    puts("PASS deep-sleep display: quiesced firmware save/restore, no concurrent mode change, optional-save reprogram fallback, failed-save rollback");
}
/* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.11, L.7.3 P1-P5):
 * the bound accelerator's power op keeps the mode, the framebuffer claim and
 * its generation (no stop, no commit), so its DRI1 client stays open; every
 * case it cannot keep falls back to today's stop path. */
static void kept_fixture(void)
{
    fixture();acceleration=&kept_acceleration;accel_ports_owned=true;kept_firmware_check=true;
    kept_suspends=kept_resumes=0;kept_suspend_error=kept_resume_error=0;kept_front=false;kept_front_result=0;
}
static void power_kept_tests(void)
{
    kept_fixture();
    uint32_t gen=fbdev_get()->generation;unsigned before=display_change_counter();
    assert(!fbdev_firmware_ready());
    assert(!display_power_suspend() && suspended && switching && changing && power_state_saves==1);
    assert(kept_suspends==1 && !kept_resumes && !accel_stops && accel_ports_owned);
    assert(fbdev_get()->present && fbdev_get()->mapped && fbdev_get()->generation==gen && acceleration==&kept_acceleration);
    assert(fbdev_firmware_ready() && fbdev_render3d_enter(gen)==-EBUSY);   /* P1: no 3D section meanwhile */
    assert(display_power_suspend()==-EBUSY && display_set(&desktop,0x111)==-EBUSY);
    assert(!display_power_resume() && !suspended && !switching && !changing && power_state_restores==1);
    assert(kept_resumes==1 && !accel_stops && acceleration==&kept_acceleration && fbdev_get()->generation==gen);
    assert(display_change_counter()!=before && !fbdev_firmware_ready() && !display_power_resume());
    /* The client cannot be kept (-EBUSY, e.g. a page-flipping one): the stop path. */
    kept_fixture();kept_suspend_error=-EBUSY;
    assert(!display_power_suspend() && kept_suspends==1 && !kept_resumes && accel_stops==1 && !accel_ports_owned);
    assert(!display_power_resume() && !suspended && !switching && !changing);
    /* No firmware state to restore the same mode with: the kept path is
     * undone (the accelerator resumed) and the stop path reprograms. */
    kept_fixture();power_state_error=-EOPNOTSUPP;
    assert(!display_power_suspend() && kept_suspends==1 && kept_resumes==1 && accel_stops==1);
    assert(!display_power_resume() && !suspended && !switching && !changing);
    /* A failed resume of the accelerator: the display comes back on the
     * CPU path (quarantined accelerator), the generation kept. */
    kept_fixture();kept_resume_error=-EIO;gen=fbdev_get()->generation;
    assert(!display_power_suspend() && !display_power_resume() && kept_resumes==1);
    assert(!acceleration && !switching && !changing && fbdev_get()->generation==gen && fbdev_get()->present);
    /* fx-nvops round A6: the accelerator's own front published again by
     * its power(true) (accepted inside the transaction only), withdrawn by
     * its next power(false) (the firmware's framebuffer back meanwhile);
     * the video cache is invalid after every power resume. */
    kept_fixture();kept_front=true;gen=fbdev_get()->generation;
    uint8_t *firmware_pixels=fbdev_get()->mapped;uint32_t epoch=video_cache_epoch;
    assert(fbdev_accel_scanout(gen,&(struct fb_device){0})==-EBUSY);   /* outside a transaction: refused */
    assert(!display_power_suspend() && !kept_front_result && fbdev_get()->mapped==firmware_pixels);
    assert(!display_power_resume() && !kept_front_result && kept_resumes==1 && video_cache_epoch==epoch+1);
    assert(fbdev_get()->mapped==kept_front_pixels && accel_borrowed && fbdev_get()->generation==gen);
    assert(!display_power_suspend() && !kept_front_result && fbdev_get()->mapped==firmware_pixels && !accel_borrowed);
    assert(!display_power_resume() && fbdev_get()->mapped==kept_front_pixels && video_cache_epoch==epoch+2);
    assert(fbdev_accel_scanout(gen,NULL)==-EBUSY && accel_borrowed);   /* withdrawal outside: refused too */
    kept_front=false;accel_borrowed=false;device=accel_original;
    /* A failed power resume invalidates the cache as well. */
    kept_fixture();kept_resume_error=-EIO;epoch=video_cache_epoch;
    assert(!display_power_suspend() && !display_power_resume() && video_cache_epoch==epoch+1);
    kept_firmware_check=false;
    puts("PASS kept power: accelerator power op inside one transaction, mode/framebuffer/generation kept, no 3D "
         "section meanwhile, firmware only while parked, stop-path fallback for a refused client or no firmware state, "
         "failed resume to the CPU path; round A6: a KMS front withdrawn/published by the accelerator's own power op "
         "inside the transaction only, the video cache invalidated by every power resume");
}
/* fx-panelbios: display_panel_boot_sync (init.c, before the 2D activation)
 * runs only when the boot lit a Savage panel by its register, inside one
 * firmware transaction on the unchanged mode, and gives the scanout back. */
static void panel_boot_sync_tests(void)
{
    fixture();panel_sync_calls=0;panel_sync_error=0;
    uint32_t panel_source=g_boot.panel_source;
    bool was_check_boot=check_boot;check_boot=true; /* before the desktop: no display owner */
    g_boot.panel_source=CBI_PANEL_SAVAGE;panel_bios_stale=false;
    display_panel_boot_sync();assert(!panel_sync_calls); /* healthy boot: nothing */
    panel_bios_stale=true;g_boot.panel_source=CBI_PANEL_NEOMAGIC;
    display_panel_boot_sync();assert(!panel_sync_calls);  /* not a Savage panel */
    g_boot.panel_source=CBI_PANEL_SAVAGE;
    const struct fb_device before=*fbdev_get();unsigned changes=display_change_counter();
    display_panel_boot_sync();
    assert(panel_sync_calls==1 && !switching && !changing && fbdev_get()->present && fbdev_get()->mapped);
    assert(fbdev_get()->mode_id==before.mode_id && fbdev_get()->width==before.width && fbdev_get()->pitch==before.pitch);
    assert(display_change_counter()!=changes);
    assert(!fbdev_fill(&(struct fb_rect){.width=1,.height=1},0x123456));
    /* A refused BIOS call still gives the scanout back. */
    panel_sync_error=-EIO;display_panel_boot_sync();
    assert(panel_sync_calls==2 && !switching && !changing && fbdev_get()->present && fbdev_get()->mapped);
    panel_sync_error=0;
    /* A busy display (a mode transaction in progress) is never entered. */
    switching=true;display_panel_boot_sync();assert(panel_sync_calls==2);switching=false;
    prepare_error=-EIO;display_panel_boot_sync();assert(panel_sync_calls==2);prepare_error=0;
    /* Once a desktop owns the display the boot sync never runs. */
    check_boot=false;display_panel_boot_sync();assert(panel_sync_calls==2);
    check_boot=was_check_boot;
    g_boot.panel_source=panel_source;panel_bios_stale=false;
    puts("PASS fx-panelbios boot sync: only a register-lit Savage panel, one firmware transaction on the unchanged mode, scanout given back on success and refusal, busy/unprepared/owned display skipped");
}
/* fx-panelbios round 2 (Codex design review findings 2 and 3). */
static void panel_boot_sync_round2_tests(void)
{
    uint32_t panel_source=g_boot.panel_source;
    bool was_check_boot=check_boot;
    /* Success: one success record, nothing else. */
    fixture();check_boot=true;g_boot.panel_source=CBI_PANEL_SAVAGE;panel_bios_stale=true;
    panel_sync_calls=0;panel_sync_error=panel_sync_transport=0;panel_power_successes=0;
    panel_failure_line[0]=panel_commit_line[0]=panel_recovery_line[0]=0;
    display_panel_boot_sync();
    assert(panel_sync_calls==1 && panel_power_successes==1 && !panel_failure_line[0] && !panel_commit_line[0]);
    /* Finding 2: the broker's transport failure is a failure record, never
     * a success one; the scanout is still given back. */
    panel_sync_transport=-V86_ETIMEDOUT;panel_power_successes=0;
    display_panel_boot_sync();
    assert(panel_sync_calls==2 && !panel_power_successes && strstr(panel_failure_line,"reason=transport") &&
        strstr(panel_failure_line,"method=register"));
    assert(!switching && !changing && fbdev_get()->present && fbdev_get()->mapped && !panel_commit_line[0]);
    panel_sync_transport=0;
    /* Finding 3: the same layout cannot be committed back (the frame-
     * buffer's claim fails): no success record, the recovery ladder runs at
     * once and its firmware desktop step gives the mode back. */
    fixture();check_boot=true;g_boot.panel_source=CBI_PANEL_SAVAGE;panel_bios_stale=true;
    panel_power_successes=0;panel_failure_line[0]=panel_commit_line[0]=panel_recovery_line[0]=0;
    unsigned before_switches=switches;
    fail_framebuffer_claim=true;
    display_panel_boot_sync();
    assert(!panel_power_successes && strstr(panel_commit_line,"step=commit") && strstr(panel_recovery_line,"step=recovery"));
    assert(switches==before_switches+1 && called[switches-1]==0x118 && recovery.state==CIUKI_DISPLAY_RECOVERY_NORMAL);
    assert(!switching && !changing && fbdev_get()->present && fbdev_get()->mapped && fbdev_get()->mode_id==0x118);
    assert(!fbdev_fill(&(struct fb_rect){.width=1,.height=1},0x123456) && !text_calls);
    /* ... and when no graphics mode can be set any more, the VGA text
     * console with its notice: bounded, recorded, no success record. */
    fixture();check_boot=true;g_boot.panel_source=CBI_PANEL_SAVAGE;panel_bios_stale=true;
    panel_power_successes=0;panel_failure_line[0]=panel_commit_line[0]=panel_recovery_line[0]=0;
    fail_framebuffer_claim=fail_desktop_only=fail_safe_only=true;
    display_panel_boot_sync();
    assert(!panel_power_successes && panel_commit_line[0] && strstr(panel_recovery_line,"result=0"));
    assert(text_calls==1 && recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && !switching && !changing && !fbdev_get()->present);
    /* fx-chromerec Part 9 (review r6 finding 2): the ladder's notice is
     * written and read back, not only committed to the console history. */
    assert(text_neutral_calls==1 && strstr(text_neutral_last,"Press F5 to retry graphics"));
    fail_desktop_only=fail_safe_only=false;
    /* ... and if even the text console fails, the recovery is recorded as
     * blocked (the desktop's F5 retry path) and still no success record. */
    fixture();check_boot=true;g_boot.panel_source=CBI_PANEL_SAVAGE;panel_bios_stale=true;
    panel_power_successes=0;panel_recovery_line[0]=0;
    fail_framebuffer_claim=fail_desktop_only=fail_safe_only=true;text_error=-EIO;
    display_panel_boot_sync();
    assert(!panel_power_successes && strstr(panel_recovery_line,"result=-") && recovery.state==CIUKI_DISPLAY_RECOVERY_BLOCKED);
    assert(!switching && !changing);
    fail_desktop_only=fail_safe_only=false;text_error=0;
    check_boot=was_check_boot;g_boot.panel_source=panel_source;panel_bios_stale=false;
    puts("PASS fx-panelbios round 2 boot sync: a broker transport failure is recorded as a failure; a failed commit of the unchanged layout runs the recovery ladder (firmware desktop, else VGA text, else blocked) with no success record");
}
static void detected_inventory_tests(void)
{
    fixture();g_boot.version=CIUKI_BOOT_INFO_VER;
    g_boot.panel_width=1024;g_boot.panel_height=768;g_boot.panel_source=CBI_PANEL_SAVAGE;
    g_boot.display.mode_count=5;
    g_boot.display.modes[2]=(struct ciuki_boot_display_mode){0x117,1024,768,16,2048,1,0};
    g_boot.display.modes[3]=(struct ciuki_boot_display_mode){0x105,1024,768,8,1024,1,0};
    g_boot.display.modes[4]=(struct ciuki_boot_display_mode){0x119,1280,1024,32,5120,1,0};
    struct ciuki_display_info d={.version=CIUKI_DISPLAY_VERSION,.size=sizeof(d)};
    struct ciuki_monitor_info m={.version=CIUKI_MONITOR_VERSION,.size=sizeof(m)};
    assert(!display_query(&d) && d.mode_count==4);
    assert(!display_monitor_query(&m) && !(m.flags&CIUKI_MONITOR_EDID_VALID));
    assert(m.native_width==1024 && m.native_height==768 && (m.flags&CIUKI_MONITOR_PANEL_ACTIVE));
    for (unsigned i=0;i<d.mode_count;i++) {
        const struct dos_video_mode *v=0;
        for (unsigned number=DOS_VBE_DETECTED_FIRST;number<0x200;number++) {
            const struct dos_video_mode *candidate=dos_video_mode(number);
            if (candidate && candidate->width==d.modes[i].width && candidate->height==d.modes[i].height &&
                candidate->bpp==d.modes[i].bpp && dos_video_hardware_available(number)) { v=candidate;break; }
        }
        assert(v);
    }
    for (unsigned number=DOS_VBE_DETECTED_FIRST;number<0x200;number++) {
        const struct dos_video_mode *v=dos_video_mode(number);
        if (v && v->width==1024 && v->bpp==15) {
            assert(!v->firmware_mode && !display_fullscreen_supported(number));
            assert(display_fullscreen_begin(number)==DISPLAY_FULLSCREEN_WINDOWED && !switches);
        }
        if (v && v->width==1280) {
            assert(!dos_video_hardware_available(number));
            assert(!display_fullscreen_supported(number));
            assert(display_fullscreen_begin(number)==DISPLAY_FULLSCREEN_WINDOWED && !switches);
        }
    }
    assert(display_set(&desktop,0x119)==-EINVAL && !switches);
    /* The firmware panel-ID service describes an internal panel but does
     * not prove active routing: do not discard external-CRT modes. */
    g_boot.panel_source=CBI_PANEL_VBE;
    assert(!display_query(&d) && d.mode_count==5);
    fixture();uint8_t e[256]={0};memset(e+1,255,6);e[8]=0x4c;e[9]=0x2d;e[18]=1;e[19]=4;
    e[126]=1;e[128]=2;e[129]=3;e[130]=6;e[132]=0x41;e[133]=16;
    for (unsigned block=0;block<2;block++) {
        unsigned sum=0;for (unsigned i=0;i<127;i++) sum+=e[block*128+i];e[block*128+127]=(uint8_t)-sum;
    }
    assert(display_monitor_acpi(e,256,0)==1);
    assert(!display_monitor_query(&m) && (m.flags&CIUKI_MONITOR_ACPI) && !(m.flags&CIUKI_MONITOR_DDC));
    assert(m.timing_count==1 && m.timings[0].width==1920 && m.timings[0].height==1080);
    /* fx-nvvieux: the LCD output's own _DDC copy (nouveau_acpi_edid), which
     * the ACPI inventory selects as Linux acpi_video_get_edid does. The
     * monitor description never fills it; it is kept behind a boot EDID that
     * wins the description, changes nothing visible and is returned in whole
     * blocks. */
    uint8_t panel[CBI_EDID_BLOCKS*128];
    assert(display_monitor_acpi_panel_edid(panel,sizeof(panel))==-ENODEV);
    assert(display_monitor_acpi_panel_edid(panel,127)==-EINVAL && display_monitor_acpi_panel_edid(NULL,128)==-EINVAL);
    unsigned before_changes=display_change_counter();
    g_boot.flags|=CBI_F_EDID_VALID;memcpy(g_boot.edid,e,128);
    assert(display_monitor_acpi(e,256,CIUKI_MONITOR_PANEL)==0 && display_change_counter()==before_changes);
    assert(display_monitor_acpi_panel_edid(panel,sizeof(panel))==-ENODEV);
    assert(display_monitor_acpi_panel(NULL,128)==-EINVAL && display_monitor_acpi_panel(e,127)==-EINVAL &&
           display_monitor_acpi_panel(e,sizeof(panel)+128)==-EINVAL);
    e[127]^=1;assert(display_monitor_acpi_panel(e,128)==-EINVAL);e[127]^=1;
    assert(display_monitor_acpi_panel_edid(panel,sizeof(panel))==-ENODEV);
    assert(display_monitor_acpi_panel(e,256)==0 && display_change_counter()==before_changes);
    assert(display_monitor_acpi_panel_edid(panel,sizeof(panel))==256 && !memcmp(panel,e,256));
    memset(panel,0,sizeof(panel));
    assert(display_monitor_acpi_panel_edid(panel,200)==128 && !memcmp(panel,e,128) && !panel[128]);
    g_boot.flags&=~CBI_F_EDID_VALID;memset(g_boot.edid,0,sizeof(g_boot.edid));
    e[127]^=1;assert(display_monitor_acpi(e,256,0)==-EINVAL);
    monitor_acpi_blocks=0;
    fixture();g_boot.display.mode_count=3;
    g_boot.display.modes[2]=(struct ciuki_boot_display_mode){0x105,640,480,8,640,1,0};
    assert(!display_set(&desktop,0x105));
    const struct fb_device *f=fbdev_get();
    assert(f->present && f->bpp==8 && f->red_size==3 && f->red_pos==5 && f->green_size==3 && f->blue_size==2);
    struct fb_rect pixel={0,0,1,1};
    swdib_fill(f,&pixel,swdib_pack(f,0xff0000));assert(f->mapped[0]==0xe0);
    puts("PASS fx-edid inventory: no-EDID native panel, common desktop/DOS tuples, active-panel limits, current retention, inactive VBE panel and copied ACPI/CTA data, retained LCD _DDC copy");
}
static void fullscreen_mode_tests(void)
{
    fixture();dos_physical_fixture();
    g_boot.display.modes[g_boot.display.mode_count++]=(struct ciuki_boot_display_mode){0x130,640,480,8,640,0,0};
    assert(display_fullscreen_supported(0x130));
    firmware_banked=true;
    assert(!display_fullscreen_begin(0x130) && fullscreen_banked);
    struct display_lfb banked;
    assert(!display_fullscreen_lfb(&banked) && !banked.physical && !banked.mapped && banked.bytes);
    uint8_t pixels[50000];for (unsigned i=0;i<sizeof(pixels);i++) pixels[i]=(uint8_t)(i*17);
    assert(!display_fullscreen_write(65000,pixels,sizeof(pixels)) && banked_writes==2);
    assert(!memcmp(firmware_window+65000,pixels,sizeof(pixels)));
    assert(!display_fullscreen_write(115000,pixels,16) && banked_writes==3);
    assert(display_fullscreen_write(banked.bytes,pixels,1)==-EINVAL);
    banked_write_error=-EIO;assert(display_fullscreen_write(0,pixels,1)==-EIO && !switching);
    banked_write_error=0;
    assert(!display_fullscreen_end() && !fullscreen_banked && fbdev_get()->present);
    puts("PASS fx-dosvideo banked-only: retained firmware mode, no LFB lease, broker copy transport, cross-window writes, bounds and desktop restoration");
    fixture();dos_physical_fixture();is_supersavage=native_supported=ddx_fixture=true;
    assert(!display_fullscreen_begin(0x101) && fullscreen_native);
    struct fb_device desktop_snapshot=previous;
    assert(!display_fullscreen_vbe_prepare(0x101) && fullscreen_native && !native_ends);
    struct biosvm_regs ddx_query={.eax=0x4f01,.ecx=0x101};uint8_t ddx_info[256];
    assert(!display_fullscreen_vbe(&ddx_query,ddx_info,sizeof(ddx_info)) && ddx_vbe_calls==1);
    struct biosvm_regs dac_query={.eax=0x4f08,.ebx=0x600};
    assert(!display_fullscreen_vbe(&dac_query,NULL,0) && display_fullscreen_dac_bits()==6);
    unsigned ddx_sets=native_mode_sets;
    assert(!display_fullscreen_set_mode(0x101) && native_mode_sets==ddx_sets+1 && !native_ends && fullscreen_native && display_fullscreen_dac_bits()==8);
    uint8_t ddx_crtc[59]={0};
    assert(!display_fullscreen_vbe_mode(0x101,ddx_crtc) && ddx_timings==1);
    assert(!memcmp(&previous,&desktop_snapshot,sizeof(previous)) && suspended);
    assert(ddx_timings==1);
    assert(!display_fullscreen_set_mode(3) && !fullscreen_native && native_ends==1);
    assert(!memcmp(&previous,&desktop_snapshot,sizeof(previous)));
    assert(!display_fullscreen_end() && native_ends==1 && !suspended);
    puts("PASS Savage DDX DOS VBE routing: retained provider, SwitchMode, broker pass-through and original desktop snapshot");
    /* fx-q3lease item 6: the trial machine's sequence on a DDX-owned desktop
     * (Duke Nukem 3D: VESA 101h, then 103h, back to text, hotkey return),
     * repeated, then a text-only guest. The DDX gives the head back
     * (LeaveVT, provider end) before the firmware sets any mode, the return
     * records which owner restores the desktop, and every cycle restores. */
    for (unsigned cycle=0;cycle<3;cycle++) {
        fixture();dos_physical_fixture();is_supersavage=native_supported=ddx_fixture=true;
        struct fb_device desktop_mode=*fbdev_get();
        assert(!display_fullscreen_begin(0x101) && fullscreen_native && !native_ends);
        assert(!display_fullscreen_set_mode(0x103) && fullscreen_native && !native_ends);
        unsigned before=sequence_count;
        assert(!display_fullscreen_set_mode(3) && !fullscreen_native && native_ends==1);
        bool left=false,firmware_after_leave=false;
        for (unsigned i=before;i<sequence_count;i++) {
            if (sequence[i]==12) left=true;
            if (sequence[i]==9) { assert(left); firmware_after_leave=true; }
        }
        assert(firmware_after_leave);
        entry_step_count=0;
        assert(!display_fullscreen_end() && !suspended && fbdev_get()->present);
        bool restored_by_firmware=false;
        for (unsigned i=0;i<entry_step_count;i++) {
            assert(strcmp(entry_steps[i],"native-restore"));
            if (!strcmp(entry_steps[i],"firmware-restore")) restored_by_firmware=true;
        }
        assert(restored_by_firmware && native_ends==1);
        assert(fbdev_get()->mode_id==desktop_mode.mode_id && fbdev_get()->pitch==desktop_mode.pitch);
    }
    fixture();dos_physical_fixture();is_supersavage=native_supported=ddx_fixture=true;
    for (unsigned cycle=0;cycle<3;cycle++) {
        /* A text guest on the DDX desktop: the video BIOS owns text modes;
         * the DDX never began a head, so none is left owned. */
        assert(!display_fullscreen_begin(3) && !fullscreen_native && !native_begins);
        entry_step_count=0;
        assert(!display_fullscreen_end() && !suspended && fbdev_get()->present && !native_begins);
        bool firmware_restore=false;
        for (unsigned i=0;i<entry_step_count;i++) if (!strcmp(entry_steps[i],"firmware-restore")) firmware_restore=true;
        assert(firmware_restore);
        g_ticks+=16; display_frame_complete(fbdev_get()->generation,false); /* the desktop repainted */
    }
    /* A broker that does not answer within its bound (biosvm returns
     * -ETIMEDOUT, logged there) is a failed primary restore: the fallback
     * runs and the return completes with a result instead of waiting. */
    fixture();dos_physical_fixture();is_supersavage=native_supported=ddx_fixture=true;
    assert(!display_fullscreen_begin(0x101) && !display_fullscreen_set_mode(3) && !fullscreen_native);
    fs_end_error=-ETIMEDOUT;
    assert(!display_fullscreen_end() && !fullscreen_display && !switching && !suspended && fbdev_get()->present);
    puts("PASS fx-q3lease DOS return on a DDX desktop: LeaveVT before firmware, VESA 103h/text guests repeated, named restore owner, bounded broker fallback");
    fixture();dos_physical_fixture();is_supersavage=native_supported=true;
    assert(!display_fullscreen_begin(0x13) && fullscreen_native);
    struct fb_device original=previous;
    assert(!display_fullscreen_vbe_prepare(0x13) && !fullscreen_native && native_ends==1);
    struct biosvm_regs query={.eax=0x4F01,.ecx=0x101};uint8_t info[256];
    assert(!display_fullscreen_vbe(&query,info,sizeof(info)) && (uint16_t)query.eax==0x004F);
    assert(!memcmp(&previous,&original,sizeof(original)) && suspended);
    assert(!display_fullscreen_end() && fbdev_get()->present && !suspended);

    for (unsigned native=0;native<2;native++) {
        fixture();dos_physical_fixture(); is_supersavage=native_supported=native!=0;
        assert(!display_fullscreen_begin(0x13));
        struct fb_device snapshot=previous;
        unsigned ends=native_ends,stops=accel_stops,sets=native_mode_sets;
        const uint16_t chain[]={0x101,0x13,0x101,3};
        for (unsigned i=0;i<ARRAY_SIZE(chain);i++) {
            assert(!display_fullscreen_set_mode(chain[i]));
            assert(fullscreen_display && suspended && !fbdev_get()->present);
            assert(!memcmp(&previous,&snapshot,sizeof(snapshot)));
            assert(native_ends==ends+(native ? 1u : 0u) && accel_stops==stops && !awaiting_frame);
        }
        if (native) assert(native_mode_sets==sets);
        assert(!display_fullscreen_end() && fbdev_get()->present && !suspended);
    }
    fixture();dos_physical_fixture(); assert(!display_fullscreen_begin(0x13));
    fs_begin_failure=true;
    assert(display_fullscreen_set_mode(0x101)==-EIO && fullscreen_display && suspended);
    fs_begin_failure=false; assert(!display_fullscreen_end());
    puts("PASS fx-dosfsmode display: firmware/native mode chains keep desktop snapshot, suspension and lease; only explicit end restores");
}
static void banked_lease_tests(void)
{
    const uint16_t modes[]={0x101,0x103,0x111,0x114};
    for (unsigned i=0;i<ARRAY_SIZE(modes);i++) {
        fixture();dos_physical_fixture();firmware_banked=true;
        for (unsigned j=0;j<g_boot.display.mode_count;j++) g_boot.display.modes[j].linear=0;
        /* A RAM-backed desktop; its mapping must never be revoked as MMIO. */
        device.windowed=true;window_base=device.mapped;window_phys=device.phys;window_bytes=device.size;
        struct fb_device saved=device;
        assert(display_fullscreen_supported(modes[i]) && !display_fullscreen_begin(modes[i]));
        assert(fullscreen_banked && banked_writes==1 && suspended);
        struct display_lfb lfb;
        assert(!display_fullscreen_lfb(&lfb) && !lfb.physical && !lfb.mapped && lfb.bytes==DOS_VBE_BYTES);
        uint8_t bytes[4096];memset(bytes,0x3c,sizeof(bytes));
        assert(!display_fullscreen_write(65536-128,bytes,sizeof(bytes)));
        assert(!memcmp(firmware_window+65536-128,bytes,sizeof(bytes)));
        assert(!display_fullscreen_write(lfb.bytes-1,bytes,1));
        assert(display_fullscreen_write(lfb.bytes,bytes,1)==-EINVAL);
        assert(display_fullscreen_write(UINT32_MAX,bytes,2)==-EINVAL);
        assert(display_fullscreen_write(0,NULL,1)==-EINVAL);
        banked_write_error=-EIO;assert(display_fullscreen_write(0,bytes,1)==-EIO);banked_write_error=0;
        assert(!display_fullscreen_set_mode(modes[(i+1)%ARRAY_SIZE(modes)]) && fullscreen_banked);
        assert(!display_fullscreen_set_mode(0x13) && !fullscreen_banked);
        assert(display_fullscreen_lfb(&lfb)==-EOPNOTSUPP);
        assert(!display_fullscreen_set_mode(modes[i]) && fullscreen_banked);
        assert(!display_fullscreen_end() && !fullscreen_banked && !suspended);
        assert(fbdev_get()->windowed && fbdev_get()->mapped==saved.mapped && fbdev_get()->phys==saved.phys);
        assert(!display_fullscreen_active() && display_fullscreen_write(0,bytes,1)==-EIO);
    }
    for (unsigned bad=6;bad<=8;bad++) {
        fixture();dos_physical_fixture();firmware_banked=true;firmware_bad_layout=bad;
        for (unsigned j=0;j<g_boot.display.mode_count;j++) g_boot.display.modes[j].linear=0;
        device.windowed=true;window_base=device.mapped;window_phys=device.phys;window_bytes=device.size;
        assert(display_fullscreen_begin(0x101)==DISPLAY_FULLSCREEN_WINDOWED && !fullscreen_display && !banked_writes);
    }
    puts("PASS banked DOS leases: 8/16-bit modes, metadata without LFB, clear, cross-bank/offscreen writes and bounds, failures, packed/VGA chains and RAM desktop restoration");
}
#ifndef DISPLAY_TEST_MAIN
#define DISPLAY_TEST_MAIN main
#endif
int DISPLAY_TEST_MAIN(int argc,char **argv)
{
    if (fbdev_buffers_reserve()) return 1;
    if(argc==2) {
        if(!strcmp(argv[1],"power-save")) { power_display_tests();power_kept_tests(); }
        else if(!strcmp(argv[1],"banked-lease"))banked_lease_tests();
        else {assert(!strcmp(argv[1],"rounded-refresh"));rounded_refresh_tests();}
        free(aperture);free(window);free(firmware_window);return 0;
    }
    fullscreen_mode_tests();
    rounded_refresh_tests();
    power_display_tests();
    power_kept_tests();
    panel_boot_sync_tests();
    panel_boot_sync_round2_tests();
    refresh_programming_tests();
    savage_revoke_tests();
    present_mode_tests();
    present_indexed_tests();
    screen_policy_test(); monitor_test();
    delegated_takeover_tests();
    native_upload_tests();
    refused_retry_tests();
    return_logging_tests();
    fixture(); assert(display_check_begin(0x111)==-EPERM && !switches);
    g_boot.flags|=CBI_F_HW_CHECK; check_boot=true;
    assert(!display_check_begin(0x111) && fbdev_get()->bpp==16);
    assert(watchdog && check_display && !switching);
    assert(!display_check_end() && fbdev_get()->mode_id==0x118 && fbdev_get()->bpp==32);
    assert(!check_display && !switching && !awaiting_frame);
    fixture(); g_boot.flags|=CBI_F_HW_CHECK; check_boot=true;
    g_boot.display.mode_count=3;
    g_boot.display.modes[2]=(struct ciuki_boot_display_mode){0x117,1024,768,16,2048,1,0};
    assert(!display_check_begin(0x117) && !display_check_sweep_begin());
    assert(fbdev_get()->width==1024 && fbdev_get()->height==768 && fbdev_get()->pitch==2048 && fbdev_get()->bpp==16);
    display_check_sweep_end(true);
    assert(!display_check_end() && fbdev_get()->mode_id==0x118 && fbdev_get()->pitch==4112 && fbdev_get()->bpp==32);
    fixture(); g_boot.flags|=CBI_F_HW_CHECK; check_boot=true;
    fail_firmware=true;
    assert(display_check_begin(0x111)==-EIO && !check_display && fbdev_get()->present && switches==2);
    assert(fbdev_get()->mode_id==0x118 && !changing && !switching);
    fixture(); g_boot.flags|=CBI_F_HW_CHECK; check_boot=true;
    fail_firmware=fail_restore=true;
    assert(display_check_begin(0x111)==-EIO && !check_display && !fbdev_get()->present);
    unsigned attempts=switches;
    g_ticks+=10000; display_watchdog_poll(); assert(switches==attempts);
    fixture(); g_boot.flags|=CBI_F_HW_CHECK; check_boot=true;
    assert(!display_check_begin(0x111));
    g_ticks+=CHECK_MODE_MS-1; display_watchdog_poll(); assert(switches==1);
    g_ticks++; display_watchdog_poll();
    assert(switches==2 && !check_display && fbdev_get()->mode_id==0x118);
    assert(display_check_end()==-ETIMEDOUT && display_check_sweep_begin()==-ETIMEDOUT);
    display_watchdog_poll(); assert(switches==2);
    fixture(); g_boot.flags|=CBI_F_HW_CHECK; check_boot=true;
    assert(!display_check_begin(0x111) && !display_check_sweep_begin());
    g_ticks+=CHECK_MODE_MS; display_watchdog_poll();
    assert(switches==1 && check_sweeping && display_check_end()==-EBUSY);
    display_check_sweep_end(true);
    assert(switches==2 && !check_display && fbdev_get()->mode_id==0x118);
    assert(display_check_end()==-ETIMEDOUT);
    fixture(); g_boot.flags|=CBI_F_HW_CHECK; check_boot=true;
    assert(!display_check_begin(0x111) && !display_check_sweep_begin());
    display_check_sweep_end(false); g_ticks+=CHECK_MODE_MS;
    display_watchdog_poll(); assert(switches==1 && display_check_end()==-EIO);
    fixture(); g_boot.flags|=CBI_F_HW_CHECK; check_boot=true;
    assert(!display_check_begin(0x111)); fail_restore=true;
    g_ticks+=CHECK_MODE_MS; display_watchdog_poll(); attempts=switches;
    assert(!check_display && display_check_end()==-EIO);
    g_ticks+=CHECK_MODE_MS; display_watchdog_poll(); assert(switches==attempts);
    puts("PASS f1-69 display check watchdog: independent restore, late sweep refusal, lease pin, unsafe writer refusal, failed restore not retried");
    puts("PASS hardware display check: H-only access, no owner, 16bpp switch and verified original mode restore");
    worker_tests();
    native_desktop_tests();
    fullscreen_tests(); panel_firmware_tests(); query_tests(); detected_inventory_tests(); switch_tests(); watchdog_tests(); free(aperture); free(window); free(firmware_window);
    puts("display host tests: PASS"); return 0;
}

/* Cooperative scheduler boundary; this fixture runs on one host thread. */
#ifndef DISPLAY_PRESENT_MODE_TEST
void kpreempt_point(void) {}
#endif
