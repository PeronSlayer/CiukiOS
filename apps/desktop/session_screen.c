/* SPDX-License-Identifier: MIT
 * fx-sessionend: the desktop's side of the full-screen session-end screen
 * (session_screen.h). The card is LOGON_UI's view (apps/logon/ui.c and
 * frame.c) bound as the desktop's system scene: from the confirmation of
 * Log Off, Shut Down or Restart to the moment LOGON conceals the session,
 * the desktop paints the same top bar, card, medallion and title as
 * LOGON_UI's Logging off / Shutting down / Restarting screens, and only
 * the status line and the card's controls change.
 *
 * Covered: the G3 query (except while the program in turn shows its own
 * "save changes?" prompt, which the user must see and answer on the
 * desktop), the End Task question of the session (End Now / Cancel, the
 * DOS Yes / No), a silent veto (OK), and the whole power sequence. After
 * Log Off hands the session to LOGON the card is held, so no desktop frame
 * appears before LOGON's screen. Repaints: lui_session_show marks only the
 * changed texts and controls; frame.c compares and damages only those. */
#include "desktop.h"
#include "session_screen.h"
#include "../logon/frame.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Held after Log Off until LOGON conceals the session (the desktop's
 * presents are then refused) or, on the interim desktop, its own logon gate
 * opens; a LOGON that never takes over releases it after this long. */
#define SESCREEN_HOLD_NS 15000000000ull

struct sescreen {
    const struct desktop *owner;
    struct lui ui;
    struct lui_frame frame;
    int bound;
    int veto, veto_action;
    char veto_name[DESK_TITLE_MAX + 1];
    int held;
    uint64_t held_until;
};
static struct sescreen *S;

static uint64_t host_ms(void *ctx) { const struct desktop *d = ctx; return d ? d->now_ns / 1000000ull : 0; }
static int host_call(void *ctx, unsigned service, uint32_t op, const void *body, size_t n, void *reply, size_t cap,
                     size_t *used, int *status)
{
    (void)ctx; (void)service; (void)op; (void)body; (void)n; (void)reply; (void)cap; (void)used; (void)status;
    return -ENOSYS;   /* the card never talks to LOGON */
}
static struct lui_host host = {NULL, host_ms, host_call, NULL, NULL, NULL, NULL};
/* The top bar clock: local wall time as the tray shows it (UTC plus the
 * system zone's offset, desktop.c desktop_time_refresh). */
static int64_t wall(void *ctx)
{
    const struct desktop *d = ctx;
    if (!d || !d->realtime_second) return -1;
    return (int64_t)d->realtime_second + (int64_t)d->local_offset;
}
static int ensure(struct desktop *d)
{
    if (S && S->owner == d) return 1;
    if (!S) { S = calloc(1, sizeof(*S)); if (!S) return 0; }
    else { memset(S, 0, sizeof(*S)); }
    S->owner = d; host.ctx = d;
    lui_init(&S->ui, &host, d->portrait, 0);
    lui_set_clock(&S->ui, wall);
    return 1;
}
int desk_sescreen_owns(const struct desktop *d) { return d && d->shell; }
int desk_sescreen_shown(const struct desktop *d) { return S && S->owner == d && S->bound; }
int desk_sescreen_cursor(const struct desktop *d) { return desk_sescreen_shown(d) ? (int)lui_pointer_shape(&S->ui) : -1; }
void desk_sescreen_vetoed(struct desktop *d, const char *name)
{
    if (!desk_sescreen_owns(d) || !ensure(d)) return;
    S->veto = 2; S->veto_action = d->session.action;   /* shown once the session is cancelled */
    snprintf(S->veto_name, sizeof(S->veto_name), "%s", name ? name : "");
}
void desk_sescreen_hold(struct desktop *d)
{
    if (!desk_sescreen_owns(d) || !ensure(d) || !S->bound) return;
    S->held = 1; S->held_until = d->now_ns + SESCREEN_HOLD_NS;
}
/* What the card shows now: 1 cover, 0 the desktop. */
static int facts(struct desktop *d, struct desk_se_facts *f)
{
    memset(f, 0, sizeof(*f));
    f->safe = d->safe_mode;
    if (S->veto == 2 && !d->session.state) S->veto = 1;
    if (S->veto == 1 && (d->session.state || d->power.state)) S->veto = 0;   /* a new session replaces the notice */
    if (d->power.state) {
        const struct desk_power_sequence *p = &d->power;
        f->action = p->action; f->cancelable = desk_power_cancelable(d);
        switch (p->state) {
        case DESK_POWER_CLOSING: { const char *w = NULL; f->total = (unsigned)desk_power_progress(d, &f->done, &w); f->name = w; f->phase = DESK_SE_CLOSING; break; }
        case DESK_POWER_RETRY: f->phase = DESK_SE_SAVING; break;
        case DESK_POWER_BUSY: f->phase = DESK_SE_BUSY; f->text = p->text; break;
        case DESK_POWER_FORCE: f->phase = DESK_SE_FORCE; f->text = p->text; break;
        default: f->phase = DESK_SE_DONE; f->text = p->text; f->stopped = p->stopped; break;
        }
        return 1;
    }
    if (S->veto == 1) { f->action = S->veto_action; f->phase = DESK_SE_VETO; f->name = S->veto_name; return 1; }
    if (d->session.state == DESK_SESSION_QUERY) {
        f->action = d->session.action;
        if (d->end_task.kind && d->end_task.session) {
            f->phase = d->end_task.kind == DESK_HANG_DOS ? DESK_SE_DOS : DESK_SE_HUNG; f->name = d->end_task.name;
            return 1;
        }
        unsigned at = 0, count = 0; const char *name = NULL; int prompt = 0;
        (void)desk_session_progress(d, &at, &count, &name, &prompt);
        if (prompt) return 0;   /* the program's own question is answered on the desktop */
        f->phase = DESK_SE_QUERY; f->done = at; f->total = count; f->name = name;
        return 1;
    }
    return 0;
}
static void unbind(struct desktop *d)
{
    if (!S->bound) return;
    S->bound = 0;
    if (d->system_context == &S->frame) { d->system_paint = NULL; d->system_context = NULL; }
    lui_frame_invalidate(&S->frame);
    S->ui.se.action = LUI_SE_NONE;   /* the next session starts with a full frame */
    desk_theme_changed(d);           /* the desktop comes back: one full repaint */
    desk_cursor_update(d);
}
/* Before every frame decision (compositor.c desk_scene_reconcile). */
void desk_sescreen_reconcile(struct desktop *d)
{
    if (!desk_sescreen_owns(d)) return;
    if (!(S && S->owner == d) && !d->power.state && !d->session.state) return;
    if (!ensure(d)) return;
    struct desk_se_facts f;
    int cover = facts(d, &f);
    if (S->held) {
        /* Log Off handed the session to LOGON: keep the last card. */
        if (d->sh.user_gate || cover || d->now_ns >= S->held_until) S->held = 0;
        else cover = -1;
    }
    if (!cover) { unbind(d); return; }
    if (cover > 0) {
        struct lui_session s;
        desk_sescreen_compose(&f, &s);
        lui_session_show(&S->ui, &s);
    }
    lui_set_clock(&S->ui, wall);   /* a new minute repaints the clock only */
    /* Hover: the controls whose hover state changed. The pointer shape is
     * the card's (desk_cursor_update asks desk_sescreen_cursor). */
    lui_frame_pointer(d, &S->ui);
    struct ciuki_input_event motion = {.type = CIUKI_INPUT_MOTION, .value = S->ui.mouse_x, .value2 = S->ui.mouse_y};
    (void)lui_session_input(&S->ui, &motion);
    if (!S->bound || S->ui.dirty || d->system_context != &S->frame) {
        if (!S->bound) fprintf(stderr, "[desktop] session-end screen action=%d phase=%d\n", f.action, f.phase);
        lui_frame_bind(d, &S->frame, &S->ui);
        S->bound = 1;
    }
}
/* Keys and clicks for the card. Returns 1 when the card took the event. */
int desk_sescreen_input(struct desktop *d, const struct ciuki_input_event *e)
{
    if (!desk_sescreen_shown(d)) return 0;
    /* Motion keeps the ordinary path (pointer position, cursor); the hover
     * of the card's buttons follows in desk_sescreen_reconcile. */
    if (e->type == CIUKI_INPUT_RESYNC || e->type == CIUKI_INPUT_ATTENTION || e->type == CIUKI_INPUT_MOTION) return 0;
    if (S->held) return 1;
    int controls = S->ui.se.buttons > 0 || S->ui.se.cancel >= 0;
    /* While the programs are asked and the card offers nothing, keys keep
     * going to the program in turn, as before (its prompt may be opening);
     * clicks never reach the hidden desktop. */
    if (!controls && !d->power.state) return e->type == CIUKI_INPUT_BUTTON;
    if (e->type == CIUKI_INPUT_BUTTON) lui_frame_pointer(d, &S->ui);
    int id = lui_session_input(&S->ui, e);
    if (id < 0) return 1;
    fprintf(stderr, "[desktop] session-end screen choice=%d\n", id);
    switch (id) {
    case DESK_SE_END_NOW: case DESK_SE_YES: desk_end_task_choice(d, 1); break;
    case DESK_SE_NO: desk_end_task_choice(d, 0); break;
    case DESK_SE_FORCE_NOW: desk_power_force(d); break;
    case DESK_SE_OK: S->veto = 0; break;
    case DESK_SE_CANCEL:
        if (d->end_task.kind && d->end_task.session) desk_end_task_choice(d, 0);
        else if (d->power.state) desk_power_cancel(d);
        break;
    default: break;
    }
    return 1;
}
