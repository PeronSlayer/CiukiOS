/* SPDX-License-Identifier: MIT -- native active-session adapter. */
#include "firstboot.h"
#include "firstboot_frame.h"
#include "desktop.h"
#include "../libdeskui/screen.h"
#include "sound_storage.h"
#include "catalog.h"
#include "../../sdk/sysroot-overlay/include/ciuki/audio.h"
#include <ciuki/display.h>
#include "../../sdk/sysroot-overlay/include/ciuki/net.h"
#include <ciuki/surface.h>
#include "../../sdk/sysroot-overlay/include/ciuki/entropy.h"
#include "../../sdk/sysroot-overlay/include/ciuki/dosvm.h"
#include "../../sdk/sysroot-overlay/include/ciuki/security.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef __linux__
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#endif
#include <unistd.h>
#include "../control/accel_retry.h"
#include "l10n.h"   /* fx-l10n */
#ifndef FB_ROOT
#define FB_ROOT ""
#endif
struct native_fb {
    struct desktop *desktop;
    struct sound_player player;
    uint8_t *wav;
    int audio;
    unsigned actions;
    int game_errors[DESK_GAME_COUNT];
};
static uint64_t milliseconds(void)
{struct timespec t={0};if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return (uint64_t)t.tv_sec*1000+(unsigned)t.tv_nsec/1000000;}
static int read_path(const char *path,char *text,size_t cap,size_t *length)
{
    int fd=open(path,O_RDONLY|O_CLOEXEC);if(fd<0)return -errno;
    size_t n=0;int r=0;
    while(n<cap){ssize_t k=read(fd,text+n,cap-n);if(k<0&&errno==EINTR)continue;if(k<0){r=-errno;break;}if(!k)break;n+=(size_t)k;}
    if(n==cap && !r)r=-EFBIG;
    if(close(fd)&&!r)r=-errno;*length=n;return r;
}
static int state_read(void *ctx,char *text,size_t cap,size_t *length)
{
    (void)ctx;
    return read_path(FB_ROOT "/SYSTEM/SETUP.STATE",text,cap,length);
}
static int append(void *ctx,const char *text,size_t length)
{
    (void)ctx;
    /* Never create a new install record or touch another drive. */
    int fd=open(FB_ROOT "/SYSTEM/SETUP.STATE",O_WRONLY|O_APPEND|O_CLOEXEC);if(fd<0)return -errno;
    struct stat st;int r=fstat(fd,&st)?-errno:0;
    if(!r && (st.st_size<0 || (uint64_t)st.st_size+length>=FB_STATE_BYTES))r=-EFBIG;
    while(!r && length){ssize_t k=write(fd,text,length);if(k<0&&errno==EINTR)continue;if(k<=0){r=k<0?-errno:-EIO;break;}text+=k;length-=(size_t)k;}
    if(!r && fsync(fd))r=-errno;
    if(close(fd)&&!r)r=-errno;return r;
}
static void record(void *ctx,const char *line)
{
    (void)ctx;char text[256];int n=snprintf(text,sizeof(text),"%s\n",line);
    if(n>0 && (size_t)n<sizeof(text)) { ssize_t ignored=write(2,text,(size_t)n);(void)ignored; }
}
static int sink(void *ctx,const int16_t *pcm,unsigned count)
{struct native_fb *n=ctx;ssize_t k=write(n->audio,pcm,count*2);return k<0?-errno:k%2?-EIO:(int)k/2;}
static int sound(struct native_fb *n,int start,char *text,size_t cap)
{
    if(start){
        struct sound_scheme scheme;
        (void)sound_load_at(&scheme,FB_ROOT SOUND_CFG,FB_ROOT SOUND_LEGACY_CFG,FB_ROOT "/System/Registry");
        if(!scheme.enabled || !scheme.volume){snprintf(text,cap,_("Startup sound is disabled in settings."));return 1;}
        char path[160];if(sound_path(&scheme,SOUND_STARTUP,path,sizeof(path)))return -EINVAL;
        char full[192];snprintf(full,sizeof(full),"%s%s",FB_ROOT,path);
        n->wav=malloc(SOUND_FILE_MAX+1);if(!n->wav)return -ENOMEM;
        size_t len=0;int r=read_path(full,(char *)n->wav,SOUND_FILE_MAX+1,&len);if(r)return r;
        struct sound_clip clip;if(sound_wav(n->wav,len,&clip))return -EINVAL;
        n->audio=open(FB_ROOT "/dev/audio",O_WRONLY|O_NONBLOCK|O_CLOEXEC);
        if(n->audio<0){snprintf(text,cap,_("No audio device is available."));return errno==ENODEV||errno==ENOENT?1:-errno;}
        struct ciuki_audio_format fmt={.version=1,.size=sizeof(fmt),.rate=SOUND_RATE,.format=CIUKI_AUDIO_S16LE,.channels=1};
        if(ciuki_devctl(n->audio,AUDIO_SET_FORMAT,&fmt,sizeof(fmt)))return -errno;
        sound_reset(&n->player);n->player.volume=(unsigned)scheme.volume;
        if(sound_play(&n->player,clip))return -EINVAL;
    }
    struct ciuki_audio_status status={.version=1,.size=sizeof(status)};
    if(ciuki_devctl(n->audio,AUDIO_GET_STATUS,&status,sizeof(status)))return -errno;
    if(status.last_error)return -EIO;
    if(sound_active(&n->player)){
        int r=sound_pump(&n->player,sink,n);if(r<0&&r!=-EAGAIN&&r!=-EINTR)return r;
        snprintf(text,cap,_("Playing the startup sound..."));return -EAGAIN;
    }
    if(status.queued_frames>1)return -EAGAIN;
    snprintf(text,cap,_("Audio device present; startup sound played."));return 0;
}
static int game_query(void *ctx,unsigned game,int remove,uint32_t *bytes)
{
    struct native_fb *n=ctx;if(remove)return -EPERM;
    struct ciuki_dosvm_command c={.version=CIUKI_DOSVM_VERSION,.size=sizeof(c)};c.launch.game=game;
    if(ciuki_dosvm(CIUKI_DOSVM_GAME_QUERY,&c)){
        int error=errno?errno:EIO;
        /* Retain each game's last logged errno across retry ticks, even
         * when another game is busy next. Preserve errno before logging. */
        int *last=game && game<=DESK_GAME_COUNT?&n->game_errors[game-1]:NULL;
        if(!last || *last!=error){
            char line[128];snprintf(line,sizeof(line),"[firstboot] games game_id=%u errno=%d",game,error);record(ctx,line);
            if(last)*last=error;
        }
        return -error;
    }
    *bytes=c.changed;return (int)c.state;
}
static int service(void *ctx,unsigned step,int start,char *text,size_t cap)
{
    struct native_fb *n=ctx;
    if(step==FB_ACCEL){
        /* The registry's status (DM8) for whichever driver is bound: a
         * retained attempt from an interrupted boot is software mode too.
         * No marker file or driver-specific register status is read here. */
        struct ciuki_display_engine_info e={.version=CIUKI_DISPLAY_ENGINE_VERSION,.size=sizeof(e)};
        int r=ciuki_display_engine_info(n->desktop->display,n->desktop->accel_generation,&e);
        if(r<0)return r;
        int retained=!strncmp(e.reason,"attempt_retained",sizeof(e.reason));
        unsigned native=e.kind==CIUKI_ENGINE_NATIVE&&e.ready?e.capabilities:0;
        return fb_accel_outcome(native,e.quarantined,retained,text,cap);
    }
    if(step==FB_SOUND)return sound(n,start,text,cap);
    if(step==FB_NETWORK){
        struct ciuki_net_state net={0};if(ciuki_net_status(&net))return -errno;
        if(!net.present){snprintf(text,cap,_("No network adapter; you can configure networking later."));return 1;}
        if(net.address_configured){snprintf(text,cap,_("Network address: %u.%u.%u.%u"),net.ipv4[0],net.ipv4[1],net.ipv4[2],net.ipv4[3]);return 0;}
        snprintf(text,cap,_("Waiting for the configured network service (at most 10 seconds)..."));return -EAGAIN;
    }
    if(step==FB_GAMES){
        int r=fb_register_games(FB_ROOT "/System/Registry",game_query,ctx,text,cap);
        if(r!=FB_GAMES_BUSY){char line[256];snprintf(line,sizeof(line),"[firstboot] games result_code=%d detail=%s",r,text);record(ctx,line);memset(n->game_errors,0,sizeof(n->game_errors));}
        return r;
    }
    if(step==FB_ENTROPY){
        unsigned char byte;int r=getentropy(&byte,1);byte=0;
        if(!r){snprintf(text,cap,_("Kernel entropy is ready. HTTPS also needs an RTC-set clock dated 2026 or later."));return 0;}
        snprintf(text,cap,_("Kernel entropy is not ready; HTTPS will become available when entropy and the clock are ready."));
        return errno==EAGAIN?-EAGAIN:-errno;
    }
    if(step==FB_CLOCK){
        time_t seconds=time(NULL);struct tm *tm=gmtime(&seconds);if(!tm)return -EIO;
        char clock[64],config[160]={0};size_t length=0;
        if(!strftime(clock,sizeof(clock),"%Y-%m-%d %H:%M:%S",tm))return -EIO;
        int r=read_path(FB_ROOT "/system/settings/clock.cfg",config,sizeof(config)-1,&length);
        config[length]=0;
        const char *convention=r?_("convention unavailable"):strstr(config,"rtc_local=1\n")?_("RTC local time"):_("RTC UTC");
        {   /* fx-l10n: "&" is an accelerator in a msgid; the applet name is an argument */
            const char *applet=_("Date and Time"); if (!strcmp(applet,"Date and Time")) applet="Date & Time"; /* l10n-ignore: English fallback of the msgid above */
            snprintf(text,cap,_("System time: %s (%s). Change opens %s after Finish."),clock,convention,applet);return 0; }
    }
    /* Keep the summary prepared by fb_tick. */
    return 0;
}
static void cancel_service(void *ctx,unsigned step)
{struct native_fb *n=ctx;if(step==FB_SOUND){if(n->audio>=0)close(n->audio);n->audio=-1;free(n->wav);n->wav=NULL;}}
static void action(void *ctx,unsigned a)
{
    struct native_fb *n=ctx;
    n->actions|=1u<<a;
    /* The button opens Display after Finish. Retry itself is an explicit
     * Control Panel action, with its restart explanation, not automatic. */
}
/* sec-user-02: the kernel's immutable session credential (call 101
 * QUERY_SELF), never an environment variable or a user name. */
static int administrator(void *ctx)
{
    (void)ctx;struct ciuki_credential c;
    if(ciuki_security_self(&c))return -errno;
    for(unsigned i=0;i<c.group_count && i<sizeof(c.groups)/sizeof(c.groups[0]);i++)if(c.groups[i]==544)return 1;
    return 0;
}
int desk_firstboot(struct desktop *d)
{
    struct native_fb native={.desktop=d,.audio=-1};
    struct fb_host h={&native,state_read,append,service,cancel_service,record,action,administrator};
    struct firstboot f;int r=fb_begin(&f,&h);
    if(r<=0){if(r<0)record(NULL,"[firstboot] state=unreadable result=failed");return 0;}
    if(d->width<640 || d->height<480){record(NULL,"[firstboot] display=too_small result=failed");return 0;}
    (void)desk_theme_poll(DESK_SETTINGS_PATH,milliseconds()*1000000ull);
    struct fb_frame frame={.view=&f,.dpi=du_screen_dpi(d,640,480),.canvas=malloc(640*480*4)};
    if(!frame.canvas){record(NULL,"[firstboot] canvas=unavailable result=failed");return 0;}
    int ox,oy;fb_frame_origin(d,&frame,&ox,&oy);
    d->system_paint=fb_frame_paint; d->system_context=&frame;
    d->cursor_shape=DESK_CURSOR_ARROW;
    du_screen_resync(d);
    int presented=0,failed=0,summary_recorded=0;
    while(!f.done){
        fb_tick(&f,milliseconds());
        struct ciuki_input_event events[16];int count=ciuki_input_read(d->input,events,16);
        if(count<0 && errno!=EAGAIN && errno!=EINTR){record(NULL,"[firstboot] input=closed result=failed");break;}
        for(int i=0;i<count;i++){
            struct ciuki_input_event *e=&events[i];
            if(e->type==CIUKI_INPUT_RESYNC){
                presented=0;du_screen_resync(d);(void)desk_pointer_sync(d);
                if(d->logon_session){
                    /* Preserve the activation notification for the normal
                     * session loop: LOGON may have queued a secure-menu
                     * action. Release the modal scene before it is fetched;
                     * unfinished setup stays pending for a later logon. */
                    d->logon_query=1;
                    goto finished;
                }
            }
            if(e->type==CIUKI_INPUT_MOTION){
                if(desk_pointer_sync(d))continue;
                int64_t x=(int64_t)d->mouse_x+e->value,y=(int64_t)d->mouse_y+e->value2;
                d->mouse_x=x<0?0:x>=d->width?(int)d->width-1:(int)x;
                d->mouse_y=y<0?0:y>=d->height?(int)d->height-1:(int)y;
                desk_cursor_motion(d);
            }
            if(!presented)continue;
            int w=(640*(int)frame.dpi+48)/96,h=(480*(int)frame.dpi+48)/96;
            int mx=((2*(d->mouse_x-ox)+1)*640)/(2*w),my=((2*(d->mouse_y-oy)+1)*480)/(2*h);
            int activate=0;
            if(e->type==CIUKI_INPUT_KEY && e->value==1){
                if(e->code==0x0f)f.focus=(f.focus+1)%3;
                if(e->code==0x44)fb_finish(&f);
                if(e->code==0x1c)activate=1;
            }
            if(e->type==CIUKI_INPUT_BUTTON && e->code==1 && e->value==1 && my>=396&&my<426){
                if(mx>=184&&mx<332){f.focus=0;activate=1;}
                if(mx>=344&&mx<478){f.focus=1;activate=1;}
                if(mx>=492&&mx<608){f.focus=2;activate=1;}
            }
            if(activate){if(f.focus==2)fb_finish(&f);else fb_action(&f,f.focus);}
        }
        d->now_ns=milliseconds()*1000000ull;
        fb_frame_update(&frame,d->portrait);
        du_screen_damage(d);
        int draw=desk_redraw(d);
        presented=draw>=0 && d->frame_valid && d->scanout_valid && !d->damage.count &&
            !d->present_damage.count && !d->cursor_dirty && !d->recovering_fence;
        if (presented && f.result[FB_SUMMARY] == FB_OK && !summary_recorded) {
            record(NULL,"[firstboot] summary=ready");
            summary_recorded=1;
        }
        if(draw<0 && !failed)record(NULL,"[firstboot] present=retry");
        failed=draw<0;
        struct timespec pause={.tv_sec=0,.tv_nsec=FB_TICK_MS*1000000};nanosleep(&pause,NULL);
    }
finished:
    if (f.done) record(NULL,"[firstboot] state=done");
    if(f.result[FB_GAMES]==FB_DEFERRED){
        d->v3_links_force|=DESK_LINKS_SCAN|DESK_LINKS_GAMES;
        d->v3_links_next=0;
    }
    cancel_service(&native,FB_SOUND);
    free(frame.canvas);
    d->system_paint=NULL; d->system_context=NULL;
    desk_render_release(d); du_screen_damage(d);
    return (int)native.actions;
}
