/* SPDX-License-Identifier: GPL-2.0-only */
#define main cursor_routing_tests
#define du_dialog_close unused_dialog_stub
#include "chrome_cursor_test.c"
#undef du_dialog_close
#undef main
#include "../desktop/caretblink_checks.h"
static unsigned redraws;
static void redraw(void *ctx) { assert(ctx==&redraws);redraws++; }
int main(void)
{
    static uint32_t pixels[640*480];
    du_init(&ui,pixels,640,480);active=true;
    du_add(&ui,DU_EDIT,URL,(struct du_rect){30,4,300,24},"address");du_focus(&ui,URL);
    caretblink_check(&ui);
    ui.focus=-1;ui.now=caret_now();ui.input_blink_ms=100;
    ciuki_chrome_caret_set(redraw,&redraws);chrome_caret_tick();
    assert(ciuki_chrome_caret_visible() && ciuki_chrome_caret_timeout(-1)<=100);
    content_caret_next=caret_now()-1;chrome_caret_tick();
    assert(!ciuki_chrome_caret_visible() && redraws==1);
    struct desk_packet p={.opcode=DESK_INPUT_STATE};p.input_settings[3]=0;
    ciuki_chrome_caret_packet(&p);chrome_caret_tick();
    assert(ciuki_chrome_caret_visible() && ciuki_chrome_caret_timeout(-1)==-1);
    p.opcode=DESK_V3_ACTIVATE;p.focused=0;ciuki_chrome_caret_packet(&p);chrome_caret_tick();
    assert(!ciuki_chrome_caret_visible() && ciuki_chrome_caret_timeout(-1)==-1);
    p.focused=1;ciuki_chrome_caret_packet(&p);chrome_caret_tick();assert(ciuki_chrome_caret_visible());
    ciuki_chrome_caret_clear(&redraws);assert(!ciuki_chrome_caret_visible());du_release(&ui);
    puts("PASS NetSurf URL/page caret: toolkit rate, content repaint callback, live settings, timeout clamp, steady and activation");
    return 0;
}
