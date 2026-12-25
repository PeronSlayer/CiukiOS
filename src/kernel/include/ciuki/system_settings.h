/* G30B boot settings. Kernel-internal and shared with the native Control Panel;
 * no syscall/wire ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_SYSTEM_SETTINGS_H
#define CIUKI_SYSTEM_SETTINGS_H
#include <stdint.h>
#include "ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include <stddef.h>
#include <stdbool.h>
#include "../../../shared/native_locations.h"
#include "folder_path.h"
#define SYSTEM_HW_PATH "/system/HWPROF.CFG"
#define SYSTEM_PERF_PATH "/system/settings/performance.cfg"
struct system_perf {
    unsigned role;          /* 0 desktop, 1 mobile, 2 server */
    unsigned read_ahead;    /* 0 none, 1 16 KiB, 2 32 KiB, 3 64 KiB */
    unsigned graphics;      /* 0 none, 1 full (legacy), 2 most, 3 basic */
    unsigned vm;            /* 0 automatic, 1 manual, 2 disabled */
    unsigned min_kib, max_kib;
    unsigned swap_drive;    /* manual mode only: C: = 2, through Z: = 25 */
    unsigned disable_write_behind;
    unsigned removable_write_behind;
};
static inline struct system_perf system_perf_default(void)
{ return (struct system_perf){0, 3, 1, 0, 16384, 1048576, 2, 0, 0}; }
static inline unsigned system_graphics_position(unsigned value)
{ return value == 1 ? 3 : value == 2 ? 2 : value == 3 ? 1 : 0; }
static inline unsigned system_graphics_value(unsigned position)
{ return position == 3 ? 1 : position == 2 ? 2 : position == 1 ? 3 : 0; }
static inline bool system_perf_valid(const struct system_perf *p)
{
    return p->disable_write_behind<=1 && p->removable_write_behind<=1 && p->role <= 2 && p->read_ahead <= 3 && p->graphics <= 3 && p->vm <= 2 &&
        p->max_kib >= 4 && p->max_kib <= 1048576 && p->min_kib <= p->max_kib &&
        (p->min_kib + 3) / 4 <= p->max_kib / 4 && p->swap_drive>=2 && p->swap_drive<26;
}
static inline bool system_key(const char *s, size_t n, const char *key)
{
    size_t i = 0; while (key[i] && i < n && s[i] == key[i]) i++;
    return i == n && !key[i];
}
static inline bool system_uint(const char *s, size_t n, unsigned base, uint32_t *out)
{
    if (!n) return false;
    uint32_t v = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned c = (unsigned char)s[i], d = c >= '0' && c <= '9' ? c - '0' :
            c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 255;
        if (d >= base || v > (UINT32_MAX - d) / base) return false;
        v = v * base + d;
    }
    *out = v; return true;
}
static inline bool system_perf_parse(struct system_perf *out, const char *text, size_t bytes)
{
    struct system_perf p = system_perf_default(); unsigned seen = 0;
    for (size_t at = 0; at < bytes;) {
        size_t first = at; while (at < bytes && text[at] != '\n') at++;
        size_t end = at; if (at < bytes) at++;
        if (end > first && text[end - 1] == '\r') end--;
        if (end == first || text[first] == '#') continue;
        size_t eq = first; while (eq < end && text[eq] != '=') eq++;
        if (eq == end) return false;
        static const char *const keys[] = {"version", "role", "read_ahead", "graphics", "vm", "min_kib", "max_kib", "swap_drive", "min_mb", "max_mb", "disable_write_behind", "removable_write_behind"};
        unsigned k = 0; while (k < 12 && !system_key(text + first, eq - first, keys[k])) k++;
        if (k == 12) continue;
        uint32_t value;
        if ((seen & (1u << k)) || !system_uint(text + eq + 1, end - eq - 1, 10, &value)) return false;
        seen |= 1u << k;
        switch (k) {
        case 0: if (value != 1) return false; break;
        case 1: p.role = value; break;
        case 2: p.read_ahead = value; break;
        case 3: p.graphics = value; break;
        case 4: p.vm = value; break;
        case 5: p.min_kib = value; break;
        case 6: p.max_kib = value; break;
        case 7: p.swap_drive = value; break;
        case 10: p.disable_write_behind=value; break;
        case 11: p.removable_write_behind=value; break;
        case 8: case 9:
            if (value < 16 || value > 1024 || value % 16) return false;
            if (k == 8) p.min_kib = value * 1024; else p.max_kib = value * 1024;
            break;
        }
    }
    if (((seen & (1u << 5)) && (seen & (1u << 8))) ||
        ((seen & (1u << 6)) && (seen & (1u << 9)))) return false;
    if (!(seen & 1) || !system_perf_valid(&p)) return false;
    *out = p; return true;
}
struct vfs;
void system_settings_load(struct vfs *);
void system_profile_select(unsigned);
void system_boot_hw_copy(const char *, size_t, unsigned);
unsigned system_profile_index(void);
void system_hw_parse(const char *, size_t, unsigned selected);
bool system_device_allowed(uint32_t, const char *driver);
const struct system_perf *system_performance(void);
/* Standalone driver/cache harnesses omit the boot settings module. */
#pragma weak system_boot_hw_copy
#pragma weak system_profile_select
#pragma weak system_profile_index
#pragma weak system_settings_load
#pragma weak system_device_allowed
#pragma weak system_performance
/* fx-ota ssh: `ssh=1` in trial.cfg (parsed by system_ssh_parse) or the
 * `ssh=1` boot option; PID 1 starts /System/Services/sshd only when true. */
bool system_ssh_enabled(void);
/* trial.cfg grammar (update lane 6.1): one key=value per line, LF or CRLF,
 * '#'/';' comments, blanks around the line tolerated; only `ssh=1` enables
 * the service (`ssh=0`, a missing key or any other value leaves it off). */
static inline bool system_ssh_parse(const char *input, size_t size)
{
    for (size_t at = 0; at < size;) {
        size_t first = at; while (at < size && input[at] != '\n') at++;
        size_t n = at - first; if (at < size) at++;
        const char *p = input + first;
        while (n && (p[n - 1] == '\r' || p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
        while (n && (p[0] == ' ' || p[0] == '\t')) { p++; n--; }
        if (n == 5 && p[0] == 's' && p[1] == 's' && p[2] == 'h' && p[3] == '=' && p[4] == '1') return true;
    }
    return false;
}
/* fx-agpport: the hardware-path switches of the 3D driver work, read at
 * boot from display3d.cfg in the machine settings folder (as
 * performance.cfg and trial.cfg; its own file, because trial.cfg accepts
 * only the update lane's keys). Grammar of trial.cfg: one key=value per line,
 * LF or CRLF, '#'/';' comments, blanks around a line tolerated. Keys:
 *   agp=auto|0|1         family default / PCI GART / AGP
 *   present_overlap=0|1  3D presentation with one frame in flight
 *   shadow=auto|0|1      fx-q3cpu round 6: the Savage shadow status page,
 *                        X.Org's Option "ShadowStatus" (xf86-video-savage
 *                        2.3.9 savage_driver.c 302, 1363-1371): auto (the
 *                        key absent, as the option unset) enables it for
 *                        direct rendering (savage_dri.c 649-654), 0 forces it
 *                        off (ForceShadowStatus with ShadowStatus off), 1
 *                        forces it on; round 7: 1 also gives the 2D engine
 *                        X's non-DRI status area (ConfigShadowStatus,
 *                        SavageInitShadowStatus savage_driver.c 3192-3219)
 *                        for the desktop's waits (s3savage/owner.c).
 *   agp_rate=auto|1x     fx-i740 round 5: Intel's Force1XRate (vgartd.vxd
 *                        registry value, default 0; V:301458..30169F): auto
 *                        lets a family pick the fastest rate the bridge and
 *                        the device share (the Intel740 2x as VGARTD), 1x
 *                        forces 1x where a board fails at 2x. Omitted by the
 *                        writers when auto, as shadow.
 *   panel=expand|center  fx-hlshell: a full-screen mode smaller than the flat
 *                        panel. expand (the default, the key absent) stretches
 *                        it over the panel as far as the panel logic allows,
 *                        as the Windows 98 S3 driver does by default (the S3
 *                        driver's Center/Expand choice, registry value
 *                        PanelCenterExpandMode in IBM's SSAV1014.INF; ThinkPad
 *                        Fn+F8); center keeps the mode 1:1 in the middle of the
 *                        panel. Omitted by the writers when expand.
 * agp defaults to auto: each family's own default (system_agp_family below;
 * the R300/R4xx module and the Intel740 on, Savage and the other classic
 * Mesa clients off),
 * present_overlap to 0, shadow to auto. An unknown key or
 * another value makes the whole file invalid: every switch keeps its
 * default. With agp/present_overlap at 0 the code path is the one before
 * fx-agpport (no bridge is ever programmed; the presentation drains). The
 * writers omit shadow=auto, so a file that sets only the first two keys
 * stays valid for kernels that predate the third.
 * Weak: fixtures without system_settings.c read agp/present_overlap as off
 * and shadow as auto. */
#define SYSTEM_DISPLAY3D_FILE "display3d.cfg"
#define SYSTEM_SHADOW_OFF 0u
#define SYSTEM_SHADOW_ON 1u
#define SYSTEM_SHADOW_AUTO 2u
#define SYSTEM_AGP_OFF 0u
#define SYSTEM_AGP_ON 1u
#define SYSTEM_AGP_AUTO 2u
#define SYSTEM_AGP_RATE_AUTO 0u   /* zero: positional initialisers of the first three keys keep auto */
#define SYSTEM_AGP_RATE_1X 1u
#define SYSTEM_PANEL_EXPAND 0u    /* zero: positional initialisers of the first four keys keep expand */
#define SYSTEM_PANEL_CENTER 1u
struct system_display3d { unsigned agp; bool present_overlap; unsigned shadow; unsigned agp_rate; unsigned panel; };
static inline struct system_display3d system_display3d_default(void)
{ return (struct system_display3d){SYSTEM_AGP_AUTO, false, SYSTEM_SHADOW_AUTO, SYSTEM_AGP_RATE_AUTO, SYSTEM_PANEL_EXPAND}; }
static inline const char *system_panel_name(unsigned panel) { return panel == SYSTEM_PANEL_CENTER ? "center" : "expand"; }
static inline const char *system_agp_rate_name(unsigned rate) { return rate == SYSTEM_AGP_RATE_1X ? "1x" : "auto"; }
static inline const char *system_agp_name(unsigned agp)
{ return agp == SYSTEM_AGP_OFF ? "0" : agp == SYSTEM_AGP_ON ? "1" : "auto"; }
static inline const char *system_shadow_name(unsigned shadow)
{ return shadow == SYSTEM_SHADOW_OFF ? "0" : shadow == SYSTEM_SHADOW_ON ? "1" : "auto"; }
/* One-shot diagnostic capture, bounded independently of acceleration policy. */
#define SYSTEM_CAPTURE_FRAMES_MAX 120u
static inline bool system_capture_value(const char *v,size_t n,unsigned *out)
{
    unsigned value=0;
    if (!n || n>3) return false;
    for (size_t i=0;i<n;i++) {
        if (v[i]<'0' || v[i]>'9') return false;
        value=value*10u+(unsigned)(v[i]-'0');
    }
    if (value>SYSTEM_CAPTURE_FRAMES_MAX) return false;
    *out=value; return true;
}
static inline unsigned system_capture_request(const char *text,size_t size)
{
    unsigned frames=0;
    for (size_t at=0;at<size;) {
        size_t first=at;while (at<size && text[at]!='\n') at++;
        size_t n=at-first;if (at<size) at++;
        const char *p=text+first;
        while (n && (*p==' ' || *p=='\t')) {p++;n--;}
        while (n && (p[n-1]=='\r' || p[n-1]==' ' || p[n-1]=='\t')) n--;
        if (n>=8 && system_key(p,8,"capture=") && !system_capture_value(p+8,n-8,&frames)) return 0;
    }
    return frames;
}
CKM_EXPORT unsigned system_capture_frames(void) __attribute__((weak));
static inline bool system_display3d_parse(const char *input, size_t size, struct system_display3d *out)
{
    struct system_display3d d = system_display3d_default();
    for (size_t at = 0; at < size;) {
        size_t first = at; while (at < size && input[at] != '\n') at++;
        size_t n = at - first; if (at < size) at++;
        const char *p = input + first;
        while (n && (p[n - 1] == '\r' || p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
        while (n && (p[0] == ' ' || p[0] == '\t')) { p++; n--; }
        if (!n || p[0] == '#' || p[0] == ';') continue;
        size_t eq = 0; while (eq < n && p[eq] != '=') eq++;
        if (eq == n) return false;
        const char *v = p + eq + 1; size_t vn = n - eq - 1;
        if (system_key(p, eq, "capture")) {
            unsigned frames;
            if (!system_capture_value(v,vn,&frames)) return false;
            continue;
        }
        if (system_key(p, eq, "shadow")) {
            if (system_key(v, vn, "auto")) d.shadow = SYSTEM_SHADOW_AUTO;
            else if (system_key(v, vn, "0")) d.shadow = SYSTEM_SHADOW_OFF;
            else if (system_key(v, vn, "1")) d.shadow = SYSTEM_SHADOW_ON;
            else return false;
            continue;
        }
        if (system_key(p, eq, "agp_rate")) {
            if (system_key(v, vn, "auto")) d.agp_rate = SYSTEM_AGP_RATE_AUTO;
            else if (system_key(v, vn, "1x")) d.agp_rate = SYSTEM_AGP_RATE_1X;
            else return false;
            continue;
        }
        if (system_key(p, eq, "panel")) {
            if (system_key(v, vn, "expand")) d.panel = SYSTEM_PANEL_EXPAND;
            else if (system_key(v, vn, "center")) d.panel = SYSTEM_PANEL_CENTER;
            else return false;
            continue;
        }
        if (system_key(p, eq, "agp") && system_key(v, vn, "auto")) {
            d.agp = SYSTEM_AGP_AUTO;
            continue;
        }
        if (vn != 1 || (v[0] != '0' && v[0] != '1')) return false;
        bool on = v[0] == '1';
        if (system_key(p, eq, "agp")) d.agp = on;
        else if (system_key(p, eq, "present_overlap")) d.present_overlap = on;
        else return false;
    }
    *out = d; return true;
}
/* The file text the writers produce: an optional comment line, agp and
 * present_overlap, and shadow and agp_rate only when they are not auto (see
 * above). LF or CRLF line ends. The length, or 0 if out is too small. */
static inline size_t system_display3d_format(const struct system_display3d *d, const char *comment, bool crlf,
                                             char *out, size_t size)
{
    const char *eol = crlf ? "\r\n" : "\n";
    const char *parts[] = {comment ? "# " : "", comment ? comment : "", comment ? eol : "",
        "agp=", system_agp_name(d->agp), eol, "present_overlap=", d->present_overlap ? "1" : "0", eol,
        d->shadow != SYSTEM_SHADOW_AUTO ? "shadow=" : "", d->shadow != SYSTEM_SHADOW_AUTO ? system_shadow_name(d->shadow) : "",
        d->shadow != SYSTEM_SHADOW_AUTO ? eol : "",
        d->agp_rate != SYSTEM_AGP_RATE_AUTO ? "agp_rate=" : "", d->agp_rate != SYSTEM_AGP_RATE_AUTO ? system_agp_rate_name(d->agp_rate) : "",
        d->agp_rate != SYSTEM_AGP_RATE_AUTO ? eol : "",
        d->panel != SYSTEM_PANEL_EXPAND ? "panel=" : "", d->panel != SYSTEM_PANEL_EXPAND ? system_panel_name(d->panel) : "",
        d->panel != SYSTEM_PANEL_EXPAND ? eol : ""};
    size_t at = 0;
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++)
        for (const char *c = parts[i]; *c; c++) { if (at + 1 >= size) { if (size) out[0] = 0; return 0; } out[at++] = *c; }
    if (!size) return 0;
    out[at] = 0; return at;
}
/* fx-hangdiag2: the hang detectors' machine switches (core/hangdiag.c), read
 * at boot from watchdog.cfg in the machine settings folder (as display3d.cfg,
 * system_settings_path below), with trial.cfg's line grammar; written by the
 * terminal's WATCHDOG through SYSTEM SETTING 12. The loader accepts no
 * BOOT.CFG token for them (lead decision 2026-11-22: watchdog.cfg is the
 * interface). Keys:
 *   tco=0|1    0: never arm the ICH TCO reset; 1: arm it on every iTCO v1
 *              bridge, also those whose datasheet was not checked here
 *   nmi=0|1    0: no NMI hard-lockup detector and no NMI_NOW self-test
 *   lapic=0|1  1: enable a local APIC the BIOS left off (Linux "lapic")
 * A missing key keeps the default (SYSTEM_WD_DEFAULT): the TCO on qualified
 * chipsets only, the NMI detector where the firmware runs the local APIC, no
 * lapic. An unknown key or a value other than 0/1 makes the whole file
 * invalid: every switch keeps its default. */
#define SYSTEM_WATCHDOG_FILE "watchdog.cfg"
#define SYSTEM_WD_DEFAULT (-1)
struct system_watchdog { int8_t tco, nmi, lapic; };
static inline bool system_watchdog_parse(const char *input, size_t size, struct system_watchdog *out)
{
    struct system_watchdog w = {SYSTEM_WD_DEFAULT, SYSTEM_WD_DEFAULT, SYSTEM_WD_DEFAULT};
    for (size_t at = 0; at < size;) {
        size_t first = at; while (at < size && input[at] != '\n') at++;
        size_t n = at - first; if (at < size) at++;
        const char *p = input + first;
        while (n && (p[n - 1] == '\r' || p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
        while (n && (p[0] == ' ' || p[0] == '\t')) { p++; n--; }
        if (!n || p[0] == '#' || p[0] == ';') continue;
        size_t eq = 0; while (eq < n && p[eq] != '=') eq++;
        if (eq + 2 != n || (p[n - 1] != '0' && p[n - 1] != '1')) return false;
        int8_t on = p[n - 1] == '1';
        if (system_key(p, eq, "tco")) w.tco = on;
        else if (system_key(p, eq, "nmi")) w.nmi = on;
        else if (system_key(p, eq, "lapic")) w.lapic = on;
        else return false;
    }
    *out = w; return true;
}
const struct system_watchdog *system_watchdog_settings(void) __attribute__((weak));
/* fx-cardbus round 2: Windows 98's PC Card Global Settings, "Card services
 * shared memory" (RK wrkc24_4 "To change the memory window for a PC Card
 * device": Automatic Selection off, a Start address, restart), read at boot
 * from pccard.cfg in the machine settings folder (as watchdog.cfg) and
 * applied by pcmcia-socket-startup (drivers/pcmcia/pccard.c: the memory
 * ranges written to each socket's available_resources_mem); written by
 * Control Panel's PC Card page through SYSTEM SETTING 13. trial.cfg's line
 * grammar, one key:
 *   memory=auto             Automatic selection: pcmciautils config.opts
 *   memory=0xSTART-0xEND    the only memory Card Services uses: START and
 *                           END+1 on 4 KiB boundaries, at least 4 KiB (one
 *                           yenta map), START at or above 0xc0000
 * A missing file or key is automatic; any other key or value makes the
 * whole file invalid (automatic). */
#define SYSTEM_PCCARD_FILE "pccard.cfg"
struct system_pccard { bool manual; uint32_t start, end; };
static inline bool system_pccard_window_valid(uint32_t start, uint32_t end)
{
    return start >= 0xc0000u && end > start && !(start & 0xfffu) && (end & 0xfffu) == 0xfffu && end - start >= 0xfffu;
}
static inline bool system_pccard_parse(const char *input, size_t size, struct system_pccard *out)
{
    struct system_pccard c = { false, 0, 0 };
    bool seen = false;
    for (size_t at = 0; at < size;) {
        size_t first = at; while (at < size && input[at] != '\n') at++;
        size_t n = at - first; if (at < size) at++;
        const char *p = input + first;
        while (n && (p[n - 1] == '\r' || p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
        while (n && (p[0] == ' ' || p[0] == '\t')) { p++; n--; }
        if (!n || p[0] == '#' || p[0] == ';') continue;
        size_t eq = 0; while (eq < n && p[eq] != '=') eq++;
        if (eq == n || !system_key(p, eq, "memory") || seen) return false;
        seen = true;
        const char *v = p + eq + 1; size_t vn = n - eq - 1;
        if (vn == 4 && system_key(v, 4, "auto")) { c.manual = false; continue; }
        size_t dash = 0; while (dash < vn && v[dash] != '-') dash++;
        if (dash < 3 || dash + 3 >= vn || v[0] != '0' || (v[1] != 'x' && v[1] != 'X') ||
            v[dash + 1] != '0' || (v[dash + 2] != 'x' && v[dash + 2] != 'X')) return false;
        uint32_t a, b;
        if (!system_uint(v + 2, dash - 2, 16, &a) || !system_uint(v + dash + 3, vn - dash - 3, 16, &b) ||
            !system_pccard_window_valid(a, b)) return false;
        c.manual = true; c.start = a; c.end = b;
    }
    *out = c; return true;
}
const struct system_pccard *system_pccard_settings(void) __attribute__((weak));
CKM_EXPORT bool system_agp_enabled(void) __attribute__((weak));
CKM_EXPORT unsigned system_agp_setting(void) __attribute__((weak));
CKM_EXPORT bool system_present_overlap_enabled(void) __attribute__((weak));
CKM_EXPORT unsigned system_shadow_setting(void) __attribute__((weak));
CKM_EXPORT unsigned system_agp_rate_setting(void) __attribute__((weak));
CKM_EXPORT unsigned system_panel_setting(void) __attribute__((weak)); /* fx-hlshell */
static inline bool system_agp_switch(void) { return system_agp_enabled && system_agp_enabled(); }
static inline unsigned system_agp_mode(void)
{ return system_agp_setting ? system_agp_setting() : SYSTEM_AGP_AUTO; }
/* fx-i740 round 4 (lead decision 2026-11-28, R300 design D27's tri-state):
 * the agp switch of a family that states its default. 1 is on and 0 off for
 * every family; auto (the default) is family_default. The Intel740 passes true
 * (Intel's driver textures only from AGP memory); system_agp_switch() above is
 * the same switch with the default off (Savage). */
static inline bool system_agp_family(bool family_default)
{
    unsigned mode = system_agp_mode();
    return mode == SYSTEM_AGP_ON || (mode == SYSTEM_AGP_AUTO && family_default);
}
/* fx-i740 round 5: agp_rate=1x (Intel's Force1XRate); auto, the default and
 * the value of fixtures without system_settings.c, forces nothing. */
static inline bool system_agp_force_1x(void)
{ return system_agp_rate_setting && system_agp_rate_setting() == SYSTEM_AGP_RATE_1X; }
static inline bool system_present_overlap_switch(void)
{ return system_present_overlap_enabled && system_present_overlap_enabled(); }
static inline unsigned system_shadow_switch(void)
{ return system_shadow_setting ? system_shadow_setting() : SYSTEM_SHADOW_AUTO; }
/* fx-hlshell: panel=center keeps a smaller full-screen mode 1:1 in the
 * middle of a flat panel; expand (the default, and the value of fixtures
 * without system_settings.c) stretches it over the panel. */
static inline bool system_panel_center_switch(void)
{ return system_panel_setting && system_panel_setting() == SYSTEM_PANEL_CENTER; }
/* fx-q3cpu round 6 (lead decision 2026-11-22 01:58 item 3): a machine
 * settings file by the SETTINGS folder ID (config/native-layout-folders.json
 * id 50: /CiukiOS/System/Settings on a native layout, the compatibility
 * folder /System/Settings otherwise), the folder system_settings.c reads
 * display3d.cfg, performance.cfg and trial.cfg from. fx-folderids: the
 * resolution is the kernel's general folder_path (ciuki/folder_path.h),
 * which every machine folder uses; this is its SETTINGS shorthand.
 * drive: "C:" or "" (for a caller that prefixes the drive itself). false,
 * with out empty, if it does not fit. */
#define SYSTEM_SETTINGS_FOLDER_ID FOLDER_ID_SETTINGS
static inline bool system_settings_path(char *out, size_t size, const char *drive, const char *leaf)
{ return folder_path(out, size, drive, SYSTEM_SETTINGS_FOLDER_ID, leaf); }
static inline bool system_admit(uint32_t id, const char *driver)
{ return !system_device_allowed || system_device_allowed(id, driver); }
static inline uint32_t system_pci_id(unsigned bus, unsigned dev, unsigned fn)
{ return 0x10000u | (bus << 8) | (dev << 3) | fn; }
#endif
