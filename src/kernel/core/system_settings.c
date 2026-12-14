/* G30B: consume settings before optional drivers and the pager start.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/system_settings.h>
#include <ciuki/setup_mode.h>
#include "../fs/vfs_table_pages.h" /* fx-bootmap: tables outside the boot map */
/* Host fixtures link this file without the kernel's boot record. */
extern struct ciuki_boot_info g_boot __attribute__((weak));
static struct system_perf performance = {0, 3, 1, 0, 16384, 1048576, 2, 0, 0};
static struct { uint32_t id; bool disabled; char driver[32]; } choices[32];
static unsigned choice_count, boot_profile;
static bool boot_choices;
void system_profile_select(unsigned index) { if (index < 8) boot_profile = index; }
unsigned system_profile_index(void) { return boot_profile; }
/* fx-bootmap: the settings file text is a NORMAL page run for the duration
 * of system_settings_load (with its VFS table); never boot-map image storage. */
#define SETTINGS_TEXT_BYTES 24576u
static char *text;
/* fx-ota ssh: `ssh=1` in C:\SYSTEM\SETTINGS\trial.cfg (the update lane's trial
 * file; other keys are ignored here) or the `ssh=1` boot option. */
static bool ssh_enabled;
bool system_ssh_enabled(void) { return ssh_enabled; }
/* display3d.cfg switches: AGP follows each family's automatic policy,
 * present_overlap defaults off, shadow auto. */
static struct system_display3d display3d = {SYSTEM_AGP_AUTO, false, SYSTEM_SHADOW_AUTO, SYSTEM_AGP_RATE_AUTO, SYSTEM_PANEL_EXPAND};
static unsigned capture_frames;
unsigned system_capture_frames(void) { return capture_frames; }
bool system_agp_enabled(void) { return display3d.agp == SYSTEM_AGP_ON; }
unsigned system_agp_setting(void) { return display3d.agp; }
bool system_present_overlap_enabled(void) { return display3d.present_overlap; }
unsigned system_shadow_setting(void) { return display3d.shadow; }
unsigned system_agp_rate_setting(void) { return display3d.agp_rate; }
unsigned system_panel_setting(void) { return display3d.panel; } /* fx-hlshell: display3d.cfg panel= */
/* fx-hangdiag2: watchdog.cfg switches (system_settings.h), defaults until read. */
static struct system_watchdog watchdog = {SYSTEM_WD_DEFAULT, SYSTEM_WD_DEFAULT, SYSTEM_WD_DEFAULT};
const struct system_watchdog *system_watchdog_settings(void) { return &watchdog; }
/* fx-cardbus round 2: pccard.cfg (system_settings.h), automatic until read. */
static struct system_pccard pccard;
const struct system_pccard *system_pccard_settings(void) { return &pccard; }
static const char *wd_value(int8_t v) { return v == SYSTEM_WD_DEFAULT ? "default" : v ? "1" : "0"; }
static struct vfs_table *table;
const struct system_perf *system_performance(void) { return &performance; }
void system_hw_parse(const char *input, size_t size, unsigned selected)
{
    choice_count = 0;
    for (size_t at = 0; at < size;) {
        size_t first = at; while (at < size && input[at] != '\n') at++;
        size_t n = at - first; if (at < size) at++;
        const char *p = input + first;
        if (n < 12 || p[0] != (char)('0' + selected) || p[1] != ':' || memcmp(p + 2, "device=", 7)) continue;
        p += 9; n -= 9;
        size_t idlen = 0; while (idlen < n && p[idlen] != ' ') idlen++;
        uint32_t id;
        if (!system_uint(p, idlen, 16, &id) || idlen == n) continue;
        p += idlen; n -= idlen;
        if (n < 30 || memcmp(p, " disabled=", 10) || p[10] < '0' || p[10] > '1' ||
            memcmp(p + 11, " removed=", 9) || p[20] < '0' || p[20] > '1' || memcmp(p + 21, " driver=", 8)) continue;
        bool disabled = p[10] == '1'; p += 29; n -= 29;
        if (n && p[n - 1] == '\r') n--;
        if (!n || n >= 32 || choice_count == 32) continue;
        bool valid = true;
        for (size_t i = 0; i < n; i++) if (!((p[i] >= 'a' && p[i] <= 'z') || (p[i] >= 'A' && p[i] <= 'Z') ||
            (p[i] >= '0' && p[i] <= '9') || p[i] == '_' || p[i] == '-' || p[i] == '.')) valid = false;
        if (!valid) continue;
        bool duplicate = false; for (unsigned i = 0; i < choice_count; i++) if (choices[i].id == id) duplicate = true;
        if (duplicate) continue;
        choices[choice_count].id = id; choices[choice_count].disabled = disabled;
        if (!(n == 1 && p[0] == '-')) { memcpy(choices[choice_count].driver, p, n); choices[choice_count].driver[n] = 0; }
        else choices[choice_count].driver[0] = 0;
        choice_count++;
    }
}
void system_boot_hw_copy(const char *input, size_t size, unsigned selected)
{
    if (size >= SETTINGS_TEXT_BYTES || selected >= 8) return;
    system_profile_select(selected); system_hw_parse(input, size, selected); boot_choices = true;
}
static bool same_driver(const char *a, const char *b)
{
    for (unsigned i=0;i<32;i++) {
        unsigned x=(unsigned char)a[i], y=(unsigned char)b[i];
        if (x>='A' && x<='Z') x+=32;
        if (y>='A' && y<='Z') y+=32;
        if (x!=y) return false;
        if (!x) return true;
    }
    return false;
}
bool system_device_allowed(uint32_t id, const char *driver)
{
    /* Safe Mode recovers even a boot-critical device disabled in a profile. */
    if (&g_boot && (g_boot.flags & CBI_F_SAFE_MODE)) return true;
    for (unsigned i = 0; i < choice_count; i++) if (choices[i].id == id) {
        if (choices[i].disabled) return false;
        if (driver && choices[i].driver[0] && !same_driver(driver, choices[i].driver)) return false;
    }
    return true;
}
static int read_setting(const char *path)
{
    int fd = vfs_open(table, path, VFS_READ, VFS_DENY_NONE, 0);
    if (fd < 0) return fd;
    size_t n = 0;
    int e = vfs_read(table, fd, text, SETTINGS_TEXT_BYTES, &n);
    vfs_close(table, fd);
    if (e || n >= SETTINGS_TEXT_BYTES) return -FS_EIO;
    return (int)n;
}
/* img53L: the machine settings folder at this point of the boot. On a
 * layout-1 volume the logical C:\SYSTEM\SETTINGS is the hidden legacy
 * anchor, not the folder Setup, the image builder and the SYSTEM SETTING
 * service write (C:\CiukiOS\System\Settings, contract folder 50). The
 * native folder is used only when the volume carries the layout marker
 * (NL_NS_MARKER, /System/Update: SEALED, written by SYSTEM alone), so a
 * root folder a user creates on a layout-0 volume is never read as a boot
 * input. Pinned loader inputs (C:\SYSTEM\HWPROF.CFG) stay physical.
 * fx-folderids: the folder is still decided here from the marker, not from
 * native_layout_active (the rule above), but both spellings come from the
 * folder-ID table (nl_name_machine_path of SETTINGS, the marker's folder is
 * UPDATE, the pinned anchor) instead of literals. */
/* "C:" + folder + "/" + leaf into out; false when it does not fit. */
static bool join_path(char *out, size_t size, const char *folder, const char *leaf)
{
    size_t a = folder ? strlen(folder) : 0, b = strlen(leaf);
    if (!folder || 2 + a + 1 + b >= size) return false;
    out[0] = 'C'; out[1] = ':';
    memcpy(out + 2, folder, a); out[2 + a] = '/'; memcpy(out + 3 + a, leaf, b + 1);
    return true;
}
static int read_machine_setting(const char *leaf)
{
    char path[96], marker[48];
    if (!join_path(marker, sizeof(marker), nl_name_machine_path(FOLDER_ID_UPDATE, false), "NATIVE.LAY")) return -FS_EIO;
    int fd = vfs_open(table, marker, VFS_READ, VFS_DENY_NONE, 0);
    bool native = fd >= 0;
    if (fd >= 0) vfs_close(table, fd);
    if (!join_path(path, sizeof(path), nl_name_machine_path(FOLDER_ID_SETTINGS, native), leaf)) return -FS_EIO;
    return read_setting(path);
}
void system_settings_load(struct vfs *v)
{
    performance = system_perf_default(); if (!boot_choices) choice_count = 0;
    if (!v || !v->volumes[2] || vfs_table_open(v, &table, 2)) return;
    if (!(text = kpages_alloc(SETTINGS_TEXT_BYTES))) { vfs_table_close(&table); klog("[settings] read buffer unavailable; defaults"); return; }
    int n = read_machine_setting("performance.cfg");
    if (n > 0 && !system_perf_parse(&performance, text, (size_t)n)) klog("[settings] performance invalid; defaults");
    n = read_setting("C:\\SYSTEM\\HWPROF.CFG");
    if (n == -FS_ENOENT) n = read_machine_setting("hwprofiles.cfg");
    unsigned selected = boot_profile;
    if (n > 0) system_hw_parse(text, (size_t)n, selected);
    n = read_machine_setting("trial.cfg");
    ssh_enabled = (n > 0 && system_ssh_parse(text, (size_t)n)) ||
        (&g_boot && setup_option_token(g_boot.options, sizeof(g_boot.options), "ssh=1"));
    if (ssh_enabled) klog("[settings] ssh service enabled (%s)", n > 0 && system_ssh_parse(text, (size_t)n) ? "trial.cfg" : "boot option");
    display3d = system_display3d_default();
    n = read_machine_setting(SYSTEM_DISPLAY3D_FILE);
    const char *source = n > 0 ? (system_display3d_parse(text, (size_t)n, &display3d) ? "display3d.cfg" : "invalid") : "default";
    if (n > 0 && source[0] == 'i') display3d = system_display3d_default();
    capture_frames = n>0 && source[0]!='i' ? system_capture_request(text,(size_t)n) : 0;
    klog("[settings] display3d agp=%s present_overlap=%u shadow=%s agp_rate=%s panel=%s source=%s", system_agp_name(display3d.agp),
         display3d.present_overlap, system_shadow_name(display3d.shadow), system_agp_rate_name(display3d.agp_rate),
         system_panel_name(display3d.panel), source);
    watchdog = (struct system_watchdog){SYSTEM_WD_DEFAULT, SYSTEM_WD_DEFAULT, SYSTEM_WD_DEFAULT};
    n = read_machine_setting(SYSTEM_WATCHDOG_FILE);
    source = n > 0 ? (system_watchdog_parse(text, (size_t)n, &watchdog) ? "watchdog.cfg" : "invalid") : "default";
    if (n > 0 && source[0] == 'i') watchdog = (struct system_watchdog){SYSTEM_WD_DEFAULT, SYSTEM_WD_DEFAULT, SYSTEM_WD_DEFAULT};
    klog("[settings] watchdog tco=%s nmi=%s lapic=%s source=%s", wd_value(watchdog.tco), wd_value(watchdog.nmi),
         wd_value(watchdog.lapic), source);
    pccard = (struct system_pccard){ false, 0, 0 };
    n = read_machine_setting(SYSTEM_PCCARD_FILE);
    source = n > 0 ? (system_pccard_parse(text, (size_t)n, &pccard) ? SYSTEM_PCCARD_FILE : "invalid") : "default";
    if (n > 0 && source[0] == 'i') pccard = (struct system_pccard){ false, 0, 0 };
    klog("[settings] pccard memory=%s%08x-%08x source=%s", pccard.manual ? "" : "auto ", pccard.start, pccard.end, source);
    vfs_table_close(&table);
    kpages_free(text, SETTINGS_TEXT_BYTES); text = 0;
    klog("[settings] profile=%u choices=%u role=%u read_ahead=%u graphics=%u vm=%u min_kib=%u max_kib=%u swap_drive=%c",
        selected, choice_count, performance.role, performance.read_ahead, performance.graphics, performance.vm, performance.min_kib, performance.max_kib,'A'+performance.swap_drive);
}
