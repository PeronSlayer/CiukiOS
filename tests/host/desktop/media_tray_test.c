/* Removable tray production shell, no kernel/QEMU. SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct desktop d;
static unsigned rows, icon_calls, events[SOUND_EVENTS];
static char last_row[128];
static void sound(struct desktop *desk,unsigned e) { (void)desk;assert(e<SOUND_EVENTS);events[e]++; }
void __real_du_text(struct du_canvas *,int,int,const char *,uint32_t);
void __wrap_du_text(struct du_canvas *c,int x,int y,const char *s,uint32_t col)
{if(!strncmp(s,"Safely remove ",14))rows++;__real_du_text(c,x,y,s,col);}
void __real_du_text_fit(struct du_canvas *,int,int,int,const char *,uint32_t);
void __wrap_du_text_fit(struct du_canvas *c,int x,int y,int w,const char *s,uint32_t col)
{if(!strncmp(s,"Safely remove ",14)){rows++;snprintf(last_row,sizeof(last_row),"%s",s);}__real_du_text_fit(c,x,y,w,s,col);}
static const uint32_t *store(const char *name,unsigned size)
{if(!strcmp(name,"drive-removable-media")){assert(size==16 || size==22 || size==32 || size==48);if(size==16)icon_calls++;}return du_icon_argb(name,size);}
static void click(int x,int y)
{d.mouse_x=x;d.mouse_y=y;assert(desk_shell_button(&d,CIUKI_BUTTON_LEFT,1));desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);}
int main(void)
{
    fake_reset();desk_init(&d,&fake_ops,640,480);d.icon=store;d.sound_event=sound;desk_shell_enable(&d);
    icon_calls=0; /* Ignore init preparation; still require the runtime tray lookup. */
    d.pixels=calloc(d.width*d.height,4);assert(d.pixels);
    struct ciuki_media_state s={.version=CIUKI_MEDIA_VERSION,.size=sizeof(s),.removable_mask=(1u<<4)|(1u<<5)};
    s.generation[4]=99;s.generation[5]=100;
    desk_shell_media_update(&d,&s);assert(d.damage.count);
    assert(!events[SOUND_DEVICE_CONNECT] && !events[SOUND_DEVICE_DISCONNECT]);
    s.generation[4]++;desk_shell_media_update(&d,&s);assert(events[SOUND_DEVICE_CONNECT]==1 && events[SOUND_DEVICE_DISCONNECT]==1);
    struct desk_box mi=desk_shell_tray_icon_box(&d,SH_TRAY_MEDIA);
    int x=mi.x+8,y=mi.y+8;
    click(x,y);assert(d.sh.media_open && (d.sh.want_reload&32));
    desk_shell_topbar(&d,(struct desk_box){0,0,640,DESK_TOPBAR});
    desk_shell_overlay(&d,(struct desk_box){0,0,640,480});assert(rows==2 && icon_calls);
    /* f2-89 regression: the popup interior (between and beside the rows) is
     * opaque, not left as the untouched zeroed surface. */
    {
        int px=mi.x+mi.w-248, py=DESK_TOPBAR+SH_TRAY_GAP, ph=28+2*22;
        for (int dy=2;dy<ph-2;dy+=5) for (int dx=2;dx<248-2;dx+=7)
            assert(d.pixels[(size_t)(py+dy)*d.width+(size_t)(px+dx)]!=0);
    }
    /* The first action is below the top-anchored popup header. */
    click(mi.x+mi.w-248+10,DESK_TOPBAR+SH_TRAY_GAP+28+8);assert(!d.sh.media_open && d.sh.want_remove==4 && d.sh.remove_generation==100);
    click(x,y);assert(d.sh.media_open);assert(desk_shell_key(&d,DU_KEY_ESC,1)&&!d.sh.media_open);
    click(x,y);s.removable_mask=0;desk_shell_media_update(&d,&s);assert(!d.sh.media_open && events[SOUND_DEVICE_DISCONNECT]==2);
    d.now_ns=1;desk_shell_tick(&d);assert(d.sh.want_reload&32);
    s.removable_mask=0x03fffff0;desk_shell_media_update(&d,&s);click(x,y);
    assert(desk_shell_key(&d,DU_KEY_DOWN,1)&&d.sh.media_scroll==1);
    assert(desk_shell_key(&d,DU_KEY_UP,1)&&!d.sh.media_scroll);
    s.removable_mask=1u<<3;s.generation[3]=88;s.type[3]=CIUKI_MEDIA_OPTICAL;
    desk_shell_media_update(&d,&s);assert(d.sh.media_open);
    /* The eject action uses the same top-anchored popup header. */
    click(mi.x+mi.w-248+10,DESK_TOPBAR+SH_TRAY_GAP+28+8);assert(!d.sh.media_open && d.sh.want_remove==3 && d.sh.remove_generation==88);
    /* fx-usbstick round 3: a USB card reader without a card (type USB
     * without the medium bit, the reader's generation) keeps the tray icon
     * and is listed as the device, as Windows lists "USB Mass Storage
     * Device"; its entry asks MEDIA_SAFE_REMOVE of the reader's generation. */
    struct ciuki_media_state e={.version=CIUKI_MEDIA_VERSION,.size=sizeof(e)};
    e.type[5]=CIUKI_MEDIA_USB;e.generation[5]=200;
    e.type[6]=CIUKI_MEDIA_SAFE_REMOVED;e.generation[6]=201; /* not listed */
    unsigned connects=events[SOUND_DEVICE_CONNECT],disconnects=events[SOUND_DEVICE_DISCONNECT];
    desk_shell_media_update(&d,&e);
    assert(desk_media_tray_mask(&e)==1u<<5 && desk_media_empty_reader(&e,5) && !desk_media_empty_reader(&e,6));
    /* The disc left; fx-usbstick round 5: the reader arrived, a new device
     * even without a card (Windows' device-connect sound). */
    assert(events[SOUND_DEVICE_DISCONNECT]==disconnects+1 && events[SOUND_DEVICE_CONNECT]==connects+1);
    mi=desk_shell_tray_icon_box(&d,SH_TRAY_MEDIA);assert(mi.w);
    d.sh.want_remove=-1;click(mi.x+8,mi.y+8);assert(d.sh.media_open);
    rows=0;desk_shell_overlay(&d,(struct desk_box){0,0,640,480});
    assert(rows==1 && !strcmp(last_row,"Safely remove USB Mass Storage Device - F:"));
    click(mi.x+mi.w-248+10,DESK_TOPBAR+SH_TRAY_GAP+28+8);assert(!d.sh.media_open && d.sh.want_remove==5 && d.sh.remove_generation==200);
    /* A card inserted: the medium (its label) replaces the device entry.
     * fx-usbstick round 5: the reader is no new device, so no device-connect
     * sound (Windows plays none); the "Media connected" note still follows. */
    uint32_t noted=d.sh.notify.next_id;
    e.removable_mask=1u<<5;e.generation[5]=202;desk_shell_media_update(&d,&e);
    assert(events[SOUND_DEVICE_CONNECT]==connects+1 && events[SOUND_DEVICE_DISCONNECT]==disconnects+1 && d.sh.notify.next_id!=noted &&
           strstr(d.sh.notify.history[0].note.s.body,"F: Media connected"));
    click(mi.x+8,mi.y+8);rows=0;desk_shell_overlay(&d,(struct desk_box){0,0,640,480});
    assert(rows==1 && !strcmp(last_row,"Safely remove F:"));assert(desk_shell_key(&d,DU_KEY_ESC,1));
    /* The card out again, then the reader safely removed: no tray entry.
     * fx-usbstick round 4: the card leaving the reader is no device removal:
     * no disconnect sound, no "Removed without safe removal" notification. */
    uint32_t posted=d.sh.notify.next_id;disconnects=events[SOUND_DEVICE_DISCONNECT];
    e.removable_mask=0;e.generation[5]=203;desk_shell_media_update(&d,&e);assert(desk_shell_tray_icon_box(&d,SH_TRAY_MEDIA).w);
    assert(events[SOUND_DEVICE_DISCONNECT]==disconnects && d.sh.notify.next_id==posted);
    /* A stick pulled without Safely Remove (its letter gone) still warns.
     * fx-usbstick round 5: a newly attached stick still plays the sound. */
    connects=events[SOUND_DEVICE_CONNECT];
    e.removable_mask|=1u<<7;e.type[7]=CIUKI_MEDIA_USB;e.generation[7]=300;desk_shell_media_update(&d,&e);
    assert(events[SOUND_DEVICE_CONNECT]==connects+1);
    posted=d.sh.notify.next_id;
    e.removable_mask&=~(1u<<7);e.type[7]=0;e.generation[7]=0;desk_shell_media_update(&d,&e);
    assert(events[SOUND_DEVICE_DISCONNECT]==disconnects+1 && d.sh.notify.next_id!=posted && strstr(d.sh.notify.history[0].note.s.body,"Removed without safe removal"));
    /* fx-usbstick round 5: an empty reader attached and pulled is a device
     * that comes and goes: both sounds, no medium note or warning. A reader
     * attached with its card in is a new device too. */
    connects=events[SOUND_DEVICE_CONNECT];disconnects=events[SOUND_DEVICE_DISCONNECT];posted=d.sh.notify.next_id;
    e.type[8]=CIUKI_MEDIA_USB;e.generation[8]=400;desk_shell_media_update(&d,&e);
    assert(events[SOUND_DEVICE_CONNECT]==connects+1 && d.sh.notify.next_id==posted);
    e.type[8]=0;e.generation[8]=0;desk_shell_media_update(&d,&e);
    assert(events[SOUND_DEVICE_DISCONNECT]==disconnects+1 && d.sh.notify.next_id==posted);
    e.removable_mask|=1u<<8;e.type[8]=CIUKI_MEDIA_USB;e.generation[8]=401;desk_shell_media_update(&d,&e);
    assert(events[SOUND_DEVICE_CONNECT]==connects+2);
    e.removable_mask&=~(1u<<8);e.type[8]=CIUKI_MEDIA_SAFE_REMOVED;desk_shell_media_update(&d,&e);
    e.type[8]=0;e.generation[8]=0;desk_shell_media_update(&d,&e);
    e.type[5]=CIUKI_MEDIA_SAFE_REMOVED;desk_shell_media_update(&d,&e);
    assert(!desk_media_tray_mask(&e) && !desk_shell_tray_icon_box(&d,SH_TRAY_MEDIA).w && !d.sh.media_open);
    free(d.pixels);d.pixels=NULL;desk_render_release(&d);assert(!fake_live());
    puts("PASS removable tray: runtime Tango lookup, letters/generations, removal request, disappearance, Escape, long-list scroll, polling and damage; empty card reader listed as USB Mass Storage Device with its generation (fx-usbstick round 3); a card out of a reader is silent, a pulled stick warns (round 4); a card into a connected reader plays no device sound, a new device (stick, reader with or without a card) does (round 5)");return 0;
}
