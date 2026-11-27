/* fx-t34-reboot: the shutdown stage record, its reading at the next boot,
 * and the restart watchdog of call 73. Kernel private.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_POWER_STAGE_H
#define CIUKI_POWER_STAGE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <ciuki/ckm_export.h>

/* A driver reports its terminal shutdown step before storage is fenced. */
CKM_EXPORT void power_shutdown_stage(const char *name);

/* Every stage past the storage stop writes "[power] shutdown stage=<name>
 * kind=<reboot|off>" to the black box before it runs (the raw sectors stay
 * writable until the ATA fence, the last step). The "disk" record is the
 * last durable one: the ATA fence, then the reset or the soft-off. */
#define POWER_STAGE_RECORD "[power] shutdown stage="
#define POWER_STAGE_FINAL "disk"
/* The first record of every boot (core/main.c), the previous boot's start
 * in the black-box replay. */
#define POWER_STAGE_BOOT_BANNER "Ciuki VMM F0 build "

struct power_previous {
    char stage[16];      /* last stage record, or "storage-stopped" (an image without stage records) */
    char kind[8];        /* reboot, off or "" */
    unsigned stages;     /* stage records of the previous boot */
    bool found;          /* the previous boot's replay holds a shutdown record */
    bool final;          /* POWER_STAGE_FINAL entered; fence/reset completion is unknown */
    char reset_plan[128]; /* selected order before the fence; never actual attempts */
};
/* Pure: reads the black-box replay (the previous boot follows its last boot
 * banner; without a banner the whole replay is that boot). */
void power_previous_shutdown(const char *replay, size_t length, struct power_previous *out);
/* Logs "[power] previous shutdown ..." once, at boot (power_discover). */
void power_previous_shutdown_report(void);

/* The restart watchdog: armed by a REBOOT once storage is durable and
 * stopped (the point of no return); the timer interrupt resets the machine
 * (kernel_reboot: bounded reset fallback) when the remaining stages have not
 * reset it within the bound. Never armed for a power off. */
#define POWER_RESTART_WATCHDOG_MS 20000u
void power_watchdog_arm(uint32_t ms);
void power_watchdog_disarm(void);
bool power_watchdog_armed(void);
/* One-shot: true once when the armed deadline passed (then disarmed). */
bool power_watchdog_due(void);
/* Timer interrupt (arch/pic_pit.c), IF clear. */
void power_watchdog_tick(void);
#endif
