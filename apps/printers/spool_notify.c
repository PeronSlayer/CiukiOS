/* SPDX-License-Identifier: MIT
 * fx-notify section 8: the background spooler's notifications. The desktop
 * starts /System/printspool with a notification channel and names it in
 * CIUKI_NOTIFY_FD; every job that printed all its copies or failed for good
 * (libprint cp_job_outcome) becomes one DESK_NOTIFY notification, which the
 * desktop shows with "Open Printer" (the printer's queue). Sending never
 * blocks the spooler: a full channel drops the notification. */
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
#include "../libprint/print.h"
#include "../desktop/protocol.h"
#include <ciuki/channel.h>
#include <stdlib.h>
#include <string.h>
#include "l10n.h"

static int notify_fd = -1;
static uint32_t notify_serial;

int spool_notify_text(const struct cp_job *job, const char *printer, int ok, char *body, size_t size)
{
    const char *title = job->title[0] ? job->title : _("Document");
    if (!printer || !printer[0]) {   /* fx-l10n: whole sentences, no "the printer" fragment */
        if (ok) return snprintf(body, size, _("\"%.120s\" was printed on the printer."), title);
        return snprintf(body, size, _("\"%.120s\" could not be printed on the printer. Open the printer to retry or cancel it."), title);
    }
    if (ok) return snprintf(body, size, _("\"%.120s\" was printed on %.60s."), title, printer);
    return snprintf(body, size, _("\"%.120s\" could not be printed on %.60s. Open the printer to retry or cancel it."), title, printer);
}
static void job_outcome(const struct cp_job *job, const char *printer, unsigned index, int ok)
{
    if (notify_fd < 0) return;
    char body[DESK_NOTIFY_BODY_MAX + 1], key[DESK_NOTIFY_KEY_MAX + 1];
    spool_notify_text(job, printer, ok, body, sizeof(body));
    snprintf(key, sizeof(key), "queue:%u", index);
    uint32_t serial = ++notify_serial ? notify_serial : ++notify_serial;
    struct desk_notify_request r = {.serial = serial, .urgency = 1, .timeout_ms = -1, .app = "Printers", /* l10n-ignore: notification identity (mute key) */
        .icon = ok ? "printer" : "printer-error", .category = ok ? "transfer.complete" : "transfer.error",
        .summary = ok ? _("Document printed") : _("Printing failed"), .body = body,
        .action_count = 1, .action_key = {key}, .action_label = {_("Open Printer")}};
    struct ciuki_message m[DESK_NOTIFY_MESSAGES];
    int n = desk_notify_messages(&r, m);
    for (int k = 0; k < n; k++) if (ciuki_channel_send(notify_fd, &m[k], DONTWAIT)) {
        /* fx-upd12xfails round 2: a full channel (EAGAIN) drops this one
         * notification; any other failure (EPIPE: the desktop's end has
         * gone, the spooler ignores the SIGPIPE, spool.c) retires the
         * channel once, with one record, instead of failing every later job. */
        int e = errno;
        if (e == EAGAIN) return;
        fprintf(stderr, "[printspool] notify-failed error=%d\n", e);
        close(notify_fd); notify_fd = -1;
        return;
    }
}
void spool_notify_init(void)
{
    const char *fd = getenv("CIUKI_NOTIFY_FD");
    if (!fd) return;
    char *end; long n = strtol(fd, &end, 10);
    if (*fd && !*end && n >= 3 && n < 128) { notify_fd = (int)n; cp_job_outcome = job_outcome; }
}
/* fx-pointprint continuation 21: a NetWare queue waits for a password. Same channel, same "Open Printer" action: the Printers program shows "Enter Network Password"
 * for the printer's queue. Never blocks; a full channel drops it (the want record stays, and the queue shows it). */
void spool_notify_credential(const char *server, unsigned printer)
{
    if (notify_fd < 0 || !server) return;
    char body[DESK_NOTIFY_BODY_MAX + 1], key[DESK_NOTIFY_KEY_MAX + 1];
    snprintf(body, sizeof(body), _("The NetWare server %.60s needs your password before documents can be printed on it."), server);
    snprintf(key, sizeof(key), "queue:%u", printer);
    uint32_t serial = ++notify_serial ? notify_serial : ++notify_serial;
    struct desk_notify_request r = {.serial = serial, .urgency = 1, .timeout_ms = -1, .app = "Printers", /* l10n-ignore: notification identity (mute key) */
        .icon = "printer-error", .category = "transfer.error", .summary = _("Password needed"), .body = body,
        .action_count = 1, .action_key = {key}, .action_label = {_("Enter Password")}};
    struct ciuki_message m[DESK_NOTIFY_MESSAGES];
    int n = desk_notify_messages(&r, m);
    for (int k = 0; k < n; k++) if (ciuki_channel_send(notify_fd, &m[k], DONTWAIT)) return;
}
