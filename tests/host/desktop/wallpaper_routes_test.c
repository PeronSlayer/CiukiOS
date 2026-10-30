/* SPDX-License-Identifier: MIT
 * Real shared application writer and reload wire, with two isolated users. */
#include "../../../apps/accessories/wallpaper.h"
#include "../../../apps/desktop/protocol.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static unsigned reloads;
int du_window_queue(struct du_window *w,struct ciuki_message *m)
{
    assert(w && m->data[1]==DESK_SETTINGS && m->data[0]==DESK_SHELL_VERSION);
    assert(desk_get32(m->data+8)==DESK_SETTINGS_RELOAD);reloads++;return 0;
}
static void read_cfg(const char *path,struct ciuki_settings *s)
{
    char *text=malloc(CFG_TEXT_MAX);assert(text);
    FILE *f=fopen(path,"rb");assert(f);size_t n=fread(text,1,CFG_TEXT_MAX,f);
    assert(!ferror(f) && !fclose(f));cfg_defaults(s);assert(!cfg_parse(s,text,n));free(text);
}
int main(int argc,char **argv)
{
    assert(argc==2);
    char alice[512],bob[512];
    snprintf(alice,sizeof(alice),"%s/alice.cfg",argv[1]);
    snprintf(bob,sizeof(bob),"%s/bob.cfg",argv[1]);
    struct ciuki_settings *s=malloc(sizeof(*s));assert(s);
    struct du_window window={0};
    assert(!setenv("CIUKI_SETTINGS",alice,1));
    assert(!acc_wallpaper_apply(&window,"/Alice/Paint.bmp",ACC_WALL_TILE));
    read_cfg(alice,s);assert(!strcmp(s->wallpaper,"/Alice/Paint.bmp") && s->wallpaper_mode==CFG_WALL_TILE);
    assert(!setenv("CIUKI_SETTINGS",bob,1));
    assert(!acc_wallpaper_apply(&window,"/Bob/Viewer.GIF",ACC_WALL_CENTER));
    read_cfg(bob,s);assert(!strcmp(s->wallpaper,"/Bob/Viewer.GIF") && s->wallpaper_mode==CFG_WALL_CENTER);
    read_cfg(alice,s);assert(!strcmp(s->wallpaper,"/Alice/Paint.bmp") && s->wallpaper_mode==CFG_WALL_TILE);
    assert(reloads==2);
    assert(acc_wallpaper_apply(&window,"/Bob/not-an-image.txt",ACC_WALL_CENTER)==-EINVAL && reloads==2);
    assert(acc_wallpaper_apply(&window,"/Bob/injected\nwallpaper=none.png",ACC_WALL_TILE)==-EINVAL);
    assert(acc_wallpaper_apply(&window,"/Bob/../Alice/scene.png",ACC_WALL_TILE)==-EINVAL);
    assert(!setenv("CIUKI_SETTINGS",argv[1],1)); /* directory: failed read must not become defaults */
    assert(acc_wallpaper_apply(&window,"/Bob/scene.png",ACC_WALL_TILE)<0 && reloads==2);
    free(s);
    puts("PASS wallpaper routes: per-user settings, durable reload wire, user isolation and failure preservation");
    fflush(stdout);return 0;
}
