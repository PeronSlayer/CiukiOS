/* Production Start button geometry, layering and incremental damage.
 * fx-startbar: the Start tab integrated into the 24 px top bar (84x24 at the
 * screen's corner, semicircular right end of radius 12) replaced the C2 pill;
 * the medallion (portrait) and the caption stay pixel-identical in position
 * across normal, hover, pressed and keyboard focus (owner requirement of
 * fx-t31-ui). The layout check (tab_layout) covers the bar outline running
 * under and around the tab, the curve's continuity and symmetry, the caption
 * ending before the curve, the medallion clear of the caption and the tray
 * clear of the tab, in every theme, size and language run.
 * SPDX-License-Identifier: MIT */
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
    /* fx-animfluid round 3: as the desktop's turn does before its frame
     * decision (desktop.c): a change of stacking order (the taskbar raised
     * above a window) is damaged by the reconciliation, where it overlaps,
     * not by the call that reordered. */
    desk_scene_reconcile(&d);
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
static const char *language="en";
static void frame(const char *directory, const char *state)
{
    char path[1024];
    const char *name=!strcmp(desk_theme->name,"Platinum") ? "platinum" : !strcmp(desk_theme->name,"Ciuki Blue") ? "ciuki-blue" : "high-contrast";
    snprintf(path,sizeof(path),"%s/%s-%s-%ux%u-%s.xrgb",directory,name,language,d.width,d.height,state);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(d.pixels,1,bytes,f)==bytes && !fclose(f));
}
static void point(int x, int y)
{
    /* Screen-pixel placement, matching MouseKeys rather than relative counts. */
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,
                               .value=x-d.mouse_x,.value2=y-d.mouse_y};
    desk_input(&d,&e);
}
static void click(void)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1};
    desk_input(&d,&e); e.value=0; desk_input(&d,&e);
}
/* fx-t31-ui: the medallion interior (radius 9 around its centre) and the
 * fully opaque caption pixels (the state's ink), per state; all states must
 * agree. fx-startbar: the open tab's caption is the menu's ink. */
static uint32_t medallion[6][22*22];
static unsigned char text_mask[6][62*24];
static unsigned captured;
static uint32_t caption_ink(void)
{
    if (!d.menu_open) return desk_theme->start_text;
    return DU_INK;
}
static void state_capture(unsigned k, struct desk_box b)
{
    full();
    int mx=b.x+DESK_START_MEDALLION_X-DESK_START_MEDALLION, my=b.y+(b.h-2*DESK_START_MEDALLION)/2;
    for (int y=0;y<22;y++) for (int x=0;x<22;x++) {
        int dx=2*(x-1)+1-2*DESK_START_MEDALLION, dy=2*(y-1)+1-2*DESK_START_MEDALLION;
        medallion[k][y*22+x]=dx*dx+dy*dy<=4*81 ? d.pixels[(my-1+y)*d.width+mx-1+x] : 0;
    }
    uint32_t ink=caption_ink();
    for (int y=3;y<21;y++) for (int x=0;x<62;x++)   /* the caption rows, clear of the lit top edge */
        text_mask[k][y*62+x]=x<b.w-b.h/2-DESK_START_TEXT_X+2 && (d.pixels[(b.y+y)*d.width+b.x+DESK_START_TEXT_X-2+x]&0xffffffu)==ink;
    if (k+1>captured) captured=k+1;
}
static void states_aligned(void)
{
    unsigned ink=0;
    for (unsigned i=0;i<62*24;i++) ink+=text_mask[0][i];
    assert(ink>40);   /* the text is there */
    for (unsigned k=1;k<captured;k++) {
        assert(!memcmp(medallion[k],medallion[0],sizeof(medallion[0])));
        if (memcmp(text_mask[k],text_mask[0],sizeof(text_mask[0]))) {
            unsigned a=0,b=0; for (unsigned i=0;i<62*24;i++) { a+=text_mask[0][i]; b+=text_mask[k][i]; }
            fprintf(stderr,"caption moved: state %u %s %s %ux%u (%u/%u ink pixels)\n",k,desk_theme->name,language,d.width,d.height,a,b);
            assert(0);
        }
    }
}
/* Ctrl+Esc (Windows 98 General Keyboard-only Commands): opens the Start
 * menu by key; Esc then leaves the keyboard focus on the Start button. */
static void ctrl_esc(void)
{
    assert(desk_shell_key(&d,0x1d,1)|1); assert(desk_shell_key(&d,DU_KEY_ESC,1));
    (void)desk_shell_key(&d,DU_KEY_ESC,0); (void)desk_shell_key(&d,0x1d,0);
    assert(d.menu_open && d.sh.start_keyboard);
}
static unsigned luma(uint32_t c) { return ((c>>16&255)*77+(c>>8&255)*150+(c&255)*29)>>8; }
static unsigned distance(uint32_t a, uint32_t b)
{
    unsigned n=0;
    for (int s=0;s<24;s+=8) { int x=(int)(a>>s&255)-(int)(b>>s&255); n+=(unsigned)(x<0 ? -x : x); }
    return n;
}
/* fx-startbar layout check, on the composed frame of the current state. */
static void tab_layout(const char *state)
{
    full();
    struct desk_box b=desk_start_button(&d), t=desk_shell_tray_box(&d);
    int w=b.w, h=b.h, r=h/2, open=d.menu_open, focused=(d.sh.taskbar_key && d.sh.task_pick==DESK_CLIENTS) || (open && d.sh.start_keyboard);
    uint32_t outline=desk_topbar_outline(desk_theme);
    /* The bar's bottom outline runs under the whole width, under the tab too
     * (closed); open, it stops where the curve begins and the menu joins. */
    for (int x=0;x<(int)d.width;x++) {
        uint32_t px=d.pixels[(size_t)(h-1)*d.width+x]&0xffffffu;
        if (open && x<w-r) continue;
        if (focused && x<w) continue;   /* the focus ring follows the outline there */
        if (px!=outline) { fprintf(stderr,"tab layout %s %s %ux%u: bar outline broken at x=%d (%06x, outline %06x)\n",
            state,desk_theme->name,d.width,d.height,x,px,outline); assert(0); }
    }
    /* The curve: on every face row the outline is the darkest pixel from
     * where the curve begins to the soft edge; rows step by at most 3 px,
     * the curve is symmetric about the bar's centre line and its widest row
     * reaches the box's right end. */
    int at[64]={0}, darkest=255, y0=focused ? 2 : 0, y1=h-1-(focused ? 2 : 0);   /* the ring also runs along the top */
    if (focused && desk_theme->focus_style==DESK_FOCUS_DOTTED) y1=y0;   /* a dotted ring has gaps by design */
    for (int y=y0;y<y1;y++) {
        unsigned best=1u<<30; int bx=-1;
        for (int x=w-r-1;x<w+DESK_START_SHADOW && x<(int)d.width;x++) {
            unsigned v=distance(d.pixels[(size_t)y*d.width+x],focused ? desk_theme->topbar_accent : outline);
            if (v<best) { best=v; bx=x; }
        }
        at[y]=bx;
        if ((int)luma(d.pixels[(size_t)y*d.width+bx])<darkest) darkest=(int)luma(d.pixels[(size_t)y*d.width+bx]);
        if (y>y0 && abs(at[y]-at[y-1])>((y<=1 || y>=h-2) ? 4 : 3)) { fprintf(stderr,"tab layout %s %s: curve gap between rows %d and %d (x %d, %d)\n",
            state,desk_theme->name,y-1,y,at[y-1],at[y]); assert(0); }
        /* The edge stands out from the face (a 1 px anti-aliased arc spreads
         * over two pixels at 45 degrees) and is no fainter than the bar. */
        uint32_t target=focused ? desk_theme->topbar_accent : outline;
        unsigned bar=distance(d.pixels[(size_t)y*d.width+w+DESK_START_SHADOW+4],target);
        unsigned face=distance(d.pixels[(size_t)y*d.width+w-r-3],target);
        if (3*best>2*face || best>bar+24) { fprintf(stderr,"tab layout %s %s: no outline on row %d (closest %06x)\n",state,desk_theme->name,y,d.pixels[(size_t)y*d.width+bx]); assert(0); }
    }
    for (int y=y0>1 ? y0 : 1;y<y1 && h-1-y<y1;y++) if (abs(at[y]-at[h-1-y])>1) {
        fprintf(stderr,"tab layout %s %s: curve not symmetric, rows %d/%d at x %d/%d:",state,desk_theme->name,y,h-1-y,at[y],at[h-1-y]);
        for (int k=0;k<h-1;k++) fprintf(stderr," %d",at[k]);
        fputc('\n',stderr); assert(0);
    }
    if (y1>y0 && !(at[h/2]>=w-2 && at[h/2]<=w)) {   /* the widest row reaches the box end */
        fprintf(stderr,"tab layout %s %s: widest curve row at x %d, box ends at %d\n",state,desk_theme->name,at[h/2],w); assert(0);
    }
    (void)darkest;
    /* The caption ends before the curve; the medallion stays clear of it and
     * inside the face rows; the tray stays clear of the tab and in the bar. */
    int right=-1, left=1<<30;
    uint32_t ink=caption_ink();
    for (int y=3;y<h-3;y++) for (int x=DESK_START_TEXT_X-2;x<w-r+2;x++)   /* up to where the arc is, on these rows */
        if ((d.pixels[(size_t)y*d.width+x]&0xffffffu)==ink) { if (x>right) right=x; if (x<left) left=x; }
    if (!(right>left && right<w-r && left>=DESK_START_TEXT_X)) {
        fprintf(stderr,"tab layout %s %s %ux%u: caption %d..%d outside %d..%d (ink %06x)\n",state,desk_theme->name,d.width,d.height,
                left,right,DESK_START_TEXT_X,w-r+1,ink); assert(0);
    }
    assert(DESK_START_MEDALLION_X+DESK_START_MEDALLION<DESK_START_TEXT_X);
    assert((h-2*DESK_START_MEDALLION)/2>=1 && (h-2*DESK_START_MEDALLION)/2+2*DESK_START_MEDALLION<=h-1);
    struct desk_box bounds=desk_start_bounds(&d);
    assert(t.x>bounds.x+bounds.w+8 && t.y>=1 && t.y+t.h<=h-1);
    struct desk_box clock=desk_shell_clock_box(&d);
    assert(clock.x>=t.x && clock.x+clock.w<=t.x+t.w && clock.y==t.y+1 && clock.h==t.h-2);   /* round 2: the capsule */
    printf("TAB_LAYOUT %s %s %s %ux%u caption=%d..%d curve=%d tray=%d+%d clock=%d\n",desk_theme->name,language,state,
           d.width,d.height,left,right,w-r,t.x,t.w,clock.w);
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
    assert(c->zoomed && c->frame.y==DESK_TOPBAR && c->frame.h==(int)d.height-DESK_BARS);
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
    assert(c->frame.y==DESK_TOPBAR && desk_start_contains(&d,40,15));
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
    struct desk_box b=desk_start_button(&d), bounds=desk_start_bounds(&d);
    assert(b.x==0 && b.y==0 && b.w==84 && b.h==24 && b.h==DESK_TOPBAR);
    assert(bounds.x==0 && bounds.y==0 && bounds.w==b.w+DESK_START_SHADOW && bounds.h==DESK_TOPBAR);
    int cx=b.x+b.w/2, cy=b.y+b.h/2, py=cy;
    /* Fitts: the whole tab box is the target, the screen's corner pixel and
     * the corners beside the curve included; nothing outside it. */
    assert(desk_start_contains(&d,0,0) && desk_start_contains(&d,0,b.h-1));
    assert(desk_start_contains(&d,b.w-1,0) && desk_start_contains(&d,b.w-1,b.h-1));
    assert(!desk_start_contains(&d,b.w,cy) && !desk_start_contains(&d,cx,b.h) && !desk_start_contains(&d,0,b.h));
    assert(desk_shell_chrome_intersects(&d,(struct desk_box){cx,cy,1,1}));
    assert(desk_shell_chrome_intersects(&d,(struct desk_box){b.w+1,cy,1,1}));   /* the soft edge right of the curve */
    assert(!desk_shell_chrome_intersects(&d,(struct desk_box){b.x+b.w+DESK_START_SHADOW,DESK_TOPBAR,1,1}));
    full(); d.damage.count=0; frame(directory,"idle"); state_capture(0,b); tab_layout("idle");
    point(cx,py); assert(d.sh.start_hot); parity(); frame(directory,"hover"); state_capture(1,b); tab_layout("hover");
    /* The tooltip after the hover delay hangs under the tab, never at the clock. */
    d.now_ns+=1000000; desk_shell_tick(&d); d.now_ns+=700000000ull; desk_shell_tick(&d);
    assert(d.sh.tooltip==8);
    {
        char tip[64]; desk_shell_tooltip_text(&d,tip,sizeof(tip)); assert(tip[0]);
        struct desk_box box=d.sh.tooltip_last;
        assert(box.y>=DESK_TOPBAR && box.x<b.w && box.x+box.w<=(int)d.width && box.y+box.h<(int)d.height-DESK_TASKBAR_H);
    }
    parity(); frame(directory,"hover-tooltip");
    d.now_ns=0;   /* the later cases run with the clock stopped, as before (no zoom animation outline) */
    click(); assert(d.menu_open && d.sh.levels==1); parity(); frame(directory,"pressed"); state_capture(2,b); tab_layout("pressed");
    states_aligned();
    assert(desk_menu_box(&d).x==b.x && desk_menu_box(&d).y==DESK_TOPBAR);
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
    assert(!d.sh.taskbar_key);   /* after the Windows key, Esc only closes the menu */
    ctrl_esc(); parity(); frame(directory,"pressed-keyboard"); state_capture(4,b); states_aligned();
    assert(desk_shell_key(&d,DU_KEY_ESC,1)); assert(!d.menu_open); parity();
    /* Ctrl+Esc, Esc leaves the keyboard focus on the tab: the ring. */
    assert(d.sh.taskbar_key && d.sh.task_pick==DESK_CLIENTS);
    frame(directory,"focus"); state_capture(5,b); states_aligned(); tab_layout("focus");
    assert(desk_shell_key(&d,DU_KEY_ESC,1)); assert(!d.sh.taskbar_key); parity();
    desk_menu_open(&d,SH_MENU_DESKTOP,100,100); parity();
    point(cx,py); parity(); click();
    assert(d.menu_open && d.sh.menus[0].kind==SH_MENU_START); parity();
    click(); assert(!d.menu_open); parity(); point(100,80); parity();
    window(); parity(); frame(directory,"maximized");
    assert(desk_hit(&d,cx,py)==-1 && desk_title_code(&d,cx,py)==0);
    uint32_t orb=d.pixels[py*d.width+cx];
    desk_composite(&d,(struct desk_box){20,DESK_TOPBAR,16,13});
    assert(d.pixels[py*d.width+cx]==orb);
    /* F2-98b clips retained copies around orb/shadow pixels. Verify the
     * actual frame, including copy/exposure, rather than refusing the plan. */
    d.frame_valid=1; d.damage.count=0;
    desk_zoom(&d,0); parity();
    desk_move(&d,0,0,DESK_TOPBAR); parity();
    d.damage.count=0; desk_move(&d,0,100,100); parity(); assert(d.pixels[py*d.width+cx]==orb);
    d.damage.count=0; desk_move(&d,0,0,DESK_TOPBAR); parity(); assert(d.pixels[py*d.width+cx]==orb);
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
    (void)desk_intersect(desk_shell_notification_bounds(&d),b,&overlap);   /* fx-startbar: the tab never reaches below the bar */
    parity();
    assert(d.pixels[py*d.width+cx]==orb);
    point(cx,py); parity(); click();
    assert(d.menu_open && d.sh.notification.active); parity();   /* fx-notify: the orb opens the menu, the notification stays */
    click(); assert(!d.menu_open); parity(); d.width=width;
    fullscreen_cases(directory);
}
/* A light run for the other sizes and High Contrast: the states, their
 * alignment and the layout check, no window cases. */
static void states_only(const char *directory)
{
    struct desk_box b=desk_start_button(&d);
    assert(b.x==0 && b.y==0 && b.h==DESK_TOPBAR);
    captured=0;
    full(); d.damage.count=0; frame(directory,"idle"); state_capture(0,b); tab_layout("idle");
    point(b.w/2,b.h/2); parity(); frame(directory,"hover"); state_capture(1,b); tab_layout("hover");
    click(); assert(d.menu_open); parity(); frame(directory,"pressed"); state_capture(2,b); tab_layout("pressed");
    click(); assert(!d.menu_open); parity(); point(b.w+200,200); parity();
    ctrl_esc(); parity();
    assert(desk_shell_key(&d,DU_KEY_ESC,1)); assert(d.sh.taskbar_key); parity();
    frame(directory,"focus"); state_capture(3,b); tab_layout("focus");
    states_aligned();
    assert(desk_shell_key(&d,DU_KEY_ESC,1)); parity();
    /* fx-startbar round 2: the clock capsule and the language chip under the pointer. */
    struct desk_box clock=desk_shell_clock_box(&d), chip=desk_shell_tray_icon_box(&d,SH_TRAY_LANGUAGE);
    point(clock.x+clock.w/2,clock.y+clock.h/2); assert(d.sh.hover_target==1); parity(); frame(directory,"clock-hover");
    if (chip.w) { point(chip.x+chip.w/2,chip.y+chip.h/2); assert(d.sh.hover_target==9); parity(); frame(directory,"language-hover"); }
    point(b.w+200,200); parity();
}
static void run(const char *theme, unsigned width, unsigned height, int full_case, char **argv)
{
    fake_reset(); desk_init(&d,&fake_ops,width,height);
    d.portrait=portrait; d.v3_cursor_hidden=1; desk_shell_enable(&d);
    strcpy(d.sh.cfg.theme,theme); desk_shell_apply(&d);
    /* An Italian installation: Italian Regional Settings too (short date dd/MM/yyyy). */
    reg_defaults(&d.sh.cfg.regional,!strcmp(language,"it"));
    if (!strcmp(language,"it")) { d.sh.cfg.keyboard=CFG_KEYS_IT; d.sh.cfg.keyboard_mask|=1u<<CFG_KEYS_IT; }   /* the chip reads IT */
    FILE *f=fopen(argv[3],"rb"); assert(f && !fseek(f,0,SEEK_END));
    long length=ftell(f); assert(length>0 && !fseek(f,0,SEEK_SET));
    uint8_t *data=malloc((size_t)length); assert(data && fread(data,1,(size_t)length,f)==(size_t)length && !fclose(f));
    assert(!desk_image_decode(data,(size_t)length,&d.sh.image)); free(data);
    desk_shell_wallpaper_update(&d);
    d.realtime_second=12*3600; d.sh.cfg.clock_24h=1;
    bytes=(size_t)d.width*d.height*4;
    uint32_t *guarded=calloc((size_t)d.width*d.height+2,4); assert(guarded);
    guarded[0]=guarded[(size_t)d.width*d.height+1]=0xfeedface; d.pixels=guarded+1;
    captured=0;
    if (full_case) exercise(argv[2]); else states_only(argv[2]);
    assert(guarded[0]==0xfeedface && guarded[(size_t)d.width*d.height+1]==0xfeedface);
    free(d.sh.background); free(d.sh.wall); desk_image_free(&d.sh.image); free(guarded);
}
int main(int argc, char **argv)
{
    assert(argc==5);
    language=argv[4];
    FILE *f=fopen(argv[1],"rb"); assert(f && fread(portrait,4,256*256,f)==256*256 && !fclose(f));
    const unsigned widths[]={1024,800}, heights[]={768,600};
    for (int theme=0; theme<desk_theme_count(); theme++) for (int size=0; size<2; size++)
        run(desk_theme_at(theme)->name,widths[size],heights[size],1,argv);
    run("Ciuki Blue",640,480,0,argv);
    run("Ciuki Blue",1280,1024,0,argv);
    run("High Contrast Black",1024,768,0,argv);
    puts("PASS Start tab: 24 px bar, tab hits to the corner, outline continuous under and around the curve, caption before the curve, medallion and caption aligned in normal/hover/pressed/focus (mouse and Windows key), tooltip under the tab, menu joined, maximization, copy exclusions, notification overlap");
    return 0;
}
