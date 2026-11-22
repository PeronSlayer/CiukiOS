/* SPDX-License-Identifier: MIT */
#include "replay_base.h"
#include "resize_transport.h"
#include "../../../apps/desktop/shell.c"
#include <assert.h>
#include <stdio.h>
static struct desktop d;
static uint32_t pixels[640*480];
static void phase(void)
{
    d.now_ns=1000000000ull;d.shell_caret_hidden=0;d.shell_caret_next=0;
    d.sh.cfg.cursor_blink_ms=100;desk_shell_tick(&d);
    assert(d.shell_caret_next==1100000000ull && !d.shell_caret_hidden);
    d.damage.count=0;d.now_ns=1100000000ull;desk_shell_tick(&d);
    assert(d.shell_caret_hidden && d.damage.count);
    d.sh.cfg.cursor_blink_ms=0;desk_shell_tick(&d);
    assert(!d.shell_caret_hidden && d.shell_caret_next==UINT64_MAX);
}
int main(void)
{
    rt_reset();desk_init(&d,&rt_ops,640,480);d.shell=1;d.pixels=pixels;d.focus=-1;
    d.sh.icons=calloc(1,sizeof(*d.sh.icons));assert(d.sh.icons);
    d.sh.icon_count=1;d.sh.icon_capacity=1;d.sh.icon_editing=0;d.sh.icons[0].box=(struct desk_box){10,10,100,80};
    sh_icon_text(&d.sh.icons[0].label,"");sh_icon_text(&d.sh.icons[0].argument,"");   /* fx-bigfolders: an icon's strings are heap strings */
    strcpy(d.sh.icon_edit,"label");d.sh.icon_edit_cursor=5;phase();
    d.focus=0;desk_shell_tick(&d);assert(!d.shell_caret_next);d.focus=-1;
    d.sh.icon_editing=-1;d.sh.user_gate=1;d.sh.user_focus=1;
    strcpy(d.sh.user_request.password,"secret");phase();
    struct desk_box r=logon_caret(&d);assert(r.w==1 && r.h==20);
    d.sh.user_gate=0;d.sh.address_focus=1;d.sh.cfg.toolbar_address=1;phase();
    d.sh.address_focus=0;d.sh.cfg.toolbar_address=0;d.clients[0].window=1;d.clients[0].internal=DESK_INTERNAL_RUN;
    d.clients[0].frame=(struct desk_box){20,20,400,200};d.clients[0].info.width=400;d.clients[0].info.height=160;
    d.sh.run=calloc(1,sizeof(*d.sh.run));assert(d.sh.run);d.focus=0;phase();
    d.sh.run->focus=1;desk_shell_tick(&d);assert(!d.shell_caret_next);
    free(d.sh.run);d.sh.run=NULL;
    struct desk_console_view *v=calloc(1,sizeof(*v));assert(v);
    d.clients[0].console_view=v;d.clients[0].internal=DESK_INTERNAL_CONSOLE;
    v->state.font=16;v->state.cursor.bVisible=1;v->state.cursor.dwSize=25;
    v->state.info.dwSize.X=80;phase();
    d.focus=-1;desk_shell_tick(&d);assert(!d.shell_caret_next && !dc_caret(&d,0).w);
    free(v);d.clients[0].console_view=NULL;
    for(int k=0;k<3;k++)free(d.sh.text_editors[k]);sh_icons_free(&d);   /* fx-bigfolders: the icons own their strings */
    puts("PASS shell carets: desktop rename, Run edit/button focus, logon password and Win32 console share rate/steady/activation");
    return 0;
}
