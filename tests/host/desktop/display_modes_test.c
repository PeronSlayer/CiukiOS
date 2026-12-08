/* f1-23: production compositor relayout and cfg round trip. */
#include "fake.h"
#include <stdio.h>
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "display_default.h"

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
    assert(d.display_default_outcome==-1); d.display_default_outcome=0;   /* round 2: the fallback is a failed test */
    d.display_start_mode=0x7c02; d.display_start_default=1; d.display_mode=d.display_pending=0x7c02;
    assert(desk_display_frame_commit(&d,0)==DESK_DISPLAY_COMPLETE_FRAME);
    assert(!d.display_start_mode && !d.display_start_default && !d.sh.want_save && !d.sh.cfg.display_mode);
    assert(d.display_default_outcome==1); d.display_default_outcome=0;    /* round 2: a complete frame showed it */
    d.display_start_mode=280; d.display_mode=d.display_pending=280;      /* a saved choice: no record outcome */
    assert(desk_display_frame_commit(&d,0)==DESK_DISPLAY_COMPLETE_FRAME && !d.display_default_outcome);
    d.sh.cfg.display_mode=280;
    {
        /* fx-m64true round 2 (decision 4): the durable record of the
         * preferred default (display_default.h), on the Armada E500's
         * inventory: firmware 1024x768x16 (117h) and x24 (118h, in force),
         * native 1024x768x32 (7C02h, preferred). */
        static struct ciuki_display_info info;
        memset(&info,0,sizeof(info));
        info.width=1024; info.height=768; info.bpp=24; info.pitch=3072; info.vram_bytes=8323072;
        info.pci_vendor=0x1002; info.pci_device=0x4c4d; info.mode_count=4;
        info.modes[0]=(struct ciuki_display_mode){0x111,640,480,16,1280,CIUKI_DISPLAY_MODE_LINEAR,0};
        info.modes[1]=(struct ciuki_display_mode){0x117,1024,768,16,2048,CIUKI_DISPLAY_MODE_LINEAR,0};
        info.modes[2]=(struct ciuki_display_mode){0x118,1024,768,24,3072,CIUKI_DISPLAY_MODE_LINEAR,1};
        info.modes[3]=(struct ciuki_display_mode){0x7c02,1024,768,32,4096,
            CIUKI_DISPLAY_MODE_LINEAR|CIUKI_DISPLAY_MODE_NATIVE|CIUKI_DISPLAY_MODE_PREFERRED,0};
        struct desk_display_default rec,next,back; int action,skipped,resumed; char text[DESK_DISPLAY_DEFAULT_TEXT];
        memset(&rec,0,sizeof(rec));
        /* First boot: no record; the attempt is written before the set. */
        assert(desk_dd_choose(&info,&rec,0,"upd13r",0,&action,&next,&skipped,&resumed)==0x7c02 && !skipped);
        assert(action==DESK_DD_WRITE && next.state==DESK_DD_ATTEMPT && next.width==1024 && next.bpp==32);
        int n=desk_dd_format(&next,text,sizeof(text));
        assert(n>0 && !strcmp(text,"schema=1\nstate=attempt\nmode=1024x768x32\npci=1002:4c4d\nvram=8323072\nbuild=upd13r\nboot=0\n"));
        assert(!desk_dd_parse(text,(size_t)n,&back) && back.state==DESK_DD_ATTEMPT && back.vram==8323072 &&
               back.vendor==0x1002 && back.device==0x4c4d && !strcmp(back.build,"upd13r"));
        /* An attempt left by a boot that never finished counts as failed:
         * the firmware 16 bpp mode instead, the record becomes "failed". */
        assert(desk_dd_choose(&info,&back,1,"upd13r",0,&action,&next,&skipped,&resumed)==0x117 && skipped);
        assert(action==DESK_DD_WRITE && next.state==DESK_DD_FAILED);
        /* A failed record is kept and keeps the default off. */
        assert(desk_dd_choose(&info,&next,1,"upd13r",0,&action,&next,&skipped,&resumed)==0x117 && skipped && action==DESK_DD_KEEP);
        back.state=DESK_DD_FAILED;
        info.modes[1].current=1; info.modes[2].current=0; info.bpp=16; info.pitch=2048;
        assert(desk_dd_choose(&info,&back,1,"upd13r",0,&action,&next,&skipped,&resumed)==0 && skipped && action==DESK_DD_KEEP);
        info.modes[1].current=0; info.modes[2].current=1; info.bpp=24; info.pitch=3072;
        /* A new kernel build (driver) or another adapter tests it again. */
        assert(desk_dd_choose(&info,&back,1,"upd14",0,&action,&next,&skipped,&resumed)==0x7c02 && !skipped);
        assert(action==DESK_DD_WRITE && next.state==DESK_DD_ATTEMPT && !strcmp(next.build,"upd14"));
        info.vram_bytes=16u*1024*1024;
        assert(desk_dd_choose(&info,&back,1,"upd13r",0,&action,&next,&skipped,&resumed)==0x7c02 && !skipped && action==DESK_DD_WRITE);
        info.vram_bytes=8323072;
        /* A record of another mode does not keep this default off. */
        back.bpp=16;
        assert(desk_dd_choose(&info,&back,1,"upd13r",0,&action,&next,&skipped,&resumed)==0x7c02 && !skipped && action==DESK_DD_WRITE);
        /* A firmware default needs no record. */
        info.modes[3].linear=CIUKI_DISPLAY_MODE_LINEAR|CIUKI_DISPLAY_MODE_NATIVE;
        info.modes[1].linear=CIUKI_DISPLAY_MODE_LINEAR|CIUKI_DISPLAY_MODE_PREFERRED;
        assert(desk_dd_choose(&info,&rec,0,"upd13r",0,&action,&next,&skipped,&resumed)==0x117 && action==DESK_DD_KEEP);
        /* Malformed records are refused (the desktop removes them). */
        static const char *bad[]={"schema=2\nstate=failed\nmode=1024x768x32\npci=1002:4c4d\nvram=1\nbuild=x\n",
            "schema=1\nstate=failed\nmode=1024x768x8\npci=1002:4c4d\nvram=1\nbuild=x\n",
            "schema=1\nstate=failed\nmode=1024x768x32\npci=1002-4c4d\nvram=1\nbuild=x\n",
            "schema=1\nstate=failed\nmode=1024x768x32\npci=1002:4c4d\nvram=1\n",
            "schema=1\nstate=failed\nmode=1024x768x32\npci=1002:4c4d\nvram=1\nbuild=x",
            "schema=1\nstate=maybe\nmode=1024x768x32\npci=1002:4c4d\nvram=1\nbuild=x\n"};
        for (unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) assert(desk_dd_parse(bad[i],strlen(bad[i]),&back)==-1);
        puts("PASS fx-m64true round 2 display default record: attempt before the native set, unended or fallback is failed, "
             "failed keeps the default off (firmware 16 bpp instead), new build or adapter retests, malformed refused");
        /* Round 3 (review F2b): "failed" only for a mode the driver struck.
         * A transient refusal (out of memory, busy) leaves 7C02h listed. */
        struct desk_display_default tried;
        memset(&tried,0,sizeof(tried)); tried.width=1024; tried.height=768; tried.bpp=32;
        info.modes[3].linear=CIUKI_DISPLAY_MODE_LINEAR|CIUKI_DISPLAY_MODE_NATIVE|CIUKI_DISPLAY_MODE_PREFERRED;
        assert(!desk_dd_struck(&info,&tried));
        info.mode_count=3;   /* struck: the driver withdrew it, its fallback 117h stays */
        assert(desk_dd_struck(&info,&tried));
        info.modes[3]=(struct ciuki_display_mode){0x7c01,800,600,32,3200,CIUKI_DISPLAY_MODE_LINEAR|CIUKI_DISPLAY_MODE_NATIVE,0};
        info.mode_count=4;   /* another native mode left: still struck */
        assert(desk_dd_struck(&info,&tried));
        info.modes[3]=(struct ciuki_display_mode){0x7c02,1024,768,32,4096,CIUKI_DISPLAY_MODE_LINEAR,0};
        assert(desk_dd_struck(&info,&tried));   /* a firmware entry of that geometry is not the native mode */
        /* Round 3 (review F1): the attempt ends on the first user input
         * after the frame that showed the default, not on the frame. */
        struct desk_dd_pending pending={0};
        assert(desk_dd_settle(&pending,1,7)==DESK_DD_SETTLE_NONE);          /* nothing armed */
        pending=(struct desk_dd_pending){.armed=1};
        assert(desk_dd_settle(&pending,0,7)==DESK_DD_SETTLE_NONE);          /* no frame yet; input during boot */
        assert(desk_dd_settle(&pending,0,8)==DESK_DD_SETTLE_NONE);
        assert(desk_dd_settle(&pending,1,9)==DESK_DD_SETTLE_SHOWN && pending.shown && pending.inputs==9);
        for (int turn=0;turn<5;turn++) assert(desk_dd_settle(&pending,0,9)==DESK_DD_SETTLE_NONE);   /* dark panel: no input */
        assert(pending.armed);   /* the attempt stays: a power-off makes the next boot skip it */
        assert(desk_dd_settle(&pending,0,10)==DESK_DD_SETTLE_CONFIRMED && !pending.armed);
        assert(desk_dd_settle(&pending,0,11)==DESK_DD_SETTLE_NONE);
        pending=(struct desk_dd_pending){.armed=1};
        assert(desk_dd_settle(&pending,-1,3)==DESK_DD_SETTLE_REPLACED && !pending.armed);   /* kernel fallback */
        assert(desk_dd_settle(&pending,0,4)==DESK_DD_SETTLE_NONE);
        puts("PASS fx-m64true round 3 display default record: failed only when the driver struck the mode, "
             "removed on the first input after the frame that showed it, kept while no input arrives");
        /* fx-followups8 (m64true review R2): only a real hardware press confirms the picture. */
        struct ciuki_input_event ev={.source=1,.type=CIUKI_INPUT_KEY,.code=0x1c,.value=1};
        assert(desk_dd_confirms(&ev));                                  /* a PS/2 (native) key press */
        ev.source=2; assert(desk_dd_confirms(&ev));                     /* firmware keyboard (BIOS-driven) */
        ev.source=3; assert(desk_dd_confirms(&ev));                     /* USB keyboard */
        ev.value=0; assert(!desk_dd_confirms(&ev));                     /* the release of a key pressed before the picture */
        ev.value=2; assert(!desk_dd_confirms(&ev));                     /* auto-repeat */
        ev=(struct ciuki_input_event){.source=1,.type=CIUKI_INPUT_BUTTON,.code=1,.value=1};
        assert(desk_dd_confirms(&ev));                                  /* a button press */
        ev.value=0; assert(!desk_dd_confirms(&ev));                     /* button release */
        ev=(struct ciuki_input_event){.source=1,.type=CIUKI_INPUT_MOTION,.value=5,.value2=3};
        assert(!desk_dd_confirms(&ev));                                 /* a touchpad brushed to wake a dark panel */
        ev=(struct ciuki_input_event){.source=1,.type=CIUKI_INPUT_TEXT,.code='a',.value=1};
        assert(!desk_dd_confirms(&ev));
        ev=(struct ciuki_input_event){.source=0xACC0,.type=CIUKI_INPUT_BUTTON,.code=1,.value=1};   /* DESK_ACCESS_SOURCE: MouseKeys/SerialKeys */
        assert(!desk_dd_confirms(&ev));
        ev=(struct ciuki_input_event){.source=7,.type=CIUKI_INPUT_KEY,.value=1};                   /* CIUKI_INPUT_SOURCE_LEASE */
        assert(!desk_dd_confirms(&ev));
        ev=(struct ciuki_input_event){.source=0,.type=CIUKI_INPUT_KEY,.value=1};                   /* no hardware source */
        assert(!desk_dd_confirms(&ev) && !desk_dd_confirms(0));
        /* The count the desktop keeps follows it: motion and releases leave the attempt standing. */
        pending=(struct desk_dd_pending){.armed=1};
        uint64_t confirming=0;
        assert(desk_dd_settle(&pending,1,confirming)==DESK_DD_SETTLE_SHOWN);
        for (int i=0;i<20;i++) assert(desk_dd_settle(&pending,0,confirming)==DESK_DD_SETTLE_NONE);   /* motion, key-ups: no count */
        confirming++;                                                  /* a real key press */
        assert(desk_dd_settle(&pending,0,confirming)==DESK_DD_SETTLE_CONFIRMED);
        {   /* The desktop's own count (input.c input()): only confirming events raise it. */
            uint64_t base=d.confirm_inputs, all=d.inputs;
            struct ciuki_input_event e1={.source=1,.type=CIUKI_INPUT_MOTION,.value=2,.value2=1};
            struct ciuki_input_event e2={.source=1,.type=CIUKI_INPUT_KEY,.code=0x7e,.value=0};
            struct ciuki_input_event e3={.source=0xACC0,.type=CIUKI_INPUT_BUTTON,.code=1,.value=0};
            desk_input_unfiltered(&d,&e1); desk_input_unfiltered(&d,&e2); desk_input_unfiltered(&d,&e3);
            assert(d.inputs==all+3 && d.confirm_inputs==base);
            struct ciuki_input_event e4={.source=1,.type=CIUKI_INPUT_KEY,.code=0x7e,.value=1};
            uint64_t presents=d.presents;
            /* Round 2 (review F1): a press before this desktop instance drew its first frame confirms nothing. */
            d.presents=0;
            desk_input_unfiltered(&d,&e4);
            assert(d.inputs==all+4 && d.confirm_inputs==base);
            d.presents=1;
            desk_input_unfiltered(&d,&e4);
            assert(d.inputs==all+5 && d.confirm_inputs==base+1);
            d.presents=presents;
            /* A desktop restarted within the start resumes the attempt (display_start_preferred): its pending
             * record counts from the restart, so a press before the first present leaves the attempt standing,
             * and the first press after a frame ends it. */
            struct desk_dd_pending resumed_pending={.armed=1,.shown=1,.inputs=d.confirm_inputs};
            d.presents=0;
            desk_input_unfiltered(&d,&e4); desk_input_unfiltered(&d,&e4);
            assert(desk_dd_settle(&resumed_pending,0,d.confirm_inputs)==DESK_DD_SETTLE_NONE && resumed_pending.armed);
            d.presents=1;
            desk_input_unfiltered(&d,&e4);
            assert(desk_dd_settle(&resumed_pending,0,d.confirm_inputs)==DESK_DD_SETTLE_CONFIRMED && !resumed_pending.armed);
            d.presents=presents;
        }
        puts("PASS fx-followups8 display default input rule: only a hardware key or button press confirms, "
             "not motion, release, repeat, text, accessibility or lease events");
        /* fx-followups8 (m64true review R3): a boot identity in the record. */
        info.modes[1].linear=CIUKI_DISPLAY_MODE_LINEAR; info.modes[1].current=0;
        info.modes[3]=(struct ciuki_display_mode){0x7c02,1024,768,32,4096,
            CIUKI_DISPLAY_MODE_LINEAR|CIUKI_DISPLAY_MODE_NATIVE|CIUKI_DISPLAY_MODE_PREFERRED,0};
        info.mode_count=4; info.modes[2].current=1;
        memset(&rec,0,sizeof(rec));
        assert(desk_dd_choose(&info,&rec,0,"upd13s",41,&action,&next,&skipped,&resumed)==0x7c02 && !skipped && !resumed);
        assert(action==DESK_DD_WRITE && next.state==DESK_DD_ATTEMPT && next.boot==41);
        n=desk_dd_format(&next,text,sizeof(text));
        assert(n>0 && !strcmp(text,"schema=1\nstate=attempt\nmode=1024x768x32\npci=1002:4c4d\nvram=8323072\nbuild=upd13s\nboot=41\n"));
        assert(!desk_dd_parse(text,(size_t)n,&back) && back.boot==41 && back.state==DESK_DD_ATTEMPT);
        /* A record of an older kernel without the line parses with boot 0 (unknown). */
        static const char old[]="schema=1\nstate=attempt\nmode=1024x768x32\npci=1002:4c4d\nvram=8323072\nbuild=upd13s\n";
        assert(!desk_dd_parse(old,sizeof(old)-1,&back) && back.boot==0);
        static const char junk[]="schema=1\nstate=attempt\nmode=1024x768x32\npci=1002:4c4d\nvram=8323072\nbuild=upd13s\nboot=x\n";
        assert(desk_dd_parse(junk,sizeof(junk)-1,&back)==-1);
        /* Next start (42): the unended attempt of start 41 is failed (power cut, dark panel). */
        back.boot=41;
        assert(desk_dd_choose(&info,&back,1,"upd13s",42,&action,&next,&skipped,&resumed)==0x117 && skipped && !resumed);
        assert(action==DESK_DD_WRITE && next.state==DESK_DD_FAILED);
        /* The same start (41), desktop restarted by PID 1, native mode in force: resumed, nothing written, no mode. */
        info.width=1024; info.height=768; info.bpp=32; info.pitch=4096;
        info.modes[2].current=0; info.modes[3].current=1;
        assert(desk_dd_choose(&info,&back,1,"upd13s",41,&action,&next,&skipped,&resumed)==0 && !skipped && resumed);
        assert(action==DESK_DD_KEEP && next.state==DESK_DD_ATTEMPT && next.boot==41);
        /* The same start but the native mode is no longer in force (the kernel fell back): still failed. */
        info.width=1024; info.height=768; info.bpp=24; info.pitch=3072; info.modes[2].current=1; info.modes[3].current=0;
        assert(desk_dd_choose(&info,&back,1,"upd13s",41,&action,&next,&skipped,&resumed)==0x117 && skipped && !resumed);
        assert(action==DESK_DD_WRITE && next.state==DESK_DD_FAILED);
        /* Unknown start numbers never resume (boot 0 on either side). */
        info.width=1024; info.height=768; info.bpp=32; info.pitch=4096; info.modes[2].current=0; info.modes[3].current=1;
        assert(desk_dd_choose(&info,&back,1,"upd13s",0,&action,&next,&skipped,&resumed)==0x117 && skipped && !resumed);
        back.boot=0;
        assert(desk_dd_choose(&info,&back,1,"upd13s",41,&action,&next,&skipped,&resumed)==0x117 && skipped && !resumed);
        /* A "failed" record is never resumed, whatever the start. */
        back.boot=41; back.state=DESK_DD_FAILED;
        assert(desk_dd_choose(&info,&back,1,"upd13s",41,&action,&next,&skipped,&resumed)==0x117 && skipped && !resumed && action==DESK_DD_KEEP);
        /* Round 2 (review F2): a firmware mode of the native geometry in force is no resumed attempt. The kernel's
         * fallback of a failed 16 bpp native default is the firmware 16 bpp mode of the same size, which may carry
         * the preferred mark and the same pitch. */
        back.boot=41; back.state=DESK_DD_ATTEMPT; back.bpp=16;
        info.width=1024; info.height=768; info.bpp=16; info.pitch=2048;
        info.modes[2]=(struct ciuki_display_mode){0x117,1024,768,16,2048,CIUKI_DISPLAY_MODE_LINEAR|CIUKI_DISPLAY_MODE_PREFERRED,1};
        info.modes[3]=(struct ciuki_display_mode){0x7c02,1024,768,16,2048,CIUKI_DISPLAY_MODE_LINEAR|CIUKI_DISPLAY_MODE_NATIVE,0};
        info.mode_count=4;
        {   /* firmware entry marked preferred and current, geometry equal to the record's: not resumed */
            assert(desk_dd_choose(&info,&back,1,"upd13s",41,&action,&next,&skipped,&resumed)==0 && skipped && !resumed);
            assert(action==DESK_DD_WRITE && next.state==DESK_DD_FAILED);
            /* the same entry, not current but with the geometry in force (the old geometry clause): not resumed */
            info.modes[2].current=0;
            assert(!desk_dd_choose(&info,&back,1,"upd13s",41,&action,&next,&skipped,&resumed) && !resumed && skipped);
            assert(next.state==DESK_DD_FAILED);
            /* the native entry preferred and current: resumed */
            info.modes[2].linear=CIUKI_DISPLAY_MODE_LINEAR; info.modes[2].current=0;
            info.modes[3].linear|=CIUKI_DISPLAY_MODE_PREFERRED; info.modes[3].current=1;
            assert(desk_dd_choose(&info,&back,1,"upd13s",41,&action,&next,&skipped,&resumed)==0 && resumed && !skipped);
            /* the native entry preferred, geometry in force but not marked current: not resumed */
            info.modes[3].current=0;
            assert(desk_dd_choose(&info,&back,1,"upd13s",41,&action,&next,&skipped,&resumed)==0 && skipped && !resumed);
        }
        /* The start number comes from the recovery status only when it is valid. */
        struct ciuki_recovery_status status; memset(&status,0,sizeof(status)); status.boots=57;
        assert(desk_dd_boot_number(0,&status)==0 && desk_dd_boot_number(1,&status)==0);   /* flags without VALID */
        status.flags=CIUKI_RECOVERY_VALID;
        assert(desk_dd_boot_number(1,&status)==57 && desk_dd_boot_number(0,&status)==0);
        puts("PASS fx-followups8 display default boot identity: an attempt of this start with the native mode in force is "
             "resumed, an attempt of an earlier start (or an unknown one) is failed, the number is optional in the record; "
             "round 2: a firmware mode of the native geometry is never a resumed attempt, no press before a drawn frame confirms");
    }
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
