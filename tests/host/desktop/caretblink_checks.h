/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include "../../../apps/libdeskui/internal.h"
static void caretblink_check(struct du_ui *u)
{
    u->now=1000000000ull;u->input_blink_ms=120;
    du_window_focus(u,1);du_caret_restart(u);
    struct du_rect r=du_active_text_caret(u);
    assert(r.w>0 && r.h>0);
    assert(du_next_deadline(u)==1120000000ull);
    u->dirty=0;u->update_count=0;u->dialog_dirty=0;
    du_tick(u,1119999999ull);assert(u->input_caret_on);
    du_tick(u,1120000000ull);assert(!u->input_caret_on);
    assert(u->dirty==3 && u->invalid.x==r.x && u->invalid.y==r.y && u->invalid.w==r.w && u->invalid.h==r.h);
    assert(du_next_deadline(u)==1240000000ull);
    du_tick(u,1240000000ull);assert(u->input_caret_on);
    du_tick(u,1360000000ull);assert(!u->input_caret_on);
    du_caret_restart(u);assert(u->input_caret_on && u->input_caret_deadline==1480000000ull);
    u->input_blink_ms=0;du_caret_restart(u);du_tick(u,9000000000ull);
    assert(u->input_caret_on && du_next_deadline(u)==UINT64_MAX);
    u->input_blink_ms=200;du_caret_restart(u);du_window_focus(u,0);
    u->dirty=0;u->update_count=0;du_tick(u,10000000000ull);
    assert(!u->dirty && !du_active_text_caret(u).w && du_next_deadline(u)==UINT64_MAX);
    du_window_focus(u,1);assert(u->input_caret_on && du_next_deadline(u)==10200000000ull);
}
