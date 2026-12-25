/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2: the console desktop's side of the same-user console
 * bridge (console_bridge.h). Each request runs the code the desktop already
 * runs for the same action from its own clients and menus:
 *   LAUNCH        desk_task_launch (Start menu, Run, Task Scheduler), or
 *                 "shell-open": d->open_path, the double-click's shell open
 *                 (fm_launch_resolve: shortcuts, Win32/DOS programs, PIF,
 *                 documents by association); the reply carries the outcome
 *                 (DESK_LAUNCH_BRIDGE, desk_console_bridge_completed)
 *   RELOAD        the Control Panel's DESK_SETTINGS_RELOAD (want_reload)
 *   SOUND_RELOAD  d->sound_request(DESK_SETTINGS_SOUND_RELOAD)
 *   DISPLAY       d->display_set, persisted like the Control Panel's Apply
 *   VOLUME        DESK_SETTINGS_MASTER (mixer_set or the shell's volume)
 *   POWER         Stand by and Hibernate: desk_shell_remote_sleep, the same
 *                 sequence as the system power request (fx-sshfix round 2:
 *                 lParam 0, resume lock); Log Off's Yes (want_power 3)
 *   FONTS         the Control Panel's Fonts folder service (fonts_service.c)
 *                 with the desktop's own registry exchange; worker thread
 *   JOYSTICK      d->joystick_control, the Game Controllers broker
 * desk_console_bridge_start runs once the shell is up (beside the Task
 * Scheduler); desk_console_bridge_tick drains requests on the frame thread. */
#include "console_bridge.h"
#include "desktop.h"
#include "settings_catalog.h"
#include "win32_adapter.h"
#include "../control/fonts_service.h"
#include "../logon/sys_ciuki.h"
#include <ciuki/runtime.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static struct desk_bridge *bridge;
/* fx-sshfix L5: set by the frame thread (desk_console_bridge_tick): the
 * user's desktop is up and no desktop gate (the G32 logon or lock screen of
 * an image without LOGON, a gate scenario) covers it. */
static int bridge_open;
/* 0 while requests may run; EACCES while the console is locked or at the
 * logon screen. Worker and frame thread: the desktop's own state through
 * bridge_open, the kernel's trusted gate (LOCK, the unlock and Ctrl+Alt+Del
 * screens, not yet activated) through call 101 REMOTE_SESSION_QUERY of
 * this console session (console_state, fx-sshfix). A kernel without the
 * field (0) or the operation leaves the desktop's own state. */
static int available(void *ctx)
{
    (void)ctx;
    if (!__atomic_load_n(&bridge_open, __ATOMIC_ACQUIRE)) return -EACCES;
    struct ciuki_security_args a; struct ciuki_security_remote q;
    memset(&a, 0, sizeof(a)); memset(&q, 0, sizeof(q));
    a.version = 1; a.size = 64; a.operation = CIUKI_SECURITY_REMOTE_SESSION_QUERY;
    q.version = 1; q.size = sizeof(q);
    if (!lgn_client_ciuki.security(lgn_client_ciuki.ctx, &a, NULL, 0, &q, sizeof(q)) &&
        q.console_state == CIUKI_SECURITY_CONSOLE_TRUSTED) return -EACCES;
    return 0;
}

static int font_system(void *ctx, struct ciuki_system_font *r)
{
    (void)ctx;
    return (int32_t)ciuki_syscall(CIUKI_SYS_RECOVERY, CIUKI_RECOVERY_FONT, (uint32_t)(uintptr_t)r, sizeof(*r), 0, 0, 0);
}
static struct cp_font_services font_services = {.system = font_system, .registry = desk_w32_exchange,
    .native_path = desk_w32_native_path, .windows_path = desk_w32_windows_path};
#define FONT_ROWS 256u
static int font_match(const struct cp_font_entry *f, const char *name)
{
    char both[2 * CIUKI_FONT_NAME_MAX + 2];
    snprintf(both, sizeof(both), "%s %s", f->family, f->style);
    return f->installed && (!strcasecmp(f->family, name) || !strcasecmp(both, name) || !strcasecmp(f->file, name));
}
/* Worker thread: the Fonts folder service waits for the registry broker. */
static void fonts(const struct desk_bridge_request *q, struct desk_bridge_reply *r)
{
    if (q->values[0] == DESK_BRIDGE_FONTS_INSTALL) { r->result = cp_font_service_install(&font_services, q->argument, 1); return; }
    struct cp_font_entry *list = calloc(FONT_ROWS, sizeof(*list));
    if (!list) { r->result = -ENOMEM; return; }
    int n = cp_font_service_catalog(&font_services, list, FONT_ROWS);
    if (n < 0) r->result = n;
    else if (q->values[0] == DESK_BRIDGE_FONTS_REMOVE) {
        r->result = -ENOENT;
        for (int i = 0; i < n; i++) if (font_match(&list[i], q->argument)) { r->result = cp_font_service_remove(&font_services, &list[i]); break; }
    } else {
        size_t used = 0; unsigned i = q->values[1];
        for (; i < (unsigned)n; i++) {
            char line[DESK_BRIDGE_TEXT];
            int k = snprintf(line, sizeof(line), "%s%s%s\t%s\n", list[i].family, list[i].style[0] ? " " : "", list[i].style, list[i].file);
            if (k < 0 || used + (size_t)k >= sizeof(r->text)) break;
            memcpy(r->text + used, line, (size_t)k + 1); used += (size_t)k;
        }
        r->values[0] = i < (unsigned)n ? i : 0; r->values[1] = (uint32_t)n; r->result = 0;
    }
    free(list);
}
int desk_console_bridge_launch(struct desktop *d, const struct desk_bridge_request *q)
{
    int e = desk_bridge_validate(q);
    if (e || q->op != DESK_BRIDGE_LAUNCH) return e ? e : -EINVAL;
    if (!d->shell || d->sh.gate || d->sh.user_gate) return -EACCES;
    if (d->power.state) return -EBUSY;
    if (q->values[0] == DESK_BRIDGE_LAUNCH_ARGV) {
        const char *args[DESK_BRIDGE_ARGC_MAX];
        int n = desk_bridge_unpack_args(q, args, DESK_BRIDGE_ARGC_MAX);
        if (n < 0) return n;
        return n ? desk_task_launch_args(d, q->program, args, (unsigned)n) : desk_task_launch(d, q->program, NULL);
    }
    if (!strcmp(q->program, DESK_BRIDGE_SHELL_OPEN))
        return d->open_path ? d->open_path(d, q->argument) : -ENOSYS;
    return desk_task_launch(d, q->program, q->argument[0] ? q->argument : NULL);
}
static void apply(void *ctx, const struct desk_bridge_request *q, struct desk_bridge_reply *r)
{
    struct desktop *d = ctx;
    if (q->op == DESK_BRIDGE_FONTS) { fonts(q, r); return; }
    /* fx-sshfix L5: also checked by available() before every request. */
    if (!d->shell || d->sh.gate || d->sh.user_gate) { r->result = -EACCES; return; }   /* logon screen or locked */
    switch (q->op) {
    case DESK_BRIDGE_ANIMATION_TRACE:
        r->result = desk_trace_arm(d,q->values[0]);
        break;
    case DESK_BRIDGE_LAUNCH: {
        /* fx-sshfix L6: a registered program by the Start menu's path, or
         * any path by the double-click's shell open; the reply waits for
         * the outcome of a launch that is still running. */
        if (d->power.state) { r->result = -EBUSY; break; }
        desk_launch_origin(d, DESK_LAUNCH_BRIDGE, NULL);
        d->launch_request.serial = desk_bridge_token(bridge);
        d->launch_request.opcode = DESK_LAUNCH;
        snprintf(d->launch_request.argument, sizeof(d->launch_request.argument), "%s", q->argument);
        d->launch_deferred = 0;
        int result = desk_console_bridge_launch(d, q);
        if (!result && d->launch_deferred) desk_bridge_defer(bridge);
        memset(&d->launch_request, 0, sizeof(d->launch_request)); d->launch_deferred = 0;
        r->result = result;
        break;
    }
    case DESK_BRIDGE_RELOAD:
        if (desk_session_busy(d)) { r->result = -EBUSY; break; }
        d->sh.want_reload |= 1; d->sh.user_reload = 1; r->result = 0;
        break;
    case DESK_BRIDGE_SOUND_RELOAD:
        r->result = desk_session_busy(d) ? -EBUSY : d->sound_request ? d->sound_request(d, -1, DESK_SETTINGS_SOUND_RELOAD, 0, q->serial) : -ENODEV;
        break;
    case DESK_BRIDGE_DISPLAY:
        if (desk_session_busy(d) || d->display_reply_mode) { r->result = -EBUSY; break; }
        d->display_requested_rate = q->values[1];
        r->result = d->display_set ? d->display_set(d, (uint16_t)q->values[0]) : -ENOSYS;
        d->display_requested_rate = 0;
        if (!r->result && d->display_pending) {
            /* Persisted after the complete new frame, as the Control Panel's
             * Apply; no client to answer (the bridge replied "accepted"). */
            d->display_reply_client = -1; d->display_reply_pid = 0; d->display_reply_serial = q->serial;
            d->display_reply_mode = (uint16_t)q->values[0]; d->display_reply_preview = 0;
        }
        break;
    case DESK_BRIDGE_VOLUME:
        if (d->power.state || d->mixer_reply_active) { r->result = -EBUSY; break; }
        if (d->mixer_async) {
            r->result = d->mixer_set ? d->mixer_set(d, q->values[0], q->values[1], q->values[2]) : -ENODEV;
            if (!r->result) { d->mixer_reply_active = 1; d->mixer_reply_client = -1; d->mixer_reply_pid = 0; d->mixer_reply_serial = q->serial; d->mixer_reply_request = DESK_SETTINGS; }
        } else if (d->mixer_fd < 0) r->result = -ENODEV;
        else {
            d->sh.volume = (int)((q->values[0] + q->values[1]) / 2); d->sh.muted = (int)q->values[2];
            d->sh.want_mixer = 1; r->result = 0;
            desk_damage_add(&d->damage, desk_taskbar(d), d->width, d->height);
        }
        break;
    case DESK_BRIDGE_POWER:
        if (d->power.state || d->sh.want_standby || desk_session_busy(d)) { r->result = -EBUSY; break; }
        if (q->values[0] == DESK_BRIDGE_POWER_LOGOFF) { d->sh.want_power = 3; r->result = 0; }
        else r->result = desk_shell_remote_sleep(d, q->values[0] != DESK_BRIDGE_POWER_STANDBY, 0, !!(q->values[1] & DESK_BRIDGE_POWER_FORCE));
        break;
    case DESK_BRIDGE_QUERY:
        r->values[0] = d->width; r->values[1] = d->height; r->values[2] = d->display_mode;
        r->values[3] = (uint32_t)d->sh.volume; r->values[4] = (uint32_t)d->sh.muted; r->values[5] = (uint32_t)d->sh.mixer_state;
        r->result = 0;
        break;
    case DESK_BRIDGE_JOYSTICK: {
        struct ciuki_joystick_control j; memcpy(&j, q->argument, sizeof(j));
        r->result = d->power.state ? -EBUSY : d->joystick_control ? d->joystick_control(d, &j) : -ENODEV;
        memcpy(r->text, &j, sizeof(j));
        break;
    }
    default: r->result = -EINVAL;
    }
}
static void log_line(void *ctx, const char *line) { (void)ctx; fprintf(stderr, "%s\n", line); }
static void wake(void *ctx) { desk_wake(ctx); }
int desk_console_bridge_start(struct desktop *d)
{
    if (bridge) return 0;
    struct desk_bridge_io io = {.ctx = d, .sys = &lgn_client_ciuki, .apply = apply, .log = log_line, .wake = wake,
                                .worker_ops = 1u << DESK_BRIDGE_FONTS, .available = available};
    struct desk_bridge *b = desk_bridge_create(&io);
    if (!b) return -ENOMEM;
    int e = desk_bridge_listen(b);
    if (!e) e = desk_bridge_start(b);
    if (e) { fprintf(stderr, "[desktop] console bridge unavailable error=%d\n", e); desk_bridge_destroy(b); return e; }
    bridge = b;
    return 0;
}
void desk_console_bridge_tick(struct desktop *d)
{
    __atomic_store_n(&bridge_open, d->shell && !d->sh.gate && !d->sh.user_gate, __ATOMIC_RELEASE);   /* fx-sshfix L5 */
    if (bridge) (void)desk_bridge_drain(bridge);
}
void desk_console_bridge_completed(struct desktop *d, uint32_t token, int result)
{
    (void)d;
    if (bridge) desk_bridge_complete(bridge, token, result);
}
