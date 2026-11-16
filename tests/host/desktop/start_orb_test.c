/* Production Start button geometry, layering and incremental damage.
 * fx-t31-ui: the owner-approved C2 pill (86x26 at 3,3 inside the 32 px bar)
 * replaced the protruding round orb; the medallion (portrait) and the
 * "Start" text must stay pixel-identical in position across normal, hover
 * and pressed (owner requirement). SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct desktop d;
static uint32_t portrait[256*256];
static uint32_t window_pixel;
static size_t bytes;
static void full(void)
{
    /* Scene-only oracle; input is free to update cursor ownership. */
    d.v3_cursor_hidden=1;
    desk_composite(&d,(struct desk_box){0,0,d.width,d.height}); d.frame_valid=1;
}
static void parity(void)
{
    static unsigned step;
    step++;
    assert(d.damage.count || d.move_damage.count || d.cursor_dirty);
    /* Exercise the production retained copy and exposed-region path too. */
    d.v3_cursor_hidden=1; fake_presents=0; assert(!desk_redraw(&d));
    uint32_t *copy=malloc(bytes); assert(copy); memcpy(copy,d.pixels,bytes);
    full();
    if (memcmp(copy,d.pixels,bytes)) for (size_t k=0; k<bytes/4; k++) if (copy[k]!=d.pixels[k]) {
        fprintf(stderr,"orb parity step=%u %s %ux%u at %zu,%zu incremental=%06x full=%06x\n",
            step,desk_theme->name,d.width,d.height,k%d.width,k/d.width,copy[k],d.pixels[k]); break;
    }
    assert(!memcmp(copy,d.pixels,bytes)); free(copy); d.damage.count=0; d.cursor_dirty=0;
}
static void frame(const char *directory, const char *state)
{
    char path[1024];
    snprintf(path,sizeof(path),"%s/%s-%ux%u-%s.xrgb",directory,
        !strcmp(desk_theme->name,"Platinum") ? "platinum" : "ciuki-blue",d.width,d.height,state);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(d.pixels,1,bytes,f)==bytes && !fclose(f));
}
static void point(int x, int y)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=x-d.mouse_x,.value2=y-d.mouse_y};
    desk_input(&d,&e);
}
static void click(void)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1};
    desk_input(&d,&e); e.value=0; desk_input(&d,&e);
}
/* fx-t31-ui: the medallion interior (radius 9 around its centre) and the
 * fully opaque white text pixels, per state; all states must agree. */
static uint32_t medallion[5][22*22];
static unsigned char text_mask[5][62*26];
static unsigned captured;
static void state_capture(unsigned k, struct desk_box b)
{
    full();
    for (int y=0;y<22;y++) for (int x=0;x<22;x++) {
        int dx=2*(x+2)+1-2*DESK_START_MEDALLION_X, dy=2*(y+2)+1-2*DESK_START_MEDALLION_Y;
        medallion[k][y*22+x]=dx*dx+dy*dy<=4*81 ? d.pixels[(b.y+2+y)*d.width+b.x+2+x] : 0;
    }
    for (int y=0;y<26;y++) for (int x=0;x<62;x++)
        text_mask[k][y*62+x]=(d.pixels[(b.y+y)*d.width+b.x+DESK_START_TEXT_X-2+x]&0xffffffu)==0xffffffu;
    if (k+1>captured) captured=k+1;
}
static void states_aligned(void)
{
    unsigned ink=0;
    for (unsigned i=0;i<62*26;i++) ink+=text_mask[0][i];
    assert(ink>40);   /* the text is there */
    for (unsigned k=1;k<captured;k++) {
        assert(!memcmp(medallion[k],medallion[0],sizeof(medallion[0])));
        assert(!memcmp(text_mask[k],text_mask[0],sizeof(text_mask[0])));
    }
}
static void window(void)
{
    struct desk_client *c=&d.clients[0];
    c->window=1; c->order=1; c->resizable=1; c->channel=-1;
    c->min_width=c->min_height=c->step_width=c->step_height=1;
    c->max_width=c->max_height=2048;
    window_pixel=desk_theme->window; c->pixels=&window_pixel;
    c->info.width=c->info.height=1;
    c->frame=desk_frame(320,180,100,100);
    strcpy(c->title,"Window under the Start orb");
    desk_damage_add(&d.damage,desk_taskbar(&d),d.width,d.height);
    desk_zoom(&d,0);
    assert(c->zoomed && c->frame.y==DESK_BAR && c->frame.h==(int)d.height-2*DESK_BAR);
}
static void fullscreen_cases(const char *directory)
{
    struct desk_client *c=&d.clients[0];
    uint32_t *surface=malloc(bytes); assert(surface);
    for (size_t p=0;p<bytes/4;p++) surface[p]=0x263b50u;
    c->pixels=surface; c->info.width=d.width; c->info.height=d.height;
    const char *names[]={"win32-fullscreen","dos-fullscreen","native-fullscreen"};
    d.sh.notify.visible_count=0; d.sh.notification.active=0;
    d.sh.cfg.taskbar_top=1;
    for (unsigned k=0;k<3;k++) {
        c->version=k==2 ? DESK_SHELL_VERSION : DESK_V3_VERSION;
        c->v3_style=k==2 ? 0 : DESK_V3_POPUP;
        c->dosbox=k==1; c->zoomed=0;
        c->frame=(struct desk_box){0,0,(int)d.width,(int)d.height};
        d.focus=0; d.sh.bar_raised=0; desk_v3_restack(&d);
        desk_damage_add(&d.damage,c->frame,d.width,d.height); parity();
        assert(!desk_taskbar_above(&d,0) && !desk_start_contains(&d,40,15));
        assert(desk_hit(&d,40,15)==0);
        frame(directory,names[k]);
        desk_taskbar_raise(&d); parity();
        assert(desk_taskbar_above(&d,0) && desk_start_contains(&d,40,15));
        frame(directory,k==0 ? "fullscreen-shell-raised" : k==1 ? "dos-shell-raised" : "native-shell-raised");
    }
    c->dosbox=0; c->version=DESK_V3_VERSION; c->v3_style=DESK_V3_POPUP;
    c->window_id=101;
    struct desk_client *dialog=&d.clients[1]; *dialog=*c;
    dialog->window_id=102; dialog->owner_id=101;
    dialog->frame=desk_frame(300,180,350,250); dialog->v3_style=DESK_V3_MODAL;
    dialog->order=++d.order; d.focus=1; d.sh.bar_raised=0; desk_v3_restack(&d);
    assert(!desk_taskbar_above(&d,0) && !desk_taskbar_above(&d,1));
    desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height); parity();
    frame(directory,"fullscreen-owned-dialog");
    memset(dialog,0,sizeof(*dialog)); dialog->channel=-1; d.focus=0;
    c->v3_style=0; c->zoomed=1; c->frame=desk_work_area(&d);
    desk_v3_restack(&d);
    desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height); parity();
    assert(c->frame.y==DESK_BAR && desk_start_contains(&d,40,15));
    frame(directory,"win32-maximized");
    c->v3_style=DESK_V3_POPUP; c->zoomed=0;
    d.sh.bar_raised=0; desk_v3_restack(&d);
    c->frame=(struct desk_box){30,0,100,100};
    /* A partial cover clips only the covered pixels of the Start artwork. */
    d.sh.cfg.taskbar_top=0; c->order=++d.order;
    desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height); parity();
    assert(desk_start_contains(&d,15,15) && !desk_start_contains(&d,40,15));
    frame(directory,"partial-start-cover");
    d.saver_active=1; desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height); parity();
    assert(!desk_start_contains(&d,15,15)); frame(directory,"screen-saver"); d.saver_active=0;
    d.v3_lease_state=1; assert(!desk_start_contains(&d,15,15)); d.v3_lease_state=0;
    c->v3_style=DESK_V3_NOICON;
    c->frame=desk_frame(320,180,200,160);
    assert(!desk_caption_icon_box(&d,c).w);
    desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height); parity();
    frame(directory,"caption-no-icon");
    c->pixels=&window_pixel; c->info.width=c->info.height=1; free(surface);
}
static void exercise(const char *directory)
{
    struct desk_box b=desk_start_button(&d), shadow=desk_start_bounds(&d);
    assert(b.x==3 && b.y==3 && b.w==86 && b.h==26 && shadow.h==26 && b.y+b.h<=DESK_BAR);
    int cx=b.x+b.w/2, cy=b.y+b.h/2, py=cy;
    /* The pill: rounded ends, square-cut corners pass through. */
    assert(desk_start_contains(&d,cx,b.y) && desk_start_contains(&d,cx,b.y+b.h-1));
    assert(desk_start_contains(&d,b.x,cy) && desk_start_contains(&d,b.x+b.w-1,cy));
    assert(!desk_start_contains(&d,b.x,b.y) && !desk_start_contains(&d,b.x+b.w-1,b.y+b.h-1));
    assert(!desk_start_contains(&d,cx,b.y+b.h) && !desk_start_contains(&d,b.x+b.w,cy));
    assert(desk_shell_chrome_intersects(&d,(struct desk_box){cx,cy,1,1}));
    assert(!desk_shell_chrome_intersects(&d,(struct desk_box){b.x+b.w+1,DESK_BAR,1,1}));
    full(); d.damage.count=0; frame(directory,"idle"); state_capture(0,b);
    point(cx,py); assert(d.sh.start_hot); parity(); frame(directory,"hover"); state_capture(1,b);
    click(); assert(d.menu_open && d.sh.levels==1); parity(); frame(directory,"pressed"); state_capture(2,b);
    states_aligned();
    assert(desk_menu_box(&d).x==b.x && desk_menu_box(&d).y==DESK_BAR);
    /* Click the button again; the overlaid menu must not steal it. */
    click(); assert(!d.menu_open); parity();
    point(100,80); parity();
    /* Keyboard activation and dismissal preserve their existing contract. */
    assert(desk_shell_key(&d,0x15b,1));
    assert(desk_shell_key(&d,0x15b,0)); assert(d.menu_open); parity();
    state_capture(3,b); states_aligned();   /* the Windows key shows the same pressed state */
    {   /* fx-t31-ui review: an Appearance title font (here the 22 px face)
         * never reaches the fixed pill: its text is the fixed title face */
        const struct desk_theme *saved=desk_theme; struct desk_theme large=*saved;
        large.font_title=DESK_FONT_LARGE; desk_theme=&large; d.damage.count=0;
        state_capture(4,b); desk_theme=saved; full();
        assert(!memcmp(text_mask[4],text_mask[2],sizeof(text_mask[2])));
    }
    assert(desk_shell_key(&d,DU_KEY_ESC,1)); assert(!d.menu_open); parity();
    desk_menu_open(&d,SH_MENU_DESKTOP,100,100); parity();
    point(cx,py); parity(); click();
    assert(d.menu_open && d.sh.menus[0].kind==SH_MENU_START); parity();
    click(); assert(!d.menu_open); parity(); point(100,80); parity();
    window(); parity(); frame(directory,"maximized");
    assert(desk_hit(&d,cx,py)==-1 && desk_title_code(&d,cx,py)==0);
    uint32_t orb=d.pixels[py*d.width+cx];
    desk_composite(&d,(struct desk_box){20,DESK_BAR,16,13});
    assert(d.pixels[py*d.width+cx]==orb);
    /* F2-98b clips retained copies around orb/shadow pixels. Verify the
     * actual frame, including copy/exposure, rather than refusing the plan. */
    d.frame_valid=1; d.damage.count=0;
    desk_zoom(&d,0); parity();
    desk_move(&d,0,0,DESK_BAR); parity();
    d.damage.count=0; desk_move(&d,0,100,100); parity(); assert(d.pixels[py*d.width+cx]==orb);
    d.damage.count=0; desk_move(&d,0,0,DESK_BAR); parity(); assert(d.pixels[py*d.width+cx]==orb);
    desk_zoom(&d,0); parity();
    desk_shell_notify(&d,"Notification","Shell chrome over the maximized window",DU_DLG_ICON_INFO,SH_NOTIFY_DETAILS);
    parity(); frame(directory,"notification");
    assert(d.pixels[py*d.width+cx]==orb);
    assert(desk_shell_key(&d,DU_KEY_ESC,1)); parity();
    /* At 320 px the notification and orb really overlap. */
    unsigned width=d.width; d.width=320;
    d.sh.background_valid=0;
    full(); d.damage.count=0;
    desk_shell_notify(&d,"Overlap","The orb retains its upper shell layer",DU_DLG_ICON_INFO,SH_NOTIFY_DETAILS);
    d.sh.notification.slide=0;
    desk_damage_add(&d.damage,desk_shell_notification_bounds(&d),d.width,d.height);
    struct desk_box overlap;
    (void)desk_intersect(desk_shell_notification_bounds(&d),b,&overlap);   /* fx-t31-ui: the pill no longer reaches below the bar */
    parity();
    assert(d.pixels[py*d.width+cx]==orb);
    point(cx,py); parity(); click();
    assert(d.menu_open && d.sh.notification.active); parity();   /* fx-notify: the orb opens the menu, the notification stays */
    click(); assert(!d.menu_open); parity(); d.width=width;
    fullscreen_cases(directory);
}
int main(int argc, char **argv)
{
    assert(argc==4);
    FILE *f=fopen(argv[1],"rb"); assert(f && fread(portrait,4,256*256,f)==256*256 && !fclose(f));
    const unsigned widths[]={1024,800}, heights[]={768,600};
    for (int theme=0; theme<desk_theme_count(); theme++) for (int size=0; size<2; size++) {
        fake_reset(); desk_init(&d,&fake_ops,widths[size],heights[size]);
        d.portrait=portrait; d.v3_cursor_hidden=1; desk_shell_enable(&d);
        strcpy(d.sh.cfg.theme,desk_theme_at(theme)->name); desk_shell_apply(&d);
        f=fopen(argv[3],"rb"); assert(f && !fseek(f,0,SEEK_END));
        long length=ftell(f); assert(length>0 && !fseek(f,0,SEEK_SET));
        uint8_t *data=malloc((size_t)length); assert(data && fread(data,1,(size_t)length,f)==(size_t)length && !fclose(f));
        assert(!desk_image_decode(data,(size_t)length,&d.sh.image)); free(data);
        desk_shell_wallpaper_update(&d);
        d.realtime_second=12*3600; d.sh.cfg.clock_24h=1;
        bytes=(size_t)d.width*d.height*4;
        uint32_t *guarded=calloc((size_t)d.width*d.height+2,4); assert(guarded);
        guarded[0]=guarded[(size_t)d.width*d.height+1]=0xfeedface; d.pixels=guarded+1;
        exercise(argv[2]);
        assert(guarded[0]==0xfeedface && guarded[(size_t)d.width*d.height+1]==0xfeedface);
        free(d.sh.background); free(d.sh.wall); desk_image_free(&d.sh.image); free(guarded);
    }
    puts("PASS Start button C2: pill hits inside the bar, medallion and text aligned in normal/hover/pressed (mouse and Windows key), menu/keyboard, maximization, copy exclusions, notification overlap");
    return 0;
}
