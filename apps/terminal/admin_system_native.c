/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2: the CiukiOS providers of admin_system.c (not linked by
 * host tests). Each one calls what the graphical tool calls:
 *   Disk Cleanup        fm_native_cleanup_vfs (apps/files/vfs.c)
 *   Printers folder     cp_* on CP_ROOT (apps/printers/main.c background())
 *   Startup tab         desk_startup_list_at / desk_startup_enable_at on the
 *                       registry the Control Panel uses (apps/control/main.c)
 *   SYSTEM settings     ciuki_system_setting_set (call 99), files read back
 *                       from C:\SYSTEM\SETTINGS (apps/update/update_main.c)
 *   General/Advanced    msconfig_from_status / msconfig_to_request,
 *                       ciuki_recovery_configure, bootcfg_update
 *                       (apps/accessories/msconfig_view.c apply())
 *   power               ciuki_power(CIUKI_POWER_QUERY) */
#include "terminal.h"
#include "admin_system.h"
#include "../files/cleanup.h"
#include "../libprint/print.h"
#include "../desktop/startup.h"
#include "../desktop/power_policy.h"
#include "../accessories/msconfig.h"
#include <ciuki/power.h>
#include <ciuki/recovery.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <ciuki/devices.h>
#include "../../sdk/private/machine_folders.h" /* fx-folderids */

static const struct fm_vfs *cleanup_vfs(void *ctx) { (void)ctx; return fm_native_cleanup_vfs(); }
static int fail(int r) { return r ? (errno ? -errno : -EIO) : 0; }
static int print_config(void *ctx, struct cp_config *c)
{
    (void)ctx;
    if (cp_init(CP_ROOT)) return fail(1);
    return fail(cp_config_load(CP_ROOT, c));
}
static int print_default(void *ctx, unsigned p) { (void)ctx; return fail(cp_set_default(CP_ROOT, p)); }
static int print_pause(void *ctx, unsigned p, int pause) { (void)ctx; return fail(cp_printer_pause(CP_ROOT, p, pause)); }
static int print_offline(void *ctx, unsigned p, int offline) { (void)ctx; return fail(cp_printer_offline(CP_ROOT, p, offline)); }
static int print_is_offline(void *ctx, unsigned p) { (void)ctx; return cp_printer_is_offline(CP_ROOT, p); }
static int print_purge(void *ctx, unsigned p) { (void)ctx; return fail(cp_purge(CP_ROOT, p)); }
static int print_jobs(void *ctx, unsigned *ids) { (void)ctx; int n = cp_job_ids(CP_ROOT, ids); return n < 0 ? fail(1) : n; }
static int print_job(void *ctx, unsigned id, struct cp_job *j) { (void)ctx; return fail(cp_job_read(CP_ROOT, id, j)); }
static int print_control(void *ctx, unsigned id, unsigned control) { (void)ctx; return fail(cp_job_control(CP_ROOT, id, (enum cp_control)control)); }

/* The Startup tab's entries of the last listing (enable needs the full record). */
static struct desk_startup_entry *startup_cache;
static int startup_cached;
#define STARTUP_REGISTRY "/System/Registry"
static int startup_list(void *ctx, struct term_startup *out, unsigned cap)
{
    (void)ctx;
    if (!startup_cache && !(startup_cache = calloc(DESK_STARTUP_MAX, sizeof(*startup_cache)))) return -ENOMEM;
    if (cap > DESK_STARTUP_MAX) cap = DESK_STARTUP_MAX;
    int n = desk_startup_list_at(desk_startup_folder(), STARTUP_REGISTRY, startup_cache, cap);
    startup_cached = n > 0 ? n : 0;
    for (int i = 0; i < n; i++) {
        memset(&out[i], 0, sizeof(out[i]));
        snprintf(out[i].name, sizeof(out[i].name), "%s", startup_cache[i].name);
        snprintf(out[i].command, sizeof(out[i].command), "%s", startup_cache[i].command);
        out[i].source = startup_cache[i].source; out[i].enabled = startup_cache[i].enabled; out[i].error = startup_cache[i].error;
    }
    return n;
}
static int startup_enable(void *ctx, const struct term_startup *e, int enabled)
{
    (void)ctx;
    for (int i = 0; i < startup_cached; i++)
        if (startup_cache[i].source == e->source && !strcmp(startup_cache[i].name, e->name))
            return desk_startup_enable_at(STARTUP_REGISTRY, &startup_cache[i], enabled);
    return -ENOENT;
}
static const char *startup_source(void *ctx, unsigned source) { (void)ctx; return desk_startup_source(source); }

/* fx-folderids: the SETTINGS folder of this session, by folder ID (fx-hangdiag2: watchdog.cfg beside display3d.cfg). */
static const char *setting_file(unsigned which)
{
    static char spelled[96];
    return ciuki_settings_path(which == TERM_SETTING_DISPLAY3D ? "/System/Settings/display3d.cfg" :
                               which == TERM_SETTING_WATCHDOG ? "/System/Settings/watchdog.cfg" : PP_MACHINE_FILE,
                               spelled, sizeof(spelled));
}
static int read_text(const char *path, char *text, size_t cap)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    size_t used = 0;
    while (used + 1 < cap) {
        ssize_t n = read(fd, text + used, cap - 1 - used);
        if (n < 0) { int e = errno; close(fd); return -e; }
        if (!n) break;
        used += (size_t)n;
    }
    close(fd);
    text[used] = 0;
    return (int)used;
}
static int setting_read(void *ctx, unsigned which, char *text, size_t cap) { (void)ctx; return read_text(setting_file(which), text, cap); }
static int setting_write(void *ctx, unsigned which, const char *text, size_t length)
{
    (void)ctx;
    uint32_t id = which == TERM_SETTING_DISPLAY3D ? CIUKI_SYSTEM_SETTING_DISPLAY3D :
                  which == TERM_SETTING_WATCHDOG ? CIUKI_SYSTEM_SETTING_WATCHDOG :
                  which == TERM_SETTING_ACCEL_RETRY ? CIUKI_SYSTEM_SETTING_ACCEL_RETRY : CIUKI_SYSTEM_SETTING_POWER;
    return fail(ciuki_system_setting_set(id, text, length));
}
/* fx-glacc: CIUKI-ACCEL. The bound display driver is the device list's
 * "2D accelerator" record (call DEVICES, open to every process; core/devices.c
 * fills it from the display driver registry's engine record), as Device
 * Manager shows it: an SSH session has no display descriptor for the engine
 * query Control Panel makes through the desktop. */
static int accel_info(void *ctx, struct term_accel *out)
{
    (void)ctx;
    struct ciuki_devices_info *info = calloc(1, sizeof(*info));
    if (!info) return -ENOMEM;
    info->version = CIUKI_DEVICES_VERSION; info->size = sizeof(*info);
    int r = ciuki_devices(info) ? fail(1) : -ENOENT;
    for (uint32_t i = 0; r == -ENOENT && i < info->count && i < CIUKI_DEVICES_MAX; i++) {
        const struct ciuki_device_record *d = &info->devices[i];
        if (d->id != CIUKI_DEVICE_ACCELERATOR_ID) continue;
        snprintf(out->driver, sizeof(out->driver), "%.*s", (int)sizeof(d->driver), d->driver);
        snprintf(out->name, sizeof(out->name), "%.*s", (int)sizeof(d->driver_display_name), d->driver_display_name);
        snprintf(out->reason, sizeof(out->reason), "%.*s", (int)sizeof(d->reason), d->reason);
        out->vendor = d->vendor; out->device = d->device; out->state = d->state;
        out->ready = d->accel_ready != 0; out->native_used = d->native_used != 0;
        r = 0;
    }
    free(info);
    return r;
}
/* The accel*.cfg leaves of this session's SETTINGS folder (sealed boot inputs:
 * every process may read them) with their size and first bytes. */
static int accel_files(void *ctx, struct term_accel_file *out, unsigned cap)
{
    (void)ctx;
    const char *folder = ciuki_machine_folder(CIUKI_FOLDER_SETTINGS, "/System/Settings");
    DIR *dir = opendir(folder);
    if (!dir) return -errno;
    unsigned n = 0;
    for (struct dirent *e; n < cap && (e = readdir(dir));) {
        size_t length = strlen(e->d_name);
        if (length < 9 || length >= sizeof(out->name) || strncasecmp(e->d_name, "accel", 5) ||
            strcasecmp(e->d_name + length - 4, ".cfg")) continue;
        struct term_accel_file *f = &out[n++];
        memset(f, 0, sizeof(*f));
        snprintf(f->name, sizeof(f->name), "%s", e->d_name);
        char path[320]; struct stat st;
        snprintf(path, sizeof(path), "%s/%s", folder, e->d_name);
        f->size = stat(path, &st) ? -1 : (long)st.st_size;
        if (f->size > 0 && read_text(path, f->text, sizeof(f->text)) < 0) f->text[0] = 0;
    }
    closedir(dir);
    return (int)n;
}
/* fx-hangdiag2: call 99 CIUKI_RECOVERY_HANG (any process) and HANG_PROVOKE
 * (administrators; never returns when the kernel accepts it). */
static int hang_report(void *ctx, struct term_hang *out)
{
    (void)ctx;
    struct ciuki_hang_report r;
    if (ciuki_hang_report(&r)) return fail(1);
    out->valid = (r.flags & CIUKI_HANG_VALID) != 0;
    out->tco = (r.flags & CIUKI_HANG_TCO) != 0; out->nmi = (r.flags & CIUKI_HANG_NMI) != 0;
    out->end = r.end; out->lockups = r.lockups; out->stalls = r.stalls;
    r.text[sizeof(r.text) - 1] = 0;
    snprintf(out->text, sizeof(out->text), "%s", r.text);
    return 0;
}
static int hang_provoke(void *ctx, unsigned kind)
{
    (void)ctx;
    return fail(ciuki_hang_provoke(kind == TERM_HANG_HARD ? CIUKI_HANG_PROVOKE_HARD : CIUKI_HANG_PROVOKE_SOFT));
}

static int boot_get(void *ctx, struct term_boot *out)
{
    (void)ctx;
    struct ciuki_recovery_status status; memset(&status, 0, sizeof(status));
    int have = !ciuki_recovery_status(&status) && (status.flags & CIUKI_RECOVERY_VALID);
    char cfg[BOOTCFG_MAX + 1]; int n = read_text("/system/BOOT.CFG", cfg, sizeof(cfg));
    if (n < 0) n = 0;
    struct msconfig_state s; memset(&s, 0, sizeof(s));
    msconfig_from_status(have ? &status : NULL, cfg, (size_t)n, &s);
    memset(out, 0, sizeof(*out));
    out->mode = s.mode; out->enabled = s.enabled; out->status = have;
    out->menu = s.advanced.menu; out->autoscan = s.advanced.autoscan; out->serial = s.advanced.serial;
    return 0;
}
static int boot_set(void *ctx, const struct term_boot *old, const struct term_boot *edit)
{
    (void)ctx;
    struct msconfig_state e; memset(&e, 0, sizeof(e));
    e.mode = edit->mode; e.enabled = edit->enabled;
    e.advanced.menu = edit->menu; e.advanced.autoscan = edit->autoscan; e.advanced.serial = edit->serial;
    if (edit->mode != old->mode || edit->enabled != old->enabled) {
        struct ciuki_recovery_status status; memset(&status, 0, sizeof(status));
        if (ciuki_recovery_status(&status)) return fail(1);
        uint8_t disabled, request;
        msconfig_to_request(&e, status.request, &disabled, &request);
        if (ciuki_recovery_configure(disabled, request)) return fail(1);
    }
    if (edit->menu != old->menu || edit->autoscan != old->autoscan || edit->serial != old->serial)
        return bootcfg_update("", &e.advanced);
    return 0;
}
static const char *boot_class(void *ctx, unsigned index) { (void)ctx; return msconfig_class_label(index); }
static int power_caps(void *ctx, uint32_t *flags)
{
    (void)ctx;
    int r = ciuki_power(CIUKI_POWER_QUERY);
    if (r < 0) return fail(1);
    *flags = (uint32_t)r; return 0;
}

static const struct term_system_host native = {
    .cleanup_vfs = cleanup_vfs,
    .print_config = print_config, .print_default = print_default, .print_pause = print_pause,
    .print_offline = print_offline, .print_is_offline = print_is_offline, .print_purge = print_purge,
    .print_jobs = print_jobs, .print_job = print_job, .print_control = print_control,
    .startup_list = startup_list, .startup_enable = startup_enable, .startup_source = startup_source,
    .setting_read = setting_read, .setting_write = setting_write,
    .boot_get = boot_get, .boot_set = boot_set, .boot_class = boot_class,
    .power_caps = power_caps,
    .hang_report = hang_report, .hang_provoke = hang_provoke,   /* fx-hangdiag2 */
    .accel_info = accel_info, .accel_files = accel_files,       /* fx-glacc */
};
void term_system_providers(struct term_host *h) { h->system = &native; }
