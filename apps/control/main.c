#include <ciuki/recovery.h>
/* SPDX-License-Identifier: MIT
 * /Programs/control: CiukiOS Control Panel. Usage: control [--channel-fd=N] [--panel=NAME]
 * NAME: home, display, mouse, keyboard, sounds, datetime, system, devices, drivers, network, power, adapter, access,
 * modems, telephony (fx-tapi: these two start /System/Win32/telephon.exe instead of a page), pccard (fx-cardbus). */
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <poll.h>
#include "control.h"
#include "internet_storage.h"
#include "../files/operations.h"
#include "../desktop/win32_adapter.h"
#include "programs.h"
#include "decoder.h"
#include "job.h"
#include "display_status.h"
#include "fonts_service.h"
#include "printing.h"
#include "../libprint/netprint_netware.h"   /* fx-pointprint round c26: Change Other Passwords for NetWare */
#include <ciuki/runtime.h>
#include "../desktop/users_worker.h"
#include "../desktop/profile.h"
#include "../desktop/personal_dir.h"
#include "panel_geometry.h"
#include <ciuki/channel.h>
#include "../../sdk/sysroot-overlay/include/ciuki/dosvm.h"
#ifdef __i386__
#include <ciuki/raw.h>
#endif
#include "../desktop/sound_storage.h"
#include "../desktop/settings_io.h"
#include "settings_transaction.h"
#include <ciuki/audio.h>
#include <ciuki/proc.h>
#include "../../sdk/sysroot-overlay/include/ciuki/registry.h" /* fx-accuninst: Programs root */
#include "../../sdk/libreg/transport.h"
#include "../../sdk/private/registry_protocol.h"
#include "../desktop/welcome_policy.h"   /* fx-bc-ux1: registered owner keys */
#include <ciuki/devices.h>
#include <ciuki/net.h>
#include <ciuki/power.h>
#include <ciuki/timezone.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <pthread.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#ifndef __i386__
#pragma weak ciuki_dialup_control
#pragma weak ciuki_notify   /* fx-notify: libdeskui; absent in host fixtures */
#pragma weak ciuki_win32_shell_launch_wait
#pragma weak cp_mm_catalog
#endif
#include "l10n.h"
#include "network_io.inc"
#include "../dosbox/port_settings.h"

enum { CP_SETTINGS_NONE, CP_SETTINGS_APPLET, CP_SETTINGS_REMOVAL };
struct cp_main { unsigned icon_generation; /* fx-exeicons: du_file_icons_generation() shown */ struct users_worker users_worker; char settings_temp[160]; struct cp_network_worker network_worker; struct cp_app app; struct du_ui ui; struct du_window window; struct cfg_writer writer;
    int settings_profile_seen;
    int pack_cancel;   /* fx-ndis round 14: the installer UI's Cancel (atomic) */
    struct cp_settings_guard settings_guard, power_guard;
    struct cp_display_status display_status;
    struct cp_job mm_job;
    char mm_path[260];
    struct cp_mm_view mm_result;
    struct cp_job sf_job;
    struct cp_sf_request sf_request;
    struct cp_sf_view sf_result;
    struct cp_job np_job;
    struct ciuki_network_admin2 np_request;
    struct cp_np_result np_result;
    struct cp_job nw_job;   /* fx-pointprint round c26: one NetWare password change at a time */
    struct cp_nw_password_request nw_request;
    struct cp_nw_password_result nw_result;
    struct cp_job dun_job;
    struct cp_dun_request dun_request;
    struct cp_dun_view dun_result;
    struct cp_job provider_job;
    struct cp_provider_request provider_request;
    struct cp_provider_view provider_result;
    struct cp_job cert_job;
    struct cp_cert_request cert_request;
    struct cp_cert_view cert_result;
    int writer_started, reload_pending, hwid_loaded, usb_hwid_loaded; char *hwid_pci, *hwid_usb; uint32_t portrait[256 * 256]; uint32_t install_serial, serial, display_serial, audio_serial, engine_serial, master_serial, mixer_serial;
    unsigned settings_owner;
    char *settings_next; size_t settings_next_length;
    int remove_settings_done, remove_settings_error;
    struct ciuki_display_engine_info generic_engine;
    struct ciuki_accel_info engine; int engine_ok; uint64_t engine_next; const char *window_title;
    uint32_t joystick_serial, touchpad_serial;
    int touchpad_supported; uint64_t touchpad_next;
    struct cp_job codec_job;struct cpc_request codec_request;struct cpc_result codec_result;
    int codec_pid,codec_closing;
    struct cp_panel_print *printing;
    void (*panel_event)(struct du_ui *, const struct du_event *, void *);
    struct cp_job menu_job;
    struct cp_menu_result menu_result;
    struct sh_edit_request menu_edit;
    char menu_args[1024];
    struct cp_job game_job;
    struct cp_game_result game_result;
    int saved_w, saved_h;
    const char *disp_state, *disp_decode, *disp_wait;
    unsigned disp_done;
    struct cp_job assets; int assets_requested, assets_ready;
    /* fx-animfluid round 4: the deferred start (startup_poll) */
    int startup_begun, startup_recorded; uint64_t startup_init_ns, startup_first_ns;
    char wall_cache[CP_WALLPAPERS][CFG_PATH_MAX]; unsigned wall_count;
    char *pci_cache,*usb_cache; int portrait_ready;
    struct cp_job setup_job; struct cp_setup_result setup_next;
    const char *setup_root; /* private host fixture prefix; NULL in production */
    struct ciuki_settings *setup_cfg; int setup_saved;
    char setup_id[32], setup_cd[32]; int setup_action; unsigned setup_progress;
    struct cp_job defaults_job; struct cp_defaults_view defaults_result; int defaults_selected[CP_DEFAULT_KINDS],defaults_apply; /* cpaudit */
    struct cp_job program_scan; int programs_requested,programs_ready,program_count,next_program_count;
    volatile int program_cancel; /* cpaudit: set when the panel closes; the scan ends at the next entry */
    uint64_t program_scan_started; unsigned program_scan_ms,program_registry_reads;
    struct desk_uninstall_entry program_cache[CP_PROGRAM_MAX], *program_next;
    struct desk_uninstall_entry program_after,program_focus,next_program_after;
    unsigned program_has_after,program_has_focus,next_program_has_after,program_navigation;
    uint32_t program_digest; /* fx-accuninst: last inventory listed on the serial log */
    int program_dos_state,next_dos_state; /* fx-accuninst G1: DOS Box programs listed, or -errno */
    int program_registry_state,next_registry_state; /* fx-sshchk: Uninstall registry answer, 0 or -errno */
    /* fx-accuninst G9: one removal at a time on its own worker. */
    struct cp_job registration_job;char registration_path[260];int registration_result;
    struct cp_job remove_job; struct desk_uninstall_entry remove_entry; int remove_result;
    unsigned remove_phase; /* 1 deleting/loading, 2 settings, 3 durable commit, 4 waiting for applet saves */
    struct cp_program_cleanup *remove_cleanup;
    pthread_mutex_t completion_lock;
    /* sec-user-04: User Accounts worker (accounts_client.c over the
     * ACCOUNTS link); the request copy holds secrets only while it runs. */
    struct cp_job accounts_job; struct cpa_request accounts_request; struct cpa_view accounts_view; int accounts_error;
    unsigned accounts_action; uint64_t accounts_started;   /* fx-uaccounts: the adoption's serial record */
    int completion[2];
    uint32_t applet_serial;
    uint64_t tick_next;
};

/* Optional in host-only panel harnesses; production links startup.c. */
__attribute__((weak)) int desk_startup_list_at(const char *folder,const char *registry,struct desk_startup_entry *out,unsigned cap)
{ (void)folder; (void)registry; (void)out; (void)cap; return -ENOSYS; }
__attribute__((weak)) int desk_startup_enable_at(const char *registry,const struct desk_startup_entry *entry,int enabled)
{ (void)registry; (void)entry; (void)enabled; return -ENOSYS; }
static int startup_list(void *ctx,struct desk_startup_entry *out,unsigned cap)
{ (void)ctx; return desk_startup_list_at(desk_startup_folder(),"/System/Registry",out,cap); }
static int startup_enable(void *ctx,const struct desk_startup_entry *entry,int enabled)
{ (void)ctx; return desk_startup_enable_at("/System/Registry",entry,enabled); }
static void programs_poll(struct cp_main *);
static void registration_poll(struct cp_main *);
static void removal_poll(struct cp_main *); /* fx-accuninst G9 */
static void notify_completion(void *);
#include "codecs_io.inc"
/* fx-tapi: Control Panel > Modems and Telephony are tapi32's own property
 * sheets (Windows 98 modem.cpl/telephon.cpl), run by the Win32 helper
 * /System/Win32/telephon.exe; a detached waiter reaps it. */
static void *telephony_wait(void *arg)
{
    int status; ciuki_pid_t pid=(ciuki_pid_t)(intptr_t)arg;
    while(waitpid(pid,&status,0)<0 && errno==EINTR) {}
    return NULL;
}
static int telephony_spawn(int modems,ciuki_pid_t *out)
{
    /* fx-areafix1 (LIFE): a native caller passes a Win32 child its whole
     * command line as argv[1] (src/kernel/proc/win32/personality.c copies
     * argv[1] as CommandLine; apps/accessories/com_bridge.c). The bare word
     * "modems" was the command line, telephon.exe skipped it as the program
     * name and Control Panel > Modems opened Dialing Properties (trial run
     * d040c98b, both checks showed "Dialing Properties"). */
    char *argv[]={"C:\\System\\Win32\\telephon.exe",modems ? "C:\\System\\Win32\\telephon.exe modems" : "C:\\System\\Win32\\telephon.exe telephony",NULL};extern char **environ;
    ciuki_pid_t pid=ciuki_spawn("/System/Win32/telephon.exe",argv,environ,NULL,0,0);
    if(pid<0)return -errno;
    *out=pid;return 0;
}
static int open_telephony(void *ctx,int modems)
{
    (void)ctx;ciuki_pid_t pid;int e=telephony_spawn(modems,&pid);
    if(e)return e;
    pthread_t thread;
    if(!pthread_create(&thread,NULL,telephony_wait,(void *)(intptr_t)pid))pthread_detach(thread);
    else telephony_wait((void *)(intptr_t)pid);
    return 0;
}
static void settings_poll(struct cp_main *);
static int settings_removal_snapshot(struct cp_main *,const char *,size_t,char *);
static int user_begin(void *ctx,const struct users_request *q)
{ struct cp_main *m=ctx; return users_begin(&m->users_worker,q,notify_completion,m); }
static int user_poll(void *ctx,struct users_view *v,int *e)
{ struct cp_main *m=ctx; return users_poll(&m->users_worker,v,e); }
/* --- sec-user-04: User Accounts over the SYSTEM account service. The link
 * (call-101 SERVICE_CONNECT to ACCOUNTS, server role ACCOUNT) and QUERY_SELF
 * carry this process's kernel credential; nothing here is an authority.
 * fx-uaccounts: this glue (link, QUERY_SELF, worker, completion and the
 * page's adoption in idle()) is compiled on every build. Its only system
 * seam is accounts_sys: the SDK binding (lgn_client_ciuki) on the target,
 * the kernel host harness in tests/host/security/control_panel_test.c,
 * which runs it against the production ACCOUNTS server. Host harnesses
 * that leave accounts_sys unset keep the G32 pages. --- */
#include "../logon/logon_proto.h"
#include <ciuki/security.h>
#ifdef __i386__
#include "../logon/sys_ciuki.h"
static const struct lgn_client_sys *accounts_sys=&lgn_client_ciuki;
#else
static const struct lgn_client_sys *accounts_sys;
#endif
static struct lgn_client accounts_link;
static void raw_log(const char *line);
static int accounts_call(void *ctx,uint32_t op,uint64_t generation,const void *body,size_t n,void *reply,size_t cap,size_t *used,int *status)
{
    (void)ctx;
    if (!accounts_sys) return -ENOSYS;
    if (!accounts_link.sys) lgn_client_init(&accounts_link,accounts_sys,CIUKI_SECURITY_SERVICE_ACCOUNTS,CIUKI_SECURITY_ROLE_ACCOUNT);
    return lgn_client_call(&accounts_link,op,generation,body,n,reply,cap,used,status,15000);
}
/* QUERY_SELF through the same seam (the SDK's ciuki_security_self makes the
 * identical call-101 request). */
static int accounts_self(void *ctx,uint32_t *uid,uint32_t groups[8],unsigned *count)
{
    (void)ctx;
    if (!accounts_sys) return -ENOSYS;
    struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_QUERY_SELF};
    struct ciuki_credential c; memset(&c,0,sizeof(c));
    int e=accounts_sys->security(accounts_sys->ctx,&a,NULL,0,&c,sizeof(c));
    if (e) return e<0 ? e : -EIO;
    *uid=c.uid; *count=c.group_count>8 ? 8 : c.group_count;
    for (unsigned i=0;i<*count;i++) groups[i]=c.groups[i];
    return 0;
}
/* A busy service's LIST is asked again after a sleep (wait with no fd). */
static void accounts_pause(void *ctx,unsigned ms)
{ (void)ctx; if (accounts_sys) (void)accounts_sys->wait(accounts_sys->ctx,-1,ms); }
static const struct cpa_transport accounts_transport={NULL,accounts_call,accounts_self,accounts_pause};
static void accounts_work(void *ctx)
{
    struct cp_main *m=ctx;
    m->accounts_error=cpa_execute(&accounts_transport,&m->accounts_request,&m->accounts_view);
    cpa_wipe(&m->accounts_request,sizeof(m->accounts_request));
}
static int accounts_begin(void *ctx,const struct cpa_request *q)
{
    struct cp_main *m=ctx;
    if (m->accounts_job.started) return -EBUSY;
    m->accounts_request=*q; m->accounts_action=q->action; m->accounts_started=du_now();
    int e=cp_job_start(&m->accounts_job,accounts_work,m,notify_completion,m);
    if (e) cpa_wipe(&m->accounts_request,sizeof(m->accounts_request));
    return e;
}
static int accounts_poll_io(void *ctx,struct cpa_view *v,int *e)
{
    struct cp_main *m=ctx;
    if (!cp_job_ready(&m->accounts_job)) return 0;
    cp_job_finish(&m->accounts_job); *v=m->accounts_view; *e=m->accounts_error;
    /* fx-uaccounts: one serial record per adopted request (no names or
     * secrets): what the page now shows and how long the service took. */
    static const char *const names[]={"read","create","delete","rename","type","password","picture","enable"};
    char line[160];
    snprintf(line,sizeof(line),"[control] accounts action=%s result=%d valid=%d accounts=%u self=%u admin=%d ms=%llu\n",
             m->accounts_action<8 ? names[m->accounts_action] : "?",m->accounts_error,v->valid,v->count,(unsigned)v->self_uid,
             v->self_admin,(unsigned long long)((du_now()-m->accounts_started)/1000000u));
    raw_log(line);
    return 1;
}
static void accounts_trace_io(void *ctx,const char *line) { (void)ctx; raw_log(line); }
static int self_admin(void *ctx)
{
    uint32_t uid=0,groups[8]; unsigned n=0;
    if (accounts_self(ctx,&uid,groups,&n)) return 0;   /* unknown: machine controls stay disabled */
    for (unsigned i=0;i<n;i++) if (groups[i]==CPA_GROUP_ADMINS && uid) return 1;
    return 0;
}
/* fx-uipolish: this start's Safe Mode bit (any live process may read the
 * recovery status, syscall 99 STATUS); User Accounts greys Turn off for the
 * CiukiAdministrator that Safe Mode keeps on. */
static int accounts_safe_mode(void *ctx)
{
    (void)ctx; struct ciuki_recovery_status status;
    return ciuki_recovery_status(&status) ? -1 : !!(status.boot_flags&CIUKI_BOOT_SAFE_MODE);
}
static void accounts_attach(struct cp_host *h)
{
    h->accounts_begin=accounts_begin; h->accounts_poll=accounts_poll_io; h->self_admin=self_admin; h->accounts_trace=accounts_trace_io;
    h->safe_mode=accounts_safe_mode;
}
/* fx-bc-pwst: sleep capabilities through libciuki, like read_power_status;
 * the host builds of this file install the hook unconditionally. */
static int power_capabilities(void *ctx) { (void)ctx;return ciuki_power(CIUKI_POWER_QUERY); }
#ifdef __i386__
/* sec-k08 (lead decision U4-6): the machine's power buttons, power.cfg. */
static int power_machine_load(void *ctx,char *text,size_t cap,size_t *n)
{ (void)ctx; int e=cfg_read_at(PP_MACHINE_FILE,text,cap,n); return e ? -e : 0; }
static int power_machine_save(void *ctx,const char *text,size_t n)
{ (void)ctx; return ciuki_system_setting_set(CIUKI_SYSTEM_SETTING_POWER,text,n) ? (errno ? -errno : -EIO) : 0; }
#endif
/* --- end sec-user-04 --- */
/* All applet jobs share one bounded notification channel. Queue saturation
 * already means readable; other send failures close the peer and wake HUP.
 * Serialize send/close so concurrent producers cannot use a recycled fd. */
static void notify_completion(void *ctx)
{
    struct cp_main *m=ctx;
    pthread_mutex_lock(&m->completion_lock);
    if (m->completion[1]>=0) {
        struct ciuki_message token={.length=4};
        int r;
        do r=ciuki_channel_send(m->completion[1],&token,DONTWAIT); while (r<0 && errno==EINTR);
        if (r<0 && errno!=EAGAIN) { close(m->completion[1]); m->completion[1]=-1; }
    }
    pthread_mutex_unlock(&m->completion_lock);
}
static int completion_start(struct cp_main *m)
{
    m->completion[0]=m->completion[1]=-1;
    int error=pthread_mutex_init(&m->completion_lock,NULL);
    if (error) { errno=error; return -1; }
    if (ciuki_channel_pair(m->completion)) { pthread_mutex_destroy(&m->completion_lock); return -1; }
    for (unsigned i=0;i<2;i++) (void)fcntl(m->completion[i],F_SETFD,FD_CLOEXEC);
    return 0;
}
/* Only after every producer is joined. */
static void completion_stop(struct cp_main *m)
{
    close(m->completion[0]);
    if (m->completion[1]>=0) close(m->completion[1]);
    pthread_mutex_destroy(&m->completion_lock);
}
/* The shared writer's desktop API uses trylock. An event consumer must read
 * its published result exactly once, without depending on a retry timer.
 * These critical sections never contain disk I/O. */
static int settings_busy(struct cp_main *m)
{
    if (!m->writer_started) return 0;
    pthread_mutex_lock(&m->writer.lock);
    int busy=m->writer.busy || m->writer.pending;
    pthread_mutex_unlock(&m->writer.lock);
    return busy || m->settings_owner!=CP_SETTINGS_NONE;
}
static int settings_result(struct cp_main *m, int *error)
{
    if (!m->writer_started) return 0;
    pthread_mutex_lock(&m->writer.lock);
    int ready=m->writer.completed && !m->writer.busy && !m->writer.pending;
    if (ready) { *error=m->writer.error; m->writer.completed=0; }
    pthread_mutex_unlock(&m->writer.lock);
    return ready;
}
/* Panel geometry is independent of desktop preferences and display rollback.
 * fx-settings-save: it is a per-user window placement (Windows keeps window
 * positions in HKCU), saved beside the user's desktop.cfg; the machine copy
 * an earlier release wrote in /system/settings is the default it starts from
 * (panel_geometry.h). */
static void panel_size(int *width, int *height)
{
    char user[256];
    cp_geometry_load(desk_personal_directory(user,sizeof(user)),CFG_DIR,width,height);
}
static void remember_size(struct cp_main *m)
{
    if (!m->window.resizable) return; /* property applets do not replace the browser geometry */
    int w=m->ui.canvas.width,h=m->ui.canvas.height;
    if (w==m->saved_w && h==m->saved_h) return;
    char user[256]; const char *folder=desk_personal_directory(user,sizeof(user));
    if (!cp_geometry_save(folder ? folder : CFG_DIR,w,h)) { m->saved_w=w; m->saved_h=h; }
}

static void settings_end(void *ctx)
{
    struct cp_main *m=ctx;
    cp_settings_guard_end(&m->power_guard); cp_settings_guard_end(&m->settings_guard);
}
static int settings_begin(void *ctx,int machine)
{
    struct cp_main *m=ctx;
    if(cp_settings_guard_begin(&m->settings_guard,profile_settings())) return -1;
    if(machine && cp_settings_guard_begin(&m->power_guard,PP_MACHINE_FILE)) { settings_end(m); return -1; }
    return 0;
}
static int load(void *ctx, char *text, size_t size, size_t *length)
{
    struct cp_main *m=ctx;
    /* The first applet in a freshly provisioned profile must see the same
     * Italian installation default as LOGON and the desktop. Keep this
     * read-only scratch separate from the account worker's live mailbox. */
    static struct users_worker snapshot;
    static struct user_profile profile;
    snprintf(profile.settings,sizeof(profile.settings),"%s",profile_settings());
    int error=users_settings_load(&snapshot,&profile);
    if(!error && !snapshot.settings_present && m->settings_profile_seen)error=-ENOENT;
    if (error) { errno=-error; return -1; }
    *length=cfg_format(&snapshot.settings,text,size);
    if(!*length) { errno=EFBIG;return -1; }
    if(snapshot.settings_present)m->settings_profile_seen=1;
    return 0;
}
static int save(void *ctx, const char *text, size_t length)
{
    struct cp_main *m=ctx;
    if (!m->writer_started) { errno=EIO; return -1; }
    if (m->settings_owner==CP_SETTINGS_REMOVAL) {
        /* Do not coalesce across owners: removal needs its own durable result.
         * Keep the applet's latest snapshot until that result is delivered. */
        char *next=malloc(CFG_TEXT_MAX);
        if (!next) { errno=ENOMEM; return -1; }
        int n=settings_removal_snapshot(m,text,length,next);
        if (n<=0) { free(next); return -1; }
        free(m->settings_next);m->settings_next=next;m->settings_next_length=(size_t)n;
        return 0;
    }
    int result=cfg_writer_submit(&m->writer,text,length);
    if (!result) m->settings_owner=CP_SETTINGS_APPLET;
    return result;
}
/* BOOT.CFG is a pre-existing bounded boot file. In-place replacement fits
 * its existing cluster and works with the native VFS's rename semantics. */
static int boot_load(void *ctx, char *text, size_t size, size_t *length)
{
    (void)ctx;
    int fd = open("/system/BOOT.CFG", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t n = 0; int ok = 1;
    while (n < size) {
        ssize_t got = read(fd, text + n, size - n);
        if (got < 0) { ok = 0; break; }
        if (!got) break;
        n += (size_t)got;
    }
    if (close(fd)) ok = 0;
    if (n >= size) ok = 0;
    if (ok) { text[n] = 0; *length = n; }
    return ok ? 0 : -1;
}
static int boot_write(int fd, const char *text, size_t length)
{
    size_t at = 0;
    while (at < length) {
        ssize_t n = pwrite(fd, text + at, length - at, (off_t)at);
        if (n <= 0) return -1;
        at += (size_t)n;
    }
    return ftruncate(fd, (off_t)length) || fsync(fd) ? -1 : 0;
}
static int boot_save(void *ctx, const char *text, size_t length)
{
    char previous[CP_BOOT_MAX]; size_t n = 0;
    if (length >= CP_BOOT_MAX || boot_load(ctx, previous, sizeof(previous), &n)) return -1;
    /* sec-sysvc: BOOT.CFG is a sealed boot input; an administrator saves it
     * through the SYSTEM boot-configuration service (it restores the old
     * text itself after a failed write). ENOSYS: an older kernel; ENODEV:
     * no managed system volume (Setup media), where the file is written. */
    if (!ciuki_boot_config_set(text, length)) return 0;
    if (errno != ENOSYS && errno != ENODEV) return -1;
    int fd = open("/system/BOOT.CFG", O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    int r = boot_write(fd, text, length);
    if (r) (void)boot_write(fd, previous, n); /* best effort after an I/O error */
    if (close(fd)) r = -1;
    return r;
}
#define CP_HW_FILE SYSTEM_HW_PATH
static int hw_load(void *ctx, char *text, size_t size, size_t *length)
{
    (void)ctx;
    int fd = open(CP_HW_FILE, O_RDONLY | O_CLOEXEC);
    char spelled[96]; /* fx-folderids: this session's SETTINGS folder */
    if (fd < 0 && errno == ENOENT) fd = open(ciuki_settings_path(CFG_DIR "/hwprofiles.cfg", spelled, sizeof(spelled)), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    size_t n = 0; int error = 0;
    while (n < size) {
        ssize_t got = read(fd, text + n, size - n);
        if (got < 0) { error = errno; break; }
        if (!got) break;
        n += (size_t)got;
    }
    if (close(fd) && !error) error = errno;
    if (!error && n >= size) error = EFBIG;
    if (error) return -error;
    text[n] = 0; *length = n;
    return 0;
}
/* sec-sysvc2: HWPROF.CFG, performance.cfg and accel-retry.cfg are sealed
 * boot inputs (the loader and the kernel read them at the next start). An
 * administrator saves them through the SYSTEM setting service (EPERM for
 * other accounts); ENOSYS (an older kernel) or ENODEV (no managed system
 * volume) keep the direct file write. 1: write the file yourself. */
static int setting_service(unsigned setting, const char *text, size_t length, int *error)
{
    *error = 0;
    if (!ciuki_system_setting_set(setting, text, length)) return 0;
    if (errno != ENOSYS && errno != ENODEV) { *error = -errno; return 0; }
    return 1;
}
/* Atomic replace: temporary file, fsync, rename (cfg_write_at). */
static int hw_save(void *ctx, const char *text, size_t length)
{
    (void)ctx; int e;
    if (!setting_service(CIUKI_SYSTEM_SETTING_HWPROFILES, text, length, &e)) return e;
    e = cfg_write_at(CP_HW_FILE, "/system/HWPROF.TMP", text, length); return e ? -e : 0;
}
static uint32_t boot_serial(void *ctx)
{
    (void)ctx; struct ciuki_recovery_status status;
    return ciuki_recovery_status(&status) ? 0 : status.boots;
}
static int pager_status(void *ctx, struct ciuki_pager_status *out)
{
    (void)ctx;
    int fd=open("/dev/media",O_RDONLY); if (fd<0) return -errno;
    *out=(struct ciuki_pager_status){.version=CIUKI_PAGER_STATUS_VERSION,.size=sizeof(*out)};
    int e=ciuki_devctl(fd,MEDIA_GET_PAGER,out,sizeof(*out)) ? -errno : 0;
    close(fd); return e;
}
static int perf_load(void *ctx, struct system_perf *out)
{
    (void)ctx;
    char spelled[96]; /* fx-folderids */
    FILE *f = fopen(ciuki_settings_path(SYSTEM_PERF_PATH, spelled, sizeof(spelled)), "rb");
    if (!f) return -errno;
    char text[512]; size_t n = fread(text, 1, sizeof(text), f);
    int e = ferror(f) || n == sizeof(text) ? -EIO : 0;
    fclose(f);
    if (!e && !system_perf_parse(out, text, n)) e = -EINVAL;
    return e;
}
static int perf_save(void *ctx, const struct system_perf *p)
{
    (void)ctx;
    if (!system_perf_valid(p)) return -EINVAL;
    if (p->vm==1) {
        int fd=open("/dev/media",O_RDONLY|O_CLOEXEC);if(fd<0)return -errno;
        struct ciuki_media_state state={.version=CIUKI_MEDIA_VERSION,.size=sizeof(state)};
        int error=ciuki_devctl(fd,MEDIA_GET_STATE,&state,sizeof(state)) ? -errno : 0;
        if(!error && (state.type[p->swap_drive]!=CIUKI_MEDIA_NONE || (state.removable_mask&(1u<<p->swap_drive))))error=-EINVAL;
        struct ciuki_media_space space={.version=CIUKI_MEDIA_VERSION,.size=sizeof(space),.drive=p->swap_drive};
        if(!error && ciuki_devctl(fd,MEDIA_GET_SPACE,&space,sizeof(space)))error=-errno;
        close(fd);if(error)return error;
        if((uint64_t)space.total_clusters*space.cluster_bytes<((uint64_t)p->min_kib<<10))return -ENOSPC;
    }
    char text[256];
    int n = snprintf(text, sizeof(text), "version=1\nrole=%u\nread_ahead=%u\ngraphics=%u\nvm=%u\nmin_kib=%u\nmax_kib=%u\nswap_drive=%u\ndisable_write_behind=%u\nremovable_write_behind=%u\n",
        p->role, p->read_ahead, p->graphics, p->vm, p->min_kib, p->max_kib, p->swap_drive,
        p->disable_write_behind, p->removable_write_behind);
    int e;
    if (!setting_service(CIUKI_SYSTEM_SETTING_PERFORMANCE, text, (size_t)n, &e)) return e; /* sec-sysvc2 */
    char target[96], temporary[96]; /* fx-folderids */
    e = cfg_write_at(ciuki_settings_path(SYSTEM_PERF_PATH, target, sizeof(target)),
                     ciuki_settings_path(CFG_DIR "/performance.tmp", temporary, sizeof(temporary)), text, (size_t)n);
    return e ? -e : 0;
}
static int memory_query(void *ctx, uint64_t *total_k, uint64_t *free_k)
{
    (void)ctx;
    static uint8_t buffer[CIUKI_PROC_LIST_MIN + CIUKI_PROCESS_MAX * sizeof(struct ciuki_proc_record)];
    if (ciuki_proc_list(buffer, sizeof(buffer)) <= 0) return -EIO;
    struct ciuki_proc_system sys; memcpy(&sys, buffer, sizeof(sys));
    if (sys.version != CIUKI_PROC_VERSION) return -EIO;
    *total_k = (uint64_t)sys.usable_pages * 4u; *free_k = (uint64_t)sys.free_pages * 4u;
    return 0;
}
static int driver_catalog(void *ctx, struct aw_model *out, unsigned capacity)
{
    (void)ctx;
    struct dp_entry *e = calloc(AW_CATALOG_MAX, sizeof(*e));
    if (!e) return -ENOMEM;
    int n = dp_catalog(NDP_ROOT, e, AW_CATALOG_MAX), kept = 0;
    for (int i = 0; i < n && (unsigned)kept < capacity; i++) {
        size_t len = strlen(e[i].service); int ok = len > 0 && len < sizeof(out->driver);
        for (size_t k = 0; ok && k < len; k++) if ((unsigned char)e[i].service[k] <= ' ' || e[i].service[k] == '=' || (unsigned char)e[i].service[k] > 126) ok = 0;
        if (!ok) continue;
        memset(&out[kept], 0, sizeof(out[kept]));
        out[kept].class_id = CIUKI_DEVICE_NETWORK;
        snprintf(out[kept].name, sizeof(out[kept].name), "%s", e[i].name);
        snprintf(out[kept].driver, sizeof(out[kept].driver), "%s", e[i].service);
        kept++;
    }
    free(e);
    return n < 0 ? n : kept;
}
static int isa_resources(void *ctx,struct ciuki_isa_resources *r)
{ (void)ctx;return ciuki_isa_resources(r)<0?-errno:0; }
static int devices(void *ctx, struct ciuki_devices_info *out) { (void)ctx; return ciuki_devices(out); }
static int pccard(void *ctx, struct ciuki_pccard_control *c) { (void)ctx; return ciuki_pccard(c) ? -errno : 0; }
/* fx-cardbus round 2: Global Settings. The machine's pccard.cfg (SETTINGS folder, beside watchdog.cfg) is
 * written through SYSTEM SETTING 13 (administrators) and read back for a choice that waits for the restart. */
static int pccard_setting(void *ctx, const char *text, size_t length)
{ (void)ctx; return ciuki_system_setting_set(CIUKI_SYSTEM_SETTING_PCCARD, text, length) ? (errno ? -errno : -EIO) : 0; }
static int pccard_config(void *ctx, char *text, size_t cap)
{
    (void)ctx;
    char spelled[96];
    int fd = open(ciuki_settings_path(CFG_DIR "/" SYSTEM_PCCARD_FILE, spelled, sizeof(spelled)), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    size_t used = 0;
    while (used < cap) {
        ssize_t n = read(fd, text + used, cap - used);
        if (n < 0) { int e = errno; close(fd); return -e; }
        if (!n) break;
        used += (size_t)n;
    }
    close(fd);
    return (int)used;
}
static int firmware(void *ctx, struct ciuki_firmware_page *out) { (void)ctx; return ciuki_firmware_inventory(out); }
static int pack_scan(void *ctx,const char *root,char names[][192],unsigned capacity)
{ (void)ctx; return dp_scan(root,names,capacity); }
static int pack_details(void *ctx,const struct ndp_device *d,struct ndp_manifest *out)
{ (void)ctx;return dp_details(d,NDP_ROOT,out,DP_MANIFEST_CAPACITY); }   /* out: Device Manager's plan record */
static int pack_service_deleted(void *ctx,const struct ndp_device *d,char by[64])
{ (void)ctx;return dp_service_deleted(d,NDP_ROOT,by); }
static int pack_control(void *ctx,const struct ciuki_device_record *d,int enabled)
{
    (void)ctx;char service[64];
    struct ndp_device device={d->bus,d->slot,d->function,d->vendor,d->device,d->sub_vendor,d->sub_device,d->revision};
    int e=dp_installed_service(&device,NDP_ROOT,service);
    if(!e && strncmp(service,d->driver,sizeof(service))) e=-ENODEV; /* native owner keeps its path */
    if(e) return e==-ENOENT?-ENODEV:e;
    struct ciuki_driver_control q={.version=CIUKI_DRIVER_CONTROL_VERSION,.size=sizeof(q),
        .action=enabled?CIUKI_DRIVER_BIND_DEVICE:CIUKI_DRIVER_UNBIND_DEVICE,.device_id=d->id};
    if(ciuki_driver_control(&q)) return -errno;
    return q.status==CIUKI_DRIVER_REQ_DONE?q.result:-EINPROGRESS;
}
static int network_adapter_name(void *ctx,const struct ciuki_net_control *n,char *out,size_t cap)
{
    (void)ctx;struct ciuki_devices_info *info=calloc(1,sizeof(*info));if(!info) return -ENOMEM;
    info->version=CIUKI_DEVICES_VERSION;info->size=sizeof(*info);int found=-ENOENT;
    if(!ciuki_devices(info) && cp_snapshot_valid(info)) for(unsigned i=0;i<info->count;i++) {
        const struct ciuki_device_record *d=&info->devices[i];
        if(d->class_id==CIUKI_DEVICE_NETWORK && d->vendor==n->pci_vendor && d->device==n->pci_device && d->generation==n->generation) {
            snprintf(out,cap,"%s",d->name);found=0;break;
        }
    }
    free(info);return found;
}
static int pack_query(const struct ndp_device *d,const struct ndp_manifest *m,struct ciuki_driver_pack_query *q)
{
    memset(q,0,sizeof(*q)); q->version=CIUKI_DRIVER_PACK_VERSION; q->size=sizeof(*q);
    q->bus=d->bus; q->slot=d->slot; q->function=d->function; q->vendor=d->vendor; q->device=d->device;
    q->sub_vendor=d->sub_vendor; q->sub_device=d->sub_device; q->revision=d->revision;
    if(m) { memcpy(q->binary_hash,m->files[m->binary].hash,32); memcpy(q->package_seal,m->seal,32); }
    int fd=open("/dev/net",O_RDONLY|O_CLOEXEC); if(fd<0) return -errno;
    int r=ciuki_devctl(fd,NET_QUERY_DRIVER_PACK,q,sizeof(*q));
    if(close(fd) && !r) r=-errno;
    return r;
}
static int pack_preview(void *ctx,struct dp_plan *plan,const char *root,const char *inf,const struct ndp_device *d,
                        const char *disk,unsigned flags,char reason[160])
{
    (void)ctx; int r;
    if(ndp_device_nonpci(d)) {
        struct ciuki_isa_device *row=calloc(1,sizeof(*row));if(!row) return -ENOMEM;
        r=-ENODEV;
        for(unsigned i=0;;i++) {
            *row=(struct ciuki_isa_device){.version=CIUKI_ISA_DEVICE_VERSION,.size=sizeof(*row),.index=i};
            if(ciuki_isa_device(row) || i>=row->total) break;
            const struct ciuki_device_record *v=&row->device;
            struct ndp_device key={v->bus,v->slot,v->function,v->vendor,v->device,v->sub_vendor,v->sub_device,v->revision};
            if(memcmp(&key,d,sizeof(key))) continue;
            r=dp_preview_child_media(plan,root,inf,d,row->hardware_ids,row->compatible_ids,disk,flags,reason);break;
        }
        free(row);
    } else r=dp_preview_media(plan,root,inf,d,disk,flags,reason);
    if(r) return r;
    struct ndp_manifest *m=&plan->manifest; struct ciuki_driver_pack_query q;
    m->enabled=1; snprintf(m->reason,sizeof(m->reason),"%s",NDP_QUALIFIED); ndp_seal(m);
    if(pack_query(d,m,&q) || !q.qualified) { m->enabled=0; snprintf(m->reason,sizeof(m->reason),"%s",NDP_DISABLED); ndp_seal(m); }
    snprintf(reason,160,"%s",m->reason); return 0;
}
/* fx-ndis round 27: the preview of a child's Net INF (the qualification as
 * pack_preview's), and the bus children query. */
static int pack_preview_child(void *ctx,struct dp_plan *plan,const char *root,const char *inf,const struct ndp_device *d,
                              const char *hardware,const char *compatible,const char *disk,unsigned flags,char reason[160])
{
    (void)ctx; int r=dp_preview_child_media(plan,root,inf,d,hardware,compatible,disk,flags,reason); if(r) return r;
    struct ndp_manifest *m=&plan->manifest; struct ciuki_driver_pack_query q;
    m->enabled=1; snprintf(m->reason,sizeof(m->reason),"%s",NDP_QUALIFIED); ndp_seal(m);
    if(pack_query(d,m,&q) || !q.qualified) { m->enabled=0; snprintf(m->reason,sizeof(m->reason),"%s",NDP_DISABLED); ndp_seal(m); }
    snprintf(reason,160,"%s",m->reason); return 0;
}
static int pack_root_models(void *ctx,const char *root,const char *inf,struct dp_root_model **out,char reason[160])
{ (void)ctx;return dp_folder_root_models(root,inf,out,reason); }
static int pack_preview_root(void *ctx,struct dp_plan *plan,const char *root,const char *inf,const struct dp_root_model *model,
                             const char *disk,unsigned flags,char reason[160])
{
    (void)ctx;
    /* Reserve the first unused ROOT\NET instance against both the sealed
     * store and this boot's devnodes (including a removed but pinned node). */
    unsigned char *used=calloc(10000,1);if(!used) return -ENOMEM;
    struct ndp_manifest **all=NULL;int n=dp_installed_all(NDP_ROOT,&all);
    if(n<0) { free(used);return n; }
    for(int i=0;i<n;i++) {
        const struct ndp_device *d=&all[i]->device;
        if(ndp_device_nonpci(d) && d->slot==CIUKI_ISA_ORIGIN_ROOT && d->function<10000) used[d->function]=1;
        free(all[i]);
    }
    free(all);
    struct ciuki_isa_device *row=calloc(1,sizeof(*row));if(!row) { free(used);return -ENOMEM; }
    int result=0;
    for(unsigned i=0;;i++) {
        *row=(struct ciuki_isa_device){.version=CIUKI_ISA_DEVICE_VERSION,.size=sizeof(*row),.index=i};
        if(ciuki_isa_device(row)) { result=-errno;break; }
        if(i>=row->total) break;
        if(row->origin==CIUKI_ISA_ORIGIN_ROOT && row->device.function<10000) used[row->device.function]=1;
    }
    free(row);unsigned instance=0;while(instance<10000 && used[instance]) instance++;free(used);
    if(result) return result;
    if(instance==10000) { snprintf(reason,160,"%s",_("No legacy adapter instance is available."));return -ENOSPC; }
    result=dp_preview_root_media(plan,root,inf,instance,model,disk,flags,reason);
    if(result) return result;
    struct ndp_manifest *m=&plan->manifest;struct ciuki_driver_pack_query q;
    m->enabled=1;snprintf(m->reason,sizeof(m->reason),"%s",NDP_QUALIFIED);ndp_seal(m);
    if(pack_query(&m->device,m,&q) || !q.qualified) { m->enabled=0;snprintf(m->reason,sizeof(m->reason),"%s",NDP_DISABLED);ndp_seal(m); }
    snprintf(reason,160,"%s",m->reason);return 0;
}
static int device_children(void *ctx,struct ciuki_device_children *q) { (void)ctx; return ciuki_device_children(q)?-errno:0; }
static int device_children_page(void *ctx,struct ciuki_device_children_page *q) { (void)ctx; return ciuki_device_children_page(q)?-errno:0; }
static int pack_present(const struct ndp_device *d)
{
    struct ciuki_devices_info *info=calloc(1,sizeof(*info)); if(!info) return 0;
    info->version=CIUKI_DEVICES_VERSION; info->size=sizeof(*info); int found=0;
    if(!ciuki_devices(info) && cp_snapshot_valid(info)) for(unsigned i=0;i<info->count;i++) {
        const struct ciuki_device_record *r=&info->devices[i];
        struct ndp_device actual={r->bus,r->slot,r->function,r->vendor,r->device,r->sub_vendor,r->sub_device,r->revision};
        /* fx-ndis round 27: a bus package's function is a System device. */
        if((r->bus_type==CIUKI_BUS_PCI || r->bus==NDP_DEVICE_NONPCI) && (r->class_id==CIUKI_DEVICE_NETWORK || r->class_id==CIUKI_DEVICE_SYSTEM) &&
           r->state!=CIUKI_DEVICE_QUARANTINED && r->state!=CIUKI_DEVICE_ABSENT && !memcmp(&actual,d,sizeof(*d))) found=1;
    }
    free(info); return found;
}
/* sec-sysvc: the driver store is sealed (K-Q4); the SYSTEM driver-pack
 * service installs and removes packages after an administrator check, reads
 * the package folder as this user and verifies every byte it writes. */
static int pack_rpc_reply(struct reg_remote *remote,unsigned op,uint32_t total,uint32_t offset,
                          const void *data,uint32_t bytes,uint8_t *message,uint8_t reply[64])
{
    memset(message,0,32);rb_put32(message,1);rb_put32(message+4,total);rb_put32(message+8,offset);rb_put32(message+12,bytes);
    if(bytes) memcpy(message+32,data,bytes);
    size_t used=0;
    if(reg_registry_rpc(remote,op,message,32+bytes,reply,64,&used)) return -errno;
    return used==64 && rb_get32(reply)==1?0:-EIO;
}
static int pack_rpc(struct reg_remote *remote,unsigned op,uint32_t total,uint32_t offset,
                    const void *data,uint32_t bytes,uint8_t *message)
{ uint8_t reply[64];return pack_rpc_reply(remote,op,total,offset,data,bytes,message,reply); }
/* One staged upload then op on the same link (the broker binds a capture
 * and its EXECUTE to that link); ABORT drops a half-sent upload. */
struct pack_link { struct reg_remote remote;const uint8_t *input;uint32_t total;uint8_t *message;const int *cancel;
                   /* fx-ndis round 33 (agent D, lead decision 5): the other
                    * component whose notify object wrote settings (CAPTURE_END),
                    * and the companion package EXECUTE carries with this one. */
                   uint8_t foreign[16];int foreign_set;struct dp_plan *companion;const struct ndp_manifest *initiator; };
static int pack_upload(struct pack_link *l,unsigned op,uint8_t reply[64])
{
    int e=pack_rpc(&l->remote,RB_NDP_BEGIN,l->total,0,NULL,0,l->message),begun=!e;
    for(uint32_t at=0;!e && at<l->total;) {
        uint32_t take=l->total-at;if(take>RB_BODY_MAX-32) take=RB_BODY_MAX-32;
        e=pack_rpc(&l->remote,RB_NDP_PART,l->total,at,l->input+at,take,l->message);at+=take;
    }
    if(!e) e=pack_rpc_reply(&l->remote,op,l->total,0,NULL,0,l->message,reply);
    if(e && begun) (void)pack_rpc(&l->remote,RB_NDP_ABORT,l->total,0,NULL,0,l->message);
    return e;
}
/* fx-ndis round 13: the production seam of dp_coinstall (driver_pack_coinst.c). */
static int coinst_request(void *ctx,unsigned op,int upload,uint8_t reply[64])
{
    struct pack_link *l=ctx;
    return upload?pack_upload(l,op,reply):pack_rpc_reply(&l->remote,op,0,0,NULL,0,l->message,reply);
}
static int coinst_extract(void *ctx,const struct dp_plan *plan,unsigned file,const char *root,const char *dir,const char *name)
{ (void)ctx;return dp_extract_verified(plan,file,root,dir,name); }
static int coinst_make_dir(void *ctx,const char *dir) { (void)ctx;return mkdir(dir,0700)?-errno:0; }
static int coinst_remove(void *ctx,const char *path,int directory) { (void)ctx;return (directory?rmdir(path):unlink(path))?-errno:0; }
static int coinst_spawn(void *ctx,const char *command,intptr_t *child)
{
    /* A native caller passes a Win32 child its whole command line as argv[1]
     * (src/kernel/proc/win32/personality.c; telephony_spawn above). */
    (void)ctx;char *argv[]={"C:\\System\\Win32\\ndhelper.exe",(char *)command,NULL};extern char **environ;
    ciuki_pid_t pid=ciuki_spawn("/System/Win32/ndhelper.exe",argv,environ,NULL,0,0);
    if(pid<0) return -errno;
    *child=(intptr_t)pid;return 0;
}
/* Round 14 (lead decision 2): no deadline; the installer UI's Cancel
 * (pack_cancel) is checked every 50 ms while the helper runs. */
static int coinst_wait(void *ctx,intptr_t child,int cancellable,int *status)
{
    struct pack_link *l=ctx;
    for(;;) {
        if(cancellable && l->cancel && __atomic_load_n(l->cancel,__ATOMIC_ACQUIRE)) return -ECANCELED;
        int raw=0;ciuki_pid_t r=waitpid((ciuki_pid_t)child,&raw,cancellable?WNOHANG:0);
        if(r==(ciuki_pid_t)child) { *status=WIFEXITED(raw) && !WEXITSTATUS(raw)?0:1;return 0; }
        if(r<0 && errno!=EINTR) return -errno;
        if(r==0) { struct timespec step={.tv_sec=0,.tv_nsec=50000000L};nanosleep(&step,NULL); }
    }
}
static void coinst_kill(void *ctx,intptr_t child) { (void)ctx;(void)kill((ciuki_pid_t)child,SIGKILL); }
/* fx-ndis round 33 (agent D, lead decision 5): CAPTURE_END named another
 * component whose notify object wrote settings (its instance GUID). */
static void coinst_capture_ended(void *ctx,const uint8_t reply[64])
{
    struct pack_link *l=ctx;static const uint8_t none[16];
    memcpy(l->foreign,reply+16,16);l->foreign_set=memcmp(l->foreign,none,16)!=0;
}
/* fx-ndis round 33 (agent D, lead decision 5): SelectAndInstall's Have
 * Disk. The installation's worker relays the helper's request to the
 * Control Panel's window (pack_havedisk_pending/answer): the location
 * prompt and the location's components of the class run there, as Windows
 * 98's "Install From Disk" runs in the class installer's process; the
 * chosen package becomes this transaction's companion. One request at a
 * time (one installation runs at a time). */
static struct { int state; char cls[16]; struct dp_plan *plan; struct cp_main *main; } havedisk;   /* 0 idle, 1 asked, 2 shown, 3 answered */
static int coinst_wait_step(void *ctx,intptr_t child,int *status)
{
    struct pack_link *l=ctx;
    if(l->cancel && __atomic_load_n(l->cancel,__ATOMIC_ACQUIRE)) return -ECANCELED;
    int raw=0;ciuki_pid_t r=waitpid((ciuki_pid_t)child,&raw,WNOHANG);
    if(r==(ciuki_pid_t)child) { *status=WIFEXITED(raw) && !WEXITSTATUS(raw)?0:1;return 1; }
    if(r<0 && errno!=EINTR) return -errno;
    struct timespec step={.tv_sec=0,.tv_nsec=50000000L};nanosleep(&step,NULL);return 0;
}
static int coinst_read_file(void *ctx,const char *path,char *out,size_t cap,size_t *got)
{
    (void)ctx;*got=0;int fd=open(path,O_RDONLY|O_CLOEXEC);if(fd<0) return -errno;
    size_t at=0;int e=0;
    while(at<cap) { ssize_t n=read(fd,out+at,cap-at);if(n<0) { if(errno==EINTR) continue;e=-errno;break; }if(!n) break;at+=(size_t)n; }
    char extra;if(!e && at==cap && read(fd,&extra,1)==1) e=-EFBIG;
    close(fd);if(!e) *got=at;return e;
}
static int coinst_have_disk(void *ctx,const char *cls,char *out,size_t cap)
{
    struct pack_link *l=ctx;
    if(l->companion) return -EBUSY;                       /* one companion per transaction */
    snprintf(havedisk.cls,sizeof(havedisk.cls),"%s",cls);havedisk.plan=NULL;
    __atomic_store_n(&havedisk.state,1,__ATOMIC_RELEASE);
    if(havedisk.main) notify_completion(havedisk.main);
    for(;;) {
        if(__atomic_load_n(&havedisk.state,__ATOMIC_ACQUIRE)==3) break;
        if(l->cancel && __atomic_load_n(l->cancel,__ATOMIC_ACQUIRE)) { __atomic_store_n(&havedisk.state,0,__ATOMIC_RELEASE);return -ECANCELED; }
        struct timespec step={.tv_sec=0,.tv_nsec=50000000L};nanosleep(&step,NULL);
    }
    struct dp_plan *plan=havedisk.plan;havedisk.plan=NULL;__atomic_store_n(&havedisk.state,0,__ATOMIC_RELEASE);
    if(!plan) return -ECANCELED;
    /* The answer names the protocol whose slots a virtual adapter fills. */
    int n=dp_havedisk_answer(&plan->manifest,l->initiator,out,cap);
    if(n<0) { free(plan);return n; }
    l->companion=plan;return n;
}
static int pack_havedisk_pending(void *ctx,char cls[16])
{
    (void)ctx;int expected=1;
    if(!__atomic_compare_exchange_n(&havedisk.state,&expected,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return 0;
    memcpy(cls,havedisk.cls,16);cls[15]=0;return 1;
}
static void pack_havedisk_answer(void *ctx,const struct dp_plan *plan)
{
    (void)ctx;struct dp_plan *copy=NULL;
    if(plan && (copy=malloc(sizeof(*copy)))) memcpy(copy,plan,sizeof(*copy));
    havedisk.plan=copy;__atomic_store_n(&havedisk.state,3,__ATOMIC_RELEASE);
}
/* The other component's package re-staged from its store copy (as its own
 * Properties are, dp_preview_installed): the companion of this transaction,
 * which records the settings its notify object wrote under it. */
static int companion_restage(struct pack_link *l,char reason[160])
{
    struct ndp_manifest **all=NULL;int n=dp_installed_all(NDP_ROOT,&all),e=n<0?n:0;
    int k=n>0?dp_component_by_guid(all,(unsigned)n,l->foreign):-1;
    if(!e && k<0) e=-ENOENT;
    if(!e) { l->companion=calloc(1,sizeof(*l->companion));if(!l->companion) e=-ENOMEM; }
    if(!e) e=dp_preview_installed(l->companion,NDP_ROOT,all[k],reason);
    for(int i=0;i<n;i++) free(all[i]);
    free(all);
    if(e) { free(l->companion);l->companion=NULL; }
    if(e && !reason[0]) snprintf(reason,160,"%s",_("The settings another network component wrote cannot be recorded with it. No change was made."));
    return e;
}
/* The EXECUTE upload with the companion after this package's (registry
 * protocol RB_NDP_COMPANION): 0, or -errno. */
static int companion_input(const uint8_t *input,uint32_t total,const struct dp_plan *c,uint8_t **out,uint32_t *bytes)
{
    const size_t croot=strlen(c->root)+1;const uint32_t cm=c->manifest.size,cs=c->manifest.file_count*192;
    if(c->root[0]!='/' || croot>256 || total<32) return -EINVAL;
    const uint32_t main_root=total-32-rb_get32(input+8)-rb_get32(input+12);
    uint8_t *x=calloc(1,(size_t)total+cm+cs+croot);
    if(!x) return -ENOMEM;
    memcpy(x,input,total);rb_put32(x+4,rb_get32(input+4)|RB_NDP_COMPANION);
    rb_put32(x+16,main_root);rb_put32(x+20,cm);rb_put32(x+24,cs);rb_put32(x+28,(uint32_t)croot);
    memcpy(x+total,&c->manifest,cm);memcpy(x+total+cm,c->source,cs);memcpy(x+total+cm+cs,c->root,croot);
    *out=x;*bytes=total+cm+cs+(uint32_t)croot;return 0;
}
/* fx-ndis round 31: the installed packages a notify object's INetCfg shows,
 * and its component list file (private folder, the administrator's only). */
static int coinst_installed(void *ctx,struct ndp_manifest ***out) { (void)ctx;return dp_installed_all(NDP_ROOT,out); }
/* fx-ndis round 32 (agent I): another installed component's notify object
 * DLL, verified from its store copy, for RaisePropertyUi on that component. */
static int coinst_extract_installed(void *ctx,const struct ndp_manifest *m,unsigned i,const char *dir,const char *name)
{ (void)ctx;return dp_extract_installed(m,i,NDP_ROOT,dir,name); }
static int coinst_write(void *ctx,const char *path,const void *data,size_t bytes)
{
    (void)ctx;int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(fd<0) return -errno;
    const uint8_t *p=data;size_t at=0;int e=0;
    while(at<bytes) { ssize_t n=write(fd,p+at,bytes-at);if(n<0) { if(errno==EINTR) continue;e=-errno;break; }at+=(size_t)n; }
    if(close(fd) && !e) e=-errno;
    if(e) (void)unlink(path);
    return e;
}
/* fx-ndis round 28 (lead decision 1): removal names the devnode: the
 * function and the installed package's kind (struct ndp_removal). Round
 * 32: it names the package itself (struct ndp_removal_v2, version 2); a
 * version-1 record (no package found to name) is sent as the 36-byte
 * round-28 request. */
/* fx-ndis round 32: mode 2 reconfigures an installed component package
 * (dp_configure with verb and target instead of the co-installer run). */
static int pack_transaction_mode(const struct dp_plan *plan,const char *root,const struct ndp_removal_v2 *removal,unsigned mode,
                                 unsigned verb,const char *target,const int *cancel,char reason[160]);
/* fx-ndis round 33 (agent A, lead decision 7): the kernel's answer for a
 * network component package by its driver image (abi.h
 * CIUKI_DRIVER_PACK_BUSY_RESTART: it completes after a restart), and the
 * last component transaction's (control.h pack_restart). */
static int pack_restart_owed;
static int component_restart(const uint8_t hash[32])
{
    struct ciuki_driver_pack_query q;   /* the all-zero device: a component package */
    memset(&q,0,sizeof(q));q.version=CIUKI_DRIVER_PACK_VERSION;q.size=sizeof(q);memcpy(q.binary_hash,hash,32);
    int fd=open("/dev/net",O_RDONLY|O_CLOEXEC);if(fd<0) return 0;
    const int r=ciuki_devctl(fd,NET_QUERY_DRIVER_PACK,&q,sizeof(q));close(fd);
    return !r && q.busy==CIUKI_DRIVER_PACK_BUSY_RESTART;
}
static int pack_transaction(const struct dp_plan *plan,const char *root,const struct ndp_removal_v2 *removal,const int *cancel,char reason[160])
{ return pack_transaction_mode(plan,root,removal,plan?0u:1u,0,NULL,cancel,reason); }
/* The installed package a v2 removal names (its folder), or NULL. */
static struct ndp_manifest *installed_named(const char *package)
{
    struct ndp_manifest **all=NULL,*found=NULL;int n=dp_installed_all(NDP_ROOT,&all);
    for(int i=0;i<n;i++) {
        if(!found && package && !strncmp(all[i]->package,package,sizeof(all[i]->package))) found=all[i];
        else free(all[i]);
    }
    free(all);return found;
}
static int pack_transaction_mode(const struct dp_plan *plan,const char *root,const struct ndp_removal_v2 *removal,unsigned mode,
                                 unsigned verb,const char *target,const int *cancel,char reason[160])
{
    size_t root_bytes=plan && root?strlen(root)+1:0;
    if((plan && (!root || !ndp_manifest_valid(&plan->manifest) || root_bytes>256 || root[0]!='/')) || (!plan && !removal)) {
        snprintf(reason,160,_("Invalid driver package location or selection."));return -EINVAL;
    }
    const struct ndp_device *device=plan?&plan->manifest.device:&removal->devnode.device;
    const int named=!plan && removal->version==NDP_REMOVAL_VERSION;
    uint32_t manifest_bytes=plan?plan->manifest.size:named?(uint32_t)sizeof(*removal):(uint32_t)sizeof(removal->devnode),
             source_bytes=plan?plan->manifest.file_count*192:0;
    uint32_t total=32+manifest_bytes+source_bytes+(uint32_t)root_bytes;
    uint8_t *input=calloc(1,total),*message=malloc(RB_BODY_MAX);
    if(!input || !message) { free(input);free(message);snprintf(reason,160,_("Not enough memory to install the package."));return -ENOMEM; }
    rb_put32(input,1);rb_put32(input+4,mode);rb_put32(input+8,manifest_bytes);rb_put32(input+12,source_bytes);
    memcpy(input+32,plan?(const void *)&plan->manifest:named?(const void *)removal:(const void *)&removal->devnode,manifest_bytes);
    if(plan) { memcpy(input+32+manifest_bytes,plan->source,source_bytes);memcpy(input+32+manifest_bytes+source_bytes,root,root_bytes); }
    struct pack_link link={.remote={.fd=-1,.deadline_ms=REG_RPC_BACKGROUND_MS},.input=input,.total=total,.message=message,.cancel=cancel,
                           .initiator=plan?&plan->manifest:NULL};
    uint8_t reply[64];int e=0;char helper_reason[160]="";
    /* fx-ndis round 13: device co-installers run before the transaction;
     * EXECUTE then applies the package with their captured changes. */
    if(plan && plan->manifest.version>=7 && plan->manifest.helper_count) {
        const char *temp=getenv("TMPDIR");if(!temp || temp[0]!='/') temp="/tmp";
        const struct dp_coinst_ops ops={&link,coinst_request,coinst_extract,coinst_make_dir,coinst_remove,coinst_spawn,coinst_wait,coinst_kill,
                                        coinst_installed,coinst_write,coinst_extract_installed,coinst_capture_ended,coinst_have_disk,
                                        coinst_wait_step,coinst_read_file};
        e=mode==2?dp_configure(&ops,plan,root,temp,verb,target,helper_reason):dp_coinstall(&ops,plan,root,temp,helper_reason);
        /* Round 33 (agent D): another component's settings go with its own
         * package, in the same transaction. */
        if(!e && link.foreign_set && !link.companion && (e=companion_restage(&link,helper_reason)))
            (void)coinst_request(&link,RB_NDP_CAPTURE_ABORT,0,reply);
        /* A Cancel after the helper ended still undoes the installation:
         * the ended capture is dropped before EXECUTE. */
        if(!e && cancel && __atomic_load_n(cancel,__ATOMIC_ACQUIRE)) {
            (void)coinst_request(&link,RB_NDP_CAPTURE_ABORT,0,reply);e=-ECANCELED;
            snprintf(helper_reason,sizeof(helper_reason),"%s",_("The installation was cancelled. No change was made."));
        }
    }
    /* fx-ndis round 14 (lead decision 5): a removal runs the installed
     * co-installers for DIF_REMOVE first (the broker refuses the removal of
     * such a package without that run). */
    uint8_t image[32]={0};int have_image=0;   /* round 33: the component's driver image */
    if(plan) { memcpy(image,plan->manifest.files[plan->manifest.binary].hash,32);have_image=1; }
    if(!plan) {
        int read_error=0;struct ndp_manifest *installed=named?installed_named(removal->package):
                                                       dp_installed_manifest_kind(device,removal->devnode.kind,NDP_ROOT,&read_error);
        if(installed && installed->binary<installed->file_count) { memcpy(image,installed->files[installed->binary].hash,32);have_image=1; }
        if(installed && installed->version>=7 && installed->helper_count) {
            const struct dp_coinst_ops ops={&link,coinst_request,coinst_extract,coinst_make_dir,coinst_remove,coinst_spawn,coinst_wait,coinst_kill,
                                            coinst_installed,coinst_write,coinst_extract_installed,NULL,NULL,NULL,NULL};
            /* Round 31: a protocol's notify object for its removal. */
            const char *temp=getenv("TMPDIR");if(!temp || temp[0]!='/') temp="/tmp";
            e=ndp_notify_helper(installed)>=0?dp_notify_remove(&ops,installed,temp,helper_reason):dp_coinstall_remove(&ops,installed,helper_reason);
            if(!e && cancel && __atomic_load_n(cancel,__ATOMIC_ACQUIRE)) {
                (void)coinst_request(&link,RB_NDP_CAPTURE_ABORT,0,reply);e=-ECANCELED;
                snprintf(helper_reason,sizeof(helper_reason),"%s",_("The removal was cancelled. No change was made."));
            }
        }
        free(installed);
    }
    /* Round 33 (agent D): the two-package transaction. */
    uint8_t *both=NULL;uint32_t both_bytes=0;
    if(!e && link.companion) {
        e=companion_input(input,total,link.companion,&both,&both_bytes);
        if(!e) { link.input=both;link.total=both_bytes; }
        else (void)coinst_request(&link,RB_NDP_CAPTURE_ABORT,0,reply);
    }
    if(!e) e=pack_upload(&link,RB_NDP_EXECUTE,reply);
    if(e==-EXDEV && !helper_reason[0])
        snprintf(helper_reason,sizeof(helper_reason),"%s",_("The two network components cannot be changed together. No change was made."));
    if(both) { memset(both,0,both_bytes);free(both); }
    free(link.companion);link.companion=NULL;
    reg_remote_close(&link.remote);memset(input,0,total);free(input);free(message);
    if(helper_reason[0]) { snprintf(reason,160,"%s",helper_reason);return e; }
    /* fx-ndis round 32 (hot binding): a network component's change applies
     * at once: the running NDIS hosts unbind and unload a removed or
     * replaced protocol and load and bind a new one (NDIS 5 binds a
     * protocol to every running adapter as it registers); the kernel is
     * busy only while a component is loading or leaving. */
    const int component=ndp_root_kind(plan?plan->manifest.tail.kind:removal->devnode.kind);
    /* Protocols and virtual adapters bind adapters; clients and services
     * bind protocols (NetCfg's UpperRange/LowerRange rule). */
    const int binds=component && (!plan || plan->manifest.tail.kind==NDP_KIND_VIRTUAL ||
                                  !strncmp(plan->manifest.class_name,NDP_NETTRANS_CLASS,sizeof(plan->manifest.class_name)));
    /* Round 33 (lead decisions 2 and 7): the component left its hosts before
     * its files were deleted; when an image of its driver stays held by
     * device objects the change completes after a restart, which Windows
     * asks for with its "System Settings Change" prompt (NETCFG_S_REBOOT). */
    const int restart=!e && component && have_image && component_restart(image);
    __atomic_store_n(&pack_restart_owed,restart,__ATOMIC_RELEASE);
    snprintf(reason,160,"%s",e==-EPERM || e==-EACCES?_("You must be an administrator to change driver packages."):
        e==-EBUSY && (mode==2 || component)?_("A network component is starting or stopping. Try again in a moment."):
        e?_("The driver package transaction failed. Refresh the installed driver before retrying."):
        restart && mode==2?_("The component's new settings are saved. Restart the computer to use them: its driver is still in use."):
        restart && plan?_("Network component installed. Restart the computer to finish: an earlier copy of its driver is still in use."):
        restart?_("Network component removed. Restart the computer to finish: its driver is still in use."):
        mode==2 && verb==DP_CONFIGURE_DEINSTALL?_("The virtual adapter was removed."):
        mode==2?_("The component's new settings are saved. Its driver restarts with them on the running network adapters."):
        binds && plan?_("Network component installed. Its driver is bound to the running network adapters."):
        component && plan?_("Network component installed."):
        component?_("Network component removed. Its driver was unbound from the network adapters and unloaded."):
        ndp_device_nonpci(device)?(plan?_("Driver package installed. Device Manager shows the adapter state and resource settings."):
                                      _("Driver package removed. The adapter was stopped; Device Manager shows its current state.")):
        plan?_("Driver package installed. Restart the computer to use the new driver."):_("Driver package removed. Native driver remains the default."));
    return e;
}
static int pack_install(void *ctx,const struct dp_plan *plan,const char *root,char reason[160])
{
    /* fx-ndis round 31: a network component has no device to observe. */
    const int component=ndp_root_kind(plan->manifest.tail.kind);
    if(!component && !(ndp_device_nonpci(&plan->manifest.device) && plan->manifest.device.slot==CIUKI_ISA_ORIGIN_ROOT) && !pack_present(&plan->manifest.device)) { snprintf(reason,160,_("Device changed or is quarantined. Refresh the inventory.")); return -EBUSY; }
    if(plan->manifest.enabled && !component) {
        struct ciuki_driver_pack_query q;
        if(pack_query(&plan->manifest.device,&plan->manifest,&q) || !q.qualified || q.busy) {
            snprintf(reason,160,_("Device eligibility changed or the driver host is busy. Select the package again.")); return -EBUSY;
        }
    }
    struct cp_main *m=ctx;
    havedisk.main=m;   /* round 33: a Have Disk request wakes this window */
    return pack_transaction(plan,root,NULL,m?&m->pack_cancel:NULL,reason);
}
/* fx-ndis round 33 (agent A, lead decision 7): control.h pack_restart and restart. */
static int pack_restart(void *ctx) { (void)ctx;return __atomic_exchange_n(&pack_restart_owed,0,__ATOMIC_ACQ_REL); }
static int apply(void *ctx, unsigned request, int volume, int muted);
static int restart_computer(void *ctx) { return apply(ctx,DESK_SETTINGS_RESTART,0,0); }
static void pack_cancel(void *ctx,int request)
{ struct cp_main *m=ctx;__atomic_store_n(&m->pack_cancel,request?1:0,__ATOMIC_RELEASE); }
/* fx-ndis round 28: the Device Manager record id of a PCI function. */
static int device_record_id(const struct ndp_device *d,uint32_t *id)
{
    struct ciuki_devices_info *info=calloc(1,sizeof(*info)); if(!info) return -ENOMEM;
    info->version=CIUKI_DEVICES_VERSION; info->size=sizeof(*info); int e=-ENODEV;
    if(!ciuki_devices(info) && cp_snapshot_valid(info)) for(unsigned i=0;i<info->count;i++) {
        const struct ciuki_device_record *r=&info->devices[i];
        struct ndp_device actual={r->bus,r->slot,r->function,r->vendor,r->device,r->sub_vendor,r->sub_device,r->revision};
        if((r->bus_type==CIUKI_BUS_PCI || ndp_device_nonpci(&actual)) && !memcmp(&actual,d,sizeof(*d))) { *id=r->id;e=0;break; }
    }
    free(info); return e;
}
/* Windows uninstalls a running child devnode by removing its stack first
 * (IRP_MN_QUERY_REMOVE_DEVICE, IRP_MN_REMOVE_DEVICE) while the bus keeps
 * running. Here the function's host is told to stop the child's miniport
 * (the Disable path: MiniportHalt, the bus left running) and the removal
 * waits, bounded and cancellable, until the host reports it replaceable.
 * After the removal the kernel restarts the bus alone (child_removed). */
static int child_stop(const struct ndp_device *d,const int *cancel)
{
    struct ciuki_driver_pack_query q;
    if(pack_query(d,NULL,&q)) return -EIO;
    if(!q.busy) return 0;
    uint32_t id=0;int e=device_record_id(d,&id);if(e) return e;
    struct ciuki_driver_control c={.version=CIUKI_DRIVER_CONTROL_VERSION,.size=sizeof(c),.action=CIUKI_DRIVER_UNBIND_DEVICE,.device_id=id};
    if(ciuki_driver_control(&c)) return -errno;
    if(c.status==CIUKI_DRIVER_REQ_DONE && c.result) return c.result<0?c.result:-EIO;
    for(unsigned step=0;step<200;step++) {                         /* 10 s, as the host's own stop bounds */
        if(cancel && __atomic_load_n(cancel,__ATOMIC_ACQUIRE)) return -ECANCELED;
        if(pack_query(d,NULL,&q)) return -EIO;
        if(!q.busy) return 0;
        struct timespec wait={.tv_sec=0,.tv_nsec=50000000L};nanosleep(&wait,NULL);
    }
    return -EBUSY;
}
/* fx-ndis round 32: a row's ID (a multi-sz of the devnode's hardware and
 * compatible IDs, or its device ID) names the devnode a bus package is
 * installed on (its MatchingDeviceId; device IDs compare case-insensitively). */
static int row_lists(const char *list,size_t cap,const char *id)
{
    for(size_t at=0;at<cap && list[at];) {
        size_t n=strnlen(list+at,cap-at);
        if(n<cap-at && !strcasecmp(list+at,id)) return 1;
        at+=n+1;
    }
    return 0;
}
static struct ndp_manifest *installed_devnode_bus(const struct ndp_device *d,const struct ciuki_bus_child *row,int *error)
{
    struct ndp_manifest **all=NULL,*found=NULL;int n=dp_installed_all(NDP_ROOT,&all);*error=n<0?n:-ENOENT;
    for(int i=0;i<n;i++) {
        const struct ndp_manifest *m=all[i];
        const int match=!found && !memcmp(&m->device,d,sizeof(*d)) && ndp_child_bus(m->tail.kind,m->hardware_id) &&
                        (!strcasecmp(m->hardware_id,row->device_id) || row_lists(row->hardware_ids,sizeof(row->hardware_ids),m->hardware_id) ||
                         row_lists(row->compatible_ids,sizeof(row->compatible_ids),m->hardware_id)) &&
                        (!row->service[0] || !strcasecmp(m->service,row->service));
        if(match) { found=all[i];*error=0; }
        else free(all[i]);
    }
    free(all);return found;
}
static int pack_remove_exact(void *ctx,const struct ndp_device *d,int child,const char *package,const struct ciuki_bus_child *row,char reason[160])
{
    /* fx-ndis round 31: child NDP_KIND_PROTOCOL/NDP_KIND_VIRTUAL removes that
     * network component (the all-zero device). Round 32: hot binding unbinds
     * and unloads it from the running hosts after the transaction. */
    const int component=ndp_root_kind((uint32_t)child);
    if(!component && !pack_present(d)) { snprintf(reason,160,_("Device changed or is quarantined. Refresh the inventory.")); return -EBUSY; }
    /* fx-ndis round 28: the installed package's kind names the devnode.
     * Round 32: the package itself (a component's, a bus devnode's). */
    int read_error=0;struct ndp_manifest *installed=NULL;
    if(package) {
        installed=installed_named(package);read_error=-ENOENT;
        if(installed && (memcmp(&installed->device,d,sizeof(*d)) || (component && installed->tail.kind!=(uint32_t)child))) { free(installed);installed=NULL; }
    } else if(row) installed=installed_devnode_bus(d,row,&read_error);
    else installed=dp_installed_manifest_child(d,child,NDP_ROOT,&read_error);
    if(!installed && (read_error==-ENOENT || package || row)) { snprintf(reason,160,_("No removable package found.")); return -ENOENT; }
    struct ndp_removal_v2 removal;memset(&removal,0,sizeof(removal));
    removal.devnode=(struct ndp_removal){*d,installed?installed->tail.kind:NDP_KIND_MINIPORT};
    removal.size=sizeof(removal);removal.version=1;
    if(installed) {
        removal.version=NDP_REMOVAL_VERSION;
        memcpy(removal.package,installed->package,sizeof(removal.package));removal.package[sizeof(removal.package)-1]=0;
        memcpy(removal.hardware_id,installed->hardware_id,sizeof(removal.hardware_id));removal.hardware_id[sizeof(removal.hardware_id)-1]=0;
        if(!ndp_removal_v2_valid(&removal)) { removal.version=1;memset(removal.package,0,sizeof(removal.package));memset(removal.hardware_id,0,sizeof(removal.hardware_id)); }
    }
    free(installed);
    /* The service checks the host as SYSTEM: an unreadable host state counts as busy. */
    struct cp_main *m=ctx;
    if(child==1) {
        int e=child_stop(d,m?&m->pack_cancel:NULL);
        /* The cancel is seen only after the Disable was sent: the device stays disabled. */
        if(e==-ECANCELED) { snprintf(reason,160,_("The removal was cancelled. The device stays disabled; enable it in Device Manager.")); return e; }
        if(e) { snprintf(reason,160,_("The device could not be stopped. Disable it in Device Manager, then remove its driver.")); return e; }
    }
    return pack_transaction(NULL,NULL,&removal,m?&m->pack_cancel:NULL,reason);
}
static int pack_remove(void *ctx,const struct ndp_device *d,int child,char reason[160])
{ return pack_remove_exact(ctx,d,child,NULL,NULL,reason); }
/* fx-ndis round 31 (lead decision 3): the Network control panel's components. */
static int pack_component_models(void *ctx,const char *root,const char *inf,const char *class_name,struct dp_model *out,unsigned cap,char reason[160])
{ (void)ctx;return dp_folder_component_models(root,inf,class_name,out,cap,reason); }
static int pack_preview_component(void *ctx,struct dp_plan *plan,const char *root,const char *inf,const char *component,char reason[160])
{
    (void)ctx;int r=dp_preview_component(plan,root,inf,component,reason);if(r) return r;
    /* A component is enabled once installed: its driver starts in the
     * adapter's host, contained as every NDIS driver is (round 1). */
    struct ndp_manifest *m=&plan->manifest;
    m->enabled=1;snprintf(m->reason,sizeof(m->reason),"%s",NDP_QUALIFIED);ndp_seal(m);
    snprintf(reason,160,"%s",m->reason);return 0;
}
static int pack_components(void *ctx,struct cp_netc_component *out,unsigned cap)
{
    (void)ctx;struct ndp_manifest **all=NULL;int n=dp_installed_all(NDP_ROOT,&all);unsigned kept=0;
    for(int i=0;i<n;i++) {
        if(kept<cap && ndp_root_kind(all[i]->tail.kind)) {
            memset(&out[kept],0,sizeof(out[kept]));
            out[kept].kind=all[i]->tail.kind;
            snprintf(out[kept].id,sizeof(out[kept].id),"%s",all[i]->hardware_id);
            snprintf(out[kept].name,sizeof(out[kept].name),"%s",all[i]->name);
            /* Round 32: the package, its class, whether it has a notify object. */
            snprintf(out[kept].package,sizeof(out[kept].package),"%s",all[i]->package);
            snprintf(out[kept].class_name,sizeof(out[kept].class_name),"%.31s",all[i]->class_name);
            out[kept].notify=ndp_notify_helper(all[i])>=0;kept++;
        }
        free(all[i]);
    }
    free(all);
    return n<0?n:(int)kept;
}
/* fx-ndis round 31: the virtual adapters the installed protocols' notify
 * objects created ("instance/{GUID}" records: the slot driver key ndhelper
 * filled), named by their DriverDesc, else the virtual package of their
 * ComponentId; bound when an adapter's UpperBindings lists \Device\{GUID}. */
static int value_text(const struct ndp_value_view *v,char *out,size_t cap)
{
    if((v->type!=NDP_STRING && v->type!=NDP_MULTI_STRING) || !v->bytes || v->data[v->bytes-1]) return 0;
    snprintf(out,cap,"%s",(const char *)v->data);return 1;
}
static int lists_device(const struct ndp_value_view *v,const char *guid)
{
    if((v->type!=NDP_STRING && v->type!=NDP_MULTI_STRING) || !v->bytes || v->data[v->bytes-1]) return 0;
    for(uint32_t at=0;at<v->bytes && v->data[at];) {
        const char *name=(const char *)v->data+at;size_t n=strlen(name);at+=(uint32_t)n+1;
        if(n==8+38 && !strncmp(name,"\\Device\\",8) && !strcasecmp(name+8,guid)) return 1;
        if(v->type==NDP_STRING) break;
    }
    return 0;
}
static int pack_virtual_adapters(void *ctx,struct cp_virtual_adapter *out,unsigned cap)
{
    (void)ctx;struct ndp_manifest **all=NULL;int n=dp_installed_all(NDP_ROOT,&all);unsigned kept=0;
    for(int i=0;i<n;i++) {
        const struct ndp_manifest *m=all[i];
        if(m->tail.kind!=NDP_KIND_PROTOCOL) continue;
        for(unsigned k=0;k<m->parameter_count && kept<cap;k++) {
            struct ndp_value_view v;
            if(!ndp_value_at(m,k,&v) || v.type!=NDP_PRIVATE_KEY || strncmp(v.key,NDP_VIEW_INSTANCE,9) || strlen(v.key)!=9+38) continue;
            struct cp_virtual_adapter *a=&out[kept];memset(a,0,sizeof(*a));
            memcpy(a->guid,v.key+9,38);a->guid[38]=0;
            snprintf(a->protocol,sizeof(a->protocol),"%s",m->name);
            snprintf(a->package,sizeof(a->package),"%s",m->package);a->notify=ndp_notify_helper(m)>=0;
            a->characteristics=0x1u;              /* NCF_VIRTUAL, unless its record says more */
            for(unsigned j=0;j<m->parameter_count;j++) {
                struct ndp_value_view w;if(!ndp_value_at(m,j,&w)) continue;
                if(!strcmp(w.key,v.key) && !strcasecmp(w.name,"DriverDesc")) value_text(&w,a->name,sizeof(a->name));
                else if(!strcmp(w.key,v.key) && !strcasecmp(w.name,"ComponentId")) value_text(&w,a->component,sizeof(a->component));
                else if(!strncmp(w.key,NDP_VIEW_BINDING,8) && !strcasecmp(w.name,"UpperBindings") && lists_device(&w,a->guid)) a->bound=1;
                else if(!strcmp(w.key,v.key) && !strcasecmp(w.name,"Characteristics") && w.type==NDP_DWORD && w.bytes==4)
                    a->characteristics=(uint32_t)w.data[0]|(uint32_t)w.data[1]<<8|(uint32_t)w.data[2]<<16|(uint32_t)w.data[3]<<24;
            }
            /* Its virtual package's own record (round 32) when the instance has none. */
            if(a->characteristics==0x1u) for(int q=0;q<n;q++)
                if(all[q]->tail.kind==NDP_KIND_VIRTUAL && a->component[0] && !strcasecmp(all[q]->hardware_id,a->component))
                    a->characteristics=dp_component_characteristics(all[q],a->characteristics);
            for(int q=0;q<n && !a->name[0];q++)
                if(all[q]->tail.kind==NDP_KIND_VIRTUAL && a->component[0] && !strcasecmp(all[q]->hardware_id,a->component))
                    snprintf(a->name,sizeof(a->name),"%s",all[q]->name);
            /* Round 33 (lead decision 7): its intermediate driver waits for
             * the restart Windows asks for (Device Manager code 14). */
            a->restart=m->binary<m->file_count && component_restart(m->files[m->binary].hash);
            if(!a->name[0]) snprintf(a->name,sizeof(a->name),"%s",a->component[0]?a->component:a->guid);
            kept++;
        }
    }
    for(int i=0;i<n;i++) free(all[i]);
    free(all);
    return n<0?n:(int)kept;
}
/* fx-ndis round 32: the installed adapter packages (a miniport or a bus
 * child's network package), named by their INF and their bind name
 * ("{GUID}", ndp_adapter_guid), for a component's Properties on a binding. */
static int pack_adapters(void *ctx,struct cp_netc_adapter *out,unsigned cap)
{
    (void)ctx;struct ndp_manifest **all=NULL;int n=dp_installed_all(NDP_ROOT,&all);unsigned found=0;
    for(int i=0;i<n;i++) {
        const struct ndp_manifest *m=all[i];
        if(m->tail.kind==NDP_KIND_MINIPORT || m->tail.kind==NDP_KIND_CHILD) {
            /* Round 32 (agent I): every adapter counted, those that fit written. */
            if(out && found<cap) {
                memset(&out[found],0,sizeof(out[found]));
                snprintf(out[found].name,sizeof(out[found].name),"%s",m->name);
                char guid[39];ndp_adapter_guid(&m->device,guid);snprintf(out[found].guid,sizeof(out[found].guid),"%s",guid);
            }
            found++;
        }
        free(all[i]);
    }
    free(all);
    return n<0?n:(int)found;
}
/* fx-ndis round 32: an installed component's reconfiguration by its notify
 * object: its own package re-staged from the store (dp_preview_installed)
 * and uploaded as mode 2, the notify object run in ndhelper.exe inside the
 * capture (Properties, or the removal of a virtual adapter it installed),
 * then the update transaction with the captured configuration. */
static int pack_configure(void *ctx,const char *package,unsigned verb,const char *target,char reason[160])
{
    struct cp_main *main_ctx=ctx;struct ndp_manifest **all=NULL,*installed=NULL;
    havedisk.main=main_ctx;   /* round 33 (agent D): a Have Disk request wakes this window */
    int n=dp_installed_all(NDP_ROOT,&all);
    for(int i=0;i<n;i++) {
        if(!installed && ndp_root_kind(all[i]->tail.kind) && package && !strcmp(all[i]->package,package)) installed=all[i];
        else free(all[i]);
    }
    free(all);
    if(!installed) { snprintf(reason,160,"%s",_("No removable package found."));return n<0?n:-ENOENT; }
    if(ndp_notify_helper(installed)<0) {
        snprintf(reason,160,"%s",_("This network component has no properties to set."));free(installed);return -ENOENT;
    }
    struct dp_plan *plan=calloc(1,sizeof(*plan));
    if(!plan) { free(installed);snprintf(reason,160,"%s",_("Not enough memory to install the package."));return -ENOMEM; }
    int e=dp_preview_installed(plan,NDP_ROOT,installed,reason);
    if(!e) {
        /* The component stays as enabled as it is (its driver starts in the
         * adapters' hosts, round 31). */
        struct ndp_manifest *m=&plan->manifest;
        m->enabled=installed->enabled;snprintf(m->reason,sizeof(m->reason),"%s",m->enabled?NDP_QUALIFIED:NDP_DISABLED);ndp_seal(m);
        e=pack_transaction_mode(plan,plan->root,NULL,2,verb,target,main_ctx?&main_ctx->pack_cancel:NULL,reason);
    }
    free(plan);free(installed);
    return e;
}
/* The id database is intentionally opened on first Device Manager lookup.
 * Its generator emits a flat, deterministic JSON object with no escaped
 * strings, so lookup needs only bounded string scanning. */
static int hwid_name(void *ctx, unsigned vendor, unsigned device, char *out, size_t size)
{
    struct cp_main *m=ctx; m->assets_requested=1;
    return cp_hwid_lookup_json(m->hwid_pci,vendor,device,out,size);
}
static int hwid_subsys_name(void *ctx, unsigned vendor, unsigned device, unsigned sub_vendor, unsigned sub_device, char *out, size_t size)
{
    struct cp_main *m=ctx; m->assets_requested=1;
    return cp_hwid_lookup_json_subsys(m->hwid_pci,vendor,device,sub_vendor,sub_device,out,size);
}
static int usb_hwid_name(void *ctx, unsigned vendor, unsigned device, char *out, size_t size)
{
    struct cp_main *m=ctx; m->assets_requested=1;
    return cp_hwid_lookup_json(m->hwid_usb,vendor,device,out,size);
}
static int sound_validate(void *ctx, const char *path)
{ (void)ctx; return sound_validate_file(path); }
/* fx-settings-save: named schemes are the user's own (HKCU\AppEvents\
 * Schemes\Names), with the machine folder's schemes listed after them. */
static int sound_schemes(void *ctx, char names[][SOUND_SCHEME_NAME], unsigned cap)
{ (void)ctx; char user[300]; return sound_scheme_list_in(sound_scheme_user_directory(user,sizeof(user)),SOUND_SCHEMES_DIR,names,cap); }
static int sound_scheme(void *ctx, unsigned op, const char *name, struct sound_scheme *s)
{ (void)ctx; char user[300]; return sound_scheme_in(sound_scheme_user_directory(user,sizeof(user)),SOUND_SCHEMES_DIR,op,name,s); }
static int load_sounds(void *ctx, char *text, size_t size, size_t *length)
{
    (void)ctx; struct sound_scheme s;
    (void)sound_load_at(&s,SOUND_CFG,SOUND_LEGACY_CFG,REG_DIRECTORY);
    *length = sound_format(&s,text,size); return *length ? 0 : -1;
}
static int save_sounds(void *ctx, const char *text, size_t length)
{
    (void)ctx; struct sound_scheme s; sound_defaults(&s);
    if (sound_parse(&s,text,length)) return -1;
    return sound_save_at(&s,REG_DIRECTORY);
}
static int image_name(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot || name[0] == '.') return 0;
    char ext[8]; size_t n = 0;
    for (dot++; *dot && n < sizeof(ext) - 1; dot++) ext[n++] = (char)(*dot >= 'A' && *dot <= 'Z' ? *dot + 32 : *dot);
    ext[n] = 0;
    return !strcmp(ext, "bmp") || !strcmp(ext, "png") || !strcmp(ext, "jpg") || !strcmp(ext, "jpeg") || !strcmp(ext, "jpe") || !strcmp(ext, "gif");
}
static int scan_wallpapers(void *ctx, char names[][CFG_PATH_MAX], unsigned capacity)
{
    (void)ctx;
    DIR *dir = opendir(CFG_WALLPAPER_DIR);
    if (!dir) return 0;
    unsigned n = 0;
    struct dirent *e;
    while ((e = readdir(dir)) && n < capacity) {
        if (!image_name(e->d_name) || strlen(e->d_name) + sizeof(CFG_WALLPAPER_DIR) + 1 >= CFG_PATH_MAX) continue;
        snprintf(names[n], CFG_PATH_MAX, "%s/%s", CFG_WALLPAPER_DIR, e->d_name);
        /* Sorted insertion: the directory order is not meaningful. */
        for (unsigned k = n; k > 0 && strcmp(names[k - 1], names[k]) > 0; k--) {
            char t[CFG_PATH_MAX]; memcpy(t, names[k], CFG_PATH_MAX); memcpy(names[k], names[k - 1], CFG_PATH_MAX); memcpy(names[k - 1], t, CFG_PATH_MAX);
        }
        n++;
    }
    closedir(dir);
    return (int)n;
}
static char *read_ids(const char *path)
{
    FILE *f=fopen(path,"rb"); if (!f) return NULL;
    char *text=NULL;
    if (!fseek(f,0,SEEK_END)) {
        long n=ftell(f);
        if (n>0 && n<=400*1024 && !fseek(f,0,SEEK_SET)) {
            text=malloc((size_t)n+1);
            if (text && fread(text,1,(size_t)n,f)==(size_t)n) text[n]=0;
            else { free(text); text=NULL; }
        }
    }
    fclose(f); return text;
}
static void read_assets(void *ctx)
{
    struct cp_main *m=ctx;
    m->wall_count=(unsigned)scan_wallpapers(NULL,m->wall_cache,CP_WALLPAPERS);
    m->pci_cache=read_ids("/System/hwids/pci-ids.json");
    m->usb_cache=read_ids("/System/hwids/usb-ids.json");
    FILE *f=fopen("/system/assets/ciuki-portrait.xrgb","rb");
    if (f) { m->portrait_ready=fread(m->portrait,4,256*256,f)==256*256; fclose(f); }
}
static int wallpapers(void *ctx, char names[][CFG_PATH_MAX], unsigned capacity)
{
    struct cp_main *m=ctx;
    if (!m->assets_ready) return 0;
    unsigned count=m->wall_count<capacity ? m->wall_count : capacity;
    memcpy(names,m->wall_cache,count*CFG_PATH_MAX); return (int)count;
}
static int decode_begin(void *ctx, const struct cp_preview_req *req) { (void)ctx; return cp_decoder_begin(req); }
static int decode_poll(void *ctx, struct cp_preview_done *out) { (void)ctx; return cp_decoder_poll(out); }
static void decode_cancel(void *ctx) { (void)ctx; cp_decoder_cancel(); }
static int mixer(void *ctx, int *volume, int *muted)
{
    (void)ctx;
    int fd = open("/dev/mixer", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    struct ciuki_mixer_master m = {.version = CIUKI_AUDIO_VERSION, .size = sizeof(m)};
    int r = ciuki_devctl(fd, MIXER_GET_MASTER, &m, sizeof(m));
    close(fd);
    if (r < 0) return -1;
    *volume = (int)((m.left + m.right) / 2); *muted = m.mute != 0;
    return 0;
}
static int apply(void *ctx, unsigned request, int volume, int muted)
{
    struct cp_main *m = ctx;
    if ((request==DESK_SETTINGS_RELOAD || request==DESK_SETTINGS_PROGRAMS) && settings_busy(m)) {
        m->reload_pending|=(int)(1u<<request); return 0;
    }
    struct ciuki_message msg;
    if (!++m->serial) ++m->serial;
    cp_settings_message(&msg, m->serial, request, volume, muted);
    int r = du_window_queue(&m->window, &msg);
    if (!r && (request == DESK_SETTINGS_DISPLAY || request == DESK_SETTINGS_DISPLAY_PREVIEW)) m->display_serial = m->serial;
    if (!r && request == DESK_SETTINGS_AUDIO_TEST) m->audio_serial = m->serial;
    if (!r && request == DESK_SETTINGS_MASTER) m->master_serial=m->serial;
    return r;
}
/* Only this UI-thread dispatcher consumes writer completions. Owners never
 * share a coalesced write; applet-to-applet saves retain the latest mailbox. */
static void settings_poll(struct cp_main *m)
{
    int error;
    if (!settings_result(m,&error)) return;
    unsigned owner=m->settings_owner;m->settings_owner=CP_SETTINGS_NONE;
    if (!error) m->settings_profile_seen=1;
    if (owner==CP_SETTINGS_REMOVAL) {
        m->remove_settings_done=1;m->remove_settings_error=error;
        if (m->settings_next) {
            int result=cfg_writer_submit(&m->writer,m->settings_next,m->settings_next_length);
            free(m->settings_next);m->settings_next=NULL;
            if (!result) { m->settings_owner=CP_SETTINGS_APPLET;return; }
            error=errno ? errno : EIO;owner=CP_SETTINGS_APPLET;
        }
    }
    if (m->app.host.settings_end) m->app.host.settings_end(m);
    int reload_error=0;
    if (m->reload_pending) {
        unsigned pending=(unsigned)m->reload_pending;m->reload_pending=0;
        if (!error && (pending&(1u<<DESK_SETTINGS_RELOAD))) reload_error=apply(m,DESK_SETTINGS_RELOAD,0,0);
        /* Inventory invalidation belongs to removal, even if an overlapping
         * applet save failed. It must not erase that applet's reload either. */
        if (pending&(1u<<DESK_SETTINGS_PROGRAMS)) (void)apply(m,DESK_SETTINGS_PROGRAMS,0,0);
    }
    if (owner==CP_SETTINGS_APPLET) {
        cp_settings_reload_result(&m->app,reload_error);
        cp_settings_saved(&m->app,error);
    }
}
static void game_work(void *arg)
{
    struct cp_main *m=arg;struct cp_game_result *r=&m->game_result;
    if(!r->saved) {
        r->devices.version=CIUKI_DEVICES_VERSION;r->devices.size=sizeof(r->devices);
        r->devices_ok=!ciuki_devices(&r->devices) && cp_snapshot_valid(&r->devices);
    }
    r->error=r->saved ? dosbox_ports_save(r->game,&r->ports) : dosbox_ports_load(r->game,&r->ports,&r->rejected);
}
static int game_begin(void *ctx,unsigned game,const struct game_ports_settings *p)
{
    struct cp_main *m=ctx;
    if (m->game_job.started) return -EBUSY;
    m->game_result=(struct cp_game_result){.game=game,.saved=p!=NULL};
    if (p) m->game_result.ports=*p;
    return cp_job_start(&m->game_job,game_work,m,notify_completion,m);
}
static int game_poll_result(void *ctx,struct cp_game_result *r)
{
    struct cp_main *m=ctx;if (!cp_job_ready(&m->game_job)) return 0;
    cp_job_finish(&m->game_job);*r=m->game_result;return 1;
}
static int joystick_request(void *ctx, const struct ciuki_joystick_control *c)
{
    struct cp_main *m=ctx; struct ciuki_message msg;
    if (m->joystick_serial) return -EBUSY;
    if (!++m->serial) ++m->serial;
    desk_message(&msg,DESK_JOYSTICK,108); msg.data[0]=DESK_SHELL_VERSION;
    desk_put32(msg.data+4,m->serial); memcpy(msg.data+8,c,sizeof(*c));
    int e=du_window_queue(&m->window,&msg);
    if (!e) m->joystick_serial=m->serial;
    return e;
}
static int joystick_save_game(void *ctx,unsigned game,const struct ciuki_joystick_control *c)
{
    struct ciuki_joystick_control request=*c;
    request.operation=CIUKI_JOY_SAVE_GAME; request.axis=game;
    return joystick_request(ctx,&request);
}
static int autoplay_list(void *ctx,struct ap_preference *out,unsigned capacity)
{ (void)ctx; return ap_preference_list(NULL,out,capacity); }
static int autoplay_forget(void *ctx,const char *id)
{ (void)ctx; return ap_preference_forget(NULL,id); }
static int monitor_query(void *ctx,struct ciuki_monitor_info *q) { (void)ctx; return ciuki_display_monitor(q); }
static int refresh_query(void *ctx,struct ciuki_display_refresh *q) { (void)ctx; return ciuki_display_refresh(q); }
static int refresh_request_query(void *ctx,struct ciuki_display_refresh *q) { (void)ctx; return ciuki_display_refresh_request(q); }
static int display_query(void *ctx, struct ciuki_display_info *info)
{ (void)ctx; return ciuki_display_query(info); }
/* Same personality-neutral copied query used by native libGL. It allocates
 * no GL context and submits no rendering; the existing kernel service owns
 * any deferred preparation and qualification. */
static int render3d_exchange(void *ctx,const struct cp_display_status_key *key,struct ciuki_r3d_caps *caps)
{
    (void)ctx;
#ifdef __i386__
    struct ciuki_w32_render3d_args q={.header={1,sizeof(q),W32_RENDER3D,0},
        .action=CIUKI_R3D_QUERY,.width=key->width,.height=key->height,.kind=CIUKI_R3D_D16,
        .format=key->bpp==16 ? CIUKI_R3D_RGB565 : CIUKI_R3D_ARGB8888,
        .address=(uint32_t)(uintptr_t)caps,.bytes=sizeof(*caps)};
    int e=(int32_t)ciuki_syscall(CIUKI_SYS_W32,(uint32_t)(uintptr_t)&q,sizeof(q),0,0,0,0);
    return e<0 ? e : q.error ? -(int)q.error : q.result ? 0 : -EIO;
#else
    (void)key;(void)caps;return -ENOSYS;
#endif
}
static int render3d_query(void *ctx,unsigned width,unsigned height,unsigned bpp,struct ciuki_r3d_caps *caps)
{
    struct cp_main *m=ctx;
    struct cp_display_status_key key={width,height,bpp,m->generic_engine.generation};
    return cp_display_status_read(&m->display_status,key,caps,du_now(),render3d_exchange,m,notify_completion,m);
}
static int generic_engine_query(void *ctx,struct ciuki_display_engine_info *info)
{
    struct cp_main *m=ctx;
    if (!m->engine_ok || m->generic_engine.version!=CIUKI_DISPLAY_ENGINE_VERSION) return -EAGAIN;
    *info=m->generic_engine; return 0;
}
#include "accel_retry.h"
static int accel_retry(void *ctx)
{
    struct cp_main *m=ctx;
    if (!m->engine_ok || m->generic_engine.version!=CIUKI_DISPLAY_ENGINE_VERSION) return -EAGAIN;
    /* sec-sysvc2: the retry request is a sealed boot input (setting_service). */
    char text[48]; int n=cp_accel_retry_text(&m->generic_engine,text,sizeof(text)),e;
    if (n<0) return n;
    if (!setting_service(CIUKI_SYSTEM_SETTING_ACCEL_RETRY,text,(size_t)n,&e)) return e;
    return cp_accel_retry_request(CP_ACCEL_RETRY_PATH,&m->generic_engine);
}
static int engine_query(void *ctx, struct ciuki_accel_info *info)
{
    struct cp_main *m=ctx;
    if (!m->engine_ok) return -EAGAIN;
    *info=m->engine; return 0;
}
static int network_query(void *ctx, struct ciuki_net_state *state)
{
    (void)ctx; int fd=open("/dev/net",O_RDONLY|O_CLOEXEC);
    if (fd<0) return -errno;
    *state=(struct ciuki_net_state){.version=CIUKI_NET_VERSION,.size=sizeof(*state)};
    int r=ciuki_devctl(fd,NET_GET_STATE,state,sizeof(*state));
    close(fd); return r;
}
static int network_begin(void *ctx,unsigned op,const struct ciuki_net_control *record,const char *name)
{ return network_worker_begin(&((struct cp_main *)ctx)->network_worker,op,record,name); }
static int network_poll(void *ctx,struct cp_network_result *result)
{ return network_worker_poll(&((struct cp_main *)ctx)->network_worker,result); }
static void multimedia_work(void *ctx)
{
    struct cp_main *m=ctx;int e=0;
    if(m->mm_path[0]) {
        struct desk_launch_record *r=calloc(1,sizeof(*r));if(!r)e=-ENOMEM;
        else {
            char path[260];e=desk_w32_windows_path(m->mm_path,path,sizeof(path));
            if(!e) {strcpy(r->label,_("Multimedia Properties"));strcpy(r->target,"C:\\System\\Win32\\cpcodec.exe");snprintf(r->arguments,sizeof(r->arguments),"\"%s\"",path);r->show=1;e=ciuki_win32_shell_launch_wait(r);}
            free(r);
        }
    }
    int read=cp_mm_catalog("",&m->mm_result);m->mm_result.error=e ? e : read;
}
static int multimedia_start(void *ctx,const char *path)
{
    struct cp_main *m=ctx;if(m->mm_job.started)return -EBUSY;
    if(path) {
        int found=0;for(unsigned i=0;i<m->app.mm.count;i++)if(!strcmp(m->app.mm.codecs[i].path,path))found=1;
        if(!found || strlen(path)>=sizeof(m->mm_path) || strchr(path,'\"'))return -EINVAL;
    }
    snprintf(m->mm_path,sizeof(m->mm_path),"%s",path ? path : "");
    return cp_job_start(&m->mm_job,multimedia_work,m,notify_completion,m);
}
static int multimedia_result(void *ctx,struct cp_mm_view *v)
{
    struct cp_main *m=ctx;if(!cp_job_ready(&m->mm_job))return 0;cp_job_finish(&m->mm_job);*v=m->mm_result;return 1;
}
/* Play test: a short built-in General MIDI phrase (piano arpeggio and
 * chord over a bass note) through the native MIDI endpoint, so it reaches
 * the CiukiOS Wavetable Synth exactly as every other client does. */
static int sf_test(void)
{
    int fd=open("/dev/audio",O_WRONLY|O_NONBLOCK|O_CLOEXEC);if(fd<0)return -errno;
    /* This button tests the SoundFont bank explicitly, irrespective of the
     * user's MIDI Mapper scheme. Normal applications open the default. */
    int mixer=open("/dev/mixer",O_RDONLY|O_CLOEXEC);
    struct ciuki_audio_endpoint ep={.version=1,.size=sizeof(ep),.role=CIUKI_ENDPOINT_MIDI};
    int selected=mixer<0 ? -errno : ciuki_devctl(mixer,MIXER_ENUM_ENDPOINT,&ep,sizeof(ep)) ? -errno : 0;
    if(mixer>=0)close(mixer);
    if(!selected) {
        struct ciuki_audio_endpoint choice={.version=1,.size=sizeof(choice),.role=CIUKI_ENDPOINT_MIDI,.identity=ep.identity};
        if(ciuki_devctl(fd,AUDIO_MIDI_SELECT,&choice,sizeof(choice)))selected=-errno;
    }
    if(selected){close(fd);return selected;}
    static const struct {uint8_t bytes[3];unsigned ms;} phrase[]={
        {{0xc0,0,0},0},{{0xc1,32,0},0},{{0xb0,7,110},0},{{0xb1,7,100},0},
        {{0x91,36,90},0},{{0x90,60,100},220},{{0x90,64,96},220},{{0x90,67,96},220},
        {{0x90,72,104},700},{{0x80,60,0},0},{{0x80,64,0},0},{{0x80,67,0},0},{{0x80,72,0},0},{{0x81,36,0},0}};
    int error=0;
    for(unsigned i=0;i<sizeof(phrase)/sizeof(phrase[0]) && !error;i++) {
        unsigned n=(phrase[i].bytes[0]&0xf0)==0xc0 ? 2 : 3;
        for(unsigned tries=0;;tries++) {
            int r=ciuki_midi_write(fd,phrase[i].bytes,n);
            if(r==(int)n)break;
            if(r<0 && errno!=EAGAIN){error=-errno;break;}
            if(tries>=50){error=-ETIMEDOUT;break;}
            struct timespec retry={.tv_sec=0,.tv_nsec=10000000};nanosleep(&retry,NULL);
        }
        if(phrase[i].ms){struct timespec delay={.tv_sec=0,.tv_nsec=(long)phrase[i].ms*1000000L};nanosleep(&delay,NULL);}
    }
    close(fd);return error;
}
static void soundfont_work(void *ctx)
{
    struct cp_main *m=ctx;struct cp_sf_request *q=&m->sf_request;struct cp_sf_view *v=&m->sf_result;
    char user[200],settings[260];struct sf_store store;
    memset(v,0,sizeof(*v));v->admin=self_admin(m);sf_session_store(&store,user,settings,v->admin);
    int e=sf_options_load(&store,&v->options);
    char map_path[300];snprintf(map_path,sizeof(map_path),"%s.mapper",settings);
    int map_error=mc_load(map_path,&v->mapper);
    if(q->action==CP_MC_SAVE) {
        e=mc_save(map_path,&q->mapper);
        if(!e)e=mc_load(map_path,&v->mapper);
    }else if(map_error && !e)e=map_error;
    uint64_t total_k=0,free_k=0;int memory=memory_query(m,&total_k,&free_k);
    if(q->action==CP_SF_INSTALL)e=memory ? memory : sf_install(&store,q->path,(int)q->system,free_k*1024u);
    else if(q->action==CP_SF_DELETE)e=sf_remove(&store,q->path);
    else if(q->action==CP_SF_SET) {
        /* Only a catalogued (validated) bank; the result's own list is the scratch space. */
        int count=sf_catalog(&store,v->fonts,SF_MAX_FONTS),found=0;
        for(int i=0;i<count;i++)if(!strcmp(v->fonts[i].path,q->path))found=1;
        if(!found)e=-ENOENT;
        else if(!e){snprintf(v->options.path,sizeof(v->options.path),"%s",q->path);e=sf_options_save(&store,&v->options);}
    }else if(q->action==CP_SF_OPTIONS) {
        /* Effects and gain only: the bank choice is changed by SET alone. */
        struct sf_options o=v->options;o.gain=q->options.gain;o.reverb=q->options.reverb;o.chorus=q->options.chorus;
        e=e ? e : sf_options_save(&store,&o);
    }else if(q->action==CP_SF_PLAY)e=sf_test();
    v->error=e;
    if(sf_options_load(&store,&v->options))sf_options_default(&v->options);
    int count=sf_catalog(&store,v->fonts,SF_MAX_FONTS);v->count=count>0 ? (unsigned)count : 0;
    if(v->options.path[0])snprintf(v->active,sizeof(v->active),"%s",v->options.path);
    else (void)sf_default_bank(&store,total_k*1024u,free_k*1024u,v->active,sizeof(v->active));
}
static int soundfont_start(void *ctx,const struct cp_sf_request *q)
{
    struct cp_main *m=ctx;if(m->sf_job.started)return -EBUSY;
    if(q->action<CP_SF_CATALOG || q->action>CP_MC_SAVE || q->system>1 || !memchr(q->path,0,sizeof(q->path)) ||
       !memchr(q->options.path,0,sizeof(q->options.path)))return -EINVAL;
    m->sf_request=*q;return cp_job_start(&m->sf_job,soundfont_work,m,notify_completion,m);
}
static int soundfont_result(void *ctx,struct cp_sf_view *v)
{struct cp_main *m=ctx;if(!cp_job_ready(&m->sf_job))return 0;cp_job_finish(&m->sf_job);*v=m->sf_result;return 1;}
static void network_admin_work(void *ctx)
{
    struct cp_main *m=ctx;m->np_result.record=m->np_request;
    int fd=open("/dev/net",O_RDONLY|O_CLOEXEC);
    int e=fd<0 ? -errno : ciuki_devctl(fd,NET_PROVIDER_ADMIN,&m->np_result.record,sizeof(m->np_result.record)) ? -errno : 0;
    if(fd>=0)close(fd);m->np_result.error=e;
    cp_provider_wipe(m->np_request.head.old_password,sizeof(m->np_request.head.old_password));
    cp_provider_wipe(m->np_request.head.password,sizeof(m->np_request.head.password));
    cp_provider_wipe(m->np_result.record.head.old_password,sizeof(m->np_result.record.head.old_password));
    cp_provider_wipe(m->np_result.record.head.password,sizeof(m->np_result.record.head.password));
}
static int network_admin_start(void *ctx,const struct ciuki_network_admin2 *q)
{
    struct cp_main *m=ctx;if(m->np_job.started)return -EBUSY;m->np_request=*q;
    int e=cp_job_start(&m->np_job,network_admin_work,m,notify_completion,m);
    if(e)cp_provider_wipe(&m->np_request,sizeof(m->np_request));return e;
}
static int network_admin_result(void *ctx,struct cp_np_result *v)
{
    struct cp_main *m=ctx;if(!cp_job_ready(&m->np_job))return 0;
    cp_job_finish(&m->np_job);*v=m->np_result;return 1;
}
/* fx-pointprint round c26: Change Other Passwords for a NetWare server or tree, as Windows 98's NetWare provider does it: the NetWare client (IPX, NCP, the directory) away from the UI
 * thread; the request is wiped when the work ends, the result carries no password. */
static void netware_password_work(void *ctx)
{
    struct cp_main *m=ctx;
    m->nw_result.error=cp_netware_change_password(cp_netware_native_env(),(int)m->nw_request.nds,m->nw_request.server,m->nw_request.user,m->nw_request.old_password,m->nw_request.new_password);
    cp_provider_wipe(&m->nw_request,sizeof(m->nw_request));
}
static int netware_password_start(void *ctx,const struct cp_nw_password_request *q)
{
    struct cp_main *m=ctx;if(m->nw_job.started)return -EBUSY;
    if(!memchr(q->server,0,sizeof(q->server)) || !memchr(q->user,0,sizeof(q->user)) || !memchr(q->old_password,0,sizeof(q->old_password)) || !memchr(q->new_password,0,sizeof(q->new_password)))return -EINVAL;
    m->nw_request=*q;
    int e=cp_job_start(&m->nw_job,netware_password_work,m,notify_completion,m);
    if(e)cp_provider_wipe(&m->nw_request,sizeof(m->nw_request));return e;
}
static int netware_password_result(void *ctx,struct cp_nw_password_result *v)
{
    struct cp_main *m=ctx;if(!cp_job_ready(&m->nw_job))return 0;
    cp_job_finish(&m->nw_job);*v=m->nw_result;return 1;
}
/* fx-notify: the Control Panel's notifications (dial-up connected). */
static void control_notify(void *ctx,const char *summary,const char *body,const char *icon,const char *category,const char *key,const char *label)
{
    struct cp_main *m=ctx;
    if(!&ciuki_notify || !m->window.ui)return;   /* weak: host fixtures link no libdeskui client */
    struct ciuki_notification n=CIUKI_NOTIFICATION_INIT;
    n.app_name=!strncmp(category,"device",6) ? "Device Manager" : "Dial-Up Networking"; /* l10n-ignore: notification identity (mute key) */
    n.summary=summary;n.body=body;n.icon=icon;n.category=category;
    if(key && label){n.action_count=1;n.action_key[0]=key;n.action_label[0]=label;}
    (void)ciuki_notify(&m->window,&n);
}
/* A device notification's action (or a click on it) opens Device Manager. */
static void control_notify_event(struct du_window *w,const struct ciuki_notify_event *e,void *user)
{
    (void)w;struct cp_main *m=user;
    if(e->kind==CIUKI_NOTIFY_ACTION_INVOKED && (!strcmp(e->key,"devices") || !strcmp(e->key,"default")))cp_open(&m->app,CP_DEVICES);
}
static int dialup_call(unsigned op,struct ciuki_dialup *r)
{
    extern int ciuki_dialup_control(unsigned,struct ciuki_dialup *);
    return ciuki_dialup_control(op,r) ? -errno : 0;
}
static void dialup_work(void *ctx)
{
    struct cp_main *m=ctx;char path[200];const char *profile=profile_data(path,sizeof(path),"DialUp",1);
    cp_dun_run(profile,&m->dun_request,&m->dun_result,dialup_call);
}
static int dialup_start(void *ctx,const struct cp_dun_request *q)
{
    struct cp_main *m=ctx;if(m->dun_job.started)return -EBUSY;m->dun_request=*q;
    int e=cp_job_start(&m->dun_job,dialup_work,m,notify_completion,m);
    if(e)cp_provider_wipe(&m->dun_request,sizeof(m->dun_request));return e;
}
static int dialup_result(void *ctx,struct cp_dun_view *v)
{
    struct cp_main *m=ctx;if(!cp_job_ready(&m->dun_job))return 0;
    cp_job_finish(&m->dun_job);*v=m->dun_result;return 1;
}
static void provider_work(void *ctx)
{
    struct cp_main *m=ctx;
    /* fx-folderids: NS_CONFIG; ns_load/ns_save spell it in this session's SETTINGS folder. */
    cp_provider_run("/system/settings/sharing.cfg",&m->provider_request,&m->provider_result);
}
static int provider_start(void *ctx,const struct cp_provider_request *q)
{
    struct cp_main *m=ctx;if(m->provider_job.started)return -EBUSY;
    m->provider_request=*q;
    int e=cp_job_start(&m->provider_job,provider_work,m,notify_completion,m);
    if(e)cp_provider_wipe(&m->provider_request,sizeof(m->provider_request));return e;
}
static int provider_result(void *ctx,struct cp_provider_view *out)
{
    struct cp_main *m=ctx;if(!cp_job_ready(&m->provider_job))return 0;
    cp_job_finish(&m->provider_job);*out=m->provider_result;
    cp_provider_wipe(&m->provider_request,sizeof(m->provider_request));return 1;
}
static void certificate_work(void *ctx)
{
    struct cp_main *m=ctx;char root[256];
    int e=cp_cert_root(root,m->cert_request.operation==CP_CERT_IMPORT);
    if(!e && (m->cert_request.operation==CP_CERT_PREVIEW || m->cert_request.operation==CP_CERT_IMPORT || m->cert_request.operation==CP_CERT_EXPORT)) {
        char native[260];e=desk_w32_native_path(m->cert_request.path,native,sizeof(native));
        if(!e)snprintf(m->cert_request.path,sizeof(m->cert_request.path),"%s",native);
    }
    if(e) { memset(&m->cert_result,0,sizeof(m->cert_result));m->cert_result.error=e; }
    else cp_cert_run(root,&m->cert_request,&m->cert_result);
    volatile unsigned char *secret=(void *)m->cert_request.password;
    for(size_t i=0;i<sizeof(m->cert_request.password);i++)secret[i]=0;
}
static int certificate_start(void *ctx,const struct cp_cert_request *q)
{
    struct cp_main *m=ctx;if(m->cert_job.started)return -EBUSY;m->cert_request=*q;
    int error=cp_job_start(&m->cert_job,certificate_work,m,notify_completion,m);
    if(error) { volatile char *secret=m->cert_request.password;for(size_t i=0;i<sizeof(m->cert_request.password);i++)secret[i]=0; }
    return error;
}
static int certificate_result(void *ctx,struct cp_cert_view *out)
{
    struct cp_main *m=ctx;if(!cp_job_ready(&m->cert_job))return 0;
    cp_job_finish(&m->cert_job);*out=m->cert_result;return 1;
}
static int log_read(void *ctx,uint32_t offset,char *text,size_t cap,size_t *length,uint32_t *total)
{
    /* sec-sysvc: the boot log is a system log; administrators read it
     * through the SYSTEM log service (Event Viewer model). ENOSYS (an older
     * kernel) or ENODEV (no system volume for the service): read the file. */
    size_t got=0; uint32_t size=0;
    if (cap>CIUKI_SYSTEM_LOG_DATA_MAX) cap=CIUKI_SYSTEM_LOG_DATA_MAX;
    if (!ciuki_system_log_read(CIUKI_SYSTEM_LOG_MACHINE,"BOOT.LOG",offset,text,cap,&got,&size)) {
        *length=got; *total=size; return 0;
    }
    if (errno!=ENOSYS && errno!=ENODEV) return -errno;
    char spelled[96]; /* fx-folderids: the LOGS folder of this session */
    (void)ctx; int fd=open(ciuki_logs_path(CP_LOG_FILE,spelled,sizeof(spelled)),O_RDONLY|O_CLOEXEC);
    if (fd<0) return -errno;
    struct stat st;
    if (fstat(fd,&st)) { int error=errno; close(fd); return -error; }
    if (st.st_size<0 || (uint64_t)st.st_size>UINT32_MAX) { close(fd); return -EFBIG; }
    *total=(uint32_t)st.st_size; *length=0;
    size_t wanted=offset<*total ? *total-offset : 0;
    if (wanted>cap) wanted=cap;
    while (*length<wanted) {
        ssize_t got=pread(fd,text+*length,wanted-*length,(off_t)offset+(off_t)*length);
        if (got<0 && errno==EINTR) continue;
        if (got<0) { int error=errno; close(fd); return -error; }
        if (!got) break;
        *length+=(size_t)got;
    }
    return close(fd) ? -errno : 0;
}
static int open_applet(void *ctx,int page)
{
    struct cp_main *m=ctx;struct ciuki_message request;
    if (m->applet_serial) return -EBUSY;
    if (!++m->serial) ++m->serial;
    int r=cp_applet_message(&request,m->serial,page);
    if (!r) r=du_window_queue(&m->window,&request);
    if (!r) m->applet_serial=m->serial;
    return r;
}
static int open_power(void *ctx) { return apply(ctx,DESK_SETTINGS_OPEN_POWER,0,0); }
static int read_power_status(void *ctx, struct ciuki_power_status *out)
{ (void)ctx; return ciuki_power_status(out) ? -errno : 0; }
static int audio_endpoint(void *ctx,struct ciuki_audio_endpoint *ep)
{
    (void)ctx; int fd=open("/dev/mixer",O_RDONLY|O_CLOEXEC);
    if (fd<0) return -errno;
    int error=ciuki_devctl(fd,MIXER_ENUM_ENDPOINT,ep,sizeof(*ep)) ? -errno : 0;
    close(fd); return error;
}
static int touchpad_query(void *ctx)
{
    struct cp_main *m=ctx;
    if (!m->touchpad_serial && du_now()>=m->touchpad_next) {
        m->touchpad_next=du_now()+1000000000ull;
        struct ciuki_message msg;
        struct ciuki_touchpad_settings t={.version=1,.size=sizeof(t)};
        if (!++m->serial) ++m->serial;
        desk_message(&msg,DESK_TOUCHPAD_QUERY,32); msg.data[0]=DESK_SHELL_VERSION;
        desk_put32(msg.data+4,m->serial); memcpy(msg.data+8,&t,sizeof(t));
        if (!du_window_queue(&m->window,&msg)) m->touchpad_serial=m->serial;
    }
    return m->touchpad_supported;
}
static int capture_caps(void *ctx,struct ciuki_audio_capture *out)
{
    (void)ctx; int fd=open("/dev/audio",O_RDONLY|O_CLOEXEC);
    if (fd<0) return -errno;
    *out=(struct ciuki_audio_capture){.version=1,.size=sizeof(*out)};
    int error=ciuki_devctl(fd,AUDIO_CAPTURE_CAPS,out,sizeof(*out)) ? -errno : 0;
    close(fd); return error;
}
static int audio_line(void *ctx,struct ciuki_mixer_line *line,int set)
{
    struct cp_main *m=ctx;
    if (!set) {
        int fd=open("/dev/mixer",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
        int result=ciuki_devctl(fd,MIXER_GET_LINE,line,sizeof(*line)) ? -errno : 0;
        close(fd); return result;
    }
    struct ciuki_message request; desk_message(&request,DESK_MIXER_SET,28);
    if(!++m->serial) ++m->serial;
    desk_put32(request.data+4,m->serial); desk_put32(request.data+8,line->left);
    desk_put32(request.data+12,line->right); desk_put32(request.data+16,line->recording ? line->selected : line->mute);
    desk_put32(request.data+20,line->line); desk_put32(request.data+24,line->recording);
    int error=du_window_queue(&m->window,&request);
    if(!error) m->mixer_serial=m->serial;
    return error ? errno ? -errno : -EIO : 0;
}
static int multimedia_open(void *ctx,unsigned which)
{
    struct cp_main *m=ctx;
    static const char *const names[]={"mixer","recorder","music"};
    if (which>=3) return -EINVAL;
    unsigned n=(unsigned)strlen(names[which]); struct ciuki_message request;
    desk_message(&request,DESK_LAUNCH,16+n);
    desk_put32(request.data+4,++m->serial); desk_put32(request.data+8,n);
    memcpy(request.data+12,names[which],n); desk_put32(request.data+12+n,0);
    return du_window_queue(&m->window,&request) ? -errno : 0;
}
static int sharing_open(void *ctx)
{
    struct cp_main *m=ctx;struct ciuki_message request;desk_message(&request,DESK_LAUNCH,20);
    desk_put32(request.data+4,++m->serial);desk_put32(request.data+8,8);memcpy(request.data+12,"netshare",8);
    return du_window_queue(&m->window,&request) ? -errno : 0;
}
static int disk_management(void *ctx)
{
    struct cp_main *m=ctx; struct ciuki_message request;
    desk_message(&request,DESK_LAUNCH,24);
    desk_put32(request.data+4,++m->serial); desk_put32(request.data+8,8);
    memcpy(request.data+12,"diskmgmt",8); desk_put32(request.data+20,0);
    return du_window_queue(&m->window,&request) ? -errno : 0;
}
static int read_backlight(void *ctx, struct ciuki_backlight *out)   /* fx-powerdisp */
{ (void)ctx; return ciuki_backlight_get(out) ? -errno : 0; }
static int write_backlight(void *ctx, struct ciuki_backlight *out, uint32_t level)
{ (void)ctx; return ciuki_backlight_set(out, level) ? -errno : 0; }
static int read_power_events(void *ctx, struct ciuki_power_events *out)   /* G11 */
{ (void)ctx; return ciuki_power_events(out) ? -errno : 0; }

static int audio_query(void *ctx, struct ciuki_audio_diagnostics *out)
{
    (void)ctx;
    int fd = open("/dev/mixer", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    *out = (struct ciuki_audio_diagnostics){ .version=1, .size=sizeof(*out) };
    int r = ciuki_devctl(fd, MIXER_GET_DIAGNOSTICS, out, sizeof(*out));
    int error = errno;
    close(fd);
    return r ? -error : 0;
}
static void on_message(struct du_window *w, const struct desk_packet *p, void *user)
{
    (void)w;
    struct cp_main *m = user;
    if(p->opcode==DESK_INPUT_STATE && (p->flags&2u) && !(p->flags&DESK_INPUT_THREAD_LAYOUT)) {
        cp_settings_changed(&m->app); return;
    }
    if ((p->opcode==DESK_GFX_INFO || p->opcode==DESK_GFX_INFO_ENGINE) && p->serial==m->engine_serial) {
        m->engine_serial=0; m->engine_ok=!p->result; m->engine=p->accelerator; m->generic_engine=p->engine;
        cp_engine_refresh(&m->app);
        struct du_widget *line=du_get(&m->ui,974);
        if (line) du_set_text(line,m->app.engine_line);
        return;
    }
    if (p->opcode==DESK_TASK_RESULT && (p->request==DESK_GFX_QUERY || p->request==DESK_GFX_QUERY_ENGINE) && p->serial==m->engine_serial) {
        m->engine_serial=0; m->engine_ok=0; m->engine_next=du_now()+2000000000ull;
        cp_engine_refresh(&m->app); return;
    }
    if (p->opcode==DESK_TOUCHPAD_RESULT && p->serial==m->touchpad_serial) {
        m->touchpad_serial=0;
        m->touchpad_supported=!p->result && p->touchpad.supported;
        cp_device_refresh(&m->app); return;
    }
    if (p->opcode==DESK_JOYSTICK_RESULT && p->serial==m->joystick_serial) {
        m->joystick_serial=0; cp_joystick_result(&m->app,&p->joystick,p->result); return;
    }
    if (p->opcode == DESK_TASK_RESULT && p->request == DESK_SETTINGS && m->audio_serial && p->serial == m->audio_serial) {
        m->audio_serial = 0; cp_audio_result(&m->app, p->result); return;
    }
    if(p->opcode==DESK_TASK_RESULT &&
        ((p->request==DESK_SETTINGS && m->master_serial && p->serial==m->master_serial) ||
         (p->request==DESK_MIXER_SET && m->mixer_serial && p->serial==m->mixer_serial))) {
        if(p->request==DESK_SETTINGS) m->master_serial=0; else m->mixer_serial=0;
        cp_audio_saved(&m->app,p->result); return;
    }
    if (p->opcode == DESK_TASK_RESULT && p->request == DESK_SETTINGS && m->display_serial && p->serial == m->display_serial) {
        m->display_serial = 0; cp_display_result(&m->app, p->result); return;
    }
    if (p->opcode==DESK_TASK_RESULT && p->request==DESK_LAUNCH && m->applet_serial && p->serial==m->applet_serial) {
        m->applet_serial=0;
        if (p->result<0) { struct du_widget *s=du_get(&m->ui,3);
            if (s) { du_set_text(s,_("The applet could not be opened."));du_invalidate(&m->ui,s->box); }
        }
        return;
    }
    if(p->opcode==DESK_TASK_RESULT && p->request==DESK_LAUNCH && p->serial==m->install_serial){
        m->install_serial=0;struct du_widget *s=du_get(&m->ui,3);
        if(s){du_set_text(s,p->result<0 ? _("The installer could not be started. Check the selected media and try again.") : _("Installer started."));du_invalidate(&m->ui,s->box);}
        return;
    }
    if (p->opcode == DESK_TASK_RESULT && p->request == DESK_SETTINGS && p->result < 0) {
        struct du_widget *s = du_get(&m->ui, 3);   /* the status line */
        if (s) { du_set_text(s, p->result == -ENODEV ? _("No writable mixer: the volume is read-only.") : _("The desktop refused the change.")); du_invalidate(&m->ui,s->box); }
    }
}
static uint64_t monotonic(void *ctx) { (void)ctx; return du_now(); }
static uint64_t now(void *ctx) { (void)ctx; struct timespec t; return clock_gettime(CLOCK_REALTIME, &t) || t.tv_sec < 0 ? 0 : (uint64_t)t.tv_sec; }
/* G1: Date/Time Properties through syscall 97 (the Control Panel holds the time authority). */
static int internet_time(void *ctx, struct ciuki_sntp *q, uint32_t op) { (void)ctx; return ciuki_sntp(q, op) ? -errno : 0; }
static int time_zone(void *ctx, struct ciuki_time_zone *z, uint32_t op) { (void)ctx; return ciuki_time_zone(z, op) ? -errno : 0; }
static int font_system(void *ctx,struct ciuki_system_font *r)
{
    (void)ctx;
    return (int32_t)ciuki_syscall(CIUKI_SYS_RECOVERY,CIUKI_RECOVERY_FONT,(uint32_t)(uintptr_t)r,sizeof(*r),0,0,0);
}
static struct cp_font_services font_services={.system=font_system,.registry=desk_w32_exchange,
    .native_path=desk_w32_native_path,.windows_path=desk_w32_windows_path};
static int font_catalog(void *ctx,struct cp_font_entry *out,unsigned capacity)
{ (void)ctx;return cp_font_service_catalog(&font_services,out,capacity); }
static int font_install(void *ctx,const char *source,int copy)
{ (void)ctx;return cp_font_service_install(&font_services,source,copy); }
/* fx-voodoo12 round 3, fx-integfix6 (board_page.h): an add-in board page's
 * PCI function in the device snapshot. The snapshot is taken once per
 * Control Panel (PCI functions do not come and go while it runs); the
 * page's own table selects the function, in bus order. */
static uint32_t pci_present(void *ctx, const struct cp_pci_id *ids, unsigned count)
{
    (void)ctx;
    static struct ciuki_devices_info *info; static int known;
    if (!known) {
        info=calloc(1,sizeof(*info)); if(!info) return 0;
        info->version=CIUKI_DEVICES_VERSION; info->size=sizeof(*info);
        if(ciuki_devices(info) || !cp_snapshot_valid(info)) { free(info); info=NULL; }
        known=1;
    }
    for(unsigned i=0;info && i<info->count;i++) {
        const struct ciuki_device_record *r=&info->devices[i];
        if(r->bus_type!=CIUKI_BUS_PCI || r->state==CIUKI_DEVICE_ABSENT) continue;
        for(unsigned k=0;ids && k<count;k++)
            if(r->vendor==ids[k].vendor && r->device==ids[k].device) return (uint32_t)r->vendor<<16 | r->device;
    }
    return 0;
}
static int font_remove(void *ctx,const struct cp_font_entry *font)
{ (void)ctx;return cp_font_service_remove(&font_services,font); }
/* fx-voodoo12 round 5 (point 4), fx-integfix6 (control.h windows_file): a
 * board page's settings file in the Windows directory, which is /WINDOWS of
 * the system drive (as kernel32 GetWindowsDirectoryA answers C:\WINDOWS):
 * read whole, or replaced as a Windows 9x property sheet's fopen "w"
 * replaced it. One leaf name; the kernel's path policy decides who may
 * write it. */
#define CP_WINDOWS_DIRECTORY "/WINDOWS/"
static int windows_file(void *ctx, const char *name, int write_file, char *text, unsigned cap, unsigned *bytes)
{
    (void)ctx;
    char path[sizeof(CP_WINDOWS_DIRECTORY) + 12];   /* an 8.3 leaf */
    if (!name || !*name || !strcmp(name, ".") || !strcmp(name, "..") || strchr(name, '/') || strchr(name, '\\') ||
        !text || !bytes || snprintf(path, sizeof(path), "%s%s", CP_WINDOWS_DIRECTORY, name) >= (int)sizeof(path))
        return -EINVAL;
    int fd = write_file ? open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644)
                        : open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    int e = 0;
    if (write_file) {
        for (unsigned at = 0; at < *bytes && !e;) {
            ssize_t n = write(fd, text + at, *bytes - at);
            if (n <= 0) e = n < 0 ? -errno : -EIO; else at += (unsigned)n;
        }
    } else {
        unsigned at = 0;
        while (at < cap) {
            ssize_t n = read(fd, text + at, cap - at);
            if (n < 0) { e = -errno; break; }
            if (!n) break;
            at += (unsigned)n;
        }
        *bytes = at;
    }
    if (close(fd) && !e) e = -errno;
    return e;
}
static int close_request(struct du_window *w, void *user)
{ (void)w; struct cp_main *m = user;
  if (settings_busy(m)) {
      m->app.close_pending=1; m->app.display_accept=0;
      du_set_text(du_get(&m->ui,3),_("Waiting for settings to finish saving...")); du_invalidate_widget(&m->ui,3); return 0;
  }
  remember_size(m); return cp_close(&m->app); }
/* The kernel's debug_write path is a plain klog line ("[user N] ...": serial, console and the protected boot
 * log), not a debug-only sink. The trailing newline is dropped: debug_write maps control bytes to '.'. */
static void raw_log(const char *line)
{
#ifdef __i386__
    size_t n=strlen(line); if (n && line[n-1]=='\n') n--;
    (void)ciuki_raw_debug_write((uint32_t)(uintptr_t)line,(uint32_t)n,0,0,0,0);
#else
    fputs(line,stderr);
#endif
}
static void display_log(struct cp_main *m, const char *wait)
{
    struct cp_app *a = &m->app;
    const char *state = a->page != CP_DISPLAY ? "closed" : a->display_tab == CP_BACKGROUND ? "background" :
                        a->display_tab == CP_APPEARANCE ? "appearance" : "settings";
    char thumb[64];
    const char *decode = a->decode_cancelled ? "cancelling" : a->decode_wait ?
        (cp_system_thumbnail(a->decode_path, thumb, sizeof(thumb)) ? "thumbnail" : "user") :
        a->preview_pending == 1 ? "deferred" : a->decode_failed[0] && !strcmp(a->decode_failed, a->cfg.wallpaper) ? "failed" :
        a->image.pixels ? "ready" : "idle";
    if (a->page != CP_DISPLAY && !m->disp_state) return;
    if (m->disp_state == state && m->disp_decode == decode && m->disp_wait == wait && m->disp_done == a->decode_done) return;
    char line[192];
    snprintf(line, sizeof(line), "[control] display state=%s decode=%s ui_wait=%s jobs=%u decode_ms=%u render_ms=%u\n",
             state, decode, wait, a->decode_done, a->decode_ms, a->render_ms);
    raw_log(line);
    m->disp_state = state; m->disp_decode = decode; m->disp_wait = wait; m->disp_done = a->decode_done;
}
/* fx-animfluid round 4: the loads a Home start left for after its first
 * frame (cp_attach). They start once that frame has been rendered and its
 * damage has left for the desktop, one load a turn so that input and the
 * frame with the icons (the first load) are served between them, and never
 * under a captured pointer or a dialog. A navigation runs what remains at
 * once (cp_open). "[control] startup-deferred" closes the start. */
static int startup_runnable(struct cp_main *m)
{
    if (!cp_startup_pending(&m->app) || !m->window.configured || m->ui.capture>=0 || m->ui.dialog.kind) return 0;
    if (!m->startup_begun && (m->ui.dirty || !m->ui.frame_count || m->window.count)) return 0;
    return 1;
}
static void startup_record(struct cp_main *m)
{
    if (!m->app.startup_deferred || m->startup_recorded || cp_startup_pending(&m->app)) return;
    m->startup_recorded=1;
    const uint32_t *s=m->app.startup_deferred_us; unsigned total=0;
    for (unsigned k=0;k<CP_START_STEPS;k++) total+=s[k];
    struct du_icon_stats icons; du_icon_snapshot(&icons);
    uint64_t now=du_now();
    fprintf(stderr,"[control] startup-deferred pid=%u icons_us=%u settings_us=%u inventory_us=%u hardware_us=%u sounds_us=%u mixer_us=%u total_us=%u first_frame_us=%llu done_us=%llu forced=%d icon_reads=%llu icons_decoded=%u\n",
            (unsigned)getpid(),(unsigned)s[CP_START_ICONS],(unsigned)s[CP_START_SETTINGS],(unsigned)s[CP_START_INVENTORY],
            (unsigned)s[CP_START_HARDWARE],(unsigned)s[CP_START_SOUNDS],(unsigned)s[CP_START_MIXER],total,
            (unsigned long long)(m->startup_first_ns>m->startup_init_ns ? (m->startup_first_ns-m->startup_init_ns)/1000u : 0),
            (unsigned long long)(now>m->startup_init_ns ? (now-m->startup_init_ns)/1000u : 0),
            m->app.startup_forced,(unsigned long long)icons.read_requests,(unsigned)icons.decoded);
}
static void startup_poll(struct cp_main *m)
{
    if (startup_runnable(m)) {
        if (!m->startup_begun) { m->startup_begun=1; m->startup_first_ns=du_now(); }
        (void)cp_startup_step(&m->app);
    }
    startup_record(m);
}
static void idle(void *arg)
{
    struct cp_main *m=arg;
    startup_poll(m);
    cp_panel_print_poll(m->printing, &m->ui);
    settings_poll(m);
    if (cp_display_status_poll(&m->display_status,du_now())) cp_engine_refresh(&m->app);
    if (cp_display_page(m->app.page) || m->app.page==CP_SYSTEM || m->app.page==CP_DEVICES || m->app.page==CP_DRIVERS) m->assets_requested=1;
    if (m->window.configured && m->ui.frame_count) { registration_poll(m); removal_poll(m); programs_poll(m); }
    unsigned icons=du_file_icons_generation();   /* fx-exeicons: program icons the worker published */
    if (icons!=m->icon_generation) { m->icon_generation=icons; cp_uninstall_icons(&m->app); }
    if (m->assets.started && cp_job_ready(&m->assets) && m->ui.capture<0 && !m->ui.dialog.kind) {
        cp_job_finish(&m->assets); m->assets_ready=1;
        m->hwid_pci=m->pci_cache; m->hwid_usb=m->usb_cache;
        if (m->portrait_ready) m->app.host.portrait=m->portrait;
        cp_assets_ready(&m->app);
    } else if (m->assets_requested && !m->assets_ready && !m->assets.started && m->window.configured && !m->ui.dirty && m->ui.frame_count) {
        if (cp_job_start(&m->assets,read_assets,m,notify_completion,m)) m->assets_ready=1;
    }
    if (m->window.configured && m->ui.frame_count) { cp_fonts_poll(&m->app);cp_menu_poll(&m->app); }
    const char *title=cp_window_title(&m->app);
    if (!m->window_title || strcmp(m->window_title,title)) {
        m->window_title=title;
        du_window_set_title(&m->window,title);
    }
    uint64_t mono=du_now();
    if (m->window.configured && m->app.page==CP_DISPLAY && mono>=m->engine_next && !m->engine_serial && !m->app.mode_state) {
        struct ciuki_message query; desk_message(&query,DESK_GFX_QUERY_ENGINE,12); desk_put32(query.data+8,CIUKI_DISPLAY_ENGINE_VERSION);
        if (!++m->serial) ++m->serial;
        desk_put32(query.data+4,m->serial);
        if (!du_window_queue(&m->window,&query)) m->engine_serial=m->serial;
        m->engine_next=mono+2000000000ull;
    }
    if (cp_job_ready(&m->game_job)) cp_tick(&m->app);
    /* fx-uaccounts: User Accounts/Users, Network (and game) results are
     * adopted here, on the turn after their completion token, on every
     * page. cp_tick only runs on the one-second pages, so these pages used
     * to keep "Reading the accounts..." forever. A modal dialog or a
     * pointer capture defers adoption to the turn that ends it, as the
     * program inventory does (the adoption rebuilds the page). */
    cp_jobs_poll(&m->app);
    /* Clocks, uptime, external mixer state and the cached power status
     * (call 73 STATUS: no firmware call) have genuine one-second work.
     * Other pages have no heartbeat. Navigation/close also runs on input and
     * completion, even when the wall clock has not changed. */
    int ticking=m->app.page==CP_DATETIME || m->app.page==CP_SYSTEM || m->app.page==CP_SOUNDS || m->app.page==CP_JOYSTICK || m->app.page==CP_PCCARD ||
        m->app.page==CP_POWER || m->app.page==CP_ACCESS;
    if (ticking && (!m->tick_next || mono>=m->tick_next)) {
        cp_tick(&m->app); m->tick_next=mono+1000000000ull;
    } else if (!ticking) m->tick_next=0;
    if (m->app.close_pending || m->app.navigation_pending) cp_tick(&m->app);
    /* OK/Apply completion can request quit directly, too. Preserve the
     * same account-completion ordering as the native close callback. */
    if (m->app.quit && (m->app.account_busy || m->app.account_notice_pending)) {
        m->app.quit=0; m->app.close_pending=1;
    }
    if (settings_busy(m) && m->app.quit) return;
    if (m->app.quit) { remember_size(m); du_window_close(&m->window); m->app.quit = 0; }
}
__attribute__((weak)) int ciuki_win32_uninstall_list(struct desk_uninstall_entry *out, unsigned cap)
{ (void)out; (void)cap; return -ENOSYS; }
__attribute__((weak)) int ciuki_win32_uninstall_registered(const char *key)
{(void)key;return -ENOSYS;}
__attribute__((weak)) int ciuki_win32_uninstall_run(const char *key)
{ (void)key; return -ENOSYS; }
__attribute__((weak)) int ciuki_win32_uninstall_page(struct desk_uninstall_entry *out,unsigned cap,const struct desk_uninstall_entry *after)
{ (void)out;(void)cap;(void)after;return -ENOSYS; }
static int registry_page(void *ctx,struct desk_uninstall_entry *out,unsigned cap,const struct desk_uninstall_entry *after)
{(void)ctx;return ciuki_win32_uninstall_page(out,cap,after);}
__attribute__((weak)) int ciuki_win32_uninstall_forget(const char *key)
{(void)key;return -ENOSYS;}
__attribute__((weak)) int ciuki_win32_uninstall_manageable(const char *key)
{(void)key;return -ENOSYS;}
static int registry_manageable(void *ctx,const char *key)
{(void)ctx;return ciuki_win32_uninstall_manageable(key);}
static int registry_forget(void *ctx,const char *key)
{(void)ctx;return ciuki_win32_uninstall_forget(key);}
/* fx-sshchk decision 5: the ARPCache size cache (win32_registry.c). */
__attribute__((weak)) int ciuki_win32_arp_cache_get(const char *key,int64_t stamp,uint64_t *bytes)
{(void)key;(void)stamp;(void)bytes;return -ENOSYS;}
__attribute__((weak)) int ciuki_win32_arp_cache_put(const char *key,int64_t stamp,uint64_t bytes)
{(void)key;(void)stamp;(void)bytes;return -ENOSYS;}
static int size_cache_get(void *ctx,const char *key,int64_t stamp,uint64_t *bytes)
{(void)ctx;return ciuki_win32_arp_cache_get(key,stamp,bytes);}
static void size_cache_put(void *ctx,const char *key,int64_t stamp,uint64_t bytes)
{(void)ctx;(void)ciuki_win32_arp_cache_put(key,stamp,bytes);}
/* cpaudit: the enumeration stops between keys once the panel closes. */
__attribute__((weak)) int ciuki_win32_uninstall_list_cancel(struct desk_uninstall_entry *out,unsigned cap,const volatile int *cancel)
{ (void)cancel; return ciuki_win32_uninstall_list(out,cap); }
static int registry_list(void *ctx,struct desk_uninstall_entry *out,unsigned cap)
{struct cp_main *m=ctx;return ciuki_win32_uninstall_list_cancel(out,cap,m ? &m->program_cancel : NULL);}
static int registry_check(void *ctx,const char *key)
{(void)ctx;return ciuki_win32_uninstall_registered(key);}
static int registry_run(void *ctx,const char *key)
{(void)ctx;return ciuki_win32_uninstall_run(key);}
static void settle_pause(void *ctx);
static int game_program(void *ctx,unsigned game,int remove,uint32_t *size)
{
    /* A removal also starts the desktop's Games menu rescan. The kernel's
     * shared catalogue reader refuses concurrent scans. Wait only on this
     * inventory worker, with a bound; removal retains its busy refusal.
     * Reinitialise every ABI input, even after an unsuccessful provider. */
    for(unsigned attempt=0;;attempt++) {
        struct ciuki_dosvm_command c={.version=CIUKI_DOSVM_VERSION,.size=sizeof(c)};
        c.launch.game=game;
        if(!ciuki_dosvm(remove ? CIUKI_DOSVM_GAME_REMOVE : CIUKI_DOSVM_GAME_QUERY,&c)) {
            *size=c.changed;return (int)c.state;
        }
        int error=errno;
        if(remove || error!=EBUSY || attempt==19)return -error;
        settle_pause(ctx);
    }
}
static void program_log(void *ctx,const char *line)
{
    (void)ctx;
#ifdef __i386__
    /* fx-accuninst: debug_write maps the newline to '.', so the record
     * ended "result=0." on the serial log; drop it as raw_log does. */
    size_t n=strlen(line);if(n && line[n-1]=='\n')n--;
    (void)ciuki_raw_debug_write((uint32_t)(uintptr_t)line,(uint32_t)n,0,0,0,0);
#else
    fputs(line,stderr);
#endif
}
static void forget_icon(void *ctx,const char *label)
{struct cp_main *m=ctx;cfg_icon_forget(&m->app.cfg,label);}
static int program_settings_wait(struct cp_main *m)
{
    for (;;) {
        settings_poll(m);
        if (!settings_busy(m)) return 0;
        struct pollfd fd={.fd=m->completion[0],.events=POLLIN};
        int r=poll(&fd,1,-1);
        if (r<0 && errno==EINTR) continue;
        if (r<0 || fd.revents&(POLLERR|POLLHUP|POLLNVAL)) return -EIO;
        struct ciuki_message token;
        r=ciuki_channel_recv(fd.fd,&token,DONTWAIT);
        if (!r || (r<0 && errno!=EINTR && errno!=EAGAIN)) return -EIO;
    }
}
static int program_save(void *ctx)
{
    struct cp_main *m=ctx;
    if (!m->writer_started) return -EIO;
    /* The legacy shortcut path waits synchronously, but still delivers any
     * earlier applet result before formatting and owns only its own write. */
    int result=program_settings_wait(m);if(result)return result;
    char *text=malloc(CFG_TEXT_MAX);if(!text)return -ENOMEM;
    size_t n=cfg_format(&m->app.cfg,text,CFG_TEXT_MAX);
    result=!n ? -EIO : cfg_writer_submit(&m->writer,text,n) ? -EIO : 0;free(text);
    if(result)return result;
    m->settings_owner=CP_SETTINGS_REMOVAL;m->remove_settings_done=0;
    result=program_settings_wait(m);
    return result ? result : -m->remove_settings_error;
}
/* fx-accuninst: the bundled title's machine registration, written by Setup
 * (configuration.c) and the first-boot games step (firstboot_games.c) in the
 * native Programs root, which the SYSTEM registry broker writes for an
 * administrator (sec-k06). Host harnesses never write a registry. */
static int unregister_game(void *ctx,unsigned game)
{
    (void)ctx;
    const char *package=cp_program_package(game);if(!package)return -EINVAL;
#ifdef __i386__
    struct reg_root *root=reg_open_root("Programs");
    if(!root)return errno==ENOENT ? 0 : -errno;
    char key[96];snprintf(key,sizeof(key),"Programs\\BundledGames\\%s",package);
    int e=0;
    for(unsigned attempt=0;attempt<3;attempt++){e=reg_delete(root,key,NULL) ? -errno : 0;if(e!=-EAGAIN)break;}
    reg_close_root(root);
    return e==-ENOENT ? 0 : e;
#else
    return 0;
#endif
}
/* fx-accuninst: the process clock (call 70) before an UninstallString runs,
 * and the live processes started since: the uninstaller's temporary copy. */
static uint64_t process_epoch(void *ctx)
{
    (void)ctx;
#ifdef __i386__
    uint8_t buffer[CIUKI_PROC_LIST_MIN];struct ciuki_proc_system sys;
    if(ciuki_proc_list(buffer,sizeof(buffer))<0)return 0;
    memcpy(&sys,buffer,sizeof(sys));return sys.version==CIUKI_PROC_VERSION ? sys.total_ticks : 0;
#else
    return 0;
#endif
}
static int process_newer(void *ctx,uint64_t epoch)
{
    (void)ctx;
#ifdef __i386__
    if(!epoch)return 0;
    size_t bytes=sizeof(struct ciuki_proc_system)+CIUKI_PROCESS_MAX*sizeof(struct ciuki_proc_record);
    uint8_t *buffer=malloc(bytes);if(!buffer)return -ENOMEM;
    int n=ciuki_proc_list(buffer,(uint32_t)bytes),live=n<0 ? -errno : 0;
    for(int i=0;i<n;i++){
        struct ciuki_proc_record r;memcpy(&r,buffer+sizeof(struct ciuki_proc_system)+(size_t)i*sizeof(r),sizeof(r));
        if(r.version==CIUKI_PROC_VERSION && r.start_tick>=epoch && r.state!=CIUKI_PROC_ZOMBIE && r.pid!=(uint32_t)getpid())live++;
    }
    free(buffer);return live;
#else
    (void)epoch;return 0;
#endif
}
/* fx-accuninst G1: the caller's own DOS Box programs (CIUKI_DOSVM_TITLE_*). */
static int dos_titles(void *ctx,char *text,unsigned cap)
{
    (void)ctx; if (!text || cap<16) return -EINVAL;
    struct ciuki_dosvm_command c={.version=CIUKI_DOSVM_VERSION,.size=sizeof(c)};
    c.text.buffer=(uint32_t)(uintptr_t)text; c.text.capacity=cap-1u;
    if (ciuki_dosvm(CIUKI_DOSVM_TITLE_LIST,&c)) return -errno;
    text[c.changed<cap ? c.changed : cap-1u]=0;
    return (int)c.reason;
}
static int dos_page(void *ctx,char *text,unsigned cap,const char *after,unsigned *more)
{
    (void)ctx;if(!text || cap<16 || !more || (after && strlen(after)>=32))return -EINVAL;
    struct ciuki_dosvm_command c={.version=CIUKI_DOSVM_TITLE_PAGE_VERSION,.size=sizeof(c)};
    c.text.buffer=(uint32_t)(uintptr_t)text;c.text.capacity=cap-1u;
    if(after)strcpy(c.name,after);
    if(ciuki_dosvm(CIUKI_DOSVM_TITLE_LIST,&c))return -errno;
    if(c.changed>=cap)return -EIO;text[c.changed]=0;*more=c.focused;
    return (int)c.reason;
}
static int dos_remove(void *ctx,const char *name,uint32_t *kib)
{
    (void)ctx; if (!name || strlen(name)>=sizeof(((struct ciuki_dosvm_command *)0)->name)) return -EINVAL;
    struct ciuki_dosvm_command c={.version=CIUKI_DOSVM_VERSION,.size=sizeof(c)};
    memcpy(c.name,name,strlen(name)+1);
    if (ciuki_dosvm(CIUKI_DOSVM_TITLE_REMOVE,&c)) return -errno;
    if (kib) *kib=c.changed;
    return 0;
}
static void settle_pause(void *ctx)
{(void)ctx;struct timespec t={.tv_sec=0,.tv_nsec=250000000};while(nanosleep(&t,&t) && errno==EINTR){}}
static struct cp_program_store programs={.root="",.size_cache_get=size_cache_get,.size_cache_put=size_cache_put,.registry_list=registry_list,.registry_page=registry_page,.registry_run=registry_run,.registry_check=registry_check,.registry_forget=registry_forget,.registry_manageable=registry_manageable,.game=game_program,.forget_icon=forget_icon,.persist=program_save,
    .unregister_game=unregister_game,.epoch=process_epoch,.newer=process_newer,.pause=settle_pause,
    .trace=program_log,.dos_titles=dos_titles,.dos_page=dos_page,.dos_remove=dos_remove};
static void scan_programs(void *ctx)
{
    struct cp_main *m=ctx; struct cp_program_store store=programs;
    store.ctx=m;store.cancel=&m->program_cancel; /* cpaudit */
    store.profile=profile_root_path(); /* sec-user-04 */
    uint64_t started=du_now();
    /* cpaudit: one complete inventory per scan (one registry enumeration,
     * one Start menu index); the page below and the focus search are slices
     * of it. A larger inventory keeps the bounded paged path. */
    int loaded=cp_program_inventory_load(&store);
    if(loaded<0 && loaded!=-ENOMEM){
        m->next_program_count=loaded;m->next_dos_state=store.dos_state;m->next_registry_state=store.registry_state;
        m->next_program_after=m->program_after;m->next_program_has_after=m->program_has_after;
        m->program_registry_reads=store.registry_reads;m->program_scan_ms=(unsigned)((du_now()-started)/1000000u);
        cp_program_inventory_release(&store);return;
    }
    m->next_program_count=cp_program_page(&store,m->program_next,CP_PROGRAM_MAX,m->program_has_after ? &m->program_after : NULL);
    m->next_dos_state=store.dos_state;m->next_registry_state=store.registry_state;
    m->next_program_after=m->program_after;m->next_program_has_after=m->program_has_after;
    int found=0;
    for(int i=0;m->program_has_focus && i<m->next_program_count;i++)
        if(desk_program_identity(&m->program_focus,&m->program_next[i]))found=1;
    if(m->program_has_focus && !found && m->next_program_count>=0){
        struct desk_uninstall_entry *page=calloc(CP_PROGRAM_MAX,sizeof(*page));
        struct desk_uninstall_entry *cursor=calloc(1,sizeof(*cursor));
        if(page && cursor){
            unsigned has_cursor=0;
            for(unsigned pages=0;pages<16384;pages++){
                int n=cp_program_page(&store,page,CP_PROGRAM_MAX,has_cursor ? cursor : NULL);
                if(n<0)break;
                for(int i=0;i<n;i++)if(desk_program_identity(&m->program_focus,page+i))found=1;
                if(!m->next_program_count && !has_cursor){
                    memcpy(m->program_next,page,(unsigned)n*sizeof(*page));m->next_program_count=n;
                    m->next_program_has_after=0;m->next_program_after=*cursor;
                }
                if(found){
                    memcpy(m->program_next,page,(unsigned)n*sizeof(*page));m->next_program_count=n;
                    m->next_program_has_after=has_cursor;m->next_program_after=*cursor;break;
                }
                if(!n || !page[0].inventory_more)break;
                *cursor=page[n-1];has_cursor=1;
            }
        }
        free(cursor);free(page);
    }
    m->program_registry_reads=store.registry_reads;m->program_scan_ms=(unsigned)((du_now()-started)/1000000u);
    cp_program_inventory_release(&store);
}
static void programs_poll(struct cp_main *m)
{
    if (cp_job_ready(&m->program_scan) && m->ui.capture<0 && !m->ui.dialog.kind) {
        cp_job_finish(&m->program_scan);
        m->program_after=m->next_program_after;m->program_has_after=m->next_program_has_after;
        m->program_count=m->next_program_count; m->programs_ready=1;
        if (m->program_count>0) memcpy(m->program_cache,m->program_next,(unsigned)m->program_count*sizeof(*m->program_next));
        /* fx-accuninst: what the list now shows, once per adopted scan
         * (open, Refresh, after a removal); entries only when they changed. */
        m->program_dos_state=m->next_dos_state;m->program_registry_state=m->next_registry_state;
        struct cp_program_store recorder=programs;recorder.log=program_log;recorder.dos_state=m->program_dos_state;
        cp_program_report(&recorder,m->program_cache,m->program_count,&m->program_digest);
        {   /* cpaudit: the scan's cost, one record per adopted scan */
            char line[160];snprintf(line,sizeof(line),"[control] programs scan ms=%u registry_reads=%u count=%d\n",
                m->program_scan_ms,m->program_registry_reads,m->program_count);program_log(m,line);
        }
        free(m->program_next); m->program_next=NULL;
        if (m->app.page==CP_UNINSTALL) cp_open(&m->app,CP_UNINSTALL);
        m->programs_requested=0;
    } else if (m->programs_requested && !m->program_scan.started && !m->registration_job.started && !m->setup_job.started && !m->remove_phase && !m->ui.dirty) {
        m->program_has_focus=!m->program_navigation && m->app.uninstall_selected<m->app.uninstall_count;
        if(m->program_has_focus)m->program_focus=m->app.uninstall[m->app.uninstall_selected];
        m->program_navigation=0;
        m->program_next=calloc(CP_PROGRAM_MAX,sizeof(*m->program_next));
        int error=m->program_next ? cp_job_start(&m->program_scan,scan_programs,m,notify_completion,m) : -ENOMEM;
        if (error) { free(m->program_next); m->program_next=NULL; m->programs_ready=1; m->program_count=error; m->programs_requested=0; }
    }
}
static int programs_page(void *ctx,int next)
{
    struct cp_main *m=ctx;
    if(m->program_scan.started || m->registration_job.started || m->remove_phase)return -EBUSY;
    if(next){if(m->program_count<=0 || !m->program_cache[0].inventory_more)return -ENOENT;
        m->program_after=m->program_cache[m->program_count-1];m->program_has_after=1;
    }else m->program_has_after=0;
    m->program_navigation=1;m->programs_ready=0;m->programs_requested=1;return 0;
}
/* cpaudit: the page asks for the inventory; a scan starts only when none was
 * adopted yet (first open) or Refresh/a change asked for one. Every other
 * rebuild shows the adopted list: rebuilds used to queue a new scan each. */
static int win32_uninstall_list(void *ctx,struct desk_uninstall_entry *out,unsigned cap)
{
    struct cp_main *m=ctx;
    if (!m->programs_ready) { m->programs_requested=1; return -EINPROGRESS; }
    if (m->program_count<0) return m->program_count;
    unsigned n=(unsigned)m->program_count<cap ? (unsigned)m->program_count : cap;
    memcpy(out,m->program_cache,n*sizeof(*out)); return (int)n;
}
/* Exact ownership has two completion-notified workers around an asynchronous
 * settings commit. Only icon changes and snapshot formatting belong to UI. */
static void remove_work(void *ctx)
{
    struct cp_main *m=ctx;
    m->remove_result=cp_program_remove_begin(&programs,&m->remove_entry);
    if(!m->remove_result && m->remove_entry.ownership[0])
        m->remove_result=cp_program_remove_load(&programs,&m->remove_entry,&m->remove_cleanup);
}
static void remove_commit_work(void *ctx)
{
    struct cp_main *m=ctx;
    m->remove_result=cp_program_remove_commit(&programs,&m->remove_entry,m->remove_cleanup,m->remove_result);
    m->remove_cleanup=NULL;
}
static void snapshot_forget_icon(void *ctx,const char *label)
{ cfg_icon_forget(ctx,label); }
static int settings_removal_snapshot(struct cp_main *m,const char *text,size_t length,char *out)
{
    if (!length || length>=CFG_TEXT_MAX) { errno=ENOSPC;return -1; }
    if (!m->remove_cleanup) { memcpy(out,text,length);return (int)length; }
    /* Regional Apply merges from disk, which may still contain the icons
     * removed by the in-flight snapshot. Preserve its edits and remove only
     * those same exact owned identities from the deferred applet snapshot. */
    struct ciuki_settings *cfg=malloc(sizeof(*cfg));
    if (!cfg) { errno=ENOMEM;return -1; }
    cfg_defaults(cfg);cfg_parse(cfg,text,length);
    struct cp_program_store store={.ctx=cfg,.forget_icon=snapshot_forget_icon};
    cp_program_remove_icons(&store,m->remove_cleanup);
    size_t n=cfg_format(cfg,out,CFG_TEXT_MAX);free(cfg);
    if (!n) { errno=ENOSPC;return -1; }
    return (int)n;
}
static int program_remove(void *ctx,const struct desk_uninstall_entry *r)
{
    struct cp_main *m=ctx; if (m->program_scan.started || m->registration_job.started || m->remove_phase) return -EBUSY;
    programs.ctx=ctx;
    programs.profile=profile_root_path(); /* sec-user-04: per-user shortcuts too */
    /* fx-accuninst: the confirmed request, before an uninstaller or the
     * kernel removal starts (the result record follows it). */
    char line[160],name[64];snprintf(name,sizeof(name),"%s",r->name);
    for(char *p=name;*p;p++)if((unsigned char)*p<32 || *p==127)*p='?';
    snprintf(line,sizeof(line),"[control] remove begin kind=%s name=%s\n",cp_program_kind(r->kind),name);program_log(ctx,line);
    m->remove_entry=*r; m->remove_result=0;m->remove_phase=1;m->remove_cleanup=NULL;
    int e=cp_job_start(&m->remove_job,remove_work,m,notify_completion,m);
    if(e)m->remove_phase=0;
    return e ? e : -EINPROGRESS;
}
static void removal_poll(struct cp_main *m)
{
    if(!m->remove_phase || m->ui.capture>=0 || m->ui.dialog.kind)return;
    if(m->remove_phase==1 || m->remove_phase==3){
        if(!cp_job_ready(&m->remove_job))return;
        cp_job_finish(&m->remove_job);
        if(m->remove_phase==1 && !m->remove_result && m->remove_cleanup)m->remove_phase=4;
    }
    if(m->remove_phase==4){
        /* Adopt earlier applet saves first; Regional Settings merges into cfg
         * only at completion. Never queue a stale removal snapshot over it. */
        if(settings_busy(m))return;
        cp_program_remove_icons(&programs,m->remove_cleanup);
        char *text=malloc(CFG_TEXT_MAX);size_t n=text ? cfg_format(&m->app.cfg,text,CFG_TEXT_MAX) : 0;
        m->remove_result=!text ? -ENOMEM : !n || !m->writer_started || cfg_writer_submit(&m->writer,text,n) ? -EIO : 0;
        free(text);m->remove_phase=2;m->remove_settings_done=0;
        if(!m->remove_result)m->settings_owner=CP_SETTINGS_REMOVAL;
    }
    if(m->remove_phase==2){
        if(!m->remove_result && !m->remove_settings_done)return;
        if(!m->remove_result && m->remove_settings_error)m->remove_result=-m->remove_settings_error;
        int e=cp_job_start(&m->remove_job,remove_commit_work,m,notify_completion,m);
        if(!e){m->remove_phase=3;return;}
        /* No worker: leave the durable intent for a later removal retry. */
        free(m->remove_cleanup);m->remove_cleanup=NULL;m->remove_result=e;
    }
    int result=m->remove_result;
    if(!m->remove_entry.ownership[0])result=cp_program_remove_finish(&programs,&m->remove_entry,result);
    m->remove_phase=0;
    struct cp_program_store recorder=programs;recorder.log=program_log;
    cp_program_record(&recorder,&m->remove_entry,result);
    cp_program_removed(&m->app,result);
}
static int dos_programs_state(void *ctx) { return ((struct cp_main *)ctx)->program_dos_state; }
static int windows_programs_state(void *ctx) { return ((struct cp_main *)ctx)->program_registry_state; }
/* cpaudit: Refresh re-reads the inventory and keeps the shown list meanwhile. */
static int programs_refresh(void *ctx)
{ struct cp_main *m=ctx; if(m->program_scan.started)return -EBUSY; m->programs_requested=1; return 0; }
static int programs_scanning(void *ctx)
{ struct cp_main *m=ctx; return m->program_scan.started || m->programs_requested; }
static void programs_changed(void *ctx)
{ struct cp_main *m=ctx; m->programs_ready=0; m->programs_requested=1; (void)apply(ctx,DESK_SETTINGS_PROGRAMS,0,0); }
static void registration_work(void *ctx)
{
    struct cp_main *m=ctx;struct cp_program_store store=programs;store.profile=profile_root_path();
    m->registration_result=cp_program_import(&store,m->registration_path);
}
static void registration_poll(struct cp_main *m)
{
    if(!cp_job_ready(&m->registration_job) || m->ui.capture>=0 || m->ui.dialog.kind)return;
    cp_job_finish(&m->registration_job);
    if(!m->registration_result)programs_changed(m);
    struct du_widget *status=du_get(&m->ui,3);
    if(status){du_set_text(status,m->registration_result ? _("Program registration failed. Check the manifest and files.") : _("Program registered."));du_invalidate(&m->ui,status->box);}
}
static int program_install(void *ctx,const char *path)
{
    struct cp_main *m=ctx;
    if(m->registration_job.started || m->remove_phase)return -EBUSY;
    const char *ext=strrchr(path,'.');
    if(ext && !strcasecmp(ext,".ciuki-owned")){
        if(strlen(path)>=sizeof(m->registration_path))return -ENAMETOOLONG;
        strcpy(m->registration_path,path);
        int result=cp_job_start(&m->registration_job,registration_work,m,notify_completion,m);
        return result ? result : -EINPROGRESS;
    }
    if(!cp_program_installer(path))return -EINVAL;
    struct ciuki_message request;
    unsigned n=(unsigned)strlen(path),t=7;
    desk_message(&request,DESK_LAUNCH,16+t+n);
    desk_put32(request.data+4,++m->serial);desk_put32(request.data+8,t);
    memcpy(request.data+12,"install",t);desk_put32(request.data+12+t,n);
    memcpy(request.data+16+t,path,n);
    int result=du_window_queue(&m->window,&request);if(!result)m->install_serial=m->serial;return result;
}
#include "start_menu_io.inc"
#include "setup_io.inc"
static uint64_t control_deadline(struct cp_main *m)
{
    uint64_t next=du_next_deadline(&m->ui);
    if (m->tick_next && m->tick_next<next) next=m->tick_next;
    if (m->window.configured && m->app.page==CP_DISPLAY && !m->engine_serial && !m->app.mode_state && m->engine_next<next)
        next=m->engine_next;
    return next;
}
/* Input, decoder and all other applet jobs are in the same event wait set. */
static int control_run(struct cp_main *m)
{
    for (;;) {
        int r = du_window_turn(&m->window, du_now());
        if (r <= 0) return r;
        idle(m);
        /* idle may finish a deferred Close. Queue its protocol request before
         * sleeping; du_window_close() itself only changes closing state. */
        if (m->window.closing==1 && m->window.count<16) continue;
        uint64_t mono = du_now(), next = control_deadline(m);
        int timeout = cp_display_wait_ms(mono, next);
        if (startup_runnable(m)) timeout = 0;   /* fx-animfluid round 4: the next deferred load, after pending input */
        if (m->ui.dirty && m->window.configured && !m->window.swap_sent && !m->window.present_pending && m->window.count < 16) continue;
        struct pollfd fds[3] = {
            {.fd = m->window.channel, .events = POLLIN | (m->window.count ? POLLOUT : 0)},
            {.fd = cp_decoder_fd(), .events = POLLIN},
            {.fd = m->completion[0], .events = POLLIN}
        };
        display_log(m, next != UINT64_MAX ? "timer" : "event");
        r = poll(fds, 3, timeout);
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        if ((fds[0].revents | fds[1].revents | fds[2].revents) & POLLNVAL) { errno = EBADF; return -1; }
        if (fds[1].revents & POLLIN) cp_preview_ready(&m->app);
        if ((fds[1].revents | fds[2].revents) & (POLLERR | POLLHUP)) { errno = EIO; return -1; }
        if (fds[2].revents & POLLIN) {
            struct ciuki_message token;
            /* One token is enough; further queued publications stay readable.
             * No producer can race a reset or lose the transition to sleep. */
            r=ciuki_channel_recv(fds[2].fd,&token,DONTWAIT);
            if (!r) { errno=EIO;return -1; }
            if (r<0 && errno!=EAGAIN && errno!=EINTR) return -1;
        }
    }
}

#include "internet_history.h"
static int internet_clear(void *ctx)
{
    /* sec-user-05: the browser profile of this session (sdk/netsurf chrome.c). */
    (void)ctx;char own[200];const char *path=profile_data(own,sizeof(own),"NetSurf",1);
    if(!path && profile_root_path()){errno=EACCES;return -1;}
    return internet_history_clear(path ? path : "/Documents/NetSurf");
}
static int internet_read(void *ctx,struct cp_internet_options *o)
{ (void)ctx;return internet_load(INTERNET_OPTIONS_PATH,o); }
static int internet_write(void *ctx,const struct cp_internet_options *o)
{
    struct cp_internet_options *previous=malloc(sizeof(*previous));if(!previous) { errno=ENOMEM;return -1; }
    if(internet_load(INTERNET_OPTIONS_PATH,previous)) { free(previous);return -1; }
    int denied=!self_admin(ctx) && (previous->advisor!=o->advisor || previous->unrated!=o->unrated ||
       memcmp(previous->ratings,o->ratings,sizeof(o->ratings)) || strcmp(previous->approved,o->approved));
    if(!denied) { free(previous);return internet_save(INTERNET_OPTIONS_PATH,o); }
    /* fx-settings-save: a standard user's own options are still saved; only
     * the Content Advisor change (machine policy) is refused (EPERM). */
    struct cp_internet_options *own=malloc(sizeof(*own));
    int result=own ? 0 : -1;
    if(own) { *own=*o;internet_machine_fields(own,previous);result=internet_save(INTERNET_OPTIONS_PATH,own);memset(own,0,sizeof(*own));free(own); }
    free(previous);
    if(!result) errno=EPERM;
    return -1;
}
/* cpaudit: Default Programs on its worker, through the G8 registry service. */
static int defaults_get(void *ctx,uint32_t root,const char *key,const char *name,char *out,unsigned cap)
{(void)ctx;return fm_registry_root_get(root,key,name,out,cap);}
static int defaults_set(void *ctx,uint32_t root,const char *key,const char *name,const char *value)
{(void)ctx;return fm_registry_root_set(root,key,name,value);}
static int defaults_enum(void *ctx,uint32_t root,const char *key,unsigned index,char *out,unsigned cap)
{(void)ctx;return fm_registry_root_enum(root,key,index,out,cap);}
static int defaults_associate(void *ctx,const char *file,const char *program)
{(void)ctx;return fm_associate(file,program);}
static int defaults_exists(void *ctx,const char *program)
{(void)ctx;struct stat st;return !stat(program,&st) && S_ISREG(st.st_mode);}
static void defaults_work(void *ctx)
{
    struct cp_main *m=ctx;fm_registry_exchange=desk_w32_exchange;
    const struct cp_defaults_ops ops={.ctx=m,.get=defaults_get,.set=defaults_set,.enumerate=defaults_enum,
        .associate=defaults_associate,.exists=defaults_exists};
    if(m->defaults_apply)(void)cp_defaults_apply(&ops,&m->defaults_result,m->defaults_selected);
    else (void)cp_defaults_read(&ops,&m->defaults_result);
}
static int defaults_begin(void *ctx,const int *selected)
{
    struct cp_main *m=ctx;if(m->defaults_job.started)return -EBUSY;
    m->defaults_apply=selected!=NULL;
    if(selected){memcpy(m->defaults_selected,selected,sizeof(m->defaults_selected));m->defaults_result=m->app.defaults;}
    else memset(&m->defaults_result,0,sizeof(m->defaults_result));
    return cp_job_start(&m->defaults_job,defaults_work,m,notify_completion,m);
}
static int defaults_poll(void *ctx,struct cp_defaults_view *out)
{
    struct cp_main *m=ctx;if(!cp_job_ready(&m->defaults_job))return 0;
    cp_job_finish(&m->defaults_job);*out=m->defaults_result;return 1;
}
static int internet_programs(void *ctx)
{
    struct cp_main *m=ctx;struct ciuki_message request;
    const char *name="files";char arg[40];snprintf(arg,sizeof(arg),"--file-action=%d:",FILES_TYPES);
    unsigned t=strlen(name),n=strlen(arg);
    desk_message(&request,DESK_LAUNCH,16+t+n);desk_put32(request.data+4,++m->serial);
    desk_put32(request.data+8,t);memcpy(request.data+12,name,t);
    desk_put32(request.data+12+t,n);memcpy(request.data+16+t,arg,n);
    return du_window_queue(&m->window,&request);
}
/* Shared production lifecycle: the host integration test uses these same paths. */
static int panel_print_text(void *ctx, const char *title, const char *text, size_t bytes)
{
    struct cp_main *m = ctx;
    return cp_panel_print_text(&m->printing, &m->ui, title, text, bytes);
}
static void panel_print_event(struct du_ui *u, const struct du_event *e, void *ctx)
{
    struct cp_app *a = ctx;
    struct cp_main *m = a->host.ctx;
    if (!cp_panel_print_event(m->printing, u, e)) m->panel_event(u, e, ctx);
}
static void panel_toolkit_attach(struct cp_main *m)
{
    m->panel_event = m->ui.event; m->ui.event = panel_print_event;
    /* control_run waits on this applet's completion channel. Toolkit jobs
     * (Print and icon workers) must ring the same channel. */
    m->ui.wake = notify_completion; m->ui.wake_ctx = m;
}
/* fx-bc-ux1 (BT-14): the registered owner of the user's Desktop root, shown on
 * System Properties > General as Windows 98's "Registered to" (fx-noregister:
 * Welcome no longer records it; the row appears when a value is present). */
static void registration_load(struct cp_host *h)
{
#ifndef __i386__
    /* Host harnesses never read a registry (see unregister_game): main.c is
     * linked into them without libreg. */
    (void)h;
#else
    struct reg_root *root=reg_open_root("Desktop"); if (!root) return;
    /* fx-animfluid round 4: both values from the open's snapshot (reg_hold);
     * each unheld read refreshed the root before the window was created. */
    if (reg_hold(root)) { reg_close_root(root); return; }
    size_t n=sizeof(h->registered_owner);
    if (reg_get_string(root,WELCOME_REGISTRATION_KEY,WELCOME_OWNER_VALUE,h->registered_owner,&n)) h->registered_owner[0]=0;
    n=sizeof(h->registered_organization);
    if (reg_get_string(root,WELCOME_REGISTRATION_KEY,WELCOME_ORGANIZATION_VALUE,h->registered_organization,&n)) h->registered_organization[0]=0;
    reg_close_root(root);
#endif
}
static int control_init(struct cp_main *m,int channel,int page,unsigned game,const char *set_wallpaper)
{
    if (completion_start(m)) { return 1; }
    m->network_worker.notify=notify_completion; m->network_worker.notify_ctx=m; /* fx-uaccounts */
    snprintf(m->settings_temp,sizeof(m->settings_temp),"%s.cpl",profile_settings());
    m->writer.notify=notify_completion; m->writer.notify_ctx=m;
    m->writer.after_write=cfg_write_icons;
    m->writer_started=!cfg_writer_start(&m->writer,profile_settings(),m->settings_temp);
    struct cp_host *h = &m->app.host;
    h->settings_begin=settings_begin; h->settings_end=settings_end;
    h->print_text = panel_print_text;
    h->font_catalog=font_catalog;h->font_install=font_install;h->font_remove=font_remove;
    h->pci_present=pci_present; h->w32_registry=desk_w32_exchange;   /* fx-voodoo12 round 3, fx-integfix6 */
    h->windows_file=windows_file;   /* fx-voodoo12 round 5, fx-integfix6 */
    h->user_begin=user_begin; h->user_poll=user_poll;
    if (profile_root_path() && accounts_sys) accounts_attach(h); /* sec-user-04 */
#ifdef __i386__
    if (profile_root_path()) { h->power_machine_load=power_machine_load; h->power_machine_save=power_machine_save; } /* sec-k08 */
#endif
    h->menu_begin=menu_begin_io;h->menu_poll=menu_poll_io;h->menu_explore=menu_explore;
    h->pack_scan=pack_scan; h->pack_root_models=pack_root_models; h->pack_preview_root=pack_preview_root; h->pack_preview=pack_preview; h->pack_preview_child=pack_preview_child; h->device_children=device_children; h->device_children_page=device_children_page;
    h->pack_restart=pack_restart; h->restart=restart_computer; /* fx-ndis round 33 */ h->pack_install=pack_install; h->pack_cancel=pack_cancel; h->pack_remove=pack_remove; h->pack_remove_exact=pack_remove_exact; h->pack_details=pack_details; h->pack_service_deleted=pack_service_deleted; h->network_adapter_name=network_adapter_name; h->pack_control=pack_control;
    h->pack_component_models=pack_component_models; h->pack_preview_component=pack_preview_component; h->pack_components=pack_components; h->pack_virtual_adapters=pack_virtual_adapters; /* fx-ndis round 31 */
    h->pack_configure=pack_configure; h->pack_adapters=pack_adapters; /* fx-ndis round 32 */
    h->pack_havedisk_pending=pack_havedisk_pending; h->pack_havedisk_answer=pack_havedisk_answer; /* fx-ndis round 33 (agent D) */
    h->startup_list=startup_list; h->startup_enable=startup_enable;
    h->programs_page=programs_page; h->programs_refresh=programs_refresh; h->programs_scanning=programs_scanning; h->uninstall_list=win32_uninstall_list; h->program_remove=program_remove; h->log=program_log;
    h->dos_programs_state=dos_programs_state;h->windows_programs_state=windows_programs_state;
    h->program_install=program_install;h->programs_changed=programs_changed;
    h->setup_begin=setup_begin_io; h->setup_poll=setup_poll_io;
    h->sound_validate=sound_validate; h->sound_schemes=sound_schemes; h->sound_scheme=sound_scheme;
    h->load_sounds = load_sounds; h->save_sounds = save_sounds; h->load = load; h->save = save; h->wallpapers = wallpapers; h->decode_begin = decode_begin; h->decode_poll = decode_poll; h->decode_cancel = decode_cancel; h->mixer = mixer; h->apply = apply; h->now = now; h->time_zone = time_zone; h->internet_time = internet_time; h->ctx = m;
    h->display = display_query;
    h->internet_clear_history=internet_clear;h->internet_load=internet_read;h->internet_save=internet_write;
    h->internet_programs=internet_programs;
    h->defaults_begin=defaults_begin;h->defaults_poll=defaults_poll;   /* cpaudit */
    h->display = display_query; h->monitor=monitor_query; h->refresh_rates=refresh_query;h->refresh_request=refresh_request_query;
    h->network_begin=network_begin; h->network_poll=network_poll;
    if(cp_provider_available()) { h->provider_begin=provider_start;h->provider_poll=provider_result; }
    h->mm_begin=multimedia_start;h->mm_poll=multimedia_result;
    h->sf_begin=soundfont_start;h->sf_poll=soundfont_result;
    h->np_begin=network_admin_start;h->np_poll=network_admin_result;
    h->nw_begin=netware_password_start;h->nw_poll=netware_password_result;   /* fx-pointprint round c26 */
    h->dun_begin=dialup_start;h->dun_poll=dialup_result;h->notify=control_notify;
    h->cert_begin=certificate_start;h->cert_poll=certificate_result;
    h->engine=engine_query; h->engine_info=generic_engine_query; h->render3d_info=render3d_query; h->accel_retry=accel_retry;
    h->network=network_query; h->power=open_power; h->power_status=read_power_status; h->power_events=read_power_events; h->power_capabilities=power_capabilities;
    h->backlight_get=read_backlight; h->backlight_set=write_backlight;   /* fx-powerdisp */ h->log_read=log_read;
    h->open_applet=open_applet; h->open_telephony=open_telephony; h->disk_management=disk_management; h->network=network_query; h->power=open_power; h->power_status=read_power_status; h->log_read=log_read;
    h->autoplay_list=autoplay_list; h->autoplay_forget=autoplay_forget;
    h->save_async=1; h->fonts_async=1; h->mixer_async=1; h->job_notify=notify_completion;
    h->deferred_start=1;   /* fx-animfluid round 4: Home's first frame before any load (startup_poll) */
    h->audio_diagnostics = audio_query; h->capture_caps=capture_caps; h->audio_endpoint=audio_endpoint; h->touchpad_query=touchpad_query; h->audio_line=audio_line; h->multimedia_open=multimedia_open;h->sharing_open=sharing_open;
    h->codec_begin=codec_begin;h->codec_poll=codec_poll_io;
    h->game_begin=game_begin;h->game_poll=game_poll_result;
    h->joystick = joystick_request; h->joystick_save_game = joystick_save_game; h->devices = devices; h->isa_resources=isa_resources; h->pccard = pccard; h->pccard_setting = pccard_setting; h->pccard_config = pccard_config; h->firmware = firmware; h->hwid_name = hwid_name; h->hwid_subsys_name = hwid_subsys_name; h->usb_hwid_name = usb_hwid_name; h->monotonic = monotonic; h->boot_load = boot_load; h->boot_save = boot_save;
    h->hw_load = hw_load; h->hw_save = hw_save; h->boot_serial = boot_serial; h->pager_status = pager_status; h->perf_load = perf_load; h->perf_save = perf_save; h->memory = memory_query; h->driver_catalog = driver_catalog;

    const char *display = getenv("CIUKI_DISPLAY");
    h->screen_w = 1024; h->screen_h = 768;
    if (display) { char *end; long w = strtol(display, &end, 10); if (*end == 'x' && w >= 320 && w <= 2048) { h->screen_w = (uint32_t)w; h->screen_h = (uint32_t)strtol(end + 1, NULL, 10); } }
    struct utsname u;
    if (!uname(&u)) { snprintf(h->version, sizeof(h->version), "%s", u.version); snprintf(h->build, sizeof(h->build), "%s", u.release); snprintf(h->machine, sizeof(h->machine), "%s", u.machine); }
    registration_load(h);   /* fx-bc-ux1 */
    static uint8_t buffer[CIUKI_PROC_LIST_MIN + CIUKI_PROCESS_MAX * sizeof(struct ciuki_proc_record)];
    if (ciuki_proc_list(buffer, sizeof(buffer)) > 0) {
        struct ciuki_proc_system sys; memcpy(&sys, buffer, sizeof(sys));
        if (sys.version == CIUKI_PROC_VERSION) { h->mem_total_k = (uint64_t)sys.usable_pages * 4u; h->mem_free_k = (uint64_t)sys.free_pages * 4u; h->processes = sys.processes; }
    }
    int width,height; panel_size(&width,&height);
    if (width>(int)h->screen_w-16) width=CP_WIDTH;
    if (height>(int)h->screen_h-100) height=CP_HEIGHT;
    m->saved_w=width; m->saved_h=height; m->window_title=NULL;
    if ((!cp_display_page(page) && page!=CP_ADAPTER && page!=CP_FONTS ? du_window_open_resizable(&m->window, &m->ui, channel, width, height, _("Control Panel"), CP_WIDTH, CP_HEIGHT) :
         du_window_open(&m->window, &m->ui, channel, CP_WIDTH, CP_HEIGHT, _("Control Panel")))) {
        fprintf(stderr, "Control Panel: desktop connection failed: %s\n", strerror(errno));
        if (m->writer_started) cfg_writer_stop(&m->writer);
        completion_stop(m); free(m->hwid_pci); free(m->hwid_usb); return 1;
    }
    du_help_topic(&m->ui, "control");   /* G15: F1 opens this program's Help topic */
    m->window.message = on_message; m->window.close_request = close_request; m->window.user = m;
    m->window.notify_event = control_notify_event;   /* fx-notify: device notifications open Device Manager */
    if (cp_attach(&m->app, &m->ui, game ? CP_HOME : page)) {
        du_window_destroy(&m->window); if (m->writer_started) cfg_writer_stop(&m->writer); completion_stop(m); free(m->hwid_pci); free(m->hwid_usb); return 1;
    }
    panel_toolkit_attach(m);
    if (game) cp_game_open(&m->app,game);
    if (set_wallpaper) {
        int error=cp_wallpaper_set(&m->app,set_wallpaper);
        if (error) fprintf(stderr,"control: wallpaper could not be applied: %s\n",strerror(-error));
    }
    if (du_file_icons_start(m->ui.wake, m->ui.wake_ctx)) fprintf(stderr,"control: icon worker unavailable\n");   /* fx-exeicons */
    return 0;
}
static void control_destroy(struct cp_main *m)
{
    m->program_cancel=1; /* cpaudit: a closed panel does not wait for a whole inventory */
    du_file_icons_stop();
    cp_decoder_stop();
    codec_stop(m);
    cp_job_finish(&m->users_worker.job);
    cp_job_finish(&m->accounts_job); cpa_wipe(&m->accounts_request,sizeof(m->accounts_request)); /* sec-user-04 */
    lgn_client_close(&accounts_link);
    cp_job_finish(&m->menu_job);
    cp_job_finish(&m->game_job);
    cp_job_finish(&m->setup_job);
    codec_stop(m);
    cp_job_finish(&m->display_status.job);
    cp_job_finish(&m->mm_job);
    cp_job_finish(&m->defaults_job);   /* cpaudit */
    cp_job_finish(&m->sf_job);
    cp_job_finish(&m->np_job);cp_provider_wipe(&m->np_request,sizeof(m->np_request));
    cp_job_finish(&m->dun_job);cp_provider_wipe(&m->dun_request,sizeof(m->dun_request));
    cp_job_finish(&m->provider_job);cp_provider_wipe(&m->provider_request,sizeof(m->provider_request));
    cp_job_finish(&m->cert_job);
    free(m->setup_cfg);
    cp_job_finish(&m->registration_job);cp_job_finish(&m->remove_job);free(m->remove_cleanup);m->remove_cleanup=NULL;
    cp_job_finish(&m->program_scan); free(m->program_next);
    cp_job_finish(&m->assets);
    if (!m->assets_ready) { free(m->pci_cache); free(m->usb_cache); }
    if (m->writer_started) cfg_writer_stop(&m->writer);
    settings_end(m);
    free(m->settings_next);m->settings_next=NULL;
    network_worker_stop(&m->network_worker);
    cp_detach(&m->app); completion_stop(m); du_window_destroy(&m->window); free(m->hwid_pci); free(m->hwid_usb);
}
int main(int argc, char **argv)
{
    int channel = 3, page = CP_HOME;
    const char *set_wallpaper=NULL,*install_soundfont=NULL;
    unsigned game=0;
    for (int i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "--channel-fd=", 13)) {
            char *end; long n = strtol(argv[i] + 13, &end, 10);
            if (!argv[i][13] || *end || n < 3 || n >= 128) return 2;
            channel = (int)n;
        } else if(!strcmp(argv[i],"--areatest-observe")) {if(setenv("CIUKI_AREATEST_OBSERVE","1",1))return 2;}
        else if (!strncmp(argv[i], "--panel=", 8)) page = cp_page_index(argv[i] + 8);
        else if (!strncmp(argv[i],"--set-wallpaper=",16)) { set_wallpaper=argv[i]+16; page=CP_DISPLAY; }
        else if (!strncmp(argv[i],"--install-soundfont=",20)) {install_soundfont=argv[i]+20;page=CP_MULTIMEDIA;}
        else if (!strncmp(argv[i],"--game=",7)) {
            char *end;unsigned long n=strtoul(argv[i]+7,&end,10);
            if (!argv[i][7] || *end || !n || n>DESK_GAME_COUNT) return 2;
            game=(unsigned)n;page=CP_JOYSTICK;
        } else if (argv[i][0] == '/' && cp_accwiz_file(argv[i]) == CP_ACCESS) page = CP_ACCESS;   /* fx-bc-acc1: a .acw file */
        else return 2;
    }
    if (page==CP_MODEMS || page==CP_TELEPHONY) {
        /* Start > Settings > Modems/Telephony opens only the sheet */
        ciuki_pid_t pid;
        if (telephony_spawn(page==CP_MODEMS,&pid)) return 1;
        telephony_wait((void *)(intptr_t)pid);
        return 0;
    }
    struct cp_main *m = calloc(1, sizeof(*m));
    if (!m) return 1;
    /* fx-animfluid: what the Control Panel's own start costs before its
     * first frame (the toolkit's "[deskui] startup" and "first-frame" records
     * and the desktop's "[desktop] first-frame name=control" carry the rest). */
    uint64_t init_begin=du_now();
    m->startup_init_ns=init_begin;
    if (control_init(m,channel,page,game,set_wallpaper)) { free(m); return 1; }
    {
        struct du_icon_stats icons; du_icon_snapshot(&icons);
        fprintf(stderr,"[control] startup pid=%u page=%d init_us=%llu icon_reads=%llu icon_bytes=%llu icons_decoded=%u\n",
                (unsigned)getpid(),page,(unsigned long long)((du_now()-init_begin)/1000u),
                (unsigned long long)icons.read_requests,(unsigned long long)(icons.store_bytes+icons.portrait_bytes),(unsigned)icons.decoded);
        /* fx-animfluid round 3: where cp_attach's time goes (the trial
         * machine shows about 300 ms between the window and its first
         * paint for every page, boots 38-40). */
        const uint32_t *s=m->app.startup_us;
        fprintf(stderr,"[control] startup-detail pid=%u page=%d settings_us=%u inventory_us=%u hardware_us=%u sounds_us=%u wallpapers_us=%u mixer_us=%u page_us=%u deferred=%d\n",
                (unsigned)getpid(),page,(unsigned)s[0],(unsigned)s[1],(unsigned)s[2],(unsigned)s[3],(unsigned)s[4],(unsigned)s[5],(unsigned)s[6],
                m->app.startup_deferred);
    }
    if(install_soundfont)cp_soundfont_install(&m->app,install_soundfont);
    int r = control_run(m);
    control_destroy(m); free(m);
    return r < 0 ? 1 : 0;
}
