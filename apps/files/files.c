/* SPDX-License-Identifier: MIT
 * Files entry point: desktop channel, native VFS, program launching. */
/* Host socket enumerators and the profile lock precede the guest ABI. */
#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include "../control/profile_lock.h"
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#endif
#include "app.h"
#include "../areatest/points.h"
#include "../desktop/caption.h"
#ifdef __clang__
#pragma clang diagnostic pop
#endif
#include "folder_window.h"
#include "dos_vfs.h"
#include <ciuki/dosvm.h>
#include "cleanup.h"
#include "disk_tools.h"
#include "../desktop/autoplay.h"
#include <ciuki/media.h>
#include <ciuki/fileinfo.h>
#include <fcntl.h>
#include "../desktop/catalog.h"
#include <ciuki/spawn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <locale.h>
#include <sys/wait.h>
#include <unistd.h>
#include <time.h>
#include "../desktop/tz_env.h"
#include "../dosbox/program.h"
#include "../dosbox/properties.h"
#include "../desktop/profile.h" /* sec-user-05 */
#include "../desktop/builtin_link.h"
#include "../desktop/settings_catalog.h" /* fx-explorer: DESK_SETTINGS_FOLDER_CLICK */
#include "builtin_source.h"
#include "../sysrecovery/recovery.h" /* fx-bc-st2: System Recovery set requests */
/* fx-bc-st2: weak, so host builds of Files without the Registry Checker
 * client (the desktop replay) link; the image links regcheck.c. */
extern int rc_recovery_capture(unsigned) __attribute__((weak));
extern int rc_recovery_status(struct rc_recovery *) __attribute__((weak));
#include "people.h"
#include "zip.h"
#include "l10n.h"

#define CHECKPOINT_SERIAL 0xf2310000u

struct files_main { struct fm_dos_vfs dos; struct files_app app; struct du_ui ui; struct du_window window; int checkpoint, sent; uint32_t launch_serial; char title[DESK_TITLE_MAX + 1];
    char folder_path[FM_PATH]; int folder_published, folder_kind;
};

/* CiukNote is a window: only the desktop can give it a channel and the display grants, so Files
 * asks it (protocol v2 LAUNCH with the path as the single argument; the desktop honours this for
 * /Programs/ciuknote from a Files it launched). The answer, TASK_RESULT, arrives later: 0 here means
 * the request was queued. Everything else is spawned directly, as before. */
static int launch_window(struct files_main *m, const char *name, const char *path)
{
    size_t length = strlen(name), n = strlen(path);
    if (n > DESK_ARG_MAX) return -ENAMETOOLONG;
    for (size_t i = 0; i < n; i++) if ((unsigned char)path[i] < 32 || path[i] == 127) return -EINVAL;   /* the wire refuses control characters */
    struct ciuki_message msg;
    desk_message(&msg, DESK_LAUNCH, (unsigned)(12 + length + (n ? 4 + n : 0)));
    if (!++m->launch_serial) ++m->launch_serial;
    desk_put32(msg.data + 4, m->launch_serial); desk_put32(msg.data + 8, (uint32_t)length);
    memcpy(msg.data + 12, name, length);
    if (n) { desk_put32(msg.data + 12 + length, (uint32_t)n); memcpy(msg.data + 16 + length, path, n); }
    return du_window_queue(&m->window, &msg) ? -errno : 0;
}

uint32_t files_registry_exchange(const void *,uint32_t,void *,uint32_t,uint32_t *);
static int shell_open(struct files_app *a,const char *path)
{ return launch_window(a->user,"shell-open",path); }
/* fx-pif: the DOS Box's own sheet of an MS-DOS program, without starting it. */
static int dos_settings(struct files_app *a,const char *path)
{
    char argument[DESK_ARG_MAX+1];
    int n=snprintf(argument,sizeof(argument),"--settings=%s",path);
    if (n<0 || (size_t)n>=sizeof(argument)) return -ENAMETOOLONG;
    return launch_window(a->user,"dosbox",argument);
}
static int target_open(struct files_app *a,const char *target)
{
    char argument[DESK_ARG_MAX+1];
    int n=snprintf(argument,sizeof(argument),"--select=%s",target);
    if (n<0 || (size_t)n>=sizeof(argument)) return -ENAMETOOLONG;
    return launch_window(a->user,"files",argument);
}
static int dos_command_settings(struct files_app *a,const char *command)
{
    char argument[DESK_ARG_MAX+1];
    int n=snprintf(argument,sizeof(argument),"--settings-command=%s",command);
    if (n<0 || (size_t)n>=sizeof(argument)) return -ENAMETOOLONG;
    return launch_window(a->user,"dosbox",argument);
}
static int sharing(struct files_app *a,const char *path)
{
    char argument[DESK_ARG_MAX+1];int n=snprintf(argument,sizeof(argument),"folder:%s",path);
    if (n<0 || (size_t)n>=sizeof(argument)) return -ENAMETOOLONG;
    return launch_window(a->user,"netshare",argument);
}
static int shell_record(struct files_app *a,const struct desk_launch_record *record)
{
    struct files_main *m=a->user;
    uint8_t *bytes=malloc(DESK_LINK_BYTES); if (!bytes) return -ENOMEM;
    unsigned n=desk_link_encode_handoff(record,bytes,DESK_LINK_BYTES);   /* the one writer that may name documents */
    if (!n) { free(bytes); return -EINVAL; }
    /* fx-settings-save-2: a hand-off file of the session, in its personal
     * directory (model.h); the desktop removes it after resolving it. */
    char path[FM_PATH]; snprintf(path,sizeof(path),"%s/open-%u-%u.lnk",fm_session_file(FM_SESSION_DIR),(unsigned)getpid(),m->launch_serial+1);
    int e=fm_write_new(&a->model.fs,path,bytes,n); free(bytes);
    if (!e) { e=shell_open(a,path); if (e) a->model.fs.unlink(a->model.fs.ctx,path); }
    return e;
}
static void on_message(struct du_window *w, const struct desk_packet *p, void *user)
{
    struct files_app *a = user; struct files_main *m = a->user; (void)w;
    if (p->opcode == DESK_FILE_DROP) files_drop(a,p->x,p->y,(int)p->flags);
    if (p->opcode == DESK_DRAG_OVER) files_drag_over(a,p->serial,(int)p->flags,p->x,p->y,p->index);
    if (p->opcode == DESK_DRAG_DROP) files_drag_drop(a,p->serial,p->x,p->y,p->flags);
    if (p->opcode == DESK_DRAG_END) files_drag_end(a,p->flags);
    if (p->opcode == DESK_TASK_RESULT && p->request == DESK_LAUNCH && p->serial == m->launch_serial && p->result < 0)
        files_launch_failed(a, -p->result);
    /* fx-sshchk round 7: Regional Settings or a Win32 program's WM_SETTINGCHANGE "intl": read the user's
     * formats again (the date memo clears itself when the format changes; libdeskui repaints). */
    if (p->opcode == DESK_SETTING_CHANGED && p->index == DESK_SETTING_INTL && (p->flags & DESK_SETTING_NOTIFY))
        (void)setlocale(LC_ALL, "");
    if(p->opcode==DESK_SETTING_CHANGED && p->index==DESK_SETTING_SHELLSTATE && (p->flags&DESK_SETTING_NOTIFY))
        files_desktop_icons_changed(a);
}

static void drop(struct files_app *a, int x, int y, int copy)
{
    struct files_main *m=a->user; struct ciuki_message msg;
    desk_message(&msg,DESK_FILE_DROP,16); desk_put32(msg.data+4,copy ? 1u : 0u);
    desk_put32(msg.data+8,(uint32_t)x); desk_put32(msg.data+12,(uint32_t)y);
    if (du_window_queue(&m->window,&msg)) files_launch_failed(a,errno);
}
static int drag_begin(struct files_app *a, int button, unsigned count)
{
    struct files_main *m=a->user; struct ciuki_message msg;
    desk_message(&msg,DESK_DRAG_BEGIN,12); desk_put32(msg.data+4,(uint32_t)button); desk_put32(msg.data+8,count);
    return du_window_queue(&m->window,&msg) ? -errno : 0;
}
static void drag_status(struct files_app *a, uint32_t serial, unsigned effect, unsigned allowed)
{
    struct files_main *m=a->user; struct ciuki_message msg;
    desk_message(&msg,DESK_DRAG_STATUS,16); desk_put32(msg.data+4,serial);
    desk_put32(msg.data+8,effect); desk_put32(msg.data+12,allowed);
    (void)du_window_queue(&m->window,&msg);
}
static int launch(struct files_app *a, const char *program, char *const argv[])
{
    /* File-taking desktop clients (catalog takes_file) and Control Panel need the desktop's channel and grants. */
    const char *name = !strncmp(program, "/Programs/", sizeof("/Programs/") - 1) ? program + sizeof("/Programs/") - 1 : NULL;
    const struct desk_catalog_entry *entry = name ? desk_catalog_find(name) : NULL;
    if (name && (!strcmp(name,"printers") || !strcmp(name,"schedtask")) && argv[0] && !argv[1])
        return launch_window(a->user,name,"");
    if (name && !strcmp(name,"files") && argv[0] && argv[1] && !strcmp(argv[1],"people:") && !argv[2])
        return launch_window(a->user,"files","people:");   /* fx-bc-fm1 Tools > Find > People */
    if ((!strcmp(program, "/Programs/ciuknote") || !strcmp(program, "/Programs/control") || !strcmp(program, "/Programs/netshare") || !strcmp(program, "/Programs/files") || !strcmp(program, "/Programs/serial") || (entry && entry->takes_file)) && argv[0] && argv[1] && !argv[2])
        return launch_window(a->user, program + sizeof("/Programs/") - 1, argv[1]);
    char tz[DESK_TZ_ENV_BYTES];
    /* sec-user-05: the session's profile home and private temporaries. */
    struct profile_env profile;
    char *env[9] = {desk_tz_env(tz, sizeof(tz)), "PATH=/Programs"};
    env[profile_env_add(&profile, env, 2)] = NULL;
    ciuki_pid_t pid = ciuki_spawn(program, argv, env, NULL, 0, 0);
    return pid < 0 ? -errno : (int)pid;
}

static void close_window(struct files_app *a) { du_window_close(&((struct files_main *)a->user)->window); }
/* fx-explorer: Folder Options' click style for the desktop icons (the
 * desktop saves it in its settings; protocol request FOLDER_CLICK). */
static void click_style(struct files_app *a, int single)
{
    static uint32_t serial; struct ciuki_message msg;
    desk_message(&msg, DESK_SETTINGS, 24); msg.data[0] = DESK_SHELL_VERSION;
    desk_put32(msg.data + 4, ++serial); desk_put32(msg.data + 8, DESK_SETTINGS_FOLDER_CLICK); desk_put32(msg.data + 12, single ? 1u : 0u);
    if (du_window_queue(&((struct files_main *)a->user)->window, &msg)) fprintf(stderr, "[files] click style not sent errno=%d\n", errno);
}

/* fx-sshchk round 5: Folder Options were written to the registry; the
 * desktop re-reads them and announces the change to every program
 * (DESK_SETTING_CHANGED, WM_SETTINGCHANGE "ShellState" in Win32 programs). */
static void shell_state(struct files_app *a)
{
    static uint32_t serial; struct ciuki_message msg;
    desk_message(&msg, DESK_SETTINGS, 24); msg.data[0] = DESK_SHELL_VERSION;
    desk_put32(msg.data + 4, ++serial); desk_put32(msg.data + 8, DESK_SETTINGS_SHELLSTATE);
    if (du_window_queue(&((struct files_main *)a->user)->window, &msg)) fprintf(stderr, "[files] setting change not sent errno=%d\n", errno);
}

/* Test-only milestones: a PING whose serial names the completed stage. It
 * is queued after the turn that rendered the stage and queued its DAMAGE,
 * so the desktop presents that frame before it reports the checkpoint. */
static void checkpoint(struct files_app *a, int stage) { ((struct files_main *)a->user)->checkpoint = stage; }

static void close_declined(struct files_app *a)
{ du_window_close_reply(&((struct files_main *)a->user)->window,0); }
/* fx-extractprogress round 2: the window goes, the operation's progress window stays (DU_WINDOW_DETACHED). */
static int detach_window(struct files_app *a)
{ return du_window_set_flags(&((struct files_main *)a->user)->window,DU_WINDOW_DETACHED); }
static int close_request(struct du_window *w, void *user) { (void)w; return files_close_request(user); }
static int folder_queue(void *ctx,const struct ciuki_message *msg)
{ struct ciuki_message m=*msg; return du_window_queue(ctx,&m) ? -errno : 0; }
static int open_folder(struct files_app *a,const char *path)
{
    struct files_main *m=a->user;
    if (!++m->launch_serial) ++m->launch_serial;
    int r=files_folder_send(path,DESK_FOLDER_OPEN,m->launch_serial,folder_queue,&m->window);
    return r;
}

static int areatest_point_fd=-1;
static uint64_t areatest_point_born;
static char areatest_point_path[96];
static void areatest_point_publish(struct files_main *m)
{
    if(!fm_undo_private || areatest_point_fd<0) return;
    static uint32_t serial;
    static struct at_point_record previous;
    struct at_point_record p={.magic=AT_POINT_MAGIC,.pid=(uint32_t)getpid(),.serial=0,.dpi=m->window.dpi ? m->window.dpi:96};
    p.born_lo=(uint32_t)areatest_point_born;p.born_hi=(uint32_t)(areatest_point_born>>32);
    if(strlen(m->app.model.path)>=sizeof(p.folder))return;
    if(files_areatest_selection(&m->app,p.name,sizeof(p.name),&p.x,&p.y)){p.name[0]=0;p.x=p.y=-1;}
    (void)files_areatest_view(&m->app,&p);
    strcpy(p.folder,m->app.model.path);
    p.serial=0;previous.serial=0;
    if(!memcmp(&p,&previous,offsetof(struct at_point_record,checksum)))return;
    p.serial=++serial;p.checksum=at_point_checksum(&p);
    if(pwrite(areatest_point_fd,&p,sizeof(p),0)==sizeof(p))previous=p;
}
static void idle(void *arg)
{
    struct files_main *m = ((struct files_app *)arg)->user;
    int status;
    while (waitpid(-1, &status, WNOHANG) > 0) { }
    int folder=!m->app.model.searching && !fm_is_recycle(m->app.model.path);
    const char *path=folder ? m->app.model.path : "";
    if ((!m->folder_published || m->folder_kind!=folder || strcmp(m->folder_path,path)) &&
        !files_folder_publish(path,folder,folder_queue,&m->window)) {
        strcpy(m->folder_path,path); m->folder_kind=folder; m->folder_published=1;
    }
    char title[DESK_TITLE_MAX + 1];
    files_window_title(&m->app,title,sizeof(title)); desk_caption_clean(title);
    if (strcmp(title,m->title) && !du_window_set_title(&m->window,title)) strcpy(m->title,title);
    areatest_point_publish(m);
    if (m->checkpoint > m->sent && !m->window.damaged && !m->ui.dirty &&
        !du_window_ping(&m->window, CHECKPOINT_SERIAL + (unsigned)m->sent + 1)) m->sent++;
}

/* The desktop passes CIUKI_DISPLAY=<width>x<height>; size the window to fit. */
static void window_size(int *w, int *h)
{
    const char *d = getenv("CIUKI_DISPLAY");
    long dw = 640, dh = 480;
    if (d) { char *end; dw = strtol(d, &end, 10); if (*end == 'x') dh = strtol(end + 1, NULL, 10); }
    if (dw >= 1000 && dh >= 700) { *w = 760; *h = 520; }
    else if (dw >= 800 && dh >= 600) { *w = 680; *h = 440; }
    else { *w = 620; *h = 380; }
}

static int media_label(unsigned drive,char out[33])
{
    out[0]=0;
    struct ciuki_media_volume v={.version=CIUKI_MEDIA_VERSION,.size=sizeof(v),.drive=drive};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int result=ciuki_devctl(fd,MEDIA_GET_VOLUME,&v,sizeof(v)); close(fd);
    if (drive==2 || (result && v.flags==0)) {
        struct ciuki_media_label r={.version=CIUKI_MEDIA_VERSION,.size=sizeof(r),.drive=drive};
        fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
        int e=ciuki_devctl(fd,MEDIA_GET_LABEL,&r,sizeof(r)) ? -errno : 0; close(fd);
        if (!e) snprintf(out,33,"%s",r.label);
        return e;
    }
    if (result || !v.flags) return -1;
    char label[33];
    if (!ap_drive_label(fm_native_vfs(),drive,label) && label[0]) memcpy(out,label,33);
    else memcpy(out,v.label,33);
    return 0;
}
/* fx-autorun: the label (AUTORUN.INF label=, else the volume label) and the
 * AutoPlay verb's launch record of a mounted removable/optical drive. */
static int media_autoplay(unsigned drive,char out[33],int *autoplay,struct desk_launch_record *record)
{
    out[0]=0; *autoplay=0;
    if (drive==2) return media_label(drive,out);
    struct ciuki_media_volume v={.version=CIUKI_MEDIA_VERSION,.size=sizeof(v),.drive=drive};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int result=ciuki_devctl(fd,MEDIA_GET_VOLUME,&v,sizeof(v)); close(fd);
    if (result || !v.flags) return media_label(drive,out);
    struct ap_drive_info *info=calloc(1,sizeof(*info)); if (!info) return -ENOMEM;
    if (!ap_drive_info(fm_native_vfs(),drive,info)) {
        memcpy(out,info->label[0] ? info->label : v.label,33);
        if (info->run_kind==1 || info->run_kind==2) { *autoplay=1; *record=info->record; }
    } else memcpy(out,v.label,33);
    free(info); return 0;
}
/* No root listing/content read on unchanged media polls. Native lookup is
 * case insensitive on the supported FAT/optical volumes, as is ap_drive_label. */
static int media_label_key(unsigned drive,struct files_label_key *key)
{
    *key=(struct files_label_key){0};
    struct ciuki_media_volume v={.version=CIUKI_MEDIA_VERSION,.size=sizeof(v),.drive=drive};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int result=ciuki_devctl(fd,MEDIA_GET_VOLUME,&v,sizeof(v)); close(fd);
    if (result || !v.flags) return -1;
    memcpy(key->volume,v.label,33); key->volume[32]=0;
    const struct fm_vfs *fs=fm_native_vfs();
    char path[32]; snprintf(path,sizeof(path),"/mnt/%c/autorun.inf",'a'+drive);
    struct fm_meta meta={0};
    key->inf_status=fs->stat_path(fs->ctx,path,&meta);
    if (key->inf_status && key->inf_status!=-ENOENT) return key->inf_status;
    if (!key->inf_status) { key->size=meta.size; key->ino=meta.ino; key->modified=meta.modified; }
    return 0;
}
static int media_filesystem(unsigned drive,char out[16])
{
    struct ciuki_media_filesystem v={.version=CIUKI_MEDIA_VERSION,.size=sizeof(v),.drive=drive};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,MEDIA_GET_FILESYSTEM,&v,sizeof(v)) ? -errno : 0; close(fd);
    if (!e) { memcpy(out,v.name,16); out[15]=0; } return e;
}
static int media_read(struct ciuki_media_state *s)
{
    *s=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(*s)};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,MEDIA_GET_STATE,s,sizeof(*s)) ? -errno : 0; close(fd); return e;
}
static int ntfs_status(unsigned slot,struct ciuki_ntfs_status *s)
{
    *s=(struct ciuki_ntfs_status){.version=CIUKI_MEDIA_VERSION,.size=sizeof(*s),.slot=slot};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,MEDIA_GET_NTFS_STATUS,s,sizeof(*s)) ? -errno : 0; close(fd); return e;
}
static int media_remove(unsigned d,uint32_t generation)
{
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    struct ciuki_media_remove r={CIUKI_MEDIA_VERSION,sizeof(r),d,generation};
    int e=ciuki_devctl(fd,MEDIA_SAFE_REMOVE,&r,sizeof(r)) ? -errno : 0; close(fd); return e;
}
static int media_load(unsigned d)
{
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    struct ciuki_media_remove r={CIUKI_MEDIA_VERSION,sizeof(r),d,0};
    int e=ciuki_devctl(fd,MEDIA_FLOPPY_LOAD,&r,sizeof(r)) ? -errno : 0; close(fd); return e;
}
static int media_space(unsigned d,struct ciuki_media_space *sp)
{
    *sp=(struct ciuki_media_space){.version=CIUKI_MEDIA_VERSION,.size=sizeof(*sp),.drive=d};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,MEDIA_GET_SPACE,sp,sizeof(*sp)) ? -errno : 0; close(fd); return e;
}
static int media_defrag(int step,struct ciuki_media_defrag *r)
{
    int fd=open("/dev/media",O_RDONLY); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,step ? MEDIA_DEFRAG_STEP : MEDIA_DEFRAG_ANALYZE,r,sizeof(*r)) ? -errno : 0;
    close(fd); return e;
}
static int media_convert(int execute,struct ciuki_media_convert *r)
{
    int fd=open("/dev/media",O_RDONLY); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,execute ? MEDIA_CONVERT : MEDIA_GET_CONVERT,r,sizeof(*r)) ? -errno : 0;
    close(fd); return e;
}
static int media_format(int write,struct ciuki_media_format *request)
{
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,write ? MEDIA_FORMAT : MEDIA_GET_FORMAT,request,sizeof(*request)) ? -errno : 0;
    close(fd); return e;
}
static int media_format_status(int cancel,struct ciuki_media_format_status *request)
{
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,cancel ? MEDIA_CANCEL_FORMAT : MEDIA_GET_FORMAT_STATUS,request,sizeof(*request)) ? -errno : 0;
    close(fd); return e;
}
static int system_recovery_set(const char *archive,const struct bk_callbacks *cb)
{
    /* fx-sfix-r7 (review P1): the set holds every account's verifier and
     * every profile, so the broker keeps it in the system volume's
     * SYSTEM-only folder (C:\System\SysBckup) whatever the archive's drive;
     * a removable or other volume is readable by every user. */
    unsigned drive=2;   /* C: */
    (void)archive;
    if (!rc_recovery_capture || !rc_recovery_status) return -ENOSYS;
    int e=rc_recovery_capture(drive);
    struct rc_recovery s; memset(&s,0,sizeof(s)); s.state=1;
    while (!e) {
        e=rc_recovery_status(&s);
        if (e || s.state!=1) break;
        if (cb->progress) { struct bk_result r={.files=s.files,.bytes=s.bytes}; cb->progress(cb->ctx,"System Recovery",&r); } /* l10n-ignore: progress tag */
        struct timespec pause={.tv_sec=0,.tv_nsec=250000000}; nanosleep(&pause,NULL);
    }
    return e ? e : s.state==2 ? 0 : s.error ? s.error : -EIO;
}
static int native_backup(int mode,const char *archive,const char *source,const char *base,
                          const char *root,enum bk_replace policy,const struct bk_callbacks *cb,struct bk_result *result)
{
    if (mode<0 || mode>4) return -EINVAL;
    const struct fm_vfs *fs=fm_native_backup_vfs();
    int64_t started=(int64_t)time(NULL); int e;
    if (mode<2) { const char *sources[]={source}; e=bk_create(fs,archive,sources,1,mode ? base : NULL,cb,result); }
    else if (mode==2) e=bk_verify(fs,archive,cb,result);
    else if (mode==4) e=bk_compare(fs,archive,*root ? root : NULL,cb,result);   /* fx-bc-st2 */
    else e=bk_restore(fs,archive,*root ? root : NULL,policy,cb,result);
    /* fx-bc-st2: Microsoft Backup's history of operations (Resource Kit
     * wrkc27_2: Backup\Reports\Report.txt), one per user profile. */
    /* fx-bc-st2: the System Recovery set of a Full backup, made by the SYSTEM
     * registry broker on the archive's drive; this waits for its result. */
    if (!e && !mode && cb && (cb->options & BK_SYSTEM_RECOVERY)) e=system_recovery_set(archive,cb);
    static const char *const operations[]={"Backup","Backup","Verify","Restore","Compare"}; /* l10n-ignore: Report.txt format */
    const char *job=strrchr(archive,'/'); char report[FM_PATH];
    int n=snprintf(report,sizeof(report),"%s/Backup/Reports/Report.txt",profile_home());
    if (e!=-ECANCELED && n>0 && n<(int)sizeof(report))
        (void)bk_report(fs,report,job ? job+1 : archive,operations[mode],result,e,started,(int64_t)time(NULL));
    return e;
}
static int media_image(int write,struct ciuki_floppy_image *r,void *buffer)
{
    r->buffer=(uint32_t)(uintptr_t)buffer;
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,write ? MEDIA_FLOPPY_WRITE : MEDIA_FLOPPY_READ,r,sizeof(*r)) ? -errno : 0;
    close(fd); return e;
}
static int native_private_entry(struct ciuki_dosvm_private_entry *);
static int native_info(const char *path,struct ciuki_file_info *info)
{
    if (!fm_dos_path(path)) return ciuki_file_info_get(path,info) ? -errno : 0;
    struct fm_dos_vfs v={.query=native_private_entry}; struct ciuki_dosvm_private_entry r;
    int e=fm_dos_request(&v,path,CIUKI_DOSVM_PRIVATE_STAT,&r); if (e) return e;
    struct fm_meta m; fm_dos_meta(&m,&r);
    memset(info,0,sizeof(*info)); info->version=CIUKI_FILE_INFO_VERSION; info->size=sizeof(*info);
    info->mask=CIUKI_FILE_INFO_SHORT_NAME|CIUKI_FILE_INFO_ATTRIBUTES;
    info->attributes=r.attributes;info->flags=CIUKI_FILE_INFO_READ_ONLY_MEDIUM;
    info->file_size=m.size;info->allocated=m.allocated;
    if (m.allocated_known) info->mask|=CIUKI_FILE_INFO_ALLOCATED;
    if (r.create_date) { info->mask|=CIUKI_FILE_INFO_CREATED; info->created=m.created; }
    if (r.write_date) { info->mask|=CIUKI_FILE_INFO_MODIFIED; info->modified=m.modified; }
    if (r.access_date) { info->mask|=CIUKI_FILE_INFO_ACCESSED; info->accessed=m.accessed; }
    snprintf(info->short_name,sizeof(info->short_name),"%s",r.name); return 0;
}
static int native_attributes(const char *path,uint32_t attributes)
{ return ciuki_set_attributes(path,attributes) ? -errno : 0; }
/* fx-ntfswrite round 3/4: the Compress attribute, one bounded step at a
 * time (system call 98, CIUKI_FILE_INFO_COMPRESSION_STEP). */
static int native_compression_step(const char *path,struct ciuki_compression_step *step)
{ return ciuki_compression_step(path,step) ? -errno : 0; }
static int native_volume_label(unsigned drive,char out[33])
{
    struct ciuki_media_label r={.version=CIUKI_MEDIA_VERSION,.size=sizeof(r),.drive=drive};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,MEDIA_GET_LABEL,&r,sizeof(r)) ? -errno : 0; close(fd);
    if (!e) snprintf(out,33,"%s",r.label);
    return e;
}
static int native_label(unsigned drive,const char *label)
{
    struct ciuki_media_label r={.version=CIUKI_MEDIA_VERSION,.size=sizeof(r),.drive=drive};
    if (strlen(label)>CIUKI_MEDIA_LABEL_MAX) return -EINVAL;
    strcpy(r.label,label);
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,MEDIA_SET_LABEL,&r,sizeof(r)) ? -errno : 0; close(fd); return e;
}
static int media_blockers(unsigned drive,uint32_t generation,struct ciuki_media_blockers *b)
{
    *b=(struct ciuki_media_blockers){.version=CIUKI_MEDIA_VERSION,.size=sizeof(*b),.drive=drive,.generation=generation};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,MEDIA_GET_BLOCKERS,b,sizeof(*b)) ? -errno : 0; close(fd); return e;
}
/* fx-dosfull: the Screen usage of an MS-DOS program, from the DOS Box
 * profile of the command the desktop types for it (apps/dosbox/program.h).
 * The profile store moves with the DOS Box settings (sec-user-05). */
static int native_private_entry(struct ciuki_dosvm_private_entry *entry)
{
    struct ciuki_dosvm_command c={.version=CIUKI_DOSVM_VERSION,.size=sizeof(c)};
    c.text.buffer=(uint32_t)(uintptr_t)entry; c.text.capacity=sizeof(*entry);
    return ciuki_dosvm(CIUKI_DOSVM_PRIVATE_ENTRY,&c)<0 ? -errno : 0;
}
static int native_dos_profile(const char *path,const char *command,struct dosbox_profile *p)
{ return dosbox_properties_prepare(p,path,command)<0 ? -errno : 0; }
static int native_dos_profile_save(const struct dosbox_profile *p)
{ return dosbox_profile_save(p) ? -errno : 0; }
static int native_dos_update(unsigned game)
{
    struct ciuki_dosvm_command c={.version=CIUKI_DOSVM_VERSION,.size=sizeof(c)};
    c.launch.game=game;
    return ciuki_dosvm(CIUKI_DOSVM_SAVE_MIGRATE,&c)<0 ? -errno : 0;
}
static int native_dos_version(unsigned op,struct ciuki_dosvm_save_version *v)
{
    struct ciuki_dosvm_command c={.version=CIUKI_DOSVM_VERSION,.size=sizeof(c)};
    c.text.buffer=(uint32_t)(uintptr_t)v; c.text.capacity=sizeof(*v);
    return ciuki_dosvm(op,&c)<0 ? -errno : 0;
}
static int native_dos_usage(const char *path, unsigned *usage)
{
    struct dosbox_profile *p=malloc(sizeof(*p)); if (!p) return -ENOMEM;
    int e=dosbox_properties_prepare(p,path,NULL);
    if (e>=0) *usage=p->screen;
    int error=errno; free(p); return e<0 ? -(error ? error : ENOEXEC) : 0;
}
static int native_set_dos_usage(const char *path, unsigned usage)
{
    struct dosbox_profile *p=malloc(sizeof(*p)); if (!p) return -ENOMEM;
    int e=dosbox_properties_prepare(p,path,NULL);
    if (e>=0) { p->screen=usage; e=dosbox_profile_save(p); }
    int error=errno; free(p); return e ? -(error ? error : EIO) : 0;
}

#include "network_objects.inc"

static int find_people(int channel)
{
    struct { struct du_window window; struct du_ui ui; struct people_app app; } *m=calloc(1,sizeof(*m));
    if(!m)return 1;
    if(du_window_open(&m->window,&m->ui,channel,600,376,_("Find People"))) { free(m);return 1; }
    char directory[256];
    people_attach(&m->app,&m->ui,profile_data(directory,sizeof(directory),PEOPLE_DATA,1));
    int result=du_run(&m->window,NULL,NULL);
    du_window_destroy(&m->window);free(m);
    return result<0?1:0;
}
int main(int argc, char **argv)
{
    (void)setlocale(LC_ALL, ""); /* G24: opt into the user's regional formats. */
    /* Installer staging can extract before a desktop channel exists. */
    if (argc==4 && !strcmp(argv[1],"--extract-zip")) {
        int error=files_zip_extract(fm_native_vfs(),argv[2],argv[3]);
        fprintf(stderr,"[files] extract-zip result=%d\n",error);
        if (error) fprintf(stderr,"%s: %s\n",_("ZIP extraction failed"),strerror(-error));
        return error ? 1 : 0;
    }
    int channel = 3, find_target = 0, test = 0, bin_properties = 0, find = 0, people=0, computer=0, dialup=0, shell_action=0, folder_options=0, documents_properties=0, cleanup_drive=-1, presentation=0, network_drive=0;
    int disk_tool=FM_TOOL_NONE, disk_tool_drive=-1;
    const char *network_password=NULL;
    const char *shell_path=NULL,*open_document=NULL,*select_target=NULL; char shell_parent[FM_PATH];
    char **shell_paths=NULL; unsigned shell_count=0;
    char **zip_drop_paths=NULL; unsigned zip_drop_count=0; int zip_drop_move=0; const char *zip_drop_archive=NULL;
    static char zip_drop_manifest[FM_PATH], zip_drop_parent[FM_PATH];   /* round 6 (main runs once: off the 4 KiB stack) */
    const char *builtin_program=NULL,*builtin_argument="",*builtin_label=NULL; int builtin=0;
    char builtin_source[260];
    const char *path = FM_COMPUTER, *property=NULL;
    char property_parent[FM_PATH];
    for (int i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "--channel-fd=", 13)) {
            char *end; long n = strtol(argv[i] + 13, &end, 10);
            if (!argv[i][13] || *end || n < 3 || n >= 128) return 2;
            channel = (int)n;
        } else if (!strcmp(argv[i], "--test=files")) test = 1;
        else if (!strncmp(argv[i],"--cleanup=",10)) {
            if (argv[i][10]<'C' || argv[i][10]>'Z' || argv[i][11]) return 2;
            cleanup_drive=argv[i][10]-'A';
        }
        else if (!strncmp(argv[i],"--disk-tool=",12)) {
            if (fm_disk_tool_parse(argv[i],&disk_tool,&disk_tool_drive)) return 2;
        }
        else if (!strcmp(argv[i],"--explore") || !strcmp(argv[i],"--open")) {
            presentation=files_presentation_argument(argv[i]);
        }
        else if (!strcmp(argv[i],"--folder-options")) folder_options=1;
        /* fx-rtfm round 2: only /Programs/areatest passes this (apps/areatest/model.c at_ui_private_argument); no menu,
         * shortcut or shell verb does. The process's operations go to a private Undo context (operations.h). */
        else if (!strcmp(argv[i],"--areatest-undo")) {fm_undo_private=1;if(setenv("CIUKI_AREATEST_OBSERVE","1",1))return 2;}
        else if (!strcmp(argv[i],"--documents-properties")) documents_properties=1;
        else if (!strncmp(argv[i],"--network-password=",19)) {
            network_password=argv[i]+19;
            if(strlen(network_password)>=sizeof(((struct files_app *)0)->network.unc) || network_password[0]!='\\' || network_password[1]!='\\')return 2;
            network_drive=3;
        }
        else if (!strcmp(argv[i],"--map-drive")) network_drive=1;          /* fx-bc-ux1: My Computer / Network Neighborhood menus */
        else if (!strcmp(argv[i],"--disconnect-drive")) network_drive=2;
        else if (!strncmp(argv[i],"--select=",9)) {
            select_target=argv[i]+9;
            if (select_target[0]!='/' || fm_parent(shell_parent,select_target)) return 2;
            path=shell_parent;
        }
        else if (!strncmp(argv[i],"--open=",7)) {
            shell_path=argv[i]+7;if(shell_path[0]!='/' || fm_parent(shell_parent,shell_path))return 2;
            open_document=shell_path;path=shell_parent;
        }
        else if (!strcmp(argv[i],"--builtin-properties")) builtin=1;
        else if (!strcmp(argv[i],"--builtin-find-target")) { builtin=1; find_target=1; }
        else if (!strncmp(argv[i],"--builtin-program=",18)) builtin_program=argv[i]+18;
        else if (!strncmp(argv[i],"--builtin-argument=",19)) builtin_argument=argv[i]+19;
        else if (!strncmp(argv[i],"--builtin-label=",16)) builtin_label=argv[i]+16;
        else if (!strncmp(argv[i],"--find-target=",14)) { property=argv[i]+14; find_target=1; if (!property[0]) return 2; }
        else if (!strncmp(argv[i],"--properties=",13)) { property=argv[i]+13; if (!property[0]) return 2; }
        /* G2: the desktop's Recycle Bin icon opens the bin, or its Properties. */
        else if (!strcmp(argv[i], "recycle:properties")) { path = "Recycle Bin"; bin_properties = 1; }  /* l10n-ignore */
        else if (!strncmp(argv[i], "find:",5)) { find = 1; path = argv[i]+5; }
        else if (!strcmp(argv[i], "people:")) people=1;
        else if (!strcmp(argv[i], "computer:")) computer=1;
        else if (!strcmp(argv[i], "dialup:")) dialup=1;
        else if (!strncmp(argv[i],"--zip-drop=",11)) {
            /* fx-explorerperf round 6: --zip-drop=<c|m>:@<manifest>:<archive>, a drop on a .zip icon of the desktop */
            const char *v=argv[i]+11;
            if ((v[0]!='c' && v[0]!='m') || v[1]!=':' || v[2]!='@' || zip_drop_paths) return 2;
            const char *colon=strchr(v+3,':');
            if (!colon || colon==v+3 || (size_t)(colon-(v+3))>=sizeof(zip_drop_manifest) || colon[1]!='/') return 2;
            memcpy(zip_drop_manifest,v+3,(size_t)(colon-(v+3))); zip_drop_manifest[colon-(v+3)]=0;
            zip_drop_archive=colon+1; zip_drop_move=v[0]=='m';
            if (!desk_session_handoff(zip_drop_manifest,"selection-") || fm_shell_selection_read(fm_native_vfs(),zip_drop_manifest,&zip_drop_paths,&zip_drop_count)) return 2;
            (void)unlink(zip_drop_manifest);
            if (fm_parent(zip_drop_parent,zip_drop_archive)) { fm_drag_free(zip_drop_paths,NULL,zip_drop_count); return 2; }
            path=zip_drop_parent;
        }
        else if (!strncmp(argv[i],"--file-action=",14)) {
            char *end; long action=strtol(argv[i]+14,&end,10);
            if (*end!=':' || action<FILES_UNDO || action>FILES_NEW_REGISTERED) return 2;
            shell_action=(int)action; shell_path=end+1;
            if (shell_path[0]=='@') {
                const char *manifest=shell_path+1;
                if (!desk_session_handoff(manifest,"selection-") || fm_shell_selection_read(fm_native_vfs(),manifest,&shell_paths,&shell_count)) return 2;
                (void)unlink(manifest);
                if (fm_parent(shell_parent,shell_paths[0])) { fm_drag_free(shell_paths,NULL,shell_count); return 2; }
                path=shell_parent;
            } else if (shell_path[0]) { if (fm_parent(shell_parent,shell_path)) return 2; path=shell_parent; }
            else path="/Documents/Desktop";
        }
        else if (argv[i][0] != '-') path = argv[i];
        else return 2;
    }
    if (builtin) {
        if (!builtin_program || fm_builtin_source(fm_native_vfs(),builtin_source,profile_root_path(),builtin_program,builtin_argument,builtin_label)) return 2;
        property=builtin_source;
    }
    if(people)return find_people(channel);
    if(computer || dialup)return files_network_run(channel,dialup);
    if (disk_tool) path=FM_COMPUTER;
    if (property) { if (property[0]!='/' || fm_parent(property_parent,property)) return 2; path=property_parent; }
    struct files_main *m = calloc(1, sizeof(*m));
    if (!m) return 1;
    int width, height;
    window_size(&width, &height);
    if (test) { width = 760; height = 520; }
    char display[FM_PATH], title[DESK_TITLE_MAX + 1];
    if (files_display_path(&m->app,display, path)) { free(m); return 2; }
    snprintf(title, sizeof(title), _("Files - %.*s"), (int)sizeof(title) - 9, display);
    desk_caption_clean(title);
    strcpy(m->title, title);
    if (du_window_open_resizable(&m->window, &m->ui, channel, width, height, title, 600, 360)) {
        fprintf(stderr, "Files: desktop connection failed: %s\n", strerror(errno));
        free(m);
        return 1;
    }
    du_help_topic(&m->ui, "files");   /* G15: F1 opens this program's Help topic */
    struct files_app *a = &m->app;
    a->presentation=presentation;
    a->network_action=fm_network_action; a->network_targets=fm_network_drive_targets;
    fm_registry_exchange=files_registry_exchange;
    du_registry_exchange=files_registry_exchange;   /* fx-sshchk round 5: the dialogs read Folder Options there */
    du_file_icon_registry=fm_registry_get;
    a->shell_open=shell_open; a->shell_record=shell_record; a->folder_open=open_folder;a->target_open=target_open; a->dos_settings=dos_settings;a->dos_command_settings=dos_command_settings;a->sharing=sharing;
    a->shell_paths=shell_paths; a->shell_count=shell_count;
    a->global_resource_warnings=!test;
    a->user = m; a->test = test; a->spawn = launch; a->drop=drop; a->drag_begin=drag_begin; a->drag_status=drag_status; a->close = close_window; a->close_declined=close_declined; a->detach=detach_window; a->click_style=click_style; a->shell_state=shell_state;
    a->poll_clipboard=1; a->media_label_key=media_label_key; a->media_label=media_label; a->media_autoplay=media_autoplay; a->media_read=media_read; a->media_remove=media_remove; a->media_blockers=media_blockers;
    a->media_load=media_load; a->media_space=media_space; a->media_filesystem=media_filesystem; a->ntfs_status=ntfs_status;
    a->media_defrag=media_defrag; a->media_convert=media_convert; a->media_format=media_format; a->media_format_status=media_format_status; a->cleanup_fs=fm_native_cleanup_vfs();
    a->backup_call=native_backup; a->media_image=media_image; a->media_format=media_format; a->cleanup_fs=fm_native_cleanup_vfs();
    a->zip_list=files_zip_list; a->zip_extract=files_zip_extract_progress;
    a->zip_list_ex=files_zip_list_ex; a->zip_known=files_zip_known; a->zip_open_member=files_zip_open_member;   /* fx-explorerperf */
    a->zip_stage=files_zip_stage;   /* fx-explorerperf round 2: Copy, Copy To and drag out of a compressed folder */
    a->zip_update=files_zip_update; /* fx-explorerperf round 5: writable compressed folders */
    a->progress_delay_ns=1000000000ull;   /* fx-extractprogress: Explorer shows a progress dialog after about a second */
    a->file_info=native_info; a->set_attributes=native_attributes; a->compression_step=native_compression_step; a->set_label=native_label; a->volume_label=native_volume_label; a->version_info=fm_native_version;
    a->dos_profile_read=native_dos_profile; a->dos_profile_write=native_dos_profile_save; a->dos_update=native_dos_update;
    a->dos_version=native_dos_version;
    a->dos_usage=native_dos_usage; a->set_dos_usage=native_set_dos_usage;
    a->property_find_pending=find_target;
    if (property) snprintf(a->property_request,sizeof(a->property_request),"%s",property);
    if (test) a->checkpoint = checkpoint;
    m->window.close_request = close_request; m->window.message = on_message; m->window.user = a;
    a->show_bin_properties = bin_properties; a->find_initial = find; a->find_window=find;
    a->show_folder_options=folder_options;
    a->show_network_drive=network_drive;
    if(network_password) {
        snprintf(a->network.unc,sizeof(a->network.unc),"%s",network_password);
        a->network.device_less=1;a->network.remember=1;a->network.save_password=1;
    }
    const struct fm_vfs *browser_fs=fm_native_vfs();
    if (fm_dos_path(path)) {
        fm_dos_init(&m->dos,native_private_entry); browser_fs=&m->dos.fs;
        a->file_info=native_info; a->set_attributes=NULL; a->compression_step=NULL; a->version_info=NULL;
        a->dos_profile_read=NULL; a->dos_usage=NULL; a->set_dos_usage=NULL;
    }
    /* fx-rtfm round 2: the self-test's private Undo context starts empty (a run ended by End Task may have left
     * levels) and is cleared again on exit; the user's own journal is a different file and is not touched. */
    if (fm_undo_private) (void)fm_undo_session_start(fm_native_vfs());
    if (files_setup(a, &m->ui, browser_fs, path)) { du_window_destroy(&m->window); free(m); return 1; }
    /* fx-exeicons: own icons are extracted off the UI thread (a CD spinning
     * up never stalls the window); scripted gate runs extract in line. */
    if (!test && du_file_icons_start(m->ui.wake, m->ui.wake_ctx)) fprintf(stderr, "Files: icon worker unavailable\n");
    if (cleanup_drive>=2) { a->disk_drive=cleanup_drive; a->disk_pending=1; }
    a->disk_tool_request=disk_tool; a->disk_tool_drive=disk_tool_drive;
    if (documents_properties) files_documents_properties(a);
    if (shell_action) files_shell_action(a,shell_action,shell_path);
    if (zip_drop_paths && files_zip_drop(a,zip_drop_archive,zip_drop_paths,zip_drop_count,zip_drop_move)) fm_drag_free(zip_drop_paths,NULL,zip_drop_count);
    if (open_document) files_open_document(a,open_document);
    if (select_target) (void)files_select_target(a,select_target);
    /* Fixed placement keeps the scripted desktop case deterministic. */
    if (test) du_window_move(&m->window, 4, 36);
    if(fm_undo_private) {
        if(setenv("CIUKI_AREATEST_OBSERVE","1",1))return 2;
        snprintf(areatest_point_path,sizeof(areatest_point_path),"/Documents/SelfTest/ATPOINT%u",(unsigned)getpid());
        areatest_point_fd=open(areatest_point_path,O_RDWR|O_CREAT|O_EXCL|O_CLOEXEC,0600);
        if(areatest_point_fd>=0)areatest_point_born=du_now();
    }
    int r = du_run(&m->window, idle, a);
    if(areatest_point_fd>=0) {close(areatest_point_fd);unlink(areatest_point_path);areatest_point_fd=-1;}
    files_destroy(a);
    if (fm_undo_private) (void)fm_undo_session_start(fm_native_vfs());
    fm_network_shutdown();
    du_file_icons_stop();
    du_window_destroy(&m->window);
    free(m);
    return r < 0 ? 1 : 0;
}
