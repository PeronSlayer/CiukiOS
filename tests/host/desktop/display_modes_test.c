/* f1-23: production compositor relayout and cfg round trip. */
#include "fake.h"
#include <stdio.h>
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static struct desktop d;
/* Preference notifications may follow CONFIGURE after a mode change. */
static const struct ciuki_message *configuration_since(unsigned first)
{
    for (unsigned i=fake_sent;i>first;i--)
        if (fake_messages[i-1].data[0]==DESK_SHELL_VERSION && fake_messages[i-1].data[1]==DESK_CONFIGURE)
            return &fake_messages[i-1];
    assert(!"missing display CONFIGURE"); return NULL;
}
static int mode_set(struct desktop *desktop,uint16_t mode)
{ assert(desktop==&d); desktop->display_mode=desktop->display_pending=mode; return 0; }
int main(void)
{
    fake_reset(); desk_init(&d, &fake_ops, 1024, 768); desk_shell_enable(&d);
    struct desk_client *c = &d.clients[0]; fake_channel(8); c->channel = 8;
    c->window = c->hello = c->resizable = 1; c->version = DESK_SHELL_VERSION; c->minor = 1;
    c->min_width = c->min_height = 100; c->max_width = 1600; c->max_height = 1200;
    c->step_width = c->step_height = 1; c->frame = (struct desk_box){400,300,800,600};
    c->restore = c->frame; d.mouse_x = 1000; d.mouse_y = 750;
    strcpy(d.sh.cfg.wallpaper,"none");
    d.pixels = calloc(640*480,4); assert(d.pixels);
    desk_display_relayout(&d, 640, 480);
    assert(d.width == 640 && d.height == 480 && c->frame.x >= 0 && c->frame.y >= DESK_TOPBAR);
    assert(c->frame.x + c->frame.w <= 640 && c->frame.y + c->frame.h <= 480 - DESK_TASKBAR_H);
    assert(d.mouse_x == 639 && d.mouse_y == 479 && !d.sh.wall_valid);
    assert(d.damage.count == 1 && d.damage.boxes[0].w == 640 && d.damage.boxes[0].h == 480);
    desk_flush(&d,0);
    (void)configuration_since(0);
    unsigned old_sent = fake_sent;
    assert(!desk_shell_wallpaper_update(&d) && d.sh.wall_w == 640 && d.sh.wall_h == 480);
    assert(d.sh.icons[0].box.y >= DESK_TOPBAR);
    free(d.pixels); d.pixels = calloc(1024*768,4); assert(d.pixels);
    struct desk_box restore = c->frame;
    /* Preserve a nonzero old origin: relayout must fit the new size at the
     * maximized origin before applying the available-space limits. */
    c->zoomed = 1; c->restore = restore;
    assert(c->zoomed && !memcmp(&c->restore,&restore,sizeof(restore)));
    assert(!desk_resize_hit(c,c->frame.x,c->frame.y));
    desk_geometry_begin(&d,0,1);
    assert(!d.keyboard_geometry && d.drag == -1);
    desk_display_relayout(&d, 1024, 768);
    assert(c->frame.x == 0 && c->frame.y == DESK_TOPBAR && c->frame.w == 1024 && c->frame.h == 768-DESK_BARS);
    desk_flush(&d,0);
    assert(!d.sh.wall_valid);
    (void)configuration_since(old_sent);
    assert(!desk_shell_wallpaper_update(&d) && d.sh.wall_w == 1024 && d.sh.wall_h == 768);
    for (int i = 0; i < d.sh.icon_count; i++) assert(d.sh.icons[i].box.y + d.sh.icons[i].box.h <= 768 - DESK_TASKBAR_H);
    /* A depth-only change still configures the client; a smaller mode refits
     * the maximized frame without replacing its saved normal geometry. */
    uint32_t serial = c->resize_serial;
    old_sent = fake_sent;
    desk_display_relayout(&d,1024,768);
    assert(c->zoomed && c->resize_serial != serial);
    assert(c->frame.x == 0 && c->frame.y == DESK_TOPBAR && c->frame.w == 1024 && c->frame.h == 768-DESK_BARS);
    desk_flush(&d,0);
    assert(desk_get32(configuration_since(old_sent)->data+12) == c->resize_serial);
    free(d.pixels); d.pixels = calloc(640*480,4); assert(d.pixels);
    desk_display_relayout(&d,640,480);
    assert(c->zoomed && c->frame.x == 0 && c->frame.y == DESK_TOPBAR && c->frame.w == 640 && c->frame.h == 480-DESK_BARS);
    assert(!memcmp(&c->restore,&restore,sizeof(restore)));
    desk_flush(&d,0);
    desk_zoom(&d,0);
    assert(!c->zoomed && !memcmp(&c->frame,&restore,sizeof(restore)));
    desk_flush(&d,0);
    puts("PASS display maximized: grow/shrink refit, depth-only CONFIGURE, saved restore geometry, mouse/keyboard resize blocked");
    puts("PASS display compositor: 1024x768 -> 640x480 -> 1024x768, clamped windows/pointer, CONFIGURE, bars/icons/wallpaper");
    /* Full-screen keeps the compositor's RAM scene alive while its physical
     * grant is unavailable. Returning the grant must allow the retry to
     * finish without restarting the compositor or discarding its damage. */
    unsigned presents=fake_presents;
    desk_damage_add(&d.damage,(struct desk_box){0,0,640,480},640,480);
    fake_fail_present=1;
    assert(desk_redraw(&d)<0 && !d.frame_stats.completed && d.damage.count);
    assert(fake_presents==presents);
    fake_fail_present=0;
    assert(!desk_redraw(&d) && d.frame_stats.completed && !d.damage.count);
    assert(fake_presents>presents && d.scanout_valid);
    puts("PASS f3-36 compositor: unavailable display retains damage; returned lease resumes presents and completes the desktop frame");
    d.sh.cfg.display_mode = 0x118; d.display_mode = 0x118; d.display_pending = 0x111;
    d.damage.count = 0;
    assert(!desk_display_frame_commit(&d,0) && d.sh.cfg.display_mode == 0x118); /* allocation failed: old mode */
    d.display_mode = 0x111; d.damage.count = 1;
    assert(!desk_display_frame_commit(&d,0) && d.sh.cfg.display_mode == 0x118);
    d.damage.count = 0;
    assert(!desk_display_frame_commit(&d,-1) && d.sh.cfg.display_mode == 0x118);
    assert(desk_display_frame_commit(&d,0) && !d.display_pending && d.sh.cfg.display_mode == 0x118);
    assert(!desk_display_frame_commit(&d,0));
    d.display_reply_mode=0x118; d.display_reply_preview=1; d.display_mode=d.display_pending=0x118;
    assert(desk_display_frame_commit(&d,0)==DESK_DISPLAY_PREVIEW_FRAME && d.sh.cfg.display_mode==0x118);
    assert(!d.display_pending); d.display_reply_mode=0; d.display_reply_preview=0;
    d.display_mode=d.display_pending=0x118;
    assert(desk_display_frame_commit(&d,0)==DESK_DISPLAY_COMPLETE_FRAME && d.sh.cfg.display_mode==0x118);
    /* T23: a temporary Win32 carrier or DOS return to 274, followed by an
     * unrelated settings save, must not make 640x480 the next boot's mode. */
    d.display_mode=d.display_pending=274;
    assert(desk_display_frame_commit(&d,0)==DESK_DISPLAY_COMPLETE_FRAME);
    static struct ciuki_settings durable;
    desk_preferences_persistent(&d,&durable);
    assert(durable.display_mode==280 && !d.sh.want_save);
    /* An accepted startup mode which never completed a frame can roll back.
     * Only startup recovery resets the preference and explains the fallback. */
    d.display_start_mode=280; d.display_pending=274;
    assert(desk_display_frame_commit(&d,0)==DESK_DISPLAY_COMPLETE_FRAME);
    assert(d.sh.cfg.display_mode==274 && d.sh.want_save && !d.display_start_mode);
    assert(!strcmp(d.sh.message_title,"Display Settings") && strstr(d.sh.message_text,"640x480"));
    assert(!strstr(d.sh.message_text,"error (5)"));
    for (int i=1;i<DESK_CLIENTS;i++) desk_drop_client(&d,i);
    d.sh.cfg.display_mode=280; d.sh.want_save=0; d.damage.count=0;
    d.display_start_mode=d.display_mode=d.display_pending=280;
    assert(desk_display_frame_commit(&d,0)==DESK_DISPLAY_COMPLETE_FRAME);
    assert(!d.display_start_mode && !d.sh.want_save && d.sh.cfg.display_mode==280);
    /* fx-m64true: the driver's preferred default (no saved choice) that the
     * kernel replaced by its firmware fallback saves nothing, shows nothing. */
    d.sh.cfg.display_mode=0; d.sh.want_save=0; d.sh.message_title[0]=0; d.damage.count=0;
    d.display_start_mode=0x7c02; d.display_start_default=1; d.display_mode=d.display_pending=0x117;
    assert(desk_display_frame_commit(&d,0)==DESK_DISPLAY_COMPLETE_FRAME);
    assert(!d.display_start_mode && !d.display_start_default && !d.sh.want_save && !d.sh.cfg.display_mode && !d.sh.message_title[0]);
    d.display_start_mode=0x7c02; d.display_start_default=1; d.display_mode=d.display_pending=0x7c02;
    assert(desk_display_frame_commit(&d,0)==DESK_DISPLAY_COMPLETE_FRAME);
    assert(!d.display_start_mode && !d.display_start_default && !d.sh.want_save && !d.sh.cfg.display_mode);
    d.sh.cfg.display_mode=280;
    puts("PASS display persistence: failed/partial/preview/lease/return frames preserve confirmed preference; startup rollback resets it once; a preferred default is never saved");
    static struct ciuki_settings saver_config, saver_roundtrip;
    static char saver_text[CFG_TEXT_MAX];
    cfg_defaults(&saver_config);
    const char *saver_values="saver_enabled=1\nsaver_seconds=2147483647\nsaver_kind=2\nmonitor_seconds=300\nfuture=preserved\n";
    assert(!cfg_parse(&saver_config,saver_values,strlen(saver_values)));
    size_t saver_n=cfg_format(&saver_config,saver_text,sizeof(saver_text)); assert(saver_n);
    cfg_defaults(&saver_roundtrip); assert(!cfg_parse(&saver_roundtrip,saver_text,saver_n));
    assert(saver_roundtrip.saver_enabled && saver_roundtrip.saver_seconds==2147483647 &&
           saver_roundtrip.saver_kind==2 && saver_roundtrip.monitor_seconds==300 && strstr(saver_roundtrip.extra,"future=preserved"));
    const char *invalid="saver_seconds=2147483648\nsaver_kind=3\nmonitor_seconds=-1\n";
    assert(cfg_parse(&saver_roundtrip,invalid,strlen(invalid))==3);
    puts("PASS G10 settings: seconds, signed-INT bound, enable/type, monitor interval, unknown-key preservation and invalid values");
    struct ciuki_settings s, after; cfg_defaults(&s); s.display_mode = 0x118;
    char text[CFG_TEXT_MAX]; size_t n = cfg_format(&s,text,sizeof(text));
    assert(n && strstr(text,"display_mode=280\n")); cfg_defaults(&after);
    assert(!cfg_parse(&after,text,n) && after.display_mode == 0x118);
    cfg_defaults(&after); assert(!after.display_mode);
    assert(cfg_parse(&after,"display_mode=65536\n",19) == 1 && !after.display_mode);
    assert(cfg_parse(&after,"display_mode=-1\n",16) == 1 && !after.display_mode);
    const char valid[] = "display_mode=65535\n"; assert(!cfg_parse(&after,valid,sizeof(valid)-1) && after.display_mode == 65535);
    puts("PASS desktop.cfg: display_mode decimal round trip, loader default, malformed/range rejection");
    struct ciuki_message m; struct desk_packet p;
    desk_message(&m,DESK_SETTINGS,24); m.data[0] = DESK_SHELL_VERSION;
    desk_put32(m.data+8,DESK_SETTINGS_DISPLAY); desk_put32(m.data+12,0x111);
    assert(desk_parse(&m,1,NULL,&p) && p.values[0] == 0x111);
    desk_put32(m.data+16,60000); assert(desk_parse(&m,1,NULL,&p) && p.values[1]==60000);
    desk_put32(m.data+16,300001); assert(!desk_parse(&m,1,NULL,&p));
    desk_put32(m.data+16,0); desk_put32(m.data+12,65536); assert(!desk_parse(&m,1,NULL,&p));
    desk_put32(m.data+8,DESK_SETTINGS_DISPLAY_PREVIEW);desk_put32(m.data+12,0x111);
    assert(desk_parse(&m,1,NULL,&p) && p.request==DESK_SETTINGS_DISPLAY_PREVIEW);
    desk_put32(m.data+16,75000);assert(desk_parse(&m,1,NULL,&p) && p.values[1]==75000);
    desk_put32(m.data+16,300001);assert(!desk_parse(&m,1,NULL,&p));
    puts("PASS display IPC: Control Panel settings relay, bounded uint16 id and reserved values");
    /* Native request admission, completed frame classification and reply. */
    c->program=DESK_APP_CONTROL; c->pid=7; c->tx_count=0; d.display_set=mode_set;
    desk_message(&m,DESK_SETTINGS,24);m.data[0]=DESK_SHELL_VERSION;m.data[2]=(uint8_t)c->minor;m.sender_pid=7;
    desk_put32(m.data+4,42);desk_put32(m.data+8,DESK_SETTINGS_DISPLAY_PREVIEW);desk_put32(m.data+12,0x111);
    desk_receive(&d,0,&m);assert(d.display_reply_preview && d.display_reply_mode==0x111 && !c->tx_count);
    assert(desk_display_frame_commit(&d,0)==DESK_DISPLAY_PREVIEW_FRAME && d.sh.cfg.display_mode==0x118);
    desk_display_reply(&d,0);assert(!d.display_reply_preview && !d.display_reply_mode && c->tx_count==1);
    assert(desk_parse(&c->tx[c->tx_head],0,NULL,&p) && p.serial==42 && !p.result);c->tx_count=0;
    desk_put32(m.data+4,43);desk_put32(m.data+8,DESK_SETTINGS_DISPLAY);desk_put32(m.data+12,0x118);
    desk_receive(&d,0,&m);assert(!d.display_reply_preview && d.display_reply_mode==0x118);
    assert(desk_display_frame_commit(&d,0)==DESK_DISPLAY_COMPLETE_FRAME);desk_display_reply(&d,0);c->tx_count=0;
    c->program=0;desk_put32(m.data+8,DESK_SETTINGS_DISPLAY_PREVIEW);
    desk_receive(&d,0,&m);assert(c->tx_count==1 && !d.display_pending);
    assert(desk_parse(&c->tx[c->tx_head],0,NULL,&p) && p.result==-EPERM);
    puts("PASS display preview ownership: admitted Control Panel request, deferred reply, no automatic preference save, ordinary-client refusal");
    desk_drop_client(&d,0); free(d.pixels); free(d.sh.wall);
    assert(!fake_live()); return 0;
}
