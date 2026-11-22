/* G30B boot settings. Kernel-internal and shared with the native Control Panel;
 * no syscall/wire ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_SYSTEM_SETTINGS_H
#define CIUKI_SYSTEM_SETTINGS_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#define SYSTEM_HW_PATH "/system/HWPROF.CFG"
#define SYSTEM_PERF_PATH "/system/settings/performance.cfg"
struct system_perf {
    unsigned role;          /* 0 desktop, 1 mobile, 2 server */
    unsigned read_ahead;    /* 0 none, 1 16 KiB, 2 32 KiB, 3 64 KiB */
    unsigned graphics;      /* 0 none, 1 full (legacy), 2 most, 3 basic */
    unsigned vm;            /* 0 automatic, 1 manual, 2 disabled */
    unsigned min_kib, max_kib;
    unsigned swap_drive;    /* manual mode only: C: = 2, through Z: = 25 */
};
static inline struct system_perf system_perf_default(void)
{ return (struct system_perf){0, 3, 1, 0, 16384, 1048576, 2}; }
static inline unsigned system_graphics_position(unsigned value)
{ return value == 1 ? 3 : value == 2 ? 2 : value == 3 ? 1 : 0; }
static inline unsigned system_graphics_value(unsigned position)
{ return position == 3 ? 1 : position == 2 ? 2 : position == 1 ? 3 : 0; }
static inline bool system_perf_valid(const struct system_perf *p)
{
    return p->role <= 2 && p->read_ahead <= 3 && p->graphics <= 3 && p->vm <= 2 &&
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
        static const char *const keys[] = {"version", "role", "read_ahead", "graphics", "vm", "min_kib", "max_kib", "swap_drive", "min_mb", "max_mb"};
        unsigned k = 0; while (k < 10 && !system_key(text + first, eq - first, keys[k])) k++;
        if (k == 10) continue;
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
/* fx-agpport: the two hardware-path switches of the 3D driver work, read at
 * boot from C:\SYSTEM\SETTINGS\display3d.cfg (the machine settings folder,
 * as performance.cfg and trial.cfg; its own file, because trial.cfg accepts
 * only the update lane's keys). Grammar of trial.cfg: one key=value per line,
 * LF or CRLF, '#'/';' comments, blanks around a line tolerated. Keys:
 *   agp=0|1              AGP GART bring-up and the Mesa AGP texture heap
 *   present_overlap=0|1  3D presentation with one frame in flight
 * Both default to 0. An unknown key or a value other than 0/1 makes the whole
 * file invalid: both stay 0. With a switch at 0 the code path is the one
 * before fx-agpport (no bridge is ever programmed; the presentation drains).
 * Weak: fixtures without system_settings.c read both as off. */
#define SYSTEM_DISPLAY3D_FILE "display3d.cfg"
struct system_display3d { bool agp, present_overlap; };
static inline bool system_display3d_parse(const char *input, size_t size, struct system_display3d *out)
{
    struct system_display3d d = {false, false};
    for (size_t at = 0; at < size;) {
        size_t first = at; while (at < size && input[at] != '\n') at++;
        size_t n = at - first; if (at < size) at++;
        const char *p = input + first;
        while (n && (p[n - 1] == '\r' || p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
        while (n && (p[0] == ' ' || p[0] == '\t')) { p++; n--; }
        if (!n || p[0] == '#' || p[0] == ';') continue;
        size_t eq = 0; while (eq < n && p[eq] != '=') eq++;
        if (eq + 2 != n || (p[n - 1] != '0' && p[n - 1] != '1')) return false;
        bool on = p[n - 1] == '1';
        if (system_key(p, eq, "agp")) d.agp = on;
        else if (system_key(p, eq, "present_overlap")) d.present_overlap = on;
        else return false;
    }
    *out = d; return true;
}
/* fx-hangdiag2: the hang detectors' machine switches (core/hangdiag.c), read
 * at boot from C:\SYSTEM\SETTINGS\watchdog.cfg with display3d.cfg's
 * grammar; written by the terminal's WATCHDOG through SYSTEM SETTING 12. The
 * loader accepts no BOOT.CFG token for them. Keys:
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
bool system_agp_enabled(void) __attribute__((weak));
bool system_present_overlap_enabled(void) __attribute__((weak));
static inline bool system_agp_switch(void) { return system_agp_enabled && system_agp_enabled(); }
static inline bool system_present_overlap_switch(void)
{ return system_present_overlap_enabled && system_present_overlap_enabled(); }
static inline bool system_admit(uint32_t id, const char *driver)
{ return !system_device_allowed || system_device_allowed(id, driver); }
static inline uint32_t system_pci_id(unsigned bus, unsigned dev, unsigned fn)
{ return 0x10000u | (bus << 8) | (dev << 3) | fn; }
#endif
