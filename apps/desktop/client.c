#include "welcome_policy.h"   /* fx-bc-ux1 */
#include "schedsvc.h"
#pragma weak desk_schedsvc_run
#pragma weak desk_schedsvc_completed
#pragma weak desk_schedsvc_exited
#include "printconn.h"   /* fx-pointprint c20 */
#pragma weak desk_printconn_completed
#pragma weak desk_printconn_exited
/* fx-sshfix L6: console_bridge_desktop.c; host builds of client.c without it see NULL. */
struct desktop;
void desk_console_bridge_completed(struct desktop *, uint32_t token, int result);
#pragma weak desk_console_bridge_completed
/* SPDX-License-Identifier: MIT */
#include "desktop.h"
#include <ciuki/present_abi.h>   /* fx-glwindow */
#include "areatest_desk.h"   /* fx-area-selftest */
#include "caption.h"
#include "../libdeskui/deskui.h"
#include "gate.h"
#include "help_request.h"
#include "network_launch.h"
#include "browser_launch.h"
#include "diag_record.h"
#include "profile.h"
#include "../dosbox/autorun.h"   /* fx-dosmode: the DOS Box command rules */
#include "../libdeskui/power_refusal.h"   /* fx-hlautorun */
#include "test_program.h"
#include "console_program.h"   /* fx-areafix-life2: Close on exit */
#include "appearance_spi.h"   /* fx-xprocwin round 5 */
#include "../mail/attachment_open.h"   /* fx-mail: attachment open admission */
#include <errno.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include "thread_input.h"
#include "animation_trace.inc"
static void thread_input_publish(struct desktop *d,const uint8_t *changed,uint32_t skip)
{
    if(!d->thread_inputs)return;
    for(unsigned i=0;i<CIUKI_THREAD_MAX;i++) {
        struct ciuki_user_input q=d->thread_inputs->queue[i].state;
        unsigned peer=d->thread_inputs->queue[i].anchor;
        if(!q.tid || q.tid==skip || (changed && !changed[i]) || !peer || peer>DESK_CLIENTS)continue;
        if(d->clients[peer-1].channel<0 || !d->clients[peer-1].hello)continue;
        q.action=CIUKI_USER_INPUT_GET;q.mask=desk_ti_private(d->thread_inputs,i) ? CIUKI_USER_INPUT_PRIVATE : 0;q.peer_tid=0;
        struct ciuki_message event;
        desk_v3_message(&event,DESK_V3_THREAD_INPUT,sizeof(q),0,0,0);
        memcpy(event.data+16,&q,sizeof(q));desk_queue(d,(int)peer-1,&event);
    }
}
#include "l10n.h"   /* fx-l10n */
extern int unlink(const char *);
extern void desk_accel_prepare_timing(struct desktop *) __attribute__((weak));
extern void desk_clip_receive(struct desktop *, int, const struct ciuki_message *, const struct desk_packet *) __attribute__((weak));
extern void desk_clip_drop(struct desktop *, int) __attribute__((weak));
extern int desk_recovery_win(struct desktop *) __attribute__((weak)); /* G14 */
/* fx-anim3d (anim3d.c): large closes and minimises through the 3D engine. */
extern int desk_anim3d_prepare(struct desktop *, struct desk_box, struct desk_box, int, int) __attribute__((weak));
extern void desk_anim3d_start(struct desktop *) __attribute__((weak));
extern uint64_t desk_anim3d_budget_px(const struct desktop *) __attribute__((weak));
extern int desk_anim3d_tick(struct desktop *) __attribute__((weak));
extern void desk_anim3d_end(struct desktop *) __attribute__((weak));
extern void desk_anim3d_motion_done(struct desktop *) __attribute__((weak));   /* fx-uiperf round 3 */
extern uint64_t desk_anim3d_fence(struct desktop *) __attribute__((weak));
extern int desk_anim3d_opening(const struct desktop *) __attribute__((weak));   /* round 2 */
extern int desk_anim3d_final(struct desktop *) __attribute__((weak));
/* Only the authenticated WordPad launch may transfer an object stage.
 * Match this desktop's inherited temporary directory and mkstemp's complete
 * generated basename; a caller cannot request deletion of an arbitrary path. */
/* "--attach=<file>" for CiukiOS Mail: an absolute path of at most DESK_ARG_MAX - 9 bytes, no control characters or quotes,
 * no empty, "." or ".." component and no trailing slash (the same rule as acc_send_argument in accessories/send.c).
 * fx-f9update round 2: no backslash or colon (never a Windows spelling the C runtime would respell). */
static int desk_mail_attach_argument(const char *argument)
{
    if (strncmp(argument, "--attach=/", 10)) return 0;
    const char *p = argument + 9; size_t n = strlen(p);
    if (n < 2 || n > 150) return 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)p[i] < 32 || p[i] == 127 || p[i] == '"' || p[i] == '\\' || p[i] == ':') return 0;
    for (const char *c = p + 1;;) {
        const char *e = strchr(c, '/'); size_t len = e ? (size_t)(e - c) : strlen(c);
        if (!len || (len == 1 && c[0] == '.') || (len == 2 && c[0] == '.' && c[1] == '.')) return 0;
        if (!e) return 1;
        c = e + 1;
    }
}
static int embedded_media_argument(const char *argument)
{
    static const char option[]="--embedded=",stem[]="/ciuki-media-";
    const char *dir=profile_temp();
    if(!argument || strncmp(argument,option,sizeof(option)-1) || dir[0]!='/' ||
       strstr(dir,"/../") || strstr(dir,"/./"))return 0;
    size_t n=strlen(dir);const char *path=argument+sizeof(option)-1;
    if(n>DESK_ARG_MAX || strlen(path)!=n+sizeof(stem)-1+6 ||
       strncmp(path,dir,n) || strncmp(path+n,stem,sizeof(stem)-1))return 0;
    const char *suffix=path+n+sizeof(stem)-1;
    for(unsigned i=0;i<6;i++){
        unsigned c=(unsigned char)suffix[i];
        if(!((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9')))return 0;
    }
    return !suffix[6];
}
static void embedded_media_failed(const char *argument)
{
    if(embedded_media_argument(argument))(void)unlink(argument+sizeof("--embedded=")-1);
}
static void power_target(struct desktop *, uint32_t, const char *, int owned, int w32);
static void v3_configure(struct desktop *, int);
static int window_by_id(const struct desktop *, uint32_t);
static void session_answer(struct desktop *, int, uint32_t, uint32_t);
static void session_send_end(struct desktop *, int, int);
static void v3_lease_event(struct desktop *, int, unsigned);
static void v3_pointer_unclip(struct desktop *);
static int lease_request(struct desktop *, int, const struct desk_packet *);
static void v2_lease_refused(struct desktop *, int, const struct desk_packet *, int);
static void session_pong(struct desktop *, int, uint32_t);
static void session_ping_sent(struct desktop *, int);
static void queued_attachments_close(struct desktop *d,const struct ciuki_message *m)
{
    if (m->data[0]==DESK_V3_VERSION && m->data[1]==DESK_DROP_FILES)
        for (unsigned k=0;k<m->fd_count && k<4;k++) if (m->fds[k]>=0) d->ops.close(m->fds[k]);
}
/* Called only after the existing native peer / v3 tuple authentication. */
static void text_caret(struct desktop *d,int i,const struct desk_packet *p)
{
    struct desk_client *c=&d->clients[i]; struct desk_box clipped={0};
    if (d->focus!=i || !c->window || c->minimized || c->closing || c->unresponsive) return;
    if (p->width) (void)desk_intersect((struct desk_box){p->x,p->y,(int)p->width,(int)p->height},
        (struct desk_box){0,0,(int)c->info.width,(int)c->info.height},&clipped);
    if (!memcmp(&c->text_caret,&clipped,sizeof(clipped))) return;
    desk_track_sources(d);
    c->text_caret=clipped;c->text_caret_stamp=++d->acc.tracking_serial;
}
static uint64_t client_clock(struct desktop *);
static void shell_state_send(struct desktop *, int, int, int);   /* fx-sshchk round 5, round 6 native_only */
static int netsurf_wallpaper_request(const struct desk_client *c, const struct desk_packet *p)
{
    static const char prefix[] = "--set-wallpaper=";
    const char *path;
    size_t n;
    if (!c || !p || (p->opcode != DESK_LAUNCH && p->opcode != DESK_V3_LAUNCH) ||
        (strcmp(c->application,"netsurf") && strcmp(c->application,"paint") && strcmp(c->application,"viewer")) ||
        strcmp(p->title,"control") || strncmp(p->argument,prefix,sizeof(prefix)-1)) return 0;
    path=p->argument+sizeof(prefix)-1;
    size_t length=strlen(path);
    if (path[0]!='/' || strstr(path,"/../") || strstr(path,"/./") || !path[1] ||
        (length>=3 && !strcmp(path+length-3,"/..")) || (length>=2 && !strcmp(path+length-2,"/.")) || length>DESK_ARG_MAX-(sizeof(prefix)-1)) return 0;
    for (const unsigned char *q=(const unsigned char *)path;*q;q++) if (*q<32 || *q==127) return 0;
    n=length;
    return (n>=4 && !strcasecmp(path+n-4,".png")) ||
           (n>=4 && !strcasecmp(path+n-4,".bmp")) ||
           (n>=4 && !strcasecmp(path+n-4,".jpg")) ||
           (n>=5 && !strcasecmp(path+n-5,".jpeg")) ||
           (n>=4 && !strcasecmp(path+n-4,".jpe")) ||
           (n>=4 && !strcasecmp(path+n-4,".gif"));
}
int desk_ignore_sigpipe(void)
{ return signal(SIGPIPE,SIG_IGN)==SIG_ERR ? -1 : 0; }
void desk_init(struct desktop *d, const struct desk_ops *ops, uint32_t w, uint32_t h)
{
    memset(d, 0, sizeof(*d));
    desk_hold_drop(d);   /* fx-deskopen: no hold watches this desktop */
    d->animation.client = -1;
    d->cursor_loaded = DESK_CURSOR_COUNT;
    d->ops = *ops; d->width = w; d->height = h;
    d->display = d->input = d->output = d->focus = d->drag = d->about = d->authority_fd = d->mixer_fd = -1;
    d->media_fd = d->network_fd = d->mixer_observer_fd = -1;
    d->action = -1;
    d->mouse_x = (int32_t)w / 2; d->mouse_y = (int32_t)h / 2;
    d->clock_second = UINT64_MAX;
    d->title_click_window = d->icon_click_window = -1;
    d->fg.timeout_ms = DESK_FG_LOCK_TIMEOUT_MS; d->fg.flash_count = DESK_NOTICE_FLASH_COUNT;   /* fx-xprocwin round 2 */
    d->cursor_loaded=DESK_CURSOR_COUNT;
    for (unsigned i = 0; i < DESK_CLIENTS; i++)
        d->clients[i].channel = d->clients[i].surface = -1;
    desk_damage_add(&d->damage, (struct desk_box){0, 0, (int32_t)w, (int32_t)h}, w, h);
}
static void contrast_state(struct desktop *d,int i)
{
    int scheme=hc_index(d->sh.cfg.access.scheme);
    struct ciuki_message m;
    desk_v3_message(&m,DESK_V3_CONTRAST,8,0,0,0);
    desk_put32(m.data+16,d->sh.cfg.access.contrast&0x7f);
    desk_put32(m.data+20,scheme>=0 ? (unsigned)scheme : 0);
    desk_queue(d,i,&m);
}
/* fx-sshchk round 8: the session's SetSysColors overlay to one v3 connection
 * (DESK_SYSCOLORS, protocol.h): set mask, clear mask 0, the 29 COLORREFs. */
static void syscolors_state(struct desktop *d,int i)
{
    struct ciuki_message m;
    desk_v3_message(&m,DESK_SYSCOLORS,DESK_SYSCOLORS_BYTES,0,0,0);
    desk_put32(m.data+16,d->syscolor_mask); desk_put32(m.data+20,0);
    for(unsigned k=0;k<DESK_SYSCOLORS_COUNT;k++)
        desk_put32(m.data+24+4*k,(d->syscolor_mask&(1u<<k)) ? d->syscolor[k] : 0);
    desk_queue(d,i,&m);
}
/* ---- fx-t23logs X1: WinEvents only while somebody listens ----------------
 * Windows calls WinEvent hooks only when one is installed: NotifyWinEvent
 * returns at once otherwise (Microsoft Learn, NotifyWinEvent and
 * IsWinEventHookInstalled; Wine 10.0 dlls/win32u/hook.c NtUserNotifyWinEvent
 * tests is_hooked(WH_WINEVENT), the hook count the server keeps in each
 * queue's shared memory, before any server request). Here the subscribers
 * are the connections with access_events; every minor-1 v3 connection hears
 * whether there is one (DESK_ACCESS_LISTENERS, protocol.h) and USER skips its
 * DESK_ACCESS_PUBLISH while there is none. On the trial machine (upd12n,
 * boot 58) no program subscribed and Half-Life still sent 83 publications
 * every 2 s while it created its Configure page. */
static int access_anchor(const struct desk_client *c)
{
    return c->hello && c->version==DESK_V3_VERSION && c->channel>=0 && !c->v3_peer;
}
static void access_state(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i];
    struct ciuki_message m;
    desk_v3_message(&m,DESK_ACCESS_LISTENERS,4,0,0,0);
    desk_put32(m.data+16,d->access_listening);
    c->access_owed=0;
    if (!access_anchor(c) || c->minor<DESK_V3_SESSION_MINOR) return;
    desk_queue(d,i,&m);
    /* desk_queue keeps a control message at the tail of the transmit ring or
     * of its overflow, or discards it behind an overflow of control messages
     * only (v3_hold). A discarded state is owed: desk_flush sends the current
     * one once the transport has drained, so no connection keeps a stale 0. */
    const struct ciuki_message *tail=c->v3_over_count ? &c->v3_over[(c->v3_over_head+c->v3_over_count-1)%DESK_V3_OVER_MAX] :
        c->tx_count ? &c->tx[(c->tx_head+c->tx_count-1)%DESK_TX_MAX] : NULL;
    if (!tail || tail->data[1]!=DESK_ACCESS_LISTENERS || desk_get32(tail->data+16)!=d->access_listening) c->access_owed=1;
}
void desk_access_listeners(struct desktop *d)
{
    unsigned listening=0, subscriber=0;
    for (int i=0;i<DESK_CLIENTS;i++)
        if (access_anchor(&d->clients[i]) && d->clients[i].access_events) { listening=1; subscriber=d->clients[i].pid; break; }
    if (listening==d->access_listening) return;
    d->access_listening=listening;
    unsigned told=0;
    for (int i=0;i<DESK_CLIENTS;i++)
        if (access_anchor(&d->clients[i]) && d->clients[i].minor>=DESK_V3_SESSION_MINOR) { access_state(d,i); told++; }
    fprintf(stderr,"[desktop] access listeners=%u pid=%u connections=%u\n",listening,subscriber,told);
}
void desk_theme_changed(struct desktop *d)
{
    desk_render_release(d); d->sh.background_valid=0;
    d->scheme_registry_dirty=1;   /* fx-syscolor */
    desk_frames_follow(d);        /* fx-xprocwin round 5 */
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},d->width,d->height);
    /* Only connection anchors: one snapshot per v3 program, including idle
     * clients. The state is carried directly; saving desktop.cfg is deferred. */
    if(d->shell) for(int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d->clients[i];
        if(c->hello && c->version==DESK_V3_VERSION && c->channel>=0 && !c->v3_peer) {
            contrast_state(d,i);
            if(d->syscolor_mask || d->syscolor_announce) syscolors_state(d,i);   /* fx-sshchk round 8 */
        }
    }
    d->syscolor_announce=0;
}
int desk_free_slots(const struct desktop *d)
{
    int n=0;
    for (unsigned i=0; i<DESK_CLIENTS; i++) n+=d->clients[i].channel<0 && !d->clients[i].internal;
    return n;
}
/* T23 trial c42f556e: four Quake III installers (a connection and two or
 * three windows each) with Files, two Notepads and NetSurf need more than
 * the 16 slots, and the desktop's "This program is not responding" and
 * Shut Down dialogs then failed without a trace. Programs leave the last
 * DESK_SYSTEM_SLOTS to the desktop (desk_slot_available: the tiers of
 * desktop.h); each refusal is recorded (the first eight, then every 64th). */
int desk_slot_occupancy(const struct desktop *d, int tier)
{
    int n=0;
    for (unsigned i=0; i<DESK_CLIENTS; i++)
        n+=(d->clients[i].channel>=0 || d->clients[i].internal) && d->clients[i].slot_tier==tier;
    return n;
}
/* Review 2, finding 6: every tier has its own quota, so Task Manager, a
 * closing program's prompt and the two system dialogs coexist whatever the
 * order they arrive in; the program tier never spills into the others. */
int desk_slot_available(const struct desktop *d, int tier)
{
    static const int quota[DESK_SLOT_TIERS]={DESK_CLIENTS-DESK_SYSTEM_SLOTS,DESK_SLOT_QUOTA_TASKMAN,DESK_SLOT_QUOTA_PROMPT,DESK_SLOT_QUOTA_SYSTEM};
    if (tier<0 || tier>=DESK_SLOT_TIERS || desk_free_slots(d)<=0) return 0;
    return desk_slot_occupancy(d,tier)<quota[tier];
}
static void slot_refused(struct desktop *d, const char *kind, uint32_t pid)
{
    unsigned n=++d->slots_refused;
    if (n<=8 || !(n%64))
        fprintf(stderr,"[desktop] client table full kind=%s pid=%u free=%d reserved=%d refused=%u\n",
                kind,pid,desk_free_slots(d),DESK_SYSTEM_SLOTS,n);
}
/* fx-bc-w32q round 4: a connection holds its channel; a DOS window also
 * keeps its surface (direct presentation). Window slots of a connection
 * share its channel and hold no descriptor of their own. */
int desk_client_descriptors(const struct desktop *d)
{
    int n=0;
    for (unsigned i=0; i<DESK_CLIENTS; i++) {
        const struct desk_client *c=&d->clients[i];
        n+=c->channel>=0 && !c->v3_peer && !c->channel_invalid;
        n+=c->surface>=0;
    }
    /* fx-filesresident: the resident Files' host connection and unused spare window channels */
    return n+(d->files_host_on ? 1 : 0)+__builtin_popcount(d->files_spare_free);
}
/* fx-filesresident: the desktop forgets the resident Files: its end of the host connection and of the unused spare
 * window channels close (the process sees the hang-up and ends with its last window). */
void desk_files_host_close(struct desktop *d)
{
    if (d->files_host_on) d->ops.close(d->files_host_fd);
    for (unsigned k=0;k<DESK_FILES_SPARES;k++) if (d->files_spare_free&(1u<<k)) d->ops.close(d->files_spare[k]);
    d->files_host_on=0; d->files_host_fd=-1; d->files_host_pid=0; d->files_spare_free=0;
}
int desk_add_client_tier(struct desktop *d, int fd, int tier)
{
    for (unsigned i = 0; i < DESK_CLIENTS; i++) if (d->clients[i].channel == fd) return -1;
    /* A connection may later keep a DOS window's surface: two descriptors.
     * The Task Manager the desktop launches keeps the last ones. */
    int limit=DESK_CLIENT_DESCRIPTORS-(tier==DESK_SLOT_TASKMAN ? 0 : DESK_TASKMAN_DESCRIPTORS);
    if (desk_client_descriptors(d)+2>limit) {
        slot_refused(d,tier==DESK_SLOT_TASKMAN ? "taskman-descriptors" : "descriptors",0);
        return -1;
    }
    /* Task Manager takes a program slot while one is free; its own slot
     * stays for the pressure point. */
    int taken=desk_slot_available(d,DESK_SLOT_PROGRAM) ? DESK_SLOT_PROGRAM : tier==DESK_SLOT_TASKMAN && desk_slot_available(d,DESK_SLOT_TASKMAN) ? DESK_SLOT_TASKMAN : -1;
    if (taken<0) { slot_refused(d,tier==DESK_SLOT_TASKMAN ? "taskman-connection" : "connection",0); return -1; }
    for (unsigned i = 0; i < DESK_CLIENTS; i++) if (d->clients[i].channel < 0 && !d->clients[i].internal) {
        d->clients[i].channel = fd; d->clients[i].slot_tier=taken;
        if (taken==DESK_SLOT_TASKMAN) fprintf(stderr,"[desktop] emergency connection admitted slot=%u tier=taskman free=%d\n",i,desk_free_slots(d));
        return (int)i;
    }
    return -1;
}
int desk_add_client(struct desktop *d, int fd) { return desk_add_client_tier(d,fd,DESK_SLOT_PROGRAM); }
static int fg_exclusive_delegated(const struct desktop *, uint32_t pid);
int desk_autoplay_present_blocked(const struct desktop *d, const struct desk_client *c)
{
    uint32_t exclusive=desk_fg_exclusive_pid(d);
    if (exclusive && exclusive!=c->pid && !fg_exclusive_delegated(d,c->pid) && !(c->v3_style&DESK_V3_SYSTEM_MODAL)) return 1;
    /* fx-welcomefocus: the logon Welcome window is shown behind a program or
     * dialog that already holds the foreground (Windows 98 foreground lock:
     * a process started at logon does not take the activation from the
     * window the user is working in; its taskbar button flashes instead). */
    if (c->launch_origin==DESK_LAUNCH_STARTUP)
        return (d->v3_lease_state && d->v3_lease_pid!=c->pid) ||
               (d->focus>=0 && d->clients[d->focus].window && d->clients[d->focus].pid!=c->pid);
    return c->launch_origin==DESK_LAUNCH_AUTOPLAY &&
        ((d->v3_lease_state && d->v3_lease_pid!=c->pid) ||
         (d->sh.lowres.memory.fullscreen &&
          (d->focus<0 || d->clients[d->focus].pid!=c->pid)));
}
/* A late AutoPlay window must not release foreground input or a lease. */
static int fg_task_slot(const struct desktop *, int);
void desk_background(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i];
    int foreground=d->menu_open ? d->menu_focus : d->focus;
    uint64_t order=foreground>=0 && d->clients[foreground].window ? d->clients[foreground].order : d->order+1;
    for (int k=0;k<DESK_CLIENTS;k++) if (k!=i && d->clients[k].window && d->clients[k].order>=order)
        d->clients[k].order++;
    if (d->sh.bar_order>=order) d->sh.bar_order++;
    d->order++; c->order=order;
    desk_notice_attention(d,fg_task_slot(d,i));
    desk_v3_restack(d);
    desk_damage_add(&d->damage,desk_taskbar(d),d->width,d->height);
}
/* fx-instfocus: acc-installers inno2/inno3 (QEMU, 2026-11-20). The AutoPlay
 * prompt shown behind the logon Welcome window inverted its caption every
 * 500 ms for as long as it stayed unactivated (c->flash, the FlashWindow
 * inversion); every repaint of that caption changed the screen, so the
 * acceptance wizard, which presses a key once the screen has been still for
 * a few seconds, never pressed Enter on the installer's MessageBox in 1200 s.
 * Windows refuses such a foreground switch by flashing the taskbar button
 * ForegroundFlashCount times and leaving it highlighted (FlashWindowEx with
 * FLASHW_TRAY, not FLASHW_CAPTION); the window's caption stays inactive. */
void desk_notice_attention(struct desktop *d, int i)
{
    if (i<0 || i>=DESK_CLIENTS) return;
    struct desk_client *c=&d->clients[i];
    /* Explicit tray flashing already owns its visual cadence. A refused
     * activation must not mask its off phases with a second highlight. */
    if (c->flash_flags&DESK_FLASH_TRAY) return;
    /* fx-xprocwin round 2: SPI_SETFOREGROUNDFLASHCOUNT (0: highlighted, no flashing). */
    unsigned count=d->fg.flash_count;
    c->tray_flash=1; c->notice_flashes=count ? 2*count-2 : 0;
    c->notice_flash_ns=d->now_ns+DESK_NOTICE_FLASH_NS;
    if (d->shell) desk_damage_add(&d->damage,desk_task_button(d,i),d->width,d->height);
}
void desk_notice_attention_tick(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i];
    if (!c->window || !c->notice_flash_ns || c->notice_flash_ns==UINT64_MAX || d->now_ns<c->notice_flash_ns) return;
    if (c->notice_flashes) { c->notice_flashes--; c->tray_flash^=1; }
    /* The last highlight stays until the user activates the window. */
    if (!c->notice_flashes) { c->tray_flash=1; c->notice_flash_ns=UINT64_MAX; }
    else c->notice_flash_ns=d->now_ns+DESK_NOTICE_FLASH_NS;
    desk_damage_add(&d->damage,desk_task_button(d,i),d->width,d->height);
}
static void flash_damage(struct desktop *d, int i)
{
    desk_damage_add(&d->damage,desk_outer(&d->clients[i]),d->width,d->height);
    if (d->shell) desk_damage_add(&d->damage,desk_task_button(d,i),d->width,d->height);
}
static void flash_clear(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i];
    int changed=c->flash_caption || c->flash_tray;
    c->flash_flags=0; c->flash_next_ns=c->flash_period_ns=c->flash_toggles=0;
    c->flash_caption=c->flash_tray=0;
    if (changed) flash_damage(d,i);
}
void desk_flash_stop(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i];
    flash_clear(d,i);
    int changed=c->flash || c->tray_flash;
    c->flash=c->tray_flash=0; c->notice_flash_ns=0; c->notice_flashes=0;
    if (changed) flash_damage(d,i);
}
static int flash_start(struct desktop *d, int i, const struct desk_packet *p)
{
    struct desk_client *c=&d->clients[i];
    int previous=(d->focus==i)!=!!(c->flash || c->flash_caption);
    desk_flash_stop(d,i);
    unsigned flags=p->flags;
    if (!(flags&DESK_FLASH_ALL) || (!(flags&DESK_FLASH_TIMER) && !p->count) ||
        ((flags&DESK_FLASH_TIMERNOFG)==DESK_FLASH_TIMERNOFG && d->focus==i)) return previous;
    uint32_t ms=p->values[0];
    if (!ms) ms=!d->shell ? 500u : d->sh.cfg.cursor_blink_ms>0 ? (uint32_t)d->sh.cfg.cursor_blink_ms : UINT32_MAX;
    c->flash_flags=flags; c->flash_period_ns=(uint64_t)ms*1000000ull;
    c->flash_next_ns=d->now_ns+c->flash_period_ns;
    c->flash_toggles=flags&DESK_FLASH_TIMER ? 0 : (uint64_t)p->count*2u-1u;
    c->flash_caption=!!(flags&DESK_FLASH_CAPTION); c->flash_tray=!!(flags&DESK_FLASH_TRAY);
    flash_damage(d,i);
    return previous;
}
static void flash_tick(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i];
    if (!c->window || !c->flash_next_ns || d->now_ns<c->flash_next_ns) return;
    /* Catch up arithmetically after a covered/idle turn; never loop over an
     * untrusted count or allocate one application timer per transition. */
    uint64_t steps=1+(d->now_ns-c->flash_next_ns)/c->flash_period_ns;
    if (!(c->flash_flags&DESK_FLASH_TIMER)) {
        if (steps>=c->flash_toggles) { flash_clear(d,i); return; }
        c->flash_toggles-=steps;
    }
    if (steps&1u) {
        if (c->flash_flags&DESK_FLASH_CAPTION) c->flash_caption^=1;
        if (c->flash_flags&DESK_FLASH_TRAY) c->flash_tray^=1;
        flash_damage(d,i);
    }
    c->flash_next_ns+=steps*c->flash_period_ns;
}
/* Review P2-6: a program being closed, asked to end the session or caught by
 * the power sequence may show one modal prompt ("Save changes?") from the
 * emergency reserve; an owned window is such a prompt. */
static int process_being_closed(const struct desktop *d, uint32_t pid)
{
    if (!pid) return 0;
    if (d->power.state) return 1;
    if (d->session.state==DESK_SESSION_QUERY && d->session.w32_pid==pid) return 1;
    for (int k=0; k<DESK_CLIENTS; k++) if (d->clients[k].window && d->clients[k].pid==pid && d->clients[k].closing) return 1;
    return 0;
}
/* ---- fx-xprocwin round 2: the Windows 98 foreground lock ----------------
 * Microsoft Learn, SetForegroundWindow (Remarks): a process can set the
 * foreground window only if all of: the foreground process has not disabled
 * it with LockSetForegroundWindow, and no menus are active; and at least one
 * of: the foreground lock time-out has expired, the caller is the foreground
 * process, it was started by the foreground process, there is no foreground
 * window, it received the last input event (the debugger case does not
 * apply here). Otherwise "Windows flashes the taskbar button of the window".
 * The desktop owns the foreground, so every activation a program asks for
 * (SetForegroundWindow, SetActiveWindow, ShowWindow, SetWindowPos, a new
 * window shown active) is decided here; the desktop's own actions (a click,
 * the taskbar, Alt+Tab, a closed window's successor) are the system's and
 * are not. Wine 10.0 has no lock (dlls/user32/win.c LockSetForegroundWindow
 * and AllowSetForegroundWindow are stubs returning TRUE). */
static uint32_t fg_foreground(const struct desktop *d, int *none)
{
    *none=0;
    int f=d->focus;
    if (f>=0 && f<DESK_CLIENTS && d->clients[f].window && !d->clients[f].internal) return d->clients[f].pid;
    /* The desktop's own window (a dialog, the shell's desktop and taskbar,
     * Explorer's on Windows) is the foreground; without a shell and without
     * an active window there is no foreground window at all. */
    if ((f<0 || f>=DESK_CLIENTS || !d->clients[f].window) && !d->shell) *none=1;
    return 0;
}
static int fg_process_connected(const struct desktop *d, uint32_t pid)
{
    for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].channel>=0 && d->clients[k].pid==pid) return 1;
    return 0;
}
/* AllowSetForegroundWindow (Remarks): the right is lost "the next time that
 * either the user generates input, unless the input is directed at that
 * process"; a launch grant ends the same way. */
static int fg_still_valid(const struct desktop *d, uint32_t pid, uint64_t ns)
{
    return !d->fg.input_ns || ns>=d->fg.input_ns || d->fg.input_pid==pid;
}
static int fg_exclusive_delegated(const struct desktop *d, uint32_t pid)
{
    const struct desk_fg *f=&d->fg;
    uint32_t owner=desk_fg_exclusive_pid(d);
    if (!owner) return 0;
    if (f->allow_from_pid && f->allow_from_pid==owner &&
        (f->allow_pid==pid || f->allow_pid==DESK_FG_ANY) &&
        (f->allow_pid==DESK_FG_ANY ? !f->input_ns || f->allow_ns>=f->input_ns : fg_still_valid(d,pid,f->allow_ns))) return 1;
    /* A launcher that owns the mode may start the game's process: this is
     * the owner's own handoff, Windows' "started by the foreground process",
     * rather than an unrelated program's old launch grant. */
    if (d->process_chain) {
        struct desk_fg_chain chain={.orphan_age_ns=UINT64_MAX};
        if (d->process_chain((struct desktop *)d,pid,0,&chain)>=0)
            for (unsigned k=0;k<chain.count && k<DESK_FG_ANCESTORS;k++) if (chain.up[k]==owner) return 1;
    }
    return 0;
}
static int fg_granted(struct desktop *d, uint32_t pid)
{
    for (unsigned k=0;k<DESK_FG_GRANTS;k++)
        if (d->fg.grants[k].pid==pid && fg_still_valid(d,pid,d->fg.grants[k].ns)) return 1;
    uint64_t ns=d->launch_pid_granted ? d->launch_pid_granted(d,pid) : 0;
    return ns && fg_still_valid(d,pid,ns);
}
/* SPI_GETFOREGROUNDLOCKTIMEOUT: "the amount of time following user input
 * ... during which the system will not allow applications to force
 * themselves into the foreground"; no input yet is an expired time-out. */
static int fg_timeout_expired(const struct desktop *d)
{
    uint64_t last=d->last_input_ns;
    return !last || d->now_ns<last || d->now_ns-last>=(uint64_t)d->fg.timeout_ms*1000000ull;
}
/* fx-xprocwin round 3: SetForegroundWindow's "No menus are active". The
 * shell's own menus (the Start menu, a window menu, a context menu), and a
 * program's Win32 menu loop (USER32 reports it, DESK_FG_MENU: its menu bar,
 * system menu or TrackPopupMenu). Windows tracks a menu only in the
 * foreground thread (a menu loop ends with WM_CANCELMODE when another window
 * is activated; TrackPopupMenu's remarks: the owner "must be the foreground
 * window"), so a program's menu counts while its process holds the focus,
 * and never against that process itself: its own activation is its menu
 * loop's business. ReactOS keeps the rule as a lock count beside
 * LockSetForegroundWindow (win32ss/user/ntuser/focus.c IsFGLocked:
 * guSFWLockCount, "Rule #8, No menus are active"). */
int desk_fg_menus_active(const struct desktop *d, uint32_t pid)
{
    if (d->menu_open || d->sh.levels) return 1;
    int none; uint32_t fg=fg_foreground(d,&none);
    if (!fg || fg==pid) return 0;
    for (int k=0;k<DESK_CLIENTS;k++)
        if (d->clients[k].channel>=0 && !d->clients[k].v3_peer && d->clients[k].fg_menu_hwnd && d->clients[k].pid==fg) return 1;
    return 0;
}
/* fx-hlupd12u: SetForegroundWindow (Remarks), "The calling process was
 * started by the foreground process". The shell starts programs for the user
 * (every launch that records a grant: desk_fg_launch_grants, not the Task
 * Scheduler's and not a background program's request), and the shell's own
 * window (the desktop, the taskbar, one of its dialogs; Explorer's on
 * Windows) is the foreground window whenever no program's window is. A PID
 * is used once in a boot, so a recorded grant names that program for good;
 * only its time (fg_still_valid: the next press aimed at another process)
 * ends the grant itself. */
static int fg_shell_started(struct desktop *d, uint32_t pid, uint64_t slot_ns)
{
    if (slot_ns) return 1;
    for (unsigned k=0;k<DESK_FG_GRANTS;k++) if (d->fg.grants[k].pid==pid) return 1;
    return d->launch_pid_granted && d->launch_pid_granted(d,pid)!=0;
}
uint32_t desk_fg_exclusive_pid(const struct desktop *d)
{
    if (d->v3_lease_state) return d->v3_lease_pid;
    int i=d->focus;
    if (d->sh.lowres.memory.fullscreen && i>=0 && i<DESK_CLIENTS && d->clients[i].window)
        return d->clients[i].pid;
    return 0;
}
/* SLOT_NS: the launch grant the client slot itself carries (launch_bind). */
static int fg_allowed(struct desktop *d, uint32_t pid, uint64_t slot_ns)
{
    struct desk_fg *f=&d->fg;
    if (!pid) return 1;   /* the desktop itself */
    /* Direct input may bypass this desktop. An expired input clock or an
     * old launch grant is not a user switch away from a fullscreen owner. */
    uint32_t exclusive=desk_fg_exclusive_pid(d);
    if (exclusive && exclusive!=pid && !fg_exclusive_delegated(d,pid)) return 0;
    if (f->lock_pid && f->lock_pid!=pid && fg_process_connected(d,f->lock_pid)) return 0;
    int launched=(slot_ns && fg_still_valid(d,pid,slot_ns)) || fg_granted(d,pid);
    /* "No menus are active": the shell's menus and, since round 3, a
     * program's own Win32 menu (desk_fg_menus_active). A program the user has
     * just started ends menu mode instead (fx-t31-ui: Windows cancels menu
     * mode when another window is activated, WM_CANCELMODE). */
    if (desk_fg_menus_active(d,pid) && !launched) return 0;
    if (launched) return 1;
    int none; uint32_t fg=fg_foreground(d,&none);
    if (none || fg==pid) return 1;
    /* fx-hlupd12u: started by the foreground process, which is the shell
     * itself here. A press on the shell (the desktop, the taskbar, its
     * prompt) after the launch ended the grant above, but the shell is still
     * the foreground process and it started this program: Windows 98 lets it
     * take the foreground (menus still refuse it, above). Trial upd12u boot
     * 84: Half-Life started from the AutoPlay prompt and showed its window
     * 7.5 s later; a press on the desktop in between gave "[desktop]
     * foreground refused pid=35 window=13 why=activate foreground=0 input=0",
     * its launcher never got its 640x480 full-screen mode and ran as a
     * window of the desktop, marked not responding during its movies. */
    if (!fg && fg_shell_started(d,pid,slot_ns)) return 1;
    if (f->input_ns && f->input_pid==pid) return 1;
    if (fg_timeout_expired(d)) return 1;
    if (f->allow_pid && (f->allow_pid==pid || f->allow_pid==DESK_FG_ANY) &&
        (f->allow_pid==DESK_FG_ANY ? !f->input_ns || f->allow_ns>=f->input_ns : fg_still_valid(d,pid,f->allow_ns))) return 1;
    /* The desktop asked it to close (End Task, the session's end, the power
     * sequence): its "Save changes?" prompt is the system's request. */
    if (process_being_closed(d,pid)) return 1;
    /* Started by the foreground process, by the process that received the
     * last input, or by a process that still holds a launch grant (a setup
     * program's own child): the kernel's parent chain. */
    if (d->process_chain) {
        struct desk_fg_chain chain={.orphan_age_ns=UINT64_MAX};
        if (d->process_chain(d,pid,f->input_pid,&chain)<0) return 0;
        for (unsigned k=0;k<chain.count && k<DESK_FG_ANCESTORS;k++) {
            if (!chain.up[k]) break;
            if ((fg && chain.up[k]==fg) || (f->input_ns && chain.up[k]==f->input_pid) || fg_granted(d,chain.up[k])) return 1;
            /* fx-hlupd12u: the child of a program the shell started (a
             * disc's autorun program starting the game), with the shell
             * itself in the foreground. */
            if (!fg && fg_shell_started(d,chain.up[k],0)) return 1;
        }
        /* Its creator has ended: it was started after the user's last press
         * by the program that press went to, which has ended too (Windows
         * decided this when the process was created). */
        if (f->input_ns && f->input_pid && !chain.input_alive && chain.orphan_age_ns!=UINT64_MAX &&
            d->now_ns>=f->input_ns && chain.orphan_age_ns<=d->now_ns-f->input_ns) return 1;
    }
    return 0;
}
int desk_fg_allowed(struct desktop *d, uint32_t pid) { return fg_allowed(d,pid,0); }
/* The window whose taskbar button stands for slot i (its root owner). */
static int fg_task_slot(const struct desktop *d, int i)
{
    for (unsigned n=0;n<DESK_CLIENTS && d->clients[i].owner_id;n++) {
        int o=window_by_id(d,d->clients[i].owner_id);
        if (o<0) break;
        i=o;
    }
    return i;
}
/* fx-xprocwin round 4 (lead decision 2): a refused SetActiveWindow (quiet)
 * leaves the taskbar button alone; only foreground requests flash it. */
static int fg_admit(struct desktop *d, int i, const char *why, int flash)
{
    struct desk_client *c=&d->clients[i];
    if (c->internal || fg_allowed(d,c->pid,c->fg_grant_ns)) { d->fg.admitted++; return 1; }
    d->fg.refused++;
    if (flash) desk_notice_attention(d,fg_task_slot(d,i));   /* each refusal flashes again (FlashWindowEx) */
    int none; uint32_t fg=fg_foreground(d,&none);
    fprintf(stderr,"[desktop] foreground refused pid=%u window=%u why=%s foreground=%u input=%u lock=%u\n",
            (unsigned)c->pid,(unsigned)c->window_id,why,(unsigned)fg,(unsigned)d->fg.input_pid,(unsigned)d->fg.lock_pid);
    return 0;
}
int desk_fg_admit(struct desktop *d, int i, const char *why) { return fg_admit(d,i,why,1); }
/* DESK_V3_ACTIVATE (focused) without the foreground lock's check: the window
 * already has the focus, or AutoPlay or Startup started it (their own rule,
 * desk_autoplay_present_blocked, applies instead). */
static int fg_activation_exempt(const struct desktop *d, int i)
{
    const struct desk_client *c=&d->clients[i];
    return d->focus==i || c->launch_origin==DESK_LAUNCH_AUTOPLAY || c->launch_origin==DESK_LAUNCH_STARTUP;
}
/* fx-hlreturn round 3 (DESK_FG_MAY, protocol.h): DESK_V3_ACTIVATE's answer
 * for slot I, as if it were shown, without its effects: fg_admit's decision
 * without its flash, counters and record, desk_autoplay_present_blocked
 * without desk_background. */
static int fg_may_activate(struct desktop *d, int i)
{
    const struct desk_client *c=&d->clients[i];
    if (d->end_task_ending && c->pid==d->end_task_ending) return -EACCES;
    if (desk_autoplay_present_blocked(d,c)) return -EACCES;
    if (fg_activation_exempt(d,i) || c->internal || fg_allowed(d,c->pid,c->fg_grant_ns)) return 0;
    return -EACCES;
}
void desk_fg_press(struct desktop *d, int i)
{
    d->fg.input_pid=i>=0 && i<DESK_CLIENTS && !d->clients[i].internal ? d->clients[i].pid : 0;
    d->fg.input_ns=d->now_ns ? d->now_ns : 1;
}
void desk_fg_grant(struct desktop *d, uint32_t pid)
{
    if (!pid) return;
    unsigned slot=d->fg.next_grant%DESK_FG_GRANTS;
    for (unsigned k=0;k<DESK_FG_GRANTS;k++) if (d->fg.grants[k].pid==pid) { slot=k; break; }
    if (d->fg.grants[slot].pid!=pid) d->fg.next_grant++;
    d->fg.grants[slot].pid=pid; d->fg.grants[slot].ns=d->now_ns ? d->now_ns : 1;
}
/* A launch the shell makes (the Start menu, Run, Games, a shortcut or
 * document, AutoPlay, the Startup group, the console bridge's START) starts
 * a process of the foreground, as Explorer's ShellExecute does on Windows; a
 * program's request does when that program may set the foreground itself
 * (a self-test or Task Manager request is the user's). AutoPlay and Startup
 * windows keep their own presentation rule (desk_autoplay_present_blocked).
 * The Task Scheduler starts programs in the background, as Windows 98's
 * (a background process) does. */
int desk_fg_launch_grants(const struct desktop *d)
{
    switch (d->launch_request.origin) {
    case DESK_LAUNCH_CLIENT: return d->launch_request.fg_grant;
    case DESK_LAUNCH_SCHEDULE: return 0;
    default: return 1;
    }
}
int desk_fg_request_grants(struct desktop *d)
{
    const struct desk_launch_request *r=&d->launch_request;
    /* fx-xprocwin round 3: decided for the program that asked, before a
     * queued launch lost its identity (a shell-open, a Win32 or DOS launch
     * through the launch worker). */
    if (r->fg_denied) return 0;
    if (r->origin!=DESK_LAUNCH_CLIENT) return desk_fg_launch_grants(d);
    /* A request the desktop makes for a program it does not name (a Win32
     * program's File > Send starting the mail program) is the user's. */
    if (!r->pid || r->client<0 || r->client>=DESK_CLIENTS) return 1;
    const struct desk_client *c=&d->clients[r->client];
    if (c->channel<0 || c->channel!=r->channel || c->pid!=r->pid) return 0;
    return desk_fg_client_may(d,r->client);
}
/* fx-xprocwin round 3: the program of slot i may hand the foreground to a
 * process started for it (a self-test or Task Manager request is the
 * user's). */
int desk_fg_client_may(struct desktop *d, int i)
{
    if (i<0 || i>=DESK_CLIENTS) return 0;
    const struct desk_client *c=&d->clients[i];
    if (desk_fg_exclusive_pid(d)) return desk_fg_allowed(d,c->pid);
    return c->selftest || c->taskman || desk_fg_allowed(d,c->pid);
}
int desk_fg_request(struct desktop *d, int peer, uint32_t action, uint32_t value, uint32_t flags, uint32_t hwnd)
{
    struct desk_fg *f=&d->fg;
    uint32_t pid=d->clients[peer].pid;
    switch (action) {
    case DESK_FG_LOCK:
        /* Microsoft LockSetForegroundWindow: only the foreground process
         * holds this lock, even if a background process's timeout expired. */
        { int none; if (fg_foreground(d,&none)!=pid) return -EACCES; }
        if (f->lock_pid && f->lock_pid!=pid && fg_process_connected(d,f->lock_pid)) return -EACCES;
        if (!desk_fg_allowed(d,pid)) return -EACCES;
        f->lock_pid=pid; return 0;
    case DESK_FG_UNLOCK:
        if (f->lock_pid!=pid) return -EACCES;
        f->lock_pid=0; return 0;
    case DESK_FG_ALLOW: {
        /* "The function will fail if the calling process cannot set the
         * foreground window." */
        if (!desk_fg_allowed(d,pid)) return -EACCES;
        if (!value) return -EINVAL;
        if (value!=DESK_FG_ANY && d->process_chain) {
            struct desk_fg_chain chain={.orphan_age_ns=UINT64_MAX};
            if (d->process_chain(d,value,0,&chain)<0) return -EINVAL;
        }
        f->allow_pid=value;
        /* An already-authorized delegate may delegate again, as the API
         * permits. Preserve the exclusive owner's authority for that chain. */
        f->allow_from_pid=desk_fg_exclusive_pid(d) ? desk_fg_exclusive_pid(d) : pid;
        f->allow_ns=d->now_ns; return 0;
    }
    case DESK_FG_SET_TIMEOUT:
        /* Wine 10.0 sysparams.c: "this should check that the calling thread
         * is able to change the foreground window". */
        if (!desk_fg_allowed(d,pid)) return -EACCES;
        f->timeout_ms=value>0x7fffffffu ? 0x7fffffffu : value;   /* about 24.8 days: never expires in practice */
        /* Round 3: SPIF_UPDATEINIFILE also writes HKCU\Control Panel\Desktop
         * ForegroundLockTimeout, where Windows keeps it (desktop.c fg_registry_service). */
        if ((flags&1) && d->shell) { d->sh.cfg.foreground_lock_set=1; d->sh.cfg.foreground_lock_timeout=(int)f->timeout_ms; d->sh.want_save=1; f->registry_dirty|=DESK_FG_REG_TIMEOUT; }
        return 0;
    case DESK_FG_SET_FLASH:
        f->flash_count=value>1000u ? 1000u : value;
        if ((flags&1) && d->shell) { d->sh.cfg.foreground_flash_set=1; d->sh.cfg.foreground_flash_count=(int)f->flash_count; d->sh.want_save=1; f->registry_dirty|=DESK_FG_REG_FLASH; }
        return 0;
    case DESK_FG_MENU:
        /* fx-xprocwin round 3: the program entered (1) or left (0) a Win32
         * menu loop; kept on the connection, so a program that ends or drops
         * its connection inside one leaves no menu behind. */
        d->clients[peer].fg_menu_hwnd=value ? (hwnd ? hwnd : 1u) : 0u;
        return 0;
    case DESK_FG_QUERY:
        return 0;
    case DESK_FG_MAY:
        /* fx-hlreturn round 3: may the caller activate its own window HWND
         * now? Asked before a hidden window is shown and activated, so that
         * a refusal shows and flashes nothing. */
        for (int k=0;k<DESK_CLIENTS;k++)
            if (d->clients[k].window && d->clients[k].pid==pid && d->clients[k].v3_win32_hwnd==hwnd)
                return fg_may_activate(d,k);
        return 0;
    case DESK_FG_FOR: {
        /* SetForegroundWindow of another process's window: the caller's right
         * is checked; that window's thread performs the activation. */
        int target=-1;
        for (int k=0;k<DESK_CLIENTS && target<0;k++)
            if (d->clients[k].window && d->clients[k].pid==value && d->clients[k].v3_win32_hwnd==hwnd) target=k;
        if (!value || !hwnd) return -EINVAL;
        if (!desk_fg_allowed(d,pid)) {
            if (target>=0) desk_notice_attention(d,fg_task_slot(d,target));
            f->refused++;
            fprintf(stderr,"[desktop] foreground refused pid=%u for=%u hwnd=%08x\n",(unsigned)pid,(unsigned)value,(unsigned)hwnd);
            return -EACCES;
        }
        /* SetForegroundWindow of another application's window by the
         * exclusive owner is the application's own explicit release. */
        if (desk_fg_exclusive_pid(d)) {
            if (target<0 || d->clients[target].minimized) return -EINVAL;
            desk_focus(d,target);
        }
        desk_fg_grant(d,value);
        return 0;
    }
    default:
        return -EINVAL;
    }
}
static void fg_state(struct desktop *d, int peer, uint32_t request)
{
    struct ciuki_message m;
    desk_v3_message(&m,DESK_V3_FOREGROUND,12,request,0,0);
    desk_put32(m.data+16,d->fg.timeout_ms); desk_put32(m.data+20,d->fg.flash_count);
    if (d->fg.lock_pid && !fg_process_connected(d,d->fg.lock_pid)) d->fg.lock_pid=0;   /* its holder has gone */
    desk_put32(m.data+24,d->fg.lock_pid ? 1u : 0u);
    desk_queue(d,peer,&m);
}
/* fx-xprocwin round 2: the DESK_V3_WINDOW_AT answer (protocol.h) for the
 * window at X,Y in Win32 screen units, queued ahead of the request's RESULT.
 * fx-wormsmouse round 6: also a DESK_V3_WARP's, at the new pointer position
 * in the same turn as the warp (see the WARP case). */
static void window_at_answer(struct desktop *d, int peer, uint32_t request, int32_t x, int32_t y, uint32_t below)
{
    int k=desk_win32_window_at(d,x,y,below);   /* round 3: Win32 window rectangles; round 7: below BELOW (protocol.h) */
    const struct desk_client *hit=k>=0 && k<DESK_CLIENTS && d->clients[k].window && !d->clients[k].minimized ? &d->clients[k] : NULL;
    struct ciuki_message answer;
    desk_v3_message(&answer,DESK_V3_WINDOW_AT,12,request,0,0);
    desk_put32(answer.data+16,hit ? hit->v3_win32_hwnd : 0); desk_put32(answer.data+20,hit && hit->v3_win32_hwnd ? hit->pid : 0);
    desk_put32(answer.data+24,0);
    desk_queue(d,peer,&answer);
}
static void tx_release(struct desktop *, struct desk_client *);
/* fx-w32first: no other program window of client i's process remains. */
int desk_program_last_window(const struct desktop *d, int i)
{
    const struct desk_client *c=&d->clients[i];
    if (!c->pid) return 1;
    for (int j=0;j<DESK_CLIENTS;j++)
        if (j!=i && d->clients[j].window && !d->clients[j].internal && d->clients[j].pid==c->pid) return 0;
    return 1;
}
/* fx-glwindow DESK_GPU_WINDOW_EVENT (protocol.h), v2 or on the v3 transport. */
static void gpu_window_event(struct desktop *d, int i, uint32_t serial, int result)
{
    struct desk_client *c=&d->clients[i];
    struct ciuki_message m; uint8_t *b;
    int granted=!result && c->gpu_state;
    if (c->version==DESK_V3_VERSION) {
        desk_v3_message(&m,DESK_GPU_WINDOW_EVENT,24,serial,c->v3_id,c->v3_generation); b=m.data+DESK_V3_HEADER;
    } else {
        desk_message(&m,DESK_GPU_WINDOW_EVENT,32); desk_put32(m.data+4,serial); b=m.data+8;
    }
    desk_put32(b,(uint32_t)granted);
    if (granted) {
        desk_put32(b+4,c->gpu_handle); desk_put32(b+8,c->gpu_generation);
        desk_put32(b+12,(uint32_t)c->gpu_box.w); desk_put32(b+16,(uint32_t)c->gpu_box.h);
    }
    desk_put32(b+20,(uint32_t)(result<0 && result>=-4095 ? result : result ? -EIO : 0));
    desk_queue(d,c->v3_peer ? (int)c->v3_peer-1 : i,&m);
}
void desk_gpu_window_regenerated(struct desktop *d, int i) { gpu_window_event(d,i,0,0); }
/* fx-glwindow: a GL client asks for (1), starts swapping into (2) or
 * releases (0) its GPU window region. The drawable is created at once with
 * no visible boxes; they are published (and withheld from RAM presents) only
 * after the client's first GPU swap, so the screen never alternates between
 * the RAM scene and the GPU frame. */
static int gpu_window_request(struct desktop *d, int i, const struct desk_packet *p, uint32_t serial)
{
    struct desk_client *c=&d->clients[i];
    if (p->flags==0) {
        if (c->gpu_state) desk_gpu_release(d,i,"client");
        gpu_window_event(d,i,serial,0);
        return 0;
    }
    if (p->flags==2) {
        if (c->gpu_state==1) {
            c->gpu_state=2;
            if (desk_gpu_publish(d,i,1)) { desk_gpu_release(d,i,"publish"); gpu_window_event(d,i,0,-EIO); return -EIO; }
        }
        return c->gpu_state ? 0 : -ENOENT;
    }
    int e=0;
    struct desk_box content=desk_content(c);
    if (!c->window || c->closing || c->dosbox || c->internal || !d->drawable) e=-EOPNOTSUPP;
    /* The kernel copies surface pixels 1:1: no scaled presentation. */
    else if ((uint32_t)content.w!=c->info.width || c->v3_scale>1) e=-EOPNOTSUPP;
    else if (!c->gpu_published && !(c->gpu_published=calloc(1,sizeof(*c->gpu_published)))) e=-ENOMEM;
    if (!e) {
        int had=c->gpu_state;
        c->gpu_box=(struct desk_box){p->x,p->y,(int32_t)p->width,(int32_t)p->height};
        if (!had) { c->gpu_state=1; d->gpu_windows++; }
        e=desk_gpu_publish(d,i,1);
        if (e) desk_gpu_release(d,i,"refused");
    } else if (c->gpu_state) desk_gpu_release(d,i,"refused");
    gpu_window_event(d,i,serial,e);
    if (e) fprintf(stderr,"[desktop] gpu_window=refused pid=%u result=%d\n",c->pid,e);
    return e;
}
/* fx-endtask: a program window the user can see (shown or minimized, not a
 * hidden window such as OLE's OleMainThreadWndClass or a message window).
 * Task Manager lists only visible top-level windows (Wine 10.0
 * programs/taskmgr/applpage.c EnumWindowsProc: !IsWindowVisible skips), so
 * End Task's deadline and "This program is not responding" consider only
 * these; a process whose last visible window is gone is exiting, not hung. */
int desk_pid_visible_window(const struct desktop *d, uint32_t pid)
{
    for (int k=0; pid && k<DESK_CLIENTS; k++) {
        const struct desk_client *c=&d->clients[k];
        if (c->window && !c->internal && c->pid==pid && c->minimized!=2) return 1;
    }
    return 0;
}
/* fx-endtask: "This program is not responding" (and the MS-DOS "cannot shut
 * down automatically" warning) belongs to its process and window, as Wine's
 * end-task dialog closes when the process exits (programs/wineboot/
 * shutdown.c send_messages_with_timeout_dialog: WAIT_OBJECT_0 on the process
 * handle -> DestroyWindow(hwnd_endtask)). A window of that process closing
 * dismisses it when it was the dialog's window or the process has no visible
 * window left. Session dialogs follow the session's own participant rules. */
static void end_task_window_gone(struct desktop *d, uint32_t pid, uint32_t id)
{
    if (!pid || !d->end_task.kind || d->end_task.session || d->end_task.pid!=pid) return;
    int named=d->end_task.target && d->end_task.target==id;
    if (!named && desk_pid_visible_window(d,pid)) return;
    fprintf(stderr,"[desktop] end task dialog closed pid=%u reason=%s\n",pid,named ? "window-closed" : "no-window");
    desk_end_task_choice(d,-1);
}
void desk_drop_client(struct desktop *d, int i)
{
    if(d->areatest_scope.owner_pid && d->areatest_scope.owner_slot==i && desk_areatest_scope_end) desk_areatest_scope_end(d);
    struct desk_client *c = &d->clients[i];
    if (c->channel < 0 && !c->internal) return;
    int program_window=c->window && !c->internal;   /* fx-endtask */
    if (c->gpu_state || c->gpu_published) desk_gpu_release(d,i,"closed");
    if (!strcmp(c->application,"help")) { d->help_starting=0; d->help_pending[0]=0; memset(d->help_users,0,sizeof(d->help_users)); }
    if (c->version==DESK_V3_VERSION && !c->v3_peer)
        for (unsigned k=0;k<DESK_CLIENTS;k++) if (d->help_users[k]==c->pid) d->help_users[k]=0;
    /* fx-dosfromwin: a DOS agent gone before its program ended was
     * terminated (its caller's TerminateProcess, or a fault): on Windows 98
     * terminating an MS-DOS program's process ends its VM, so its DOS Box
     * ends too. A finished program's record is already retired. */
    if (c->w32_client && c->pid && d->terminate)
        for (int j=0;j<DESK_CLIENTS;j++) {
            struct desk_child *k=&d->children[j];
            if (k->pipe && k->pid && k->pipe_client==i && k->pipe_channel==c->channel && k->pipe_requester==c->pid) {
                fprintf(stderr,"desktop: dos run requester pid=%u gone; ending DOS Box pid=%u\n",c->pid,k->pid);
                (void)d->terminate(k->pid,SIGKILL);
            }
        }
    /* fx-gap61 w32r4: a connection's hot keys go with it. */
    if (!c->v3_peer)
        for (unsigned k=0;k<DESK_HOTKEYS;k++) if (d->win32_hotkeys[k].anchor==i+1) memset(&d->win32_hotkeys[k],0,sizeof(d->win32_hotkeys[k]));
    if (!c->v3_peer && d->thread_inputs) {
        desk_ti_drop(d->thread_inputs,(uint32_t)i+1);
        thread_input_publish(d,NULL,0);
        unsigned k=0;
        while(k<CIUKI_THREAD_MAX && !d->thread_inputs->queue[k].state.tid)k++;
        if(k==CIUKI_THREAD_MAX){free(d->thread_inputs);d->thread_inputs=NULL;}
    }
    /* fx-aboutui: a connection that goes is not told that the About window closed. */
    if (!c->v3_peer && d->sh.about_wait_peer==(unsigned)i+1) d->sh.about_wait_peer=0;
    /* fx-owned-dialogs: the owned windows of a native (v2) connection share
     * its channel as a v3 program's windows do; they go with it. */
    if (!c->v3_peer) {
        for (int j=0;j<DESK_CLIENTS;j++) if (d->clients[j].v3_peer==(unsigned)i+1) desk_drop_client(d,j);
    }
    if (d->v3_lease_window==c->window_id && c->window_id) {
        /* Destroying a renderer's carrier is not process exit. The kernel
         * revokes on actual exit; a live peer can request its next mode. */
        if (!c->v3_peer || desk_v3_mode_hold(d,1)) desk_v3_revoke(d);
    }
    if(d->v3_outline_window==i+1) {
        desk_damage_outline(&d->damage,d->v3_outline,d->width,d->height);d->v3_outline_window=0;
    }
    if (d->v3_reactivate_pending==i+1)d->v3_reactivate_pending=0;
    if (d->v3_pointer_window==i+1) desk_v3_pointer_release(d);
    if (c->v3_peer && c->window_id) for (int j=0;j<DESK_CLIENTS;j++)
        if (d->clients[j].v3_peer==c->v3_peer && d->clients[j].owner_id==c->window_id) desk_drop_client(d,j);
    /* fx-aboutui: the About window of a program goes with its owner (Windows destroys owned windows with their owner). */
    if (c->window_id && d->about>=0 && d->about!=i && d->clients[d->about].window && d->clients[d->about].owner_id==c->window_id) desk_drop_client(d,d->about);
    if (d->sh.about_pending.valid && c->window_id && d->sh.about_pending.window_id==c->window_id) d->sh.about_pending.valid=0;
    if (desk_clip_drop) desk_clip_drop(d,i);
    /* fx-dosmode: the MS-DOS mode session ends with its DOS Box (EXIT, the
     * program's return, a crash or a spawn that never connected). */
    if (d->dosmode.state==DESK_DOSMODE_ACTIVE && d->dosmode.client==i+1) {
        d->dosmode.state=DESK_DOSMODE_RETURNING; d->dosmode.client=0; d->dosmode.failed=!c->hello;
    }
    desk_window_record(d,i,"closed");
    uint32_t pid=c->pid, owner=c->owner_id, id=c->window_id;
    if (id) desk_shell_program_remove(d,id);
    char application[sizeof(c->application)]; memcpy(application,c->application,sizeof(application));
    /* Closing a composed system-modal box returns input to the retained
     * drawable without an intermediate focus(-1), which would revoke it. */
    int system_modal=!!(c->v3_style&DESK_V3_SYSTEM_MODAL);
    if (d->focus==i && system_modal && d->v3_lease_state==1) {
        /* Remove this closing dialog from modal selection before restoring
         * its owner. UI-thread teardown need not have sent HIDE first. */
        c->minimized=2;
        int back=desk_window_slot(d,d->v3_lease_drawable);
        if (back>=0 && back!=i) desk_focus(d,back);
    }
    int was_focused=d->focus==i, background_notice=c->notice_flash_ns!=0, popup=desk_noactivate(c);
    if (was_focused && d->v3_lease_state==1 && c->pid==d->v3_lease_pid) {
        /* DestroyWindow activates the surviving window directly. An
         * intermediate focus(-1) falsely deactivated this application and
         * restored the desktop during a renderer/carrier handover. */
        int next=desk_next_window(d,i,pid,application);
        for (int j=0;j<DESK_CLIENTS;j++) if (owner && d->clients[j].window_id==owner &&
            d->clients[j].window && !d->clients[j].minimized) next=j;
        if (desk_lease_same_app(d,next,pid)) {
            c->minimized=2; /* a closing modal must not redirect activation */
            desk_focus(d,next);
        }
    }
    if (d->focus == i) desk_focus(d, -1);
    if(d->drag==i && d->geometry_outline) desk_geometry_end(d,1);
    if (d->drag == i) { d->drag = -1; d->resize_edges=0; d->keyboard_geometry=0; }
    /* fx-19: a drag whose source window closes ends; a target that closes is left. */
    if (d->shell && d->sh.dnd.active) {
        if (d->sh.dnd.source==i) desk_shell_drag_cancel(d);
        else if (d->sh.dnd.target==i && (d->sh.dnd.kind==SH_DROP_FILES || d->sh.dnd.kind==SH_DROP_APP)) {
            d->sh.dnd.kind=SH_DROP_NONE; d->sh.dnd.target=-1; d->sh.dnd.status_target=-1; d->sh.dnd.effect=0; d->sh.dnd.allowed=0;
        }
    }
    if (c->taskman) d->sh.close_program=0;
    if (c->window && !popup) desk_sound(d,SOUND_WINDOW_CLOSE);
    /* fx-deskmotion: a closing window zooms to its centre (a sheet rolls back up). */
    if (c->window && !popup) desk_animate_close(d,i);
    if (popup && d->routed_popup==id) d->routed_popup=0;
    if (c->window) desk_tip_out(d,i);   /* fx-followups1: a tooltip fades out */
    /* fx-anim3d round 3: the window's removal changes nothing of the scene
     * behind it inside its frame (the hold that took the scene staged ahead
     * composes only the rest again: compositor.c desk_damage_owner). */
    /* fx-animhw2 round 9 (F2 audit): a minimised or hidden window is not on
     * the screen; its going changes its task button, nothing at its place
     * (that repaint was one frame of 18 to 47 ms for no visible change). */
    if (c->window && !c->minimized) {
        if (desk_damage_owner) desk_damage_owner(d,i);
        desk_damage_add(&d->damage, desk_outer(c), d->width, d->height);
        if (desk_damage_owner) desk_damage_owner(d,-1);
    }
    /* f2-95: a closing program (an installer) may have added shortcuts.
     * fx-w32first: the program's last window, not each of its dialogs: the
     * shortcut walk (desktop.c links_scan_once) holds the drive and 20-30 %
     * of the CPU that the program's next window or the next program needs. */
    if (c->window && !c->internal && desk_program_last_window(d,i)) d->v3_links_force|=DESK_LINKS_SCAN;
    if (c->pixels && !c->internal) desk_trace_unmap(d,(void *)c->pixels, c->info.allocation_bytes);
    if (c->surface >= 0) d->ops.close(c->surface);
    for (unsigned k=0;k<c->tx_count;k++) queued_attachments_close(d,&c->tx[(c->tx_head+k)%DESK_TX_MAX]);
    for (unsigned k=0;k<c->v3_over_count;k++) queued_attachments_close(d,&c->v3_over[(c->v3_over_head+k)%DESK_V3_OVER_MAX]);
    for (unsigned k=0;k<4;k++) {
        if (d->pointer_animation==c->v3_cursor_image[k]) { d->pointer_animation=NULL; d->pointer_next=0; }
        free(c->v3_cursor_image[k]);
    }
    free(c->v3_over); free(c->task_snapshot); tx_release(d,c); free(c->v3_cursor_pixels); free(c->v3_icon16);
    if (c->channel >= 0 && !c->v3_peer && !c->channel_invalid) d->ops.close(c->channel);
    if (d->about == i) { d->about = -1; d->sh.about_app.active = 0; desk_about_closed(d); }   /* fx-aboutui: the next About is CiukiOS's own unless a program asks */
    if (c->internal) desk_internal_closed(d, i);
    int subscriber=c->access_events && !c->v3_peer;   /* fx-t23logs X1 */
    memset(c, 0, sizeof(*c));
    c->channel = c->surface = -1;
    /* A removed overlay must resume direct presentation even if focus is
     * already on the drawable (and thus no focus change will restack it). */
    if ((d->v3_lease_state==1 && id) || system_modal) desk_v3_restack(d);
    if (subscriber) desk_access_listeners(d);
    if (d->animation.client==i) { d->animation.client=-1; d->animation.launch=0; }   /* fx-deskopen */
    for (int j=0;j<DESK_CLIENTS;j++) if (d->clients[j].owner_id==id) d->clients[j].owner_id=0;
    /* fx-t31-ui review: while the Start menu is open the focus is parked at
     * -1 by the menu, not lost: a closing window activates nothing (that
     * activation would dismiss the menu); if it was the window the menu will
     * restore, the menu restores the next one instead of a freed slot. */
    if (d->menu_open) {
        if (d->menu_focus==i) {
            int next=desk_next_window(d,i,pid,application);
            for (int j=0;j<DESK_CLIENTS;j++) if (owner && d->clients[j].window_id==owner &&
                d->clients[j].window && !d->clients[j].minimized) next=j;
            d->menu_focus=next;
        }
    } else if (was_focused || (d->focus < 0 && !background_notice && !popup)) {
        int next=desk_next_window(d,i,pid,application);
        for (int j=0;j<DESK_CLIENTS;j++) if (owner && d->clients[j].window_id==owner &&
            d->clients[j].window && !d->clients[j].minimized) next=j;
        desk_focus(d, next);
    }
    if (d->shell) desk_damage_add(&d->damage,desk_taskbar(d),d->width,d->height);
    desk_cursor_update(d);
    /* fx-t23logs: the process End Task ended has no window left. */
    if (d->end_task_ending && d->end_task_ending==pid) {
        int left=0;
        for (int j=0;j<DESK_CLIENTS;j++) left|=d->clients[j].pid==pid && d->clients[j].window;
        if (!left) d->end_task_ending=0;
    }
    if (program_window) end_task_window_gone(d,pid,id);   /* fx-endtask */
}
/* fx-accept: a window entering or leaving the "Not responding" state, also in
 * quiet boots (the state was only drawn on the caption and the task button):
 * cause ping = a PING unanswered for 5 s, busy = the v3 delivery ring full,
 * pong = the program answered again, drained = the ring drained. */
static void unresponsive_record(struct desktop *d, const struct desk_client *c, int state, const char *cause)
{
    char line[240], app[25];
    const struct desk_client *transport=c->v3_peer ? &d->clients[c->v3_peer-1] : c;
    desk_diag_token(app, sizeof(app), c->application[0] ? c->application : c->title);
    int n = snprintf(line, sizeof(line), "[desktop] not-responding pid=%u window=%u state=%d cause=%s app=%s ping=%u sent_ns=%llu empty_ns=%llu now_ns=%llu",
                     (unsigned)c->pid, (unsigned)c->window_id, state, cause, app, c->serial,
                     (unsigned long long)c->ping_sent_ns,
                     (unsigned long long)(transport->rx_tracked ? transport->rx_empty_ns : d->drain_ns),
                     (unsigned long long)client_clock(d));
    if (n > 0 && (size_t)n < sizeof(line)) desk_diag_record(line, n);
}
/* f2-91: v3 pointer motion is merged exactly like older protocols when the client is behind (last
 * position wins, only inside a trailing motion run of the same window), keys/buttons/everything else
 * keep their order. A full ring never drops the window: the message waits in an ordered overflow,
 * the windows are marked busy ("not responding" path) and delivery resumes when the client drains.
 * fx-ghl: a client that read nothing for DESK_V3_SILENT_NS with ring and overflow both full is
 * dropped only when no input waits in the overflow (v3_check_silent). */
/* fx-bc-w32q round 4: a connection takes a transmit ring from the
 * desktop's pool at its first queued message (desktop.h tx_pool), without
 * an allocation after the first frame. None left reads as a full ring. */
static int tx_ready(struct desktop *d, struct desk_client *p)
{
    for (unsigned k=0; !p->tx && k<DESK_CLIENT_DESCRIPTORS; k++)
        if (!d->tx_pool_used[k]) { d->tx_pool_used[k]=1; p->tx=d->tx_pool[k]; }
    return p->tx!=NULL;
}
static void tx_release(struct desktop *d, struct desk_client *p)
{
    uintptr_t at=(uintptr_t)p->tx-(uintptr_t)d->tx_pool;
    if (p->tx && at<sizeof(d->tx_pool)) d->tx_pool_used[at/sizeof(d->tx_pool[0])]=0;
    p->tx=NULL;
}
static int v3_is_motion(const struct ciuki_message *m)
{
    return m->data[0]==DESK_V3_VERSION && m->data[1]==DESK_MOTION && m->length==56 &&
        desk_get32(m->data+28)==CIUKI_INPUT_MOTION;
}
/* fx-phantomclick: DESK_V3_RELATIVE_EVENT (DirectInput's raw delta) of the
 * same window and generation: consecutive deltas that are still waiting for
 * a slow client are one delta with the sum, as Microsoft's "Interpreting
 * Mouse Axis Data" reads the raw counts since the previous read. */
static int v3_is_relative(const struct ciuki_message *m)
{
    return m->data[0]==DESK_V3_VERSION && m->data[1]==DESK_V3_RELATIVE_EVENT && m->length==56 &&
        desk_get32(m->data+28)==CIUKI_INPUT_MOTION;
}
/* The messages that carry no button or key state: a full queue may lose them
 * (the next position or delta follows), never a transition. */
static int v3_is_droppable(const struct ciuki_message *m)
{
    return m->data[1]==DESK_MOTION || m->data[1]==DESK_V3_RELATIVE_EVENT;
}
static int v3_is_edge(const struct ciuki_message *m)
{
    return m->data[1]==DESK_BUTTON || m->data[1]==DESK_KEY || m->data[1]==DESK_V3_THREAD_EVENT;
}
static int32_t v3_sum(int32_t a, int32_t b)
{
    int64_t n=(int64_t)a+b;
    return n>INT32_MAX ? INT32_MAX : n<INT32_MIN ? INT32_MIN : (int32_t)n;
}
/* fx-w32resize: a v3 CONFIGURE replaces an unsent one of the same window in
 * the same state (minimised, hidden, maximised) and style, in that one's
 * place, as the native protocol coalesces size proposals (desk_queue, v2
 * branch) and Windows keeps one WM_MOUSEMOVE: the program sees the newest
 * placement once instead of every pointer position it missed. */
static int v3_configure_fold(struct desk_client *p, const struct ciuki_message *m)
{
    if (m->data[0]!=DESK_V3_VERSION || m->data[1]!=DESK_CONFIGURE || m->length!=48 || !p->tx) return 0;
    /* fx-integfix11: only the window's newest unsent CONFIGURE can absorb it.
     * Folding into an older one of the same state reordered the states: a
     * program maximised, minimised and maximised again (SW_MAXIMIZE,
     * SW_MINIMIZE, SW_MAXIMIZE while the transport was busy) received 3 then
     * 1 and stayed minimised while the desktop showed it maximised. */
    struct ciuki_message *newest=NULL;
    for (unsigned pass=0;pass<2;pass++) {   /* tx first: v3_over holds the later messages */
        unsigned count=pass ? p->v3_over_count : p->tx_count;
        for (unsigned k=0;k<count;k++) {
            struct ciuki_message *q=pass ? &p->v3_over[(p->v3_over_head+k)%DESK_V3_OVER_MAX] : &p->tx[(p->tx_head+k)%DESK_TX_MAX];
            if (q->data[0]==DESK_V3_VERSION && q->data[1]==DESK_CONFIGURE && q->length==m->length &&
                !memcmp(q->data+8,m->data+8,8)) newest=q;
        }
    }
    if (!newest || memcmp(newest->data+40,m->data+40,8)) return 0;
    *newest=*m;
    return 1;
}
static struct ciuki_message *v3_trailing(struct desk_client *p)
{
    if (p->v3_over_count) return &p->v3_over[(p->v3_over_head+p->v3_over_count-1)%DESK_V3_OVER_MAX];
    if (p->tx_count) return &p->tx[(p->tx_head+p->tx_count-1)%DESK_TX_MAX];
    return NULL;
}
static int exclusive_client(const struct desktop *d, const struct desk_client *c)
{
    return d->v3_lease_state && c->pid && c->pid==d->v3_lease_pid;
}
/* fx-hlnew: a program held by its own "has performed an illegal operation"
 * dialog is stopped by the system, not hung. Windows 98 shows no "Not
 * responding" for it (that verdict exists only in the Close Program list for
 * programs that stop reading messages, IsHungAppWindow); its windows go when
 * the dialog's Close ends it. Trial upd12o: Half-Life's two windows were
 * marked 3 s after its crash dialog opened and the taskbar kept "Not
 * responding" for the six minutes the dialog stayed open. */
int desk_fault_held(const struct desktop *d, uint32_t pid)
{
    return pid && d->v3_dialog_kind==1 && d->v3_dialog_pid==pid && (d->v3_restart_flags&DESK_FAULT_HELD);
}
int desk_ping_tracked(const struct desktop *d, const struct desk_client *c)
{
    return c->channel>=0 && c->hello && c->minimized!=2 && !c->owned_sub &&
        (c->version!=DESK_V3_VERSION || c->window) && !exclusive_client(d,c) && !desk_fault_held(d,c->pid);
}
/* fx-q3msg: the next PING of a tracked window. During a lease nobody sees
 * the other windows' "Not responding"; they are asked every 5 s, not every
 * second (each PING and PONG is a desktop turn). The verdict still needs
 * 5 s without an answer after the PING. */
uint64_t desk_ping_due(const struct desktop *d, const struct desk_client *c)
{
    uint64_t extra=d->v3_lease_state==1 ? DESK_LEASE_PING_NS-1000000000ull : 0;
    return c->next_ping_ns>UINT64_MAX-extra ? UINT64_MAX : c->next_ping_ns+extra;
}
/* An exclusive renderer can leave ordinary window messages queued while it
 * draws. Neither that backlog nor a normal window PING is a hang verdict.
 * Reset the old verdict/deadline for every window of the process, including
 * its invisible lease carrier. Delivery and explicit close still operate. */
static void exclusive_liveness(struct desktop *d)
{
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d->clients[i];
        if (c->channel<0 || !exclusive_client(d,c)) continue;
        c->ping_pending=c->ping_queued=0;
        c->next_ping_ns=d->now_ns+1000000000ull;
        c->v3_busy_mark=0;
        c->v3_hung=0; c->v3_live_ns=d->now_ns;   /* fx-t23logs D1: a fresh 5 s after the lease */
        if (c->unresponsive) {
            c->unresponsive=0;
            unresponsive_record(d,c,0,"exclusive");
        }
    }
}
/* fx-t23logs D1 (lead decision 2026-11-22), Windows IsHungAppWindow: a
 * window is "not responding" only when its thread has not processed messages
 * for 5 s (Microsoft Learn, IsHungAppWindow). A backlog that overflowed the
 * transmit ring (v3_busy) is not that by itself: a program that reads its
 * messages slowly is still answering. Only when the transport has taken
 * nothing for DESK_HUNG_NS (v3_progress_ns: its last accepted send, or when
 * its queue became non-empty) are its windows marked, and a flush attempted
 * in the same turn must still find it full. Before, the overflow marked the
 * windows at once (fx-ghl: the ghost and Alt+F4's End Task dialog for a
 * program merely behind). */
static void v3_mark_busy(struct desktop *d, int pi, int busy)
{
    for (int j=0;j<DESK_CLIENTS;j++) {
        struct desk_client *w=&d->clients[j];
        if (w->channel<0 || (j!=pi && w->v3_peer!=(unsigned)pi+1) || !w->window || w->minimized==2) continue;
        if (busy && !w->unresponsive && !exclusive_client(d,w) && !desk_fault_held(d,w->pid)) { w->unresponsive=1; w->v3_busy_mark=1; unresponsive_record(d,w,1,"busy"); }
        else if (!busy && w->v3_busy_mark) { w->unresponsive=0; w->v3_busy_mark=0; unresponsive_record(d,w,0,"drained"); }
        else continue;
        desk_damage_add(&d->damage,desk_outer(w),d->width,d->height);
        /* fx-2: the task button shows the state too ("Not responding"). */
        if (d->shell) desk_damage_add(&d->damage,desk_task_button(d,j),d->width,d->height);
    }
}
static void v3_set_busy(struct desktop *d, int pi, int busy)
{
    struct desk_client *p=&d->clients[pi];
    if (p->v3_busy==busy) return;
    p->v3_busy=busy;
    if (!busy) { p->v3_hung=0; v3_mark_busy(d,pi,0); }
}
uint64_t desk_busy_deadline(const struct desktop *d, const struct desk_client *p)
{
    if (!p->v3_busy || p->v3_hung || p->channel<0 || exclusive_client(d,p) || desk_fault_held(d,p->pid)) return UINT64_MAX;
    uint64_t since=p->v3_progress_ns>p->v3_live_ns ? p->v3_progress_ns : p->v3_live_ns;
    return since>UINT64_MAX-DESK_HUNG_NS ? UINT64_MAX : since+DESK_HUNG_NS;
}
static void v3_busy_verdict(struct desktop *d, int pi)
{
    struct desk_client *p=&d->clients[pi];
    /* fx-cxfpu: the system stopped this process at its crash dialog. A
     * blocked transport cannot turn that hold into a hang verdict. */
    if (desk_fault_held(d,p->pid) || p->v3_failed || d->now_ns<desk_busy_deadline(d,p)) return;
    desk_flush(d,pi);   /* the program may have read while the desktop was away */
    if (p->channel<0) return;
    if (d->now_ns<desk_busy_deadline(d,p)) return;
    p->v3_hung=1;
    v3_mark_busy(d,pi,1);
}
/* fx-ghl: a message that carries user input (pointer motion, wheel, raw
 * delta, button, key, character, RESYNC). Everything else is control: window,
 * activation, lease, session, pointer state and request replies. */
static int v3_is_input(const struct ciuki_message *m)
{
    unsigned op=m->data[1];
    return op==DESK_MOTION || op==DESK_V3_RELATIVE_EVENT || op==DESK_BUTTON || op==DESK_KEY || op==DESK_V3_THREAD_EVENT;
}
static int v3_over_has_input(const struct desk_client *p)
{
    for (unsigned k=0;k<p->v3_over_count;k++)
        if (v3_is_input(&p->v3_over[(p->v3_over_head+k)%DESK_V3_OVER_MAX])) return 1;
    return 0;
}
/* fx-ghl: the deadline drop is only for a transport that cannot be kept
 * consistent. A program that is alive but does not read (Half-Life's
 * launcher inside `play media\sierra.avi wait`, a level load, a long
 * modal loop) keeps its windows, as on Windows 98, where a thread that does
 * not read its queue is "not responding" but is never disconnected: its
 * waiting input is bounded (merged motion, folded autorepeats, the oldest
 * input giving way to control messages, a RESYNC for every lost edge), so
 * silence alone never ends the connection. Three T23 boots (16, 18 and 20
 * November) lost Half-Life here while the user pressed keys during the intro
 * video. Only an overflow with no input left to give way, full of control
 * messages unread for DESK_V3_SILENT_NS, still drops the client. */
static void v3_check_silent(struct desktop *d, int pi)
{
    struct desk_client *p=&d->clients[pi];
    if (p->v3_failed || p->tx_count<DESK_TX_MAX || p->v3_over_count<DESK_V3_OVER_MAX) return;
    if (v3_over_has_input(p)) return;   /* fx-ghl: busy, not lost */
    uint64_t silent=d->now_ns>p->v3_progress_ns ? d->now_ns-p->v3_progress_ns : 0;
    if (silent<DESK_V3_SILENT_NS) return;
    p->v3_failed=1;
    fprintf(stderr,"[desktop] client_drop window=%u pending=%u silent_ms=%llu\n",
        p->window_id,p->tx_count+p->v3_over_count,(unsigned long long)(silent/1000000ull));
}
/* ---- fx-gamekeys: autorepeats a slow client has not read --------------
 * Windows folds the autorepeats an application has not read yet into the
 * pending key-down and raises its repeat count, instead of filling the queue
 * (Microsoft, "About Keyboard Input", Keystroke Message Flags: Repeat
 * Count). A game that stops reading its channel (level load, a long frame)
 * used to receive here two messages per autorepeat (KEY, TEXT), 60 a second
 * at the fastest rate: the 128 transport slots were full after about two
 * seconds, and then the newest message, the key's release, was the one
 * discarded. The game read a burst of stale repeats and kept the key held
 * ("the keyboard freezes, then keys repeat by themselves", T23 upd12h).
 * Now an autorepeat whose key's previous autorepeat (with its TEXT) is the
 * newest unread record of that window raises that record's count (value2,
 * abi.h CIUKI_INPUT_KEY) and its TEXT is not queued; a key edge that still
 * finds no room takes the slot of the oldest unread autorepeat or TEXT, and
 * an edge that cannot be kept at all leaves a RESYNC owed to its window,
 * after which the program releases what it holds (user32 input.c). */
static int key_payload(const struct ciuki_message *m)
{
    if(m->data[0]==DESK_V3_VERSION && m->data[1]==DESK_V3_THREAD_EVENT)
        return m->length==16+sizeof(struct ciuki_user_input_event) ? 32 : -1;
    if (m->data[1]!=DESK_KEY) return -1;
    if (m->data[0]==DESK_V3_VERSION) return m->length==56 ? 16 : -1;
    return m->length==44 ? 4 : -1;
}
static uint32_t key_field(const struct ciuki_message *m, int base, unsigned offset)
{ return desk_get32(m->data+base+offset); }   /* 12 type, 24 code, 28 value, 32 value2 */
static int key_same_window(const struct ciuki_message *a, const struct ciuki_message *b)
{
    if(a->data[1]==DESK_V3_THREAD_EVENT || b->data[1]==DESK_V3_THREAD_EVENT)
        return a->data[1]==b->data[1] && desk_get32(a->data+24)==desk_get32(b->data+24) && desk_get32(a->data+28)==desk_get32(b->data+28);
    int v3=a->data[0]==DESK_V3_VERSION;
    if (v3!=(b->data[0]==DESK_V3_VERSION)) return 0;
    if (v3) return desk_get32(a->data+8)==desk_get32(b->data+8) && desk_get32(a->data+12)==desk_get32(b->data+12);
    return a->data[3]==b->data[3];
}
/* k = 0 is the newest message not yet on the channel. */
static struct ciuki_message *key_pending(struct desk_client *p, unsigned k)
{
    if (k<p->v3_over_count) return &p->v3_over[(p->v3_over_head+p->v3_over_count-1-k)%DESK_V3_OVER_MAX];
    k-=p->v3_over_count;
    return k<p->tx_count ? &p->tx[(p->tx_head+p->tx_count-1-k)%DESK_TX_MAX] : NULL;
}
static int key_repeat(const struct ciuki_message *m, int base)
{ return key_field(m,base,12)==CIUKI_INPUT_KEY && (int32_t)key_field(m,base,28)==2; }
static int key_fold(struct desktop *d, struct desk_client *p, struct desk_client *c, const struct ciuki_message *wire)
{
    int base=key_payload(wire);
    if (base<0 || !key_repeat(wire,base)) return 0;
    uint32_t code=key_field(wire,base,24);
    int text=0;
    for (unsigned k=0;;k++) {
        struct ciuki_message *m=key_pending(p,k);
        if (!m) return 0;
        if (m->data[1]==DESK_MOTION || m->data[1]==DESK_V3_RELATIVE_EVENT) continue;   /* no key state */
        int b=key_payload(m);
        if (b<0 || !key_same_window(m,wire)) return 0;
        if (!text && key_field(m,b,12)==CIUKI_INPUT_TEXT) { text=1; continue; }
        if (!key_repeat(m,b) || key_field(m,b,24)!=code) return 0;
        int32_t had=(int32_t)key_field(m,b,32), more=(int32_t)key_field(wire,base,32);
        int64_t n=(int64_t)(had>0 ? had : 0)+1+(more>0 ? more : 0);
        desk_put32(m->data+b+32,(uint32_t)(n>0xFFFE ? 0xFFFE : n));
        c->key_folded=1; d->gamekeys.folded++;
        return 1;
    }
}
/* A key edge (press, release, RESYNC) or a button: state a program must not miss. */
static int key_state_edge(const struct ciuki_message *m)
{
    if (m->data[1]==DESK_BUTTON) return 1;
    int b=key_payload(m);
    return b>=0 && ((key_field(m,b,12)==CIUKI_INPUT_KEY && (int32_t)key_field(m,b,28)!=2) ||
                    key_field(m,b,12)==CIUKI_INPUT_RESYNC);
}
static int key_evict(struct desktop *d, struct desk_client *p)
{
    for (unsigned k=0;k<p->v3_over_count;k++) {
        struct ciuki_message *victim=&p->v3_over[(p->v3_over_head+k)%DESK_V3_OVER_MAX];
        int b=key_payload(victim);
        if (b<0 || (key_field(victim,b,12)!=CIUKI_INPUT_TEXT && !key_repeat(victim,b))) continue;
        for (unsigned j=k;j>0;j--)
            p->v3_over[(p->v3_over_head+j)%DESK_V3_OVER_MAX]=p->v3_over[(p->v3_over_head+j-1)%DESK_V3_OVER_MAX];
        p->v3_over_head=(p->v3_over_head+1)%DESK_V3_OVER_MAX; p->v3_over_count--;
        p->v3_over_lost++; d->gamekeys.evicted++;
        return 1;
    }
    return 0;
}
/* The window slot a v3 wire message names on transport pi, or -1. */
static int key_window(struct desktop *d, int pi, const struct ciuki_message *wire)
{
    if (wire->data[0]!=DESK_V3_VERSION) return pi;
    for (int k=0;k<DESK_CLIENTS;k++) {
        const struct desk_client *w=&d->clients[k];
        if(wire->data[1]==DESK_V3_THREAD_EVENT && (k==pi || w->v3_peer==(unsigned)pi+1) && w->channel>=0 &&
           w->v3_win32_tid==desk_get32(wire->data+24))return k;
        if ((k==pi || w->v3_peer==(unsigned)pi+1) && w->channel>=0 &&
            w->v3_id==desk_get32(wire->data+8) && w->v3_generation==desk_get32(wire->data+12)) return k;
    }
    return -1;
}
/* fx-ghl: window w of transport pi lost a key or button edge; it gets a
 * RESYNC once the transport drains (desk_flush) and releases what it holds.
 * The transport names the first such window, any other one is marked. */
static void owe_resync(struct desktop *d, int pi, int w)
{
    struct desk_client *p=&d->clients[pi];
    if (w<0 || w>=DESK_CLIENTS) return;
    if (!p->key_resync_slot || p->key_resync_slot==(unsigned)w+1) p->key_resync_slot=(unsigned)w+1;
    else { d->clients[w].key_resync_owed=1; p->key_resync_others=1; }
    d->gamekeys.resynced++;
}
static void over_remove(struct desk_client *p, unsigned k)
{
    for (unsigned j=k;j>0;j--)
        p->v3_over[(p->v3_over_head+j)%DESK_V3_OVER_MAX]=p->v3_over[(p->v3_over_head+j-1)%DESK_V3_OVER_MAX];
    p->v3_over_head=(p->v3_over_head+1)%DESK_V3_OVER_MAX; p->v3_over_count--;
    p->v3_over_lost++;
}
/* fx-ghl: a control message arrives behind a full overflow (a window,
 * activation, lease or session event, a reply). Losing it would leave the
 * program out of step with the desktop, so the oldest waiting input gives way
 * instead: merged motion or a wheel step first, then an unread autorepeat or
 * character, then the oldest key or button edge, whose window is owed a
 * RESYNC (Windows 98 also loses input a busy thread's queue cannot hold;
 * never a window event). Returns 0 when the overflow holds no input. */
static int v3_evict_input(struct desktop *d, int pi)
{
    struct desk_client *p=&d->clients[pi];
    for (unsigned k=0;k<p->v3_over_count;k++) {
        struct ciuki_message *victim=&p->v3_over[(p->v3_over_head+k)%DESK_V3_OVER_MAX];
        if (!v3_is_droppable(victim)) continue;
        queued_attachments_close(d,victim);
        over_remove(p,k);
        return 1;
    }
    if (key_evict(d,p)) return 1;
    for (unsigned k=0;k<p->v3_over_count;k++) {
        struct ciuki_message *victim=&p->v3_over[(p->v3_over_head+k)%DESK_V3_OVER_MAX];
        if (!v3_is_input(victim)) continue;
        int w=key_window(d,pi,victim);
        queued_attachments_close(d,victim);
        over_remove(p,k);
        owe_resync(d,pi,w);
        d->gamekeys.evicted++;
        return 1;
    }
    return 0;
}
void desk_gamekeys_lease(struct desktop *d, int begin, uint32_t pid)
{
    if (begin) { d->gamekeys_base=d->gamekeys; return; }
    const struct desk_gamekeys *a=&d->gamekeys_base, *b=&d->gamekeys;
    fprintf(stderr,"[desktop] lease keys pid=%u folded=%llu evicted=%llu resynced=%llu released=%llu owed=%llu\n",pid,
        (unsigned long long)(b->folded-a->folded),(unsigned long long)(b->evicted-a->evicted),
        (unsigned long long)(b->resynced-a->resynced),(unsigned long long)(b->released-a->released),
        (unsigned long long)(b->owed-a->owed));
    d->gamekeys_base=d->gamekeys;
}
static void v3_hold(struct desktop *d, int pi, const struct ciuki_message *wire)
{
    struct desk_client *p=&d->clients[pi];
    v3_set_busy(d,pi,1);
    if (v3_is_motion(wire)) {
        struct ciuki_message *q=v3_trailing(p);
        if (q && v3_is_motion(q) && desk_get32(q->data+8)==desk_get32(wire->data+8) &&
            desk_get32(q->data+12)==desk_get32(wire->data+12)) { *q=*wire; return; }
    }
    if (v3_is_relative(wire)) {
        struct ciuki_message *q=v3_trailing(p);
        if (q && v3_is_relative(q) && desk_get32(q->data+8)==desk_get32(wire->data+8) &&
            desk_get32(q->data+12)==desk_get32(wire->data+12)) {
            int32_t x=v3_sum((int32_t)desk_get32(q->data+44),(int32_t)desk_get32(wire->data+44));
            int32_t y=v3_sum((int32_t)desk_get32(q->data+48),(int32_t)desk_get32(wire->data+48));
            *q=*wire; desk_put32(q->data+44,(uint32_t)x); desk_put32(q->data+48,(uint32_t)y);
            return;
        }
    }
    if (!p->v3_over) p->v3_over=malloc(sizeof(*p->v3_over)*DESK_V3_OVER_MAX);
    if (p->v3_over && p->v3_over_count==DESK_V3_OVER_MAX && v3_is_edge(wire)) {
        /* fx-phantomclick: the transport is full behind a slow client and a
         * button or key edge arrives. Discarding the newest message would
         * lose a release (the program keeps the button held: continuous fire
         * after one click, a stuck key) or a press; the oldest motion waiting
         * here gives way instead, the order of everything else is kept. */
        for (unsigned k=0;k<p->v3_over_count;k++) {
            struct ciuki_message *victim=&p->v3_over[(p->v3_over_head+k)%DESK_V3_OVER_MAX];
            if (!v3_is_droppable(victim)) continue;
            queued_attachments_close(d,victim);
            for (unsigned j=k;j>0;j--)
                p->v3_over[(p->v3_over_head+j)%DESK_V3_OVER_MAX]=p->v3_over[(p->v3_over_head+j-1)%DESK_V3_OVER_MAX];
            p->v3_over_head=(p->v3_over_head+1)%DESK_V3_OVER_MAX; p->v3_over_count--;
            p->v3_over_lost++;
            break;
        }
        /* fx-gamekeys: no motion to give up: a key state edge takes the slot
         * of the oldest unread autorepeat or character instead. */
        if (p->v3_over_count==DESK_V3_OVER_MAX && key_state_edge(wire)) (void)key_evict(d,p);
    }
    /* fx-ghl: a control message is never the one discarded while input waits. */
    if (p->v3_over && p->v3_over_count==DESK_V3_OVER_MAX && p->version==DESK_V3_VERSION && !v3_is_input(wire))
        (void)v3_evict_input(d,pi);
    if (!p->v3_over || p->v3_over_count==DESK_V3_OVER_MAX) {
        queued_attachments_close(d,wire);
        /* Bounded: newest input discarded (a busy program, fx-ghl), or a
         * control message behind an overflow of control messages only,
         * which ends the client at the silence deadline. */
        p->v3_over_lost++;
        if (p->version!=DESK_V3_VERSION) p->resync_pending=1;
        else if (key_state_edge(wire)) {
            /* fx-gamekeys: the window releases what it holds once the
             * transport drains (desk_flush); never a stuck key. */
            owe_resync(d,pi,key_window(d,pi,wire));
        }
        if (p->version==DESK_V3_VERSION) v3_check_silent(d,pi);
        return;
    }
    p->v3_over[(p->v3_over_head+p->v3_over_count++)%DESK_V3_OVER_MAX]=*wire;
    if (p->version==DESK_V3_VERSION) v3_check_silent(d,pi);
}
/* fx-phantomclick: a button message of client `i` that has not reached its
 * channel yet (transmit slots or the overflow behind a slow client). The
 * kernel route must not arm while one waits: the program would drain the
 * ring's next transition before this one, in no fixed order. Same transport
 * peer resolution as desk_queue. */
int desk_client_button_pending(const struct desktop *d, int i)
{
    if (i<0 || i>=DESK_CLIENTS) return 0;
    const struct desk_client *c=&d->clients[i];
    const struct desk_client *p=c->version==DESK_V3_VERSION && c->v3_peer ? &d->clients[c->v3_peer-1] : c;
    for (unsigned k=0;k<p->tx_count;k++)
        if (p->tx[(p->tx_head+k)%DESK_TX_MAX].data[1]==DESK_BUTTON) return 1;
    for (unsigned k=0;k<p->v3_over_count;k++)
        if (p->v3_over[(p->v3_over_head+k)%DESK_V3_OVER_MAX].data[1]==DESK_BUTTON) return 1;
    return 0;
}
static void v3_refill(struct desktop *d, int pi)
{
    struct desk_client *p=&d->clients[pi];
    while (p->v3_over_count && p->tx_count<DESK_TX_MAX && tx_ready(d,p)) {
        p->tx[(p->tx_head+p->tx_count++)%DESK_TX_MAX]=p->v3_over[p->v3_over_head];
        p->v3_over_head=(p->v3_over_head+1)%DESK_V3_OVER_MAX; p->v3_over_count--;
    }
    if (!p->v3_over_count && p->v3_busy) v3_set_busy(d,pi,0);
}
/* fx-resize round 2 (review F1): a native configure is the commit
 * acknowledgement only when it carries DESK_CONFIGURE_COMMITTED; a proposal
 * may carry DESK_CONFIGURE_MAXIMIZED instead (flag 2), which is still a
 * proposal for the coalescing and pending-retry rules below. */
static int configure_is_commit(const struct desk_client *c, const struct ciuki_message *m)
{
    return m->data[1]==DESK_CONFIGURE && c->minor && m->length>=20 &&
        (desk_get32(m->data+16) & DESK_CONFIGURE_COMMITTED);
}
/* fx-owned-dialogs: a message for a v2 owned window travels on its anchor's
 * channel with the window's number in header byte 3 (protocol.h). Under
 * backpressure its state replies stay pending on the owned slot (desk_flush
 * of the anchor retries them) and lost input resynchronises the client. */
static void owned_queue(struct desktop *d, int i, const struct ciuki_message *m)
{
    struct desk_client *c=&d->clients[i], *a=&d->clients[c->v3_peer-1];
    unsigned op=m->data[1];
    int committed=configure_is_commit(c,m);
    if (a->channel<0) { queued_attachments_close(d,m); return; }
    if (a->tx_count==DESK_TX_MAX || a->v3_over_count || !tx_ready(d,a)) {
        if (op==DESK_CONFIGURE) { if (committed) c->commit_pending=1; else c->configure_pending=1; }
        else if (op==DESK_FOCUS) c->focus_pending=1;
        else if (op==DESK_CLOSE_REQUEST || op==DESK_CLOSED) c->close_pending=1;
        if (c->commit_pending || c->configure_pending || c->focus_pending || c->close_pending) a->owned_owed=1;   /* fx-turncost */
        else if (op==DESK_KEY || op==DESK_BUTTON || op==DESK_MOTION) a->resync_pending=1;
        queued_attachments_close(d,m); return;
    }
    if (op==DESK_CONFIGURE) { if (committed) c->commit_pending=0; else c->configure_pending=0; }
    if (!a->tx_count) a->v3_progress_ns=d->now_ns;
    struct ciuki_message *q=&a->tx[(a->tx_head+a->tx_count++)%DESK_TX_MAX];
    *q=*m; q->data[0]=(uint8_t)c->version; q->data[2]=(uint8_t)c->minor; q->data[3]=(uint8_t)c->owned_sub;
}
int desk_owned_slot(const struct desktop *d, int anchor, unsigned n)
{
    if (anchor<0 || anchor>=DESK_CLIENTS || !n) return -1;
    for (int k=0;k<DESK_CLIENTS;k++)
        if (d->clients[k].owned_sub==n && d->clients[k].v3_peer==(unsigned)anchor+1 && d->clients[k].channel>=0) return k;
    return -1;
}
void desk_queue(struct desktop *d, int i, const struct ciuki_message *m)
{
    if (i < 0 || i >= DESK_CLIENTS) { queued_attachments_close(d,m); return; }
    struct desk_client *c = &d->clients[i];
    if (c->channel < 0) { queued_attachments_close(d,m); return; }
    if (m->data[1]!=DESK_PING && m->data[1]!=DESK_PONG) c->ping_owed=1;   /* fx-idlework */
    /* fx-gamekeys: the character of an autorepeat folded into an unread one
     * travels in that record's count (Windows: one WM_CHAR with the repeat
     * count of its WM_KEYDOWN). */
    if (c->key_folded) {
        int b=key_payload(m);
        c->key_folded=0;
        if (b>=0 && key_field(m,b,12)==CIUKI_INPUT_TEXT) return;
    }
    if (c->owned_sub && c->v3_peer && c->version!=DESK_V3_VERSION) { owned_queue(d,i,m); return; }
    if (c->version==DESK_V3_VERSION) {
        struct ciuki_message wire=*m;
        if (m->data[0]!=DESK_V3_VERSION) {
            unsigned op=m->data[1], payload=m->length-4;
            if (op==DESK_FOCUS) { op=DESK_V3_ACTIVATE; payload=8; }
            desk_v3_message(&wire,op,payload,0,c->v3_id,c->v3_generation);
            memcpy(wire.data+16,m->data+4,m->length-4);
            if (op==DESK_V3_ACTIVATE) desk_put32(wire.data+20,desk_get32(m->data+4));
            if (op==DESK_CLOSE_REQUEST && c->minor>=DESK_V3_SESSION_MINOR) {
                desk_v3_message(&wire,op,8,0,c->v3_id,c->v3_generation);
                unsigned reason=d->power.state ? (unsigned)d->power.action : DESK_CLOSE_USER;
                desk_put32(wire.data+16,reason);
                desk_put32(wire.data+20,reason==DESK_CLOSE_LOGOFF ? DESK_ENDSESSION_LOGOFF : 0);
            }
        }
        struct desk_client *peer=c->v3_peer ? &d->clients[c->v3_peer-1] : c;
        int pi=(int)(peer-d->clients);
        if (key_fold(d,peer,c,&wire)) return;   /* fx-gamekeys */
        if (v3_configure_fold(peer,&wire)) { c->sm_coalesced++; return; }   /* fx-w32resize */
        if (peer->tx_count==DESK_TX_MAX || peer->v3_over_count || !tx_ready(d,peer)) { v3_hold(d,pi,&wire); return; }
        if (!peer->tx_count) peer->v3_progress_ns=d->now_ns;
        peer->tx[(peer->tx_head+peer->tx_count++)%DESK_TX_MAX]=wire;
        return;
    }
    /* fx-inputlat: a slow first paint must not turn typeahead into RESYNC.
     * Reuse the transport overflow for key edges and focus boundaries. Once
     * it contains anything, every newer packet follows it (even if a tx slot
     * opens); otherwise a key up or a new focus could overtake a held key.
     * Normalise here because refill copies directly into the transmit ring. */
    if (key_fold(d,c,c,m)) return;   /* fx-gamekeys */
    if (c->v3_over_count || (c->tx_count==DESK_TX_MAX &&
        (m->data[1]==DESK_KEY || m->data[1]==DESK_FOCUS))) {
        struct ciuki_message wire=*m;
        wire.data[0]=(uint8_t)c->version; wire.data[2]=(uint8_t)c->minor;
        unsigned held=c->v3_over_count;
        v3_hold(d,i,&wire);
        if (c->v3_over_count>held) {
            if (m->data[1]==DESK_CONFIGURE) {
                if (configure_is_commit(c,m)) c->commit_pending=0;
                else c->configure_pending=0;
            }
            if (m->data[1]==DESK_FOCUS) c->focus_pending=0;
            if (m->data[1]==DESK_CLOSE_REQUEST || m->data[1]==DESK_CLOSED) c->close_pending=0;
        } else {
            /* Exhaustion keeps the native protocol's existing recovery:
             * retry state/close replies as well as releasing held input. */
            if (m->data[1]==DESK_CONFIGURE) {
                if (configure_is_commit(c,m)) c->commit_pending=1;
                else c->configure_pending=1;
            }
            if (m->data[1]==DESK_FOCUS) c->focus_pending=1;
            if (m->data[1]==DESK_CLOSE_REQUEST || m->data[1]==DESK_CLOSED) c->close_pending=1;
        }
        return;
    }
    /* Coalesce unsent size proposals; committed acknowledgements stay in
     * FIFO order and must reach the client before it releases a surface. */
    if (m->data[1] == DESK_CONFIGURE && (m->length == 20 || m->length == 40) && !(desk_get32(m->data + 16) & DESK_CONFIGURE_COMMITTED)) {
        for (unsigned k = 0; k < c->tx_count; k++) {
            struct ciuki_message *q = &c->tx[(c->tx_head + k) % DESK_TX_MAX];
            if (q->data[1] == DESK_CONFIGURE && q->length == m->length && !q->data[3] && !(desk_get32(q->data + 16) & DESK_CONFIGURE_COMMITTED)) {
                *q = *m; q->data[0] = (uint8_t)c->version; q->data[2] = (uint8_t)c->minor;
                c->configure_pending = 0; return;
            }
        }
    }
    if (c->tx_count == DESK_TX_MAX || !tx_ready(d,c)) {
        /* A full client FIFO means this peer is behind. Keep the newest
         * absolute pointer position in a trailing motion run; while there is
         * room, every motion remains a distinct FIFO message. */
        if (m->data[1] == DESK_MOTION && m->length==44 &&
            desk_get32(m->data+16)==CIUKI_INPUT_MOTION && c->tx_count) {
            unsigned last=(c->tx_head+c->tx_count-1)%DESK_TX_MAX;
            struct ciuki_message *q=&c->tx[last];
            if (q->data[1] == DESK_MOTION && q->length==44 && !q->data[3] &&
                desk_get32(q->data+16)==CIUKI_INPUT_MOTION) {
                *q=*m; q->data[0]=(uint8_t)c->version; q->data[2]=(uint8_t)c->minor;
                return;
            }
        }
        /* A stalled peer cannot block the compositor. Repair its input state
         * once its bounded queue drains. Keep the window and backing alive. */
        c->resync_pending = 1;
        if (m->data[1]==DESK_CONFIGURE) {
            if (configure_is_commit(c,m)) c->commit_pending=1;
            else c->configure_pending=1;
        }
        if (m->data[1]==DESK_FOCUS) c->focus_pending=1;
        if (m->data[1]==DESK_CLOSE_REQUEST || m->data[1]==DESK_CLOSED) c->close_pending=1;
        return;
    }
    if (!c->tx_count) c->v3_progress_ns=d->now_ns;
    unsigned slot = (c->tx_head + c->tx_count++) % DESK_TX_MAX;
    if (m->data[1] == DESK_CONFIGURE) {
        if (configure_is_commit(c,m)) c->commit_pending = 0;
        else c->configure_pending = 0;
    }
    c->tx[slot] = *m;
    if (c->version == DESK_SHELL_VERSION) c->tx[slot].data[0] = DESK_SHELL_VERSION;
    c->tx[slot].data[2] = (uint8_t)c->minor;
}
static void configure(struct desktop *d, int i, int committed)
{
    struct desk_client *c = &d->clients[i]; struct ciuki_message m;
    if (c->version==DESK_V3_VERSION) { v3_configure(d,i); return; }
    desk_message(&m, DESK_CONFIGURE, c->minor==DESK_PLACEMENT_MINOR ? 40 : c->minor ? 20 : 12);
    desk_put32(m.data + 4, committed ? c->info.width : (uint32_t)(c->frame.w - 2 * DESK_BORDER));
    desk_put32(m.data + 8, committed ? c->info.height :
        (uint32_t)((c->collapsed ? c->shade_height : c->frame.h) - DESK_TITLE - DESK_BORDER));
    if (c->minor) {
        desk_put32(m.data + 12, committed ? c->applied_serial : c->resize_serial);
        unsigned flags=committed ? DESK_CONFIGURE_COMMITTED : c->zoomed ? DESK_CONFIGURE_MAXIMIZED : 0;
        if (committed && c->first_paint_optin && !c->applied_serial && desk_client_erased(c)) flags|=DESK_CONFIGURE_FIRST_PAINT;
        desk_put32(m.data + 16,flags);
    }
    if (c->owned_sub && ((c->v3_style&3)==DESK_V3_POPUP || (c->v3_style&3)==DESK_V3_TOOL) && c->minor==DESK_RESIZE_MINOR) {
        /* fx-owned-dialogs-2: where the pop-up went in its owner's client area
         * (it may have been flipped or kept inside the work area).
         * fx-bc-ax8: a tool window (floating control bar) too: the top left
         * of its frame, so that the program can save its place. */
        int owner=window_by_id(d,c->owner_id);
        struct desk_box o=owner>=0 ? desk_content(&d->clients[owner]) : (struct desk_box){0,0,0,0};
        m.length=28; desk_put32(m.data+20,(uint32_t)(c->frame.x-o.x)); desk_put32(m.data+24,(uint32_t)(c->frame.y-o.y));
    }
    if (c->minor==DESK_PLACEMENT_MINOR) {
        desk_put32(m.data+20,(uint32_t)c->frame.x); desk_put32(m.data+24,(uint32_t)c->frame.y);
        desk_put32(m.data+28,(uint32_t)(c->zoomed ? c->restore.x : c->frame.x));
        desk_put32(m.data+32,(uint32_t)(c->zoomed ? c->restore.y : c->frame.y));
        desk_put32(m.data+36,(c->minimized ? CIUKI_DESKTOP_MINIMIZED : 0u)|
                               (c->zoomed ? CIUKI_DESKTOP_MAXIMIZED : 0u));
    }
    desk_queue(d, i, &m);
}
static void task_windows_refill(struct desktop *,int);
/* fx-nsresponsive round 4 (lead decision 2026-11-19): the desktop lends its
 * priority to a client only while it waits for that client's answer. Only
 * these messages ask for one (session end, power broadcast, close: the
 * desktop's shutdown and close sequences wait on the program); input,
 * focus, configure, the hang probe PING and every answer to the client's
 * own requests go as CIUKI_CHANNEL_NOTIFY, so the compositor's poll does
 * not lift a busy client to its level (T23 da2b6d17: NetSurf's
 * below-normal background step lifted back to 9, 1,897 times). Windows 98
 * neither boosts a window it posts input to nor one it probes for a hang
 * (IsHungAppWindow). */
static int desk_awaits_answer(const struct ciuki_message *m)
{
    unsigned op = m->length >= 2 ? m->data[1] : 0;
    return op == DESK_QUERY_END_SESSION || op == DESK_END_SESSION || op == DESK_POWER_EVENT || op == DESK_CLOSE_REQUEST;
}
void desk_flush(struct desktop *d, int i)
{
    struct desk_client *c = &d->clients[i];
    if (c->v3_peer) return;
    if (c->v3_failed) { desk_drop_client(d,i); return; }
    unsigned budget = DESK_TX_MAX;
    v3_refill(d,i);
    task_windows_refill(d,i);
    /* fx-gamekeys: a key edge this transport could not keep: once its
     * overflow has drained, the window gets a RESYNC behind everything it
     * was sent, and releases the keys it still holds. */
    if ((c->key_resync_slot || c->key_resync_others) && !c->v3_over_count && c->tx_count<DESK_TX_MAX && c->channel>=0) {
        int w=(int)c->key_resync_slot-1;
        c->key_resync_slot=0;
        if (w>=0 && w<DESK_CLIENTS && d->clients[w].channel>=0 &&
            (w==i || d->clients[w].v3_peer==(unsigned)i+1)) {
            struct ciuki_input_event e={.type=CIUKI_INPUT_RESYNC,.lost_count=1,.monotonic_ns=d->now_ns};
            struct ciuki_message m;
            desk_event_message(&m,DESK_KEY,&e);
            desk_queue(d,w,&m);
        }
        /* fx-ghl: every other window of this transport that lost an edge;
         * what a full ring leaves waits for the next flush. */
        int left=0;
        for (int k=0;k<DESK_CLIENTS && c->key_resync_others;k++) {
            struct desk_client *o=&d->clients[k];
            if (!o->key_resync_owed || (k!=i && o->v3_peer!=(unsigned)i+1)) continue;
            if (o->channel<0) { o->key_resync_owed=0; continue; }
            if (c->v3_over_count || c->tx_count>=DESK_TX_MAX) { left=1; continue; }
            o->key_resync_owed=0;
            struct ciuki_input_event e={.type=CIUKI_INPUT_RESYNC,.lost_count=1,.monotonic_ns=d->now_ns};
            struct ciuki_message m;
            desk_event_message(&m,DESK_KEY,&e);
            desk_queue(d,k,&m);
        }
        c->key_resync_others=left;
    }
    /* fx-t23logs X1: a listener state the full transport could not keep. */
    if (c->access_owed && !c->v3_over_count && c->tx_count<DESK_TX_MAX && c->channel>=0) access_state(d,i);
    while (c->channel >= 0 && c->tx_count && budget--) {
        struct ciuki_message *message = &c->tx[c->tx_head];
        unsigned flags = DONTWAIT;
        /* Queued activation still reaches its client in order, but cannot
         * reclaim kernel focus after the desktop has focused another window.
         * Only return kernel focus to the shell when it owns focus now;
         * two windows can share the receiving thread, so a late UNFOCUS
         * could otherwise withdraw that thread's newer FOCUS. */
        int external_focus=d->focus>=0 && d->clients[d->focus].channel>=0;
        /* fx-owned-dialogs: the window a v2 message names (header byte 3). */
        int target=message->data[0]!=DESK_V3_VERSION && message->data[3] ? desk_owned_slot(d,i,message->data[3]) : i;
        if (message->data[1] == DESK_FOCUS && message->length == 8) {
            if (!desk_get32(message->data+4)) {
                if (!external_focus) flags |= CIUKI_CHANNEL_UNFOCUS;
            }
            else if (target==d->focus) flags |= CIUKI_CHANNEL_FOCUS;
        }
        if (target == d->focus && message->length == 44 &&
            (message->data[1] == DESK_KEY || message->data[1] == DESK_BUTTON || message->data[1] == DESK_MOTION) &&
            desk_get32(message->data+16) != CIUKI_INPUT_RESYNC)
            flags |= CIUKI_CHANNEL_INPUT;
        if (message->data[0]==DESK_V3_VERSION) {
            if (message->data[1]==DESK_V3_ACTIVATE) {
                if (!desk_get32(message->data+16)) {
                    if (!external_focus) flags|=CIUKI_CHANNEL_UNFOCUS;
                }
                else if (d->focus>=0 && d->clients[d->focus].channel==c->channel &&
                    d->clients[d->focus].v3_id==desk_get32(message->data+8) &&
                    d->clients[d->focus].v3_generation==desk_get32(message->data+12))
                    flags|=CIUKI_CHANNEL_FOCUS;
            }
            if (message->data[1]==DESK_KEY || message->data[1]==DESK_BUTTON || message->data[1]==DESK_MOTION ||
                message->data[1]==DESK_V3_RELATIVE_EVENT) {
                unsigned id=desk_get32(message->data+8), generation=desk_get32(message->data+12);
                if (d->focus>=0 && d->clients[d->focus].v3_id==id && d->clients[d->focus].v3_generation==generation &&
                    d->clients[d->focus].channel==c->channel && desk_get32(message->data+28)!=CIUKI_INPUT_RESYNC)
                    flags|=CIUKI_CHANNEL_INPUT;
            }
        }
        if (!desk_awaits_answer(message)) flags |= CIUKI_CHANNEL_NOTIFY;
        int r = d->ops.send(c->channel, message, flags);
        if (r < 0) {
            if (errno == EPIPE || errno == EBADF) desk_drop_client(d, i);
            return;
        }
        /* A shell-owned wait or transport backpressure before this send is
         * not client time. v3 PINGs share their transport: stamp the addressed
         * window, rather than the transport anchor. */
        if (message->data[1]==DESK_PING) {
            int target=i;
            if (message->data[0]==DESK_V3_VERSION) {
                uint32_t id=desk_get32(message->data+8), gen=desk_get32(message->data+12);
                for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].v3_id==id && d->clients[k].v3_generation==gen &&
                    d->clients[k].channel==c->channel) { target=k; break; }
            }
            struct desk_client *ping=&d->clients[target];
            if (ping->ping_pending && ping->ping_queued &&
                desk_get32(message->data+(message->data[0]==DESK_V3_VERSION ? 16 : 4))==ping->serial) {
                ping->ping_queued=0; ping->ping_sent_ns=client_clock(d);
            }
        }
        d->replied++;
        queued_attachments_close(d,message);
        c->tx_head = (c->tx_head + 1) % DESK_TX_MAX; c->tx_count--;
        c->v3_progress_ns = d->now_ns;
        v3_refill(d,i);
        task_windows_refill(d,i);
    }
    if (c->channel>=0 && c->gfx_reply_pending && c->tx_count<DESK_TX_MAX)
        desk_gfx_complete(d,i,c->gfx_result,c->gfx_completed_ns,c->gfx_next_ns);
    /* fx-owned-dialogs: the owned windows' retried state replies follow
     * their anchor's (they share its channel and transmit ring).
     * fx-turncost: the client table is scanned for them only while one is
     * owed (owned_owed, set by owned_queue, the only place an owned slot's
     * reply is left pending); a scan that stops at a refilled ring leaves
     * it owed. Before, every flush of every transport scanned all 320 slots
     * of 5.5 KB (T23 upd12t: part of 0.8 ms a turn charged to ipc-recv). */
    int owned=c->owned_owed, k=-1;
    c->owned_owed=0;
    for (; k<(owned ? DESK_CLIENTS : 0) && c->channel>=0 && !c->tx_count; k++) {
        int j=k<0 ? i : k;
        if (k>=0 && (!d->clients[k].owned_sub || d->clients[k].v3_peer!=(unsigned)i+1)) continue;
        struct desk_client *w=&d->clients[j];
        struct ciuki_message m;
        if (w->commit_pending) { w->commit_pending = 0; configure(d, j, 1); }
        if (w->configure_pending) {
            w->configure_pending=0; configure(d,j,!w->minor || !w->resize_serial);
        }
        if (w->focus_pending) {
            desk_message(&m,DESK_FOCUS,8); desk_put32(m.data+4,(uint32_t)(d->focus==j));
            w->focus_pending=0; desk_queue(d,j,&m);
        }
        if (w->close_pending) {
            desk_message(&m,w->version>=DESK_SHELL_VERSION ? DESK_CLOSE_REQUEST : DESK_CLOSED,4);
            w->close_pending=0; desk_queue(d,j,&m);
        }
    }
    if (owned && k<DESK_CLIENTS && c->channel>=0) c->owned_owed=1;   /* stopped early: the rest stays owed */
    if (c->channel >= 0 && c->tx_count<DESK_TX_MAX && c->resync_pending) {
        struct ciuki_input_event e = { .type = CIUKI_INPUT_RESYNC, .lost_count = 1 };
        struct ciuki_message m;
        desk_event_message(&m, DESK_KEY, &e);
        c->resync_pending = 0;
        desk_queue(d, i, &m);
    }
}
static int32_t size_limit(int32_t v, uint32_t min, uint32_t max, uint32_t step)
{
    if (v < (int32_t)min) v = (int32_t)min;
    if (v > (int32_t)max) v = (int32_t)max;
    return v - (v - (int32_t)min) % (int32_t)step;
}
/* The frame of a size proposal F: track limits, steps, the work area, and
 * the edge opposite a tracked left or top edge kept where it is. */
static struct desk_box resize_limit(struct desktop *d, int i, struct desk_box f)
{
    struct desk_client *c = &d->clients[i];
    int popup = desk_popup_sizing(c);
    int pb = popup ? desk_popup_border(c->v3_style) : 0;
    int side = popup ? pb : DESK_BORDER, head = popup ? pb : DESK_TITLE, foot = popup ? pb : DESK_BORDER;
    int left=d->drag==i && (d->resize_edges&DESK_EDGE_LEFT);
    int top=d->drag==i && (d->resize_edges&DESK_EDGE_TOP);
    int right=c->frame.x+c->frame.w, bottom=c->frame.y+c->frame.h;
    struct desk_box work=desk_work_area(d);
    int work_bottom=work.y+work.h;
    if (f.x<0 && !left) f.x=0;
    if (f.y<DESK_TOPBAR && !top) f.y=DESK_TOPBAR;
    int available_w=(left ? right-work.x : work.x+work.w-f.x)-2*side;
    int available_h=(top ? bottom-DESK_TOPBAR : work_bottom-f.y)-head-foot;
    uint32_t max_w=c->max_width, max_h=c->max_height;
    /* A client minimum can exceed a newly selected display. Honour that
     * minimum and keep its title reachable rather than sending invalid sizes. */
    if (available_w>=(int)c->min_width && available_w<(int)max_w) max_w=(unsigned)available_w;
    if (available_h>=(int)c->min_height && available_h<(int)max_h) max_h=(unsigned)available_h;
    int32_t w = size_limit(f.w - 2 * side, c->min_width, max_w, c->step_width);
    int32_t h = size_limit(f.h - head - foot, c->min_height, max_h, c->step_height);
    /* The opposite edge stays put when tracking a left/top edge. */
    if (left) f.x=right-w-2*side;
    if (top) f.y=bottom-h-head-foot;
    f.w = w + 2 * side; f.h = h + head + foot;
    if (f.x < 0) f.x = 0;
    if (f.y < DESK_TOPBAR) f.y = DESK_TOPBAR;
    return f;
}
struct desk_box desk_resize_proposal(struct desktop *d, int i, struct desk_box f)
{
    if (i < 0 || i >= DESK_CLIENTS) return f;
    struct desk_client *c = &d->clients[i];
    if (!c->window || (!c->resizable && !desk_popup_sizing(c)) || c->collapsed || c->internal) return c->frame;
    return resize_limit(d, i, f);
}
void desk_resize(struct desktop *d, int i, struct desk_box f)
{
    if (i < 0 || i >= DESK_CLIENTS) return;
    struct desk_client *c = &d->clients[i];
    /* Captionless sizing pop-ups use their negotiated frame width. */
    int popup = desk_popup_sizing(c);
    if (!c->window || (!c->resizable && !popup) || c->collapsed || c->internal) return;
    f = resize_limit(d, i, f);
    if (!memcmp(&f, &c->frame, sizeof(f))) return;
    desk_damage_add(&d->damage, desk_outer(c), d->width, d->height);
    c->frame = f;
    if (!++c->resize_serial) ++c->resize_serial;
    if (c->v3_sizemove) c->sm_proposals++;
    configure(d, i, 0);
    desk_damage_add(&d->damage, desk_outer(c), d->width, d->height);
}
/* fx-deskmotion: window animations (docs/design/window-animations.md).
 * fx-animfluid round 2 (owner 2026-11-21: "quando chiudo la finestra non si
 * smaterializza seguendo l'animazione"; lead decision of 12:10, section 12 of
 * the design): the window's own image moves along the path instead of the
 * caption bands of DrawAnimatedRects(IDANI_CAPTION). Open, close, minimise,
 * restore and maximise scale the image between the window's frame and the
 * other end (its centre at 1/8 size, the clicked icon, the taskbar button,
 * the new frame); a sheet slides out of its owner's title bar. The motion
 * decelerates (cubic ease-out: it answers the click in the next refresh and
 * settles into place); a closing or minimising image fades out over the
 * second half and is gone at the last frame, an opening one fades in over the
 * first 40 %. One position per refresh, 200 ms (AnimateWindow's typical
 * duration), 120 ms for dialogs. The animation only decorates: the window's
 * state, focus and input change at once (Aqua HIG 2002 p.80: "the actual
 * window contents are displayed at all times"). */
int desk_animations_enabled(const struct desktop *d)
{
    if (d->safe_mode || !d->shell) return 0;
    return !desk_appearance_active || !(desk_appearance.effects&AP_NO_WINDOW_ANIMATION);
}
/* Ease in and out (smoothstep 3t^2-2t^3), t and the result in 1/4096. */
int64_t desk_animation_ease(int64_t t)
{
    if (t<=0) return 0;
    if (t>=4096) return 4096;
    return (3*t*t*4096-2*t*t*t)/(4096ll*4096ll);
}
/* fx-animfluid round 2: the motion's ease, cubic ease-out 1-(1-t)^3 (Material
 * Design 1 "Duration & easing", deceleration for elements that enter or move
 * into place; Fluent "Timing and easing" alike), in 1/4096. */
static int64_t animation_ease_out(int64_t t)
{
    if (t<=0) return 0;
    if (t>=4096) return 4096;
    int64_t u=4096-t;
    return 4096-u*u*u/(4096ll*4096ll);
}
static struct desk_box animation_lerp(struct desk_box a, struct desk_box b, int64_t e)
{
    return (struct desk_box){(int)(a.x+(b.x-a.x)*e/4096),(int)(a.y+(b.y-a.y)*e/4096),
        (int)(a.w+(b.w-a.w)*e/4096),(int)(a.h+(b.h-a.h)*e/4096)};
}
static int animation_closing(int kind) { return kind==DESK_ANIM_CLOSE || kind==DESK_ANIM_MINIMISE; }
/* fx-anim3d round 3: where a close's fade starts (4096ths of its time): the
 * usual half (DESK_SPRITE_FADE_OUT), or, when the 3D engine carries it, the
 * first moment its image fits a third of the CPU image budget (animation_at). */
static int64_t gpu_fade_from(const struct desktop *d)
{
    int64_t from=DESK_SPRITE_FADE_OUT;
    if (!desk_anim3d_budget_px || desk_anim3d_budget_px(d)!=UINT64_MAX || d->animation.sprite.slide) return from;
    /* This is a CPU frame again, including the scene under the fading
     * image. Keep the CPU margin for device bursts at that handoff too. */
    uint64_t limit=desk_sprite_cap_px(d,0)/3u;
    int64_t lo=d->animation.e_lo, hi=d->animation.e_hi, a=from, b=4096;
    for (int k=0;k<13 && a<b;k++) {
        int64_t mid=(a+b)/2;
        struct desk_box m=animation_lerp(d->animation.from,d->animation.to,lo+(hi-lo)*desk_animation_ease(mid)/4096);
        if ((uint64_t)m.w*(uint64_t)m.h>limit) a=mid+1; else b=mid;
    }
    return a<4000 ? a : 4000;
}
/* The image's place and opacity `age` into the motion. */
static void animation_at(const struct desktop *d, uint64_t age, struct desk_box *box, int *alpha)
{
    const struct desk_sprite *s=&d->animation.sprite;
    int64_t t=d->animation.duration ? (int64_t)(age*4096u/d->animation.duration) : 4096;
    if (t>4096) t=4096;
    /* A close or minimise uncovers the scene behind the image, which must be
     * staged before it shows: smoothstep starts with thin rings (and is still
     * one step in at the first refresh); everything else decelerates into place. */
    int64_t e=animation_closing(d->animation.kind) || (s->slide && d->animation.sheet_out) ? desk_animation_ease(t) : animation_ease_out(t);
    /* fx-anim3d round 2 (lead decision 7): an open, restore or maximise of a
     * maximised window through the 3D engine is the close reversed: the same
     * smoothstep, the fade-in over the first half (the close's fade-out
     * mirrored: the CPU blends the image while it is at most a third of its
     * area), the 3D engine for the opaque rest. */
    int gpu_open=!s->slide && desk_anim3d_opening && desk_anim3d_opening(d);
    if (gpu_open) e=desk_animation_ease(t);
    int64_t lo=d->animation.e_lo, hi=d->animation.e_hi;
    int64_t at=lo+(hi-lo)*e/4096;
    int a=256;
    if (s->slide) {
        /* A sheet: the image (its frame size) slides from above its edge into
         * place, or back up; the part above the edge is not drawn. */
        struct desk_box f=d->animation.sheet_frame;
        int y_hidden=s->edge_y-f.h, y_shown=f.y;
        int64_t k=d->animation.sheet_out ? 4096-at : at;
        *box=(struct desk_box){f.x,(int)(y_hidden+(y_shown-y_hidden)*k/4096),f.w,f.h};
        *alpha=256;
        return;
    }
    *box=animation_lerp(d->animation.from,d->animation.to,at);
    if (animation_closing(d->animation.kind)) {
        /* fx-anim3d round 3: a close the 3D engine carries hands its image to
         * the CPU's fade only once the image fits a third of its budget.
         * Restoring the scene under the previous opaque image and the
         * native turn need room too. The fade keeps the motion's endpoint. */
        int64_t from=gpu_fade_from(d);
        if (t>from) a=256-(int)(desk_animation_ease((t-from)*4096/(4096-from))*256/4096);
    } else if (gpu_open) {
        /* Textures are prepared before playback. Become opaque before the
         * growing CPU fade exceeds its budget; the loaded GPU then carries
         * the rest of the same path. A fixed half-duration fade reached a
         * third of a maximised window regardless of the live CPU rate. */
        uint64_t limit=desk_sprite_cap_px(d,0)/3u;
        int64_t lo_t=1, hi_t=4096-DESK_SPRITE_FADE_OUT;
        for (int k=0;k<12 && lo_t<hi_t;k++) {
            int64_t mid=(lo_t+hi_t)/2;
            struct desk_box m=animation_lerp(d->animation.from,d->animation.to,
                lo+(hi-lo)*desk_animation_ease(mid)/4096);
            if ((uint64_t)m.w*(uint64_t)m.h>limit) hi_t=mid;
            else lo_t=mid+1;
        }
        if ((d->animation.kind==DESK_ANIM_OPEN || (d->animation.kind==DESK_ANIM_RESTORE && d->animation.from_button)) &&
            t<lo_t)
            a=(int)(desk_animation_ease(t*4096/lo_t)*256/4096);
        /* At its start the image is not drawn: a maximise (opaque throughout)
         * waits there for its strips while the screen keeps the window as it
         * was (the hold's frozen image), never a CPU frame of the image. */
        if (t<=0) a=0;
    } else if (d->animation.kind==DESK_ANIM_OPEN || (d->animation.kind==DESK_ANIM_RESTORE && d->animation.from_button)) {
        if (t<DESK_SPRITE_FADE_IN) a=(int)(desk_animation_ease(t*4096/DESK_SPRITE_FADE_IN)*256/4096);
    }
    if (box->w<1) box->w=1;
    if (box->h<1) box->h=1;
    *alpha=a;
}
static void animation_place(struct desktop *d, uint64_t age)
{
    animation_at(d,age,&d->animation.box,&d->animation.sprite.alpha);
    d->animation.count=0;
}
int desk_animation_place_next(const struct desktop *d, struct desk_box *box, int *alpha)
{ return desk_animation_place_ahead(d,1,box,alpha); }
/* fx-uiperf round 2 (D1): the place `refreshes` refreshes from now (0 when
 * the motion ends before): a close staging in its playback frames stages
 * ahead in the order its image uncovers the scene (compositor.c
 * sprite_hold_frame). */
int desk_animation_place_ahead(const struct desktop *d, unsigned refreshes, struct desk_box *box, int *alpha)
{
    if (!d->animation.active) return 0;
    uint64_t age=d->now_ns>=d->animation.started ? d->now_ns-d->animation.started : 0;
    age+=(uint64_t)refreshes*DESK_FRAME_NS;
    if (age>=d->animation.duration) return 0;
    animation_at(d,age,box,alpha);
    return 1;
}
/* fx-animfluid round 2: this refresh shows the image where the last one did
 * (compositor.c sprite_hold_frame: what it would uncover is not staged yet).
 * The clock moves on by the refresh, so the rest of the motion keeps its
 * pace, and the screen there is already the last place: no pixel of it is
 * composed again while the image is opaque. */
void desk_animation_hold_back(struct desktop *d)
{
    struct desk_sprite *s=&d->animation.sprite;
    if (!d->animation.active) return;
    uint64_t age=d->now_ns>=d->animation.started ? d->now_ns-d->animation.started : 0;
    uint64_t shift=age>s->prev_age ? age-s->prev_age : 0;
    d->animation.started=d->now_ns>=s->prev_age ? d->now_ns-s->prev_age : 0;
    d->animation.box=s->prev_box; s->alpha=s->prev_alpha; d->animation.last_age=s->prev_age;
    s->shown=s->prev_shown;
    if (s->prev_alpha>=256) {
        /* The image covers the last place: nothing under it shows. */
        struct desk_box keep=s->prev_shown;
        if (keep.w>0 && keep.h>0) desk_damage_cut_box(d,keep);
    }
    /* fx-uiperf round 2 (D1): a frame held at the place the motion has at
     * that age (its first frame, at the click, shows the window where it
     * is) shifts no time and holds nothing back: not a held frame. */
    d->animation.stats.extend_ns+=shift; if (shift) d->animation.stats.held_frames++;
}
/* The largest part of the path [lo, hi] (1/4096) whose image fits the frame
 * budget (compositor.c desk_sprite_budget_px): the area along the path is
 * monotonic for every motion here (one end the window, the other smaller or
 * larger). 0: nothing of it fits. */
static int animation_cap(struct desktop *d)
{
    uint64_t budget=desk_sprite_budget_px(d);
    struct desk_box a=d->animation.from, b=d->animation.to;
    /* fx-animfluid round 3: a motion that draws its image larger than the
     * snapshot (a maximise) draws it filtered, at the filtered rate. */
    const struct desk_sprite *sp=&d->animation.sprite;
    if (!sp->slide && sp->img && (a.w>sp->img_w || a.h>sp->img_h || b.w>sp->img_w || b.h>sp->img_h)) {
        uint64_t f=desk_sprite_budget_filtered_px(d);
        if (f<budget) budget=f;
    }
    uint64_t aa=(uint64_t)a.w*(uint64_t)a.h, ab=(uint64_t)b.w*(uint64_t)b.h, full=aa>ab ? aa : ab;
    d->animation.e_lo=0; d->animation.e_hi=4096; d->animation.stats.cap_permille=1000;
    /* fx-anim3d: a close or minimise the 3D engine carries draws its whole
     * path (the 3D frames above the CPU budget, the CPU's below it). */
    if (desk_anim3d_budget_px && desk_anim3d_budget_px(d)>=full) return 1;
    /* fx-animfluid round 4: a ring hold (compositor.c present_ring) shows what
     * the image uncovers by engine copies from off-screen rows; its first
     * moving frame fits a refresh with an image up to desk_ring_first_px. */
    int ring=animation_closing(d->animation.kind) && desk_hold_ring(d)>0;
    if (ring) {
        uint64_t r=desk_ring_first_px(d);
        if (r<budget) budget=r;
    }
    if (d->animation.sprite.slide || full<=budget) return 1;
    /* fx-animsmooth: a capped path's largest frame keeps a margin (desktop.h
     * DESK_SPRITE_CPU_FRAME_NS); a path that fits whole above kept the whole
     * budget, and so does the all-or-nothing choice of a close or minimise on
     * the CPU path below (its first frame is the only one that large). */
    if (!ring) {
        uint64_t c=desk_sprite_cap_px(d,!sp->slide && sp->img && (a.w>sp->img_w || a.h>sp->img_h || b.w>sp->img_w || b.h>sp->img_h));
        if (c<budget) budget=c;
    }
    /* DrawAnimatedRects moves the caption when a full-window resize
     * cannot fit. Keep the original hold/commit (and the 200 ms
     * motion), but sample only the snapshot's caption. In particular a
     * 400x300 maximise must not silently become a 120 ms plain change
     * when the measured rate excludes the full resize path. */
    if (!ring && sp->img && !sp->slide &&
        (d->animation.kind==DESK_ANIM_MAXIMISE ||
         (d->animation.kind==DESK_ANIM_RESTORE && !d->animation.from_button))) {
        struct desk_sprite *caption=&d->animation.sprite;
        int height=caption->img_h<DESK_TITLE ? caption->img_h : DESK_TITLE;
        if (height>0 && (uint64_t)(a.w>b.w ? a.w : b.w)*(unsigned)height<=budget) {
            free(caption->half); caption->half=NULL;
            free(caption->half_pending); caption->half_pending=NULL; caption->half_rows=0;
            caption->half_w=caption->half_h=0;
            caption->img_h=height;
            a.h=b.h=height;
            d->animation.from=a; d->animation.to=b;
            return 1;
        }
    }
    if ((aa<ab ? aa : ab)>budget) {
        if (!ring || !budget) return 0;
        /* A full-screen ring can leave room only for an image smaller
         * than the usual 1/8-size endpoint. Keep a visible shrinking image
         * rather than dropping it merely because that decorative endpoint
         * is too large. Its centre and the exact full-size end stay fixed. */
        struct desk_box *small=aa<ab ? &a : &b;
        while ((uint64_t)small->w*(uint64_t)small->h>budget) {
            int w=small->w>1 ? small->w*7/8 : 1;
            int h=small->h>1 ? small->h*7/8 : 1;
            small->x+=(small->w-w)/2; small->y+=(small->h-h)/2;
            small->w=w; small->h=h;
        }
        d->animation.from=a; d->animation.to=b;
        aa=(uint64_t)a.w*(uint64_t)a.h; ab=(uint64_t)b.w*(uint64_t)b.h;
    }
    /* A close or minimise repaints the window's whole box in its first moving
     * frame (every pixel is either the scaled image or the scene it uncovers):
     * on the CPU path a window larger than the budget cannot start one within a
     * refresh, so it goes at once (as with animations off) instead of with slow
     * frames. A ring hold starts at the largest image that fits instead. */
    if (animation_closing(d->animation.kind) && !ring) return 0;
    int lo=0, hi=4096;   /* the e where the area crosses the budget */
    for (int k=0;k<14;k++) {
        int mid=(lo+hi)/2;
        struct desk_box m=animation_lerp(a,b,mid);
        uint64_t am=(uint64_t)m.w*(uint64_t)m.h;
        if ((am>budget)==(aa>ab)) lo=mid; else hi=mid;
    }
    if (aa>ab) d->animation.e_lo=hi; else d->animation.e_hi=lo;
    struct desk_box c=animation_lerp(a,b,aa>ab ? d->animation.e_lo : d->animation.e_hi);
    uint64_t ac=(uint64_t)c.w*(uint64_t)c.h;
    unsigned p=0; while ((uint64_t)(p+1)*(p+1)*full<=ac*1000000ull) p++;
    d->animation.stats.cap_permille=p;
    if (ring && aa>ab) {
        /* Reparameterize the visible shrinking path. With a tight cap the
         * old endpoint could be almost as large as the first image, so
         * integer rounding repeated positions for several refreshes. Keep
         * its destination centre, but shrink relative to the capped image. */
        int w=c.w/8>1 ? c.w/8 : 1, h=c.h/8>1 ? c.h/8 : 1;
        if (w>b.w) w=b.w;
        if (h>b.h) h=b.h;
        b.x+=(b.w-w)/2; b.y+=(b.h-h)/2; b.w=w; b.h=h;
        d->animation.from=c; d->animation.to=b;
        d->animation.e_lo=0; d->animation.e_hi=4096;
    }
    return 1;
}
/* fx-deskopen: an animation starts with an optional hold (compositor.c
 * desk_hold_begin): `hold` is the box the screen keeps until the commit,
 * at_end whether the commit waits for the motion (open, restore, maximise)
 * or the image shrinks over the staged scene behind it (close, minimise:
 * desk_hold_begin_sprite). need_hold: without the hold this animation is not
 * shown; returns whether it runs. fx-animfluid round 2: index is the window
 * whose image moves; `image` the box of the screen it is taken from
 * (from_screen) or none (the window drawn alone at its frame). */
static void animation_boost_click(struct desktop *d, uint64_t click);
/* Preparation is click latency, not playback. now_ns belongs to the loop
 * turn and can predate an image/hold upload by several refreshes. */
static void animation_prepared(struct desktop *d, uint64_t click)
{
    uint64_t ready=d->time_ns ? d->time_ns() : d->now_ns;
    if (ready<click) ready=click;
    d->animation.started=ready;
    d->animation.stats.prep_ns=ready-click;
}
/* fx-animhw2 round 9 (F2): a change that was to move and does not (no hold
 * for it: another hold's frozen image lies under its box, a window is being
 * dragged, no image size fits a refresh) is on the screen with the next
 * frame. Its box is owed to completion (compositor.c desk_completion_owe)
 * and painted in slices within the refresh, as an abandoned hold's box is:
 * a second window opened during another's zoom was composed whole in one
 * frame of 19 to 52 ms. `hold` is the box of the change (both outer boxes
 * of a maximise); a restore out of its taskbar button changes the window
 * and the button, not the path between them. */
static void animation_at_once(struct desktop *d, struct desk_box from, int kind, struct desk_box hold, int index)
{
    struct desk_box btn=desk_task_button(d,index);
    if (kind==DESK_ANIM_RESTORE && from.x==btn.x && from.y==btn.y && from.w==btn.w && from.h==btn.h) {
        desk_completion_owe(d,desk_outer(&d->clients[index])); desk_completion_owe(d,btn);
    } else if (hold.w>0 && hold.h>0) desk_completion_owe(d,hold);
}
/* fx-animoff (owner decision 2026-12-06): with animations off (Effects,
 * Safe Mode) the change is on the screen with the next frame, as on
 * Windows 98, and painted in Windows' order within the refresh
 * (compositor.c desk_completion_owe_framed): the frames of the windows
 * there with the change, the client areas from their top as debt. A
 * 760x520 window was composed whole in one frame of 47 to 53 ms. A window
 * leaving the screen (`closing`: close, minimise, a sheet put away) has no
 * frame of its own to keep; a restore out of its taskbar button changes
 * the window and the button, not the path between them. */
static void animation_off(struct desktop *d, struct desk_box from, int kind, struct desk_box hold, int index, int closing)
{
    if (!d->shell || !d->now_ns || index<0 || index>=DESK_CLIENTS || !d->clients[index].window) return;
    struct desk_box btn=desk_task_button(d,index);
    if (kind==DESK_ANIM_RESTORE && from.x==btn.x && from.y==btn.y && from.w==btn.w && from.h==btn.h)
        hold=desk_outer(&d->clients[index]);
    if (hold.w>0 && hold.h>0) desk_completion_owe_framed(d,hold,closing ? DESK_OWE_EVERY_FRAME : index,closing ? index : -1);
}
static int animation_start_held(struct desktop *d, struct desk_box from, struct desk_box to, int kind,
                                struct desk_box hold, int at_end, int need_hold, int index, struct desk_box image)
{
    if (d->workload_trace) desk_trace_begin(d,kind,index,from,to);
    uint64_t click=d->time_ns ? d->time_ns() : d->now_ns;   /* fx-anim3d round 2: the record's start_us */
    animation_boost_click(d,click);   /* fx-animprep: the click's turn runs boosted too */
    if (d->animation.active) desk_sprite_damage_clear(d);
    if (desk_anim3d_end) desk_anim3d_end(d);   /* fx-anim3d: a replaced motion's device goes back */
    if (kind==DESK_ANIM_CLOSE && desk_hold_close_prepared && desk_hold_close_prepared(d,index)) {
        desk_sprite_drop(d);
        d->animation.active=0; d->animation.count=0; d->animation.launch=0;
        d->animation.stats.closing=1;
        return 0;
    }
    /* fx-deskopen round 2 (interaction golden minimize-outline): a hold
     * interrupted before its commit leaves the screen showing its frozen
     * image, not the scene; a new hold over it would freeze that (a minimise
     * just after an unmaximise froze a window-sized piece of the maximised
     * window). Then the new animation runs without a hold (a close or
     * minimise: the window goes with the next frame, its image over the
     * scene) or not at all (an open, restore or maximise: shown at once). */
    struct desk_box was=d->animation.hold.box, overlap;
    int stale=d->animation.hold.active && hold.w>0 && hold.h>0 && desk_intersect(was,hold,&overlap);
    desk_hold_commit(d);   /* an interrupted animation's held change: composed with the next frame */
    desk_sprite_drop(d);
    d->animation.active=0; d->animation.count=0; d->animation.client=-1; d->animation.launch=0;
    d->animation.sheet_out=0; d->animation.from_button=0; d->animation.last_age=0;
    /* fx-animoff: also while a lost screen is repainted as debt
     * (compositor.c completion_repair_begin): no hold or image can be
     * taken from a RAM frame whose rows are still owed. */
    if (!desk_animations_enabled(d) || d->completion_repair) {
        animation_off(d,from,kind,hold,index,!at_end || kind==DESK_ANIM_MINIMISE || kind==DESK_ANIM_CLOSE);
        return 0;
    }
    if (!d->shell || !d->now_ns || from.w<=0 || to.w<=0 || from.h<=0 || to.h<=0) return 0;
    if (index<0 || index>=DESK_CLIENTS || !d->clients[index].window) return 0;
    if (stale && need_hold) { animation_at_once(d,from,kind,hold,index); return 0; }
    /* fx-uiperf: the click's turn split (stats.prep_*_ns; the stats are reset below). */
    uint64_t t_entry=d->time_ns ? d->time_ns() : d->now_ns, t_mark=t_entry, split[6]={0};
#define PREP_MARK(k) do { uint64_t t_now_=d->time_ns ? d->time_ns() : d->now_ns; split[k]+=t_now_>t_mark ? t_now_-t_mark : 0; t_mark=t_now_; } while (0)
    split[0]=click && t_entry>click ? t_entry-click : 0;
    if (desk_accel_prepare_timing) {
        if (desk_anim3d_fence) (void)desk_anim3d_fence(d);
        desk_accel_prepare_timing(d);
    }
    int held=0, gpu=0;
    uint64_t prestaged=0;
    if (hold.w>0 && hold.h>0 && !stale) {
        /* What the commit of an at-end hold presents: the window for a restore
         * out of the taskbar button (its hold covers the path, partial commit),
         * the whole box otherwise. */
        struct desk_box o=desk_outer(&d->clients[index]), btn=desk_task_button(d,index);
        int out_of_button=kind==DESK_ANIM_RESTORE && from.x==btn.x && from.y==btn.y && from.w==btn.w && from.h==btn.h;
        uint64_t commit=out_of_button ? (uint64_t)o.w*(uint64_t)o.h : (uint64_t)hold.w*(uint64_t)hold.h;
        /* fx-anim3d: a close or minimise too large for the CPU path's image
         * may move through the 3D engine; its hold then keeps no off-screen
         * rows (they become the 3D heap). */
        /* fx-anim3d round 2 (lead decision 7): and an open, restore or maximise
         * of a maximised window (its image: the window at its frame). */
        int opening=kind==DESK_ANIM_OPEN || kind==DESK_ANIM_RESTORE || kind==DESK_ANIM_MAXIMISE;
        /* fx-anim3d round 5: an opening motion whose box does not change (a
         * maximise of a window already at the maximised frame) grows nothing:
         * no strips to upload for it, the CPU path commits it. */
        int still=opening && from.x==to.x && from.y==to.y && from.w==to.w && from.h==to.h;
        if ((!at_end || opening) && !still && kind!=DESK_ANIM_SHEET && desk_anim3d_prepare)
            gpu=desk_anim3d_prepare(d,hold,at_end ? d->clients[index].frame : image.w>0 ? image : d->clients[index].frame,kind,index);
        PREP_MARK(1);
        held=at_end ? desk_hold_begin_rows(d,hold,commit) : desk_hold_begin_sprite(d,hold);
        if (!held && desk_anim3d_end) desk_anim3d_end(d);
        /* fx-anim3d round 3: a close or minimise the 3D engine carries takes
         * the scene staged ahead behind its window (compositor.c prestage).
         * fx-animsmooth: every close or minimise, on every path. */
        if (held && !at_end && desk_hold_adopt_prestage) prestaged=desk_hold_adopt_prestage(d,index);
    }
    PREP_MARK(held || hold.w<=0 || stale ? 2 : 1);
    if (!held && need_hold) { animation_at_once(d,from,kind,hold,index); return 0; }
    /* The image: from the screen (what it shows now) or the window drawn alone. */
    /* Without its hold (an interrupted hold over the box: the screen there
     * still shows that hold's frozen image, not this window) the image is the
     * window drawn alone. */
    /* fx-anim3d round 2: an opening motion the 3D engine carries moves the
     * window drawn alone at its frame (a maximise too, not the old window
     * enlarged): its last frame is then exactly the window. */
    int gpu_open=gpu && at_end && held;
    int taken=gpu_open ? desk_sprite_take(d,index,0) :
        image.w>0 && (held || !stale) ? desk_sprite_take_screen(d,image) : desk_sprite_take(d,index,0);
    if (taken && gpu_open && !(desk_hold_gpu_cover(d,index,d->clients[index].frame))) {
        /* No part of the frame to take from the image (too many windows over
         * it): the paths of before, with the image of before. */
        if (desk_anim3d_end) desk_anim3d_end(d);
        if (image.w>0) taken=desk_sprite_take_screen(d,image);
    }
    PREP_MARK(3);
    if (!taken) {
        if (desk_anim3d_end) desk_anim3d_end(d);   /* fx-anim3d: the device prepare opened goes back */
        if (held) desk_hold_commit(d);
        else animation_at_once(d,from,kind,hold,index);
        return 0;
    }
    struct desk_sprite *s=&d->animation.sprite;
    s->slide=0;
    if (kind==DESK_ANIM_SHEET) {
        /* A sheet slides: its edge is the owner's title bar bottom (from for
         * an open, to for a close), its image its frame. */
        s->slide=1; s->edge_y=at_end ? from.y : to.y;
        d->animation.sheet_frame=d->clients[index].frame; d->animation.sheet_out=!at_end;
    }
    if (kind==DESK_ANIM_RESTORE && at_end) {
        struct desk_box btn=desk_task_button(d,index);
        d->animation.from_button=from.x==btn.x && from.y==btn.y && from.w==btn.w && from.h==btn.h;
    }
    if (kind!=DESK_ANIM_SHEET) {
        /* The image is the frame's on-screen part: that is the motion's
         * full-size end (a window partly off the screen is not squeezed). */
        struct desk_box f=image.w>0 ? image : d->clients[index].frame, on;
        if (desk_intersect(f,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&on) && (on.w!=f.w || on.h!=f.h)) {
            if (!memcmp(&from,&f,sizeof(f))) from=on;
            if (!memcmp(&to,&f,sizeof(f))) to=on;
        }
    }
    d->animation.from=from; d->animation.to=to; d->animation.duration=DESK_ANIM_NS; d->animation.kind=kind;
    if (held) d->animation.hold.window_frame=d->clients[index].frame;
    d->animation.started=d->now_ns; d->animation.step=0; d->animation.frames=0; d->animation.active=1;
    memset(&d->animation.stats,0,sizeof(d->animation.stats)); d->animation.stats.kind=kind;
    d->animation.stats.click_ns=click;
    d->animation.stats.prep_click_ns=split[0]; d->animation.stats.prep_timing_ns=split[1];   /* fx-uiperf */
    d->animation.stats.prep_hold_ns=split[2]; d->animation.stats.prep_take_ns=split[3];
    d->animation.stats.prestaged_px=prestaged;   /* fx-anim3d round 3 */
    d->animation.stats.held=d->animation.hold.active; d->animation.stats.duration_ns=d->animation.duration;
    d->animation.stats.ring_rows=(unsigned)desk_hold_ring(d);   /* fx-animfluid round 4 */
    if (desk_anim3d_start) desk_anim3d_start(d);   /* fx-anim3d: binds the image, records the 3D path's state */
    if (!animation_cap(d)) {
        /* No size of the image fits a refresh (a window larger than the
         * budget). No image moves, but the change keeps its hold: what lies
         * behind a closing window, or the window at its new size, is composed
         * off screen in slices within the frame budget and put on the screen in
         * one frame (fx-deskopen's order without the bands), never one long
         * frame composing it all. Without a hold the change appears at once. */
        desk_sprite_drop(d);
        if (desk_anim3d_end) desk_anim3d_end(d);
        if (!d->animation.hold.active) { d->animation.active=0; animation_at_once(d,from,kind,hold,index); return 0; }
        desk_hold_plain(d);
        d->animation.stats.cap_permille=0;
        if (at_end) d->animation.duration=DESK_ANIM_DIALOG_NS;
        d->animation.box=to;
        desk_animation_boost(d);   /* fx-animsmooth */
        animation_prepared(d,click);
        return 1;
    }
    desk_sprite_prepare(d);
    animation_place(d,0);
    d->animation.final_cpu=0;
    /* fx-animsmooth: an open or a sheet whose image is the window drawn alone
     * at its frame and whose whole path is drawn: its held scene takes the
     * image (compositor.c desk_hold_cpu_cover) and its last frame is exact. */
    /* Not a built-in window: its content is the desktop's own drawing (a Run
     * box's caret), which reaches the hold as damage the image cannot be
     * compared with (a program's paints are, desk_client_damage); its motion
     * is a dialog's 120 ms and its slices small. */
    t_mark=d->time_ns ? d->time_ns() : d->now_ns;
    if (at_end && held && !gpu_open && image.w<=0 && (kind==DESK_ANIM_OPEN || kind==DESK_ANIM_SHEET) && !d->clients[index].internal) {
        if (d->animation.e_lo==0 && d->animation.e_hi==4096) (void)desk_hold_cpu_cover(d,index);
        else (void)desk_hold_prefill(d,index);   /* a capped path: the commit shows the whole window */
    }
    PREP_MARK(4);
    if (held && at_end && kind==DESK_ANIM_OPEN) desk_hold_seed_prestage(d,index);
    PREP_MARK(5);
    d->animation.stats.prep_cover_ns=split[4]; d->animation.stats.prep_seed_ns=split[5];   /* fx-uiperf */
#undef PREP_MARK
    desk_animation_boost(d);   /* fx-animsmooth: from the first frame */
    animation_prepared(d,click);
    /* fx-uiperf round 2 (lead decision D1, 2026-12-09): the motion starts at
     * the click from its snapshot. Windows 98's AnimateWindow (typically 200
     * ms) and its minimise/restore animation move the image from the moment
     * they are called; no source documents a pause before the motion.
     * fx-animsmooth staged the whole scene behind the frozen screen first:
     * trial upd13t boot 159 waited 88-455 ms there (animate-time prep_us; the
     * Files open passed the 450 ms liveness bound and never moved). The
     * scene is now staged in the playback frames (compositor.c hold_frame:
     * at most what fits each refresh beside the image, hold_fit and
     * sprite_hold_frame), and the end waits for the last slices for at most
     * DESK_ANIM_EXTEND_NS (desk_animation_tick). Only the 3D engine's motion
     * keeps the preparation: no texture, no image to draw (anim3d.c). */
    if (held && gpu && desk_anim3d_budget_px && desk_anim3d_budget_px(d)) d->animation.hold.preparing=1;
    else if (held) d->animation.hold.playback_staged=1;
    /* The screen shows the window (a close or minimise: its outer box, shadow
     * included, is what the image's first move uncovers; the image is where the
     * window is, whatever part of the path the cap leaves) or nothing of it yet. */
    s->shown=at_end ? (struct desk_box){0,0,0,0} : (held ? d->animation.hold.box : image);
    if (!at_end && !s->slide) { d->animation.box=image; s->alpha=256; }
    s->prev_box=d->animation.box; s->prev_alpha=s->alpha; s->prev_shown=s->shown; s->prev_age=0;
    s->px=s->px_max=0;
    if (at_end) desk_sprite_damage(d);
    return 1;
}
/* fx-anim3d: the image of a close or minimise whose 3D path was lost before
 * it moved (anim3d.c): the motion goes on without an image, as one that no
 * image size fits (animation_start_held): its hold stages the scene behind
 * in slices within the frame budget and puts it on the screen in one frame. */
void desk_animation_imageless(struct desktop *d)
{
    if (!d->animation.active) return;
    /* The image never moved: the screen shows the frozen window there. */
    desk_sprite_drop(d);
    if (!d->animation.hold.active) { d->animation.active=0; return; }
    desk_hold_plain(d);
    d->animation.stats.cap_permille=0;
    d->animation.box=d->animation.to;
}
void desk_animate(struct desktop *d, struct desk_box from, struct desk_box to)
{ (void)d; (void)from; (void)to; }
void desk_animate_kind(struct desktop *d, struct desk_box from, struct desk_box to, int kind)
{ (void)d; (void)from; (void)to; (void)kind; }
/* The window's centre as a rectangle of 1/8 its size: where an open or close
 * without a known source zooms from or to (Carbon TransitionWindow with a
 * NULL rectangle starts or ends at the window centre). */
static struct desk_box animation_centre(struct desk_box f)
{
    int w=f.w/8>8 ? f.w/8 : 8, h=f.h/8>8 ? f.h/8 : 8;
    return (struct desk_box){f.x+(f.w-w)/2,f.y+(f.h-h)/2,w,h};
}
/* Open and close animate the windows of programs the user started (their
 * first frame after a launch, client_frame_ready), the dialogs those
 * windows own (CREATE_WINDOW), as the Finder zooms the windows it opens, and
 * (fx-deskmotion2) the shell's own windows (shell.c internal_open). c->animated marks a
 * window that animated open: only those animate closed. A dialog owned by a visible framed window
 * slides out like a sheet from the bottom of its owner's title bar ("Sheets are
 * displayed as an animation that appears to emerge from the window's title
 * bar", Aqua HIG 2002, p.97) and back up when it closes; any other window
 * grows from and shrinks to its centre (or grows out of the icon its launch
 * was clicked on). Menus, lists and tooltips (no-activate popups) and
 * minimised windows never animate. */
static int animation_sheet(struct desktop *d, const struct desk_client *c, struct desk_box *edge)
{
    int owner=c->owner_id ? window_by_id(d,c->owner_id) : -1;
    if (owner<0 || !desk_scene_visible(d,&d->clients[owner]) || d->clients[owner].collapsed) return 0;
    struct desk_box o=d->clients[owner].frame, f=c->frame;
    *edge=(struct desk_box){f.x,o.y+DESK_TITLE<f.y ? o.y+DESK_TITLE : f.y,f.w,4};
    return 1;
}
/* fx-deskmotion2 (lead decision 2026-11-20): the shell's own windows (About,
 * Run, Shut Down, messages, Properties, Browse, ...) animate too; only the
 * "Shutting down..." status window, which replaces the whole session,
 * appears at once. */
static int animation_window(const struct desktop *d, const struct desk_client *c)
{
    return c->window && !c->minimized && c->internal!=DESK_INTERNAL_POWER && !desk_noactivate(c) &&
           (c->v3_style&3)!=DESK_V3_POPUP && desk_scene_visible(d,c);
}
/* fx-deskopen round 2: built-in windows and dialogs animate in
 * DESK_ANIM_DIALOG_NS (they are ready at once; the motion is their only
 * delay), programs in DESK_ANIM_NS. */
static int animation_dialog(const struct desk_client *c)
{
    return c->internal || c->owner_id || c->owned_sub ||
           (c->version==DESK_V3_VERSION && (c->v3_style&DESK_V3_DLGFRAME));
}
static void animation_shorten(struct desktop *d, const struct desk_client *c)
{
    if (d->animation.active && animation_dialog(c) && d->animation.duration>DESK_ANIM_DIALOG_NS) d->animation.duration=DESK_ANIM_DIALOG_NS;
    if (d->animation.active) d->animation.stats.duration_ns=d->animation.duration;
}
/* A sheet's motion (slide out of `edge`, or back into it): from and to are
 * the edge and its frame (the record's), its image its frame. */
static int animation_sheet_start(struct desktop *d, int i, struct desk_box edge, int out)
{
    struct desk_client *c=&d->clients[i];
    struct desk_box f=c->frame;
    return out ? animation_start_held(d,f,edge,DESK_ANIM_SHEET,desk_outer(c),0,0,i,f)
               : animation_start_held(d,edge,f,DESK_ANIM_SHEET,desk_outer(c),1,1,i,(struct desk_box){0,0,0,0});
}
/* fx-deskopen: an open moves with the window held off the screen (it
 * appears, complete, when the motion ends); a window whose hold is refused
 * appears at once. fx-animfluid round 2: the image grows out of the box its
 * launch was clicked on (the icon or the menu row under the pointer) when
 * the window's first frame comes within DESK_LAUNCH_SOURCE_NS of the click,
 * else out of its centre. */
#define DESK_LAUNCH_SOURCE_NS 5000000000ull
void desk_animate_open(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i]; struct desk_box edge;
    if (!animation_window(d,c)) return;
    struct desk_box from=animation_centre(c->frame);
    if (c->launch_source.w>0 && c->launch_source_ns && d->now_ns>=c->launch_source_ns &&
        d->now_ns-c->launch_source_ns<DESK_LAUNCH_SOURCE_NS) from=c->launch_source;
    c->launch_source=(struct desk_box){0,0,0,0}; c->launch_source_ns=0;
    if (animation_sheet(d,c,&edge)) animation_sheet_start(d,i,edge,0);
    else animation_start_held(d,from,c->frame,DESK_ANIM_OPEN,desk_outer(c),1,1,i,(struct desk_box){0,0,0,0});
    animation_shorten(d,c);
    if (d->animation.active) d->animation.client=i;
    /* The self-test's ordering check (AREATEST zoom_over_window): an opening
     * animation whose window was already on the screen. The hold keeps the
     * screen as it was, so this is the window's own earlier frame. */
    if (d->animation.active && c->partial) d->animation.stats.over_window=1;
    c->animated=d->animation.active;
}
/* fx-animfluid round 2: a close shrinks the window's image (as the screen
 * shows it) into its centre while what lies behind it is staged and
 * uncovered; it fades over the second half and is gone at the last frame. */
void desk_animate_close(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i]; struct desk_box edge;
    if (!animation_window(d,c)) return;
    if (!c->animated) {
        /* fx-animhw2 round 9 (F2): a window that appeared at once (no hold
         * for its open, animation_at_once) goes at once too. What it
         * uncovers is owed like the box of any change shown without its
         * motion, not composed in one frame (a 760x520 window: 47 ms).
         * Not when a hold already keeps the whole box off the screen (an
         * owned dialog hidden with its motion, then destroyed). */
        struct desk_box o=desk_outer(c), in; const struct desk_hold *h=&d->animation.hold;
        int held=h->active && desk_intersect(h->box,o,&in) && in.w==o.w && in.h==o.h;
        if (d->shell && d->now_ns && !held) {
            /* fx-animoff: with animations off as well, in Windows' order. */
            if (desk_animations_enabled(d)) desk_completion_owe(d,o);
            else desk_completion_owe_framed(d,o,DESK_OWE_EVERY_FRAME,i);
        }
        return;
    }
    if (animation_sheet(d,c,&edge)) animation_sheet_start(d,i,edge,1);
    else animation_start_held(d,c->frame,animation_centre(c->frame),DESK_ANIM_CLOSE,desk_outer(c),0,0,i,c->frame);
    animation_shorten(d,c);
}
/* fx-animfluid round 2: a launch the user clicked remembers where (the icon
 * or menu row under the pointer); the program's first window grows out of it
 * (desk_animate_open). Before that window exists there is no image to move,
 * and no outline is drawn (lead decision: no bands left): the feedback is the
 * AppStarting pointer, as on Windows 98. */
void desk_animate_launch(struct desktop *d, int i, struct desk_box source)
{
    if (i<0 || i>=DESK_CLIENTS || source.w<=0 || source.h<=0) return;
    d->clients[i].launch_source=source;
    d->clients[i].launch_source_ns=d->now_ns ? d->now_ns : 1;
}
/* A PLACE/resize during preparation invalidates both scene and texture
 * geometry. Rebuild under the extended hold before any visible playback. */
void desk_animation_reframe(struct desktop *d)
{
    int i=d->animation.client;
    struct desk_hold *h=&d->animation.hold;
    if (desk_anim3d_end) desk_anim3d_end(d);
    desk_hold_gpu_uncover(d); h->cpu_cover=h->prefill=0;
    d->animation.to=d->clients[i].frame;
    if (!desk_sprite_take(d,i,0)) { desk_animation_imageless(d); return; }
    int gpu=desk_anim3d_prepare && desk_anim3d_prepare(d,h->box,d->animation.to,d->animation.kind,i);
    if (gpu && !desk_hold_gpu_cover(d,i,d->animation.to)) {
        if (desk_anim3d_end) desk_anim3d_end(d);
        gpu=0;
    }
    if (desk_anim3d_start) desk_anim3d_start(d);
    d->animation.e_lo=0; d->animation.e_hi=4096;
    if (!animation_cap(d)) { desk_animation_imageless(d); return; }
    desk_sprite_prepare(d);
    animation_place(d,0);
    if (!gpu && !d->clients[i].internal && (d->animation.kind==DESK_ANIM_OPEN || d->animation.kind==DESK_ANIM_SHEET)) {
        if (d->animation.e_lo==0 && d->animation.e_hi==4096) (void)desk_hold_cpu_cover(d,i);
        else (void)desk_hold_prefill(d,i);
    }
    if (d->animation.kind==DESK_ANIM_OPEN) desk_hold_seed_prestage(d,i);
    d->animation.sprite.shown=(struct desk_box){0};
    d->animation.final_cpu=0;
}
/* The running motion turns towards `to` from where it is, over the rest of
 * its time (at least half an animation). */
void desk_animation_retarget(struct desktop *d, struct desk_box to)
{
    if (!d->animation.active || to.w<=0 || to.h<=0 || d->animation.sprite.slide) return;
    uint64_t age=d->now_ns>d->animation.started ? d->now_ns-d->animation.started : 0;
    uint64_t rest=d->animation.duration>age ? d->animation.duration-age : 0;
    if (rest<DESK_ANIM_NS/2) rest=DESK_ANIM_NS/2;
    d->animation.from=d->animation.box; d->animation.to=to;
    d->animation.started=d->now_ns; d->animation.duration=rest;
    d->animation.e_lo=0; d->animation.e_hi=4096;
    animation_place(d,0);
    desk_sprite_damage(d);
}
/* fx-deskopen: a launched native window that has drawn nothing for
 * DESK_OPEN_PLACEHOLDER_NS shows its complete placeholder (its frame and
 * the erased client area, as Windows 98 shows a window whose program has
 * not painted yet) instead of staying invisible. */
static void open_placeholders(struct desktop *d)
{
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d->clients[i];
        if (!desk_client_pending(c) || !c->window_ns) continue;
        uint64_t now=client_clock(d);
        if (now<c->window_ns || now-c->window_ns<DESK_OPEN_PLACEHOLDER_NS) continue;
        c->placeholder=1;
        desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
        desk_stack_damage(d);
    }
}
/* fx-hlreturn round 6: the end of a DESK_V3_PLACE_MODE hold (protocol.h):
 * the window enters the scene as any shown window. One line per hold for the
 * trial logs (a mode change, never per frame). */
static void mode_show_end(struct desktop *d, int i, const char *why)
{
    struct desk_client *c=&d->clients[i];
    if (!c->mode_show_until) return;
    uint64_t now=client_clock(d), since=c->mode_show_until-DESK_MODE_SHOW_NS;
    c->mode_show_until=0;
    desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
    desk_stack_damage(d);
    fprintf(stderr,"[desktop] mode-show pid=%u window=%u end=%s held_ms=%llu\n",(unsigned)c->pid,
        (unsigned)c->window_id,why,(unsigned long long)(now>since ? (now-since)/1000000ull : 0));
}
static void mode_show_end_app(struct desktop *d, uint32_t pid, const char *why)
{
    for (int k=0;k<DESK_CLIENTS;k++)
        if (d->clients[k].mode_show_until && d->clients[k].pid==pid) mode_show_end(d,k,why);
}
static void mode_show_expire(struct desktop *d)
{
    for (int i=0;i<DESK_CLIENTS;i++)
        if (d->clients[i].mode_show_until && client_clock(d)>=d->clients[i].mode_show_until)
            mode_show_end(d,i,"expired");
}
uint64_t desk_mode_show_deadline(const struct desktop *d)
{
    uint64_t next=UINT64_MAX;
    for (int i=0;i<DESK_CLIENTS;i++)
        if (d->clients[i].mode_show_until && d->clients[i].mode_show_until<next) next=d->clients[i].mode_show_until;
    return next;
}
/* fx-deskmotion2: the animation running now ends at once, as if its time
 * had passed (its image cleared, the held change composed with the next
 * frame); a screen captured for review shows the settled screen. */
void desk_animation_finish(struct desktop *d)
{
    /* Explicit finish is cancellation, including preparation. Backdating a
     * tick cannot cross its preparation/final-fence gates synchronously. */
    if (desk_anim3d_end) desk_anim3d_end(d);
    desk_sprite_damage_clear(d);
    desk_sprite_drop(d);
    d->animation.active=0; d->animation.count=0;
    if (d->animation.launch && d->animation.client>=0)
        d->clients[d->animation.client].zoom_end_ns=d->now_ns;
    d->animation.launch=0;
    d->animation.stats.closing=1;
    desk_hold_gpu_uncover(d);
    desk_hold_commit(d);
    d->animation.hold.preparing=0;
    desk_animation_boost(d);
}
/* fx-animsmooth: the compositor thread runs at the high level while a motion
 * or its hold runs (abi.h CIUKI_PRIORITY_FRAME, desktop.c frame_boost):
 * trial upd12p measured animation frames of 2-3 times their work beside the
 * program whose window had just opened, still starting, focused, at the
 * compositor's own level 9 (scheduler_priorities_test.c frame_boost_test).
 * Asked for DESK_FRAME_BOOST_MS at a time, again every DESK_FRAME_BOOST_EVERY_NS
 * while it runs, ended when it ends; a refusal (an older kernel, a desktop
 * that is not the session compositor) is not asked again. */
#define DESK_FRAME_BOOST_MS 50u
#define DESK_FRAME_BOOST_EVERY_NS 20000000ull
/* a motion's boost never outlasts this from its click (200 ms of motion, the
 * 250 ms bound of an end waiting for its slices, its last frames), nor runs
 * while another program leases the display (its frames are refused: a hold
 * could stay active) */
#define DESK_FRAME_BOOST_LIMIT_NS 600000000ull
/* fx-animprep (T23 upd12z boot 99: a Files open's turn took 206 ms, prep_us,
 * beside the program still starting at the compositor's level): the boost is
 * asked at the click, before the image, the hold and its staging, not only
 * from the first frame. A start that runs no motion leaves it to the next
 * turn's desk_animation_boost, which ends it. */
static void animation_boost_click(struct desktop *d, uint64_t click)
{
    if (!d->frame_boost || d->frame_boost_state<0 || (d->v3_lease_state && !d->v3_lease_composed)) return;
    if (d->frame_boost_ns && click>=d->frame_boost_ns && click-d->frame_boost_ns<DESK_FRAME_BOOST_EVERY_NS) return;
    int e=d->frame_boost(DESK_FRAME_BOOST_MS);
    if (e==-EPERM || e==-EINVAL || e==-ENOSYS) { d->frame_boost_state=-1; d->frame_boost_ns=0; return; }
    if (e) return;
    d->frame_boost_state=1; d->frame_boost_ns=click ? click : 1;
}
void desk_animation_boost(struct desktop *d)
{
    if (!d->frame_boost || d->frame_boost_state<0) return;
    uint64_t now=d->time_ns ? d->time_ns() : d->now_ns, click=d->animation.stats.click_ns;
    int bounded=click && now>click && now-click>DESK_FRAME_BOOST_LIMIT_NS;
    if ((d->animation.active || d->animation.hold.active) && (!d->v3_lease_state || d->v3_lease_composed) && !bounded) {
        if (d->frame_boost_ns && now>=d->frame_boost_ns && now-d->frame_boost_ns<DESK_FRAME_BOOST_EVERY_NS) { d->animation.stats.boosted=1; return; }
        int e=d->frame_boost(DESK_FRAME_BOOST_MS);
        if (e==-EPERM || e==-EINVAL || e==-ENOSYS) { d->frame_boost_state=-1; d->frame_boost_ns=0; return; }
        if (e) return;
        d->frame_boost_state=1; d->frame_boost_ns=now ? now : 1;
        d->animation.stats.boosted=1;
    } else if (d->frame_boost_ns) { (void)d->frame_boost(0); d->frame_boost_ns=0; }
}
/* Called every loop turn: the image follows the clock, so each presented
 * frame shows it where it is now (one position per refresh). */
void desk_animation_tick(struct desktop *d)
{
    desk_animation_boost(d);   /* fx-animsmooth */
    open_placeholders(d);
    mode_show_expire(d);   /* fx-hlreturn round 6 */
    if (!d->animation.active) return;
    /* A continuous repaint can invalidate preparation faster than slices
     * finish. Keep the existing motion+extension liveness bound: abandon
     * the decoration and use the exact-scene commit, never wait forever. */
    uint64_t click=d->animation.stats.click_ns;
    if ((d->animation.hold.preparing==1 || d->animation.hold.preparing==2) && click &&
        d->now_ns>click && d->now_ns-click>DESK_ANIM_NS+DESK_ANIM_EXTEND_NS) {
        if (desk_anim3d_end) desk_anim3d_end(d);
        desk_hold_gpu_uncover(d);
        desk_animation_imageless(d);
        d->animation.hold.preparing=0;
        d->animation.stats.prep_ns=d->now_ns-click;
        d->animation.started=d->now_ns-d->animation.duration;
    }
    if (d->animation.hold.preparing==3) {
        d->animation.hold.preparing=0;
        /* An opaque restore/maximise can start at the same rounded box.
         * Its first image still needs a redraw after the frozen scene. */
        if (d->animation.hold.at_end && desk_sprite_active(d)) desk_sprite_damage(d);
    } else if (d->animation.hold.preparing) return;
    /* fx-anim3d: the image waits at its start while the 3D engine's device
     * and textures load; a lost 3D path ends the motion now (the change goes
     * as a motion without an image: the hold commits once staged). */
    int gpu=desk_anim3d_tick ? desk_anim3d_tick(d) : 0;
    if (gpu==-2) desk_animation_imageless(d);
    else if (gpu<0) d->animation.started=d->now_ns>=d->animation.duration ? d->now_ns-d->animation.duration : 0;
    if (!d->animation.active) return;
    struct desk_sprite *s=&d->animation.sprite;
    uint64_t age=d->now_ns>=d->animation.started ? d->now_ns-d->animation.started : 0;
    /* fx-animhw: slices still to compose (each frame composes only what fits
     * in a refresh, compositor.c hold_fit): the image waits at its end for
     * them, at most DESK_ANIM_EXTEND_NS; then the rest is composed at once. */
    /* (A closing image's hold has its own gate, compositor.c sprite_hold_frame.) */
    if (age>=d->animation.duration && desk_hold_pending(d) && !d->animation.hold.sprite &&
        age<d->animation.duration+DESK_ANIM_EXTEND_NS) {
        d->animation.stats.extend_ns=age-d->animation.duration;
        age=d->animation.duration-1;
    }
    else if (age>=d->animation.duration) {
        /* fx-anim3d round 2: an opening motion the 3D engine carries first gets
         * its last frame, the whole window image drawn exact at its frame. */
        if (desk_anim3d_final && desk_anim3d_final(d)) return;
        /* fx-animsmooth: so does an open or a sheet whose held scene took its
         * image on the CPU path (desk_hold_cpu_cover): one frame of the image
         * at its frame, opaque, scale one, unless the last one was that. */
        /* (final_cpu: 1 placed, waiting for the frame that shows it; 2 shown,
         * compositor.c redraw_frame) */
        if (d->animation.hold.active && d->animation.hold.cpu_cover && d->animation.final_cpu==1) {
            /* waiting for the frame that shows it; frames refused that long
             * (a lease, a hidden console): end without it (3: the commit then
             * presents the whole box, compositor.c hold_commit) */
            if (age<d->animation.duration+DESK_ANIM_EXTEND_NS) return;
            d->animation.final_cpu=3;
        }
        if (d->animation.hold.active && d->animation.hold.cpu_cover && !d->animation.final_cpu) {   /* (3: ended without it) */
            struct desk_sprite *fs=&d->animation.sprite;
            /* (prev_box, prev_alpha: the place the last presented frame showed;
             * a later tick may have placed it without a frame) */
            struct desk_box to=d->animation.to, was=fs->prev_box;
            d->animation.final_cpu=2;
            if (fs->img && to.w==fs->img_w && to.h==fs->img_h &&
                (fs->prev_alpha<256 || was.x!=to.x || was.y!=to.y || was.w!=to.w || was.h!=to.h ||
                 d->animation.box.x!=to.x || d->animation.box.y!=to.y || d->animation.box.w!=to.w || d->animation.box.h!=to.h)) {
                d->animation.box=to; fs->alpha=256;
                desk_sprite_damage(d);
                d->animation.step++;
                d->animation.final_cpu=1;
                return;
            }
        }
        /* The image goes with this frame; an open's held window appears in it
         * (compositor.c hold_frame commits a hold whose motion ended). */
        if (desk_anim3d_motion_done) desk_anim3d_motion_done(d);   /* fx-uiperf round 3: before the image goes */
        desk_sprite_damage_clear(d);
        if (desk_anim3d_end) desk_anim3d_end(d);   /* fx-anim3d */
        d->animation.active=0; d->animation.count=0;
        /* A hold still active (a motion without an image: nothing to clear)
         * commits with the next frame: one pixel of present damage makes it due. */
        if (d->animation.hold.active) {
            struct desk_box b=d->animation.hold.box;
            desk_damage_add(&d->present_damage,(struct desk_box){b.x,b.y,1,1},d->width,d->height);
        }
        if (d->animation.launch && d->animation.client>=0) d->clients[d->animation.client].zoom_end_ns=d->now_ns;
        d->animation.launch=0;
        d->animation.stats.closing=1;   /* the next frame clears the image, then the record is ready */
        /* An imageless preparation fallback may have committed its hold
         * on the preceding frame. There is then no image or held change
         * left to damage, so no final redraw will mark its record ready. */
        if (!d->animation.hold.active && !s->img && d->animation.stats.frames)
            d->animation.stats.ready=1;
        return;
    }
    /* fx-uiperf round 2 (lead decision D1): a close or minimise starts at its
     * click from its snapshot and stages the scene behind it in its playback
     * frames; while its first refreshes would uncover what is not staged yet
     * (compositor.c desk_hold_first_wait), the image stays at its first place
     * and its clock waits, within DESK_ANIM_EXTEND_NS (the frames meanwhile
     * stage: desk_hold_pending keeps them due). Placed ahead instead, its new
     * place was damaged every refresh and composed again for nothing
     * (deskaccel animations minimise-656x477: 46k pixels and 3.5 ms a frame,
     * which the slice then lacked). */
    if (!s->prev_age && desk_hold_first_wait && desk_hold_first_wait(d)) {
        d->animation.started=d->now_ns;
        d->animation.stats.extend_ns+=age;
        if (age) d->animation.stats.held_frames++;
        return;
    }
    struct desk_box was=d->animation.box; int was_alpha=s->alpha;
    animation_place(d,age);
    d->animation.last_age=age;
    if (!memcmp(&was,&d->animation.box,sizeof(was)) && was_alpha==s->alpha) return;
    desk_sprite_damage(d);
    d->animation.step++;
}

/* The sleep decision runs after redraw, reporting and cache work. Damage
 * drained by that redraw does not mean an overdue motion sample is empty.
 * Sample first; only genuinely unchanged positions may skip elapsed slots.
 * Shared with the host replay so it exercises the production sleep policy. */
uint64_t desk_animation_wake(struct desktop *d, uint64_t now)
{
    if (d->animation.active && d->next_frame_ns<=now) {
        /* Retain the turn's timestamp: the compositor uses it to account
         * service work before a frame. Only the motion sample needs now. */
        uint64_t turn=d->now_ns;
        d->now_ns=now;
        desk_animation_tick(d);
        d->now_ns=turn;
        if (d->animation.active && !desk_frame_due(d,now)) {
            /* Integer geometry can stay unchanged near the easing curve's
             * endpoint. Skipping a whole refresh here missed its next
             * distinct pixel and left a ~30 ms displayed-motion gap on a
             * small open. Find the next change at the poll clock's 1 ms
             * resolution; animation_at is pure and each coordinate/alpha
             * follows the same monotonic path. At most 17 probes, no poll
             * loop or duplicate frame. The real end still runs its tick. */
            uint64_t next=now+DESK_FRAME_NS;
            uint64_t end=d->animation.started+d->animation.duration;
            if (end>now && end<next) next=end;
            for (uint64_t t=now+1000000ull;t<next;t+=1000000ull) {
                struct desk_box b; int alpha;
                animation_at(d,t>=d->animation.started ? t-d->animation.started : 0,&b,&alpha);
                if (memcmp(&b,&d->animation.box,sizeof(b)) || alpha!=d->animation.sprite.alpha) { next=t; break; }
            }
            d->next_frame_ns=next;
        }
    }
    return desk_frame_time(d,now);
}

/* fx-followups1: tooltip fades (docs/design/window-animations.md section 8).
 * A window flagged DESK_V3_TIP (a libdeskui tooltip pop-up, or a Win32
 * tooltips_class32 window without TTS_NOFADE) fades in over SH_TIP_FADE_NS
 * in SH_TIP_FADE_STEPS steps and out over SH_TIP_OUT_NS in SH_TIP_OUT_STEPS,
 * one step a refresh, under the shell tooltip's switch (Effects > "Animate
 * windows, menus and lists", never in Safe Mode). The blend is the
 * compositor's (a tooltip is a few thousand pixels: microseconds of CPU,
 * unlike a window); this file keeps the clocks. Fading out keeps the pixels
 * the tooltip showed, taken from the RAM frame when it goes (hidden or
 * closed), and blends them away over the new screen. */
#define DESK_TIP_GHOST_PX (256u*1024u)
void desk_tip_in(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i];
    c->tip_in_ns=0; c->tip_step=0;
    if (!c->window || c->internal || !(c->v3_style&DESK_V3_TIP) || !desk_tooltip_fades(d)) return;
    c->tip_in_ns=d->now_ns; c->tip_step=0;
}
void desk_tip_ghost_box(struct desktop *d, struct desk_box box)
{
    struct desk_box screen={0,0,(int32_t)d->width,(int32_t)d->height}, b;
    if (!d->pixels || !desk_tooltip_fades(d) || !desk_intersect(box,screen,&b) ||
        (uint64_t)b.w*(uint64_t)b.h>DESK_TIP_GHOST_PX) return;
    unsigned slot=0;
    for (unsigned k=0;k<DESK_TIP_GHOSTS;k++) {
        if (!d->tip_ghost[k].pixels) { slot=k; break; }
        if (d->tip_ghost[k].start_ns<d->tip_ghost[slot].start_ns) slot=k;
    }
    struct desk_tip_ghost *g=&d->tip_ghost[slot];
    if (g->pixels) { desk_damage_add(&d->damage,g->box,d->width,d->height); free(g->pixels); g->pixels=NULL; }
    uint32_t *copy=malloc((size_t)b.w*(size_t)b.h*4u);
    if (!copy) return;
    for (int y=0;y<b.h;y++) memcpy(copy+(size_t)y*(size_t)b.w,d->pixels+(size_t)(b.y+y)*d->width+(size_t)b.x,(size_t)b.w*4u);
    g->box=b; g->pixels=copy; g->start_ns=d->now_ns; g->step=0;
}
void desk_tip_out(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i];
    c->tip_in_ns=0;
    if (!c->window || c->internal || c->minimized || !(c->v3_style&DESK_V3_TIP)) return;
    desk_tip_ghost_box(d,desk_outer(c));
}
void desk_tip_tick(struct desktop *d)
{
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d->clients[i];
        if (!c->tip_in_ns) continue;
        unsigned step=desk_tip_in_step(d,c->tip_in_ns);
        if (step!=c->tip_step) { c->tip_step=step; if (c->window) desk_damage_add(&d->damage,desk_outer(c),d->width,d->height); }
        if (step>=SH_TIP_FADE_STEPS) c->tip_in_ns=0;   /* the damage above composes it opaque */
    }
    for (unsigned k=0;k<DESK_TIP_GHOSTS;k++) {
        struct desk_tip_ghost *g=&d->tip_ghost[k];
        if (!g->pixels) continue;
        unsigned step=desk_tip_out_step(d,g->start_ns);
        if (step==g->step) continue;
        g->step=step;
        desk_damage_add(&d->damage,g->box,d->width,d->height);
        if (step>=SH_TIP_OUT_STEPS) { free(g->pixels); g->pixels=NULL; }   /* the damage above composes the new screen */
    }
}
uint64_t desk_tip_deadline(const struct desktop *d)
{
    uint64_t next=0;
    for (int i=0;i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i];
        if (!c->tip_in_ns) continue;
        uint64_t step=SH_TIP_FADE_NS/SH_TIP_FADE_STEPS, age=d->now_ns>c->tip_in_ns ? d->now_ns-c->tip_in_ns : 0;
        uint64_t at=c->tip_in_ns+(age/step+1)*step;
        if (!next || at<next) next=at;
    }
    for (unsigned k=0;k<DESK_TIP_GHOSTS;k++) {
        const struct desk_tip_ghost *g=&d->tip_ghost[k];
        if (!g->pixels) continue;
        uint64_t step=SH_TIP_OUT_NS/SH_TIP_OUT_STEPS, age=d->now_ns>g->start_ns ? d->now_ns-g->start_ns : 0;
        uint64_t at=g->start_ns+(age/step+1)*step;
        if (!next || at<next) next=at;
    }
    return next;
}
void desk_display_start_recover(struct desktop *d)
{
    d->display_start_mode=0;
    if (d->safe_mode) return;
    d->sh.cfg.display_mode=d->display_mode;
    d->sh.want_save=1;
    char text[256];
    snprintf(text,sizeof(text),_("CiukiOS could not use your saved display settings.\nThe desktop is using %ux%u.\nChoose a different mode in Display Properties if needed."),d->width,d->height);
    desk_shell_notice(d,_("Display Settings"),text,0);
}
/* A completed frame acknowledges scanout, never a preference change. Games,
 * DOS returns and watchdog rollbacks all deliver the same notification.
 * Display Properties owns the confirmed preference's durable save. */
int desk_display_frame_commit(struct desktop *d, int redraw)
{
    if (redraw || !d->display_pending || d->display_pending != d->display_mode || d->damage.count) return 0;
    uint16_t mode=d->display_pending;
    d->display_pending = 0;
    if (d->display_start_mode) {
        /* fx-m64true: a default the kernel replaced by its fallback is no
         * saved choice to recover (nothing to save, no notice). */
        /* fx-m64true round 2: the default's test outcome, for its record. */
        if (d->display_start_default) d->display_default_outcome=(int8_t)(mode==d->display_start_mode ? 1 : -1);
        if (mode!=d->display_start_mode && !d->display_start_default) desk_display_start_recover(d);
        else d->display_start_mode=0;
        d->display_start_default=0;
    }
    if (d->display_reply_mode && d->display_reply_preview) return DESK_DISPLAY_PREVIEW_FRAME;
    return DESK_DISPLAY_COMPLETE_FRAME;
}
void desk_mixer_reply(struct desktop *d,int result)
{
    if(!d->mixer_reply_active) return;
    int i=d->mixer_reply_client;
    if(i>=0 && i<DESK_CLIENTS && d->clients[i].channel>=0 && d->clients[i].pid==d->mixer_reply_pid) {
        struct ciuki_message m; desk_message(&m,DESK_TASK_RESULT,16);
        desk_put32(m.data+4,d->mixer_reply_serial); desk_put32(m.data+8,d->mixer_reply_request);
        desk_put32(m.data+12,(uint32_t)result); desk_queue(d,i,&m);
    }
    d->mixer_reply_active=0;
}
void desk_display_reply(struct desktop *d, int result)
{
    if (!d->display_reply_mode) return;
    int i=d->display_reply_client;
    if (i>=0 && i<DESK_CLIENTS && d->clients[i].channel>=0 && d->clients[i].pid==d->display_reply_pid) {
        struct ciuki_message m; desk_message(&m,DESK_TASK_RESULT,16);
        desk_put32(m.data+4,d->display_reply_serial); desk_put32(m.data+8,DESK_SETTINGS);
        desk_put32(m.data+12,(uint32_t)result); desk_queue(d,i,&m);
    }
    d->display_reply_mode=0; d->display_reply_preview=0;
}

/* Called only after allocating the new screen surface. Client surfaces stay
 * attached until their CONFIGURE/DAMAGE handshake replaces them. */
void desk_display_relayout(struct desktop *d, uint32_t width, uint32_t height)
{
    desk_render_release(d);
    if (d->display_recovery_state==CIUKI_DISPLAY_RECOVERY_SAFE && d->width && d->height) {
        for (unsigned i=0;i<DESK_CLIENTS;i++) {
            struct desk_client *c=&d->clients[i];
            if (!c->window || c->internal) continue;
            c->frame.x=(int32_t)((int64_t)c->frame.x*width/d->width);
            c->frame.y=(int32_t)((int64_t)c->frame.y*height/d->height);
            if (c->resizable) {
                c->frame.w=(int32_t)((int64_t)c->frame.w*width/d->width);
                c->frame.h=(int32_t)((int64_t)c->frame.h*height/d->height);
            }
        }
    }
    d->width = width; d->height = height;
    d->drag = -1; d->resize_edges = 0; d->geometry_outline=0;
    d->title_hot = d->title_down = 0;
    if (d->mouse_x >= (int32_t)width) d->mouse_x = (int32_t)width - 1;
    if (d->mouse_y >= (int32_t)height) d->mouse_y = (int32_t)height - 1;
    struct desk_box area=desk_work_area(d);
    int32_t work=area.h;
    for (int i = 0; i < DESK_CLIENTS; i++) {
        struct desk_client *c = &d->clients[i];
        if (!c->window) continue;
        if (c->collapsed && c->resizable) desk_collapse(d, i);
        if (c->resizable && !c->internal) {
            struct desk_box f = c->frame;
            /* Size against the new work area, not the old window position:
             * desk_resize clamps sizes using the requested origin. */
            if (c->zoomed) { f.x=area.x;f.y=area.y; }
            if (c->zoomed || f.w>area.w) f.w=area.w;
            if (c->zoomed || f.h > work) f.h = work;
            uint32_t serial = c->resize_serial;
            desk_resize(d, i, f);
            /* The display geometry changed even if this client's size did
             * not. Issue a fresh serial, allowing the client to re-layout. */
            if (serial == c->resize_serial) {
                if (!++c->resize_serial) ++c->resize_serial;
                configure(d, i, 0);
            }
        }
        desk_move(d, i, c->zoomed ? area.x : c->frame.x, c->zoomed ? area.y : c->frame.y);
        int32_t max_x = (int32_t)width - c->restore.w, max_y = (int32_t)height - c->restore.h - (d->shell ? DESK_TASKBAR_H : 0);
        if (max_x < 0) max_x = 0;
        if (max_y < DESK_TOPBAR) max_y = DESK_TOPBAR;
        if (c->restore.x > max_x) c->restore.x = max_x;
        if (c->restore.y > max_y) c->restore.y = max_y;
    }
    d->sh.wall_valid = 0;
    if (d->shell) desk_shell_apply(d);
    d->damage.count = 0;
    desk_damage_add(&d->damage, (struct desk_box){0, 0, (int32_t)width, (int32_t)height}, width, height);
}

/* fx-hlquit round 2: a temporary display mode resizes only the desktop's
 * drawing surface. Windows: "if you say that the change is temporary, then
 * the window manager and Explorer won't reposition anything" (R. Chen, "What
 * does it mean when a display change is temporary?", 2008-01-04); a program's
 * ChangeDisplaySettings without CDS_UPDATEREGISTRY (CDS_FULLSCREEN) or a
 * DirectDraw exclusive SetDisplayMode is such a change, and the windows of
 * the session are where they were when the program restores the mode. Before
 * this, a dialog composed over Half-Life's 640x480 lease shrank and moved
 * every session window into 640x480 for good (desk_display_relayout). The
 * windows outside the smaller surface are clipped by the composition; the
 * holder's own windows are placed in the leased coordinates by its USER. */
int desk_display_temporary(const struct desktop *d)
{
    return d->v3_lease_state!=0 || d->sh.lowres.memory.fullscreen;
}
static void display_surface_resize(struct desktop *d, uint32_t width, uint32_t height)
{
    desk_render_release(d);
    d->width=width; d->height=height;
    d->drag=-1; d->resize_edges=0; d->geometry_outline=0;
    d->title_hot=d->title_down=0;
    if (d->mouse_x>=(int32_t)width) d->mouse_x=(int32_t)width-1;
    if (d->mouse_y>=(int32_t)height) d->mouse_y=(int32_t)height-1;
    d->sh.wall_valid=0; d->sh.background_valid=0;
    d->damage.count=0;
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int32_t)width,(int32_t)height},width,height);
}
int desk_display_resize(struct desktop *d, uint32_t width, uint32_t height, int temporary)
{
    if (d->layout_w && d->layout_h) {
        if (width==d->layout_w && height==d->layout_h) {
            /* The session's own size is back: its layout was never changed. */
            d->layout_w=d->layout_h=0;
            display_surface_resize(d,width,height);
            return DESK_DISPLAY_RESTORED;
        }
        if (temporary) { display_surface_resize(d,width,height); return DESK_DISPLAY_TEMPORARY; }
        /* A permanent change while a temporary mode was in force (the
         * program's mode ended in another one, a rollback): lay out from the
         * size the geometry was made for. */
        d->width=d->layout_w; d->height=d->layout_h; d->layout_w=d->layout_h=0;
        desk_display_relayout(d,width,height);
        return DESK_DISPLAY_RELAID;
    }
    if (temporary && d->width && d->height && (width!=d->width || height!=d->height)) {
        d->layout_w=d->width; d->layout_h=d->height;
        display_surface_resize(d,width,height);
        return DESK_DISPLAY_TEMPORARY;
    }
    desk_display_relayout(d,width,height);
    return DESK_DISPLAY_RELAID;
}

void desk_zoom(struct desktop *d, int i)
{
    if (i < 0 || i >= DESK_CLIENTS || !d->clients[i].window) return;
    struct desk_client *c = &d->clients[i];
    if (!c->resizable && c->dosbox && c->minor==DESK_PLACEMENT_MINOR && !c->internal && desk_modal_target(d,i)==i) {
        struct desk_box normal=c->zoomed ? c->restore : c->frame, work=desk_work_area(d);
        c->zoomed=!c->zoomed; c->restore=normal;
        desk_move(d,i,c->zoomed ? work.x : normal.x,c->zoomed ? work.y : normal.y);
        configure(d,i,1); return;
    }
    if (!c->resizable || c->internal || desk_modal_target(d,i)!=i) return;
    if (c->collapsed) desk_collapse(d, i);
    struct desk_box f;
    if (c->zoomed) f = c->restore;
    else {
        c->restore = c->frame;
        f = desk_work_area(d);
    }
    struct desk_box old=c->frame, before=desk_outer(c);
    c->zoomed = !c->zoomed; desk_resize(d, i, f);
    /* fx-resize round 2 (review F6): a window that already fills the work
     * area (or whose maximum track size clamps the maximised frame to its
     * current one) keeps its frame, so desk_resize sent nothing. Windows
     * still sends WM_SIZE with SIZE_MAXIMIZED or SIZE_RESTORED then (Wine 10.0
     * dlls/win32u/window.c:4492 window_min_maximize sets SWP_STATECHANGED, and
     * defwnd.c:499 handle_window_pos_changed sends WM_SIZE for it even with
     * SWP_NOCLIENTSIZE); propose the same size with the new state so the
     * program learns it. */
    if (!memcmp(&old, &c->frame, sizeof(old)) && (c->minor || c->version==DESK_V3_VERSION)) {
        if (!++c->resize_serial) ++c->resize_serial;
        if (c->v3_sizemove) c->sm_proposals++;
        configure(d, i, 0);
    }
    /* fx-deskopen: the screen keeps the window as it was until the bands
     * reach the new frame; then it shows the window at its new size at once. */
    struct desk_box after=desk_outer(c), both;
    both.x=before.x<after.x ? before.x : after.x; both.y=before.y<after.y ? before.y : after.y;
    both.w=(before.x+before.w>after.x+after.w ? before.x+before.w : after.x+after.w)-both.x;
    both.h=(before.y+before.h>after.y+after.h ? before.y+before.h : after.y+after.h)-both.y;
    animation_start_held(d,old,c->frame,c->zoomed ? DESK_ANIM_MAXIMISE : DESK_ANIM_RESTORE,both,1,1,i,old);
}
void desk_move(struct desktop *d, int i, int32_t x, int32_t y)
{
    struct desk_client *c = &d->clients[i];
    int32_t max_x = (int32_t)d->width - c->frame.w;
    struct desk_box work=desk_work_area(d);
    int32_t max_y=work.y+work.h-c->frame.h;
    if (max_x < 0) max_x = 0;
    if (max_y < DESK_TOPBAR) max_y = DESK_TOPBAR;
    if (x < 0) x = 0;
    if (x > max_x) x = max_x;
    if (y < DESK_TOPBAR) y = DESK_TOPBAR;
    if (y > max_y) y = max_y;
    if (c->frame.x == x && c->frame.y == y) return;
    if (d->shell_test && d->shell_stage == 3 && c->pid == d->shell_pid && d->drag == i)
        d->shell_stage = 4;
    struct desk_box old = desk_outer(c), frame = c->frame;
    int continuing=d->copy_pending && d->copy_client==i &&
        d->copy_rect.width==(uint32_t)frame.w && d->copy_rect.height==(uint32_t)(frame.h-desk_theme->radius);
    /* fx-2: damage recorded at the intermediate position (a client update,
     * a caption) changed what the planned copy would carry from the
     * original source, and the redraw can only exclude it at the source or
     * the final destination. Recompose this move instead of copying. */
    /* fx-26: only damage inside the carried rectangle at the intermediate
     * position can change what the copy carries (the compositor clips the
     * copy to the window's opaque visible region). Damage of a window below
     * that merely touches the moving window's shadow ring, a DOS window
     * playing under the dragged one, cancelled the copy on every motion
     * and recomposed both outer boxes in software (T23 model: 34-71 ms
     * frames for an 800x560 drag). */
    struct desk_box carried={frame.x,frame.y+desk_theme->radius,frame.w,frame.h-desk_theme->radius};
    /* fx-animhw2 round 8: pending damage that is only completion debt (rows
     * an interrupted motion still owes, compositor.c completion_owed) and
     * was there when the copy was planned is no change of the window: the
     * screen shows those rows as they were, the copy carries them and the
     * debt goes with them (compositor.c completion_copy_share). Counting
     * it gave up the copy at the second motion of every refresh of a
     * window dragged over its own debt, and composed the window whole at
     * both places. Damage added since the copy was planned stays a
     * change, on owed rows too: a program's repaint at the intermediate
     * place is not where the copy's source is owed. */
    /* fx-animoff: nor is damage that was there when the copy was planned:
     * the first move accepted it (`clean` below) and the compositor cuts
     * it out of the copy at the destination and at its translated source
     * with the final rectangle (compositor.c copy_cut), wherever the
     * window ends. Only damage added since the plan is at an intermediate
     * place. A program's 33-row repaint before a drag's two moves in one
     * refresh composed the window at both places (34,771 us). */
    for (unsigned k=0;continuing && k<d->damage.count;k++) {
        struct desk_box touched;
        if (desk_intersect(d->damage.boxes[k],carried,&touched) && desk_copy_changed(d,touched)) continuing=0;
    }
    /* fx-deskurgent: a new copy no longer needs a clean source. Damage inside
     * the carried rectangle at the position this move starts from (a picture
     * or thumbnail being decoded, a spinner, an animated GIF) is exact for
     * this copy: the compositor cuts it, and the same box shifted by the move
     * (region_cut in desk_redraw), out of the copy and composes those pixels
     * from the clients, as Windows 98 BitBlts the window and repaints only
     * the invalid part (SetWindowPos without SWP_NOCOPYBITS). Requiring a
     * clean source made every motion of a window that keeps repainting
     * (Files thumbnails, a picture viewer) a software recomposition of both
     * outer boxes: 1.62 Mpx instead of 0.25 Mpx for ten motions of a
     * 460x320 window (docs/validation/fx-deskurgent.md). A move that
     * continues a copy planned earlier in the frame keeps the old rule
     * above: damage at an intermediate position cannot be mapped back to
     * the original source. */
    /* ... as long as the copy still saves work: when the damage covers more than half of
     * the carried rectangle (a playing video, a full repaint) the copy plus the cut pieces cost
     * more than composing the window, and the old rule applies (the DOS video window of
     * accel_test uploads twice the pixels otherwise). The damage list is disjoint boxes. */
    int clean=1;
    if (!continuing) {
        uint64_t dirty_px=0;
        for (unsigned k=0;k<d->damage.count;k++) {
            struct desk_box touched;
            if (desk_intersect(d->damage.boxes[k],carried,&touched))
                dirty_px+=(uint64_t)touched.w*(uint64_t)touched.h-desk_completion_owed_px(d,touched);   /* round 8: debt is not a change */
        }
        clean=dirty_px*2<=(uint64_t)carried.w*(uint64_t)carried.h;
    }
    /* fx-deskaccel round 5 (T23 5aa45cc4: dragging About recomposed and uploaded the whole
     * window every motion, 56 MB in 3.8 s, moves=0): a built-in window (About, Run, messages,
     * Shut Down, ...) is carried like a program window. desk_internal_paint fills its content
     * opaque and draws it, like its frame, relative to the frame only, and every state change
     * damages it (docs/design/desktop-rendering-architecture.md row 17), so the pixels already
     * on screen are exactly what a repaint at the new position would draw (Windows 98
     * SetWindowPos BitBlts the window's own bits without SWP_NOCOPYBITS).
     * fx-deskmotion: a running animation no longer turns the copy off: its
     * bands are copy occluders (compositor.c copy_occluders), so a window
     * dragged meanwhile still moves by engine copy. */
    int copy = d->frame_valid && !d->present_damage.count && (continuing || (!d->copy_pending && clean)) && !d->power.state && !d->geometry_outline &&
        !c->collapsed && desk_scene_visible(d,c) && c->order>0;

    if (frame.x < 0 || frame.y < 0 || frame.x+frame.w > (int32_t)d->width ||
        frame.y+frame.h > (int32_t)d->height) copy=0;
    /* The compositor clips the copy against both the old and new visible
     * regions. A higher window no longer disables the entire BitBlt. */
    if (d->copy_pending && !copy) {
        for (unsigned k=0;k<d->move_damage.count;k++) desk_hold_release(d,d->move_damage.boxes[k]);   /* fx-deskopen round 2 */
        for (unsigned k=0;k<d->move_damage.count;k++)
            desk_damage_add(&d->damage,d->move_damage.boxes[k],d->width,d->height);
        d->move_damage.count=0; d->copy_pending=0;
        desk_damage_add(&d->damage,frame,d->width,d->height);
    }
    c->frame.x = x; c->frame.y = y;
    if (c->v3_sizemove) c->sm_proposals++;   /* fx-w32resize */
    desk_track_sources(d);
    if (c->version==DESK_V3_VERSION) v3_configure(d,i);
    else if (c->minor==DESK_PLACEMENT_MINOR) configure(d,i,1);
    if (copy) {
        if (continuing) { d->copy_rect.dst_x=x; d->copy_rect.dst_y=y+desk_theme->radius; }
        else {
            d->copy_rect=(struct ciuki_rect){frame.x,frame.y+desk_theme->radius,x,y+desk_theme->radius,(uint32_t)frame.w,(uint32_t)(frame.h-desk_theme->radius)};
            desk_copy_planned(d);   /* fx-animhw2 round 8: damage from now on is a change at an intermediate place */
        }
        d->copy_pending=1; d->copy_client=i;
    }
    /* fx-animoff: a window the scene does not show (launched and waiting
     * for its first frame, minimised, hidden) changes no pixel when it
     * moves. desk_scene_reconcile damages its outer box when it appears
     * and the place it was shown at when it disappeared. CREATE_WINDOW's
     * move to the cascade place damaged both boxes of a window nobody had
     * seen: 49,000 px composed with the next frame for nothing. */
    if (!copy && !desk_scene_visible(d,c)) return;
    struct desk_damage *damage=copy ? &d->move_damage : &d->damage;
    /* Drop intermediate move footprints: RAM/scanout still hold the original. */
    if (copy && continuing) {
        /* Reconstruct the original outer box from the retained source. */
        old=desk_outer(c);
        old.x+=d->copy_rect.src_x-c->frame.x;
        old.y+=d->copy_rect.src_y-desk_theme->radius-c->frame.y;
        damage->count=0;
    }
    /* fx-deskopen round 2: a recomposed move across a closing window's box
     * releases its places there (compositor.c desk_hold_release); a copy is
     * released by the frame that carries it (hold_frame). */
    if (!copy) { desk_hold_release(d,old); desk_hold_release(d,desk_outer(c)); }
    desk_damage_add(damage,old,d->width,d->height);
    desk_damage_add(damage,desk_outer(c),d->width,d->height);
}
static void close_attachments(struct desktop *d, const struct ciuki_message *m, int keep)
{
    for (unsigned k = 0; k < m->fd_count && k < 4; k++)
        if (m->fds[k] >= 0 && m->fds[k] != keep) d->ops.close(m->fds[k]);
}
/* fx-bc-w32q round 4: the desktop reads a window's surface through its
 * mapping, which holds its own reference to the surface (kernel surface.c:
 * "descriptions and mappings own separate refs"), so the descriptor is
 * closed once mapped. Only a DOS window keeps it: the compositor presents
 * that surface directly (compositor.c direct_present). The client table
 * then holds about one descriptor per program, not two per window. */
static int adopt_surface(struct desktop *d, const struct desk_client *c, int fd)
{
    if (c->dosbox) return fd;
    d->ops.close(fd);
    return -1;
}
static void release_surface(struct desktop *d, int fd)
{
    if (fd>=0) d->ops.close(fd);
}
static int replace_client_surface(struct desktop *d,int i,const struct ciuki_message *m,
    const struct ciuki_surface_info *info,uint32_t serial)
{
    struct desk_client *c=&d->clients[i];
    void *pixels=d->ops.map(m->fds[0],PROT_READ);
    if (!pixels || pixels==MAP_FAILED) { close_attachments(d,m,-1);desk_drop_client(d,i);return -1; }
    desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
    desk_trace_unmap(d,(void *)c->pixels,c->info.allocation_bytes);release_surface(d,c->surface);
    c->pixels=pixels;c->surface=adopt_surface(d,c,m->fds[0]);c->info=*info;c->applied_serial=serial;
    c->gfx_box=(struct desk_box){0};c->gfx_width=c->gfx_height=0;
    configure(d,i,1);return 0;
}
/* fx-15: surface coordinates to screen coordinates. A pending resize
 * stretches the retained backing across the whole well (compositor.c
 * client_rows, nearest sampling): damage is mapped through that ratio and
 * rounded outwards, so every texel's stretched copy is repainted. */
static struct desk_box surface_damage(const struct desk_client *c, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    struct desk_box b=desk_content(c);
    if (!c->info.width || !c->info.height || b.w<=0 || b.h<=0) return (struct desk_box){0,0,0,0};
    uint64_t sw=c->info.width, sh=c->info.height, dw=(uint64_t)b.w, dh=(uint64_t)b.h;
    uint64_t left=(uint64_t)x*dw/sw, top=(uint64_t)y*dh/sh;
    uint64_t right=(((uint64_t)x+w)*dw+sw-1)/sw, bottom=(((uint64_t)y+h)*dh+sh-1)/sh;
    return (struct desk_box){b.x+(int32_t)left,b.y+(int32_t)top,(int32_t)(right-left),(int32_t)(bottom-top)};
}
static uint64_t client_clock(struct desktop *d) { return d->time_ns ? d->time_ns() : d->now_ns; }
/* fx-area-selftest, fx-areafix1: every frame a window shows, for AREATEST
 * WINDOW; a caret blink (caret_damage.h) is counted apart from a repaint. */
static void client_damage_record(struct desktop *d,struct desk_client *c,int caret)
{
    uint64_t now=client_clock(d);
    c->last_damage_ns=now; c->damages++;
    if (caret) c->caret_damages++; else c->content_damage_ns=now;
}
static int client_caret_damage(struct desktop *d,struct desk_client *c,int32_t x,int32_t y,uint32_t w,uint32_t h)
{
    if (w>(uint32_t)INT32_MAX || h>(uint32_t)INT32_MAX) return 0;
    return desk_caret_damage(&c->caret_track,x,y,(int32_t)w,(int32_t)h,client_clock(d));
}
static void client_frame_ready(struct desktop *d,struct desk_client *c)
{
    /* fx-bc-ux1 (WM-22): the erased client area gives way to the whole first frame.
     * fx-deskopen: a window kept out of the scene until now appears whole. */
    if (desk_client_pending(c)) desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
    else if (desk_client_erased(c)) desk_damage_add(&d->damage,desk_content(c),d->width,d->height);
    if (c->awaiting_frame) {
        c->damage_ns=client_clock(d);
        if (d->workload_trace) desk_trace_paint(d,(int)(c-d->clients));
        c->launch_frame_pending=1;
        c->awaiting_frame=0;
        int i=(int)(c-d->clients);
        /* fx-deskopen: one zoom per open. A launch zoom still running turns
         * to this window and shows it when it arrives; one that has ended
         * already was the feedback, so the window appears at once. A window
         * already on the screen as its placeholder (or a Win32 window shown
         * before its first frame) gets its content in one frame, no zoom. */
        if (c->placeholder || c->partial) c->animated=1;
        else desk_animate_open(d,i);   /* fx-animfluid: out of the clicked icon (desk_animate_launch) */
        if (d->launch_mark) d->launch_mark(CIUKI_LAUNCH_DAMAGE,c->pid,0);
    }
    c->awaiting_frame=0;
    client_damage_record(d,c,c->damage_caret); c->damage_caret=0;   /* fx-area-selftest: AREATEST WINDOW */
}
void desk_gfx_complete(struct desktop *d, int i, int result, uint64_t completed, uint64_t next)
{
    struct desk_client *c=&d->clients[i];
    if (!c->gfx_pending) return;
    if (c->gfx_reply_pending) { result=c->gfx_result;completed=c->gfx_completed_ns;next=c->gfx_next_ns; }
    if (c->tx_count==DESK_TX_MAX) {
        c->gfx_reply_pending=1;c->gfx_result=result;c->gfx_completed_ns=completed;c->gfx_next_ns=next;
        return;
    }
    struct ciuki_message reply; desk_message(&reply,DESK_GFX_PRESENTED,c->gfx_timing ? 64 : 32);
    desk_put32(reply.data+4,c->gfx_serial); desk_put32(reply.data+8,(uint32_t)result);
    desk_put32(reply.data+12,(uint32_t)completed); desk_put32(reply.data+16,(uint32_t)(completed>>32));
    if (next<completed) next=completed;
    desk_put32(reply.data+20,(uint32_t)next); desk_put32(reply.data+24,(uint32_t)(next>>32));
    if (c->gfx_timing) {
        uint64_t values[4]={c->gfx_stats.convert_ns,c->gfx_stats.copy_ns,c->gfx_stats.slot_ns,DESK_FRAME_NS};
        for (unsigned k=0;k<4;k++) {
            desk_put32(reply.data+32+k*8,(uint32_t)values[k]);
            desk_put32(reply.data+36+k*8,(uint32_t)(values[k]>>32));
        }
        if (!result) d->gfx_sample=c->gfx_stats;
    }
    desk_queue(d,i,&reply); c->gfx_pending=c->gfx_reply_pending=0;
}
static void input_state(struct desktop *, int, uint32_t);
static int input_setting(struct desktop *, int, const struct desk_packet *);
static void owned_receive(struct desktop *, int, const struct ciuki_message *);
static struct { unsigned holder, others, inputs, ops[256]; } lease_cost;
static void lease_message(const struct desktop *d, int i, const struct ciuki_message *m)
{
    if (!d->v3_lease_state || !m->length) return;
    if (d->clients[i].pid==d->v3_lease_pid) {
        lease_cost.holder++;
        if (m->length>=2) lease_cost.ops[m->data[1]]++;
    } else lease_cost.others++;
}
void desk_lease_input(const struct desktop *d) { if (d->v3_lease_state) lease_cost.inputs++; }
struct desk_lease_turns desk_lease_turns;
int desk_lease_record_line(char *line, size_t size, uint64_t window_ns, const char *route)
{
    int n=0;
    struct desk_lease_turns t=desk_lease_turns;
    if (lease_cost.holder || lease_cost.others || lease_cost.inputs || t.turns) {
        unsigned top[3]={0,0,0};
        for (unsigned op=1;op<256;op++) for (unsigned k=0;k<3;k++)
            if (lease_cost.ops[op]>lease_cost.ops[top[k]]) { for (unsigned j=2;j>k;j--) top[j]=top[j-1]; top[k]=op; break; }
        /* fx-hlplay: route= the fx-dinputdirect mouse route's state ("armed",
         * or the first condition that keeps it off, or the kernel's refusal). */
        n=snprintf(line,size,"[desktop] lease window_ms=%llu holder_msgs=%u others=%u inputs=%u top=%u:%u,%u:%u,%u:%u route=%s\n",
            (unsigned long long)(window_ns/1000000ull),lease_cost.holder,lease_cost.others,lease_cost.inputs,
            top[0],lease_cost.ops[top[0]],top[1],lease_cost.ops[top[1]],top[2],lease_cost.ops[top[2]],
            route ? route : "-");
        /* fx-scperf round 3: the desktop's own turns of the same sample. */
        if (n>0 && (size_t)n<size && line[n-1]=='\n') {
            int m=snprintf(line+n-1,size-(size_t)(n-1)," turns=%u busy_us=%llu wakes=input:%u,ipc:%u,timer:%u,other:%u "
                "receives=%u skipped=%u renders_skipped=%u\n",t.turns,(unsigned long long)(t.busy_ns/1000ull),
                t.wake_input,t.wake_ipc,t.wake_timer,t.wake_other,t.receives,t.skipped,t.renders_skipped);
            n=m>0 && (size_t)m<size-(size_t)(n-1) ? n-1+m : n;
        }
        /* fx-q3fps30: the "other" wakes by their source, when the buffer has room. */
        if (t.wake_other && n>0 && (size_t)n<size) {
            int m=snprintf(line+n,size-(size_t)n,"[desktop] lease-wakes window_ms=%llu completion=%u mixer=%u media=%u listen=%u "
                "spool=%u session=%u net=%u links=%u misc=%u\n",(unsigned long long)(window_ns/1000000ull),
                t.other[DESK_LEASE_WAKE_COMPLETION],t.other[DESK_LEASE_WAKE_MIXER],t.other[DESK_LEASE_WAKE_MEDIA],
                t.other[DESK_LEASE_WAKE_LISTEN],t.other[DESK_LEASE_WAKE_SPOOL],t.other[DESK_LEASE_WAKE_SESSION],
                t.other[DESK_LEASE_WAKE_NET],t.other[DESK_LEASE_WAKE_LINKS],t.other[DESK_LEASE_WAKE_MISC]);
            if (m>0 && (size_t)m<size-(size_t)n) n+=m; else line[n]=0;
        }
    }
    memset(&lease_cost,0,sizeof(lease_cost));
    memset(&desk_lease_turns,0,sizeof(desk_lease_turns));
    return n>0 && (size_t)n<size ? n : 0;
}
void desk_receive(struct desktop *d, int i, const struct ciuki_message *m)
{
    if (d->workload_trace && (!m->length || m->data[0]!=DESK_V3_VERSION)) desk_trace_request(d,i,m);
    if (m->length && m->data[0]==DESK_V3_VERSION) { (void)desk_v3_receive(d,i,m); return; }
    lease_message(d,i,m);
    struct desk_client *c = &d->clients[i];
    if (c->version==DESK_V3_VERSION) { close_attachments(d,m,-1); desk_drop_client(d,i); return; }
    /* fx-owned-dialogs: header byte 3 names an owned window of this connection. */
    if (m->length>=4 && m->data[3] && !c->owned_sub) { owned_receive(d,i,m); return; }
    struct desk_packet p;
    struct ciuki_surface_info s = c->info;
    int create = m->length >= 4 && (m->data[1] == DESK_CREATE_WINDOW || m->data[1] == DESK_DAMAGE || m->data[1]==DESK_GFX_FRAME) && m->fd_count == 1;
    int info_ok = !create || !d->ops.info(m->fds[0], &s);
    uint32_t swap= (m->length==68 || m->length==84) && m->data[1]==DESK_GFX_FRAME ? desk_get32(m->data+64) :
        m->length==24 && m->data[1]==DESK_DAMAGE ? desk_get32(m->data+20) : 0;
    if (c->channel < 0 || !info_ok || !desk_parse(m, 1, &s, &p) || p.owned!=c->owned_sub ||
        !m->sender_pid || (c->pid && c->pid != m->sender_pid) ||
        (c->hello && (c->version != m->data[0] || c->minor != m->data[2])) ||
        (!c->hello && p.opcode != DESK_HELLO) ||
        (c->hello && p.opcode == DESK_HELLO) ||
        (p.opcode == DESK_CREATE_WINDOW && c->window) ||
        ((p.opcode == DESK_DAMAGE || p.opcode == DESK_MOVE || p.opcode == DESK_CLOSE || p.opcode == DESK_SET_TITLE || p.opcode==DESK_SET_CURSOR || p.opcode==DESK_SET_WINDOW_FLAGS || p.opcode==DESK_SCROLL) && !c->window) ||
        ((p.opcode == DESK_DAMAGE || p.opcode==DESK_GFX_FRAME) && swap && (!c->resizable || swap > c->resize_serial ||
            swap <= c->applied_serial || s.width < c->min_width || s.height < c->min_height ||
            s.width > c->max_width || s.height > c->max_height ||
            (swap == c->resize_serial &&
                (s.width != (uint32_t)(c->frame.w - 2 * DESK_BORDER) ||
                 s.height != (uint32_t)((c->collapsed ? c->shade_height : c->frame.h) - DESK_TITLE - DESK_BORDER))) ||
            (s.width - c->min_width) % c->step_width || (s.height - c->min_height) % c->step_height))) {
        close_attachments(d, m, -1);
        struct ciuki_message closed;
        desk_message(&closed, DESK_CLOSED, 4);
        if (c->version==DESK_SHELL_VERSION) closed.data[0]=DESK_SHELL_VERSION;
        closed.data[2]=(uint8_t)c->minor; closed.data[3]=(uint8_t)c->owned_sub;
        if (c->channel >= 0) d->ops.send(c->channel, &closed, DONTWAIT | CIUKI_CHANNEL_NOTIFY);
        desk_drop_client(d, i);
        return;
    }
    c->pid = m->sender_pid;
    d->received++;
    struct ciuki_message reply;
    if (d->workload_trace) desk_trace_native(d,i,&p);
    switch (p.opcode) {
    case DESK_CLIPBOARD:
        if (desk_clip_receive) desk_clip_receive(d,i,m,&p);
        else close_attachments(d,m,-1);
        break;
    case DESK_GFX_FRAME: {
        /* fx-doswin3 round 3: a DOS window sends the scene-less form after
         * the DAMAGE of a frame; its PRESENTED reply says that frame is on
         * screen (or was not needed), so the DOS Box converts no frame the
         * desktop would never show. */
        int composed_ack=c->dosbox && !p.width && !p.height && m->length==64;
        if ((!c->gfxdemo && !composed_ack) || !c->window || c->closing || c->gfx_pending) {
            /* A rejected request never changes the persistent scene mapping. */
            desk_message(&reply,DESK_GFX_PRESENTED,32);
            desk_put32(reply.data+4,p.serial);
            desk_put32(reply.data+8,(uint32_t)(c->gfx_pending ? -EBUSY : -EPERM));
            desk_put32(reply.data+12,(uint32_t)d->now_ns); desk_put32(reply.data+16,(uint32_t)(d->now_ns>>32));
            uint64_t next=d->next_frame_ns>d->now_ns ? d->next_frame_ns : d->now_ns;
            desk_put32(reply.data+20,(uint32_t)next); desk_put32(reply.data+24,(uint32_t)(next>>32));
            close_attachments(d,m,-1);desk_queue(d,i,&reply);break;
        }
        if (p.resize_serial && replace_client_surface(d,i,m,&s,p.resize_serial)) return;
        if (d->workload_trace) desk_trace_surface(d,i);
        client_frame_ready(d,c);
        struct desk_box content=desk_content(c), old=c->gfx_box;
        struct desk_box region={p.x,p.y,(int32_t)p.width,(int32_t)p.height};
        int changed=memcmp(&old,&region,sizeof(old)) || c->gfx_width!=p.source_w || c->gfx_height!=p.source_h;
        c->gfx_box=region; c->gfx_width=p.source_w; c->gfx_height=p.source_h;
        c->gfx_serial=p.serial; c->gfx_pending=1;
        c->gfx_timing=m->length==84;
        uint64_t received=c->gfx_timing && d->time_ns ? d->time_ns() : d->now_ns;
        c->gfx_stats=(struct desk_gfx_stats){.serial=p.serial,.app_serial=p.timing_serial,
            .render_us=p.render_us,.submit_us=p.submit_us,.wait_us=p.wait_us,
            .width=c->info.width,.height=c->info.height,.source_w=p.source_w,.source_h=p.source_h,
            .view_w=p.width,.view_h=p.height,
            .slot_ns=d->next_frame_ns>received ? d->next_frame_ns-received : 0};
        if (c->minimized || c->collapsed) { desk_gfx_complete(d,i,-EAGAIN,d->now_ns,d->now_ns+DESK_FRAME_NS); break; }
        (void)content;
        if (p.ui_w && p.ui_h) desk_client_damage(d,i,surface_damage(c,p.ui_x,p.ui_y,p.ui_w,p.ui_h));
        if (changed && old.w && old.h)
            desk_client_damage(d,i,surface_damage(c,(uint32_t)old.x,(uint32_t)old.y,(uint32_t)old.w,(uint32_t)old.h));
        struct desk_box dirty=region;
        if (!changed && p.source_w && p.damage_w && p.damage_h) {
            unsigned left=p.damage_x*p.width/p.source_w, top=p.damage_y*p.height/p.source_h;
            unsigned right=((p.damage_x+p.damage_w)*p.width+p.source_w-1)/p.source_w;
            unsigned bottom=((p.damage_y+p.damage_h)*p.height+p.source_h-1)/p.source_h;
            dirty=(struct desk_box){p.x+(int)left,p.y+(int)top,(int)(right-left),(int)(bottom-top)};
        }
        /* No changed texels still needs a completion, but no upload. */
        if (changed || (p.damage_w && p.damage_h))
            desk_client_damage(d,i,surface_damage(c,(uint32_t)dirty.x,(uint32_t)dirty.y,(uint32_t)dirty.w,(uint32_t)dirty.h));
        if (!d->damage.count) desk_gfx_complete(d,i,-EAGAIN,d->now_ns,d->now_ns+DESK_FRAME_NS);
        break;
    }
    case DESK_GFX_QUERY: case DESK_GFX_QUERY_ENGINE: case DESK_GFX_BENCH: {
        if ((!c->gfxdemo && !((c->program==DESK_APP_CONTROL || !strcmp(c->application,"hwreport")) && (p.opcode==DESK_GFX_QUERY || p.opcode==DESK_GFX_QUERY_ENGINE))) || !c->window || c->closing) {
            desk_message(&reply,DESK_TASK_RESULT,16); desk_put32(reply.data+4,p.serial);
            desk_put32(reply.data+8,p.opcode); desk_put32(reply.data+12,(uint32_t)-EPERM);
        } else if (p.opcode==DESK_GFX_QUERY_ENGINE) {
            struct ciuki_display_engine_info a={.version=CIUKI_DISPLAY_ENGINE_VERSION,.size=sizeof(a),
                .software_operations=CIUKI_ENGINE_SOFTWARE_OPERATIONS};
            int e=d->engine_info ? d->engine_info(d->display,d->accel_generation,&a) : -ENOSYS;
            desk_message(&reply,DESK_GFX_INFO_ENGINE,256);
            desk_put32(reply.data+4,p.serial); desk_put32(reply.data+8,(uint32_t)e);
            desk_put32(reply.data+12,d->width); desk_put32(reply.data+16,d->height);
            desk_put32(reply.data+20,d->lfb_bytes_per_pixel*8);
            memcpy(reply.data+24,&a,sizeof(a));
        } else if (p.opcode==DESK_GFX_QUERY) {
            struct ciuki_accel_info a={0};
            int e=d->accel_info ? d->accel_info(d->display,d->accel_generation,&a) : -ENOSYS;
            desk_message(&reply,DESK_GFX_INFO,64); desk_put32(reply.data+4,p.serial);
            desk_put32(reply.data+8,(uint32_t)e); desk_put32(reply.data+12,d->width);
            desk_put32(reply.data+16,d->height); desk_put32(reply.data+20,d->lfb_bytes_per_pixel*8);
            desk_put32(reply.data+24,a.driver); desk_put32(reply.data+28,a.capabilities);
            desk_put32(reply.data+32,a.quarantined); desk_put32(reply.data+36,a.generation);
            uint64_t values[3]={a.operations,a.idle_waits,a.fallbacks};
            for (unsigned k=0;k<3;k++) {
                desk_put32(reply.data+40+k*8,(uint32_t)values[k]); desk_put32(reply.data+44+k*8,(uint32_t)(values[k]>>32));
            }
        } else {
            uint64_t values[3]={0};
            int e=-EBUSY;
            if (d->now_ns>=d->gfx_next_bench_ns && !d->power.state && !c->minimized && d->focus==i) {
                d->gfx_next_bench_ns=d->now_ns+100000000ull;
                e=d->gfx_benchmark ? d->gfx_benchmark(d,p.index,values) : -ENOSYS;
            }
            desk_message(&reply,DESK_GFX_RESULT,40); desk_put32(reply.data+4,p.serial);
            desk_put32(reply.data+8,p.index); desk_put32(reply.data+12,(uint32_t)e);
            for (unsigned k=0;k<3;k++) {
                desk_put32(reply.data+16+k*8,(uint32_t)values[k]); desk_put32(reply.data+20+k*8,(uint32_t)(values[k]>>32));
            }
        }
        desk_queue(d,i,&reply); break;
    }
    case DESK_AREATEST:   /* fx-area-selftest */
        if (desk_areatest_request) desk_areatest_request(d, i, &p);
        break;
    case DESK_SYSTEM_QUERY: {
        if (!c->taskman && !c->gfxdemo) {
            desk_message(&reply,DESK_TASK_RESULT,16); desk_put32(reply.data+4,p.serial);
            desk_put32(reply.data+8,DESK_SYSTEM_QUERY); desk_put32(reply.data+12,(uint32_t)-EPERM);
        } else {
            const struct desk_frame_stats *s=&d->sample;
            uint64_t values[9]={s->frames,s->damage_px,s->presents,s->lfb_bytes,s->composite_ns,
                               s->present_ns,s->input_ns,s->input_lag_ns,d->sample_ns};
            desk_message(&reply,DESK_SYSTEM_INFO,80); desk_put32(reply.data+4,p.serial);
            for (unsigned k=0;k<9;k++) {
                desk_put32(reply.data+8+k*8,(uint32_t)values[k]);
                desk_put32(reply.data+12+k*8,(uint32_t)(values[k]>>32));
            }
        }
        desk_queue(d,i,&reply); break;
    }
    case DESK_HELLO:
        c->hello = 1;
        c->version = m->data[0];
        c->minor = m->data[2];
        c->next_ping_ns = d->now_ns + 1000000000ull;
        break;
    case DESK_SET_WINDOW_FLAGS:
        desk_native_flags(d,i,p.flags); break;
    case DESK_CREATE_WINDOW: {
        void *pixels = d->ops.map(m->fds[0], PROT_READ);
        if (pixels == MAP_FAILED || !pixels) {
            close_attachments(d, m, -1); desk_drop_client(d, i); return;
        }
        c->surface = adopt_surface(d, c, m->fds[0]); c->info = s; c->pixels = pixels; c->window = 1;
        if (!desk_noactivate(c)) desk_sound(d,SOUND_WINDOW_OPEN);   /* a menu or list has its own sounds */
        c->resizable = (p.flags & DESK_RESIZABLE) != 0;
        c->first_paint_optin = (p.flags & DESK_CREATE_FIRST_PAINT) != 0;
        c->min_width = p.min_width; c->min_height = p.min_height;
        c->max_width = p.max_width; c->max_height = p.max_height;
        c->step_width = p.step_width; c->step_height = p.step_height;
        if (!++d->next_window_id) ++d->next_window_id;
        c->window_id = d->next_window_id;
        if (d->shell_state&DESK_SHELLSTATE_KNOWN) shell_state_send(d,i,0,0);   /* fx-sshchk round 5: the current Folder Options */
        c->task_order=++d->next_task_order;
        memcpy(c->title, p.title, sizeof(c->title));
        c->frame = desk_frame(s.width, s.height, 0, DESK_TOPBAR);
        if ((c->v3_style&3)==DESK_V3_POPUP) c->frame=(struct desk_box){0,DESK_TOPBAR,(int32_t)s.width,(int32_t)s.height};
        if (c->owned_sub) {
            /* fx-extractprogress round 2: a first-level dialog of a detached window is a top-level window. */
            if (c->v3_peer>0 && c->v3_peer<=DESK_CLIENTS && d->clients[c->v3_peer-1].window_id==c->owner_id &&
                (d->clients[c->v3_peer-1].native_flags&DESK_NATIVE_DETACHED) && !desk_noactivate(c)) c->promoted=1;
            /* fx-owned-dialogs: centred on its owner, inside the work area
             * (DS_CENTER keeps a dialog in the work area); hidden while an
             * owner in its chain is minimised. */
            struct desk_box f=desk_owned_place(d,i);
            desk_move(d,i,f.x,f.y);
            for (int k=window_by_id(d,c->owner_id), n=0; k>=0 && n<DESK_CLIENTS; k=window_by_id(d,d->clients[k].owner_id), n++)
                if (d->clients[k].minimized) { c->minimized=1; c->owner_hidden=1; break; }
        } else {
            unsigned slot=d->cascade++%8;
            desk_move(d, i, 20 + (int)slot * 18, DESK_TOPBAR + 20 + (int)slot * 18);
        }
        desk_damage_add(&d->damage, desk_outer(c), d->width, d->height);
        if(c->minor!=DESK_PLACEMENT_MINOR) configure(d,i,1);
        if (c->awaiting_frame) c->window_ns=client_clock(d);
        if (c->awaiting_frame && d->launch_mark) d->launch_mark(CIUKI_LAUNCH_CONFIGURE,c->pid,0);
        /* fx-t31-ui: a new top-level window is activated, as a Win32 one
         * is (DESK_V3 path); the activation closes an open Start menu
         * (desk_focus) instead of leaving the menu above the new window. */
        if (desk_autoplay_present_blocked(d,c)) desk_background(d,i);
        else if (desk_noactivate(c)) {
            /* fx-owned-dialogs-2: a menu, list or tooltip shows above its
             * owner without taking the activation (SWP_NOACTIVATE). */
            c->order=++d->order; desk_v3_restack(d);
            if (c->v3_style&DESK_V3_TIP) desk_tip_in(d,i);   /* fx-followups1 */
        } else if (desk_web_client(c) || desk_autoplay_present_blocked(d,c)) desk_background(d,i);
        /* fx-xprocwin round 2: the foreground lock (desk_fg_allowed). */
        else if (!c->minimized && c->launch_origin!=DESK_LAUNCH_AUTOPLAY && c->launch_origin!=DESK_LAUNCH_STARTUP &&
                 !desk_fg_admit(d,i,"create")) desk_background(d,i);
        else if (!c->minimized) desk_focus(d, i);
        if (c->owned_sub) {
            /* No placement tail, Run state or power target: the owner has them. */
        } else if (p.placement_version) {
            desk_move(d,i,p.placement.normal_x,p.placement.normal_y);
            if (p.placement.show&CIUKI_DESKTOP_MAXIMIZED) desk_zoom(d,i);
            if (p.placement.show&CIUKI_DESKTOP_MINIMIZED) desk_minimize(d,i);
        } else if (c->initial_show==3 && c->minor==DESK_PLACEMENT_MINOR && c->dosbox) desk_zoom(d,i);
        else if (c->initial_show==3 && !c->resizable && c->dosbox) {
            /* fx-pif: an MS-DOS window is already its largest (Windows 98
             * limits it to its screen); maximised, it goes to the top left. */
            struct desk_box work=desk_work_area(d); desk_move(d,i,work.x,work.y);
        } else if (c->initial_show==3) desk_zoom(d,i);
        else if (c->initial_show==7) desk_minimize(d,i);
        c->initial_show=0;
        if(c->minor==DESK_PLACEMENT_MINOR) configure(d,i,1);
        /* fx-deskopen: the launch zoom turns to the window's own frame (it
         * appears when its first frame is ready). */
        if (d->animation.active && d->animation.launch && d->animation.client==i && !c->minimized) desk_animation_retarget(d,c->frame);
        desk_window_record(d,i,desk_window_state(d,i));
        /* fx-deskmotion: a dialog of an animated window unrolls from its title bar. */
        if (c->owned_sub) { int o=window_by_id(d,c->owner_id); if (o>=0 && d->clients[o].animated) desk_animate_open(d,i); }
        if (c->dosbox) desk_dos_pointer(d);   /* fx-pif: the capture follows the placed window */
        if (d->shell) desk_damage_add(&d->damage,desk_taskbar(d),d->width,d->height);
        if (d->shell_test && c->pid == d->shell_pid && d->shell_stage == 2) d->shell_stage = 3;
        if (d->tasks_test && d->tasks_stage == 1 && c->pid == d->tasks_pid) d->tasks_stage = 2;
        if (d->tasks_test && d->tasks_stage == 3 && c->pid == d->tasks_demo_pid) {
            d->tasks_stage = 4; d->tasks_demo_window = c->window_id;
        }
        if (d->power.state && !c->owned_sub) {
            power_target(d,c->pid,c->title,0,c->version==DESK_V3_VERSION && c->v3_win32_hwnd);
            desk_request_close(d,i);
        }
        break;
    }
    case DESK_DAMAGE: {
        if (p.serial) {
            if (replace_client_surface(d,i,m,&s,p.serial)) return;
            /* A superseded request already in flight may commit; keep the
             * newest frame geometry and clip this surface until its swap. */
        } else {
            int visible=desk_client_damage(d,i,surface_damage(c,(uint32_t)p.x,(uint32_t)p.y,p.width,p.height));
            /* The DOS producer has already waited for its VM's real VGA
             * deadline. Do not quantize 35/70 Hz to the shell's 30/60 Hz. */
            if (visible && c->dosbox && d->next_frame_ns>d->now_ns) d->next_frame_ns=d->now_ns;
            c->damage_caret=!c->awaiting_frame && client_caret_damage(d,c,p.x,p.y,p.width,p.height);
        }
        /* A valid replacement surface can also carry the first rendered frame. */
        if (d->workload_trace) desk_trace_surface(d,i);
        client_frame_ready(d,c);
        break;
    }
    case DESK_SCROLL:
        /* fx-deskaccel round 2: the rectangle's damage plus the translation
         * the compositor may copy on screen (compositor.c scroll_plan). */
        desk_client_scroll_hint(d,i,(struct desk_box){p.x,p.y,(int32_t)p.width,(int32_t)p.height},p.scroll_dx,p.scroll_dy);
        (void)desk_client_damage(d,i,surface_damage(c,(uint32_t)p.x,(uint32_t)p.y,p.width,p.height));
        break;
    case DESK_FILE_DROP:
        if (d->shell && !d->sh.gate && !d->power.state && c->window && c->program==DESK_APP_FILES) {
            struct desk_box content=desk_content(c);
            int x=d->mouse_x,y=d->mouse_y;
            d->mouse_x=content.x+p.x; d->mouse_y=content.y+p.y;
            desk_folder_drop(d,i,(int)p.flags);
            d->mouse_x=x; d->mouse_y=y;
        }
        break;
    case DESK_DRAG_BEGIN:
        /* fx-19: only a desktop-launched Files window that holds the button
         * it reports (it received the press) can start a shell drag. */
        if (d->shell && !d->sh.gate && !d->power.state && c->window && c->program==DESK_APP_FILES && d->focus==i &&
            (d->routed_buttons & (p.flags==2 ? 2u : 1u)))
            (void)desk_shell_drag_begin(d,i,p.flags,p.count);
        break;
    case DESK_DRAG_STATUS:
        if (d->shell && c->program==DESK_APP_FILES) desk_shell_drag_status(d,i,p.serial,p.flags,p.values[0]);
        break;
    case DESK_ACCEPT_FILES:
        c->accept_files=(int)p.flags; break;
    case DESK_URL_OPEN: {
        /* fx-mail round 3: a clicked link longer than a LAUNCH argument (protocol.h), Mail only;
         * fx-updatedist: and CiukiOS Update's release notes link. */
        if ((strcmp(c->application,"mail") && strcmp(c->application,"update")) || c->taskman || !c->window) break;
        unsigned bytes=(unsigned)strlen(p.argument);
        if (!p.index) { d->url_bytes=0; d->url_total=p.count; d->url_serial=p.flags; d->url_client=i; d->url_pid=c->pid; }
        if (d->url_client!=i || d->url_pid!=c->pid || p.index!=d->url_bytes || p.count!=d->url_total || p.flags!=d->url_serial ||
            bytes>p.count-p.index || p.count>DESK_URL_OPEN_MAX) { d->url_bytes=d->url_total=0; d->url_client=-1; break; }
        memcpy(d->url_pending+p.index,p.argument,bytes); d->url_bytes+=bytes; d->url_pending[d->url_bytes]=0;
        if (d->url_bytes!=d->url_total) break;
        d->url_bytes=d->url_total=0; d->url_client=-1;
        int valid=mail_link_argument(d->url_pending);
        d->launch_deferred=0;
        desk_launch_origin(d,DESK_LAUNCH_CLIENT,NULL);
        struct desk_launch_request *r=&d->launch_request;
        r->client=i; r->channel=c->channel; r->pid=c->pid; r->serial=p.flags; r->opcode=DESK_LAUNCH;
        int result=!valid ? -EINVAL : d->power.state ? -EBUSY : desk_task_launch(d,"netsurf",d->url_pending);
        int deferred=!result && d->launch_deferred;
        memset(&d->launch_request,0,sizeof(d->launch_request)); d->launch_deferred=0;
        if (!deferred) {
            desk_message(&reply,DESK_TASK_RESULT,16); desk_put32(reply.data+4,p.flags);
            desk_put32(reply.data+8,DESK_LAUNCH); desk_put32(reply.data+12,(uint32_t)result);
            desk_queue(d,i,&reply);
        }
        break;
    }
    case DESK_FOLDER_PATH: case DESK_FOLDER_OPEN: case DESK_FOLDER_SELECT: {
        if (c->program!=DESK_APP_FILES || c->taskman || !c->window) break;
        int opening=p.opcode!=DESK_FOLDER_PATH, selecting=p.opcode==DESK_FOLDER_SELECT;
        unsigned bytes=(unsigned)strlen(p.argument);
        if (!p.index) {
            if (!opening) c->folder_valid=0;
            c->folder_bytes=0; c->folder_total=p.count; c->folder_opcode=p.opcode;
            c->folder_serial=p.flags; c->folder_pending[0]=0;
        }
        if (!opening && !p.flags) break;
        if (p.count>=sizeof(c->folder_pending) || p.index!=c->folder_bytes || p.count!=c->folder_total ||
            p.opcode!=c->folder_opcode || p.flags!=c->folder_serial || bytes>p.count-p.index) {
            if (!opening) c->folder_valid=0;
            c->folder_bytes=0; c->folder_total=0; c->folder_opcode=0; break;
        }
        memcpy(c->folder_pending+p.index,p.argument,bytes+1); c->folder_bytes+=bytes;
        if (c->folder_bytes!=p.count) break;
        /* upd13c: static, as desk_receive runs only on the desktop thread and the
         * launcher copies its arguments: two FM_PATH buffers on the stack took the
         * frame over the SDK's 4096-byte limit (fx-u13integ). */
        static char canonical[FM_PATH];
        int valid=!p.count || (c->folder_pending[0]=='/' &&
            desk_utf8_valid((const uint8_t *)c->folder_pending,p.count) &&
            !fm_posix_path(canonical,c->folder_pending) && !strcmp(canonical,c->folder_pending) &&
            !fm_is_recycle(canonical));
        c->folder_opcode=0;
        if (!opening) {
            c->folder_valid=valid;
            if (valid) strcpy(c->folder_path,c->folder_pending);
            break;
        }
        /* The normal launcher copies arguments before returning, and keeps
         * deferred TASK_RESULT ownership on the ordinary launch job. */
        d->launch_deferred=0;
        desk_launch_origin(d,DESK_LAUNCH_CLIENT,NULL);
        struct desk_launch_request *r=&d->launch_request;
        r->client=i; r->channel=c->channel; r->pid=c->pid; r->serial=p.flags; r->opcode=DESK_LAUNCH;
        int scoped=d->areatest_scope.owner_pid && desk_areatest_scope_allows && desk_areatest_scope_allows(d,i);
        static const char scratch[]="/Documents/SelfTest/AreaTest";
        int scratch_child=!strncmp(c->folder_pending,scratch,sizeof(scratch)-1) &&
            (!c->folder_pending[sizeof(scratch)-1] || c->folder_pending[sizeof(scratch)-1]=='/');
        /* fx-filesresident: a window the area self-test watches opens its folders in a process of their own (the
         * self-test adopts and observes that process, ui_adopt); every other folder window goes to the resident Files. */
        d->launch_files_private=scoped;
        static char selection[FM_PATH+9];
        if (selecting) snprintf(selection,sizeof(selection),"--select=%s",c->folder_pending);
        int result=!valid ? -EINVAL : d->power.state ? -EBUSY : selecting ?
            desk_task_launch_args(d,"files",(const char *const[]){selection},1) : scoped && scratch_child ?
            desk_task_launch_args(d,"files",(const char *const[]){"--areatest-undo",c->folder_pending},2):
            desk_task_launch(d,"files",c->folder_pending);
        d->launch_files_private=0;
        int deferred=!result && d->launch_deferred;
        memset(&d->launch_request,0,sizeof(d->launch_request)); d->launch_deferred=0;
        if (!deferred) {
            desk_message(&reply,DESK_TASK_RESULT,16); desk_put32(reply.data+4,p.flags);
            desk_put32(reply.data+8,DESK_LAUNCH); desk_put32(reply.data+12,(uint32_t)result);
            desk_queue(d,i,&reply);
        }
        break;
    }
    case DESK_SET_CURSOR:
        c->cursor=p.flags;
        /* fx-gamecursor: a native full-screen program asks for a pointer by
         * setting one while it holds the lease (gfxdemo and DOS full screen
         * never do: they keep the pointer they had, none). */
        if (d->v3_lease_state==1 && c->pid && c->pid==d->v3_lease_pid) {
            if (!++d->cursor_serial) ++d->cursor_serial;
            c->cursor_serial=d->cursor_serial; d->cursor_dirty=1;
        }
        desk_cursor_update(d); break;
    case DESK_DOS_POLICY:
        /* fx-pif: only a desktop-launched DOS Box states its PIF settings.
         * Run applies before its window exists, unless the launch (a
         * shortcut's Run) named a state. */
        if (!c->dosbox) break;
        c->dos_flags=p.flags; c->dos_keys=p.values[0]; c->dos_hotkey=p.values[1];
        if (!c->window) { if (c->initial_show<=1) c->initial_show=p.values[2]==1 ? 7 : p.values[2]==2 ? 3 : c->initial_show; }
        else if (c->dos_policy && p.values[2]!=c->dos_run && !c->minimized) {
            /* The DOS Box minimises after typing its program's command
             * (the VM takes typed keys only with the focus). */
            if (p.values[2]==1) desk_minimize(d,i);
            else if (p.values[2]==2 && !c->resizable) {
                if(c->minor==DESK_PLACEMENT_MINOR){if(!c->zoomed)desk_zoom(d,i);}
                else {struct desk_box work=desk_work_area(d);desk_move(d,i,work.x,work.y);}
            }
        }
        c->dos_policy=1; c->dos_run=p.values[2];
        desk_dos_pointer(d);
        break;
    case DESK_LEASE: {
        /* f7-14: native full screen through the common present lease. A
         * refused request is answered by an event with state 0 and the error. */
        if (!c->window || c->closing || c->dosbox) break;
        int e=lease_request(d,i,&p);
        if (e) v2_lease_refused(d,i,&p,e);
        break;
    }
    case DESK_GPU_WINDOW: (void)gpu_window_request(d,i,&p,p.serial); break;   /* fx-glwindow */
    case DESK_TEXT_CARET: text_caret(d,i,&p); break;
    case DESK_NOTIFY: (void)desk_shell_notify_native(d,i,&p); break;   /* fx-notify */
    case DESK_SET_TITLE:
        if (strcmp(c->title, p.title)) {
            memcpy(c->title, p.title, sizeof(c->title));
            desk_caption_damage(d,i);
            desk_window_record(d,i,desk_window_state(d,i));
        }
        break;
    case DESK_MOVE: desk_move(d, i, p.x, p.y); break;
    case DESK_CLOSE_ACK:
        /* G3 (Windows 9x WM_CLOSE): no close deadline. A declined close
         * (the user cancelled the program's own prompt) ends the request;
         * LATER keeps it while the program answers PINGs (the hung check in
         * desk_close_timeouts); a running DOS program gets the Windows 98
         * "cannot shut down this program automatically" warning. */
        if (c->window && c->closing && !d->power.state) {
            /* A Dial-Up folder owns its serial relay. Closing hides its
             * status window until reopened; the authenticated Files channel
             * keeps answering pings and explicit Disconnect remains available. */
            if(p.flags==DESK_CLOSE_LATER && c->program==DESK_APP_FILES && c->folder_valid && !strcmp(c->folder_path,DESK_DIALUP_FOLDER)) {
                desk_minimize(d,i);p.flags=DESK_CLOSE_DECLINED;
            }
            c->close_later=p.flags==DESK_CLOSE_LATER;
            if (p.flags==DESK_CLOSE_DECLINED) {
                for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].pid==c->pid && (k==i || c->pid) && d->clients[k].closing) {
                    d->clients[k].closing=0; d->clients[k].close_sent_ns=0; d->clients[k].close_later=0; desk_caption_damage(d,k);
                    if (d->end_task.kind && !d->end_task.session && d->end_task.target==d->clients[k].window_id) desk_end_task_choice(d,-1);
                }
            } else if (p.flags==DESK_CLOSE_DOS_ACTIVE && !desk_session_busy(d))
                desk_end_task_open(d,DESK_HANG_DOS,0,c->pid,c->window_id,c->title);
        }
        break;
    case DESK_POWER_REPLY:
        if (!p.serial) c->power_aware=1;
        else desk_power_reply(d,i,p.serial,p.flags);
        break;
    case DESK_SESSION_ANSWER:
        if (!p.serial) c->session_aware=1;     /* registration: this window handles queries */
        else session_answer(d,i,p.serial,p.flags);
        break;
    case DESK_CLOSE:
        desk_message(&reply, DESK_CLOSED, 4);
        if (c->version==DESK_SHELL_VERSION) reply.data[0]=DESK_SHELL_VERSION;
        reply.data[2]=(uint8_t)c->minor; reply.data[3]=(uint8_t)c->owned_sub;
        d->ops.send(c->channel, &reply, DONTWAIT | CIUKI_CHANNEL_NOTIFY);
        desk_drop_client(d, i);
        break;
    case DESK_PING:
        desk_message(&reply, DESK_PONG, 8); desk_put32(reply.data + 4, p.serial);
        desk_queue(d, i, &reply);
        /* App scenario milestones (Files, CiukNote) arrive in order after their frame's DAMAGE. */
        if (d->app_test && d->app_pid && c->pid == d->app_pid && d->app_checkpoint < DESK_APP_CHECKPOINTS(d->app_test) &&
            p.serial == DESK_APP_CHECKPOINT(d->app_test) + (uint32_t)d->app_checkpoint + 1) d->app_checkpoint++;
        /* Private f2-33 scenario checkpoint (apps/desktop/gate.h): Tasks saw
         * the ended PID leave the kernel process list. */
        if (d->tasks_test && c->pid == d->tasks_pid && c->taskman && p.serial == DESK_TASKS_CHECKPOINT &&
            d->tasks_stage >= 5) d->tasks_checkpoint = 1;
        break;
    case DESK_WINDOWS_QUERY:
        if (c->taskman || c->sysapp || c->selftest) desk_task_windows(d, i, p.serial);
        else {
            desk_message(&reply, DESK_TASK_RESULT, 16); desk_put32(reply.data + 4, p.serial);
            desk_put32(reply.data + 8, DESK_WINDOWS_QUERY); desk_put32(reply.data + 12, (uint32_t)-EPERM);
            desk_queue(d, i, &reply);
        }
        break;
    case DESK_END_TASK: case DESK_SWITCH_TO: case DESK_LAUNCH: {
        /* The Task Manager holds every request. Files, which the desktop itself launched, may only
         * LAUNCH /Programs/ciuknote with one absolute path argument (opening a text file). */
        int files_open = p.opcode == DESK_LAUNCH && c->program == DESK_APP_FILES && !c->taskman &&
                         (!strcmp(p.title, "ciuknote") || desk_catalog_takes_file(p.title) || desk_document_takes_file(p.title, p.argument)) && p.argument[0] == '/';
        /* Computer's existing system windows need the desktop channel. */
        int files_system=p.opcode==DESK_LAUNCH && c->program==DESK_APP_FILES && !c->taskman &&
            ((!strcmp(p.title,"control") && (!strcmp(p.argument,"--panel=home") ||
             (!strncmp(p.argument,"--install-soundfont=/",21) && p.argument[21] &&
              strlen(p.argument)>25 && !strcasecmp(p.argument+strlen(p.argument)-4,".sf2")))) ||
             ((!strcmp(p.title,"printers") || !strcmp(p.title,"schedtask")) && !p.argument[0]) ||
             /* fx-bc-fm1: Tools > Find > People... */
             (!strcmp(p.title,"files") && !strcmp(p.argument,"people:")) ||
             /* fx-deskprops: Find Target opens a folder with one absolute target selected. */
             (!strcmp(p.title,"files") && !strncmp(p.argument,"--select=/",10)) ||
             desk_files_network_launch(p.title,p.argument));
        /* fx-sshfix L6: the Terminal's START of a file opens it as a
         * double-click does (cmd.exe's start uses ShellExecute), the same
         * path as START over SSH (the console bridge). */
        int shell_open = p.opcode==DESK_LAUNCH && (c->program==DESK_APP_FILES || c->program==DESK_APP_TERMINAL ||
                         !strcmp(c->application,"printers")) && !c->taskman &&
                         !strcmp(p.title,"shell-open") && p.argument[0]=='/';
        /* fx-mail: Mail and News opens a received attachment through the same shell open, only the
         * temporary copy it wrote to <TEMP>/ciuki-mail-XXXXXX/<name> and never a program or script
         * type (apps/mail/attachment_open.h, the Outlook Express 6 SP1 unsafe-attachment rule). */
        if (!shell_open && p.opcode==DESK_LAUNCH && !strcmp(c->application,"mail") && !c->taskman &&
            !strcmp(p.title,"shell-open") && mail_attachment_open_path(profile_temp(),p.argument)) shell_open=1;
        /* fx-mail round 2: a link the user clicked in an HTML message opens in the browser (Outlook Express
         * hands it to the default browser): Mail may start NetSurf with one http or https URL, nothing else. */
        /* fx-updatedist: CiukiOS Update's Release notes link opens the notes page in the browser the same way. */
        int mail_link = p.opcode==DESK_LAUNCH && (!strcmp(c->application,"mail") || !strcmp(c->application,"update")) && !c->taskman &&
                        !strcmp(p.title,"netsurf") && mail_link_argument(p.argument);
        /* fx-pif: Files' Properties of an MS-DOS program opens its PIF pages
         * (the DOS Box sheet alone, "--settings=<absolute path>"). */
        int dos_settings = p.opcode==DESK_LAUNCH && c->program==DESK_APP_FILES && !c->taskman &&
                           !strcmp(p.title,"dosbox") && !strncmp(p.argument,"--settings=/",12);
        int share_settings=p.opcode==DESK_LAUNCH && c->program==DESK_APP_FILES && !c->taskman &&
                           !strcmp(p.title,"netshare") && !strncmp(p.argument,"folder:/",8);
        int network_open=p.opcode==DESK_LAUNCH && !strcmp(c->application,"netshare") &&
                         !strcmp(p.title,"files") && p.argument[0]=='\\' && p.argument[1]=='\\' &&
                         p.argument[2] && strlen(p.argument)<=17;
        if (network_open) for (const char *n=p.argument+2;*n;n++)
            if (!((*n>='a' && *n<='z') || (*n>='A' && *n<='Z') || (*n>='0' && *n<='9') || *n=='-' || *n=='_')) network_open=0;
        /* G28: CiukNote hands a document above its limit to WordPad (one absolute path argument). */
        int wordpad_media=p.opcode==DESK_LAUNCH && !strcmp(c->application,"wordpad") && !c->taskman &&
            !strcmp(p.title,"mplayer") && embedded_media_argument(p.argument);
        int note_wordpad = p.opcode == DESK_LAUNCH && c->program == DESK_APP_NOTE && !c->taskman &&
                           !strcmp(p.title, "wordpad") && p.argument[0] == '/';
        /* fx-gap61 G3 round 2: File > Send of Paint and WordPad starts the mail client with one attached file
         * ("--attach=<absolute path>", accessories/send.h); nothing else may start Mail with an argument. axr3: the desktop
         * hands it to the registered Software\Clients\Mail client when there is one (d->mail_send), else CiukiOS Mail starts. */
        int mail_send = p.opcode==DESK_LAUNCH && !c->taskman && (!strcmp(c->application,"paint") || !strcmp(c->application,"wordpad")) &&
                        !strcmp(p.title,"mail") && desk_mail_attach_argument(p.argument);
        int music_midi = p.opcode==DESK_LAUNCH && !strcmp(c->application,"music") && !c->taskman &&
                         !strcmp(p.title,"mplayer") && p.argument[0]=='/' && strlen(p.argument)>4 &&
                         (!strcasecmp(p.argument+strlen(p.argument)-4,".mid") || !strcasecmp(p.argument+strlen(p.argument)-4,".rmi"));
        /* FM-32: Quick View's Open File for Editing starts the file's registered program
         * (CiukNote or a file-taking catalog program) with one absolute path, as Files does. */
        int quickview_edit = p.opcode == DESK_LAUNCH && c->program == DESK_APP_QUICKVIEW && !c->taskman &&
                             (!strcmp(p.title, "ciuknote") || desk_catalog_takes_file(p.title) || desk_document_takes_file(p.title, p.argument)) && p.argument[0] == '/';
        int ide_run = p.opcode == DESK_LAUNCH && c->program == DESK_APP_IDE && !c->taskman &&
                      !strcmp(p.title,"ciukide-run");
        int ide_guide = p.opcode == DESK_LAUNCH && c->program == DESK_APP_IDE && !c->taskman &&
                        !strcmp(p.title,"ciuknote") && !strcmp(p.argument,"/Documents/Developer/Guide.txt");
        char file_types[40];snprintf(file_types,sizeof(file_types),"--file-action=%d:",FILES_TYPES);
        int panel_launch=p.opcode==DESK_LAUNCH && c->program==DESK_APP_CONTROL &&
                         ((!strcmp(p.title,"control") && (!strcmp(p.argument,"--panel=display") || !strcmp(p.argument,"--panel=power"))) ||
                          (!strcmp(p.title,"files") && !strcmp(p.argument,file_types)) ||
                          ((!strcmp(p.title,"diskmgmt") || !strcmp(p.title,"netshare")) && !p.argument[0]));
        int install=p.opcode==DESK_LAUNCH && c->program==DESK_APP_CONTROL && !strcmp(p.title,"install") && p.argument[0];
        /* G15: every program's F1 and Help menu opens CiukiOS Help (topic:<id> or no argument). */
        int help_open = p.opcode == DESK_LAUNCH && !c->taskman && !strcmp(p.title, "help") && desk_help_argument(p.argument);
        /* fx-aboutui: every program's About opens the shell's one About window: title "about"; no argument is CiukiOS's own,
         * "name[\ntext]" is the program's (about_facts.h). */
        int about_open = p.opcode == DESK_LAUNCH && !c->taskman && !strcmp(p.title, "about") && desk_about_argument_valid(p.argument);
        /* fx-bc-ux1: Welcome's Internet and Maintenance buttons; CiukiOS Update's Restart Now. */
        int welcome_launch = p.opcode == DESK_LAUNCH && !c->taskman && desk_welcome_launch(c->application, p.title, p.argument);
        /* fx-testerlogs: Help, the Hardware Report and any program may open Collect logs for CiukiOS (it saves only where the tester says). */
        int collect_logs = p.opcode == DESK_LAUNCH && !c->taskman && !strcmp(p.title, "hwreport") && !strcmp(p.argument, "--collect");
        int update_restart = p.opcode == DESK_LAUNCH && !c->taskman && desk_update_restart(c->application, p.title, p.argument);
        int browser_wallpaper=netsurf_wallpaper_request(c,&p);
        int terminal = c->program == DESK_APP_TERMINAL;
        int terminal_launch = terminal && p.opcode == DESK_LAUNCH && desk_program_graphical(p.title) &&
                              (!p.argument[0] || p.argument[0] == '/');
        int terminal_end = terminal && p.opcode == DESK_END_TASK && !p.window_id && p.pid;
        int scheduled_run = c->sysapp && !strcmp(c->application, "schedtask") && p.opcode == DESK_LAUNCH &&
            !strcmp(p.title, "schedtask") && !strncmp(p.argument, "run:", 4) && p.argument[4];
        int sysapp_launch = c->sysapp && p.opcode == DESK_LAUNCH && desk_program_graphical(p.title) && !p.argument[0];
        /* G14: WIN at a Command prompt only start opens the normal desktop. */
        int terminal_win = terminal && p.opcode == DESK_LAUNCH && !strcmp(p.title, "win") && !p.argument[0];
        /* fx-area-selftest: the trial self-test driver holds Task Manager's
         * requests and launches catalogue programs with their arguments or
         * opens an absolute path through the shell (areatest_desk.c). */
        int selftest_request = c->selftest && !c->taskman && (p.opcode == DESK_END_TASK || p.opcode == DESK_SWITCH_TO ||
            (p.opcode == DESK_LAUNCH && (desk_program_graphical(p.title) || desk_program_console(p.title) ||   /* fx-areafix1: Lua, TCC */
                                         (!strcmp(p.title, "shell-open") && p.argument[0] == '/'))));
        /* fx-8: a queued launch owes this TASK_RESULT; it is sent when the
         * launcher worker completes, to this requester only. */
        d->launch_deferred = 0;
        if (p.opcode == DESK_LAUNCH) {
            desk_launch_origin(d, DESK_LAUNCH_CLIENT, NULL);
            struct desk_launch_request *r = &d->launch_request;
            r->client = i; r->channel = c->channel; r->pid = c->pid; r->serial = p.serial; r->opcode = p.opcode;
            r->recent = files_open;r->embedded_media=wordpad_media;
            snprintf(r->argument, sizeof(r->argument), "%s", p.argument);
        }
        /* fx-areafix item 2: the self-test's End Task of a program it started
         * itself is cleanup, allowed while a user's session holds the
         * desktop; every refusal is logged with its reason. */
        int selftest_refused = 0;
        if (selftest_request) {
            uint32_t target = p.opcode == DESK_END_TASK ? p.pid : 0;
            if (p.opcode == DESK_END_TASK && !target) {
                int k = desk_window_slot(d, p.window_id);
                if (k >= 0 && !d->clients[k].internal) target = d->clients[k].pid;
            }
            int cleanup = p.opcode == DESK_END_TASK && desk_areatest_selftest_pid && desk_areatest_selftest_pid(d, target);
            const char *what = p.opcode == DESK_END_TASK ? "end_task" : p.opcode == DESK_SWITCH_TO ? "switch_to" : "launch";
            selftest_refused = desk_areatest_admit ? desk_areatest_admit(d, what, target, cleanup) != 0 :
                               desk_areatest_interrupted && desk_areatest_interrupted(d);
            if (!selftest_refused) (void)desk_saver_display_required(d);   /* fx-areafix item 1 */
        }
        int32_t result = selftest_refused ? -EBUSY :
            terminal_win ? (desk_recovery_win ? desk_recovery_win(d) : -ENOSYS) :
            !c->taskman && !files_open && !files_system && !shell_open && !dos_settings && !share_settings && !network_open && !note_wordpad && !wordpad_media && !mail_send && !mail_link && !music_midi && !quickview_edit && !ide_run && !ide_guide && !terminal_launch && !terminal_end && !install && !panel_launch && !help_open && !about_open && !sysapp_launch && !scheduled_run && !browser_wallpaper && !welcome_launch && !update_restart && !selftest_request && !collect_logs ? -EPERM :
            update_restart ? (d->shell && !d->sh.gate && !d->power.state ? (d->sh.want_power = 1, 0) : -EBUSY) :
            about_open ? (d->shell && !d->sh.gate && !d->power.state ? desk_about_program(d, i, p.argument) : -EBUSY) :
            p.opcode == DESK_END_TASK ? (terminal_end && p.pid == 1 ? -EPERM : desk_task_end(d, p.window_id, p.pid)) :
            p.opcode == DESK_SWITCH_TO ? (!selftest_request && desk_fg_exclusive_pid(d) && !desk_fg_client_may(d,i) ? -EACCES : desk_task_switch(d, p.window_id)) :
            selftest_request && p.opcode == DESK_LAUNCH ? (desk_areatest_launch ? desk_areatest_launch(d, p.title, p.argument) : -ENOSYS) :
            shell_open ? (d->power.state ? -EBUSY : d->open_path ? d->open_path(d,p.argument) : -ENOSYS) :
            install ? (d->power.state ? -EBUSY : d->install_program ? d->install_program(d,p.argument) : -ENOSYS) :
            scheduled_run ? (desk_schedsvc_run ? desk_schedsvc_run(d, p.argument + 4) : -ENOSYS) :
            c->taskman && p.argument[0] ? -EPERM : ide_run ? desk_ide_launch(d,p.argument) :
            mail_send && d->mail_send ? (d->power.state ? -EBUSY : d->mail_send(d, p.argument + 9)) : desk_task_launch(d, p.title, p.argument);
        int deferred = p.opcode == DESK_LAUNCH && !result && d->launch_deferred;
        memset(&d->launch_request, 0, sizeof(d->launch_request)); d->launch_deferred = 0;
        /* Outside the desktop's child group use its existing kernel authority.
         * Protect PID 1 and the desktop even if a provider is misconfigured. */
        if (terminal_end && result == -EPERM && p.pid != 1 && p.pid != d->self_pid && !d->power.state)
            result = !d->terminate ? -ENOSYS : d->terminate(p.pid, SIGKILL) ? -(errno ? errno : EIO) : 0;
        if (p.opcode == DESK_END_TASK && !result) desk_sound(d,SOUND_END_TASK);
        /* Documents menu: files opened from Files (never in the runtime gate scenarios). */
        if (files_open && result > 0 && d->shell && !d->sh.gate) { cfg_recent_add(&d->sh.cfg, p.argument); d->sh.want_save = 1; }
        if (d->tasks_test && c->taskman && c->pid == d->tasks_pid) {
            if (p.opcode == DESK_LAUNCH && result > 0 && d->tasks_stage == 2 && !strcmp(p.title, "demo")) {
                d->tasks_demo_pid = (uint32_t)result; d->tasks_stage = 3;
            }
            if (p.opcode == DESK_END_TASK && !result && d->tasks_stage == 4 &&
                p.window_id == d->tasks_demo_window) d->tasks_stage = 5;
        }
        if (deferred) break;
        if(wordpad_media && result<0)embedded_media_failed(p.argument);
        /* The launcher may have reused this slot's neighbours; c stays valid. */
        desk_message(&reply, DESK_TASK_RESULT, 16); desk_put32(reply.data + 4, p.serial);
        desk_put32(reply.data + 8, p.opcode); desk_put32(reply.data + 12, (uint32_t)result);
        desk_queue(d, i, &reply);
        break;
    }
    case DESK_DOS_PIPE: {
        /* fx-bc-dospipe (AX-17): the Terminal runs a DOS program with its
         * pipes as standard handles. The three attachments pass to the
         * launch (d->launch_pipe), whose job closes them after the spawn. */
        int result=-EPERM;
        d->launch_deferred=0;
        if (c->program==DESK_APP_TERMINAL && !c->taskman && desk_dos_pipe_launch) {
            desk_launch_origin(d,DESK_LAUNCH_CLIENT,NULL);
            struct desk_launch_request *r=&d->launch_request;
            r->client=i; r->channel=c->channel; r->pid=c->pid; r->serial=p.serial; r->opcode=DESK_DOS_PIPE;
            for (unsigned k=0;k<3;k++) d->launch_pipe[k]=m->fds[k];
            d->launch_pipe_on=1;
            result=desk_dos_pipe_launch(d,p.argument,p.tooltip,p.startup_directory);
            if (d->launch_pipe_on) { for (unsigned k=0;k<3;k++) d->ops.close(d->launch_pipe[k]); d->launch_pipe_on=0; }
        } else {
            if (c->program==DESK_APP_TERMINAL && !c->taskman) result=-ENOSYS;
            close_attachments(d,m,-1);
        }
        int deferred=!result && d->launch_deferred;
        memset(&d->launch_request,0,sizeof(d->launch_request)); d->launch_deferred=0;
        if (deferred) break;
        desk_message(&reply,DESK_TASK_RESULT,16); desk_put32(reply.data+4,p.serial);
        desk_put32(reply.data+8,DESK_DOS_PIPE); desk_put32(reply.data+12,(uint32_t)result);
        desk_queue(d,i,&reply);
        break;
    }
    case DESK_DOS_RUN: {
        /* fx-dosfromwin: the DOS agent (a Win32 process the kernel started
         * for a DOS program, the one its caller waits on) asks for the DOS
         * window. Only a connection of the kernel's Win32 desktop service
         * may: the kernel admitted it as the session desktop's own user
         * (security_same at W32_SVC_CONNECT), so the DOS Box runs with no
         * authority the caller lacked. With DESK_DOS_RUN_STDIO the three
         * attachments become the pipe-mode DOS Box's 0, 1 and 5. */
        int result=-EPERM;
        d->launch_deferred=0;
        if (c->w32_client && !c->window && desk_dos_run_launch) {
            desk_launch_origin(d,DESK_LAUNCH_CLIENT,NULL);
            struct desk_launch_request *r=&d->launch_request;
            r->client=i; r->channel=c->channel; r->pid=c->pid; r->serial=p.serial; r->opcode=DESK_DOS_RUN;
            if (p.flags&DESK_DOS_RUN_STDIO) {
                for (unsigned k=0;k<3;k++) d->launch_pipe[k]=m->fds[k];
                d->launch_pipe_on=1;
            }
            int saved_show=d->launch_show;
            d->launch_show=desk_dos_run_show ? (int)desk_dos_run_show(p.values[0]) : 1;
            result=desk_dos_run_launch(d,p.flags,d->launch_pipe_on,p.argument,p.tooltip,p.startup_directory);
            d->launch_show=saved_show;
            if (d->launch_pipe_on) { for (unsigned k=0;k<3;k++) d->ops.close(d->launch_pipe[k]); d->launch_pipe_on=0; }
        } else close_attachments(d,m,-1);
        fprintf(stderr,"desktop: dos run pid=%u flags=%u result=%d\n",c->pid,(unsigned)p.flags,result);
        int deferred=!result && d->launch_deferred;
        memset(&d->launch_request,0,sizeof(d->launch_request)); d->launch_deferred=0;
        if (deferred) break;
        desk_message(&reply,DESK_TASK_RESULT,16); desk_put32(reply.data+4,p.serial);
        desk_put32(reply.data+8,DESK_DOS_RUN); desk_put32(reply.data+12,(uint32_t)result);
        desk_queue(d,i,&reply);
        break;
    }
    case DESK_DOS_PIPE_EXIT:
        /* fx-bc-dospipe: only the DOS Box a DOS_PIPE started reports, once. */
        for (int j=0;j<DESK_CLIENTS;j++)
            if (c->dosbox && c->pid && d->children[j].pid==c->pid && d->children[j].pipe && !d->children[j].pipe_reported) {
                d->children[j].pipe_reported=1; d->children[j].pipe_status=p.result;
            }
        break;
    case DESK_TERMINAL_POWER: {
        int result = c->program != DESK_APP_TERMINAL || !d->shell || d->sh.gate ? -EPERM : desk_session_busy(d) ? -EBUSY : 0;
        desk_message(&reply, DESK_TASK_RESULT, 16); desk_put32(reply.data + 4, p.serial);
        desk_put32(reply.data + 8, DESK_TERMINAL_POWER); desk_put32(reply.data + 12, (uint32_t)result);
        desk_queue(d, i, &reply);
        if (!result) desk_session_begin(d, (int)p.flags);   /* G3: programs are asked first */
        break;
    }
    case DESK_DOS_MODE: {
        /* fx-dosmode: only a DOS Box this desktop launched hands over its
         * program; the request starts nothing by itself (warning, G3). */
        int result = !c->dosbox || !d->shell || d->sh.gate ? -EPERM : desk_dosmode_request_guest(d,p.argument,(int)(p.flags & DESK_DOS_MODE_WARN),p.profile_key,p.startup_directory,(p.flags & DESK_DOS_MODE_GUEST)!=0);
        desk_message(&reply, DESK_TASK_RESULT, 16); desk_put32(reply.data + 4, p.serial);
        desk_put32(reply.data + 8, DESK_DOS_MODE); desk_put32(reply.data + 12, (uint32_t)result);
        desk_queue(d, i, &reply);
        fprintf(stderr, "[desktop] ms-dos mode request pid=%u warn=%u result=%d\n", c->pid, p.flags & DESK_DOS_MODE_WARN, result);
        break;
    }
    case DESK_TOUCHPAD_QUERY: {
        int result=c->program!=DESK_APP_CONTROL || !d->shell || d->sh.gate ? -EPERM :
            d->power.state ? -EBUSY : d->touchpad_query ? d->touchpad_query(d,&p.touchpad) : -ENODEV;
        desk_message(&reply,DESK_TOUCHPAD_RESULT,36); reply.data[0]=DESK_SHELL_VERSION;
        desk_put32(reply.data+4,p.serial); memcpy(reply.data+8,&p.touchpad,sizeof(p.touchpad));
        desk_put32(reply.data+32,(uint32_t)result); desk_queue(d,i,&reply); break;
    }
    case DESK_JOYSTICK: {
        int result=c->program!=DESK_APP_CONTROL || !d->shell || d->sh.gate ? -EPERM :
            d->power.state ? -EBUSY : d->joystick_control ? d->joystick_control(d,&p.joystick) : -ENODEV;
        desk_message(&reply,DESK_JOYSTICK_RESULT,112); reply.data[0]=DESK_SHELL_VERSION;
        desk_put32(reply.data+4,p.serial); memcpy(reply.data+8,&p.joystick,sizeof(p.joystick));
        desk_put32(reply.data+108,(uint32_t)result); desk_queue(d,i,&reply); break;
    }
    case DESK_INPUT_SETTINGS:
        if (!input_setting(d,i,&p)) input_state(d,i,0);
        break;
    case DESK_SETTINGS: {
        /* Control Panel settings use the real display callback and share
         * the shutdown guard with the other preference requests. */
        /* G3: Task Manager may open the Shut Down dialog (its File > Shut Down). */
        int taskman_power = c->taskman && p.request == DESK_SETTINGS_OPEN_POWER;
        /* fx-explorer: Files' Folder Options set the desktop icons' click style. */
        int files_click = c->program == DESK_APP_FILES && (p.request == DESK_SETTINGS_FOLDER_CLICK ||
                                                          p.request == DESK_SETTINGS_SHELLSTATE);   /* fx-sshchk round 5 */
        int32_t result = (c->program != DESK_APP_CONTROL && !taskman_power && !files_click) || !d->shell ? -EPERM : desk_session_busy(d) ? -EBUSY : 0;
        if (!result && p.request == DESK_SETTINGS_FOLDER_CLICK) result = desk_shell_folder_click(d, (int)p.values[0]);
        if (!result && p.request == DESK_SETTINGS_SHELLSTATE) desk_setting_changed(d, DESK_SETTING_SHELLSTATE);
        if (!result && p.request == DESK_SETTINGS_OPEN_POWER && desk_internal_open(d,DESK_INTERNAL_SHUTDOWN)<0) result=-ENOMEM;
        if (!result && p.request==DESK_SETTINGS_SAVER_PREVIEW) result=desk_saver_start(d,p.values[0]);
        if (!result && p.request==DESK_SETTINGS_PASSWORD_SET) result=desk_session_password_set(d);   /* sec-user-04 */
        if (!result && p.request == DESK_SETTINGS_RELOAD) { d->sh.want_reload |= 1; d->sh.user_reload=1; }
        if (!result && p.request == DESK_SETTINGS_PROGRAMS) {d->sh.want_reload |= 3;d->sh.want_programs=1;d->v3_links_next=0;d->v3_links_force|=DESK_LINKS_SCAN|DESK_LINKS_GAMES;}
        if (!result && (p.request == DESK_SETTINGS_DISPLAY || p.request == DESK_SETTINGS_DISPLAY_PREVIEW)) {
            if (d->display_reply_mode) result=-EBUSY;
            else {
                d->display_requested_rate=p.values[1];
                result=d->display_set ? d->display_set(d,(uint16_t)p.values[0]) : -ENOSYS;
                d->display_requested_rate=0;
            }
            if (!result && d->display_pending) {
                d->display_reply_client=i; d->display_reply_pid=c->pid;
                d->display_reply_serial=p.serial; d->display_reply_mode=(uint16_t)p.values[0];
                d->display_reply_preview=p.request==DESK_SETTINGS_DISPLAY_PREVIEW;
                break; /* reply only after the kernel accepts the complete new frame */
            }
        }
        if (!result && p.request == DESK_SETTINGS_MASTER && d->mixer_async) {
            result=d->mixer_reply_active ? -EBUSY : d->mixer_set ?
                d->mixer_set(d,p.values[0],p.values[1],p.values[2]) : -ENODEV;
            if(!result) {
                d->mixer_reply_active=1; d->mixer_reply_client=i; d->mixer_reply_pid=c->pid;
                d->mixer_reply_serial=p.serial; d->mixer_reply_request=DESK_SETTINGS;
                break;
            }
        }
        if (!result && p.request == DESK_SETTINGS_MASTER) {
            if (d->mixer_fd < 0) result = -ENODEV;
            else {
                d->sh.volume = (int)((p.values[0] + p.values[1]) / 2); d->sh.muted = (int)p.values[2];
                d->sh.want_mixer = 1;
                desk_damage_add(&d->damage, desk_taskbar(d), d->width, d->height);
            }
        }
        if (!result && (p.request == DESK_SETTINGS_SOUND_RELOAD || p.request == DESK_SETTINGS_SOUND_TEST ||
                        p.request == DESK_SETTINGS_AUDIO_TEST))
            result = d->sound_request ? d->sound_request(d,i,p.request,p.values[0],p.serial) : -ENODEV;
        if (result == DESK_SOUND_PENDING) break; /* hardware completion replies asynchronously */
        desk_message(&reply, DESK_TASK_RESULT, 16); desk_put32(reply.data + 4, p.serial);
        desk_put32(reply.data + 8, DESK_SETTINGS); desk_put32(reply.data + 12, (uint32_t)result);
        desk_queue(d, i, &reply);
        /* fx-ndis round 33 (lead decision 7): the Control Panel's "System
         * Settings Change" Yes restarts as Windows' RestartDialog does
         * (ExitWindowsEx(EWX_REBOOT)): programs are asked first (G3). */
        if (!result && p.request == DESK_SETTINGS_RESTART && c->program == DESK_APP_CONTROL) desk_session_begin(d, 1);
        break;
    }
    case DESK_SOUND:
        desk_sound(d,p.flags);
        break;
    case DESK_MIXER_SET: {
        /* Desktop-launched Volume Control, Music Player and Terminal use the master control handle. */
        int32_t result = !c->mixer ? -EPERM : d->power.state ? -EBUSY : d->mixer_reply_active ? -EBUSY : p.values[0] ? 0 : d->mixer_set ? d->mixer_set(d, p.width, p.height, p.flags) : -ENODEV;
        if (!result && p.values[0]) {
            struct ciuki_mixer_line line={.version=1,.size=sizeof(line),.line=p.values[0],.recording=p.values[1],
                .left=p.width,.right=p.height,.mute=p.values[1] ? 0 : p.flags,.selected=p.values[1] ? p.flags : 0};
            result=d->mixer_line ? d->mixer_line(d,&line) : -ENODEV;
        }
        if(!result && d->mixer_async) {
            d->mixer_reply_active=1; d->mixer_reply_client=i; d->mixer_reply_pid=c->pid;
            d->mixer_reply_serial=p.serial; d->mixer_reply_request=DESK_MIXER_SET;
            break;
        }
        desk_message(&reply, DESK_TASK_RESULT, 16); desk_put32(reply.data + 4, p.serial);
        desk_put32(reply.data + 8, DESK_MIXER_SET); desk_put32(reply.data + 12, (uint32_t)result);
        desk_queue(d, i, &reply);
        break;
    }
    case DESK_PONG:
        session_pong(d,i,p.serial);
        if (c->ping_pending && p.serial == c->serial) {
            c->ping_pending = c->ping_queued = 0; c->next_ping_ns = d->now_ns + 1000000000ull;
            if (c->unresponsive) {
                c->unresponsive = 0;
                unresponsive_record(d, c, 0, "pong");
                desk_damage_add(&d->damage, desk_outer(c), d->width, d->height);
                if (d->shell) desk_damage_add(&d->damage, desk_task_button(d, i), d->width, d->height);
            }
        }
        break;
    default: break;
    }
}
static void v3_restore_poll(struct desktop *d,uint64_t now,int frame_complete)
{
    if (d->v3_restoring) {
        uint64_t elapsed=now>=d->v3_restore_started ? now-d->v3_restore_started : 0;
        int complete=!d->v3_lease_state && d->presents>d->v3_restore_presents &&
            (frame_complete || (!d->damage.count && !d->present_damage.count));
        /* Publish the acknowledgement before diagnostics can block. */
        if (complete) {d->v3_restoring=0;__atomic_store_n(&d->v3_restore_watchdog_pending,0,__ATOMIC_RELEASE);}
        if (complete || (!d->v3_restore_reported && elapsed>=2000000000ull)) {
            d->v3_restore_reported=1;
            fprintf(stderr,"[win32] display restore elapsed_ms=%llu result=%d\n",
                (unsigned long long)(elapsed/1000000),complete && elapsed<=2000000000ull ? 0 : -ETIMEDOUT);
        }
    }
}
/* Called only after the compositor has proved a complete desktop repaint. */
void desk_v3_restore_frame(struct desktop *d,uint64_t now)
{ v3_restore_poll(d,now,1); }
/* G10: no input polling; heartbeat plus the explicit idle/frame deadline. */
static void saver_damage(struct desktop *d)
{
    d->copy_pending=0; d->scanout_valid=d->frame_valid=d->cursor_valid=0;
    d->cursor_dirty=1;
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
}
static int saver_suppressed(const struct desktop *d)
{
    if (!d->shell || d->sh.gate || d->sh.user_gate || d->saver_external_running || d->saver_display_inhibited || desk_session_busy(d) || d->v3_lease_state ||
        d->v3_restoring || d->drag>=0 || d->sh.dnd.active) return 1;
    if (d->focus>=0) {
        const struct desk_client *c=&d->clients[d->focus];
        if (c->window && !c->minimized && c->frame.x<=0 && c->frame.y<=0 &&
            c->frame.w>=(int)d->width && c->frame.h>=(int)d->height) return 1;
        /* fx-pif: Misc "Allow screen saver" cleared (Windows 98: no saver
         * while that MS-DOS program is in the foreground). */
        if (c->window && !c->minimized && c->dosbox && c->dos_policy && !(c->dos_flags&DESK_DOS_SAVER)) return 1;
    }
    return 0;
}
void desk_saver_config(struct desktop *d)
{
    if (!d->screen_control) return;
    struct ciuki_screen_control q={.version=CIUKI_SCREEN_VERSION,.size=sizeof(q),
        .action=CIUKI_SCREEN_CONFIG,.enabled=(uint32_t)d->sh.cfg.saver_enabled,
        .timeout=(uint32_t)d->sh.cfg.saver_seconds,.saver=(uint32_t)d->sh.cfg.saver_kind,
        .monitor_seconds=(uint32_t)d->sh.cfg.monitor_seconds};
    if (!d->screen_control(&q)) d->saver_poll=0;
    d->saver_idle=d->now_ns; d->monitor_failed=0; d->monitor_retries=0; d->monitor_retry_ns=0;
}
/* sec-user-06: the saver's start and dismissal, also in quiet boots. The
 * security suites check that a dismissed password-protected saver locks
 * through LOGON (contract 4.3) before the desktop is shown again. */
static void saver_record(const struct desktop *d, const char *source, int lock)
{
    char line[120];
    int n=source ? snprintf(line,sizeof(line),"[desktop] saver start kind=%u source=%s",(unsigned)d->saver_kind,source) :
                   snprintf(line,sizeof(line),"[desktop] saver wake protect=1 lock=%d",lock);
    if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
}
int desk_saver_start(struct desktop *d, unsigned kind)
{
    if (kind>2) return -EINVAL;
    if (d->screen_control) {
        struct ciuki_screen_control q={.version=CIUKI_SCREEN_VERSION,.size=sizeof(q)};
        int e=d->screen_control(&q);
        if (e) return e;
        d->saver_display_inhibited=q.inhibited!=0;
    }
    if (saver_suppressed(d) || d->monitor_off) return -EBUSY;
    d->saver_active=1; d->saver_preview=1; d->saver_poll=0; d->saver_kind=kind; d->saver_frame=d->now_ns;
    saver_damage(d); return 0;
}
static int saver_monitor_off(struct desktop *d, int state)
{
    if (d->monitor_off) return 0;
    /* DPMS suspends display grants. Publish a black frame while drawing is
     * still permitted, so firmware wake cannot expose the previous desktop. */
    unsigned active=d->saver_active,kind=d->saver_kind;
    d->saver_active=1; d->saver_kind=0;
    uint64_t before=d->presents;
    int e=desk_redraw(d);
    d->saver_active=active; d->saver_kind=kind;
    saver_damage(d);
    if (e || d->presents==before) return -EAGAIN;
    e=d->monitor_power ? d->monitor_power(state) : -ENOSYS;
    if (!e) d->monitor_off=1;
    return e;
}
static int saver_wake(struct desktop *d)
{
    /* Gate first: even a DPMS wake must never scan out the old desktop.
     * Suppression can also terminate a protected saver without input. */
    int protect=(d->saver_active && !d->saver_preview) || (d->monitor_off && !d->saver_preview);
    if (d->logon_session) {
        /* sec-user-04: LOGON's trusted gate before the desktop is restored.
         * The pre-DPMS black frame conceals scanout, so the monitor wakes
         * first (a concealed session may not change DPMS); a failed lock
         * keeps the saver (fail closed). */
        if (protect) {
            if (d->monitor_off) {
                int e=d->monitor_power ? d->monitor_power(-1) : -ENOSYS;
                if (e) return e;
                d->monitor_off=0; saver_damage(d);
            }
            int e=desk_session_saver_lock(d);
            saver_record(d,NULL,e);   /* sec-user-06: 0 locked (or no saver password) */
            if (e) {
                /* A DPMS-only wake has no saver to keep: conceal with the blank one. */
                if (!d->saver_active) { d->saver_active=1; d->saver_kind=0; d->saver_frame=d->now_ns; saver_damage(d); }
                return e;
            }
        }
    } else if (protect)
        desk_session_lock(d);
    if (d->monitor_off) {
        /* The pre-DPMS black frame conceals scanout until grants resume. */
        int e=d->monitor_power ? d->monitor_power(-1) : -ENOSYS;
        if (e) return e;
        d->monitor_off=0; saver_damage(d);
    }
    if (d->saver_active) { d->saver_active=0; saver_damage(d); }
    d->saver_preview=0;
    return 0;
}
int desk_saver_display_required(struct desktop *d)
{
    if (!d->shell) return 0;
    d->saver_idle=d->now_ns; d->monitor_failed=0; d->monitor_retries=0; d->monitor_retry_ns=0;
    if (!d->saver_active && !d->monitor_off) return 0;
    unsigned monitor=(unsigned)d->monitor_off;
    int e=saver_wake(d);
    d->saver_poll=0;
    char line[96];   /* the self-test woke the display: no input event, nothing consumed */
    int n=snprintf(line,sizeof(line),"[desktop] saver wake source=selftest monitor=%u result=%d",monitor,e);
    if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
    return e ? e : 1;
}
/* fx-areafix item 1: a running area self-test needs the display, as
 * SetThreadExecutionState(ES_DISPLAY_REQUIRED|ES_CONTINUOUS) keeps it on in
 * Windows: the idle monitor-off does not fire and a monitor found off is
 * woken. That flag does not stop the screen saver; the driver's requests
 * restart the idle timer as activity (desk_saver_display_required). */
static int saver_display_required(const struct desktop *d)
{ return desk_areatest_active && desk_areatest_active(d); }
int desk_saver_input(struct desktop *d, const struct ciuki_input_event *e)
{
    if (e->type==CIUKI_INPUT_RESYNC) return 0;
    if (e->type==CIUKI_INPUT_MOTION && !e->value && !e->value2) return 0;
    int consumed=d->saver_active || d->monitor_off;
    d->saver_idle=d->now_ns; d->monitor_failed=0; d->monitor_retries=0; d->monitor_retry_ns=0;
    if (consumed) {
        (void)saver_wake(d);
        /* RESYNC cancels held keys/buttons, including keys pressed before
         * a forced saver start. The dismissing click never reaches an app. */
        struct ciuki_input_event reset={.type=CIUKI_INPUT_RESYNC};
        desk_input(d,&reset);
        d->saver_poll=0;
    }
    return consumed;
}
/* fx-powerdisp: power-policy.md item 6 merged. Windows 98's Turn off
 * monitor is the active power scheme's timer for the current source (G11
 * computed it but DPMS still read G10's monitor_seconds, which no page sets
 * any more); G10's value applies until the first power record. */
static uint64_t saver_monitor_seconds(const struct desktop *d)
{
    return d->sh.power_status.version==CIUKI_POWER_VERSION ? (uint64_t)d->sh.power_monitor_seconds :
           d->sh.cfg.monitor_seconds>0 ? (uint64_t)d->sh.cfg.monitor_seconds : 0;
}
/* fx-idlework2: when the saver next needs the loop. Windows 98's USER starts
 * the screen saver from its own idle timer (WM_SYSCOMMAND SC_SCREENSAVE
 * after SPI_GETSCREENSAVETIMEOUT seconds without input) and nothing polls:
 * with /dev/session (session_events>0) the policy query runs only when the
 * kernel reports a change (saver_poll 0) and the wait carries the idle
 * deadlines (saver start, monitor off) and the running saver's frames.
 * Without it the former 1 s query cadence remains. While the saver is
 * suppressed no idle deadline is armed: suppression ends on a turn
 * (window, session or inhibition event) and the idle time restarts there. */
uint64_t desk_saver_deadline(const struct desktop *d, uint64_t now)
{
    if (!d->shell || d->sh.gate || d->power.state) return UINT64_MAX;
    uint64_t next=UINT64_MAX;
    if (d->screen_control) {
        if (!d->saver_poll) next=now;
        else if (d->session_events<=0) next=d->saver_poll;
        else if (d->saver_poll!=UINT64_MAX) next=d->saver_poll;
    } else if (d->session_events<=0) next=d->saver_poll ? d->saver_poll : now+1000000000ull;
    if (d->saver_active && !d->monitor_off && d->saver_frame!=UINT64_MAX && d->saver_frame<next) next=d->saver_frame;
    if (d->session_events<=0 || saver_suppressed(d) || !d->saver_idle) return next;
    if (!d->saver_active && d->sh.cfg.saver_enabled && d->sh.cfg.saver_seconds>0) {
        uint64_t due=d->saver_idle+(uint64_t)d->sh.cfg.saver_seconds*1000000000ull;
        if (due<next) next=due;
    }
    uint64_t monitor=saver_display_required(d) ? 0 : saver_monitor_seconds(d);
    if (!d->monitor_off && !d->monitor_failed && monitor) {
        uint64_t due=d->saver_idle+monitor*1000000000ull;
        if (d->monitor_retry_ns>due) due=d->monitor_retry_ns;   /* fx-followups8: the back-off after a busy refusal */
        if (due<next) next=due;
    }
    return next;
}
void desk_saver_tick(struct desktop *d)
{
    if (!d->shell) return;
    if (!d->saver_idle) d->saver_idle=d->now_ns;
    int suppressed=saver_suppressed(d);
    if (suppressed) {
        d->saver_idle=d->now_ns;
        (void)saver_wake(d);
    } else if (d->saver_suppressed_seen && d->session_events>0) {
        /* fx-idlework2: the idle time restarts where the suppression ended.
         * The 1 s cadence (no /dev/session) reset it on every suppressed
         * tick; event-driven ticks are sparse, so the last one may be old. */
        d->saver_idle=d->now_ns;
    }
    d->saver_suppressed_seen=suppressed;
    if (d->screen_control && d->now_ns>=d->saver_poll) {
        struct ciuki_screen_control q={.version=CIUKI_SCREEN_VERSION,.size=sizeof(q)};
        /* fx-idlework2: with /dev/session the next query waits for its
         * screen serial (a program's SPI/SC_* request, an external saver,
         * the end of a full-screen owner); else once a second. */
        d->saver_poll=d->session_events>0 ? UINT64_MAX : d->now_ns+1000000000ull;
        if (!d->screen_control(&q)) {
            d->saver_display_inhibited=q.inhibited!=0;
            d->saver_external_running=q.running && !d->saver_active && !d->saver_reported;
            d->sh.cfg.saver_enabled=(int)q.enabled; d->sh.cfg.saver_seconds=(int)q.timeout;
            d->sh.cfg.saver_kind=(int)q.saver; d->sh.cfg.monitor_seconds=(int)q.monitor_seconds;
            if (q.sequence!=d->saver_sequence) {
                d->saver_sequence=q.sequence;
                if (q.flags&CIUKI_SCREEN_PERSIST) d->sh.want_save=1;
                if (q.command==0xf140 && !desk_saver_start(d,q.argument<0 ? q.saver : (unsigned)q.argument)) {
                    d->saver_preview=0; saver_record(d,"command",0);   /* sec-user-06: SC_SCREENSAVE */
                }
                if (q.command==0xf170 && !saver_suppressed(d)) {
                    if (q.argument==-1) (void)saver_wake(d);
                    else if (d->monitor_power) {
                        (void)saver_monitor_off(d,q.argument);
                    }
                }
            }
            q.action=CIUKI_SCREEN_STATUS;
            q.value=(int)(d->saver_active!=d->saver_reported ? d->saver_active : q.running);
            d->saver_reported=d->saver_active;
            (void)d->screen_control(&q);
        }
    }
    if (saver_suppressed(d)) return;
    /* A run's idle monitor-off does not fire; an explicit SC_MONITORPOWER
     * still may (as in Windows), and the driver's next request wakes it. */
    int required=saver_display_required(d);
    uint64_t idle=d->now_ns>=d->saver_idle ? d->now_ns-d->saver_idle : 0;
    if (!d->saver_active && d->sh.cfg.saver_enabled && d->sh.cfg.saver_seconds>0 &&
        idle>=(uint64_t)d->sh.cfg.saver_seconds*1000000000ull)
        if (!desk_saver_start(d,(unsigned)d->sh.cfg.saver_kind)) { d->saver_preview=0; saver_record(d,"idle",0); }
    uint64_t monitor=required ? 0 : saver_monitor_seconds(d);   /* fx-areafix item 1 */
    if (!d->monitor_off && !d->monitor_failed && monitor &&
        idle>=monitor*1000000000ull && d->now_ns>=d->monitor_retry_ns) {
        int e=saver_monitor_off(d,2);
        if (!e) { d->monitor_retries=0; d->monitor_retry_ns=0; }
        else if (e==-EBUSY && d->monitor_retries<DESK_MONITOR_RETRIES) {
            /* fx-followups8 (fx-m64true review R4): the display service refused for a moment (a 2D operation
             * or a mode change in flight on a native desktop, where no firmware DPMS may run): ask again
             * after a back-off of 1, 2, 4 and 8 seconds instead of leaving the panel lit until the next
             * input. A refusal that is no busy one (no DPMS at all) is final for this idle period. */
            d->monitor_retry_ns=d->now_ns+desk_monitor_backoff_ns(++d->monitor_retries);
        } else {
            d->monitor_failed=1;
            snprintf(d->notice,sizeof(d->notice),_("Monitor power is unavailable (%d)."),-e);
        }
    }
    if (d->saver_active && !d->monitor_off && d->now_ns>=d->saver_frame) {
        saver_damage(d); d->saver_frame=d->saver_kind ? d->now_ns+50000000ull : UINT64_MAX;
    }
}

/* Keep the IPC budget shared by the live desktop and its host replay. */
void desk_receive_turn(struct desktop *d, int i,
    int (*receive)(int, struct ciuki_message *, uint32_t))
{
    if (i<0 || i>=DESK_CLIENTS || !receive) return;
    struct desk_client *c=&d->clients[i];
    if (c->channel<0 || c->v3_peer || c->spawn_pending) { desk_flush(d,i); return; }
    if ((d->animation.active || d->animation.hold.active) && d->time_ns && client_clock(d)>=d->next_frame_ns) return;
    if (c->launch_origin_pending && d->launch_pid_origin) {
        /* fx-areafix item 2: until this PID's own launch has recorded its
         * origin (or no origin-recording launch is in flight); review r1:
         * at most 2 s, then the origin is resolved from what is recorded. */
        int owed=d->launch_pid_pending ? d->launch_pid_pending(d,c->pid) : !!d->launch_pid_origin(d,0);
        uint64_t now=client_clock(d);
        if (owed && c->launched_ns && now>=c->launched_ns && now-c->launched_ns<2000000000ull) return;
        if (owed) fprintf(stderr,"[desktop] launch origin wait expired pid=%u\n",(unsigned)c->pid);
        c->launch_origin=d->launch_pid_origin(d,c->pid);
        if (!c->fg_grant_ns && d->launch_pid_granted) c->fg_grant_ns=d->launch_pid_granted(d,c->pid);
        c->launch_origin_pending=0;
    }
    c->rx_tracked=1;
    c->rx_empty_ns=0;
    uint64_t until=0;
    if ((d->animation.active || d->animation.hold.active) && d->time_ns) {
        uint64_t now=client_clock(d);
        until=now+DESK_FRAME_NS/8u;
        if (d->next_frame_ns<until) until=d->next_frame_ns;
    }
    for (unsigned n=0;n<16 && c->channel>=0 && !c->v3_peer && !c->spawn_pending;n++) {
        /* Do not enter even the first request after the frame is due.
         * One request may be non-preemptible, but sixteen expensive
         * handlers must not run through a motion's deadline. A budget exit
         * is not EAGAIN and cannot prove that a PONG was absent. */
        if ((d->animation.active || d->animation.hold.active) && d->time_ns && client_clock(d)>=until) break;
        struct ciuki_message m;
        /* The first DAMAGE can start the motion inside desk_receive. Time
         * that request too, including snapshot work before active is set. */
        uint64_t before=client_clock(d);
        int r=receive(c->channel,&m,DONTWAIT);
        int saved_errno=errno;
        if (r==1) desk_receive(d,i,&m);
        uint64_t end=(d->animation.active || d->animation.hold.active || d->workload_trace) ? client_clock(d) : 0;
        /* The shared endpoint precedes every recorder hook. */
        DESK_TRACE(d,DT_CALL,0x20000u,before,end,r,i,r==1 && m.length>=2 ? m.data[1] : 0);
        if (r!=1) errno=saved_errno;
        if ((d->animation.active || d->animation.hold.active) && end>=before && end-before>d->animation.stats.receive_max_ns) {
            d->animation.stats.receive_max_ns=end-before;
            d->animation.stats.receive_type=r==1 && m.length>=2 ? m.data[1] : 0;
        }
        if (r!=1) {
            if (r<0 && errno==EAGAIN) c->rx_empty_ns=client_clock(d);
            else if (!r || errno!=EINTR) desk_drop_client(d,i);
            break;
        }
    }
    desk_flush(d,i);
}

int desk_receive_skip(struct desktop *d, int i, uint64_t polled_ns)
{
    if (i<0 || i>=DESK_CLIENTS) return 0;
    struct desk_client *c=&d->clients[i];
    /* A transport this turn must read: never received, its last turn ended
     * on the 16-message budget (no EAGAIN), a launch origin still owed, or
     * one desk_receive_turn only flushes. */
    if (c->channel<0 || c->v3_peer || c->spawn_pending || c->launch_origin_pending ||
        !c->rx_tracked || !c->rx_empty_ns) return 0;
    /* Nothing was queued from before that poll to its return: an empty
     * queue at polled_ns is the EAGAIN the PING expiry needs. */
    if (polled_ns>c->rx_empty_ns) c->rx_empty_ns=polled_ns;
    if (c->tx_count) desk_flush(d,i);
    return 1;
}

void desk_heartbeat(struct desktop *d, uint64_t now)
{
    d->now_ns = now;
    desk_sizemove_sweep(d);   /* fx-w32resize */
    desk_saver_tick(d);
    desk_modal_alert_tick(d);   /* fx-owned-dialogs */
    for (int i=0;i<DESK_CLIENTS;i++) flash_tick(d,i);
    desk_display_recovery_poll(d);
    desk_v3_present_update(d);
    if (d->v3_lease_poll) d->v3_lease_poll(d);
    if (d->v3_lease_state) exclusive_liveness(d);
    if (d->v3_lease_state==2) desk_v3_revoke(d);
    v3_restore_poll(d,now,0);
    if(d->v3_reactivate_pending && !d->v3_restoring) {
        int i=d->v3_reactivate_pending-1;
        if(d->focus==i)desk_v3_reactivate(d,i);else d->v3_reactivate_pending=0;
    }
    if (now / 1000000000ull != d->clock_second) {
        d->clock_second = now / 1000000000ull;
        if (!d->shell) desk_damage_add(&d->damage, (struct desk_box){(int32_t)d->width - 120,
            0, 120, DESK_TOPBAR}, d->width, d->height);
    }
    for (int i = 0; i < DESK_CLIENTS; i++) {
        struct desk_client *c = &d->clients[i];
        if (c->channel >= 0 && c->version==DESK_V3_VERSION && !c->v3_peer) v3_check_silent(d,i);
        if (c->v3_busy) v3_busy_verdict(d,i);   /* fx-t23logs D1 */
    }
    for (int i = 0; i < DESK_CLIENTS; i++) {
        struct desk_client *c = &d->clients[i];
        if (!desk_ping_tracked(d,c)) continue;
        /* fx-idlework: only a window the desktop queued something for since
         * its last PING; fx-q3msg: at the 5 s cadence during a lease. */
        if (!c->ping_pending && c->ping_owed && now >= desk_ping_due(d,c) && c->tx_count < DESK_TX_MAX) {
            struct ciuki_message m;
            desk_message(&m, DESK_PING, 8); desk_put32(m.data + 4, ++c->serial);
            desk_queue(d, i, &m); c->ping_pending = 1; c->ping_queued = 1; c->ping_sent_ns = now; c->ping_owed = 0;
            session_ping_sent(d,i);
        }
        /* A bounded IPC turn may leave a PONG queued. Only EAGAIN on this
         * transport after the deadline proves there is no answer to read.
         * V3 windows share their anchor's receive queue. Direct protocol
         * fixtures bypass receiving and retain their explicit drain clock. */
        struct desk_client *transport=c->v3_peer ? &d->clients[c->v3_peer-1] : c;
        uint64_t drained=transport->rx_tracked ? transport->rx_empty_ns : d->drain_ns;
        int observed=(!transport->rx_tracked && !drained) || drained>=c->ping_sent_ns+5000000000ull;
        if (c->ping_pending && !c->ping_queued && now >= c->ping_sent_ns && now - c->ping_sent_ns >= 5000000000ull && !c->unresponsive &&
            observed) {
            c->unresponsive = 1;
            unresponsive_record(d, c, 1, "ping");
            if (c->window) desk_damage_add(&d->damage, desk_outer(c), d->width, d->height);
            if (c->window && d->shell) desk_damage_add(&d->damage, desk_task_button(d, i), d->width, d->height);
        }
    }
    if (d->shell) desk_close_timeouts(d);
    if (d->session.state) desk_session_tick(d);
    if (d->dosmode.state) desk_dosmode_tick(d);
    desk_animation_tick(d); desk_tip_tick(d); desk_cursor_update(d);
}
/* fx-turncost: what desk_heartbeat must handle on the turn it changes, not
 * within its period (desktop.c, turn_due.h). Everything else it does is
 * timed (PING and hang verdicts, busy marks, close and session timeouts,
 * the saver's idle deadlines, alert flashes, tooltip steps: each is a
 * deadline of desktop_pause_ns, and a turn that reaches one runs the
 * heartbeat) or a periodic check (the presenter's ownership query during
 * a lease, display recovery, silent transports, launch placeholders,
 * cursor refresh) that runs at least every DESK_DUE_PERIOD_NS. Message
 * handlers that change the pointer call desk_cursor_update themselves. */
int desk_heartbeat_owed(const struct desktop *d)
{
    return !d->shell || d->sh.gate || d->power.state || d->session.state || d->dosmode.state ||
        (d->v3_lease_state!=0 && d->v3_lease_state!=1) ||   /* a lease to revoke or reconcile (desk_v3_revoke) */
        d->v3_reactivate_pending || d->v3_restoring || d->animation.active;
}

/* A bounded /Programs entry parser, independent of directory enumeration order.
 * This is an admission filter, never a replacement for kernel ELF validation. */
int desk_program_insert(struct desk_program *programs, unsigned *program_count,
                        const char *name, const uint8_t *elf, size_t n)
{
    size_t len = 0;
    if (!name || !elf) return 0;
    while (name[len] && len < 64) {
        unsigned char c = (unsigned char)name[len++];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_')) return 0;
    }
    if (!len || len == 64 || name[0] == '.' ||
        n < 52 || memcmp(elf,"\177ELF\1\1\1",7) ||
        elf[16] != 2 || elf[17] || elf[18] != 3 || elf[19] ||
        desk_get32(elf+20) != 1 || elf[40] != 52 || elf[41]) return 0;
    char lower[64];
    for (size_t k=0; k<=len; k++) lower[k] = name[k]>='A' && name[k]<='Z' ? name[k]+32 : name[k];
    if (!strcmp(lower,"desktop")) return 0;
    unsigned at = 0;
    while (at < *program_count && strcmp(programs[at].name,name) < 0) at++;
    if (at < *program_count && !strcmp(programs[at].name,name)) return 0;
    if (at >= DESK_MENU_MAX) return 0;
    unsigned count = *program_count < DESK_MENU_MAX ? *program_count+1 : DESK_MENU_MAX;
    memmove(programs+at+1,programs+at,(count-at-1)*sizeof(*programs));
    struct desk_program *p = &programs[at];
    memcpy(p->name,name,len+1);
    const char *test_path=desk_test_program_path(name);
    if (test_path) snprintf(p->path,sizeof(p->path),"%s",test_path);
    else snprintf(p->path,sizeof(p->path),"/Programs/%s",name);
    *program_count = count;
    return 1;
}
int desk_program_add(struct desktop *d, const char *name, const uint8_t *elf, size_t n)
{ return desk_program_insert(d->programs,&d->program_count,name,elf,n); }
void desk_shell_enable(struct desktop *d)
{
    if (d->shell) return;
    d->shell = 1;
    d->sh.autoplay.workspace=ap_workspace_create();
    /* desktop.c loads desktop.cfg first; otherwise the built-in defaults. */
    if (!d->sh.cfg.theme[0]) desk_shell_reset(d);
    /* The automated crash-isolation gate scripts specify pixel distances at neutral
     * speed. Use an explicit linear pointer profile in that runtime session,
     * shared by the guest and host replay. Normal sessions keep acceleration. */
    if (d->sh.gate) d->sh.cfg.mouse_acceleration=0;
    desk_shell_prepare_icons(d);
    d->sh.icon_selected = d->sh.click_icon = -1;
    d->sh.web_press_icon = d->sh.web_point_icon = -1;   /* fx-explorer */
    for (int i=0; i<DESK_CLIENTS; i++) if (d->clients[i].window)
        desk_move(d,i,d->clients[i].frame.x,d->clients[i].frame.y);
    desk_shell_apply(d);
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},d->width,d->height);
}
/* ---- fx-owned-dialogs: owned windows of native (v2) clients ------------
 * Windows 98 model (docs/design/owned-windows.md): CreateWindowEx with an
 * owner; DialogBox and MessageBox create owned windows. */
static void owned_refuse(struct desktop *d, int anchor, unsigned n, const char *why)
{
    struct desk_client *a=&d->clients[anchor]; struct ciuki_message m;
    fprintf(stderr,"[desktop] owned window refused pid=%u window=%u n=%u: %s\n",a->pid,a->window_id,n,why);
    desk_message(&m,DESK_CLOSED,4); m.data[0]=DESK_SHELL_VERSION; m.data[2]=(uint8_t)a->minor; m.data[3]=(uint8_t)n;
    desk_queue(d,anchor,&m);
}
static void owned_receive(struct desktop *d, int i, const struct ciuki_message *m)
{
    struct desk_client *a=&d->clients[i];
    unsigned n=m->data[3];
    struct desk_packet p;
    /* Only the authenticated connection of a created native window may own
     * windows; anything else is the protocol error it was before. */
    if (a->channel<0 || a->v3_peer || !a->hello || a->version!=DESK_SHELL_VERSION || !a->window ||
        !m->sender_pid || (a->pid && a->pid!=m->sender_pid) || m->data[0]!=DESK_SHELL_VERSION ||
        m->data[2]!=a->minor || n>DESK_OWNED_MAX) {
        close_attachments(d,m,-1); desk_drop_client(d,i); return;
    }
    int k=desk_owned_slot(d,i,n);
    if (m->data[1]!=DESK_OWNED_WINDOW) {
        /* A window the desktop already closed (its owner went, it was
         * refused): its late traffic is dropped alone. */
        if (k<0) { close_attachments(d,m,-1); return; }
        desk_receive(d,k,m);
        return;
    }
    if (!desk_parse(m,1,NULL,&p)) { close_attachments(d,m,-1); desk_drop_client(d,i); return; }
    if (k>=0) { owned_refuse(d,i,n,"in use"); return; }   /* l10n-ignore: diagnostic record */
    int owner=p.index ? desk_owned_slot(d,i,p.index) : i;
    if (owner<0 || !d->clients[owner].window) { owned_refuse(d,i,n,"no owner"); return; }   /* l10n-ignore: diagnostic record */
    int slot=-1;
    for (int j=0;j<DESK_CLIENTS;j++) if (d->clients[j].channel<0 && !d->clients[j].internal) { slot=j; break; }
    int tier=DESK_SLOT_PROGRAM;
    if (slot>=0 && !desk_slot_available(d,DESK_SLOT_PROGRAM)) {
        /* As a v3 prompt: the modal prompt of a program being closed may
         * take the emergency slot (review P2-6). */
        if ((p.style&DESK_V3_MODAL) && process_being_closed(d,a->pid) && desk_slot_available(d,DESK_SLOT_PROMPT)) tier=DESK_SLOT_PROMPT;
        else { slot=-1; slot_refused(d,"owned window",a->pid); }   /* l10n-ignore: diagnostic record */
    }
    if (slot<0) { owned_refuse(d,i,n,"no slot"); return; }   /* l10n-ignore: diagnostic record */
    struct desk_client *c=&d->clients[slot]; memset(c,0,sizeof(*c));
    c->slot_tier=tier; c->channel=a->channel; c->surface=-1;
    c->hello=1; c->version=a->version; c->minor=a->minor; c->pid=a->pid;
    c->v3_peer=(unsigned)i+1; c->owned_sub=n;
    c->owner_id=d->clients[owner].window_id;
    c->v3_style=p.style|(d->clients[owner].v3_style&DESK_V3_TOPMOST);
    c->owned_at=(int)p.flags; c->owned_x=p.x; c->owned_y=p.y;
    c->owned_alt_x=(int32_t)p.ui_x; c->owned_alt_y=(int32_t)p.ui_y;
    c->launch_origin=a->launch_origin;
    memcpy(c->application,a->application,sizeof(c->application));
    memcpy(c->application_path,a->application_path,sizeof(c->application_path));
    memcpy(c->image,a->image,sizeof(c->image));
}
/* fx-bc-ax8: the user ended moving an owned tool window: its owner learns
 * the new place (protocol.h DESK_OWNED_WINDOW, the 28-byte CONFIGURE). */
void desk_owned_moved(struct desktop *d, int i)
{
    if (i<0 || i>=DESK_CLIENTS) return;
    struct desk_client *c=&d->clients[i];
    if (!c->window || !c->owned_sub || (c->v3_style&3)!=DESK_V3_TOOL || c->version==DESK_V3_VERSION) return;
    configure(d,i,1);
}
/* fx-bc-ax8: the caption of an owned tool window was double-clicked. */
void desk_owned_caption(struct desktop *d, int i)
{
    if (i<0 || i>=DESK_CLIENTS) return;
    struct desk_client *c=&d->clients[i]; struct ciuki_message m;
    if (!c->window || !c->owned_sub || (c->v3_style&3)!=DESK_V3_TOOL || c->version==DESK_V3_VERSION) return;
    desk_message(&m,DESK_OWNED_CAPTION,4);   /* byte 3 added by desk_queue */
    desk_queue(d,i,&m);
}
struct desk_box desk_owned_place(const struct desktop *d, int i)
{
    const struct desk_client *c=&d->clients[i];
    struct desk_box f=c->frame, work=desk_work_area(d);
    int owner=window_by_id(d,c->owner_id);
    struct desk_box o=owner>=0 && !d->clients[owner].minimized ? d->clients[owner].frame : work;
    if (c->owned_at && owner>=0) {
        struct desk_box content=desk_content(&d->clients[owner]);
        f.x=content.x+c->owned_x; f.y=content.y+c->owned_y;
        /* fx-owned-dialogs-2: a pop-up that does not fit takes its other
         * place when that one fits (a menu opens upward or to the left of
         * the point, a cascade on the left of its parent, a list drops up,
         * a tooltip goes above the pointer: TrackPopupMenuEx, CBS_DROPDOWN). */
        int32_t ax=content.x+c->owned_alt_x, ay=content.y+c->owned_alt_y;
        if (f.x+f.w>work.x+work.w && ax!=f.x && ax>=work.x) f.x=ax;
        if (f.y+f.h>work.y+work.h && ay!=f.y && ay>=work.y) f.y=ay;
    } else { f.x=o.x+(o.w-f.w)/2; f.y=o.y+(o.h-f.h)/2; }
    if (f.x+f.w>work.x+work.w) f.x=work.x+work.w-f.w;
    if (f.y+f.h>work.y+work.h) f.y=work.y+work.h-f.h;
    if (f.x<work.x) f.x=work.x;
    if (f.y<work.y) f.y=work.y;
    return f;
}
/* "An owned window is hidden when its owner is minimized"; restoring the
 * owner shows them again. Hidden windows are not told (Win32 owned popups
 * keep their own show state); the whole chain follows. */
void desk_owned_show(struct desktop *d, int i, int show)
{
    if (i<0 || i>=DESK_CLIENTS || !d->clients[i].window_id) return;
    uint32_t id=d->clients[i].window_id;
    for (int k=0;k<DESK_CLIENTS;k++) {
        struct desk_client *c=&d->clients[k];
        if (!c->window || c->owner_id!=id || k==i) continue;
        if (!show && !c->minimized) { c->minimized=1; c->owner_hidden=1; }
        else if (show && c->owner_hidden) {
            /* fx-q3tab: one its program hid meanwhile (minimized==2) stays hidden. */
            c->owner_hidden=0;
            if (c->minimized!=1) continue;
            c->minimized=0;
        }
        else continue;
        desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
        desk_owned_show(d,k,show);
    }
}
static int owner_root(const struct desktop *d, int i)
{
    for (unsigned n=0; i>=0 && n<DESK_CLIENTS && d->clients[i].owner_id && !d->clients[i].promoted; n++) {
        int o=window_by_id(d,d->clients[i].owner_id);
        if (o<0) break;
        i=o;
    }
    return i;
}
/* The task a window belongs to is active: it or a window it owns has the focus. */
int desk_task_active(const struct desktop *d, int i)
{ return i>=0 && d->focus>=0 && owner_root(d,d->focus)==i; }
int desk_window_slot(const struct desktop *d, uint32_t id) { return window_by_id(d,id); }
/* fx-owned-dialogs-2: Windows 98 menus, combo lists and tooltips capture the
 * pointer while shown: a press anywhere else ends them (the menu loop's
 * WM_CANCELMODE, CBN_CLOSEUP). A press inside the pop-up, or on its owner's
 * client area (where the program itself closes it and eats the press, as
 * the menu loop does), leaves it to the program. */
void desk_popups_dismiss(struct desktop *d, int hit, int32_t x, int32_t y)
{
    for (int k=0;k<DESK_CLIENTS;k++) {
        struct desk_client *c=&d->clients[k];
        if (!desk_noactivate(c) || c->minimized || k==hit || c->close_pending) continue;
        int owner=window_by_id(d,c->owner_id);
        if (owner>=0 && owner==hit && desk_contains(desk_content(&d->clients[owner]),x,y)) continue;
        if (hit>=0 && desk_noactivate(&d->clients[hit]) && d->clients[hit].v3_peer==c->v3_peer) continue;   /* another pop-up of the same menu */
        struct ciuki_message m; desk_message(&m,DESK_CLOSE_REQUEST,4);
        desk_queue(d,k,&m);
    }
}
int desk_routed_target(const struct desktop *d)
{
    int k=d->routed_popup ? window_by_id(d,d->routed_popup) : -1;
    return k>=0 ? k : d->focus;
}
void desk_modal_alert(struct desktop *d, int modal)
{
    if (modal<0 || modal>=DESK_CLIENTS || !d->clients[modal].window) return;
    struct desk_client *c=&d->clients[modal];
    desk_sound(d,SOUND_INFORMATION);   /* MessageBeep(MB_OK): the default beep */
    c->alert_flashes=6; c->alert_ns=d->now_ns+DESK_ALERT_FLASH_NS; c->flash=1;
    desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
}
void desk_modal_alert_tick(struct desktop *d)
{
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d->clients[i];
        if (!c->alert_flashes || d->now_ns<c->alert_ns) continue;
        if (!c->window) { c->alert_flashes=0; continue; }
        c->alert_flashes--; c->flash=c->alert_flashes&1; c->alert_ns=d->now_ns+DESK_ALERT_FLASH_NS;
        if (!c->alert_flashes) c->flash=0;
        desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
    }
}
uint64_t desk_modal_alert_deadline(const struct desktop *d)
{
    uint64_t next=UINT64_MAX;
    for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].alert_flashes && d->clients[i].alert_ns<next) next=d->clients[i].alert_ns;
    return next;
}
void desk_minimize(struct desktop *d, int i)
{
    if (!d->shell || i<0 || i>=DESK_CLIENTS || !d->clients[i].window) return;
    struct desk_client *c = &d->clients[i];
    /* fx-q3tab: a window its program hid (minimized==2) is neither restored
     * nor minimised by the desktop: only the program's ShowWindow shows it.
     * Windows restores only an iconic window on a switch (Wine 10.0
     * user32/win.c SwitchToThisWindow: IsIconic -> SW_RESTORE) and never
     * activates an invisible one (win32u/window.c can_activate_window). Every
     * desktop path that brings a window back (Switch To, the switcher's
     * commit and Esc, a taskbar hover or menu, the attention recovery) ends
     * here; before, a hidden window was restored as if it were iconic: the
     * self-test's Switch To showed Quake III's hidden console over the
     * full-screen game and gave it the keys (trial upd12r, games.q3.keys). */
    if (c->minimized==2) return;
    int modal=desk_modal_target(d,i);
    /* fx-owned-dialogs: an inactive task with a modal dialog is brought
     * forward (its dialog takes the focus); the active one minimises with
     * every window it owns, as a taskbar click does on Windows 98. */
    if (modal!=i && !desk_task_active(d,i)) { desk_focus(d,modal); return; }
    if (c->promoted) { desk_focus(d,i); return; }   /* fx-extractprogress round 2: its task button brings it forward */
    if (c->owner_id) return;
    if (!c->minimized && desk_dialog_window(c)) return;   /* fx-area-shell: a dialog box has no minimise (a taskbar click leaves it) */
    if(d->drag==i && d->geometry_outline) desk_geometry_end(d,1);
    struct desk_box from=c->minimized ? desk_task_button(d,i) : c->frame;
    c->v3_lease_minimized=0;   /* fx-alttab: the user's choice from now on */
    desk_sound(d,c->minimized ? SOUND_RESTORE : SOUND_MINIMISE);
    if (c->minimized) { c->minimized=0; desk_owned_show(d,i,1); desk_focus(d,i); }
    else {
        c->minimized=1;
        if (d->drag>=0 && owner_root(d,d->drag)==i) d->drag=-1;
        desk_owned_show(d,i,0);
        if (d->focus>=0 && d->clients[d->focus].minimized) {
            int next=desk_next_window(d,i,c->pid,c->application);
            desk_focus(d,next);
        }
    }
    /* fx-anim3d round 3: a minimised window's own damage changes nothing of
     * the scene behind it inside its frame (compositor.c desk_damage_owner:
     * the scene staged ahead behind it stays valid there). */
    if (c->minimized && desk_damage_owner) desk_damage_owner(d,i);
    desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
    if (desk_damage_owner) desk_damage_owner(d,-1);
    desk_damage_add(&d->damage,desk_taskbar(d),d->width,d->height);
    if (c->version==DESK_V3_VERSION) v3_configure(d,i);
    else if (c->minor==DESK_PLACEMENT_MINOR) configure(d,i,1);
    /* fx-deskmotion: minimise zooms into the taskbar button; a restore zooms
     * out of it and the window appears when the outline arrives. */
    /* fx-deskopen: a minimise starts its bands over the window, which goes in
     * one frame once what lies behind it is composed; a restore shows the
     * window, complete, when its bands arrive. */
    /* fx-animfluid round 2: a restore's image comes out of the taskbar button:
     * its hold covers the whole path (the box around both ends), so the
     * places the image leaves are the frozen screen, not a composition. */
    struct desk_box hold=desk_outer(c);
    if (!c->minimized) {
        struct desk_box b=from; int x1=hold.x+hold.w>b.x+b.w ? hold.x+hold.w : b.x+b.w, y1=hold.y+hold.h>b.y+b.h ? hold.y+hold.h : b.y+b.h;
        hold.x=hold.x<b.x ? hold.x : b.x; hold.y=hold.y<b.y ? hold.y : b.y; hold.w=x1-hold.x; hold.h=y1-hold.y;
    }
    animation_start_held(d,from,c->minimized ? desk_task_button(d,i) : c->frame,c->minimized ? DESK_ANIM_MINIMISE : DESK_ANIM_RESTORE,
                         hold,!c->minimized,!c->minimized,i,c->minimized ? c->frame : (struct desk_box){0,0,0,0});
    if (!c->minimized && d->animation.active && d->animation.hold.active) {
        /* The commit presents what changed: the window, its button, later paints. */
        struct desk_hold *h=&d->animation.hold;
        h->partial=1; h->changed.count=0;
        desk_damage_add(&h->changed,desk_outer(c),d->width,d->height);
        desk_damage_add(&h->changed,from,d->width,d->height);
        /* fx-animhw2 round 9 (F1): and what was already waiting to be painted
         * inside the box when the hold began. The partial commit rests on the
         * screen showing the scene everywhere else in the box; rows whose
         * repaint is pending (completion debt above all: it stays pending for
         * many refreshes) are not that. The hold freezes them, the debt's
         * frame then finds them in no damage list and forgets them, and the
         * commit never presented them: a band of an older picture stayed in
         * a window under the restore's path for good. */
        desk_hold_changed_pending(d);
    }
    if (!c->minimized && d->animation.active) d->animation.client=i;
    desk_cursor_update(d);
}
/* ---- G4: taskbar window arrangement (Windows 98 CascadeWindows, TileWindows,
 * Minimize All Windows, Show Desktop and their Undo) ---------------------- */
static struct desk_box arrange_work(const struct desktop *d)
{
    /* The area between the top bar and the taskbar: windows never cover a bar. */
    return desk_work_area(d);
}
/* Which windows an arrangement moves. Cascade and tile leave alone what
 * Windows leaves alone: minimised windows, owned windows (dialogs and
 * Win32 popups stay with their owner), windows with an owned window open,
 * built-in dialogs, Win32 popup and tool windows, topmost windows. */
int desk_arrangeable(const struct desktop *d, int i)
{
    if (!d->shell || i<0 || i>=DESK_CLIENTS) return 0;
    if(desk_areatest_scope_allows && !desk_areatest_scope_allows(d,i)) return 0;
    const struct desk_client *c=&d->clients[i];
    if (!c->window || c->minimized || (c->internal && c->internal!=DESK_INTERNAL_CONSOLE) || c->owner_id || !desk_task_visible(c) || c->closing) return 0;
    if ((c->v3_style&DESK_V3_TOPMOST) || (c->version==DESK_V3_VERSION && (c->v3_style&3)!=DESK_V3_OVERLAPPED)) return 0;
    for (int k=0;k<DESK_CLIENTS;k++)
        if (k!=i && d->clients[k].window && d->clients[k].owner_id==c->window_id) return 0;
    return 1;
}
static void arrange_forget(struct desktop *d) { memset(&d->arrange,0,sizeof(d->arrange)); }
static void arrange_save(struct desktop *d, int kind)
{
    arrange_forget(d);
    d->arrange.kind=kind;
    if (d->focus>=0 && d->clients[d->focus].window) d->arrange.focus_id=d->clients[d->focus].window_id;
}
static void arrange_remember(struct desktop *d, int i)
{
    const struct desk_client *c=&d->clients[i];
    struct desk_arrange_saved *s=&d->arrange.windows[d->arrange.count++];
    s->window_id=c->window_id; s->frame=c->frame; s->restore=c->restore; s->shade_height=c->shade_height;
    s->minimized=(uint8_t)c->minimized; s->zoomed=(uint8_t)c->zoomed; s->collapsed=(uint8_t)c->collapsed;
}
static int window_by_id(const struct desktop *d, uint32_t id)
{
    for (int i=0;id && i<DESK_CLIENTS;i++) if (d->clients[i].window && d->clients[i].window_id==id) return i;
    return -1;
}
/* Puts one window at `frame` inside the work area. A maximised or shaded
 * window is first restored (Windows restores before it arranges); a window
 * that cannot be resized keeps its size and takes the cell's corner. */
static void arrange_place(struct desktop *d, int i, struct desk_box frame)
{
    struct desk_client *c=&d->clients[i];
    if (c->collapsed) desk_collapse(d,i);
    if (c->zoomed) {
        c->zoomed=0;
        desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
    }
    if (c->resizable) desk_resize(d,i,frame);   /* limits, steps and the work area apply */
    desk_move(d,i,frame.x,frame.y);                /* and keeps a window that cannot shrink inside it */
}
static void arrange_settle(struct desktop *d)
{
    /* The pending single-window copy of desk_move describes one move; an
     * arrangement moves many windows, so every box is repainted. */
    if (d->copy_pending) {
        for (unsigned k=0;k<d->move_damage.count;k++)
            desk_damage_add(&d->damage,d->move_damage.boxes[k],d->width,d->height);
        d->move_damage.count=0; d->copy_pending=0;
    }
    desk_damage_add(&d->damage,desk_taskbar(d),d->width,d->height);
    desk_cursor_update(d);
}
static int arrange_prepare(struct desktop *d)
{
    if (!d->shell || d->power.state) return 0;
    if (d->keyboard_geometry || d->geometry_outline) desk_geometry_end(d,1);
    d->drag=-1; d->resize_edges=0;
    /* fx-deskopen: a running zoom ends first (its held change on the screen),
     * then the windows move, as Windows 98 arranges them at once. */
    desk_animation_finish(d);
    if (d->copy_pending) {
        for (unsigned k=0;k<d->move_damage.count;k++)
            desk_damage_add(&d->damage,d->move_damage.boxes[k],d->width,d->height);
        d->move_damage.count=0; d->copy_pending=0;
    }
    return 1;
}
/* Windows are ordered by the stacking: bottom to top. */
static int arrange_list(const struct desktop *d, int *list, int top_first)
{
    int n=0;
    for (int i=0;i<DESK_CLIENTS;i++) if (desk_arrangeable(d,i)) list[n++]=i;
    for (int a=1;a<n;a++) {
        int key=list[a], b=a;
        while (b && (top_first ? d->clients[list[b-1]].order<d->clients[key].order :
                                 d->clients[list[b-1]].order>d->clients[key].order)) { list[b]=list[b-1]; b--; }
        list[b]=key;
    }
    return n;
}
/* CascadeWindows: every window at three quarters of the work area (a window
 * limited by its own minimum or maximum keeps that size), each offset by one
 * caption height down and to the right of the one beneath it; the sequence
 * starts over at the top left when the next offset would leave the work area.
 * The stacking is not changed, so the window that was in front stays in
 * front, at the end of the cascade. */
static int arrange_cascade(struct desktop *d)
{
    int list[DESK_CLIENTS], n=arrange_list(d,list,0);
    if (!n) return 0;
    struct desk_box w=arrange_work(d);
    int32_t step=DESK_TITLE, cw=w.w*3/4, ch=w.h*3/4;
    arrange_save(d,DESK_ARRANGE_CASCADE);
    for (int a=0;a<n;a++) arrange_remember(d,list[a]);
    int32_t wrap=0;   /* positions that fit before the cascade starts over */
    {
        int32_t fx=(w.w-cw)/step+1, fy=(w.h-ch)/step+1;
        wrap=fx<fy ? fx : fy;
        if (wrap<1) wrap=1;
    }
    for (int a=0;a<n;a++) {
        int32_t k=a%wrap;
        arrange_place(d,list[a],(struct desk_box){w.x+k*step,w.y+k*step,cw,ch});
    }
    return n;
}
/* TileWindows: up to three windows share one strip (MDITILE_HORIZONTAL
 * stacks them, MDITILE_VERTICAL puts them side by side); more windows fill a
 * grid of about ceil(sqrt(n)) by ceil(n/ceil(sqrt(n))) cells, the shorter
 * line on the side of the tiling direction, and the windows of a short last
 * line share its width. The window in front takes the first cell. */
static int arrange_tile(struct desktop *d, int vertical)
{
    int list[DESK_CLIENTS], n=arrange_list(d,list,1);
    if (!n) return 0;
    struct desk_box w=arrange_work(d);
    int cols, rows;
    if (n<=3) { cols=vertical ? n : 1; }
    else {
        int a=1; while (a*a<n) a++;
        int b=(n+a-1)/a;
        cols=vertical ? a : b;
    }
    rows=(n+cols-1)/cols;
    arrange_save(d,vertical ? DESK_ARRANGE_TILE_V : DESK_ARRANGE_TILE_H);
    for (int a=0;a<n;a++) arrange_remember(d,list[a]);
    int index=0;
    for (int r=0;r<rows;r++) {
        int count=r<rows-1 ? cols : n-(rows-1)*cols;
        int32_t y0=w.y+w.h*r/rows, y1=w.y+w.h*(r+1)/rows;
        for (int cidx=0;cidx<count;cidx++,index++) {
            int32_t x0=w.x+w.w*cidx/count, x1=w.x+w.w*(cidx+1)/count;
            arrange_place(d,list[index],(struct desk_box){x0,y0,x1-x0,y1-y0});
        }
    }
    return n;
}
int desk_arrange(struct desktop *d, int kind)
{
    if (!arrange_prepare(d)) return 0;
    int n=0;
    switch (kind) {
    case DESK_ARRANGE_CASCADE: n=arrange_cascade(d); break;
    case DESK_ARRANGE_TILE_H: n=arrange_tile(d,0); break;
    case DESK_ARRANGE_TILE_V: n=arrange_tile(d,1); break;
    default: return 0;
    }
    if (n) arrange_settle(d);
    return n;
}
/* A window that Minimize All Windows takes to the taskbar. */
int desk_minimizable(const struct desktop *d, int i)
{
    if(desk_areatest_scope_allows && !desk_areatest_scope_allows(d,i)) return 0;
    const struct desk_client *c=&d->clients[i];
    if (!c->window || c->minimized || c->owner_id || !desk_task_visible(c) || desk_dialog_window(c)) return 0;
    return c->version!=DESK_V3_VERSION || (c->v3_style&3)!=DESK_V3_POPUP;
}
int desk_minimize_all(struct desktop *d)
{
    if (!arrange_prepare(d)) return 0;
    int mark[DESK_CLIENTS], n=0;
    for (int i=0;i<DESK_CLIENTS;i++) { mark[i]=desk_minimizable(d,i); n+=mark[i]; }
    if (!n) return 0;
    /* Every window owned by a window that goes to the taskbar follows it
     * (fx-owned-dialogs: native and Win32 dialogs too, whole chains). */
    for (int changed=1; changed; ) {
        changed=0;
        for (int i=0;i<DESK_CLIENTS;i++) {
            const struct desk_client *c=&d->clients[i];
            if (mark[i] || !c->window || c->minimized || !c->owner_id) continue;
            int owner=window_by_id(d,c->owner_id);
            if (owner>=0 && mark[owner]) { mark[i]=2; changed=1; }
        }
    }
    arrange_save(d,DESK_ARRANGE_MINIMIZE_ALL);
    for (int i=0;i<DESK_CLIENTS;i++) if (mark[i]) arrange_remember(d,i);
    for (int i=0;i<DESK_CLIENTS;i++) if (mark[i]) {
        struct desk_client *c=&d->clients[i];
        c->minimized=1; c->v3_lease_minimized=0;   /* fx-alttab: the user's choice */
        desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
        if (mark[i]==2) { c->owner_hidden=1; continue; }   /* hidden with its owner, not told */
        if (c->version==DESK_V3_VERSION) v3_configure(d,i);
        else if (c->minor==DESK_PLACEMENT_MINOR) configure(d,i,1);
    }
    if (d->focus>=0 && d->clients[d->focus].minimized) desk_focus(d,-1);
    desk_sound(d,SOUND_MINIMISE);
    arrange_settle(d);
    return n;
}
int desk_arrange_undo_kind(const struct desktop *d)
{
    if (!d->arrange.kind) return 0;
    for (unsigned k=0;k<d->arrange.count;k++) if (window_by_id(d,d->arrange.windows[k].window_id)>=0) return d->arrange.kind;
    return 0;
}
int desk_arrange_undo(struct desktop *d)
{
    if (!desk_arrange_undo_kind(d) || !arrange_prepare(d)) return 0;
    /* fx-bc-w32q round 5: the saved arrangement has a record per client slot
     * (320, 14 KiB): its copy is not on the stack (4 KiB production frame
     * limit). The desktop thread alone arranges windows. */
    static struct desk_arrange_undo undo;
    undo=d->arrange;
    arrange_forget(d);
    int n=0;
    for (unsigned k=0;k<undo.count;k++) {
        const struct desk_arrange_saved *s=&undo.windows[k];
        int i=window_by_id(d,s->window_id);
        if (i<0) continue;
        struct desk_client *c=&d->clients[i];
        n++;
        if (undo.kind==DESK_ARRANGE_MINIMIZE_ALL) {
            /* fx-q3tab: only the iconic state Minimize All gave is undone; a
             * window its program hid since then stays hidden. */
            if (c->minimized==1 && !s->minimized) {
                c->minimized=0;
                desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
                if (c->owner_hidden) { c->owner_hidden=0; continue; }
                if (c->version==DESK_V3_VERSION) v3_configure(d,i);
                else if (c->minor==DESK_PLACEMENT_MINOR) configure(d,i,1);
            }
            continue;
        }
        /* Cascade and tile: the previous size, place and state. */
        if (c->collapsed!=s->collapsed) desk_collapse(d,i);
        c->zoomed=s->zoomed; c->restore=s->restore;
        if (c->collapsed) c->shade_height=s->shade_height;
        else if (c->resizable && !c->internal) desk_resize(d,i,s->frame);
        desk_move(d,i,s->frame.x,s->frame.y);
    }
    if (undo.kind==DESK_ARRANGE_MINIMIZE_ALL) {
        int f=window_by_id(d,undo.focus_id);
        if (f>=0 && !d->clients[f].minimized) desk_focus(d,f);
        desk_sound(d,SOUND_RESTORE);
    }
    arrange_settle(d);
    return n;
}
void desk_desktop_lower(struct desktop *d)
{
    if (!d->sh.desktop_raised) return;
    d->sh.desktop_raised=0;d->frame_valid=0;
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
}
int desk_show_desktop(struct desktop *d)
{
    if (!d->shell) return 0;
    if (d->sh.desktop_raised) {
        desk_desktop_lower(d);
        return desk_arrange_undo_kind(d)==DESK_ARRANGE_MINIMIZE_ALL ? desk_arrange_undo(d) : 1;
    }
    int n=desk_minimize_all(d);
    desk_focus(d,-1);d->sh.desktop_raised=1;d->frame_valid=0;
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    return n ? n : 1;
}

void desk_close_folder_parents(struct desktop *d, int i)
{
    if (i<0 || i>=DESK_CLIENTS) return;
    const struct desk_client *c=&d->clients[i];
    if (!c->window || c->program!=DESK_APP_FILES || !c->folder_valid) { desk_user_close(d,i); return; }
    /* Snapshot before ordinary close requests can change focus or modal state. */
    char path[FM_PATH]; strcpy(path,c->folder_path);
    int scoped=d->areatest_scope.owner_pid && desk_areatest_scope_allows && desk_areatest_scope_allows(d,i);
    for (int j=0;j<DESK_CLIENTS;j++) {
        const struct desk_client *p=&d->clients[j];
        if (j==i || !p->window || p->program!=DESK_APP_FILES || !p->folder_valid) continue;
        if(scoped && !desk_areatest_scope_allows(d,j))continue;
        size_t n=strlen(p->folder_path);
        if (n<strlen(path) && (!n || (fm_volume(path)==fm_volume(p->folder_path) && fm_beneath(path,p->folder_path)))) desk_request_close(d,j);
    }
    desk_user_close(d,i);
}

/* fx-areafix1 (LIFE): `modal` routes the request as the title button does:
 * to the modal dialog that disables the window (the user can only close the
 * dialog). End Task names the task's own window and closes that one (below). */
static void request_close(struct desktop *d, int i, int modal)
{
    if (i<0 || i>=DESK_CLIENTS || !d->clients[i].window) return;
    if (modal) i=desk_modal_target(d,i);
    struct desk_client *c=&d->clients[i];
    if (c->internal==DESK_INTERNAL_TRANSFER) { desk_folder_cancel(d); return; }
    if (c->internal==DESK_INTERNAL_TRANSFER_PROMPT) { desk_folder_prompt_cancel(d); return; }   /* fx-nestdlg round 2: Close is Cancel */
    if (c->internal) { desk_drop_client(d,i); return; }
    if (c->closing) return;
    c->closing=1; c->close_sent_ns=d->now_ns ? d->now_ns : 1; c->close_later=0;
    struct ciuki_message m;
    desk_message(&m,c->version>=DESK_SHELL_VERSION ? DESK_CLOSE_REQUEST : DESK_CLOSED,4);
    desk_queue(d,i,&m);
    /* G3: only a v1 client (told CLOSED, it cannot prompt) keeps the
     * DESK_CLOSE_NS termination; v2 and v3 programs may ask the user and
     * are watched for hangs instead (desk_close_timeouts). */
    for (int j=0; j<DESK_CLIENTS; j++) if (c->version==DESK_VERSION &&
        d->children[j].pid==c->pid && c->pid && !d->children[j].close_ns) {
        d->children[j].close_ns=d->now_ns+DESK_CLOSE_NS; d->children[j].close_deferred=0;
    }
    if (d->shell_test && d->shell_stage==4 && c->pid==d->shell_pid) d->shell_stage=5;
    desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
}
void desk_request_close(struct desktop *d, int i) { request_close(d,i,1); }
/* A delayed WM_CLOSE timeout has no foreground permission after the user
 * moved on. In particular its Cancel mnemonic must not consume typing in
 * Run (acc-accounts d63b25c1). Keep the close pending until the application's
 * visible window is foreground again. Explicit End Task and session shutdown
 * have their own user-requested escalation paths. Share this with the wake
 * deadline: a deferred prompt must not keep polling an expired timer. */
static int close_prompt_foreground(const struct desktop *d, const struct desk_client *c)
{
    return !c->minimized && !d->sh.levels && !d->sh.switcher && d->focus>=0 &&
           d->clients[d->focus].window && d->clients[d->focus].pid==c->pid;
}
/* fx-endtask: the dialogs opened on behalf of a process close with it.
 * "This program is not responding" (not a session's: the session has its own
 * participant rules) closes when its process has exited or has no visible
 * window left (it hid its last one while ending); a Win32 crash dialog ("has
 * performed an illegal operation", the process held at the fault until
 * Close) closes when the process was ended otherwise (Task Manager's End
 * Task). The desktop is not the parent of a program the shell or the Win32
 * server started, so no child exit reaches it: the process list is read,
 * at most every DESK_OWNER_CHECK_NS while such a dialog is open. */
static int window_slot(const struct desktop *d, uint32_t id);
static void owner_dialogs_check(struct desktop *d)
{
    int hung=d->end_task.kind && !d->end_task.session && d->end_task.pid;
    int crash=d->v3_dialog_kind==1 && d->v3_dialog_pid && (d->v3_restart_flags&DESK_FAULT_HELD);
    if (!hung && !crash) { d->owner_check_ns=0; return; }
    if (d->owner_check_ns && d->now_ns<d->owner_check_ns) return;
    d->owner_check_ns=(d->now_ns ? d->now_ns : 1)+DESK_OWNER_CHECK_NS;
    if (hung) {
        uint32_t pid=d->end_task.pid;
        int gone=d->power_alive && d->power_alive(d,pid)==0;
        int target=d->end_task.target ? window_slot(d,d->end_task.target) : -1;
        int shown=d->end_task.kind==DESK_HANG_DOS ? target>=0 : desk_pid_visible_window(d,pid);
        if (gone || !shown) {
            fprintf(stderr,"[desktop] end task dialog closed pid=%u reason=%s\n",pid,gone ? "process-exited" : "no-window");
            desk_end_task_choice(d,-1);
        }
    }
    if (crash && d->power_alive && d->power_alive(d,d->v3_dialog_pid)==0) {
        uint32_t pid=d->v3_dialog_pid;
        d->v3_dialog_kind=0; d->v3_dialog_pid=0;   /* nothing left to close: no accept action */
        for (int k=0; k<DESK_CLIENTS; k++) if (d->clients[k].internal==DESK_INTERNAL_MESSAGE) desk_drop_client(d,k);
        fprintf(stderr,"[desktop] crash dialog closed pid=%u reason=process-exited\n",pid);
    }
}
void desk_close_timeouts(struct desktop *d)
{
    owner_dialogs_check(d);   /* fx-endtask */
    if (d->power.state) return; /* shutdown owns its three-second deadline */
    for (int i=0; i<DESK_CLIENTS; i++) {
        struct desk_child *c=&d->children[i];
        if (c->pid && c->close_ns && !c->term_sent && d->now_ns>=c->close_ns && d->terminate) {
            c->term_sent=1;
            if (d->terminate(c->pid,SIGTERM) && errno!=ESRCH)
                snprintf(d->notice,sizeof(d->notice),_("The program could not be closed: %s"),ciuki_strerror(errno));
        }
    }
    /* G3: a window asked to close that stops answering PINGs for the
     * Windows 9x HungAppTimeout gets "This program is not responding" (End
     * Task, Cancel). A responsive program, even one showing its own save
     * prompt, is never terminated. */
    if (d->session.state || d->end_task.kind) return;
    for (int i=0; i<DESK_CLIENTS; i++) {
        struct desk_client *c=&d->clients[i];
        if (!c->window || c->internal || !c->closing || !c->close_sent_ns || c->version==DESK_VERSION || !c->pid ||
            !c->unresponsive || d->now_ns<c->close_sent_ns+desk_hung_ns(d) || d->now_ns<c->hang_retry_ns) continue;
        if (!close_prompt_foreground(d,c)) continue;
        c->close_sent_ns=0; /* one dialog per close request */
        desk_end_task_open(d,DESK_HANG_NOT_RESPONDING,0,c->pid,c->window_id,c->title);
        return;
    }
    /* T23 c42f556e, Windows HungAppTimeout ("how long the system waits for
     * user processes to end after the user clicks the End Task command
     * button"): a program End Task asked to close that still has a window
     * DESK_HUNG_NS later gets the dialog, even one that answers PINGs or
     * declined (the Quake III installer ignores SC_CLOSE and its "Starting
     * Setup" page has no Cancel). One dialog per End Task. */
    for (int i=0; i<DESK_CLIENTS; i++) {
        struct desk_client *c=&d->clients[i];
        if (!c->window || c->internal || !c->end_task_ns || d->now_ns<c->end_task_ns || d->now_ns<c->hang_retry_ns) continue;
        uint32_t pid=c->pid;
        /* The program's front visible window names the dialog. fx-endtask
         * (trial d44cde08, Worms Armageddon): only hidden windows left (OLE's
         * OleMainThreadWndClass while ExitProcess ran) is a program ending,
         * not one that does not close: no dialog. */
        int shown=-1;
        for (int k=0; k<DESK_CLIENTS; k++) if (d->clients[k].window && !d->clients[k].internal && d->clients[k].pid==pid) {
            d->clients[k].end_task_ns=0;
            if (d->clients[k].minimized==2) continue;
            if (shown<0 || (d->clients[k].title[0] && (!d->clients[shown].title[0] || d->clients[k].order>d->clients[shown].order))) shown=k;
        }
        if (!pid || pid==d->self_pid || !d->terminate) continue;
        if (shown<0) { fprintf(stderr,"[desktop] end task timeout pid=%u visible=0: ending, no dialog\n",pid); continue; }
        fprintf(stderr,"[desktop] end task timeout pid=%u window=%u\n",pid,d->clients[shown].window_id);
        desk_end_task_open(d,DESK_HANG_NOT_RESPONDING,0,pid,d->clients[shown].window_id,d->clients[shown].title);
        return;
    }
}
/* The close a user asks for (title button, Alt+F4, the task button's
 * Close). Each request is the program's WM_SYSCOMMAND SC_CLOSE (user32), as
 * every Alt+F4 is on Windows. fx-t23logs D1 (lead decision 2026-11-22,
 * superseding the T23 c42f556e rule that a second request on a "Closing..."
 * window opened "This program is not responding" at once): a program that
 * keeps processing its messages is never declared not responding, however
 * often the user asks; the close is sent again. Only a hung window, one that
 * has processed nothing for DESK_HUNG_NS (`unresponsive`: an unanswered PING
 * or a transport that took nothing for that long, Windows IsHungAppWindow),
 * gets the dialog at once on a repeated request. A program that answered
 * CLOSE_ACK LATER is showing its own prompt in its window and is not asked
 * again (a prompt in a window of its own is the modal target and gets the
 * request). Close Program's End Task (desk_task_end) stays the way to end
 * any program. Boot 58 (trial upd12n): the third Alt+F4 on Half-Life's
 * prompt, 0.5 s after the second, opened the dialog for a game that
 * answered every PING; End Task then killed it. */
static void close_again(struct desktop *d, int t)
{
    struct desk_client *c=&d->clients[t];
    if (c->internal || c->close_later || c->version<DESK_SHELL_VERSION) return;
    struct ciuki_message m;
    desk_message(&m,DESK_CLOSE_REQUEST,4);
    desk_queue(d,t,&m);
    fprintf(stderr,"[desktop] close again pid=%u window=%u\n",c->pid,c->window_id);
}
/* Review 2, finding 7: while the session waits on a Win32 program (its
 * prompt, or a query that pumps), End Task on one of its windows is the
 * explicit escalation: "This program is not responding" with End Task and
 * Cancel for the session. fx-t23logs D1: the user's close (Alt+F4) escalates
 * only for a hung window; on a responsive one it reaches the prompt. */
static int session_escalate(struct desktop *d, int i)
{
    struct desk_session *s=&d->session;
    struct desk_client *c=&d->clients[i];
    if (s->state!=DESK_SESSION_QUERY || s->at>=s->count || s->parts[s->at].kind!=DESK_PART_WIN32) return 0;
    if (!s->w32_pid || c->pid!=s->w32_pid || c->internal || !d->terminate) return 0;
    if (d->end_task.kind && d->end_task.session) { if (d->end_task.window>=0) desk_focus(d,d->end_task.window); return 1; }
    fprintf(stderr,"[desktop] end-session win32 escalation pid=%u by the user\n",c->pid);
    s->escalated=1;   /* stays until the user answers, the turn moves on or the session ends (review 3, finding 6) */
    desk_end_task_open(d,DESK_HANG_NOT_RESPONDING,1,c->pid,0,c->title);
    if (!d->end_task.kind) s->escalated=0;
    return 1;
}
void desk_user_close(struct desktop *d, int i)
{
    if (i<0 || i>=DESK_CLIENTS || !d->clients[i].window) return;
    int t=desk_modal_target(d,i);
    struct desk_client *c=&d->clients[t];
    /* fx-t23logs D1: the session's End Task dialog only for a hung window;
     * one already open for this program takes the focus back. */
    if (d->end_task.kind && d->end_task.session && d->end_task.window>=0 && d->end_task.pid==c->pid && c->pid) {
        desk_focus(d,d->end_task.window); return;
    }
    if (c->unresponsive && session_escalate(d,t)) return;
    if (!c->internal && c->closing && c->unresponsive && c->version!=DESK_VERSION && c->pid && c->pid!=d->self_pid &&
        d->terminate && !desk_session_busy(d)) {
        if (d->now_ns<c->hang_retry_ns) return;
        if (d->end_task.kind && !d->end_task.session && d->end_task.window>=0) { desk_focus(d,d->end_task.window); return; }
        desk_end_task_open(d,DESK_HANG_NOT_RESPONDING,0,c->pid,c->window_id,c->title);
        return;
    }
    if (c->closing) { if (!desk_session_busy(d)) close_again(d,t); return; }
    desk_request_close(d,i);
}
/* poll() reported POLLNVAL for this slot's channel: the descriptor is not
 * open in this process (closed under the desktop, q3crash 2026-10-25). The
 * client is gone; drop it without close(), since the number may already be
 * another file of ours. Never an exit of the desktop. */
void desk_client_invalid(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i];
    if (i<0 || i>=DESK_CLIENTS || c->channel<0) return;
    fprintf(stderr,"desktop: client channel invalid slot=%d fd=%d pid=%u; dropped\n",i,c->channel,c->pid);
    int anchor=c->v3_peer ? (int)c->v3_peer-1 : i;
    if (anchor!=i && d->clients[anchor].channel==c->channel) { d->clients[anchor].channel_invalid=1; desk_drop_client(d,anchor); return; }
    c->channel_invalid=1;
    desk_drop_client(d,i);
}
/* fx-bc-dospipe: the second TASK_RESULT of a DOS_PIPE request, to the same
 * requester only (slot, channel and PID), as desk_launch_completed does. */
static void dos_pipe_reply(struct desktop *d,int client,int channel,uint32_t requester,uint32_t serial,int32_t status)
{
    if (client<0 || client>=DESK_CLIENTS) return;
    struct desk_client *c=&d->clients[client];
    if (c->channel<0 || c->channel!=channel || c->pid!=requester) return;
    struct ciuki_message reply; desk_message(&reply,DESK_TASK_RESULT,16);
    desk_put32(reply.data+4,serial); desk_put32(reply.data+8,DESK_DOS_PIPE_EXIT); desk_put32(reply.data+12,(uint32_t)status);
    desk_queue(d,client,&reply);
}
void desk_dos_pipe_started(struct desktop *d,int child,const struct desk_launch_request *r,uint32_t pid)
{
    if (r->opcode!=DESK_DOS_PIPE && r->opcode!=DESK_DOS_RUN) return;
    if (child<0 || child>=DESK_CLIENTS || !pid || d->children[child].pid!=pid) {
        dos_pipe_reply(d,r->client,r->channel,r->pid,r->serial,-ECHILD);   /* ended before it was bound */
        return;
    }
    struct desk_child *k=&d->children[child];
    k->pipe=1; k->pipe_client=r->client; k->pipe_channel=r->channel; k->pipe_requester=r->pid;
    k->pipe_serial=r->serial; k->pipe_reported=0; k->pipe_status=-EIO;
}
void desk_child_exited(struct desktop *d, uint32_t pid, int status)
{
    if (pid && d->files_host_on && pid==d->files_host_pid) {   /* fx-filesresident: the resident Files ended */
        char line[64]; int n=snprintf(line,sizeof(line),"[desktop] files host exited pid=%u",(unsigned)pid);
        if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
        desk_files_host_close(d);
    }
    for (int i=0; i<DESK_CLIENTS; i++) {
        struct desk_child *k=&d->children[i];
        if (!pid || k->pid!=pid || !k->pipe) continue;
        /* A DOS Box ended by a signal (End Task, a crash) reported nothing. */
        dos_pipe_reply(d,k->pipe_client,k->pipe_channel,k->pipe_requester,k->pipe_serial,
                       k->pipe_reported ? k->pipe_status : (status&0x7f) ? -EINTR : -EIO);
        k->pipe=0;
    }
    if (desk_schedsvc_exited) desk_schedsvc_exited(d, pid, status);
    if (desk_printconn_exited) desk_printconn_exited(d, pid, status);
    if (pid && d->end_task.kind && d->end_task.pid==pid && !d->end_task.session) desk_end_task_choice(d,-1);
    for (unsigned i=0; i<d->power.count; i++)
        if (d->power.targets[i].pid==pid) d->power.targets[i].gone=1;
    int owned=0;
    for (int i=0; i<DESK_CLIENTS; i++) {
        /* W32SRV owns console lifetime; pid is only the represented member,
         * which can exit before the presenter observes a surviving child. */
        if (d->clients[i].pid==pid && pid && !d->clients[i].console_view) desk_drop_client(d,i);
        if (d->children[i].pid==pid && pid) { owned=1; memset(&d->children[i],0,sizeof(d->children[i])); }
    }
    /* fx-dosmode: a session DOS Box tracked by its PID only (no channel). */
    if (pid && d->dosmode.state==DESK_DOSMODE_ACTIVE && !d->dosmode.client && d->dosmode.pid==pid) d->dosmode.state=DESK_DOSMODE_RETURNING;
    if (owned && d->shell_test && d->shell_stage==5 && pid==d->shell_pid && !status) d->shell_stage=6;
    if (owned && d->tasks_test && d->tasks_stage==5 && pid==d->tasks_demo_pid && !status) d->tasks_stage=6;
    if (owned && d->app_test && pid==d->app_pid && !status && d->app_checkpoint==DESK_APP_CHECKPOINTS(d->app_test)) d->app_done=1;
}

void desk_about(struct desktop *d)
{ desk_internal_open(d, DESK_INTERNAL_ABOUT); }
/* Kept for the f2-30 tests: a left press at the pointer through the shell. */
int desk_shell_click(struct desktop *d)
{ return desk_shell_button(d, CIUKI_BUTTON_LEFT, 1); }

/* f2-33 task-manager requests. Only a client the desktop itself launched as
 * /Programs/tasks (taskman) reaches these; every result is a TASK_RESULT. */
static int window_slot(const struct desktop *d, uint32_t id)
{
    for (int i=0; i<DESK_CLIENTS; i++) if (id && d->clients[i].window && d->clients[i].window_id==id) return i;
    return -1;
}
struct desk_task_row { uint32_t id,pid,flags; char title[DESK_TITLE_MAX+1], path[DESK_ARG_MAX+1]; };
struct desk_task_snapshot {
    uint32_t serial;
    unsigned count,next;
    struct desk_task_row rows[];
};
static void task_windows_refill(struct desktop *d,int index)
{
    struct desk_client *c=&d->clients[index];
    while (c->task_snapshot && c->channel>=0 && !c->v3_over_count && c->tx_count<DESK_TX_MAX && tx_ready(d,c)) {
        struct desk_task_snapshot *s=c->task_snapshot;
        const struct desk_task_row *r=&s->rows[s->next];
        unsigned n=(unsigned)strlen(r->title);
        unsigned path_n=(unsigned)strlen(r->path);
        if (path_n && n+36+path_n>CIUKI_MESSAGE_PAYLOAD_MAX) {
            n=CIUKI_MESSAGE_PAYLOAD_MAX-36-path_n;
            while(n && ((unsigned char)r->title[n]&0xc0)==0x80)n--;
        }
        struct ciuki_message m; desk_message(&m,DESK_WINDOW_INFO,32+n+(path_n ? 4+path_n : 0));
        desk_put32(m.data+4,s->serial); desk_put32(m.data+8,s->next); desk_put32(m.data+12,s->count);
        desk_put32(m.data+16,r->id); desk_put32(m.data+20,r->pid);
        desk_put32(m.data+24,r->flags); desk_put32(m.data+28,n); memcpy(m.data+32,r->title,n);
        /* Optional native launch path; old WINDOW_INFO records have no tail. */
        if (path_n) { desk_put32(m.data+32+n,path_n); memcpy(m.data+36+n,r->path,path_n); }
        desk_queue(d,index,&m);
        if (++s->next >= s->count) { free(s); c->task_snapshot=NULL; }
    }
}
void desk_task_windows(struct desktop *d, int index, uint32_t serial)
{
    struct desk_client *requester=&d->clients[index];
    unsigned count=0;
    for (int i=0; i<DESK_CLIENTS; i++) count+=d->clients[i].window!=0;
    struct ciuki_message m;
    /* One immutable snapshot per requester. A retry supersedes the unsent
     * tail; already queued rows retain their old serial and are ignored by
     * the client's new query. No client can make the compositor wait. */
    free(requester->task_snapshot); requester->task_snapshot=NULL;
    struct desk_task_snapshot *snapshot=calloc(1,sizeof(*snapshot)+(count ? count : 1)*sizeof(snapshot->rows[0]));
    if (!snapshot) {
        desk_message(&m,DESK_TASK_RESULT,16); desk_put32(m.data+4,serial);
        desk_put32(m.data+8,DESK_WINDOWS_QUERY); desk_put32(m.data+12,(uint32_t)-ENOMEM);
        desk_queue(d,index,&m); return;
    }
    snapshot->serial=serial; snapshot->count=count; requester->task_snapshot=snapshot;
    unsigned at=0;
    for (int i=0; i<DESK_CLIENTS; i++) {
        const struct desk_client *c=&d->clients[i];
        if (!c->window) continue;
        struct desk_task_row *row=&snapshot->rows[at++];
        char *title=row->title; unsigned n=0;
        snprintf(title,sizeof(row->title),"%s",c->title);
        desk_caption_clean(title);n=(unsigned)strlen(title);
        if (!n) { const char *w=_("Windows program"); n=strlen(w); if (n>DESK_TITLE_MAX) n=DESK_TITLE_MAX; memcpy(title,w,n); }
        row->flags=(c->unresponsive ? DESK_WINDOW_UNRESPONSIVE : 0) | (c->minimized ? DESK_WINDOW_MINIMIZED : 0) |
            (d->focus==i ? DESK_WINDOW_FOCUSED : 0) | (c->internal ? DESK_WINDOW_INTERNAL : 0) |
            (c->closing ? DESK_WINDOW_CLOSING : 0) | (c->minimized==2 ? DESK_WINDOW_HIDDEN : 0);   /* fx-q3tab */
        row->id=c->window_id; row->pid=c->internal && !c->console_view ? d->self_pid : c->pid;
        if (!c->internal) snprintf(row->path,sizeof(row->path),"%s",c->application_path);
    }
    task_windows_refill(d,index);
}
int desk_task_end(struct desktop *d, uint32_t window_id, uint32_t pid)
{
    if (d->power.state) return -EBUSY;
    if (window_id) {
        int i=window_slot(d,window_id);
        if (i<0 || (pid && d->clients[i].pid!=pid && !d->clients[i].internal)) return -ESRCH;
        struct desk_client *c=&d->clients[i];
        if (session_escalate(d,i)) return 0;
        /* G3, Windows 98 Close Program: End Task asks the program to close
         * (WM_CLOSE, with its own save prompt). A program already asked, or
         * one that does not respond, gets "This program is not responding"
         * whose End Task terminates the authenticated host process. */
        if (!c->internal && (c->closing || c->unresponsive)) {
            if (!d->terminate || !c->pid || c->pid==d->self_pid) return -EPERM;
            if (d->now_ns<c->hang_retry_ns) return 0;
            desk_end_task_open(d,DESK_HANG_NOT_RESPONDING,0,c->pid,c->window_id,c->title);
            return 0;
        }
        /* fx-areafix1 (LIFE), trial run d040c98b: End Task on Files showing
         * "Cannot find" and on Passwords showing "Set Password..." closed
         * only the sheet (desk_modal_target) and the program stayed, then
         * "not responding" after DESK_HUNG_NS. Windows' Task Manager posts
         * WM_CLOSE to the listed unowned top-level window itself (Wine 10.0
         * programs/taskmgr/applpage.c ApplicationPage_OnEndTask; the list
         * skips owned windows, GW_OWNER), and the program closes with its
         * dialogs: the request goes to the named window, not its modal. */
        request_close(d,i,0);
        /* T23 c42f556e (HungAppTimeout): the program's windows still open
         * DESK_HUNG_NS from now get "This program is not responding". */
        if (!c->internal && c->pid && c->pid!=d->self_pid && d->terminate) {
            uint64_t due=(d->now_ns ? d->now_ns : 1)+desk_hung_ns(d);
            for (int k=0; k<DESK_CLIENTS; k++) if (d->clients[k].window && !d->clients[k].internal && d->clients[k].pid==c->pid)
                d->clients[k].end_task_ns=due;
        }
        return 0;
    }
    if (!pid || pid==d->self_pid) return -EPERM;
    int owned=0;
    for (int j=0; j<DESK_CLIENTS; j++) owned|=d->children[j].pid==pid;
    if (!owned) return -EPERM;   /* outside the desktop's close path: kernel authority */
    int windows=0;
    /* fx-areafix1: the task's unowned top-level windows, as Task Manager
     * lists them (owned dialogs close with their owner); any window when the
     * task shows only owned ones. */
    int top=0;
    for (int i=0; i<DESK_CLIENTS; i++) if (d->clients[i].window && d->clients[i].pid==pid && !d->clients[i].owner_id) top++;
    for (int i=0; i<DESK_CLIENTS; i++) if (d->clients[i].window && d->clients[i].pid==pid && (!top || !d->clients[i].owner_id)) { request_close(d,i,0); windows++; }
    if (!windows) {
        for (int j=0; j<DESK_CLIENTS; j++) if (d->children[j].pid==pid) d->children[j].term_sent=1;
        if (!d->terminate || (d->terminate(pid,SIGTERM) && errno!=ESRCH)) return -EPERM;
    }
    return 0;
}
/* G15: the argument of a client's request for CiukiOS Help: none, or
 * "topic:" and a lower-case topic id (apps/accessories/help_topics.c). */
/* G15: the "?" caption button of a DESK_V3_CONTEXTHELP window was pressed:
 * the client starts What's This? (SC_CONTEXTHELP). Only v3 clients ask for the style. */
void desk_context_help(struct desktop *d, int index)
{
    if (index<0 || index>=DESK_CLIENTS || !d->clients[index].window) return;
    struct desk_client *c=&d->clients[index]; struct ciuki_message m;
    if (!(c->v3_style&DESK_V3_CONTEXTHELP)) return;
    if (c->version==DESK_V3_VERSION) desk_v3_message(&m,DESK_V3_HELP,0,0,c->v3_id,c->v3_generation);
    else if (c->owned_sub) desk_message(&m,DESK_V3_HELP,4);   /* fx-owned-dialogs: byte 3 added by desk_queue */
    else return;
    desk_queue(d,index,&m);
}
int desk_help_argument(const char *argument)
{
    if (!argument[0]) return 1;
    struct desk_help_request request;
    if (desk_help_decode(argument,&request)) return 1;
    if (strncmp(argument, "topic:", 6)) return 0;
    size_t n = strlen(argument + 6);
    if (!n || n > 40) return 0;
    for (size_t i = 0; i < n; i++) {
        char ch = argument[6 + i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-')) return 0;
    }
    return 1;
}
int desk_task_switch(struct desktop *d, uint32_t window_id)
{
    if (d->power.state) return -EBUSY;
    int i=window_slot(d,window_id);
    if (i<0) return -ESRCH;
    /* fx-q3tab: Switch To never activates or shows a hidden window (a
     * program's hidden console or helper window has no taskbar button and
     * no Alt+Tab entry: Raymond Chen, "Which windows appear in the Alt+Tab
     * list?"; Wine 10.0 win32u/window.c can_activate_window). The window
     * list marks it DESK_WINDOW_HIDDEN; the requester gets -EACCES. */
    if (d->clients[i].minimized==2) {
        char line[96];
        int n=snprintf(line,sizeof(line),"[desktop] switch refused pid=%u window=%u reason=hidden",
                       (unsigned)d->clients[i].pid,(unsigned)window_id);
        if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
        return -EACCES;
    }
    if (d->clients[i].minimized) desk_minimize(d,i); else desk_focus(d,i);
    return 0;
}
static void launch_clear(struct desktop *d)
{
    d->launch_arg=NULL;
    memset(d->launch_argv,0,sizeof(d->launch_argv));
}
/* fx-8: the origin applies to the one launch that follows; every return of
 * the public launchers forgets it, including refusals before d->launch. */
static int launch_done(struct desktop *d, int result)
{
    memset(&d->launch_request,0,sizeof(d->launch_request));
    return result;
}
void desk_launch_origin(struct desktop *d, unsigned origin, const char *label)
{
    memset(&d->launch_request,0,sizeof(d->launch_request));
    d->launch_request.origin=origin;
    if (label) snprintf(d->launch_request.label,sizeof(d->launch_request.label),"%s",label);
}
/* fx-dosmode: while the MS-DOS mode session runs nothing else starts
 * (Windows 98: "No other processes are allowed to run simultaneously"). */
static int dosmode_running(const struct desktop *d)
{ return d->dosmode.state==DESK_DOSMODE_ACTIVE || d->dosmode.state==DESK_DOSMODE_RETURNING; }
/* All launch routes replace the entire one-shot payload, including on failure.
 * A previous single-file/page argument and a vector must never be combined. */
static int task_launch(struct desktop *d,const struct desk_program *program,
                       const char *argument,const char *const *args,unsigned count)
{
    launch_clear(d);
    d->launch_deferred=0;
    if (d->power.state) return -EBUSY;
    if (!strcmp(program->name,"tasks")) {
        /* All entry points (menu, Run, shortcuts and client requests) share
         * the launch-bound role. A reserved async slot already owns this
         * instance, even before its PID and CREATE_WINDOW arrive. */
        for (int i=0;i<DESK_CLIENTS;i++) {
            struct desk_client *c=&d->clients[i];
            if (c->channel<0 || !c->taskman || c->owned_sub || c->closing) continue;
            if (c->window) {
                if (c->collapsed) desk_collapse(d,i);
                (void)desk_task_switch(d,c->window_id);
            }
            /* PID 0 acknowledges reuse of an admitted spawn immediately;
             * it must not defer a reply to a second, nonexistent launch. */
            return (int)c->pid;
        }
    }
    if (!d->launch) return -ENOSYS;
    if (desk_program_console(program->name)) {
        /* fx-areafix1 (LIFE), trial run d040c98b: Start > Programs >
         * Developer > Lua and Tiny C Compiler ran with no window (and the
         * self-test's launch was refused). A console program opens in a
         * console window: the Terminal runs it ("--run=<name>" and its
         * arguments) and shows its output and input. */
        const struct desk_program *terminal=NULL;
        for (unsigned k=0;k<d->program_count && !terminal;k++) if (!strcmp(d->programs[k].name,"terminal")) terminal=&d->programs[k];
        if (!terminal) return -ENOENT;
        char run[sizeof(program->name)+8]; snprintf(run,sizeof(run),"--run=%s",program->name);
        const char *words[CIUKI_ARGV_MAX]; unsigned n=0;
        /* fx-areafix-life2: the window closes when the program ends (Windows
         * 98 console window, PIF "Close on exit" on by default) unless the
         * shortcut's Close on exit is off or the program's own default
         * keeps it (console_program.h: TCC, Hello, libc smoke test). A
         * launch with an explicit working directory (a shortcut's Start in)
         * keeps it; otherwise the Terminal starts in the user's home. */
        if (desk_console_keep_open(program->name,(uint32_t)d->launch_console)) words[n++]="--keep-open";
        if (d->launch_cwd) words[n++]="--keep-directory";
        words[n++]=run;
        if (argument && argument[0]) words[n++]=argument;
        for (unsigned a=0;a<count && n<CIUKI_ARGV_MAX;a++) words[n++]=args[a];
        return task_launch(d,terminal,NULL,words,n);
    }
    d->launch_arg=argument && argument[0] ? argument : NULL;
    for (unsigned a=0;a<count;a++) d->launch_argv[a]=args[a];
    errno=0;
    d->launch_request.fg_grant=desk_fg_request_grants(d);   /* fx-xprocwin round 2: decided now, kept by a queued launch */
    int pid=d->launch(d,program), error=errno;
    if (pid>0 && d->launch_request.fg_grant) desk_fg_grant(d,(uint32_t)pid);
    launch_clear(d);
    if (!pid && !d->launch_deferred) return -EIO;   /* a launcher must not return 0 unless it queued */
    return pid<0 ? -(error ? error : EIO) : pid;
}
int desk_task_launch_args(struct desktop *d, const char *name, const char *const *args, unsigned count)
{
    if (!args || !count || count > sizeof(d->launch_argv) / sizeof(d->launch_argv[0])) {
        launch_clear(d); return launch_done(d,-EINVAL);
    }
    const char *copy[sizeof(d->launch_argv) / sizeof(d->launch_argv[0])];
    for (unsigned a=0;a<count;a++) copy[a]=args[a];
    launch_clear(d);
    if (desk_session_busy(d) || dosmode_running(d)) return launch_done(d,-EBUSY);
    const char *test_name=desk_test_program_name(name);
    if (test_name) name=test_name;
    if (!strncmp(name,"/Programs/",sizeof("/Programs/")-1)) name+=sizeof("/Programs/")-1;
    for (unsigned k=0; k<d->program_count; k++) if (!strcmp(d->programs[k].name,name))
        return launch_done(d,task_launch(d,&d->programs[k],NULL,copy,count));
    return launch_done(d,-ENOENT);
}
int desk_task_launch(struct desktop *d, const char *name, const char *argument)
{
    launch_clear(d);
    if (desk_session_busy(d) || dosmode_running(d)) return launch_done(d,-EBUSY);
    const char *test_name=desk_test_program_name(name);
    if (test_name) name=test_name;
    if (!strncmp(name,"/Programs/",sizeof("/Programs/")-1)) name+=sizeof("/Programs/")-1;
    if(!strcmp(name,"files") && argument && !strcmp(argument,"dialup:")) {
        for(int k=0;k<DESK_CLIENTS;k++) {
            struct desk_client *c=&d->clients[k];
            if(c->channel>=0 && c->window && c->program==DESK_APP_FILES && c->folder_valid && !strcmp(c->folder_path,DESK_DIALUP_FOLDER)) {
                if(c->collapsed)desk_collapse(d,k);
                (void)desk_task_switch(d,c->window_id);return launch_done(d,(int)c->pid);
            }
        }
    }
    if (!strcmp(name,"help")) {
        const char *arg=argument && *argument ? argument : "topic:welcome";
        size_t n=strlen(arg); if (n>DESK_ARG_MAX) return launch_done(d,-EINVAL);
        for (unsigned k=0;k<DESK_CLIENTS;k++) {
            struct desk_client *c=&d->clients[k];
            if (c->channel<0 || c->closing || strcmp(c->application,"help")) continue;
            struct ciuki_message msg; desk_message(&msg,DESK_LAUNCH,20+(unsigned)n);
            desk_put32(msg.data+4,1); desk_put32(msg.data+8,4); memcpy(msg.data+12,"help",4);
            desk_put32(msg.data+16,(uint32_t)n); memcpy(msg.data+20,arg,n); desk_queue(d,(int)k,&msg);
            if (c->window) { if (c->collapsed) desk_collapse(d,(int)k); (void)desk_task_switch(d,c->window_id); }
            d->help_starting=0; return launch_done(d,(int)c->pid);
        }
        if (d->help_starting) { snprintf(d->help_pending,sizeof(d->help_pending),"%s",arg); return launch_done(d,0); }
    }
    for (unsigned k=0; k<d->program_count; k++) if (!strcmp(d->programs[k].name,name))
    {
        int result=task_launch(d,&d->programs[k],argument,NULL,0);
        if (!strcmp(name,"help") && !result && d->launch_deferred) d->help_starting=1;
        return launch_done(d,result);
    }
    return launch_done(d,-ENOENT);
}

int desk_ide_launch(struct desktop *d,const char *path)
{
    launch_clear(d);
    if (desk_session_busy(d)) return launch_done(d,-EBUSY);
    size_t n=strlen(path);
    if (n<=11 || n>DESK_ARG_MAX || strncmp(path,"/Documents/",11)) return launch_done(d,-EPERM);
    const char *start=path+11;
    for (const char *p=start;;++p) {
        unsigned char ch=(unsigned char)*p;
        if (!ch || ch=='/') {
            size_t len=(size_t)(p-start);
            if (!len || (len==1 && *start=='.') || (len==2 && start[0]=='.' && start[1]=='.')) return launch_done(d,-EINVAL);
            if (!ch) break;
            start=p+1;
        } else if (ch<32 || ch>126 || ch=='\\' || ch==':') return launch_done(d,-EINVAL);
    }
    if (!d->launch) return launch_done(d,-ENOSYS);
    /* The ordinary launcher owns channel creation, child tracking and reap.
       Kernel ELF validation still admits/rejects the actual file. A generic
       project app gets no Task Manager, mixer, Files or IDE privileges. */
    struct desk_program program={0};
    strcpy(program.name,"ciukide-app"); memcpy(program.path,path,n+1);
    return launch_done(d,task_launch(d,&program,NULL,NULL,0));
}
/* fx-8: a launch that completed on the launcher worker. The synchronous
 * routes reported their own failures; this reports the late result the
 * same way: the client's TASK_RESULT (sent only to the same requester),
 * the Run and Games messages, AutoPlay's message, else a notification. */
void desk_launch_completed(struct desktop *d, const struct desk_launch_request *r, const char *name, int result)
{
    if(desk_logon_launched)desk_logon_launched(d,r,name,result);
    if(r->origin==DESK_LAUNCH_LOGON)return;
    /* fx-xprocwin round 2: a queued launch started a process of the foreground. */
    if (result>0 && r->fg_grant) desk_fg_grant(d,(uint32_t)result);
    /* Ownership survives the requester: clean failed spawn stages before
     * checking whether its original slot/channel still exists. */
    if(r->embedded_media && !strcmp(name,"mplayer") && result<0)embedded_media_failed(r->argument);
    if (!strcmp(name,"help")) {
        d->help_starting=0;
        if (result>0 && d->help_pending[0]) {
            char arg[DESK_ARG_MAX+1]; memcpy(arg,d->help_pending,sizeof(arg)); d->help_pending[0]=0;
            (void)desk_task_launch(d,"help",arg);
        } else d->help_pending[0]=0;
    }
    char text[200];
    switch (r->origin) {
    case DESK_LAUNCH_CLIENT:
    case DESK_LAUNCH_SELFTEST: {
        if (r->client<0 || r->client>=DESK_CLIENTS) return;
        struct desk_client *c=&d->clients[r->client];
        if (c->channel!=r->channel || c->channel<0 || c->pid!=r->pid || c->spawn_pending) return;
        if (r->recent && result>0 && d->shell && !d->sh.gate) { cfg_recent_add(&d->sh.cfg, r->argument); d->sh.want_save = 1; }
        struct ciuki_message reply;
        desk_message(&reply, DESK_TASK_RESULT, 16); desk_put32(reply.data + 4, r->serial);
        desk_put32(reply.data + 8, r->opcode); desk_put32(reply.data + 12, (uint32_t)result);
        desk_queue(d, r->client, &reply);
        return;
    }
    case DESK_LAUNCH_RUN:
        if (r->run_command[0]) {
            if (result>=0) desk_run_remember(d,r->run_command);
            desk_run_result(d,r->run_command,result<0 ? result : 0);
            return;
        }
        if (result<0) {
            snprintf(text,sizeof(text),_("'%s' could not be started.\n%s (%d)"),name,ciuki_strerror(-result),-result);
            desk_shell_notice(d,C_("dialog title","Run"),text,1);
        }
        return;
    case DESK_LAUNCH_GAME:
        if (result<0) {
            snprintf(text,sizeof(text),_("'%s' could not be started (error %d)."),r->label[0] ? r->label : name,-result);
            desk_shell_notice(d,_("Games"),text,1);
        }
        return;
    case DESK_LAUNCH_BRIDGE:   /* fx-sshfix L6: the SSH client learns the outcome; no notice at the console */
        if (desk_console_bridge_completed) desk_console_bridge_completed(d, r->serial, result);
        return;
    case DESK_LAUNCH_SCHEDULE:
        if (desk_schedsvc_completed) desk_schedsvc_completed(d, r->serial, result);
        if (result < 0) desk_shell_notify_error(d, _("Scheduled task did not start"), -result);
        return;
    case DESK_LAUNCH_PRINTCONN:   /* fx-pointprint c20: the Win32 caller gets the result as AddPrinterConnection's error, not a notice */
        if (desk_printconn_completed) desk_printconn_completed(d, result);
        return;
    case DESK_LAUNCH_AUTOPLAY:
        if (result<0) desk_shell_notice(d,_("AutoPlay"),_("The selected program could not be started."),1);
        return;
    default:
        if (result<0) desk_shell_notify_error(d,_("Program did not start"),-result);
        return;
    }
}

/* Shutdown is driven by the ordinary IPC/reap/paint loop, never by sleeps.
 * A channel CLOSE/disconnect is not proof that its process (or VM) exited. */
static int session_w32(struct desktop *d, unsigned action, uint32_t flags, struct desk_w32_status *st);
static int power_live(struct desktop *d, struct desk_power_target *t);
static void power_target(struct desktop *d, uint32_t pid, const char *name, int owned, int w32)
{
    if (!pid || pid==d->self_pid) return;
    for (unsigned i=0; i<d->power.count; i++) if (d->power.targets[i].pid==pid) {
        d->power.targets[i].owned|=owned; d->power.targets[i].w32|=w32;
        if (name && name[0]) snprintf(d->power.targets[i].name,sizeof(d->power.targets[i].name),"%s",name);
        return;
    }
    struct desk_power_target *t=NULL;
    if (d->power.count<DESK_POWER_TARGETS) t=&d->power.targets[d->power.count++];
    else {
        /* Review 2, finding 8: a full table reclaims an entry whose process
         * is confirmed gone; none left: the inventory cannot be represented
         * and the sequence stops at the busy dialog (unresolved). */
        for (unsigned i=0; i<d->power.count && !t; i++) if (!power_live(d,&d->power.targets[i])) t=&d->power.targets[i];
        if (!t) {
            if (!d->power.targets_overflow) fprintf(stderr,"[desktop] power target table full pid=%u: inventory not represented\n",pid);
            d->power.targets_overflow=1; return;
        }
    }
    memset(t,0,sizeof(*t));
    t->pid=pid; t->owned=owned; t->w32=w32;
    if (name && name[0]) snprintf(t->name,sizeof(t->name),"%s",name);
    else snprintf(t->name,sizeof(t->name),"PID %u",pid);   /* l10n-ignore */
}
static int power_live(struct desktop *d, struct desk_power_target *t)
{
    if (t->gone) return 0;
    if (t->owned) {
        for (int i=0; i<DESK_CLIENTS; i++) if (d->children[i].pid==t->pid) return 1;
        t->gone=1; return 0;
    }
    if (d->power_alive && d->power_alive(d,t->pid)==0) { t->gone=1; return 0; }
    return 1; /* Unknown is still pending, including after IPC disconnect. */
}
static void power_terminate(struct desktop *d, struct desk_power_target *t, int sig)
{
    if (!power_live(d,t)) return;
    t->terminated=1;
    if (d->terminate && d->terminate(t->pid,sig)<0 && errno==ESRCH) t->gone=1;
    for (int i=0; i<DESK_CLIENTS; i++) if (d->children[i].pid==t->pid) d->children[i].term_sent=1;
}
/* fx-sessionend: the full-screen session-end card (session_screen.c) shows
 * the power sequence and the session's End Task question when it is linked
 * (the desktop binary); host harnesses without it keep the windows. The
 * card repaints only what changed, so the power steps do not repaint the
 * whole desktop (desk_theme_changed) while it covers the screen. */
extern int desk_sescreen_owns(const struct desktop *) __attribute__((weak));
extern void desk_sescreen_vetoed(struct desktop *, const char *) __attribute__((weak));
extern void desk_sescreen_hold(struct desktop *) __attribute__((weak));
static int sescreen(const struct desktop *d) { return desk_sescreen_owns && desk_sescreen_owns(d); }
static int power_window(struct desktop *d) { return sescreen(d) ? -1 : desk_internal_open(d,DESK_INTERNAL_POWER); }
static void power_changed(struct desktop *d) { if (!sescreen(d)) desk_theme_changed(d); }
int desk_power_progress(struct desktop *d, unsigned *done, const char **waiting)
{
    struct desk_power_sequence *p=&d->power;
    unsigned closed=0; *waiting=NULL;
    for (unsigned i=0; i<p->count; i++) {
        if (!power_live(d,&p->targets[i])) closed++;
        else if (!*waiting) *waiting=p->targets[i].name;
    }
    *done=closed;
    return (int)p->count;
}
/* T23 c42f556e: every live Win32 process is a target too. The first Quake
 * III installer lost its desktop connection and went on copying its files
 * with no window: no client and no child named it, so it was never closed,
 * its open files kept call 73 at EBUSY ("Unknown storage holder") and Force
 * had nobody to end. Review P2-4: the table holds every process the kernel
 * can (DESK_POWER_TARGETS); a failed list is recorded, fetched again on the
 * next tick and before Force, never taken as "no programs". */
static void power_list_w32(struct desktop *d)
{
    struct desk_power_sequence *p=&d->power;
    if (!d->power_w32_pids) return;
    uint32_t pids[DESK_POWER_TARGETS];
    int n=d->power_w32_pids(d,pids,DESK_POWER_TARGETS);
    if (n==-EAGAIN) { p->w32_list_retry=1; return; }
    if (n<0) {
        if (p->w32_list_error!=n) fprintf(stderr,"[desktop] power win32 list unavailable error=%d\n",-n);
        p->w32_list_error=n; p->w32_list_retry=1; return;
    }
    if (p->w32_list_error) fprintf(stderr,"[desktop] power win32 list recovered programs=%d\n",n);
    p->w32_list_error=0; p->w32_list_retry=0; p->w32_listed=1;
    for (int k=0; k<n && k<DESK_POWER_TARGETS; k++) {
        int known=0;
        for (unsigned j=0; j<p->count; j++) if (p->targets[j].pid==pids[k]) { p->targets[j].w32=1; known=1; }
        if (known) continue;
        /* fx-area-shell: Windows 98's Close Program names a windowless program by its module, never a PID. */
        char name[DESK_TITLE_MAX+1];
        if (!d->process_name || d->process_name(d,pids[k],name,sizeof(name)) || !name[0]) snprintf(name,sizeof(name),"%s",_("Windows program"));
        power_target(d,pids[k],name,0,1);
    }
}
/* Review P1-2: after the session's COMMIT the broker delivers
 * WM_ENDSESSION(TRUE) to every Win32 window in turn and its STATUS reports
 * ENDED once all were answered. Until then a Win32 program may be saving
 * and is never ended automatically. */
static void power_w32_status(struct desktop *d)
{
    struct desk_power_sequence *p=&d->power;
    if (!p->w32_asked || p->w32_ended || d->now_ns<p->w32_next_status) return;
    int any=0;
    for (unsigned i=0; i<p->count && !any; i++) any=p->targets[i].w32 && power_live(d,&p->targets[i]);
    if (!any) return;
    p->w32_next_status=d->now_ns+DESK_SESSION_POLL_NS;
    struct desk_w32_status st={0};
    if (session_w32(d,DESK_W32_SESSION_STATUS,0,&st)) return;   /* asked again; bounded by DESK_WAIT_TO_KILL_NS */
    if (st.state==DESK_W32_ENDED) {
        p->w32_ended=1;
        fprintf(stderr,"[desktop] power win32 end-session ended after %llu ms\n",(unsigned long long)((d->now_ns-p->w32_commit_ns)/1000000ull));
    }
}
static uint32_t power_serials;
void desk_power_begin(struct desktop *d, int action)
{
    if (!d->shell || d->sh.gate || d->power.state || action<1 || action>DESK_ACTION_DOSMODE) return;
    /* fx-filesresident: the resident Files ends with its windows, which the sequence closes like any other. */
    if (desk_files_host_retire) desk_files_host_retire(d,"session");
    memset(&d->power,0,sizeof(d->power));
    if (!++power_serials) ++power_serials;
    d->power.serial=power_serials;
    d->power.state=DESK_POWER_CLOSING; d->power.action=action;
    if (d->power_maintenance && (action==1 || action==2)) d->power_maintenance(1);
    d->power.previous_focus=d->focus;
    d->power.close_deadline=d->now_ns+DESK_POWER_CLOSE_NS;
    desk_menu_close(d);
    d->sh.volume_open=d->sh.volume_drag=d->sh.switcher=d->sh.tooltip=0;
    d->sh.power_open=d->sh.brightness_drag=0;   /* fx-powerdisp */
    d->sh.want_run[0]=0; d->action=-1;
    d->drag=-1; d->resize_edges=0; d->geometry_outline=0; d->title_down=d->title_hot=0;
    for (int i=0; i<DESK_CLIENTS; i++) {
        struct desk_client *c=&d->clients[i];
        if (!c->internal && c->channel>=0) power_target(d,c->pid,c->title,0,c->version==DESK_V3_VERSION && c->v3_win32_hwnd);
    }
    for (int i=0; i<DESK_CLIENTS; i++) power_target(d,d->children[i].pid,NULL,1,0);
    /* The G3 session's Win32 outcome (review P1-2/P1-3): committed, or never
     * asked (broker unavailable). Read once; a later sequence asks again. */
    d->power.w32_asked=d->session.w32_committed; d->power.w32_unknown=d->session.w32_unknown;
    d->power.w32_commit_ns=d->now_ns; d->session.w32_committed=0;
    power_list_w32(d);
    /* G3: after every program agreed, a registered window gets END_SESSION(1)
     * (exit without prompting), a Win32 window already got WM_ENDSESSION from
     * the broker; any other window gets its ordinary close message. */
    for (int i=0; i<DESK_CLIENTS; i++) {
        struct desk_client *c=&d->clients[i];
        if (!c->window) continue;
        if (c->session_end==1 && c->channel>=0 && !c->closing) {
            session_send_end(d,i,1); c->closing=1; desk_caption_damage(d,i);
        } else if (c->session_end==2) { c->closing=1; desk_caption_damage(d,i); }
        else desk_request_close(d,i);
    }
    for (int i=0; i<DESK_CLIENTS; i++) if (d->children[i].pid)
        d->children[i].close_ns=d->power.close_deadline;
    snprintf(d->power.text,sizeof(d->power.text),"%s",action==3 ? _("Logging off...\nClosing programs and virtual machines.") :
                       action==DESK_ACTION_DOSMODE ? _("Preparing to run CiukiDOS mode...\nClosing programs and virtual machines.") :
                       _("Shutting down...\nClosing programs and virtual machines."));
    d->power.window=power_window(d);
    desk_theme_changed(d);   /* menus and popups closed; the card's first frame is full */
}
/* Review 2, finding 3: once call 73 runs the kernel may be flushing or
 * stopping devices; the sequence cannot be taken back until it returns
 * (EBUSY changed nothing and Cancel is possible again). */
int desk_power_cancelable(const struct desktop *d)
{
    /* Review 3, finding 2: the worker-in-flight marker, not the timer, says
     * whether call 73 may still act; the 15 s timeout changes nothing here. */
    return d->power.state && d->power.state!=DESK_POWER_DONE && !d->power.worker_inflight && !d->power.call_stuck && !d->power.force_power;
}
void desk_power_cancel(struct desktop *d)
{
    if (d->power.state==DESK_POWER_DONE) return; /* flushed/stopped session cannot resume */
    if (d->power.state && !desk_power_cancelable(d)) { fprintf(stderr,"[desktop] power cancel refused: call 73 in progress\n"); return; }
    if (d->power.action==DESK_ACTION_DOSMODE && d->dosmode_cancel) {
        int e=d->dosmode_cancel(d);
        if(e){
            d->power.last_error=e<0 ? -e : e;
            snprintf(d->power.text,sizeof(d->power.text),_("CiukiDOS restart could not be canceled (error %d).\nRetry Cancel to clear the boot selection."),d->power.last_error);
            power_changed(d);return;
        }
    }
    /* fx-dosmode: Cancel before the session started keeps the desktop. */
    if (d->power.state && d->power.action==DESK_ACTION_DOSMODE && d->dosmode.state==DESK_DOSMODE_PENDING) d->dosmode.state=DESK_DOSMODE_IDLE;
    if (d->sound_cancel) d->sound_cancel(d);
    if (!d->power.state || d->power.state==DESK_POWER_DONE) return;
    int window=d->power.window, focus=d->power.previous_focus;
    if (d->power_maintenance && (d->power.action==1 || d->power.action==2)) d->power_maintenance(0);
    d->power.state=DESK_POWER_IDLE;
    if (window>=0 && d->clients[window].internal==DESK_INTERNAL_POWER) desk_drop_client(d,window);
    for (int i=0; i<DESK_CLIENTS; i++) {
        for (unsigned j=0; j<d->power.count; j++) if (d->children[i].pid==d->power.targets[j].pid) {
            d->children[i].close_ns=0; d->children[i].term_sent=0;
        }
        d->clients[i].closing=0; d->clients[i].close_sent_ns=0; d->clients[i].session_end=0;
    }
    d->sh.modifiers=0; d->sh.logo_down=d->sh.alt_routed=d->sh.alt_used=d->sh.alt_code=0;
    memset(d->keys,0,sizeof(d->keys)); d->buttons=d->routed_buttons=0; d->routed_popup=0;
    d->sh.want_save=d->sh.want_mixer=d->sh.want_reload=d->sh.want_power=0;
    desk_focus(d,focus>=0 && d->clients[focus].window ? focus : -1);
    power_changed(d);   /* fx-sessionend: the card's unbind repaints the desktop once; a held card is not repainted */
}
/* The user decides (Windows 98: the End Task dialog at shut down; here
 * "Some programs are still running" with Force and Cancel). The text names
 * every live target and the state that stopped the sequence. */
static void power_busy(struct desktop *d)
{
    struct desk_power_sequence *p=&d->power;
    int restart=p->action==1;   /* fx-l10n: whole sentences per action (no verb fragments) */
p->state=DESK_POWER_BUSY;
    if (p->flush_error) {
        snprintf(p->text,sizeof(p->text),_("Registry changes could not be saved (error %d).\n"
                 "The session remains open. Cancel and try again, or click Force\n"
                 "to continue; changes not written to disk may be lost."),p->flush_error);
    } else if (p->call_stuck) {
        snprintf(p->text,sizeof(p->text),"%s",restart ?
                 _("Restart is waiting for a disk operation that has not finished.\n"
                   "Click Force to restart the computer without waiting: information not yet\n"
                   "written to disk may be lost, and ScanDisk will check the disk at the next start.") :
                 _("Shut down is waiting for a disk operation that has not finished.\n"
                   "Click Force to turn off the computer without waiting: information not yet\n"
                   "written to disk may be lost, and ScanDisk will check the disk at the next start."));
    } else {
        snprintf(p->text,sizeof(p->text),"%s",_("Some programs are still running:"));
        unsigned count=0, w32_live=0;
        for (unsigned i=0; i<p->count; i++) if (power_live(d,&p->targets[i])) {
            w32_live+=p->targets[i].w32;
            size_t n=strlen(p->text);
            if (sizeof(p->text)-n<300) { strcat(p->text,"\n..."); break; }
            snprintf(p->text+n,sizeof(p->text)-n,"\n%.48s",p->targets[i].name);
            count++;
        }
        if (!count) strcat(p->text,p->last_error==EAGAIN ? _("\nThe desktop has not finished its own work.") :
                           p->w32_list_error || p->targets_overflow || (p->w32_unknown && !p->w32_listed) ? _("\n(none known)") :
                           _("\nUnknown storage holder (no client remains)."));
        size_t n=strlen(p->text);
        if (p->w32_list_error) snprintf(p->text+n,sizeof(p->text)-n,_("\nThe Windows programs could not be listed (error %d)."),-p->w32_list_error);
        else if (p->w32_unknown && !p->w32_listed) snprintf(p->text+n,sizeof(p->text)-n,_("\nThe Windows programs could not be listed or asked to save their work."));
        else if (w32_live && p->w32_asked && !p->w32_ended) snprintf(p->text+n,sizeof(p->text)-n,_("\nThe Windows programs have not finished ending their session."));
        else if (w32_live && !p->w32_asked) snprintf(p->text+n,sizeof(p->text)-n,_("\nThe Windows programs could not be asked to save their work."));
        n=strlen(p->text);
        if (p->targets_overflow) snprintf(p->text+n,sizeof(p->text)-n,_("\nSome programs could not be tracked."));
        n=strlen(p->text);
        if (p->forced) snprintf(p->text+n,sizeof(p->text)-n,"%s",restart ?
            _("\nClick Force again to restart the computer without waiting:\nunsaved information may be lost and ScanDisk will check the disk at the next start.") :
            _("\nClick Force again to turn off the computer without waiting:\nunsaved information may be lost and ScanDisk will check the disk at the next start."));
    }
    if (p->window>=0) desk_drop_client(d,p->window);
    p->window=power_window(d);
    power_changed(d);
}
void desk_power_force(struct desktop *d)
{
    struct desk_power_sequence *p=&d->power;
    if (p->state!=DESK_POWER_BUSY) return;
    /* Review P1-1: a call 73 that does not return, or programs that survive
     * even SIGKILL (a thread in a kernel wait that never ends), must not
     * leave the machine on: the second Force (or the first on a stuck call)
     * is the forced restart or power off. */
    if (p->action!=3 && p->action!=DESK_ACTION_DOSMODE && (p->call_stuck || p->aux_stuck || p->forced)) {
        p->force_power=1;
        fprintf(stderr,"[desktop] power forced action=%d reason=%s\n",p->action,p->call_stuck ? "call-73-not-returned" : p->aux_stuck ? "desktop-work-not-finished" : "second-force");
    }
    power_list_w32(d);   /* review P2-4: the inventory is reconciled before Force */
    /* T23 c42f556e: Force is TerminateProcess (SIGKILL): the deadline's
     * SIGTERM already failed to end these programs. */
    for (unsigned i=0; i<p->count; i++) power_terminate(d,&p->targets[i],SIGKILL);
    p->forced=1; p->call_stuck=0;
    p->state=DESK_POWER_FORCE;
    p->next_try=d->now_ns+DESK_POWER_RETRY_NS;
    if (p->force_power) snprintf(p->text,sizeof(p->text),"%s",p->action==1 ? _("Shutting down...\nForcing the computer to restart.") :
                                 _("Shutting down...\nForcing the computer to turn off."));
    else snprintf(p->text,sizeof(p->text),"%s",_("Shutting down...\nWaiting for terminated programs."));
    power_changed(d);
}
/* Log Off alone keeps a resident desktop; DOS mode follows system restart. */
static void power_session_end(struct desktop *d)
{
    /* fx-sessionend: the card stays until LOGON's screen replaces it (no
     * desktop frame between the two). */
    if (sescreen(d) && desk_sescreen_hold) desk_sescreen_hold(d);
    desk_power_cancel(d);
    if (d->logoff) d->logoff(d);
}
void desk_power_tick(struct desktop *d)
{
    struct desk_power_sequence *p=&d->power;
    if (!p->state || d->sh.gate || p->state==DESK_POWER_BUSY || p->state==DESK_POWER_DONE) return;
    if (p->state==DESK_POWER_CLOSING) {
        if (p->w32_list_retry) power_list_w32(d);
        power_w32_status(d);
        int pending=0, w32_waiting=0;
        for (unsigned i=0; i<p->count; i++) if (power_live(d,&p->targets[i])) {
            pending=1;
            /* Review P1-2: a Win32 program is ended automatically only after
             * the broker reported its WM_ENDSESSION done; one never asked
             * (review P1-3) or still saving waits for the user's Force. */
            if (p->targets[i].w32 && !(p->w32_asked && p->w32_ended)) { w32_waiting=1; continue; }
            if (d->now_ns>=p->close_deadline && !p->targets[i].terminated) power_terminate(d,&p->targets[i],SIGTERM);
        }
        if (pending && d->now_ns<p->close_deadline) return;
        if (w32_waiting) {
            if (p->w32_asked && d->now_ns<p->w32_commit_ns+desk_wait_to_kill_ns(d)) return;   /* WaitToKillAppTimeout */
            if (p->w32_asked && desk_auto_end(d) && !p->auto_ended) {
                /* fx-endsession round 2, AutoEndTasks = 1: "When the time
                 * specified in this entry expires ... the system ends the
                 * process automatically" (Windows 2000 Registry Reference,
                 * WaitToKillAppTimeout): the user's Force, once, unasked. */
                p->auto_ended=1;
                fprintf(stderr,"[desktop] power win32 end-session not finished after %u ms: AutoEndTasks, programs ended\n",(unsigned)(desk_wait_to_kill_ns(d)/1000000ull));
                power_busy(d); desk_power_force(d); return;
            }
            fprintf(stderr,"[desktop] power win32 %s: asking the user\n",p->w32_asked ? "end-session not finished" : "programs not asked");
            power_busy(d); return;
        }
        /* Review 2, findings 4 and 8: an inventory that could not be listed,
         * Win32 programs never asked with no list to show there are none, or
         * processes the table could not hold: nothing proceeds on its own;
         * the user cancels or forces. */
        if (p->w32_list_error || (p->w32_unknown && !p->w32_listed) || p->targets_overflow) {
            if (d->now_ns<p->close_deadline) return;
            fprintf(stderr,"[desktop] power inventory unresolved list_error=%d unknown=%d listed=%d overflow=%d: asking the user\n",
                    p->w32_list_error,p->w32_unknown,p->w32_listed,p->targets_overflow);
            power_busy(d); return;
        }
        if (p->action==3 || p->action==DESK_ACTION_DOSMODE) {
            /* G32: retain G3 veto/close semantics, then return to logon.
             * DOS mode: the same closing, followed by orderly machine restart. */
            if (pending) {
                for (unsigned i=0; i<p->count; i++) if (power_live(d,&p->targets[i]) && !p->targets[i].terminated) power_terminate(d,&p->targets[i],SIGTERM);
                if (d->now_ns<p->close_deadline+DESK_POWER_BUSY_NS) return;
            }
        }
        p->state=DESK_POWER_RETRY; p->next_try=d->now_ns;
        p->busy_deadline=d->now_ns+DESK_POWER_BUSY_NS;
    }
    if ((p->action==3 || p->action==DESK_ACTION_DOSMODE) && p->state==DESK_POWER_FORCE) {   /* Force after a log-off busy dialog */
        int pending=0;
        for (unsigned i=0; i<p->count; i++) pending|=power_live(d,&p->targets[i]);
        if (pending && d->now_ns<p->next_try+DESK_POWER_BUSY_NS) return;
    }
    if (d->now_ns<p->next_try) return;
    if (p->action!=3 && !p->force_power && d->sound_shutdown && !d->sound_shutdown(d)) {
        /* Review 3, finding 1: the desktop's own readiness (sound tail,
         * settings/wallpaper/folder/media/custom workers) is bounded; a
         * worker stuck behind a filesystem lock leads to the busy dialog
         * and Force, which runs the forced action past these checks. */
        if (!p->aux_started_ns) p->aux_started_ns=d->now_ns;
        if (d->now_ns>=p->aux_started_ns+DESK_POWER_CALL_NS && !p->aux_stuck) {
            fprintf(stderr,"[desktop] power desktop work not finished after %llu ms: asking the user\n",
                    (unsigned long long)((d->now_ns-p->aux_started_ns)/1000000ull));
            p->aux_stuck=1; p->last_error=EAGAIN;
            power_busy(d);
        }
        return;
    }
    p->aux_started_ns=0;
    if (!p->force_power && !((p->action==3 || p->action==DESK_ACTION_DOSMODE) && p->forced) && !p->session_flushed && d->session_flush) {
        if (!p->flush_deadline) p->flush_deadline=d->now_ns+DESK_POWER_BUSY_NS;
        int error=d->session_flush(d);
        if (error) {
            if (error!=-EAGAIN || !p->flush_error) p->flush_error=error<0 ? -error : error;
            p->last_error=p->flush_error;
            if (p->state==DESK_POWER_FORCE || d->now_ns>=p->flush_deadline) power_busy(d);
            else p->next_try=d->now_ns+DESK_POWER_RETRY_NS;
            return;
        }
        p->flush_error=0;p->session_flushed=1;
    }
    if (p->action==3) {
        power_session_end(d);
        return;
    }
    /* Physical DOS must pass the ordinary flush/unmount/quiesce path. A
     * forced reset cannot establish that storage ownership boundary. */
    if (p->action==DESK_ACTION_DOSMODE && p->force_power) { p->last_error=EPERM; power_busy(d); return; }
    if (!p->prepared) { p->prepared=1; if (d->power_prepare) d->power_prepare(d); }
    int r;
    if (p->force_power) {
        if (d->power_force_request) r=d->power_force_request(p->action);
        else { errno=ENOSYS; r=-1; }
    } else if (d->power_request) r=d->power_request(d,p->action);
    else { errno=ENOSYS; r=-1; }
    if (!r) { p->state=DESK_POWER_DONE; return; } /* real success never returns */
    int error=errno;
    p->last_error=error;
    if (error==EINPROGRESS) {
        /* Review P1-1: the orderly call runs on another thread and the
         * desktop stays live; past DESK_POWER_CALL_NS the user is told and
         * Force becomes the forced action. The in-flight marker outlives the
         * timeout (review 3, finding 2): no Cancel until the worker returned. */
        p->worker_inflight=1;
        if (!p->call_started_ns) p->call_started_ns=d->now_ns;
        p->next_try=d->now_ns+DESK_POWER_RETRY_NS;
        if (d->now_ns>=p->call_started_ns+DESK_POWER_CALL_NS) {
            fprintf(stderr,"[desktop] power call 73 action=%d not returned after %llu ms: asking the user\n",
                    p->action,(unsigned long long)((d->now_ns-p->call_started_ns)/1000000ull));
            p->call_stuck=1; p->call_started_ns=0;
            power_busy(d);
        }
        return;
    }
    p->call_started_ns=0; p->worker_inflight=0;
    int progress=d->power_state ? d->power_state() : 0;
    if (progress>=0 && (progress&(CIUKI_POWER_STOPPED|CIUKI_POWER_UNCERTAIN))) {
        p->state=DESK_POWER_DONE;
        /* fx-acpioff: ENOTSUP is the kernel's "no soft-off method on this
         * computer" (T23 image 5bb73dba showed "error 95"): a normal ending,
         * the Windows 98 "It is now safe to turn off your computer" screen
         * without an error code. Any other error means a method existed
         * and the machine stayed on: it is shown. */
        char error_text[48];
        if (error==ENOTSUP) snprintf(error_text,sizeof(error_text),"%s",_("no power-off method"));
        else snprintf(error_text,sizeof(error_text),_("error %d"),error);
        if (p->force_power)
            snprintf(p->text,sizeof(p->text),p->action==1 ?
                     _("The computer could not be restarted automatically (%s).\nInformation not yet written to disk may be lost.\nTurn the computer off with its power button;\nScanDisk will check the disk at the next start.") :
                     _("The computer could not be turned off automatically (%s).\nInformation not yet written to disk may be lost.\nTurn the computer off with its power button;\nScanDisk will check the disk at the next start."),
                     error_text);
        else if (progress&CIUKI_POWER_UNCERTAIN)
            du_power_uncertain_text(p->text,sizeof(p->text),error,(uint32_t)progress);   /* fx-hlautorun: names the refusing component */
        else if (error==ENOTSUP)
            snprintf(p->text,sizeof(p->text),"%s",_("Programs are closed and devices have stopped.\nIt is now safe to turn off your computer."));
        else
            snprintf(p->text,sizeof(p->text),_("Programs are closed and devices have stopped.\nIt is now safe to turn off your computer.\nPower-off returned error %d."),error);
        p->stopped=!p->force_power && !(progress&CIUKI_POWER_UNCERTAIN);   /* fx-sessionend: the card's "safe to turn off" title */
        power_changed(d); return;
    }
    if (error==EBUSY || error==EAGAIN) {   /* EAGAIN: the desktop's own worker or no thread (review 2, finding 2) */
        if (p->state==DESK_POWER_FORCE || d->now_ns>=p->busy_deadline) power_busy(d);
        else p->next_try=d->now_ns+DESK_POWER_RETRY_NS;
        return;
    }
    char text[300];
    int action=p->action;
    desk_power_cancel(d);
    if (error==ENOSYS) snprintf(text,sizeof(text),"%s",action==1 ?   /* fx-area-shell: no internal call numbers in the text */
                               _("CiukiOS cannot restart this computer by itself.\nTurn the computer off with its power button once\nthe disk is idle, then turn it on again.") :
                               _("CiukiOS cannot turn off this computer by itself.\nTurn the computer off with its power button once\nthe disk is idle."));
    /* fx-gap61 DOS-9: CiukiDOS mode staging names its own causes (it is
     * neither a restart nor a shut down that failed). */
    else if (action==DESK_ACTION_DOSMODE) {
        if (error==ENOSPC) snprintf(text,sizeof(text),"%s",_("There is not enough free space on drive C: to take your CiukiDOS drive into CiukiDOS mode.\nFree some space and try again."));
        else if (error==EXDEV) snprintf(text,sizeof(text),"%s",_("This program is on a removable disk, which CiukiDOS mode cannot use.\nCopy it to drive C: in a DOS window first."));
        else if (error==EFBIG) snprintf(text,sizeof(text),"%s",_("Drive C: is too fragmented to take your CiukiDOS drive into CiukiDOS mode.\nRun Disk Defragmenter and try again."));
        else snprintf(text,sizeof(text),_("CiukiDOS mode could not be prepared (error %d): %s."),error,ciuki_strerror(error));
    }
    else {
        snprintf(text,sizeof(text),action==1 ? _("Restart failed (error %d): %s.") : _("Shut down failed (error %d): %s."),error,ciuki_strerror(error));
        /* fx-testerlogs: a failed restart or shut down offers Collect logs for CiukiOS. */
        desk_shell_notice_dialog(d,_("Shut Down CiukiOS"),text,DU_DLG_ICON_ERROR,DESK_DIALOG_SHUTDOWN_FAILED,0,0,NULL);
        return;
    }
    desk_shell_message(d,_("Shut Down CiukiOS"),text,1);
}

/* ---- G3 end of session ------------------------------------------------
 * Windows 9x model (MS-end; docs/design/desktop-shell.md "End of session"):
 * every program is asked in turn, topmost window first; the Win32 programs
 * are asked by the w32srv broker as one turn at the position of their
 * topmost window. A program that shows its own prompt (ASKING) is waited for
 * without a deadline while it answers PINGs. Only after every program
 * agreed does desk_power_begin run (END_SESSION, then the fx-5 sequence). */
int desk_session_busy(const struct desktop *d)
{ return d->power.state || d->session.state; }
static int session_slot(const struct desktop *d, uint32_t id)
{
    if (!id) return -1;
    for (int i=0; i<DESK_CLIENTS; i++)
        if (d->clients[i].window && !d->clients[i].internal && d->clients[i].window_id==id && d->clients[i].channel>=0) return i;
    return -1;
}
static struct desk_session_part *session_current(struct desktop *d)
{
    struct desk_session *s=&d->session;
    return s->state==DESK_SESSION_QUERY && s->at<s->count ? &s->parts[s->at] : NULL;
}
static void session_send_end(struct desktop *d, int i, int ending)
{
    struct ciuki_message m;
    desk_message(&m,DESK_END_SESSION,16); desk_put32(m.data+4,d->clients[i].session_serial);
    desk_put32(m.data+8,(uint32_t)ending); desk_put32(m.data+12,d->session.flags);
    desk_queue(d,i,&m);
}
static void session_close_dialog(struct desktop *d)
{ if (d->end_task.kind && d->end_task.session) desk_end_task_choice(d,-1); }
static int session_w32(struct desktop *d, unsigned action, uint32_t flags, struct desk_w32_status *st)
{
    struct desk_w32_status ignored;
    if (!d->w32_session) return -ENODEV;
    return d->w32_session(d,action,flags,st ? st : &ignored);
}
/* Any veto, No or Cancel: the queried programs that agreed get
 * END_SESSION(0) (WM_ENDSESSION FALSE) and every program keeps running. */
void desk_session_cancel(struct desktop *d)
{
    struct desk_session *s=&d->session;
    if (s->state!=DESK_SESSION_QUERY || s->w32_commit_pending) return;
    for (unsigned k=0; k<s->count; k++) {
        struct desk_session_part *p=&s->parts[k];
        if (p->kind==DESK_PART_WIN32) {
            /* BEGIN may already be queued while this participant is still
             * WAITING. Cancel must follow it and invalidate its late reply. */
            (void)session_w32(d,DESK_W32_SESSION_CANCEL,0,NULL);
            continue;
        }
        int i=session_slot(d,p->window_id);
        if (i>=0 && d->clients[i].session_aware && p->answered && p->state!=DESK_PART_WAITING) session_send_end(d,i,0);
    }
    session_close_dialog(d);
    fprintf(stderr,"[desktop] end-session cancelled action=%d at=%u of=%u\n",s->action,s->at,s->count);
    if (s->action==DESK_ACTION_DOSMODE && d->dosmode.state==DESK_DOSMODE_PENDING) d->dosmode.state=DESK_DOSMODE_IDLE;   /* fx-dosmode: a veto keeps the desktop */
    uint32_t serial=s->serial;
    memset(s,0,sizeof(*s));
    s->serial=serial; /* a late answer to a cancelled query cannot agree to the next session */
    for (int i=0; i<DESK_CLIENTS; i++) d->clients[i].session_end=0;
    desk_cursor_update(d);
}
static void session_finish(struct desktop *d)
{
    struct desk_session *s=&d->session;
    session_close_dialog(d);   /* no participant is left for a dialog (review 4, finding 2) */
    int action=s->action, w32=0;
    for (unsigned k=0; k<s->count; k++) {
        struct desk_session_part *p=&s->parts[k];
        if (p->kind==DESK_PART_WIN32) { w32=p->state==DESK_PART_AGREED && p->answered; continue; }
        int i=session_slot(d,p->window_id);
        if (i>=0 && p->kind==DESK_PART_WINDOW && d->clients[i].session_aware && p->answered) d->clients[i].session_end=1;
    }
    int commit=w32 ? session_w32(d,DESK_W32_SESSION_COMMIT,0,NULL) : 0;
    if (commit==-EAGAIN) { s->w32_commit_pending=1; s->w32_next=d->now_ns+DESK_SESSION_POLL_NS; return; }
    s->w32_commit_pending=0;
    if (w32 && !commit) {
        s->w32_committed=1;   /* review P1-2: the power sequence waits for the deliveries to end */
        for (int i=0; i<DESK_CLIENTS; i++) if (d->clients[i].window && d->clients[i].v3_win32_hwnd) d->clients[i].session_end=2;
    } else if (w32) { s->w32_unknown=1; fprintf(stderr,"[desktop] end-session win32 commit failed: programs not asked to end\n"); }
    fprintf(stderr,"[desktop] end-session agreed action=%d programs=%u win32=%s\n",action,s->count,
            s->w32_committed ? "committed" : s->w32_unknown ? "unknown" : "none");
    s->state=DESK_SESSION_IDLE; s->at=s->count=0; /* serial and flags remain for END_SESSION */
    desk_power_begin(d,action);
    for (int i=0; i<DESK_CLIENTS; i++) d->clients[i].session_end=0;
}
static void session_step(struct desktop *d);
static int session_w32_prompt(const struct desktop *d);
static void session_agree(struct desktop *d, struct desk_session_part *p, int state)
{
    p->state=state;
    if (d->end_task.kind && d->end_task.session) session_close_dialog(d);
    d->session.at++;
    session_step(d);
}
/* fx-endsession round 2: End Task is chosen without the dialog, and a
 * program still holding its query at WaitToKillAppTimeout is ended, prompt
 * or not, in an unattended session (nobody is there) and when the user set
 * AutoEndTasks = 1 (HKCU\Control Panel\Desktop; Microsoft KB Q123058: "Any
 * non-zero value causes End Task to automatically be selected; the dialog
 * box is not displayed"; Windows 2000 Registry Reference, WaitToKillAppTimeout:
 * "If the value of AutoEndTasks is 1, the system ends the process
 * automatically"). The DOS warning ("Windows cannot shut down this program
 * automatically") is not the End Task dialog: with a user at the machine it
 * waits for the answer whatever AutoEndTasks says (dos: the part in turn
 * may be showing it). */
static int session_automatic(const struct desktop *d, int dos)
{
    if (d->session.unattended) return 1;
    if (!desk_auto_end(d)) return 0;
    return !(dos && d->end_task.kind==DESK_HANG_DOS && d->end_task.session);
}
/* The program in turn is hung: unresponsive (no PONG for 5 s) since at
 * least the HungAppTimeout (desk_hung_ns) after its query; a Win32 USER
 * thread that has not even fetched its WM_QUERYENDSESSION is hung too. */
static int session_hung(struct desktop *d, struct desk_session_part *p, const char **name, uint32_t *pid, uint32_t *target)
{
    struct desk_session *s=&d->session;
    if (p->kind==DESK_PART_WINDOW) {
        int i=session_slot(d,p->window_id);
        if (i<0) return 0;
        /* fx-endsession: nobody answers a program's question in an
         * unattended session; it is bounded like every other program
         * (WaitToKillAppTimeout), the DOS warning included. */
        int late=session_automatic(d,1) && (p->state==DESK_PART_QUERIED || p->state==DESK_PART_ASKING) && d->now_ns>=p->sent_ns+desk_wait_to_kill_ns(d);
        if (!late && (!d->clients[i].unresponsive || d->now_ns<p->sent_ns+desk_hung_ns(d))) return 0;
        *name=d->clients[i].title; *pid=d->clients[i].pid; *target=d->clients[i].window_id; return 1;
    }
    if (p->kind!=DESK_PART_WIN32 || !s->w32_pid || d->now_ns<s->w32_since+desk_hung_ns(d)) return 0;
    if (s->w32_pid==s->w32_killed_pid && d->now_ns<s->w32_killed_ns+DESK_KILL_WAIT_NS) return 0;   /* End Task done: its exit is awaited */
    int hung=!s->w32_delivered, shown=-1, prompt=0;
    for (int i=0; i<DESK_CLIENTS; i++) if (d->clients[i].window && d->clients[i].pid==s->w32_pid && d->clients[i].version==DESK_V3_VERSION) {
        const struct desk_client *c=&d->clients[i];
        if (shown<0 || c->v3_win32_hwnd==s->w32_hwnd) shown=i;
        if (c->unresponsive) hung=1;
        /* Review 2, finding 7: a prompt is a visible modal dialog (user32
         * marks DialogBox/MessageBox DESK_V3_MODAL) owned by a window of the
         * same process and opened after the query was fetched. */
        if ((int32_t)(c->window_id-s->w32_mark)>0 && (c->v3_style&DESK_V3_MODAL) && !c->minimized && c->owner_id)
            for (int k=0; k<DESK_CLIENTS; k++) if (d->clients[k].window && d->clients[k].window_id==c->owner_id && d->clients[k].pid==s->w32_pid) prompt=1;
    }
    /* Review P2-7: a handler that fetched its WM_QUERYENDSESSION and pumps
     * messages (PONGs) without showing a prompt holds the session at most
     * WaitToKillAppTimeout; then the user decides (End Task / Cancel). A
     * prompt opened after the query is waited for without a deadline. */
    if (!hung && s->w32_delivered && (!prompt || session_automatic(d,0)) && d->now_ns>=s->w32_since+desk_wait_to_kill_ns(d)) hung=1;
    /* T23 c42f556e: a process with no window on the desktop (its connection
     * ended, as the first Quake III installer's did, or it only ever had
     * hidden windows elsewhere) cannot be showing a prompt and cannot be
     * pinged: once it has held its WM_QUERYENDSESSION for the
     * HungAppTimeout it is not responding. Windows 98 shows the dialog for
     * such hidden windows too. */
    if (shown<0) hung=1;
    if (!hung) return 0;
    *name=shown>=0 ? d->clients[shown].title : _("Windows program"); *pid=s->w32_pid; *target=0; return 1;
}
/* Review P1-3: a broker error (stalled w32srv, an ExitWindowsEx restart
 * that owns it) is not an agreement. It is retried for
 * DESK_SESSION_BROKER_NS; past that the Win32 programs are unknown: never
 * committed, their windows get the ordinary close and only the user's Force
 * ends them (power_busy names the state). Returns 1 when the retry window
 * is over. */
static int session_broker_failed(struct desktop *d, struct desk_session *s, const char *call, int r)
{
    if (!s->w32_error_since) {
        s->w32_error_since=d->now_ns;
        fprintf(stderr,"[desktop] end-session win32 broker %s failed result=%d: retrying for %u ms\n",call,r,(unsigned)(DESK_SESSION_BROKER_NS/1000000ull));
    }
    if (d->now_ns<s->w32_error_since+DESK_SESSION_BROKER_NS) { s->w32_next=d->now_ns+DESK_SESSION_POLL_NS; return 0; }
    fprintf(stderr,"[desktop] end-session win32 broker unavailable result=%d: programs not asked\n",r);
    s->w32_unknown=1; s->w32_error_since=0; s->w32_pid=0;
    return 1;
}
static void session_step(struct desktop *d)
{
    struct desk_session *s=&d->session;
    while (s->state==DESK_SESSION_QUERY && s->at<s->count) {
        struct desk_session_part *p=&s->parts[s->at];
        if (p->state==DESK_PART_AGREED || p->state==DESK_PART_GONE) { s->at++; continue; }
        if (p->kind==DESK_PART_LEGACY) { p->state=DESK_PART_AGREED; s->at++; continue; }
        if (p->kind==DESK_PART_WINDOW) {
            int i=session_slot(d,p->window_id);
            if (i<0) { p->state=DESK_PART_GONE; s->at++; continue; }  /* closed or exited: nothing to lose */
            struct desk_client *c=&d->clients[i];
            if (!c->session_aware) { p->state=DESK_PART_AGREED; s->at++; continue; } /* DefWindowProc: TRUE */
            if (p->state==DESK_PART_WAITING) {
                struct ciuki_message m;
                if (!++s->serial) ++s->serial;
                p->serial=s->serial; p->sent_ns=d->now_ns; p->state=DESK_PART_QUERIED; p->ping=0;
                c->session_serial=p->serial;
                desk_message(&m,DESK_QUERY_END_SESSION,12); desk_put32(m.data+4,p->serial); desk_put32(m.data+8,s->flags);
                desk_queue(d,i,&m);
                if (!c->ping_pending && c->tx_count<DESK_TX_MAX) {
                    desk_message(&m,DESK_PING,8); desk_put32(m.data+4,++c->serial);
                    desk_queue(d,i,&m); c->ping_pending=1; c->ping_queued=1; c->ping_sent_ns=d->now_ns; p->ping=c->serial;
                }
                if (d->focus!=i && !c->minimized) desk_focus(d,i);   /* its prompt comes to the front */
                return;
            }
            return; /* QUERIED or ASKING: wait for its answer */
        }
        /* DESK_PART_WIN32 */
        struct desk_w32_status st={0};
        if (d->now_ns<s->w32_next) return;
        if (p->state==DESK_PART_WAITING) {
            /* fx-dosmode: Windows 98 restarted for MS-DOS mode (lParam 0, EWX_REBOOT). */
            uint32_t ewx=s->action==1 || s->action==DESK_ACTION_DOSMODE ? DESK_EWX_REBOOT : s->action==2 ? DESK_EWX_SHUTDOWN|DESK_EWX_POWEROFF : DESK_EWX_LOGOFF;
            int r=session_w32(d,DESK_W32_SESSION_BEGIN,ewx|DESK_W32_SESSION_HOLD,&st);
            if (r==-EAGAIN) { s->w32_next=d->now_ns+DESK_SESSION_POLL_NS; return; }
            if (r==-ENODEV) { p->state=DESK_PART_AGREED; s->at++; continue; }   /* no Win32 subsystem on this desktop */
            if (r) {
                if (!session_broker_failed(d,s,"begin",r)) return;
                session_close_dialog(d);   /* review 4, finding 2: the participant leaves, its dialog with it */
                p->state=DESK_PART_AGREED; p->answered=0; s->at++; continue;
            }
            s->w32_error_since=0;
            p->state=DESK_PART_QUERIED; p->answered=1; p->sent_ns=d->now_ns; s->w32_next=0; s->w32_pid=0;
            s->w32_poll_mark=d->next_window_id;   /* windows open before the session are not prompts */
        }
        s->w32_next=d->now_ns+DESK_SESSION_POLL_NS;
        /* The prompt watermark is the previous poll's: a prompt opened between
         * two polls (20 ms) by the handler that just fetched its query counts. */
        uint32_t before=s->w32_poll_mark; s->w32_poll_mark=d->next_window_id;
        int r=session_w32(d,DESK_W32_SESSION_STATUS,0,&st);
        if (r==-EAGAIN) { s->w32_next=d->now_ns+DESK_SESSION_POLL_NS; return; }
        if (r) {
            if (!session_broker_failed(d,s,"status",r)) return;
            (void)session_w32(d,DESK_W32_SESSION_CANCEL,0,NULL);   /* best effort: a late broker frees its queried windows */
            session_close_dialog(d);
            p->state=DESK_PART_AGREED; p->answered=0; s->at++; continue;
        }
        s->w32_error_since=0;
        if (st.state==DESK_W32_VETOED || st.state==DESK_W32_REFUSING) {
            /* fx-endsession: a window answered FALSE to WM_QUERYENDSESSION
             * ("If any application returns zero, the session is not ended",
             * Microsoft). The record names it and what the desktop last saw
             * of the turn, so a refusal is never read as a lost message:
             * `delivered` of the turn record is only the first poll's view. */
            const char *name=NULL;
            for (int pass=0; pass<2 && !name; pass++)
                for (int i=0; i<DESK_CLIENTS && !name; i++)
                    if (d->clients[i].window && st.pid && d->clients[i].pid==st.pid && d->clients[i].version==DESK_V3_VERSION &&
                        d->clients[i].title[0] && (pass || d->clients[i].v3_win32_hwnd==st.hwnd)) name=d->clients[i].title;
            fprintf(stderr,"[desktop] end-session win32 refused pid=%u hwnd=%08x turn_pid=%u turn_hwnd=%08x fetched=%u after_ms=%u\n",
                    st.pid,st.hwnd,s->w32_pid,s->w32_hwnd,(unsigned)s->w32_delivered,(unsigned)((d->now_ns-p->sent_ns)/1000000ull));
            /* fx-sessionend: a veto behind the program's own prompt was the user's answer; a silent one is named. */
            if (desk_sescreen_vetoed && !session_w32_prompt(d)) desk_sescreen_vetoed(d,name);
            desk_session_cancel(d); return;
        }
        if (st.state==DESK_W32_HELD || st.state==DESK_W32_ENDED) { session_agree(d,p,DESK_PART_AGREED); return; }
        if (st.pid && st.pid==s->w32_killed_pid && d->now_ns>=s->w32_killed_ns+DESK_KILL_WAIT_NS) {
            /* Review 2, finding 1: a process End Task killed that the broker
             * still reports (a thread in a kernel wait keeps it and its
             * connection alive) is not waited for any more: the Win32 part is
             * unknown, the power sequence follows and Force becomes available. */
            fprintf(stderr,"[desktop] end-session win32 pid=%u survived End Task for %u ms: programs not asked\n",st.pid,(unsigned)(DESK_KILL_WAIT_NS/1000000ull));
            (void)session_w32(d,DESK_W32_SESSION_CANCEL,0,NULL);
            session_close_dialog(d);
            s->w32_unknown=1; s->w32_pid=0;
            p->state=DESK_PART_AGREED; p->answered=0; s->at++; continue;
        }
        const uint32_t fetched=st.delivered&DESK_W32_FETCHED, unreachable=!fetched && (st.delivered&DESK_W32_UNREACHABLE);
        if (st.pid!=s->w32_pid || st.hwnd!=s->w32_hwnd) {
            /* T23 c42f556e: the next log names the window the session waits on. */
            if (st.pid) fprintf(stderr,"[desktop] end-session win32 turn pid=%u hwnd=%08x delivered=%u\n",st.pid,st.hwnd,(unsigned)fetched);
            if (s->escalated) { s->escalated=0; session_close_dialog(d); }   /* the escalated window's turn is over */
            s->w32_pid=st.pid; s->w32_hwnd=st.hwnd; s->w32_since=d->now_ns; s->w32_mark=before;
            s->w32_delivered=0; s->w32_unreachable=0;
        }
        if (fetched && !s->w32_delivered) {   /* fetched: its handler runs now */
            /* fx-endsession: the turn record above is the first poll's view;
             * this one says the message did reach the window's thread. */
            if (st.pid) fprintf(stderr,"[desktop] end-session win32 fetched pid=%u hwnd=%08x after_ms=%u\n",st.pid,st.hwnd,(unsigned)((d->now_ns-s->w32_since)/1000000ull));
            s->w32_since=d->now_ns; s->w32_mark=before;
        }
        if (unreachable && !s->w32_unreachable && st.pid)
            fprintf(stderr,"[desktop] end-session win32 unreachable pid=%u hwnd=%08x: not responding after %u ms\n",st.pid,st.hwnd,(unsigned)(desk_hung_ns(d)/1000000ull));
        s->w32_unreachable=unreachable;
        s->w32_delivered=fetched;
        return;
    }
    if (s->state==DESK_SESSION_QUERY && s->at>=s->count) session_finish(d);
}
/* A Win32 participant's own prompt: a visible modal dialog (DialogBox or
 * MessageBox, DESK_V3_MODAL) owned by a window of the process in turn and
 * opened after its query was fetched (review 2, finding 7). */
static int session_w32_prompt(const struct desktop *d)
{
    const struct desk_session *s=&d->session;
    if (!s->w32_pid) return 0;
    for (int i=0; i<DESK_CLIENTS; i++) if (d->clients[i].window && d->clients[i].pid==s->w32_pid && d->clients[i].version==DESK_V3_VERSION) {
        const struct desk_client *c=&d->clients[i];
        if ((int32_t)(c->window_id-s->w32_mark)>0 && (c->v3_style&DESK_V3_MODAL) && !c->minimized && c->owner_id)
            for (int k=0; k<DESK_CLIENTS; k++) if (d->clients[k].window && d->clients[k].window_id==c->owner_id && d->clients[k].pid==s->w32_pid) return 1;
    }
    return 0;
}
int desk_session_progress(struct desktop *d, unsigned *at, unsigned *count, const char **name, int *prompt)
{
    const struct desk_session *s=&d->session;
    *at=s->at; *count=s->count; *name=NULL; *prompt=0;
    if (s->state!=DESK_SESSION_QUERY) return 0;
    if (s->at>=s->count) return 1;
    const struct desk_session_part *p=&s->parts[s->at];
    if (p->kind==DESK_PART_WINDOW) {
        int i=session_slot(d,p->window_id);
        if (i>=0) *name=d->clients[i].title;
        /* DOS_ACTIVE also answers ASKING; its question is the card's own. */
        *prompt=p->state==DESK_PART_ASKING && !(d->end_task.kind && d->end_task.session);
    } else if (p->kind==DESK_PART_WIN32) {
        for (int i=0; i<DESK_CLIENTS && s->w32_pid && !*name; i++)
            if (d->clients[i].window && d->clients[i].pid==s->w32_pid && d->clients[i].version==DESK_V3_VERSION && d->clients[i].title[0])
                *name=d->clients[i].title;
        *prompt=!(d->end_task.kind && d->end_task.session) && session_w32_prompt(d);
    }
    return 1;
}
void desk_session_begin(struct desktop *d, int action)
{
    if (!d->shell || d->sh.gate || desk_session_busy(d) || action<1 || action>DESK_ACTION_DOSMODE) return;
    /* fx-dosmode: only through desk_dosmode_request (policy, warning). */
    if (action==DESK_ACTION_DOSMODE && d->dosmode.state!=DESK_DOSMODE_PENDING) return;
    struct desk_session *s=&d->session;
    uint32_t serial=s->serial;
    memset(s,0,sizeof(*s));
    s->serial=serial; s->action=action; s->flags=action==3 ? DESK_ENDSESSION_LOGOFF : 0;
    if (d->end_task.kind) desk_end_task_choice(d,-1);
    desk_menu_close(d);
    /* Topmost first (desk_client.order is the stacking order). */
    int order[DESK_CLIENTS]; unsigned n=0;
    for (int i=0; i<DESK_CLIENTS; i++) {
        const struct desk_client *c=&d->clients[i];
        if (!c->window || c->internal || c->channel<0) continue;
        unsigned at=n++;
        while (at && d->clients[order[at-1]].order<c->order) { order[at]=order[at-1]; at--; }
        order[at]=i;
    }
    int w32=0;
    for (unsigned k=0; k<n; k++) {
        const struct desk_client *c=&d->clients[order[k]];
        struct desk_session_part *p=&s->parts[s->count];
        if (c->version==DESK_V3_VERSION) {
            /* Win32 windows: one broker turn; another v3 program (NetSurf)
             * has no query handler and agrees, as DefWindowProc does. */
            if (c->v3_win32_hwnd) {
                if (w32) continue;
                w32=1; p->kind=DESK_PART_WIN32;
            } else {
                p->kind=DESK_PART_WINDOW; p->window_id=c->window_id; p->pid=c->pid;
            }
        } else {
            p->kind=c->version==DESK_VERSION ? DESK_PART_LEGACY : DESK_PART_WINDOW;
            p->window_id=c->window_id; p->pid=c->pid;
        }
        s->count++;
    }
    /* Win32 programs with hidden windows only are asked last. */
    if (!w32 && d->w32_session) s->parts[s->count++].kind=DESK_PART_WIN32;
    s->state=DESK_SESSION_QUERY;
    fprintf(stderr,"[desktop] end-session begin action=%d programs=%u\n",action,s->count);
    session_step(d);
}
/* ---- DOS-9: Restart in CiukiDOS mode / per-program physical DOS ----
 * G3 provides the normal warning/veto/closing policy. The native power
 * adapter stages the selected PIF's files and one-shot before the existing
 * orderly reboot, including LOGON's session collection when applicable. */
int desk_dosmode_available(const struct desktop *d)
{
    if (!d->shell || d->dosmode_restricted) return 0;
    for (unsigned k=0; k<d->program_count; k++) if (!strcmp(d->programs[k].name,"dosbox")) return 1;
    return 0;
}
int desk_dosmode_request(struct desktop *d,const char *command,int warn)
{ return desk_dosmode_request_profile(d,command,warn,NULL); }
int desk_dosmode_request_profile(struct desktop *d, const char *command, int warn,const char *key)
{ return desk_dosmode_request_startup(d,command,warn,key,NULL); }
int desk_dosmode_request_startup(struct desktop *d, const char *command, int warn,const char *key,const char *directory)
{ return desk_dosmode_request_guest(d,command,warn,key,directory,0); }
int desk_dosmode_request_guest(struct desktop *d, const char *command, int warn,const char *key,const char *directory,int guest)
{
    struct desk_dosmode *m=&d->dosmode;
    if (!d->shell || d->sh.gate) return -EPERM;
    if (d->dosmode_restricted) {
        /* Windows 98 System Policy "Disable single-mode MS-DOS applications"
         * (Resource Kit table 8.8); the text Windows shows for a restriction. */
        desk_shell_message(d,_("Restrictions"),_("This operation has been canceled due to restrictions in effect on this computer. "
                           "Please contact your system administrator."),1);
        fprintf(stderr,"[desktop] ms-dos mode refused: restricted account\n");
        return -EACCES;
    }
    if (!desk_dosmode_available(d)) return -ENOENT;
    if (m->state || desk_session_busy(d) || d->sh.want_power) return -EBUSY;
    if (!command) command="";
    size_t n=strlen(command);
    char lines[DOSBOX_LINES_MAX][DOSBOX_COMMAND_MAX+4];
    if (n>=sizeof(m->command) || (n && dosbox_command_lines(command,lines)<0)) return -EINVAL;
    if(key && strlen(key)>96)return -EINVAL;
    if(directory && *directory && (!n || !dosbox_real_directory_valid(directory)))return -EINVAL;
    snprintf(m->profile_key,sizeof(m->profile_key),"%s",key ? key : "");
    snprintf(m->directory,sizeof(m->directory),"%s",directory ? directory : "");
    memcpy(m->command,command,n+1);
    m->guest=n && guest;
    m->client=m->failed=m->prepared=0; m->pid=0;
    if (warn) {
        /* "Warn before entering MS-DOS mode" (Windows 95/98 text in substance). */
        m->state=DESK_DOSMODE_CONFIRM;
        desk_shell_confirm(d,_("CiukiDOS Mode"),_("This program is set to run in CiukiDOS mode and cannot run while other programs are running. "
                         "All other programs will close if you choose to continue.\n\nDo you want to continue?"),DU_DLG_ICON_WARNING,SH_CONFIRM_DOSMODE);
        if (m->state==DESK_DOSMODE_CONFIRM && d->sh.confirm!=SH_CONFIRM_DOSMODE) m->state=DESK_DOSMODE_IDLE;   /* no dialog: nothing starts */
        return m->state ? 0 : -ENOMEM;
    }
    m->state=DESK_DOSMODE_PENDING; d->sh.want_power=DESK_ACTION_DOSMODE;   /* settings saved, then G3 */
    return 0;
}
void desk_dosmode_confirm(struct desktop *d, int yes)
{
    struct desk_dosmode *m=&d->dosmode;
    if (m->state!=DESK_DOSMODE_CONFIRM) return;
    fprintf(stderr,"[desktop] ms-dos mode warning answer=%s\n",yes ? "yes" : "no");
    if (!yes || desk_session_busy(d) || d->sh.want_power) { m->state=DESK_DOSMODE_IDLE; return; }
    m->state=DESK_DOSMODE_PENDING; d->sh.want_power=DESK_ACTION_DOSMODE;
}
void desk_dosmode_tick(struct desktop *d)
{
    struct desk_dosmode *m=&d->dosmode;
    if (m->state==DESK_DOSMODE_CONFIRM && d->sh.confirm!=SH_CONFIRM_DOSMODE) m->state=DESK_DOSMODE_IDLE;   /* the question was replaced */
    else if (m->state==DESK_DOSMODE_PENDING && !d->session.state && !d->power.state && d->sh.want_power!=DESK_ACTION_DOSMODE)
        m->state=DESK_DOSMODE_IDLE;   /* G3 never began (busy, gate): nothing starts */

}
void desk_session_tick(struct desktop *d)
{
    struct desk_session_part *p=session_current(d);
    if (!p) { if (d->session.state) session_step(d); return; }
    if (p->kind==DESK_PART_WINDOW && session_slot(d,p->window_id)<0) { session_agree(d,p,DESK_PART_GONE); return; }
    if (p->kind==DESK_PART_WIN32) {
        session_step(d);
        if (!(p=session_current(d)) || p->kind!=DESK_PART_WIN32) return;
    }
    const char *name=NULL; uint32_t pid=0,target=0;
    int hung=session_hung(d,p,&name,&pid,&target);
    if (d->end_task.kind && d->end_task.session) {
        /* It answers again: the automatic dialog closes; one the user asked
         * for (escalation) stays until answered (review 3, finding 6). */
        if (d->end_task.kind==DESK_HANG_NOT_RESPONDING && !hung && !d->session.escalated) session_close_dialog(d);
        /* fx-endsession: nobody answers a question in an unattended session
         * (the DOS warning's Yes, End Task). */
        else if (hung && d->session.unattended) {
            fprintf(stderr,"[desktop] end-session unattended: pid=%u answered for the user kind=%s\n",d->end_task.pid,d->end_task.kind==DESK_HANG_DOS ? "dos" : "not-responding");
            desk_end_task_choice(d,1);
        }
        /* fx-endsession round 2: AutoEndTasks = 1 read while the dialog was
         * already open (a session a program began before the values came):
         * End Task is selected for the user. Never the DOS warning, never a
         * dialog the user asked for. */
        else if (hung && desk_auto_end(d) && d->end_task.kind==DESK_HANG_NOT_RESPONDING && !d->session.escalated) {
            fprintf(stderr,"[desktop] end-session AutoEndTasks: pid=%u not responding, End Task selected\n",d->end_task.pid);
            desk_end_task_choice(d,1);
        }
        return;
    }
    if (hung && session_automatic(d,0)) {
        /* "Forces hung applications to close and does not display the dialog
         * box" (Microsoft, ExitWindowsEx EWX_FORCEIFHUNG; AutoEndTasks = 1):
         * no dialog, so none can fail to open and cancel the session. */
        fprintf(stderr,"[desktop] end-session %s: pid=%u not responding, ended\n",d->session.unattended ? "unattended" : "AutoEndTasks",pid);
        if (d->end_task.kind) desk_end_task_choice(d,-1);   /* a dialog of a single window's close: the session's decision replaces it */
        d->end_task=(struct desk_end_task){.kind=DESK_HANG_NOT_RESPONDING,.session=1,.pid=pid,.target=target,.window=-1};
        snprintf(d->end_task.name,sizeof(d->end_task.name),"%s",name && name[0] ? name : _("Program"));
        desk_end_task_choice(d,1);
        return;
    }
    if (hung) desk_end_task_open(d,DESK_HANG_NOT_RESPONDING,1,pid,target,name);
    /* G11: a battery alarm with "Force standby or shutdown even if a program
     * stops responding" ends it, as End Task would. */
    if (hung && d->session.force && d->end_task.kind==DESK_HANG_NOT_RESPONDING && d->end_task.session) desk_end_task_choice(d,1);
}
/* Next instant the session or a window close needs a turn (0: none). */
uint64_t desk_session_deadline(const struct desktop *d)
{
    uint64_t next=0;
    const struct desk_session *s=&d->session;
    if (s->state==DESK_SESSION_QUERY && s->at>=s->count && s->w32_next) next=s->w32_next;
    if (s->state==DESK_SESSION_QUERY && s->at<s->count) {
        const struct desk_session_part *p=&s->parts[s->at];
        if (p->kind==DESK_PART_WIN32) next=s->w32_next ? s->w32_next : d->now_ns;
        else if (p->kind==DESK_PART_WINDOW && p->state==DESK_PART_QUERIED) next=p->sent_ns+desk_hung_ns(d);
    }
    if (!s->state && !d->end_task.kind && !d->power.state) for (int i=0; i<DESK_CLIENTS; i++) {
        const struct desk_client *c=&d->clients[i];
        if (c->window && c->closing && c->close_sent_ns && c->unresponsive && c->version!=DESK_VERSION &&
            close_prompt_foreground(d,c)) {
            uint64_t t=c->close_sent_ns+desk_hung_ns(d);
            if (t<c->hang_retry_ns) t=c->hang_retry_ns;
            if (!next || t<next) next=t;
        }
        if (c->window && !c->internal && c->end_task_ns && (!next || c->end_task_ns<next)) next=c->end_task_ns;
    }
    if (d->owner_check_ns && (!next || d->owner_check_ns<next)) next=d->owner_check_ns;   /* fx-endtask */
    return next;
}
static void session_answer(struct desktop *d, int i, uint32_t serial, uint32_t answer)
{
    struct desk_session_part *p=session_current(d);
    struct desk_client *c=&d->clients[i];
    if (!p || p->kind!=DESK_PART_WINDOW || p->window_id!=c->window_id || p->serial!=serial ||
        (p->state!=DESK_PART_QUERIED && p->state!=DESK_PART_ASKING)) return;
    switch (answer) {
    case DESK_SESSION_VETO:
        fprintf(stderr,"[desktop] end-session veto pid=%u\n",c->pid);
        if (desk_sescreen_vetoed && p->state!=DESK_PART_ASKING) desk_sescreen_vetoed(d,c->title);   /* fx-sessionend: a silent veto is named */
        p->answered=0; desk_session_cancel(d); return;
    case DESK_SESSION_AGREE: p->answered=1; session_agree(d,p,DESK_PART_AGREED); return;
    case DESK_SESSION_ASKING: p->answered=1; p->state=DESK_PART_ASKING; return;
    case DESK_SESSION_DOS_ACTIVE:
        p->answered=1; p->state=DESK_PART_ASKING;
        desk_end_task_open(d,DESK_HANG_DOS,1,c->pid,c->window_id,c->title);
        return;
    default: return;
    }
}
/* A registered window that answers a PING sent after its query without
 * answering the query agrees (DefWindowProc returns TRUE). */
static void session_pong(struct desktop *d, int i, uint32_t serial)
{
    struct desk_session_part *p=session_current(d);
    if (!p || p->kind!=DESK_PART_WINDOW || p->state!=DESK_PART_QUERIED || !p->ping ||
        d->clients[i].window_id!=p->window_id || (int32_t)(serial-p->ping)<0) return;
    p->answered=1; session_agree(d,p,DESK_PART_AGREED);
}
static void session_ping_sent(struct desktop *d, int i)
{
    struct desk_session_part *p=session_current(d);
    if (p && p->kind==DESK_PART_WINDOW && p->state==DESK_PART_QUERIED && !p->ping && d->clients[i].window_id==p->window_id)
        p->ping=d->clients[i].serial;
}
void desk_end_task_open(struct desktop *d, int kind, int session, uint32_t pid, uint32_t target, const char *name)
{
    if (kind!=DESK_HANG_NOT_RESPONDING && kind!=DESK_HANG_DOS) return;
    /* fx-endtask: a program's own dialog never opens for a process whose
     * windows are gone (its exit was reported, or it is ending): the DOS
     * warning needs its window, "not responding" a visible window. */
    if (!session && (kind==DESK_HANG_DOS ? !target || window_slot(d,target)<0 : !desk_pid_visible_window(d,pid))) {
        fprintf(stderr,"[desktop] end task dialog skipped kind=%s pid=%u reason=no-window\n",kind==DESK_HANG_DOS ? "dos" : "not-responding",pid);
        return;
    }
    if (d->end_task.kind) {
        if (!session || d->end_task.session) return;   /* one at a time; the session's takes over */
        desk_end_task_choice(d,-1);
    }
    d->end_task=(struct desk_end_task){.kind=kind,.session=session,.pid=pid,.target=target,.window=-1};
    snprintf(d->end_task.name,sizeof(d->end_task.name),"%s",name && name[0] ? name : _("Program"));
    if (session && sescreen(d)) {   /* fx-sessionend: the question is on the session-end card */
        desk_sound(d,du_message_sound(DU_DLG_ICON_WARNING));
        fprintf(stderr,"[desktop] end task dialog kind=%s pid=%u session=%d\n",kind==DESK_HANG_DOS ? "dos" : "not-responding",pid,session);
        return;
    }
    int w=desk_internal_open(d,DESK_INTERNAL_END_TASK);
    if (w<0) {
        fprintf(stderr,"[desktop] end task dialog unavailable pid=%u session=%d\n",pid,session);
        memset(&d->end_task,0,sizeof(d->end_task)); d->end_task.window=-1;
        if (session) desk_session_cancel(d);   /* no way to ask the user: keep everything running */
        return;
    }
    d->end_task.window=w;
    snprintf(d->clients[w].title,sizeof(d->clients[w].title),"%s",d->end_task.name);
    desk_caption_damage(d,w);
    fprintf(stderr,"[desktop] end task dialog kind=%s pid=%u session=%d\n",kind==DESK_HANG_DOS ? "dos" : "not-responding",pid,session);
}
/* fx-t23logs: End Task did not end PID after all (a stale session dialog, a
 * refused SIGKILL): its windows may be activated again, as after Cancel. */
static void end_task_unmark(struct desktop *d, uint32_t pid)
{
    if (!pid || d->end_task_ending!=pid) return;
    d->end_task_ending=0;
    if (d->focus<0 && !d->menu_open) desk_focus(d,desk_next_window(d,-1,pid,NULL));
}
/* end: 1 End Task (Yes), 0 Cancel (No), -1 dismissed (the program answered,
 * closed or exited, or the session ended). */
void desk_end_task_choice(struct desktop *d, int end)
{
    struct desk_end_task e=d->end_task;
    if (!e.kind) return;
    memset(&d->end_task,0,sizeof(d->end_task)); d->end_task.window=-1;
    if (e.session) d->session.escalated=0;   /* answered or dismissed: the escalation latch ends */
    /* fx-t23logs (trial boot 58): End Task terminates the program, so the
     * dialog's close must not activate it again. Before, dropping the dialog
     * focused the program's window, its full-screen lease was granted again
     * (640x480 mode set, a 1.3 s display call of the desktop) and only then
     * was the process killed; its exit focused its next window and asked a
     * lease once more. The mark lasts until the last window of the process
     * is gone (desk_drop_client); a path that does not end it clears it. */
    int ending=end>0 && e.pid && e.pid!=d->self_pid && d->terminate && !(e.session && e.kind==DESK_HANG_DOS);
    if (ending) d->end_task_ending=e.pid;
    if (e.window>=0 && e.window<DESK_CLIENTS && d->clients[e.window].internal==DESK_INTERNAL_END_TASK) desk_drop_client(d,e.window);
    if (end<0) return;
    struct desk_session_part *p=e.session ? session_current(d) : NULL;
    int stale=0;
    if (e.session && p) {
        /* Review 4, finding 2: the answer applies to the participant the
         * dialog was opened for; a dialog that outlived its participant is
         * only dismissed. */
        int matches=p->kind==DESK_PART_WIN32 ? d->session.w32_pid==e.pid :
                    p->kind==DESK_PART_WINDOW ? e.target && p->window_id==e.target : 0;
        stale=!matches;
        if (stale) fprintf(stderr,"[desktop] end task dialog stale pid=%u target=%u: dismissed\n",e.pid,e.target);
    }
    if (e.session && (!p || stale)) { if (ending) end_task_unmark(d,e.pid); return; }
    if (!end) {
        if (e.session) { desk_session_cancel(d); return; }
        if (e.kind==DESK_HANG_NOT_RESPONDING)
            for (int i=0;i<DESK_CLIENTS;i++) {
                struct desk_client *c=&d->clients[i];
                if (c->window && !c->internal && c->pid==e.pid) {
                    c->hang_retry_ns=d->now_ns+desk_hung_ns(d);
                    if (c->end_task_ns) c->end_task_ns=c->hang_retry_ns;
                }
            }
        if (e.kind==DESK_HANG_DOS)   /* No: the window and its program stay */
            for (int i=0; i<DESK_CLIENTS; i++) if (d->clients[i].window && d->clients[i].pid==e.pid && d->clients[i].closing) {
                d->clients[i].closing=0; d->clients[i].close_sent_ns=0; desk_caption_damage(d,i);
            }
        return;   /* Cancel: the close request stays queued for when the program recovers */
    }
    if (e.session && e.kind==DESK_HANG_DOS) { p->answered=1; session_agree(d,p,DESK_PART_AGREED); return; }
    /* End Task / Yes: terminate the program's process (TerminateProcess). */
    int r=-1, error=EPERM;
    if (e.pid && e.pid!=d->self_pid && d->terminate) { errno=0; r=d->terminate(e.pid,SIGKILL); error=errno; }
    fprintf(stderr,"[desktop] end task pid=%u result=%d\n",e.pid,r ? -(error ? error : EIO) : 0);
    if (!r) desk_sound(d,SOUND_END_TASK);
    else if (ending) end_task_unmark(d,e.pid);   /* not ended: its windows may be activated again */
    if (e.session) {
        if (p->kind==DESK_PART_WINDOW) session_agree(d,p,DESK_PART_GONE);
        else {
            /* The broker skips the ended process's windows; one it still
             * reports DESK_KILL_WAIT_NS later survived SIGKILL (finding 1). */
            d->session.w32_since=d->now_ns;
            d->session.w32_killed_pid=e.pid; d->session.w32_killed_ns=d->now_ns;
        }
    }
}

/* V3 transports retain one anchor slot; child windows share only its fd.
 * All parsing is byte based; channel sender_pid remains the sole PID authority. */
static void v3_reply(struct desktop *d, int peer, const struct desk_packet *p, int error)
{
    /* fx-instmore: zero-token notifications have no waiter. Painting while
     * an installer unpacks must not fill its channel with unread RESULTs. */
    if (!p->request) return;
    struct ciuki_message m;
    desk_v3_message(&m,DESK_V3_RESULT,8,p->request,p->window_id,p->generation);
    desk_put32(m.data+16,p->opcode); desk_put32(m.data+20,(uint32_t)error);
    desk_queue(d,peer,&m);
}
/* fx-aboutui round 4: the hIcon a ShellAbout request carries itself (one 32 x 32 surface; hWnd NULL always, a window's request
 * may too). It is a one-shot icon of this request (about_icon_pending window_id 0). */
static int about_carried_icon(struct desktop *d, const struct ciuki_message *m, const struct ciuki_surface_info *info)
{
    struct about_icon_pending *pending=&d->sh.about_pending;
    if (!m->fd_count) return 0;
    const uint8_t *pixels=d->ops.map(m->fds[0],PROT_READ);
    if (!pixels || pixels==MAP_FAILED) return -ENOMEM;
    for (unsigned y=0;y<32;y++) memcpy(pending->pixels+y*32,pixels+(size_t)y*info->stride,32*4);
    d->ops.unmap((void *)pixels,info->allocation_bytes);
    pending->window_id=0; pending->valid=1;
    return 0;
}
/* fx-aboutui round 4: ShellAbout returns when the About window closes (Windows: a modal dialog). The reply to the request
 * said it was accepted; DESK_V3_ABOUT_CLOSED (the request's token, no window) says it is over. One About window, so one
 * waiter: a second request takes the window over and the first is told at once (its window was replaced). */
void desk_about_closed(struct desktop *d)
{
    unsigned peer=d->sh.about_wait_peer; uint32_t token=d->sh.about_wait_token;
    d->sh.about_wait_peer=0; d->sh.about_wait_token=0;
    if (!peer || peer>DESK_CLIENTS || !token) return;
    const struct desk_client *a=&d->clients[peer-1];
    if (!a->hello || a->version!=DESK_V3_VERSION || a->v3_peer) return;   /* the connection is gone */
    struct ciuki_message m;
    desk_v3_message(&m,DESK_V3_ABOUT_CLOSED,0,token,0,0);
    desk_queue(d,peer-1,&m);
}
void desk_about_wait(struct desktop *d, int peer, uint32_t token)
{
    if (peer<0 || peer>=DESK_CLIENTS || !token) return;
    if (d->sh.about_wait_peer) desk_about_closed(d);
    d->sh.about_wait_peer=(unsigned)peer+1; d->sh.about_wait_token=token;
}
static int v3_find(const struct desktop *d, int peer, unsigned id, unsigned generation)
{
    for (int k=0;k<DESK_CLIENTS;k++) {
        const struct desk_client *c=&d->clients[k];
        if (c->v3_peer==(unsigned)peer+1 && c->window && c->v3_id==id && c->v3_generation==generation) return k;
    }
    return -1;
}
/* The taskbar is a stack member, not an unconditional final overlay. */
static uint64_t stack_order(const struct desktop *d, int i)
{ return i==DESK_CLIENTS ? d->sh.bar_order : d->clients[i].order; }
static int foreground_fullscreen(const struct desktop *d)
{
    int i=d->focus;
    for (int n=0;i>=0 && i<DESK_CLIENTS && n<DESK_CLIENTS;n++) {
        const struct desk_client *c=&d->clients[i];
        if (!desk_scene_visible(d,c)) break;
        if (!c->zoomed && c->frame.x<=0 && c->frame.y<=0 &&
            (int64_t)c->frame.x+c->frame.w>=d->width &&
            (int64_t)c->frame.y+c->frame.h>=d->height) return i;
        i=desk_window_slot(d,c->owner_id);
    }
    return -1;
}
/* fx-areafix2 item 1: the shell's own windows (AutoPlay, Run, About,
 * Programs, message boxes, transfer progress...) are ordinary overlapped
 * windows, as Explorer's are on Windows 98: Windows 9x bands only topmost
 * windows (WS_EX_TOPMOST) above the rest, and activation orders windows
 * inside each band (SetWindowPos, "Window Features: Z-Order"). Formerly
 * every built-in window formed a band above all others while any Win32
 * window existed, so an AutoPlay prompt once activated stayed above every
 * program opened after it (trial upd12j). Only the system dialogs (Close
 * Program/End Task, Shut Down and its progress, the DESK_SLOT_SYSTEM
 * kinds) stay above every band, as the Windows 98 Close Program dialog
 * and the Shut Down screen do. */
static int system_dialog(const struct desk_client *c)
{
    return c->internal==DESK_INTERNAL_END_TASK || c->internal==DESK_INTERNAL_SHUTDOWN ||
           c->internal==DESK_INTERNAL_POWER;
}
static unsigned stack_band(const struct desktop *d, int i, int full)
{
    /* Ordinary topmost windows cannot cover an exclusive drawable. A
     * system-modal error uses retained-mode composition above it. */
    if (d->v3_lease_state==1) {
        if (i==DESK_CLIENTS) return 0;
        const struct desk_client *q=&d->clients[i];
        if ((q->v3_style&DESK_V3_SYSTEM_MODAL) || system_dialog(q)) return 4;
        if (desk_lease_same_app(d,i,d->v3_lease_pid)) {
            int drawable=desk_window_slot(d,d->v3_lease_drawable);
            if (i==d->focus && drawable>=0 && (d->clients[drawable].v3_style&DESK_V3_TOPMOST)) return 3;
            return 2u+!!(q->v3_style&DESK_V3_TOPMOST);
        }
        return 0;
    }
    if (i==DESK_CLIENTS) return full>=0 && !d->sh.bar_raised ? 0u :
        d->sh.cfg.taskbar_top && !d->sh.cfg.taskbar_autohide;
    const struct desk_client *c=&d->clients[i];
    /* A retained full-screen popup must not bury its own foreground GDI
     * window (Sys_ShowConsole, dialogs). Share its effective topmost band
     * while that window is active; retain both windows' requested styles. */
    if (i==d->focus && d->v3_lease_state==1 && d->v3_lease_drawable && c->pid==d->v3_lease_pid) {
        int drawable=desk_window_slot(d,d->v3_lease_drawable);
        if (drawable>=0 && (d->clients[drawable].v3_style&DESK_V3_TOPMOST)) return 1u;
    }
    if (i==full && !d->sh.bar_raised) return 1u;
    if (c->notice_flash_ns) return 0; /* unactivated service notices stay below applications */
    return ((c->taskman && d->sh.close_program) || system_dialog(c)) ? 2u : !!(c->v3_style&DESK_V3_TOPMOST);
}
/* Direct presentation is only valid for the topmost visible drawable. The
 * private CDS helper is never a drawable. Keep the mode while GDI windows
 * above the drawable are composed by the session desktop. */
static void lease_drawable_select(struct desktop *d)
{
    if (d->v3_lease_state!=1) return;
    int current=desk_window_slot(d,d->v3_lease_drawable);
    if (current<0) d->v3_lease_drawable=0;
    if (d->v3_lease_cds && d->v3_lease_drawable!=d->v3_lease_window) {
        /* CDS may run with the game already active, or while a console is
         * active, so no activation from the private helper is guaranteed. */
        unsigned order=0; uint32_t member=0, fallback=0; unsigned fallback_order=0; int member_visible=0;
        for (int k=0;k<DESK_CLIENTS;k++) {
            const struct desk_client *q=&d->clients[k];
            struct desk_box b=desk_content(q);
            if (q->window && q->window_id!=d->v3_lease_window && q->pid==d->v3_lease_pid &&
                q->version==DESK_V3_VERSION) {
                int visible=desk_scene_visible(d,q);
                if (q->v3_cds_borrower && (!member || visible>member_visible ||
                    (visible==member_visible && q->order>order))) {
                    order=q->order; member=q->window_id; member_visible=visible;
                }
                /* Compatibility for clients predating BORROW. Visibility
                 * never decides whether a hidden drawable exists. */
                if (!q->owner_id && q->v3_scale && (q->v3_style&(3u|DESK_V3_MODAL))==DESK_V3_POPUP &&
                    (uint32_t)b.w/q->v3_scale==d->v3_lease_w &&
                    (uint32_t)b.h/q->v3_scale==d->v3_lease_h && (!fallback || q->order>fallback_order)) {
                    fallback_order=q->order; fallback=q->window_id;
                }
            }
        }
        if (member) d->v3_lease_drawable=member;
        else if (!d->v3_lease_drawable) d->v3_lease_drawable=fallback;
    }
}
/* USER draws all windows of a GDI mode's process on its screen. A hidden
 * renderer may leave its own thread's menu visible before replacing the
 * mode; that menu is already the picture, not a reason to hold black. A
 * different-thread console beside a GPU/borrowed renderer keeps the
 * retained-mode desktop composition path. */
int desk_v3_gdi_screen(const struct desktop *d)
{
    if (d->v3_lease_state!=1 || (d->v3_lease_bpp!=16 && d->v3_lease_bpp!=32)) return 0;
    int i=desk_window_slot(d,d->v3_lease_drawable);
    if (i<0) {
        int holder=desk_window_slot(d,d->v3_lease_window);
        return holder>=0 && d->clients[holder].v3_lease_cds==2u;
    }
    const struct desk_client *c=&d->clients[i];
    if (c->version!=DESK_V3_VERSION || c->internal || !c->v3_win32_tid) return 0;
    if (!c->gpu_state && !c->v3_cds_borrower &&
        !(d->v3_lease_cds && c->window_id==d->v3_lease_window)) return 1;
    if (desk_scene_visible(d,c)) return 0;
    for (int k=0;k<DESK_CLIENTS;k++) {
        const struct desk_client *q=&d->clients[k];
        if (k!=i && q->window_id!=d->v3_lease_window && q->pid==d->v3_lease_pid &&
            q->version==DESK_V3_VERSION && !q->internal && !q->gpu_state && !q->v3_cds_borrower &&
            desk_same_app_thread(d,k,i) && q->window && !q->minimized &&
            !(q->native_flags&DESK_NATIVE_DETACHED)) return 1;
    }
    return 0;
}
static int lease_holder_presents(const struct desktop *d, const struct desk_client *q)
{
    return desk_v3_gdi_screen(d) && q->pid==d->v3_lease_pid &&
        q->version==DESK_V3_VERSION && !q->internal && !q->gpu_state;
}
#pragma weak desk_lease_compose_record
#pragma weak desk_lease_pointer_retire
int desk_v3_mode_hold(struct desktop *d, int released)
{
    if (d->v3_lease_state!=1 || !d->v3_present_pause) return -ENOSYS;
    if (!d->v3_mode_hold_until) {
        int error=d->v3_present_pause(d,W32_DISPLAY_BLACK);
        if (error && error!=-EBUSY && error!=-EAGAIN) return error;
        d->v3_mode_black_pending=error!=0;
        uint64_t now=d->time_ns ? d->time_ns() : d->now_ns;
        d->v3_mode_hold_until=now+(uint64_t)W32_DISPLAY_GRACE_MS*1000000ull;
        fprintf(stderr,"[win32] display transition=hold pid=%u token=%u cause=%s grace_ms=1500 mode_sets=0 desktop_composes=0\n",
            d->v3_lease_pid,d->v3_lease_tuple.token,released ? "release" : "hide");
    }
    if (released) { d->v3_mode_released=1; v3_pointer_unclip(d); }
    d->v3_lease_composed=0;
    d->hw_cursor=d->hw_cursor_shown=d->cursor_valid=0;
    d->cursor_loaded=DESK_CURSOR_COUNT;d->cursor_dirty=1;
    return 0;
}
/* The kernel accepted the presentation authority change: the desktop now
 * composes in the held mode (pause) or the program's frames are direct. */
static void lease_composed_set(struct desktop *d, int pause)
{
    d->v3_lease_composed=pause;
    if (desk_lease_compose_record) desk_lease_compose_record(d,pause);
    if (pause) desk_v3_pointer_release(d);
    d->frame_valid=d->scanout_valid=d->cursor_valid=0;
    d->hw_cursor=d->hw_cursor_shown=0; d->cursor_dirty=1;
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
}
/* Bit 1: a holder window USER presents; bit 2: a system dialog or an
 * independent renderer console requiring retained-mode desktop composition.
 * A shown page waiting for its first paint keeps the previous picture too. */
static int hidden_companion(const struct desktop *d, int i)
{
    int result=0, gdi=desk_v3_gdi_screen(d);
    for (int k=0;k<DESK_CLIENTS;k++) {
        const struct desk_client *q=&d->clients[k];
        if (k==i || q->window_id==d->v3_lease_window || !q->window) continue;
        if ((system_dialog(q) || (q->v3_style&DESK_V3_SYSTEM_MODAL)) && desk_scene_visible(d,q)) result|=2;
        else if (q->pid==d->v3_lease_pid && !q->internal && !q->minimized &&
            !(q->native_flags&DESK_NATIVE_DETACHED) && (gdi || desk_scene_visible(d,q))) result|=gdi ? 1 : 2;
    }
    return result;
}
void desk_v3_present_update(struct desktop *d)
{
    if (d->v3_lease_state!=1) return;
    if (d->v3_mode_hold_until) {
        uint64_t now=d->time_ns ? d->time_ns() : d->now_ns;
        if (now>=d->v3_mode_hold_until) {
            int h=d->v3_mode_released || !d->v3_lease_drawable ? -1 : desk_window_slot(d,d->v3_lease_drawable);
            if (h>=0 && !desk_scene_visible(d,&d->clients[h]) && hidden_companion(d,h)) {
                int pause=(hidden_companion(d,h)&2)!=0;
                int e=d->v3_present_pause(d,pause);
                if (e) return;
                d->v3_mode_hold_until=0; d->v3_mode_black_pending=0;
                lease_composed_set(d,pause);
                return;
            }
            /* Review M1: the application left full screen (its windows
             * stayed hidden, or it released its mode, with no new request
             * within the grace). Activating one of its windows later must
             * not grant that mode again (desk_v3_reactivate): the hold
             * would black the screen and expire again on every focus. */
            if (!d->v3_mode_released) for (int k=0;k<DESK_CLIENTS;k++)
                if (d->clients[k].window_id && (d->clients[k].window_id==d->v3_lease_window ||
                    d->clients[k].window_id==d->v3_lease_drawable)) d->clients[k].v3_lease_wanted=0;
            fprintf(stderr,"[win32] display transition=hold-expire pid=%u token=%u cause=%s grace_ms=%u outcome=revoke\n",
                d->v3_lease_pid,d->v3_lease_tuple.token,d->v3_mode_released ? "release" : "hide",
                (unsigned)W32_DISPLAY_GRACE_MS);
            desk_v3_revoke(d); return;
        }
        if (d->v3_mode_black_pending) {
            if (d->v3_present_pause(d,W32_DISPLAY_BLACK)) return;
            d->v3_mode_black_pending=0;
        }
        if (d->v3_mode_released) return;
    }
    lease_drawable_select(d);
    if (!d->v3_lease_drawable) return;
    int i=desk_window_slot(d,d->v3_lease_drawable);
    if (i<0) return;
    const struct desk_client *c=&d->clients[i];
    /* A visible GDI companion is already the program's screen. No grace
     * period or composition of the desktop for its page changes. */
    int visible=desk_scene_visible(d,c);
    int companions=visible ? 0 : hidden_companion(d,i), pause=(companions&2)!=0;
    for (int k=0;visible && !pause && k<DESK_CLIENTS;k++) {
        const struct desk_client *q=&d->clients[k];
        if (k!=i && q->window_id!=d->v3_lease_window && q->order>c->order && !lease_holder_presents(d,q) &&
            desk_scene_visible(d,q))
            pause=1;
    }
    if (!visible && !pause && !companions && d->v3_present_pause) {
        (void)desk_v3_mode_hold(d,0);
        return;
    }
    int accepted=0;
    if (d->v3_mode_hold_until) {
        /* Leave the hide hold: the drawable is shown again (direct frames)
         * or an independent window is composed. The kernel goes from black
         * to either state; the hold's deadline stays until it accepted. */
        if (d->v3_present_pause(d,pause)) return;
        d->v3_mode_hold_until=0; d->v3_mode_black_pending=0;
        if (!pause) { d->v3_lease_composed=0; d->lease_route_generation=0; return; }
        accepted=1;
    }
    if (!accepted && pause==!!d->v3_lease_composed) return;
    if (!accepted && (!d->v3_present_pause || d->v3_present_pause(d,pause))) return; /* busy: retry before repaint/heartbeat */
    lease_composed_set(d,pause);
}
void desk_v3_restack(struct desktop *d)
{
    /* Effective bands (including an activated CDS console) need the live
     * drawable identity before sorting, rather than after it disappeared. */
    lease_drawable_select(d);
    /* Stable band partition, then owner-before-owned topological sorting. */
    int full=foreground_fullscreen(d);
    int list[DESK_CLIENTS+1], n=0, any=d->shell;
    for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].window) {
        list[n++]=k;
        if (d->clients[k].version==DESK_V3_VERSION || d->clients[k].v3_style&DESK_V3_TOPMOST || d->clients[k].internal ||
            d->clients[k].owner_id) any=1;
    }
    if (!any) { desk_v3_present_update(d); return; }
    if (d->shell) list[n++]=DESK_CLIENTS;
    for (int a=1;a<n;a++) {
        int key=list[a], b=a;
        while (b && stack_order(d,list[b-1])>stack_order(d,key)) { list[b]=list[b-1]; b--; }
        list[b]=key;
    }
    for (int a=0;a<n;a++) for (int b=0;b+1<n;b++) {
        if (stack_band(d,list[b],full)>stack_band(d,list[b+1],full)) {
            int t=list[b]; list[b]=list[b+1]; list[b+1]=t;
        }
    }
    for (int pass=0;pass<n;pass++) for (int a=0;a<n;a++) {
        if (list[a]==DESK_CLIENTS) continue;
        struct desk_client *c=&d->clients[list[a]];
        for (int b=a+1;b<n;b++) if (list[b]!=DESK_CLIENTS && c->owner_id && c->owner_id==d->clients[list[b]].window_id) {
            int t=list[a]; memmove(list+a,list+a+1,(size_t)(b-a)*sizeof(*list)); list[b]=t; break;
        }
    }
    for (int a=0;a<n;a++) {
        if (list[a]==DESK_CLIENTS) d->sh.bar_order=++d->order;
        else d->clients[list[a]].order=++d->order;
    }
    desk_v3_present_update(d);
}
void desk_native_flags(struct desktop *d, int i, unsigned flags)
{
    if (i<0 || i>=DESK_CLIENTS || !d->clients[i].window ||
        d->clients[i].internal || d->clients[i].version!=DESK_SHELL_VERSION || (flags&~DESK_NATIVE_VALID)) return;
    struct desk_client *c=&d->clients[i];
    int was_detached=(c->native_flags&DESK_NATIVE_DETACHED)!=0, detached=(flags&DESK_NATIVE_DETACHED)!=0;
    if (c->owned_sub) flags&=~DESK_NATIVE_DETACHED, detached=0;   /* a dialog cannot detach itself */
    c->native_flags=flags;
    c->v3_style=(c->v3_style&~DESK_V3_TOPMOST) | ((flags&DESK_NATIVE_TOPMOST) ? DESK_V3_TOPMOST : 0);
    c->order=++d->order;
    /* fx-extractprogress round 2: the first-level dialogs follow the window's detached state. */
    if (was_detached!=detached) {
        int first=-1;
        for (int k=0;k<DESK_CLIENTS;k++) {
            struct desk_client *o=&d->clients[k];
            if (!o->window || !o->owned_sub || o->v3_peer!=(unsigned)i+1 || o->owner_id!=c->window_id || desk_noactivate(o)) continue;
            o->promoted=detached; desk_damage_add(&d->damage,desk_outer(o),d->width,d->height);
            if (first<0 || o->order>d->clients[first].order) first=k;
        }
        if (detached && d->focus==i) desk_focus(d,first);
        else if (!detached && d->focus<0 && !c->minimized) desk_focus(d,i);   /* shown again: it takes the activation back */
        desk_damage_add(&d->damage,desk_taskbar(d),d->width,d->height);
    }
    desk_v3_restack(d);
    desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
}
void desk_taskbar_raise(struct desktop *d)
{
    /* fx-animfluid round 3: raising the bar changes no pixel of the bar
     * itself. What a new order against the windows uncovers is damaged by
     * desk_stack_damage (the SetWindowPos rule: only the overlap of a
     * pair whose order changed); the Start button, task buttons and
     * popups are damaged by their own state changes (desk_menu_open,
     * desk_shell_reconcile). Formerly the whole bar (32,768 px at
     * 1024x768) was repainted on every Start menu opening. */
    d->sh.bar_raised=1;
    d->sh.bar_order=++d->order;
    desk_v3_restack(d);
}
void desk_v3_pointer_release(struct desktop *d)
{
    if (d->v3_pointer_window>0) {
        int i=d->v3_pointer_window-1; struct desk_client *c=&d->clients[i]; struct ciuki_message m;
        /* fx-pif: a DOS window's exclusive mouse is the desktop's own capture. */
        if (c->version==DESK_V3_VERSION) { desk_v3_message(&m,DESK_V3_POINTER_STATE,4,0,c->v3_id,c->v3_generation); desk_queue(d,i,&m); }
        else if(c->dosbox)snprintf(d->notice,sizeof(d->notice),"%s",_("DOS mouse released. Click inside the window to capture it."));
        c->v3_pointer=0;
    }
    d->v3_pointer_window=0; d->v3_cursor_hidden=0; d->cursor_dirty=1;
}
/* fx-pif: Misc "Exclusive mode" (Windows 98: the mouse belongs to the MS-DOS
 * program; the Windows pointer is unavailable while it is active). The
 * focused DOS window with that policy holds a capture, clipped to its client
 * area and hidden; Alt+Tab, Ctrl+Esc, a menu or another focus release it,
 * and it returns when the window is active again. */
void desk_dos_pointer(struct desktop *d)
{
    int f=d->focus;
    struct desk_client *c=f>=0 ? &d->clients[f] : NULL;
    int want=c && c->window && c->dosbox && c->dos_policy && (c->dos_flags&DESK_DOS_EXCLUSIVE) && !c->minimized &&
             !d->sh.levels && !d->sh.switcher && !d->power.state && !d->sh.user_gate && d->drag<0;
    if (!want) {
        if (d->v3_pointer_window>0 && d->clients[d->v3_pointer_window-1].version!=DESK_V3_VERSION) desk_v3_pointer_release(d);
        return;
    }
    struct desk_box clip=desk_content(c);
    if (d->v3_pointer_window==f+1) { c->v3_clip=clip; return; }   /* placed again (Run maximised) */
    desk_v3_pointer_release(d);
    c->v3_pointer=DESK_V3_CAPTURE|DESK_V3_CLIP|DESK_V3_HIDDEN; c->v3_clip=clip; d->v3_pointer_window=f+1;
    if (d->mouse_x<clip.x) d->mouse_x=clip.x;
    if (d->mouse_x>=clip.x+clip.w) d->mouse_x=clip.x+clip.w-1;
    if (d->mouse_y<clip.y) d->mouse_y=clip.y;
    if (d->mouse_y>=clip.y+clip.h) d->mouse_y=clip.y+clip.h-1;
    d->v3_cursor_hidden=1; d->cursor_dirty=1;
    snprintf(d->notice,sizeof(d->notice),"%s",_("DOS mouse captured. Press Alt+Tab to release it."));
}
/* The lease event goes in the client's own envelope: v3 personality bridge
 * windows or, since f7-14, native v2 clients (DESK_LEASE_EVENT). */
static void v3_lease_event(struct desktop *d, int i, unsigned state)
{
    struct ciuki_message m; struct desk_client *c=&d->clients[i];
    int v3=c->version==DESK_V3_VERSION;
    if (v3) desk_v3_message(&m,DESK_V3_LEASE_EVENT,72,0,c->v3_id,c->v3_generation);
    else desk_message(&m,DESK_LEASE_EVENT,76);
    uint8_t *b=m.data+(v3 ? 16 : 4);
    desk_put32(b,state); desk_put32(b+4,d->v3_lease_generation);
    desk_put32(b+8,d->v3_lease_w); desk_put32(b+12,d->v3_lease_h); desk_put32(b+16,d->v3_lease_bpp);
    const struct desk_lease_tuple *t=&d->v3_lease_tuple;
    const uint32_t words[]={t->token,t->generation,t->mode,t->scale,t->surface.width,t->surface.height,
        t->surface.pitch,t->surface.size,t->surface.format,t->native_width,t->native_height,t->native_bpp,
        (uint32_t)d->v3_lease_error};
    for (unsigned k=0;k<sizeof(words)/sizeof(*words);k++) desk_put32(b+20+4*k,words[k]);
    desk_queue(d,i,&m);
}
/* A refused v2 request: state 0, the requested source (a valid 1x1x32 for a
 * release) and the signed error; no lease tuple. */
static void v2_lease_refused(struct desktop *d, int i, const struct desk_packet *p, int error)
{
    struct ciuki_message m; desk_message(&m,DESK_LEASE_EVENT,76);
    uint8_t *b=m.data+4;
    desk_put32(b,0); desk_put32(b+4,d->v3_lease_generation ? d->v3_lease_generation : 1);
    desk_put32(b+8,p->flags ? p->width : 1); desk_put32(b+12,p->flags ? p->height : 1); desk_put32(b+16,p->flags ? p->bpp : 32);
    desk_put32(b+68,(uint32_t)(error<0 && error>=-4095 ? error : -EIO));
    desk_queue(d,i,&m);
}
/* fx-hlvideo: Windows 98 activation belongs to an application, not to one
 * of its windows. WM_ACTIVATEAPP is sent only when activation moves to a
 * window of another application (Microsoft, WM_ACTIVATEAPP), and DirectDraw
 * gives up exclusive mode only then (Wine 10.0 wined3d device.c
 * device_process_message -> ddraw.c device_parent_activate). A full-screen
 * lease therefore belongs to the active application: any of its windows may
 * ask for the mode, and activating another of its windows keeps it. I is a
 * client index, PID the application. */
int desk_lease_same_app(const struct desktop *d, int i, uint32_t pid)
{
    return pid && i>=0 && i<DESK_CLIENTS && d->clients[i].window && !d->clients[i].internal &&
        d->clients[i].pid==pid;
}
static void v3_revoke(struct desktop *d);
/* One lease request path for both envelopes; returns the signed error. */
static int lease_request(struct desktop *d, int i, const struct desk_packet *p)
{
    struct desk_client *c=&d->clients[i]; int error=0;
    uint32_t action=p->flags&DESK_V3_LEASE_ACTION;   /* fx-alttab: KEEP_WINDOW rides on a request */
    if (p->flags==DESK_V3_LEASE_RESTORE) {
        if (d->v3_lease_state && c->pid!=d->v3_lease_pid) return -EACCES;
        if (d->v3_lease_state) {
            d->v3_revoke_keep_pointer=desk_pointer_input_foreground(d,i);
            v3_revoke(d);
            if (d->v3_lease_state) return d->v3_lease_state==3 ? -EIO : -EBUSY;
        }
        /* CDS(NULL) restores this process, even when a real renderer has
         * replaced its helper. Retire dormant intents too, after success;
         * otherwise a later same-thread activation silently regrants them. */
        for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].pid==c->pid) {
            d->clients[k].v3_lease_wanted=0;
            d->clients[k].v3_lease_keep=0;
            d->clients[k].v3_lease_cds=0;
            d->clients[k].v3_cds_borrower=0;
            if (d->v3_reactivate_pending==k+1) d->v3_reactivate_pending=0;
        }
    }
    else if (action==DESK_V3_LEASE_BORROW) {
        if (d->v3_lease_state!=1 || c->pid!=d->v3_lease_pid ||
            (!d->v3_lease_cds && c->window_id!=d->v3_lease_window) ||
            p->width!=d->v3_lease_w || p->height!=d->v3_lease_h || p->bpp!=d->v3_lease_bpp) return -EINVAL;
        c->v3_cds_borrower=1;
        d->v3_lease_drawable=c->window_id;
        mode_show_end_app(d,c->pid,"borrowed");   /* fx-hlreturn round 7: the mode is answered (the CDS mode) */
        desk_v3_restack(d);
    }
    else if (!action) {
        c->v3_lease_wanted=0; c->v3_lease_keep=0; c->v3_lease_cds=0;
        if(d->v3_reactivate_pending==i+1)d->v3_reactivate_pending=0;
        /* fx-hlvideo: a window that does not hold the lease has nothing to
         * release (CDS(NULL) after the program's DirectDraw window took the
         * mode). Success, never another window's revocation. */
        if (d->v3_lease_state && d->v3_lease_window!=c->window_id) error=0;
        else if (d->v3_lease_state) {
            /* fx-wormsupd12u: Windows 98 leaves a thread's mouse capture
             * alone when its program changes the display mode: capture ends
             * with ReleaseCapture, the window's destruction, WM_CANCELMODE
             * or another thread's activation (Microsoft Learn, SetCapture,
             * ReleaseCapture, WM_CAPTURECHANGED, WM_CANCELMODE). Worms
             * Armageddon captures the mouse for its match window (wa.exe
             * 0x483FBA) and its 1024x768 match releases the 640x480 lease to
             * take the new mode; the pointer release that ended every revoke
             * dropped that capture (USER: DESK_V3_POINTER_STATE without
             * CAPTURE), the route was not armed again ("covered": the
             * topmost front-end frame lies above the match window) and the
             * motion reached a front-end button whose hover sound had been
             * unloaded for the match (trial upd12u, crash at wa.exe+69C09).
             * The holder's own release while its application keeps the
             * focus keeps its capture (its clip is reset: v3_pointer_unclip);
             * every revoke the desktop makes
             * (Alt+Tab, Ctrl+Esc, another activation, the program's end)
             * still releases it at its own call site. */
            d->v3_revoke_keep_pointer=desk_pointer_input_foreground(d,i);   /* round 3: the holder's own thread input */
            error=desk_v3_mode_hold(d,1);
            if (!error) v3_lease_event(d,i,3);
            else {
                v3_revoke(d);
                error=d->v3_lease_state ? (d->v3_lease_state==3 ? -EIO : -EBUSY) : 0;
            }
        }
    }
    else if (d->v3_lease_state==3) error=-EIO; /* terminal recovery, not a prepare retry */
    else if (d->display_recovery_state!=CIUKI_DISPLAY_RECOVERY_NORMAL) error=-EBUSY;
    else if (!desk_lease_same_app(d,d->focus,c->pid) || d->power.state || d->sh.user_gate || d->sh.levels ||
             (d->v3_lease_state && (d->v3_lease_state!=1 || d->v3_lease_pid!=c->pid))) error=-EBUSY;
    else if (action==DESK_V3_LEASE_CARRIER &&
             !desk_v3_lease_carrier_valid(c->v3_style,c->owner_id)) error=-EINVAL;
    else if (!d->v3_lease) error=-ENOSYS;
    else {
        int replacing=d->v3_lease_state==1;
        int previous=replacing ? desk_window_slot(d,d->v3_lease_window) : -1;
        struct desk_lease_tuple previous_tuple=d->v3_lease_tuple;
        if (!++d->v3_lease_generation) ++d->v3_lease_generation;
        d->v3_lease_error=0;
        d->v3_transition_sets=0;
        error=d->v3_lease(d,c->pid,1,p->width,p->height,p->bpp,d->v3_lease_generation);
        if (error && replacing) {
            /* Mode selection supplied the requested native dimensions. The
             * retained tuple still describes the previous application. */
            d->v3_lease_tuple.native_width=previous_tuple.native_width;
            d->v3_lease_tuple.native_height=previous_tuple.native_height;
            d->v3_lease_tuple.native_bpp=previous_tuple.native_bpp;
        }
        if (error && replacing && previous>=0 && d->v3_lease_tuple.generation!=previous_tuple.generation)
            v3_lease_event(d,previous,1); /* recovery republished the application's old mode */
        if (!error) {
            /* fx-hlreturn round 7 (review r6, finding 1): the windows this
             * application showed for the mode enter the scene first. The
             * grant below restacks and updates the presentation
             * (desk_v3_present_update): with the drawable still held out of
             * the scene it took the grant for a hidden drawable and started
             * the black "hide" hold (or, beside a visible window of the
             * program, a composed lease that released the pointer). */
            mode_show_end_app(d,c->pid,"granted");
            /* Borrowing names a drawable of this tuple, not of a later mode. */
            for (int k=0;k<DESK_CLIENTS;k++)
                if (d->clients[k].pid==c->pid) d->clients[k].v3_cds_borrower=0;
            if (replacing && desk_lease_pointer_retire) desk_lease_pointer_retire(d);
            if (previous>=0 && previous!=i) {
                d->clients[previous].v3_lease_wanted=0;
                v3_lease_event(d,previous,3);
            }
            for (int k=0;k<DESK_CLIENTS;k++) d->clients[k].v3_cds_borrower=0;
            d->v3_mode_hold_until=0; d->v3_mode_released=0; d->v3_mode_black_pending=0; d->v3_mode_hold_spent=0;
            fprintf(stderr,"[win32] display transition=%s pid=%u window=%u call=%s lease_flags=%u size=%ux%ux%u mode=%u mode_sets=%u desktop_composes=0\n",
                replacing ? "replace" : "enter",c->pid,c->window_id,
                action==DESK_V3_LEASE_CARRIER ? "ChangeDisplaySettings" : "drawable-lease",p->flags,
                p->width,p->height,p->bpp,d->v3_lease_tuple.mode,d->v3_transition_sets);
            c->v3_lease_wanted=1; c->v3_lease_w=p->width; c->v3_lease_h=p->height; c->v3_lease_bpp=p->bpp;
            c->v3_lease_keep=(p->flags&DESK_V3_LEASE_KEEP_WINDOW)!=0;
            c->v3_lease_cds=action==DESK_V3_LEASE_CARRIER ? 2u : (p->flags&DESK_V3_LEASE_CDS)!=0;
            if (d->v3_lease_state!=1) desk_gamekeys_lease(d,1,c->pid);   /* fx-gamekeys */
            d->v3_lease_started=d->now_ns; d->v3_lease_state=1; d->v3_lease_window=c->window_id; d->v3_lease_pid=c->pid;
            exclusive_liveness(d);
            d->v3_lease_carrier=action==DESK_V3_LEASE_CARRIER ? c->window_id : 0;
            d->v3_lease_cds=c->v3_lease_cds!=0;
            d->v3_lease_drawable=action==DESK_V3_LEASE_CARRIER ? 0 : c->window_id;
            d->v3_lease_composed=0;
            d->v3_lease_w=p->width; d->v3_lease_h=p->height; d->v3_lease_bpp=p->bpp; c->v3_lease_mode=d->v3_lease_tuple.mode; v3_lease_event(d,i,1);
            desk_lease_pointer_confine(d);   /* q3vid: the pointer is on the leased screen */
            desk_v3_lease_restore(d,c->pid);   /* fx-alttab: the program took its mode back itself */
            desk_v3_restack(d); }   /* protect the mode from windows already present at grant */
        else if (replacing && d->v3_lease_state==1 && !d->v3_mode_released && d->v3_present_pause) {
            /* fx-modeseam round 2 (review H2): the kernel keeps the previous
             * mode and tuple, black and fenced, when it refused the switch
             * before the scanout changed. Resume it: the program keeps its
             * mode and gets the error, as a failed ChangeDisplaySettings or
             * SetDisplayMode keeps the current mode. A tuple the kernel
             * retired answers EACCES; its own restore completes and the
             * presenter poll reconciles (desk_w32_presenter_poll). */
            int resumed=d->v3_present_pause(d,0);
            if (!resumed) {
                d->v3_mode_hold_until=0; d->v3_mode_black_pending=0; d->v3_lease_composed=0;
                desk_v3_present_update(d);
            }
            fprintf(stderr,"[win32] display transition=replace-refused pid=%u window=%u size=%ux%ux%u error=%d kept=%u\n",
                c->pid,c->window_id,p->width,p->height,p->bpp,error,(unsigned)!resumed);
        }
    }
    if (error) fprintf(stderr,"[win32] display request=refused pid=%u window=%u flags=%u size=%ux%ux%u error=%d style=%u owner=%u focus=%d requester=%d power=%d gate=%d menus=%d lease=%u holder=%u\n",
        c->pid,c->window_id,p->flags,p->width,p->height,p->bpp,error,c->v3_style,c->owner_id,d->focus,i,
        d->power.state,d->sh.user_gate,d->sh.levels,d->v3_lease_state,d->v3_lease_pid);
    /* fx-hlreturn round 6: the mode a window was shown for is answered.
     * Refused, it waits on the desktop as before (DESK_V3_PLACE_MODE); granted,
     * it entered the scene before the grant (round 7, above). Round 7 (review
     * r6, finding 3): a refusal USER retries (busy, interrupted, timed out:
     * user32/desktop.c u32_wire) keeps the hold for the retry's answer; when
     * USER gives up, SetDisplayMode's return ends it (a shown PLACE without the
     * bit). */
    if ((action==1 || action==DESK_V3_LEASE_CARRIER) && error && error!=-EBUSY && error!=-EAGAIN &&
        error!=-ETIMEDOUT && error!=-EINTR)
        mode_show_end_app(d,c->pid,"mode-refused");
    return error;
}
int desk_display_retry(struct desktop *d)
{
    struct ciuki_display_recovery q={.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(q)};
    int error=d->display_retry ? d->display_retry(&q) : -ENOSYS;
    if (!error) d->display_recovery_state=q.state;
    d->display_recovery_after=0;
    if (error) snprintf(d->notice,sizeof(d->notice),"%s",_("The display could not be restored. Retry when the video driver is ready."));
    return error;
}
/* The kernel publishes only verified safe/text recovery. Polling is cheap
 * and bounded even while the graphical grant is unavailable. */
void desk_display_recovery_poll(struct desktop *d)
{
    if (!d->display_recovery || d->now_ns<d->display_recovery_after) return;
    d->display_recovery_after=d->now_ns+250000000ull;
    /* fx-chromerec Part 10 (owner decision 2026-12-22): the kernel's recovery
     * screen (VGA text step, frame notice) speaks the UI language. The kernel
     * holds none, so the desktop reports ciuki_intl_language() at start and
     * whenever it changes; a refused report is retried at the next poll. */
    if (d->display_language) {
        unsigned language=ciuki_intl_language()==CIUKI_LANG_IT ? CIUKI_DISPLAY_LANGUAGE_ITALIAN : CIUKI_DISPLAY_LANGUAGE_ENGLISH;
        if (d->display_language_sent!=language+1 && !d->display_language(language)) d->display_language_sent=language+1;
    }
    struct ciuki_display_recovery q={.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(q)};
    if (d->display_recovery(&q)) return;
    if (q.state!=CIUKI_DISPLAY_RECOVERY_BLOCKED || d->display_recovery_state!=CIUKI_DISPLAY_RECOVERY_TEXT)
        d->display_recovery_state=q.state;
    if (q.serial==d->display_recovery_serial) return;
    d->display_recovery_serial=q.serial;
    if (q.state==CIUKI_DISPLAY_RECOVERY_SAFE)
        desk_shell_notice_dialog(d,_("Display recovery"),_("The video driver restored a safe display mode."),
            DU_DLG_ICON_WARNING,DESK_DIALOG_DISPLAY_RECOVERY,0,0,NULL);
    if (q.state==CIUKI_DISPLAY_RECOVERY_TEXT) {
        d->hw_cursor=d->hw_cursor_shown=0;
        /* A completed text recovery has retired the kernel tuple, too. */
        if (d->v3_lease_state==3) { d->v3_lease_state=2; d->v3_revoke_after=0; }
    }
}
/* fx-wormsupd12u: the holder's own mode change keeps its capture and its
 * relative, hidden pointer (DirectInput's exclusive mouse) and resets its
 * cursor clip, as an application's display change does (Wine 10.0
 * dlls/win32u/sysparams.c display_mode_changed: NtUserClipCursor(NULL) when
 * an application changed the display settings, capture untouched). The new
 * state goes to the window (DESK_V3_POINTER_STATE, still with CAPTURE: USER
 * keeps its capture and forgets its confirmed clip, input.c pointer_wire). */
static void v3_pointer_unclip(struct desktop *d)
{
    if (d->v3_pointer_window<=0) return;
    int i=d->v3_pointer_window-1; struct desk_client *c=&d->clients[i];
    if (!(c->v3_pointer&DESK_V3_CLIP)) return;
    unsigned flags=c->v3_pointer&~(unsigned)DESK_V3_CLIP;
    if (!(flags&(DESK_V3_CAPTURE|DESK_V3_CLIP))) { desk_v3_pointer_release(d); return; }
    c->v3_pointer=flags;
    if (c->version==DESK_V3_VERSION) {
        struct ciuki_message m; desk_v3_message(&m,DESK_V3_POINTER_STATE,4,0,c->v3_id,c->v3_generation);
        desk_put32(m.data+16,flags); desk_queue(d,i,&m);
    }
}
/* fx-wormsupd12u: a revoke the desktop starts releases the pointer state
 * when it completes; a retry of a revoke in progress (state 2) keeps the
 * choice its start made (lease_request's own release). */
void desk_v3_revoke(struct desktop *d)
{
    d->v3_mode_hold_until=0; d->v3_mode_released=0; d->v3_mode_black_pending=0;
    if (d->v3_lease_state!=2) d->v3_revoke_keep_pointer=0;
    v3_revoke(d);
}
static void v3_revoke(struct desktop *d)
{
    d->v3_mode_hold_until=0; d->v3_mode_released=0; d->v3_mode_black_pending=0; d->v3_mode_hold_spent=0;
    if (!d->v3_lease_state) {
        d->v3_lease_pid=d->v3_lease_window=d->v3_lease_carrier=0;
        d->v3_lease_cds=d->v3_lease_composed=d->v3_lease_drawable=0;
        for (int k=0;k<DESK_CLIENTS;k++) d->clients[k].v3_cds_borrower=0;
        memset(&d->v3_lease_tuple,0,sizeof(d->v3_lease_tuple));
        d->v3_revoke_keep_pointer=0;
        return;
    }
    uint64_t now=d->time_ns ? d->time_ns() : d->now_ns;
    if (d->v3_lease_state==3 || (d->v3_lease_state==2 && now<d->v3_revoke_after)) return;
    int i=-1;
    for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].window_id==d->v3_lease_window) i=k;
    if (!d->v3_restoring) {
        d->v3_revoke_attempts=0;
        d->v3_revoke_failures=0;
        d->v3_restoring=1; d->v3_restore_reported=0;
        d->v3_restore_started=d->time_ns ? d->time_ns() : d->now_ns;
        d->v3_restore_presents=d->presents;
        __atomic_store_n(&d->v3_restore_watchdog_ms,(uint32_t)(d->v3_restore_started/1000000ull),__ATOMIC_RELEASE);
        __atomic_store_n(&d->v3_restore_watchdog_reported,0,__ATOMIC_RELEASE);
        __atomic_store_n(&d->v3_restore_watchdog_pending,1,__ATOMIC_RELEASE);
    }
    exclusive_liveness(d);
    d->v3_lease_composed=0;
    d->v3_lease_state=2;
    int error=d->v3_lease ? d->v3_lease(d,d->v3_lease_pid,0,
        d->v3_lease_w,d->v3_lease_h,d->v3_lease_bpp,d->v3_lease_generation) : 0;
    if (error) {
        if (!d->v3_revoke_attempts) {
            /* Invalidate the application's surfaces even if hardware recovery
             * is still pending. Never let it render through the old tuple. */
            if (i>=0) v3_lease_event(d,i,3);
            if (!d->v3_revoke_keep_pointer) desk_v3_pointer_release(d);
            else v3_pointer_unclip(d);
        }
        int transient=error==-ETIMEDOUT || error==-EAGAIN || error==-EINTR || error==-EBUSY;
        /* fx-q3lease3 (trial log, Half-Life on upd9): Ctrl+Alt+Del revoked
         * the lease in the kernel (present_lease=attention) and gave the
         * console to the secure desktop. Until it returns, the kernel answers
         * EPERM: this desktop is not the display owner, which says nothing
         * about the driver. Counting it as a restore failure made the
         * terminal state and a failing retry every second for the whole
         * security screen (30 "restore=failed" records). Wait for the
         * console at a 1 s pace without spending failures; the first retry
         * after it returns completes the restore (Windows 98: the program
         * gets WM_ACTIVATEAPP FALSE, the desktop repaints on return). */
        if (error==-EPERM) {
            if (d->v3_revoke_attempts<3) d->v3_revoke_attempts++;
            now=d->time_ns ? d->time_ns() : d->now_ns;
            d->v3_revoke_after=now+1000000000ull;
            return;
        }
        if (d->v3_revoke_attempts<3) d->v3_revoke_attempts++;
        if (!transient) d->v3_revoke_failures++;
        if (d->v3_revoke_failures>=3) {
            d->v3_lease_state=3; d->v3_lease_error=error;
            now=d->time_ns ? d->time_ns() : d->now_ns;
            d->v3_revoke_after=now+1000000000ull;
            if (i>=0) d->clients[i].v3_lease_wanted=0;
            fprintf(stderr,"[win32] display restore=failed pid=%u attempts=%u error=%d\n",
                d->v3_lease_pid,d->v3_revoke_failures,error);
        } else {
            now=d->time_ns ? d->time_ns() : d->now_ns;
            d->v3_revoke_after=now+(50000000ull << (d->v3_revoke_attempts-1));
        }
        return;
    }
    if (i>=0 && !d->v3_revoke_attempts) v3_lease_event(d,i,3);
    /* Publish the final event before retiring its tuple. Failed restores
     * retain the complete owner above so the retry cannot repaint early. */
    if (d->v3_lease_pid) desk_gamekeys_lease(d,0,d->v3_lease_pid);   /* fx-gamekeys */
    d->v3_lease_composed=0; d->v3_lease_drawable=0; d->v3_lease_cds=0;
    for (int k=0;k<DESK_CLIENTS;k++) d->clients[k].v3_cds_borrower=0;
    d->v3_lease_state=0; d->v3_lease_window=0; d->v3_lease_carrier=0; d->v3_lease_pid=0;
    d->v3_lease_w=d->v3_lease_h=d->v3_lease_bpp=0; d->v3_lease_started=0;
    d->v3_revoke_attempts=0; d->v3_revoke_after=0;
    d->v3_revoke_failures=0;
    memset(&d->v3_lease_tuple,0,sizeof(d->v3_lease_tuple));
    if (d->display_recovery_state==CIUKI_DISPLAY_RECOVERY_TEXT) {
        d->v3_restoring=0;d->v3_reactivate_pending=0;
        __atomic_store_n(&d->v3_restore_watchdog_pending,0,__ATOMIC_RELEASE);
    }
    if (!d->v3_revoke_keep_pointer) desk_v3_pointer_release(d);
    else v3_pointer_unclip(d);
    d->v3_revoke_keep_pointer=0; d->cursor_dirty=1; d->scanout_valid=0;
    desk_accel_reset(d,0); d->cursor_loaded=DESK_CURSOR_COUNT; d->hw_cursor=0;
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    /* fx-restoreframe: the output is the desktop's again from here (frame
     * latency, the restore-frame record, background work held). */
    desk_output_regained(d,d->time_ns ? d->time_ns() : d->now_ns,d->frame_input_ns);
}
/* The desktop's independent 100 ms watchdog can observe a blocked revoke or
 * repaint without touching the lease state from another thread. It reports
 * the 2 s contract violation; it never enables composition over a live lease. */
int desk_v3_restore_watchdog(struct desktop *d,uint32_t now,char *out,size_t cap)
{
    if(!d || !__atomic_load_n(&d->v3_restore_watchdog_pending,__ATOMIC_ACQUIRE))return 0;
    uint32_t start=__atomic_load_n(&d->v3_restore_watchdog_ms,__ATOMIC_ACQUIRE),expected=0;
    uint32_t elapsed=now-start;
    if((int32_t)elapsed<2000 || !__atomic_compare_exchange_n(&d->v3_restore_watchdog_reported,&expected,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 0;
    int n=snprintf(out,cap,"[win32] display restore watchdog_ms=%u result=%d\n",elapsed,-ETIMEDOUT);
    return n>0 && (size_t)n<cap ? n : 0;
}
void desk_v3_lease_failed(struct desktop *d, int error)
{
    d->v3_lease_error=error;
    for (int k=0;k<DESK_CLIENTS;k++)
        if (d->clients[k].window_id==d->v3_lease_window) d->clients[k].v3_lease_wanted=0;
    desk_v3_revoke(d);
}
static void v3_configure_now(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i]; struct desk_box b=desk_content(c);
    struct ciuki_message m;
    unsigned scale=c->v3_scale ? c->v3_scale : 1;
    desk_v3_message(&m,DESK_CONFIGURE,32,0,c->v3_id,c->v3_generation);
    desk_put32(m.data+16,(unsigned)b.w/scale); desk_put32(m.data+20,(unsigned)b.h/scale);
    desk_put32(m.data+24,c->v3_scale); desk_put32(m.data+28,c->resize_serial);
    desk_put32(m.data+32,(uint32_t)b.x); desk_put32(m.data+36,(uint32_t)b.y);
    desk_put32(m.data+40,c->minimized ? (uint32_t)c->minimized : c->zoomed ? 3u : 0u); desk_put32(m.data+44,c->v3_style);
    desk_queue(d,i,&m);
    /* fx-w32resize: what was proposed last (its RESIZE is accepted while the
     * frame has gone on), and, inside a move/size loop, the step that waits
     * for the program's ACK. */
    c->v3_cfg_serial=c->resize_serial; c->v3_cfg_w=(unsigned)b.w/scale; c->v3_cfg_h=(unsigned)b.h/scale;
    c->v3_cfg_owed=0;
    if (c->v3_sizemove) { c->v3_cfg_inflight=c->resize_serial; c->sm_sent++; c->sm_sent_ns=d->now_ns; }
}
/* fx-w32resize: inside a Win32 window's move/size loop the program applies
 * one proposal at a time (Windows runs that loop in the program's own thread:
 * Wine 10.0 dlls/win32u/defwnd.c sys_command_size_move takes the next
 * WM_MOUSEMOVE only after the previous SetWindowPos returned, and the queue
 * holds only the latest pointer position). A proposal made while the last one
 * is unacknowledged waits, the newest replacing it (v3_cfg_owed); the ACK
 * sends it (v3_sizemove_ack). Before, every pointer motion queued one
 * CONFIGURE: a program needing 100-250 ms per WM_SIZE and repaint (WinRAR on
 * the T23, upd12v boot 86) had up to 128 stale sizes ahead of its input and
 * took clicks 27-34 s late. */
static void v3_configure(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i];
    if (c->v3_sizemove && c->v3_cfg_inflight) { c->v3_cfg_owed=1; c->sm_held++; return; }
    v3_configure_now(d,i);
}
static void v3_sizemove_ack(struct desktop *d, int i, uint32_t serial)
{
    struct desk_client *c=&d->clients[i];
    if (!c->v3_cfg_inflight || (int32_t)(serial-c->v3_cfg_inflight)<0 || (int32_t)(serial-c->v3_cfg_serial)>0) return;
    if (c->sm_sent_ns && d->now_ns>c->sm_sent_ns && d->now_ns-c->sm_sent_ns>c->sm_lag_max_ns) c->sm_lag_max_ns=d->now_ns-c->sm_sent_ns;
    c->v3_cfg_inflight=0; c->sm_acked++;
    if (c->v3_sizemove && c->v3_cfg_owed && c->window && !c->closing) v3_configure_now(d,i);
}
static int sizemove_window(const struct desk_client *c)
{
    return c->window && !c->closing && c->version==DESK_V3_VERSION && c->v3_win32_tid;
}
unsigned desk_wmsz_edge(unsigned edges)
{
    int l=!!(edges&DESK_EDGE_LEFT), r=!!(edges&DESK_EDGE_RIGHT);
    if (edges&DESK_EDGE_TOP) return l ? 4u : r ? 5u : 3u;
    if (edges&DESK_EDGE_BOTTOM) return l ? 7u : r ? 8u : 6u;
    return l ? 1u : r ? 2u : 0u;
}
void desk_sizemove_begin(struct desktop *d, int i, unsigned edge, unsigned flags)
{
    if (i<0 || i>=DESK_CLIENTS) return;
    struct desk_client *c=&d->clients[i];
    if (!sizemove_window(c) || c->v3_sizemove) return;
    if (d->v3_sizemove_slot && d->v3_sizemove_slot!=i+1) desk_sizemove_end(d,d->v3_sizemove_slot-1,0,0);
    d->v3_sizemove_slot=i+1;
    struct ciuki_message m;
    desk_v3_message(&m,DESK_V3_SIZEMOVE,12,0,c->v3_id,c->v3_generation);
    desk_put32(m.data+16,DESK_SIZEMOVE_BEGIN); desk_put32(m.data+20,edge);
    desk_put32(m.data+24,flags&(DESK_SIZEMOVE_FULL|DESK_SIZEMOVE_KEYBOARD));
    desk_queue(d,i,&m);
    c->v3_sizemove=1; c->v3_cfg_owed=0; c->v3_cfg_inflight=0;
    c->sm_edge=edge; c->sm_flags=flags&(DESK_SIZEMOVE_FULL|DESK_SIZEMOVE_KEYBOARD);
    c->sm_proposals=c->sm_sent=c->sm_held=c->sm_coalesced=c->sm_acked=c->sm_late_resizes=0;
    c->sm_begin_ns=d->now_ns; c->sm_sent_ns=0; c->sm_lag_max_ns=0;
}
/* A loop whose drag another path ended (focus change, input reset, a program
 * activating another window, the window going away) ends accepted. */
void desk_sizemove_sweep(struct desktop *d)
{
    int k=d->v3_sizemove_slot-1;
    if (k>=0 && k<DESK_CLIENTS && d->drag!=k) desk_sizemove_end(d,k,0,0);
}
void desk_sizemove_end(struct desktop *d, int i, int cancelled, int outline)
{
    if (i<0 || i>=DESK_CLIENTS) return;
    struct desk_client *c=&d->clients[i];
    if (d->v3_sizemove_slot==i+1) d->v3_sizemove_slot=0;
    if (!c->v3_sizemove) return;
    c->v3_sizemove=0;
    int owed=c->v3_cfg_owed;
    /* Full drag accepted: the last position, then END (Wine: the loop's last
     * SetWindowPos, then WM_EXITSIZEMOVE). With the outline, or cancelled,
     * END comes first and the caller's placement after it. */
    if (owed && !outline && !cancelled && sizemove_window(c)) v3_configure_now(d,i);
    c->v3_cfg_owed=0; c->v3_cfg_inflight=0;
    if (sizemove_window(c)) {
        struct ciuki_message m;
        desk_v3_message(&m,DESK_V3_SIZEMOVE,12,0,c->v3_id,c->v3_generation);
        desk_put32(m.data+16,DESK_SIZEMOVE_END); desk_put32(m.data+20,c->sm_edge);
        desk_put32(m.data+24,c->sm_flags|(cancelled ? DESK_SIZEMOVE_CANCELLED : 0u));
        desk_queue(d,i,&m);
    }
    /* The loop's record: how far the program followed (also in quiet boots);
     * a press on the title bar that moved nothing leaves none. */
    if (!c->sm_proposals && !cancelled && !outline) return;
    char line[240];
    uint64_t ms=d->now_ns>c->sm_begin_ns ? (d->now_ns-c->sm_begin_ns)/1000000ull : 0;
    int n=snprintf(line,sizeof(line),"[desktop] sizemove pid=%u window=%u kind=%s edge=%u full=%u keyboard=%u outcome=%s ms=%llu "
                   "proposals=%u sent=%u held=%u coalesced=%u acked=%u late_resizes=%u lag_max_ms=%llu",
                   (unsigned)c->pid,(unsigned)c->window_id,c->sm_edge ? "size" : "move",c->sm_edge,
                   !!(c->sm_flags&DESK_SIZEMOVE_FULL),!!(c->sm_flags&DESK_SIZEMOVE_KEYBOARD),cancelled ? "cancelled" : "accepted",
                   (unsigned long long)ms,c->sm_proposals,c->sm_sent,c->sm_held,c->sm_coalesced,c->sm_acked,c->sm_late_resizes,
                   (unsigned long long)(c->sm_lag_max_ns/1000000ull));
    if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
}
/* The track limits a window asked for (WM_GETMINMAXINFO) on top of the scale. */
static void v3_apply_limits(struct desk_client *c)
{
    unsigned s=c->v3_scale ? c->v3_scale : 1;
    c->min_width=(c->v3_limits[0] ? c->v3_limits[0] : 1)*s; c->min_height=(c->v3_limits[1] ? c->v3_limits[1] : 1)*s;
    c->max_width=(c->v3_limits[2] ? c->v3_limits[2] : 2048)*s; c->max_height=(c->v3_limits[3] ? c->v3_limits[3] : 2048)*s;
    c->step_width=c->step_height=s;
}
static void v3_place(struct desktop *d, int i, const struct desk_packet *p)
{
    struct desk_client *c=&d->clients[i];
    desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
    c->v3_style=desk_web_client(c) ? DESK_V3_POPUP|DESK_V3_DESKTOP : p->style&~DESK_V3_DESKTOP; c->v3_scale=p->scale;
    c->resizable=(c->v3_style&3)==DESK_V3_OVERLAPPED && !(c->v3_style&DESK_V3_FIXED);   /* WS_THICKFRAME (lead 2026-12-10) */
    v3_apply_limits(c);
    unsigned w=p->width*p->scale, h=p->height*p->scale;
    int pb=desk_popup_border(c->v3_style); /* fx-bc-w32q round 6: a captionless frame around the content */
    struct desk_box frame=(c->v3_style&3)==DESK_V3_POPUP ? (struct desk_box){p->x,p->y,(int)w+2*pb,(int)h+2*pb} : desk_frame(w,h,p->x,p->y);
    /* Windows keeps the maximised state through minimising and hiding; only
     * the normal state (0) restores the window to its previous place. */
    if (c->zoomed && p->flags==0) { c->zoomed=0; frame=c->restore; }
    else if (c->zoomed) frame=c->frame;
    /* fx-deskmotion2: an owned Win32 dialog that unrolled rolls back up
     * into its owner's title bar when it is hidden (EndDialog hides it
     * before DestroyWindow), as a native owned dialog does when it closes. */
    if (p->flags==2 && !c->minimized && c->animated && c->owner_id) { desk_animate_close(d,i); c->animated=0; }
    /* fx-alttab: a state the program chose itself ends the deactivation's
     * claim to restore the window (an echo of the same state keeps it). */
    if ((p->flags==3 ? 0 : (int)p->flags)!=c->minimized) c->v3_lease_minimized=0;
    /* fx-followups1: a tooltip hidden fades out (its pixels are still in the RAM frame). */
    if ((p->flags==1 || p->flags==2) && !c->minimized) desk_tip_out(d,i);
    c->frame=frame;
    c->minimized=p->flags==3 ? 0 : (int)p->flags; c->resize_serial++; if (!c->resize_serial) c->resize_serial++;
    /* Hiding the capture window ends its capture, not the foreground
     * input's shared ClipCursor/nonexclusive relative state. Keep its owner
     * for subsequent release notifications; uncaptured routing uses focus. */
    if (c->minimized && d->v3_pointer_window==i+1) {
        unsigned kept=0;
        int f=d->focus;
        /* PLACE activates the successor below. Preserve this input until
         * that transition decides whether the new foreground shares it. */
        if (f>=0 && d->clients[f].window && !d->clients[f].closing &&
            (f==i || !d->clients[f].minimized) && desk_pointer_input_foreground(d,i) &&
            !(c->v3_pointer&DESK_V3_HIDDEN))
            kept=c->v3_pointer&(DESK_V3_CLIP|DESK_V3_RELATIVE);
        if (!kept) desk_v3_pointer_release(d);
        else {
            struct ciuki_message state;
            c->v3_pointer=kept;
            desk_v3_message(&state,DESK_V3_POINTER_STATE,4,0,c->v3_id,c->v3_generation);
            desk_put32(state.data+16,kept);desk_queue(d,i,&state);
            d->cursor_dirty=1;
        }
    }
    if (c->minimized==2) {
        c->ping_pending=c->ping_queued=0; c->next_ping_ns=d->now_ns+1000000000ull;
        c->v3_busy_mark=0;
        if (c->unresponsive) { c->unresponsive=0; unresponsive_record(d,c,0,"hidden"); }
    }
    if (p->flags==3 && !c->zoomed && c->resizable && !c->collapsed && !c->internal && desk_modal_target(d,i)==i) {
        c->restore=c->frame; c->zoomed=1;
        desk_resize(d,i,desk_work_area(d));
    }
    desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
    v3_configure_now(d,i); desk_v3_restack(d);   /* fx-w32resize: the PLACE's own answer is never held */
    /* fx-deskmotion2: an owned Win32 dialog (an overlapped window with an
     * owner: DialogBox, MessageBox, property sheets) unrolls like a sheet from
     * its owner's title bar each time it appears (created visible, or
     * ShowWindow after a hidden creation), as the native owned dialogs do
     * (CREATE_WINDOW owned_sub). Tool windows and popups appear at once. */
    if (c->minimized) c->v3_shown=0;
    else if (!c->v3_shown) {
        c->v3_shown=1;
        if (c->v3_style&DESK_V3_TIP) desk_tip_in(d,i);   /* fx-followups1 */
        if (c->owner_id && (c->v3_style&3)==DESK_V3_OVERLAPPED && window_by_id(d,c->owner_id)>=0) desk_animate_open(d,i);
    }
}
int desk_v3_dialog_accept(struct desktop *d)
{
    int result=0;
    if (d->v3_dialog_kind==1) result=d->v3_fault_close ? d->v3_fault_close(d->v3_dialog_pid) : d->terminate ? d->terminate(d->v3_dialog_pid,SIGKILL) : -ENOSYS;
    else if (d->v3_dialog_kind==2) result=d->v3_restart ? d->v3_restart(d,d->v3_dialog_pid,d->v3_restart_flags) : -ENOSYS;
    else if (d->v3_dialog_kind==DESK_DIALOG_DISPLAY_RECOVERY) result=desk_display_retry(d);
    else if (d->v3_dialog_kind==DESK_DIALOG_HARD_ERROR) desk_hard_error_answer(d,1);   /* fx-peimage round 2: Retry */
    d->v3_dialog_kind=0; d->v3_dialog_pid=0;
    return result;
}
#include <ciuki/w32_diagnostics.h>
#include "fault_text.h"
void desk_hard_error_answer(struct desktop *d,int retry)
{
    if(d->v3_dialog_kind!=DESK_DIALOG_HARD_ERROR)return;
    int e=d->v3_hard_error ? d->v3_hard_error(d->v3_restart_flags,retry?W32_HARD_ERROR_RETRY:W32_HARD_ERROR_CANCEL) : -ENOSYS;
    fprintf(stderr,"[desktop] hard-error id=%u response=%s error=%d\n",d->v3_restart_flags,retry?"retry":"cancel",e);
    d->v3_dialog_kind=0; d->v3_dialog_pid=0;
}
/* fx-peimage round 2: the system's "insert the disk" prompt, worded as
 * Windows words it: NT's {No Disk} / {Wrong Volume} hard errors (MS-ERREF
 * 0xC0000013 "There is no disk in the drive. Insert a disk into drive %hs.",
 * 0xC0000012 "The wrong volume is in the drive. Insert volume %hs into drive
 * %hs."), the caption "<program> - No Disk", and Windows 95's volume
 * tracking naming the disk by its serial number (KB Q129973). */
static void hard_error_dialog(struct desktop *d,const struct ciuki_w32_fault *f)
{
    char title[96],disk[128],text[320];
    unsigned drive='A'+f->offset%26,high=f->valid>>16,low=f->valid&0xffffu;
    int wrong=f->code==W32_HARD_ERROR_WRONG_VOLUME;
    if(f->module[0]&&f->registers[0])snprintf(disk,sizeof(disk),_("the disk labeled %.33s (serial number %04X-%04X)"),f->module,high,low);
    else if(f->registers[0])snprintf(disk,sizeof(disk),_("the disk with serial number %04X-%04X"),high,low);
    else if(f->module[0])snprintf(disk,sizeof(disk),_("the disk labeled %.33s"),f->module);
    else snprintf(disk,sizeof(disk),"%s",_("the original disk"));
    if(wrong){
        snprintf(title,sizeof(title),_("%.40s - Wrong Volume"),f->exe);
        snprintf(text,sizeof(text),_("The wrong disk is in drive %c:.\nInsert %s into drive %c:, then click Retry."),drive,disk,drive);
    }else{
        snprintf(title,sizeof(title),_("%.40s - No Disk"),f->exe);
        snprintf(text,sizeof(text),_("There is no disk in drive %c:.\nInsert %s into drive %c:, then click Retry."),drive,disk,drive);
    }
    desk_shell_notice_dialog(d,title,text,DU_DLG_ICON_WARNING,DESK_DIALOG_HARD_ERROR,f->pid,f->eip,NULL);
}
void desk_w32_fault_dialog(struct desktop *d,const struct ciuki_w32_fault *f)
{
    char text[320], details[640]={0};
    if(f->kind==W32_REPORT_HARD_ERROR){hard_error_dialog(d,f);return;}
    if(f->kind==W32_REPORT_CRASH){
        snprintf(text,sizeof(text),_("%.63s has performed an illegal operation and will be shut down."),f->exe);
        int n=snprintf(details,sizeof(details),
            "Exception: %08x\nModule: %.63s + %08x\nEIP: %08x\nEAX: %08x  EBX: %08x  ECX: %08x\nEDX: %08x  ESI: %08x  EDI: %08x\nEBP: %08x  ESP: %08x  EFLAGS: %08x\nStack:",   /* l10n-ignore: register dump */
            f->code,f->module,f->offset,f->eip,f->registers[0],f->registers[1],f->registers[2],f->registers[3],f->registers[4],f->registers[5],f->registers[6],f->registers[7],f->registers[8]);
        for(unsigned i=0;i<8&&n>0&&(unsigned)n<sizeof(details);i++){
            int k=f->valid&(1u<<i)?snprintf(details+n,sizeof(details)-(unsigned)n,"%s%08x",i%4?" ":"\n",f->stack[i]):
                snprintf(details+n,sizeof(details)-(unsigned)n,"%s????????",i%4?" ":"\n");n+=k;
        }
        desk_shell_notice_dialog(d,_("Windows program error"),text,DU_DLG_ICON_ERROR,1,f->pid,DESK_FAULT_HELD,details);return;
    }
    if(f->kind==W32_REPORT_WIN16_FAULT){
        /* f5-19b: a 16-bit Windows program; Windows 3.1/9x wording, 16-bit registers in Details. */
        snprintf(text,sizeof(text),_("%.63s has performed an illegal operation and will be shut down."),f->exe);
        if(desk_win16_fault_text(f,details,sizeof(details))<0)snprintf(details,sizeof(details),"%s",_("Details are not available."));
        desk_shell_notice_dialog(d,_("Windows program error"),text,DU_DLG_ICON_ERROR,1,f->pid,0,details);return;
    }
    if(f->kind==W32_REPORT_NATIVE_FAULT){
        /* G13: Windows 9x wording for a native program's fault; the program is already shut down. */
        char title[64];snprintf(title,sizeof(title),"%.40s",f->exe);
        if(desk_native_fault_text(f,details,sizeof(details))<0)snprintf(details,sizeof(details),"%s",_("Details are not available."));
        desk_shell_notice_dialog(d,title,_("This program has performed an illegal operation and will be shut down.\n\nIf the problem persists, contact the program vendor."),DU_DLG_ICON_ERROR,1,f->pid,0,details);return;
    }
    switch(f->code){
    case W32_REFUSE_MSI:snprintf(text,sizeof(text),"%s",_("This program uses Windows Installer, which CiukiOS does not support."));break;
    case W32_REFUSE_DRIVER:snprintf(text,sizeof(text),"%s",_("This program requires a Windows device driver, which CiukiOS does not support."));break;
    case W32_REFUSE_RUNTIME:snprintf(text,sizeof(text),"%s",_("This program requires a runtime which CiukiOS does not support."));break;
    case W32_REFUSE_MISSING_DLL:snprintf(text,sizeof(text),_("The dynamic link library %.63s could not be found in the specified path."),f->module);break;
    case W32_REFUSE_EXPORT:snprintf(text,sizeof(text),_("The %.63s file is linked to missing export %.63s."),f->exe,f->module);break;
    case W32_REFUSE_SERVER:snprintf(text,sizeof(text),"%s",_("The Windows program server is not available. Please try again."));break;
    /* fx-win16beta: the kernel refuses a 16-bit Windows (NE) program only when
     * its Win16 group cannot be created: error 8 when the group table or the
     * 16-bit arena is exhausted (Windows 98's "not enough memory" wording),
     * 193 when the image's Win16 host (win16host.exe) is
     * missing from the installation, 31 (review r1 F8) for any other
     * failure to create the group. */
    case W32_REFUSE_WIN16:
        if(f->offset==8)snprintf(text,sizeof(text),_("There is not enough memory to run %.63s. Quit one or more programs, and then try again."),f->exe);
        else if(f->offset==31)snprintf(text,sizeof(text),_("%.63s cannot be started: its 16-bit Windows environment could not be created."),f->exe);
        else snprintf(text,sizeof(text),_("%.63s is a 16-bit Windows program, but the CiukiOS 16-bit Windows support files are missing. Run CiukiOS Setup again to repair the installation."),f->exe);
        break;
    default:snprintf(text,sizeof(text),_("%.63s is not a valid Win32 application."),f->exe);break;
    }
    desk_shell_notice_dialog(d,_("Error Starting Program"),text,DU_DLG_ICON_ERROR,3,f->pid,0,NULL);
}
static int v3_order(struct desktop *d, int peer, int i, const struct desk_packet *p)
{
    struct desk_client *c=&d->clients[i];
    int after=-1, owner=-1;
    if ((p->flags&DESK_V3_ORDER_Z) && p->index && p->index<DESK_V3_ORDER_NOTOPMOST) {
        after=v3_find(d,peer,p->index,p->serial);
        if (after<0) return -ENOENT;
        if (after==i) return -EINVAL;
    }
    if ((p->flags&DESK_V3_ORDER_OWNER) && p->owner) {
        owner=v3_find(d,peer,p->owner,p->owner_generation);
        if (owner<0) return -ENOENT;
        for (int k=owner, n=0;k>=0 && n<DESK_CLIENTS;n++) {
            if (k==i) return -EINVAL;
            unsigned id=d->clients[k].owner_id; k=-1;
            for (int j=0;id && j<DESK_CLIENTS;j++) if (d->clients[j].window_id==id) { k=j; break; }
        }
    }
    if ((p->flags&DESK_V3_ORDER_OWNER) && owner<0 && (c->v3_style&DESK_V3_MODAL)) return -EINVAL;
    if (p->flags&DESK_V3_ORDER_OWNER) c->owner_id=owner<0 ? 0 : d->clients[owner].window_id;
    if (p->flags&DESK_V3_ORDER_Z) {
        if (p->index==DESK_V3_ORDER_TOPMOST) c->v3_style|=DESK_V3_TOPMOST;
        else if (p->index==DESK_V3_ORDER_BOTTOM || p->index==DESK_V3_ORDER_NOTOPMOST ||
                 (after>=0 && !(d->clients[after].v3_style&DESK_V3_TOPMOST))) {
            c->v3_style&=~DESK_V3_TOPMOST;
            /* SetWindowPos: a window made non-topmost takes its owners and its
             * owned windows out of the topmost band (a topmost owner cannot
             * own a non-topmost window). */
            unsigned id=c->owner_id;
            for (int n=0;id && n<DESK_CLIENTS;n++) {
                int k=-1;for (int j=0;j<DESK_CLIENTS;j++) if (d->clients[j].window_id==id) { k=j;break; }
                if (k<0) break;
                d->clients[k].v3_style&=~DESK_V3_TOPMOST;id=d->clients[k].owner_id;
            }
            for (int k=0;k<DESK_CLIENTS;k++) {
                unsigned up=d->clients[k].window ? d->clients[k].owner_id : 0;
                for (int n=0;up && n<DESK_CLIENTS;n++) {
                    if (up==c->window_id) { d->clients[k].v3_style&=~DESK_V3_TOPMOST; break; }
                    int j=-1;for (int q=0;q<DESK_CLIENTS;q++) if (d->clients[q].window_id==up) { j=q;break; }
                    up=j<0 ? 0 : d->clients[j].owner_id;
                }
            }
        } else if (after>=0) c->v3_style|=d->clients[after].v3_style&DESK_V3_TOPMOST;
        int list[DESK_CLIENTS], n=0;
        for (int k=0;k<DESK_CLIENTS;k++) if (k!=i && d->clients[k].window) {
            int at=n++;
            while (at && d->clients[list[at-1]].order>d->clients[k].order) { list[at]=list[at-1];at--; }
            list[at]=k;
        }
        int at=n;
        if (p->index==DESK_V3_ORDER_BOTTOM) at=0;
        else if (after>=0) { for (at=0;at<n && list[at]!=after;at++); }
        memmove(list+at+1,list+at,(size_t)(n-at)*sizeof(*list));list[at]=i;n++;
        for (int k=0;k<n;k++) d->clients[list[k]].order=++d->order;
    }
    /* Propagate the owner's band through every owned descendant. */
    for (int pass=0;pass<DESK_CLIENTS;pass++) for (int k=0;k<DESK_CLIENTS;k++) {
        struct desk_client *w=&d->clients[k];
        for (int j=0;w->window && w->owner_id && j<DESK_CLIENTS;j++)
            if (d->clients[j].window_id==w->owner_id && (d->clients[j].v3_style&DESK_V3_TOPMOST)) w->v3_style|=DESK_V3_TOPMOST;
    }
    desk_v3_restack(d);
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    return 0;
}
static void input_state(struct desktop *d, int i, uint32_t request)
{
    _Static_assert(2u*DESK_APPEARANCE_PARTS*DESK_APPEARANCE_PART_BYTES==AP_HEX_BYTES,"appearance wire extent");
    struct desk_client *c=&d->clients[i];
    struct ciuki_message m;
    unsigned offset=c->version==DESK_V3_VERSION ? 16 : 4;
    struct desk_client *peer=c->v3_peer ? &d->clients[c->v3_peer-1] : c;
    int appearance=offset==16 && peer->v3_appearance;
    unsigned values=offset==16 && peer->v3_input_mouse ? DESK_INPUT_VALUES :
        offset==16 && peer->v3_input_access ? DESK_INPUT_V2_VALUES : DESK_INPUT_LEGACY_VALUES;
    /* fx-mouseaccel: 37 values plus appearance exceed the 256-byte channel.
     * Send a complete plain snapshot first, then the existing 34-value parts. */
    if(appearance && values==DESK_INPUT_VALUES) {
        peer->v3_appearance=0; input_state(d,i,request); peer->v3_appearance=1;
        values=DESK_INPUT_V2_VALUES;
    }
    desk_message(&m,DESK_INPUT_STATE,offset+values*4+8+(appearance ? 8+DESK_APPEARANCE_PART_BYTES : 0));
    if(offset==16) {
        m.data[0]=DESK_V3_VERSION;desk_put32(m.data+4,request);
        desk_put32(m.data+8,c->v3_id);desk_put32(m.data+12,c->v3_generation);
    }
    for(unsigned k=1;k<=values;k++)desk_put32(m.data+offset+(k-1)*4,
        k==DESK_INPUT_LAYOUT ? (unsigned)d->sh.cfg.keyboard_default : (unsigned)*cfg_input_field(&d->sh.cfg,k));
    desk_put32(m.data+offset+values*4,d->input_change_key);
    desk_put32(m.data+offset+values*4+4,d->input_change_flags);
    if(c->window) {
        desk_put32(m.data+offset,desk_layout_for(d,i));
    }
    if(c->v3_win32_tid) {
        desk_put32(m.data+offset+values*4+4,d->input_change_flags|DESK_INPUT_THREAD_LAYOUT);
    }
    if(appearance) {
        /* Four bounded packets fit the 256-byte channel. A serial prevents
         * mixed revisions if a nested USER callback refreshes preferences. */
        static uint32_t serial;
        if(!++serial) ++serial;
        char encoded[AP_HEX_BYTES+1]={0};
        /* fx-syscolor: always the active scheme, the skin's own included (a fresh profile has no saved
         * appearance, and USER then answered Windows Standard): theme.c desk_win32_appearance. */
        static struct appearance win32;   /* the desktop is one thread; keep the frame small */
        int skin=cfg_win32_appearance(&d->sh.cfg,&win32,0);
        ap_encode(&win32,encoded);
        unsigned at=offset+values*4+8;
        /* fx-xprocwin round 4: whether the record's caption is the skin's band (protocol.h). */
        if(skin) desk_put32(m.data+offset+values*4+4,desk_get32(m.data+offset+values*4+4)|DESK_INPUT_SKIN_CAPTION);
        for(unsigned part=0;part<DESK_APPEARANCE_PARTS;part++) {
            desk_put32(m.data+at,serial);desk_put32(m.data+at+4,part);
            for(unsigned k=0;k<DESK_APPEARANCE_PART_BYTES;k++) {
                uint32_t value=0;
                if(encoded[0]) ap_unhex(encoded+2*(part*DESK_APPEARANCE_PART_BYTES+k),2,&value);
                m.data[at+8+k]=(uint8_t)value;
            }
            desk_queue(d,i,&m);
        }
    } else desk_queue(d,i,&m);
}
void desk_preferences_persistent(const struct desktop *d,struct ciuki_settings *out)
{
    *out=d->sh.cfg;
    for(unsigned k=1;k<=DESK_INPUT_VALUES;k++)if(d->input_volatile_mask&(UINT64_C(1)<<(k-1)))
        *cfg_input_field(out,k)=(int)d->input_saved[k-1];
    out->keyboard=out->keyboard_default;
    desk_spi_durable_view(d,&out->appearance,&out->appearance_set,&out->desktop_color);   /* fx-xprocwin round 5 */
}
void desk_spi_durable_view(const struct desktop *d,struct appearance *a,int *set,uint32_t *colour)
{
    const struct desk_spi_durable *k=&d->spi_durable;
    *a=k->active ? k->appearance : d->sh.cfg.appearance;
    *set=k->active ? k->appearance_set : d->sh.cfg.appearance_set;
    *colour=k->active ? k->desktop_color : d->sh.cfg.desktop_color;
}
void desk_spi_durable_end(struct desktop *d) { d->spi_durable.active=0; }
unsigned desk_layout_for(const struct desktop *d,int i)
{
    unsigned v=i>=0 ? d->clients[i].input_layout : d->layout_shell;
    if(!v && i>=0 && d->clients[i].v3_win32_tid)for(int k=0;k<DESK_CLIENTS;k++)
        if(d->clients[k].pid==d->clients[i].pid && d->clients[k].v3_win32_tid==d->clients[i].v3_win32_tid && d->clients[k].input_layout) {
            v=d->clients[k].input_layout;break;
        }
    if(v && v<=CFG_KEYS_COUNT && (d->sh.cfg.keyboard_mask&(1u<<(v-1))))return v-1;
    return (unsigned)d->sh.cfg.keyboard_default;
}
void desk_layout_select(struct desktop *d,int i,unsigned layout)
{
    if(layout>=CFG_KEYS_COUNT || !(d->sh.cfg.keyboard_mask&(1u<<layout)))return;
    if(i<0)d->layout_shell=layout+1;
    else {
        struct desk_client *c=&d->clients[i];
        c->input_layout=layout+1;
        if(c->v3_win32_tid)for(int k=0;k<DESK_CLIENTS;k++)
            if(d->clients[k].pid==c->pid && d->clients[k].v3_win32_tid==c->v3_win32_tid)
                d->clients[k].input_layout=layout+1;
    }
    d->sh.cfg.keyboard=(int)desk_layout_for(d,d->focus);
    desk_preferences_changed(d);
    /* The connection snapshot carries the default. USER needs one window
     * identity to update the selected GUI thread and all its windows. */
    if(i>=0 && d->clients[i].version==DESK_V3_VERSION && d->clients[i].v3_win32_tid)
        input_state(d,i,0);
}
void desk_layout_reload(struct desktop *d,int previous_default)
{
    desk_layout_cancel(d);
    if(previous_default!=d->sh.cfg.keyboard_default) {
        d->layout_shell=0;
        for(int i=0;i<DESK_CLIENTS;i++)d->clients[i].input_layout=0;
    }
    d->sh.cfg.keyboard=(int)desk_layout_for(d,d->focus);
}
void desk_preferences_changed(struct desktop *d)
{
    desk_pointer_reload(d);
    d->text_dead=0;
    d->shell_caret_hidden=0;d->shell_caret_next=0;
    d->cursor_dirty=1;
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    for(int i=0;i<DESK_CLIENTS;i++)if(d->clients[i].hello && (d->clients[i].version==DESK_V3_VERSION ?
        !d->clients[i].v3_peer : d->clients[i].window)) input_state(d,i,0);
}
/* fx-sshchk round 5: WM_SETTINGCHANGE. A shared setting changed (Files'
 * Folder Options wrote HKCU\...\Explorer\Advanced): the desktop applies it
 * to its own views (the desktop icons re-read their Folder Options at the
 * next poll) and tells every program, native windows (libdeskui
 * du_setting_generation) and Win32 processes (USER32 posts WM_SETTINGCHANGE
 * "ShellState" to its top-level windows), as Windows broadcasts the message
 * to all top-level windows (learn.microsoft.com/windows/win32/winmsg/
 * wm-settingchange; ReactOS SHGetSetSettings sends it after the write). */
/* One SETTING_CHANGED(SHELLSTATE) to client k (-1: every program). notify:
 * a change, also to Win32 processes (USER32 posts WM_SETTINGCHANGE) unless
 * native_only; otherwise the current value for native windows only.
 * fx-sshchk round 6: native_only when a Win32 program broadcast the
 * change itself (its USER32 already sent WM_SETTINGCHANGE to every Win32
 * top-level window, HWND_BROADCAST), so no Win32 window hears it twice. */
static void shell_state_send(struct desktop *d, int target, int notify, int native_only)
{
    for (int k=target<0 ? 0 : target;k<(target<0 ? DESK_CLIENTS : target+1);k++) {
        struct desk_client *c=&d->clients[k];
        struct ciuki_message event;
        if (!c->hello || c->channel<0) continue;
        if (c->version==DESK_V3_VERSION) {
            if (c->v3_peer || !notify || native_only) continue;
            desk_v3_message(&event,DESK_SETTING_CHANGED,12,0,0,0);
            desk_put32(event.data+16,DESK_SETTING_SHELLSTATE); desk_put32(event.data+20,DESK_SETTING_NOTIFY);
            desk_put32(event.data+24,d->shell_state);
        } else {
            /* libdeskui windows (resize minor); owned dialogs share their owner's process */
            if (c->version!=DESK_SHELL_VERSION || c->minor!=DESK_RESIZE_MINOR || !c->window || c->owned_sub) continue;
            desk_message(&event,DESK_SETTING_CHANGED,16);
            desk_put32(event.data+4,DESK_SETTING_SHELLSTATE); desk_put32(event.data+8,notify ? DESK_SETTING_NOTIFY : 0u);
            desk_put32(event.data+12,d->shell_state);
        }
        desk_queue(d,k,&event);
    }
}
/* announce: DESK_ANNOUNCE_ALL from a native writer (Files' Folder Options),
 * DESK_ANNOUNCE_NATIVE from a Win32 program's broadcast (USER32 forwarded
 * its WM_SETTINGCHANGE, fx-sshchk round 6); both pending: every program. */
#define DESK_ANNOUNCE_ALL 1
#define DESK_ANNOUNCE_NATIVE 2
/* fx-sshchk round 7: SETTING_CHANGED(section, NOTIFY, value) for the other
 * WM_SETTINGCHANGE topics: to every native window, and to every Win32
 * process (USER32 sends the topic to its top-level windows) unless
 * native_only, when a Win32 program broadcast it itself. */
void desk_setting_announce(struct desktop *d, unsigned section, uint32_t value, int native_only)
{
    if (section<=DESK_SETTING_SHELLSTATE || section>DESK_SETTING_LAST || !desk_setting_value_valid(section,value)) return;
    for (int k=0;k<DESK_CLIENTS;k++) {
        struct desk_client *c=&d->clients[k];
        struct ciuki_message event;
        if (!c->hello || c->channel<0) continue;
        if (c->version==DESK_V3_VERSION) {
            if (c->v3_peer || native_only) continue;
            desk_v3_message(&event,DESK_SETTING_CHANGED,12,0,0,0);
            desk_put32(event.data+16,section); desk_put32(event.data+20,DESK_SETTING_NOTIFY); desk_put32(event.data+24,value);
        } else {
            if (c->version!=DESK_SHELL_VERSION || c->minor!=DESK_RESIZE_MINOR || !c->window || c->owned_sub) continue;
            desk_message(&event,DESK_SETTING_CHANGED,16);
            desk_put32(event.data+4,section); desk_put32(event.data+8,DESK_SETTING_NOTIFY); desk_put32(event.data+12,value);
        }
        desk_queue(d,k,&event);
    }
}
/* The SystemParametersInfo actions whose values live in the appearance
 * record the desktop keeps in desktop.cfg (fx-xprocwin round 5: a Win32
 * program's write reaches it through DESK_APPEARANCE_SPI, a native writer's
 * through the file): non-client, icon and minimized metrics, the icon title font,
 * the border, the icon spacing and wrap, drag full windows, high contrast,
 * the animation, font smoothing and menu animation settings. */
static int spi_appearance(uint32_t action)
{
    switch (action) {
    case 6: case 13: case 24: case 26: case 34: case 37: case 42: case 44: case 46:
    case 67: case 73: case 75: case 0x1003: return 1;
    default: return 0;
    }
}
static void setting_changed(struct desktop *d, unsigned section, uint32_t value, int announce)
{
    if (section!=DESK_SETTING_SHELLSTATE) {
        /* fx-sshchk round 7: a Win32 program's broadcast. The desktop re-reads what it keeps for the topic
         * (the appearance a program's SystemParametersInfo or Display applet wrote to desktop.cfg: the
         * theme poll, at once) and repaints the clock for "intl" (its resident regional formats are the
         * store, which SetLocaleInfo changes through DESK_REGIONAL); the native windows hear the topic. */
        if (section==DESK_SETTING_METRICS || section==DESK_SETTING_COLORS || (section==DESK_SETTING_SPI && spi_appearance(value)))
            d->theme_reread=1;
        if (section==DESK_SETTING_INTL) desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
        desk_setting_announce(d,section,value,announce==DESK_ANNOUNCE_NATIVE);
        return;
    }
    d->shell_state_announce|=announce;
    if (!desk_folder_view_changed(d)) {   /* no folder poll to re-read them */
        int pending=d->shell_state_announce; d->shell_state_announce=0;
        shell_state_send(d,-1,1,!(pending&DESK_ANNOUNCE_ALL));
    }
}
void desk_setting_changed(struct desktop *d, unsigned section) { setting_changed(d,section,0,DESK_ANNOUNCE_ALL); }
/* The folder poll read the Folder Options (values | DESK_SHELLSTATE_KNOWN):
 * the first reading goes to the open native windows; a later different one
 * is a change, announced to every program. */
void desk_shell_state_read(struct desktop *d, uint32_t values)
{
    uint32_t old=d->shell_state; int announce=d->shell_state_announce;
    d->shell_state=values; d->shell_state_announce=0;
    if (values==old) return;
    if ((values ^ old) & DESK_SHELLSTATE_PLAIN_NTFS)
        desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    if (old&DESK_SHELLSTATE_KNOWN || announce) shell_state_send(d,-1,1,announce==DESK_ANNOUNCE_NATIVE);
    else shell_state_send(d,-1,0,0);
}
/* fx-gap61 w32r3: a Win32 program's SetLocaleInfo (DESK_REGIONAL). The value is checked, applied to the
 * resident settings and saved by the desktop that owns the profile's desktop.cfg, so no later save reverts
 * it; every v3 connection then hears DESK_REGIONAL_CHANGED (WM_SETTINGCHANGE "intl" in USER32). */
_Static_assert(DESK_REGIONAL_FIELDS==REG_FIELDS,"regional protocol fields");
static int regional_setting(struct desktop *d, const struct desk_packet *p)
{
    if(!d->shell || d->sh.gate || d->power.state || p->index>=REG_FIELDS) return -EPERM;
    struct regional trial=d->sh.cfg.regional;
    if(!reg_valid(p->index,p->title)) return -EINVAL;
    reg_copy(trial.value[p->index],p->title);
    if(!reg_consistent(&trial)) return -EINVAL;
    d->sh.cfg.regional=trial;
    d->sh.want_save=1;
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);   /* the clock's date picture */
    for(int k=0;k<DESK_CLIENTS;k++) {
        struct desk_client *c=&d->clients[k];
        if(!c->hello || c->version!=DESK_V3_VERSION || c->v3_peer) continue;
        struct ciuki_message event;
        desk_v3_message(&event,DESK_REGIONAL_CHANGED,4,0,0,0);
        desk_put32(event.data+16,p->index);
        desk_queue(d,k,&event);
    }
    desk_setting_announce(d,DESK_SETTING_INTL,0,1);   /* fx-sshchk round 7: the native windows hear "intl" too */
    return 0;
}
/* fx-sshchk round 8: a Win32 program's SetSysColors (DESK_SYSCOLORS). Windows applies it to the whole
 * session and sends WM_SYSCOLORCHANGE to all windows, without saving it (Microsoft Learn, SetSysColors;
 * Wine 10.0 NtUserSetSysColors writes the volatile key): the desktop keeps the overlay in memory only
 * (desk_preferences_persistent never sees it), draws with it, tells the native windows (COLORS, as for a
 * broadcast WM_SYSCOLORCHANGE) and sends it to every v3 connection (desk_theme_changed), whose USER32
 * notifies its top-level windows. */
static int syscolors_set(struct desktop *d, const struct desk_packet *p)
{
    if(!d->shell || d->sh.gate || d->power.state) return -EPERM;
    desk_syscolors_check(d);   /* a durable change since the last call ends the old overlay first */
    uint32_t mask=(d->syscolor_mask|p->flags)&~p->index;
    for(unsigned k=0;k<DESK_SYSCOLORS_COUNT;k++) {
        if(p->flags&(1u<<k)) d->syscolor[k]=p->input_settings[k];
        else if(!(mask&(1u<<k))) d->syscolor[k]=0;
    }
    if(!d->syscolor_mask) desk_syscolors_base(d,&d->syscolor_base);   /* the durable state the overlay is made on */
    d->syscolor_mask=mask; d->syscolor_announce=1;
    if (desk_theme_use(cfg_effective_theme(&d->sh.cfg))) desk_theme_use(DESK_THEME_DEFAULT);
    desk_appearance_use(d);
    desk_theme_changed(d);   /* repaint; the overlay to every Win32 process */
    d->sh.wall_valid=0;      /* COLOR_DESKTOP */
    desk_setting_announce(d,DESK_SETTING_COLORS,0,1);
    return 0;
}
/* fx-gap61 w32r4: RegisterHotKey/UnregisterHotKey of a Win32 program (DESK_HOTKEY, protocol.h), after
 * Wine 10.0 server/queue.c register_hotkey and unregister_hotkey: one table for the whole desktop, a key
 * and modifier set held by any registration is refused, the same window, id and thread replace theirs. */
static int win32_hotkey(struct desktop *d, int anchor, const struct desk_packet *p)
{
    uint32_t window=p->index, id=p->values[0], modifiers=p->values[1], vk=p->values[2], tid=p->count;
    int owner=anchor+1, mine=-1, free_slot=-1;
    for (unsigned k=0;k<DESK_HOTKEYS;k++) {
        struct desk_win32_hotkey *h=&d->win32_hotkeys[k];
        if (!h->anchor) { if (free_slot<0) free_slot=(int)k; continue; }
        if (p->flags && h->vk==vk && (h->modifiers&15u)==(modifiers&15u)) return -EEXIST;
        if (h->anchor==owner && h->window==window && h->id==id && h->tid==tid) mine=(int)k;
    }
    if (!p->flags) {
        if (mine<0) return -ENOENT;
        memset(&d->win32_hotkeys[mine],0,sizeof(d->win32_hotkeys[mine]));
        return 0;
    }
    if (mine<0 && free_slot<0) return -ENOMEM;
    struct desk_win32_hotkey *h=&d->win32_hotkeys[mine>=0 ? mine : free_slot];
    *h=(struct desk_win32_hotkey){owner,window,id,modifiers,vk,tid};
    return 0;
}
/* The hot key of a key press: the event goes to the registering connection instead of keyboard input. */
int desk_win32_hotkey_key(struct desktop *d, unsigned vk, unsigned modifiers, int repeat)
{
    for (unsigned k=0;k<DESK_HOTKEYS;k++) {
        struct desk_win32_hotkey *h=&d->win32_hotkeys[k];
        if (!h->anchor || h->vk!=vk || (h->modifiers&15u)!=modifiers) continue;
        if (repeat && (h->modifiers&0x4000u)) return 1; /* MOD_NOREPEAT */
        struct ciuki_message event;
        desk_v3_message(&event,DESK_HOTKEY_PRESSED,16,0,0,0);
        desk_put32(event.data+16,h->window); desk_put32(event.data+20,h->id);
        desk_put32(event.data+24,modifiers|(vk<<16)); desk_put32(event.data+28,h->tid);
        desk_queue(d,h->anchor-1,&event);
        return 1;
    }
    return 0;
}
/* fx-xprocwin round 5 (lead decision 1): a Win32 program's SystemParametersInfo appearance write
 * (DESK_APPEARANCE_SPI, appearance_spi.h). Until this round USER32 wrote its Win32 view of the scheme to
 * desktop.cfg as the desktop's record, so re-applying what a program had read left the desktop drawing
 * Windows' 20-pixel caption and 18-pixel menus. The desktop now maps the change back to its own record
 * (settings.c cfg_win32_spi), draws it and sends the new record to every program, as Windows applies an SPI
 * value to the whole session (ReactOS sysparams.c: the value is set in memory, then stored with
 * SPIF_UPDATEINIFILE). With SPIF_UPDATEINIFILE it is saved (desktop.cfg, and the registry copy through
 * desk_theme_changed's scheme_registry_dirty); without it desktop.cfg and HKCU keep the durable record
 * (struct desk_spi_durable; Wine 10.0 sysparams.c save_entry writes the volatile key). SPIF_SENDCHANGE: the
 * native windows and the other Win32 programs hear the action; the caller's USER32 tells its own windows. */
static int appearance_spi(struct desktop *d, int anchor, const struct desk_packet *p)
{
    if(!d->shell || d->sh.gate || d->power.state) return -EPERM;
    struct ap_spi q;
    if(!ap_spi_decode(&q,p->appearance,AP_SPI_BYTES)) return -EINVAL;
    struct desk_spi_durable *k=&d->spi_durable;
    static struct ciuki_settings durable;   /* the desktop is one thread; keep the frame small */
    if((q.flags&1) && k->active) {          /* the same write on the durable record */
        durable=d->sh.cfg; durable.appearance=k->appearance; durable.appearance_set=k->appearance_set;
        durable.desktop_color=k->desktop_color;
        if(cfg_win32_spi(&durable,&q)<0) return -EINVAL;
    }
    struct appearance before=d->sh.cfg.appearance; int before_set=d->sh.cfg.appearance_set;
    uint32_t before_colour=d->sh.cfg.desktop_color;
    int changed=cfg_win32_spi(&d->sh.cfg,&q);
    if(changed<0) return -EINVAL;
    if(q.flags&1) {
        if(k->active) {
            k->appearance=durable.appearance; k->appearance_set=durable.appearance_set; k->desktop_color=durable.desktop_color;
            k->active=memcmp(&k->appearance,&d->sh.cfg.appearance,sizeof(k->appearance)) ||
                k->appearance_set!=d->sh.cfg.appearance_set || k->desktop_color!=d->sh.cfg.desktop_color;
        }
        d->sh.want_save=1;
    } else if(changed && !k->active) {
        k->appearance=before; k->appearance_set=before_set; k->desktop_color=before_colour; k->active=1;
    }
    fprintf(stderr,"[desktop] spi appearance pid=%u action=%#x flags=%u changed=%d session=%d\n",
        d->clients[anchor].pid,q.action,q.flags,changed,k->active);
    if(changed) {
        if(d->syscolor_mask) desk_syscolors_base(d,&d->syscolor_base);   /* an SPI value is no colour: the overlay stays */
        if(desk_theme_use(cfg_effective_theme(&d->sh.cfg))) desk_theme_use(DESK_THEME_DEFAULT);
        desk_appearance_use(d);
        desk_theme_changed(d);
        d->input_change_key=0; d->input_change_flags=0;
        desk_preferences_changed(d);   /* the new record to every program, the caller's before its RESULT */
    }
    if(q.flags&2) for(int c=0;c<DESK_CLIENTS;c++) {   /* WM_SETTINGCHANGE(action) to everybody else */
        struct desk_client *x=&d->clients[c];
        struct ciuki_message event;
        if(!x->hello || x->channel<0 || c==anchor) continue;
        if(x->version==DESK_V3_VERSION) {
            if(x->v3_peer) continue;
            desk_v3_message(&event,DESK_SETTING_CHANGED,12,0,0,0);
            desk_put32(event.data+16,DESK_SETTING_SPI); desk_put32(event.data+20,DESK_SETTING_NOTIFY); desk_put32(event.data+24,q.action);
        } else {
            if(x->version!=DESK_SHELL_VERSION || x->minor!=DESK_RESIZE_MINOR || !x->window || x->owned_sub) continue;
            desk_message(&event,DESK_SETTING_CHANGED,16);
            desk_put32(event.data+4,DESK_SETTING_SPI); desk_put32(event.data+8,DESK_SETTING_NOTIFY); desk_put32(event.data+12,q.action);
        }
        desk_queue(d,c,&event);
    }
    return 0;
}
/* fx-xprocwin round 5 (lead decision 2): a live change of the text size (the appearance's dpi) keeps every
 * window's content: its frame grows or shrinks around it and the frame's top left corner stays. Windows 98
 * applies a font-size change only after a restart (Resource Kit, chapter 24), when every program creates its
 * windows again around the client areas it asks for; programs do not expect their client area to change
 * under them. Any other change of the frame (an Appearance size, a scheme, High Contrast) keeps a Win32
 * window's frame and fits the content in it again, as Windows re-frames each top-level window with its
 * rectangle (ReactOS sysparams.c SpiNotifyNCMetricsChanged: SWP_FRAMECHANGED | SWP_NOMOVE with the window's own
 * size). USER32 does the same for its windows when the record's dpi changes (system.c caption_frame_refresh),
 * so the two agree without a placement. A maximised window keeps filling the work area (its restore frame
 * keeps its content). Captionless pop-ups and the desktop's own windows keep their frames; a rolled-up window
 * keeps its title band.
 * fx-xprocwin round 6 (lead decision 1): native windows (libdeskui, DOS) on every frame change. A resizable one
 * follows the Win32 rule (the frame stays, or keeps its content at a new dpi) and is configured with its new
 * content well within its own limits, under a fresh serial: a surface swap already on its way for the previous
 * serial is then an intermediate one (client.c desk_receive accepts serials below resize_serial within the
 * limits), so a resize handshake in flight is never checked against the new metrics and dropped. A
 * non-resizable one cannot take another size (libdeskui refuses an uncommitted CONFIGURE for it, the DOS box
 * closes on any size but its screen's): it keeps its content and its frame grows or shrinks around it, also when
 * a DOS box is maximised (moved to the work area's corner with its own size). */
static void native_fit(struct desktop *d, int i)
{
    struct desk_client *c=&d->clients[i];
    int32_t *height=c->collapsed ? &c->shade_height : &c->frame.h;
    int32_t w=size_limit(c->frame.w-2*DESK_BORDER,c->min_width,c->max_width,c->step_width);
    int32_t h=size_limit(*height-DESK_TITLE-DESK_BORDER,c->min_height,c->max_height,c->step_height);
    c->frame.w=w+2*DESK_BORDER; *height=h+DESK_TITLE+DESK_BORDER;
}
void desk_frames_follow(struct desktop *d)
{
    int border=DESK_FRAME_BORDER, title=DESK_FRAME_TITLE, dpi=desk_appearance_active ? desk_appearance.dpi : 96;
    int known=d->frame_known, db=border-d->frame_border, dt=title-d->frame_title, scaled=dpi!=d->frame_dpi;
    unsigned configured=0, kept=0;
    d->frame_known=1; d->frame_border=border; d->frame_title=title; d->frame_dpi=dpi;
    if(!known || (!db && !dt)) return;
    for(int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d->clients[i];
        if(!c->window || c->internal || (c->v3_style&3)==DESK_V3_POPUP) continue;
        int native=c->version!=DESK_V3_VERSION, fixed=native && !c->resizable;
        desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
        if(scaled && c->zoomed && !fixed) { c->restore.w+=2*db; c->restore.h+=dt+db; }
        else if(scaled || fixed) {
            c->frame.w+=2*db;
            if(c->collapsed) c->shade_height+=dt+db; else c->frame.h+=dt+db;
            if(c->zoomed) { c->restore.w+=2*db; c->restore.h+=dt+db; }   /* a maximised DOS box: its own size */
            kept+=fixed;
        }
        if(native && c->resizable) {
            native_fit(d,i);
            if(!++c->resize_serial) ++c->resize_serial;
            configure(d,i,0); configured++;
        }
        if(c->collapsed) c->frame.h=title;
        desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
    }
    fprintf(stderr,"[desktop] frames follow border=%d title=%d dpi=%d keep=%s native_configured=%u native_kept=%u\n",
            border,title,dpi,scaled ? "content" : "frame",configured,kept);
}
static int input_setting(struct desktop *d, int i, const struct desk_packet *p)
{
    if(p->flags&DESK_INPUT_THREAD_LAYOUT) {
        if(p->index!=DESK_INPUT_LAYOUT || p->count>1 || i<0 || !d->clients[i].v3_win32_tid ||
           p->values[0]>=CFG_KEYS_COUNT || !(d->sh.cfg.keyboard_mask&(1u<<p->values[0])))return -EINVAL;
        desk_layout_select(d,i,p->values[0]);return 0;
    }
    if(!p->index)return 0;
    unsigned count=p->count ? p->count : 1, old[5];
    if(count>5)return -EINVAL;
    for(unsigned k=0;k<count;k++) {
        int *field=cfg_input_field(&d->sh.cfg,p->index+k);
        if(!field)return -EINVAL;
        old[k]=(unsigned)*field;
    }
    /* cfg_input_set is pure and calls no client/engine callbacks. Save only
     * the at-most-five record fields: the full desktop settings object is
     * much too large for a GUI thread's stack. Observers run after commit. */
    for(unsigned k=0;k<count;k++)
        if(cfg_input_set(&d->sh.cfg,p->index+k,k ? p->input_settings[k] : p->values[0])) {
            for(unsigned j=0;j<count;j++)*cfg_input_field(&d->sh.cfg,p->index+j)=(int)old[j];
            return -EINVAL;
        }
    for (unsigned k=0;k<count;k++) {
        unsigned key=p->index+k;
        if(p->flags&1) {
            if(key==DESK_INPUT_MOUSE_SPEED) d->mouse_registry_dirty|=8u;
            if(key>=DESK_INPUT_MOUSE_THRESHOLD1 && key<=DESK_INPUT_MOUSE_ACCELERATION)
                d->mouse_registry_dirty|=1u<<(key-DESK_INPUT_MOUSE_THRESHOLD1);
        }
        uint64_t bit=UINT64_C(1)<<(key-1);
        if(p->flags&1)d->input_volatile_mask&=~bit;
        else if(!(d->input_volatile_mask&bit)) {
            d->input_saved[key-1]=old[k]; d->input_volatile_mask|=bit;
        }
    }
    if(p->flags&1)d->sh.want_save=1;
    d->input_change_key=p->index;d->input_change_flags=p->flags;
    desk_preferences_changed(d);
    d->input_change_key=d->input_change_flags=0;
    return 0;
}

/* fx-exeicons: a Win32 window's icon (user32: WM_SETICON, else its class
 * icon, else its executable's first icon group) for the caption, taskbar
 * button and Alt+Tab. A 32 px icon alone also gives the 16 px one by the
 * 2x2 alpha-weighted average, as Windows shrinks hIcon when hIconSm is NULL. */
static int window_icon(struct desktop *d, int i, const struct desk_packet *p, const struct ciuki_surface_info *info, int fd)
{
    struct desk_client *c=&d->clients[i];
    if (p->index==(32u|DESK_V3_ICON_ABOUT)) {   /* fx-aboutui: the hIcon of this window's next ShellAbout call */
        const uint8_t *pixels=d->ops.map(fd,PROT_READ);
        if (!pixels || pixels==MAP_FAILED) return -ENOMEM;
        for (unsigned y=0;y<32;y++) memcpy(d->sh.about_pending.pixels+y*32,pixels+(size_t)y*info->stride,32*4);
        d->ops.unmap((void *)pixels,info->allocation_bytes);
        d->sh.about_pending.window_id=c->window_id; d->sh.about_pending.valid=1;
        return 0;
    }
    if (!p->index) c->v3_icon_mask=0;
    else {
        if (!c->v3_icon16) {
            c->v3_icon16=calloc(256+1024,sizeof(uint32_t));
            if (!c->v3_icon16) return -ENOMEM;
            c->v3_icon32=c->v3_icon16+256;
        }
        const uint8_t *pixels=d->ops.map(fd,PROT_READ);
        if (!pixels || pixels==MAP_FAILED) return -ENOMEM;
        uint32_t *dst=p->index==16 ? c->v3_icon16 : c->v3_icon32;
        for (unsigned y=0;y<p->index;y++) memcpy(dst+y*p->index,pixels+(size_t)y*info->stride,(size_t)p->index*4);
        d->ops.unmap((void *)pixels,info->allocation_bytes);
        if (p->index==16) c->v3_icon_mask=(c->v3_icon_mask|1u)&~4u;
        else {
            c->v3_icon_mask|=2u;
            if (!(c->v3_icon_mask&1u) || (c->v3_icon_mask&4u)) {
                for (unsigned y=0;y<16;y++) for (unsigned x=0;x<16;x++) {
                    uint32_t a=0,r=0,g=0,b=0;
                    for (unsigned k=0;k<4;k++) {
                        uint32_t q=c->v3_icon32[(2*y+k/2)*32+2*x+k%2],qa=q>>24;
                        a+=qa; r+=(q>>16&255)*qa; g+=(q>>8&255)*qa; b+=(q&255)*qa;
                    }
                    c->v3_icon16[y*16+x]=a ? ((a+2)/4)<<24|((r+a/2)/a)<<16|((g+a/2)/a)<<8|(b+a/2)/a : 0;
                }
                c->v3_icon_mask|=1u|4u;
            }
        }
    }
    desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
    desk_damage_add(&d->damage,desk_task_button(d,i),d->width,d->height);
    return 0;
}
/* Called only after HELLO and kernel-stamped sender authentication. */
static int help_launch(struct desktop *d,struct desk_client *c,const char *argument)
{
    if (!desk_help_argument(argument)) return -EPERM;
    struct desk_help_request request;
    int encoded=desk_help_decode(argument,&request);
    int quit=encoded && ((request.format==1 && request.command==2) || (request.format==2 && request.command==18));
    unsigned added=DESK_CLIENTS;
    if (quit) {
        unsigned users=0;
        for (unsigned k=0;k<DESK_CLIENTS;k++) {
            if (d->help_users[k]==c->pid) d->help_users[k]=0;
            users+=d->help_users[k]!=0;
        }
        if (users) return 0;
        int found=d->help_starting;
        for (unsigned k=0;k<DESK_CLIENTS;k++) if (d->clients[k].channel>=0 && !strcmp(d->clients[k].application,"help")) found=1;
        if (!found) return 0;
    } else if (!(encoded && request.format==1 && request.command==8)) {
        unsigned free_slot=DESK_CLIENTS; int found=0;
        for (unsigned k=0;k<DESK_CLIENTS;k++) {
            if (d->help_users[k]==c->pid) found=1;
            if (!d->help_users[k]) free_slot=k;
        }
        if (!found) {
            if (free_slot==DESK_CLIENTS) return -ENOSPC;
            d->help_users[free_slot]=c->pid; added=free_slot;
        }
    }
    int result=desk_task_launch(d,"help",argument);
    if (result<0 && added<DESK_CLIENTS) d->help_users[added]=0;
    return result<0 ? result : 0;
}
int desk_v3_receive(struct desktop *d, int peer, const struct ciuki_message *m)
{
    if (d->workload_trace) desk_trace_request(d,peer,m);
    struct desk_client *anchor=&d->clients[peer];
    if (anchor->v3_peer) peer=(int)anchor->v3_peer-1;
    anchor=&d->clients[peer];
    lease_message(d,peer,m);
    unsigned id=desk_get32(m->data+8), generation=desk_get32(m->data+12);
    int i=v3_find(d,peer,id,generation);
    struct ciuki_surface_info info={0};
    if (i>=0) info=d->clients[i].info;
    struct desk_packet p;
    /* q3exec2/q3exec3: a per-window message is checked against the window
     * it names. One that names a window this desktop no longer has (closed,
     * dropped with its owner, or window/generation 0 after the program
     * cleared its id) or a frame update whose rectangle no longer fits the
     * window's surface is stale and is refused alone. Dropping the
     * connection for it removed every window of the program: the Quake III
     * Arena demo installer lost its background and every wizard page, whose
     * DialogBoxParam then failed and was taken as Next (a DESK_PONG with
     * window 0 in the QEMU run of main a347ca76b). A packet that no live
     * window and surface could make valid, one from another sender, one
     * carrying descriptors or one out of the HELLO order still ends the
     * connection. */
    if (anchor->channel>=0 && anchor->hello && anchor->version==DESK_V3_VERSION &&
        m->sender_pid && (!anchor->pid || anchor->pid==m->sender_pid) && !m->fd_count &&
        m->length>=16 && m->data[0]==DESK_V3_VERSION && m->data[1]!=DESK_HELLO &&
        !desk_parse(m,1,&info,&p)) {
        const struct ciuki_surface_info any={sizeof(any),CIUKI_SURFACE_DIMENSION_MAX,CIUKI_SURFACE_DIMENSION_MAX,
            CIUKI_SURFACE_DIMENSION_MAX*4,CIUKI_SURFACE_XRGB8888,CIUKI_SURFACE_MAX};
        struct ciuki_message named=*m;
        if (!id || !generation) { desk_put32(named.data+8,id ? id : 1); desk_put32(named.data+12,generation ? generation : 1); }
        if (desk_parse(&named,1,&any,&p)) {
            int error=i<0 ? -ENOENT : -EINVAL;
            p.window_id=id; p.generation=generation;
            if (d->v3_stale_updates++<8)
                fprintf(stderr,"[desktop] v3 stale update pid=%u opcode=%u window=%u generation=%u error=%d\n",
                    anchor->pid,p.opcode,id,generation,error);
            /* A RESULT must name a window (protocol.c): a request naming
             * none is refused without one and the program's wait ends on
             * its own timeout. */
            if (p.request && id && generation) v3_reply(d,peer,&p,error);
            return error;
        }
    }
    if (anchor->channel<0 || (anchor->hello && anchor->version!=DESK_V3_VERSION) ||
        !m->sender_pid || (anchor->pid && anchor->pid!=m->sender_pid) ||
        (m->fd_count==1 && d->ops.info(m->fds[0],&info)) || !desk_parse(m,1,&info,&p) ||
        (!anchor->hello && p.opcode!=DESK_HELLO) || (anchor->hello && p.opcode==DESK_HELLO)) {
        /* Every window of the program goes with the connection: say so. */
        if (anchor->channel>=0)
            fprintf(stderr,"[desktop] v3 drop pid=%u sender=%u opcode=%u length=%u fds=%u window=%u generation=%u\n",
                anchor->pid,m->sender_pid,m->length>1 ? m->data[1] : 0,m->length,m->fd_count,id,generation);
        close_attachments(d,m,-1); desk_drop_client(d,peer); return -EINVAL;
    }
    if (p.opcode==DESK_HELLO) {
        anchor->pid=m->sender_pid; anchor->hello=1; anchor->version=DESK_V3_VERSION;
        anchor->minor=m->data[2];
        if (anchor->minor>=DESK_V3_SESSION_MINOR) {
            struct ciuki_message ready; desk_v3_message(&ready,DESK_V3_SHELL_READY,0,0,0,0);
            desk_queue(d,peer,&ready);
        }
        contrast_state(d,peer);
        if(d->syscolor_mask) syscolors_state(d,peer);   /* fx-sshchk round 8: the session's colours */
        access_state(d,peer);   /* fx-t23logs X1: minor 1 only */
        return 0;
    }
    if (!id && !generation && p.opcode==DESK_ACCESS_SUBSCRIBE) {
        anchor->access_events=p.flags;
        /* fx-t23logs X1: every connection hears a change before this RESULT,
         * so it is ahead of any input or activation sent to them later. */
        desk_access_listeners(d);
        if(p.request)v3_reply(d,peer,&p,0);
        return 0;
    }
    if (!id && !generation && p.opcode==DESK_ACCESS_PUBLISH) {
        /* Both identities come from channel_send, never the client's payload. */
        if (!m->sender_tid || p.access_event[4]!=m->sender_tid) return -EACCES;
        for (int i=0;i<DESK_CLIENTS;i++) {
            struct desk_client *target=&d->clients[i];
            if (!target->hello || target->v3_peer || !target->access_events) continue;
            struct ciuki_message event;
            desk_v3_message(&event,DESK_ACCESS_EVENT,28,0,0,0);
            for(unsigned k=0;k<7;k++)desk_put32(event.data+16+4*k,k==6 ? anchor->pid : p.access_event[k]);
            desk_queue(d,i,&event);
        }
        return 0;
    }
    if(p.opcode==DESK_HOTKEY && !id && !generation) {
        int error=win32_hotkey(d,peer,&p);
        if(p.request)v3_reply(d,peer,&p,error);
        return error;
    }
    if(p.opcode==DESK_V3_THREAD_INPUT && !id && !generation) {
        int error=0;
        uint8_t changed[CIUKI_THREAD_MAX]={0};
        unsigned action=p.thread_input.action;
        if(!d->thread_inputs && p.thread_input.action==CIUKI_USER_INPUT_REGISTER)
            d->thread_inputs=calloc(1,sizeof(*d->thread_inputs));
        if(!d->thread_inputs)error=-ENOMEM;
        else {
            unsigned a=desk_ti_find(d->thread_inputs,p.thread_input.tid),b=desk_ti_find(d->thread_inputs,p.thread_input.peer_tid);
            uint32_t ga=a<CIUKI_THREAD_MAX ? d->thread_inputs->queue[a].state.group : 0;
            uint32_t gb=b<CIUKI_THREAD_MAX ? d->thread_inputs->queue[b].state.group : 0;
            if(action==CIUKI_USER_INPUT_SET || action==CIUKI_USER_INPUT_ATTACH || action==CIUKI_USER_INPUT_DETACH || action==CIUKI_USER_INPUT_REMOVE)
                for(unsigned k=0;k<CIUKI_THREAD_MAX;k++)changed[k]=
                    d->thread_inputs->queue[k].state.group==ga || (action==CIUKI_USER_INPUT_ATTACH && d->thread_inputs->queue[k].state.group==gb);
            int was_shared=desk_pointer_shared_with_focus(d);   /* fx-deskfocus round 2 */
            error=desk_ti_request(d->thread_inputs,anchor->pid,m->sender_tid,(uint32_t)peer+1,&p.thread_input);
            if(!error && (action==CIUKI_USER_INPUT_DETACH || action==CIUKI_USER_INPUT_REMOVE || action==CIUKI_USER_INPUT_ATTACH))
                desk_pointer_sharing_changed(d,was_shared);
        }
        if(!error && p.thread_input.action!=CIUKI_USER_INPUT_REMOVE) {
            struct ciuki_message answer;
            desk_v3_message(&answer,DESK_V3_THREAD_INPUT,sizeof(p.thread_input),p.request,0,0);
            memcpy(answer.data+16,&p.thread_input,sizeof(p.thread_input));desk_queue(d,peer,&answer);
        }
        if(!error) {
            unsigned target=desk_ti_find(d->thread_inputs,p.thread_input.tid);
            uint32_t skip=target<CIUKI_THREAD_MAX && d->thread_inputs->queue[target].anchor==(uint32_t)peer+1 ? p.thread_input.tid : 0;
            thread_input_publish(d,changed,skip);
        }
        if(p.request)v3_reply(d,peer,&p,error);
        return error;
    }
    if(p.opcode==DESK_REGIONAL && !id && !generation) {
        int error=regional_setting(d,&p);
        if(p.request)v3_reply(d,peer,&p,error);
        return error;
    }
    if(p.opcode==DESK_SYSCOLORS && !id && !generation) {   /* fx-sshchk round 8: SetSysColors */
        int error=syscolors_set(d,&p);
        if(p.request)v3_reply(d,peer,&p,error);
        return error;
    }
    if(p.opcode==DESK_APPEARANCE_SPI && !id && !generation) {   /* fx-xprocwin round 5 */
        int error=appearance_spi(d,peer,&p);
        v3_reply(d,peer,&p,error);
        return error;
    }
    if(p.opcode==DESK_SETTING_CHANGED && !id && !generation) {
        /* fx-sshchk round 6: a Win32 program broadcast WM_SETTINGCHANGE for
         * the Explorer settings (HWND_BROADCAST, lParam "ShellState"; USER32
         * forwards it): the desktop re-reads the store as for Files' request
         * and tells the native windows, which are not Win32 top-level
         * windows (Microsoft: HWND_BROADCAST reaches "all top-level windows
         * in the system"). Any Win32 program may ask, as any may broadcast;
         * the reading is the user's own registry, never the request. */
        int error=!d->shell ? -EPERM : desk_session_busy(d) ? -EBUSY : 0;
        if(!error) setting_changed(d,p.index,p.values[0],DESK_ANNOUNCE_NATIVE);   /* round 7: every topic */
        if(p.request)v3_reply(d,peer,&p,error);
        return error;
    }
    if(p.opcode==DESK_V3_WINDOW_AT && !id && !generation) {   /* fx-xprocwin round 2: WindowFromPoint */
        window_at_answer(d,peer,p.request,p.x,p.y,p.values[0]);
        v3_reply(d,peer,&p,0);
        return 0;
    }
    if(p.opcode==DESK_V3_FOREGROUND && !id && !generation) {   /* fx-xprocwin round 2 */
        int error=desk_fg_request(d,peer,p.index,p.values[0],p.flags,p.values[1]);
        if (p.request) fg_state(d,peer,p.request);
        v3_reply(d,peer,&p,error);
        return error;
    }
    if(p.opcode==DESK_INPUT_SETTINGS && !id && !generation) {
        int error=input_setting(d,peer,&p);
        if(!error && !p.index) {
            anchor->v3_appearance=!!(p.flags&DESK_INPUT_APPEARANCE);
            anchor->v3_input_access=!!(p.flags&DESK_INPUT_ACCESS);
            anchor->v3_input_mouse=!!(p.flags&DESK_INPUT_MOUSE);
        }
        if(!error && p.index>=DESK_INPUT_STICKY)anchor->v3_input_access=1;
        if(!error && p.index>=DESK_INPUT_MOUSE_THRESHOLD1)anchor->v3_input_mouse=1;
        if(!error)input_state(d,peer,p.request);
        if(p.request)v3_reply(d,peer,&p,error);
        return error;
    }
    if (p.opcode==DESK_LAUNCH && !id && !generation) {
        /* fx-aboutui: ShellAbout(NULL, ...): the connection's request, with no owner window. */
        int about=p.request && !strcmp(p.title,"about");
        int error=about ? (d->shell && !d->sh.gate && !d->power.state ? about_carried_icon(d,m,&info) : -EBUSY) : 0;
        if (about && !error) error=desk_about_owned(d,peer,0,p.argument+11);
        else if (!about) error=p.request ? help_launch(d,anchor,p.argument) : -EINVAL;
        if (about && !error) desk_about_wait(d,peer,p.request);
        if (about && m->fd_count) { if (error) close_attachments(d,m,-1); else d->ops.close(m->fds[0]); }
        if (p.request) v3_reply(d,peer,&p,error);
        return error;
    }
    if (p.opcode==DESK_V3_CLIPBOARD && desk_clip_receive) { desk_clip_receive(d,peer,m,&p); return 0; }
    int error=0;
    if (!p.request && p.opcode!=DESK_PONG && p.opcode!=DESK_DAMAGE &&
        p.opcode!=DESK_SCROLL && p.opcode!=DESK_TEXT_CARET && p.opcode!=DESK_V3_SOUND &&
        p.opcode!=DESK_V3_SIZEMOVE /* fx-w32resize: the step ACK is never answered */) error=-EINVAL;
    if (p.opcode==DESK_CREATE_WINDOW && !error) {
        unsigned web_slot=0;
        if(p.style&DESK_V3_DESKTOP) {
            size_t n=strlen(p.title);
            if(strcmp(anchor->application,"netsurf") || !d->shell || !d->sh.cfg.web_enabled) error=-EPERM;
            else if(n!=13 || strncmp(p.title,"Desktop Web ",12) || p.title[12]<'1' || p.title[12]>='1'+CFG_WEB_ITEMS) error=-EINVAL;
            else web_slot=(unsigned)(p.title[12]-'0');
            if(web_slot && !d->sh.cfg.web[web_slot-1].url[0])error=-EPERM;
            for(int k=0;k<DESK_CLIENTS;k++) if(web_slot && d->clients[k].window && d->clients[k].web_slot==web_slot) error=-EEXIST;
        }
        int owner=p.owner ? v3_find(d,peer,p.owner,p.owner_generation) : -1;
        if (!id || id>DESK_CLIENTS || generation<=anchor->v3_last[id-1]) error=-ENOENT;
        else if (p.owner && owner<0) error=-ENOENT;
        else {
            for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].v3_peer==(unsigned)peer+1 && d->clients[k].v3_id==id) error=-EEXIST;
            int slot=-1;
            for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].channel<0 && !d->clients[k].internal) { slot=k; break; }
            /* T23 c42f556e: the last DESK_SYSTEM_SLOTS stay with the desktop;
             * review P2-6: the modal prompt of a program being closed may
             * take the emergency slot. */
            int tier=DESK_SLOT_PROGRAM;
            if (!error && slot>=0 && !desk_slot_available(d,DESK_SLOT_PROGRAM)) {
                int prompt=owner>=0 && (p.style&DESK_V3_MODAL) && process_being_closed(d,anchor->pid) && desk_slot_available(d,DESK_SLOT_PROMPT);
                if (prompt) { tier=DESK_SLOT_PROMPT; fprintf(stderr,"[desktop] prompt admitted pid=%u owner=%u free=%d\n",anchor->pid,d->clients[owner].window_id,desk_free_slots(d)); }
                else { slot=-1; slot_refused(d,"window",anchor->pid); }
            }
            if (!error && slot<0) error=-ENOSPC;
            if (!error) {
                void *pixels=d->ops.map(m->fds[0],PROT_READ);
                if (!pixels || pixels==MAP_FAILED) error=-ENOMEM;
                else {
                    i=slot; struct desk_client *c=&d->clients[i]; memset(c,0,sizeof(*c));
                    c->slot_tier=tier;
                    c->channel=anchor->channel; c->surface=adopt_surface(d,c,m->fds[0]); c->pixels=pixels; c->info=info;
                    c->hello=1; c->version=DESK_V3_VERSION; c->minor=anchor->minor; c->window=1; c->pid=anchor->pid;
                    c->launch_origin=anchor->launch_origin;
                    c->fg_grant_ns=anchor->fg_grant_ns;
                    /* Every V3 window has its own first-paint observation,
                     * even after another window consumed launch feedback. */
                    c->launched_ns=anchor->launched_ns ? anchor->launched_ns : client_clock(d);
                    c->window_ns=client_clock(d);
                    memcpy(c->application_path,anchor->application_path,sizeof(c->application_path));
                    c->v3_peer=(unsigned)peer+1; c->v3_id=id; c->v3_generation=generation; c->v3_scale=p.scale;
                    c->web_slot=web_slot;
                    c->v3_style=p.style; c->next_ping_ns=d->now_ns+1000000000ull;
                    if (!++d->next_window_id) ++d->next_window_id;
                    c->window_id=d->next_window_id; c->order=++d->order;
                    c->task_order=++d->next_task_order;
                    c->owner_id=owner>=0 ? d->clients[owner].window_id : 0;
                    if (owner>=0 && (d->clients[owner].v3_style&DESK_V3_TOPMOST)) p.style|=DESK_V3_TOPMOST;
                    memcpy(c->title,p.title,sizeof(c->title)); anchor->v3_last[id-1]=generation;
                    if (anchor->awaiting_frame && !anchor->window_ns) anchor->window_ns=client_clock(d);
                    v3_place(d,i,&p); v3_reply(d,peer,&p,0); desk_window_record(d,i,desk_window_state(d,i));
                    /* Desktop content starts below icons without taking
                     * keyboard focus from the user's current task. */
                    if (!c->minimized && !desk_web_client(c)) {
                        if (desk_autoplay_present_blocked(d,c)) desk_background(d,i);
                        /* fx-xprocwin round 2: a process that may not set the
                         * foreground shows its new window behind the
                         * foreground one, its taskbar button flashing. */
                        else if (c->launch_origin!=DESK_LAUNCH_AUTOPLAY && c->launch_origin!=DESK_LAUNCH_STARTUP &&
                                 !desk_noactivate(c) && !desk_fg_admit(d,i,"create")) desk_background(d,i);
                        else if (!desk_noactivate(c)) desk_focus(d,i);
                        else desk_v3_restack(d);
                    }
                    /* fx-2: its task button, as for a native window. */
                    if (d->shell) desk_damage_add(&d->damage,desk_taskbar(d),d->width,d->height);
                    return 0;
                }
            }
        }
    } else if (i<0 && !error) error=-ENOENT;
    if (error) { close_attachments(d,m,-1); if (p.request) v3_reply(d,peer,&p,error); return error; }
    struct desk_client *c=&d->clients[i];
    if (d->workload_trace) desk_trace_native(d,i,&p);
    switch (p.opcode) {
    case DESK_SESSION_ANSWER:
        if (c->minor<DESK_V3_SESSION_MINOR || c->v3_win32_hwnd) { error=-EINVAL; break; }
        if (!p.serial) c->session_aware=1;
        else session_answer(d,i,p.serial,p.flags);
        break;
    case DESK_LAUNCH: {
        if (!strcmp(p.title,"netsurf")) {
            /* G26: URL-only launch from NetSurf (a link opened in a new browser window). */
            if (strcmp(anchor->application,"netsurf")) { error=-EPERM; break; }
            const char *args[]={p.argument};
            desk_launch_origin(d,DESK_LAUNCH_SHELL,NULL);
            d->launch_request.fg_denied=!desk_fg_client_may(d,peer);   /* fx-xprocwin round 3 */
            error=desk_task_launch_args(d,"netsurf",args,1);
            memset(&d->launch_request,0,sizeof(d->launch_request));
            if (error>0) error=0;
            break;
        }
        /* fx-aboutui: ShellAbout from a Win32 program: "ciukiabout:<name>[\n<text>]" (protocol.c gives it the title "about")
         * opens the one About window with the program's name and (its window's) icon. */
        if (!strcmp(p.title,"about")) {
            error=d->shell && !d->sh.gate && !d->power.state ? about_carried_icon(d,m,&info) : -EBUSY;
            if (!error) error=desk_about_program(d,i,p.argument+11);
            if (!error && p.request) desk_about_wait(d,peer,p.request);
            if (!error && m->fd_count) d->ops.close(m->fds[0]);
            break;
        }
        /* fx-xprocwin round 3: the Help viewer started for a program that
         * may not set the foreground opens behind (desk_fg_request_grants). */
        desk_launch_origin(d,DESK_LAUNCH_SHELL,NULL);
        d->launch_request.fg_denied=!desk_fg_client_may(d,peer);
        error=help_launch(d,c,p.argument);
        memset(&d->launch_request,0,sizeof(d->launch_request));
        break;
    }
    case DESK_V3_SIZEMOVE:
        v3_sizemove_ack(d,i,p.serial);   /* fx-w32resize: one step applied and painted */
        break;
    case DESK_V3_TRAY_ICON:
        error=desk_shell_program_icon(d,i,&p,&info,m->fd_count ? m->fds[0] : -1);
        if (!error && m->fd_count) d->ops.close(m->fds[0]);
        break;
    case DESK_V3_WINDOW_ICON:
        error=window_icon(d,i,&p,&info,m->fd_count ? m->fds[0] : -1);
        if (!error && m->fd_count) d->ops.close(m->fds[0]);
        break;
    case DESK_V3_TRAY_BALLOON:
        error=desk_shell_program_balloon(d,i,&p); break;
    case DESK_ACCEPT_FILES:
        c->accept_files=(int)p.flags; break;
    case DESK_V3_FLASH:
        if (p.index==1) { v3_reply(d,peer,&p,flash_start(d,i,&p)); return 0; }
        { int previous=(d->focus==i)!=!!(c->flash || c->flash_caption);
          int inverted=p.flags ? !(c->flash || c->flash_caption) : 0;
          desk_flash_stop(d,i); c->flash=inverted;
          if (p.index==2) { flash_damage(d,i); v3_reply(d,peer,&p,previous); return 0; } }
        desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
        desk_damage_add(&d->damage,desk_task_button(d,i),d->width,d->height); break;
    case DESK_POWER_REPLY:
        if (!p.serial) c->power_aware=1;
        else desk_power_reply(d,i,p.serial,p.flags);
        break;
    case DESK_V3_LAUNCH:
        /* fx-xprocwin round 3: a program's request starts a process of the
         * foreground only when that program may set the foreground
         * (desk_fg_request_grants; a queued shell-open keeps the decision). */
        desk_launch_origin(d,DESK_LAUNCH_SHELL,NULL);
        d->launch_request.fg_denied=!desk_fg_client_may(d,peer);
        /* fx-tg3: an authenticated Telegram session opens a user-selected
         * attachment through the existing file association service. */
        if (!strcmp(anchor->application,"telegram") && !strcmp(p.title,"shell-open") && p.argument[0]=='/') {
            error=d->power.state ? -EBUSY : d->open_path ? d->open_path(d,p.argument) : -ENOSYS;
            d->launch_deferred=0;
            memset(&d->launch_request,0,sizeof(d->launch_request));
            break;
        }
        /* fx-q3vise: a window that carries a Win32 HWND (DESK_V3_WIN32_HWND)
         * may open Files on a folder: ShellExecute(Ex) of a directory. */
        error=(!netsurf_wallpaper_request(c,&p) &&
               !( !strcmp(anchor->application,"netsurf") && !strcmp(p.title,"files") && desk_browser_file_argument(p.argument)) &&
               /* fx-notify: a download notification's Show in folder */
               !( !strcmp(anchor->application,"netsurf") && !strcmp(p.title,"files") && p.argument[0]=='/' && desk_folder_argument(p.argument)) &&
               !(c->v3_win32_hwnd && !strcmp(p.title,"files") && desk_folder_argument(p.argument))) || !d->shell
              ? -EPERM : desk_task_launch(d,p.title,p.argument);
        if (error>0) error=0; /* A positive PID means the Control Panel was started. */
        d->launch_deferred=0; /* V3 replies report accepted queueing, not a later v2 TASK_RESULT. */
        memset(&d->launch_request,0,sizeof(d->launch_request));
        break;
    case DESK_INPUT_SETTINGS:
        error=input_setting(d,i,&p);
        if(!error && !p.index) {
            anchor->v3_appearance=!!(p.flags&DESK_INPUT_APPEARANCE);
            anchor->v3_input_access=!!(p.flags&DESK_INPUT_ACCESS);
            anchor->v3_input_mouse=!!(p.flags&DESK_INPUT_MOUSE);
        }
        if(!error && p.index>=DESK_INPUT_STICKY)anchor->v3_input_access=1;
        if(!error && p.index>=DESK_INPUT_MOUSE_THRESHOLD1)anchor->v3_input_mouse=1;
        if(!error)input_state(d,i,p.request);
        break;
    case DESK_DAMAGE: case DESK_V3_PRESENT: {
        if (p.opcode==DESK_V3_PRESENT && (!p.request || c->gl_present_request || c->minimized || c->collapsed || !p.width || !p.height)) { error=-EAGAIN;break; }
        if (!p.width || !p.height) break;
        /* fx-15: a v3 program (NetSurf, a Win32 program) was launched on its
         * transport slot; its first window's first frame ends AppStarting
         * and completes the launch there (the STARTUPINFO feedback rule). */
        if (anchor->awaiting_frame && c->window) {
            c->awaiting_frame=1; c->launch_input_ns=anchor->launch_input_ns; c->launched_ns=anchor->launched_ns;
            c->window_ns=anchor->window_ns; c->launch_feedback_remote=anchor->launch_feedback_remote;
            anchor->awaiting_frame=0; client_frame_ready(d,c);
        } else if (c->window) {
            if(!c->damage_ns)c->damage_ns=client_clock(d);
            /* fx-areafix1: a v3 window's later frames count for AREATEST WINDOW too (before, only its
             * first did, so a Win32 program that kept repainting looked idle 700 ms after it opened). */
            client_damage_record(d,c,p.opcode==DESK_DAMAGE && client_caret_damage(d,c,p.x,p.y,p.width,p.height));
        }
        /* A pending resize stretches the old backing (surface_damage). */
        if (d->workload_trace) desk_trace_surface(d,i);
        int visible=desk_client_damage(d,i,surface_damage(c,(uint32_t)p.x,(uint32_t)p.y,p.width,p.height));
        if(p.opcode==DESK_V3_PRESENT && visible){c->gl_present_request=p.request;return 0;}
        break;
    }
    case DESK_TEXT_CARET: text_caret(d,i,&p); return 0;
    case DESK_GPU_WINDOW:   /* fx-glwindow: Win32 USER; the event first, then the RESULT that ends USER's wait */
        error=gpu_window_request(d,i,&p,p.request); break;
    case DESK_SCROLL:
        /* fx-deskaccel round 2: ScrollWindowEx/ScrollDC (user32), no reply. */
        if (c->window) {
            desk_client_scroll_hint(d,i,(struct desk_box){p.x,p.y,(int32_t)p.width,(int32_t)p.height},p.scroll_dx,p.scroll_dy);
            (void)desk_client_damage(d,i,surface_damage(c,(uint32_t)p.x,(uint32_t)p.y,p.width,p.height));
        }
        return 0;
    case DESK_NOTIFY: (void)desk_shell_notify_native(d,i,&p); return 0;   /* fx-notify: NetSurf and Win32 hosts */
    case DESK_V3_SOUND: {
        if (d->sound_event) d->sound_event(d,p.flags);
        struct ciuki_sound_event e={.version=1,.size=sizeof(e),.pid=c->pid,
            .window=c->window_id,.kind=CIUKI_SOUND_BEEP};
        if ((!desk_sound_report || desk_sound_report(d,&e)) && desk_access_program_sound)
            desk_access_program_sound(d,&e);
        return 0;
    }
    case DESK_V3_WIN32_HWND:
        if(c->v3_win32_hwnd && c->v3_win32_hwnd!=p.flags)error=-EINVAL;
        else {
            c->v3_win32_hwnd=p.flags;
            c->v3_win32_tid=p.index;
            if (p.index) {
                char line[160];
                int n=snprintf(line,sizeof(line),"[desktop] window-thread pid=%u window=%u tid=%u hwnd=%u",c->pid,c->window_id,p.index,p.flags);
                if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
            }
        }
        break;
    case DESK_V3_WINDOW_ORDER:
        error=v3_order(d,peer,i,&p); break;
    case DESK_V3_LIMITS:
        /* WM_GETMINMAXINFO: remember the track sizes and hold the window to them. */
        c->v3_limits[0]=p.min_width; c->v3_limits[1]=p.min_height; c->v3_limits[2]=p.max_width; c->v3_limits[3]=p.max_height;
        v3_apply_limits(c);
        if (c->resizable && !c->collapsed && !c->minimized) desk_resize(d,i,c->frame);
        break;
    case DESK_V3_TRACK_OUTLINE:
        if(d->v3_outline_window && d->v3_outline_window!=i+1) {error=-EBUSY;break;}
        if(d->v3_outline_window)desk_damage_outline(&d->damage,d->v3_outline,d->width,d->height);
        d->v3_outline_window=p.flags ? i+1 : 0;
        d->v3_outline=(struct desk_box){p.x,p.y,(int)p.width,(int)p.height};
        if(p.flags)desk_damage_outline(&d->damage,d->v3_outline,d->width,d->height);
        break;
    case DESK_V3_PLACE:
        if ((p.style&(DESK_V3_MODAL|DESK_OWNED_NOACTIVATE)) && !c->owner_id) { error=-EINVAL; break; }
        if (c->owner_id) for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].window_id==c->owner_id &&
            (d->clients[k].v3_style&DESK_V3_TOPMOST)) p.style|=DESK_V3_TOPMOST;
    {
        int was=c->minimized;
        unsigned mode=p.flags&DESK_V3_PLACE_MODE;
        p.flags&=~DESK_V3_PLACE_MODE;
        /* fx-hlreturn round 6: a hidden window DirectDraw shows for its
         * display mode stays out of the scene until that mode is answered
         * (protocol.h DESK_V3_PLACE_MODE); a window already on the screen
         * stays there. Hidden or minimised again, the hold ends.
         * Round 7 (review r6, finding 3): USER sends the bit on every shown
         * PLACE while the hold lasts (DirectDraw's topmost band after the
         * activation among them), and a shown PLACE without it is USER's end
         * of the hold (SetDisplayMode returned with no answer from
         * lease_request, or the program waits idle for input).
         * Both are applied before the placement, so its restack and
         * presentation update (v3_place) see the scene as it will be. */
        if (mode && was==2 && !c->mode_show_until && (p.flags==0 || p.flags==3))
            c->mode_show_until=client_clock(d)+DESK_MODE_SHOW_NS;
        else if (!mode && c->mode_show_until && (p.flags==0 || p.flags==3))
            mode_show_end(d,i,"placed");
        v3_place(d,i,&p);
        if (c->minimized) mode_show_end(d,i,"hidden");
        if (was!=c->minimized) desk_window_record(d,i,desk_window_state(d,i));
        if (c->minimized && d->focus==i) desk_focus(d,desk_next_window(d,i,0,NULL));
        /* fx-acc1: a modal prompt that becomes visible while its owner chain
         * holds the focus takes it, as Windows activates a dialog box over
         * its disabled owner. A page created hidden (every DialogBox page)
         * gave the focus back to its owner at the hiding PLACE; shown later
         * without an activation request, it stayed inactive with its owner
         * active under it (acceptance run c634b7c6, Quake III's Welcome page). */
        else if (was && !c->minimized && !desk_autoplay_present_blocked(d,c) && (c->v3_style&DESK_V3_MODAL) && d->focus>=0 && d->focus!=i &&
                 desk_modal_target(d,d->focus)==i) desk_focus(d,d->focus);
        break;
    }
    case DESK_V3_RESIZE: {
        struct desk_box b=desk_content(c);
        int current=p.serial==c->resize_serial && p.width==(unsigned)b.w/c->v3_scale && p.height==(unsigned)b.h/c->v3_scale;
        /* fx-w32resize: the surface of the last proposal sent, while the
         * frame has gone on with the pointer (its proposal waits for this
         * step's ACK): Windows keeps the window at the size its program last
         * applied; the compositor shows it at the top left of the frame
         * (client_rows), never stretched. Refusing it left the program
         * painting a layout for the new size into the old surface. */
        int sent=!current && c->v3_win32_tid && p.serial==c->v3_cfg_serial && p.width==c->v3_cfg_w && p.height==c->v3_cfg_h;
        if ((!current && !sent) || p.serial<=c->applied_serial) error=-ENOENT;
        else {
            if (sent) c->sm_late_resizes++;
            void *pixels=d->ops.map(m->fds[0],PROT_READ);
            if (!pixels || pixels==MAP_FAILED) error=-ENOMEM;
            else {
                const void *old=c->pixels; unsigned bytes=c->info.allocation_bytes; int oldfd=c->surface;
                c->pixels=pixels; c->info=info; c->surface=adopt_surface(d,c,m->fds[0]); c->applied_serial=p.serial;
                v3_reply(d,peer,&p,0); desk_trace_unmap(d,(void *)old,bytes); release_surface(d,oldfd);
                desk_damage_add(&d->damage,b,d->width,d->height); return 0;
            }
        }
        break;
    }
    case DESK_CLOSE_ACK:
        if (c->closing && !p.flags) { c->closing=0; c->close_later=0; desk_damage_add(&d->damage,desk_outer(c),d->width,d->height); }
        break;
    case DESK_V3_ACTIVATE:
        /* Activation alone must never show a hidden window. */
        if (p.focused && c->minimized==2) { error=-EINVAL; break; }
        /* fx-t23logs: a program End Task is terminating cannot take the focus back. */
        if (p.focused && d->end_task_ending && c->pid==d->end_task_ending) { error=-ESRCH; break; }
        if (p.focused) {
            if (desk_autoplay_present_blocked(d,c)) { desk_background(d,i); error=-EACCES; }
            /* fx-xprocwin round 2: the foreground lock; an AutoPlay or
             * Startup program keeps its own rule above. A window that already
             * has the focus, or a minimized one of the foreground process, is
             * the program's own business. */
            else if (!fg_activation_exempt(d,i) &&   /* fx-hlreturn round 3: also DESK_FG_MAY's rule */
                     !fg_admit(d,i,(p.flags&DESK_V3_ACTIVATE_QUIET) ? "setactive" : "activate",
                               !(p.flags&DESK_V3_ACTIVATE_QUIET))) error=-EACCES;   /* round 4: SetActiveWindow is quiet */
            else { c->minimized=0; c->v3_lease_minimized=0; desk_focus(d,i); v3_configure(d,i); }
            /* fx-hlreturn round 6: refused, a window shown for its mode
             * waits on the screen, reachable by the user (DirectDraw's
             * refused SetDisplayMode, its taskbar button flashing). */
            if (error) mode_show_end(d,i,"refused");
        }
        else if (d->focus==i) desk_focus(d,desk_next_window(d,i,0,NULL));
        break;
    case DESK_SET_TITLE:
        if(strcmp(c->title,p.title)) { memcpy(c->title,p.title,sizeof(c->title));desk_caption_damage(d,i);desk_window_record(d,i,desk_window_state(d,i)); }
        break;
    case DESK_SET_CURSOR:
        if (p.index && !(c->v3_cursor_valid&(1u<<(p.index-1)))) error=-ENOENT;
        else {
            c->cursor=p.flags; c->v3_cursor=p.index; c->v3_visibility=p.result; d->cursor_loaded=DESK_CURSOR_COUNT;
            /* fx-gamecursor: the newest SetCursor/ShowCursor of a leased program is its pointer. */
            if (!++d->cursor_serial) ++d->cursor_serial;
            c->cursor_serial=d->cursor_serial;
            if (d->v3_lease_state) d->cursor_dirty=1;
            desk_cursor_update(d);
        }
        break;
    case DESK_V3_CURSOR_FILE: {
        void *pixels=d->ops.map(m->fds[0],PROT_READ);
        if (!pixels || pixels==MAP_FAILED) error=-ENOMEM;
        else {
            error=desk_pointer_install(d,i,p.index,pixels,p.count,p.width);
            d->ops.unmap(pixels,info.allocation_bytes);
            d->cursor_images++;   /* fx-gamecursor: a lease pointer of this id reloads */
        }
        if (!error) close_attachments(d,m,-1);
        break;
    }
    case DESK_V3_CURSOR_BITMAP: {
        if (!c->v3_cursor_pixels) c->v3_cursor_pixels=calloc(4,sizeof(*c->v3_cursor_pixels));
        void *pixels=c->v3_cursor_pixels ? d->ops.map(m->fds[0],PROT_READ) : NULL;
        if (!pixels || pixels==MAP_FAILED) error=-ENOMEM;
        else {
            if (d->pointer_animation==c->v3_cursor_image[p.index-1]) { d->pointer_animation=NULL; d->pointer_next=0; }
            free(c->v3_cursor_image[p.index-1]); c->v3_cursor_image[p.index-1]=NULL;
            memcpy(c->v3_cursor_pixels[p.index-1],pixels,4096); c->v3_cursor_valid|=1u<<(p.index-1);
            c->v3_hot_x[p.index-1]=(uint8_t)p.x; c->v3_hot_y[p.index-1]=(uint8_t)p.y;
            d->cursor_images++;   /* fx-gamecursor */
            d->ops.unmap(pixels,info.allocation_bytes); d->cursor_loaded=DESK_CURSOR_COUNT; d->cursor_dirty=1;
        }
        if (!error) close_attachments(d,m,-1);
        break;
    }
    case DESK_V3_POINTER: case DESK_V3_WARP: {
        /* fx-deskfocus round 3: a POINTER request from a window whose thread
         * input is not the foreground one is accepted and stays dormant in
         * its client record until that input is activated (input.c
         * desk_pointer_wake); the state is the thread input's, so it
         * replaces the older state of that input only. SetCursorPos
         * (WARP) keeps its admission. */
        int dormant=p.opcode==DESK_V3_POINTER && !desk_pointer_input_foreground(d,i);
        int blocked=c->minimized || d->power.state || d->sh.user_gate || d->sh.levels;
        if (!dormant && (p.opcode==DESK_V3_POINTER ? blocked : (d->focus<0 || d->clients[d->focus].pid!=c->pid || blocked))) { error=-EPERM; break; }
        if (p.opcode==DESK_V3_POINTER) {
            struct desk_box b=desk_content(c), clip={b.x+p.x*(int)c->v3_scale,b.y+p.y*(int)c->v3_scale,
                (int)p.width*(int)c->v3_scale,(int)p.height*(int)c->v3_scale}, screen={0,0,(int)d->width,(int)d->height};
            if ((p.flags&DESK_V3_CLIP) && !desk_intersect(clip,screen,&clip)) { error=-EINVAL; break; }
            /* The thread input's state is replaced: its other windows' records go. */
            for (int k=0;k<DESK_CLIENTS;k++) {
                struct desk_client *o=&d->clients[k];
                if (k==i || !o->v3_pointer || d->v3_pointer_window==k+1 || !desk_pointer_same_input(d,k,i)) continue;
                struct ciuki_message gone; desk_v3_message(&gone,DESK_V3_POINTER_STATE,4,0,o->v3_id,o->v3_generation);
                o->v3_pointer=0; desk_put32(gone.data+16,0); desk_queue(d,k,&gone);
            }
            if (dormant) {
                if (d->v3_pointer_window==i+1) desk_v3_pointer_release(d);
                c->v3_pointer=p.flags; c->v3_clip=clip;
                struct ciuki_message state; desk_v3_message(&state,DESK_V3_POINTER_STATE,4,0,c->v3_id,c->v3_generation);
                desk_put32(state.data+16,p.flags); desk_queue(d,i,&state);
                break;
            }
            int update_clip=(p.flags&DESK_V3_CLIP) || (d->v3_pointer_window &&
                (d->clients[d->v3_pointer_window-1].v3_pointer&DESK_V3_CLIP));
            desk_v3_pointer_release(d); c->v3_pointer=p.flags; c->v3_clip=clip;
            d->v3_pointer_window=p.flags ? i+1 : 0;
            if (p.flags&DESK_V3_CLIP) {
                if (d->mouse_x<clip.x) d->mouse_x=clip.x;
                if (d->mouse_x>=clip.x+clip.w) d->mouse_x=clip.x+clip.w-1;
                if (d->mouse_y<clip.y) d->mouse_y=clip.y;
                if (d->mouse_y>=clip.y+clip.h) d->mouse_y=clip.y+clip.h-1;
                desk_cursor_motion(d);
            }
            /* fx-cursorshm: a GetCursorPos or warp immediately after
             * ClipCursor must see the new bounds, including release. */
            if (update_clip && d->v3_lease_state==1) desk_lease_route_tick(d);
            struct ciuki_message state; desk_v3_message(&state,DESK_V3_POINTER_STATE,4,0,c->v3_id,c->v3_generation);
            desk_put32(state.data+16,p.flags); desk_queue(d,i,&state);
        } else {
            struct desk_box b=desk_content(c); int64_t x=(int64_t)b.x+(int64_t)p.x*c->v3_scale, y=(int64_t)b.y+(int64_t)p.y*c->v3_scale;
            struct desk_box clip={0,0,(int)d->width,(int)d->height};
            (void)desk_lease_screen(d,&clip);   /* q3vid: SetCursorPos stays on the leased screen */
            if (d->v3_pointer_window && (d->clients[d->v3_pointer_window-1].v3_pointer&DESK_V3_CLIP)) clip=d->clients[d->v3_pointer_window-1].v3_clip;
            if (x<clip.x) x=clip.x;
            if (x>=clip.x+clip.w) x=clip.x+clip.w-1;
            if (y<clip.y) y=clip.y;
            if (y>=clip.y+clip.h) y=clip.y+clip.h-1;
            d->mouse_x=(int32_t)x; d->mouse_y=(int32_t)y; desk_cursor_motion(d);
            /* fx-wormsmouse round 6 (review 4, finding 1): the warp's
             * receiver is the window at the new position, answered with the
             * WARP's token before its RESULT and taken in this same turn, as
             * Wine 10.0 server/queue.c set_cursor_pos runs inside the one
             * set_cursor request (queue_hardware_message:
             * find_hardware_message_window). A separate WINDOW_AT could be
             * answered in an earlier turn (desk_receive_turn reads at most
             * 16 packets a turn) before another client showed a window
             * there. USER queues the WM_MOUSEMOVE for it (protocol.h). */
            if (p.request) window_at_answer(d,peer,p.request,d->mouse_x,d->mouse_y,0);
        }
        desk_cursor_update(d); break;
    }
    case DESK_V3_LEASE:
        error=lease_request(d,i,&p);
        break;
    case DESK_V3_CRASH: case DESK_V3_RESTART: {
        if (d->v3_dialog_kind) { error=-EBUSY; break; }
        if (p.opcode==DESK_V3_RESTART && !d->v3_restart) { error=-ENOSYS; break; }
        char text[320];
        if (p.opcode==DESK_V3_CRASH) {
            struct ciuki_w32_fault fault={.kind=W32_REPORT_CRASH,.pid=c->pid,.code=p.flags,.eip=p.values[0]};
            snprintf(fault.exe,sizeof(fault.exe),"%s",p.title);snprintf(fault.module,sizeof(fault.module),"%s",p.title);
            desk_w32_fault_dialog(d,&fault);break;
        }
        else snprintf(text,sizeof(text),"%s",_("Setup wants to restart Windows. CiukiOS will close all Windows programs and finish the installation."));
        desk_shell_notice_dialog(d,_("Restart CiukiOS"),text,DU_DLG_ICON_INFO,2,c->pid,p.flags,NULL);
        break;
    }
    case DESK_CLOSE:
        v3_reply(d,peer,&p,0);
        { struct ciuki_message closed; desk_v3_message(&closed,DESK_CLOSED,0,0,id,generation); desk_queue(d,i,&closed); }
        for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].owner_id==c->window_id) desk_drop_client(d,k);
        desk_drop_client(d,i); return 0;
    case DESK_PING: {
        struct ciuki_message pong; desk_v3_message(&pong,DESK_PONG,4,0,id,generation); desk_put32(pong.data+16,p.serial); desk_queue(d,i,&pong); break;
    }
    case DESK_PONG:
        if (c->ping_pending && p.serial==c->serial) {
            if (c->unresponsive) {
                unresponsive_record(d,c,0,"pong");
                desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
                if (d->shell) desk_damage_add(&d->damage,desk_task_button(d,i),d->width,d->height);
            }
            c->ping_pending=c->ping_queued=0; c->unresponsive=0; c->next_ping_ns=d->now_ns+1000000000ull;
        }
        return 0;
    default: error=-EINVAL; break;
    }
    if (error) close_attachments(d,m,-1);
    v3_reply(d,peer,&p,error); return error;
}

int desk_v3_mode(const struct ciuki_display_info *info, unsigned w, unsigned h, unsigned bpp)
{
    if (!info || !w || !h || w>2048 || h>2048 || (bpp!=8 && bpp!=16 && bpp!=32) || info->mode_count>CIUKI_DISPLAY_MAX_MODES) return -EINVAL;
    int best=-1; unsigned best_integer=0, best_area=0, best_direct=0;
    for (unsigned k=0;k<info->mode_count;k++) {
        const struct ciuki_display_mode *m=&info->modes[k];
        if (!m->linear || m->width<w || m->height<h ||
            (m->bpp!=8 && m->bpp!=16 && m->bpp!=32) ||
            m->pitch<(unsigned)m->width*((m->bpp+7)/8)) continue;
        if (m->width==w && m->height==h && m->bpp==bpp) return m->id;
        unsigned scale=m->width/w, sy=m->height/h;
        unsigned integer=scale==sy && scale>=1 && scale<=3 && !(m->width%w) && !(m->height%h);
        /* fx-ddrawfix: an 8-bit hardware mode is a scaling target only when
         * no direct-colour mode fits (present_abi.h). */
        unsigned direct=m->bpp!=8;
        unsigned area=(unsigned)m->width*m->height;
        if (best<0 || direct>best_direct || (direct==best_direct && (integer>best_integer || (integer==best_integer && (area<best_area ||
            (area==best_area && m->bpp==bpp)))))) { best=(int)k; best_integer=integer; best_area=area; best_direct=direct; }
    }
    return best>=0 ? info->modes[best].id : -ENODEV;
}
/* fx-hlvideo: the window of I's application that still wants a lease,
 * I itself first; -1 if none. fx-deskfocus round 3: the application is the
 * thread, as in Wine, where DirectDraw's device takes WM_ACTIVATEAPP(TRUE) on
 * its focus window, i.e. when a window of that window's thread is activated
 * (win32u/input.c set_active_window sends it to the windows of the new
 * active window's thread; wined3d device_process_message). */
static int c_lease_wanted(const struct desktop *d, int i)
{
    if (i<0 || i>=DESK_CLIENTS) return -1;
    if (d->clients[i].v3_lease_wanted) return i;
    for (int k=0;k<DESK_CLIENTS;k++)
        if (k!=i && d->clients[k].v3_lease_wanted && desk_same_app_thread(d,k,i)) return k;
    return -1;
}
void desk_v3_reactivate(struct desktop *d, int i)
{
    if (d->display_recovery_state!=CIUKI_DISPLAY_RECOVERY_NORMAL) return;
    if (i<0 || d->v3_lease_state || d->power.state || d->sh.user_gate || d->sh.levels || d->sh.switcher || !d->v3_lease) return;
    /* fx-hlvideo: activating any window of the application regrants the
     * mode one of its windows still wants (its DirectDraw window, while the
     * program's own render window takes the activation). */
    int j=c_lease_wanted(d,i);
    if (j<0) {d->v3_reactivate_pending=0;return;}
    struct desk_client *c=&d->clients[j];
    /* Finish the restored desktop frame before suspending it again. Otherwise
     * a rapid activation can strand the restoration watchdog behind a healthy
     * new exclusive lease. Failed repaint defers regrant to heartbeat recovery. */
    if(d->v3_restoring) {
        d->v3_reactivate_pending=i+1;
        if(desk_redraw(d))return;
        v3_restore_poll(d,d->time_ns ? d->time_ns() : d->now_ns,0);
        if(d->v3_restoring)return;
    }
    d->v3_reactivate_pending=0;
    d->v3_lease_w=c->v3_lease_w;d->v3_lease_h=c->v3_lease_h;d->v3_lease_bpp=c->v3_lease_bpp;
    if (!++d->v3_lease_generation) ++d->v3_lease_generation;
    d->v3_lease_error=0;
    d->v3_lease_preferred_mode=c->v3_lease_mode;
    int error=d->v3_lease(d,c->pid,1,c->v3_lease_w,c->v3_lease_h,c->v3_lease_bpp,d->v3_lease_generation);
    d->v3_lease_preferred_mode=0;
    if (error) {d->v3_lease_error=error;v3_lease_event(d,j,0);return;}
    mode_show_end_app(d,c->pid,"granted");   /* fx-hlreturn round 7: before the restack, as lease_request */
    d->v3_lease_started=d->now_ns;
    desk_layout_cancel(d);
    if (d->v3_lease_state!=1) desk_gamekeys_lease(d,1,c->pid);   /* fx-gamekeys */
    d->v3_lease_state=1; d->v3_lease_window=c->window_id; d->v3_lease_pid=c->pid;
    exclusive_liveness(d);
    d->v3_lease_carrier=c->v3_lease_cds==2u ? c->window_id : 0;
    d->v3_lease_cds=c->v3_lease_cds!=0;
    d->v3_lease_drawable=d->v3_lease_carrier ? 0 : c->window_id; d->v3_lease_composed=0;
    d->v3_lease_w=c->v3_lease_w; d->v3_lease_h=c->v3_lease_h; d->v3_lease_bpp=c->v3_lease_bpp;
    v3_lease_event(d,j,1);
    desk_lease_pointer_confine(d);   /* q3vid */
    desk_v3_lease_restore(d,c->pid);  /* fx-alttab */
    desk_v3_restack(d);
}
/* fx-alttab: a full-screen program's windows when activation leaves it.
 *
 * Windows 98: a deactivated exclusive-mode DirectDraw program is minimised.
 * DirectDraw handles the window's WM_ACTIVATEAPP(FALSE): it restores the
 * desktop mode, marks the device lost and calls ShowWindow(SW_MINIMIZE) on
 * the device window unless the program asked for DDSCL_NOWINDOWCHANGES
 * (Wine 10.0 dlls/wined3d/device.c device_process_message ->
 * swapchain.c wined3d_swapchain_activate; Microsoft Learn,
 * IDirectDraw7::SetCooperativeLevel: NOWINDOWCHANGES "DirectDraw is not
 * allowed to minimize or restore the application window on activation").
 * ChangeDisplaySettings(CDS_FULLSCREEN) programs do it themselves: GLQuake
 * calls ShowWindow(SW_SHOWMINNOACTIVE) on WM_KILLFOCUS and
 * ChangeDisplaySettings(NULL, 0) on deactivation (id Software, Quake
 * WinQuake/gl_vidnt.c MainWndProc, AppActivate), Quake II
 * ShowWindow(SW_MINIMIZE) (Quake-2 win32/glw_imp.c GLimp_AppActivate).
 * Quake III does neither: it keeps Alt+Tab from leaving at all
 * (code/win32/win_wndproc.c WIN_DisableAltTab). On CiukiOS the desktop owns
 * the mode and takes it back from every program it deactivates (the lease
 * revoke), so it also gives every such program the DirectDraw window
 * policy: before this, the program's window stayed on the restored desktop
 * as its never-painted surface (owner, T23 upd12q: Quake III after
 * Alt+Tab left an 800x600 grey square).
 *
 * PID's application still holds or wants a full-screen mode (a window with
 * v3_lease_wanted: the lease it gets back when it is activated again,
 * c_lease_wanted). Its full-screen windows are minimised: the lease window
 * itself (DirectDraw's cooperative window, a GL drawable that leased the
 * mode) and every unowned popup that covers the leased screen from its
 * origin (the drawable of a ChangeDisplaySettings carrier). Only windows
 * with a taskbar button, so that the button, Alt+Tab or a click gives the
 * program back (desk_minimize, switcher_finish), which regrants its lease
 * (desk_focus -> desk_v3_reactivate). The program is told by CONFIGURE
 * (state 1), as by a taskbar minimise: USER updates WS_MINIMIZE and sends
 * WM_SIZE(SIZE_MINIMIZED). Its deactivation and the revoke were queued
 * before (desk_focus), in DirectDraw's order. No animation or sound: the
 * screen is being restored from the program's mode. */
static int lease_covers(const struct desk_client *c, uint32_t w, uint32_t h)
{
    if ((c->v3_style&3u)!=DESK_V3_POPUP || !c->v3_scale || !w || !h) return 0;
    struct desk_box b=desk_content(c);
    return b.x<=0 && b.y<=0 && (int64_t)b.x+b.w>=(int64_t)w*c->v3_scale &&
        (int64_t)b.y+b.h>=(int64_t)h*c->v3_scale;
}
void desk_v3_lease_minimize(struct desktop *d, uint32_t pid)
{
    if (!d->shell || !pid) return;
    int wanted=-1;
    for (int k=0;k<DESK_CLIENTS;k++)
        if (desk_lease_same_app(d,k,pid) && d->clients[k].version==DESK_V3_VERSION && d->clients[k].v3_lease_wanted &&
            (wanted<0 || d->clients[k].window_id==d->v3_lease_window)) wanted=k;
    if (wanted<0 || d->clients[wanted].v3_lease_keep) return;
    const struct desk_client *l=&d->clients[wanted];
    uint32_t window=l->window_id, w=l->v3_lease_w, h=l->v3_lease_h;
    for (int k=0;k<DESK_CLIENTS;k++) {
        struct desk_client *c=&d->clients[k];
        if (!desk_lease_same_app(d,k,pid) || c->version!=DESK_V3_VERSION || c->minimized || c->closing ||
            !desk_task_visible(c) || (c->window_id!=window && !lease_covers(c,w,h))) continue;
        if (d->drag>=0 && owner_root(d,d->drag)==k) d->drag=-1;
        desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
        c->minimized=1; c->v3_shown=0; c->v3_lease_minimized=1;
        desk_owned_show(d,k,0);
        desk_damage_add(&d->damage,desk_taskbar(d),d->width,d->height);
        v3_configure(d,k);
        desk_window_record(d,k,desk_window_state(d,k));
    }
}
/* fx-alttab: the other half of the policy. DirectDraw restores the window
 * it minimised when the program is activated again (NOWINDOWCHANGES: "not
 * allowed to minimize or restore the application window on activation").
 * Called with each grant that reactivation makes to PID's application; a
 * taskbar click or Alt+Tab has already restored the window it activates
 * (desk_minimize), this restores the others the deactivation minimised,
 * as when activation returns through another window of the program (its
 * console, a dialog), so the mode is never given back to an iconic window
 * whose program stops drawing while it is minimised. */
void desk_v3_lease_restore(struct desktop *d, uint32_t pid)
{
    for (int k=0;k<DESK_CLIENTS;k++) {
        struct desk_client *c=&d->clients[k];
        if (!c->v3_lease_minimized || !desk_lease_same_app(d,k,pid)) continue;
        c->v3_lease_minimized=0;
        if (c->minimized!=1 || c->closing) continue;
        c->minimized=0;
        desk_owned_show(d,k,1);
        desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
        desk_damage_add(&d->damage,desk_taskbar(d),d->width,d->height);
        v3_configure(d,k);
        desk_window_record(d,k,desk_window_state(d,k));
    }
}

/* Shared catalog identity for desktop launches and authenticated native peers. */
void desk_bind_application(struct desk_client *c,const struct desk_program *program)
{
    snprintf(c->application,sizeof(c->application),"%s",program->name);
    snprintf(c->application_path,sizeof(c->application_path),"%s",program->path);
    c->program=desk_program_kind(program->name);
    c->taskman=!strcmp(program->name,"tasks");
    c->sysapp=!strcmp(program->name,"sysinfo") || !strcmp(program->name,"sysmon") || !strcmp(program->name,"schedtask") || !strcmp(program->name,"resmeter");
    c->gfxdemo=!strcmp(program->name,"gfxdemo");
    c->dosbox=!strcmp(program->name,"dosbox");
    c->mixer=!strcmp(program->name,"mixer") || !strcmp(program->name,"music") || !strcmp(program->name,"terminal");
    c->awaiting_frame=desk_program_graphical(program->name);
}

/* identity comes only from the kernel query for this accepted link, never
 * from HELLO, argv or a client-supplied window title. */
int desk_w32_accept_client(struct desktop *d,uint32_t pid,int fd,const struct ciuki_w32_native_identity *identity)
{
    int i=desk_add_client(d,fd);
    if(i<0)return i;
    struct desk_client *c=&d->clients[i];
    c->pid=pid;c->awaiting_frame=1;c->launch_feedback_remote=1;c->w32_client=1;
    if(identity && identity->pid==pid && identity->endpoint==(uint32_t)fd &&
       memchr(identity->path,0,sizeof(identity->path))) {
        for(unsigned k=0;k<d->program_count;k++)
            if(!strcmp(d->programs[k].path,identity->path)) {
                desk_bind_application(c,&d->programs[k]);
                break;
            }
    }
    return i;
}
