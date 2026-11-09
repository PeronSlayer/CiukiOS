/* SPDX-License-Identifier: MIT
 * fx-notify section 8: the background spooler's notifications. The desktop
 * starts /System/printspool with a notification channel and names it in
 * CIUKI_NOTIFY_FD; every job that printed all its copies or failed for good
 * (libprint cp_job_outcome) becomes one DESK_NOTIFY notification, which the
 * desktop shows with "Open Printer" (the printer's queue). Sending never
 * blocks the spooler: a full channel drops the notification. */
#include "../libprint/print.h"
#include "../desktop/protocol.h"
#include <ciuki/channel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int notify_fd = -1;
static uint32_t notify_serial;

int spool_notify_text(const struct cp_job *job, const char *printer, int ok, char *body, size_t size)
{
    const char *title = job->title[0] ? job->title : "Document";
    const char *where = printer && printer[0] ? printer : "the printer";
    if (ok) return snprintf(body, size, "\"%.120s\" was printed on %.60s.", title, where);
    return snprintf(body, size, "\"%.120s\" could not be printed on %.60s. Open the printer to retry or cancel it.", title, where);
}
static void job_outcome(const struct cp_job *job, const char *printer, unsigned index, int ok)
{
    if (notify_fd < 0) return;
    char body[DESK_NOTIFY_BODY_MAX + 1], key[DESK_NOTIFY_KEY_MAX + 1];
    spool_notify_text(job, printer, ok, body, sizeof(body));
    snprintf(key, sizeof(key), "queue:%u", index);
    uint32_t serial = ++notify_serial ? notify_serial : ++notify_serial;
    struct desk_notify_request r = {.serial = serial, .urgency = 1, .timeout_ms = -1, .app = "Printers",
        .icon = ok ? "printer" : "printer-error", .category = ok ? "transfer.complete" : "transfer.error",
        .summary = ok ? "Document printed" : "Printing failed", .body = body,
        .action_count = 1, .action_key = {key}, .action_label = {"Open Printer"}};
    struct ciuki_message m[DESK_NOTIFY_MESSAGES];
    int n = desk_notify_messages(&r, m);
    for (int k = 0; k < n; k++) if (ciuki_channel_send(notify_fd, &m[k], DONTWAIT)) return;
}
void spool_notify_init(void)
{
    const char *fd = getenv("CIUKI_NOTIFY_FD");
    if (!fd) return;
    char *end; long n = strtol(fd, &end, 10);
    if (*fd && !*end && n >= 3 && n < 128) { notify_fd = (int)n; cp_job_outcome = job_outcome; }
}
