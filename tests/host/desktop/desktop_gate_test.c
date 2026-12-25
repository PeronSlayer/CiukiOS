/* Production desktop test loop with deterministic syscall boundary fakes.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE 1
#include "desktop.h"
#include "../../../sdk/sysroot-overlay/include/ciuki/registry.h"
#undef DT_UNKNOWN
#undef DT_CHR
#undef DT_DIR
#undef DT_REG
#include <dirent.h>
#include "gate.h"
#include <ciuki/input.h>
#include <stdbool.h>
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <sys/syscall.h>
#undef ILL_ILLOPC
#undef FPE_INTDIV
#undef SEGV_MAPERR
#undef SEGV_ACCERR
#undef BUS_ADRALN
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <unistd.h>
#define CU_PTR(p) ((uintptr_t)(p))
/* Keep the production folder-ID/layout selection, replacing only the
 * selected common locations with this fixture's temporary directories. */
#include "profile.h"
static const char *links_common_roots[2];
static unsigned links_native_layout;
static const char *gate_profile_common_folder(uint32_t id)
{
    const char *path=profile_common_folder(id);
    if (!links_common_roots[0]) return path;
    assert(id==34 || id==36);
    const char *expected=id==36 ?
        (links_native_layout ? "/CiukiOS/Shared/Start Menu/Programs" : "/Windows/Start Menu/Programs") :
        (links_native_layout ? "/CiukiOS/Shared/Desktop" : "/Windows/Desktop");
    assert(path && !strcmp(path,expected));
    return links_common_roots[id==34];
}
static int output_fd=-1;
static bool poll_resources,poll_invalid,expect_resource_sleep;
static unsigned poll_resource_step,poll_resource_sleeps;
static int ciuki_error(uint32_t r) { return r >= (uint32_t)-4095 ? -(int32_t)r : 0; }
static uint32_t ciuki_raw_probe_report(uintptr_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
static void *gate_mmap(void *,size_t,int,int,int,off_t);
/* This host gate has no firmware screen-control/DPMS backend. */
__attribute__((unused)) static uint32_t gate_display_call(uintptr_t op,uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t e,uintptr_t f)
{ (void)op;(void)a;(void)b;(void)c;(void)e;(void)f;return (uint32_t)-ENOSYS; }
#define CU_CALL(n,b,c,d,s,i,p) gate_display_call(b,c,d,s,i,p)
#define CIUKI_RUNTIME_H
#define CIUKI_RAW_H
#define mmap gate_mmap
#define main desktop_main
#define profile_common_folder gate_profile_common_folder
static const char *games_registry="/missing/registry";
static int games_registry_fd=-1;
#define DESK_GAMES_REGISTRY games_registry
#include "recovery_status_fixture.h"   /* fx-followups9: desktop.c reads the boot number */
#include "../../../apps/desktop/desktop.c"
#undef profile_common_folder
/* The deterministic gate has no bundled-volume backend. */
static unsigned game_queries;
static int game_busy;
static unsigned game_removed;
int ciuki_dosvm(uint32_t op,struct ciuki_dosvm_command *c)
{if(op==CIUKI_DOSVM_GAME_QUERY){game_queries++;if(game_busy){errno=EBUSY;return -1;}c->state=game_removed&(1u<<(c->launch.game-1))?2:1;return 0;}errno=ENOSYS;return -1;}
/* fx-glwindow: the gate has no Win32 display transport (win32_presenter.c); a GPU window region request is
 * refused (ENOSYS) as in replay_desktop.c, and the client keeps presenting from RAM. */
int desk_drawable_kernel(struct desktop *d,struct ciuki_w32_display_args *a,struct ciuki_present_drawable *r)
{ (void)d;(void)a;(void)r;errno=ENOSYS;return -ENOSYS; }
/* This host gate has no FAT metadata backend (same contract as app_replay).
 * The launcher now references the SDK metadata call even in a shell build. */
int ciuki_file_info_get(const char *path,struct ciuki_file_info *out)
{ (void)path;(void)out;errno=ENOSYS;return -1; }
/* f4-18: desktop.c saves the master volume preference through libreg (sound_storage.c);
 * the gate exercises the display contract, so the harness supplies the persistence hook. */
int master_preference_save(const char *directory, unsigned left, unsigned right, unsigned mute)
{ (void)directory; (void)left; (void)right; (void)mute; return 0; }
int line_preference_save(const char *directory, const struct ciuki_mixer_line *line)
{ (void)directory; (void)line; return 0; }
/* sec-user-05: the gate has no profile session, so no saved session levels. */
int mixer_preferences_restore(int fd, int (*apply)(int, unsigned, void *, size_t))
{ (void)fd; (void)apply; return 0; }

#undef main
#undef mmap
/* f2-33: only the Task Manager scenario lists processes; not exercised here. */
int ciuki_proc_list(void *buffer, uint32_t bytes) { (void)buffer; (void)bytes; errno = ENOSYS; return -1; }
/* Gate/replay hosts leave audio hooks unset; the worker has its own host harness. */
void desk_sound_init(struct desktop *d) { (void)d; }
void desk_sound_results(struct desktop *d) { (void)d; }
/* Shell services the gate harness does not model: mixer control and power. */
int ciuki_devctl(int fd, uint32_t op, void *record, uint32_t size) { (void)fd; (void)op; (void)record; (void)size; errno = ENOSYS; return -1; }
int ciuki_power(uint32_t action) { (void)action; errno = ENOSYS; return -1; }
int ciuki_power_status(struct ciuki_power_status *out) { (void)out; errno=ENOSYS; return -1; }
/* G11: the EVENTS and POLICY records (no kernel in these scenarios). */
int ciuki_power_events(struct ciuki_power_events *out) { (void)out; errno=ENOSYS; return -1; }
int ciuki_power_policy(struct ciuki_power_policy *out) { (void)out; errno=ENOSYS; return -1; }
int ciuki_power_policy2(struct ciuki_power_policy2 *out) { (void)out; errno=ENOSYS; return -1; }   /* fx-ndis round 11 */
int ciuki_backlight_get(struct ciuki_backlight *out) { (void)out; errno=ENOSYS; return -1; }   /* fx-powerdisp */
int ciuki_backlight_set(struct ciuki_backlight *out, uint32_t level) { (void)out; (void)level; errno=ENOSYS; return -1; }
/* fx-sshfix round 2/3: the system power request (call 73 SYSTEM); no kernel here: EINVAL, as an old kernel. */
int ciuki_power_system(struct ciuki_power_system *r) { (void)r; errno=EINVAL; return -1; }
int ciuki_launch_mark(uint32_t event, ciuki_pid_t pid, uint64_t click_us)
{ (void)event; (void)pid; (void)click_us; return 0; } /* quiet gate */
int ciuki_proc_terminate(ciuki_pid_t pid, int signo, int authority_fd)
{ (void)pid; (void)signo; (void)authority_fd; errno=ENOSYS; return -1; }
static jmp_buf done;
static struct gate_control page_storage, *control_page=&page_storage;
#define page (*control_page)
static uint32_t output_pixels[320*320];
static uint32_t client_pixels[(240*160*4+4095)/4096*1024];
/* The handshake client is the real 360x240 Ciuki Demo window. */
static uint32_t handshake_pixels[(360*240*4+4095)/4096*1024];
static unsigned g18_surfaces;
static uint8_t g18_pixels[2][4096];
static unsigned g18_closed;
static bool handshake;
static const char *first_frame_portrait, *first_frame_output;
static bool normal_first_frame;
static bool input_error, report_error;
static bool late_input, no_input, keyboard_attached;
static unsigned empty_reads, ipc_polls, presents_before_attach;
static unsigned idle_turns;
static bool inherit_error, spawn_error, normal_spawn;
static bool burst, burst_started, flush_timeout, bad_command;
static unsigned burst_at, blocked_sends, configure_attempts, interaction_reports;
static _Atomic uint64_t host_now=1000000;
static uint64_t burst_end, last_interaction_report;
static pthread_t gate_main_thread;
#define BURST_EVENTS (3000+200+74)
static FILE *client_messages, *server_messages;
static int pair_client[256],client_pid[256],hello[256];
void desktop_spawn_host_init(int);
int desktop_spawn_host_display_fd(void);
int desktop_spawn_host_input_fd(void);
void desktop_spawn_host_shift_grants(void);
int desktop_spawn_host_open_node(const char *);
unsigned desktop_spawn_host_node_opens(void);
int desktop_spawn_host_output(void);
uint32_t desktop_spawn_host_control(void);
void desktop_spawn_host_input(const struct input_event *,struct ciuki_input_event *);
void desktop_spawn_host_no_input(void);
void desktop_spawn_host_attach_keyboard(void);
int desktop_spawn_host_read_input(int,struct ciuki_input_event *,uint32_t);
int desktop_spawn_host_pair(int32_t [2]);
int desktop_spawn_host_fcntl(int,int,uint32_t);
int desktop_spawn_host_close(int);
int desktop_spawn_host_spawn(const char *,char *const [],char *const [],const struct ciuki_spawn_fd *,uint32_t,uint32_t);
void desktop_spawn_host_reap(int);
void desktop_spawn_host_finish(void);
static unsigned faults, pongs, remaining, running, reaped, presents, summary_count, interaction_sent;
static int victim_live, victim_dead, registered_victim;
static unsigned generation=1;
static bool interact_ready;
static void command(unsigned cmd) { page.generation=generation++;page.command=cmd;if(cmd==GATE_INTERACT)interact_ready=true; }
static void *gate_mmap(void *addr,size_t n,int prot,int flags,int fd,off_t off)
{
    assert(!addr && n==4096 && prot==(PROT_READ|PROT_WRITE) && flags==(MAP_PRIVATE|MAP_ANONYMOUS) && fd==-1 && !off);
    uintptr_t base=desktop_spawn_host_control();
    if (handshake) {
        /* Match the kernel's first-fit placement after TLS and the output
         * surface; the kernel harness checks this with ua_mmap/surface_map.
         * POSIX chooses placement for NULL, rather than promising the arena
         * base: https://pubs.opengroup.org/onlinepubs/9799919799/functions/mmap.html */
        control_page=mmap((void *)base,n,prot,flags|MAP_FIXED_NOREPLACE,fd,off);
        assert(control_page==(void *)base);
    }
    return control_page;
}
static uint32_t ciuki_raw_probe_report(uintptr_t address,uint32_t n,uint32_t a,uint32_t b,uint32_t c,uint32_t e)
{
    (void)a;(void)b;(void)c;(void)e;
    const char *line=(void *)address;assert(n==strlen(line) && n<=CIUKI_PROBE_REPORT_MAX);
    if (first_frame_output) return 0; /* no controller stimulus before capture */
    if (!strncmp(line,"case=native-setup ",18)) { puts(line); fflush(stdout); return 0; }
    if (input_error || inherit_error || spawn_error) { puts(line); return 0; }
    if (report_error) return (uint32_t)-EFAULT;
    if (handshake) {
        puts(line);
        if (strstr(line,"generation=0 ")) command(GATE_SNAPSHOT);
        else longjmp(done,1);
        return 0;
    }
    const char *published=strstr(line," victim=");assert(published);
    registered_victim=atoi(published+8);
    summary_count++;
    if (late_input || no_input) {
        if (strstr(line,"generation=0 ")) command(GATE_INTERACT);
        if (gate_keys==2) {
            assert(late_input && keyboard_attached && presents_before_attach && empty_reads>100 && ipc_polls>100);
            longjmp(done,1);
        }
        return 0;
    }
    if (bad_command && strstr(line,"generation=0 ")) { command(99); return 0; }
    if (burst && interact_ready) {
        interaction_reports++;
        assert(interaction_reports==1 || host_now-last_interaction_report>=GATE_REPORT_NS);
        last_interaction_report=host_now;
        /* Match the probe: stimulus starts only after GATE_INTERACT is
         * acknowledged and ARM can be emitted, never during its barrier. */
        if (!burst_started) {
            assert(!gate_keys && !gate_motion && !gate_buttons);
            burst_started=true;
            return 0;
        }
        if (gate_keys==200 && gate_motion==3000 && gate_buttons==74 && burst_at==BURST_EVENTS &&
            host_now>=burst_end+20000000ull) {
            assert(blocked_sends>0 && configure_attempts>=4 && interaction_reports>=2);
            assert(host_now<burst_end+250000000ull); /* report with a blocked client */
            printf("dense interaction keys=%u motion=%u buttons=%u reports=%u blocked_sends=%u presents=%u PASS\n",
                gate_keys,gate_motion,gate_buttons,interaction_reports,blocked_sends,presents);
            longjmp(done,1);
        }
        return 0;
    }
    if (strstr(line,"generation=0 ")) command(GATE_SPAWN);
    else if (victim_live && !victim_dead) command(GATE_RELEASE);
    else if (victim_dead) command(GATE_REAP);
    else if (reaped>running) command(GATE_RUN);
    else if (!remaining && pongs==running*100 && !strstr(line,"keys=2 motion=1 buttons=2")) {
        if (faults<5) command(GATE_SPAWN); else command(GATE_INTERACT);
    }
    if (strstr(line,"keys=2 motion=1 buttons=2")) longjmp(done,1);
    return 0;
}
int ciuki_channel_pair(int pair[2]) {
    int result=desktop_spawn_host_pair(pair);
    if (result<0) { errno=-result; return -1; }
    assert(pair[0]>=3 && pair[1]<256); /* above stdio and within the harness tables; host fd numbers depend on inherited descriptors and on what the shell opens before its first spawn */
    pair_client[pair[1]]=pair[0]; hello[pair[0]]=0; return 0;
}
ciuki_pid_t ciuki_spawn_cwd(const char *path,char *const argv[],char *const env[],const struct ciuki_spawn_fd *mapping,uint32_t count,uint32_t flags,const char *cwd)
{
    /* This fixture has no cwd provider. Fail closed rather than ignoring a
     * requested working directory; the ordinary launch bridge is below. */
    if (cwd) { errno=ENOSYS; return -1; }
    return ciuki_spawn(path,argv,env,mapping,count,flags);
}
ciuki_pid_t ciuki_spawn(const char *path,char *const argv[],char *const env[],const struct ciuki_spawn_fd *mapping,uint32_t count,uint32_t flags)
{
    int spool=!strcmp(path,"/System/printspool"), share=!strcmp(path,"/Programs/netshare");
    if (spool || share) {
        /* The session services: the print spooler and (nw2) peer sharing. */
        assert(!strcmp(argv[0],path) && (spool ? !argv[1] : !strcmp(argv[1],"--serve") && !argv[2]));
        assert(env && !strcmp(env[0],"PATH=/Programs") && !strncmp(env[1],"CIUKI_NOTIFY_FD=",16));
        /* 56688e45e: the session's profile home and private temporaries follow. */
        for (unsigned i=2;env[i];i++) assert(!strncmp(env[i],"HOME=",5) || !strncmp(env[i],"TMPDIR=",7) || !strncmp(env[i],"TEMP=",5) || !strncmp(env[i],"TMP=",4));
        /* fx-notify (a596c3971): the spooler's one-way notification channel is its fd 3. */
        if (spool && count) assert(count==1 && mapping && mapping[0].target==3 && !strcmp(env[1],"CIUKI_NOTIFY_FD=3"));
        else assert(!mapping && !count);
        assert(!flags);
        errno=ENOENT; return -1; /* Printing and sharing are qualified by their own host fixtures. */
    }
    if (!strcmp(path,"/Programs/update")) {
        /* fx-updatedist (cf8db5b83): the session's Automatic Updates agent, started
         * outside Safe Mode with its one-way notification channel as fd 3, like the
         * spooler. The agent is qualified by its own host fixtures (test_updateux). */
        assert(!strcmp(argv[0],path) && !strcmp(argv[1],"--agent") && !argv[2]);
        assert(env && !strcmp(env[0],"PATH=/Programs") && !strcmp(env[1],"CIUKI_NOTIFY_FD=3"));
        for (unsigned i=2;env[i];i++) assert(!strncmp(env[i],"HOME=",5) || !strncmp(env[i],"TMPDIR=",7) || !strncmp(env[i],"TEMP=",5) || !strncmp(env[i],"TMP=",4));
        assert(count==1 && mapping && mapping[0].target==3 && !flags);
        errno=ENOENT; return -1;
    }
    assert(!strcmp(path,"/System/tests/demo") && !strcmp(argv[0],"demo") && !strcmp(argv[1],"--channel-fd=3") &&
        (normal_spawn ? !argv[3] : !strcmp(argv[3],"--test=crash-isolation")) && !argv[4]);
    assert(env && !strcmp(env[0],"LANG=en_US") && !strcmp(env[1],"TZ=UTC0") && !strcmp(env[2],"LC_MESSAGES=en_US") && !env[3] &&
        mapping && count==1 && mapping->target==3 && flags==CIUKI_SPAWN_NEW_GROUP);
    if (spawn_error) assert(!desktop_spawn_host_fcntl(mapping->source,F_SETFD,FD_CLOEXEC));
    int pid=desktop_spawn_host_spawn(path,argv,env,mapping,count,flags);
    if (pid<0) { errno=-pid; return -1; }
    client_pid[pair_client[mapping->source]]=pid;
    if (strcmp(argv[2],"--fault=none")) {
        char expected[64];snprintf(expected,sizeof(expected),"--fault=%s",gate_faults[faults%5]);
        assert(!strcmp(argv[2],expected));faults++;victim_live=pid;
    }
    return pid;
}
int ciuki_channel_send(int fd,const struct ciuki_message *m,uint32_t flags)
{
    assert((flags & DONTWAIT) && !(flags & ~(DONTWAIT | CIUKI_CHANNEL_FOCUS | CIUKI_CHANNEL_UNFOCUS | CIUKI_CHANNEL_INPUT | CIUKI_CHANNEL_NOTIFY)) && fd>=3 && fd<256);
    /* fx-nsresponsive round 4: the desktop marks its one-way sends (input, configure, close, frame and present
     * acknowledgements) CIUKI_CHANNEL_NOTIFY (abi.h); it never sets the RPC REPLY hint, which is not in the mask. */
    if (burst && m->data[1]==DESK_CONFIGURE && configure_attempts++<4) {
        errno=EAGAIN; blocked_sends++; return -1;
    }
    if (burst && burst_started && burst_at && (!burst_end || host_now<burst_end+250000000ull)) {
        errno=blocked_sends++%2 ? EAGAIN : EINTR; return -1;
    }
    if (flush_timeout && m->data[1]==DESK_CONFIGURE) { errno=EAGAIN; return -1; }
    /* f2-98c: a one-byte completion token (libdeskui/completion.h) is a wake on the
     * desktop's own pair, not a protocol message for the peer. */
    if (m->length==1 && !m->fd_count) return 0;
    if (handshake) {
        struct ciuki_message delivered=*m; delivered.sender_pid=41;
        assert(fwrite(&delivered,sizeof(delivered),1,server_messages)==1);
        return 0;
    }
    if (m->length==12 && desk_get32(m->data)==GATE_MAGIC) {
        unsigned cmd=desk_get32(m->data+4);
        if (cmd==GATE_RELEASE) { assert(client_pid[fd]==victim_live);victim_dead=1; }
        else if (cmd==GATE_RUN) { assert(client_pid[fd]==42 && !remaining);remaining=100;running++; }
        else assert(cmd==GATE_SNAPSHOT && client_pid[fd]==42);
    } else if (m->data[1]==DESK_PONG) pongs++;
    return 0;
}
int ciuki_channel_recv(int fd,struct ciuki_message *m,uint32_t flags)
{
    ipc_polls++;
    assert(flags==DONTWAIT && fd>=3 && fd<256);
    if (normal_spawn) { assert(client_pid[fd]==42); longjmp(done,1); }
    if (handshake) {
        if (fread(m,sizeof(*m),1,client_messages)==1) return 1;
        assert(feof(client_messages)); errno=EAGAIN; return -1;
    }
    if(client_pid[fd]!=42) assert(client_pid[fd]==registered_victim);
    if (!hello[fd]++) desk_message(m,DESK_HELLO,4);
    else if ((burst || flush_timeout) && client_pid[fd]==42 && hello[fd]==2) {
        desk_message(m,DESK_CREATE_WINDOW,17);
        desk_put32(m->data+4,240); desk_put32(m->data+8,160);
        desk_put32(m->data+12,1); m->data[16]='T';
        m->fd_count=1; m->fds[0]=127;
    }
    else if (client_pid[fd]==42 && remaining) {desk_message(m,DESK_PING,8);desk_put32(m->data+4,101-remaining--);}
    else {errno=EAGAIN;return -1;}
    m->sender_pid=client_pid[fd];return 1;
}
int ciuki_display_info(int fd,struct ciuki_framebuffer_info *s)
{ assert(fd==desktop_spawn_host_display_fd());s->width=s->height=320;return 0; }
int ciuki_surface_create(uint32_t w,uint32_t h,uint32_t f)
{
    if(w==1024) { assert(h==1 && f==CIUKI_SURFACE_XRGB8888 && g18_surfaces<2); return 124+(int)g18_surfaces++; }
    assert(w==320 && h==320 && f==CIUKI_SURFACE_XRGB8888);return output_fd=desktop_spawn_host_output();
}
void *ciuki_surface_map(int fd,int prot) {
    if(fd>=124 && fd<=125 && g18_surfaces) { assert(prot==(PROT_READ|PROT_WRITE)); return g18_pixels[fd-124]; }
    if ((handshake && fd==7) || ((burst || flush_timeout) && fd==127)) { assert(prot==PROT_READ); return handshake && fd==7 ? handshake_pixels : client_pixels; }
    assert(fd==output_fd && prot==(PROT_READ|PROT_WRITE));return output_pixels;
}
int ciuki_surface_info(int fd,struct ciuki_surface_info *s) {
    assert((handshake && fd==7) || ((burst || flush_timeout) && fd==127));
    if (handshake) *s=(struct ciuki_surface_info){sizeof(*s),360,240,360*4,CIUKI_SURFACE_XRGB8888,sizeof(handshake_pixels)};
    else *s=(struct ciuki_surface_info){sizeof(*s),240,160,240*4,CIUKI_SURFACE_XRGB8888,sizeof(client_pixels)};
    return 0;
}
int ciuki_present(int display,int surface,const struct ciuki_rect *r)
{
    assert(display==desktop_spawn_host_display_fd() && surface==output_fd && r);presents++;
    if (first_frame_output) {
        assert(presents==1 && !gate_keys && !gate_motion && !gate_buttons && !interaction_sent);
        FILE *out=fopen(first_frame_output,"wb"); assert(out);
        assert(fwrite(output_pixels,sizeof(*output_pixels),320*320,out)==320*320);
        assert(!fclose(out));
        longjmp(done,1);
    }
    return 0;
}
int ciuki_input_read(int fd,struct ciuki_input_event *events,uint32_t capacity)
{
    assert(fd==desktop_spawn_host_input_fd() && capacity==CIUKI_INPUT_READ_MAX);
    if (first_frame_output) { errno=EAGAIN; return -1; }
    if (late_input || no_input) {
        if (late_input && !keyboard_attached && host_now>=5000000000ull) {
            assert(presents && !gate_keys && ipc_polls>100);
            presents_before_attach=presents;
            desktop_spawn_host_attach_keyboard(); keyboard_attached=true;
        }
        int n=desktop_spawn_host_read_input(fd,events,capacity);
        if (n<0) { assert(n==-EAGAIN); empty_reads++; errno=-n; return -1; }
        for (int i=0;i<n;i++) assert(events[i].source==INPUT_USB && events[i].generation==23);
        return n;
    }
    if (burst && !burst_started) { errno=EAGAIN; return -1; }
    if (burst && burst_started) {
        unsigned n=0;
        while (n<capacity && burst_at<BURST_EVENTS) {
            struct input_event in={.source=INPUT_NATIVE,.generation=23,.sequence=burst_at+1};
            if (burst_at<3000) { in.type=INPUT_REL; in.code=INPUT_X; in.value=burst_at%2 ? -1 : 1; }
            else if (burst_at<3200) { in.type=INPUT_KEY; in.code=INPUT_KEY_A; in.value=burst_at%2 ? 0 : 1; }
            else { in.type=INPUT_BTN; in.code=INPUT_LEFT; in.value=burst_at%2 ? 0 : 1; }
            desktop_spawn_host_input(&in,&events[n++]); burst_at++;
        }
        if (n) { if (burst_at==BURST_EVENTS) burst_end=host_now; return (int)n; }
        errno=EAGAIN; return -1;
    }
    if (interact_ready && !interaction_sent++) {
        events[0]=(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=0x1e,.value=1};
        events[1]=(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=0x1e,.value=0};
        events[2]=(struct ciuki_input_event){.type=CIUKI_INPUT_MOTION,.value=-20,.value2=20};
        events[3]=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=1,.value=1};
        events[4]=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=1,.value=0};
        struct input_event wheel={.type=INPUT_REL,.code=INPUT_WHEEL,.value=-1,.source=INPUT_USB,.generation=23};
        desktop_spawn_host_input(&wheel,&events[5]);
        wheel.value=1; desktop_spawn_host_input(&wheel,&events[6]);
        return 7;
    }
    errno=EAGAIN;return -1;
}
int desk_load_portrait(uint32_t *out)
{
    if (!first_frame_portrait) { memset(out,0,256*256*4); return 0; }
    FILE *source=fopen(first_frame_portrait,"rb"); assert(source);
    assert(fread(out,sizeof(*out),256*256,source)==256*256);
    assert(!fclose(source)); return 0;
}
int open(const char *path,int flags,...) {
    if(!strncmp(path,games_registry,strlen(games_registry))){
        assert(games_registry_fd<0);
        int mode=0;if(flags&O_CREAT){va_list ap;va_start(ap,flags);mode=va_arg(ap,int);va_end(ap);}
        return games_registry_fd=(int)syscall(SYS_openat,AT_FDCWD,path,flags,mode);
    }
    int result=desktop_spawn_host_open_node(path);
    if (result<0) { errno=-result; return -1; }
    return result;
}
int fcntl(int fd,int cmd,...) {
    uint32_t arg=0;
    if (cmd==F_SETFL || cmd==F_SETFD) { va_list ap; va_start(ap,cmd); arg=(uint32_t)va_arg(ap,int); va_end(ap); }
    if (input_error && cmd==F_SETFL) { errno=EIO; return -1; }
    if (inherit_error && cmd==F_SETFD && arg==0) { errno=EACCES; return -1; }
    int result=desktop_spawn_host_fcntl(fd,cmd,arg);
    if (result<0) { errno=-result; return -1; }
    return result;
}
int close(int fd) {
    if(fd>=0 && fd==games_registry_fd){games_registry_fd=-1;return (int)syscall(SYS_close,fd);}
    if(fd>=124 && fd<=125 && g18_surfaces) { g18_closed++; return 0; }
    if ((burst || flush_timeout) && fd==127) return 0;
    int result=desktop_spawn_host_close(fd);
    /* Cleanup must preserve the original setup error, even if close changes
     * errno. Native report files use stdio and bypass this guest-fd seam. */
    if (inherit_error || spawn_error) errno=EIO;
    if (result<0) { errno=-result; return -1; }
    return result;
}
int munmap(void *p,size_t n) { (void)p;(void)n;return 0; }
pid_t waitpid(pid_t pid,int *status,int flags) {assert(pid==victim_live && victim_dead && flags==WNOHANG);*status=(faults%5==2) ? SIGPIPE : SIGSEGV;desktop_spawn_host_reap(pid);victim_live=victim_dead=0;reaped++;return pid;}
int clock_gettime(clockid_t clock,struct timespec *out)
{
    /* fx-animhw: the desktop also samples its own CPU time
     * (desktop.c process_cpu, the animate record's cpu_us=). */
    assert(clock==CLOCK_MONOTONIC || clock==CLOCK_REALTIME || clock==CLOCK_PROCESS_CPUTIME_ID);
    if (clock==CLOCK_REALTIME) { out->tv_sec=43210; out->tv_nsec=1000000; return 0; }
    uint64_t stamp=host_now;
    out->tv_sec=stamp/1000000000ull; out->tv_nsec=stamp%1000000000ull; return 0;
}
int nanosleep(const struct timespec *t,struct timespec *rest)
{
    /* Background observers must not advance the deterministic desktop clock
     * or longjmp through a checkpoint owned by the main thread. */
    if (!pthread_equal(pthread_self(),gate_main_thread)) return (int)syscall(SYS_nanosleep,t,rest);
    (void)rest;assert(!t->tv_sec && t->tv_nsec>0 && t->tv_nsec<=10000000);
    if (expect_resource_sleep) {
        assert(t->tv_nsec==10000000);expect_resource_sleep=false;poll_resource_sleeps++;
    }
    if (no_input && host_now>=3000000000ull && host_now<4000000000ull) {
        assert(t->tv_nsec==10000000); idle_turns++;
    }
    host_now+=(uint64_t)t->tv_nsec;assert(host_now<10000000000ull);
    if (no_input && host_now>=6000000000ull) {
        assert(presents && empty_reads>100 && ipc_polls>100 && summary_count>=2 && !gate_keys);
        assert(idle_turns && idle_turns<=100);
        printf("PASS F2-86 production idle: service_turns_per_second=%u\n",idle_turns);
        longjmp(done,1);
    }
    if (running && !remaining && pongs==running*100 && !page.command && !interact_ready) command(GATE_SNAPSHOT);
    return 0;
}
/* Native readiness is replayed at the same deterministic OS boundary as
 * input/channel receive. Probe-controller deadlines advance model time. */
int poll(struct pollfd *fds,nfds_t n,int timeout)
{
    assert(timeout>=0 && timeout<=10);
    assert(!expect_resource_sleep);
    if (poll_invalid) { errno=EINVAL;return -1; }
    if (poll_resources && poll_resource_step<4) {
        const int errors[]={ENOMEM,EAGAIN,EINTR,ENOMEM};
        errno=errors[poll_resource_step++];expect_resource_sleep=errno!=EINTR;
        assert(n);fds[0].revents=POLLNVAL; /* failed outputs must be ignored */
        return -1;
    }
    if(timeout){struct timespec t={.tv_nsec=(long)timeout*1000000};nanosleep(&t,NULL);}
    return 0;
}
static int run_desktop(int argc,char **argv)
{
    char display[32],input[32];
    snprintf(display,sizeof(display),"--display-fd=%d",desktop_spawn_host_display_fd());
    snprintf(input,sizeof(input),"--input-fd=%d",desktop_spawn_host_input_fd());
    char *args[8]; assert(argc+2<(int)(sizeof(args)/sizeof(*args)));
    for (int i=0;i<argc;i++) args[i]=argv[i];
    args[argc]=display; args[argc+1]=input; args[argc+2]=NULL;
    return desktop_main(argc+2,args);
}
static atomic_uint gate_folder_entered, gate_folder_release;
static int gate_folder_list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    (void)ctx; struct fm_meta meta={.type=FM_DIR};
    if (!strcmp(path,"/")) return emit("Documents",&meta,arg);
    if (!strcmp(path,"/Documents")) return emit("Desktop",&meta,arg);
    if (!strcmp(path,"/Documents/Trash") || !strcmp(path,"/RECYCLED")) return -ENOENT;   /* G2: the Recycle Bin icon's poll */
    assert(!strcmp(path,DESK_FOLDER));
    /* Initial/explicit browser reads are cheap too; stall only the poll. */
    if (flags==FM_LIST_NAMES_ONLY && !pthread_equal(pthread_self(),gate_main_thread)) {
        atomic_store(&gate_folder_entered,1);
        while (!atomic_load(&gate_folder_release)) { struct timespec pause={0,1000000}; nanosleep(&pause,NULL); }
    }
    meta.type=FM_FILE; meta.size=10;
    return emit(atomic_load(&gate_folder_release) ? "External.txt" : "Original.txt",&meta,arg);
}
static int gate_folder_stat(void *ctx,const char *path,struct fm_meta *meta)
{ (void)ctx; if (!strcmp(path,"/RECYCLED/INFO2")) return -ENOENT; if (!strcmp(path,"/system/settings/files.undo")) return -ENOENT;   /* Files undo journal probe: absent in the gate model */
    if (!strcmp(path,"/system/settings/files.view")) return -ENOENT;   /* fx-sshchk rounds 3-5: the folder poll's Folder Options (no registry transport here) */
    assert(!strcmp(path,DESK_FOLDER)); *meta=(struct fm_meta){.type=FM_DIR}; return 0; }   /* G2: the Recycle Bin icon's poll */
static void gate_folder_poll(void)
{
    static struct desktop d; const struct desk_ops ops={0};
    static const struct fm_vfs fs={.list=gate_folder_list,.stat_path=gate_folder_stat};
    desk_init(&d,&ops,640,480); desk_shell_enable(&d);
    assert(!desk_folder_init(&d,&fs));
    d.now_ns=1000000000ull; desk_folder_service(&d);
    for (unsigned i=0;!atomic_load(&gate_folder_entered);i++) {
        desk_folder_service(&d); /* retry if startup briefly owned the mailbox */
        assert(i<3000); struct timespec pause={0,1000000}; syscall(SYS_nanosleep,&pause,NULL);
    }
    assert(!strcmp(desk_folder_activity(&d),"listing") && !shutdown_wait(&d));
    for (unsigned i=0;i<100;i++) {
        uint64_t begin=monotonic(); desk_folder_service(&d);
        assert(monotonic()-begin<50000000ull);
        assert(!strcmp(d.sh.folder->model.entries[0].name,"Original.txt"));
    }
    desktop_watchdog.desktop=&d; desktop_watchdog.frame_ms=100; desktop_watchdog.loop_ms=700;
    desktop_watchdog.work=1; desktop_wait("host-wait");
    char line[512]; assert(desktop_stall_record(701,line,sizeof(line))>0);
    assert(strstr(line,"folder_wait=listing") && strstr(line,"wait=host-wait"));
    memset(&desktop_watchdog,0,sizeof(desktop_watchdog));
    atomic_store(&gate_folder_release,1);
    for (unsigned i=0;desk_folder_busy(&d);i++) {
        assert(i<3000); struct timespec pause={0,1000000}; syscall(SYS_nanosleep,&pause,NULL);
    }
    /* A worker completion cannot publish icons until this frame consumes it. */
    assert(!strcmp(d.sh.folder->model.entries[0].name,"Original.txt"));
    desk_folder_service(&d); assert(!strcmp(d.sh.folder->model.entries[0].name,"External.txt"));
    assert(shutdown_wait(&d)); desk_folder_destroy(&d); desk_render_release(&d);
    sh_icons_free(&d); free(d.sh.autoplay.workspace);
    puts("PASS F2-79 desktop gate: held folder I/O, frame-only publication, shutdown drain and observer phase");
}
static void idle_policy_test(void)
{
    struct desktop *d=calloc(1,sizeof(*d)); assert(d);
    struct desk_ops ops={0}; desk_init(d,&ops,320,320);
    memset(&d->damage,0,sizeof(d->damage)); d->cursor_dirty=0;
    uint64_t now=1000000000ull, wait;
    wait=desktop_pause_ns(d,now,0,UINT64_MAX); assert(wait==UINT64_MAX);
    d->pointer_next=now+150000000ull;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==150000000ull);
    d->pointer_next=0; /* static cursor contributes no wake deadline */
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==UINT64_MAX);
    now+=10000000000ull; /* ten seconds without a timeout/service turn */
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==UINT64_MAX);
    /* A stationary held button/drag has no work or deadline of its own. */
    d->buttons=1; d->drag=0; d->sh.volume_drag=1;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==UINT64_MAX);
    d->buttons=0; d->drag=-1; d->sh.volume_drag=0;
    d->shell=1; d->sh.gate=1; d->sh.band=1; d->sh.icon_scroll=32; d->mouse_x=0;
    d->sh.band_scroll_ns=now-10000000ull;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==40000000ull);
    d->mouse_x=100; assert(desktop_pause_ns(d,now,0,UINT64_MAX)==UINT64_MAX);
    d->mouse_x=0; d->sh.icon_scroll=0; assert(desktop_pause_ns(d,now,0,UINT64_MAX)==UINT64_MAX);
    d->sh.icon_scroll=32; d->power.state=DESK_POWER_BUSY;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==UINT64_MAX);
    d->power.state=0; d->shell=0; d->sh.gate=0; d->sh.band=0; d->sh.icon_scroll=0;
    assert(desktop_pause_ns(d,now,1,UINT64_MAX)==0);
    assert(desktop_pause_ns(d,now,0,now+500000ull)==500000ull);
    d->damage.count=1; d->next_frame_ns=now+2000000ull;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==2000000ull);
    d->next_frame_ns=now; assert(desktop_pause_ns(d,now,0,UINT64_MAX)==1000000ull); d->damage.count=0;
    /* fx-u13anim: sample on the compositor's frame phase, independently of
     * animation start time. fx-u13glerror keeps that phase for composed CDS. */
    d->next_frame_ns=now+7000000ull;
    d->animation.active=1; d->animation.started=now-22000000ull;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==7000000ull);
    d->v3_lease_state=1; d->v3_lease_composed=1;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==7000000ull);
    d->v3_lease_composed=0;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==UINT64_MAX);
    d->v3_lease_state=0; d->animation.active=0;
    struct desk_client *c=&d->clients[0]; c->channel=3; c->hello=1; c->next_ping_ns=now+4000000ull;
    /* fx-idlework: a PING is only owed after traffic since the last one (client.c sets ping_owed); an idle,
     * answering client gives the loop no deadline at all. */
    assert(!c->ping_owed && desktop_pause_ns(d,now,0,UINT64_MAX)==UINT64_MAX);
    c->ping_owed=1;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==4000000ull);
    c->ping_pending=1; c->ping_sent_ns=now-4995000000ull;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==5000000ull);
    /* fx-acc10: a hidden v3 window (VISE's CabinetWClass folder windows on
     * beta-img10) is never pinged, so its PING time stays in the past. It
     * gave no deadline to desk_tick but a 1 ms one to the pause: 190-320
     * turns/s and 52 % of the CPU for the installer's last six minutes. */
    c->ping_pending=c->ping_queued=0; c->version=DESK_V3_VERSION; c->window=9;
    c->minimized=2; c->next_ping_ns=now-5000000000ull;   /* hidden five seconds ago */
    assert(!desk_ping_tracked(d,c));
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==UINT64_MAX);
    {   /* Ten idle seconds with the hidden window: the loop sleeps, it does not turn. */
        uint64_t t=now; unsigned turns=0;
        while (t<now+10000000000ull && turns<100000) {
            uint64_t w=desktop_pause_ns(d,t,0,UINT64_MAX);
            turns++; t+=w==UINT64_MAX ? 10000000000ull : w;
        }
        assert(turns==1);
    }
    c->minimized=1;   /* minimised (not hidden) windows keep their liveness PING */
    assert(desk_ping_tracked(d,c) && desktop_pause_ns(d,now,0,UINT64_MAX)==1000000ull);
    c->pid=42;d->v3_lease_pid=42;d->v3_lease_state=1;
    assert(!desk_ping_tracked(d,c) && desktop_pause_ns(d,now,0,UINT64_MAX)==UINT64_MAX);
    /* Retained desktop damage and an expired cursor animation cannot make
     * a covered desktop wake each frame. Real service deadlines still run. */
    d->damage.count=d->move_damage.count=d->present_damage.count=d->cursor_dirty=1;
    d->pointer_next=now-1;d->animation.active=1;d->animation.started=now-50000000ull;
    d->pointer_trail_count=1;d->pointer_trail[0].until=now-1;
    d->shell_caret_next=d->sh.rename_click_ns=d->sh.hover_since=now-1;
    d->sh.hover_target=1;c->notice_flash_ns=now-1;
    d->sh.notify.visible_count=1;
    d->sh.notify.visible[0].shown=now-1; /* covered notification animation */
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==UINT64_MAX);
    assert(desktop_pause_ns(d,now,0,now+8000000ull)==8000000ull);
    assert(!desktop_pause_ns(d,now,1,UINT64_MAX));
    d->shell_caret_next=d->sh.rename_click_ns=d->sh.hover_since=0;
    d->sh.hover_target=0;c->notice_flash_ns=0;
    d->sh.notify.visible_count=0;
    d->v3_lease_state=0;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)<=DESK_FRAME_NS);
    d->damage.count=d->move_damage.count=d->present_damage.count=d->cursor_dirty=0;
    d->pointer_next=d->animation.active=d->pointer_trail_count=0;
    d->v3_lease_state=0;c->pid=0;
    c->minimized=0; c->window=0; c->version=0;
    c->channel=-1;
    /* fx-notify: the notification centre (nc_deadline) owns the panels; the
     * legacy d->sh.notification mirror schedules nothing. A panel 6 ms into
     * its slide-in asks for the next 8 ms animation frame. */
    d->shell=1;
    { struct nc_note *n=&d->sh.notify.visible[0]; memset(n,0,sizeof(*n));
      n->id=1; n->shown=n->counted=now-6000000ull; n->remaining=1000000000ull; d->sh.notify.visible_count=1; }
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==8000000ull); d->sh.notify.visible_count=0;
    d->sh.hover_target=1; d->sh.hover_since=now-599000000ull;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==1000000ull); d->sh.hover_since=0;
    d->children[0].pid=42; d->children[0].close_ns=now+7000000ull;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==7000000ull);
    /* Suspended shell work cannot keep a static shutdown panel polling. */
    d->power.state=DESK_POWER_BUSY; d->children[0].close_ns=now-1;
    { struct nc_note *n=&d->sh.notify.visible[0]; memset(n,0,sizeof(*n));   /* an expired panel */
      n->id=1; n->shown=n->counted=now-2000000000ull; n->remaining=1000000000ull; d->sh.notify.visible_count=1; }
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==UINT64_MAX);
    d->power.state=DESK_POWER_CLOSING; d->power.close_deadline=now+3000000ull;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==3000000ull);
    d->power.state=DESK_POWER_RETRY; d->power.next_try=now+2000000ull;
    assert(desktop_pause_ns(d,now,0,UINT64_MAX)==2000000ull);
    d->sh.gate=1; assert(desktop_pause_ns(d,now,0,UINT64_MAX)==UINT64_MAX); d->sh.notify.visible_count=0;
    /* Native poll returns when input arrives, independent of an idle timeout.
     * Presentation remains bounded by the next frame slot. */
    d->shell=0; d->now_ns=now;
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.monotonic_ns=now+1,.value=10,.value2=10};
    wait=desktop_pause_ns(d,now,0,UINT64_MAX); assert(wait==UINT64_MAX);
    d->now_ns=e.monotonic_ns; desk_input(d,&e);
    assert(d->stats.input_lag_ns==0);
    assert(d->stats.input_lag_ns+DESK_FRAME_NS<50000000ull);
    free(d);
    puts("PASS F2-98c idle policy: 10 s no service timeout, input wakes immediately, real timer/frame/animation/heartbeat/shell deadlines");
}
/* f2-95: input arriving at any moment of the idle wait is read when the wait
 * ends (<=10 ms) and is shown by the next frame slot: the small-damage cap
 * never applies to a desktop with recent input. The stall observer counts a
 * hardware-cursor-only frame (no row written) as a frame. */
static uint64_t idle_watchdog_ns;
static uint64_t idle_watchdog_clock(void) { return idle_watchdog_ns; }
static void idle_wake_test(void)
{
    struct desktop *d=calloc(1,sizeof(*d)); assert(d);
    struct desk_ops ops={0}; desk_init(d,&ops,1024,768);
    memset(&d->damage,0,sizeof(d->damage)); d->cursor_dirty=0;
    struct desk_client *c=&d->clients[0]; c->channel=3; c->hello=1; c->window=1;
    uint64_t now=5000000000ull, worst_wait=0, worst_show=0;
    /* States: idle, an application's small continuous damage (30 fps), a
     * hover deadline, an animation and a pending heartbeat. */
    for (unsigned state=0;state<5;state++) for (uint64_t offset=0;offset<=10000000ull;offset+=250000ull) {
        memset(&d->damage,0,sizeof(d->damage)); d->animation.active=0; d->cursor_dirty=0; d->frame_input_ns=0;
        d->last_input_ns=now-1000000000ull; d->last_frame_ns=now-1000000ull; d->next_frame_ns=now+15666667ull;
        c->next_ping_ns=now+60000000000ull;
        if (state==1) desk_damage_add(&d->damage,(struct desk_box){100,100,20,20},d->width,d->height);
        if (state==2) { d->shell=1; d->sh.hover_target=1; d->sh.hover_since=now-100000000ull; }
        if (state==3) { d->animation.active=1; d->animation.started=now; d->animation.step=0; }
        if (state==4) c->next_ping_ns=now+3000000ull;
        uint64_t wait=desktop_pause_ns(d,now,0,UINT64_MAX);
        d->shell=0; d->sh.hover_target=0; d->sh.hover_since=0;
        if (offset>wait) continue;
        /* Readiness interrupts even an infinite timeout. */
        uint64_t drained=now+offset;
        struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.monotonic_ns=now+offset,.value=1,.value2=0};
        d->now_ns=drained; desk_input(d,&e);
        assert(!desk_small_damage(d,drained));
        uint64_t due=desk_frame_time(d,drained);
        uint64_t show=(due>drained ? due-drained : 0);
        if (show>worst_show) worst_show=show;
        assert(show<=DESK_FRAME_NS);
    }
    /* Without input the same small damage is spaced at 30 fps, never more. */
    memset(&d->damage,0,sizeof(d->damage)); d->cursor_dirty=0; d->frame_input_ns=0; c->next_ping_ns=now+60000000000ull;
    d->last_input_ns=now-1000000000ull; d->last_frame_ns=now; d->next_frame_ns=now+DESK_FRAME_NS;
    desk_damage_add(&d->damage,(struct desk_box){100,100,20,20},d->width,d->height);
    assert(desk_small_damage(d,now) && desk_frame_time(d,now)==now+DESK_SMALL_FRAME_NS);
    assert(!desk_frame_due(d,now+DESK_FRAME_NS) && desk_frame_due(d,now+DESK_SMALL_FRAME_NS));
    assert(desktop_pause_ns(d,now+DESK_FRAME_NS,0,UINT64_MAX)==DESK_SMALL_FRAME_NS-DESK_FRAME_NS);
    assert(desktop_pause_ns(d,now+DESK_FRAME_NS+10000000ull,0,UINT64_MAX)==DESK_SMALL_FRAME_NS-DESK_FRAME_NS-10000000ull);
    /* An isolated update is not delayed: the previous frame is long past. */
    d->last_frame_ns=now-1000000000ull; assert(desk_frame_time(d,now)==d->next_frame_ns);
    /* Stall observer: a cursor-only frame (presents unchanged) clears the
     * pending input and renews the frame stamp; no record follows. */
    memset(&desktop_watchdog,0,sizeof(desktop_watchdog));
    memset(&d->damage,0,sizeof(d->damage)); d->cursor_dirty=0;
    uint32_t base=10000;
    desktop_watchdog.desktop=d; d->time_ns=idle_watchdog_clock;
    /* fx-idlewatch: publish input before aging its debt. The first input
     * after idle starts a fresh budget, regardless of the last frame age. */
    idle_watchdog_ns=(uint64_t)(base-600)*1000000ull;
    desktop_input_pending();
    idle_watchdog_ns=(uint64_t)base*1000000ull;
    __atomic_store_n(&desktop_watchdog.loop_ms,base,__ATOMIC_RELEASE);
    desktop_stage(STALL_IDLE);
    char line[512];
    assert(desktop_stall_record(base,line,sizeof(line))>0 && strstr(line,"stage=idle")); /* a stale stamp reports */
    d->now_ns=(uint64_t)base*1000000ull; errno=0; desktop_watchdog_frame(d,d->presents,0);
    assert(!__atomic_load_n(&desktop_watchdog.pending,__ATOMIC_ACQUIRE));
    assert(!desktop_stall_record(base+400,line,sizeof(line)));
    /* A frame not yet due keeps pending input; a stale errno is not a frame. */
    desktop_input_pending(); d->cursor_dirty=1; errno=0; desktop_watchdog_frame(d,d->presents,-1);
    assert(__atomic_load_n(&desktop_watchdog.pending,__ATOMIC_ACQUIRE));
    memset(&desktop_watchdog,0,sizeof(desktop_watchdog));
    free(d);
    printf("PASS F2-95 idle wake: input during the idle wait read within %llu us (<=10 ms), shown within %llu us; "
           "small damage 30 fps without input; cursor-only frame clears the stall observer\n",
           (unsigned long long)(worst_wait/1000),(unsigned long long)(worst_show/1000));
}
/* f2-95: shortcut scans. Temporary roots replace the four production trees. */
static void link_write(const char *path,const char *label,const char *target,time_t mtime)
{
    struct desk_launch_record r={0}; snprintf(r.label,sizeof(r.label),"%s",label);
    snprintf(r.target,sizeof(r.target),"%s",target); r.show=1;
    uint8_t bytes[DESK_LINK_BYTES]; unsigned n=desk_link_encode(&r,bytes,sizeof(bytes)); assert(n);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(bytes,1,n,f)==n && !fclose(f));
    struct timespec times[2]={{mtime,0},{mtime,0}}; assert(!utimensat(AT_FDCWD,path,times,0));
}
static void g18_snapshot_test(void)
{
    struct desktop *d=calloc(1,sizeof(*d)); assert(d);
    char first[64]="/Documents/first.txt";
    char *paths[]={first,"/mnt/d/music.mid"}; char types[]="FD";
    d->sh.dnd.paths=paths;d->sh.dnd.types=types;d->sh.dnd.count=2;
    int a=drop_snapshot(d); assert(a==124);
    static const char expected[]="X\nF/Documents/first.txt\nD/mnt/d/music.mid\n";
    assert(desk_get32(g18_pixels[0])==sizeof(expected)-1 && !memcmp(g18_pixels[0]+4,expected,sizeof(expected)-1));
    strcpy(first,"/Documents/other.txt"); int b=drop_snapshot(d); assert(b==125);
    assert(memcmp(g18_pixels[0],g18_pixels[1],sizeof(expected)+3));
    assert(!memcmp(g18_pixels[0]+4,expected,sizeof(expected)-1));
    assert(!close(a) && !close(b) && g18_closed==2);
    d->sh.dnd.count=0; assert(drop_snapshot(d)<0);
    d->sh.dnd.count=2;strcpy(first,"relative");assert(drop_snapshot(d)<0);
    strcpy(first,"/Documents/invalid\nname");assert(drop_snapshot(d)<0);
    assert(g18_surfaces==2);free(d);
    puts("PASS G18 production drop snapshot: transferable surfaces, counted immutable bytes, distinct drops, invalid paths refused");
}
static void links_policy_test(void)
{
    const char *tmp=getenv("TMPDIR"); char base[200];
    snprintf(base,sizeof(base),"%s/links-XXXXXX",tmp && *tmp ? tmp : "/tmp"); assert(mkdtemp(base));
    char roots[4][260], path[300];
    for (unsigned r=0;r<4;r++) { snprintf(roots[r],sizeof(roots[r]),"%s/r%u",base,r); assert(!mkdir(roots[r],0700)); }
    snprintf(path,sizeof(path),"%s/Tools",roots[0]); assert(!mkdir(path,0700));
    snprintf(path,sizeof(path),"%s/Tools/Beta.lnk",roots[0]); link_write(path,"Beta","C:\\BETA.EXE",1700000000);
    snprintf(path,sizeof(path),"%s/Alpha.lnk",roots[1]); link_write(path,"Alpha","C:\\ALPHA.EXE",1700000000);
    snprintf(path,sizeof(path),"%s/readme.txt",roots[2]); FILE *f=fopen(path,"w"); assert(f && fputs("x",f)>=0 && !fclose(f));
    snprintf(path,sizeof(path),"%s/Gamma.ciuki",roots[3]); link_write(path,"Gamma","/Programs/gamma",1700000000);
    const char *saved[4]; memcpy(saved,links_roots,sizeof(saved));
    for (unsigned r=0;r<4;r++) links_roots[r]=roots[r];
    /* A bypass of the folder-ID selector must fail, even though the
     * selected location is redirected to the same temporary tree. */
    links_roots[0]="";
    char *saved_profile=getenv("USERPROFILE") ? strdup(getenv("USERPROFILE")) : NULL;
    assert(!getenv("USERPROFILE") || saved_profile);
    assert(!unsetenv("USERPROFILE"));
    links_common_roots[0]=roots[0]; links_common_roots[1]=roots[1];
    links_native_layout=0;
    struct links_worker *w=calloc(1,sizeof(*w)); assert(w);
    assert(!pthread_mutex_init(&w->mutex,NULL) && !pthread_cond_init(&w->changed,NULL));
    /* The worker belongs to a desktop, as links_start sets it (fx-deskstall
     * round 4 reads the open folder through it during a scan). */
    struct desktop *d=calloc(1,sizeof(*d)); assert(d); w->desktop=d;
    unsigned queries=game_queries;
    char registry[260];snprintf(registry,sizeof(registry),"%s/registry",base);assert(!mkdir(registry,0700));games_registry=registry;
    links_scan_once(w,1);
    assert(w->count==3 && !strcmp(w->published[0].launch.label,"Alpha") && w->published[0].desktop==1);
    assert(!strcmp(w->published[1].launch.label,"Beta") && !strcmp(w->published[2].launch.label,"Gamma"));
    assert(game_queries==queries+CIUKI_DOSVM_GAME_COUNT && w->reads==3 && w->scans==1 && w->game_scans==1);
    struct desk_link_entry first[3]; memcpy(first,w->published,sizeof(first));
    /* Both layouts keep both common roots while switching between two
     * users. A profile-less process selects the layout-0 locations. */
    char personal[260]; snprintf(personal,sizeof(personal),"%s/personal",base); assert(!mkdir(personal,0700));
    snprintf(path,sizeof(path),"%s/Personal.lnk",personal); link_write(path,"Personal","/Programs/personal",1700000000);
    for (unsigned layout=0;layout<2;layout++) for (unsigned user=layout;user<3;user++) {
        links_native_layout=layout;
        links_roots[1]=layout ? "" : roots[1];
        if (layout) assert(!setenv("USERPROFILE",user==2 ? "/CiukiOS/Users/Second" : "/CiukiOS/Users/First",1));
        else if (user) assert(!setenv("USERPROFILE",user==1 ? "/Windows/Profiles/First" : "/Windows/Profiles/Second",1));
        else assert(!unsetenv("USERPROFILE"));
        if (!layout) {
            struct user_profile profile;
            users_profile(&profile,user==0 ? "" : user==1 ? "First" : "Second",user,USERS_PROFILES);
            assert(!user || strstr(profile.programs,"/Windows/Profiles/"));
        }
        assert(user ? profile_root_path() && !strcmp(profile_root_path(),getenv("USERPROFILE")) : !profile_root_path());
        assert(profile_native(profile_root_path())==!!layout);
        struct desk_link_entry entries[16]; struct link_stamp stamps[16];
        struct links_scan scan={.out=entries,.stamps=stamps,.cap=16};
        if (user) snprintf(scan.programs,sizeof(scan.programs),"%s",personal);
        assert(links_list(&scan)==(user ? 4 : 3));
        unsigned common_desktop=0,common_programs=0;
        for (unsigned i=0;i<scan.count;i++) {
            if (!strcmp(entries[i].launch.label,"Alpha")) { assert(entries[i].desktop); common_desktop++; }
            if (!strcmp(entries[i].launch.label,"Beta")) { assert(!entries[i].desktop); common_programs++; }
        }
        assert(common_desktop==1 && common_programs==1);
        /* Passing the common Programs itself must not scan it twice. */
        snprintf(scan.programs,sizeof(scan.programs),"%s",gate_profile_common_folder(36));
        assert(links_list(&scan)==3);
    }
    links_native_layout=0; links_roots[1]=roots[1]; assert(!unsetenv("USERPROFILE"));
    snprintf(path,sizeof(path),"%s/Personal.lnk",personal); assert(!unlink(path)); assert(!rmdir(personal));
    /* Unchanged shortcuts keep their records: no read, no game query, same bytes. */
    links_scan_once(w,0);
    assert(w->count==3 && w->reads==3 && game_queries==queries+CIUKI_DOSVM_GAME_COUNT && !memcmp(first,w->published,sizeof(first)));
    /* A rewritten shortcut (new time) is read again. */
    snprintf(path,sizeof(path),"%s/Alpha.lnk",roots[1]); link_write(path,"Alpha 2","C:\\ALPHA.EXE",1700000100);
    links_scan_once(w,0); assert(w->reads==4 && !strcmp(w->published[0].launch.label,"Alpha 2"));
    /* fx-idle43: a quiet desktop does not repeat expensive shortcut/icon
     * scans every ten seconds. Explicit change/menu requests remain prompt. */
    w->scanned_ns=1000000000ull;
    links_request(w,d,w->scanned_ns+DESK_LINKS_RESCAN_NS-1); assert(!w->scan_requested);
    links_request(w,d,w->scanned_ns+DESK_LINKS_RESCAN_NS); assert(w->scan_requested && !w->games_requested);
    w->scan_requested=0; w->scanning=1; d->v3_links_force=DESK_LINKS_SCAN|DESK_LINKS_GAMES;
    links_request(w,d,w->scanned_ns); assert(!w->scan_requested && d->v3_links_force); /* a scan in progress may predate it */
    w->scanning=0; links_request(w,d,w->scanned_ns);
    assert(w->scan_requested && w->games_requested && !d->v3_links_force);
    /* One minute of 2 s snapshots without events: one fallback scan and no
     * game query (img43: six scans; a4d9454e: 30 scans and 90 queries). */
    w->scan_requested=w->games_requested=0; unsigned scans=0, games=0; uint64_t t=w->scanned_ns;
    for (uint64_t now=t+2000000000ull;now<=t+60000000000ull;now+=2000000000ull) { /* 30 snapshots */
        links_request(w,d,now);
        if (w->scan_requested) { scans++; games+=w->games_requested; w->scan_requested=w->games_requested=0; w->scanned_ns=now; }
    }
    assert(scans==1 && !games);
    /* A deferred wizard leaves no registrations. The actual desktop scan
     * must retry even when shortcut roots are watched, then write Programs. */
    char regpath[300];snprintf(regpath,sizeof(regpath),"%s/Programs.reg",registry);assert(!unlink(regpath));
    game_busy=1;links_scan_once(w,1);
    assert(w->games_retry_ns&&access(regpath,F_OK)<0);
    w->scan_requested=w->games_requested=0;d->links_watched=1;
    uint64_t retry=w->games_retry_ns;
    links_worker=w;
    assert(links_games_deadline(d)==retry);
    assert(desktop_pause_ns(d,retry-1,0,UINT64_MAX)==1);
    links_request(w,d,retry-1);assert(!w->scan_requested&&!w->games_requested);
    d->now_ns=retry;links_service(d);
    assert(w->scan_requested&&w->games_requested&&!w->games_retry_ns);
    assert(links_games_deadline(d)==UINT64_MAX);links_worker=NULL;
    w->scan_requested=w->games_requested=0;game_busy=0;game_removed=1u<<1;
    links_scan_once(w,1);assert(!w->games_retry_ns&&w->games_removed==game_removed);
    struct reg_root *registered=reg_open_root_at("Programs",registry);assert(registered);
    int32_t installed=0;char name[96];size_t name_bytes=sizeof(name);
    assert(!reg_get_int32(registered,"Programs\\BundledGames\\wolf3d-shareware","Installed",&installed)&&installed==1);
    assert(!reg_get_string(registered,"Programs\\BundledGames\\wolf3d-shareware","Name",name,&name_bytes)&&!strcmp(name,desk_games[0].label));
    assert(reg_get_int32(registered,"Programs\\BundledGames\\doom-shareware","Installed",&installed)<0&&errno==ENOENT);
    unsigned game_keys=0;char key[257];while(!reg_enum_keys(registered,"Programs\\BundledGames",game_keys,key,sizeof(key)))game_keys++;
    assert(game_keys==DESK_GAME_COUNT-1);
    uint64_t generation=reg_generation(registered);reg_close_root(registered);
    links_worker=w;d->v3_links_force=DESK_LINKS_SCAN|DESK_LINKS_GAMES;
    links_service(d);assert(w->scan_requested&&w->games_requested&&!d->v3_links_force);links_worker=NULL;
    int requested=w->games_requested;w->scan_requested=w->games_requested=0;
    links_scan_once(w,requested);registered=reg_open_root_at("Programs",registry);assert(registered&&reg_generation(registered)==generation);reg_close_root(registered);
    assert(!w->games_retry_ns);game_removed=0;
    puts("PASS desktop deferred games: busy retry with directory watches, real registry contents, removed title excluded, idempotent rescan");
    assert(!unlink(regpath));
    assert(!rmdir(registry));games_registry="/missing/registry";
    for (unsigned r=0;r<4;r++) links_roots[r]=saved[r];
    links_common_roots[0]=links_common_roots[1]=NULL;
    if (saved_profile) { assert(!setenv("USERPROFILE",saved_profile,1)); free(saved_profile); }
    pthread_mutex_destroy(&w->mutex); pthread_cond_destroy(&w->changed); free(w); free(d);
    snprintf(path,sizeof(path),"%s/Tools/Beta.lnk",roots[0]); assert(!unlink(path));
    snprintf(path,sizeof(path),"%s/Tools",roots[0]); assert(!rmdir(path));
    snprintf(path,sizeof(path),"%s/Alpha.lnk",roots[1]); assert(!unlink(path));
    snprintf(path,sizeof(path),"%s/readme.txt",roots[2]); assert(!unlink(path));
    snprintf(path,sizeof(path),"%s/Gamma.ciuki",roots[3]); assert(!unlink(path));
    for (unsigned r=0;r<4;r++) assert(!rmdir(roots[r]));
    assert(!rmdir(base));
    printf("PASS F2-95 shortcut scan: records reused when unchanged (reads=4 over 3 scans), games queried only on request, "
           "fx-idle43 60 s idle: scans=%u (img43: 6) game_queries=%u; explicit refresh remains immediate; "
           "layout0=profileless+two-users layout1=two-users common-programs=deduplicated\n",scans,games);
}

/* fx-accellost (T23 74f361b1: 5,186 "stall stage=shell" records with no input
 * or work pending and the CPU 77 % idle): the loop stamp was taken only before
 * the sleep, so the first blocking call of a turn after a one-second idle
 * sleep already looked 500 ms late. The turn stamps its own start; a real
 * block in a labelled call is still reported, naming that call. */
static void shell_stage_stamp_test(void)
{
    memset(&desktop_watchdog,0,sizeof(desktop_watchdog));
    uint32_t base=(uint32_t)(monotonic()/1000000ull);
    /* The previous turn: frame stamp at its start, loop stamp before sleeping. */
    __atomic_store_n(&desktop_watchdog.frame_ms,base,__ATOMIC_RELEASE);
    desktop_watchdog_loop((uint64_t)(base+1)*1000000ull,0); desktop_stage(STALL_IDLE);
    char line[512];
    assert(!desktop_stall_record(base+1000,line,sizeof(line))); /* asleep: idle limit */
    /* One second later the turn begins; its first call blocks for 2 ms. */
    desktop_turn_begin((uint64_t)(base+1001)*1000000ull);
    desktop_wait("power-status");
    assert(!desktop_stall_record(base+1003,line,sizeof(line)));
    /* A real 600 ms block in that call, with input owed, is reported and
     * named (fx-t23noise: an idle desktop owes no frame, so only owed input
     * or work makes a stall). */
    desktop_input_pending();
    assert(desktop_stall_record(base+1601,line,sizeof(line))>0);
    assert(strstr(line,"stage=shell") && strstr(line,"wait=power-status") &&
           strstr(line,"input_pending=1 work_pending=0"));
    memset(&desktop_watchdog,0,sizeof(desktop_watchdog));
    puts("PASS fx-accellost watchdog: a turn after a 1 s idle sleep is no shell stall; a 600 ms block names its call");
}
#ifdef CIUKI_MOUSE_SETTINGS_HOST
#include "mouse_settings_startup_test.inc"
#endif
int ciuki_intl_set_language(const char *);   /* fx-l10n: the expected LC_MESSAGES does not follow the host's locale */
int main(int argc,char **argv)
{
    ciuki_intl_set_language("en");
    gate_main_thread=pthread_self();
#ifdef CIUKI_MOUSE_SETTINGS_HOST
    if (argc==4 && !strcmp(argv[1],"--mouse-settings")) { mouse_settings_startup_test(argv[2],atoi(argv[3])); return 0; }
#endif
    if (argc==2 && !strcmp(argv[1],"--common-links")) { links_policy_test(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--startup-timestamps")) {
        assert(!setenv("CIUKI_DESK_DIAG","1",1)); /* same 240-byte gate as native */
        struct desk_client c={.pid=42,.window_id=7,.launched_ns=1000000000ull,
            .window_ns=1200000000ull,.damage_ns=1500000000ull};
        static struct desktop frame;
        frame.frame_stats.composite_ns=20000000;
        frame.frame_stats.present_ns=40000000;
        frame.frame_stats.presents=3;
        frame.frame_stats.lfb_bytes=100000;
        strcpy(c.application,"fixture.exe");
        first_frame_record(&frame,&c,1600000000ull);
        memset(c.application,'n',40); c.application[40]=0; c.pid=43; c.window_id=8;
        first_frame_record(&frame,&c,1600000000ull);
        c.pid=c.window_id=UINT32_MAX;
        c.window_ns=c.damage_ns=UINT64_MAX;
        frame.frame_stats.composite_ns=frame.frame_stats.present_ns=UINT64_MAX;
        frame.frame_stats.presents=frame.frame_stats.lfb_bytes=UINT64_MAX;
        first_frame_record(&frame,&c,UINT64_MAX);
        return 0;
    }
    idle_policy_test();
    if (argc==2 && !strcmp(argv[1],"--lease-idle")) {
        puts("PASS Q3 lease idle policy: retained damage/expired animations sleep, service/input deadlines live, repaint resumes on return");
        return 0;
    }
    shell_stage_stamp_test();
    idle_wake_test();
    if (argc==2 && !strcmp(argv[1],"--g18-snapshot")) { g18_snapshot_test(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--links")) { links_policy_test(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--folder-poll")) { gate_folder_poll(); return 0; }
    if (argc==4 && (!strcmp(argv[1],"--first-frame") || !strcmp(argv[1],"--normal-first-frame"))) {
        first_frame_portrait=argv[2]; first_frame_output=argv[3];
        normal_first_frame=!strcmp(argv[1],"--normal-first-frame");
    } else if (argc==4 && !strcmp(argv[1],"--handshake")) {
        handshake=true;
        client_messages=fopen(argv[2],"rb"); server_messages=fopen(argv[3],"wb");
        assert(client_messages && server_messages);
    } else if (argc==2 && !strcmp(argv[1],"--input-error")) input_error=true;
    else if (argc==2 && !strcmp(argv[1],"--late-input")) late_input=true;
    else if (argc==2 && !strcmp(argv[1],"--no-input")) no_input=true;
    else if (argc==2 && !strcmp(argv[1],"--report-error")) report_error=true;
    else if (argc==2 && !strcmp(argv[1],"--inherit-error")) inherit_error=true;
    else if (argc==2 && !strcmp(argv[1],"--spawn-error")) spawn_error=true;
    else if (argc==2 && !strcmp(argv[1],"--burst")) burst=true;
    else if (argc==2 && !strcmp(argv[1],"--flush-timeout")) flush_timeout=true;
    else if (argc==2 && !strcmp(argv[1],"--bad-command")) bad_command=true;
    else if (argc==2 && !strcmp(argv[1],"--poll-resource")) poll_resources=true;
    else if (argc==2 && !strcmp(argv[1],"--poll-invalid")) poll_invalid=true;
    else if (argc==2 && (!strcmp(argv[1],"--normal-spawn") || !strcmp(argv[1],"--capacity"))) normal_spawn=true;
    else assert(argc==1);
    desktop_spawn_host_init(!normal_spawn && !normal_first_frame);
    if (getenv("CIUKI_DESKTOP_HOST_SHIFTED")) desktop_spawn_host_shift_grants();
    if (first_frame_output) {
        char *args[]={"desktop","--test=crash-isolation","--gate",NULL};
        if (!setjmp(done)) { (void)run_desktop(normal_first_frame ? 1 : 3,args); assert(0); }
        desktop_spawn_host_finish();
        puts("desktop first frame: no input, production present captured PASS"); return 0;
    }
    if (late_input || no_input) desktop_spawn_host_no_input();
    if (normal_spawn) {
        if (!strcmp(argv[1],"--capacity")) {
            struct desktop *d=calloc(1,sizeof(*d)); assert(d);
            const struct desk_ops ops={.close=close}; desk_init(d,&ops,320,320);
            assert(ciuki_surface_create(320,320,CIUKI_SURFACE_XRGB8888)>=3);
            for (int i=0;i<DESK_CLIENTS;i++) d->clients[i].channel=64+i;
            errno=EBADF; assert(spawn_demo(d,"none",0)==-1 && errno==ENOSPC);
            free(d);
        } else {
            char *args[]={"desktop","--test=crash-isolation","--demo=none",NULL};
            if (!setjmp(done)) { (void)run_desktop(3,args); assert(0); }
        }
        desktop_spawn_host_finish(); return 0;
    }
    char *invalid[]={"desktop","--gate",NULL};assert(desktop_main(2,invalid)==2);
    char *args[]={"desktop","--test=crash-isolation","--gate",NULL};
    if (!setjmp(done)) {
        int result=run_desktop(3,args);
        if (input_error || inherit_error || spawn_error || flush_timeout || bad_command || poll_invalid) { assert(result==1); desktop_spawn_host_finish(); return result; }
        fprintf(stderr,"desktop_main returned %d errno=%d\n",result,errno);
        assert(0);
    }
    if (handshake) {
        assert(!fclose(client_messages) && !fclose(server_messages));
        desktop_spawn_host_finish();
        puts("desktop production HELLO/CREATE_WINDOW -> CONFIGURE/FOCUS/snapshot PASS");return 0;
    }
    if (late_input || no_input) {
        assert(desktop_spawn_host_node_opens()>0);
        desktop_spawn_host_finish();
        printf("desktop production main/supervisor/grant: %s draws and services IPC PASS\n",
               late_input ? "no input at start, USB keyboard attaches at 5 s, keys arrive" : "no input for 6 s");
        return 0;
    }
    assert(faults==5 && reaped==5 && running==5 && pongs==500 && presents>0 && summary_count>=26);
    if (poll_resources) {
        assert(poll_resource_step==4 && poll_resource_sleeps==3 && !expect_resource_sleep);
        puts("PASS q3logoff desktop: ENOMEM/EAGAIN/EINTR, bounded sleeps, invalid failed outputs ignored, input/IPC survive");
    }
    desktop_spawn_host_finish();
    puts("desktop production gate: five fault kinds, spawn mappings/groups, controller pacing, flush barriers, input summaries PASS");
    return 0;
}

int ciuki_display_query(struct ciuki_display_info *i) { (void)i; return -ENOSYS; }
int ciuki_display_recovery_query(struct ciuki_display_recovery *r) { (void)r; return -ENOSYS; }
int ciuki_display_recovery_retry(struct ciuki_display_recovery *r) { (void)r; return -ENOSYS; }
int ciuki_display_language(unsigned language) { (void)language; return -ENOSYS; }   /* fx-chromerec Part 10 */
int ciuki_display_set_refresh(uint16_t id,uint32_t rate) { (void)rate;return ciuki_display_set(id); }
int ciuki_display_set(uint16_t id) { (void)id; return -EPERM; }
int ciuki_display_accel(int fd,const struct ciuki_accel_request *q) { (void)fd;(void)q;return -ENOSYS; }
int ciuki_display_accel_info(int fd,uint32_t generation,struct ciuki_accel_info *out) { (void)fd;(void)generation;(void)out;return -ENOSYS; }
int ciuki_display_engine_info(int fd,uint32_t generation,struct ciuki_display_engine_info *out) { (void)fd;(void)generation;(void)out;return -ENOSYS; }
int ciuki_display_commands(int fd,uint32_t gen,struct ciuki_command_info *out) { (void)fd;(void)gen;(void)out;return -ENOSYS; }
int ciuki_display_batch(int fd,const void *p,uint32_t n,struct ciuki_batch_reply *out) { (void)fd;(void)p;(void)n;(void)out;return -ENOSYS; }
int ciuki_display_fence(int fd,uint64_t f,uint16_t a,uint32_t t,struct ciuki_batch_reply *out) { (void)fd;(void)f;(void)a;(void)t;(void)out;return -ENOSYS; }


int ap_preference_get(const char *dir,const char *id) { (void)dir; (void)id; return -1; }
int ap_preference_set(const char *dir,const char *id,const char *label,int action)
{ (void)dir; (void)id; (void)label; (void)action; return -1; }

/* This desktop fixture has no installed SETUP.STATE. */
int desk_firstboot(struct desktop *d) { (void)d; return 0; }
