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
/* fx-sshchk round 7: the message hook hears each WM_SETTINGCHANGE topic (DESK_SETTING_CHANGED). */
static unsigned topic_calls, topic_index, topic_value;
static void topic_hook(struct du_window *w, const struct desk_packet *p, void *user)
{
    (void)w; (void)user;
    if (p->opcode != DESK_SETTING_CHANGED) return;
    topic_calls++; topic_index = p->index; topic_value = p->values[0];
}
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
    /* fx-sshchk round 7: the production window loop hands every DESK_SETTING_CHANGED topic with NOTIFY to the
     * program's message hook (Files re-reads its regional formats on "intl") and counts it per section; a
     * record without NOTIFY (the first reading of the Folder Options) and an invalid value reach nobody. */
    rt_reset(); du_init(&u,pixels,400,300); assert(!du_window_open(&window,&u,3,400,300,"Setting topics"));
    window.message=topic_hook;
    static const struct { unsigned section, flags, value, heard; } topics[]={
        {DU_SETTING_INTL,1,0,1},{DU_SETTING_ENVIRONMENT,1,0,1},{DU_SETTING_POLICY,1,1,1},{DU_SETTING_METRICS,1,0,1},
        {DU_SETTING_COLORS,1,0,1},{DU_SETTING_SPI,1,20,1},{DU_SETTING_SPI,0,20,0},{DU_SETTING_SHELLSTATE,1,0x80000001u,1}};
    for (unsigned i=0;i<sizeof(topics)/sizeof(topics[0]);i++) {
        struct ciuki_message event; desk_message(&event,DESK_SETTING_CHANGED,16);
        event.data[0]=DESK_SHELL_VERSION; event.data[2]=DESK_RESIZE_MINOR;
        desk_put32(event.data+4,topics[i].section); desk_put32(event.data+8,topics[i].flags); desk_put32(event.data+12,topics[i].value);
        unsigned calls=topic_calls, generation=du_setting_generation(topics[i].section);
        u.dirty=0; rt_push(&event); assert(du_window_turn(&window,du_now())>0);
        assert(topic_calls==calls+topics[i].heard && du_setting_generation(topics[i].section)==generation+topics[i].heard);
        assert(!topics[i].heard || (topic_index==topics[i].section && topic_value==topics[i].value && u.dirty));
    }
    {
        struct ciuki_message event; desk_message(&event,DESK_SETTING_CHANGED,16); event.data[0]=DESK_SHELL_VERSION; event.data[2]=DESK_RESIZE_MINOR;
        desk_put32(event.data+4,DU_SETTING_INTL); desk_put32(event.data+8,1); desk_put32(event.data+12,5);
        unsigned calls=topic_calls, generation=du_setting_generation(DU_SETTING_INTL);
        rt_push(&event); (void)du_window_turn(&window,du_now());
        assert(topic_calls==calls && du_setting_generation(DU_SETTING_INTL)==generation);
    }
    du_window_destroy(&window); du_release(&u);
    assert(!rt_surfaces() && !rt_mappings() && !rt_handles());
    puts("PASS fx-sshchk round 7 window loop: every WM_SETTINGCHANGE topic reaches the message hook and its generation");
    return 0;
}
