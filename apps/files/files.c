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
#include "zip_command.h"
#include "l10n.h"
#include "../libdeskui/completion.h"   /* fx-filesresident: the resident process's icon wake */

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
uint64_t files_registry_revision(void);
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
static int folder_queue(void *,const struct ciuki_message *);
static int target_open(struct files_app *a,const char *target)
{
    struct files_main *m=a->user;
    if (!++m->launch_serial) ++m->launch_serial;
    int error=files_folder_send(target,DESK_FOLDER_SELECT,m->launch_serial,folder_queue,&m->window);
    if (error) return error;
    a->property_launch_serial=m->launch_serial;
    return -EINPROGRESS;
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
    if (p->opcode == DESK_TASK_RESULT && p->request == DESK_LAUNCH &&
        !files_target_launch_result(a,p->serial,p->result) && p->serial == m->launch_serial && p->result < 0)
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
/* A standalone sheet's hidden transport closes when its last dialog and worker request end. fx-win16beta round 3: the
 * Format dialog alone (--format=X:) also waits for its pending open and its disk worker. */
static int property_window_idle(struct files_main *m)
{
    if (!m->app.property_standalone && !m->app.format_standalone) return 0;
    int format_busy=m->app.format_standalone && (m->app.format_request || m->app.disk_pending || files_disk_busy(&m->app));
    if (!du_dialog_id(&m->ui) && !m->app.property_request[0] && !format_busy &&
        !m->app.loading && !m->app.job_active && !m->app.reading) close_window(&m->app);
    return 1;
}
static void idle(void *arg)
{
    struct files_main *m = ((struct files_app *)arg)->user;
    int status;
    while (waitpid(-1, &status, WNOHANG) > 0) { }
    /* The detached owner is only its sheet's transport; it never advertises a folder for window reuse. */
    if (property_window_idle(m)) return;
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

/* fx-ntfsbeta round 2: the whole label (the records' long_label: an NTFS
 * label has up to 32 characters, 96 UTF-8 bytes; it was cut at 11 or 32). */
static int media_label(unsigned drive,char out[FILES_LABEL])
{
    out[0]=0;
    struct ciuki_media_volume v={.version=CIUKI_MEDIA_VERSION,.size=sizeof(v),.drive=drive};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int result=ciuki_devctl(fd,MEDIA_GET_VOLUME,&v,sizeof(v)); close(fd);
    if (drive==2 || (result && v.flags==0)) {
        struct ciuki_media_label r={.version=CIUKI_MEDIA_VERSION,.size=sizeof(r),.drive=drive};
        fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
        int e=ciuki_devctl(fd,MEDIA_GET_LABEL,&r,sizeof(r)) ? -errno : 0; close(fd);
        if (!e) snprintf(out,FILES_LABEL,"%s",r.long_label);
        return e;
    }
    if (result || !v.flags) return -1;
    char label[33];
    if (!ap_drive_label(fm_native_vfs(),drive,label) && label[0]) snprintf(out,FILES_LABEL,"%.32s",label);
    else snprintf(out,FILES_LABEL,"%s",v.long_label);
    return 0;
}
/* fx-autorun: the label (AUTORUN.INF label=, else the volume label) and the
 * AutoPlay verb's launch record of a mounted removable/optical drive. */
static int media_autoplay(unsigned drive,char out[FILES_LABEL],int *autoplay,struct desk_launch_record *record)
{
    out[0]=0; *autoplay=0;
    if (drive==2) return media_label(drive,out);
    struct ciuki_media_volume v={.version=CIUKI_MEDIA_VERSION,.size=sizeof(v),.drive=drive};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int result=ciuki_devctl(fd,MEDIA_GET_VOLUME,&v,sizeof(v)); close(fd);
    if (result || !v.flags) return media_label(drive,out);
    struct ap_drive_info *info=calloc(1,sizeof(*info)); if (!info) return -ENOMEM;
    if (!ap_drive_info(fm_native_vfs(),drive,info)) {
        if (info->label[0]) snprintf(out,FILES_LABEL,"%.32s",info->label);
        else snprintf(out,FILES_LABEL,"%s",v.long_label);
        if (info->run_kind==1 || info->run_kind==2) { *autoplay=1; *record=info->record; }
    } else snprintf(out,FILES_LABEL,"%s",v.long_label);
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
    snprintf(key->volume,sizeof(key->volume),"%s",v.long_label);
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
static int media_mount(const char *path,unsigned *drive)
{
    struct ciuki_media_image r={.version=CIUKI_MEDIA_IMAGE_VERSION,.size=sizeof(r)};
    if (strlen(path)>=sizeof(r.path)) return -ENAMETOOLONG;
    strcpy(r.path,path);
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,MEDIA_IMAGE_MOUNT,&r,sizeof(r)) ? -errno : 0;
    close(fd); if (!e) *drive=r.drive; return e;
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
static int native_link(const char *path,struct ciuki_file_link *link)
{ return fm_dos_path(path) ? -EINVAL : ciuki_file_link(path,link) ? -errno : 0; }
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
static int native_volume_label(unsigned drive,char out[FILES_LABEL])
{
    struct ciuki_media_label r={.version=CIUKI_MEDIA_VERSION,.size=sizeof(r),.drive=drive};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    int e=ciuki_devctl(fd,MEDIA_GET_LABEL,&r,sizeof(r)) ? -errno : 0; close(fd);
    if (!e) snprintf(out,FILES_LABEL,"%s",r.long_label);
    return e;
}
/* fx-ntfsbeta round 2: the label goes in long_label; the kernel applies the
 * volume's rules (FAT: 11 characters, upper case; NTFS: 32, case kept). */
static int native_label(unsigned drive,const char *label)
{
    struct ciuki_media_label r={.version=CIUKI_MEDIA_VERSION,.size=sizeof(r),.drive=drive,.flags=CIUKI_MEDIA_LABEL_LONG};
    if (strlen(label)>=sizeof(r.long_label)) return -EINVAL;
    strcpy(r.long_label,label);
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
static int native_target_stat(const char *path,struct fm_meta *meta)
{
    if (fm_dos_path(path)) {
        struct fm_dos_vfs dos; fm_dos_init(&dos,native_private_entry);
        return dos.fs.stat_path(dos.fs.ctx,path,meta);
    }
    const struct fm_vfs *fs=fm_native_vfs();
    return fs->stat_path(fs->ctx,path,meta);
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
/* fx-filesresident (docs/design/files-explorer-performance.md, round 7): one folder window's request, from main's
 * arguments or from a FOLDER_WINDOW the desktop routed to the resident process. Heap: it holds four path buffers. */
struct files_request {
    const char *mount_path;
    int channel, find_target, test, bin_properties, find, people, computer, dialup, shell_action, folder_options;
    int documents_properties, cleanup_drive, presentation, network_drive, disk_tool, disk_tool_drive, builtin, zip_drop_move;
    int host_fd, spare_base, spare_count;   /* fx-filesresident: --host-fds, the inherited connection and spares */
    int host_only;   /* fx-uiperf round 2 (D2): --host-only, the resident Files started at session idle, no window yet */
    int format_drive; unsigned format_options;   /* fx-win16beta round 3: --format=X: (disk_tools.h), -1 without it */
    const char *network_password, *shell_path, *open_document, *select_target, *zip_drop_archive;
    const char *builtin_program, *builtin_argument, *builtin_label, *path, *property;
    char **shell_paths; unsigned shell_count;
    char **zip_drop_paths; unsigned zip_drop_count;
    char shell_parent[FM_PATH], zip_drop_manifest[FM_PATH], zip_drop_parent[FM_PATH], property_parent[FM_PATH];
    char builtin_source[260];
};
static void files_request_init(struct files_request *r)
{
    memset(r,0,sizeof(*r));
    r->channel=3; r->cleanup_drive=-1; r->disk_tool=FM_TOOL_NONE; r->disk_tool_drive=-1; r->format_drive=-1;
    r->builtin_argument=""; r->path=FM_COMPUTER;
}
static int files_window_properties(struct files_main *m,const struct files_request *r)
{
    m->app.user=m;
    m->app.property_standalone=r->property || r->bin_properties || r->documents_properties;
    m->app.format_standalone=r->format_drive>=0;   /* fx-win16beta round 3: the Format dialog alone */
    m->ui.dialog_only=m->app.property_standalone || m->app.format_standalone;
    return m->ui.dialog_only ? detach_window(&m->app) : 0;
}
/* main's argument rules. routed: a request the desktop sent to the resident process, which never changes
 * process-wide state (--areatest-undo, --channel-fd and --test are refused there). 0, or 2 for a usage error. */
static int files_parse(struct files_request *r, int argc, char **argv, int routed)
{
    for (int i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "--channel-fd=", 13)) {
            char *end; long n = strtol(argv[i] + 13, &end, 10);
            if (routed || !argv[i][13] || *end || n < 3 || n >= 128) return 2;
            r->channel = (int)n;
        } else if (!strcmp(argv[i], "--test=files")) { if (routed) return 2; r->test = 1; }
        else if (!strncmp(argv[i],"--host-fds=",11)) {   /* fx-filesresident: only the desktop's launch passes it */
            int host,base,count; char tail;
            if (routed || sscanf(argv[i]+11,"%d,%d,%d%c",&host,&base,&count,&tail)!=3 || host<3 || host>=128 ||
                base<3 || count<1 || count>(int)DESK_FILES_SPARES || base+count>128 || (host>=base && host<base+count)) return 2;
            r->host_fd=host; r->spare_base=base; r->spare_count=count;
        }
        else if (!strcmp(argv[i],"--host-only")) { if (routed) return 2; r->host_only=1; }   /* fx-uiperf round 2: only the desktop's idle start passes it */
        else if (!strncmp(argv[i],"--cleanup=",10)) {
            if (argv[i][10]<'C' || argv[i][10]>'Z' || argv[i][11]) return 2;
            r->cleanup_drive=argv[i][10]-'A';
        }
        else if (!strncmp(argv[i],"--disk-tool=",12)) {
            if (fm_disk_tool_parse(argv[i],&r->disk_tool,&r->disk_tool_drive)) return 2;
        }
        /* fx-win16beta round 3: the Format dialog of one drive alone, its outcome the exit status (disk_tools.h) */
        else if (!strncmp(argv[i],"--format=",9)) { if (r->format_drive>=0 || fm_format_parse(argv[i],&r->format_drive,&r->format_options)) return 2; }
        else if (!strcmp(argv[i],"--explore") || !strcmp(argv[i],"--open")) {
            r->presentation=files_presentation_argument(argv[i]);
        }
        else if (!strcmp(argv[i],"--folder-options")) r->folder_options=1;
        /* fx-rtfm round 2: only /Programs/areatest passes this (apps/areatest/model.c at_ui_private_argument); no menu,
         * shortcut or shell verb does. The process's operations go to a private Undo context (operations.h). */
        else if (!strcmp(argv[i],"--areatest-undo")) { if (routed) return 2; fm_undo_private=1; if(setenv("CIUKI_AREATEST_OBSERVE","1",1))return 2; }
        else if (!strcmp(argv[i],"--documents-properties")) r->documents_properties=1;
        else if (!strncmp(argv[i],"--network-password=",19)) {
            r->network_password=argv[i]+19;
            if(strlen(r->network_password)>=sizeof(((struct files_app *)0)->network.unc) || r->network_password[0]!='\\' || r->network_password[1]!='\\')return 2;
            r->network_drive=3;
        }
        else if (!strcmp(argv[i],"--map-drive")) r->network_drive=1;          /* fx-bc-ux1: My Computer / Network Neighborhood menus */
        else if (!strcmp(argv[i],"--disconnect-drive")) r->network_drive=2;
        else if (!strncmp(argv[i],"--select=",9)) {
            r->select_target=argv[i]+9;
            if (r->select_target[0]!='/' || fm_parent(r->shell_parent,r->select_target)) return 2;
            r->path=r->shell_parent;
        }
        else if (!strncmp(argv[i],"--mount=",8)) { r->mount_path=argv[i]+8; if (!r->mount_path[0]) return 2; }
        else if (!strncmp(argv[i],"--open=",7)) {
            r->shell_path=argv[i]+7;if(r->shell_path[0]!='/' || fm_parent(r->shell_parent,r->shell_path))return 2;
            r->open_document=r->shell_path;r->path=r->shell_parent;
        }
        else if (!strcmp(argv[i],"--builtin-properties")) r->builtin=1;
        else if (!strcmp(argv[i],"--builtin-find-target")) { r->builtin=1; r->find_target=1; }
        else if (!strncmp(argv[i],"--builtin-program=",18)) r->builtin_program=argv[i]+18;
        else if (!strncmp(argv[i],"--builtin-argument=",19)) r->builtin_argument=argv[i]+19;
        else if (!strncmp(argv[i],"--builtin-label=",16)) r->builtin_label=argv[i]+16;
        else if (!strncmp(argv[i],"--find-target=",14)) { r->property=argv[i]+14; r->find_target=1; if (!r->property[0]) return 2; }
        else if (!strncmp(argv[i],"--properties=",13)) { r->property=argv[i]+13; if (!r->property[0]) return 2; }
        /* G2: the desktop's Recycle Bin icon opens the bin, or its Properties. */
        else if (!strcmp(argv[i], "recycle:properties")) { r->path = "Recycle Bin"; r->bin_properties = 1; }  /* l10n-ignore */
        else if (!strncmp(argv[i], "find:",5)) { r->find = 1; r->path = argv[i]+5; }
        else if (!strcmp(argv[i], "people:")) r->people=1;
        else if (!strcmp(argv[i], "computer:")) r->computer=1;
        else if (!strcmp(argv[i], "dialup:")) r->dialup=1;
        else if (!strncmp(argv[i],"--zip-drop=",11)) {
            /* fx-explorerperf round 6: --zip-drop=<c|m>:@<manifest>:<archive>, a drop on a .zip icon of the desktop */
            const char *v=argv[i]+11;
            if ((v[0]!='c' && v[0]!='m') || v[1]!=':' || v[2]!='@' || r->zip_drop_paths) return 2;
            const char *colon=strchr(v+3,':');
            if (!colon || colon==v+3 || (size_t)(colon-(v+3))>=sizeof(r->zip_drop_manifest) || colon[1]!='/') return 2;
            memcpy(r->zip_drop_manifest,v+3,(size_t)(colon-(v+3))); r->zip_drop_manifest[colon-(v+3)]=0;
            r->zip_drop_archive=colon+1; r->zip_drop_move=v[0]=='m';
            if (!desk_session_handoff(r->zip_drop_manifest,"selection-") || fm_shell_selection_read(fm_native_vfs(),r->zip_drop_manifest,&r->zip_drop_paths,&r->zip_drop_count)) return 2;
            (void)unlink(r->zip_drop_manifest);
            if (fm_parent(r->zip_drop_parent,r->zip_drop_archive)) { fm_drag_free(r->zip_drop_paths,NULL,r->zip_drop_count); r->zip_drop_paths=NULL; return 2; }
            r->path=r->zip_drop_parent;
        }
        else if (!strncmp(argv[i],"--file-action=",14)) {
            char *end; long action=strtol(argv[i]+14,&end,10);
            if (*end!=':' || action<FILES_UNDO || action>FILES_NEW_REGISTERED) return 2;
            r->shell_action=(int)action; r->shell_path=end+1;
            if (r->shell_path[0]=='@') {
                const char *manifest=r->shell_path+1;
                if (!desk_session_handoff(manifest,"selection-") || fm_shell_selection_read(fm_native_vfs(),manifest,&r->shell_paths,&r->shell_count)) return 2;
                (void)unlink(manifest);
                if (fm_parent(r->shell_parent,r->shell_paths[0])) { fm_drag_free(r->shell_paths,NULL,r->shell_count); r->shell_paths=NULL; return 2; }
                r->path=r->shell_parent;
            } else if (r->shell_path[0]) { if (fm_parent(r->shell_parent,r->shell_path)) return 2; r->path=r->shell_parent; }
            else r->path="/Documents/Desktop";
        }
        else if (argv[i][0] != '-') r->path = argv[i];
        else return 2;
    }
    return 0;
}
/* A plain folder window: the only kind the resident process serves (Explorer's folder windows). Everything else
 * (Properties, Find, disk tools, file actions, the self-tests) keeps its own process. */
static int files_request_plain(const struct files_request *r)
{
    return !r->mount_path && !r->test && !fm_undo_private && !r->find_target && !r->bin_properties && !r->find && !r->people && !r->computer &&
           !r->dialup && !r->shell_action && !r->folder_options && !r->documents_properties && r->cleanup_drive<0 &&
           !r->network_drive && r->disk_tool==FM_TOOL_NONE && r->format_drive<0 && !r->builtin && !r->property && !r->open_document &&
           !r->zip_drop_paths && !r->shell_paths && !r->network_password && !r->builtin_program;
}
/* Opens the request's window and prepares its contents (main's former body up to du_run). 0, or the exit status. */
static int initial_ready(struct files_app *a)
{
    struct files_main *m=a->user;
    /* CREATE queues ShellState before CONFIGURE, on the same channel. */
    return m->window.configured;
}
static void initial_failed(struct files_app *a, int error)
{
    struct files_main *m=a->user;
    /* A silent peer may also stop reading: do not wait for a CLOSE reply. The
     * normal window teardown releases the channel and all queued surfaces. */
    m->window.error=error; m->window.closed=1;
    du_release(a->ui);
}
static int files_window_start(struct files_request *r, struct files_main **out)
{
    *out=NULL;
    if (r->builtin) {
        if (!r->builtin_program || fm_builtin_source(fm_native_vfs(),r->builtin_source,profile_root_path(),r->builtin_program,r->builtin_argument,r->builtin_label)) return 2;
        r->property=r->builtin_source;
    }
    if (r->disk_tool || r->format_drive>=0) r->path=FM_COMPUTER;
    if (r->property) { if (r->property[0]!='/' || fm_parent(r->property_parent,r->property)) return 2; r->path=r->property_parent; }
    const char *path=r->path;
    int test=r->test;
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
    if (du_window_open_resizable(&m->window, &m->ui, r->channel, width, height, title, 600, 360)) {
        fprintf(stderr, "Files: desktop connection failed: %s\n", strerror(errno));
        free(m);
        return 1;
    }
    du_help_topic(&m->ui, "files");   /* G15: F1 opens this program's Help topic */
    struct files_app *a = &m->app;
    if (files_window_properties(m,r)) {
        du_window_destroy(&m->window); free(m); return 1;
    }
    a->presentation=r->presentation; a->initial_ready=initial_ready; a->initial_failed=initial_failed;
    a->network_action=fm_network_action; a->network_targets=fm_network_drive_targets;
    fm_registry_exchange=files_registry_exchange;
    if (!fm_registry_revision) fm_registry_revision=files_registry_revision;
    du_registry_exchange=files_registry_exchange;   /* fx-sshchk round 5: the dialogs read Folder Options there */
    du_file_icon_registry=fm_registry_get;
    a->shell_open=shell_open; a->shell_record=shell_record; a->folder_open=open_folder;a->target_open=target_open; a->target_stat=native_target_stat; a->dos_settings=dos_settings;a->dos_command_settings=dos_command_settings;a->sharing=sharing;
    a->shell_paths=r->shell_paths; a->shell_count=r->shell_count; r->shell_paths=NULL; r->shell_count=0;
    a->global_resource_warnings=!test;
    a->user = m; a->test = test; a->spawn = launch; a->drop=drop; a->drag_begin=drag_begin; a->drag_status=drag_status; a->close = close_window; a->close_declined=close_declined; a->detach=detach_window; a->click_style=click_style; a->shell_state=shell_state;
    a->poll_clipboard=1; a->media_label_key=media_label_key; a->media_label=media_label; a->media_autoplay=media_autoplay; a->media_read=media_read; a->media_remove=media_remove; a->media_blockers=media_blockers;
    a->media_load=media_load; a->media_space=media_space; a->media_filesystem=media_filesystem; a->ntfs_status=ntfs_status;
    a->media_mount=media_mount;
    a->media_defrag=media_defrag; a->media_convert=media_convert; a->media_format=media_format; a->media_format_status=media_format_status; a->cleanup_fs=fm_native_cleanup_vfs();
    a->backup_call=native_backup; a->media_image=media_image; a->media_format=media_format; a->cleanup_fs=fm_native_cleanup_vfs();
    a->zip_list=files_zip_list; a->zip_extract=files_zip_extract_progress;
    a->zip_list_ex=files_zip_list_ex; a->zip_known=files_zip_known; a->zip_open_member=files_zip_open_member;   /* fx-explorerperf */
    a->zip_stage=files_zip_stage;   /* fx-explorerperf round 2: Copy, Copy To and drag out of a compressed folder */
    a->zip_update=files_zip_update; /* fx-explorerperf round 5: writable compressed folders */
    a->progress_delay_ns=1000000000ull;   /* fx-extractprogress: Explorer shows a progress dialog after about a second */
    a->file_info=native_info; a->file_link=native_link; a->set_attributes=native_attributes; a->compression_step=native_compression_step; a->set_label=native_label; a->volume_label=native_volume_label; a->version_info=fm_native_version;
    a->dos_profile_read=native_dos_profile; a->dos_profile_write=native_dos_profile_save; a->dos_update=native_dos_update;
    a->dos_version=native_dos_version;
    a->dos_usage=native_dos_usage; a->set_dos_usage=native_set_dos_usage;
    a->property_find_pending=r->find_target;
    if (r->property) snprintf(a->property_request,sizeof(a->property_request),"%s",r->property);
    if (test) a->checkpoint = checkpoint;
    m->window.close_request = close_request; m->window.message = on_message; m->window.user = a;
    a->show_bin_properties = r->bin_properties; a->find_initial = r->find; a->find_window=r->find;
    a->show_folder_options=r->folder_options;
    a->show_network_drive=r->network_drive;
    if(r->network_password) {
        snprintf(a->network.unc,sizeof(a->network.unc),"%s",r->network_password);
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
    if (r->cleanup_drive>=2) { a->disk_drive=r->cleanup_drive; a->disk_pending=1; }
    a->disk_tool_request=r->disk_tool; a->disk_tool_drive=r->disk_tool_drive;
    if (r->format_drive>=0) {   /* fx-win16beta round 3: cancelled until a format completes or fails */
        a->format_request=1; a->format_drive=r->format_drive; a->format_options=r->format_options; a->format_result=FM_FORMAT_CANCEL;
    }
    if (r->documents_properties) files_documents_properties(a);
    if (r->shell_action) files_shell_action(a,r->shell_action,r->shell_path);
    if (r->zip_drop_paths) {
        if (files_zip_drop(a,r->zip_drop_archive,r->zip_drop_paths,r->zip_drop_count,r->zip_drop_move)) fm_drag_free(r->zip_drop_paths,NULL,r->zip_drop_count);
        r->zip_drop_paths=NULL; r->zip_drop_count=0;
    }
    if (r->open_document) files_open_document(a,r->open_document);
    if (r->mount_path) (void)files_mount_image(a,r->mount_path);
    if (r->select_target) (void)files_select_target(a,r->select_target);
    /* Fixed placement keeps the scripted desktop case deterministic. */
    if (test) du_window_move(&m->window, 4, 36);
    *out=m;
    return 0;
}
static void files_window_end(struct files_main *m)
{
    files_destroy(&m->app);
    du_window_destroy(&m->window);
    free(m);
}

/* fx-filesresident: the resident process. Windows 98's Explorer is one process for every folder window: "When you
 * open an Explorer window, the request is handed off to a running copy of Explorer, and the copy of Explorer you
 * launched exits" (Raymond Chen, The Old New Thing, 2011-03-25). The desktop is the hand-off point here: it sends the
 * host connection each new window's arguments and the spare channel to open it on (protocol.h FOLDER_WINDOW), as
 * ReactOS browseui desktopipc.cpp SHCreateFromDesktop posts WM_EXPLORER_OPEN_NEW_WINDOW with a shared packet to the
 * running desktop process. The kernel passes no message endpoint in a message (channel.c pipe_attachment), so the
 * connection and the spares are inherited when the desktop starts this process (--host-fds). Windows gives each folder window its own thread (desktopipc.cpp SHOpenFolderWindow: CreateThread
 * BrowserThreadProc, its own message loop); libdeskui keeps per-process state without compiler TLS (ciuki.ld), so one
 * UI thread serves every window here (du_windows_wait), with the folder, icon and transfer work on their workers. */
struct files_host {
    int fd;                                   /* host connection; -1: not (or no longer) resident */
    int (*start)(struct files_request *,struct files_main **); /* window creation boundary */
    uint32_t server_pid;
    struct files_main *windows[DU_WAIT_WINDOWS]; struct du_window *wait[DU_WAIT_WINDOWS]; int failed[DU_WAIT_WINDOWS]; unsigned count;
    struct du_completion icons;               /* the icon worker's wake: every window's icons come from it */
    int icons_on;
    int spare_base, spare_count; uint32_t spares_used;   /* the inherited window channels; bit k: spare k taken */
    int pending_fd; uint32_t pending_serial, pending_total, pending_bytes, pending_spare;
    char pending[DESK_FOLDER_WINDOW_MAX+1];
};
static void host_pending_drop(struct files_host *h)
{
    if (h->pending_fd>=0) close(h->pending_fd);
    h->pending_fd=-1; h->pending_serial=h->pending_total=h->pending_bytes=h->pending_spare=0;
}
/* No longer resident: the desktop closed the connection (logoff, shutdown, a changed launch environment) or broke the
 * protocol. The open windows stay; the process ends with the last one, as a single-window Files does. */
static void host_retire(struct files_host *h, const char *why)
{
    if (h->fd<0) return;
    fprintf(stderr,"[files] host retired reason=%s windows=%u\n",why,h->count);
    host_pending_drop(h);
    close(h->fd); h->fd=-1;
}
static void host_open(struct files_host *h)
{
    int fd=h->pending_fd; h->pending_fd=-1;
    uint64_t began=du_now();
    char *argv[8]; int argc=0; argv[argc++]="files";
    for (uint32_t at=0; at<h->pending_total; ) {
        if (argc==(int)(sizeof(argv)/sizeof(argv[0]))-1) { close(fd); fprintf(stderr,"[files] host refused: arguments\n"); return; }
        argv[argc++]=h->pending+at;
        at+=(uint32_t)strlen(h->pending+at)+1;
    }
    argv[argc]=NULL;
    struct files_request *r=malloc(sizeof(*r));
    int status=r ? 0 : 1;
    if (r) { files_request_init(r); status=files_parse(r,argc,argv,1); }
    if (!status && (!files_request_plain(r) || h->count==DU_WAIT_WINDOWS)) status=2;
    struct files_main *m=NULL;
    if (!status) { r->channel=fd; fd=-1; status=h->start(r,&m); }
    if (r) { if (r->shell_paths) fm_drag_free(r->shell_paths,NULL,r->shell_count); free(r); }
    if (fd>=0) close(fd);
    if (status || !m) { fprintf(stderr,"[files] host window refused status=%d\n",status); return; }
    h->windows[h->count]=m; h->failed[h->count]=0; h->count++;
    fprintf(stderr,"[files] host window pid=%u windows=%u start_us=%llu\n",(unsigned)getpid(),h->count,
            (unsigned long long)((du_now()-began)/1000u));
}
static void host_window_chunk(struct files_host *h, struct ciuki_message *msg)
{
    for (unsigned i=0;i<msg->fd_count && i<4;i++) close(msg->fds[i]);   /* FOLDER_WINDOW carries none */
    int ok=msg->length>=20 && msg->length<=20+DESK_ARG_MAX && !msg->fd_count;
    uint32_t offset=ok ? desk_get32(msg->data+4) : 1, total=ok ? desk_get32(msg->data+8) : 0;
    uint32_t serial=ok ? desk_get32(msg->data+12) : 0, spare=ok ? desk_get32(msg->data+16) : 0, bytes=ok ? msg->length-20 : 0;
    if (ok && !offset) {
        /* a new window: its spare is one this process inherited and has not used */
        host_pending_drop(h);
        if (spare<(uint32_t)h->spare_count && !(h->spares_used&(1u<<spare))) {
            h->spares_used|=1u<<spare;
            h->pending_fd=h->spare_base+(int)spare; h->pending_serial=serial; h->pending_total=total; h->pending_spare=spare;
        }
    }
    if (!ok || !serial || h->pending_fd<0 || serial!=h->pending_serial || total!=h->pending_total ||
        spare!=h->pending_spare || offset!=h->pending_bytes || total>DESK_FOLDER_WINDOW_MAX || bytes>total-offset ||
        (total>offset && !bytes)) {
        fprintf(stderr,"[files] host refused a FOLDER_WINDOW chunk offset=%u total=%u spare=%u bytes=%u\n",offset,total,spare,bytes);
        host_pending_drop(h); return;
    }
    for (uint32_t k=0;k<bytes;k++) if (msg->data[20+k] && msg->data[20+k]<32) {
        fprintf(stderr,"[files] host refused a FOLDER_WINDOW: control character\n"); host_pending_drop(h); return;
    }
    memcpy(h->pending+offset,msg->data+20,bytes); h->pending_bytes+=bytes;
    if (h->pending_bytes<total) return;
    h->pending[total]=0;
    /* each word ends with one NUL; the validator takes the words, not the separators */
    int valid=!total || !h->pending[total-1];
    for (uint32_t at=0; valid && at<total; ) {
        size_t n=strlen(h->pending+at);
        valid=desk_utf8_valid((const uint8_t *)h->pending+at,(unsigned)n);
        at+=(uint32_t)n+1;
    }
    if (!valid) { fprintf(stderr,"[files] host refused a FOLDER_WINDOW: arguments\n"); host_pending_drop(h); return; }
    host_open(h);
}
static void host_service(struct files_host *h)
{
    for (unsigned n=0; h->fd>=0 && n<32; n++) {
        struct ciuki_message msg;
        int r=ciuki_channel_recv(h->fd,&msg,DONTWAIT);
        if (r<0) {
            if (errno==EAGAIN || errno==EINTR) break;
            fprintf(stderr,"[files] host receive failed errno=%d\n",errno); host_retire(h,"transport"); break;
        }
        if (!r) { host_retire(h,"closed"); break; }
        if (!msg.sender_pid || (h->server_pid && msg.sender_pid!=h->server_pid) || msg.length<4 || msg.length>256 ||
            msg.data[0]!=DESK_SHELL_VERSION || msg.fd_count>4) {
            for (unsigned i=0;i<msg.fd_count && i<4;i++) close(msg.fds[i]);
            host_retire(h,"protocol"); break;
        }
        h->server_pid=msg.sender_pid;
        fprintf(stderr,"[files] host message op=%u length=%u\n",(unsigned)msg.data[1],(unsigned)msg.length);
        switch (msg.data[1]) {
        case DESK_FOLDER_WINDOW: host_window_chunk(h,&msg); break;
        case DESK_CLOSE_REQUEST: case DESK_CLOSED: case DESK_END_SESSION:
            for (unsigned i=0;i<msg.fd_count && i<4;i++) close(msg.fds[i]);
            host_retire(h,"desktop"); break;
        default:   /* broadcasts (settings, power) are for windows; their own channels carry them */
            for (unsigned i=0;i<msg.fd_count && i<4;i++) close(msg.fds[i]);
        }
    }
}
/* fx-uiperf round 2 (lead decision D2): the resident Files' own resident size, from the kernel's process list (call
 * 70, the Task Manager's Memory column: resident pages x 4 KiB), once the idle host is up. Weak: the host-side
 * replays of this file have no kernel. */
extern int ciuki_proc_list(void *buffer, uint32_t bytes) __attribute__((weak));
static void host_resident_record(const char *when)
{
    if (!ciuki_proc_list) return;
    enum { RECORDS=160 };
    size_t bytes=sizeof(struct ciuki_proc_system)+(size_t)RECORDS*sizeof(struct ciuki_proc_record);
    uint8_t *list=malloc(bytes);
    if (!list) return;
    int n=ciuki_proc_list(list,(uint32_t)bytes), error=n<0 ? errno : 0;
    uint32_t self=(uint32_t)getpid(), pages=0; int found=0;
    for (int i=0;i<n && i<RECORDS;i++) {
        struct ciuki_proc_record r;
        memcpy(&r,list+sizeof(struct ciuki_proc_system)+(size_t)i*sizeof(r),sizeof(r));
        if (r.size==sizeof(r) && r.pid==self) { pages=r.resident_pages; found=1; break; }
    }
    free(list);
    if (found) fprintf(stderr,"[files] host resident when=%s pid=%u resident_kib=%u\n",when,(unsigned)self,(unsigned)pages*4u);
    else fprintf(stderr,"[files] host resident when=%s pid=%u resident_kib=unknown error=%d\n",when,(unsigned)self,error);
}
static int files_host_run(struct files_main *first, int host_fd, int spare_base, int spare_count)
{
    struct files_host *h=calloc(1,sizeof(*h));
    if (!h) {
        close(host_fd);
        if (!first) return -1;   /* fx-uiperf round 2: started without a window (--host-only) */
        int r=du_run(&first->window,idle,&first->app); files_window_end(first); return r;
    }
    h->start=files_window_start;
    h->fd=host_fd; h->pending_fd=-1; h->spare_base=spare_base; h->spare_count=spare_count;
    if (first) { h->windows[0]=first; h->count=1; }
    fprintf(stderr,"[files] host start pid=%u fd=%d spares=%d+%d windows=%u\n",(unsigned)getpid(),host_fd,spare_base,spare_count,h->count);
    if (!du_completion_init(&h->icons)) {
        h->icons_on=1;
        if (du_file_icons_start(du_completion_notify,&h->icons)) fprintf(stderr, "Files: icon worker unavailable\n");
    }
    if (!first) host_resident_record("idle");   /* fx-uiperf round 2 (D2) */
    int result=0;
    for (;;) {
        uint64_t now=du_now();
        for (unsigned i=0;i<h->count;) {
            struct files_main *m=h->windows[i];
            int r=h->failed[i] ? -1 : du_window_turn(&m->window,now);
            if (m->window.error) r=-1;
            if (r>0) { idle(&m->app); i++; continue; }
            if (r<0 && h->count==1 && h->fd<0) result=r;
            files_window_end(m);
            h->windows[i]=h->windows[--h->count]; h->failed[i]=h->failed[h->count];
        }
        host_service(h);
        if (!h->count && h->fd<0) break;
        struct pollfd extra[DU_WAIT_EXTRA]; unsigned n=0;
        if (h->fd>=0) extra[n++]=(struct pollfd){h->fd,POLLIN,0};
        if (h->icons_on) extra[n++]=(struct pollfd){h->icons.fd[0],POLLIN,0};
        uint64_t deadline=UINT64_MAX;
        for (unsigned i=0;i<h->count;i++) h->wait[i]=&h->windows[i]->window;
        if (du_windows_wait(h->wait,h->count,extra,n,deadline,h->failed)) { result=-1; break; }
        for (unsigned k=0;k<n;k++) {
            if (h->icons_on && extra[k].fd==h->icons.fd[0] && extra[k].revents) {
                if (du_completion_take(&h->icons)) { du_file_icons_start(NULL,NULL); du_completion_destroy(&h->icons); h->icons_on=0; }
            } else if (extra[k].fd==h->fd && (extra[k].revents&(POLLERR|POLLNVAL|POLLHUP)) && !(extra[k].revents&POLLIN)) host_retire(h,"hang-up");
        }
    }
    while (h->count) files_window_end(h->windows[--h->count]);
    host_retire(h,"exit");
    du_file_icons_stop();   /* joins the worker before its wake object goes */
    if (h->icons_on) du_completion_destroy(&h->icons);
    free(h);
    return result;
}

int main(int argc, char **argv)
{
    (void)setlocale(LC_ALL, ""); /* G24: opt into the user's regional formats. */
    /* Installer staging can extract before a desktop channel exists. */
    /* A desktop launch supplies its channel before the command's words.
     * The extraction consumer remains headless and never opens that channel. */
    const char *archive=NULL,*destination=NULL;
    int extraction=files_zip_command(argc,argv,&archive,&destination);
    if(extraction<0)return 2;
    if (extraction) {
        int error=files_zip_extract(fm_native_vfs(),archive,destination);
        fprintf(stderr,"[files] extract-zip result=%d\n",error);
        if (error) fprintf(stderr,"%s: %s\n",_("ZIP extraction failed"),strerror(-error));
        return error ? 1 : 0;
    }
    struct files_request *req=malloc(sizeof(*req));
    if (!req) return 1;
    files_request_init(req);
    int status=files_parse(req,argc,argv,0);
    if (status) { free(req); return status; }
    if (req->people) { int channel=req->channel; free(req); return find_people(channel); }
    if (req->computer || req->dialup) { int channel=req->channel, dialup=req->dialup; free(req); return files_network_run(channel,dialup); }
    if (req->host_only) {
        /* fx-uiperf round 2 (lead decision D2): the desktop starts the resident Files at session idle, before any folder
         * window, as Windows 98's Explorer runs before its first folder window (each window a thread of that process,
         * docs/design/files-explorer-performance.md round 7). Its windows come as FOLDER_WINDOW requests. */
        int host_fd=req->host_fd, spare_base=req->spare_base, spare_count=req->spare_count;
        free(req);
        if (host_fd<=0) return 2;
        return files_host_run(NULL,host_fd,spare_base,spare_count)<0 ? 1 : 0;
    }
    int hostable=files_request_plain(req), test=req->test;
    int host_fd=req->host_fd, spare_base=req->spare_base, spare_count=req->spare_count;
    struct files_main *m=NULL;
    status=files_window_start(req,&m);
    if (req->shell_paths) fm_drag_free(req->shell_paths,NULL,req->shell_count);
    free(req);
    if (status) return status;
    int r;
    /* fx-filesresident: the desktop started this process as the resident Files (it inherited the connections) */
    if (hostable && host_fd>0) r=files_host_run(m,host_fd,spare_base,spare_count);
    else {
        if (host_fd>0) {
            fprintf(stderr,"[files] host not used plain=%d\n",hostable);
            close(host_fd); for (int k=0;k<spare_count;k++) close(spare_base+k);
        }
        /* fx-exeicons: own icons are extracted off the UI thread (a CD spinning
         * up never stalls the window); scripted gate runs extract in line. */
        if (!test && du_file_icons_start(m->ui.wake, m->ui.wake_ctx)) fprintf(stderr, "Files: icon worker unavailable\n");
        if(fm_undo_private) {
            if(setenv("CIUKI_AREATEST_OBSERVE","1",1))return 2;
            snprintf(areatest_point_path,sizeof(areatest_point_path),"/Documents/SelfTest/ATPOINT%u",(unsigned)getpid());
            areatest_point_fd=open(areatest_point_path,O_RDWR|O_CREAT|O_EXCL|O_CLOEXEC,0600);
            if(areatest_point_fd>=0)areatest_point_born=du_now();
        }
        r = du_run(&m->window, idle, &m->app);
        if (m->window.error) r=-1;
        /* fx-win16beta round 3: --format=X: ends with its outcome (disk_tools.h); a desktop connection lost before any
         * format is an error, not a cancellation */
        int format=m->app.format_standalone ? (r<0 && m->app.format_result==FM_FORMAT_CANCEL ? FM_FORMAT_ERROR : m->app.format_result) : -1;
        if (format>=0) fprintf(stderr,"[files] format drive=%c result=%d\n",'A'+m->app.format_drive,format);
        if(areatest_point_fd>=0) {close(areatest_point_fd);unlink(areatest_point_path);areatest_point_fd=-1;}
        /* The former order: the icon worker wakes the window's completion, so it stops before the window goes. */
        files_destroy(&m->app);
        if (fm_undo_private) (void)fm_undo_session_start(fm_native_vfs());
        fm_network_shutdown();
        du_file_icons_stop();
        du_window_destroy(&m->window);
        free(m);
        if (format>=0) return format;
        return r < 0 ? 1 : 0;
    }
    fm_network_shutdown();
    return r < 0 ? 1 : 0;
}
