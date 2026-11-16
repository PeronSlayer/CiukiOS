/* SPDX-License-Identifier: MIT */
#include "replay_base.h"
#include "caretblink_checks.h"
#include "../../../apps/libdeskui/textarea.h"
#include "resize_transport.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
static struct du_ui u,tool;
static struct du_window window;
static uint32_t pixels[400*300], dialog_pixels[400*300];
int main(void)
{
    du_init(&u,pixels,400,300);
    du_add(&u,DU_EDIT,1,(struct du_rect){10,10,200,24},"text");du_focus(&u,1);
    caretblink_check(&u);
    struct du_widget *w=&u.widgets[0];w->kind=DU_COMBO;w->editable=1;
    caretblink_check(&u);
    struct du_textarea ta;assert(!du_ta_init(&ta,1024));
    w->kind=DU_TEXTAREA;w->data=&ta;w->box=(struct du_rect){10,10,300,120};
    caretblink_check(&u);ta.readonly=1;caretblink_check(&u);du_ta_free(&ta);w->data=NULL;
    w->kind=DU_CANVAS;w->box=(struct du_rect){10,10,200,24};du_masked_field(w,"****",6);
    caretblink_check(&u);
    w->kind=DU_EDIT;w->secret=0;du_set_text(w,"text");w->box=(struct du_rect){10,10,200,24};
    du_input(&u,&(struct ciuki_input_event){.type=CIUKI_INPUT_TEXT,.source=2,.code='Z',.monotonic_ns=u.now+1});
    assert(u.input_caret_on && u.input_caret_deadline==u.now+200000000ull);
    du_input_box(&u,99,"Input","Name:","value");
    u.dialog.items[u.dialog.focus].anchor=u.dialog.items[u.dialog.focus].cursor;
    assert(du_active_text_caret(&u).w==1);caretblink_check(&u);
    /* A native owned dialog has its own activation and canvas. Main-window
     * caret publication stays empty, but the shared event loop must wake it. */
    du_dialog_window(&u,dialog_pixels,400,300);u.dialog_shown=1;u.dialog_focused=1;u.focused_window=0;
    u.input_blink_ms=100;u.now=11000000000ull;du_caret_restart(&u);
    assert(!du_active_text_caret(&u).w && du_next_deadline(&u)==11100000000ull);
    u.dialog_dirty=0;u.dirty=0;du_tick(&u,11100000000ull);
    assert(!u.input_caret_on && u.dialog_dirty==2 && !u.dirty);
    du_render_dialog(&u);assert(!u.dialog_dirty);
    u.dialog.modeless=1;u.dialog_focused=0;u.focused_window=1;
    u.input_caret_deadline=11200000000ull;u.input_caret_on=1;u.dialog_dirty=0;
    assert(du_active_text_caret(&u).w==1 && du_next_deadline(&u)==11200000000ull);
    du_tick(&u,11200000000ull);assert(!u.input_caret_on && u.dirty==3 && !u.dialog_dirty);
    du_dialog_close(&u);du_release(&u);
    /* A caller passing infinity still wakes for the real toolkit deadline. */
    du_init(&u,pixels,400,300);du_add(&u,DU_EDIT,1,(struct du_rect){10,10,200,24},"");du_focus(&u,1);
    int descriptors[2];assert(!pipe(descriptors));window.ui=&u;window.channel=descriptors[0];
    uint64_t start=du_now();u.now=start;u.input_blink_ms=80;du_caret_restart(&u);u.dirty=0;
    assert(!du_window_wait(&window,UINT64_MAX));uint64_t elapsed=du_now()-start;
    assert(elapsed>=70000000ull && elapsed<1000000000ull);
    du_window_focus(&u,0);u.dirty=0;du_init(&tool,pixels,400,300);
    du_add(&tool,DU_EDIT,1,(struct du_rect){10,10,200,24},"");du_focus(&tool,1);
    start=du_now();tool.now=start;tool.input_blink_ms=80;du_caret_restart(&tool);tool.dirty=0;
    window.owned_tools[0].state=2;window.owned_tools[0].tool=&tool;
    assert(!du_window_wait(&window,UINT64_MAX));elapsed=du_now()-start;
    assert(elapsed>=70000000ull && elapsed<1000000000ull);
    close(descriptors[0]);close(descriptors[1]);du_release(&u);du_release(&tool);
    puts("PASS caret wait: caller infinity clamped for focused main edit and owned tool edit");
    rt_reset();assert(!du_window_open(&window,&u,3,400,300,"Caret broadcast"));
    du_add(&u,DU_EDIT,1,(struct du_rect){10,10,200,24},"");du_focus(&u,1);
    du_init(&tool,pixels,400,300);du_add(&tool,DU_EDIT,1,(struct du_rect){10,10,200,24},"");du_focus(&tool,1);
    window.owned_tools[0].tool=&tool;
    struct ciuki_message settings;desk_message(&settings,DESK_INPUT_STATE,12+DESK_INPUT_LEGACY_VALUES*4);
    settings.data[0]=DESK_SHELL_VERSION;settings.data[2]=DESK_RESIZE_MINOR;
    desk_put32(settings.data+4+3*4,0);rt_push(&settings);assert(du_window_turn(&window,du_now())>0);
    assert(!u.input_blink_ms && u.input_caret_on && !tool.input_blink_ms && tool.input_caret_on);
    tool.now=0;desk_put32(settings.data+4+3*4,200);rt_push(&settings);assert(du_window_turn(&window,du_now())>0);
    assert(u.input_blink_ms==200 && u.input_caret_on && tool.input_blink_ms==200 && tool.input_caret_on);
    assert(tool.input_caret_deadline==u.now+200000000ull);
    window.owned_tools[0].tool=NULL;du_window_destroy(&window);du_release(&tool);
    assert(!rt_surfaces() && !rt_mappings() && !rt_handles());
    puts("PASS caret settings: production input_settings broadcast updates running main and owned tool, restarting visible at current time");
    puts("PASS caret clock: edit, editable combo, textarea, injected text, modal/owned dialog, exact deadlines, rectangle damage, steady and focus");
    return 0;
}
