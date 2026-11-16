/* SPDX-License-Identifier: MIT
 * fx-cpia3: real Background events, storage round trips and desktop worker. */
#include "control.h"
#include "acc_test.h"
#include "display_fixture.h"
#include "../../../apps/desktop/wallpaper_io.h"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH*CP_HEIGHT], portrait[256*256];
static char saved[CFG_TEXT_MAX], catalog[3][CFG_PATH_MAX];
static size_t saved_n;
static unsigned writes;
static int display(void *ctx,struct ciuki_display_info *out)
{ (void)ctx;display_fixture(out);return 0; }
static int load(void *ctx,char *out,size_t cap,size_t *n)
{ (void)ctx;assert(saved_n<=cap);memcpy(out,saved,saved_n);*n=saved_n;return 0; }
static int save(void *ctx,const char *text,size_t n)
{ (void)ctx;assert(n<sizeof(saved));memcpy(saved,text,n);saved[n]=0;saved_n=n;writes++;return 0; }
static int walls(void *ctx,char names[][CFG_PATH_MAX],unsigned cap)
{ (void)ctx;assert(cap>=3);memcpy(names,catalog,sizeof(catalog));return 3; }
static int decode(void *ctx,const char *path,struct desk_image *out)
{
    (void)ctx;unsigned char data[70];FILE *f=fopen(path,"rb");assert(f);
    assert(fread(data,1,sizeof(data),f)==sizeof(data));fclose(f);
    return desk_image_decode(data,sizeof(data),out);
}
static void bmp(const char *path)
{
    unsigned char bytes[70]={'B','M',70};bytes[10]=54;bytes[14]=40;bytes[18]=2;bytes[22]=2;bytes[26]=1;bytes[28]=24;
    for(unsigned k=54;k<70;k++)bytes[k]=(unsigned char)(k*23);
    FILE *f=fopen(path,"wb");assert(f && fwrite(bytes,1,sizeof(bytes),f)==sizeof(bytes));assert(!fclose(f));
}
static void open_panel(void)
{
    memset(&app,0,sizeof(app));du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);
    app.host=(struct cp_host){.load=load,.save=save,.display=display,.wallpapers=walls,.decode=decode,.portrait=portrait,.screen_w=640,.screen_h=480};
    assert(!cp_attach(&app,&ui,CP_DISPLAY));
}
static struct du_widget *pictures(void)
{
    for(unsigned k=0;k<ui.count;k++) if(ui.widgets[k].kind==DU_LISTVIEW && ui.widgets[k].count &&
        !strcmp(ui.widgets[k].items[0].text[0],"(None)")) return &ui.widgets[k];
    assert(!"wallpaper list");return NULL;
}
static void post(enum du_event_type type,int id,int index)
{ du_post(&ui,type,id,index); }
static void paint(void)
{
    ui.dirty=1;du_render(&ui);post(DU_EV_TICK,700,0);ui.dirty=1;du_render(&ui);
}
static void roundtrip(const char *wall,int pattern,int accept)
{
    char expected[CFG_PATH_MAX];snprintf(expected,sizeof(expected),"%s",wall);
    post(DU_EV_ACTIVATE,accept ? CP_OK : CP_APPLY,0);
    assert(!app.display_dirty && (!accept || app.quit));
    static struct ciuki_settings cfg;cfg_defaults(&cfg);assert(!cfg_parse(&cfg,saved,saved_n));
    assert(!strcmp(cfg.wallpaper,expected) && cfg.wallpaper_pattern==pattern);
    struct desk_wall_request req={.width=32,.height=24,.top=4,.bottom=4,.mode=cfg.wallpaper_mode,
        .pattern=cfg.wallpaper_pattern,.colour=0x375564,.portrait=portrait};
    snprintf(req.path,sizeof(req.path),"%s",cfg.wallpaper);
    uint32_t *out=NULL;int hit=0;assert(!desk_wall_prepare(&req,NULL,&out,&hit,NULL) && out);free(out);
    cp_detach(&app);open_panel();assert(!strcmp(app.cfg.wallpaper,expected) && app.cfg.wallpaper_pattern==pattern);
    unsigned selected=0;struct du_widget *list=pictures();
    for(unsigned k=0;k<list->count;k++)selected+=!!list->items[k].selected;
    assert(selected==1 && list->items[list->active].selected);
}
int main(int argc,char **argv)
{
    assert(argc>1);
    for(unsigned k=0;k<3;k++){snprintf(catalog[k],sizeof(catalog[k]),"%s/catalog%u.bmp",argv[1],k);bmp(catalog[k]);}
    static struct ciuki_settings cfg;cfg_defaults(&cfg);strcpy(cfg.wallpaper,"none");saved_n=cfg_format(&cfg,saved,sizeof(saved));assert(saved_n);
    open_panel();
    if(getenv("CIUKI_CPIA3_REPRO")) {
        for(unsigned k=0;k<8;k++) {
            struct du_widget *list=pictures();unsigned row=2+DESK_BUILTIN_WALLPAPERS+app.wall_count+k;
            assert(row<list->count && strstr(list->items[row].text[0],"Pattern:"));
            post(DU_EV_SELECT,list->id,(int)row);post(DU_EV_ACTIVATE,CP_APPLY,0);

            assert(!app.display_dirty && writes);
            struct desk_wall_request req={.width=32,.height=24,.mode=app.cfg.wallpaper_mode,.colour=0x375564};
            snprintf(req.path,sizeof(req.path),"%s",app.cfg.wallpaper);
            uint32_t *out=NULL;int hit=0;int error=desk_wall_prepare(&req,NULL,&out,&hit,NULL);
            printf("PASS reproduction row=%u wallpaper=%s Apply status=\"%s\" worker=%d (%s); shell=\"Wallpaper cannot be shown\"\n",row,req.path,du_get(&ui,3)->text,error,strerror(error));
            assert(error==EINVAL && !out);
        }
        cp_detach(&app);fflush(stdout);return 0;
    }
    const unsigned base=2+DESK_BUILTIN_WALLPAPERS;
    assert(pictures()->count==base+3);
    for(unsigned k=0;k<base+3;k++) {
        post(DU_EV_SELECT,pictures()->id,(int)k);
        char expected[CFG_PATH_MAX];snprintf(expected,sizeof(expected),"%s",app.cfg.wallpaper);
        if(!k)assert(!strcmp(expected,"none"));
        else if(k==1)assert(!strcmp(expected,"ciuki"));
        else if(k<base)assert(strstr(expected,desk_builtin_wallpapers[k-2].id));
        else assert(!strcmp(expected,catalog[k-base]));
        roundtrip(expected,app.cfg.wallpaper_pattern,0);
        roundtrip(expected,app.cfg.wallpaper_pattern,1);
    }
    post(DU_EV_SELECT,pictures()->id,0);
    post(DU_EV_SELECT,CP_WALL_PATTERN,0);paint();static uint32_t plain[192*144];memcpy(plain,app.preview,sizeof(plain));
    for(int pattern=0;pattern<DESK_WALL_PATTERNS;pattern++) {
        assert(!du_get(&ui,CP_WALL_PATTERN)->disabled);
        post(DU_EV_SELECT,CP_WALL_PATTERN,pattern);paint();assert(app.preview_valid);
        if(pattern) assert(memcmp(plain,app.preview,sizeof(plain)));
        roundtrip("none",pattern,0);roundtrip("none",pattern,1);
    }
    post(DU_EV_SELECT,pictures()->id,1);
    const char *const positions[]={"Center","Tile","Stretch","Fit","Fill"};
    for(unsigned mode=0;mode<5;mode++) {
        struct du_widget *button=NULL;
        for(unsigned k=0;k<ui.count;k++) if(ui.widgets[k].kind==DU_BUTTON && !strcmp(ui.widgets[k].text,positions[mode]))button=&ui.widgets[k];
        assert(button);post(DU_EV_ACTIVATE,button->id,0);
        assert(!!du_get(&ui,CP_WALL_PATTERN)->disabled==(mode!=0));
        int pattern=app.cfg.wallpaper_pattern;
        if(mode){post(DU_EV_SELECT,CP_WALL_PATTERN,(pattern+1)%DESK_WALL_PATTERNS);assert(app.cfg.wallpaper_pattern==pattern);}
    }
    post(DU_EV_SELECT,pictures()->id,0);assert(!du_get(&ui,CP_WALL_PATTERN)->disabled);
    unsigned before=writes;char old[CFG_PATH_MAX];strcpy(old,app.cfg.wallpaper);int old_pattern=app.cfg.wallpaper_pattern;
    const int bad[]={-1,INT_MAX,(int)pictures()->count};
    for(unsigned k=0;k<3;k++)post(DU_EV_SELECT,pictures()->id,bad[k]);
    post(DU_EV_SELECT,CP_WALL_PATTERN,-1);post(DU_EV_SELECT,CP_WALL_PATTERN,DESK_WALL_PATTERNS);
    assert(!strcmp(old,app.cfg.wallpaper) && app.cfg.wallpaper_pattern==old_pattern && writes==before);
    char browsed[CFG_PATH_MAX];snprintf(browsed,sizeof(browsed),"%s/browsed.bmp",argv[1]);bmp(browsed);
    ui.event(&ui,&(struct du_event){.type=DU_EV_DIALOG,.id=4131,.index=0,.text=browsed},ui.user);
    assert(app.wall_count==4 && pictures()->count==base+4 && pictures()->active==base+3);
    roundtrip(browsed,old_pattern,0);
    for(unsigned k=0;k<CP_WALLPAPERS+2;k++) {
        char path[CFG_PATH_MAX];snprintf(path,sizeof(path),"%s/extra%u.bmp",argv[1],k);bmp(path);
        ui.event(&ui,&(struct du_event){.type=DU_EV_DIALOG,.id=4131,.index=0,.text=path},ui.user);
    }
    assert(app.wall_count==CP_WALLPAPERS && pictures()->count==base+CP_WALLPAPERS);
    assert(pictures()->active==pictures()->count-1);
    roundtrip(app.cfg.wallpaper,app.cfg.wallpaper_pattern,1);
    cp_detach(&app);
    for(unsigned k=0;k<DESK_WALL_LEGACY_COUNT;k++) {
        saved_n=(size_t)snprintf(saved,sizeof(saved),"wallpaper=pattern:%u\nwallpaper_pattern=none\n",k);
        open_panel();assert(!strcmp(app.cfg.wallpaper,"none") && app.cfg.wallpaper_pattern==DESK_WALL_LEGACY_FIRST+(int)k);
        paint();assert(app.preview_valid);
        post(DU_EV_SELECT,CP_WALL_PATTERN,app.cfg.wallpaper_pattern);
        roundtrip("none",DESK_WALL_LEGACY_FIRST+(int)k,(int)(k&1));
        assert(!strstr(saved,"wallpaper=pattern:"));cp_detach(&app);
    }
    puts("PASS Background: every wallpaper kind and pattern, worker render, Apply/OK/restart persistence, disabled states, invalid indices, Browse, full catalog and inventory refresh");fflush(stdout);return 0;
}
