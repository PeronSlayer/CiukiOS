/* SPDX-License-Identifier: MIT
 * fx-updatedist: the session's Automatic Updates agent (/Programs/update
 * --agent; docs/design/ciukios-update.md 14.6). The desktop starts it at
 * logon with a notification channel (CIUKI_NOTIFY_FD, as the print spooler).
 * Windows Me: Automatic Updates checks in the background with the available
 * bandwidth, is suspended without a connection, checks every 24 hours,
 * resumes an interrupted download and says "Updates are ready to install"
 * (KB 268331); the Critical Update Notification tool looks for a connection
 * every 5 minutes and keeps the time of the last check across restarts
 * (KB 224420). Here: the first check 5 minutes after logon when a route
 * exists, then every 24 hours from the last accepted feed (the FEED.TXT time
 * in C:\SYSTEM\UPDATE survives restarts), an hour after a failed attempt
 * (24 hours when the clock is wrong: OTA_CLOCK cannot succeed sooner);
 * lowest priority (nice 19); the three settings of update.cfg. Installing
 * is never done here: the notification opens CiukiOS Update. */
#include "ota_native.h"
#include "l10n.h"
#include "../desktop/protocol.h"
#include <ciuki/channel.h>
#include <ciuki/recovery.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int notify_fd = -1;
static uint32_t notify_serial;
static char told_version[48];
static int told_kind;   /* 0 none, 1 available, 2 ready */

/* One DESK_NOTIFY notification; never blocks (a full channel drops it). */
static int notify(int kind, const char *version, bool admin)
{
    if (notify_fd < 0) return -1;
    char body[DESK_NOTIFY_BODY_MAX + 1];
    const char *summary, *key, *label;
    if (kind == 2) {
        summary = _("Updates are ready to install");
        key = "update:install"; label = _("Install");
        if (admin) snprintf(body, sizeof(body), _("CiukiOS %.40s has been downloaded and checked. Click Install to install it."), version);
        else snprintf(body, sizeof(body), _("CiukiOS %.40s has been downloaded and checked. An administrator must install it: log on as an administrator."), version);
    } else {
        summary = _("Updates are available");
        key = "update:download"; label = _("Download");
        snprintf(body, sizeof(body), _("CiukiOS %.40s is available. Click Download to download it."), version);
    }
    uint32_t serial = ++notify_serial ? notify_serial : ++notify_serial;
    struct desk_notify_request r = {.serial = serial, .urgency = 1, .timeout_ms = -1, .app = "CiukiOS Update", /* l10n-ignore: notification identity */
        .icon = "software-update-available", .category = "system.update", .summary = summary, .body = body,
        .action_count = 1, .action_key = {key}, .action_label = {label}};
    struct ciuki_message m[DESK_NOTIFY_MESSAGES];
    int n = desk_notify_messages(&r, m);
    for (int k = 0; k < n; k++) if (ciuki_channel_send(notify_fd, &m[k], DONTWAIT)) {
        if (errno != EAGAIN) { close(notify_fd); notify_fd = -1; return -1; }
        return 0;
    }
    return 0;
}
static void tell(int kind, const char *version, bool admin)
{
    if (told_kind == kind && !strcmp(told_version, version)) return;   /* once per version and kind in a session */
    if (!notify(kind, version, admin)) { told_kind = kind; snprintf(told_version, sizeof(told_version), "%s", version); }
    char line[120]; snprintf(line, sizeof(line), "[update] agent notify=%s", kind == 2 ? "ready" : "available");
    ota_native_log(line);
}
static bool pending_package(void)
{
    struct ciuki_update_job job; memset(&job, 0, sizeof(job));
    job.action = CIUKI_UPDATE_STATUS;
    return !ciuki_update(&job) && (job.flags & CIUKI_UPDATE_FLAG_PENDING);
}
/* Wait up to ms; false when the desktop's end of the channel has gone. */
static bool wait_ms(unsigned ms)
{
    if (notify_fd < 0) return false;             /* the channel failed (EPIPE): the session has ended */
    struct pollfd p = {notify_fd, 0, 0};
    int n = poll(&p, 1, (int)ms);
    return !(n > 0 && (p.revents & (POLLHUP | POLLERR | POLLNVAL)));
}
/* One look at the schedule; false when this session has no Automatic
 * Updates (a Guest: the kernel refuses its feed and downloads). */
static bool agent_turn(struct ota_schedule *s, const struct ota_io *io)
{
    struct update_config cfg; ota_native_config(&cfg);
    uint64_t now = io->now_ms(io->ctx);
    int64_t clock = io->utc(io->ctx);
    if (!ota_due(s, cfg.automatic, io->online(io->ctx), now, clock)) return true;
    struct ota_local local;
    if (ota_native_local(&local)) { ota_schedule_failed(s, OTA_SYSTEM, now); return true; }
    bool pending = pending_package();
    struct ota_check *check = calloc(1, sizeof(*check));
    if (!check) { ota_schedule_failed(s, OTA_SYSTEM, now); return true; }
    enum ota_status st = ota_check(io, &cfg, &local, check);
    if (st == OTA_DENIED) { free(check); return false; }
    if (st == OTA_FOUND || st == OTA_UP_TO_DATE || st == OTA_OTHER_VERSION) { s->last_check_utc = clock; s->failed_ms = 0; s->retry_ms = 0; }
    else ota_schedule_failed(s, st, now);
    struct ciuki_update_cache cache;
    bool cached = st == OTA_FOUND && ota_cached(io, &cfg, &check->record, &cache);
    if (st == OTA_UP_TO_DATE) {   /* an installed package's download is no longer needed */
        memset(&cache, 0, sizeof(cache)); cache.action = CIUKI_UPDATE_CACHE_INFO;
        if (!io->cache(io->ctx, &cache, 0) && (cache.flags & CIUKI_UPDATE_CACHE_SELECTED)) {
            /* a standard user's CLEAR is refused while the feed still offers a complete download (round 2) */
            memset(&cache, 0, sizeof(cache)); cache.action = CIUKI_UPDATE_CACHE_CLEAR; (void)io->cache(io->ctx, &cache, 0);
        }
    }
    bool admin = ota_native_admin();
    switch (ota_agent_step(cfg.automatic, st, cached, pending)) {
    case OTA_STEP_DOWNLOAD: {
        char reason[96];
        enum ota_status d = ota_download(io, &cfg, &check->record, &cache, reason);
        if (d == OTA_OK) tell(2, check->record.version, admin);
        else ota_schedule_failed(s, d, io->now_ms(io->ctx));   /* resumes at the next attempt */
        break;
    }
    case OTA_STEP_NOTIFY_AVAILABLE: tell(1, check->record.version, admin); break;
    case OTA_STEP_NOTIFY_READY: tell(2, check->record.version, admin); break;
    default: break;
    }
    free(check);
    return true;
}
int ota_agent_main(void)
{
    const char *fd = getenv("CIUKI_NOTIFY_FD");
    if (fd && *fd) { char *end; long n = strtol(fd, &end, 10); if (!*end && n >= 3 && n < 128) notify_fd = (int)n; }
    if (notify_fd < 0) return 2;                 /* started without the desktop: nobody to tell */
    (void)nice(19);                              /* THREAD_PRIORITY_IDLE: the background download never competes */
    struct ota_native *native = ota_native_open(NULL, NULL, NULL);
    if (!native) return 1;
    const struct ota_io *io = ota_native_io(native);
    struct ota_schedule s = {.logon_ms = io->now_ms(io->ctx), .failed_ms = 0, .last_check_utc = -1};
    int64_t last = -1;
    if (!ota_native_last_feed(NULL, 0, NULL, &last)) s.last_check_utc = last;
    ota_native_log("[update] agent start");
    /* A look once a minute is cheap (a route table read); the network is
     * used only when ota_due says so. */
    while (wait_ms(60000u) && agent_turn(&s, io)) {}
    ota_native_log("[update] agent stop");
    ota_native_close(native);
    return 0;
}
