/* SPDX-License-Identifier: MIT
 * fx-updatedist: the CiukiOS side of the update client (apps/update/ota.h):
 * DNS, TCP and TLS with the browser's pinned anchors (sdk/netsurf/port/tls.c),
 * call 99 UPDATE_CACHE and UPDATE, the settings file, the clock and the
 * "[update]" log records. Linked by /Programs/update and ciuki-update. */
#ifndef CIUKI_UPDATE_OTA_NATIVE_H
#define CIUKI_UPDATE_OTA_NATIVE_H
#include "ota.h"

struct ota_native;
/* cancel (optional) is polled by every wait; progress (optional) sees the
 * download's held/total bytes. NULL when out of memory. */
struct ota_native *ota_native_open(volatile int *cancel, void (*progress)(void *, uint32_t, uint32_t), void *progress_ctx);
const struct ota_io *ota_native_io(struct ota_native *);
void ota_native_close(struct ota_native *);

/* C:\SYSTEM\SETTINGS\update.cfg (the defaults when absent or invalid). */
void ota_native_config(struct update_config *out);
/* Save it (call 99 SETTING UPDATES: administrators only). 0 or -errno. */
int ota_native_save_config(const struct update_config *);
/* The text update.cfg holds for a configuration. */
int ota_config_text(const struct update_config *, char *out, size_t cap);
/* This computer: STATUS identity, UNIFIED.SHA, the release label. 0 or -errno. */
int ota_native_local(struct ota_local *out);
/* The last accepted feed (C:\SYSTEM\UPDATE\FEED.TXT, round 6: FEEDTXT.NEW
 * when a cut left only that) and its time; 0 or -errno. */
int ota_native_last_feed(char *text, size_t cap, size_t *bytes, int64_t *checked_utc);
/* The caller is an administrator (or SYSTEM): installation is offered. */
bool ota_native_admin(void);
/* op UPDATE STATUS (after ota_install staged the download). 0 or -errno; job filled. */
int ota_native_status(struct ciuki_update_job *job);
/* One "[update] ..." record in the session's log stream (stderr, collected
 * by the boot log and the network log); never URLs or user file names. */
void ota_native_log(const char *line);

/* /Programs/update --agent (apps/update/agent.c): the session's Automatic
 * Updates agent, started by the desktop with a notification channel
 * (CIUKI_NOTIFY_FD, DESK_NOTIFY packets of kind "CiukiOS Update", action keys
 * "update:install" (ready) and "update:download" (available)). Runs until
 * the channel closes. Returns the process exit status. */
int ota_agent_main(void);
#endif
