/* SPDX-License-Identifier: MIT
 * Production Control Panel loop/jobs with host channels and a virtual clock.
 * Only the desktop turn and clock/poll boundary are replaced. Native wait
 * scheduling is independently exercised by control_display_wait_test.c. */
#include "replay_base.h"
#include "host_socket_undef.h"
#include <netdb.h>
#include <assert.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#undef SOCK_STREAM
#undef SOCK_NONBLOCK
#undef IPPROTO_IP
#undef IPPROTO_TCP
#undef IPPROTO_UDP
static int loop_poll(struct pollfd *,nfds_t,int);
static FILE *keyboard_profile_open(const char *,const char *);
#define poll loop_poll
#define main cp_native_main
#define fopen keyboard_profile_open
#include "../../../apps/control/main.c"
#undef fopen
#undef main
#undef poll
static char keyboard_machine[512];
static FILE *keyboard_profile_open(const char *path,const char *mode)
{ return fopen(keyboard_machine[0] && !strcmp(path,CFG_FILE) ? keyboard_machine : path,mode); }

static void keyboard_profile_binding(void)
{
    char folder[]="build/host/kbd-panel-XXXXXX";assert(mkdtemp(folder));
    char cwd[512];assert(getcwd(cwd,sizeof(cwd)));
    char personal[1024];snprintf(personal,sizeof(personal),"%s/%s/user.cfg",cwd,folder);
    snprintf(keyboard_machine,sizeof(keyboard_machine),"%s/machine.cfg",folder);
    FILE *f=fopen(keyboard_machine,"wb");assert(f);
    assert(fputs("keyboard=it\nkeyboard_default=1\n",f)>0 && !fclose(f));
    const char *original=getenv("CIUKI_SETTINGS");char *saved=original ? strdup(original) : NULL;
    assert(!setenv("CIUKI_SETTINGS",personal,1));
    static struct cp_main m;static char text[CFG_TEXT_MAX];static struct ciuki_settings parsed;
    size_t length=0;
    assert(!load(&m,text,sizeof(text),&length));cfg_defaults(&parsed);assert(!cfg_parse(&parsed,text,length));
    assert(parsed.keyboard_default==CFG_KEYS_IT && parsed.keyboard==CFG_KEYS_IT && !m.settings_profile_seen);
    f=fopen(personal,"wb");assert(f);assert(fputs("clock_24h=0\n",f)>0 && !fclose(f));
    assert(!load(&m,text,sizeof(text),&length));cfg_defaults(&parsed);assert(!cfg_parse(&parsed,text,length));
    assert(parsed.keyboard_default==CFG_KEYS_IT && m.settings_profile_seen);
    f=fopen(personal,"wb");assert(f);assert(fputs("keyboard=us\n",f)>0 && !fclose(f));
    assert(!load(&m,text,sizeof(text),&length));cfg_defaults(&parsed);assert(!cfg_parse(&parsed,text,length));
    assert(parsed.keyboard_default==CFG_KEYS_US && !unlink(personal));
    assert(load(&m,text,sizeof(text),&length)<0 && errno==ENOENT);
    assert(!mkdir(personal,0755));assert(load(&m,text,sizeof(text),&length)<0 && errno==EISDIR);
    assert(!rmdir(personal));
    if(saved) { assert(!setenv("CIUKI_SETTINGS",saved,1));free(saved); }else assert(!unsetenv("CIUKI_SETTINGS"));
    assert(!unlink(keyboard_machine) && !rmdir(folder));keyboard_machine[0]=0;
    puts("PASS fx-kbdlayout native Control Panel load: missing/partial profile inherits Italian; explicit US wins; vanished snapshot refused");
}

static uint64_t virtual_ns;
static int stopped, expected_timeout, waits, fail_send, event_mode;
static struct cp_main *event_panel;
static int (*adopted)(struct cp_main *);   /* fx-uaccounts: event_mode 2 check; NULL = program inventory */
static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static unsigned settings_reloads,program_reloads;
static int review_queue_error;
int cp_decoder_fd(void) { return -1; } /* No preview requested by these fixtures. */
uint64_t du_now(void) { return virtual_ns; }
static struct ciuki_message queued_request;
int du_window_queue(struct du_window *w,struct ciuki_message *msg)
{
    (void)w; queued_request=*msg;
    if(review_queue_error) return -ENOBUFS;
    if (msg->data[1]==DESK_SETTINGS) {
        if (desk_get32(msg->data+8)==DESK_SETTINGS_RELOAD) settings_reloads++;
        if (desk_get32(msg->data+8)==DESK_SETTINGS_PROGRAMS) program_reloads++;
    }
    return 0;
}
int du_window_set_title(struct du_window *w,const char *title)
{ (void)w; (void)title; return 0; }
void du_window_close(struct du_window *w) { w->closing=1; }
int du_window_turn(struct du_window *w,uint64_t t)
{
    if (stopped || w->closed || w->closing) return 0;
    du_tick(w->ui,t); if (w->ui->dirty) du_render(w->ui);
    return 1;
}
static int loop_poll(struct pollfd *fds,nfds_t n,int timeout)
{
    assert(n==3 && fds[2].fd>=0 && timeout==expected_timeout);
    if (event_mode==1) {
        /* Execute the real channel wait/dispatch once, then prove the next
         * native-loop idle turn has adopted the result without a heartbeat. */
        assert(timeout==-1); waits++;
        int r=poll(fds,n,3000);
        assert(r==1 && fds[2].revents&POLLIN); event_mode=2; return r;
    }
    if (event_mode==2) {
        if (adopted) assert(adopted(event_panel));
        else assert(event_panel->programs_ready && event_panel->program_count==1 && !event_panel->program_scan.started);
        event_mode=0;
    }
    /* An input event after 65 idle seconds, or exactly the real deadline.
     * A 10/50/1000 ms service fallback fails this assertion on static pages. */
    assert(timeout==-1 || timeout>=1000);
    waits++; virtual_ns+=timeout<0 ? 65000000000ull : (uint64_t)timeout*1000000ull;
    stopped=1; return 0;
}
int ciuki_channel_pair(int fd[2])
{
    /* Local packet IPC; read/write also work under the sandbox's network filter. */
    if (socketpair(AF_UNIX,SOCK_SEQPACKET,0,fd)) return -1;
    for (unsigned i=0;i<2;i++) assert(!fcntl(fd[i],F_SETFL,O_NONBLOCK));
    return 0;
}
int ciuki_channel_send(int fd,const struct ciuki_message *msg,uint32_t flags)
{
    if (fail_send) { errno=EIO; return -1; }
    (void)flags; ssize_t n=write(fd,msg,sizeof(*msg));
    return n==(ssize_t)sizeof(*msg) ? 0 : -1;
}
int ciuki_channel_recv(int fd,struct ciuki_message *msg,uint32_t flags)
{
    (void)flags; ssize_t n=read(fd,msg,sizeof(*msg));
    if (!n) { memset(msg,0,sizeof(*msg)); return 0; }
    return n==(ssize_t)sizeof(*msg) ? 1 : -1;
}
/* Native services are outside the fixture; program inventory has one record. */
/* The font service's recovery syscall (fx-fontinstall) has no kernel on the host. */
uint32_t ciuki_syscall(uint32_t n,uint32_t a,uint32_t b,uint32_t c,uint32_t d,uint32_t e,uint32_t f)
{ (void)n;(void)a;(void)b;(void)c;(void)d;(void)e;(void)f; return (uint32_t)-ENOSYS; }
/* fx-uipolish (c71c92866): User Accounts reads the Safe Mode bit from the recovery status
 * (syscall 99 STATUS); no kernel answers it on the host, so the page sees no Safe Mode. */
int ciuki_recovery_status(struct ciuki_recovery_status *status)
{ (void)status; errno=ENOSYS; return -1; }
/* Win32 adapter seams used by the font install service: nothing on the host answers them. */
uint32_t desk_w32_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{ (void)in;(void)n;(void)out;(void)cap; if (used) *used=0; return (uint32_t)-ENOSYS; }
int desk_w32_native_path(const char *path,char *out,size_t cap)
{ (void)path;(void)out;(void)cap; return -ENOSYS; }
int desk_w32_windows_path(const char *path,char *out,size_t cap)
{ (void)path;(void)out;(void)cap; return -ENOSYS; }
static unsigned device_queries;
int ciuki_devices(struct ciuki_devices_info *out)
{
    device_queries++;
    assert(out->version==CIUKI_DEVICES_VERSION && out->size==sizeof(*out));
    *out=(struct ciuki_devices_info){.version=CIUKI_DEVICES_VERSION,.size=sizeof(*out)};
    return 0;
}
int ciuki_dosvm(uint32_t op,struct ciuki_dosvm_command *c)
{ (void)op; (void)c; return -1; }
/* fx-uaccounts: a machine without network adapters; IPX setting refused. */
int ciuki_net_control(unsigned op,struct ciuki_net_control *c)
{ (void)op; (void)c; errno=ENODEV; return -1; }
int ciuki_system_setting_set(unsigned setting,const char *text,size_t length)
{ (void)setting; (void)text; (void)length; errno=ENOSYS; return -1; }
int ciuki_devctl(int fd,uint32_t op,void *record,uint32_t size)
{ (void)fd; (void)op; (void)record; (void)size; errno=ENODEV; return -1; }
int cp_program_list(struct cp_program_store *store,struct desk_uninstall_entry *out,unsigned cap)
{ (void)store; assert(cap); memset(out,0,sizeof(*out)); strcpy(out->name,"Fixture"); return 1; }
static unsigned program_page_variant;
int cp_program_page(struct cp_program_store *store,struct desk_uninstall_entry *out,unsigned cap,const struct desk_uninstall_entry *after)
{
    if(!program_page_variant)return cp_program_list(store,out,cap);
    assert(cap>=2);memset(out,0,2*sizeof(*out));
    if(!after){strcpy(out[0].name,"Alpha");strcpy(out[0].key,"alpha");out[0].inventory_more=1;strcpy(out[1].name,"Beta");strcpy(out[1].key,"beta");return 2;}
    assert(!strcmp(after->key,"beta"));strcpy(out[0].name,"Zulu renamed");strcpy(out[0].key,"selected");return 1;
}
/* cpaudit: no complete inventory here; the scan keeps the paged path above. */
int cp_program_inventory_load(struct cp_program_store *store) { (void)store; return 0; }
void cp_program_inventory_release(struct cp_program_store *store) { (void)store; }
int cp_program_import(struct cp_program_store *store,const char *path)
{ (void)store;(void)path;return -ENOSYS; }
int cp_program_shortcuts(struct cp_program_store *store,const char *path)
{ (void)store; (void)path; assert(!"list-only worker must not remove shortcuts"); return -ENOSYS; }
int cp_program_restore_shortcut(struct cp_program_store *store,const char *path)
{ (void)store; (void)path; assert(!"list-only worker must not install shortcuts"); return -ENOSYS; }
/* fx-accuninst: the inventory record and names (programs.c is not linked). */
static unsigned program_reports;
static pthread_t removal_ui;
static pthread_mutex_t removal_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t removal_changed=PTHREAD_COND_INITIALIZER;
static unsigned removal_stage,removal_release,removal_icons,removal_records;
static int removal_testing,removal_expected_error;
static void removal_gate(unsigned stage)
{
    assert(!pthread_equal(pthread_self(),removal_ui));
    pthread_mutex_lock(&removal_lock);removal_stage=stage;pthread_cond_broadcast(&removal_changed);
    while(removal_release<stage)pthread_cond_wait(&removal_changed,&removal_lock);
    pthread_mutex_unlock(&removal_lock);
}
void cp_program_report(struct cp_program_store *store,const struct desk_uninstall_entry *e,int count,uint32_t *digest)
{ (void)store; (void)e; (void)count; (void)digest; program_reports++; }
const char *cp_program_package(unsigned game) { (void)game; return "fixture"; }
const char *cp_program_kind(unsigned kind) { (void)kind; return "native"; }
int cp_program_remove_begin(struct cp_program_store *store,const struct desk_uninstall_entry *r)
{ (void)store; (void)r; assert(removal_testing && !pthread_equal(pthread_self(),removal_ui));return 0; }
int cp_program_remove_finish(struct cp_program_store *store,const struct desk_uninstall_entry *r,int result)
{ (void)store; (void)r; (void)result; assert(!"list-only worker must not remove programs"); return -ENOSYS; }
int cp_program_remove_load(struct cp_program_store *s,const struct desk_uninstall_entry *r,struct cp_program_cleanup **out)
{ (void)s;(void)r;assert(removal_testing);removal_gate(1);*out=malloc(1);assert(*out);return 0; }
void cp_program_remove_icons(struct cp_program_store *s,const struct cp_program_cleanup *c)
{
    assert(c && removal_testing && pthread_equal(pthread_self(),removal_ui));removal_icons++;
    if(s->forget_icon)s->forget_icon(s->ctx,"/Custom/Owned.lnk");
}
int cp_program_remove_commit(struct cp_program_store *s,const struct desk_uninstall_entry *r,struct cp_program_cleanup *c,int e)
{ (void)s;(void)r;assert(c && e==removal_expected_error && removal_testing);removal_gate(3);free(c);return e; }
void cp_program_record(struct cp_program_store *store,const struct desk_uninstall_entry *r,int result)
{ (void)store; (void)r;if(removal_testing){assert(result==removal_expected_error && pthread_equal(pthread_self(),removal_ui));removal_records++;} }
static int load_config(void *ctx,char *text,size_t cap,size_t *length)
{
    (void)ctx; const char *cfg="wallpaper=none\nclock_seconds=1\n";
    assert(strlen(cfg)<cap); strcpy(text,cfg); *length=strlen(cfg); return 0;
}
static uint64_t epoch(void *ctx) { (void)ctx; return 1791711660+virtual_ns/1000000000ull; }
static void init_panel(struct cp_main *m,int page)
{
    memset(m,0,sizeof(*m)); assert(!completion_start(m));
    m->assets_ready=1; m->window_title=NULL;
    du_init(&m->ui,pixels,CP_WIDTH,CP_HEIGHT);
    m->window.ui=&m->ui; m->window.configured=1; m->window.channel=-1;
    m->saved_w=CP_WIDTH; m->saved_h=CP_HEIGHT;
    m->app.host=(struct cp_host){.load=load_config,.now=epoch,.ctx=m,.job_notify=notify_completion};
    assert(!cp_attach(&m->app,&m->ui,page));
    panel_toolkit_attach(m);
    stopped=waits=event_mode=0;
}
static void finish_panel(struct cp_main *m)
{
    cp_job_finish(&m->registration_job);cp_job_finish(&m->assets); cp_job_finish(&m->program_scan); cp_job_finish(&m->setup_job); free(m->setup_cfg);
    cp_detach(&m->app); completion_stop(m);
    free(m->program_next); free(m->hwid_pci); free(m->hwid_usb);
}
static void drain(struct cp_main *m)
{
    struct ciuki_message msg;
    unsigned count=0;
    while (ciuki_channel_recv(m->completion[0],&msg,DONTWAIT)>0) { assert(msg.length==4 && ++count<2048); }
    assert(errno==EAGAIN);
}
static void await_completion(struct cp_main *m)
{
    struct pollfd fd={.fd=m->completion[0],.events=POLLIN};
    assert(poll(&fd,1,3000)==1 && fd.revents&POLLIN);
    drain(m);
}
static void toolkit_completion(void)
{
    static struct cp_main m;
    init_panel(&m,CP_HOME);
    assert(m.ui.wake && m.ui.wake_ctx==&m);
    du_wake(&m.ui); await_completion(&m);
    finish_panel(&m);
    puts("PASS toolkit Print/icon completion uses Control Panel's actual wait channel");
}
static void idle_pages(void)
{
    static struct cp_main m;
    for (int page=CP_HOME;page<CP_PAGES;page++) {
        virtual_ns=10000000000ull; init_panel(&m,page);
        /* f1-113: the Game controllers page samples live axes and save status once per second.
         * f1-110/f1-121: the Power page refreshes the cached ACPI/APM status once per second. */
        expected_timeout=m.app.page==CP_DATETIME || m.app.page==CP_SYSTEM || m.app.page==CP_SOUNDS ||
            m.app.page==CP_JOYSTICK || m.app.page==CP_POWER || m.app.page==CP_ACCESS ||
            m.app.page==CP_PCCARD ? 1000 : -1;   /* G25: the Accessibility page samples its live status once per second; fx-cardbus: PC Card follows insertions */
        assert(!control_run(&m) && waits==1);
        finish_panel(&m);
    }
    init_panel(&m,CP_DISPLAY); m.engine_next=virtual_ns+2000000000ull;
    expected_timeout=2000; assert(!control_run(&m) && waits==1); finish_panel(&m);
    /* An unconfigured Display must wait for configuration, without 1 ms retries. */
    init_panel(&m,CP_DISPLAY); m.window.configured=0;
    expected_timeout=-1; assert(!control_run(&m) && waits==1); finish_panel(&m);
    init_panel(&m,CP_HOME); m.app.close_pending=1;
    assert(!control_run(&m) && !waits && m.window.closing==1); finish_panel(&m);
    puts("PASS every Control Panel page: one event/deadline wait, no service polling; clocks/mixer/joystick/power 1s, graphics query 2s only");
}
static int gate, result;
static pthread_mutex_t gate_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_changed=PTHREAD_COND_INITIALIZER;
static void gated_work(void *ctx)
{
    (void)ctx; pthread_mutex_lock(&gate_lock);
    while (!gate) pthread_cond_wait(&gate_changed,&gate_lock);
    pthread_mutex_unlock(&gate_lock); result=42;
}
static void *release_gate(void *ctx)
{
    (void)ctx; nanosleep(&(struct timespec){.tv_nsec=50000000},NULL);
    pthread_mutex_lock(&gate_lock); gate=1;
    pthread_cond_signal(&gate_changed); pthread_mutex_unlock(&gate_lock); return NULL;
}
static int write_fixture(struct cfg_writer *writer,const char *text,size_t length)
{ (void)writer; assert(length==4 && !memcmp(text,"test",4)); return 0; }
static void jobs(const char *fonts)
{
    static struct cp_main m;
    init_panel(&m,CP_HOME); m.programs_requested=1;
    event_mode=1; event_panel=&m; expected_timeout=-1;
    assert(!control_run(&m) && waits==2 && !event_mode); finish_panel(&m);
    init_panel(&m,CP_HOME);
    assert(!mkdir(DOSBOX_SETTINGS_DIR,0700));
    struct game_ports_settings ports;game_ports_defaults(&ports);
    assert(!game_begin(&m,1,&ports));ports.com[0]=0; /* copied before the worker starts */
    await_completion(&m);struct cp_game_result game_result;
    assert(game_poll_result(&m,&game_result)==1 && !game_result.error && game_result.saved && game_result.ports.com[0]==1);
    unsigned queries=device_queries;assert(!game_begin(&m,1,NULL));await_completion(&m);
    assert(device_queries==queries+1);
    assert(game_poll_result(&m,&game_result)==1 && !game_result.error && !game_result.saved && game_result.ports.sequence==1 && game_result.devices_ok && cp_snapshot_valid(&game_result.devices));
    struct cp_job job={0}; pthread_t release;
    assert(!cp_job_start(&job,gated_work,NULL,notify_completion,&m));
    assert(!cp_job_ready(&job)); assert(cp_job_start(&job,gated_work,NULL,NULL,NULL)==-EBUSY);
    assert(!pthread_create(&release,NULL,release_gate,NULL));
    await_completion(&m); assert(cp_job_ready(&job)); cp_job_finish(&job);
    assert(result==42); pthread_join(release,NULL);
    /* Publication before registration stays readable; a full queue coalesces. */
    notify_completion(&m); await_completion(&m);
    for (unsigned i=0;i<1000;i++) notify_completion(&m);
    await_completion(&m);
    /* Production lazy assets start only after first paint and are adopted once. */
    m.assets_ready=0; m.assets_requested=1; m.ui.dirty=0; m.ui.frame_count=1;
    idle(&m); assert(m.assets.started); await_completion(&m);
    m.ui.capture=1; idle(&m); assert(!m.assets_ready && m.assets.started);
    m.ui.capture=-1; idle(&m); assert(m.assets_ready && !m.assets.started);
    /* Program inventory uses that same publication; adoption waits for modal close. */
    m.programs_requested=1; m.ui.dirty=0;
    idle(&m); assert(m.program_scan.started); await_completion(&m);
    m.ui.dialog.kind=DU_DLG_MESSAGE; idle(&m); assert(!m.programs_ready);
    m.ui.dialog.kind=0; idle(&m); assert(m.programs_ready && m.program_count==1 && !m.program_scan.started);
    assert(program_reports>=1); /* fx-accuninst: every adopted inventory is reported */
    /* A refresh whose insertion/rename moved the selected key to another
     * page retains that identity, instead of selecting a different row. */
    program_page_variant=1;m.program_has_focus=1;m.program_has_after=0;
    memset(&m.program_focus,0,sizeof(m.program_focus));strcpy(m.program_focus.key,"selected");strcpy(m.program_focus.name,"Old name");
    m.program_next=calloc(CP_PROGRAM_MAX,sizeof(*m.program_next));assert(m.program_next);
    scan_programs(&m);assert(m.next_program_count==1 && !strcmp(m.program_next[0].key,"selected"));
    assert(m.next_program_has_after && !strcmp(m.next_program_after.key,"beta"));
    free(m.program_next);m.program_next=NULL;m.program_has_focus=0;program_page_variant=0;
    /* Fonts complete away from Appearance and stay retained when returning. */
    m.app.host.fonts_async=1; m.app.host.fonts_path=fonts;
    cp_open(&m.app,CP_FONTS); du_render(&m.ui); idle(&m); assert(m.app.font_job);
    cp_open(&m.app,CP_HOME); du_render(&m.ui);
    await_completion(&m); idle(&m);
    assert(m.app.fonts_loaded==1 && m.app.font_count==12 && m.app.font_face && !m.ui.dirty);
    struct ciuki_font_face *face=m.app.font_face;
    cp_open(&m.app,CP_FONTS); assert(m.app.font_face==face && !m.app.font_job);
    cp_open(&m.app,CP_HOME); du_render(&m.ui);
    /* Durable writes publish a result before notifying, with no 50 ms check. */
    m.writer.write=write_fixture; m.writer.notify=notify_completion; m.writer.notify_ctx=&m;
    assert(!cfg_writer_start(&m.writer,"unused","unused")); m.writer_started=1;
    assert(!cfg_writer_submit(&m.writer,"test",4)); await_completion(&m);
    int error=-1; assert(settings_result(&m,&error) && !error && !settings_busy(&m));
    assert(!settings_result(&m,&error));
    cfg_writer_stop(&m.writer); m.writer_started=0;
    /* Pending ownership is joined on shutdown, including fonts. */
    cp_fonts_close(&m.app); cp_open(&m.app,CP_FONTS); du_render(&m.ui); idle(&m);
    assert(m.app.font_job); finish_panel(&m);
    puts("PASS jobs: registered/pre-wait wake, queue saturation, assets, deferred adoption, programs, retained fonts, durable settings and shutdown");
    init_panel(&m,CP_HOME); fail_send=1; notify_completion(&m); fail_send=0;
    struct pollfd fd={.fd=m.completion[0],.events=POLLIN};
    assert(poll(&fd,1,100)==1 && fd.revents&POLLHUP); finish_panel(&m);
    puts("PASS failed completion publication wakes peer HUP");
}
static int removal_write(struct cfg_writer *w,const char *text,size_t length)
{ (void)w;assert(text && length);removal_gate(2);return 0; }
static void removal_wait_stage(unsigned stage)
{
    pthread_mutex_lock(&removal_lock);
    while(removal_stage<stage)pthread_cond_wait(&removal_changed,&removal_lock);
    pthread_mutex_unlock(&removal_lock);
}
static void removal_allow(unsigned stage)
{
    pthread_mutex_lock(&removal_lock);removal_release=stage;pthread_cond_broadcast(&removal_changed);
    pthread_mutex_unlock(&removal_lock);
}
static void removal_workers(void)
{
    static struct cp_main m;init_panel(&m,CP_HOME);m.ui.frame_count=1;
    m.writer.write=removal_write;m.writer.notify=notify_completion;m.writer.notify_ctx=&m;
    assert(!cfg_writer_start(&m.writer,"unused","unused"));m.writer_started=1;
    removal_ui=pthread_self();removal_testing=1;
    struct desk_uninstall_entry entry={.kind=DESK_PROGRAM_NATIVE,.name="Owned fixture",.ownership="owned"};
    assert(program_remove(&m,&entry)==-EINPROGRESS);
    removal_wait_stage(1);idle(&m);du_render(&m.ui);
    assert(m.remove_phase==1 && !removal_icons && !cp_job_ready(&m.remove_job));
    removal_allow(1);await_completion(&m);idle(&m);
    removal_wait_stage(2);
    /* A previous save's completion is not proof that this still-busy
     * writer committed the removal snapshot. */
    pthread_mutex_lock(&m.writer.lock);m.writer.completed=1;pthread_mutex_unlock(&m.writer.lock);
    idle(&m);du_render(&m.ui);
    assert(m.remove_phase==2 && removal_icons==1 && !removal_records);
    /* Delayed settings barrier keeps no UI wait or registry call on this thread. */
    removal_allow(2);await_completion(&m);idle(&m);
    removal_wait_stage(3);idle(&m);du_render(&m.ui);
    assert(m.remove_phase==3 && !removal_records && !cp_job_ready(&m.remove_job));
    removal_allow(3);await_completion(&m);idle(&m);
    assert(!m.remove_phase && !m.remove_cleanup && removal_records==1);
    removal_testing=0;cfg_writer_stop(&m.writer);m.writer_started=0;finish_panel(&m);
    puts("PASS ownership finalization: blocked manifest load, settings barrier and registry/intent commit stay off UI; UI renders each phase; exact icons and completion once");
}
/* Real Regional Apply -> production save/apply/idle -> gated durable writer.
 * Cover both save orderings, including removal completing while Apply waits. */
static pthread_mutex_t regional_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t regional_changed=PTHREAD_COND_INITIALIZER;
static unsigned regional_writes,regional_release;
static unsigned regional_fail_write;
static int regional_write(struct cfg_writer *w,const char *text,size_t length)
{
    assert(!pthread_equal(pthread_self(),removal_ui));
    pthread_mutex_lock(&regional_lock);
    unsigned sequence=++regional_writes;pthread_cond_broadcast(&regional_changed);
    while(regional_release<sequence)pthread_cond_wait(&regional_changed,&regional_lock);
    pthread_mutex_unlock(&regional_lock);
    return sequence==regional_fail_write ? EROFS : cfg_write_file(w,text,length);
}
static void regional_wait(unsigned sequence)
{
    pthread_mutex_lock(&regional_lock);
    while(regional_writes<sequence)pthread_cond_wait(&regional_changed,&regional_lock);
    pthread_mutex_unlock(&regional_lock);
}
static void regional_allow(unsigned sequence)
{
    pthread_mutex_lock(&regional_lock);regional_release=sequence;
    pthread_cond_broadcast(&regional_changed);pthread_mutex_unlock(&regional_lock);
}
static int regional_load(void *ctx,char *text,size_t capacity,size_t *length)
{
    struct cp_main *m=ctx;int e=cfg_read_at(m->writer.path,text,capacity,length);
    if(e)errno=e;
    return e ? -1 : 0;
}
static void regional_removal_overlap(int applet_first,unsigned failed_write)
{
    static struct cp_main m;init_panel(&m,CP_HOME);m.ui.frame_count=1;
    char directory[512];snprintf(directory,sizeof(directory),"%s/regional-removal-XXXXXX",getenv("TMPDIR"));
    assert(mkdtemp(directory));char path[560],temporary[560];
    snprintf(path,sizeof(path),"%s/desktop.cfg",directory);snprintf(temporary,sizeof(temporary),"%s/desktop.tmp",directory);
    assert(cfg_icon_move(&m.app.cfg,"/Custom/Owned.lnk",10,20));
    assert(cfg_icon_move(&m.app.cfg,"/Custom/Shared.lnk",30,40));
    char *text=malloc(CFG_TEXT_MAX);assert(text);
    size_t n=cfg_format(&m.app.cfg,text,CFG_TEXT_MAX);assert(n && !cfg_write_at(path,temporary,text,n));free(text);
    regional_writes=regional_release=0;regional_fail_write=failed_write;settings_reloads=program_reloads=0;
    removal_expected_error=!applet_first && failed_write==1 ? -EROFS : 0;
    removal_stage=removal_release=removal_icons=removal_records=0;removal_ui=pthread_self();removal_testing=1;
    m.writer.write=regional_write;m.writer.notify=notify_completion;m.writer.notify_ctx=&m;
    assert(!cfg_writer_start(&m.writer,path,temporary));m.writer_started=1;
    m.app.host.load=regional_load;m.app.host.save=save;m.app.host.apply=apply;m.app.host.save_async=1;
    m.app.host.programs_changed=programs_changed;
    struct desk_uninstall_entry entry={.kind=DESK_PROGRAM_NATIVE,.name="Owned fixture",.ownership="owned"};
    cp_open(&m.app,CP_UNINSTALL);
    assert(program_remove(&m,&entry)==-EINPROGRESS);m.app.remove_busy=1;
    removal_wait_stage(1);
    cp_open(&m.app,CP_HOME);cp_open(&m.app,CP_REGIONAL);assert(m.app.page==CP_REGIONAL);
    if(!applet_first){
        removal_allow(1);await_completion(&m);idle(&m);regional_wait(1);
        assert(m.remove_phase==2 && m.settings_owner==CP_SETTINGS_REMOVAL);
    }
    du_post(&m.ui,DU_EV_SELECT,1801,1); /* Italian regional preset. */
    du_post(&m.ui,DU_EV_ACTIVATE,1802,0); /* Actual Apply handler. */
    assert(m.app.regional_saving && !m.app.cfg.regional.italian && !settings_reloads && m.reload_pending);
    cp_open(&m.app,CP_HOME);assert(m.app.page==CP_REGIONAL);
    if(applet_first){
        regional_wait(1);removal_allow(1);await_completion(&m);idle(&m);
        assert(m.remove_phase==4 && !removal_icons && m.app.regional_saving);
    }else assert(m.settings_next && m.settings_owner==CP_SETTINGS_REMOVAL);
    du_render(&m.ui);regional_allow(1);await_completion(&m);idle(&m);regional_wait(2);
    if(applet_first){
        assert(!m.app.regional_saving && m.app.cfg.regional.italian && settings_reloads==1);
        assert(m.remove_phase==2 && m.settings_owner==CP_SETTINGS_REMOVAL);
    }else{
        /* Removal's result cannot acknowledge the blocked Regional write. */
        assert(m.app.regional_saving && !settings_reloads && m.settings_owner==CP_SETTINGS_APPLET);
        removal_wait_stage(3);removal_allow(3);await_completion(&m);idle(&m);
        assert(!m.remove_phase && !m.app.remove_busy && m.app.regional_saving && !settings_reloads && !program_reloads);
        assert(m.reload_pending&(1u<<DESK_SETTINGS_RELOAD));
        assert(m.reload_pending&(1u<<DESK_SETTINGS_PROGRAMS));
    }
    regional_allow(2);await_completion(&m);idle(&m);
    if(applet_first){removal_wait_stage(3);removal_allow(3);await_completion(&m);idle(&m);}
    assert(!m.remove_phase && !m.settings_owner && !m.settings_next && !m.reload_pending);
    int applet_error=!applet_first && failed_write==2;
    assert(!m.app.regional_saving && m.app.cfg.regional.italian==!applet_error && removal_records==1);
    assert(settings_reloads==!applet_error && program_reloads==1);
    assert((m.ui.dialog.kind!=0)==applet_error); /* Only the applet's failure owns this notice. */
    if(applet_error)du_dialog_close(&m.ui);
    struct ciuki_settings *saved=malloc(sizeof(*saved));text=malloc(CFG_TEXT_MAX);assert(saved && text);
    assert(!cfg_read_at(path,text,CFG_TEXT_MAX,&n));cfg_defaults(saved);assert(!cfg_parse(saved,text,n));
    int x,y;assert(saved->regional.italian==!applet_error);
    assert(!strcmp(saved->regional.value[REG_DECIMAL],applet_error ? "." : ","));
    assert(!cfg_icon_position(saved,"/Custom/Owned.lnk",&x,&y));
    assert(cfg_icon_position(saved,"/Custom/Shared.lnk",&x,&y));free(saved);free(text);
    cp_open(&m.app,CP_HOME);assert(m.app.page==CP_HOME);assert(cp_close(&m.app) && m.app.quit);
    removal_testing=removal_expected_error=0;cfg_writer_stop(&m.writer);m.writer_started=0;finish_panel(&m);
    assert(!unlink(path) && !rmdir(directory));
    if(failed_write){puts("PASS gated settings failure goes only to its owner; Regional input/navigation/close unblocked");return;}
    puts(applet_first ? "PASS Regional Apply before removal snapshot: delivered save/reload, merged regional values, navigation/close" :
         "PASS Regional Apply during removal write: distinct completions, deferred save, exact icons, both reloads, navigation/close");
}
/* fx-uaccounts: pages without a one-second heartbeat adopt their worker's
 * result on the loop turn after its completion token. User Accounts kept
 * "Reading the accounts..." on the target because idle() ran cp_tick (the
 * only adopter) on clock pages alone. The production accounts glue runs here
 * without an account service seam (ENOSYS): the failed READ is reported once
 * and not re-submitted by the rebuild. The real ACCOUNTS service path is
 * tests/host/security/test_control_panel_accounts.py. */
static int accounts_adopted(struct cp_main *m)
{
    char want[96]; snprintf(want,sizeof(want),"The account service is not available (%d). Try again later.",-ENOSYS);
    return !m->app.account_busy && m->app.account_loaded && !m->accounts_job.started && !m->app.accounts.valid &&
           !strcmp(m->app.account_note,want);
}
static int network_adopted(struct cp_main *m)
{
    return !m->app.network_busy && m->app.network_loaded && !m->network_worker.active &&
           !strcmp(m->app.network_message,"Network status refreshed.");
}
static int setup_adopted(struct cp_main *m)
{
    return !m->app.setup_busy && m->app.setup_loaded && !m->setup_job.started && !m->app.setup.error &&
        m->app.setup.count==1 && m->app.setup.rows[0].present==1;
}
static void component_worker(void)
{
    char folder[1024],path[1100];
    snprintf(folder,sizeof(folder),"%s/setup-XXXXXX",getenv("TMPDIR")); assert(mkdtemp(folder));
    snprintf(path,sizeof(path),"%s/system",folder); assert(!mkdir(path,0700));
    snprintf(path,sizeof(path),"%s/Programs",folder); assert(!mkdir(path,0700));
    snprintf(path,sizeof(path),"%s/Programs/mines",folder); FILE *f=fopen(path,"wb"); assert(f && fwrite("test",1,4,f)==4 && !fclose(f));
    snprintf(path,sizeof(path),"%s/system/SETUP.LST",folder); f=fopen(path,"wb"); assert(f);
    assert(fprintf(f,"CIUKICMP1\nC\tgames-native\tGames\tTest game.\nF\tgames-native\tF0000000.BIN\t4\t%064d\t/Programs/mines\n",0)>0 && !fclose(f));
    static struct cp_main m;
    init_panel(&m,CP_HOME); m.setup_root=folder;
    m.app.host.setup_begin=setup_begin_io; m.app.host.setup_poll=setup_poll_io;
    cp_open(&m.app,CP_UNINSTALL);
    du_post(&m.ui,DU_EV_SELECT,CP_SETUP_TABS,1); assert(m.app.setup_busy && m.setup_job.started);
    event_mode=1; event_panel=&m; adopted=setup_adopted; expected_timeout=-1;
    assert(!control_run(&m) && waits==2 && !event_mode);
    finish_panel(&m); adopted=NULL;
    snprintf(path,sizeof(path),"%s/system/SETUP.LST",folder); assert(!unlink(path));
    snprintf(path,sizeof(path),"%s/Programs/mines",folder); assert(!unlink(path));
    snprintf(path,sizeof(path),"%s/system",folder); assert(!rmdir(path));
    snprintf(path,sizeof(path),"%s/Programs",folder); assert(!rmdir(path)); assert(!rmdir(folder));
    puts("PASS CiukiOS Setup production worker: real manifest scan, completion wake and next-turn UI adoption without a heartbeat");
}
static void worker_pages(void)
{
    static struct cp_main m;
    init_panel(&m,CP_HOME); accounts_attach(&m.app.host);
    cp_open(&m.app,CP_USERS); assert(m.app.account_busy && m.accounts_job.started);
    event_mode=1; event_panel=&m; adopted=accounts_adopted; expected_timeout=-1;
    assert(!control_run(&m) && waits==2 && !event_mode);
    struct du_widget *line=du_get(&m.ui,1652);   /* UA_NOTE: failed READ is adopted and reported once. */
    assert(m.app.account_loaded && !m.app.account_busy && line && strstr(line->text,"account service is not available"));
    finish_panel(&m);
    init_panel(&m,CP_HOME);
    m.network_worker.notify=notify_completion; m.network_worker.notify_ctx=&m;
    m.app.host.network_begin=network_begin; m.app.host.network_poll=network_poll;
    cp_open(&m.app,CP_NETWORK); assert(m.app.network_busy && m.network_worker.active);
    event_mode=1; event_panel=&m; adopted=network_adopted; expected_timeout=-1;
    assert(!control_run(&m) && waits==2 && !event_mode);
    network_worker_stop(&m.network_worker); finish_panel(&m); adopted=NULL;
    puts("PASS User Accounts and Network adopt their worker results on the turn after the completion, without a heartbeat; a failed READ is reported once");
}
/* A game result cannot consume the independent Start Menu mailbox. */
static void no_work(void *ctx) { (void)ctx; }
static void independent_jobs(void)
{
    static struct cp_main m; init_panel(&m,CP_HOME);
    assert(!cp_job_start(&m.menu_job,no_work,NULL,notify_completion,&m));
    await_completion(&m);
    assert(!game_begin(&m,1,NULL)); await_completion(&m);
    struct cp_game_result game;
    assert(game_poll_result(&m,&game)==1);
    assert(m.menu_job.started && cp_job_ready(&m.menu_job));
    m.app.host.menu_poll=menu_poll_io; m.app.menu_busy=1;
    cp_menu_poll(&m.app); assert(!m.app.menu_busy && !m.menu_job.started);
    finish_panel(&m); puts("PASS game adoption preserves the independent menu completion");
}
static void guarded_adoption(void)
{
    static struct cp_main m;
    for (int capture=0;capture<2;capture++) {
        init_panel(&m,CP_HOME); m.app.host.game_begin=game_begin; m.app.host.game_poll=game_poll_result;
        cp_game_open(&m.app,1); assert(m.app.game_busy); await_completion(&m);
        if (capture) m.ui.capture=1;
        else { static const char *const buttons[]={"OK"};
            du_message(&m.ui,999,"Keep open","A modal dialog",0,buttons,1,0,0); }
        /* All callers: direct adopter, tick, ready-game idle, heartbeat,
         * pending navigation and pending close. */
        cp_jobs_poll(&m.app); assert(m.app.game_busy);
        cp_tick(&m.app); assert(m.app.game_busy);
        idle(&m); assert(m.app.game_busy);
        m.app.display_write=1; m.app.navigation_pending=1; m.app.next_page=CP_JOYSTICK;
        idle(&m); assert(m.app.game_busy);
        m.app.close_pending=1;
        idle(&m); assert(m.app.game_busy);
        assert(capture ? m.ui.capture==1 : m.ui.dialog.kind==DU_DLG_MESSAGE);
        m.app.display_write=m.app.navigation_pending=m.app.close_pending=m.app.quit=0;
        m.ui.capture=-1; if (!capture) du_dialog_close(&m.ui);
        cp_jobs_poll(&m.app); assert(!m.app.game_busy && !m.game_job.started);
        finish_panel(&m);
    }
    puts("PASS modal/capture guard applies to every shared adoption caller");
}
static struct ciuki_settings input_saved;
static unsigned input_applied;
static int input_load(void *ctx,char *text,size_t size,size_t *length)
{(void)ctx;*length=cfg_format(&input_saved,text,size);return *length ? 0 : -1;}
static int input_save(void *ctx,const char *text,size_t length)
{(void)ctx;cfg_defaults(&input_saved);return cfg_parse(&input_saved,text,length) ? -1 : 0;}
static int input_apply(void *ctx,unsigned request,int value,int flag)
{(void)ctx;(void)value;(void)flag;assert(request==DESK_SETTINGS_RELOAD);input_applied++;return 0;}
static void input_properties(void)
{
    static struct cp_main m;cfg_defaults(&input_saved);strcpy(input_saved.extra,"foreign=preserved\n");
    init_panel(&m,CP_MOUSE);m.app.host.load=input_load;m.app.host.save=input_save;m.app.host.apply=input_apply;
    du_post(&m.ui,DU_EV_CHANGE,1503,1);du_post(&m.ui,DU_EV_ACTIVATE,CP_APPLY,0);assert(input_saved.mouse_swap);
    du_post(&m.ui,DU_EV_CHANGE,1504,6);du_post(&m.ui,DU_EV_ACTIVATE,CP_APPLY,0);assert(input_saved.mouse_trails==7);
    du_post(&m.ui,DU_EV_CHANGE,1505,101);du_post(&m.ui,DU_EV_ACTIVATE,CP_APPLY,0);assert(input_saved.wheel_lines==101);
    struct du_widget *test=du_get(&m.ui,1508);assert(test);
    m.ui.now=1000000000;du_post(&m.ui,DU_EV_ACTIVATE,1508,0);
    m.ui.now+=200000000;du_post(&m.ui,DU_EV_ACTIVATE,1508,0);assert(!strcmp(test->text,"Double click detected"));
    du_post(&m.ui,DU_EV_ACTIVATE,1506,0); assert(m.app.mouse_tab==1);
    assert(du_get(&m.ui,4300) && du_get(&m.ui,4301) && du_get(&m.ui,4302));
    du_post(&m.ui,DU_EV_SELECT,4300,3);du_post(&m.ui,DU_EV_ACTIVATE,CP_APPLY,0); assert(input_saved.pointer_scheme==3);
    struct du_event browse={.type=DU_EV_DIALOG,.id=4306,.text="assets/cursors/hourglass.ani"};
    /* Persisted native paths are absolute; invalid relative paths leave roles intact. */
    m.ui.event(&m.ui,&browse,m.ui.user); assert(!input_saved.pointer_file[0][0]);
    char cursor_path[512]; assert(getcwd(cursor_path,sizeof(cursor_path)));
    strcat(cursor_path,"/assets/cursors/hourglass.ani");
    du_post(&m.ui,DU_EV_SELECT,4301,1);du_post(&m.ui,DU_EV_ACTIVATE,CP_APPLY,0); browse.text=cursor_path;
    m.ui.event(&m.ui,&browse,m.ui.user);
    assert(m.app.pointer_job.started && !input_saved.pointer_file[1][0]);
    await_completion(&m); idle(&m);du_post(&m.ui,DU_EV_ACTIVATE,CP_APPLY,0);
    assert(!strcmp(input_saved.pointer_file[1],cursor_path));
    assert(!input_saved.pointer_file[0][0]);
    struct du_event name={.type=DU_EV_DIALOG,.id=4305,.text="My Pointers"};
    m.ui.event(&m.ui,&name,m.ui.user);du_post(&m.ui,DU_EV_ACTIVATE,CP_APPLY,0); assert(!strcmp(input_saved.pointer_name,"My Pointers"));
    cp_open(&m.app,CP_MOUSE); du_post(&m.ui,DU_EV_ACTIVATE,1506,0);
    assert(!strcmp(m.app.cfg.pointer_name,"My Pointers"));
    du_post(&m.ui,DU_EV_ACTIVATE,4304,0);du_post(&m.ui,DU_EV_ACTIVATE,CP_APPLY,0); assert(!input_saved.pointer_saved[0].name[0]);
    cp_open(&m.app,CP_KEYBOARD);
    du_post(&m.ui,DU_EV_CHANGE,1500,3);du_post(&m.ui,DU_EV_ACTIVATE,CP_APPLY,0);du_post(&m.ui,DU_EV_CHANGE,1501,0);du_post(&m.ui,DU_EV_ACTIVATE,CP_APPLY,0);
    du_post(&m.ui,DU_EV_CHANGE,1502,0);du_post(&m.ui,DU_EV_ACTIVATE,CP_APPLY,0);du_post(&m.ui,DU_EV_SELECT,1507,0);du_post(&m.ui,DU_EV_ACTIVATE,CP_APPLY,0);
    assert(input_saved.repeat_delay==3 && !input_saved.repeat_speed && !input_saved.cursor_blink_ms && !input_saved.layout_switch);
    assert(input_saved.mouse_swap && input_saved.mouse_trails==7 && strstr(input_saved.extra,"foreign=preserved") && input_applied==11);
    puts("PASS WM-21 Mouse Pointers page, scheme list, Browse one role, Save As/Delete and reopen persistence");
    assert(du_get(&m.ui,1515) && du_get(&m.ui,1515)->kind==DU_EDIT);
    finish_panel(&m);puts("PASS G12 Keyboard/Mouse controls, double-click test, durable merge and apply");
}

static void pointer_browse_jobs(void)
{
    static struct cp_main m;
    cfg_defaults(&input_saved);
    init_panel(&m,CP_MOUSE); m.app.host.save=input_save; m.app.host.apply=input_apply;
    du_post(&m.ui,DU_EV_ACTIVATE,1506,0);
    char folder[]="/tmp/ciuki-browse-XXXXXX"; assert(mkdtemp(folder));
    char path[512]; snprintf(path,sizeof(path),"%s/slow.cur",folder); assert(!mkfifo(path,0600));
    struct du_event browse={.type=DU_EV_DIALOG,.id=4306,.text=path};
    m.ui.event(&m.ui,&browse,m.ui.user);
    assert(m.app.pointer_job.started && !cp_job_ready(&m.app.pointer_job));
    /* A blocked file open must not stall page navigation or job service. */
    cp_jobs_poll(&m.app); cp_open(&m.app,CP_KEYBOARD);
    assert(m.app.page==CP_KEYBOARD && m.app.pointer_job.started);
    int writer=open(path,O_WRONLY); assert(writer>=0); close(writer);
    await_completion(&m); idle(&m);
    assert(!m.app.pointer_job.started && !input_saved.pointer_file[0][0] && !m.app.status[0]);
    assert(!unlink(path) && !rmdir(folder));
    /* Even a successful result is obsolete if the Pointers page was closed
     * and reopened before adoption. It must not save into that new view. */
    cp_open(&m.app,CP_MOUSE); du_post(&m.ui,DU_EV_ACTIVATE,1506,0);
    assert(getcwd(path,sizeof(path))); strcat(path,"/assets/cursors/hourglass.ani");
    m.ui.event(&m.ui,&browse,m.ui.user); await_completion(&m);
    assert(cp_job_ready(&m.app.pointer_job));
    cp_open(&m.app,CP_KEYBOARD); cp_open(&m.app,CP_MOUSE);
    idle(&m); assert(!m.app.pointer_job.started && !input_saved.pointer_file[0][0]);
    /* A scheme change also invalidates a successful outstanding Browse. */
    du_post(&m.ui,DU_EV_ACTIVATE,1506,0);
    m.ui.event(&m.ui,&browse,m.ui.user); await_completion(&m);
    du_post(&m.ui,DU_EV_SELECT,4300,3); du_post(&m.ui,DU_EV_ACTIVATE,CP_APPLY,0); idle(&m);
    assert(!m.app.pointer_job.started && input_saved.pointer_scheme==3 && !input_saved.pointer_file[0][0]);
    finish_panel(&m);
    puts("PASS Browse validates off UI thread, preserves responsive navigation, discards stale page and settings generations");
}

static void touchpad_broker(void)
{
    static struct cp_main m; init_panel(&m,CP_MOUSE);
    m.app.host.touchpad_query=touchpad_query;
    assert(!touchpad_query(&m) && m.touchpad_serial);
    unsigned serial=m.touchpad_serial, count=m.ui.count;
    assert(!touchpad_query(&m) && m.touchpad_serial==serial);
    struct desk_packet result={.opcode=DESK_TOUCHPAD_RESULT,.serial=serial,
        .touchpad={.version=1,.size=sizeof(struct ciuki_touchpad_settings),.supported=1}};
    m.ui.capture=0; on_message(&m.window,&result,&m);
    assert(m.touchpad_supported && m.app.device_refresh_pending && m.ui.count==count);
    m.ui.capture=-1; cp_jobs_poll(&m.app);
    assert(!m.app.device_refresh_pending && m.ui.count==count+2 && !m.touchpad_serial);
    finish_panel(&m);
    puts("PASS touchpad broker: cached capability, one request, modal/capture-safe completion adoption without heartbeat");
}

static void settings_broadcast_broker(void)
{
    static struct cp_main m; init_panel(&m,CP_MOUSE);
    cfg_defaults(&input_saved);m.app.host.load=input_load;
    struct desk_packet state={.opcode=DESK_INPUT_STATE};
    on_message(&m.window,&state,&m);assert(!m.app.settings_refresh_pending);
    state.flags=2|DESK_INPUT_THREAD_LAYOUT;on_message(&m.window,&state,&m);assert(!m.app.settings_refresh_pending);
    state.flags=2;input_saved.mouse_swap=1;on_message(&m.window,&state,&m);
    assert(m.app.settings_refresh_pending);cp_jobs_poll(&m.app);
    assert(m.app.cfg.mouse_swap && !m.app.settings_refresh_pending && du_get(&m.ui,CP_APPLY)->disabled);
    finish_panel(&m);
    puts("PASS settings broker: real on_message filters queries/thread layout and adopts desktop SENDCHANGE without a timer");
}
static void recording_broker(void)
{
    static struct cp_main m;
    struct ciuki_mixer_line line={.version=1,.size=sizeof(line),.line=CIUKI_MIXER_MIC,
        .recording=1,.left=27,.right=27};
    assert(!audio_line(&m,&line,1));
    assert(desk_get32(queued_request.data+8)==27 && desk_get32(queued_request.data+12)==27);
    assert(desk_get32(queued_request.data+16)==0 && desk_get32(queued_request.data+20)==CIUKI_MIXER_MIC &&
        desk_get32(queued_request.data+24)==1);
    line.selected=1; assert(!audio_line(&m,&line,1));
    assert(desk_get32(queued_request.data+16)==1);
    puts("PASS recording broker: shared mixer request preserves recording flag, source, independent level and explicit selection");
}

static int review_write_error;
static unsigned review_write_calls;
static int review_write(struct cfg_writer *w,const char *text,size_t n)
{ review_write_calls++; return review_write_error ? review_write_error : cfg_write_file(w,text,n); }
static void review_emit(struct cp_main *m,int type,int id,int value)
{
    struct du_widget *w=du_get(&m->ui,id); if(w && type==DU_EV_CHANGE) w->value=value;
    struct du_event e={.type=type,.id=id,.index=value}; m->ui.event(&m->ui,&e,m->ui.user);
}
static void review_finish_save(struct cp_main *m)
{
    for(unsigned k=0;k<3000;k++) {
        settings_poll(m);
        if(!settings_busy(m)) return;
        struct timespec t={.tv_nsec=1000000}; nanosleep(&t,NULL);
    }
    assert(!"settings completion timed out");
}
static void review_transactions(int first_profile,int page)
{
    char folder[]="build/host/cp-review-XXXXXX"; assert(mkdtemp(folder));
    char cwd[512],path[1024],temporary[1060]; assert(getcwd(cwd,sizeof(cwd)));
    snprintf(path,sizeof(path),"%s/%s/desktop.cfg",cwd,folder); snprintf(temporary,sizeof(temporary),"%s.cpl",path);
    const char *old=getenv("CIUKI_SETTINGS"); char *original=old ? strdup(old) : NULL;
    assert(!setenv("CIUKI_SETTINGS",path,1));
    static struct cp_main m; init_panel(&m,CP_HOME);
    m.app.host.load=load; m.app.host.save=save; m.app.host.apply=apply; m.app.host.save_async=1;
    m.app.host.settings_begin=settings_begin; m.app.host.settings_end=settings_end;
    m.writer.write=review_write; assert(!cfg_writer_start(&m.writer,path,temporary)); m.writer_started=1;
    review_write_calls=0;
    cp_open(&m.app,page);
    int ok=page==CP_REGIONAL ? 1803 : CP_OK;
    int apply_id=page==CP_DATETIME ? 1610 : page==CP_REGIONAL ? 1802 : CP_APPLY;
    if(page==CP_MOUSE) review_emit(&m,DU_EV_CHANGE,1503,1);
    else if(page==CP_DATETIME) m.app.cfg.clock_seconds^=1;
    else { assert(page==CP_REGIONAL); review_emit(&m,DU_EV_SELECT,1801,1); }
    if(first_profile) {
        review_write_error=EIO; review_emit(&m,DU_EV_ACTIVATE,ok,0); review_finish_save(&m);
        assert(!m.settings_profile_seen && !m.app.quit && !du_get(&m.ui,CP_APPLY)->disabled);
        du_dialog_close(&m.ui); review_write_error=0;
        review_emit(&m,DU_EV_ACTIVATE,ok,0); review_finish_save(&m);
        assert(m.settings_profile_seen && m.app.quit);
        puts("PASS review first profile: real loader/submission/completion failure retries inherited settings and creates the file");
    } else {
        review_queue_error=1; review_emit(&m,DU_EV_ACTIVATE,ok,0); review_finish_save(&m);
        assert(!m.app.quit && !du_get(&m.ui,apply_id)->disabled);
        assert(strstr(du_get(&m.ui,3)->text,"retry updating the desktop"));
        unsigned writes_before=review_write_calls;
        review_queue_error=0; review_emit(&m,DU_EV_ACTIVATE,ok,0);
        assert(m.app.quit && !settings_busy(&m) && review_write_calls==writes_before);
        puts("PASS review deferred reload: durable save followed by queue failure keeps OK open and Apply retries reload");
    }
    cfg_writer_stop(&m.writer); m.writer_started=0; finish_panel(&m);
    assert(!unlink(path) && !rmdir(folder));
    if(original) { assert(!setenv("CIUKI_SETTINGS",original,1)); free(original); } else assert(!unsetenv("CIUKI_SETTINGS"));
}
static void review_concurrent_apply(void)
{
    char folder[]="build/host/cp-concurrent-XXXXXX"; assert(mkdtemp(folder));
    char cwd[512],path[1024],temporary[1060]; assert(getcwd(cwd,sizeof(cwd)));
    snprintf(path,sizeof(path),"%s/%s/desktop.cfg",cwd,folder); snprintf(temporary,sizeof(temporary),"%s.cpl",path);
    FILE *f=fopen(path,"wb"); assert(f && fputs("mouse_swap=0\nrepeat_delay=1\n",f)>0 && !fclose(f));
    const char *old=getenv("CIUKI_SETTINGS"); char *original=old ? strdup(old) : NULL;
    assert(!setenv("CIUKI_SETTINGS",path,1));
    int to_child[2],to_parent[2]; assert(!pipe(to_child) && !pipe(to_parent));
    pid_t child=fork(); assert(child>=0);
    static struct cp_main m; init_panel(&m,CP_HOME);
    m.app.host.load=load; m.app.host.save=save; m.app.host.apply=apply; m.app.host.save_async=1;
    m.app.host.settings_begin=settings_begin; m.app.host.settings_end=settings_end;
    m.writer.write=child ? regional_write : review_write;
    assert(!cfg_writer_start(&m.writer,path,temporary)); m.writer_started=1;
    cp_open(&m.app,child ? CP_MOUSE : CP_KEYBOARD);
    if(!child) {
        close(to_child[1]); close(to_parent[0]); char token;
        review_emit(&m,DU_EV_CHANGE,1500,3);
        assert(read(to_child[0],&token,1)==1);
        review_emit(&m,DU_EV_ACTIVATE,CP_APPLY,0);
        assert(!settings_busy(&m) && !du_get(&m.ui,CP_APPLY)->disabled);
        assert(write(to_parent[1],"B",1)==1);
        assert(read(to_child[0],&token,1)==1);
        review_emit(&m,DU_EV_ACTIVATE,CP_OK,0); review_finish_save(&m);
        assert(m.app.quit && m.app.cfg.mouse_swap && m.app.cfg.repeat_delay==3);
        cfg_writer_stop(&m.writer); m.writer_started=0; finish_panel(&m);
        close(to_child[0]); close(to_parent[1]); _exit(0);
    }
    close(to_child[0]); close(to_parent[1]);
    removal_ui=pthread_self(); regional_writes=regional_release=regional_fail_write=0;
    review_emit(&m,DU_EV_CHANGE,1503,1); review_emit(&m,DU_EV_ACTIVATE,CP_APPLY,0);
    regional_wait(1);
    assert(write(to_child[1],"G",1)==1);
    struct pollfd fd={.fd=to_parent[0],.events=POLLIN}; assert(poll(&fd,1,5000)>0);
    char token; assert(read(to_parent[0],&token,1)==1 && token=='B');
    regional_allow(1); review_finish_save(&m); assert(!m.settings_guard.held);
    assert(write(to_child[1],"R",1)==1); int status; assert(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));
    char *text=malloc(CFG_TEXT_MAX); assert(text); size_t n;
    assert(!cfg_read_at(path,text,CFG_TEXT_MAX,&n)); static struct ciuki_settings cfg;
    cfg_defaults(&cfg); cfg_parse(&cfg,text,n); free(text);
    assert(cfg.mouse_swap && cfg.repeat_delay==3);
    cfg_writer_stop(&m.writer); m.writer_started=0; finish_panel(&m);
    close(to_child[1]); close(to_parent[0]); assert(!unlink(path) && !rmdir(folder));
    if(original) { assert(!setenv("CIUKI_SETTINGS",original,1)); free(original); } else assert(!unsetenv("CIUKI_SETTINGS"));
    puts("PASS review concurrent Apply: two processes, held durable write, busy draft retained, retry merges both edits");
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    setvbuf(stdout,NULL,_IONBF,0);
    const char *review=getenv("CIUKI_REVFIX_CASE");
    if(review) {
        if(!strcmp(review,"first-profile")) review_transactions(1,CP_MOUSE);
        else if(!strcmp(review,"reload")) { review_transactions(0,CP_MOUSE); review_transactions(0,CP_DATETIME); review_transactions(0,CP_REGIONAL); }
        else if(!strcmp(review,"concurrent")) review_concurrent_apply();
        else assert(0);
        return 0;
    }
    keyboard_profile_binding(); settings_broadcast_broker();
    review_transactions(1,CP_MOUSE); review_transactions(0,CP_MOUSE); review_transactions(0,CP_DATETIME); review_transactions(0,CP_REGIONAL);
    review_concurrent_apply();
    assert(argc==2); recording_broker(); touchpad_broker(); input_properties();pointer_browse_jobs();idle_pages(); jobs(argv[1]);removal_workers(); regional_removal_overlap(1,0);regional_removal_overlap(0,0);
    toolkit_completion();
    regional_removal_overlap(0,1);regional_removal_overlap(0,2);worker_pages(); component_worker(); independent_jobs(); guarded_adoption();
    puts("PASS Control Panel event-driven jobs"); fflush(stdout); return 0;
}
