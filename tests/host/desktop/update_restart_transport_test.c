/* SPDX-License-Identifier: MIT -- fx-smallfix: the CiukiOS Update window's
 * Restart now request must survive the desktop's parser and admission, and a
 * refusal must reach the window. The old encoding carried an empty argument
 * field that desk_parse refuses, so the request vanished silently. */
#include "replay_base.h"
#include "../../../apps/desktop/welcome_policy.h"
#include <ciuki/abi.h>
#define main update_guest_main
#include "../../../apps/accessories/update_gui.c"
#undef main
#include <assert.h>
static struct ciuki_message captured;
static unsigned queued;
static int refused;
int du_window_queue(struct du_window *w, struct ciuki_message *message)
{
    (void)w; message->data[0] = DESK_SHELL_VERSION; message->data[2] = DESK_RESIZE_MINOR;
    captured = *message; queued++; return 0;
}
void upd_restart_refused(struct upd_app *a, int result) { (void)a; refused = result; }
static int notes_refused;
void upd_notes_refused(struct upd_app *a, int result) { (void)a; notes_refused = result; }
int main(void)
{
    struct upd_main *m = calloc(1, sizeof(*m)); assert(m);
    assert(!update_restart(m) && queued == 1);
    struct desk_packet p;
    assert(desk_parse(&captured, 1, NULL, &p));                         /* old code: parser refused the message */
    assert(p.opcode == DESK_LAUNCH && !strcmp(p.title, "restart") && !p.argument[0] && p.serial == m->serial);
    assert(desk_update_restart("update", p.title, p.argument));        /* desktop admission */
    /* A refusal TASK_RESULT for this serial is reported; others are ignored. */
    struct desk_packet r = { .opcode = DESK_TASK_RESULT, .request = DESK_LAUNCH, .serial = m->serial + 1, .result = -EBUSY };
    update_message(&m->window, &r, m); assert(!refused);
    r.serial = m->serial; update_message(&m->window, &r, m); assert(refused == -EBUSY);
    /* fx-updatedist: a refusal of the release-notes request (its own serial) is reported as such, never as the restart's. */
    refused = 0; m->notes = m->serial + 7; r.serial = m->notes; r.result = -EACCES;
    update_message(&m->window, &r, m); assert(notes_refused == -EACCES && !refused && !m->notes);
    free(m); puts("PASS CiukiOS Update restart transport: parsed, admitted, refusal reported; release-notes refusal kept apart"); return 0;
}
