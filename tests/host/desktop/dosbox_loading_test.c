/* Run the production native client against an independent window/VM replay.
 * No QEMU or DOS execution claimed. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/desktop/protocol.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#undef ILL_ILLOPC
#undef FPE_INTDIV
#undef SEGV_MAPERR
#undef SEGV_ACCERR
#undef BUS_ADRALN
#include <signal.h>
#include <time.h>
#include <poll.h>
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <unistd.h>
#include "../../../apps/dosbox/program.h"
static int replay_close(int);
static int replay_clock(clockid_t, struct timespec *);
static int replay_poll(struct pollfd *,nfds_t,int);
#define close replay_close
#define clock_gettime replay_clock
#define poll replay_poll
#define main dosbox_main
#include "../../../apps/dosbox/dosbox.c"
#undef main
#undef close
#undef clock_gettime
#undef poll

static uint32_t screen[640 * 480];
static uint32_t guest_screen[640 * 480];
/* Clipboard transport/selection has its own G5 production fixture. This
 * lifecycle replay keeps it idle while checking G17 and G3 launch/close. */
void dos_clip_init(int channel,uint32_t *pixels) { assert(channel==3 && pixels==guest_screen); }
void dos_clip_vm(uint32_t id,uint32_t generation,uint32_t server) { (void)id; (void)generation; (void)server; }
int dos_clip_recv(struct ciuki_message *m) { return ciuki_channel_recv(3,m,DONTWAIT); }
int dos_clip_action(unsigned action) { assert(!action); return 0; }
int dos_clip_drop(const char *source)
{ (void)source; assert(!"loading replay must not dispatch a file drop"); return -EOPNOTSUPP; }
int dos_clip_input(const struct desk_packet *p) { (void)p; return 0; }
void dos_clip_tick(int focused) { (void)focused; }
void dos_clip_policy(int fast) { assert(fast==0 || fast==1); }
void dos_clip_focus(int focused) { assert(focused==0 || focused==1); }
int dos_clip_error(void) { return 0; }
int dos_clip_marking(void) { return 0; }
int dos_clip_pasting(void) { return 0; }
int dos_clip_dirty(void) { return 0; }
void dos_clip_destroy(void) {}
void dos_clip_settings(const char *typed) { (void)typed; }
int dos_clip_service(void) { return 0; }
/* fx-pif: the profile's QuickEdit/Exclusive mode and the TrueType font of
 * the Font page; this replay keeps the VGA raster (no face is installed). */
static int stub_quick_edit, stub_exclusive;
void dos_clip_modes(int quick_edit, int exclusive) { stub_quick_edit = quick_edit; stub_exclusive = exclusive; }
int dos_clip_exclusive(void) { return stub_exclusive; }
int dos_clip_quick_edit(void) { return stub_quick_edit; }
int ciuki_font_open(const char *path, struct ciuki_font_face **out) { (void)path; *out = NULL; errno = ENOENT; return -1; }
int ciuki_font_get_metrics(struct ciuki_font_face *f, struct ciuki_font_metrics *m) { (void)f; (void)m; errno = EINVAL; return -1; }
int ciuki_font_lookup(struct ciuki_font_face *f, uint32_t c, unsigned *g) { (void)f; (void)c; (void)g; errno = EINVAL; return -1; }
int ciuki_font_hmetrics(struct ciuki_font_face *f, unsigned g, int *a, int *b) { (void)f; (void)g; (void)a; (void)b; errno = EINVAL; return -1; }
int ciuki_font_raster(struct ciuki_font_face *f, unsigned g, unsigned e, struct ciuki_font_bitmap *b) { (void)f; (void)g; (void)e; (void)b; errno = EINVAL; return -1; }
void ciuki_font_bitmap_free(struct ciuki_font_bitmap *b) { (void)b; }

static unsigned surfaces;
static unsigned window_admitted, text_waits;
static uint64_t clock_ms, enter_ms, first_frame_ms;
static unsigned title_set, finished_panel, close_requests;
/* fx-dosfromwin: 59/60 run as 23 (the program returns 20 ms after its command)
 * in waited mode (DOS_RUN): 1 "Close on exit" on, 2 off. */
static int waited_case; static unsigned pipe_exits; static int32_t pipe_exit_status;
/* fx-openwith round 3 (66-68): the "?" prompt. The script is what the user does in it: 'x' types a character, 'E' presses Enter,
 * 'Q' Escape. 66/67 a program set to MS-DOS mode (the prompt is shown alone in a window with no VM, before the request),
 * 68 a program a Win32 caller waits for whose PIF parameters end in "?". */
static int ask_case, ask_early; static const char *ask_script=""; static unsigned ask_sent;
/* fx-instexit: 63-65 run as 59/60 with a guest that is not in the requested
 * working directory when the DOS Box reads it before typing the command:
 * 1 never (Close on exit on), 2 never (off), 3 only for its first 300 ms
 * (acc-installers a018db65: FreeCOM was still inside CD). */
static int directory_case; static unsigned session_reads; static uint64_t session_first_ms, session_last_ms;
static int phase, scenario, armed, entered, presents, damage_count, error_seen, closed;
static unsigned network_expected;
static int network_custom;
static unsigned error_idle_waits;
static unsigned nonvideo, timeout_waits, state_waits, last_events, nonvideo_presents;
static int input_refused;
static int focus_loss;
static int fs_command,fs_active,fs_panel_seen;
static uint64_t fs_until;
/* fx-dosfull scenarios 33-37 (a kernel with CIUKI_DOSVM_GRAPHICS): 33 the
 * game enters full screen at its first graphics mode and the user's Alt+Enter
 * back to the window is remembered; 34 a remembered Window starts windowed,
 * the user's Alt+Enter into full screen is remembered as graphics full screen
 * and a mode-change return enters again; 35 the display refuses (QEMU f3-29):
 * one request, no notice, no setting; 36 a mode-change return enters again,
 * a watchdog return waits for new video evidence; 37 a busy display retries.
 * fx-fsframe 45/46: timeout then first store/mode, 47: remembered Window,
 * 48: display fault, 49: timeout without new drawing evidence. */
static unsigned fs_calls,fs_user_in;
static int shipped_full, full_mode_change;
static int fs_hotkey,fs_error;
static uint64_t fs_first_call,fs_entered_at[4],fs_return_at;
static unsigned settings_phase, close_declined, f12_forwarded;
/* fx-stuckfire scenario 70: a press in the program's area, the pointer
 * over the toolbar (an exclusive-mouse window clips it to the whole client
 * area), then the release: the release is the program's, not a toolbar click. */
static unsigned stuckfire_case, stuckfire_step, stuckfire_presses, stuckfire_releases;
static unsigned session_registered, session_queries, session_answers, session_ends; /* G3 scenario 22 */
static unsigned save_full_notice, drive_full_notice; /* fx-dosc desktop C: */
/* Physical restart requests: 42 per-program warning, 43 global prompt,
 * 44 custom program profile. None creates a resident VM/window. */
static unsigned dos_mode_requests, dos_mode_flags, typed_downs, dos_policies;
static char dos_mode_command[DOSBOX_COMMAND_MAX+1];
static uint16_t typed_codes[512];
static unsigned bar_damage[256], bar_updates, full_damage, settings_damage, notice_seen, loading_seen, back_seen;
static uint64_t last_bar_at;
/* fx-4b: scenario 20 waits for the background check of the DOS system
 * files with progress; 21 is refused for a checksum mismatch. */
static unsigned image_polls, image_paints, checking_seen, pongs, damaged_seen, pre_create_waits;
static int last_permille = -1, vm_created;
/* fx-23: scenario 22 is a CREATE that stays in the kernel for 6 s (the T23
 * trial's was 53 s) while it waits for a fresh check of the DOS system
 * files; 23 is closed by the user during that CREATE. */
static volatile int create_entered, create_release;
static unsigned create_polls, create_pongs, create_checking, create_pulses, create_queries;
static uint64_t create_started_ms, create_released_ms;
static void real_sleep(void) { struct timespec t = {.tv_nsec = 1000000}; nanosleep(&t, NULL); }
static int creating(void) { return create_job.started && !__atomic_load_n(&create_job.done, __ATOMIC_ACQUIRE); }
static char console[256]; static unsigned console_at;
static const struct desk_theme replay_theme = {.face = 0xcccccc, .ink = 0, .select = 0x2266aa};
const struct desk_theme *desk_theme = &replay_theme;
static int replay_close(int fd) { assert(fd == 7 || fd == 8 || fd == 3); return 0; }
static int replay_clock(clockid_t id, struct timespec *t)
{ assert(id == CLOCK_MONOTONIC); t->tv_sec = (time_t)(clock_ms / 1000); t->tv_nsec = (long)(clock_ms % 1000) * 1000000; return 0; }
static int replay_poll(struct pollfd *fds,nfds_t n,int timeout)
{
    assert(n==1 && fds[0].fd==3 && fds[0].events==POLLIN);
    if (timeout==200) { assert(scenario==20 && !vm_created); pre_create_waits++; clock_ms+=200; fds[0].revents=0; return 0; }
    if (timeout==DOSBOX_CREATE_FIRST_MS || timeout==DOSBOX_CREATE_POLL_MS) {
        /* The window thread waits for the CREATE worker: never a spin. */
        assert(create_job.started); create_polls++; fds[0].revents=0;
        if (scenario==27 || scenario==28) {
            clock_ms+=(uint64_t)timeout;
            if (scenario==27 && clock_ms-create_started_ms>=6000 && create_pongs) { create_release=1; create_released_ms=clock_ms; }
            if (!create_release) return 0;
        }
        for (unsigned i=0;i<5000 && !__atomic_load_n(&create_job.done,__ATOMIC_ACQUIRE);i++) real_sleep();
        assert(__atomic_load_n(&create_job.done,__ATOMIC_ACQUIRE));
        return 0;
    }
    assert(timeout==-1);error_idle_waits++;clock_ms+=10000;fds[0].revents=POLLIN;return 1;
}
int ciuki_surface_create(uint32_t w, uint32_t h, uint32_t f)
{ assert(w == 640 && h == 480 && f == CIUKI_SURFACE_XRGB8888);
  if (surfaces) assert(window_admitted); /* no guest allocation before CREATE_WINDOW */
  return 7+(int)surfaces++; }
void *ciuki_surface_map(int fd, int prot)
{ assert((fd == 7 || fd==8) && prot == (PROT_READ | PROT_WRITE)); return fd==8 ? guest_screen : screen; }
int ciuki_surface_info(int fd,struct ciuki_surface_info *info)
{
    (void)fd; *info=(struct ciuki_surface_info){sizeof(*info),640,480,2560,CIUKI_SURFACE_XRGB8888,sizeof(screen)};
    return 0;
}
int ciuki_channel_send(int fd, const struct ciuki_message *m, uint32_t flags)
{
    assert(fd == 3 && !flags);
    const struct ciuki_surface_info info = {sizeof(info), 640, 480, 2560, CIUKI_SURFACE_XRGB8888, sizeof(screen)};
    struct desk_packet p; assert(desk_parse(m, 1, &info, &p));
    if (p.opcode==DESK_CREATE_WINDOW) { assert(surfaces==1 && m->fds[0]==7); window_admitted++; }
    if (p.opcode==DESK_DOS_PIPE_EXIT) { assert(waited_case && !pipe_exits++); pipe_exit_status=p.result; }
    if (p.opcode == DESK_DAMAGE) {
        damage_count++;
        unsigned x=desk_get32(m->data+4), y=desk_get32(m->data+8);
        unsigned w=desk_get32(m->data+12), h=desk_get32(m->data+16);
        if (w==400 && h==18) {
            assert(x==120 && y==272 && (!bar_updates || clock_ms-last_bar_at>=250));
            assert(clock_ms/1000<256 && ++bar_damage[clock_ms/1000]<=4);
            last_bar_at=clock_ms; bar_updates++;
        } else if (w==480 && h==280) {
            assert(x==80 && y==120); settings_damage++;
        } else if (fs_panel_seen && h==480) { assert(!y); full_damage++; }
        else if (presents && h!=480) {
            /* Every incremental Fit row must cover a changed guest row,
             * including a changed second/third contributor (fx-dosfit). */
            assert(y>=DOSBOX_TOOLBAR && y+h<=480);
            for (unsigned row=y;row<y+h;row++) {
                unsigned begin=(row-DOSBOX_TOOLBAR)*480u, end=begin+480u;
                int changed=0;
                for (unsigned source=begin/DOSBOX_VIEW_HEIGHT;source*DOSBOX_VIEW_HEIGHT<end;source++) {
                    if (scenario==0) changed|=source<8 || (source>=16 && source<24) || (source>=264 && source<272);
                    else changed|=source==1 || source==17 || source==265;
                }
                assert(changed);
            }
        } else { assert(screen[0] == replay_theme.face); full_damage++; }
    }
    /* G3 lifecycle packets and fx-23 CREATE worker packets share this channel. */
    if (p.opcode==DESK_CLOSE_ACK) { assert(scenario==12 && p.flags==DESK_CLOSE_DOS_ACTIVE); close_declined++; }
    if (p.opcode==DESK_DOS_MODE) {
        assert(((scenario>=42 && scenario<=44) || scenario>=50) && !dos_mode_requests++ && p.serial==1);
        if(scenario==66) assert(!strcmp(p.argument,"C:\\SHORT~7\\GAME.EXE -fast x") && (p.flags&DESK_DOS_MODE_GUEST)==0);
        if(scenario==50) assert(!strcmp(p.argument,"C:\\SHORT~7\\GAME.EXE -fast"));
        if(scenario==51) {
            unsigned a=desk_get32(m->data+12),k=desk_get32(m->data+16+a);
            unsigned at=20+a+k;
            assert(m->length==at+4+strlen("C:\\GAMEDATA"));
            assert(desk_get32(m->data+at)==strlen("C:\\GAMEDATA"));
            assert(!memcmp(m->data+at+4,"C:\\GAMEDATA",strlen("C:\\GAMEDATA")));
        }
        if(scenario>=50 && scenario!=57)assert(!strcmp(p.profile_key,"C:\\LONG FOLDER\\GAME.EXE"));
        if(scenario>=50)assert(!(p.flags&DESK_DOS_MODE_GUEST));   /* physical aliases, never DOS-window paths */
        dos_mode_flags=p.flags; snprintf(dos_mode_command,sizeof(dos_mode_command),"%s",p.argument);
    }
    if (p.opcode==DESK_DOS_POLICY && scenario>=43) {
        dos_policies++;
        assert(p.values[2]==DOSBOX_RUN_NORMAL);
        assert(p.values[1]==(scenario==44 ? ('D'|0x600u) : 0u));
    }
    if (p.opcode==DESK_SESSION_ANSWER) {
        if (!p.serial) { assert(p.flags==DESK_SESSION_AGREE && !session_registered); session_registered++; }
        else { assert((scenario==22 || scenario==26) && p.serial==5 && p.flags==(scenario==26 ? DESK_SESSION_AGREE : DESK_SESSION_DOS_ACTIVE) && session_registered); session_answers++; }
    }
    /* dosbox: EXIT with "Close on exit" off (30); a program that ended before
     * it was shown or in its first seconds (23, 24, 32). */
    if (p.opcode==DESK_SET_TITLE) {
        assert((scenario==23 || scenario==24 || scenario==30 || scenario==32) && !strcmp(p.title,"Finished - DOOM"));
        title_set++;
    }
    if (p.opcode==DESK_PONG && (scenario==27 || scenario==28)) { assert(creating() && desk_get32(m->data+4)==78); create_pongs++; }
    else if (p.opcode==DESK_PONG) { assert(scenario==20 && !vm_created && desk_get32(m->data+4)==77); pongs++; }
    if (p.opcode==DESK_DAMAGE && creating() && desk_get32(m->data+12)==400 && desk_get32(m->data+16)==18) create_pulses++;
    return 0;
}
int ciuki_channel_recv(int fd, struct ciuki_message *m, uint32_t flags)
{
    assert(fd == 3 && flags == DONTWAIT);
    if ((scenario==27 || scenario==28) && creating() && phase>=2 && !create_pongs && clock_ms-create_started_ms>=1000) {
        desk_message(m, DESK_PING, 8); desk_put32(m->data + 4, 78);
        m->data[0] = DESK_SHELL_VERSION; m->sender_pid = 999; return (int)m->length;
    }
    if (scenario==28 && creating() && create_pongs && clock_ms-create_started_ms>=2000) {
        desk_message(m, DESK_CLOSE_REQUEST, 4); phase++;
        m->data[0] = DESK_SHELL_VERSION; m->sender_pid = 999; return (int)m->length;
    }
    if (scenario==20 && !vm_created && image_polls==3 && !pongs) {
        desk_message(m, DESK_PING, 8); desk_put32(m->data + 4, 77);
        m->data[0] = DESK_SHELL_VERSION; m->sender_pid = 999; return (int)m->length;
    }
    if (!phase) {
        desk_message(m, DESK_CONFIGURE, 12); desk_put32(m->data + 4, 640); desk_put32(m->data + 8, 480);
        phase++;
    } else if (phase == 1) {
        desk_message(m, DESK_FOCUS, 8); desk_put32(m->data + 4, 1); phase++;
    } else if (ask_case && ask_sent<strlen(ask_script) && (scenario>=66 || presents || (ask_early && vm_created))) {   /* with a VM, once its window is shown (keys are ignored while loading) */
        char c=ask_script[ask_sent++];
        desk_message(m,DESK_KEY,44);
        desk_put32(m->data+16,c=='x' ? CIUKI_INPUT_TEXT : CIUKI_INPUT_KEY);
        desk_put32(m->data+28,c=='x' ? 'x' : c=='E' ? CIUKI_KEY_ENTER : CIUKI_KEY_ESCAPE);
        desk_put32(m->data+32,c=='x' ? 0 : 1);
    } else if (ask_case && scenario>=66 && scenario<=67) { errno = EAGAIN; return -1; }   /* nothing else comes: the prompt ends the process */
    else if (focus_loss == 1) {
        desk_message(m, DESK_FOCUS, 8); desk_put32(m->data + 4, 0);
        clock_ms += 120001; focus_loss++;
    } else if (focus_loss == 2) {
        desk_message(m, DESK_FOCUS, 8); desk_put32(m->data + 4, 1); focus_loss++;
    } else if (scenario==8 && presents && !fs_command) {
        fs_command=1; desk_message(m,DESK_DOS_FULLSCREEN,4);
    } else if (stuckfire_case && presents && entered && stuckfire_step<4) {
        unsigned step=stuckfire_step++;
        if (step==0 || step==2) {
            desk_message(m,DESK_MOTION,44); desk_put32(m->data+16,CIUKI_INPUT_MOTION);
            desk_put32(m->data+32,100); desk_put32(m->data+36,step ? 10u : 200u);   /* 10: over the toolbar */
        } else {
            desk_message(m,DESK_BUTTON,44); desk_put32(m->data+16,CIUKI_INPUT_BUTTON);
            desk_put32(m->data+28,CIUKI_BUTTON_LEFT); desk_put32(m->data+32,step==1);
        }
    } else if (scenario==11 && presents && !settings_phase++) {
        desk_message(m,DESK_KEY,44); desk_put32(m->data+16,CIUKI_INPUT_KEY);
        desk_put32(m->data+28,CIUKI_KEY_F12); desk_put32(m->data+32,1);
    } else if ((scenario==22 || scenario==26) && presents && clock_ms > enter_ms+650 && !session_queries) {
        desk_message(m,DESK_QUERY_END_SESSION,12); desk_put32(m->data+4,5); session_queries++;
    } else if ((scenario==22 || scenario==26) && session_answers==1 && !session_ends) {
        desk_message(m,DESK_END_SESSION,16); desk_put32(m->data+4,5); desk_put32(m->data+8,1); session_ends++;
    } else if (scenario==22 || scenario==26) { errno = EAGAIN; return -1; }
    else if (scenario==43) { errno = EAGAIN; return -1; }   /* EXIT closes the MS-DOS mode session */
    else if ((scenario==31 || scenario==44) && clock_ms < enter_ms+20000) { errno = EAGAIN; return -1; } /* the program's return closes it */
    else if ((presents && (!ask_early || entered) && clock_ms > (scenario==8 ? fs_until+3300 : scenario==32 ? enter_ms+2650 : scenario>=33 ? enter_ms+5000 : enter_ms+650)) ||
             (error_seen && clock_ms > 5000)) {
        desk_message(m, DESK_CLOSE_REQUEST, 4); phase++; close_requests++;
    } else { errno = EAGAIN; return -1; }
    m->data[0] = DESK_SHELL_VERSION; m->sender_pid = 999;
    return (int)m->length;
}
static unsigned drive_exports,drive_discards;
int ciuki_dosvm(uint32_t op, struct ciuki_dosvm_command *c)
{
    assert(c->version == 1 && c->size == sizeof(*c));
    if (op == CIUKI_DOSVM_DRIVE_EXPORT || op == CIUKI_DOSVM_DRIVE_ABSORB) {
        struct ciuki_dosvm_drive_image *r=dosbox_drive_check_record;
        assert((scenario==61 || scenario==62) && r && c->text.capacity==sizeof(*r) && r->version==1 && r->size==sizeof(*r) && !r->game);
        if (op == CIUKI_DOSVM_DRIVE_EXPORT) {
            drive_exports++; assert(!r->flags);
            if (scenario==62) { errno=ENOSPC; return -1; }
            r->header_lba=4096; r->disk_sectors=262144; r->runs=2; r->nonce[0]=7; return 0;
        }
        assert(r->flags==CIUKI_DOSVM_DRIVE_DISCARD); drive_discards++; return 0;
    }
    /* fx-bc-dos2: PIF lookup along the private AUTOEXEC PATH; no private C: here. */
    if (op == CIUKI_DOSVM_PRIVATE_FILE) { assert(!c->id && !c->generation); errno = ENOENT; return -1; }
    if (op == CIUKI_DOSVM_IMAGE_QUERY) {
        assert(!c->id && !c->generation && !c->state && !c->changed && !c->launch.game);
        c->state = CIUKI_DOSVM_IMAGE_UNCHECKED;
        if (scenario==20) {
            assert(!vm_created);
            c->state = image_polls < 6 ? CIUKI_DOSVM_IMAGE_VERIFYING : CIUKI_DOSVM_IMAGE_VERIFIED;
            c->changed = image_polls < 6 ? image_polls * 180u : 1000u;
        }
        if (scenario==21) c->state = image_polls ? CIUKI_DOSVM_IMAGE_MISMATCH : CIUKI_DOSVM_IMAGE_UNCHECKED;
        if ((scenario==27 || scenario==28) && creating()) {
            /* CREATE joined a fresh check: 30/60/90 %, then verified. */
            create_queries++;
            if (create_queries<=3) { c->state=CIUKI_DOSVM_IMAGE_VERIFYING; c->changed=create_queries*300u; }
            else c->state=CIUKI_DOSVM_IMAGE_VERIFIED;
            return 0;
        }
        image_polls++;
        return 0;
    }
    if (op == CIUKI_DOSVM_CREATE) {
        assert(c->surface_fd == 8);
        assert(c->launch.game==(scenario==6 || scenario==43 || network_custom || waited_case || ask_early ? 0u : 2u));
        assert(dosvm_launch_network(c)==network_expected);
        assert(c->launch.kernel==CIUKI_DOSVM_UNIFIED);
        assert(c->launch.memory==CIUKI_DOSVM_MEMORY_PAGED);
        if (scenario==20) assert(image_polls==7 && image_paints==6 && phase>=2);
        if (scenario == 2 || scenario==9 || scenario==21) { errno = scenario==2 ? ENOMEM : EIO; return -1; }
        if (scenario==27 || scenario==28) {
            create_started_ms=clock_ms; create_entered=1;
            for (unsigned i=0;i<20000 && !create_release;i++) real_sleep();
            assert(create_release);
            if (scenario==28) { errno=EINTR; return -1; }   /* the owner stopped */
        }
        c->id = 1; c->generation = 9; vm_created = 1; return 0;
    }
    assert(c->id == 1 && c->generation == 9);
    switch (op) {
    case CIUKI_DOSVM_BACKGROUND: assert(c->focused==(scenario==43 || scenario==44)); return 0;   /* MS-DOS mode: exclusive */
    case CIUKI_DOSVM_POLICY: assert(!c->policy.marking && c->policy.idle_sensitivity==50); return 0;
    case CIUKI_DOSVM_WAIT_PRESENT:
        assert(c->wait.timeout_ms==7 || c->wait.timeout_ms==CIUKI_DOSVM_WAIT_MAX_MS);
        if (c->wait.timeout_ms==7) text_waits++;
        /* timeout_ms is a maximum, not the producer period. VIDEO/STATE
         * wake early; only an actual TIMEOUT consumes the full deadline. */
        clock_ms+=nonvideo==1 || c->wait.timeout_ms<15 ? c->wait.timeout_ms : 15; c->wait.frame_ms=15;
        c->wait.events=nonvideo==1 ? CIUKI_DOSVM_EVENT_TIMEOUT : nonvideo==2 ? CIUKI_DOSVM_EVENT_STATE : CIUKI_DOSVM_EVENT_VIDEO;
        last_events=c->wait.events;
        timeout_waits+=last_events==CIUKI_DOSVM_EVENT_TIMEOUT;
        state_waits+=last_events==CIUKI_DOSVM_EVENT_STATE;
        return 0;
    case CIUKI_DOSVM_FOCUS:
        if (scenario==20 && !presents) assert(c->focused);  /* focus seen during the check */
        return 0;
    case CIUKI_DOSVM_FULLSCREEN:
        fs_calls++;
        if (scenario==19) { assert(!c->focused); fs_command=1; return 0; }
        if (scenario>=33) {
            assert(c->focused && !fs_active && fs_calls<=4);
            if (scenario==34) assert(fs_user_in);   /* a remembered Window never enters by itself */
            if (scenario==35) return 0;              /* DISPLAY_FULLSCREEN_WINDOWED: success, still windowed */
            if (scenario==37 && fs_calls==1) { fs_first_call=clock_ms; errno=EBUSY; return -1; }
            if (scenario==37) assert(clock_ms>=fs_first_call+DOSBOX_AUTO_RETRY_MS);
            fs_entered_at[fs_calls-1]=clock_ms;
            fs_error=0;
            fs_active=1; fs_hotkey=0;
            fs_until=clock_ms+(shipped_full ? 100000u : scenario==36 || (scenario>=45 && fs_calls==1) ? 400u : scenario==33 || (scenario==43 && fs_calls==1) ? 1000u : 100000u);
            return 0;
        }
        assert(scenario==8 && c->focused); fs_active=1; fs_until=clock_ms+100; return 0;
    case CIUKI_DOSVM_STATUS:
        c->state = clock_ms < 300 ? CIUKI_DOSVM_BOOTING : CIUKI_DOSVM_RUNNING;
        c->changed = armed ? 0 : CIUKI_DOSVM_VIDEO_READY;
        c->video_mode = 3;
        if (scenario == 1 && clock_ms >= 200) { c->state = CIUKI_DOSVM_STOPPED; c->reason = 2; strcpy(c->name, "Disk read error"); }
        if (entered && clock_ms > enter_ms + 500) {
            if (scenario == 3) { c->changed = CIUKI_DOSVM_LAUNCH_FAILED; strcpy(c->name, "Bad command or file name"); }
            else if (scenario != 5) { c->changed = CIUKI_DOSVM_VIDEO_READY; c->video_mode = scenario == 4 ? 3 : 19; }
        }
        if (scenario>=33) {
            if (c->video_mode==19) {
                c->changed|=CIUKI_DOSVM_GRAPHICS;
                if (shipped_full && fs_active) { assert(fs_calls==1); full_mode_change=1; }
            }
            if (scenario==34 && !fs_user_in && entered && clock_ms>enter_ms+700) {
                /* The user's Alt+Enter in the window (the kernel's input path). */
                fs_user_in=1; fs_active=1; fs_hotkey=1; fs_until=clock_ms+300;
            }
            if (shipped_full && fs_active && entered && clock_ms>enter_ms+1000) fs_until=clock_ms;
            if (fs_active && clock_ms>=fs_until) {
                fs_active=0; if (!fs_return_at) fs_return_at=clock_ms;
                if (scenario==33 || scenario==43) fs_hotkey=1;     /* the user's Alt+Enter back */
                else if (scenario==34 || (scenario==36 && fs_calls==1)) fs_hotkey=0; /* a VBE mode change */
                else if (scenario==36) { fs_hotkey=0; fs_error=ETIMEDOUT; }   /* the first-frame watchdog */
                else if (scenario>=45) { fs_hotkey=0; fs_error=scenario==48 ? EIO : ETIMEDOUT; }
            }
            if ((scenario==45 || scenario==46) && fs_error && clock_ms>=fs_return_at+1200) {
                /* The kernel's new store/mode evidence clears its timeout.
                 * State/VIDEO wakes before that must never re-enter. */
                assert(fs_calls==1);
                fs_error=0;
            }
            if (scenario==46 && fs_return_at && clock_ms<fs_return_at+1200) c->video_mode=0x0D;
            if (scenario==47 && entered && clock_ms>enter_ms+500)
                fs_error=clock_ms<enter_ms+2000 ? ETIMEDOUT : 0;
            /* 43: EXIT at the MS-DOS mode prompt; the kernel ends full screen with the VM. */
            if (scenario==43 && fs_calls==2 && clock_ms>=fs_entered_at[1]+1000) { fs_active=0; c->state=CIUKI_DOSVM_STOPPED; c->reason=0; }
            if (fs_hotkey) c->changed|=CIUKI_DOSVM_FULLSCREEN_HOTKEY;
            if (fs_error) { c->changed|=CIUKI_DOSVM_FULLSCREEN_REFUSED; c->reason=(uint32_t)fs_error; }
        }
        if (fs_active && clock_ms>=fs_until) fs_active=0;
        if (fs_active) c->changed|=CIUKI_DOSVM_FULL_SCREEN;
        else if (scenario==8 && fs_command) { c->changed|=CIUKI_DOSVM_FULLSCREEN_REFUSED; c->reason=EIO; }
        if (clock_ms>=(scenario==17 ? 700u : 300u) && !entered) c->changed|=CIUKI_DOSVM_SHELL_READY;
        if ((scenario==18 || scenario==19 || scenario==6) && presents) c->changed|=CIUKI_DOSVM_SAVE_FULL;
        if ((scenario==23 || scenario==24) && entered && clock_ms>enter_ms+20)
            c->changed=CIUKI_DOSVM_PROGRAM_RETURNED|CIUKI_DOSVM_SHELL_READY;
        if (waited_case && entered && clock_ms>enter_ms+20) c->exit_status=CIUKI_DOSVM_EXIT_VALID|0x0203;
        /* 31: a game shown for 12 s returns (Close on exit closes the window);
         * 32: a game shown at 0.5 s returns at 2 s (Wolfenstein 3-D's memory
         * error after its signon screen): the window stays, "Finished - DOOM". */
        if (((scenario==31 || scenario==44) && entered && clock_ms>enter_ms+12000) || (scenario==32 && entered && clock_ms>enter_ms+2000))
            c->changed|=CIUKI_DOSVM_PROGRAM_RETURNED|CIUKI_DOSVM_SHELL_READY;
        if (scenario==19 && presents && !fs_command) c->changed|=CIUKI_DOSVM_FULL_SCREEN;
        /* Decision 2026-10-24: EXIT at the prompt ends COMMAND, the wrapper writes
         * the control port and the VM stops with reason EXIT (0). */
        if ((scenario==29 || scenario==30) && presents && clock_ms>enter_ms+100) { c->state=CIUKI_DOSVM_STOPPED; c->reason=0; }
        return 0;
    case CIUKI_DOSVM_LAUNCH: assert(!armed); armed = 1; return 0;
    case CIUKI_DOSVM_INPUT:
        if (scenario==17) assert(clock_ms>=700);
        if ((scenario==43 || scenario==44) && c->event.value==1 && input_refused && typed_downs<512) typed_codes[typed_downs++]=(uint16_t)c->event.code;
        if (c->event.code==CIUKI_KEY_F12) { f12_forwarded++; return 0; }
        if (!input_refused++) { errno = EAGAIN; return -1; }
        if (stuckfire_case && c->event.type==CIUKI_INPUT_BUTTON && c->event.code==CIUKI_BUTTON_LEFT) {
            if (c->event.value) stuckfire_presses++; else stuckfire_releases++;
        }
        if (c->event.code == CIUKI_KEY_ENTER && c->event.value == 1) {
            if (armed && scenario == 7 && !focus_loss) { focus_loss = 1; errno = EACCES; return -1; }
            if (armed) { entered = 1; enter_ms = clock_ms; }
            else { assert(console_at < sizeof(console) - 1); console[console_at++] = '\n'; }
        }
        return 0;
    case CIUKI_DOSVM_PRESENT_BANDS:
        if (scenario==0 && c->presentation.flags) { errno=EINVAL;return -1; } /* legacy kernel */
        if (!(last_events&CIUKI_DOSVM_EVENT_VIDEO)) { assert(c->presentation.redraw); nonvideo_presents++; }
        if (scenario != 6 && scenario != 43 && !ask_case) assert(entered && clock_ms > enter_ms + (scenario==23 || scenario==24 ? 20u : 500u) && !error_seen);
        if (!presents) first_frame_ms=clock_ms;
        presents++;
        c->changed = 1;
        if(c->presentation.flags==CIUKI_DOSVM_PRESENT_SCANLINES) {
            memset(&c->scanlines,0,sizeof(c->scanlines));
            c->scanlines.bits[0]=(1u<<1)|(1u<<17);c->scanlines.bits[265/32]=1u<<(265%32);
        } else { c->presentation.bands[0] = 5; c->presentation.bands[1] = 2; }
        return 0;
    case CIUKI_DOSVM_SESSION:
        /* The explicit startup checks the guest's directory before typing the command. */
        assert((waited_case || ask_early) && !armed && !entered);
        if (!session_reads++) session_first_ms=clock_ms;
        session_last_ms=clock_ms;
        snprintf(startup_guest_directory,sizeof(startup_guest_directory),
                 directory_case==1 || directory_case==2 || (directory_case==3 && clock_ms-session_first_ms<300) ? "D:\\" : "D:\\DOOM");
        return 0;
    case CIUKI_DOSVM_CLOSE:
        if (scenario==25) { errno=EBUSY; return -1; }
        if (scenario==12 && !close_declined) { errno=EBUSY; return -1; }
        closed++; return 0;
    default: assert(0); return -1;
    }
}
/* Rendering primitives are already independently tested by deskui_test.
 * The replay observes panel text and keeps VM pixels distinguishable. */
void du_fill(struct du_canvas *c, struct du_rect r, uint32_t colour)
{ assert(c->pixels == screen); for (int y = r.y; y < r.y + r.h; y++) for (int x = r.x; x < r.x + r.w; x++) screen[y * 640 + x] = colour; }
void du_edge(struct du_canvas *c, struct du_rect r, enum du_edge e) { (void)c; (void)r; (void)e; }
void du_text_fit(struct du_canvas *c, int x, int y, int w, const char *s, uint32_t colour)
{
    (void)c; (void)x; (void)y; (void)w; (void)colour;
    assert(!strstr(s,"DOS kernel, memory and network"));
    if (!strcmp(s,"Full screen unavailable")) notice_seen++;
    if (!strcmp(s,"Back in the window")) back_seen++;   /* f3-61: the kernel ended full screen itself */
    if (!strcmp(s,"Game data is full")) save_full_notice++;
    if (!strcmp(s,"Drive C: is full")) drive_full_notice++;
    if (!strncmp(s,"Loading ",8)) loading_seen++;
    if (!strncmp(s,"Checking the DOS system files: ",31)) { assert(scenario==20 || scenario==27 || scenario==28); checking_seen++; }
    if (!strcmp(s,"The DOS system files are damaged (checksum mismatch).")) damaged_seen++;
    if (!strcmp(s,"Running full screen — Alt+Enter to return")) fs_panel_seen++;
    if (!strcmp(s, "Unable to start") || !strcmp(s, "Program did not start") || !strcmp(s, "Startup timed out")) error_seen++;
}
int du_text_width(const char *s) { return (int)strlen(s)*7; }
const char *du_icon_name(const char *name) { assert(!strcmp(name, "program:dosbox")); return "utilities-terminal"; }
const struct du_icon *du_icon(const char *name, unsigned size)
{ assert(name && (size == 32 || size == 16)); return NULL; }
void du_icon_draw(struct du_canvas *c, int x, int y, const struct du_icon *icon, enum du_icon_mode mode)
{ (void)c; (void)x; (void)y; (void)icon; (void)mode; }
void desk_paint_frame(struct desk_paint *p,int x,int y,int w,int h,const struct desk_frame_style *s)
{ (void)p; (void)x; (void)y; (void)w; (void)h; if (s->title && !strcmp(s->title,"Finished - DOOM")) finished_panel++; }
struct du_rect du_intersection(struct du_rect a,struct du_rect b) { (void)b; return a; }
void du_text_font(struct du_canvas *c,int font,int x,int y,const char *s,uint32_t ink)
{ (void)font; du_text_fit(c,x,y,350,s,ink); if (!strcmp(s,"DOS kernel, memory and network")) c->pixels[y*640+x]=0x123456; }
int du_text_wrap(struct du_canvas *c,struct du_rect b,const char *s,uint32_t ink)
{
    du_text_fit(c,b.x,b.y,b.w,s,ink); return 1;
}
void du_progress_paint(struct du_canvas *c,struct du_rect b,int value,int total,uint64_t phase)
{
    (void)c; assert(b.x==120 && b.y==272 && b.w==400 && b.h==18);
    if (total && creating()) {         /* fx-23: the check CREATE waits for */
        assert((scenario==27 || scenario==28) && total==1000 && value>last_permille && !phase);
        last_permille=value; create_checking++; return;
    }
    if (total) {                       /* fx-4b determinate progress of the check */
        assert(scenario==20 && total==1000 && value>=0 && value<=1000 && value>last_permille && !phase);
        last_permille=value; image_paints++; return;
    }
    assert(!value); assert(!phase || phase==clock_ms);
}
void du_well(struct du_canvas *c,struct du_rect b,uint32_t ink) { du_fill(c,b,ink); }
int du_clipboard_set_n(const char *s,size_t n) { (void)s;(void)n; assert(0); return -1; }
const char *du_clipboard_get(void) { assert(0); return ""; }
int main(int argc, char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    assert(argc == 2 || argc == 3); scenario = atoi(argv[1]);
    if (argc==3) { nonvideo=(unsigned)atoi(argv[2]); assert(nonvideo==1 || nonvideo==2); }
    assert(scenario>=0 && scenario<=70);
    if (scenario>=63 && scenario<=65) { directory_case=scenario-62; scenario=directory_case==2 ? 60 : 59; }
    if (scenario==61 || scenario==62) {
        /* fx-gap61 DOS-9: the area self-test's CiukiDOS drive check exports
         * the user's drive (namespace 0) and drops the image; an export that
         * fails (62: no space) is reported, nothing is dropped. */
        char *check[]={"dosbox","--ciukidos-drive-check"};
        int result=dosbox_main(2,check);
        assert(result==(scenario==61 ? 0 : 1) && drive_exports==1 && drive_discards==(scenario==61 ? 1u : 0u));
        assert(!vm_created && !surfaces && !dos_mode_requests);
        printf("PASS fx-gap61 CiukiDOS drive check scenario=%d %s\n",scenario,scenario==61 ? "export then discard" : "export failure reported");
        return 0;
    }
    if (scenario==66 || scenario==67) {
        /* fx-openwith round 3: the arguments of a program set to MS-DOS mode end in "?". Windows asks for the parameters before the
         * computer restarts: a window with the prompt and no VM; OK requests CiukiDOS mode with the answer after the arguments
         * (the physical C: aliases), the close box or Escape requests nothing. */
        ask_case=1; ask_script=scenario==66 ? "xE" : "Q";
        struct dosbox_profile p; char path[192];
        assert(!dosbox_profile_default_key(&p,"C:\\LONG FOLDER\\GAME.EXE"));
        p.dosmode.enabled=1;strcpy(p.directory,"C:\\STALE");assert(!dosbox_profile_save(&p));
        char *request[]={"dosbox","--executable","D:\\SHORT~7\\GAME.EXE","--arguments","-fast ?",
            "--directory","D:\\GAMEDATA","--profile-key",p.key,
            "--physical-executable","C:\\SHORT~7\\GAME.EXE","--physical-directory","C:\\GAMEDATA"};
        int result=dosbox_main(13,request);
        assert(result==0 && dos_mode_requests==(unsigned)(scenario==66) && surfaces==1 && window_admitted==1 && !vm_created && !armed && !entered);
        assert(ask_sent==strlen(ask_script) && !pipe_exits);
        assert(!dosbox_profile_path(p.key,path,sizeof(path)) && !unlink(path));
        assert(!rmdir(DOSBOX_SETTINGS_DIR));
        printf("PASS fx-openwith round 3 \"?\" scenario=%d MS-DOS mode: prompt alone in a window, %s\n",scenario,
               scenario==66 ? "OK requests CiukiDOS mode with the answer" : "Escape requests nothing");
        return 0;
    }
    int suggest_case=0;
    if (scenario==69) {
        /* fx-openwith round 4: the CiukiDOS-mode suggestion of a program Apps.inf marks (windowed launch) is answered while the VM
         * shows (no "Loading" cover over it, as for the "?" prompt): Escape runs it in a window, so the command is typed after
         * the panel closes. Fixture: DOSBOX_PIF_ROOT is the scenario's folder with a copied Apps.inf. */
        suggest_case=1; ask_case=1; ask_early=1; ask_script="Q"; scenario=23;
        char inf[300],dir[300];
        snprintf(dir,sizeof(dir),"%s/Windows",DOSBOX_PIF_ROOT); (void)mkdir(DOSBOX_PIF_ROOT,0700); assert(!mkdir(dir,0700) || errno==EEXIST);
        snprintf(dir,sizeof(dir),"%s/Windows/Inf",DOSBOX_PIF_ROOT); assert(!mkdir(dir,0700) || errno==EEXIST);
        snprintf(inf,sizeof(inf),"%s/Apps.inf",dir);
        FILE *f=fopen(inf,"wb"); assert(f);
        static const char text[]="[PIF95]\r\ndoom.exe=%x%,,0,0,doom\r\n[doom]\r\nEnable=dos\r\n";
        assert(fwrite(text,1,sizeof(text)-1,f)==sizeof(text)-1 && !fclose(f));
        struct dosbox_profile p; char path[192];
        assert(!dosbox_profile_default_key(&p,"C:\\DOOM\\DOOM.EXE")); assert(!dosbox_profile_save(&p));   /* a stored profile: Apps.inf is not adopted, only suggested */
        char *offer[]={"dosbox","--name=DOOM","--executable","D:\\DOOM\\DOOM.EXE","--arguments","-config",
                       "--directory","D:\\DOOM","--profile-key","C:\\DOOM\\DOOM.EXE"};
        int result=dosbox_main(10,offer);
        assert(!result && ask_sent==1 && armed && presents && !dos_mode_requests && !error_seen);
        if (!dosbox_profile_path(p.key,path,sizeof(path))) (void)unlink(path);
        assert(!unlink(inf)); snprintf(dir,sizeof(dir),"%s/Windows/Inf",DOSBOX_PIF_ROOT); (void)rmdir(dir);
        snprintf(dir,sizeof(dir),"%s/Windows",DOSBOX_PIF_ROOT); (void)rmdir(dir); (void)rmdir(DOSBOX_PIF_ROOT);
        (void)rmdir(DOSBOX_SETTINGS_DIR);
        printf("PASS fx-openwith round 4 suggestion scenario=69 CiukiDOS-mode suggestion answered over the VM (no Loading cover), Escape runs in a window\n");
        return 0;
    }
    (void)suggest_case;
    int ask_waited=0;
    if (scenario==68) { ask_waited=1; ask_case=1; ask_script="Q"; scenario=59; }
    if (scenario==58) { shipped_full=1; scenario=33; }
    if (scenario==70) { stuckfire_case=1; scenario=4; }   /* fx-stuckfire: the plain launch, then the pointer script */
    if (scenario==59 || scenario==60) {
        /* fx-dosfromwin: a program a Windows caller waits for. Windows 98
         * closes its window when it ends with "Close on exit" (no early-exit
         * hold: the caller is waiting) and keeps "Finished - DOOM" without
         * it; the exit word goes to the desktop either way, and the DOS Box
         * exits with AL. Before, the DOS Box had no --waited mode (exit 2). */
        waited_case=scenario-58; scenario=23;
        struct dosbox_profile p; char path[192];
        assert(!dosbox_profile_default_key(&p,"C:\\DOOM\\DOOM.EXE"));
        if (waited_case==2) { p.close_on_exit=0; assert(!dosbox_profile_save(&p)); }
        char *waited[]={"dosbox","--name=DOOM","--waited","--executable","D:\\DOOM\\DOOM.EXE","--arguments","-config",
                        "--directory","D:\\DOOM","--profile-key","C:\\DOOM\\DOOM.EXE"};
        /* Option rules: --shell and --pif only with --waited, --pif absolute,
         * --waited only with an explicit program and never CiukiDOS mode. */
        char *shell_alone[]={"dosbox","--shell","--executable","C:\\COMMAND.COM","--arguments","","--directory","D:\\"};
        char *pif_relative[]={"dosbox","--waited","--pif","GAME.PIF","--executable","D:\\G.EXE","--arguments","","--directory","D:\\"};
        char *waited_bare[]={"dosbox","--waited","\\DOOM\\DOOM.EXE"};
        char *waited_dosmode[]={"dosbox","--waited","--dos-mode","--executable","D:\\G.EXE","--arguments","","--directory","D:\\"};
        struct { int argc; char **argv; } refused[]={{8,shell_alone},{10,pif_relative},{3,waited_bare},{9,waited_dosmode}};
        for (unsigned k=0;k<sizeof(refused)/sizeof(*refused);k++) {
            waited_mode=pipe_mode=dos_mode_session=0; memset(&startup,0,sizeof(startup));
            assert(dosbox_main(refused[k].argc,refused[k].argv)==2 && !surfaces && !vm_created);
        }
        waited_mode=pipe_mode=dos_mode_session=0; memset(&startup,0,sizeof(startup));
        char *waited_ask[]={"dosbox","--name=DOOM","--waited","--ask-parameters","--executable","D:\\DOOM\\DOOM.EXE","--arguments","-config ?",
                            "--directory","D:\\DOOM","--profile-key","C:\\DOOM\\DOOM.EXE"};
        int result=ask_waited ? dosbox_main(12,waited_ask) : dosbox_main(11,waited);
        if (ask_waited) {
            /* fx-openwith round 3: PIF parameters ending in "?" (the caller gave none): the prompt shows in the DOS Box; Escape starts
             * nothing, the waiting caller gets "did not run" at once ("Close on exit" is on) and the window closes. */
            assert(result==255 && pipe_exits==1 && pipe_exit_status==-ECANCELED && closed==1 && !armed && !entered && presents);
            assert(ask_sent==1 && !title_set && !error_seen);
            if (!dosbox_profile_path(p.key,path,sizeof(path))) (void)unlink(path);
            (void)rmdir(DOSBOX_SETTINGS_DIR);
            printf("PASS fx-openwith round 3 \"?\" scenario=68 waited program: prompt shown, Escape reported as not run, nothing typed, window closed\n");
            return 0;
        }
        if (directory_case==1 || directory_case==2) {
            /* fx-instexit: the command is never typed. The caller's wait ends
             * with the reason (ENOTDIR; the agent exits with 255) instead of
             * the window staying on "Loading DOOM..." for ever: at once with
             * "Close on exit", at the close of the "Program did not start"
             * panel without it. The directory was read again at the prompt
             * for DOSBOX_DIRECTORY_SETTLE_MS before the launch was given up. */
            assert(result==255 && pipe_exits==1 && pipe_exit_status==-ENOTDIR && closed==1 && !armed && !entered && !presents);
            assert(session_reads>=2 && session_last_ms-session_first_ms>=DOSBOX_DIRECTORY_SETTLE_MS && autorun_cancelled);
            assert(!title_set && loading_seen);
            if (directory_case==1) assert(!error_seen && !close_requests);
            else assert(error_seen==1 && close_requests==1 && error_idle_waits);
            if (!dosbox_profile_path(p.key,path,sizeof(path))) (void)unlink(path);
            (void)rmdir(DOSBOX_SETTINGS_DIR);
            printf("PASS fx-instexit waited scenario=%d working directory not entered: %s\n",62+directory_case,directory_case==1 ?
                   "ENOTDIR reported and the window closed (Close on exit)" :
                   "Program did not start panel, ENOTDIR reported at its close");
            return 0;
        }
        if (directory_case==3) assert(session_reads>=2 && session_last_ms-session_first_ms>=300 && !autorun_cancelled);
        assert(result==3 && pipe_exits==1 && pipe_exit_status==0x0203 && closed==1 && !error_seen);
        if (waited_case==1) assert(!title_set && !close_requests);
        else assert(title_set==1 && close_requests==1 && presents);
        if (!dosbox_profile_path(p.key,path,sizeof(path))) (void)unlink(path);
        (void)rmdir(DOSBOX_SETTINGS_DIR);
        if (directory_case==3) {
            printf("PASS fx-instexit waited scenario=65 a directory entered after the first read: the command is typed, exit word reported\n");
            return 0;
        }
        printf("PASS fx-dosfromwin waited scenario=%d %s\n",scenario+waited_case+35,waited_case==1 ?
               "Close on exit closes at the program's end, exit word reported, exit code AL" :
               "Close on exit off keeps Finished - DOOM until closed, exit word reported at the close");
        return 0;
    }
    if(scenario>=50) {
        struct dosbox_profile p;char path[192];
        assert(!dosbox_profile_default_key(&p,"C:\\LONG FOLDER\\GAME.EXE"));
        p.dosmode.enabled=scenario!=53;strcpy(p.directory,"C:\\STALE");assert(!dosbox_profile_save(&p));
        char *request[]={"dosbox","--executable","D:\\SHORT~7\\GAME.EXE","--arguments","-fast",
            "--directory","D:\\GAMEDATA","--profile-key",p.key,
            "--physical-executable","C:\\SHORT~7\\GAME.EXE","--physical-directory","C:\\GAMEDATA"};
        int refused=scenario==52 || scenario==54 || scenario==55 || scenario==56;
        if(scenario==52) {
            /* Older callers lack physical data: do not forward V86 D:. */
            assert(dosbox_main(9,request)==2);
        } else if(scenario==57) {
            /* The IPC limit applies to the complete record, including cwd. */
            char command[42],directory[97];
            memset(window.profile.key,'K',96);window.profile.key[96]=0;
            memset(command,'A',41);memcpy(command,"C:\\",3);command[41]=0;
            memset(directory,'B',96);memcpy(directory,"C:\\",3);directory[96]=0;
            assert(dos_mode_request(3,command,0,directory,0)==2 && !dos_mode_requests);
            command[40]=0;assert(!dos_mode_request(3,command,0,directory,0));
        } else {
            if(scenario==54)request[10]=""; /* no known physical assignment */
            if(scenario==55)request[12]="C:\\DATA%TEMP%";
            if(scenario==56)request[12]="D:\\DATA"; /* unsupported native volume */
            char *forced[14];memcpy(forced,request,sizeof(request));forced[13]="--dos-mode";
            int result=scenario==53 ? dosbox_main(14,forced) : dosbox_main(13,request);
            assert(result==(refused ? 2 : 0));
        }
        assert(dos_mode_requests==(unsigned)!refused && !vm_created && !surfaces);
        assert(!dosbox_profile_path(p.key,path,sizeof(path)) && !unlink(path));
        assert(!rmdir(DOSBOX_SETTINGS_DIR));
        printf("PASS fx-bc restart scenario=%d physical path and explicit Start in\n",scenario);return 0;
    }
    int network_scenario=scenario>=38 && scenario<=41 ? scenario : 0;
    if (scenario>=42 && scenario<=44) {
        /* fx-dosmode (dosmode.h, docs/design/dos-program-properties.md "MS-DOS mode"). */
        struct dosbox_dosmode mode; char path[192];
        dosbox_dosmode_default(&mode,"\\DOOM\\DOOM.EXE");
        mode.enabled=scenario!=43; mode.warn=scenario==42; mode.custom=scenario==44;
        if (scenario==44) {
            strcpy(mode.config,"DEVICE=C:\\SB\\CTSB16.SYS\nFILES=30");
            strcpy(mode.autoexec,"@ECHO OFF\nSET TEMP=C:\\TEMP\nLH C:\\DOS\\MSCDEX.EXE /D:CD");
        }
        assert(!dosbox_dosmode_save(&mode));
        if (scenario==44) {
            /* fx-dosmode-merge: PIF Run and hotkey coexist with Advanced.
             * A saved Minimized choice cannot hide the exclusive session. */
            struct dosbox_profile p; dosbox_profile_default(&p,"\\DOOM\\DOOM.EXE -config CIUKI.CFG");
            p.dosmode=mode; p.run=DOSBOX_RUN_MINIMIZED; p.hotkey='D'|0x600u;
            assert(!dosbox_profile_save(&p));
        }
        char *request[]={"dosbox","--name=DOOM","\\DOOM\\DOOM.EXE","-config","CIUKI.CFG"};
        char *prompt[]={"dosbox","--dos-mode","--name=MS-DOS Mode"};
        char *program[]={"dosbox","--dos-mode","--name=MS-DOS Mode","\\DOOM\\DOOM.EXE -config CIUKI.CFG"};
        int result=scenario==42 ? dosbox_main(5,request) : scenario==43 ? dosbox_main(3,prompt) : dosbox_main(4,program);
        assert(!result && !dosbox_dosmode_path(mode.key,path,sizeof(path)));
        if (scenario==43) assert(dosbox_dosmode_load(&mode)==1 && !mode.enabled);   /* a record of another program stays */
        if (scenario==44) {
            struct dosbox_profile p; char profile_path[192];
            dosbox_profile_default(&p,mode.key);
            assert(dosbox_profile_load(&p)==1 && p.run==DOSBOX_RUN_MINIMIZED && p.hotkey==('D'|0x600u) &&
                   p.screen==DOSBOX_SCREEN_GRAPHICS && !memcmp(&p.dosmode,&mode,sizeof(mode)));
            assert(!dosbox_profile_path(p.key,profile_path,sizeof(profile_path)) && !unlink(profile_path));
        }
        assert(!unlink(path));
        struct dosbox_profile stored; dosbox_profile_default(&stored,scenario==43 ? "" : "\\DOOM\\DOOM.EXE");
        assert(!dosbox_profile_load(&stored));   /* MS-DOS mode remembers no usage */
        (void)rmdir(DOSBOX_SETTINGS_DIR);
        /* fx-gap61 DOS-9: a program typed in the window names DOS-window
         * paths (GUEST); the empty prompt request names none. */
        assert(dos_mode_requests==1 && dos_mode_flags==((scenario==44 ? 0 : DESK_DOS_MODE_WARN)|(scenario==43 ? 0 : DESK_DOS_MODE_GUEST)));
        assert(!strcmp(dos_mode_command,scenario==43 ? "" : "\\DOOM\\DOOM.EXE -config CIUKI.CFG"));
        assert(!surfaces && !phase && !closed && !vm_created && !presents && !dos_policies && !fs_calls);
        printf("PASS fx-dosmode scenario=%d physical restart requested, original profile preserved, no VM/window or exclusive-session substitute\n",scenario);
        return 0;
    }
    if (network_scenario==40) {
        char *bad[]={"dosbox","--network=bogus","\\TRIAL\\GAME.EXE"};
        assert(dosbox_main(3,bad)==2 && !surfaces && !phase);
        puts("PASS dosbox loading replay: invalid network rejected before CREATE");return 0;
    }
    if (network_scenario) {
        network_expected=network_scenario==39 ? CIUKI_DOSVM_NETWORK_OFF : CIUKI_DOSVM_NETWORK_IPX;
        network_custom=network_scenario==41;scenario=0;
    }
    if (scenario>=13 && scenario<=16) {
        const char *options[]={"--dos-kernel=ciukidos","--dos-kernel=freedos-1.3","--dos-memory=locked","--dos-network=ipx"};
        char *refused[]={"dosbox",(char *)options[scenario-13]};
        assert(dosbox_main(2,refused)==2 && !phase && !closed && !presents);
        puts("PASS dosbox loading replay: retired kernel/settings CLI refused before VM/window creation");
        return 0;
    }
    char *launch[] = {"dosbox", "--name=DOOM", "\\DOOM\\DOOM.EXE", "-config", "CIUKI.CFG"};
    char *reference[]={"dosbox","--name=DOOM","--dos-kernel=unified","\\DOOM\\DOOM.EXE","-config","CIUKI.CFG"};
    char *network_launch[]={"dosbox","--name=DOOM",network_scenario==39 ? "--network=off" : "--network=ipx",
                            network_custom ? "\\TRIAL\\GAME.EXE" : "\\DOOM\\DOOM.EXE","-config","CIUKI.CFG"};
    char network_path[144];
    if (network_scenario==39) {
        assert(!mkdir(DOSBOX_SETTINGS_DIR,0700) || errno==EEXIST);
        assert(!dosbox_network_path(2,network_path,sizeof(network_path)));
        FILE *f=fopen(network_path,"wb");assert(f);
        static const char saved[]="network=ipx\n";
        assert(fwrite(saved,1,sizeof(saved)-1,f)==sizeof(saved)-1 && !fclose(f));
    }
    struct dosbox_profile profile;
    if (scenario==34 || scenario==47) assert(!dosbox_profile_usage_save("\\DOOM\\DOOM.EXE",DOSBOX_SCREEN_WINDOW));
    if ((scenario>=24 && scenario<=26) || scenario==30) {
        dosbox_profile_default(&profile,"\\DOOM\\DOOM.EXE -config CIUKI.CFG");
        if (scenario==24 || scenario==30) profile.close_on_exit=0; else profile.warn=0;
        assert(!dosbox_profile_save(&profile));
    }
    /* These cases exercise window/graphics policy, not the shipped game's
     * FULL default (fx-dosfsmode). Select that policy through real properties;
     * do not mutate the production catalog or bypass profile loading. */
    int baseline_profile=!shipped_full && scenario!=6 && scenario!=34 && scenario!=47 &&
        !((scenario>=24 && scenario<=26) || scenario==30);
    struct dosbox_profile baseline;
    if (baseline_profile) {
        dosbox_profile_default(&baseline,network_custom ? "\\TRIAL\\GAME.EXE" : "\\DOOM\\DOOM.EXE");
        baseline.screen=DOSBOX_SCREEN_GRAPHICS; baseline.command[0]=0;
        assert(!dosbox_profile_save(&baseline));
    }
    int selected=scenario==9 || scenario==10;
    int result = dosbox_main(network_scenario || selected ? 6 : scenario == 6 ? 1 : 5,
                            network_scenario ? network_launch : selected ? reference : launch);
    if (baseline_profile) {
        struct dosbox_profile after; char path[192];
        dosbox_profile_default(&after,baseline.key);
        assert(dosbox_profile_load(&after)==1);
        if (!after.saved_view) {
            /* Automatic entry/refusal/recovery never rewrites user properties. */
            assert(!memcmp(&after,&baseline,sizeof(after)));
            assert(!dosbox_profile_path(after.key,path,sizeof(path)) && !unlink(path));
        }
    }
    if (network_scenario==39) assert(!unlink(network_path) && !rmdir(DOSBOX_SETTINGS_DIR));
    if ((scenario>=24 && scenario<=26) || scenario==30) {
        char path[192]; assert(!dosbox_profile_path(profile.key,path,sizeof(path)) && !unlink(path));
        assert(!rmdir(DOSBOX_SETTINGS_DIR));
    }
    if (scenario==23 || scenario==24 || scenario==25 || scenario==26) {
        assert(!result && session_registered==1 && !error_seen && !close_declined);
        /* A program that returned 20 ms after its command, before any frame:
         * its text screen is shown in a "Finished - DOOM" window, whether or
         * not "Close on exit" is on (Windows 98 shows the program's output). */
        if (scenario==23 || scenario==24) assert(presents && closed==1 && title_set==1 && close_requests==1);
        if (scenario==25) assert(presents && !closed);
        if (scenario==26) assert(session_queries==1 && session_answers==1 && session_ends==1 && closed==1);
        printf("PASS G17 DOS program lifecycle: scenario=%d short EXEC keeps a Finished window, retain and per-program termination warning\n",scenario);
        return 0;
    }
    if (scenario==31 || scenario==32) {
        assert(!result && session_registered==1 && !error_seen && !close_declined && presents && closed==1);
        if (scenario==31) assert(!title_set && !close_requests && clock_ms>enter_ms+12000);
        else assert(title_set==1 && close_requests==1);
        printf("PASS G17 DOS program lifecycle: scenario=%d %s\n",scenario,scenario==31 ?
               "a program shown for 12 s closes its window on return (Close on exit)" :
               "a program that returned in its first seconds keeps the Finished - DOOM window");
        puts("PASS dosbox loading replay scenario"); return 0;
    }
    if (scenario==29 || scenario==30) {
        assert(!result && session_registered==1 && !error_seen && !close_declined && presents && closed==1);
        if (scenario==29) assert(!title_set && !finished_panel);
        else assert(title_set==1 && finished_panel>=1);
        printf("PASS EXIT at the DOS prompt: scenario=%d %s\n",scenario,
               scenario==29 ? "Close on exit on closes the window" : "Close on exit off keeps the Finished - DOOM window");
        puts("PASS dosbox loading replay scenario"); return 0;
    }
    if (scenario==28) {
        assert(!result && creating() && create_pongs==1 && !closed && !presents);
        create_release=1; du_job_finish(&create_job);
        printf("PASS fx-23 close during CREATE: window closed after %llu ms of CREATE, PING answered, no VM left\n",
               (unsigned long long)(clock_ms-create_started_ms));
        puts("PASS dosbox loading replay scenario=28"); return 0;
    }
    if (scenario==27) {
        assert(create_pongs==1 && create_checking==3 && last_permille==900 && create_pulses>=8);
        assert(create_polls>=60 && create_polls<=62);
        printf("PASS fx-23 slow CREATE: %llu ms in the kernel, PING answered, %u check paints to %d/1000, %u pulses, %u polls\n",
               (unsigned long long)(create_released_ms-create_started_ms),create_checking,last_permille,create_pulses,create_polls);
    } else assert(!create_pongs && !create_checking && create_polls<=1);
    if (scenario==11) assert(f12_forwarded==1 && !settings_damage);
    if (stuckfire_case) {
        assert(stuckfire_step==4 && stuckfire_presses==1 && stuckfire_releases==1);
        puts("PASS fx-stuckfire scenario=70 a release over the toolbar reaches the program whose press it took");
    }
    if (scenario==12) assert(close_declined==1);
    assert(session_registered==1);
    if (scenario==22) {
        assert(session_queries==1 && session_answers==1 && session_ends==1 && closed==1);
        puts("PASS G3 DOS session: registered, a running program answers DOS_ACTIVE (no Ctrl+C), END_SESSION closes the VM");
    }
    if (scenario==20) {
        assert(image_polls==7 && image_paints==6 && checking_seen>=6 && pongs==1 && pre_create_waits==6 && last_permille==900);
        printf("PASS fx-4b verify wait: %u progress paints to %d/1000, PING answered during the check, focus forwarded, %u ms\n",
               image_paints,last_permille,pre_create_waits*200u);
    } else assert(!image_paints && (scenario==22 || scenario==27 || !checking_seen) && image_polls==(scenario==21 || scenario==9 ? 2u : 1u));
    if (scenario==21) { assert(damaged_seen==1); puts("PASS fx-4b mismatch: CREATE EIO named as damaged DOS system files"); }
    if (scenario == 1 || scenario == 2 || scenario == 3 || scenario==9 || scenario==21)
        assert(result == 1 && error_seen && !presents && closed == (scenario != 2 && scenario!=9 && scenario!=21));
    else assert(!result && presents && !error_seen && closed == 1);
    if (scenario == 5) {
        /* fx-dosreveal: no frame for 60 s while the VM runs (a long batch
         * copy): the window is shown, not failed, as a Windows 98 DOS box. */
        assert(first_frame_ms >= 60000);
        printf("PASS fx-dosreveal: running VM without a frame revealed at %llu ms, no failure\n",(unsigned long long)first_frame_ms);
    }
    if (scenario == 0 || scenario == 4 || scenario == 7) assert(armed && entered && console_at == 1);
    if (scenario == 6) assert(!armed && !entered);
    if (scenario==8) assert(fs_command && fs_panel_seen && !fs_active && back_seen==1 && !notice_seen);
    else assert(!back_seen || scenario==36 || scenario>=45);
    if (scenario<33) assert(fs_calls==(scenario==8 ? 1u : scenario==19 ? (unsigned)fs_command : 0u));
    {
        /* fx-dosfull: what the DOS Box remembered for \DOOM\DOOM.EXE. */
        struct dosbox_profile stored; dosbox_profile_default(&stored,"\\DOOM\\DOOM.EXE");
        int loaded=dosbox_profile_load(&stored);
        if (scenario==8) {
            /* The window menu's Full screen at a text frame: the whole session. */
            assert(loaded==1 && stored.screen==DOSBOX_SCREEN_GRAPHICS && stored.saved_view &&
                   stored.saved_screen==DOSBOX_SCREEN_FULL && !stored.command[0]);
        } else if (scenario==22) {
            /* Orderly end-session persists the current view before VM close. */
            assert(loaded==1 && stored.saved_view && stored.saved_screen==DOSBOX_SCREEN_GRAPHICS && !stored.command[0]);
        } else if (scenario==33) {
            /* Entered by itself at the graphics mode; Alt+Enter back: Window. */
            assert(fs_calls==1 && fs_panel_seen);
            if (shipped_full) assert(fs_entered_at[0]<enter_ms && full_mode_change);
            else assert(fs_entered_at[0]>enter_ms+500 && fs_entered_at[0]<=enter_ms+600);
            assert(loaded==1 && stored.screen==(shipped_full ? DOSBOX_SCREEN_WINDOW : DOSBOX_SCREEN_GRAPHICS) && stored.saved_view &&
                   stored.saved_screen==DOSBOX_SCREEN_WINDOW && !stored.command[0] && !notice_seen);
        } else if (scenario==34) {
            assert(fs_user_in && fs_calls==1 && loaded==1 && stored.screen==DOSBOX_SCREEN_GRAPHICS && stored.saved_view &&
                   stored.saved_screen==DOSBOX_SCREEN_GRAPHICS && !stored.command[0]);
        } else if (scenario==35) {
            assert(fs_calls==1 && !fs_panel_seen && !notice_seen && !loaded && presents>3);
        } else if (scenario==36) {
            /* Re-entry waits for the focus to settle after the kernel's return. */
            assert(fs_calls==2 && fs_entered_at[1]>=fs_return_at+DOSBOX_AUTO_RETURN_MS && back_seen==1 && !loaded);
        } else if (scenario==37) {
            assert(fs_calls==2 && !loaded && fs_panel_seen);
        } else if (scenario==45 || scenario==46) {
            assert(fs_calls==2 && fs_entered_at[1]>=fs_return_at+1200 && !loaded && fs_panel_seen);
        } else if (scenario==47) {
            assert(!fs_calls && loaded==1 && stored.saved_view && stored.saved_screen==DOSBOX_SCREEN_WINDOW);
        } else if (scenario==48 || scenario==49) {
            assert(fs_calls==1 && !loaded && back_seen==1);
        } else assert(!loaded);
        if (loaded==1) { char path[192]; assert(!dosbox_profile_path(stored.key,path,sizeof(path)) && !unlink(path)); }
        (void)rmdir(DOSBOX_SETTINGS_DIR);
    }
    if (scenario>=33) printf("PASS fx-dosfull scenario=%d full-screen requests=%u (33 auto entry, Alt+Enter back remembered; 34 remembered Window, Alt+Enter remembered; 35 refusal: one request, window, nothing stored; 36 mode change re-enters, watchdog waits for video; 37 busy retried)\n",scenario,fs_calls);
    if (scenario>=45) printf("PASS fx-fsframe scenario=%d full-screen requests=%u\n",scenario,fs_calls);
    if (scenario==18 || scenario==19) assert(save_full_notice==1 && !drive_full_notice && presents && !error_seen);
    /* fx-dosc: a window without a Games title is told its own C: is full. */
    if (scenario==6) assert(drive_full_notice==1 && !save_full_notice && presents && !error_seen);
    if (scenario==19) assert(fs_command);
    if (error_seen) { assert(error_seen==1 && error_idle_waits==1);
        puts("PASS DOS error window: one infinite wait for 10 s modeled idle, close in one turn"); }
    /* fullscreen's static page shares the title; fx-4b: six progress pages and the Preparing page */
    if (scenario!=6) assert(loading_seen==(scenario==8 || scenario>=33 ? 1u+fs_panel_seen : scenario==20 ? 8u : scenario==27 ? 6u : 1u));
    assert(damage_count);
    if (scenario==0 && !nonvideo) {
        assert(first_frame_ms<=3000);
        printf("f3-63 client startup model: first_frame_ms=%llu (ready=300ms, guest first-frame work=500ms, CREATE excluded)\n",
               (unsigned long long)first_frame_ms);
    }
    if (nonvideo) {
        assert((nonvideo==1 ? timeout_waits : state_waits)>=4);
        assert(nonvideo_presents==(scenario==0 || scenario==5 ? 1u : scenario==8 ? 2u : 0u));
        printf("PASS no-VIDEO events: TIMEOUT=%u STATE=%u redraw_presents=%u scenario=%d\n",timeout_waits,state_waits,nonvideo_presents,scenario);
    }
    printf("PASS fx-doswinlag client: text_waits=%u window_admitted=%u before_guest_allocation=1\n",text_waits,window_admitted);
    printf("PASS dosbox loading replay scenario=%d full_damage=%u bar_updates=%u max_bar_per_second<=4 settings_damage=%u error_paints=%d notice_paints=%u loading_static=%u\n",
           scenario,full_damage,bar_updates,settings_damage,error_seen,notice_seen,loading_seen);
    return 0;
}
