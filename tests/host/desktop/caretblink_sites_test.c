/* SPDX-License-Identifier: MIT
 * Exercise the actual private geometry and painters without application I/O.
 * Each build includes exactly one production translation unit. */
#include "replay_base.h"
#include "caretblink_checks.h"
#include <stdio.h>
static struct du_ui test_ui;
static uint32_t test_pixels[640*480];
#if CARET_SITE == 1
#include "../../../apps/wordpad/app.c"
static struct wp_app test_app;
static const struct wp_draw_ops test_draw={0};
static void test_paint(struct du_ui *u,void *ctx) { paint_doc(ctx,&u->canvas); }
static void prepare(void)
{
    test_app.ui=&test_ui;test_app.draw=&test_draw;test_app.doc_box=(struct du_rect){20,30,300,200};
    assert(!wp_init(&test_app.doc));
    test_ui.text_caret=document_caret;test_ui.paint=test_paint;test_ui.user=&test_app;
    du_add(&test_ui,DU_CANVAS,W_DOC,test_app.doc_box,"");du_focus(&test_ui,W_DOC);
}
#elif CARET_SITE == 2
#include "../../../apps/terminal/app.c"
static struct terminal test_app;
static void prepare(void)
{
    test_app.ui=&test_ui;test_app.columns=80;test_app.rows=25;test_app.follow=1;
    strcpy(test_app.cwd,"/Documents");
    test_ui.text_caret=terminal_caret;test_ui.paint=paint;test_ui.user=&test_app;
    du_add(&test_ui,DU_CANVAS,GRID,(struct du_rect){4,4,560,400},"");du_focus(&test_ui,GRID);
}
#elif CARET_SITE == 3
#include "../../../apps/paint/paint.c"
static void prepare(void)
{
    assert(!paint_attach(&test_ui));
    zoom=text_scale=1;text_on=1;tx=ty=10;
    struct du_widget *w=du_get(&test_ui,P_CANVAS);w->cursor_box=w->box;du_focus(&test_ui,P_CANVAS);
}
#elif CARET_SITE == 4
#include "../../../apps/serial/serial_view.c"
static struct serial_app test_app;
static void prepare(void)
{
    test_app.ui=&test_ui;test_app.term.connected=1;screen_init(&test_app.term.screen,SCREEN_VT100);
    test_ui.text_caret=serial_caret;test_ui.paint=serial_paint;test_ui.user=&test_app;
    du_add(&test_ui,DU_CANVAS,SV_CANVAS,grid_box(),"");du_focus(&test_ui,SV_CANVAS);
}
#elif CARET_SITE == 5
#include "../../../apps/serial/telnet_view.c"
/* the caret site is independent of glyph rendering: no FreeType in this build */
void telnet_font_draw(const struct telnet_font *f,struct du_canvas *c,int x,int y,unsigned char ch,uint32_t ink)
{ (void)f;(void)c;(void)x;(void)y;(void)ch;(void)ink; }
static struct telnet_app test_app;
static void prepare(void)
{
    test_app.ui=&test_ui;test_app.s.prefs.background=0xffffffu;test_app.font.cell_w=8;test_app.font.cell_h=16;test_app.s.state=TELNET_ONLINE;screen_init(&test_app.s.screen,SCREEN_VT100);
    test_ui.text_caret=telnet_caret;test_ui.paint=telnet_paint;test_ui.user=&test_app;
    du_add(&test_ui,DU_CANVAS,TV_CANVAS,telnet_grid_box(&test_app),"");du_focus(&test_ui,TV_CANVAS);
}
#endif
int main(void)
{
    du_init(&test_ui,test_pixels,640,480);prepare();caretblink_check(&test_ui);
#if CARET_SITE >= 1
    /* Paint the same caret rectangle in both phases. The production painter
     * must restore its background, then draw only during the visible phase. */
    struct du_rect r=du_active_text_caret(&test_ui);test_ui.canvas.clip=r;
    test_ui.input_caret_on=1;test_ui.paint(&test_ui,test_ui.user);
    uint32_t before=test_pixels[r.y*640+r.x];
    test_ui.input_caret_on=0;test_ui.paint(&test_ui,test_ui.user);
    assert(test_pixels[r.y*640+r.x]!=before);
#endif
#if CARET_SITE == 1
    wp_free(&test_app.doc);
#elif CARET_SITE == 3
    paint_detach();
#endif
    du_release(&test_ui);printf("PASS custom caret site %d: system rate, rectangle, phase restart, steady, activation and painter\n",CARET_SITE);
    return 0;
}
