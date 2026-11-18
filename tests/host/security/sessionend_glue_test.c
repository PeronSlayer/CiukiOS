/* SPDX-License-Identifier: MIT
 * fx-sessionend: the desktop glue of the session-end card
 * (apps/desktop/session_screen.c) with the production view, mapping and
 * compositor system scene. The desktop's G3 session and power sequence are
 * stubs here (their own suites are tests/host/desktop end_session_test.h and
 * shutdown_sequence_test.h); this checks what the glue decides:
 *  - the card covers the query, steps aside while the program in turn
 *    shows its own prompt, and comes back after it;
 *  - an unchanged state binds no new frame (no repaint loop);
 *  - the End Task question, Force, Cancel and the veto notice reach the
 *    existing actions through Tab/Enter/Esc/access keys and clicks;
 *  - keys of the query phase without controls still go to the program;
 *  - Log Off holds the card until LOGON (or the interim gate) takes over. */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/logon/frame.h"
#include "../../../apps/desktop/theme.h"
#include "../../../apps/desktop/session_screen.h"
#include "../../../apps/desktop/l10n.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void desk_sescreen_reconcile(struct desktop *);
int desk_sescreen_input(struct desktop *, const struct ciuki_input_event *);
int desk_sescreen_shown(const struct desktop *);
void desk_sescreen_vetoed(struct desktop *, const char *);
void desk_sescreen_hold(struct desktop *);

/* ---- stubs of the desktop (client.c, input.c) ---- */
static unsigned at_, count_ = 2, done_, total_; static const char *name_ = "CiukNote", *waiting_; static int prompt_, cancelable_ = 1;
static int choice = -2, forced, cancelled, themed;
int desk_session_progress(struct desktop *d, unsigned *at, unsigned *count, const char **name, int *prompt)
{ (void)d; *at = at_; *count = count_; *name = name_; *prompt = prompt_; return 1; }
int desk_power_progress(struct desktop *d, unsigned *done, const char **waiting) { (void)d; *done = done_; *waiting = waiting_; return (int)total_; }
int desk_power_cancelable(const struct desktop *d) { (void)d; return cancelable_; }
void desk_end_task_choice(struct desktop *d, int end) { choice = end; memset(&d->end_task, 0, sizeof(d->end_task)); }
void desk_power_force(struct desktop *d) { (void)d; forced++; }
void desk_power_cancel(struct desktop *d) { cancelled++; d->power.state = DESK_POWER_IDLE; }
void desk_theme_changed(struct desktop *d) { (void)d; themed++; }
void desk_cursor_update(struct desktop *d) { (void)d; }

static struct desktop d;
static int no_upload(int display, int surface, const struct ciuki_rect *r) { (void)display; (void)surface; (void)r; return 0; }
static int key(unsigned code)
{
    struct ciuki_input_event e = {.type = CIUKI_INPUT_KEY, .code = (int)code, .value = 1};
    return desk_sescreen_input(&d, &e);
}
static const struct lui *view(void) { return d.system_context ? ((const struct lui_frame *)d.system_context)->ui : NULL; }
static unsigned binds(void)
{
    struct lui_frame_stats s; lui_frame_stats_take((struct lui_frame *)d.system_context, &s); return s.binds;
}
int main(void)
{
    du_screen_init(&d, 1024, 768);
    d.pixels = calloc(1024 * 768, 4); assert(d.pixels);
    d.ops.present = no_upload; d.shell = 1; d.now_ns = 1000000000ull; d.realtime_second = 1794959220; d.mouse_x = d.mouse_y = 5;

    /* Log Off confirmed: the query covers the screen at once. */
    d.session.state = DESK_SESSION_QUERY; d.session.action = 3;
    desk_sescreen_reconcile(&d);
    assert(desk_sescreen_shown(&d) && d.system_paint && view());
    assert(view()->se.action == LUI_SE_LOGOFF && strstr(view()->se.body, "CiukNote") && view()->se.total == 2);
    (void)binds();
    for (int i = 0; i < 50; i++) { d.now_ns += 10000000ull; desk_sescreen_reconcile(&d); }
    assert(!binds());   /* nothing changed: no frame */
    /* The query phase has no controls: keys still reach the program in turn, clicks never reach the hidden desktop. */
    assert(key(DU_KEY_ESC) == 0 && key(DU_KEY_TAB) == 0);
    struct ciuki_input_event click = {.type = CIUKI_INPUT_BUTTON, .code = CIUKI_BUTTON_LEFT, .value = 1};
    assert(desk_sescreen_input(&d, &click) == 1);
    /* The next program: one partial frame. */
    at_ = 1; name_ = "Paint";
    desk_sescreen_reconcile(&d);
    assert(binds() == 1 && strstr(view()->se.body, "Paint"));
    /* It shows its own prompt: the card steps aside, then returns. */
    prompt_ = 1; themed = 0;
    desk_sescreen_reconcile(&d);
    assert(!desk_sescreen_shown(&d) && !d.system_paint && themed == 1);
    prompt_ = 0;
    desk_sescreen_reconcile(&d);
    assert(desk_sescreen_shown(&d) && d.system_paint);

    /* Not responding: End Now / Cancel on the card. */
    d.end_task.kind = DESK_HANG_NOT_RESPONDING; d.end_task.session = 1; strcpy(d.end_task.name, "SETUP");
    desk_sescreen_reconcile(&d);
    assert(view()->se.buttons == 2 && strstr(view()->se.body, "SETUP"));
    assert(key(DU_KEY_ENTER) == 1 && choice == 0);   /* Cancel is the default */
    d.end_task.kind = DESK_HANG_NOT_RESPONDING; d.end_task.session = 1;
    desk_sescreen_reconcile(&d);
    char plain[48]; unsigned end = desk_sescreen_label(_("&End Now"), plain, sizeof(plain));
    assert(key(end) == 1 && choice == 1);
    /* A DOS program: Yes (acceptance presses its access key). */
    d.end_task.kind = DESK_HANG_DOS; d.end_task.session = 1;
    desk_sescreen_reconcile(&d);
    unsigned yes = desk_sescreen_label(_("&Yes"), plain, sizeof(plain));
    choice = -2; assert(key(yes) == 1 && choice == 1);
    desk_sescreen_reconcile(&d);

    /* A silent veto: the notice, OK, the desktop. */
    desk_sescreen_vetoed(&d, "WordPad");
    d.session.state = DESK_SESSION_IDLE;
    desk_sescreen_reconcile(&d);
    assert(desk_sescreen_shown(&d) && view()->se.title[0] && strstr(view()->se.body, "WordPad"));
    assert(key(DU_KEY_ENTER) == 1);
    desk_sescreen_reconcile(&d);
    assert(!desk_sescreen_shown(&d) && !d.system_paint);

    /* Shut Down: closing, Esc cancels as the old Cancel did. */
    d.power.state = DESK_POWER_CLOSING; d.power.action = 2; total_ = 3; done_ = 1; waiting_ = "Quake III Arena";
    desk_sescreen_reconcile(&d);
    assert(desk_sescreen_shown(&d) && view()->se.action == LUI_SE_SHUTDOWN && view()->se.done == 1 && view()->se.total == 3);
    struct ciuki_input_event motion = {.type = CIUKI_INPUT_MOTION, .value = 1, .value2 = 1};
    assert(desk_sescreen_input(&d, &motion) == 0);   /* the pointer moves through the ordinary path */
    assert(key(DU_KEY_ESC) == 1 && cancelled == 1);
    desk_sescreen_reconcile(&d);
    assert(!desk_sescreen_shown(&d));
    /* Some programs are still running: Force. */
    d.power.state = DESK_POWER_BUSY; strcpy(d.power.text, "Some programs are still running:\nQuake III Arena");
    desk_sescreen_reconcile(&d);
    unsigned force = desk_sescreen_label(_("&Force"), plain, sizeof(plain));
    assert(key(force) == 1 && forced == 1);
    /* A click on Cancel (mapped through the screen). */
    const struct lui *u = view();
    struct du_rect b = u->items[1].box;
    for (unsigned y = 0; y < d.height; y++) for (unsigned x = 0; x < d.width; x++) {
        d.mouse_x = (int)x; d.mouse_y = (int)y; lui_frame_pointer(&d, (struct lui *)u);
        if (u->mouse_x == b.x + b.w / 2 && u->mouse_y == b.y + b.h / 2) goto found;
    }
    assert(!"Cancel unreachable");
found:
    assert(desk_sescreen_input(&d, &click) == 1 && cancelled == 2);
    desk_sescreen_reconcile(&d);

    /* Log Off hands over to LOGON: the card is held, then the interim gate (no LOGON) releases it. */
    d.power.state = DESK_POWER_RETRY; d.power.action = 3;
    desk_sescreen_reconcile(&d);
    assert(desk_sescreen_shown(&d) && !strcmp(view()->se.body, _("Saving your settings and closing your programs.")));
    desk_sescreen_hold(&d);
    d.power.state = DESK_POWER_IDLE;
    desk_sescreen_reconcile(&d);
    assert(desk_sescreen_shown(&d) && key(DU_KEY_ENTER) == 1);   /* held: nothing reaches the desktop */
    d.sh.user_gate = 1;
    desk_sescreen_reconcile(&d);
    assert(!desk_sescreen_shown(&d));
    d.sh.user_gate = 0;
    /* A LOGON that never takes over releases the hold after its bound. */
    d.power.state = DESK_POWER_RETRY;
    desk_sescreen_reconcile(&d); desk_sescreen_hold(&d); d.power.state = DESK_POWER_IDLE;
    d.now_ns += 14000000000ull; desk_sescreen_reconcile(&d); assert(desk_sescreen_shown(&d));
    d.now_ns += 2000000000ull; desk_sescreen_reconcile(&d); assert(!desk_sescreen_shown(&d));
    printf("PASS session-end glue\n");
    return 0;
}
