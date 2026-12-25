/* Production shell launcher with an explicit descriptor/process boundary.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <stdint.h>
static int fixture_history_get(uint32_t,const char *,const char *,char *,unsigned);
static int fixture_history_set(uint32_t,const char *,const char *,const char *);
#define fm_registry_root_get fixture_history_get
#define fm_registry_root_set fixture_history_set
#include "fake.h"
#ifndef __i386__
#undef DT_UNKNOWN
#undef DT_CHR
#undef DT_DIR
#undef DT_REG
#endif
#include <dirent.h>
#undef ILL_ILLOPC
#undef FPE_INTDIV
#undef SEGV_MAPERR
#undef SEGV_ACCERR
#undef BUS_ADRALN
#include <signal.h>
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <unistd.h>
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "dos_alias_fixture.h"
#include "program_icon_fixture.h"
#include "../../../apps/control/internet_storage.h"
static const char *findnet_options_path="/nonexistent/fx-findnet-internet.cfg";
#undef INTERNET_OPTIONS_PATH
#define INTERNET_OPTIONS_PATH findnet_options_path
#include <pthread.h>
static int startup_capture_thread;
static int power_refuse_threads;
static unsigned power_refused_threads;
static int startup_refuse_threads; /* fx-acc27: every remaining process thread slot occupied */
static char startup_worker_programs[128];
static int startup_thread_create(pthread_t *,const pthread_attr_t *,void *(*)(void *),void *);
static struct ciuki_display_info startup_display_info;
/* fx-leasecompose: a test's kernel model for the display grant and its surfaces. */
static int (*display_info_hook)(int,struct ciuki_framebuffer_info *);
static int (*surface_create_hook)(uint32_t,uint32_t,uint32_t);
static void *(*surface_map_hook)(int,int);
static int (*close_hook)(int);
static int startup_display_enabled, startup_display_error;
static unsigned startup_display_sets;
static unsigned startup_display_queries;   /* fx-hlquit round 2: mode inventory copies */
static uint16_t startup_display_last_mode;
/* Keep the cfg_writer.write member out of the write() syscall macro below. */
#include "../../../apps/desktop/settings_io.h"
#include "../../../apps/desktop/customize_io.h"
#define CIUKI_RUNTIME_H
#define CIUKI_RAW_H
#define CU_PTR(p) ((uintptr_t)(p))
/* The footprint fixture supplies CU_CALL in its generated raw.h. */
#ifndef DESK_FOOTPRINT_TEST
/* G10's raw DISPLAY controls share this fixture's absent display device. */
__attribute__((unused)) static uint32_t shell_display_call(uint32_t op,uintptr_t argument,uint32_t b,uint32_t c,uint32_t d,uint32_t e)
{ (void)op; (void)argument; (void)b; (void)c; (void)d; (void)e; return (uint32_t)-ENOSYS; }
#define CU_CALL(name,...) shell_display_call(__VA_ARGS__)
#endif
static int ciuki_error(uint32_t r) { return r >= (uint32_t)-4095 ? -(int32_t)r : 0; }
uint32_t ciuki_raw_debug_write(uintptr_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
uint32_t ciuki_raw_probe_report(uintptr_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
static int native_close(int fd){return close(fd);}
static int native_cloexec(int fd){return fcntl(fd,F_SETFD,FD_CLOEXEC);}
int shell_close(int);
int shell_open(const char *, int, ...);
int shell_fcntl(int, int, ...);
static int shell_clock_gettime(clockid_t, struct timespec *);
#define clock_gettime shell_clock_gettime
struct stat;
int shell_fstat(int, struct stat *);
static char launch_record[512];
static ssize_t shell_launch_write(int fd,const void *bytes,size_t size)
{
    if (fd==STDERR_FILENO && size>9 && !memcmp(bytes,"[launch] ",9)) {
        assert(size<sizeof(launch_record));memcpy(launch_record,bytes,size);launch_record[size]=0;
        errno=EPIPE;return -1; /* diagnostics must preserve the launch errno */
    }
    return write(fd,bytes,size);
}
#define fcntl shell_fcntl
#define close shell_close
#define open(...) shell_open(__VA_ARGS__)
#define fstat shell_fstat
/* Parse the writer's field names before redirecting the POSIX write call. */
#include "../../../apps/desktop/settings_io.h"
#define write shell_launch_write
#ifdef DESK_FOOTPRINT_TEST
#include "../../../apps/desktop/sound_storage.h"
static const char *footprint_registry_directory;
static int footprint_master_save(const char *,unsigned,unsigned,unsigned);
#define master_preference_save footprint_master_save
#endif
static unsigned refuse_program_scan;
static DIR *scan_opendir(const char *path)
{if(refuse_program_scan && !strcmp(path,"/Programs")){errno=ENOENT;return NULL;}return opendir(path);}
#define opendir scan_opendir
#define main desktop_main
#define pthread_create startup_thread_create
#ifdef DESK_FOOTPRINT_TEST
static const char *sequence_settings_path;
static unsigned sequence_main_reads;
static const char *boot_cache_directory;
#include "../../../apps/desktop/sound_runtime.h"
static void boot_wall_stage(const char *);
static const struct fm_vfs *boot_native_vfs(void);
static int boot_cfg_writer_start(struct cfg_writer *w,const char *path,const char *temporary)
{
    return cfg_writer_start(w,boot_cache_directory ? sequence_settings_path : path,
                            boot_cache_directory ? NULL : temporary);
}
#include "../../../apps/desktop/wallpaper_io.h"
static int boot_wall_worker_start(struct desk_wall_worker *w,const char *dir,void (*stage)(const char *))
{ return desk_wall_worker_start(w,boot_cache_directory ? boot_cache_directory : dir,
                               boot_cache_directory ? boot_wall_stage : stage); }
static void boot_sound_init(struct desktop *d)
{ if (!boot_cache_directory) desk_sound_init(d); }
static int boot_wall_preload(const struct desk_wall_request *r,const char *dir,uint32_t **out,void (*stage)(const char *))
{ return desk_wall_preload(r,boot_cache_directory ? boot_cache_directory : dir,out,boot_cache_directory ? boot_wall_stage : stage); }
#define desk_wall_preload boot_wall_preload
#define cfg_writer_start boot_cfg_writer_start
#define desk_wall_worker_start boot_wall_worker_start
#define fm_native_vfs boot_native_vfs
#define desk_sound_init boot_sound_init
static FILE *sequence_fopen(const char *path,const char *mode)
{
    if (sequence_settings_path && !strcmp(path,CFG_FILE)) {
        sequence_main_reads++;
        return fopen(sequence_settings_path,mode);
    }
    return fopen(path,mode);
}
#define fopen sequence_fopen
#endif
static int snapshot_read_error;
static unsigned snapshot_failed_reads;
struct snapshot_cookie { size_t at; int error; };
static ssize_t snapshot_stream_read(void *ctx,char *out,size_t capacity)
{
    struct snapshot_cookie *cookie=ctx;
    const char partial[]="theme=bad\n";
    size_t n=sizeof(partial)-1-cookie->at;
    if (!n) { snapshot_failed_reads++;errno=cookie->error;return -1; }
    if (n>capacity) n=capacity;
    memcpy(out,partial+cookie->at,n);cookie->at+=n;return (ssize_t)n;
}
static int snapshot_stream_close(void *ctx) { free(ctx);return 0; }
#undef fopen
static FILE *snapshot_fopen(const char *path,const char *mode)
{
    if (snapshot_read_error) {
        struct snapshot_cookie *cookie=malloc(sizeof(*cookie));
        assert(cookie);*cookie=(struct snapshot_cookie){.error=snapshot_read_error};
        /* Positional hooks keep the fixture's close/write syscall macros
         * from rewriting the libc structure's member names. */
        cookie_io_functions_t hooks={snapshot_stream_read,NULL,NULL,snapshot_stream_close};
        FILE *f=fopencookie(cookie,"r",hooks);
        if (!f) free(cookie);
        return f;
    }
#ifdef DESK_FOOTPRINT_TEST
    return sequence_fopen(path,mode);
#else
    return fopen(path,mode);
#endif
}
#define fopen snapshot_fopen
static int snapshot_read(const char *path,char *text,size_t capacity,size_t *length)
{
    if (snapshot_read_error) { memcpy(text,"theme=bad\n",10); *length=10; return snapshot_read_error; }
#ifdef DESK_FOOTPRINT_TEST
    if (sequence_settings_path && !strcmp(path,CFG_FILE)) {
        sequence_main_reads++; path=sequence_settings_path;
    }
#endif
    return cfg_read_at(path,text,capacity,length);
}
#define cfg_read_at snapshot_read
/* The model has no BIOS display service, including in i686 compile checks. */
#ifdef __i386__
static inline uint32_t shell_screen_unavailable(uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d,uintptr_t e,uintptr_t f)
{ (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return (uint32_t)-ENOSYS; }
#undef CU_CALL
#define CU_CALL(n,a,b,c,d,e,f) shell_screen_unavailable(a,b,c,d,e,f)
#endif
/* Inject failures at the existing registry boundary; production history
 * parsing, persistence order, worker completion and UI scheduling run below. */
#ifndef DESK_FOOTPRINT_TEST
#include "../../../apps/files/operations.h"
static int startup_recovery_active, startup_recovery_entered, startup_recovery_release;
static pthread_mutex_t startup_recovery_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t startup_recovery_changed=PTHREAD_COND_INITIALIZER;
static int startup_undo_session_start(const struct fm_vfs *);
static int startup_bin_session_start(const struct fm_vfs *);
#define fm_undo_session_start startup_undo_session_start
#define rb_session_start startup_bin_session_start
#endif
/* desktop.c declares the device inventory only for i686 (<ciuki/devices.h>);
 * fake.c supplies the replay's empty one. */
int ciuki_devices(struct ciuki_devices_info *);
#include "recovery_status_fixture.h"   /* fx-followups9: desktop.c reads the boot number */
#include "../../../apps/desktop/desktop.c"
#ifndef DESK_FOOTPRINT_TEST
#undef fm_undo_session_start
#undef rb_session_start
static int startup_undo_session_start(const struct fm_vfs *fs)
{
    (void)fs;assert(startup_recovery_active);
    pthread_mutex_lock(&startup_recovery_lock);
    startup_recovery_entered=1;pthread_cond_signal(&startup_recovery_changed);
    while(!startup_recovery_release) pthread_cond_wait(&startup_recovery_changed,&startup_recovery_lock);
    pthread_mutex_unlock(&startup_recovery_lock);
    return 0;
}
static int startup_bin_session_start(const struct fm_vfs *fs)
{
    (void)fs;assert(startup_recovery_active && startup_recovery_release);
    /* End this isolated startup replay before unrelated discovery I/O. */
    pthread_exit(NULL);
    return 0;
}
#endif
#undef fm_registry_root_get
#undef fm_registry_root_set
extern int fm_registry_root_get(uint32_t,const char *,const char *,char *,unsigned);
extern int fm_registry_root_set(uint32_t,const char *,const char *,const char *);
static int history_fixture,history_fixture_error,history_fixture_set_fail;
static unsigned history_fixture_sets;
static char history_fixture_order[27],history_fixture_command[DESK_RUN_MAX+2];
static int fixture_history_get(uint32_t root,const char *key,const char *name,char *out,unsigned cap)
{
    if (!history_fixture) return fm_registry_root_get(root,key,name,out,cap);
    assert(root==W32R_HKCU && !strcmp(key,DESK_RUN_KEY));
    if (history_fixture_error) return history_fixture_error;
    snprintf(out,cap,"%s",!strcmp(name,"MRUList") ? history_fixture_order : history_fixture_command);return 0;
}
static int fixture_history_set(uint32_t root,const char *key,const char *name,const char *value)
{
    if (!history_fixture) return fm_registry_root_set(root,key,name,value);
    assert(root==W32R_HKCU && !strcmp(key,DESK_RUN_KEY));history_fixture_sets++;
    if (history_fixture_set_fail && !strcmp(name,"MRUList")) return -EPIPE;
    if (!strcmp(name,"MRUList")) snprintf(history_fixture_order,sizeof(history_fixture_order),"%s",value);
    else snprintf(history_fixture_command,sizeof(history_fixture_command),"%s",value);
    return 0;
}
/* Lifecycle flush uses the real desktop worker; only the broker RPC is faked. */
static pthread_mutex_t flush_fixture_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t flush_fixture_changed=PTHREAD_COND_INITIALIZER;
static int flush_fixture_error,flush_fixture_block;
int desk_w32_flush(void)
{
    pthread_mutex_lock(&flush_fixture_lock);
    while(flush_fixture_block)pthread_cond_wait(&flush_fixture_changed,&flush_fixture_lock);
    int error=flush_fixture_error;
    pthread_mutex_unlock(&flush_fixture_lock);
    return error;
}
#undef cfg_read_at
#undef CU_CALL
#undef write
#undef opendir
#undef fopen
#ifdef DESK_FOOTPRINT_TEST
#undef cfg_writer_start
#undef desk_wall_worker_start
#undef fm_native_vfs
#undef desk_sound_init
#undef master_preference_save
static unsigned footprint_master_saves;
/* ciuki_devices: desktop.c's host definition (ENODEV), fx-area-shell. */
static int footprint_master_save(const char *directory,unsigned left,unsigned right,unsigned mute)
{
    assert(!strcmp(directory,REG_DIRECTORY));
    assert(pthread_equal(pthread_self(),settings_writer.thread)); footprint_master_saves++;
    return master_preference_save(footprint_registry_directory,left,right,mute);
}
#endif
#undef main
#undef pthread_create
#ifndef DESK_FOOTPRINT_TEST
/* The new startup regression stops before the scan thread can touch a VFS. */
static const struct fm_vfs *shortcut_edit_fs;
const struct fm_vfs *fm_native_vfs(void) { if (shortcut_edit_fs) return shortcut_edit_fs; assert(startup_recovery_active);return NULL; }
#endif
static int startup_thread_create(pthread_t *thread,const pthread_attr_t *attr,
                                 void *(*entry)(void *),void *arg)
{
    if (power_refuse_threads) { ++power_refused_threads; return EAGAIN; }
    if(startup_refuse_threads) return EAGAIN;
    if(startup_capture_thread && entry==links_thread) {
        struct links_worker *w=arg;
        snprintf(startup_worker_programs,sizeof(startup_worker_programs),"%s",w->profile_programs);
        return startup_capture_thread==2 ? 0 : EAGAIN;
    }
    return pthread_create(thread,attr,entry,arg);
}
static void test_initial_personal_programs(void)
{
    struct desktop d;desk_init(&d,&fake_ops,640,480);
    char *previous=getenv("USERPROFILE");previous=previous ? strdup(previous) : NULL;
    assert(!setenv("USERPROFILE","/Windows/Profiles/u000003e8",1));
    startup_capture_thread=1;startup_worker_programs[0]=0;
    shell_discovery_start(&d,0);
    startup_capture_thread=0;du_file_icons_stop();
    assert(!strcmp(startup_worker_programs,"/Windows/Profiles/u000003e8/Start Menu/Programs"));
    assert(!strcmp(startup_worker_programs,d.sh.profile.programs));
    if(previous){assert(!setenv("USERPROFILE",previous,1));free(previous);}else assert(!unsetenv("USERPROFILE"));
    fake_reset();
    puts("PASS fx-acc2-q3 startup: shortcut worker captures personal Programs after profile initialization");
}
#ifndef DESK_FOOTPRINT_TEST
static void test_session_recovery_worker(void)
{
    struct desktop *d=calloc(1,sizeof(*d));struct links_worker *w=calloc(1,sizeof(*w));assert(d && w);
    desk_init(d,&fake_ops,640,480);
    assert(!pthread_mutex_init(&w->mutex,NULL) && !pthread_cond_init(&w->changed,NULL));
    w->desktop=d;w->session_start=1;
    struct links_worker *previous=links_worker;links_worker=w;
    startup_recovery_active=1;startup_recovery_entered=startup_recovery_release=0;
    assert(!pthread_create(&w->thread,NULL,links_thread,w));
    pthread_mutex_lock(&startup_recovery_lock);
    while(!startup_recovery_entered) pthread_cond_wait(&startup_recovery_changed,&startup_recovery_lock);
    pthread_mutex_unlock(&startup_recovery_lock);
    /* Storage is deliberately unable to finish. Event-loop snapshot reads
     * must still acquire the worker mailbox and return promptly. */
    struct desk_link_entry entry;
    uint64_t begin=monotonic();
    for(unsigned i=0;i<32;i++) assert(links_snapshot(d,&entry,0)==-EAGAIN);
    assert(monotonic()-begin<100000000ull);
    pthread_mutex_lock(&startup_recovery_lock);startup_recovery_release=1;
    pthread_cond_signal(&startup_recovery_changed);pthread_mutex_unlock(&startup_recovery_lock);
    assert(!pthread_join(w->thread,NULL));
    startup_recovery_active=0;links_worker=previous;
    assert(!pthread_cond_destroy(&w->changed) && !pthread_mutex_destroy(&w->mutex));
    free(w);free(d);fake_reset();
    puts("PASS desktop startup recovery worker: blocked storage leaves 32 event-loop snapshot reads below 100ms, Undo and bin cleanup run on the existing links thread");
}
#endif
#undef close
#undef open
#undef fcntl
#undef clock_gettime
#undef fstat
static int timing_model, trace_verbose;
static uint64_t model_us;
static struct {
    uint64_t click_us, spawn_us, elf_us, configure_us, damage_us, frame_us;
    uint64_t bytes;
    unsigned image_requests, frames;
} launch_timing;
static unsigned model_elf_bytes, model_batch=2048;
static int shell_clock_gettime(clockid_t clock, struct timespec *t)
{
    if (!timing_model) return clock_gettime(clock,t);
    assert(clock==CLOCK_MONOTONIC);
    t->tv_sec=(time_t)(model_us/1000000); t->tv_nsec=(long)(model_us%1000000)*1000;
    return 0;
}
int ciuki_launch_mark(uint32_t event, ciuki_pid_t pid, uint64_t click_us)
{
    if (event==CIUKI_LAUNCH_STATUS) return trace_verbose;
    assert(trace_verbose && timing_model);
    if (event==CIUKI_LAUNCH_BEGIN) { assert(!pid); launch_timing.click_us=click_us; }
    else {
        assert(pid>0 && !click_us);
        if (event==CIUKI_LAUNCH_CONFIGURE) launch_timing.configure_us=model_us;
        else if (event==CIUKI_LAUNCH_DAMAGE) launch_timing.damage_us=model_us;
        else { assert(event==CIUKI_LAUNCH_FRAME); launch_timing.frame_us=model_us; launch_timing.frames++; }
    }
    return 0;
}
static int fail_mapping, fail_spawn, pid_source=100;
static char captured_report[CIUKI_PROBE_REPORT_MAX+1];
uint32_t ciuki_raw_probe_report(uintptr_t address,uint32_t n,uint32_t a,uint32_t b,uint32_t c,uint32_t e)
{
    assert(!a && !b && !c && !e && n<=CIUKI_PROBE_REPORT_MAX);
    memcpy(captured_report,(void *)address,n); captured_report[n]=0; return 0;
}
int ciuki_channel_send(int fd,const struct ciuki_message *m,uint32_t flags)
{ return fake_ops.send(fd,m,flags); }
int ciuki_surface_info(int fd,struct ciuki_surface_info *info)
{ return fake_ops.info(fd,info); }
void *ciuki_surface_map(int fd,int prot) { return surface_map_hook ? surface_map_hook(fd,prot) : fake_ops.map(fd,prot); }
int ciuki_present(int fd,int surface,const struct ciuki_rect *rect)
{ return fake_ops.present(fd,surface,rect); }
static int next_pair=20, last_child=-1;
int ciuki_channel_pair(int pair[2])
{ pair[0]=next_pair; pair[1]=next_pair+1; fake_channel(pair[0]); fake_channel(pair[1]); last_child=pair[1]; next_pair+=2; return 0; }
int shell_fcntl(int fd, int command, ...)
{
    assert(fd==last_child && command==F_SETFD);
    va_list a; va_start(a,command); assert(va_arg(a,int)==0); va_end(a);
    if (fail_mapping) { errno=EBADF; return -1; }
    return 0;
}
static int media_available, media_error, media_query_error;
static struct ciuki_media_state media_fixture;
static struct ciuki_media_volume media_volumes[26];
static struct ciuki_media_cd_state media_cd_fixture[4];
static unsigned media_fixture_serial=1,media_observed_serial;
#define MEDIA_FD 1002
static int network_available, network_error;
static unsigned network_opens, network_closes, network_queries;
static struct ciuki_net_state network_fixture;
#if defined(DESK_FOOTPRINT_TEST) || defined(DESK_POLL_LEDGER_TEST)
#define MIXER_FD 1001
static struct ciuki_mixer_master mixer_fixture;
static unsigned mixer_queries,mixer_sets,mixer_refreshes;
static int mixer_available, mixer_error;
/* fx-26: the kernel's per-description readiness (POLLIN until read). */
static unsigned mixer_fixture_serial=1, mixer_observed_serial __attribute__((unused));
#endif
static int media_volume_error, media_cd_error;
static unsigned media_opens, media_closes;
static int media_slow;
static int media_block;   /* review 4, finding 1: the worker's query never returns until released */
static unsigned media_slow_queries;
static pthread_t media_frame_thread;
#ifdef DESK_POLL_LEDGER_TEST
void desktop_poll_host_init(void);
void desktop_poll_host_open(unsigned);
void desktop_poll_host_close(unsigned);
void desktop_poll_host_baseline(void);
void desktop_poll_host_leak(int);
void desktop_poll_host_check(int);
void desktop_poll_host_finish(void);
static int poll_bridge, poll_snapshot, poll_equal;
#define POLL_OPEN(kind) do { if (poll_bridge) desktop_poll_host_open(kind); } while (0)
#define POLL_CLOSE(kind) do { if (poll_bridge) desktop_poll_host_close(kind); } while (0)
#else
#define POLL_OPEN(kind) ((void)0)
#define POLL_CLOSE(kind) ((void)0)
#endif
#define NETWORK_FD 1000
int shell_open(const char *path, int flags, ...)
{
    if (media_available && !strcmp(path,"/dev/media")) {
        assert(flags==(O_RDONLY|O_CLOEXEC)); media_opens++; POLL_OPEN(2); return MEDIA_FD;
    }
#if defined(DESK_FOOTPRINT_TEST) || defined(DESK_POLL_LEDGER_TEST)
    if (mixer_available && !strcmp(path,"/dev/mixer")) {
        assert(flags==(O_RDONLY|O_CLOEXEC)); POLL_OPEN(1); return MIXER_FD;
    }
#endif
    /* Device nodes belong to the fixture: never fall through to the host's own /dev (udev can
     * create a real /dev/media directory, whose descriptor the fake close would then reject). */
    if (!media_available && !strcmp(path,"/dev/media")) { errno=ENOENT; return -1; }
#if defined(DESK_FOOTPRINT_TEST) || defined(DESK_POLL_LEDGER_TEST)
    if (!mixer_available && !strcmp(path,"/dev/mixer")) { errno=ENOENT; return -1; }
#endif
    if (!strcmp(path, "/dev/net")) {
        assert(flags == (O_RDONLY | O_CLOEXEC)); network_opens++;
        if (network_available) { POLL_OPEN(0); return NETWORK_FD; }
        errno = ENODEV; return -1;
    }
    if (flags & O_CREAT) {
        va_list ap; va_start(ap, flags); int mode = va_arg(ap, int); va_end(ap);
        return open(path, flags, mode);
    }
    return open(path, flags);
}
int shell_close(int fd)
{
    if (close_hook) { int e=close_hook(fd); if (e!=-2) return e; }   /* fx-leasecompose */
    if (fd==MEDIA_FD) { media_closes++; POLL_CLOSE(2); return 0; }
    if (fd==NETWORK_FD) { POLL_CLOSE(0); network_closes++; return 0; }
#if defined(DESK_FOOTPRINT_TEST) || defined(DESK_POLL_LEDGER_TEST)
    if (fd==MIXER_FD) { POLL_CLOSE(1); return 0; }
#endif
    return fake_ops.close(fd);
}
static int shell_regular_fd=-1, shell_directory_fd=-1;
int shell_fstat(int fd, struct stat *st)
{
    memset(st,0,sizeof(*st));
    if (fd==shell_regular_fd) { st->st_mode=S_IFREG; return 0; }
    if (fd==shell_directory_fd) { st->st_mode=S_IFDIR; return 0; }
    errno=EBADF; return -1;
}
static int expect_files_test, expect_files_private, expect_note_test, expect_authority=-1, expect_test=0;
static const char *expect_files_arg;
static const char *expect_builtin_args[4];
static const char *expect_note_arg, *expect_dosbox[2], *expect_control_arg, *expect_netsurf[2];
static unsigned dosbox_spawns, netsurf_spawns;
static const char *expect_help_arg; static unsigned help_spawns;
static unsigned control_spawns;
/* fx-8: a slow spawn. With spawn_hold_ms set the call blocks until the test
 * releases it or the hold expires (the T23 trial's NetSurf: 3891 ms). */
static pthread_mutex_t spawn_hold_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t spawn_hold_changed=PTHREAD_COND_INITIALIZER;
static unsigned spawn_hold_ms, spawn_released;
static unsigned spawn_entered __attribute__((unused)); /* read only by launch_async_test.h */
static pthread_t spawn_thread __attribute__((unused));
static void spawn_hold(void)
{
    pthread_mutex_lock(&spawn_hold_lock);
    spawn_thread=pthread_self(); spawn_entered++;
    pthread_cond_broadcast(&spawn_hold_changed);
    if (spawn_hold_ms) {
        struct timespec until; clock_gettime(CLOCK_REALTIME,&until);
        until.tv_sec+=spawn_hold_ms/1000; until.tv_nsec+=(long)(spawn_hold_ms%1000)*1000000L;
        if (until.tv_nsec>=1000000000L) { until.tv_sec++; until.tv_nsec-=1000000000L; }
        while (!spawn_released && pthread_cond_timedwait(&spawn_hold_changed,&spawn_hold_lock,&until)!=ETIMEDOUT) {}
    }
    pthread_mutex_unlock(&spawn_hold_lock);
}
static int real_spawn_mode;
static unsigned files_resident_spawns __attribute__((unused));   /* fx-filesresident */
static unsigned files_prestart_spawns __attribute__((unused));   /* fx-uiperf round 2 (D2): read only by launch_async_test.h */
/* fx-uiperf round 3: StartUp's worker counters (startup.c, not linked here; desktop.c declares them weak). */
static unsigned fixture_startup_started, fixture_startup_completed;
unsigned desk_startup_started(void) { return fixture_startup_started; }
unsigned desk_startup_completed(void) { return fixture_startup_completed; }
static unsigned areatest_spawns __attribute__((unused));   /* read only by the non-footprint includes */
static int areatest_argc __attribute__((unused));
static char areatest_argv[8][256];
static const char *icon_spawn_path;
/* fx-startcollect: the argv of the last /Programs/hwreport spawn, as execve receives it. */
static unsigned hwreport_spawns __attribute__((unused));
static char hwreport_argv[4][64] __attribute__((unused));
ciuki_pid_t ciuki_spawn_cwd(const char *path,char *const argv[],char *const env[],
                          const struct ciuki_spawn_fd *maps,uint32_t count,uint32_t flags,const char *cwd);
ciuki_pid_t ciuki_spawn(const char *path,char *const argv[],char *const env[],
                      const struct ciuki_spawn_fd *mapping,uint32_t count,uint32_t flags)
{
    spawn_hold();
    assert(!strcmp(env[0],"LANG=en_US") && !strcmp(env[1],"TZ=UTC0") && !strncmp(env[5],"CIUKI_DISPLAY=",14) && !strcmp(env[6],"CIUKI_KEYMAP=us") && !strcmp(env[7],"USER=") && !strcmp(env[8],"CIUKI_SETTINGS=/system/settings/desktop.cfg") && !strcmp(env[9],"CIUKI_PROFILE=") && !strcmp(env[10],"LC_MESSAGES=en_US") && !env[11]);
    assert(!strcmp(env[2],"HOME=/Documents") && !strcmp(env[3],"TMPDIR=/tmp") && !strcmp(env[4],"PATH=/Programs"));
    if (argv[1] && argv[2] && !strcmp(argv[2],"--host-only")) {
        /* fx-uiperf round 2 (lead decision D2): the resident Files started at session idle: its host connection and
         * spare window channels, no window channel (no fd 3, no --channel-fd). */
        assert(!strcmp(path,"/Programs/files") && !strcmp(argv[0],"files") && !strcmp(argv[1],"--host-fds=4,5,8") && !argv[3]);
        assert(count==1+DESK_FILES_SPARES && !flags);
        unsigned host=0, spares=0;
        for (unsigned k=0;k<count;k++) {
            if (mapping[k].target==DESK_FILES_HOST_FD) host++;
            else { assert(mapping[k].target>=DESK_FILES_SPARE_FD && mapping[k].target<DESK_FILES_SPARE_FD+(int32_t)DESK_FILES_SPARES); spares++; }
        }
        assert(host==1 && spares==DESK_FILES_SPARES);
        files_prestart_spawns++;
        return pid_source++;
    }
    assert(count>=1 && mapping[0].source==last_child && mapping[0].target==3 && !flags);
    if (icon_spawn_path) {
        assert(!strcmp(path,icon_spawn_path) && !strcmp(argv[0],strrchr(path,'/')+1) && !argv[1] && count==1);
    } else if (!strcmp(path,"/Programs/files")) {
        assert(!strcmp(argv[0],"files") && !strcmp(argv[1],"--channel-fd=3"));
        unsigned at=2;
        if(expect_files_test) { assert(argv[at] && !strcmp(argv[at],"--test=files"));at++; }
        if(expect_files_private) {assert(argv[at] && !strcmp(argv[at],"--areatest-undo"));at++;}
        if(expect_files_arg) { assert(argv[at] && !strcmp(argv[at],expect_files_arg));at++; }
        /* fx-filesresident: a folder window while the session has no resident Files starts it with its host
         * connection (fd 4) and spare window channels (fd 5..) */
        if (argv[at] && !strncmp(argv[at],"--host-fds=",11)) {
            assert(!strcmp(argv[at],"--host-fds=4,5,8") && count==2+DESK_FILES_SPARES && mapping[1].target==DESK_FILES_HOST_FD);
            for (unsigned k=0;k<DESK_FILES_SPARES;k++) assert(mapping[2+k].target==DESK_FILES_SPARE_FD+(int32_t)k);
            at++; files_resident_spawns++;
        } else assert(count==1);
        if (expect_builtin_args[0]) for (unsigned i=0;i<4;i++) { assert(argv[at] && !strcmp(argv[at],expect_builtin_args[i])); at++; }
        if(argv[at])fprintf(stderr,"Unexpected Files argument: %s (test=%d, expected=%s)\n",argv[at],expect_files_test,expect_files_arg?expect_files_arg:"none");
        assert(!argv[at]);
    } else if (!strcmp(path,"/Programs/ciuknote")) {
        /* f2-32: --test=ciuknote only in its scenario; the path argument only through LAUNCH from Files. */
        assert(!strcmp(argv[0],"ciuknote") && !strcmp(argv[1],"--channel-fd=3") && count==1);
        unsigned at=2;
        if (expect_note_test) assert(!strcmp(argv[at++],"--test=ciuknote"));
        if (expect_note_arg) assert(!strcmp(argv[at++],expect_note_arg));
        assert(!argv[at]);
    } else if (!strcmp(path,"/Programs/dosbox")) {
        /* Programs > Games: the window title, then the command dosbox types at the DOS prompt. */
        assert(!strcmp(argv[0],"dosbox") && !strcmp(argv[1],"--channel-fd=3") && count==1);
        unsigned at=2;
        for (unsigned i=0;i<2 && expect_dosbox[i];i++) assert(argv[at] && !strcmp(argv[at++],expect_dosbox[i]));
        assert(!argv[at]);
        dosbox_spawns++;
    } else if (!strcmp(path,"/Programs/netsurf")) {
        /* f6-19: NetSurf's program record grants the window channel on every
         * route; the GATE_BROWSER route only appends --test=browser <url>. */
        assert(!strcmp(argv[0],"netsurf") && !strcmp(argv[1],"--channel-fd=3") && count==1);
        unsigned at=2;
        for (unsigned i=0;i<2 && expect_netsurf[i];i++) assert(argv[at] && !strcmp(argv[at++],expect_netsurf[i]));
        assert(!argv[at]);
        netsurf_spawns++;
    } else if (!strcmp(path,"/Programs/help")) {
        /* G15: CiukiOS Help takes a text file or topic:<id> as its only argument. */
        assert(!strcmp(argv[0],"help") && !strcmp(argv[1],"--channel-fd=3") && count==1);
        unsigned at=2;
        if (expect_help_arg) assert(argv[at] && !strcmp(argv[at++],expect_help_arg));
        assert(!argv[at]);
        help_spawns++;
    } else if (!strcmp(path,"/System/tests/gfxdemo")) {
        assert(!strcmp(argv[0],"gfxdemo") && !strcmp(argv[1],"--channel-fd=3") && count==1);
        assert(!strcmp(argv[2],"--benchmark"));
        if (!strcmp(argv[3],"5")) assert(!strcmp(argv[4],"--fullscreen") && !argv[5]);
        else assert(!strcmp(argv[3],"3") && !argv[4]);
    } else if (!strcmp(path,"/Programs/hello")) assert(!strcmp(argv[0],"hello") && !argv[1] && count==1);
    else if (!strcmp(path,"/Programs/music")) assert(!strcmp(argv[0],"music") && !strcmp(argv[1],"--channel-fd=3") && !argv[2] && count==1);
    else if (!strcmp(path,"/Programs/mplayer")) {
        assert(!strcmp(argv[0],"mplayer") && !strcmp(argv[1],"--channel-fd=3") && count==1);
        assert(argv[2] && (!strcmp(argv[2],"/Documents/My tune.mid") || !strcmp(argv[2],"/Documents/My tune.RMI")) && !argv[3]);
    }
    else if (!strcmp(path,"/Programs/printers") || !strcmp(path,"/Programs/schedtask"))
        assert(!strcmp(argv[1],"--channel-fd=3") && !argv[2] && count==1);
    else if (!strcmp(path,"/Programs/tasks")) {
        /* f2-33: only the Task Manager receives the authority, at fd 4. */
        assert(!strcmp(argv[0],"tasks") && !strcmp(argv[1],"--channel-fd=3"));
        unsigned at=2;
        if (expect_authority>=0) {
            assert(count==2 && mapping[1].source==expect_authority && mapping[1].target==4);
            assert(!strcmp(argv[at++],"--authority-fd=4"));
        } else assert(count==1);
        if (expect_test) assert(!strcmp(argv[at++],"--test=tasks"));
        assert(!argv[at]);
    } else if (!strcmp(path,"/Programs/control")) {
        assert(!strcmp(argv[0],"control") && !strcmp(argv[1],"--channel-fd=3") && count==1);
        if (expect_control_arg) assert(argv[2] && !strcmp(argv[2],expect_control_arg) && !argv[3]);
        else assert(!argv[2]);
        control_spawns++;
    }
    else if (!strcmp(path,"/Programs/diskmgmt")) {
        assert(!strcmp(argv[0],"diskmgmt") && !strcmp(argv[1],"--channel-fd=3") && !argv[2] && count==1);
    }
    else if (!strcmp(path,"/Programs/hwreport")) {   /* fx-startcollect: Hardware Report or Collect logs for CiukiOS */
        assert(!strcmp(argv[0],"hwreport") && !strcmp(argv[1],"--channel-fd=3") && count==1);
        memset(hwreport_argv,0,sizeof(hwreport_argv));
        for (unsigned i=0;argv[i];i++) { assert(i<4 && strlen(argv[i])<sizeof(hwreport_argv[i])); strcpy(hwreport_argv[i],argv[i]); }
        hwreport_spawns++;
    }
    else if (!strcmp(path,"/Programs/areatest") || !strcmp(path,"/Programs/terminal")) {
        /* atfix: record the child's argv exactly as execve would receive it
         * (fx-areafix1: also the Terminal a console program opens in) */
        areatest_spawns++; areatest_argc=0;
        for (unsigned i=0;argv[i] && i<8;i++) { snprintf(areatest_argv[i],sizeof(areatest_argv[i]),"%s",argv[i]); areatest_argc++; }
    }
    else assert(!strcmp(path,"/System/tests/demo") && !strcmp(argv[0],"demo") && !strcmp(argv[1],"--channel-fd=3") && !argv[2] && count==1);
    if (fail_spawn) { errno=fail_spawn==1 ? ENOEXEC : fail_spawn; return -1; }
    if (timing_model) {
        launch_timing.spawn_us=model_us; launch_timing.bytes=model_elf_bytes;
        launch_timing.image_requests=(model_elf_bytes+model_batch-1)/model_batch;
        /* Explicit fixture model, not T23 calibration: 2 MiB/s disk and
         * 6 us per loader request. The kernel harness verifies real batches. */
        model_us+=(uint64_t)model_elf_bytes*1000000/(2u*1024u*1024u)+launch_timing.image_requests*6;
        launch_timing.elf_us=model_us;
    }
    return pid_source++;
}
ciuki_pid_t ciuki_spawn_cwd(const char *path,char *const argv[],char *const env[],
                          const struct ciuki_spawn_fd *maps,uint32_t count,uint32_t flags,const char *cwd)
{
    if(real_spawn_mode) {
        /* Keep the repository runner's sanitizer setting across exec just
         * as a normal host spawn would. Do not introduce a different value. */
        char sanitizer[256];char *environment[32];unsigned entries=0;
        while(env[entries]){assert(entries<30);environment[entries]=env[entries];entries++;}
        const char *setting=getenv("ASAN_OPTIONS");
        if(setting){assert(strlen(setting)+14<sizeof(sanitizer));snprintf(sanitizer,sizeof(sanitizer),"ASAN_OPTIONS=%s",setting);environment[entries++]=sanitizer;}
        environment[entries]=NULL;
        int report[2];assert(!pipe(report));assert(!native_cloexec(report[1]));
        pid_t child=fork();assert(child>=0);
        if(!child) {
            native_close(report[0]);
            if(!chdir(cwd))execve(path,argv,environment);
            int error=errno;(void)write(report[1],&error,sizeof(error));_exit(127);
        }
        native_close(report[1]);int error=0;ssize_t n=read(report[0],&error,sizeof(error));native_close(report[0]);
        if(n>0){int status;assert(waitpid(child,&status,0)==child);errno=error;return -1;}
        return child;
    }
    assert(cwd && *cwd);
    return ciuki_spawn(path,argv,env,maps,count,flags);
}

static void drop_all(struct desktop *d)
{
    for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].channel>=0) desk_drop_client(d,i);
    desk_files_host_close(d);   /* fx-filesresident: a first folder window started the resident Files */
}
static struct ciuki_proc_record fake_records[8];
static int fake_record_count;
/* Desktop shell services with explicit device boundaries. */
#ifdef DESK_MAILBOX_TEST
static int fx_t26_input_ctl(uint32_t,void *,int *);
#endif
int ciuki_devctl(int fd,uint32_t op,void *record,uint32_t size)
{
#ifdef DESK_MAILBOX_TEST
    int policy_result;
    if (fx_t26_input_ctl(op,record,&policy_result)) return policy_result;
#endif
#ifdef DESK_POLL_LEDGER_TEST
    if (poll_snapshot) desktop_poll_host_check(poll_equal);
#endif
    if (fd==MEDIA_FD) {
        while (__atomic_load_n(&media_block,__ATOMIC_ACQUIRE)) { struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL); }
        if (media_slow) {
            assert(!pthread_equal(pthread_self(),media_frame_thread));
            __atomic_add_fetch(&media_slow_queries,1,__ATOMIC_RELAXED);
            struct timespec pause={.tv_sec=0,.tv_nsec=25000000};nanosleep(&pause,NULL);
        }
        if (op==MEDIA_GET_STATE) {
            assert(size==sizeof(media_fixture));
            if (media_query_error) { errno=EIO;return -1; }
            __atomic_store_n(&media_observed_serial,__atomic_load_n(&media_fixture_serial,__ATOMIC_ACQUIRE),__ATOMIC_RELEASE);
            memcpy(record,&media_fixture,size);return 0;
        }
        if (op==MEDIA_GET_VOLUME) {
            if (media_volume_error) { errno=EIO; return -1; }
            struct ciuki_media_volume *v=record;
            assert(size==sizeof(*v) && v->drive<26);
            *v=media_volumes[v->drive]; return 0;
        }
        if (op==MEDIA_CD_STATE) {
            if (media_cd_error) { errno=EIO; return -1; }
            struct ciuki_media_cd_state *cd=record;
            assert(size==sizeof(*cd) && cd->version==CIUKI_MEDIA_CD_VERSION &&
                   cd->size==sizeof(*cd) && cd->slot<4);
            assert(!cd->present && !cd->state && !cd->generation && !cd->audio_ready &&
                   !cd->mounted && !cd->drive && !cd->fault && !cd->letter && !cd->reserved[0]);
            if (media_cd_fixture[cd->slot].version) { *cd=media_cd_fixture[cd->slot]; return 0; }
            /* By default no ATAPI drive is bound to any optical slot. */
            cd->state=CIUKI_CD_NO_MEDIUM;
            cd->drive=26; cd->letter=26;
            return 0;
        }
        if (op==MEDIA_GET_BLOCKERS) {
            struct ciuki_media_blockers *b=record;assert(size==sizeof(*b));
            b->count=1;b->programs[0].pid=42;strcpy(b->programs[0].name,"ciuknote");return 0;
        }
        assert(op==MEDIA_SAFE_REMOVE && size==sizeof(struct ciuki_media_remove));
        model_us+=10000000; /* a real eject may take ten seconds */
        if (media_error) { errno=media_error;return -1; }
        media_fixture.removable_mask=0;media_fixture.type[4]=CIUKI_MEDIA_SAFE_REMOVED;return 0;
    }
#if defined(DESK_FOOTPRINT_TEST) || defined(DESK_POLL_LEDGER_TEST)
    if (fd==MIXER_FD) {
        if (mixer_error) { errno=EIO; return -1; }
        assert(size==sizeof(mixer_fixture));
        if (op==MIXER_GET_MASTER || op==MIXER_REFRESH_MASTER) {
            mixer_queries++; mixer_refreshes+=op==MIXER_REFRESH_MASTER; memcpy(record,&mixer_fixture,size);
            mixer_observed_serial=mixer_fixture_serial;
        }
        else { assert(op==MIXER_SET_MASTER); mixer_sets++; memcpy(&mixer_fixture,record,size); }
        return 0;
    }
#endif
    if (fd == NETWORK_FD) {
        assert(op == NET_GET_STATE && size == sizeof(network_fixture));
        struct ciuki_net_state *n = record;
        assert(n->version == CIUKI_NET_VERSION && n->size == sizeof(*n));
        network_queries++;
        if (!network_error) { *n = network_fixture; return 0; }
    }
    errno=ENODEV; return -1;
}
#include "media_worker_test.h"
/* Existing device-state assertions wait at observation boundaries; the
 * production shell_service and the slow-media test keep nonblocking turns. */
static int media_wait_read(struct desktop *d)
{
    media_worker.rescan=1;
    if (!media_read(d)) return 0;
    for (unsigned i=0;i<5000;i++) {
        pthread_mutex_lock(&media_worker.lock);
        int ready=media_worker.ready && media_worker.completed>=media_worker.requested;
        int ok=media_worker.ok;
        pthread_mutex_unlock(&media_worker.lock);
        if (ready) { media_poll(d); return ok; }
        struct timespec pause={.tv_sec=0,.tv_nsec=1000000};nanosleep(&pause,NULL);
    }
    assert(!"media worker timeout");return 0;
}
/* The production entry under its own name (review 4, finding 1: case 19
 * starts the worker and leaves its query blocked). */
static int (*const media_read_production)(struct desktop *)=media_read;
#define media_read media_wait_read
static uint32_t last_power_action;
static int power_kernel_success;
static unsigned power_kernel_reboots;
int ciuki_power(uint32_t action)
{
    last_power_action=action;
    if (power_kernel_success && (action==CIUKI_POWER_REBOOT || action==CIUKI_POWER_OFF)) {
        __atomic_add_fetch(&power_kernel_reboots,1,__ATOMIC_RELAXED); return 0;
    }
    errno=ENOSYS; return -1;
}
int ciuki_power_status(struct ciuki_power_status *out) { (void)out; errno=ENOSYS; return -1; }
/* G11: the EVENTS and POLICY records (no kernel in these scenarios). */
int ciuki_power_events(struct ciuki_power_events *out) { (void)out; errno=ENOSYS; return -1; }
int ciuki_power_policy(struct ciuki_power_policy *out) { (void)out; errno=ENOSYS; return -1; }
int ciuki_power_policy2(struct ciuki_power_policy2 *out) { (void)out; errno=ENOSYS; return -1; }   /* fx-ndis round 11 */
int ciuki_backlight_get(struct ciuki_backlight *out) { (void)out; errno=ENOSYS; return -1; }   /* fx-powerdisp */
int ciuki_backlight_set(struct ciuki_backlight *out, uint32_t level) { (void)out; (void)level; errno=ENOSYS; return -1; }
/* fx-sshfix round 2/3: the system power request (call 73 SYSTEM); no kernel here: EINVAL, as an old kernel. */
int ciuki_power_system(struct ciuki_power_system *r) { (void)r; errno=EINVAL; return -1; }
int ciuki_proc_list(void *buffer,uint32_t bytes)
{
    assert(bytes>=CIUKI_PROC_LIST_MIN+8*sizeof(struct ciuki_proc_record));
    struct ciuki_proc_system sys={.version=CIUKI_PROC_VERSION,.size=sizeof(sys),.tick_hz=1000,
        .records=(uint32_t)fake_record_count,.processes=(uint32_t)fake_record_count};
    memcpy(buffer,&sys,sizeof(sys));
    memcpy((uint8_t *)buffer+sizeof(sys),fake_records,(size_t)fake_record_count*sizeof(fake_records[0]));
    return fake_record_count;
}
static uint32_t terminated_pid; static int terminated_signal;
static int fake_terminate(uint32_t pid,int signal) { terminated_pid=pid; terminated_signal=signal; return 0; }
static int last_authority;
int ciuki_proc_terminate(ciuki_pid_t pid, int signo, int authority_fd)
{ last_authority=authority_fd; return fake_terminate((uint32_t)pid,signo); }
static void v2(struct desktop *d,int index,uint32_t pid,struct ciuki_message *m)
{ (void)d; m->data[0]=DESK_SHELL_VERSION; m->sender_pid=pid; desk_receive(d,index,m); }
static unsigned queued(const struct desktop *d,int index,unsigned opcode,struct desk_packet *out)
{
    const struct desk_client *c=&d->clients[index]; unsigned n=0;
    for (unsigned k=0;k<c->tx_count;k++) {
        const struct ciuki_message *m=&c->tx[(c->tx_head+k)%DESK_TX_MAX];
        struct desk_packet p; assert(desk_parse(m,0,NULL,&p));
        if (p.opcode==opcode) { if (out) out[n]=p; n++; }
    }
    return n;
}
static void drain(struct desktop *d,int index) { d->clients[index].tx_head=d->clients[index].tx_count=0; }
static int32_t request(struct desktop *d,int index,uint32_t pid,unsigned opcode,uint32_t a,uint32_t b,const char *name)
{
    struct ciuki_message m; unsigned n=name?(unsigned)strlen(name):0;
    desk_message(&m,opcode,opcode==DESK_END_TASK?16:opcode==DESK_LAUNCH?12+n:opcode==DESK_SWITCH_TO?12:8);
    desk_put32(m.data+4,0x1234);
    if (opcode==DESK_LAUNCH) { desk_put32(m.data+8,n); memcpy(m.data+12,name,n); }
    else { desk_put32(m.data+8,a); desk_put32(m.data+12,b); }
    if (opcode==DESK_SWITCH_TO) desk_put32(m.data+12,0);
    if (opcode==DESK_WINDOWS_QUERY) desk_put32(m.data+8,0);
    drain(d,index); v2(d,index,pid,&m);
    static struct desk_packet r[DESK_TX_MAX];
    if (opcode==DESK_WINDOWS_QUERY && !queued(d,index,DESK_TASK_RESULT,r)) return 0;
    assert(queued(d,index,DESK_TASK_RESULT,r)==1 && r[0].serial==0x1234 && r[0].request==opcode);
    return r[0].result;
}
static void window(struct desktop *d,int index,uint32_t pid,int surface,const char *title)
{
    struct ciuki_message m; unsigned n=(unsigned)strlen(title);
    desk_message(&m,DESK_HELLO,4); v2(d,index,pid,&m);
    fake_surface(surface,120,80,0x123456);
    desk_message(&m,DESK_CREATE_WINDOW,16+n); m.fd_count=1; m.fds[0]=surface;
    desk_put32(m.data+4,120); desk_put32(m.data+8,80); desk_put32(m.data+12,n); memcpy(m.data+16,title,n);
    v2(d,index,pid,&m);
}
static int parses(unsigned version,unsigned opcode,unsigned length,int client,const uint32_t *words,unsigned count,const char *text,unsigned at)
{
    struct ciuki_message m; struct desk_packet p;
    desk_message(&m,opcode,length); m.data[0]=(uint8_t)version;
    for (unsigned k=0;k<count;k++) desk_put32(m.data+4+4*k,words[k]);
    if (text) memcpy(m.data+at,text,strlen(text));
    return desk_parse(&m,client,NULL,&p);
}
static unsigned display_calls; static uint16_t display_mode; static int display_result;
static int display_set(struct desktop *d, uint16_t mode)
{ (void)d; display_calls++; display_mode = mode; return display_result; }
static unsigned sound_calls, sound_request, sound_event;
static int sound_settings(struct desktop *d, int client, unsigned request, unsigned event, uint32_t serial)
{
    (void)d; assert(client == 0 && serial == 42);
    sound_calls++; sound_request = request; sound_event = event; return 0;
}
static unsigned install_requests;
static void test_g8_open_with_record(void)
{
    struct desk_launch_record r;
    assert(!open_with_record("/Documents/unknown item.zzz",&r) && desk_launch_valid(&r));
    assert(!strcmp(r.target,"/Programs/files") && !strcmp(r.arguments,"\"--file-action=348:/Documents/unknown item.zzz\""));
    assert(open_with_record("relative.zzz",&r)==-EINVAL);
}
static unsigned shell_open_requests;
static int shell_open_fixture(struct desktop *d,const char *path)
{ (void)d; assert(!strcmp(path,"/Documents/a.exe")); shell_open_requests++; return 0; }
static int install_fixture(struct desktop *d,const char *path)
{(void)d;assert(!strcmp(path,"/mnt/d/SETUP.EXE"));install_requests++;return 0;}
/* Each scenario owns a struct desktop (~600 KiB): keep frames out of main. */
__attribute__((noinline)) static void test_display_settings(void)
{
    static struct desktop d; struct ciuki_message m; static struct desk_packet reply[DESK_TX_MAX];
    fake_reset(); desk_init(&d, &fake_ops, 1024, 768); desk_shell_enable(&d);
    fake_channel(60); assert(desk_add_client(&d, 60) == 0); window(&d, 0, 500, 70, "Control Panel");
    d.display_set = display_set; display_calls = 0; display_result = 0;
    d.sound_request = sound_settings; sound_calls = 0;
    desk_message(&m, DESK_SETTINGS, 24); desk_put32(m.data + 4, 42);
    desk_put32(m.data + 8, DESK_SETTINGS_DISPLAY); desk_put32(m.data + 12, 0x118);
    drain(&d, 0); v2(&d, 0, 500, &m); /* ordinary client has no display authority */
    assert(queued(&d, 0, DESK_TASK_RESULT, reply) == 1 && reply[0].result == -EPERM && !display_calls);
    d.clients[0].program = DESK_APP_CONTROL;
    drain(&d, 0); v2(&d, 0, 500, &m);
    assert(queued(&d, 0, DESK_TASK_RESULT, reply) == 1 && !reply[0].result && reply[0].serial == 42 && reply[0].request == DESK_SETTINGS);
    assert(display_calls == 1 && display_mode == 0x118 && !d.sh.want_save && !d.sh.want_reload && !d.sh.cfg.display_mode && !sound_calls);
    display_result = -EBUSY; drain(&d, 0); v2(&d, 0, 500, &m);
    assert(queued(&d, 0, DESK_TASK_RESULT, reply) == 1 && reply[0].result == -EBUSY && display_calls == 2);
    d.display_set = NULL; drain(&d, 0); v2(&d, 0, 500, &m);
    assert(queued(&d, 0, DESK_TASK_RESULT, reply) == 1 && reply[0].result == -ENOSYS && display_calls == 2);
    d.display_set = display_set;
    desk_put32(m.data + 20, 0);
    const unsigned requests[] = {DESK_SETTINGS_SOUND_RELOAD, DESK_SETTINGS_SOUND_TEST, DESK_SETTINGS_AUDIO_TEST};
    for (unsigned k = 0; k < sizeof(requests)/sizeof(*requests); k++) {
        desk_put32(m.data + 8, requests[k]);
        desk_put32(m.data + 12, requests[k] == DESK_SETTINGS_SOUND_TEST ? SOUND_ERROR : 0);
        drain(&d, 0); v2(&d, 0, 500, &m);
        assert(queued(&d, 0, DESK_TASK_RESULT, reply) == 1 && !reply[0].result && reply[0].serial == 42);
        assert(sound_calls == k + 1 && sound_request == requests[k] && display_calls == 2);
        assert(sound_event == (requests[k] == DESK_SETTINGS_SOUND_TEST ? SOUND_ERROR : 0));
    }
    d.power.state = DESK_POWER_CLOSING; drain(&d, 0); v2(&d, 0, 500, &m);
    assert(queued(&d, 0, DESK_TASK_RESULT, reply) == 1 && reply[0].result == -EBUSY && sound_calls == 3);
    d.power.state = DESK_POWER_IDLE;
    desk_message(&m,DESK_SETTINGS,24);desk_put32(m.data+4,42);desk_put32(m.data+8,DESK_SETTINGS_PROGRAMS);
    d.sh.want_reload=0;d.v3_links_next=123;
    d.clients[0].program=0;drain(&d,0);v2(&d,0,500,&m);
    assert(queued(&d,0,DESK_TASK_RESULT,reply)==1 && reply[0].result==-EPERM && !d.sh.want_reload);
    d.clients[0].program=DESK_APP_CONTROL;drain(&d,0);v2(&d,0,500,&m);
    assert(queued(&d,0,DESK_TASK_RESULT,reply)==1 && !reply[0].result && d.sh.want_reload==3 && d.sh.want_programs && !d.v3_links_next);
    d.sh.want_reload=0;d.sh.want_wallpaper=0;d.program_count=1;
    refuse_program_scan=1;shell_service(&d);refuse_program_scan=0;
    assert(!d.program_count && !d.sh.want_programs && !d.sh.want_wallpaper);
    const char *installer="/mnt/d/SETUP.EXE";unsigned length=(unsigned)strlen(installer);
    desk_message(&m,DESK_LAUNCH,23+length);desk_put32(m.data+4,43);desk_put32(m.data+8,7);
    memcpy(m.data+12,"install",7);desk_put32(m.data+19,length);memcpy(m.data+23,installer,length);
    d.install_program=install_fixture;install_requests=0;
    d.clients[0].program=0;drain(&d,0);v2(&d,0,500,&m);
    assert(queued(&d,0,DESK_TASK_RESULT,reply)==1 && reply[0].result==-EPERM && !install_requests);
    d.clients[0].program=DESK_APP_CONTROL;drain(&d,0);v2(&d,0,500,&m);
    assert(queued(&d,0,DESK_TASK_RESULT,reply)==1 && !reply[0].result && install_requests==1);
    d.power.state=DESK_POWER_CLOSING;drain(&d,0);v2(&d,0,500,&m);
    assert(queued(&d,0,DESK_TASK_RESULT,reply)==1 && reply[0].result==-EBUSY && install_requests==1);
    d.power.state=0; d.open_path=shell_open_fixture; shell_open_requests=0;
    const char *opened="/Documents/a.exe"; unsigned opened_len=(unsigned)strlen(opened);
    desk_message(&m,DESK_LAUNCH,26+opened_len); desk_put32(m.data+4,44); desk_put32(m.data+8,10);
    memcpy(m.data+12,"shell-open",10); desk_put32(m.data+22,opened_len); memcpy(m.data+26,opened,opened_len);
    d.clients[0].program=0; drain(&d,0); v2(&d,0,500,&m);
    assert(queued(&d,0,DESK_TASK_RESULT,reply)==1 && reply[0].result==-EPERM && !shell_open_requests);
    d.clients[0].program=DESK_APP_FILES; drain(&d,0); v2(&d,0,500,&m);
    assert(queued(&d,0,DESK_TASK_RESULT,reply)==1 && !reply[0].result && shell_open_requests==1);
    d.power.state=DESK_POWER_CLOSING; drain(&d,0); v2(&d,0,500,&m);
    assert(queued(&d,0,DESK_TASK_RESULT,reply)==1 && reply[0].result==-EBUSY && shell_open_requests==1);
    d.open_path=NULL;
    puts("PASS G8 shared launch request: Files identity, normal result, unrelated-client refusal and shutdown refusal");
    assert(install_program(&d,"/Programs/SETUP.EXE")==-EINVAL);
    assert(install_program(&d,"/mnt/d/GAME.EXE")==-EINVAL);
    assert(install_program(&d,"/mnt/d/../SETUP.EXE")==-EINVAL);
    puts("PASS f2-87 shell: Control Panel-only Install, shutdown refusal, removable installer policy, inventory refresh");
    d.power.state=DESK_POWER_IDLE;
    desk_message(&m,DESK_SETTINGS,24);desk_put32(m.data+4,42);
    desk_put32(m.data + 8, DESK_SETTINGS_DISPLAY); desk_put32(m.data + 12, 0x118);
    desk_put32(m.data + 20, 1); drain(&d, 0); v2(&d, 0, 500, &m);
    assert(display_calls == 2 && !queued(&d, 0, DESK_TASK_RESULT, reply) && sound_calls == 3);
    drop_all(&d); fake_reset();
    puts("PASS display/sound SETTINGS coexistence: independent dispatch, sound event payload, shutdown guard");
    puts("PASS display SETTINGS: Control Panel authority, display mode callback, serial/result, EBUSY/ENOSYS, reserved fields, no premature persistence");
}
/* f2-33 wire rules: v2 only, direction, exact lengths, bounded titles. */
static void test_task_protocol(void)
{
    const uint32_t query[]={7};
    assert(parses(2,DESK_WINDOWS_QUERY,8,1,query,1,0,0) && !parses(1,DESK_WINDOWS_QUERY,8,1,query,1,0,0));
    assert(!parses(2,DESK_WINDOWS_QUERY,8,0,query,1,0,0) && !parses(2,DESK_WINDOWS_QUERY,12,1,query,1,0,0));
    const uint32_t info[]={7,0,1,5,100,DESK_WINDOW_FOCUSED,4};
    assert(parses(2,DESK_WINDOW_INFO,36,0,info,7,"Demo",32) && !parses(2,DESK_WINDOW_INFO,36,1,info,7,"Demo",32));
    assert(!parses(1,DESK_WINDOW_INFO,36,0,info,7,"Demo",32) && !parses(2,DESK_WINDOW_INFO,37,0,info,7,"Demo",32));
    assert(!parses(2,DESK_WINDOW_INFO,36,0,info,7,"De\tm",32));
    const uint32_t empty[]={7,0,0,0,0,0,0}, stray[]={7,0,0,5,0,0,0}, beyond[]={7,1,1,5,100,0,0},
        noid[]={7,0,1,0,100,0,0}, flags[]={7,0,1,5,100,DESK_WINDOW_FLAGS+1,0}, many[]={7,0,DESK_CLIENT_SLOTS+1,5,100,0,0},
        hidden[]={7,0,1,5,100,DESK_WINDOW_MINIMIZED|DESK_WINDOW_HIDDEN,0};   /* fx-q3tab */
    assert(DESK_WINDOW_HIDDEN==32u && DESK_WINDOW_FLAGS==63u && parses(2,DESK_WINDOW_INFO,32,0,hidden,7,0,0));
    assert(parses(2,DESK_WINDOW_INFO,32,0,empty,7,0,0) && !parses(2,DESK_WINDOW_INFO,32,0,stray,7,0,0));
    assert(!parses(2,DESK_WINDOW_INFO,32,0,beyond,7,0,0) && !parses(2,DESK_WINDOW_INFO,32,0,noid,7,0,0));
    assert(!parses(2,DESK_WINDOW_INFO,32,0,flags,7,0,0) && !parses(2,DESK_WINDOW_INFO,32,0,many,7,0,0));
    const uint32_t end[]={7,5,0}, nothing[]={7,0,0}, pid_only[]={7,0,100};
    assert(parses(2,DESK_END_TASK,16,1,end,3,0,0) && parses(2,DESK_END_TASK,16,1,pid_only,3,0,0));
    assert(!parses(2,DESK_END_TASK,16,1,nothing,3,0,0) && !parses(2,DESK_END_TASK,16,0,end,3,0,0) && !parses(1,DESK_END_TASK,16,1,end,3,0,0));
    const uint32_t sw[]={7,5}, sw0[]={7,0};
    assert(parses(2,DESK_SWITCH_TO,12,1,sw,2,0,0) && !parses(2,DESK_SWITCH_TO,12,1,sw0,2,0,0) && !parses(2,DESK_SWITCH_TO,16,1,sw,2,0,0));
    const uint32_t launch[]={7,4}, zero[]={7,0};
    assert(parses(2,DESK_LAUNCH,16,1,launch,2,"demo",12) && !parses(2,DESK_LAUNCH,16,1,launch,2,"de o",12));
    assert(!parses(2,DESK_LAUNCH,12,1,zero,2,0,0) && !parses(2,DESK_LAUNCH,16,0,launch,2,"demo",12));
    const uint32_t result[]={7,DESK_LAUNCH,(uint32_t)-2}, odd[]={7,DESK_PING,0}, low[]={7,DESK_LAUNCH,(uint32_t)-4096};
    assert(parses(2,DESK_TASK_RESULT,16,0,result,3,0,0) && !parses(2,DESK_TASK_RESULT,16,1,result,3,0,0));
    assert(!parses(2,DESK_TASK_RESULT,16,0,odd,3,0,0) && !parses(2,DESK_TASK_RESULT,16,0,low,3,0,0));
}
/* f2-33: the Task Manager scenario through the production desktop paths. */
__attribute__((noinline)) static void test_tasks_scenario(void)
{
    static struct desktop d;
    fake_reset(); next_pair=40; desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    d.launch=launch_program; d.terminate=fake_terminate; d.self_pid=50; d.authority_fd=6; d.tasks_test=1;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    desk_program_add(&d,"demo",elf,sizeof(elf)); desk_program_add(&d,"tasks",elf,sizeof(elf));
    assert(d.program_count==2 && !strcmp(d.programs[1].name,"tasks"));
    expect_authority=6; expect_test=1; pid_source=300;
    int tasks=launch_program(&d,&d.programs[1]);
    assert(tasks==300 && d.clients[0].taskman && d.children[0].pid==300);
    d.tasks_pid=300; d.tasks_stage=1;                 /* main loop: menu action on "tasks" */
    window(&d,0,300,60,"Task Manager"); assert(d.tasks_stage==2 && d.clients[0].window_id==1);
    static struct desk_packet r[DESK_TX_MAX];
    assert(!request(&d,0,300,DESK_WINDOWS_QUERY,0,0,0) && queued(&d,0,DESK_WINDOW_INFO,r)==1);
    assert(r[0].count==1 && r[0].window_id==1 && r[0].pid==300 && r[0].flags==DESK_WINDOW_FOCUSED && !strcmp(r[0].title,"Task Manager"));
    assert(request(&d,0,300,DESK_LAUNCH,0,0,"nothing")==-ENOENT && d.tasks_stage==2);
    expect_authority=-1; expect_test=0;
    int demo=request(&d,0,300,DESK_LAUNCH,0,0,"demo");
    assert(demo==301 && d.tasks_stage==3 && d.tasks_demo_pid==301 && !d.clients[1].taskman);
    window(&d,1,301,61,"Ciuki Demo"); assert(d.tasks_stage==4 && d.tasks_demo_window==2);
    assert(!request(&d,0,300,DESK_WINDOWS_QUERY,0,0,0) && queued(&d,0,DESK_WINDOW_INFO,r)==2);
    assert(r[0].index==0 && r[1].index==1 && r[0].count==2 && r[1].window_id==2 && r[1].pid==301);
    assert(r[1].flags==DESK_WINDOW_FOCUSED && !r[0].flags && !strcmp(r[1].title,"Ciuki Demo"));
    /* Ordinary clients hold no task-manager rights. */
    assert(request(&d,1,301,DESK_END_TASK,1,0,0)==-EPERM && request(&d,1,301,DESK_SWITCH_TO,1,0,0)==-EPERM);
    assert(request(&d,1,301,DESK_LAUNCH,0,0,"demo")==-EPERM && request(&d,1,301,DESK_WINDOWS_QUERY,0,0,0)==-EPERM);
    assert(request(&d,0,300,DESK_SWITCH_TO,1,0,0)==0 && d.focus==0);
    assert(request(&d,0,300,DESK_SWITCH_TO,99,0,0)==-ESRCH);
    desk_minimize(&d,1); assert(d.clients[1].minimized);
    /* fx-q3tab: a window its program hid is listed HIDDEN (and MINIMIZED); Switch To refuses it and neither
     * shows nor activates it, and the desktop's own restore leaves it hidden. */
    d.clients[1].minimized=2;
    assert(!request(&d,0,300,DESK_WINDOWS_QUERY,0,0,0) && queued(&d,0,DESK_WINDOW_INFO,r)==2 &&
           r[1].flags==(DESK_WINDOW_MINIMIZED|DESK_WINDOW_HIDDEN));
    assert(request(&d,0,300,DESK_SWITCH_TO,2,0,0)==-EACCES && d.clients[1].minimized==2 && d.focus!=1);
    desk_minimize(&d,1); assert(d.clients[1].minimized==2 && d.focus!=1);
    d.clients[1].minimized=1;
    assert(request(&d,0,300,DESK_SWITCH_TO,2,0,0)==0 && !d.clients[1].minimized && d.focus==1);
    assert(request(&d,0,300,DESK_END_TASK,2,999,0)==-ESRCH && d.tasks_stage==4);
    assert(request(&d,0,300,DESK_END_TASK,0,77,0)==-EPERM && request(&d,0,300,DESK_END_TASK,0,50,0)==-EPERM);
    drain(&d,1);
    assert(request(&d,0,300,DESK_END_TASK,2,301,0)==0 && d.tasks_stage==5);
    assert(d.clients[1].closing && queued(&d,1,DESK_CLOSE_REQUEST,0)==1 && !d.children[1].close_ns); /* G3: WM_CLOSE, no deadline */
    struct ciuki_message m; desk_message(&m,DESK_PING,8); desk_put32(m.data+4,DESK_TASKS_CHECKPOINT);
    v2(&d,1,301,&m); assert(!d.tasks_checkpoint);   /* only the Task Manager reports */
    desk_child_exited(&d,301,9); assert(d.tasks_stage==5); /* a killed demo cannot qualify */
    d.children[1].pid=301; desk_child_exited(&d,301,0); assert(d.tasks_stage==6 && !d.clients[1].window);
    v2(&d,0,300,&m); assert(d.tasks_checkpoint);
    fake_records[0]=(struct ciuki_proc_record){.pid=1,.state=CIUKI_PROC_LIVE};
    fake_records[1]=(struct ciuki_proc_record){.pid=50,.state=CIUKI_PROC_LIVE};
    fake_records[2]=(struct ciuki_proc_record){.pid=300,.state=CIUKI_PROC_LIVE};
    fake_records[3]=(struct ciuki_proc_record){.pid=301,.state=CIUKI_PROC_ZOMBIE};
    fake_record_count=4; assert(!tasks_verify(&d));   /* a zombie record is not gone */
    fake_record_count=3; assert(tasks_verify(&d));
    fake_records[2].state=CIUKI_PROC_STOPPING; assert(!tasks_verify(&d)); fake_records[2].state=CIUKI_PROC_LIVE;
    gate_keys=2; d.shell_keys=2; gate_report(&d,0,1,42,0,100); assert(strstr(captured_report," keys=0 "));
    d.tasks_stage=DESK_TASKS_DONE; gate_report(&d,0,1,42,0,100); assert(strstr(captured_report," keys=4 "));
    gate_keys=1; gate_report(&d,0,1,42,0,100); assert(strstr(captured_report," keys=0 "));
    /* A windowless desktop child ends through SIGTERM on the same path. */
    d.children[2].pid=302; assert(request(&d,0,300,DESK_END_TASK,0,302,0)==0 && terminated_pid==302 && terminated_signal==SIGTERM);
    assert(d.children[2].term_sent);
    /* "/Programs/" names resolve to the same admitted program list. */
    int again=request(&d,0,300,DESK_LAUNCH,0,0,"/System/tests/demo"); assert(again==302 || again==303);
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].channel>=0 || d.clients[i].internal) desk_drop_client(&d,i);
    gate_keys=0; d.tasks_test=0;
    fake_reset();
    puts("PASS f2-33 desktop: v2 task opcodes, window list, End Task/Switch To/launch rights, authority mapping to fd 4, scenario stages, kernel list verification");
}
static void message_for(struct desktop *d,int index,uint32_t pid,unsigned opcode,unsigned length)
{
    struct ciuki_message m;
    desk_message(&m,opcode,length); m.data[0]=DESK_SHELL_VERSION; m.sender_pid=pid;
    desk_receive(d,index,&m);
}

/* f2-32: LAUNCH carries an optional single argument (bytes 32..255 except DEL, 1..DESK_ARG_MAX). */
static int launch_parses(const char *name,const void *arg,unsigned arg_length,unsigned declared,int total_extra)
{
    struct ciuki_message m; struct desk_packet p; unsigned n=(unsigned)strlen(name);
    unsigned length=12+n+(declared||arg_length||total_extra ? 4+arg_length+(unsigned)total_extra : 0);
    desk_message(&m,DESK_LAUNCH,length); m.data[0]=DESK_SHELL_VERSION;
    desk_put32(m.data+4,9); desk_put32(m.data+8,n); memcpy(m.data+12,name,n);
    if (length>12+n) { desk_put32(m.data+12+n,declared); memcpy(m.data+16+n,arg,arg_length); }
    int ok=desk_parse(&m,1,NULL,&p);
    if (ok && length>12+n) assert(!strncmp(p.argument,arg,arg_length) && !p.argument[arg_length]);
    if (ok && length==12+n) assert(!p.argument[0]);
    return ok;
}
static void test_launch_protocol(void)
{
    assert(launch_parses("ciuknote","",0,0,0) && launch_parses("ciuknote","/a b/c.txt",10,10,0));
    assert(launch_parses("ciuknote","\xc3\xa9.txt",6,6,0) && !launch_parses("ciuknote","x",1,2,0) && !launch_parses("ciuknote","xy",2,1,0));
    assert(!launch_parses("ciuknote","",0,0,1) && !launch_parses("ciuknote","x",1,0,0) && !launch_parses("ciuknote","a\tb",3,3,0) && !launch_parses("ciuknote","a\x7f",2,2,0));
    char big[DESK_ARG_MAX+8]; memset(big,'a',sizeof(big));
    assert(launch_parses("ciuknote",big,DESK_ARG_MAX,DESK_ARG_MAX,0) && !launch_parses("ciuknote",big,DESK_ARG_MAX+1,DESK_ARG_MAX+1,0));
    char name63[64]; memset(name63,'n',63); name63[63]=0;     /* the longest name still fits with the longest argument */
    assert(launch_parses(name63,big,DESK_ARG_MAX,DESK_ARG_MAX,0));
    /* A trailing byte after the argument, or a length cut short, never parses. */
    struct ciuki_message m; struct desk_packet p;
    desk_message(&m,DESK_LAUNCH,12+8+4+3); m.data[0]=DESK_SHELL_VERSION; desk_put32(m.data+4,1); desk_put32(m.data+8,8);
    memcpy(m.data+12,"ciuknote",8); desk_put32(m.data+20,3); memcpy(m.data+24,"/ab",3); assert(desk_parse(&m,1,NULL,&p) && !strcmp(p.argument,"/ab"));
    m.length--; m.data[26]=0; assert(!desk_parse(&m,1,NULL,&p));
}
/* f2-32: LAUNCH from Files, and the CiukNote app scenario, through the production desktop paths. */
static int32_t launch_request(struct desktop *d,int index,uint32_t pid,const char *name,const char *arg)
{
    struct ciuki_message m; unsigned n=(unsigned)strlen(name), a=arg?(unsigned)strlen(arg):0;
    desk_message(&m,DESK_LAUNCH,12+n+(a?4+a:0));
    desk_put32(m.data+4,0x4321); desk_put32(m.data+8,n); memcpy(m.data+12,name,n);
    if (a) { desk_put32(m.data+12+n,a); memcpy(m.data+16+n,arg,a); }
    drain(d,index); v2(d,index,pid,&m);
    static struct desk_packet r[DESK_TX_MAX];
    assert(queued(d,index,DESK_TASK_RESULT,r)==1 && r[0].serial==0x4321 && r[0].request==DESK_LAUNCH);
    return r[0].result;
}
static void test_files_computer_launchers(void)
{
    static struct desktop d; fake_reset(); desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    d.launch=launch_program; pid_source=2400; next_pair=110; d.self_pid=50;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    static const char *const names[]={"files","control","printers","schedtask","hello","diskmgmt"};
    for (unsigned i=0;i<sizeof(names)/sizeof(*names);i++) desk_program_add(&d,names[i],elf,sizeof(elf));
    const struct desk_program *program=NULL;
    for (unsigned i=0;i<d.program_count;i++) if (!strcmp(d.programs[i].name,"files")) program=&d.programs[i];
    assert(program); int pid=launch_program(&d,program); assert(pid>0); window(&d,0,(uint32_t)pid,100,"Files");
    expect_control_arg="--panel=home";
    assert(launch_request(&d,0,(uint32_t)pid,"control","--panel=home")>0); expect_control_arg=NULL;
    expect_control_arg="--install-soundfont=/Documents/My bank.sf2";
    assert(launch_request(&d,0,(uint32_t)pid,"control",expect_control_arg)>0);expect_control_arg=NULL;
    assert(launch_request(&d,0,(uint32_t)pid,"control","--install-soundfont=relative.sf2")==-EPERM);
    assert(launch_request(&d,0,(uint32_t)pid,"control","--install-soundfont=/")==-EPERM);
    assert(launch_request(&d,0,(uint32_t)pid,"control","--install-soundfont=/Documents/a.exe")==-EPERM);
    assert(launch_request(&d,0,(uint32_t)pid,"printers",NULL)>0);
    assert(launch_request(&d,0,(uint32_t)pid,"schedtask",NULL)>0);
    assert(launch_request(&d,0,(uint32_t)pid,"printers","/bad")==-EPERM);
    assert(launch_request(&d,0,(uint32_t)pid,"schedtask","run:bad")==-EPERM);
    assert(launch_request(&d,0,(uint32_t)pid,"control","--panel=passwords")==-EPERM);
    assert(launch_request(&d,0,(uint32_t)pid,"hello",NULL)==-EPERM);
    window(&d,1,(uint32_t)d.clients[1].pid,101,"Control Panel");
    assert(launch_request(&d,1,(uint32_t)d.clients[1].pid,"printers",NULL)==-EPERM);
    assert(launch_request(&d,1,(uint32_t)d.clients[1].pid,"diskmgmt",NULL)>0);
    assert(launch_request(&d,1,(uint32_t)d.clients[1].pid,"diskmgmt","/bad")==-EPERM);
    assert(launch_request(&d,1,(uint32_t)d.clients[1].pid,"control","--install-soundfont=/Documents/My bank.sf2")==-EPERM);
    drop_all(&d); fake_reset(); puts("PASS Files Computer/SoundFont launch channel: system windows, install confirmation argument, restricted arguments and caller");
}
static void test_music_midi_launcher(void)
{
    static struct desktop d;fake_reset();desk_init(&d,&fake_ops,1024,768);desk_shell_enable(&d);
    d.launch=launch_program;pid_source=2600;next_pair=110;d.self_pid=50;
    struct desk_program music={"music","/Programs/music"};
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1};elf[16]=2;elf[18]=3;elf[20]=1;elf[40]=52;
    desk_program_add(&d,"mplayer",elf,sizeof(elf));
    int pid=launch_program(&d,&music);assert(pid>0);window(&d,0,(uint32_t)pid,100,"Music Player");
    int player=launch_request(&d,0,(uint32_t)pid,"mplayer","/Documents/My tune.mid");
    assert(player>0 && d.clients[1].pid==(uint32_t)player && d.clients[1].channel>=0);
    assert(launch_request(&d,0,(uint32_t)pid,"mplayer","/Documents/My tune.RMI")>0);
    assert(launch_request(&d,0,(uint32_t)pid,"mplayer","relative.mid")==-EPERM);
    assert(launch_request(&d,0,(uint32_t)pid,"mplayer","/Documents/a.exe")==-EPERM);
    assert(launch_request(&d,0,(uint32_t)pid,"control","--panel=home")==-EPERM);
    window(&d,1,(uint32_t)player,101,"Media Player");
    assert(launch_request(&d,1,(uint32_t)player,"mplayer","/Documents/My tune.mid")==-EPERM);
    drop_all(&d);fake_reset();puts("PASS Music MIDI production receiver/launcher: MID/RMI child channel mapped to fd 3, restricted caller/path/program");
}
__attribute__((noinline)) static void test_note_scenario(void)
{
    static struct desktop d;
    fake_reset(); next_pair=60; pid_source=400; desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    d.launch=launch_program; d.terminate=fake_terminate; d.self_pid=50; d.authority_fd=-1;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    desk_program_add(&d,"tasks",elf,sizeof(elf)); desk_program_add(&d,"hello",elf,sizeof(elf));
    desk_program_add(&d,"files",elf,sizeof(elf)); desk_program_add(&d,"ciuknote",elf,sizeof(elf));
    assert(d.program_count==4 && !strcmp(d.programs[0].name,"ciuknote") && !strcmp(d.programs[1].name,"files"));
    assert(desk_program_graphical("ciuknote") && !strcmp(desk_program_label("ciuknote"),"CiukNote"));
    assert(desk_program_kind("ciuknote")==DESK_APP_NOTE && desk_program_kind("files")==DESK_APP_FILES && !desk_program_kind("tasks"));
    assert(!strcmp(desk_app_program(DESK_APP_NOTE),"ciuknote") && !strcmp(desk_app_program(DESK_APP_FILES),"files"));
    /* Launched from the menu: the desktop passes only the channel; the taskbar knows it as CiukNote. */
    int menu=launch_program(&d,&d.programs[0]); assert(menu==400 && d.clients[0].program==DESK_APP_NOTE && d.clients[0].pid==400);
    drop_all(&d); fake_reset(); next_pair=70; desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d); d.launch=launch_program; d.terminate=fake_terminate; d.authority_fd=-1;
    desk_program_add(&d,"tasks",elf,sizeof(elf)); desk_program_add(&d,"hello",elf,sizeof(elf));
    desk_program_add(&d,"files",elf,sizeof(elf)); desk_program_add(&d,"ciuknote",elf,sizeof(elf));
    /* Files, launched by the desktop, may LAUNCH CiukNote with one absolute path, and nothing else. */
    expect_files_test=0; pid_source=410;
    int files=launch_program(&d,&d.programs[1]); assert(files==410 && d.clients[0].program==DESK_APP_FILES);
    window(&d,0,410,100,"Files");
    expect_note_arg="/system/tests/a file.txt";
    int note=(int)launch_request(&d,0,410,"ciuknote","/system/tests/a file.txt");
    assert(note==411 && d.clients[1].program==DESK_APP_NOTE && !d.clients[1].taskman && !d.launch_arg && d.children[1].pid==411);
    expect_note_arg=NULL;
    assert(launch_request(&d,0,410,"ciuknote",NULL)==-EPERM && launch_request(&d,0,410,"ciuknote","relative.txt")==-EPERM);
    assert(launch_request(&d,0,410,"hello","/system/tests/a.txt")==-EPERM && launch_request(&d,0,410,"tasks","/x")==-EPERM);
    assert(launch_request(&d,0,410,"files","/x")==-EPERM && launch_request(&d,0,410,"nothing","/x")==-EPERM);
    window(&d,1,411,101,"CiukNote - a file.txt");
    assert(launch_request(&d,1,411,"ciuknote","/x")==-EPERM);             /* CiukNote itself holds no rights */
    assert(request(&d,0,410,DESK_END_TASK,1,0,0)==-EPERM && request(&d,0,410,DESK_SWITCH_TO,1,0,0)==-EPERM);
    assert(request(&d,0,410,DESK_WINDOWS_QUERY,0,0,0)==-EPERM);            /* no task-manager right came with it */
    int hello=launch_program(&d,&d.programs[2]); assert(hello>0 && d.clients[2].program==0);
    window(&d,2,(uint32_t)hello,102,"Hello");
    assert(launch_request(&d,2,(uint32_t)hello,"ciuknote","/system/tests/a.txt")==-EPERM);   /* an ordinary client is refused */
    /* The Task Manager keeps its rights, but cannot pass arguments. */
    int tasks=launch_program(&d,&d.programs[3]); assert(tasks>0 && d.clients[3].taskman);
    window(&d,3,(uint32_t)tasks,103,"Task Manager");
    assert(launch_request(&d,3,(uint32_t)tasks,"ciuknote","/system/tests/a.txt")==-EPERM);
    assert(launch_request(&d,3,(uint32_t)tasks,"ciuknote",NULL)>0 && !d.launch_arg);
    /* A failed spawn reports its error and leaves nothing behind. */
    fail_spawn=1; expect_note_arg="/system/tests/b.txt"; assert(launch_request(&d,0,410,"ciuknote","/system/tests/b.txt")==-ENOEXEC && !d.launch_arg); fail_spawn=0; expect_note_arg=NULL;
    drop_all(&d); fake_reset();

    /* The CiukNote scenario: --test=ciuknote, three ordered checkpoints, a fixed clock and the key edges after exit. */
    next_pair=90; pid_source=500;
    struct desk_program note_program={"ciuknote","/Programs/ciuknote"};
    desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    d.app_test=DESK_APP_NOTE; expect_note_test=1; expect_note_arg=NULL;
    int pid=launch_program(&d,&note_program); assert(pid==500 && d.clients[0].program==DESK_APP_NOTE);
    d.app_pid=(uint32_t)pid; d.shell_keys=2;
    struct ciuki_message m;
    message_for(&d,0,(uint32_t)pid,DESK_HELLO,4);
    for (unsigned serial=2; serial>0; serial--) {                      /* out of order: ignored */
        desk_message(&m,DESK_PING,8); m.data[0]=2; m.sender_pid=(uint32_t)pid; desk_put32(m.data+4,DESK_NOTE_CHECKPOINT+serial); desk_receive(&d,0,&m);
    }
    assert(d.app_checkpoint==1);
    desk_message(&m,DESK_PING,8); m.data[0]=2; m.sender_pid=(uint32_t)pid; desk_put32(m.data+4,DESK_FILES_CHECKPOINT+2); desk_receive(&d,0,&m);
    assert(d.app_checkpoint==1);                                       /* another scenario's serial range is not counted */
    for (unsigned serial=2; serial<=4; serial++) {
        desk_message(&m,DESK_PING,8); m.data[0]=2; m.sender_pid=(uint32_t)pid; desk_put32(m.data+4,DESK_NOTE_CHECKPOINT+serial); desk_receive(&d,0,&m);
    }
    assert(d.app_checkpoint==DESK_NOTE_CHECKPOINTS);
    desk_message(&m,DESK_PING,8); m.data[0]=2; m.sender_pid=(uint32_t)pid; desk_put32(m.data+4,DESK_NOTE_CHECKPOINT+4); desk_receive(&d,0,&m);
    assert(d.app_checkpoint==DESK_NOTE_CHECKPOINTS);                   /* no checkpoint past the last */
    gate_keys=2; d.app_reported=3; gate_report(&d,0,1,42,0,100);
    assert(strstr(captured_report," keys=0 ") && strstr(captured_report," note=1 checkpoint=3") && !strstr(captured_report," files=1"));
    desk_child_exited(&d,(uint32_t)pid,1); assert(!d.app_done);
    d.children[0].pid=(uint32_t)pid; desk_child_exited(&d,(uint32_t)pid,0); assert(d.app_done);
    gate_report(&d,0,1,42,0,100); assert(strstr(captured_report," keys=4 "));
    /* The A-key count waits for the last checkpoint. */
    gate_keys=0; d.app_checkpoint=2;
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=0x1e,.value=1}; gate_input(&d,&e); assert(!gate_keys);
    d.app_checkpoint=3; gate_input(&d,&e); assert(gate_keys==1);
    gate_keys=0; expect_note_test=0;
    drop_all(&d); fake_reset();
    puts("PASS f2-32 desktop: LAUNCH argument wire rules, Files-only CiukNote launch with a path, rights unchanged for others, CiukNote scenario");
}
static void message(struct desktop *d,int index,unsigned opcode,unsigned length)
{
    struct ciuki_message m;
    desk_message(&m,opcode,length); m.data[0]=DESK_SHELL_VERSION; m.sender_pid=d->shell_pid;
    desk_receive(d,index,&m);
}
/* Owner decision 2026-10-12: Programs > Games (present with /Programs/dosbox)
 * lists the bundled shareware games; each starts /Programs/dosbox titled after
 * the game with its command (apps/desktop/catalog.h desk_games). */
static int item_at(const struct sh_menu *m, const char *label)
{ for (int k=0;k<m->count;k++) if (!strcmp(m->items[k].label,label)) return k; return -1; }
static void key(struct desktop *d,int code) { desk_shell_key(d,code,1); desk_shell_key(d,code,0); }
#ifndef DESK_FOOTPRINT_TEST
#include "../../../apps/dosbox/autorun.h"
#include "launch_input_test.h"
#include "launch_async_test.h"
#ifndef DESK_FOOTPRINT_TEST
#include "deskspin_test.h"   /* fx-deskspin */
#endif
#include "areatest_launch_test.h"
#include "areatest_shots_test.h"
#include "areafix_desktop_test.h"   /* fx-areafix */
#endif
static unsigned cd_player_launches;
static int cd_player_error;
static int launch_cd_player(struct desktop *d,const struct desk_launch_record *r)
{
    (void)d;
    assert(desk_launch_valid(r));
    assert(!strcmp(r->label,"CD Player") && !strcmp(r->target,"C:\\WINDOWS\\CDPLAYER.EXE"));
    assert(!r->arguments[0] && !r->directory[0] && r->show==1);
    cd_player_launches++;
    return cd_player_error ? -EIO : 123;
}
__attribute__((noinline)) static void test_cd_player_menu(void)
{
    static struct desktop d;
    fake_reset(); desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    d.v3_launch=launch_cd_player;
    desk_menu_open(&d,SH_MENU_PROGRAMS,0,0);
    assert(item_at(&d.sh.menus[0],"CD Player")<0);
    assert(item_at(&d.sh.menus[0],"Accessories")>=0);
    desk_menu_close(&d);
    desk_menu_open(&d,SH_MENU_ACCESSORIES,0,0);
    int row=item_at(&d.sh.menus[0],"CD Player");
    assert(row>=0 && !strcmp(d.sh.menus[0].items[row].icon,"tango-cd-player"));
    assert(d.sh.menus[0].items[row].action==SH_ACT_WIN32_PROGRAM);
    d.sh.menus[0].hot=row; key(&d,DU_KEY_ENTER);
    assert(cd_player_launches==1 && !d.program_count && !d.sh.levels);
    cd_player_error=1;
    desk_menu_open(&d,SH_MENU_ACCESSORIES,0,0);
    d.sh.menus[0].hot=item_at(&d.sh.menus[0],"CD Player"); key(&d,DU_KEY_ENTER);
    assert(cd_player_launches==2 && strstr(d.sh.message_text,"could not be started"));
    cd_player_error=0; desk_render_release(&d); fake_reset();
    puts("PASS CD Player: Accessories catalogue, Tango icon, Windows target, Win32 launch and failure dialog; native inventory unchanged");
}
/* G1: a double-click on the tray clock opens Date/Time Properties; a single
 * click or two clicks too far apart do not. */
__attribute__((noinline)) static void test_clock_double_click(void)
{
    static struct desktop d;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    fake_reset(); desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    d.launch=launch_program; d.terminate=fake_terminate; d.authority_fd=-1;
    desk_program_add(&d,"control",elf,sizeof(elf));
    struct desk_box b=desk_shell_clock_box(&d);
    d.mouse_x=b.x+b.w/2; d.mouse_y=b.y+b.h/2;
    expect_control_arg="--panel=datetime"; unsigned before=control_spawns;
    uint64_t gap=(uint64_t)d.sh.cfg.double_click_ms*1000000ull;
    d.now_ns=5000000000ull; assert(desk_shell_button(&d,CIUKI_BUTTON_LEFT,1)); desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
    assert(control_spawns==before);
    d.now_ns+=gap+1; assert(desk_shell_button(&d,CIUKI_BUTTON_LEFT,1)); desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
    assert(control_spawns==before);                     /* too slow: a new first click */
    d.now_ns+=gap/2; assert(desk_shell_button(&d,CIUKI_BUTTON_LEFT,1)); desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
    assert(control_spawns==before+1);
    d.now_ns+=gap/2; assert(desk_shell_button(&d,CIUKI_BUTTON_LEFT,1)); desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
    assert(control_spawns==before+1);                   /* a third click starts over */
    expect_control_arg=NULL; drop_all(&d); desk_render_release(&d); fake_reset();
    puts("PASS G1 tray clock: double-click opens Date/Time Properties (--panel=datetime), single and slow clicks do not");
}
/* G15: Help everywhere on the desktop side. Any program may ask for CiukiOS
 * Help (LAUNCH help with no argument or topic:<id>) and nothing else; Start >
 * Help opens it; F1 on the empty desktop opens its topic; About CiukiOS moved
 * to Settings. */
__attribute__((noinline)) static void test_help_launch(void)
{
    static struct desktop d;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    fake_reset(); next_pair=20; pid_source=700; desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    d.launch=launch_program; d.terminate=fake_terminate; d.self_pid=50; d.authority_fd=-1;
    desk_program_add(&d,"hello",elf,sizeof(elf)); desk_program_add(&d,"help",elf,sizeof(elf));
    desk_program_add(&d,"ciuknote",elf,sizeof(elf)); desk_program_add(&d,"control",elf,sizeof(elf));
    assert(desk_help_argument("") && desk_help_argument("topic:files") && desk_help_argument("topic:a-b9") && !desk_help_argument("topic:") &&
           !desk_help_argument("topic:Files") && !desk_help_argument("topic:a/b") && !desk_help_argument("topic:a b") && !desk_help_argument("/Documents/x.txt") &&
           !desk_help_argument("files") && !desk_help_argument("topic:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));   /* 41 characters */
    assert(desk_help_argument("topic:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));                                        /* 40 */
    /* An ordinary program (no rights of its own) opens Help at its topic. */
    const struct desk_program *hello_program=NULL;
    for (unsigned k=0;k<d.program_count;k++) if (!strcmp(d.programs[k].name,"hello")) hello_program=&d.programs[k];
    assert(hello_program);
    int hello=launch_program(&d,hello_program); assert(hello>0 && d.clients[0].program==0);
    window(&d,0,(uint32_t)hello,104,"Hello");
    unsigned before=help_spawns;
    expect_help_arg="topic:files"; assert(launch_request(&d,0,(uint32_t)hello,"help","topic:files")>0 && help_spawns==before+1);
    int help=-1;
    for (unsigned i=0;i<DESK_CLIENTS;i++) if (d.clients[i].channel>=0 && !strcmp(d.clients[i].application,"help")) help=(int)i;
    assert(help>=0); window(&d,help,d.clients[help].pid,105,"CiukiOS Help");
    drain(&d,help);
    expect_help_arg=NULL; assert(launch_request(&d,0,(uint32_t)hello,"help",NULL)>0 && help_spawns==before+1);
    static struct desk_packet forwarded[DESK_TX_MAX];
    assert(queued(&d,help,DESK_LAUNCH,forwarded)==1 && !strcmp(forwarded[0].argument,"topic:welcome"));
    /* Nothing else is allowed from it: other arguments, other programs, other topic spellings. */
    assert(launch_request(&d,0,(uint32_t)hello,"help","/Documents/x.txt")==-EPERM && launch_request(&d,0,(uint32_t)hello,"help","topic:")==-EPERM);
    assert(launch_request(&d,0,(uint32_t)hello,"help","topic:Files")==-EPERM && launch_request(&d,0,(uint32_t)hello,"help","topic:../x")==-EPERM);
    assert(launch_request(&d,0,(uint32_t)hello,"help","--test=help")==-EPERM && launch_request(&d,0,(uint32_t)hello,"help","topic:a b")==-EPERM);
    assert(launch_request(&d,0,(uint32_t)hello,"ciuknote","topic:files")==-EPERM && launch_request(&d,0,(uint32_t)hello,"hello",NULL)==-EPERM);
    assert(launch_request(&d,0,(uint32_t)hello,"control","topic:files")==-EPERM && help_spawns==before+1);
    /* Start > Help is one row that opens Help; the old submenu rows moved. */
    desk_menu_open(&d,SH_MENU_START,0,0);
    int row=item_at(&d.sh.menus[0],"Help"); assert(row>=0);
    assert(d.sh.menus[0].items[row].action==SH_ACT_HELP && !(d.sh.menus[0].items[row].flags&SH_ITEM_DISABLED) && !strcmp(d.sh.menus[0].items[row].icon,"help-browser"));
    int about=item_at(&d.sh.menus[0],"About CiukiOS"); assert(about==item_at(&d.sh.menus[0],"Run...")+1 && d.sh.menus[0].items[about].action==SH_ACT_ABOUT);
    d.sh.menus[0].hot=row; key(&d,DU_KEY_RIGHT); assert(d.sh.levels==1);            /* no submenu to enter */
    expect_help_arg=NULL; before=help_spawns; key(&d,DU_KEY_ENTER);
    assert(help_spawns==before && !d.sh.levels);
    /* F1: the empty desktop opens its topic; a focused window, Ctrl+F1 and an open menu get the key. */
    int saved=d.focus; d.focus=-1; expect_help_arg="topic:desktop"; before=help_spawns;
    assert(desk_shell_key(&d,DU_KEY_F1,1) && help_spawns==before && d.focus==help);
    /* Reusing Help activates it immediately; the release now belongs to the
     * focused program instead of the empty desktop. */
    (void)desk_shell_key(&d,DU_KEY_F1,0); assert(help_spawns==before);
    d.focus=saved; assert(d.focus>=0 && !desk_shell_key(&d,DU_KEY_F1,1) && help_spawns==before);
    d.focus=-1; desk_shell_key(&d,0x1d,1); (void)desk_shell_key(&d,DU_KEY_F1,1); assert(help_spawns==before); desk_shell_key(&d,0x1d,0);
    desk_menu_open(&d,SH_MENU_START,0,0); (void)desk_shell_key(&d,DU_KEY_F1,1); assert(help_spawns==before); desk_menu_close(&d);
    /* Without /Programs/help the row stays (the layout and keyboard order never change) and starts nothing. */
    d.program_count=0; desk_program_add(&d,"hello",elf,sizeof(elf));
    desk_menu_open(&d,SH_MENU_START,0,0); row=item_at(&d.sh.menus[0],"Help");
    assert(row>=0 && !(d.sh.menus[0].items[row].flags&SH_ITEM_DISABLED)); before=help_spawns;
    d.sh.menus[0].hot=row; key(&d,DU_KEY_ENTER); assert(help_spawns==before);
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].internal==DESK_INTERNAL_MESSAGE) desk_drop_client(&d,i);
    desk_menu_close(&d);
    expect_help_arg=NULL; drop_all(&d); fake_reset();
    puts("PASS G15 desktop: LAUNCH help (none or topic:<id>) from any program and nothing wider, Start > Help direct, kept without /Programs/help, F1 on the empty desktop, About CiukiOS on the Start menu");
}

__attribute__((noinline)) static void test_games_menu(void)
{
    static struct desktop d;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    fake_reset(); desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    d.launch=launch_program; d.terminate=fake_terminate; d.authority_fd=-1;
    desk_program_add(&d,"files",elf,sizeof(elf)); desk_program_add(&d,"calc",elf,sizeof(elf));
    desk_menu_open(&d,SH_MENU_PROGRAMS,0,0);
    assert(item_at(&d.sh.menus[0],"Games")<0);                         /* no /Programs/dosbox: no Games */
    desk_menu_close(&d);
    desk_program_add(&d,"dosbox",elf,sizeof(elf));
    desk_menu_open(&d,SH_MENU_PROGRAMS,0,0);
    const struct sh_menu *programs=&d.sh.menus[0];
    int games=item_at(programs,"Games"), accessories=item_at(programs,"Accessories");
    assert(games==accessories+1 && programs->items[games].action==SH_ACT_SUBMENU &&
           programs->items[games].arg==SH_MENU_GAMES && !strcmp(programs->items[games].icon,"folder"));
    for (unsigned g=0; g<DESK_GAME_COUNT; g++) assert(!strcmp(desk_games[g].tango,"tango-dos-game"));   /* a DOS game, not the Games folder or Game controllers (fx-iconaudit) */
    desk_menu_close(&d);
    for (unsigned g=0; g<DESK_GAME_COUNT; g++) {
        /* Start menu, Programs, Games, then the game's row: the keyboard path a user takes. */
        desk_menu_open(&d,SH_MENU_START,0,0);
        key(&d,DU_KEY_DOWN); assert(d.sh.menus[0].hot==0);
        key(&d,DU_KEY_RIGHT); assert(d.sh.levels==2 && d.sh.menus[1].kind==SH_MENU_PROGRAMS);
        while (d.sh.menus[1].hot!=games) key(&d,DU_KEY_DOWN);
        key(&d,DU_KEY_RIGHT); assert(d.sh.levels==3 && d.sh.menus[2].kind==SH_MENU_GAMES && d.sh.menus[2].count==(int)DESK_GAME_COUNT);
        assert(!strcmp(d.sh.menus[2].items[g].label,desk_games[g].label) && d.sh.menus[2].items[g].action==SH_ACT_GAME);
        while (d.sh.menus[2].hot!=(int)g) key(&d,DU_KEY_DOWN);
        char title[48]; snprintf(title,sizeof(title),"--name=%s",desk_games[g].title);
        expect_dosbox[0]=title; expect_dosbox[1]=desk_games[g].command;
        unsigned before=dosbox_spawns;
        key(&d,DU_KEY_ENTER);
        assert(dosbox_spawns==before+1 && !d.sh.levels && !d.launch_argv[0] && !d.launch_argv[1]);
        expect_dosbox[0]=expect_dosbox[1]=NULL;
    }
    d.games_removed=2;
    desk_menu_open(&d,SH_MENU_GAMES,0,0);
    assert(item_at(&d.sh.menus[0],"DOOM (shareware)")<0);
    assert(item_at(&d.sh.menus[0],"Wolfenstein 3D (shareware)")>=0);
    assert(item_at(&d.sh.menus[0],"Quake (shareware)")>=0);
    desk_menu_close(&d);d.games_removed=0;
    /* Owner 2026-10-25: the classic games move into Games > Classic Games (M S F H: distinct initials). */
    {
        const char *classic[]={"mines","solitaire","freecell","hearts"},*labels[]={"Minesweeper","Solitaire","FreeCell","Hearts"};
        for (unsigned c=0;c<4;c++) desk_program_add(&d,classic[c],elf,sizeof(elf));
        desk_menu_open(&d,SH_MENU_PROGRAMS,0,0);
        for (unsigned c=0;c<4;c++) assert(item_at(&d.sh.menus[0],labels[c])<0);
        desk_menu_close(&d);
        desk_menu_open(&d,SH_MENU_GAMES,0,0);
        assert(d.sh.menus[0].items[0].action==SH_ACT_SUBMENU && d.sh.menus[0].items[0].arg==SH_MENU_CLASSIC_GAMES &&
               !strcmp(d.sh.menus[0].items[0].label,"Classic Games") && d.sh.menus[0].count==(int)DESK_GAME_COUNT+1);
        for (unsigned c=0;c<4;c++) assert(item_at(&d.sh.menus[0],labels[c])<0);
        for (int k=1;k<d.sh.menus[0].count;k++) assert(d.sh.menus[0].items[k].action==SH_ACT_GAME);
        desk_menu_close(&d);
        desk_menu_open(&d,SH_MENU_CLASSIC_GAMES,0,0);
        assert(d.sh.menus[0].count==4);
        for (unsigned c=0;c<4;c++) {
            assert(!strcmp(d.sh.menus[0].items[c].label,labels[c]) && d.sh.menus[0].items[c].action==SH_ACT_LAUNCH);
            for (unsigned o=c+1;o<4;o++) assert(labels[c][0]!=labels[o][0]);
        }
        desk_menu_close(&d);
    }
    assert(DESK_GAME_COUNT == 5 && !strcmp(desk_games[2].label,"Quake (shareware)") &&
           !strcmp(desk_games[2].title,"Quake") && !strcmp(desk_games[2].command,"\\QUAKE\\QUAKE.EXE"));
    /* Owner 2026-10-25: the Warcraft II demo sits with the DOS games (not inside Classic Games). */
    assert(!strcmp(desk_games[3].label,"Warcraft II (demo)") && !strcmp(desk_games[3].title,"Warcraft II") &&
           !strcmp(desk_games[3].command,"\\WAR2\\WAR2.BAT") && !strcmp(desk_games[3].tango,"tango-dos-game"));
    desk_menu_open(&d,SH_MENU_GAMES,0,0);
    assert(item_at(&d.sh.menus[0],"Warcraft II (demo)")>=0 && item_at(&d.sh.menus[0],"Warcraft II (demo)")>item_at(&d.sh.menus[0],"Quake (shareware)"));
    desk_menu_close(&d);
    desk_menu_open(&d,SH_MENU_CLASSIC_GAMES,0,0);assert(item_at(&d.sh.menus[0],"Warcraft II (demo)")<0);desk_menu_close(&d);
    assert(!strcmp(desk_games[4].label,"Duke Nukem 3D (shareware)") && !strcmp(desk_games[4].title,"Duke Nukem 3D") &&
           !strcmp(desk_games[4].command,"\\DUKE3D\\DUKE3D.BAT") && !strcmp(desk_games[4].tango,"tango-dos-game"));
    desk_menu_open(&d,SH_MENU_GAMES,0,0);
    assert(item_at(&d.sh.menus[0],desk_games[4].label)>item_at(&d.sh.menus[0],desk_games[3].label));
    desk_menu_close(&d);
    expect_dosbox[0]="--name=Duke Nukem 3D";expect_dosbox[1]=desk_games[4].command;
    desk_menu_open(&d,SH_MENU_GAMES,0,0);d.sh.menus[0].hot=item_at(&d.sh.menus[0],desk_games[4].label);
    key(&d,DU_KEY_ENTER);
    drop_all(&d); fake_reset();
    assert(!strcmp(desk_games[0].command,"\\WOLF3D\\WOLF3D.EXE") && !strcmp(desk_games[1].command,"\\DOOM\\DOOM.EXE -config CIUKI.CFG"));
    drop_all(&d); fake_reset();
    /* The same Games-menu route on EIO emits the executable and failing
     * operation before opening its error dialog, and releases both channels. */
    memset(d.children,0,sizeof(d.children));
    expect_dosbox[0]="--name=DOOM";expect_dosbox[1]=desk_games[1].command;fail_spawn=EIO;
    desk_menu_open(&d,SH_MENU_GAMES,0,0);d.sh.menus[0].hot=item_at(&d.sh.menus[0],"DOOM (shareware)");
    launch_record[0]=0;key(&d,DU_KEY_ENTER);
    assert(!strcmp(launch_record,"[launch] name=dosbox error=5 path=/Programs/dosbox operation=spawn"));
    assert(strstr(d.sh.message_text,"error 5") && !d.launch_argv[0] && !d.launch_argv[1]);
    for (unsigned i=0;i<DESK_CLIENTS;i++) assert(!d.children[i].pid && d.clients[i].channel<0);
    fail_spawn=0;expect_dosbox[0]=expect_dosbox[1]=NULL;drop_all(&d);fake_reset();
    /* Game shortcut Properties opens the real DOS Program/Memory/Misc sheet without launching a VM. */
    desk_program_add(&d,"control",elf,sizeof(elf));
    for (unsigned game=0;game<DESK_GAME_COUNT;game++) {
        snprintf(d.sh.icons[0].program,sizeof(d.sh.icons[0].program),"dosbox");
        sh_icon_text(&d.sh.icons[0].argument,desk_games[game].command);   /* fx-bigfolders: heap argument */
        char arg[180],label[120];snprintf(arg,sizeof(arg),"--builtin-argument=%s",desk_games[game].command);
        snprintf(label,sizeof(label),"--builtin-label=%s",desk_games[game].label);
        expect_builtin_args[0]="--builtin-properties";expect_builtin_args[1]="--builtin-program=dosbox";
        expect_builtin_args[2]=arg;expect_builtin_args[3]=label;
        unsigned before=dosbox_spawns;d.sh.menu_owner=0;
        desk_menu_open(&d,SH_MENU_ICON,0,0);d.sh.menus[0].hot=item_at(&d.sh.menus[0],"Properties");
        assert(d.sh.menus[0].hot>=0);key(&d,DU_KEY_ENTER);assert(dosbox_spawns==before);
        expect_builtin_args[0]=NULL;drop_all(&d);
    }
    puts("PASS F1-63 DOS launch failure: first operation/path/errno recorded before Games dialog, diagnostic failure preserves EIO, channels cleaned");
    puts("PASS games menu: Programs > Games with /Programs/dosbox, keyboard path to each shareware game, dosbox --name=<title> <command>");
}
/* Owner feedback 2026-10-12: one fixed, coherent icon set. Every menu uses
 * the Tango 16 px artwork; inside one menu two rows never share an icon
 * (only the games, rows of one kind, share input-gaming); Run... and the
 * Ciuki Demo no longer borrow the icons of programs and games. */
__attribute__((noinline)) static void test_menu_icons(void)
{
    static struct desktop d;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    static const char *const bin[]={"calc","charmap","ciukide","ciuknote","clock","control","demo","gfxdemo","dosbox","files","help",
                                    "libc_smoke","lua","mixer","netsurf","tasks","tcc","viewer","newtool","sectest"};
    fake_reset(); desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    for (unsigned i=0;i<sizeof(bin)/sizeof(bin[0]);i++) desk_program_add(&d,bin[i],elf,sizeof(elf));
    assert(d.program_count==sizeof(bin)/sizeof(bin[0]));
    assert(!strcmp(desk_program_category("sectest"),"hidden"));
    d.sh.cfg.recent_count=1; snprintf(d.sh.cfg.recent[0],sizeof(d.sh.cfg.recent[0]),"/notes.txt");
    static const int kinds[]={SH_MENU_START,SH_MENU_PROGRAMS,SH_MENU_ACCESSORIES,SH_MENU_GAMES,SH_MENU_DEVELOPER,SH_MENU_DOCUMENTS,
                              SH_MENU_SETTINGS,SH_MENU_HELP,SH_MENU_DESKTOP,SH_MENU_ICON,SH_MENU_TASK};
    for (unsigned k=0;k<sizeof(kinds)/sizeof(kinds[0]);k++) {
        d.sh.menu_owner=0; desk_menu_open(&d,kinds[k],0,0);
        const struct sh_menu *m=&d.sh.menus[0];
        assert(item_at(m,"Security Test")<0 && item_at(m,"sectest")<0);
        assert(item_at(m,"Graphics Demo")<0 && item_at(m,"gfxdemo")<0);
        assert(m->icon==(kinds[k]==SH_MENU_START && !d.sh.cfg.start_small ? 32 : 16));
        for (int a=0;a<m->count;a++) for (int b=a+1;b<m->count;b++) {
            const struct sh_item *x=&m->items[a], *y=&m->items[b];
            /* Games share input-gaming; program groups (submenus) share the folder icon, as in Windows 98. */
            if (x->icon && y->icon && !(x->action==SH_ACT_GAME && y->action==SH_ACT_GAME) &&
                !(x->action==SH_ACT_SUBMENU && y->action==SH_ACT_SUBMENU && !strcmp(x->icon,"folder"))) assert(strcmp(x->icon,y->icon));
        }
        if (kinds[k]==SH_MENU_DEVELOPER) {   /* only programs outside Programs and Accessories */
            assert(m->count==3 && item_at(m,"Ciuki Demo")<0 && item_at(m,"libc smoke test")<0 && item_at(m,"newtool")>=0 &&
                   item_at(m,"CiukIDE")>=0 && item_at(m,"Tiny C Compiler")>=0);
            assert(item_at(m,"Calculator")<0 && item_at(m,"CiukNote")<0);
        }
        desk_menu_close(&d);
    }
    /* Every settings shortcut is drawn from the same category catalog. */
    unsigned seen[CP_PAGES]={0};
    for (int cat=0;cat<CP_CATEGORIES;cat++) {
        desk_menu_open(&d,SH_MENU_SETTINGS_CATEGORY+cat,0,0);
        const struct sh_menu *menu=&d.sh.menus[0];
        for (int k=0;k<menu->count;k++) {
            const struct sh_item *it=&menu->items[k];
            assert(it->action==SH_ACT_CONTROL && it->arg>0 && it->arg<=CP_PAGES);
            assert(!seen[it->arg-1]++);
            unsigned match=0;
            for (unsigned a=0;a<CP_APPLETS;a++) if (cp_applets[a].page==it->arg-1)
                match=cp_applets[a].category==cat && !strcmp(it->label,cp_applets[a].label) && !strcmp(it->icon,cp_applets[a].icon);
            assert(match);
        }
    }
    for (unsigned a=0;a<CP_APPLETS;a++) {
        assert(seen[cp_applets[a].page]==1);
        d.sh.menu_owner=cp_applets[a].page; desk_menu_open(&d,SH_MENU_TRAY_SETTINGS,0,0);
        assert(d.sh.menus[0].count==3 && !strcmp(d.sh.menus[0].items[0].label,cp_categories[cp_applets[a].category].label) &&
            !strcmp(d.sh.menus[0].items[2].label,cp_applets[a].label));
    }
    desk_menu_open(&d,SH_MENU_DESKTOP,0,0);
    /* fx-area-shell (DT-6): the Windows 98 background menu, its order and separators. */
    static const char *const context[]={"Arrange Icons","Line Up Icons","","Refresh","","Paste","Paste Shortcut","Undo\tCtrl+Z","","New","","Properties"};
    assert(d.sh.menus[0].count==12);
    for (unsigned k=0;k<12;k++) assert(!strcmp(d.sh.menus[0].items[k].label,context[k]) && !context[k][0]==!!(d.sh.menus[0].items[k].flags&SH_ITEM_SEPARATOR));
    assert(d.sh.menus[0].items[11].action==SH_ACT_CONTROL && d.sh.menus[0].items[11].arg==CP_DISPLAY+1);
    desk_menu_open(&d,SH_MENU_ARRANGE,0,0);
    { int k=d.sh.menus[0].count-1; assert(!strcmp(d.sh.menus[0].items[k].label,"Show Desktop Icons") && d.sh.menus[0].items[k].action==SH_ACT_ICONS_SHOW &&
                                         (d.sh.menus[0].items[k].flags&SH_ITEM_CHECKED)); } /* the check mark is the item state, as in Windows menus */
    desk_menu_open(&d,SH_MENU_NEW,0,0);assert(d.sh.menus[0].count==5);
    /* Start > Settings > Input > Keyboard keeps keyboard submenu traversal. */
    desk_menu_open(&d,SH_MENU_START,0,0);d.sh.menus[0].hot=item_at(&d.sh.menus[0],"Settings");key(&d,DU_KEY_RIGHT);
    assert(d.sh.levels==2);d.sh.menus[1].hot=item_at(&d.sh.menus[1],"Hardware and Sound");key(&d,DU_KEY_RIGHT);
    assert(d.sh.levels==3); key(&d,DU_KEY_LEFT); assert(d.sh.levels==2);
    desk_menu_open(&d,SH_MENU_START,0,0);
    const char *run=d.sh.menus[0].items[item_at(&d.sh.menus[0],"Run...")].icon;
    const char *settings=d.sh.menus[0].items[item_at(&d.sh.menus[0],"Settings")].icon;
    desk_menu_close(&d);
    assert(strcmp(run,"application-x-executable") && strcmp(settings,desk_program_icon_name("control")));
    for (unsigned i=0;i<sizeof(bin)/sizeof(bin[0]);i++) assert(strcmp(run,desk_program_icon_name(bin[i])));
    assert(strcmp(desk_program_icon_name("demo"),"applications-games") && strcmp(desk_program_icon_name("demo"),desk_games[0].tango));
    drop_all(&d); fake_reset();
    puts("PASS menu icons: Start 32/16 px, submenus 16 px, no two rows of a menu share an icon, Run.../Demo/Settings distinct, Developer lists only its programs");
}
/* f6-19 (T23 1.0.0 alpha: "[console] Unable to initialise framebuffer" after
 * a Programs-menu launch): NetSurf is the browser application. Its catalog.h
 * record carries the name, the description, the Tango icon and the desktop
 * window grant; the Programs root lists it (never Developer) and every launch
 * route passes --channel-fd=3, the same argv as the GATE_BROWSER route. */
static const char *netsurf_icon_request;
static uint32_t netsurf_icon_pixels[48*48];
static const uint32_t *netsurf_store(const char *name,unsigned size)
{ (void)size; netsurf_icon_request=name; return netsurf_icon_pixels; }
static void test_hwreport_menu(void)
{
    static struct desktop d;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    fake_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    desk_program_add(&d,"hwreport",elf,sizeof(elf));
    assert(desk_program_graphical("hwreport") && !desk_catalog_takes_file("hwreport"));
    assert(!strcmp(desk_program_category("hwreport"),"system-tools"));
    assert(!strcmp(desk_program_label("hwreport"),"Hardware Report"));
    desk_menu_open(&d,SH_MENU_PROGRAMS,0,0);
    int row=item_at(&d.sh.menus[0],"System Tools");
    assert(row>=0 && d.sh.menus[0].items[row].arg==SH_MENU_SYSTEM_TOOLS);
    assert(item_at(&d.sh.menus[0],"Developer")<0);
    desk_menu_close(&d); desk_menu_open(&d,SH_MENU_SYSTEM_TOOLS,0,0);
    row=item_at(&d.sh.menus[0],"Hardware Report");
    assert(row>=0 && d.sh.menus[0].items[row].action==SH_ACT_LAUNCH);
    assert(!strcmp(d.sh.menus[0].items[row].icon,"tango-hardware-report"));
    /* fx-testerlogs: Collect logs for CiukiOS follows Hardware Report and opens it with --collect. */
    int collect=item_at(&d.sh.menus[0],"Collect logs for CiukiOS");
    assert(collect==row+1 && d.sh.menus[0].items[collect].action==SH_ACT_COLLECT_LOGS);
    desk_menu_close(&d); desk_menu_open(&d,SH_MENU_DEVELOPER,0,0);
    assert(item_at(&d.sh.menus[0],"Hardware Report")<0);
    desk_menu_close(&d);
    /* fx-startcollect: the built-in row starts /Programs/hwreport --collect ... */
    d.launch=launch_program; d.terminate=fake_terminate; d.authority_fd=-1;
    desk_menu_open(&d,SH_MENU_SYSTEM_TOOLS,0,0);
    for (unsigned n=0;d.sh.menus[0].hot!=collect && n<64;n++) key(&d,DU_KEY_DOWN);
    assert(d.sh.menus[0].hot==collect);
    unsigned spawns=hwreport_spawns; key(&d,DU_KEY_ENTER);
    assert(hwreport_spawns==spawns+1 && !d.sh.levels);
    char builtin_argv[4][64]; memcpy(builtin_argv,hwreport_argv,sizeof(builtin_argv));
    assert(!strcmp(builtin_argv[2],"--collect") && !builtin_argv[3][0]);
    drop_all(&d);
    /* ... and so does the shortcut the first logon seeds for it in the folder-based Start menu (native_seeded:
     * the All Users Programs folder, start_layout.h sh_layout_seed): its System Tools row, read and opened by the
     * shell's own record path (desk_shell_open_record), starts the same program with the same argv. */
    char root[CFG_PATH_MAX],start[CFG_PATH_MAX],programs[CFG_PATH_MAX];
    const char *tmp=getenv("TMPDIR"); assert(tmp && strlen(tmp)+32<sizeof(root));
    snprintf(root,sizeof(root),"%s/startcollect-XXXXXX",tmp); assert(mkdtemp(root));
    assert(!sh_join(start,sizeof(start),root,"Start Menu") && !sh_join(programs,sizeof(programs),start,"Programs"));
    assert(d.program_count==1 && !strcmp(d.programs[0].path,"/Programs/hwreport"));
    assert(!sh_layout_seed(programs,d.programs,d.program_count));
    struct sh_folder_snapshot *s=calloc(1,sizeof(*s)); assert(s);
    s->native_seeded=1; s->folders_count=SH_ROOTS;
    strcpy(s->folders[SH_ROOT_START],start); strcpy(s->folders[SH_ROOT_PROGRAMS],programs);
    for (unsigned k=0;k<s->folders_count;k++) sh_folder_scan(s,k);
    assert(!s->truncated); d.sh.custom=s;
    const char *const path_labels[]={"Accessories","System Tools"};
    int kind=SH_MENU_PROGRAMS;
    for (unsigned k=0;k<2;k++) {
        desk_menu_open(&d,kind,0,0);
        row=item_at(&d.sh.menus[0],path_labels[k]);
        assert(row>=0 && d.sh.menus[0].items[row].action==SH_ACT_SUBMENU);
        kind=d.sh.menus[0].items[row].arg; desk_menu_close(&d);
    }
    desk_menu_open(&d,kind,0,0);
    assert(item_at(&d.sh.menus[0],"Hardware Report")>=0);
    collect=item_at(&d.sh.menus[0],"Collect logs for CiukiOS");
    assert(collect>=0 && d.sh.menus[0].items[collect].action==SH_ACT_SHELL_ITEM);
    assert(!strcmp(d.sh.menus[0].items[collect].icon,"document-save-as"));   /* its own picture, not Hardware Report's */
    int entry=d.sh.menus[0].items[collect].arg; desk_menu_close(&d);
    assert(entry>=0 && (unsigned)entry<s->count);
    struct desk_launch_record *link=calloc(1,sizeof(*link)); assert(link);
    assert(!sh_shortcut_read(s->entries[entry].path,link));
    assert(!strcmp(link->target,"/Programs/hwreport") && !strcmp(link->arguments,"--collect") && !link->directory[0]);
    spawns=hwreport_spawns;
    assert(desk_shell_open_record(&d,link,0)>0 && hwreport_spawns==spawns+1);
    assert(!memcmp(builtin_argv,hwreport_argv,sizeof(builtin_argv)));
    free(link); d.sh.custom=NULL; free(s);
    drop_all(&d); desk_render_release(&d); fake_reset();
    puts("PASS Hardware Report: Programs > System Tools, graphical grant, identity icon and file exclusion; Collect logs for CiukiOS beside it");
    puts("PASS fx-startcollect seeded Start menu: System Tools > Collect logs for CiukiOS starts hwreport --collect, the built-in row's argv");
}
__attribute__((noinline)) static void test_netsurf_record(void)
{
    const struct desk_application_entry *app=desk_application_find("netsurf");
    assert(app && DESK_APPLICATION_COUNT==1 && !strcmp(app->label,"NetSurf") && !strcmp(app->description,"Web browser"));
    assert(!strcmp(app->tango,"internet-web-browser") && !desk_catalog_find("netsurf"));
    assert(desk_program_graphical("netsurf") && !desk_program_kind("netsurf") && !desk_catalog_takes_file("netsurf"));
    assert(!strcmp(desk_program_label("netsurf"),"NetSurf") && !strcmp(desk_program_description("netsurf"),"Web browser"));
    assert(!desk_program_description("files") && !desk_program_description("hello"));
    assert(!strcmp(desk_program_icon_name("netsurf"),app->tango) && !strcmp(desk_program_category("netsurf"),"programs"));
    static struct desktop d;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    fake_reset(); desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    d.launch=launch_program; d.terminate=fake_terminate; d.authority_fd=-1;
    desk_program_add(&d,"tcc",elf,sizeof(elf)); desk_program_add(&d,"netsurf",elf,sizeof(elf));
    desk_menu_open(&d,SH_MENU_PROGRAMS,0,0);
    int row=item_at(&d.sh.menus[0],"NetSurf");
    assert(row>=0 && !strcmp(d.sh.menus[0].items[row].icon,"internet-web-browser"));
    assert(d.sh.menus[0].items[row].action==SH_ACT_LAUNCH && !strcmp(d.programs[d.sh.menus[0].items[row].arg].name,"netsurf"));
    assert(item_at(&d.sh.menus[0],"Developer")>=0);   /* Tiny C Compiler remains a user-facing developer tool. */
    desk_menu_close(&d);
    desk_menu_open(&d,SH_MENU_DEVELOPER,0,0);
    assert(item_at(&d.sh.menus[0],"NetSurf")<0 && item_at(&d.sh.menus[0],"netsurf")<0 &&
           item_at(&d.sh.menus[0],"Tiny C Compiler")>=0 && item_at(&d.sh.menus[0],"Hello")<0);
    desk_menu_close(&d);
    /* Start > Programs > NetSurf with the keyboard, then the pending launch. */
    desk_menu_open(&d,SH_MENU_START,0,0);
    key(&d,DU_KEY_DOWN); key(&d,DU_KEY_RIGHT); assert(d.sh.levels==2 && d.sh.menus[1].kind==SH_MENU_PROGRAMS);
    while (d.sh.menus[1].hot!=row) key(&d,DU_KEY_DOWN);
    key(&d,DU_KEY_ENTER); assert(!d.sh.levels && d.action>=0 && !strcmp(d.programs[d.action].name,"netsurf"));
    int pid=launch_pending(&d);
    assert(pid>0 && netsurf_spawns==1 && d.action<0);
    int slot=-1;
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].channel>=0 && d.clients[i].pid==(uint32_t)pid) slot=i;
    assert(slot>=0 && !strcmp(d.clients[slot].application,"netsurf") && d.clients[slot].awaiting_frame && !d.clients[slot].program);
    /* The window keeps the browser icon when the page title replaces "NetSurf - CiukiOS". */
    snprintf(d.clients[slot].title,sizeof(d.clients[slot].title),"Example Domain");
    d.icon=netsurf_store; netsurf_icon_request=NULL;
    assert(desk_shell_window_icon(&d,slot,16)==netsurf_icon_pixels && !strcmp(netsurf_icon_request,"internet-web-browser"));
    d.icon=NULL;
    drop_all(&d); memset(d.children,0,sizeof(d.children)); fake_reset();
    /* Run dialog (and the Terminal's DESK_LAUNCH): the same record. */
    char command[]="netsurf";
    assert(run_command(&d,command)>0 && netsurf_spawns==2);
    drop_all(&d); memset(d.children,0,sizeof(d.children)); fake_reset();
    /* GATE_BROWSER: no gate-only grant any more; the record supplies the channel. */
    expect_netsurf[0]="--test=browser"; expect_netsurf[1]="https://ciuki.test/";
    captured_report[0]=0;
    startup_capture_thread=2;
    pid=desk_browser_fixture_begin(&d,"https://ciuki.test/");
    startup_capture_thread=0;
    char line[48]; snprintf(line,sizeof(line),"case=browser child=%d",pid);
    assert(pid>0 && netsurf_spawns==3 && !strcmp(captured_report,line) && !d.launch_argv[0]);
    assert(links_worker && d.open_path);
    struct links_worker *w=links_worker;links_worker=NULL;
    pthread_cond_destroy(&w->changed);pthread_mutex_destroy(&w->mutex);free(w);
    expect_netsurf[0]=expect_netsurf[1]=NULL;
    drop_all(&d); fake_reset();
    puts("PASS f6-19 NetSurf record: Programs root (not Developer), internet-web-browser icon, \"Web browser\", "
         "--channel-fd=3 from the menu, Run and GATE_BROWSER routes, window icon by launch identity");
}
__attribute__((noinline)) static void test_findnet_routes(void)
{
    static struct desktop d;
    fake_reset();next_pair=20;desk_init(&d,&fake_ops,1024,768);desk_shell_enable(&d);
    d.launch=launch_program;d.terminate=fake_terminate;d.authority_fd=-1;
    expect_files_test=0;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1};elf[16]=2;elf[18]=3;elf[20]=1;elf[40]=52;
    desk_program_add(&d,"files",elf,sizeof(elf));desk_program_add(&d,"netsurf",elf,sizeof(elf));
    char directory[]="/tmp/ciuki-findnet-XXXXXX";assert(mkdtemp(directory));
    char path[256];snprintf(path,sizeof(path),"%s/internet.cfg",directory);findnet_options_path=path;
    unsigned spawned=netsurf_spawns;
    desk_menu_open(&d,SH_MENU_START,0,0);key(&d,0x21);
    assert(d.sh.levels==2 && d.sh.menus[1].kind==SH_MENU_FIND);
    struct sh_menu *m=&d.sh.menus[1];
    assert(m->count==4 && item_at(m,"Computer...")==1);
    assert(m->items[1].action==SH_ACT_FIND_COMPUTER && m->items[1].mark==1);
    assert(m->items[2].action==SH_ACT_FIND_INTERNET && m->items[2].mark==8);
    assert(m->items[3].action==SH_ACT_FIND_PEOPLE && m->items[3].mark==1);
    expect_files_arg="computer:";key(&d,0x2e);
    assert(!d.sh.levels && d.children[0].pid);drop_all(&d);
    desk_shell_find(&d,1);assert(d.children[0].pid);drop_all(&d);expect_files_arg=NULL;
    desk_menu_open(&d,SH_MENU_FIND,0,0);
    expect_netsurf[0]=INTERNET_SEARCH_DEFAULT;expect_netsurf[1]=NULL;
    key(&d,0x17);assert(!d.sh.levels && netsurf_spawns==spawned+1);
    drop_all(&d);
    struct cp_internet_options options;internet_defaults(&options);strcpy(options.search,"https://example.test/search?mode=lite&lang=en");
    assert(!internet_save(path,&options));expect_netsurf[0]=options.search;
    desk_menu_open(&d,SH_MENU_FIND,0,0);key(&d,DU_KEY_DOWN);key(&d,DU_KEY_DOWN);key(&d,DU_KEY_DOWN);key(&d,DU_KEY_ENTER);
    assert(!d.sh.levels && netsurf_spawns==spawned+2);drop_all(&d);
    expect_files_arg="people:";
    desk_menu_open(&d,SH_MENU_FIND,0,0);key(&d,0x19);
    assert(!d.sh.levels && d.children[0].pid);drop_all(&d);expect_files_arg=NULL;
    FILE *f=fopen(path,"w");assert(f);assert(fputs("search=javascript:bad\n",f)>=0);assert(!fclose(f));
    desk_menu_open(&d,SH_MENU_FIND,0,0);key(&d,0x17);
    assert(!d.sh.levels && netsurf_spawns==spawned+2 && d.sh.notification.active);
    assert(!unlink(path) && !rmdir(directory));findnet_options_path="/nonexistent/fx-findnet-internet.cfg";
    expect_netsurf[0]=expect_netsurf[1]=NULL;drop_all(&d);fake_reset();
    puts("PASS fx-findnet/fm2 menu/launcher: Files, Computer, Internet and People routes/access keys, separate Computer endpoint, current/default URL as one NetSurf argument and malformed-settings refusal");
}
static unsigned music_mixer_calls;
static int music_mixer_set(struct desktop *d,uint32_t l,uint32_t r,uint32_t mute)
{ (void)d; assert(l==30 && r==60 && !mute); music_mixer_calls++; return 0; }
__attribute__((noinline)) static void test_music_mixer(void)
{
    static struct desktop d; fake_reset(); next_pair=20; desk_init(&d,&fake_ops,640,480);
    d.mixer_set=music_mixer_set; music_mixer_calls=0;
    struct desk_program program={"music","/Programs/music"};
    int pid=launch_program(&d,&program); assert(pid>0 && d.clients[0].mixer);
    window(&d,0,(uint32_t)pid,60,"Music Player");
    struct ciuki_message m; desk_message(&m,DESK_MIXER_SET,20);
    desk_put32(m.data+4,42); desk_put32(m.data+8,30); desk_put32(m.data+12,60); desk_put32(m.data+16,0);
    static struct desk_packet reply[DESK_TX_MAX]; drain(&d,0); v2(&d,0,(uint32_t)pid,&m);
    assert(queued(&d,0,DESK_TASK_RESULT,reply)==1 && !reply[0].result && music_mixer_calls==1);
    d.power.state=DESK_POWER_CLOSING; drain(&d,0); v2(&d,0,(uint32_t)pid,&m);
    assert(queued(&d,0,DESK_TASK_RESULT,reply)==1 && reply[0].result==-EBUSY && music_mixer_calls==1);
    d.power.state=DESK_POWER_IDLE; program=(struct desk_program){"demo","/System/tests/demo"};
    pid=launch_program(&d,&program); assert(pid>0 && !d.clients[1].mixer);
    window(&d,1,(uint32_t)pid,61,"Music Player"); /* a forged title grants no mixer rights */
    drain(&d,1); v2(&d,1,(uint32_t)pid,&m);
    assert(queued(&d,1,DESK_TASK_RESULT,reply)==1 && reply[0].result==-EPERM && music_mixer_calls==1);
    drop_all(&d); fake_reset(); pid_source=100; puts("PASS Music Player mixer: launch-owned permission, delegated callback, shutdown EBUSY, ordinary-client EPERM");
}
__attribute__((noinline)) static void test_launch_timing(void)
{
    static const char *const names[]={"files","ciuknote","control"};
    static const unsigned bytes[]={512u*1024u,384u*1024u,448u*1024u};
    uint64_t totals[2][3];
    trace_verbose=timing_model=1;
    for(unsigned mode=0;mode<2;mode++) for(unsigned program=0;program<3;program++) {
        static struct desktop d; fake_reset(); next_pair=20; desk_init(&d,&fake_ops,640,480);
        d.pixels=calloc(640*480,4); assert(d.pixels);
        model_us=1000000; d.launch_click_ns=model_us*1000;
        memset(&launch_timing,0,sizeof(launch_timing)); model_elf_bytes=bytes[program];
        model_batch=mode ? 2048 : 512; model_us+=3000; /* menu close/channel setup fixture */
        struct desk_program p; snprintf(p.name,sizeof(p.name),"%s",names[program]);
        snprintf(p.path,sizeof(p.path),"/Programs/%s",p.name);
        int pid=launch_program(&d,&p); assert(pid>0);
        assert(desk_launch_wait(&d,model_us*1000)==1000000);
        assert(desk_launch_wait(&d,(model_us+5000000)*1000)==10000000);
        model_us+=1000+(mode ? 1000 : 10000); /* surface + CONFIGURE polling model */
        window(&d,0,(uint32_t)pid,60,p.name);
        assert(launch_timing.configure_us==model_us && !launch_timing.frames);
        assert(!desk_redraw(&d) && !launch_timing.frames); /* CREATE is not the app's frame */
        model_us+=15000+(mode ? 1000 : 10000); /* full app render + desktop polling model */
        struct ciuki_message m; desk_message(&m,DESK_DAMAGE,20);
        desk_put32(m.data+12,120); desk_put32(m.data+16,80); v2(&d,0,(uint32_t)pid,&m);
        assert(!d.clients[0].awaiting_frame && d.clients[0].launch_frame_pending && !launch_timing.frames);
        assert(desk_launch_wait(&d,model_us*1000)==10000000);
        fake_fail_present=1;
        assert(desk_redraw(&d)==-1 && !launch_timing.frames && d.clients[0].launch_frame_pending);
        fake_fail_present=0; model_us+=1000;
        assert(!desk_redraw(&d) && launch_timing.frames==1 && !d.clients[0].launch_frame_pending);
        assert(!desk_redraw(&d) && launch_timing.frames==1);
        totals[mode][program]=model_us-launch_timing.click_us;
        printf("HOST_LAUNCH policy=%s name=%s click_us=%llu spawn_us=%llu elf_us=%llu configure_us=%llu damage_us=%llu first_frame_us=%llu total_us=%llu read_bytes=%llu image_requests=%u page_faults=0 model=2MiBps_6us_per_request\n",
               mode ? "after" : "before",p.name,(unsigned long long)launch_timing.click_us,
               (unsigned long long)launch_timing.spawn_us,(unsigned long long)launch_timing.elf_us,
               (unsigned long long)launch_timing.configure_us,(unsigned long long)launch_timing.damage_us,
               (unsigned long long)launch_timing.frame_us,(unsigned long long)totals[mode][program],
               (unsigned long long)launch_timing.bytes,launch_timing.image_requests);
        drop_all(&d); free(d.pixels);
    }
    for(unsigned i=0;i<3;i++) assert(totals[1][i]<totals[0][i]);
    trace_verbose=timing_model=0;
    fake_reset(); next_pair=20;
    static struct desktop d; desk_init(&d,&fake_ops,640,480);
    struct desk_program p={"files","/Programs/files"};
    assert(launch_program(&d,&p)>0 && !d.launch_mark); drop_all(&d); fake_reset(); next_pair=20;
    timing_model=trace_verbose=1; model_us=1000000;
    struct ciuki_input_event input={.type=CIUKI_INPUT_KEY,.code=0x1e,.value=1,.monotonic_ns=900000000};
    desk_input(&d,&input); d.action=0; input.monotonic_ns=950000000; desk_input(&d,&input);
    assert(d.launch_click_ns==900000000); /* later events cannot replace a deferred launching click */
    struct desk_child children_before[DESK_CLIENTS];
    memcpy(children_before,d.children,sizeof(children_before));
    d.power.state=DESK_POWER_CLOSING;
    assert(launch_program(&d,&p)==-1 && errno==EBUSY);
    assert(!d.launch_mark && d.launch_click_ns==900000000 && !fake_live());
    assert(!memcmp(children_before,d.children,sizeof(children_before)));
    d.power.state=DESK_POWER_IDLE; /* Cancel restores the measured launch path. */
    assert(launch_program(&d,&p)>0 && d.launch_mark); /* console verbose after a quiet launch */
    assert(launch_timing.click_us==900000 && !d.launch_click_ns);
    /* fx-claude-fluid: trial img24 recorded a 93.6 s launch queue: a
     * program's open-folder request (DESK_LAUNCH_CLIENT) 93 s after the
     * owner's last input took that input's stamp. Neither a non-input origin
     * nor a stamp older than DESK_LAUNCH_CLICK_NS is the launch's click; a
     * recent click keeps its stamp. */
    drop_all(&d); fake_reset(); next_pair=20;
    d.action=-1; input.monotonic_ns=1000000000; desk_input(&d,&input);
    assert(d.launch_click_ns==1000000000);
    d.now_ns=94000000000ull; desk_launch_origin(&d,DESK_LAUNCH_CLIENT,NULL);
    assert(launch_program(&d,&p)>0 && d.launch_mark);
    assert(launch_timing.click_us!=1000000 && !d.launch_click_ns);
    memset(&d.launch_request,0,sizeof(d.launch_request));
    drop_all(&d); fake_reset(); next_pair=20;
    d.action=-1; input.monotonic_ns=1000000000; desk_input(&d,&input); d.now_ns=94000000000ull;
    assert(launch_program(&d,&p)>0 && launch_timing.click_us!=1000000 && !d.launch_click_ns);
    drop_all(&d); fake_reset(); next_pair=20;
    d.action=-1; input.monotonic_ns=93000000000ull; desk_input(&d,&input); d.now_ns=94000000000ull;
    assert(launch_program(&d,&p)>0 && launch_timing.click_us==93000000 && !d.launch_click_ns);
    d.now_ns=0;
    drop_all(&d); fake_reset(); timing_model=trace_verbose=0;
    puts("PASS launch timing: three policies/models, quiet mode, CREATE/DAMAGE/present distinction, failed present retry, no duplicate frames, bounded startup polling, shutdown blocks launch before tracing");
}
#include "shutdown_sequence_test.h"
#include "power_capacity_test.h"
#include "thread_capacity_test.h"   /* fx-acc27 */
#include "display_start_test.h"
#include "end_session_test.h"
#include "dosmode_session_test.h"
#include "dos_placement_test.h"
#include "hang_close_test.h"
#include "fx_endsession_test.h"   /* fx-endsession */
static pthread_mutex_t wallpaper_test_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wallpaper_test_changed=PTHREAD_COND_INITIALIZER;
static int wallpaper_test_entered, wallpaper_test_release;
static void wallpaper_test_stage(const char *name)
{
    startup_stage(name);
    if (strcmp(name,"wallpaper_file_read")) return;
    pthread_mutex_lock(&wallpaper_test_lock); wallpaper_test_entered=1;
    pthread_cond_signal(&wallpaper_test_changed);
    while (!wallpaper_test_release) pthread_cond_wait(&wallpaper_test_changed,&wallpaper_test_lock);
    pthread_mutex_unlock(&wallpaper_test_lock);
}
__attribute__((noinline)) static void test_wallpaper_startup(void)
{
    /* Hold the loader after file I/O, before decoding; run production wallpaper
     * service, menu input and rendering while it is still held. */
    unsigned char bmp[70]={ 'B','M',70,0,0,0,0,0,0,0,54,0,0,0,40,0,0,0,
        2,0,0,0,2,0,0,0,1,0,24,0,0,0,0,0,16,0,0,0 };
    for (unsigned i=54;i<70;i++) bmp[i]=(unsigned char)(i*3);
    char path[]="/tmp/f2-44-XXXXXX"; int fd=mkstemp(path); assert(fd>=0);
    assert(write(fd,bmp,sizeof(bmp))==sizeof(bmp)); assert(!close(fd));
    static struct desktop d; fake_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    d.pixels=calloc(640*480,4); assert(d.pixels);
    snprintf(d.sh.cfg.wallpaper,sizeof(d.sh.cfg.wallpaper),"%s",path);
    memset(startup_us,0,sizeof(startup_us)); startup_cached=startup_sent=0;
    startup_begin=monotonic(); wallpaper_worker_failed=0;
    wallpaper_load(&d);
    wallpaper_poll(&d); assert(!wallpaper_worker_started); /* no loader before first frame */
    assert(!desk_redraw(&d)); startup_stage("first_frame_presented");
    assert(!desk_wall_worker_start(&wallpaper_worker,NULL,wallpaper_test_stage)); wallpaper_worker_started=1;
    wallpaper_serial=desk_wall_worker_submit(&wallpaper_worker,&wallpaper_request);
    pthread_mutex_lock(&wallpaper_test_lock);
    while (!wallpaper_test_entered) pthread_cond_wait(&wallpaper_test_changed,&wallpaper_test_lock);
    pthread_mutex_unlock(&wallpaper_test_lock);
    uint64_t start=monotonic();
    struct ciuki_input_event key={.type=CIUKI_INPUT_KEY,.code=0x15b,.value=1}; desk_input(&d,&key);
    key.value=0; desk_input(&d,&key); /* left Logo opens Start on release */
    assert(d.menu_open);
    wallpaper_poll(&d); assert(d.sh.wallpaper_pending);
    assert(!desk_redraw(&d));
    assert(monotonic()-start<50000000ull);
    assert(!startup_us[7]); /* wallpaper not applied, input and a reaction already drawn */
    pthread_mutex_lock(&wallpaper_test_lock); wallpaper_test_release=1;
    pthread_cond_signal(&wallpaper_test_changed); pthread_mutex_unlock(&wallpaper_test_lock);
    for (unsigned i=0;i<10000 && d.sh.wallpaper_pending;i++) {
        wallpaper_poll(&d);
        if (d.sh.wallpaper_pending) { struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL); }
    }
    assert(!d.sh.wallpaper_pending && !d.sh.image_failed && startup_us[7]);
    assert(!d.sh.image.pixels && d.sh.wall_valid && d.menu_open);
    /* A theme/icon invalidation keeps the image; colour/size changes resubmit. */
    uint32_t *frame=d.sh.wall; d.sh.wall_valid=0; wallpaper_update(&d); assert(d.sh.wall==frame && d.sh.wall_valid);
    d.sh.cfg.desktop_color++; wallpaper_update(&d); assert(d.sh.wallpaper_pending);
    d.width=800; d.height=600; wallpaper_update(&d); assert(wallpaper_request.width==800 && wallpaper_request.height==600);
    desk_wall_worker_stop(&wallpaper_worker); wallpaper_worker_started=0;
    free(d.pixels); drop_all(&d); fake_reset(); assert(!unlink(path));
    puts("PASS startup: first solid frame before worker, Start input/reaction under 50 ms while loader held, pointer ownership, theme retention, colour/geometry invalidation");
}

static void test_media_removal_service(void)
{
    static struct desktop d;
    fake_reset();desk_init(&d,&fake_ops,640,480);desk_shell_enable(&d);
    timing_model=1;model_us=1000000;media_available=1;media_error=EBUSY;
    media_fixture=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_fixture),.removable_mask=1u<<4};
    media_fixture.type[4]=CIUKI_MEDIA_USB;media_fixture.generation[4]=77;
    media_read(&d);media_query_error=1;
    assert(!media_read(&d) && d.sh.media.removable_mask==(1u<<4));
    media_query_error=0;d.sh.want_remove=4;d.sh.remove_generation=77;media_remove(&d);media_read(&d);
    assert(d.sh.media.removable_mask && strstr(d.sh.notification.text,"ciuknote (42)"));
    assert(d.sh.notification.expires==monotonic()+8000000000ull);   /* owner-approved N1 default timeout (kept by 265b7966f over fx-areafix2's 10 s) */
    media_error=0;d.sh.want_remove=4;media_remove(&d);media_read(&d);
    assert(!d.sh.media.removable_mask && strstr(d.sh.notification.text,"safe to unplug"));
    assert(!d.sh.notification.balloon && d.sh.notification.started==monotonic());
    desk_shell_tick(&d);assert(d.sh.notification.active);
    media_read(&d);assert(strstr(d.sh.notification.text,"safe to unplug"));
    observers_close(&d);
    media_available=0;timing_model=0;desk_render_release(&d);fake_reset();
    puts("PASS media service: busy program names, refresh-before-success, ten-second eject starts a fresh eight-second notification, later detach preserves success");
}
__attribute__((noinline)) static void test_network_service(void)
{
    static struct desktop d; fake_reset(); desk_init(&d, &fake_ops, 640, 480); desk_shell_enable(&d);
    network_fixture = (struct ciuki_net_state){ .version = 1, .size = sizeof(network_fixture),
        .present = 1, .link = CIUKI_NET_LINK_UP, .state = CIUKI_NET_RUNNING, .driver = "e100" };
    network_available = 1; network_error = 0; network_opens = network_closes = network_queries = 0;
    d.now_ns = 1000000000ull; d.damage.count = 0;
    desk_shell_tick(&d); assert(d.sh.want_reload & 16); shell_service(&d);
    assert(!d.sh.want_reload && d.sh.network.present && d.sh.network.link == CIUKI_NET_LINK_UP);
    assert(network_opens == 1 && network_queries == 1 && !network_closes && d.damage.count == 1);
    d.damage.count = 0; d.now_ns += 1999999999ull; desk_shell_tick(&d); shell_service(&d);
    assert(network_queries == 1 && !d.damage.count);
    d.now_ns++; desk_shell_tick(&d); shell_service(&d);
    assert(network_opens == 1 && network_queries == 2 && !network_closes && !d.damage.count);
    network_error = 1; d.now_ns += 2000000000ull; desk_shell_tick(&d); shell_service(&d);
    assert(!d.sh.network.present && network_closes == 1 && d.network_fd<0 && d.damage.count && d.sh.notification.active);
    assert(d.sh.notification.action==SH_NOTIFY_NETWORK);
    desk_shell_key(&d,DU_KEY_ESC,1);
    d.now_ns += 200000000ull; desk_shell_tick(&d);   /* fx-notify: the panel slides out (120 ms) */
    d.damage.count=0;
    network_error = 0; network_available = 0; d.damage.count = 0;
    d.now_ns += 2000000000ull; desk_shell_tick(&d); shell_service(&d);
    assert(!d.sh.network.present && network_queries == 3 && network_closes == 1 && !d.damage.count);
    network_available = 1; d.now_ns += 2000000000ull; desk_shell_tick(&d); shell_service(&d);
    assert(d.sh.network.present && network_opens == 3 && network_closes == 1 && d.damage.count && d.sh.notification.active);
    observers_close(&d); assert(network_closes==2);
    network_available = 0; desk_render_release(&d); fake_reset();
    puts("PASS network service: timer/reload, retained descriptor, unchanged state, failures and recovery");
}
#ifdef DESK_POLL_LEDGER_TEST
#include "poll_handles_test.h"
#endif
#ifndef DESK_FOOTPRINT_TEST
#include "autoplay_stall_test.h"
#endif
#ifdef DESK_FOOTPRINT_TEST
#include "memory_footprint_test.h"
#include "theme_wallpaper_sequence_test.h"
#include "theme_wallpaper_performance_test.h"
#include "wallpaper_boot_test.h"
#include "event_latency_test.h"
#include "deskstall2_test.h"
#include "turncost_test.h"   /* fx-turncost */
#ifdef DESK_MAILBOX_TEST
#include "mailbox_latency_test.h"
#endif
#endif
#include "dos_pif_desktop_test.h"   /* fx-pif: DOS windows' PIF settings */
#include "lockspin_test.h"   /* fx-lockspin */
#include "picfreeze_test.h"   /* fx-picfreeze */
#include "leasecompose_test.h"   /* fx-leasecompose */
static void test_g9_run(void)
{
    static struct desktop d; desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    /* fx-areafix1: Tiny C Compiler is a console program; Run starts it in the Terminal. */
    d.programs[0]=(struct desk_program){"tcc","/Programs/tcc"}; d.programs[1]=(struct desk_program){"terminal","/Programs/terminal"};
    d.program_count=2; d.launch=launch_program;
    assert(!setenv("CIUKIRUN","C:\\PROGRAMS\\TCC",1));
    char env_command[]="%ciukirun%"; assert(run_command(&d,env_command)>0 && !strcmp(areatest_argv[2],"--keep-open") && !strcmp(areatest_argv[3],"--run=tcc"));   /* fx-areafix-life2: Tiny C Compiler keeps its window */
    assert(d.sh.run_save_count==1 && !strcmp(d.sh.run_saves[0],env_command)); assert(!unsetenv("CIUKIRUN"));
    drop_all(&d); fake_reset();
    desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    struct links_worker *previous=links_worker,*w=calloc(1,sizeof(*w)); assert(w);
    assert(!pthread_mutex_init(&w->mutex,NULL)); assert(!pthread_cond_init(&w->changed,NULL)); w->desktop=&d; links_worker=w;
    int run=desk_internal_open(&d,DESK_INTERNAL_RUN); assert(run>=0);
    char missing[]="C:\\missing\\game.exe"; strcpy(d.sh.run_text,missing); d.sh.run_length=(unsigned)strlen(missing);
    assert(run_command(&d,missing)==0 && w->run_requested && !strcmp(w->run_command,missing));
    assert(run_submit(&d,missing)==-EBUSY && !run_history_idle());
    w->run_requested=0; w->run_done=1; w->run_result=-ENOENT;
    links_service(&d); assert(d.sh.run && !d.sh.run->busy && !strcmp(d.sh.run_text,missing));
    assert(strstr(d.sh.message_text,"could not be started") && !d.sh.run_save_count);
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].internal==DESK_INTERNAL_MESSAGE) desk_drop_client(&d,i);
    desk_focus(&d,run); w->history_requested=0; w->history_done=1;
    strcpy(w->history.order,"a"); strcpy(w->history.commands[0],"hello");
    links_service(&d); assert(!strcmp(d.sh.run->history.order,"a"));
    history_fixture=1;history_fixture_error=-EPIPE;
    strcpy(w->history_save,"hello --again");w->history_requested=0;w->history_busy=1;w->history_job_epoch=w->history_epoch;
    w->history_deadline_ns=d.now_ns+RUN_HISTORY_SAVE_NS;
    links_history_once(w);links_service(&d);
    assert(w->history_retry_ns && !w->history_requested && !strcmp(w->history_save,"hello --again"));
    assert(!strcmp(d.sh.run->history.commands[0],"hello") && !run_history_idle());
    assert(!d.sh.notification.active);
    d.now_ns=w->history_retry_ns;links_service(&d);assert(w->history_requested);
    history_fixture_error=0;history_fixture_set_fail=1;w->history_requested=0;
    links_history_once(w);links_service(&d);
    assert(w->history_retry_ns && !strcmp(w->history_save,"hello --again") && !history_fixture_order[0]);
    assert(!strcmp(history_fixture_command,"hello --again\\1") && !d.sh.notification.active);
    history_fixture_set_fail=0;d.now_ns=w->history_retry_ns;links_service(&d);w->history_requested=0;
    links_history_once(w);links_service(&d);
    assert(!w->history_retry_ns && !w->history_save[0] && !strcmp(history_fixture_order,"a"));
    assert(!strcmp(d.sh.run->history.commands[0],"hello --again") && history_fixture_sets==4 && !d.sh.notification.active);
    history_fixture=0;
    struct desk_launch_request request={.origin=DESK_LAUNCH_RUN}; strcpy(request.run_command,missing);
    desk_launch_completed(&d,&request,"game.exe",-ENOEXEC); assert(d.sh.run && !strcmp(d.sh.run_text,missing));
    assert(!d.sh.run_save_count);
    strcpy(request.run_command,"hello"); desk_launch_completed(&d,&request,"hello",200);
    assert(d.sh.run_save_count==1 && !strcmp(d.sh.run_saves[0],"hello"));
    for (unsigned i=0;i<30;i++) { char queued[32]; snprintf(queued,sizeof(queued),"queued%u",i); desk_run_remember(&d,queued); }
    assert(d.sh.run_save_count==26 && !strcmp(d.sh.run_saves[0],"queued4") && !strcmp(d.sh.run_saves[25],"queued29"));
    desk_run_remember(&d,"QUEUED10"); assert(d.sh.run_save_count==26 && !strcmp(d.sh.run_saves[25],"QUEUED10"));
    assert(!run_history_idle()); d.sh.run_save_count=0; w->history_requested=w->history_done=0; assert(run_history_idle());
    drop_all(&d); fake_reset(); links_worker=previous;
    pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->mutex); free(w);
    puts("PASS G9 production Run: case-insensitive environment, native launch/history, external worker queue/busy/completion, error correction, late native failure/success");
}
static void history_outage_complete(struct links_worker *w)
{
    assert(w->history_requested);
    w->history_requested=0; w->history_busy=1;
    links_history_once(w); links_service(w->desktop);
}
static void test_history_bounds(void)
{
    struct links_worker *previous=links_worker,*w=calloc(1,sizeof(*w)); assert(w);
    assert(!pthread_mutex_init(&w->mutex,NULL)); assert(!pthread_cond_init(&w->changed,NULL));
    static struct desktop ordinary;
    fake_reset(); desk_init(&ordinary,&fake_ops,640,480); desk_shell_enable(&ordinary);
    ordinary.now_ns=1000000000ull;w->desktop=&ordinary;links_worker=w;
    history_fixture=1;history_fixture_error=-EPIPE;
    desk_run_remember(&ordinary,"exhausted");links_service(&ordinary);
    for (unsigned attempt=0;attempt<RUN_HISTORY_ATTEMPTS;attempt++) {
        history_outage_complete(w);
        if (attempt+1<RUN_HISTORY_ATTEMPTS) {
            assert(w->history_retry_ns);ordinary.now_ns=w->history_retry_ns;links_service(&ordinary);
        }
    }
    assert(run_history_idle() && !w->history_save[0] && !w->history_deadline_ns && !ordinary.sh.notification.active);
    /* A later save gets its own full budget rather than queuing behind the
     * exhausted one, and recovers through the production registry boundary. */
    desk_run_remember(&ordinary,"later");links_service(&ordinary);
    assert(w->history_attempts==0 && !strcmp(w->history_save,"later"));
    history_fixture_error=0;history_outage_complete(w);
    assert(run_history_idle() && !strcmp(history_fixture_command,"later\\1"));
    /* The wall-clock budget also expires while waiting to retry. */
    history_fixture_error=-EPIPE;desk_run_remember(&ordinary,"deadline");links_service(&ordinary);
    history_outage_complete(w);ordinary.now_ns=w->history_deadline_ns;links_service(&ordinary);
    assert(run_history_idle() && !w->history_save[0] && !w->history_retry_ns);
    drop_all(&ordinary);fake_reset();
    for (int action=2;action<=3;action++) {
        es_setup();struct desktop *d=&shutdown_desktop;
        w->desktop=d;d->power_request=power_request;d->session_flush=session_flush;d->logoff=es_logoff;
        es_logoffs=0;last_power_action=0;
        desk_run_remember(d,"outage-at-shutdown");links_service(d);history_outage_complete(w);
        uint64_t start=d->now_ns;
        desk_session_begin(d,action);shutdown_at(start);
        assert(last_power_action!=CIUKI_POWER_OFF && !es_logoffs);
        assert(w->history_drain_ns);
        /* Include queued saves and a pending completion at the drain limit.
         * The obsolete job cannot restore a retry after abandonment. */
        desk_run_remember(d,"queued-during-outage");
        d->now_ns=w->history_retry_ns;links_service(d);
        assert(w->history_requested);w->history_requested=0;w->history_busy=1;
        shutdown_at(start+RUN_HISTORY_DRAIN_NS-1);
        assert(last_power_action!=CIUKI_POWER_OFF && !es_logoffs);
        shutdown_at(start+RUN_HISTORY_DRAIN_NS+DESK_POWER_RETRY_NS);
        assert(!w->history_save[0] && !w->history_retry_ns && !d->sh.run_save_count);
        links_history_once(w); /* stale dispatched request returns after abandonment */
        assert(!w->history_busy && !w->history_done && !w->history_retry_ns);
        if (action==3) assert(es_logoffs==1 && last_power_action!=CIUKI_POWER_OFF && !d->power.state);
        else {
            unsigned done=0;
            for (unsigned i=0;i<2000 && !done;i++) {
                struct timespec pause={.tv_nsec=1000000};nanosleep(&pause,NULL);
                pthread_mutex_lock(&power_call_lock);done=power_call_done;pthread_mutex_unlock(&power_call_lock);
            }
            assert(done);shutdown_at(start+RUN_HISTORY_DRAIN_NS+2*DESK_POWER_RETRY_NS);
            assert(last_power_action==CIUKI_POWER_OFF && !d->power.state);
        }
        assert(!d->power.force_power && !d->sh.notification.active && run_history_idle());
        shutdown_cleanup();
        w->history_drain_ns=0;
    }
    history_fixture=0;links_worker=previous;
    pthread_cond_destroy(&w->changed);pthread_mutex_destroy(&w->mutex);free(w);
    puts("PASS Run history bounds: four attempts, deadline, later-save recovery, ordinary shutdown and Log Off drain without Force");
}
#ifndef DESK_FOOTPRINT_TEST
static FILE *customize_stream;
static int customize_stat(void *ctx,const char *path,struct fm_meta *meta)
{
    (void)ctx;
    if (!strcmp(path,"/Games/quake3.exe")) { *meta=(struct fm_meta){.type=FM_FILE,.exec=1};return 0; }
    struct stat st;if (stat(path,&st)) return -errno;
    *meta=(struct fm_meta){.type=S_ISDIR(st.st_mode) ? FM_DIR : FM_FILE,.size=(uint64_t)st.st_size};
    return 0;
}
static int customize_open(void *ctx,const char *path,int write_file)
{
    (void)ctx;assert(!write_file && !customize_stream);
    customize_stream=fopen(path,"rb");return customize_stream ? 1 : -errno;
}
static int customize_read(void *ctx,int fd,void *out,unsigned cap)
{
    (void)ctx;assert(fd==1 && customize_stream);
    size_t n=fread(out,1,cap,customize_stream);return ferror(customize_stream) ? -EIO : (int)n;
}
static int customize_close(void *ctx,int fd)
{
    (void)ctx;assert(fd==1 && customize_stream);
    int error=fclose(customize_stream) ? -errno : 0;customize_stream=NULL;return error;
}
static void test_custom_launch_result(void)
{
    extern int customize_launch_result;
    extern struct desk_launch_record customize_launched;
    char directory[]="/tmp/ciuki-custom-launch-XXXXXX";assert(mkdtemp(directory));
    char path[512];snprintf(path,sizeof(path),"%s/Game.lnk",directory);
    assert(!sh_shortcut_add(directory,"C:\\Games\\quake3.exe","Game","+set r_mode 3"));
    static const struct fm_vfs fs={.stat_path=customize_stat,.open=customize_open,.read=customize_read,.close=customize_close};
    shortcut_edit_fs=&fs;
    customize_launch_result=15;
    assert(!custom_open_path(path) && !strcmp(customize_launched.target,"/Games/quake3.exe"));
    assert(!strcmp(customize_launched.arguments,"+set r_mode 3"));
    customize_launch_result=0;assert(!custom_open_path(path));
    customize_launch_result=-ENOENT;assert(custom_open_path(path)==-ENOENT);
#ifndef DESK_BROWSER_BROKER_TEST   /* the broker build links the real win32_launch.c */
    {   /* fx-doslongpath round 2: a Start menu shortcut to an MS-DOS program
         * whose folder's MS-DOS path exceeds 66 characters reports that cause
         * (the worker keeps the length), and only for that refusal. */
        extern int customize_dos_folder;
        customize_dos_folder=67;custom_dos_folder=0;
        customize_launch_result=-ENOENT;assert(custom_open_path(path)==-ENOENT && !custom_dos_folder);
        customize_launch_result=-ENAMETOOLONG;assert(custom_open_path(path)==-ENAMETOOLONG && custom_dos_folder==67);
        customize_dos_folder=0;custom_dos_folder=0;
        assert(custom_open_path(path)==-ENAMETOOLONG && !custom_dos_folder);   /* not an MS-DOS folder refusal */
        char text[320];desk_dos_folder_text(text,sizeof(text),67);
        assert(strstr(text," 67 ") && strstr(text," 66.") && strstr(text,"C:\\GAMES"));
        customize_launch_result=-ENOENT;
    }
#endif
    assert(custom_open_path("/no-such-shortcut.lnk")==-ENOENT);
    assert(!customize_stream);shortcut_edit_fs=NULL;
    {   /* fx-deskurgent: the Start menu lists a shortcut without ".lnk" (and not a plain file), as Windows 98 does. */
        static struct sh_folder_snapshot snapshot; memset(&snapshot,0,sizeof(snapshot));
        char plain[512]; snprintf(plain,sizeof(plain),"%s/readme.txt",directory);
        FILE *f=fopen(plain,"wb");assert(f && !fclose(f));
        snprintf(snapshot.folders[SH_ROOT_PROGRAMS],sizeof(snapshot.folders[0]),"%s",directory);
        sh_folder_scan(&snapshot,SH_ROOT_PROGRAMS);
        assert(snapshot.count==1 && !strcmp(snapshot.entries[0].label,"Game") && snapshot.entries[0].folder<0);
        assert(!unlink(plain));
    }
    customize_launch_result=15;assert(!unlink(path));assert(!rmdir(directory));
    puts("PASS fx-accfix5 customize: positive PID and zero succeed, negative launch and shortcut errors survive");
}
#endif
#ifndef DESK_FOOTPRINT_TEST
/* fx-gap61 axr3: File > Send of Paint and WordPad through the worker: queued, busy, no Windows personality (CiukiOS Mail takes the file). */
static int mail_probe_launches; static char mail_probe_argument[DESK_ARG_MAX+1];
static int mail_probe_launch(struct desktop *desktop,const struct desk_program *program)
{
    assert(!strcmp(program->name,"mail") && desktop->launch_arg);
    mail_probe_launches++;snprintf(mail_probe_argument,sizeof(mail_probe_argument),"%s",desktop->launch_arg);return 321;
}
static void test_mail_send_worker(void)
{
    struct desktop *d=calloc(1,sizeof(*d));struct links_worker *w=calloc(1,sizeof(*w));assert(d && w);
    desk_init(d,&fake_ops,640,480);
    assert(!pthread_mutex_init(&w->mutex,NULL) && !pthread_cond_init(&w->changed,NULL));w->desktop=d;
    strcpy(d->programs[0].name,"mail");strcpy(d->programs[0].path,"/Programs/mail");d->program_count=1;d->launch=mail_probe_launch;
    struct links_worker *previous=links_worker;
    /* No worker (a gate or host session): CiukiOS Mail starts at once with the attachment. */
    links_worker=NULL;mail_probe_launches=0;
    assert(mail_send_path(d,"relative.rtf")==-EINVAL && mail_send_path(d,"/Documents/Letter.rtf")==321 && mail_probe_launches==1);   /* the launcher's own answer (its pid) */
    assert(!strcmp(mail_probe_argument,"--attach=/Documents/Letter.rtf"));
    /* A worker: the request is queued once, a second one waits. */
    links_worker=w;
    assert(!mail_send_path(d,"/Documents/Letter.rtf") && w->launch_requested==5 && !strcmp(w->source,"/Documents/Letter.rtf") && mail_probe_launches==1);
    assert(mail_send_path(d,"/Documents/Other.rtf")==-EBUSY && !strcmp(w->source,"/Documents/Letter.rtf"));
    char longer[200];memset(longer,'a',sizeof(longer));longer[0]='/';longer[199]=0;assert(mail_send_path(d,longer)==-EINVAL);
    /* The worker's side: no Windows mail personality (no registry service) means CiukiOS Mail, which the event loop starts. */
    extern uint32_t (*fm_registry_exchange)(const void *,uint32_t,void *,uint32_t,uint32_t *);
    fm_registry_exchange=NULL;
    static const struct fm_vfs fs={0};shortcut_edit_fs=&fs;
    int native=0;assert(!mail_send_once("/Documents/Letter.rtf",&native,1) && native==1);
    assert(mail_send_once("/Documents/Letter.rtf",&native,0)==0);   /* a second call behaves the same (fx-xprocwin round 3: also without the foreground right) */
    shortcut_edit_fs=NULL;
    links_worker=previous;assert(!pthread_cond_destroy(&w->changed) && !pthread_mutex_destroy(&w->mutex));
    free(w);free(d);fake_reset();
    puts("PASS fx-gap61 axr3 Send: queued once, busy while one is pending, invalid paths refused, CiukiOS Mail without a registered client");
}
#endif
static void *test_repair_prompt_worker(void *arg)
{
    struct links_worker *w=arg;
    w->result=link_repair_accept(w,"/Documents/Desktop/Game.lnk","/Games/Moved/Game.exe");
    return NULL;
}
static void test_repair_prompt(struct desktop *d,struct links_worker *w)
{
    desk_shell_enable(d);d->repair_link=link_repair_answer;d->cancel_link=link_cancel;
    /* Enter accepts; N, Escape, title close and search cancellation refuse. */
    for(unsigned choice=0;choice<5;choice++) {
        w->repair_question=0;w->repair_answer=0;w->cancel_launch=0;w->launch_busy=1;
        pthread_t thread;assert(!pthread_create(&thread,NULL,test_repair_prompt_worker,w));
        int waiting=0;
        for(unsigned k=0;k<1000 && !waiting;k++) {
            pthread_mutex_lock(&w->mutex);waiting=w->repair_question==1;pthread_mutex_unlock(&w->mutex);
            if(!waiting){struct timespec pause={.tv_nsec=1000000};nanosleep(&pause,NULL);}
        }
        assert(waiting);links_service(d);
        assert(d->sh.confirm==SH_CONFIRM_LINK_REPAIR && strstr(d->sh.message_text,"/Games/Moved/Game.exe"));
        if(choice<3)key(d,choice==0 ? DU_KEY_ENTER : choice==1 ? 0x31 : DU_KEY_ESC);
        else if(choice==3) {
            int index=-1;
            for(int i=0;i<DESK_CLIENTS;i++)if(d->clients[i].window && d->clients[i].internal==DESK_INTERNAL_MESSAGE)index=i;
            assert(index>=0);desk_request_close(d,index);
        } else {assert(link_cancel(d));key(d,DU_KEY_ESC);}
        assert(!pthread_join(thread,NULL) && w->result==(choice==0));
        assert(!w->repair_question && !d->sh.confirm);w->launch_busy=0;
    }
    puts("PASS fx-os-session repair UI: worker waits without blocking desktop; Enter accepts, No/Escape/close/cancellation refuse");
}
#ifdef DESK_BROWSER_BROKER_TEST
/* Keep the real broker registration, authorization and mailbox consumer.
 * Only the kernel endpoint syscall is replaced. */
#include <ciuki/w32_core.h>
#include <ciuki/w32_diagnostics.h>
#include "../../../apps/desktop/win32_adapter.h"
static unsigned browser_broker_attempts, browser_broker_listens;
static unsigned browser_broker_failure;
int ciuki_channel_recv(int fd,struct ciuki_message *m,uint32_t flags)
{ (void)fd;(void)m;(void)flags;abort(); }
int desk_w32_ready(void) { return -EPIPE; } /* no PE/registry launches here */
uint32_t desk_w32_record(void *record,uint32_t bytes)
{
    struct ciuki_w32_header *header=record;
    if(header->operation==W32_REPORT) {
        assert(bytes==sizeof(struct ciuki_w32_report_args));return 0;
    }
    if(header->operation==W32_SYSTEM) {
        struct ciuki_w32_system_args *a=record;
        assert(bytes==sizeof(*a) && a->action==W32_S_LAUNCH_FEEDBACK);
        return 0;
    }
    struct w32r_service *a=record;
    assert(bytes==sizeof(*a));
    if(a->service==2) { /* unrelated idle registry poll has no host server */
        assert(a->action==W32_SVC_CONNECT);a->error=1062;return 0;
    }
    assert(a->service==1);
    if(a->action==W32_SVC_REGISTER) {
        browser_broker_attempts++;
        if(browser_broker_failure==1)a->error=5;
        else if(browser_broker_failure==2)return (uint32_t)-ENOSYS;
        else if(!browser_broker_failure)a->result=1;
    } else if(a->action==W32_SVC_LISTEN) {
        browser_broker_listens++;a->result=1;a->endpoint=99;
    } else assert(a->action==W32_SVC_ACCEPT);
    return 0;
}
#endif
static void test_browser_saved_file_services(void)
{
    static struct desktop d;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    fake_reset(); desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    d.launch=launch_program; d.terminate=fake_terminate; d.authority_fd=-1;
    shell_discovery_start(&d,1);
    assert(!links_worker && !d.open_path);
    expect_netsurf[0]="--test=browser";expect_netsurf[1]="https://fixture.test/dl/small";
    unsigned before=netsurf_spawns;
#ifdef DESK_BROWSER_BROKER_TEST
    /* LOGON owns w32srv in this session; no host service process is needed. */
    d.logon_session=1;
    startup_capture_thread=2; /* the resolver could start if incorrectly reached */
    for(unsigned failure=1;failure<=3;failure++) {
        browser_broker_failure=failure;captured_report[0]=0;
        assert(desk_browser_fixture_begin(&d,expect_netsurf[1])==-EAGAIN);
        assert(browser_broker_attempts==failure && !browser_broker_listens);
        assert(netsurf_spawns==before && !links_worker && !d.open_path && !captured_report[0]);
        assert(!d.v3_lease && !d.v3_lease_poll && !d.v3_restart);
        desk_w32_poll(&d); /* failed registration must never service launches */
    }
    browser_broker_failure=0;
#endif
    startup_capture_thread=1;
    assert(desk_browser_fixture_begin(&d,expect_netsurf[1])==-EAGAIN);
    assert(netsurf_spawns==before && !links_worker && !d.open_path);
    /* Capture a successful worker creation, without running an unbounded
     * scan against the host VFS. Requests still use the production queue. */
    startup_capture_thread=2;
    assert(desk_browser_fixture_begin(&d,expect_netsurf[1])>0);
    startup_capture_thread=0;expect_netsurf[0]=expect_netsurf[1]=NULL;
    assert(netsurf_spawns==before+1 && links_worker && links_worker->desktop==&d);
    assert(d.open_path==shell_open_path && d.v3_launch==link_launch_async);
    assert(d.v3_lease==win32_lease && d.v3_lease_poll==desk_w32_presenter_poll && d.v3_restart==win32_restart);
    /* Launch exactly the Files argument sent by Download Complete > Open,
     * then feed its native shell-open request through desktop authorization. */
    desk_program_add(&d,"files",elf,sizeof(elf));
    expect_files_arg="--open=/Documents/beta-small.txt";
    int pid=desk_task_launch(&d,"files",expect_files_arg);assert(pid>0);expect_files_arg=NULL;
    int slot=-1;for(int i=0;i<DESK_CLIENTS;i++)if(d.clients[i].channel>=0 && d.clients[i].pid==(uint32_t)pid)slot=i;
    assert(slot>=0 && d.clients[slot].program==DESK_APP_FILES);
    window(&d,slot,(uint32_t)pid,62,"Files");
    const char *path="/Documents/beta-small.txt";unsigned n=(unsigned)strlen(path);
    struct ciuki_message m;desk_message(&m,DESK_LAUNCH,26+n);desk_put32(m.data+4,44);desk_put32(m.data+8,10);
    memcpy(m.data+12,"shell-open",10);desk_put32(m.data+22,n);memcpy(m.data+26,path,n);
    struct desk_packet reply[DESK_TX_MAX];drain(&d,slot);v2(&d,slot,(uint32_t)pid,&m);
    /* filesperf3: the TASK_RESULT of a shell-open is owed until the open completes on the links worker. */
    assert(queued(&d,slot,DESK_TASK_RESULT,reply)==0);
    assert(links_worker->launch_requested==4 && !strcmp(links_worker->source,path) && links_worker->open_requested &&
           links_worker->open_request.serial==44 && links_worker->open_request.client==slot);
    /* The worker's test of a gone item: the opened path itself, not an existing file or a URL. */
    { char here[512]; snprintf(here,sizeof(here),"%s/filesperf3-present.txt",getenv("TMPDIR")?getenv("TMPDIR"):"/tmp");
      FILE *f=fopen(here,"w"); assert(f); fclose(f);
      char gone[600]; snprintf(gone,sizeof(gone),"%s.gone",here);
      assert(!shell_open_missing(here) && shell_open_missing(gone) && !shell_open_missing("https://ciuki.example/")); unlink(here); }
    /* Completion: the item itself is gone -> -ENOENT to the requester and no shell notice (Files says "Cannot find"). */
    links_worker->launch_requested=0;links_worker->completed=1;links_worker->result=-ENOENT;links_worker->open_missing=1;
    d.notice[0]=0;links_service(&d);
    assert(queued(&d,slot,DESK_TASK_RESULT,reply)==1 && reply[0].serial==44 && reply[0].request==DESK_LAUNCH && reply[0].result==-ENOENT);
    assert(!links_worker->open_requested && !links_worker->completed);
    /* Any other outcome: 0 to the requester (the shell reports its own failures, as before). */
    drain(&d,slot);v2(&d,slot,(uint32_t)pid,&m);assert(queued(&d,slot,DESK_TASK_RESULT,reply)==0);
    links_worker->launch_requested=0;links_worker->completed=1;links_worker->result=-EACCES;links_service(&d);
    assert(queued(&d,slot,DESK_TASK_RESULT,reply)==1 && reply[0].serial==44 && reply[0].result==0);
    drain(&d,slot);v2(&d,slot,(uint32_t)pid,&m);assert(queued(&d,slot,DESK_TASK_RESULT,reply)==0);
    links_worker->launch_requested=0;links_worker->completed=1;links_worker->result=0;links_service(&d);
    assert(queued(&d,slot,DESK_TASK_RESULT,reply)==1 && reply[0].result==0);
    /* A shell-open in flight refuses a second one at once. */
    drain(&d,slot);v2(&d,slot,(uint32_t)pid,&m);assert(queued(&d,slot,DESK_TASK_RESULT,reply)==0);
    assert(links_worker->launch_requested==4);
    drain(&d,slot);v2(&d,slot,(uint32_t)pid,&m);
    assert(queued(&d,slot,DESK_TASK_RESULT,reply)==1 && reply[0].result==-EBUSY);
    links_worker->launch_requested=0;d.clients[slot].program=0;
    drain(&d,slot);v2(&d,slot,(uint32_t)pid,&m);
    assert(queued(&d,slot,DESK_TASK_RESULT,reply)==1 && reply[0].result==-EPERM && !links_worker->launch_requested);
    /* Replay the native editor's creation protocol with the path argument
     * that the resolver hands to its registered text-file application. */
    desk_program_add(&d,"ciuknote",elf,sizeof(elf));expect_note_arg=path;
#ifdef DESK_BROWSER_BROKER_TEST
    /* Consume a resolved association through the real native mailbox, rather
     * than manually launching the editor after a successful fixture setup. */
    struct desk_launch_record record={.label="CiukNote",.target="C:\\Programs\\ciuknote",.show=1};
    strcpy(record.arguments,path);
    assert(!desk_w32_launch(DESK_W32_ELF,&record));
    int note=pid_source;
    desk_w32_poll(&d);
    assert(pid_source==note+1 && browser_broker_attempts==5 && browser_broker_listens==2);
#else
    int note=desk_task_launch(&d,"ciuknote",path);assert(note>0);
#endif
    expect_note_arg=NULL;
    int editor=-1;for(int i=0;i<DESK_CLIENTS;i++)if(d.clients[i].channel>=0 && d.clients[i].pid==(uint32_t)note)editor=i;
    assert(editor>=0);
    window(&d,editor,(uint32_t)note,63,"CiukNote - beta-small.txt");
    assert(d.clients[editor].version==DESK_SHELL_VERSION);
    struct links_worker *w=links_worker;links_worker=NULL;
    pthread_cond_destroy(&w->changed);pthread_mutex_destroy(&w->mutex);free(w);
    drop_all(&d);fake_reset();
#ifdef DESK_BROWSER_BROKER_TEST
    puts("PASS fx-dlreopen broker: registration denial, transport failure and empty result reject fixture; retry registers, polls native mailbox and creates editor");
#endif
    puts("PASS fx-dlreopen: browser fixture starts saved-file services, refuses worker failure, Files queues the saved path, busy/unrelated requests fail closed, native editor window created");
    puts("PASS filesperf3 shell-open result: deferred to completion, -ENOENT for a gone item without a shell notice, 0 otherwise");
}
#ifndef DESK_FOOTPRINT_TEST
static struct fm_meta shortcut_edit_meta;
static int shortcut_edit_missing,shortcut_edit_change_after_stat;
static unsigned shortcut_edit_stats;
static int shortcut_edit_stat(void *ctx,const char *path,struct fm_meta *out)
{
    (void)ctx; (void)path;
    if (shortcut_edit_missing) return -ENOENT;
    *out=shortcut_edit_meta;
    if (++shortcut_edit_stats==1 && shortcut_edit_change_after_stat) shortcut_edit_meta.dev++;
    return 0;
}
static void test_captured_shortcut_properties(void)
{
    static const unsigned actions[]={12,10,9}; /* Apply, OK, Repair Target */
    char dir[]="build/host/shortcut-edit-XXXXXX",absolute[FM_PATH]; assert(mkdtemp(dir));
    char cwd[FM_PATH]; assert(getcwd(cwd,sizeof(cwd)));
    assert(snprintf(absolute,sizeof(absolute),"%s/%s",cwd,dir)<(int)sizeof(absolute));
    static const struct fm_vfs fs={.stat_path=shortcut_edit_stat}; shortcut_edit_fs=&fs;
    for (unsigned action=0;action<3;action++) for (unsigned changed=0;changed<6;changed++) for (unsigned queued=0;queued<2;queued++) {
        struct desktop *d=calloc(1,sizeof(*d)); struct links_worker *w=calloc(1,sizeof(*w)); assert(d && w);
        struct links_worker *previous=links_worker; links_worker=w; w->desktop=d;
        fake_reset(); desk_init(d,&fake_ops,640,480); desk_shell_enable(d);
        d->sh.folder=calloc(1,sizeof(*d->sh.folder)); assert(d->sh.folder);
        struct desk_folder *f=d->sh.folder; f->model.fs=fs;
        shortcut_edit_meta=(struct fm_meta){.type=FM_FILE,.dev=17}; shortcut_edit_missing=0;
        shortcut_edit_stats=0; shortcut_edit_change_after_stat=0;
        d->v3_links=calloc(1,sizeof(*d->v3_links)); assert(d->v3_links); d->v3_link_count=1;
        struct desk_link_entry *entry=&d->v3_links[0];
        assert(snprintf(entry->source,sizeof(entry->source),"%s/Test.lnk",absolute)<(int)sizeof(entry->source));
        entry->launch=(struct desk_launch_record){.show=1}; strcpy(entry->launch.label,"Original"); strcpy(entry->launch.target,"https://ciuki.example/");
        assert(!desk_shortcut_write(entry->source,&entry->launch));
        d->sh.media.generation[2]=41; desk_folder_media_update(d);
        /* Exercise scan publication, with no Desktop/custom row for this path. */
        struct link_stamp stamp;
        struct links_scan scan={.out=entry,.stamps=&stamp,.cap=1,.budget=8,.folder=f};
        links_directory(&scan,absolute,0,1,1);
        assert(scan.count==1 && entry->source_item.known && entry->source_item.meta.dev==17 && entry->source_item.generation==41);
        assert(!pthread_mutex_init(&w->mutex,NULL) && !pthread_cond_init(&w->changed,NULL));
        d->v3_link_save=link_save_async;
        desk_shortcut_properties(d,0,1); int index=d->focus; assert(index>=0);
        strcpy(d->sh.shortcut_record.arguments,"accepted edit");
        d->sh.shortcut_field=actions[action];
        if (queued) { assert(desk_shell_key(d,DU_KEY_ENTER,1)); assert(w->edit_requested); }
        /* Change either while the dialog is open, or after queue acceptance. */
        if (changed==1) shortcut_edit_meta.dev++;
        if (changed==2) shortcut_edit_meta.type=FM_OTHER;
        if (changed==3) { d->sh.media.generation[2]=42; desk_folder_media_update(d); }
        if (changed==4) shortcut_edit_missing=1;
        /* A newer inventory or dialog record must not replace the accepted guard. */
        (void)link_source_capture(f,entry->source,&entry->source_item);
        if (!queued) { assert(desk_shell_key(d,DU_KEY_ENTER,1)); assert(w->edit_requested); }
        else d->sh.shortcut_item=entry->source_item;
        shortcut_edit_stats=0; shortcut_edit_change_after_stat=changed==5;
        int result=links_edit_once(w);
        assert(result==(changed==4 ? -ENOENT : changed ? -ESTALE : 0));
        struct desk_launch_record saved; assert(!link_read(NULL,entry->source,&saved));
        assert(!strcmp(saved.arguments,changed ? "" : "accepted edit"));
        assert(!unlink(entry->source));
        drop_all(d); free(f); d->sh.folder=NULL;
        free(d->v3_links); free(d); links_worker=previous;
        assert(!pthread_cond_destroy(&w->changed) && !pthread_mutex_destroy(&w->mutex)); free(w);
    }
    shortcut_edit_fs=NULL; assert(!rmdir(dir)); fake_reset();
    puts("PASS captured shortcut Properties: 36 Apply/OK/Repair cases retain outside-list source device/type/media generation through dialog, queue and pre-write revalidation; missing refuses, unchanged saves");
}
#endif
static void test_g26c_path_queue(void)
{
    struct desktop *d=calloc(1,sizeof(*d));struct links_worker *w=calloc(1,sizeof(*w));assert(d && w);
    struct links_worker *previous=links_worker;
    desk_init(d,&fake_ops,640,480);w->desktop=d;links_worker=w;d->open_path=shell_open_path;
    assert(!pthread_mutex_init(&w->mutex,NULL) && !pthread_cond_init(&w->changed,NULL));
    assert(!shell_open_path(d,"/Documents/download.txt") && w->launch_requested==4 && !strcmp(w->source,"/Documents/download.txt"));
    /* fx-xprocwin round 3: the queue keeps the requester's foreground right
     * (the shell's own request has it; a background program's does not). */
    assert(w->requested_fg==1);
    w->launch_requested=0; d->launch_request.fg_denied=1;
    assert(!shell_open_path(d,"/Documents/download.txt") && w->launch_requested==4 && !w->requested_fg);
    memset(&d->launch_request,0,sizeof(d->launch_request));
    struct desk_launch_record record={.label="Browser",.target="/Programs/netsurf",.arguments="\"https://ciuki.example/\"",.show=1};
    assert(link_launch_async(d,&record)==-EBUSY);w->launch_requested=0;
    assert(!link_launch_async(d,&record) && w->launch_requested==3 && !memcmp(&w->requested_record,&record,sizeof(record)));
    uint64_t first_until=d->launch_link_until;
    d->now_ns+=1000000000ull;
    assert(link_launch_async(d,&record)==-EBUSY && d->launch_link_until==first_until);
    w->launch_requested=0; w->launch_busy=1;
    assert(link_launch_async(d,&record)==-EBUSY && d->launch_link_until==first_until);
    w->launch_busy=0; w->completed=1; w->result=123;
    assert(link_launch_async(d,&record)==-EBUSY && d->launch_link_until==first_until);
    assert(!run_submit(d,"other.exe"));
    uint64_t run_until=d->launch_run_until;
    links_service(d);
    assert(!d->launch_link_until && d->launch_run_until==run_until && w->run_requested);
    assert(!link_launch_async(d,&record) && d->launch_link_until==d->now_ns+5000000000ull);
    w->run_requested=0;
    puts("PASS fx-launchfb review 1: queued/busy/unconsumed Link completion rejects overlap; completing Link preserves Run and a later Link re-arms feedback");
    w->launch_requested=0;strcpy(record.target,"https://ciuki.example/");record.arguments[0]=0;
    assert(!desk_shell_open_record(d,&record,0) && w->launch_requested==4 && !strcmp(w->source,record.target));
    w->launch_requested=0;
    d->v3_launch=link_launch_async;strcpy(record.target,"/Documents/Desktop/Inner.lnk");
    strcpy(record.arguments,"/keep \"two words\"");strcpy(record.directory,"D:\\DATA");
    assert(!desk_shell_open_record(d,&record,0) && w->launch_requested==3 && !memcmp(&w->requested_record,&record,sizeof(record)));
    puts("PASS nested shortcut dispatch: intact record queued before any synchronous link read or recovery");
    w->launch_requested=0;test_repair_prompt(d,w);drop_all(d);
    links_worker=previous;pthread_cond_destroy(&w->changed);pthread_mutex_destroy(&w->mutex);free(w);free(d);
    puts("PASS G26C shared path queue: saved document and URL use resolver mode 4; explicit records mode 3; busy refusal preserves record");
}
static void test_feedback_wait(void)
{
    static struct desktop d;
    fake_reset(); desk_init(&d,&fake_ops,640,480);
    fake_channel(60); int i=desk_add_client(&d,60); assert(i>=0);
    struct desk_client *c=&d.clients[i];
    c->awaiting_frame=1; c->launch_feedback_remote=1; c->launched_ns=1000000000ull;
    d.damage.count=0;
    /* No window or first frame ever arrives: input stays eligible and the
     * event loop can sleep until channel input or an existing completion. */
    for (unsigned ms=0;ms<=6000;ms+=250) {
        uint64_t now=c->launched_ns+(uint64_t)ms*1000000;
        assert(!scenario_hold(&d,now));
        assert(desk_launch_wait(&d,now)==10000000ull);
        assert(desktop_pause_ns(&d,now,0,UINT64_MAX)==UINT64_MAX);
        assert(!desktop_pause_ns(&d,now,1,UINT64_MAX));
    }
    desk_damage_add(&d.damage,(struct desk_box){40,60,8,8},d.width,d.height);
    assert(desk_small_damage(&d,c->launched_ns)); /* unrelated small updates retain their normal cadence */
    /* The pre-existing native test-script readiness hold remains distinct. */
    c->launch_feedback_remote=0;
    assert(!desk_small_damage(&d,c->launched_ns));
    assert(scenario_hold(&d,c->launched_ns));
    assert(desk_launch_wait(&d,c->launched_ns)==1000000ull);
    drop_all(&d); fake_reset();
    puts("PASS fx-launchfb review 1: remote first-frame wait never gates input or shortens event/legacy waits");
}
static void test_failed_settings_snapshot(void)
{
    static struct desktop d;
    fake_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    char directory[]="build/host/snapshot-XXXXXX"; assert(mkdtemp(directory));
    snprintf(d.sh.profile.settings,sizeof(d.sh.profile.settings),"%s/desktop.cfg",directory);
    snprintf(d.sh.profile.temporary,sizeof(d.sh.profile.temporary),"%s/desktop.new",directory);
    const char original[]="theme=light\nwallpaper=/Documents/Normal.png\ndisplay_mode=324\naudit_unknown=keep\n";
    assert(!cfg_write_at(d.sh.profile.settings,d.sh.profile.temporary,original,sizeof(original)-1));
    settings_snapshot_loaded=settings_snapshot_error=0;
    unsigned failed_reads=snapshot_failed_reads;
    snapshot_read_error=EIO; settings_load(&d);
    assert(settings_snapshot_error==EIO && !settings_snapshot_loaded);
    assert(snapshot_failed_reads==failed_reads+1);
    settings_writer=(struct cfg_writer){0};
    assert(!cfg_writer_start(&settings_writer,d.sh.profile.settings,d.sh.profile.temporary)); settings_writer_started=1;
    d.sh.cfg.clock_24h=0; assert(settings_save(&d)==-1 && errno==EIO);
    snapshot_read_error=0; settings_load(&d); assert(!settings_snapshot_error && settings_snapshot_loaded);
    assert(!strcmp(d.sh.cfg.wallpaper,"/Documents/Normal.png"));
    snapshot_read_error=EIO; settings_load(&d);
    assert(!strcmp(d.sh.cfg.wallpaper,"/Documents/Normal.png") && strstr(d.sh.cfg.extra,"audit_unknown=keep"));
    assert(settings_save(&d)==-1 && errno==EIO);
    static char text[CFG_TEXT_MAX]; size_t n;
    assert(!cfg_read_at(d.sh.profile.settings,text,sizeof(text),&n) && n==sizeof(original)-1 && !memcmp(text,original,n));
    snapshot_read_error=0; settings_load(&d); assert(!settings_save(&d));
    cfg_writer_stop(&settings_writer); settings_writer_started=0;
    assert(!unlink(d.sh.profile.settings));
    settings_load(&d); assert(settings_snapshot_error==ENOENT && !strcmp(d.sh.cfg.wallpaper,"/Documents/Normal.png"));
    assert(settings_save(&d)==-1 && errno==ENOENT);
    settings_snapshot_loaded=settings_snapshot_error=0;
    settings_load(&d); assert(!settings_snapshot_error); /* ENOENT first boot only */
    memset(&settings_writer,0,sizeof(settings_writer));
    assert(!cfg_writer_start(&settings_writer,d.sh.profile.settings,d.sh.profile.temporary)); settings_writer_started=1;
    assert(!settings_save(&d)); cfg_writer_stop(&settings_writer); settings_writer_started=0;
    assert(!unlink(d.sh.profile.settings) && !rmdir(directory));
    settings_snapshot_loaded=settings_snapshot_error=0; memset(&settings_writer,0,sizeof(settings_writer)); fake_reset();
    puts("PASS Round 2 desktop: failed initial/repeated snapshot reads block saves, preserve prior settings/file, retry succeeds, ENOENT only at first boot");
}
static void test_settings_end_session(void)
{
    const char *accounts[]={"administrator","user","guest"};
    char directory[]="build/host/endsave-XXXXXX"; assert(mkdtemp(directory));
    for (unsigned i=0;i<3;i++) {
        es_setup(); struct desktop *d=&shutdown_desktop;
        snprintf(d->sh.profile.name,sizeof(d->sh.profile.name),"%s",accounts[i]);
        snprintf(d->sh.profile.settings,sizeof(d->sh.profile.settings),"%s/%s.cfg",directory,accounts[i]);
        snprintf(d->sh.profile.temporary,sizeof(d->sh.profile.temporary),"%s/%s.new",directory,accounts[i]);
        d->dosmode_restricted=i==2;
        settings_snapshot_loaded=settings_snapshot_error=0;
        settings_load(d); d->sh.cfg.clock_seconds=1;
        memset(&settings_writer,0,sizeof(settings_writer));
        assert(!cfg_writer_start(&settings_writer,d->sh.profile.settings,d->sh.profile.temporary));
        settings_writer_started=1;
        d->sh.want_power=3; shell_service(d); /* actual Log Off save submission */
        assert(d->power.state && !d->sh.want_power);
        /* A newly started writer may hold its mailbox during this first
         * turn. Exercise the production retry before stopping the worker;
         * stop drains accepted writes, not an unsubmitted UI request. */
        for (unsigned retry=0;d->sh.want_save;retry++) {
            assert(retry<2000); shell_service(d);
            struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
        }
        cfg_writer_stop(&settings_writer); settings_writer_started=0;
        assert(!settings_writer.error);
        static char text[CFG_TEXT_MAX]; size_t n;
        assert(!cfg_read_at(d->sh.profile.settings,text,sizeof(text),&n));
        static struct ciuki_settings saved; cfg_defaults(&saved);
        assert(!cfg_parse(&saved,text,n) && saved.clock_seconds==1);
        assert(!unlink(d->sh.profile.settings)); shutdown_cleanup();
    }
    es_setup(); struct desktop *d=&shutdown_desktop;
    snprintf(d->sh.profile.settings,sizeof(d->sh.profile.settings),"%s/directory.cfg",directory);
    assert(!mkdir(d->sh.profile.settings,0700));
    settings_directory_notice[0]=0;
    settings_snapshot_loaded=settings_snapshot_error=0; settings_load(d);
    assert(settings_snapshot_error==EISDIR);
    assert(d->sh.notification.active && strstr(d->sh.notification.text,d->sh.profile.settings));
    d->sh.notification.active=0;
    d->sh.want_power=3; shell_service(d); assert(!d->sh.notification.active);
    settings_save_failed(d,EISDIR); assert(!d->sh.notification.active);
    /* A pending end-session retry cannot spin forever on an unresolved directory. */
    d->sh.want_save=1; shell_service(d); assert(!d->sh.want_save && !d->sh.notification.active);
    assert(!rmdir(d->sh.profile.settings)); shutdown_cleanup(); assert(!rmdir(directory));
    settings_directory_notice[0]=0; settings_snapshot_loaded=settings_snapshot_error=0;
    memset(&settings_writer,0,sizeof(settings_writer)); fake_reset();
    puts("PASS fx-settingsdir end-session: administrator/user/guest saved through Log Off; directory named once, no retry loop");
}
static void *real_launch_thread(void *arg)
{ struct launch_job *j=arg;j->pid=launch_spawn(j);j->error=errno;return NULL; }
static struct launch_job *session_snapshot;
static int session_launch_snapshot(struct desktop *d,const struct desk_program *program)
{ assert(!launch_prepare(d,program,session_snapshot));return 1; }
static void test_native_cwd_children(void)
{
    char root[1024],before[512],self[512];assert(getcwd(before,sizeof(before)));
    snprintf(root,sizeof(root),"%s/build/host/session-child-XXXXXX",before);assert(mkdtemp(root));
    ssize_t len=readlink("/proc/self/exe",self,sizeof(self)-1);assert(len>0);self[len]=0;
    char dirs[2][1200],reports[2][1300];struct launch_job *jobs=calloc(2,sizeof(*jobs));assert(jobs);
    struct desktop *d=calloc(1,sizeof(*d));assert(d);desk_init(d,&fake_ops,640,480);
    struct desk_program program={.name="native-fixture"};assert(strlen(self)<sizeof(program.path));strcpy(program.path,self);
    d->programs[0]=program;d->program_count=1;d->launch=session_launch_snapshot;
    for(unsigned k=0;k<2;k++) {
        snprintf(dirs[k],sizeof(dirs[k]),"%s/folder %u",root,k);assert(!mkdir(dirs[k],0700));
        snprintf(reports[k],sizeof(reports[k]),"%s/report",dirs[k]);
        const char *args[]={"--native-child",reports[k],"two words","","3","4","5","6","7"};
        d->launch_cwd=dirs[k];session_snapshot=&jobs[k];
        /* Exercise client.c's real vector copy, including the eight-argument
         * DOS handoff's formerly overflowing seventh/eighth slots. */
        assert(desk_task_launch_args(d,program.name,args,sizeof(args)/sizeof(args[0]))==1);
        for(unsigned i=0;i<CIUKI_ARGV_MAX;i++)assert(!d->launch_argv[i]);
    }
    d->launch_cwd=NULL;memset(d->launch_argv,0,sizeof(d->launch_argv));
    real_spawn_mode=1;pthread_t threads[2];
    for(unsigned k=0;k<2;k++)assert(!pthread_create(&threads[k],NULL,real_launch_thread,&jobs[k]));
    for(unsigned k=0;k<2;k++) {
        assert(!pthread_join(threads[k],NULL) && jobs[k].pid>0);int status;
        int reaped=waitpid(jobs[k].pid,&status,0);if(reaped!=jobs[k].pid || !WIFEXITED(status) || WEXITSTATUS(status))fprintf(stderr,"native child failed pid=%d reaped=%d status=%x errno=%d\n",jobs[k].pid,reaped,status,errno);
        assert(reaped==jobs[k].pid && WIFEXITED(status) && !WEXITSTATUS(status));
        FILE *f=fopen(reports[k],"rb");assert(f);char cwd[700];assert(fgets(cwd,sizeof(cwd),f));
        cwd[strcspn(cwd,"\n")]=0;assert(!strcmp(cwd,dirs[k]));
        char words[64];assert(fgets(words,sizeof(words),f) && !strcmp(words,"two words||3|4|5|6|7\n"));assert(!fclose(f));
        assert(!unlink(reports[k]) && !rmdir(dirs[k]));
    }
    struct launch_job *bad=&jobs[0];bad->cwd="/missing-session-child";
    assert(launch_spawn(bad)<0 && errno==ENOENT);
    real_spawn_mode=0;char after[512];assert(getcwd(after,sizeof(after)) && !strcmp(before,after));
    assert(!rmdir(root));free(jobs);free(d);
    puts("PASS fx-os-session real native children: concurrent cwd snapshots, argv beyond six, spaces/empty argument, missing cwd, unchanged desktop cwd");
}
static unsigned firstboot_calls,firstboot_pointer_reads;
static int firstboot_suspended=1;
static int firstboot_position(struct desktop *d,int publish)
{
    (void)d;assert(!publish);firstboot_pointer_reads++;
    return firstboot_suspended ? -EBUSY : 0;
}
static void test_firstboot_activation(void)
{
    struct desktop *d=calloc(1,sizeof(*d));assert(d);
    d->logon_session=1;d->pointer_position=firstboot_position;
    int pending=1;
    /* The initial frame is attempted with suspended grants. The wizard
     * returns immediately, allowing the normal loop to send readiness. */
    assert(!firstboot_turn(d,&pending,0));
    assert(pending&&!firstboot_calls&&!firstboot_pointer_reads);
    /* Readiness alone is insufficient: LOGON has not activated the grants.
     * Repeated service turns stay nonblocking and leave first boot pending. */
    for(unsigned i=0;i<3;i++)assert(!firstboot_turn(d,&pending,1));
    assert(pending&&!firstboot_calls&&firstboot_pointer_reads==3);
    firstboot_suspended=0;
    assert(!firstboot_turn(d,&pending,1));
    assert(!pending&&firstboot_calls==1&&firstboot_pointer_reads==4);
    assert(!firstboot_turn(d,&pending,1)&&firstboot_calls==1&&firstboot_pointer_reads==4);
    /* Missing grant adapters cannot start a session wizard; a standalone
     * desktop has no LOGON activation handshake and still runs first boot. */
    d->pointer_position=NULL;pending=1;
    assert(!firstboot_turn(d,&pending,1)&&pending&&firstboot_calls==1);
    d->logon_session=0;
    assert(!firstboot_turn(d,&pending,0)&&!pending&&firstboot_calls==2);
    free(d);
    puts("PASS firstboot scheduler: readiness before wizard, suspended GET stays pending, active grant starts once");
}
static void metadata_completed(void *unused) { (void)unused; }
static void test_metadata_interaction_identity(void)
{
    static struct desktop d;
    fake_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    assert(!shell_reads.job.started && !shell_reads.pending);
    strcpy(d.programs[0].name,"old"); d.program_count=1;
    shell_reads.mask=SHELL_READ_PROGRAMS; shell_reads.count=1; shell_reads.programs_error=0;
    strcpy(shell_reads.programs[0].name,"new");
    assert(!cp_job_start(&shell_reads.job,metadata_completed,NULL,NULL,NULL));
    while (!cp_job_ready(&shell_reads.job)) { struct timespec pause={0,1000000}; nanosleep(&pause,NULL); }
    int *pins[]={&d.sh.levels,&d.sh.band,&d.sh.dnd.active,&d.sh.dnd.loading};
    for (unsigned k=0;k<sizeof(pins)/sizeof(*pins);k++) {
        *pins[k]=1; shell_reads_service(&d);
        assert(shell_reads.job.started && !strcmp(d.programs[0].name,"old")); *pins[k]=0;
    }
    int *indexes[]={&d.sh.icon_drag,&d.sh.icon_editing,&d.sh.custom_drag};
    for (unsigned k=0;k<sizeof(indexes)/sizeof(*indexes);k++) {
        *indexes[k]=0; shell_reads_service(&d);
        assert(shell_reads.job.started && !strcmp(d.programs[0].name,"old")); *indexes[k]=-1;
    }
    shell_reads_service(&d);
    assert(!shell_reads.job.started && !strcmp(d.programs[0].name,"new"));
    puts("PASS deferred metadata: menus, selections, edits and drags retain their displayed inventory");
}
int ciuki_intl_set_language(const char *);   /* fx-l10n: the expected LC_MESSAGES does not follow the host's locale */
extern const uint32_t *desk_shell_window_icon(struct desktop *,int,int);
static void test_program_sidecar_icons(void)
{
    char root[1024]; snprintf(root,sizeof(root),"%s/program-icons",getenv("TMPDIR"));
    assert(!mkdir(root,0700)); program_icon_fixture(root);
    du_file_icons_stop(); assert(!du_file_icons_root(root));
    static struct desktop d;
    fake_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    const char *names[]={"custom","missing","bad","huge"};
    for (unsigned i=0;i<4;i++) desk_program_add(&d,names[i],elf,sizeof(elf));
    desk_menu_open(&d,SH_MENU_DEVELOPER,0,0);
    int row=item_at(&d.sh.menus[0],"custom"); assert(row>=0);
    const char *location=d.sh.menus[0].items[row].icon;
    assert(!strcmp(location,"/Programs/custom"));
    const uint32_t *menu=desk_shell_icon(location,16); assert(menu && menu[0]==PROGRAM_ICON_COLOR);
    desk_menu_close(&d);
    for (unsigned k=0;k<4;k++) {
        struct desk_program program; snprintf(program.name,sizeof(program.name),"%s",names[k]);
        snprintf(program.path,sizeof(program.path),"/Programs/%s",names[k]);
        icon_spawn_path=program.path;
        int pid=launch_program(&d,&program); assert(pid>0);
        icon_spawn_path=NULL;
        int i=-1; for (int j=0;j<DESK_CLIENTS;j++) if (d.clients[j].pid==(unsigned)pid) { i=j; break; }
        assert(i>=0 && !strcmp(d.clients[i].application_path,program.path));
        window(&d,i,(uint32_t)pid,400,desk_games[0].title);
        const uint32_t *small=desk_shell_window_icon(&d,i,16), *large=desk_shell_window_icon(&d,i,32);
        assert(small && large);
        if (!k) assert(small==menu && small[0]==PROGRAM_ICON_COLOR && large[0]==PROGRAM_ICON_COLOR);
        else assert(small==desk_shell_icon("application-x-executable",16));
        if (!k) {
            assert(desk_shell_window_icon(&d,i,20)[0]==PROGRAM_ICON_COLOR);
            assert(desk_shell_window_icon(&d,i,64)[0]==PROGRAM_ICON_COLOR);
        }
        d.clients[i].v3_icon_mask=3;
        assert(desk_shell_window_icon(&d,i,16)==d.clients[i].v3_icon16);
        assert(desk_shell_window_icon(&d,i,32)==d.clients[i].v3_icon32);
        desk_drop_client(&d,i);
    }
    struct desk_program nested={.name="custom",.path="/Programs/Suite/custom"};
    icon_spawn_path=nested.path;
    int pid=launch_program(&d,&nested); assert(pid>0);
    icon_spawn_path=NULL;
    int i=-1; for (int j=0;j<DESK_CLIENTS;j++) if (d.clients[j].pid==(unsigned)pid) { i=j; break; }
    assert(i>=0); window(&d,i,(uint32_t)pid,400,"Native nested");
    assert(desk_shell_window_icon(&d,i,16)[0]==PROGRAM_ICON_COLOR);
    struct du_file_icon_stats before,after; du_file_icons_snapshot(&before);
    for (unsigned k=0;k<100;k++) assert(desk_shell_window_icon(&d,i,16)[0]==PROGRAM_ICON_COLOR);
    du_file_icons_snapshot(&after); assert(before.extracted==after.extracted);
    drop_all(&d); fake_reset();
    /* V3 native peers create separate window slots, which inherit the same
     * launch path without relying on a title or on a window-supplied icon. */
    icon_spawn_path=nested.path; pid=launch_program(&d,&nested); icon_spawn_path=NULL; assert(pid>0);
    int peer=-1; for (int j=0;j<DESK_CLIENTS;j++) if (d.clients[j].pid==(unsigned)pid) { peer=j; break; }
    assert(peer>=0); d.clients[peer].hello=1; d.clients[peer].version=DESK_V3_VERSION;
    struct ciuki_message create; desk_message(&create,DESK_CREATE_WINDOW,56); create.data[0]=DESK_V3_VERSION;
    create.sender_pid=(uint32_t)pid;
    desk_put32(create.data+4,1); desk_put32(create.data+8,1); desk_put32(create.data+12,1);
    desk_put32(create.data+28,20); desk_put32(create.data+32,20);
    desk_put32(create.data+36,120); desk_put32(create.data+40,80); desk_put32(create.data+44,1);
    desk_put32(create.data+48,4); memcpy(create.data+52,"Test",4);
    fake_surface(400,120,80,0); create.fd_count=1; create.fds[0]=400;
    assert(!desk_v3_receive(&d,peer,&create));
    int child=-1;
    for (int j=0;j<DESK_CLIENTS;j++) if (d.clients[j].window && d.clients[j].v3_peer==(unsigned)peer+1) child=j;
    assert(child>=0 && !strcmp(d.clients[child].application_path,nested.path));
    assert(desk_shell_window_icon(&d,child,16)[0]==PROGRAM_ICON_COLOR);
    drop_all(&d); fake_reset(); du_file_icons_stop();
    assert(!du_file_icons_start(NULL,NULL));
    for (unsigned k=0;k<4;k++) {
        char key[96]; snprintf(key,sizeof(key),"/Programs/%s",names[k]);
        (void)du_file_icon(key,0,16);
        char fallback[64];
        for (unsigned tries=0;du_file_icon_fallback(key,fallback,sizeof(fallback))<0 && tries<1000;tries++) {
            struct timespec delay={0,1000000}; nanosleep(&delay,NULL);
        }
        assert(du_file_icon_fallback(key,fallback,sizeof(fallback))>=0);
        const uint32_t *small=desk_shell_icon(key,16), *large=desk_shell_icon(key,32);
        assert(small && large);
        if (!k) assert(small[0]==PROGRAM_ICON_COLOR && large[0]==PROGRAM_ICON_COLOR);
        else assert(small==desk_shell_icon("application-x-executable",16));
        du_file_icons_snapshot(&before);
        for (unsigned repeat=0;repeat<100;repeat++) {
            (void)desk_shell_icon(key,16); (void)desk_shell_icon(key,32);
        }
        du_file_icons_snapshot(&after); assert(before.queued==after.queued && before.extracted==after.extracted);
    }
    du_file_icons_stop(); assert(!du_file_icons_root(NULL));
    puts("PASS native sidecars: menu, launch path, caption/taskbar/Alt+Tab shared icons, window override, subfolder and cache");
}
/* fx-deskprops: the real launcher, resident sender and Files-client authorization, with an existing resident. */
static int deskprops_send(int fd,const struct ciuki_message *m,uint32_t flags)
{
    /* The host connection is not a window channel; its raw FOLDER_WINDOW is validated by Files, not desk_parse. */
    if (fd==900 && m->data[1]==DESK_FOLDER_WINDOW) {
        assert(m->data[0]==DESK_SHELL_VERSION && m->length>=20 && !m->fd_count && fake_sent<2048);
        fake_messages[fake_sent]=*m;fake_destinations[fake_sent]=fd;fake_send_flags[fake_sent++]=flags;return 0;
    }
    return fake_ops.send(fd,m,flags);
}
static unsigned deskprops_routed(void)
{
    unsigned n=0;for(unsigned k=0;k<fake_sent;k++)n+=fake_messages[k].data[1]==DESK_FOLDER_WINDOW;return n;
}
static void test_deskprops(const char *wire_path)
{
    static struct desktop d;static struct desk_ops ops;ops=fake_ops;ops.send=deskprops_send;
    fake_reset();desk_init(&d,&ops,1024,768);desk_shell_enable(&d);
    d.launch=launch_program;d.authority_fd=-1;d.self_pid=50;next_pair=110;pid_source=2700;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1};elf[16]=2;elf[18]=3;elf[20]=1;elf[40]=52;
    desk_program_add(&d,"files",elf,sizeof(elf));desk_program_add(&d,"control",elf,sizeof(elf));
    const struct desk_program *files=NULL;for(unsigned k=0;k<d.program_count;k++)if(!strcmp(d.programs[k].name,"files"))files=&d.programs[k];assert(files);
    int pid=launch_program(&d,files);assert(pid>0);window(&d,0,(uint32_t)pid,100,"Files");
    static struct launch_job seed;assert(!launch_prepare(&d,files,&seed));
    fake_channel(900);d.files_host_on=1;d.files_host_fd=900;d.files_host_pid=(uint32_t)pid;d.files_host_env=seed.env_sig;
    for(unsigned k=0;k<DESK_FILES_SPARES;k++){fake_channel(910+(int)k);d.files_spare[k]=910+(int)k;d.files_spare_free|=1u<<k;}
    unsigned before=deskprops_routed();
    assert(launch_request(&d,0,(uint32_t)pid,"files","--select=/Documents/Long name.txt")==pid);
    assert(deskprops_routed()==before+1);
    const struct ciuki_message *sent=NULL;for(unsigned k=0;k<fake_sent;k++)if(fake_messages[k].data[1]==DESK_FOLDER_WINDOW)sent=&fake_messages[k];
    assert(sent && !strcmp((char *)sent->data+20,"--select=/Documents/Long name.txt"));
    assert(launch_request(&d,0,(uint32_t)pid,"files","--select=relative")==-EPERM);
    assert(launch_request(&d,0,(uint32_t)pid,"files","--properties=/Documents/file.txt")==-EPERM);
    d.clients[0].program=DESK_APP_NOTE;
    assert(launch_request(&d,0,(uint32_t)pid,"files","--select=/Documents/Long name.txt")==-EPERM);
    d.clients[0].program=DESK_APP_FILES;
    if (wire_path) {
        struct ciuki_message chunks[16];unsigned count=0;
        FILE *f=fopen(wire_path,"rb");assert(f);
        while(count<16 && fread(&chunks[count],sizeof(*chunks),1,f)==1) count++;
        assert(feof(f) && !fclose(f) && count>=2);
        char target[FM_PATH]={0};unsigned total=0,serial=0;
        for(unsigned k=0;k<count;k++) {
            struct desk_packet packet;assert(desk_parse(&chunks[k],1,NULL,&packet) && packet.opcode==DESK_FOLDER_SELECT);
            assert(packet.index==total && total+strlen(packet.argument)<sizeof(target));
            strcpy(target+total,packet.argument);total+=(unsigned)strlen(packet.argument);serial=packet.flags;
        }
        assert(total>151 && total<260 && target[0]=='/');
        /* Foreign and task-manager clients cannot use the long path either. */
        for(unsigned denial=0;denial<2;denial++) {
            d.clients[0].program=denial ? DESK_APP_FILES : DESK_APP_NOTE;d.clients[0].taskman=denial;
            for(unsigned k=0;k<count;k++)v2(&d,0,(uint32_t)pid,&chunks[k]);
            assert(deskprops_routed()==before+1);
        }
        d.clients[0].program=DESK_APP_FILES;d.clients[0].taskman=0;
        drain(&d,0);unsigned sent_before=fake_sent;
        for(unsigned k=0;k<count;k++) {
            v2(&d,0,(uint32_t)pid,&chunks[k]);
            if(k+1<count)assert(deskprops_routed()==before+1);
        }
        char argument[FM_PATH+9]={0};unsigned bytes=0;
        for(unsigned k=sent_before;k<fake_sent;k++)if(fake_messages[k].data[1]==DESK_FOLDER_WINDOW) {
            const struct ciuki_message *m=&fake_messages[k];unsigned n=m->length-20;
            assert(desk_get32(m->data+4)==bytes && bytes+n<=sizeof(argument));
            memcpy(argument+bytes,m->data+20,n);bytes+=n;
        }
        assert(bytes==total+10 && !strncmp(argument,"--select=",9) && !strcmp(argument+9,target));
        struct desk_packet result[DESK_TX_MAX];assert(queued(&d,0,DESK_TASK_RESULT,result)==1);
        assert(result[0].serial==serial && result[0].request==DESK_LAUNCH && result[0].result==pid);
        puts("PASS fx-u13deskprops real button wire -> desktop dispatch -> resident selection above 151 bytes; foreign/taskman refused");
        before=deskprops_routed()-1;
    }
    /* Plain folders, including two-word Explorer requests, keep their exact NUL-delimited arguments. */
    const char *args[]={"--explore","/Documents/My Folder"};
    assert(desk_task_launch_args(&d,"files",args,2)==pid && deskprops_routed()==before+2);
    const char *open[]={"--open","/mnt/d"};assert(desk_task_launch_args(&d,"files",open,2)==pid);
    assert(desk_task_launch(&d,"files","Computer")==pid);
    assert(desk_task_launch(&d,"files","Recycle Bin")==pid);
    before=deskprops_routed();
    const char *special[]={"--properties=/Documents/Desktop/Plain.txt","--find-target=/Documents/Desktop/Link.lnk",
        "--properties=/", "recycle:properties", "find:/Documents", "--documents-properties"};
    for(unsigned k=0;k<sizeof(special)/sizeof(*special);k++) {
        expect_files_arg=special[k]; assert(desk_task_launch(&d,"files",special[k])>pid);expect_files_arg=NULL;
        assert(deskprops_routed()==before && d.files_host_on);
    }
    /* The real icon context menus, with the resident still alive: My Computer, Documents and Recycle Bin. */
    for(int icon=0;icon<3;icon++) {
        d.sh.menu_owner=icon;desk_menu_open(&d,SH_MENU_ICON,40,40);
        int row=item_at(&d.sh.menus[0],"Properties");assert(row>=0);d.sh.menus[0].hot=row;
        if(icon==0)expect_control_arg="--panel=system";
        else expect_files_arg=icon==1 ? "--documents-properties" : "recycle:properties";
        key(&d,DU_KEY_ENTER);expect_files_arg=expect_control_arg=NULL;
        assert(deskprops_routed()==before);
    }
    int icon=d.sh.icon_count++;
    d.sh.icons=realloc(d.sh.icons,(size_t)d.sh.icon_count*sizeof(*d.sh.icons));assert(d.sh.icons);d.sh.icon_capacity=d.sh.icon_count;
    d.sh.icons[icon]=(struct sh_icon){.action=SH_ACT_LAUNCH,.box={900,600,90,80}};
    strcpy(d.sh.icons[icon].program,"files");sh_icon_text(&d.sh.icons[icon].label,"Fixture");
    const char *source[]={"/Documents/Desktop/Plain.txt","/Documents/Desktop/Link.lnk"};
    for(unsigned k=0;k<2;k++) {
        char argument[FM_PATH+16];snprintf(argument,sizeof(argument),"--properties=%s",source[k]);
        sh_icon_text(&d.sh.icons[icon].argument,source[k]);expect_files_arg=argument;
        d.sh.menu_owner=icon;desk_menu_open(&d,SH_MENU_ICON,300,200);
        int row=item_at(&d.sh.menus[0],"Properties");assert(row>=0);d.sh.menus[0].hot=row;
        int spawned=pid_source;key(&d,DU_KEY_ENTER);assert(pid_source==spawned+1);
        d.focus=-1;d.sh.icon_selected=icon;d.sh.icons[icon].selected=1;spawned=pid_source;
        desk_shell_key(&d,DU_KEY_LALT,1);key(&d,DU_KEY_ENTER);desk_shell_key(&d,DU_KEY_LALT,0);
        assert(pid_source==spawned+1);
        d.sh.cfg.folder_single_click=0;d.sh.click_icon=-1;d.now_ns+=1000000000ull;d.mouse_x=945;d.mouse_y=620;spawned=pid_source;
        desk_shell_key(&d,DU_KEY_LALT,1);
        for(unsigned click=0;click<2;click++){desk_shell_button(&d,CIUKI_BUTTON_LEFT,1);desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);d.now_ns+=20000000ull;}
        desk_shell_key(&d,DU_KEY_LALT,0);assert(pid_source==spawned+1);
        expect_files_arg=NULL;assert(deskprops_routed()==before);
    }
    assert(!d.sh.custom);d.sh.custom=calloc(1,sizeof(*d.sh.custom));assert(d.sh.custom);
    d.sh.custom->count=1;d.sh.custom->entries[0].folder=-1;
    strcpy(d.sh.custom->entries[0].path,"/Documents/Start Menu/Link.lnk");strcpy(d.sh.custom->entries[0].label,"Fixture");d.sh.custom_item=0;
    desk_menu_open(&d,SH_MENU_PROGRAMS,10,10);struct sh_menu *menu=&d.sh.menus[d.sh.levels-1];
    menu->count=1;menu->hot=0;menu->items[0]=(struct sh_item){.action=SH_ACT_SHELL_ITEM,.arg=0};
    expect_files_arg="--properties=/Documents/Start Menu/Link.lnk";
    desk_shell_key(&d,DU_KEY_LALT,1);key(&d,DU_KEY_ENTER);desk_shell_key(&d,DU_KEY_LALT,0);
    expect_files_arg=NULL;assert(deskprops_routed()==before);
    drop_all(&d);fake_reset();
    puts("PASS fx-deskprops desktop/resident: Files select authorized and routed, relative/special/foreign requests refused; open/explore/computer/bin preserved; standalone Properties/Find and system icon menus never emit FOLDER_WINDOW");
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    ciuki_intl_set_language("en");
    if (argc==2 && !strcmp(argv[1],"--power-capacity")) { test_power_capacity(); return 0; }
    /* fx-endsession: the end-of-session state machine alone (G3, the T23 rounds and fx-endsession). */
    if (argc==2 && !strcmp(argv[1],"--end-session")) { test_end_session(); test_t23_hang_close(); test_fx_endsession(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--program-icons")) { test_program_sidecar_icons(); return 0; }
#ifdef DESK_MAILBOX_TEST
    if (argc==3 && !strcmp(argv[1],"--mailbox-latency")) { test_mailbox_latency(argv[2]); return 0; }
#endif
    if(argc==10 && !strcmp(argv[1],"--native-child")) {
        FILE *f=fopen(argv[2],"wb");assert(f);char cwd[700];assert(getcwd(cwd,sizeof(cwd)));
        fprintf(f,"%s\n",cwd);for(int i=3;i<argc;i++)fprintf(f,"%s%s",i==3?"":"|",argv[i]);fputc('\n',f);assert(!fclose(f));return 0;
    }
    if(argc==2 && !strcmp(argv[1],"--native-cwd")){test_native_cwd_children();return 0;}
    if(argc==2 && !strcmp(argv[1],"--browser-reopen")){test_browser_saved_file_services();return 0;}

    if (argc==3 && !strcmp(argv[1],"--deskprops-wire")) { test_deskprops(argv[2]); return 0; }
    if (argc==2 && !strcmp(argv[1],"--deskprops")) { test_deskprops(NULL); return 0; }
    if (argc==2 && !strcmp(argv[1],"--files-computer")) { test_files_computer_launchers(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--music-midi")) { test_music_midi_launcher(); return 0; }
#ifndef DESK_FOOTPRINT_TEST
    if (argc==2 && !strcmp(argv[1],"--mail-send")) { test_mail_send_worker(); return 0; }   /* fx-gap61 axr3 */
#endif
    if (argc==2 && !strcmp(argv[1],"--lockspin")) { test_lockspin(); return 0; }   /* fx-lockspin */
    if (argc==2 && !strcmp(argv[1],"--picfreeze")) { test_picfreeze(); return 0; }   /* fx-picfreeze */
    if (argc==2 && !strcmp(argv[1],"--leasecompose")) { test_leasecompose(); return 0; }   /* fx-leasecompose */
#ifndef DESK_FOOTPRINT_TEST
    if (argc==2 && !strcmp(argv[1],"--deskspin")) { test_deskspin(); return 0; }   /* fx-deskspin */
#endif
    test_firstboot_activation();
    #ifndef DESK_FOOTPRINT_TEST
    test_captured_shortcut_properties();
    test_custom_launch_result();
    test_session_recovery_worker();
    #endif
    test_metadata_interaction_identity();
    test_initial_personal_programs();
    test_failed_settings_snapshot();
    test_settings_end_session();
    if (argc==2 && !strcmp(argv[1],"--g26c-path")) { test_g26c_path_queue();return 0; }
    if (argc==2 && !strcmp(argv[1],"--slow-media-panel")) { test_slow_media_panel(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--media-state-change")) { test_media_state_change(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--media-retry")) { test_media_retry(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--late-media")) { test_late_media(); return 0; }
#ifdef DESK_POLL_LEDGER_TEST
    if (argc==2 && !strcmp(argv[1],"--poll-handles")) { test_poll_handles(); return 0; }
#endif
#ifdef DESK_FOOTPRINT_TEST
    if (argc==3 && !strcmp(argv[1],"--deskstall2")) { test_deskstall2(argv[2]); return 0; }
    if (argc==3 && !strcmp(argv[1],"--turncost")) { test_turncost(argv[2]); return 0; }   /* fx-turncost */
    if (argc==3 && !strcmp(argv[1],"--wallpaper-boot")) { test_wallpaper_boot(argv[2]); return 0; }
    if (argc==3 && !strcmp(argv[1],"--theme-wallpaper")) { test_theme_wallpaper(argv[2]); return 0; }
    if (argc==3 && !strcmp(argv[1],"--theme-wallpaper-performance")) { test_theme_wallpaper_performance(argv[2]); return 0; }
    if (argc==3 && !strcmp(argv[1],"--memory-footprint")) { test_memory_footprint(argv[2]); return 0; }
    if (argc==2 && !strcmp(argv[1],"--event-latency")) { test_event_latency(); return 0; }
#else
    if (argc==2 && !strcmp(argv[1],"--autoplay-startup")) { test_autoplay_startup(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--slow-stick-folder")) { test_slow_stick_folder(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--launch-input")) { test_launch_input(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--launch-async")) { test_launch_async(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--areatest-launch")) { test_areatest_launch(); test_areafix_desktop(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--fglock-selftest-open")) { test_selftest_shell_open(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--areatest-shots")) { test_areatest_shots(); return 0; }   /* fx-areashots */
    if (argc==2 && !strcmp(argv[1],"--areatest-endtask")) { test_areatest_end_task_dialog(); return 0; }   /* fx-q3stab round 2 */
#endif
    test_network_service();
    test_clock_double_click();
    test_media_removal_service();
    test_music_mixer();
    test_feedback_wait();
    test_lockspin();
    test_picfreeze();   /* fx-picfreeze */
    static struct desktop d;
    fake_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    struct desk_program program={"demo","/System/tests/demo"};
    static struct launch_job regional_job;
    reg_defaults(&d.sh.cfg.regional,1);
    assert(!launch_prepare(&d,&program,&regional_job) && !strcmp(regional_job.env[0],"LANG=it_IT"));
    reg_defaults(&d.sh.cfg.regional,0);
    assert(!strcmp(regional_job.env[0],"LANG=it_IT")); /* queued spawn owns its environment snapshot */
    struct desk_program long_program;
    memset(&long_program,'a',sizeof(long_program));
    long_program.name[sizeof(long_program.name)-1]=0;long_program.path[sizeof(long_program.path)-1]=0;
    assert(launch_failed(&long_program,EIO,"channel-inherit")==-1 && errno==EIO);
    assert(strlen(launch_record)<=240 && strstr(launch_record,"... operation=channel-inherit"));
    fail_mapping=1; assert(launch_program(&d,&program)==-1 && errno==EBADF && !fake_live());
    assert(!strcmp(launch_record,"[launch] name=demo error=9 path=/System/tests/demo operation=channel-inherit"));
    fail_mapping=0; fail_spawn=1;
    assert(launch_program(&d,&program)==-1 && errno==ENOEXEC && !fake_live());
    assert(!strcmp(launch_record,"[launch] name=demo error=8 path=/System/tests/demo operation=spawn"));
    fail_spawn=0;
    d.shell_test=1; d.mouse_x=DESK_START_X+DESK_START_W/2; d.mouse_y=DESK_START_Y+DESK_START_H/2;   /* the Ciuki button in the top bar */
    assert(desk_shell_click(&d) && d.menu_open && d.shell_stage==1);
    desk_menu_close(&d);
    d.programs[0]=program; d.program_count=1; d.launch=launch_program;
    char run_demo[]="demo";
    int pid=run_command(&d,run_demo);
    assert(d.shell_stage==2 && d.shell_pid==(uint32_t)pid);
    assert(pid==100 && d.clients[0].pid==100 && d.children[0].pid==100 && fake_live()==1);
    assert(!strcmp(d.clients[0].application,"demo"));
    d.shell_pid=(unsigned)pid; d.shell_stage=2;
    message(&d,0,DESK_HELLO,4);
    fake_surface(22,240,160,0xabcdef);
    struct ciuki_message m;
    desk_message(&m,DESK_CREATE_WINDOW,20); m.data[0]=2; m.sender_pid=100;
    m.fd_count=1; m.fds[0]=22;
    desk_put32(m.data+4,240); desk_put32(m.data+8,160); desk_put32(m.data+12,4);
    memcpy(m.data+16,"Demo",4); desk_receive(&d,0,&m);
    assert(d.clients[0].window && d.shell_stage==3);
    /* The gate scenarios hold input for a launched program until its first frame (desktop.c scenario_hold). */
    assert(d.clients[0].awaiting_frame && scenario_hold(&d,d.clients[0].launched_ns));
    assert(!scenario_hold(&d,d.clients[0].launched_ns+GATE_HOLD_MAX_NS));
    d.clients[0].launch_feedback_remote=1;
    assert(!scenario_hold(&d,d.clients[0].launched_ns));
    /* A Win32-style pending frame does not stop real client key delivery. */
    desk_menu_close(&d);
    struct ciuki_input_event early={.type=CIUKI_INPUT_KEY,.code=0x1e,.value=1};
    unsigned sent_before=fake_sent;
    desk_input(&d,&early); early.value=0; desk_input(&d,&early); desk_flush(&d,0);
    int delivered=0;
    for (unsigned k=sent_before;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_KEY) delivered++;
    assert(delivered==2 && d.clients[0].awaiting_frame);
    d.clients[0].launch_feedback_remote=0;
    desk_message(&m,DESK_DAMAGE,20); m.data[0]=2; m.sender_pid=100; desk_put32(m.data+12,240); desk_put32(m.data+16,160);
    desk_receive(&d,0,&m); assert(!d.clients[0].awaiting_frame && !scenario_hold(&d,d.clients[0].launched_ns));
    /* f2-30: the A edges count whatever shell stage they arrive in (the 8042 may deliver them before the
     * close click); gate_report publishes them only at stage 6 (below). */
    struct ciuki_input_event a={.type=CIUKI_INPUT_KEY,.code=0x1e,.value=1};
    gate_keys=0; gate_input(&d,&a); a.value=0; gate_input(&d,&a); assert(gate_keys==2 && d.shell_stage==3);
    gate_keys=2; d.shell_keys=2; gate_report(&d,0,1,42,0,100); assert(strstr(captured_report," keys=0 "));
    gate_keys=0; d.shell_keys=0;
    desk_menu_close(&d);   /* as a menu launch does (shell.c activate): the menu drops over the demo's title now */
    assert(!d.menu_open && d.focus==0);
    struct ciuki_input_event e={.type=CIUKI_INPUT_BUTTON,.code=1,.value=1};
    d.mouse_x=70; d.mouse_y=60; desk_input(&d,&e); assert(d.drag==0);   /* G4: x 40 would be the caption icon, whose click opens the window menu */
    /* The gate geometry below specifies pixels, not accelerated mouse counts. */
    e.type=CIUKI_INPUT_MOTION; e.source=DESK_ACCESS_SOURCE; e.code=0; e.value=60; e.value2=60; desk_input(&d,&e);
    assert(d.shell_stage==4 && d.clients[0].frame.x==80 && d.clients[0].frame.y==DESK_TOPBAR+20+60);
    e.type=CIUKI_INPUT_BUTTON; e.source=0; e.code=1; e.value=e.value2=0; desk_input(&d,&e);
    struct desk_box close=desk_close_box(&d.clients[0]);
    d.mouse_x=close.x+4; d.mouse_y=close.y+4; e.value=1; desk_input(&d,&e);
    assert(d.shell_stage==5 && !d.children[0].close_ns && d.clients[0].closing && d.clients[0].window); /* G3: no deadline for v2 */
    desk_flush(&d,0);
    message(&d,0,DESK_CLOSE,4);
    assert(!fake_live() && d.shell_stage==5); /* EOF alone cannot qualify exit. */
    desk_child_exited(&d,101,0); assert(d.shell_stage==5);
    gate_keys=2; d.shell_keys=2; gate_report(&d,0,1,42,0,100);
    assert(strstr(captured_report," keys=0 motion=0 buttons=0"));
    desk_child_exited(&d,100,0); assert(d.shell_stage==6 && !d.children[0].pid);
    gate_keys=1; gate_report(&d,0,1,42,0,100);
    assert(strstr(captured_report," keys=0 motion=0 buttons=0"));
    gate_keys=2; gate_report(&d,0,1,42,0,100);
    assert(strstr(captured_report," keys=4 motion=0 buttons=0"));
    for (int i=0;i<DESK_CLIENTS;i++) d.children[i].pid=200+i;
    assert(launch_program(&d,&program)==-1 && errno==EAGAIN && !fake_live());
    fake_reset();

    /* f2-31: Files is a graphical program with its own menu label/icon. */
    assert(desk_program_graphical("files") && desk_program_graphical("demo") && !desk_program_graphical("hello"));
    assert(!strcmp(desk_program_label("files"),"Files") && !strcmp(desk_program_label("lua"),"lua"));
    desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    struct desk_program hello={"hello","/Programs/hello"}, files={"files","/Programs/files"};
    assert(launch_program(&d,&hello)>0 && !d.clients[0].program);
    drop_all(&d); fake_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    pid=launch_program(&d,&files); assert(pid>0 && d.clients[0].program==1);
    /* Files test mode: --test=files, ordered checkpoint PINGs, keys after exit. */
    drop_all(&d); fake_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    d.app_test=DESK_APP_FILES; expect_files_test=1;
    pid=launch_program(&d,&files); assert(pid>0);
    d.app_pid=(uint32_t)pid; d.shell_pid=(uint32_t)pid; d.shell_keys=2;
    message(&d,0,DESK_HELLO,4);
    for (unsigned serial=2; serial>0; serial--) {          /* out of order: ignored */
        desk_message(&m,DESK_PING,8); m.data[0]=2; m.sender_pid=(uint32_t)pid; desk_put32(m.data+4,DESK_FILES_CHECKPOINT+serial);
        desk_receive(&d,0,&m);
    }
    assert(d.app_checkpoint==1);
    for (unsigned serial=2; serial<=6; serial++) {
        desk_message(&m,DESK_PING,8); m.data[0]=2; m.sender_pid=(uint32_t)pid; desk_put32(m.data+4,DESK_FILES_CHECKPOINT+serial);
        desk_receive(&d,0,&m);
    }
    assert(d.app_checkpoint==DESK_FILES_CHECKPOINTS);
    gate_keys=2; d.app_reported=5; gate_report(&d,0,1,42,0,100);
    assert(strstr(captured_report," keys=0 ") && strstr(captured_report," files=1 checkpoint=5"));
    desk_child_exited(&d,(uint32_t)pid,1); assert(!d.app_done);
    d.children[0].pid=(uint32_t)pid; desk_child_exited(&d,(uint32_t)pid,0); assert(d.app_done);
    gate_report(&d,0,1,42,0,100); assert(strstr(captured_report," keys=4 "));
    drop_all(&d); fake_reset();
    puts("PASS production launcher: explicit channel-only inheritance/group, CLOEXEC/spawn rollback, PID binding, menu/drag/close/reap evidence, capacity, Files launch/checkpoints");
    /* The Run dialog strips the complete Programs prefix before menu lookup. */
    desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    d.programs[0]=(struct desk_program){"tcc","/Programs/tcc"}; d.programs[1]=(struct desk_program){"terminal","/Programs/terminal"};   /* fx-areafix1: Tiny C Compiler opens in the Terminal */
    d.program_count=2; d.launch=launch_program;
    char command[]="/Programs/tcc";
    assert(run_command(&d,command)>0 && !strcmp(areatest_argv[0],"terminal") && !strcmp(areatest_argv[2],"--keep-open") && !strcmp(areatest_argv[3],"--run=tcc"));
    drop_all(&d); fake_reset();
    {
        int saved_errno=errno;
        errno=0;assert(win32_lease(&d,42,1,320,200,8,1)==-ENOSYS);
        errno=EACCES;assert(win32_lease(&d,42,1,320,200,8,1)==-ENOSYS);
        errno=saved_errno;
        puts("PASS presenter query: initialized version/size, negative status preserved independently of errno");
    }
    test_task_protocol();
    test_display_settings();
    test_tasks_scenario();
    test_launch_protocol();
    test_note_scenario();
    test_cd_player_menu();
    test_games_menu();
    test_help_launch();
    test_menu_icons(); test_g8_open_with_record(); test_g9_run(); test_fx_pif_desktop(); test_history_bounds();
    test_hwreport_menu();
    test_netsurf_record();
    test_findnet_routes();
    test_launch_timing();
    test_wallpaper_startup();
    test_shutdown_sequence();
    test_display_start();
    test_display_safe();
    test_display_restart();
    test_end_session();
    test_dos_mode_session();
    test_dos_placement();
    test_t23_hang_close();
    test_fx_endsession();   /* fx-endsession */
    test_end_task_modal_owner();
    test_close_run_focus();
    test_endtask_lifetime();   /* fx-endtask */
#ifndef DESK_FOOTPRINT_TEST
    test_t23logs_end_task_focus();   /* fx-t23logs */
    test_areatest_end_task_dialog();   /* fx-q3stab round 2 */
#endif
    test_thread_capacity(); /* last: it leaves the launcher worker started */
    return 0;
}

/* fx-dispmode made display_poll reachable from these harnesses; the startup
 * fixture never changes layout, so no lease or surface is ever needed. */
__attribute__((weak)) int ciuki_display_info(int fd, struct ciuki_framebuffer_info *i)
{ if (display_info_hook) return display_info_hook(fd,i); (void)fd; (void)i; return -ENOSYS; }
__attribute__((weak)) int ciuki_surface_create(uint32_t w, uint32_t h, uint32_t format)
{ if (surface_create_hook) return surface_create_hook(w,h,format); (void)w; (void)h; (void)format; return -ENOSYS; }
int ciuki_display_query(struct ciuki_display_info *i)
{
    assert(i->version==CIUKI_DISPLAY_VERSION && i->size==sizeof(*i));
    if (!startup_display_enabled) return -ENOSYS;
    startup_display_queries++;
    *i=startup_display_info; return 0;
}
/* No recovery provider is installed in this startup/launcher fixture. */
int ciuki_display_recovery_query(struct ciuki_display_recovery *r) { (void)r; return -ENOSYS; }
int ciuki_display_recovery_retry(struct ciuki_display_recovery *r) { (void)r; return -ENOSYS; }
int ciuki_display_language(unsigned language) { (void)language; return -ENOSYS; }   /* fx-chromerec Part 10 */
int ciuki_display_set_refresh(uint16_t id,uint32_t rate) { (void)rate;return ciuki_display_set(id); }
int ciuki_display_set(uint16_t id)
{
    if (!startup_display_enabled) return -EPERM;
    startup_display_last_mode=id; startup_display_sets++; return startup_display_error;
}

/* The native fixture exercises the real wizard; this scheduler fixture
 * checks that the potentially blocking call occurs only after activation. */
int desk_firstboot(struct desktop *d)
{ assert(!d->logon_session||!firstboot_suspended);firstboot_calls++;return 0; }
