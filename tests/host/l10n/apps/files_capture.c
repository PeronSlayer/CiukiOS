/* fx-l10n apps: the Files window (production app.c, desktop compositor, fake VFS)
 * drawn in the language of the environment. SPDX-License-Identifier: MIT */
#include "fake_vfs.h"
#include "resize_transport.h"
#include "../../../apps/files/app.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static struct desktop desktop;
static struct du_ui ui;
static struct du_window window;
static struct files_app app;
static void deliver(void)
{
    struct ciuki_message m;
    while (rt_pop(&m)) desk_receive(&desktop,0,&m);
    desk_flush(&desktop,0);
}
static void roundtrip(void)
{
    for (unsigned i=0;i<4;i++) { deliver(); assert(du_window_turn(&window,i+1)==1); }
    deliver();
    /* fx-owned-dialogs-2: an open menu has its own pop-up window and surface. */
    unsigned n=1;
    for (unsigned k=0;k<DU_POPUPS;k++) n+=window.owned_popups[k].state>0;
    /* fx-bc-w32q round 4: the desktop closes each surface's descriptor once it has mapped it. */
    assert(!window.replacement && !window.request_serial && rt_surfaces()==n && rt_mappings()==2*n && rt_handles()==n);
}
int main(int argc,char **argv)
{
    /* usage: files_capture <portrait.xrgb> <out.xrgb> <path> <menu index or -1> */
    assert(argc==5);
    uint32_t *portrait=malloc(256*256*4);
    FILE *f=fopen(argv[1],"rb");
    assert(portrait && f && fread(portrait,4,256*256,f)==256*256 && !fclose(f));
    rt_reset();desk_init(&desktop,&rt_ops,1024,768);
    desktop.portrait=portrait;desktop.output=0;desktop.display=0;
    desktop.pixels=calloc(1024*768+1,4);assert(desktop.pixels);
    desktop.pixels[1024*768]=0xdeadbeef;
    desktop.realtime_second=43200;desktop.mouse_x=950;desktop.mouse_y=700;
    desk_shell_enable(&desktop);assert(desk_add_client(&desktop,3)==0);
    assert(!du_window_open_resizable(&window,&ui,3,760,520,"Files",600,360));
    fake_reset();fake_image_tree();assert(!files_setup(&app,&ui,&fake_vfs,argv[3]));
    for (unsigned i=0;app.reading && i<5000;i++) {
        struct du_event e={.type=DU_EV_TICK,.id=3};files_event(&ui,&e,&app);
        struct timespec pause={0,1000000};nanosleep(&pause,NULL);
    }
    assert(!app.reading);
    roundtrip();desktop.clients[0].program=DESK_APP_FILES;desk_move(&desktop,0,128,72);
    assert(!desk_theme_use("Platinum"));desk_theme_changed(&desktop);ui.dirty=1;roundtrip();
    int menu=atoi(argv[4]);
    if (menu>=0) du_menu_open(&ui,menu,0);
    ui.dirty=1;roundtrip();assert(!desk_redraw(&desktop));roundtrip();
    f=fopen(argv[2],"wb");assert(f && fwrite(desktop.pixels,4,1024*768,f)==1024*768 && !fclose(f));
    files_destroy(&app);
    du_window_close(&window);du_window_turn(&window,10);deliver();
    du_window_destroy(&window);rt_reset();
    free(desktop.pixels);free(portrait);
    return 0;
}
