/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2: the providers of admin_system.c (XCOPY, CLEANMGR,
 * PRINTERS, STARTUP, DISPLAY3D, BOOTCFG, POWERCFG, SHUTDOWN /H /L and
 * stand-by). Each one is the graphical tool's own code, reached through
 * admin_system_native.c on CiukiOS and through fakes in host tests:
 *   cleanup_vfs     Disk Cleanup's file view (apps/files/vfs.c fm_native_cleanup_vfs)
 *   print_*         the Printers folder's spool calls (apps/libprint/print.c, root CP_ROOT)
 *   startup_*       System Configuration's Startup tab (apps/desktop/startup.c)
 *   setting_*       the SYSTEM setting service of call 99 (C:\SYSTEM\SETTINGS\*.cfg)
 *   boot_*          System Configuration's General/Advanced tabs (msconfig_model.c,
 *                   apps/sysrecovery/bootcfg.c, call 99 RECOVERY SET)
 *   power_caps      call 73's capabilities; the user's power schemes are the
 *                   settings module's (settings.h term_settings_power_load/store)
 *   hang_*          fx-hangdiag2: call 99 CIUKI_RECOVERY_HANG and HANG_PROVOKE
 * Every provider returns 0 (or a count) or -errno. */
#ifndef CIUKI_TERMINAL_ADMIN_SYSTEM_H
#define CIUKI_TERMINAL_ADMIN_SYSTEM_H
#include <stddef.h>
#include <stdint.h>
struct fm_vfs;
struct cp_config;
struct cp_job;

#define TERM_STARTUP_NAME 256u
#define TERM_STARTUP_COMMAND 512u
#define TERM_STARTUP_MAX 128u
struct term_startup {
    char name[TERM_STARTUP_NAME], command[TERM_STARTUP_COMMAND];
    unsigned source;              /* 0..5 registry Run keys, 6 StartUp folder (desk_startup_source) */
    int enabled, error;
};
/* System Configuration's General and Advanced choices. */
#define TERM_BOOT_CLASSES 7u
struct term_boot {
    int mode;                     /* 0 normal, 1 diagnostic, 2 selective (MC_*) */
    uint8_t enabled;              /* selective: classes that load (CIUKI_RECOVERY_DISPLAY..STARTUP) */
    int menu, autoscan, serial;   /* BOOT.CFG Advanced options; autoscan 0, 1 (ask) or 2 (always) */
    int status;                   /* 1 when the boot status record exists (selective/diagnostic possible) */
};
/* The machine setting files the SYSTEM setting service writes.
 * fx-glacc: ACCEL_RETRY is DM8's retry request (accel-retry.cfg), write only. */
enum { TERM_SETTING_DISPLAY3D, TERM_SETTING_POWER, TERM_SETTING_WATCHDOG, TERM_SETTING_ACCEL_RETRY };
/* fx-glacc: CIUKI-ACCEL. The bound display driver as the device list's
 * "2D accelerator" record (call DEVICES, CIUKI_DEVICE_ACCELERATOR_ID: driver
 * id, PCI identity, readiness and the engine's reason, e.g. attempt_retained),
 * and the display attempt files of the SETTINGS folder (accel*.cfg, sealed:
 * read only here). */
struct term_accel {
    char driver[32], name[48], reason[80];
    unsigned vendor, device, state;   /* state: CIUKI_DEVICE_READY, _ABSENT, _QUARANTINED */
    int ready, native_used;
};
#define TERM_ACCEL_FILES 32u
struct term_accel_file {
    char name[64];                    /* leaf, e.g. accel-s3savage-5333-8c2e.cfg */
    long size;                        /* bytes on disk */
    char text[64];                    /* its first bytes, NUL terminated */
};
/* fx-hangdiag2: the hang detectors as call 99 CIUKI_RECOVERY_HANG reports
 * them: this start's state and how the previous start ended. */
struct term_hang {
    int valid;                    /* the previous start's end is known */
    int tco, nmi;                 /* this start: TCO reset armed, NMI lockup detector active */
    unsigned end, lockups, stalls;   /* CIUKI_HANG_END_*; this start's episodes */
    char text[128];               /* the previous start (English summary) */
};
enum { TERM_HANG_SOFT = 1, TERM_HANG_HARD = 2 };   /* CIUKI_HANG_PROVOKE_SOFT/HARD */

struct term_system_host {
    void *ctx;
    const struct fm_vfs *(*cleanup_vfs)(void *);
    int (*print_config)(void *, struct cp_config *);
    int (*print_default)(void *, unsigned printer);
    int (*print_pause)(void *, unsigned printer, int pause);
    int (*print_offline)(void *, unsigned printer, int offline);
    int (*print_is_offline)(void *, unsigned printer);
    int (*print_purge)(void *, unsigned printer);
    int (*print_jobs)(void *, unsigned *ids);           /* CP_JOBS ids; count */
    int (*print_job)(void *, unsigned id, struct cp_job *);
    int (*print_control)(void *, unsigned id, unsigned control);   /* CP_PAUSE, CP_RESUME, CP_CANCEL, CP_RESTART */
    int (*startup_list)(void *, struct term_startup *, unsigned cap);
    int (*startup_enable)(void *, const struct term_startup *, int enabled);
    const char *(*startup_source)(void *, unsigned source);
    int (*setting_read)(void *, unsigned which, char *text, size_t cap);   /* length; -ENOENT: no file (defaults) */
    int (*setting_write)(void *, unsigned which, const char *text, size_t length);
    int (*boot_get)(void *, struct term_boot *);
    int (*boot_set)(void *, const struct term_boot *old, const struct term_boot *edit);
    const char *(*boot_class)(void *, unsigned index);
    int (*power_caps)(void *, uint32_t *flags);   /* call 73 QUERY flags (CIUKI_POWER_CAN_*) */
    int (*hang_report)(void *, struct term_hang *);   /* fx-hangdiag2 */
    int (*hang_provoke)(void *, unsigned kind);       /* TERM_HANG_*; returns only when refused */
    int (*accel_info)(void *, struct term_accel *);   /* fx-glacc; -ENOENT: no accelerator record */
    int (*accel_files)(void *, struct term_accel_file *, unsigned cap);   /* accel*.cfg leaves; count */
};
#endif
