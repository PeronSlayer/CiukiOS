/* fx-area-selftest: the desktop's part of the area self-test
 * (areatest_desk.h, docs/design/area-selftest.md).
 *
 * Why a request file: the SSH session runs under the administrator's
 * sessionless remote credential (ciukios-update.md D2) and the kernel only
 * connects the console session's own processes to its desktop
 * (proc/win32/service.c reconnect_desktop), so a remote command cannot drive
 * the desktop. The lead's ciuki-areatest writes /System/Settings/areatest.req
 * (PROGRAM class: administrators write, everyone reads); this desktop, only
 * when trial.cfg enables the SSH service, starts /Programs/areatest for each
 * fresh request, and that one client (`selftest`) gets Task Manager's window
 * requests plus the AREATEST queries below. Nothing here runs on a machine
 * without `ssh=1`.
 * SPDX-License-Identifier: MIT */
#include "desktop.h"
#include "areatest_desk.h"
#include "selftest_frames.h"
#include "../areatest/model.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* The MENU rows carry shell.h's action and flag numbers; the census of the
 * driver and the host test (apps/areatest/model.h AT_MENU_*) relies on these. */
_Static_assert(SH_ACT_SUBMENU == AT_MENU_ACT_SUBMENU && SH_ITEM_SEPARATOR == AT_MENU_ITEM_SEPARATOR && SH_ITEM_DISABLED == AT_MENU_ITEM_DISABLED && SH_MENU_DOCUMENTS == AT_MENU_KIND_DOCUMENTS, "AREATEST MENU numbers"); /* l10n-ignore: build check */
_Static_assert(DESK_HANG_NOT_RESPONDING == (int)DESK_AT_HANG_NOT_RESPONDING && DESK_HANG_DOS == (int)DESK_AT_HANG_DOS && DESK_AT_HANG_NOT_RESPONDING == 1u &&
               DESK_AT_HANG_DOS == 2u && DESK_AT_END_TASK_BYTES == AT_DIALOG_WORDS * 4u && DESK_AT_WINDOW_FOCUSED == AT_DIALOG_FOCUSED, "AREATEST END_TASK_DIALOG"); /* l10n-ignore: build check */
#define POLL_NS 2000000000ull
static struct {
    int checked, enabled, claim;
    uint64_t next_ns;
    long long mtime; long long size;
    char last_id[16];
    int frames_client;
    uint32_t frames_serial, frames_pid;
} watch = {.frames_client = -1};

static ssize_t read_small(const char *path, char *buffer, size_t cap)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t done = 0;
    while (done + 1 < cap) {
        ssize_t n = read(fd, buffer + done, cap - 1 - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        done += (size_t)n;
    }
    close(fd);
    buffer[done] = 0;
    return (ssize_t)done;
}

void desk_areatest_poll(struct desktop *d)
{
    if (!watch.checked) {
        char trial[1024];
        ssize_t n = read_small("/System/Settings/trial.cfg", trial, sizeof(trial));
        watch.checked = 1;
        watch.enabled = n > 0 && at_trial_ssh_enabled(trial, (size_t)n);
        if (watch.enabled) fprintf(stderr, "[desktop] areatest watcher armed (trial.cfg ssh=1)\n");
    }
    if (!watch.enabled || d->now_ns < watch.next_ns) return;
    watch.next_ns = d->now_ns + POLL_NS;
    struct stat st;
    if (stat(AT_REQUEST_PATH, &st)) return;
    if ((long long)st.st_mtime == watch.mtime && (long long)st.st_size == watch.size) return;
    watch.mtime = (long long)st.st_mtime; watch.size = (long long)st.st_size;
    char request[AT_LINE_MAX], trial[1024];
    ssize_t r = read_small(AT_REQUEST_PATH, request, sizeof(request));
    ssize_t t = read_small("/System/Settings/trial.cfg", trial, sizeof(trial));
    struct at_request q;
    if (r <= 0 || t <= 0 || !at_request_should_launch(trial, (size_t)t, request, (size_t)r, (uint64_t)time(NULL), watch.last_id, &q)) return;
    snprintf(watch.last_id, sizeof(watch.last_id), "%s", q.id);
    int pid = desk_areatest_start(d, &q);
    fprintf(stderr, "[desktop] areatest request id=%s only=%s standby=%d launch=%d\n", q.id, q.only[0] ? q.only : "-", q.standby, pid);
}

/* Starts /Programs/areatest for a request this desktop honours and hands it
 * the whole request on argv. desk_task_launch's single `argument` is dropped
 * for a program that takes neither a file nor a page (desktop.c
 * launch_prepare), so the vector launcher carries it. */
int desk_areatest_start(struct desktop *d, const struct at_request *q)
{
    char words[AT_REQUEST_ARGC][AT_TEXT_MAX + 16];
    const char *args[AT_REQUEST_ARGC];
    if (at_request_args(q, &words[0][0], sizeof(words[0]), AT_REQUEST_ARGC) != AT_REQUEST_ARGC) return -EINVAL;
    for (unsigned i = 0; i < AT_REQUEST_ARGC; i++) args[i] = words[i];
    watch.claim = 1;
    int pid = desk_task_launch_args(d, "areatest", args, AT_REQUEST_ARGC);
    if (pid < 0) watch.claim = 0;
    return pid;
}

int desk_areatest_claim(const char *program)
{
    if (!program || strcmp(program, "areatest") || !watch.claim) return 0;
    watch.claim = 0;
    return 1;
}

int desk_areatest_launch(struct desktop *d, const char *program, const char *argument)
{
    if (d->power.state) return -EBUSY;
    if (!strcmp(program, "shell-open")) return d->open_path ? d->open_path(d, argument) : -ENOSYS;
    if (!argument || !argument[0]) return desk_task_launch(d, program, NULL);
    if (!strchr(argument, ' ')) return desk_task_launch(d, program, argument);
    static char words[DESK_ARG_MAX + 1];
    const char *args[CIUKI_ARGV_MAX];
    unsigned count = 0;
    snprintf(words, sizeof(words), "%s", argument);
    for (char *p = words; *p && count < CIUKI_ARGV_MAX;) {
        while (*p == ' ') *p++ = 0;
        if (!*p) break;
        args[count++] = p;
        while (*p && *p != ' ') p++;
    }
    return count ? desk_task_launch_args(d, program, (const char *const *)args, count) : desk_task_launch(d, program, NULL);
}

/* Milliseconds from `at` to the service turn's clock; UINT32_MAX for none.
 * A frame stamped by the live clock after this turn began is 0 ms old. */
static uint32_t since_ms(const struct desktop *d, uint64_t at)
{
    if (!at) return UINT32_MAX;
    if (d->now_ns < at) return 0;
    uint64_t ms = (d->now_ns - at) / 1000000ull;
    return ms >= UINT32_MAX ? UINT32_MAX - 1 : (uint32_t)ms;
}
static void reply(struct desktop *d, int i, uint32_t serial, uint32_t op, int32_t result, const void *payload, size_t n)
{
    struct ciuki_message m;
    if (n > DESK_AT_PAYLOAD_MAX) n = DESK_AT_PAYLOAD_MAX;
    desk_message(&m, DESK_AREATEST_RESULT, (unsigned)(20 + n));
    m.data[0] = DESK_SHELL_VERSION;
    desk_put32(m.data + 4, serial); desk_put32(m.data + 8, op);
    desk_put32(m.data + 12, (uint32_t)result); desk_put32(m.data + 16, (uint32_t)n);
    if (n) memcpy(m.data + 20, payload, n);
    desk_queue(d, i, &m);
}
static void put64(uint8_t *p, uint64_t v) { desk_put32(p, (uint32_t)v); desk_put32(p + 4, (uint32_t)(v >> 32)); }
/* fx-areafix2 item 1: whether window j belongs with window k: the same
 * process (its other windows, dialogs, menus and tooltips), or a window in
 * k's owner chain or owned by k (the shell's own dialogs have no process). */
static int related(const struct desktop *d, int k, int j)
{
    const struct desk_client *a = &d->clients[k], *b = &d->clients[j];
    if (a->pid && a->pid == b->pid && !a->internal == !b->internal) return 1;
    for (int x = j, n = 0; x >= 0 && n < DESK_CLIENTS && d->clients[x].owner_id; n++) {
        x = desk_window_slot(d, d->clients[x].owner_id);
        if (x == k) return 1;
    }
    for (int x = k, n = 0; x >= 0 && n < DESK_CLIENTS && d->clients[x].owner_id; n++) {
        x = desk_window_slot(d, d->clients[x].owner_id);
        if (x == j) return 1;
    }
    return 0;
}
/* The unrelated windows shown above window k that overlap it (what a user
 * would see covering the window the check opened, trial upd12j's AutoPlay
 * prompt): their count, and the topmost one's window id and process. */
static uint32_t covering(const struct desktop *d, int k, uint32_t *top_id, uint32_t *top_pid)
{
    const struct desk_client *c = &d->clients[k];
    uint32_t count = 0; int top = -1; struct desk_box overlap;
    *top_id = *top_pid = 0;
    if (!desk_scene_visible(d, c)) return 0;
    for (int j = 0; j < DESK_CLIENTS; j++) {
        const struct desk_client *o = &d->clients[j];
        if (j == k || !desk_scene_visible(d, o) || o->selftest || !desk_layer_above(o, c) || related(d, k, j) ||
            !desk_intersect(desk_outer(o), desk_outer(c), &overlap)) continue;
        count++;
        if (top < 0 || desk_layer_above(o, &d->clients[top])) top = j;
    }
    if (top >= 0) { *top_id = d->clients[top].window_id; *top_pid = d->clients[top].internal ? d->self_pid : d->clients[top].pid; }
    return count;
}

void desk_areatest_request(struct desktop *d, int i, const struct desk_packet *p)
{
    const struct desk_client *c = &d->clients[i];
    uint8_t payload[DESK_AT_PAYLOAD_MAX];
    if (!c->selftest) { reply(d, i, p->serial, p->request, -EPERM, NULL, 0); return; }
    switch (p->request) {
    case DESK_AT_STATS: {
        /* fx-endtask: totals since the desktop started (desk_stats_total),
         * not the 2 s sample window that performance_sample zeroes: the
         * driver subtracts two reads (game_desktop_back, check_scroll). */
        struct desk_frame_stats total;
        desk_stats_total(d, &total);
        const struct desk_frame_stats *s = &total;
        uint64_t v[7] = {s->frames, s->composite_ns, s->present_ns, s->accel_copies, s->lfb_bytes, s->damage_px, s->copy_bytes};
        for (unsigned k = 0; k < 7; k++) put64(payload + k * 8, v[k]);
        reply(d, i, p->serial, p->request, 0, payload, sizeof(v));
        return;
    }
    case DESK_AT_MENU: {
        char row[DESK_AT_PAYLOAD_MAX];
        int r = desk_shell_areatest_menu(d, (int)p->values[0], p->values[1], row, sizeof(row));
        reply(d, i, p->serial, p->request, r, row, r >= 0 ? strlen(row) : 0);
        return;
    }
    case DESK_AT_FRAMES:
        if (desk_selftest_kind()) { reply(d, i, p->serial, p->request, -EBUSY, NULL, 0); return; }
        watch.frames_client = i; watch.frames_serial = p->serial; watch.frames_pid = c->pid;
        desk_selftest_begin(d, DESK_SELFTEST_FRAMES, d->now_ns);
        reply(d, i, p->serial, p->request, 0, NULL, 0);
        return;
    case DESK_AT_WINDOW: {
        for (int k = 0; k < DESK_CLIENTS; k++) {
            const struct desk_client *w = &d->clients[k];
            if (!w->window || w->window_id != p->values[0]) continue;
            uint32_t first = w->damage_ns && w->launched_ns && w->damage_ns >= w->launched_ns ?
                (uint32_t)((w->damage_ns - w->launched_ns) / 1000000ull) : UINT32_MAX;
            uint32_t idle = since_ms(d, w->last_damage_ns);
            uint32_t flags = (w->unresponsive ? DESK_AT_WINDOW_UNRESPONSIVE : 0) | (w->minimized ? DESK_AT_WINDOW_MINIMIZED : 0) |
                             (w->closing ? DESK_AT_WINDOW_CLOSING : 0) | (d->focus == k ? DESK_AT_WINDOW_FOCUSED : 0);
            const struct desk_box shot = desk_outer(w);   /* fx-areashots: the rectangle of the window's screenshot */
            /* fx-areafix1: ms since the latest frame that was not a caret blink
             * (caret_damage.h; until the first one, since the first frame),
             * the caret blinks, and how long the desktop's latest PING has
             * waited for its answer (0 answered). */
            uint32_t content = w->content_damage_ns ? since_ms(d, w->content_damage_ns) : idle;
            uint32_t ping = w->ping_pending ? since_ms(d, w->ping_sent_ns) : 0;
            if (ping == UINT32_MAX) ping = 0;
            /* fx-areafix2: then the unrelated windows covering it (count, topmost id and process). */
            uint32_t over_id, over_pid, over = covering(d, k, &over_id, &over_pid);
            uint32_t v[15] = {w->internal ? d->self_pid : w->pid, first, idle, w->damages, flags,
                              (uint32_t)shot.x, (uint32_t)shot.y, (uint32_t)shot.w, (uint32_t)shot.h,
                              content, w->caret_damages, ping, over, over_id, over_pid};
            for (unsigned n = 0; n < 15; n++) desk_put32(payload + n * 4, v[n]);
            reply(d, i, p->serial, p->request, 0, payload, sizeof(v));
            return;
        }
        reply(d, i, p->serial, p->request, -ESRCH, NULL, 0);
        return;
    }
    case DESK_AT_KEY: {
        uint32_t v[7] = {0};
        int r = desk_shell_areatest_key(d, p->values[0], v);
        for (unsigned n = 0; n < 7; n++) desk_put32(payload + n * 4, v[n]);
        reply(d, i, p->serial, p->request, r, payload, sizeof(v));
        return;
    }
    case DESK_AT_STANDBY:
        reply(d, i, p->serial, p->request, desk_shell_areatest_standby(d), NULL, 0);
        return;
    case DESK_AT_INPUT: {
        if (p->values[0] != CIUKI_INPUT_KEY || !p->values[1] || p->values[1] > 767 || p->values[2] > 2) {
            reply(d, i, p->serial, p->request, -EINVAL, NULL, 0); return;
        }
        struct ciuki_input_event e;
        memset(&e, 0, sizeof(e));
        e.type = CIUKI_INPUT_KEY; e.code = (int32_t)p->values[1]; e.value = (int32_t)p->values[2];
        e.monotonic_ns = d->now_ns;
        desk_input(d, &e);
        reply(d, i, p->serial, p->request, 0, NULL, 0);
        return;
    }
    case DESK_AT_END_TASK_DIALOG: {   /* fx-q3stab round 2: the driver presses End Task as a user does */
        uint32_t v[DESK_AT_END_TASK_BYTES / 4];
        int r = desk_shell_areatest_end_task(d, v);
        for (unsigned n = 0; n < DESK_AT_END_TASK_BYTES / 4; n++) desk_put32(payload + n * 4, v[n]);
        reply(d, i, p->serial, p->request, r, payload, r ? 0 : DESK_AT_END_TASK_BYTES);
        return;
    }
    case DESK_AT_MENU_SHOW: {   /* fx-areashots */
        uint16_t path[AT_SHOW_DEPTH];
        for (unsigned k = 0; k < AT_SHOW_DEPTH; k++) path[k] = (uint16_t)(p->values[1 + k / 2] >> (16 * (k & 1)));
        int r = desk_shell_areatest_menu_show(d, p->values[0] & 0xffu, (int)(p->values[0] >> 8), path);
        reply(d, i, p->serial, p->request, r, NULL, 0);
        return;
    }
    default:
        reply(d, i, p->serial, p->request, -EINVAL, NULL, 0);
    }
}

int desk_areatest_frames_pending(void) { return watch.frames_client >= 0; }

void desk_areatest_frames_answer(struct desktop *d, const char *line, size_t length)
{
    int i = watch.frames_client;
    watch.frames_client = -1;
    if (i < 0 || i >= DESK_CLIENTS) return;
    const struct desk_client *c = &d->clients[i];
    if (c->channel < 0 || !c->selftest || c->pid != watch.frames_pid) return;   /* the driver has gone */
    /* fx-areafix1: the script's line is longer than a payload; the compact form keeps every figure the
     * driver reads, "complete=" first (model.h at_frames_compact). */
    char compact[DESK_AT_PAYLOAD_MAX + 1];
    size_t n = at_frames_compact(line, length, compact, sizeof(compact));
    reply(d, i, watch.frames_serial, DESK_AT_FRAMES, 0, compact, n);
}
