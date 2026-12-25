/* SPDX-License-Identifier: MIT
 * Shared by the self-test driver and its production desktop host replay.
 * Transport adapters: windows, switch_to, window_state, at_call, sleep_ms. */
static int ui_focus(struct app *a)
{
    for (unsigned attempt = 0; attempt < 2; attempt++) {
        int n = windows(a);
        if (n < 0) return n;
        for (unsigned i = 0; i < a->list_count; i++)
            if (ui_ours(a, a->rows[i].pid) && (a->rows[i].flags & DESK_WINDOW_FOCUSED)) return 0;
        if (attempt) break;
        (void)switch_to(a, ui.dialog ? ui.dialog : ui.o.window);
        sleep_ms(a, 300);
    }
    return -EACCES;
}
static int ui_pointer_focus(struct app *a)
{
    /* A user brings the checked window forward before pointing at it.
     * TARGET still refuses any point covered by another window. Never
     * change focus mid-drag (that would cancel the operation under test). */
    if(!ui.dragging) {
        int focus=ui_focus(a);if(focus)return focus;
        struct winstate state={0};
        uint32_t target=ui.dialog ? ui.dialog:ui.o.window;
        if(!window_state(a,target,&state) && state.over) {
            int raised=switch_to(a,target);if(raised)return raised;
            sleep_ms(a,150);
        }
    }
    return 0;
}
static int ui_client_point(struct app *a,int x,int y,int *sx,int *sy)
{
    if(x<0 || y<0 || x>8192 || y>8192)return -ERANGE;
    int focus=ui_pointer_focus(a);if(focus)return focus;
    int e=at_call(a,DESK_AT_TARGET,ATP_CLIENT,ui.o.window,(unsigned)x|((unsigned)y<<16),2000);
    if(e || a->payload_n!=16)return e ? e:-EPROTO;
    *sx=(int32_t)desk_get32((const uint8_t *)a->payload);*sy=(int32_t)desk_get32((const uint8_t *)a->payload+4);
    ui.screen_w=desk_get32((const uint8_t *)a->payload+8);ui.screen_h=desk_get32((const uint8_t *)a->payload+12);return 0;
}
