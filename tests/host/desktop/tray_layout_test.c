/* Production tray geometry, Tango pixels and redraw transitions. SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct desktop d;
static uint32_t portrait[256*256];
static char clock_label[24], date_label[64];
static int clock_x, clock_y, date_x, date_y;
void __real_du_text(struct du_canvas *, int, int, const char *, uint32_t);
void __wrap_du_text(struct du_canvas *c, int x, int y, const char *s, uint32_t colour)
{
    if (!strcmp(s, clock_label)) { clock_x = x; clock_y = y; }
    if (!strcmp(s, date_label)) { date_x = x; date_y = y; }   /* the last draw (the shadow comes first) */
    __real_du_text(c, x, y, s, colour);
}
static const uint32_t *store(const char *name, unsigned size)
{ return du_icon_argb(name, size); }
static void geometry(const char *text, int media)
{
    snprintf(clock_label, sizeof(clock_label), "%s", text);
    int cw = desk_shell_clock_width_at(&d,d.realtime_second), count = media ? 4 : 3;
    int language = desk_shell_tray_icon_box(&d, SH_TRAY_LANGUAGE).w;
    struct desk_box t = desk_shell_tray_box(&d);
    assert(t.w == 12 + cw + count * 20 + (language ? SH_LANG_W + 4 : 0) && t.x + t.w == (int)d.width - 4);
    assert(t.y == 2 && t.h == DESK_TOPBAR-4);   /* fx-startbar: centred in the 24 px bar */
    int right = t.x + t.w - 6 - cw;
    const enum sh_tray_icon order[]={SH_TRAY_NOTIFICATION,SH_TRAY_VOLUME,SH_TRAY_NETWORK,SH_TRAY_MEDIA};
    for (int i = 0; i < count; i++) {
        struct desk_box b = desk_shell_tray_icon_box(&d, order[i]);
        assert(b.x + b.w + 4 == right && b.w == 16 && b.h == 16 && b.y == t.y + 2 && b.y == (DESK_TOPBAR - 16) / 2);   /* fx-startbar: 16 px icons centred in the bar */
        right = b.x;
    }
    assert(right == t.x + 6 + (language ? SH_LANG_W + 4 : 0));
    if (!media) assert(!desk_shell_tray_icon_box(&d, SH_TRAY_MEDIA).w);
    clock_x = clock_y = date_x = date_y = -1;
    desk_shell_date_text_at(&d, d.realtime_second + (uint64_t)(int64_t)d.local_offset, date_label, sizeof(date_label));
    desk_composite(&d, (struct desk_box){0, 0, d.width, d.height});
    /* fx-startbar: one line on the bar's centre line; the time right-aligned
     * in its column, the date right-aligned at the clock's end, the gap
     * between them, both inside the bar's face rows and clear of the tab. */
    struct desk_box clock = desk_shell_clock_box(&d), start = desk_start_bounds(&d);
    int tw = desk_shell_clock_time_width(&d);
    /* round 2: a capsule one pixel inside the band; the date follows the time at SH_CLOCK_GAP and
     * ends inside the right padding (its column is the shown date at its widest digits). */
    assert(clock.w == cw && clock.x + clock.w == t.x + t.w - 6 && clock.y == t.y + 1 && clock.h == t.h - 2);
    assert(clock_x == clock.x + SH_CLOCK_PAD + tw - du_text_width(text) && clock_y == clock.y + (clock.h - DU_GLYPH_H) / 2);
    assert(date_x == clock.x + SH_CLOCK_PAD + tw + SH_CLOCK_GAP && date_y == clock_y);
    assert(date_x + du_text_width(date_label) <= clock.x + clock.w - SH_CLOCK_PAD &&
           date_x + du_text_width(date_label) >= clock.x + clock.w - SH_CLOCK_PAD - 12);   /* digit slack only */
    assert(date_x - (clock_x + du_text_width(text)) <= SH_CLOCK_GAP + 4);   /* time and date close together */
    assert(clock_x + du_text_width(text) + SH_CLOCK_GAP <= date_x && clock_x >= clock.x);
    assert(clock_y >= 1 && clock_y + DU_GLYPH_H <= DESK_TOPBAR - 2);
    assert(t.x >= start.x + start.w + 8 || d.width < 400);
    /* fx-bc-w32q round 4: more tasks than fit keep a minimum button width;
     * the page with the active task is shown, the others have no button. */
    int shown = 0, tasks = 0;
    for (int i = 0; i < DESK_CLIENTS; i++) {
        struct desk_box b = desk_task_button(&d, i);
        tasks += desk_task_visible(&d.clients[i]);
        if (!b.w) continue;
        shown++;
        assert(b.w >= 24 && b.x + b.w <= (int)d.width-DESK_TASK_X && b.y >= (int)d.height-DESK_TASKBAR_H);
    }
    assert(!tasks || shown > 0);
}
static void icon(enum sh_tray_icon which, const char *name, int disabled)
{
    uint32_t pixels[256], background[1024*DESK_TOPBAR];
    struct desk_box b = desk_shell_tray_icon_box(&d, which);
    assert(d.width<=1024);
    struct desk_paint p={background,(int)d.width,DESK_TOPBAR,0,0,(int)d.width,DESK_TOPBAR};
    desk_paint_bar(&p,0,0,d.width,DESK_TOPBAR,desk_theme->topbar,d.lfb_bytes_per_pixel==2);
    for (int y=0; y<16; y++)
        memcpy(pixels+y*16,background+(b.y+y)*d.width+b.x,16*4);
    struct du_canvas c = {pixels, 16, 16, {0, 0, 16, 16}};
    const uint32_t *source = du_icon_argb(name, 16); assert(source);
    assert(desk_shell_icon(name, 16) == source);
    du_icon_blit(&c, 0, 0, source, 16, disabled ? DU_ICON_DISABLED : DU_ICON_NORMAL);
    for (int y = 0; y < 16; y++)
        assert(!memcmp(d.pixels + (b.y + y) * d.width + b.x, pixels + y * 16, 16 * 4));
}
static void redraw(void)
{
    for (unsigned i = 0; i < d.damage.count; i++) desk_composite(&d, d.damage.boxes[i]);
    size_t bytes = (size_t)d.width * d.height * 4;
    uint32_t *incremental = malloc(bytes); assert(incremental);
    memcpy(incremental, d.pixels, bytes);
    desk_composite(&d, (struct desk_box){0, 0, d.width, d.height});
    if (memcmp(incremental,d.pixels,bytes)) for (unsigned i=0;i<d.width*d.height;i++) {
        if (incremental[i]==d.pixels[i]) continue;
        fprintf(stderr,"tray mismatch %s %ux%u at %u,%u actual=%06x expected=%06x time=%llu seconds=%d popup=%d/%d/%d tooltip=%d notice=%d slide=%d hot=%d menu=%d\n",
            desk_theme->name,d.width,d.height,i%d.width,i/d.width,incremental[i],d.pixels[i],
            (unsigned long long)d.realtime_second,d.sh.cfg.clock_seconds,d.sh.volume_open,d.sh.network_open,
            d.sh.media_open,d.sh.tooltip,d.sh.notification.active,d.sh.notification.slide,d.sh.start_hot,d.menu_open);
        for (unsigned k=0;k<d.damage.count;k++) fprintf(stderr,"damage %d,%d %dx%d\n",
            d.damage.boxes[k].x,d.damage.boxes[k].y,d.damage.boxes[k].w,d.damage.boxes[k].h);
        break;
    }
    assert(!memcmp(incremental, d.pixels, bytes));
    free(incremental); d.damage.count = 0;
}
static void click(enum sh_tray_icon which)
{
    struct desk_box b = desk_shell_tray_icon_box(&d, which);
    d.mouse_x = b.x + 8; d.mouse_y = b.y + 8;
    assert(desk_shell_button(&d, CIUKI_BUTTON_LEFT, 1));
    desk_shell_button(&d, CIUKI_BUTTON_LEFT, 0);
}
static void language_indicator(void)
{
    d.sh.cfg.layout_switch=1;
    d.sh.cfg.language_indicator=1;
    for (int it=0; it<2; it++) {
        d.sh.cfg.keyboard = it ? CFG_KEYS_IT : CFG_KEYS_US;
        struct desk_box b=desk_shell_tray_icon_box(&d,SH_TRAY_LANGUAGE), t=desk_shell_tray_box(&d);
        struct desk_box v=desk_shell_tray_icon_box(&d,SH_TRAY_VOLUME);
        /* fx-startbar round 2: a chip of the clock capsule's rows, wider than an icon, on the icons' centre line */
        struct desk_box clock=desk_shell_clock_box(&d);
        assert(b.w==SH_LANG_W && b.h==clock.h && b.y==clock.y && b.y+b.h/2==v.y+v.h/2);
        assert(b.x>=t.x && b.x+b.w<=t.x+t.w && b.y>=t.y && b.y+b.h<=t.y+t.h);
        int x,y; const char *code=desk_shell_language_label(&d,&x,&y);
        assert(!strcmp(code,it?"IT":"EN"));
        int w=du_text_width_font(desk_theme->font_bold,code);
        assert(x>b.x+2 && x+w<b.x+b.w-2 && y>=b.y+2 && y+DU_GLYPH_H<=b.y+b.h-2);   /* the bold code inside the round ends */
        int left=x-b.x, right=b.x+b.w-(x+w); assert(left-right<=1 && right-left<=1);
        /* neighbours keep the tray gap */
        struct desk_box n=desk_shell_tray_icon_box(&d,SH_TRAY_NETWORK);
        assert(b.x+b.w+4==n.x || b.x+b.w+4<=n.x);
        desk_composite(&d,(struct desk_box){0,0,d.width,d.height});
        /* The chip stands out from the bar and its code from the chip (Ciuki Blue: white on blue). */
        uint32_t face=d.pixels[(b.y+b.h/2)*d.width+b.x+3]&0xFFFFFFu, bar=d.pixels[(b.y+b.h/2)*d.width+b.x-2]&0xFFFFFFu;
        if (desk_theme->control_style==DESK_CONTROLS_PLATINUM) assert(face!=bar);
        unsigned ink=0;
        for (int yy=b.y+2; yy<b.y+b.h-2; yy++) for (int xx=x; xx<x+w; xx++)
            ink+=(d.pixels[yy*d.width+xx]&0xFFFFFFu)==(desk_theme->start_text&0xFFFFFFu);
        assert(ink>=8);   /* opaque strokes of the code */
    }
    d.sh.cfg.layout_switch=0;
    d.sh.cfg.language_indicator=0;
}
static void power_indicator(void)
{
    struct ciuki_power_status keep=d.sh.power_status; int hidden=d.sh.power_meter_hidden;
    d.sh.power_meter_hidden=0;
    d.sh.power_status=(struct ciuki_power_status){.version=CIUKI_POWER_VERSION,.size=sizeof(d.sh.power_status),.ac_online=CIUKI_POWER_UNKNOWN};
    assert(!desk_shell_power_shown(&d) && !desk_shell_tray_icon_box(&d,SH_TRAY_POWER).w);   /* AC-only, no battery: no icon */
    d.sh.power_status.battery_count=1; d.sh.power_status.batteries[0].present=0;
    assert(desk_shell_power_shown(&d) && desk_shell_tray_icon_box(&d,SH_TRAY_POWER).w==16); /* fx-powerdisp: empty bay keeps the plug gauge */
    d.sh.power_status.batteries[0].present=1;
    assert(desk_shell_power_shown(&d) && desk_shell_tray_icon_box(&d,SH_TRAY_POWER).w==16);
    d.sh.power_meter_hidden=1; assert(!desk_shell_power_shown(&d));                         /* the option still hides it */
    d.sh.power_meter_hidden=hidden; d.sh.power_status=keep;
}
/* fx-cardbus round 2: the PC Card icon is shown with a card in a socket and
 * "Show control on taskbar"; it takes one 20 px place between the network
 * icon and the battery gauge, beside the removable-media icon, and every
 * icon keeps its 4 px gap. Its pixels are Tango's media-flash. */
static void pccard_indicator(void)
{
    struct sh_pccard keep=d.sh.pccard; int hidden=d.sh.pccard_hidden; uint32_t media=d.sh.media.removable_mask;
    struct ciuki_power_status power=d.sh.power_status; int meter=d.sh.power_meter_hidden;
    d.sh.pccard_hidden=0; d.sh.media.removable_mask=0; d.sh.power_meter_hidden=0;
    d.sh.power_status=(struct ciuki_power_status){.version=CIUKI_POWER_VERSION,.size=sizeof(d.sh.power_status)};
    memset(&d.sh.pccard,0,sizeof(d.sh.pccard));
    int base=desk_shell_tray_box(&d).w;
    assert(!desk_shell_pccard_shown(&d) && !desk_shell_tray_icon_box(&d,SH_TRAY_PCCARD).w);
    d.sh.pccard.valid=1; d.sh.pccard.count=2;   /* two empty sockets: no icon */
    assert(!desk_shell_pccard_shown(&d) && desk_shell_tray_box(&d).w==base);
    d.sh.pccard.socket[1].card=1; strcpy(d.sh.pccard.socket[1].product,"3Com Megahertz 3CXEM556");
    assert(desk_shell_pccard_shown(&d) && desk_shell_tray_box(&d).w==base+20);
    struct desk_box t=desk_shell_tray_box(&d), b=desk_shell_tray_icon_box(&d,SH_TRAY_PCCARD), n=desk_shell_tray_icon_box(&d,SH_TRAY_NETWORK);
    assert(b.w==16 && b.h==16 && b.y==(DESK_TOPBAR-16)/2 && b.x+20==n.x && b.x>=t.x+6);
    desk_composite(&d,(struct desk_box){0,0,d.width,d.height}); icon(SH_TRAY_PCCARD,"media-flash",0);
    /* with a removable disk and a battery: network, media, PC Card, battery, right to left */
    d.sh.media.removable_mask=1u<<4; d.sh.power_status.battery_count=1; d.sh.power_status.batteries[0].present=1;
    assert(desk_shell_tray_box(&d).w==base+60);
    struct desk_box m=desk_shell_tray_icon_box(&d,SH_TRAY_MEDIA), p=desk_shell_tray_icon_box(&d,SH_TRAY_POWER);
    b=desk_shell_tray_icon_box(&d,SH_TRAY_PCCARD); t=desk_shell_tray_box(&d);
    assert(m.x+20==n.x && b.x+20==m.x && p.x+20==b.x && p.w==16 && p.x>=t.x+6);
    /* the option hides it and gives the place back */
    d.sh.pccard_hidden=1;
    assert(!desk_shell_pccard_shown(&d) && !desk_shell_tray_icon_box(&d,SH_TRAY_PCCARD).w && desk_shell_tray_box(&d).w==base+40);
    assert(desk_shell_tray_icon_box(&d,SH_TRAY_POWER).x+20==m.x);
    d.sh.pccard=keep; d.sh.pccard_hidden=hidden; d.sh.media.removable_mask=media; d.sh.power_status=power; d.sh.power_meter_hidden=meter;
}
static void transitions(void)
{
    /* An EC observation updates the existing volume UI, including an open
     * slider and the mute icon, with exact incremental/full redraw parity. */
    d.sh.mixer_state=2;d.sh.volume_open=1;
    desk_composite(&d,(struct desk_box){0,0,d.width,d.height});d.damage.count=0;
    d.sh.volume=21;d.sh.muted=1;desk_shell_volume_damage(&d);assert(d.damage.count);redraw();
    d.sh.volume=57;d.sh.muted=0;desk_shell_volume_damage(&d);assert(d.damage.count);redraw();
    d.sh.volume_open=0;desk_composite(&d,(struct desk_box){0,0,d.width,d.height});d.damage.count=0;
    struct ciuki_media_state s = {.version = 1, .size = sizeof(s), .removable_mask = 1u << 4};
    desk_shell_media_update(&d, &s); redraw();
    s.removable_mask = 0; desk_shell_media_update(&d, &s); redraw();
    s.removable_mask = 1u << 4; desk_shell_media_update(&d, &s); redraw();
    d.sh.cfg.clock_24h = 0;
    for (int popup = 0; popup < 4; popup++) {
        d.realtime_second = 9 * 3600 + 59 * 60;
        d.sh.volume_open = d.sh.network_open = d.sh.media_open = d.sh.tooltip = 0;
        if (popup < 3) click(popup == 2 ? SH_TRAY_MEDIA : (enum sh_tray_icon)popup);
        else d.sh.tooltip = 2;
        desk_composite(&d, (struct desk_box){0, 0, d.width, d.height});
        d.damage.count = 0;
        uint64_t previous = d.realtime_second;
        int old_width = desk_shell_tray_box(&d).w;
        d.realtime_second = 10 * 3600;
        assert(desk_shell_tray_box(&d).w >= old_width);
        desk_shell_clock_damage(&d, previous);
        for(unsigned k=0;k<d.damage.count;k++)
            assert(d.damage.boxes[k].w<(int)d.width); /* tray rollover never the whole bar */
        redraw();
        old_width = desk_shell_tray_box(&d).w;
        d.sh.cfg.clock_seconds = 1;
        desk_shell_tray_damage(&d, old_width); redraw();
        old_width = desk_shell_tray_box(&d).w;
        d.sh.cfg.clock_seconds = 0;
        desk_shell_tray_damage(&d, old_width); redraw();
    }
    d.sh.volume_open = d.sh.network_open = d.sh.media_open = d.sh.tooltip = 0;
    d.sh.cfg.clock_seconds=0;d.realtime_second=12*3600+2;d.damage.count=0;
    desk_shell_clock_damage(&d,12*3600+1);assert(!d.damage.count);
    d.realtime_second = 12 * 3600; desk_composite(&d, (struct desk_box){0, 0, d.width, d.height});
    d.damage.count = 0; d.realtime_second = 13 * 3600;
    desk_shell_clock_damage(&d, 12 * 3600); redraw();
    /* Removing media while its popup is open also erases the old popup. */
    click(SH_TRAY_MEDIA); redraw();
    s.removable_mask = 0; desk_shell_media_update(&d, &s); assert(!d.sh.media_open); redraw();
}
static void shell_layout(void)
{
    size_t bytes=(size_t)d.width*DESK_TOPBAR*4;
    uint32_t *top=malloc(bytes); assert(top);
    desk_composite(&d,(struct desk_box){0,0,d.width,d.height});
    memcpy(top,d.pixels,bytes);
    /* Focus, captions and notices must never add text to the free top bar. */
    d.focus=0; strcpy(d.clients[0].title,"Caption belongs to the window");
    strcpy(d.notice,"No top-bar notice");
    desk_composite(&d,(struct desk_box){0,0,d.width,DESK_TOPBAR});
    assert(!memcmp(top,d.pixels,bytes)); d.focus=-1; d.notice[0]=0;
    /* The direct fixture title edit also changes its bottom task label. */
    desk_composite(&d,(struct desk_box){0,0,d.width,d.height});
    struct desk_box orb=desk_start_button(&d);
    assert(orb.x==0 && orb.y==0 && orb.w==DESK_START_W && orb.h==DESK_TOPBAR);   /* fx-startbar: the tab at the corner */
    d.mouse_x=orb.x+orb.w/2; d.mouse_y=orb.y+orb.h/2;
    d.damage.count=0; desk_shell_motion(&d); assert(d.sh.start_hot); redraw();
    assert(memcmp(top,d.pixels,bytes)); memcpy(top,d.pixels,bytes);
    assert(desk_shell_button(&d,CIUKI_BUTTON_LEFT,1) && d.menu_open); redraw();
    assert(memcmp(top,d.pixels,bytes));
    assert(desk_menu_box(&d).x==orb.x);
    desk_menu_close(&d); redraw();
    d.mouse_x=0; d.mouse_y=DESK_TOPBAR+1; desk_shell_motion(&d); redraw();
    desk_shell_notify(&d,"Notification","Anchored below the top bar",DU_DLG_ICON_INFO,SH_NOTIFY_DETAILS);
    struct desk_box notice=desk_shell_notification_bounds(&d);
    assert(notice.y>=DESK_TOPBAR && notice.y+notice.h<=(int)d.height-DESK_TASKBAR_H);
    redraw(); assert(desk_shell_key(&d,DU_KEY_ESC,1)); redraw();
    free(top);
}
int main(void)
{
    FILE *f=fopen(DU_ICON_PORTRAIT_PATH,"rb"); assert(f);
    assert(fread(portrait,4,256*256,f)==256*256 && !fclose(f));
    const unsigned widths[] = {320, 640, 800, 1024}, heights[]={240,480,600,768};
    for (int theme = 0; theme < desk_theme_count(); theme++) for (unsigned size = 0; size < 4; size++) for (int rgb565=0; rgb565<2; rgb565++) {
        fake_reset(); desk_init(&d, &fake_ops, widths[size], heights[size]);
        d.hw_cursor=1; /* Scene parity; cursor movement is covered by the presenter replay. */
        d.portrait=portrait;
        d.icon = store; desk_shell_enable(&d);
        snprintf(d.sh.cfg.theme, sizeof(d.sh.cfg.theme), "%s", desk_theme_at(theme)->name);
        d.sh.cfg.layout_switch=0; d.sh.cfg.language_indicator=0; /* Independent indicator has its own rows. */
        desk_shell_apply(&d);
        d.lfb_bytes_per_pixel=rgb565 ? 2 : 4;
        d.pixels = calloc((size_t)d.width * d.height, 4); assert(d.pixels);
        for (int i = 0; i < DESK_CLIENTS; i++) { d.clients[i].window = 1; d.clients[i].minimized = 1; }
        d.realtime_second = 12 * 3600; d.sh.cfg.clock_24h = 1; d.sh.cfg.clock_seconds = 0;
        geometry("12:00", 0);
        /* fx-timezone: migration subtracts Rome's bias from realtime and
         * publishes that bias to the desktop. The visible wall clock stays
         * 12:00 in winter (+1) and summer (+2). Check the rendered text. */
        d.realtime_second = 11 * 3600; d.local_offset = 3600;
        geometry("12:00", 0);
        d.realtime_second = 10 * 3600; d.local_offset = 7200;
        geometry("12:00", 0);
        d.local_offset = 0; d.realtime_second = 12 * 3600;
        language_indicator(); power_indicator(); pccard_indicator();
        printf("TRAY_GEOMETRY %s %u width=%d clock=%d\n", desk_theme->name, d.width,
               desk_shell_tray_box(&d).w, du_text_width("12:00"));
        icon(SH_TRAY_VOLUME, desk_volume_icon_name(d.sh.volume, d.sh.muted), 0);   /* fx-deskurgent: the speaker follows the level */ icon(SH_TRAY_NETWORK, "network-error", 1);
        d.sh.media.removable_mask = 1u << 4; d.sh.mixer_state = -1; d.sh.muted = 1;
        geometry("12:00", 1);
        icon(SH_TRAY_VOLUME, "audio-volume-muted", 1); icon(SH_TRAY_MEDIA, "drive-removable-media", 0);
        d.sh.network.present = 1; d.sh.network.link = CIUKI_NET_LINK_DOWN;
        d.sh.cfg.clock_seconds = 1; geometry("12:00:00", 1); icon(SH_TRAY_NETWORK, "network-offline", 0);
        d.sh.cfg.clock_24h = 0; d.sh.cfg.clock_seconds = 0; geometry("12:00 PM", 1);
        d.sh.network.link = CIUKI_NET_LINK_UP; d.sh.mixer_state = 2;
        d.sh.cfg.clock_seconds = 1; geometry("12:00:00 PM", 1);
        icon(SH_TRAY_NETWORK, "network-wired", 0); icon(SH_TRAY_VOLUME, "audio-volume-muted", 0);
        d.sh.cfg.clock_seconds = 0; transitions(); shell_layout();
        free(d.pixels); d.pixels = NULL; desk_render_release(&d); assert(!fake_live());
    }
    puts("PASS tray layout: both themes, four widths, four clock formats, top-bar status, PC Card icon, empty caption area, orb states, bottom tasks and exact incremental redraws");
    return 0;
}
