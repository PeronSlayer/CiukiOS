/* SPDX-License-Identifier: MIT */
#include "../libprint/print.h"
#include "../libprint/dialog.h"
#include "../libprint/provider.h"
#include "../libprint/details.h"
#include "../libprint/pointprint_connect.h"
#include "../libprint/pointprint_package.h"
#include "../libprint/pointprint_stage.h"
#include "../libprint/pointprint_install.h"
#include "../libprint/pointprint_client.h"   /* continuation 17: the installer broker client */
#include "../libprint/printconn_status.h"   /* continuation 20: the relay exit status */
#include "../libprint/nwcred.h"            /* continuation 21: the NetWare password list */
#include "../libprint/netprint_netware.h"
#if defined(__i386__)
#include "../logon/sys_ciuki.h"
#endif
#include "../libdeskui/deskui.h"
#include "../libdeskui/job.h"
#include "../accessories/acc.h"
#include "../accessories/viewer.h"
#include "../files/operations.h"
#include "../desktop/profile.h"
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <limits.h>
#include "l10n.h"

/* fx-resize: the default client size, also the minimum track size (both button rows hold their labels). */
#define PRINTERS_W 660
#define PRINTERS_H 430
enum { LIST=1,JOBS,ADD,DEFAULT,PRINTER_PAUSE,PURGE,PAUSE,RESUME,CANCEL,STATUS,NAME,PORT,DRIVER,FINISH,BACK,INTRO,OFFLINE,NAME_LABEL,PORT_LABEL,PROPERTIES,SAVE_PROPERTIES,RESTART,REFRESH,ABOUT,PRINT_DROP,SHORTCUT,
       KIND,PASSWORD,PASSWORD_LABEL,CAPTURE_NEW,CAPTURE,CONNECT,DRIVER_LABEL,KIND_LABEL,POINT_DISCOVER,POINT_COPY,POINT_MEDIA,POINT_PASSWORD,POINT_DETECT,POINT_COMMIT,POINT_TESTPAGE,
       DELETE_PRINTER,NW_VERIFY,HAVE_DISK,HD_LABEL,HD_LIST };
static int point_command(int c){return c>=POINT_DISCOVER && c<=POINT_TESTPAGE;}
/* Modal dialogs of this window (libprint/dialog.c uses 31000..31002). */
enum { DELETE_DIALOG=33010,NW_DIALOG=33011,HD_BROWSE=33012,HD_MODELS=33013,CONNECT_DIALOG=33100,CAPTURE_DIALOG,POINT_CONFIRM };
enum { POINT_ANSWER_CONFIRM,POINT_ANSWER_MEDIA,POINT_ANSWER_RETRY,POINT_ANSWER_PASSWORD,POINT_ANSWER_DISK,POINT_ANSWER_BROWSE,POINT_ANSWER_EXISTING,POINT_ANSWER_DOWNGRADE,POINT_ANSWER_DEFAULT,POINT_ANSWER_TESTPAGE,POINT_ANSWER_SIGNATURE };
/* fx-netprint. Windows 98 connects a network printer when it is added
 * (WNetAddConnection2, RESOURCETYPE_PRINT) and asks for its password;
 * the kernel redirector keeps that connection and its password for this
 * logon session, so the spooler prints without seeing the password. */
#if defined(__i386__)
#include <ciuki/abi.h>
extern int ciuki_devctl(int,uint32_t,void *,uint32_t);
static int net_control(struct ciuki_network_mapping *q)
{
    int fd=open("/dev/net",O_RDONLY);if(fd<0)return -1;
    q->version=CIUKI_NETWORK_VERSION;q->size=sizeof(*q);
    int r=ciuki_devctl(fd,NET_PROVIDER_CONTROL,q,sizeof(*q));int saved=errno;close(fd);errno=saved;return r<0?-1:0;
}
static int network_connect(const char *target,const char *password)
{
    struct ciuki_network_mapping *q=calloc(1,sizeof(*q));if(!q)return -1;
    snprintf(q->target,sizeof(q->target),"%s",target);
    q->operation=CIUKI_NETWORK_MAP;q->flags=CIUKI_NETWORK_PRINT;snprintf(q->password,sizeof(q->password),"%s",password);
    int e=net_control(q);
    if(e && errno==EEXIST && *password){
        /* Connect again with the password just entered. */
        memset(q,0,sizeof(*q));snprintf(q->target,sizeof(q->target),"%s",target);
        q->operation=CIUKI_NETWORK_DISCONNECT;q->flags=CIUKI_NETWORK_FORCE;(void)net_control(q);
        memset(q,0,sizeof(*q));snprintf(q->target,sizeof(q->target),"%s",target);
        q->operation=CIUKI_NETWORK_MAP;q->flags=CIUKI_NETWORK_PRINT;snprintf(q->password,sizeof(q->password),"%s",password);
        e=net_control(q);
    }else if(e && errno==EEXIST)e=0;
    int saved=errno;volatile unsigned char *w=(volatile unsigned char *)q;for(size_t i=0;i<sizeof(*q);i++)w[i]=0;
    free(q);errno=saved;return e;
}
#else
static int network_connect(const char *target,const char *password){(void)target;(void)password;errno=ENETDOWN;return -1;}
#endif
static int (*connect_printer)(const char *,const char *)=network_connect;
static void wipe(char *p,size_t n){volatile char *v=p;while(n--)*v++=0;}
struct printers {
    struct du_window window;
    struct du_ui ui;
    struct du_job work;
    struct cp_ui property;
    struct cp_printer edited;
    struct du_menu menus[4];
    struct du_menu_item printer_menu[9],document_menu[4],view_menu[1],help_menu[1];
    const char *root;
    struct cp_config config,loaded_config;
    struct cp_job jobs[CP_JOBS],loaded_jobs[CP_JOBS];
    struct cp_details details[CP_JOBS],loaded_details[CP_JOBS];
    unsigned loaded_count;
    unsigned ids[CP_JOBS],printer_ids[CP_PRINTERS],count,printers;
    struct du_item printer_items[CP_PRINTERS],job_items[CP_JOBS],attachment_items[2],driver_items[3];
    char labels[CP_PRINTERS][96],job_labels[CP_JOBS][32],states[CP_JOBS][48];
    char pages[CP_JOBS][24],sizes[CP_JOBS][40],submitted[CP_JOBS][32];
    int command,error,wizard,network,notice,capture_port,capture_new;
    int local_driver_selected;
    struct pp_connect *point;
    struct pp_connect_view point_view;
    struct pp_native_ops point_ops;
    unsigned point_sequence;
    int point_dialog,point_answer;
    char point_inf[PP_PATH];
    int point_password_tried;
    char point_user[128];
    int point_save;
    /* P4: the installation steps after a copied package (pointprint_install.h). */
    struct pp_install *install;
    struct pp_package *point_package;
    int install_cancel;
    struct pp_install_ops install_ops;
    const char *store_root;
    char install_lock[PP_PATH],final_status[256];
    unsigned install_default,install_capture;
    unsigned install_ack;              /* the user pressed Continue on the signature warning */
    struct ppw_reply install_reply;    /* the broker's last verdict (signature, policy) */
    struct pp_local_disk *point_map;   /* sized by the INF's disk table (point_map_reserve) */
    unsigned point_map_count,point_map_capacity;
#if defined(__i386__)
    struct ciuki_credential point_subject;
#endif
    char password[128];
    unsigned capture[3],loaded_capture[3];
    char port_labels[CP_PRINTERS][CP_PATH+24];
    int offline,loaded_offline;
    unsigned offline_mask,loaded_offline_mask;
    unsigned selected,id,driver;
    char name[64],port[CP_PATH];
    char **drop_paths;
    unsigned drop_count,drop_submitted;
    char **handlers;
    unsigned handler_count,handler_next;
    uint32_t pending_serial;
    int requested,close_pending,requested_properties;
    struct cp_setup_run setup_run; int setup_active;   /* fx-pointprint c30: the driver's Setup dialog of a bound printer */
    char requested_name[64], add_target[CP_PATH]; int requested_add;
    int relay,relay_error;   /* continuation 20: --relay (AddPrinterConnection through the desktop); the last real error of the setup */
    char delete_name[64];              /* the printer the Delete Printer confirmation was asked for */
    /* Continuation 21: "Enter Network Password" for a NetWare queue the print worker could not log in to (nwcred.h) */
    char nw_server[CP_NWCRED_NAME],nw_user[CP_NWCRED_NAME],nw_declined[CP_NWCRED_NAME],nw_password[128];
    int nw_tried,nw_from_queue,nw_save;
    /* Continuation 21: --relay --driver-dir=<dir> --driver-name=<model> (AddPrinterDriver through the desktop): the server-less Have Disk driver install */
    int driver_mode,driver_installed;
    /* Continuation 22: the wizard's Local printer > Have Disk: the INF folder and model chosen on the disk, the model list of the open dialog, and the install running for it */
    int hd_mode;unsigned hd_count,hd_pick;
    char hd_dir[PP_PATH],hd_model[PP_NAME],hd_label[PP_NAME+48],hd_proposed[PP_NAME];   /* hd_proposed: the model name the wizard put in the name field itself (c23) */
    struct pp_local_model *hd_models;struct du_item *hd_items;
    char driver_dir[PP_PATH],driver_name[128];
    uint64_t nw_next_ms;               /* the want list is read at most once a second */
    unsigned delete_wait_ms;           /* how long the removal waits for its cancelled documents to leave the queue */
    char shortcut[FM_PATH];
    int (*dispatch)(struct printers *,const char *);
};
static uint64_t point_now(void *v)
{
    (void)v;struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t) || t.tv_sec<0)return UINT64_MAX;
    return (uint64_t)t.tv_sec*1000u+(unsigned)t.tv_nsec/1000000u;
}
static int point_live(void *v)
{
    (void)v;
#if defined(__i386__)
    extern int ciuki_security_self(struct ciuki_credential *);
    extern int ciuki_security_session(uint32_t,uint32_t *);
    struct printers *a=v;struct ciuki_credential current={0};uint32_t state=0;
    if(ciuki_security_self(&current) || ciuki_security_session(a->point_subject.session_id,&state))return -errno;
    if(state!=CIUKI_SECURITY_SESSION_ACTIVE || memcmp(&current,&a->point_subject,sizeof(current)))return -EACCES;
#endif
    return 0;
}
/* P4: the end of one Point and Print attempt: install state, the cross-window attempt lock and the controller. */
/* Continuation 20: relay mode. The Win32 layer's AddPrinterConnection reaches this program through the desktop (W32R_PRINT_CONNECT):
 * the wizard opens on the requested \\server\printer and the user goes through the usual consent, media and signature prompts. The
 * outcome is what is left on the machine, not a path through the prompts: the call succeeded when the printer is connected when
 * the window ends (the window closes by itself once the setup finished and the list shows it); otherwise the user closed or
 * cancelled it (ERROR_CANCELLED) or the setup failed with the error it showed. The exit status carries the result (printconn_status.h). */
static int relay_connected(const struct printers *a)
{
    if(a->driver_mode)return a->driver_installed;      /* AddPrinterDriver: the driver is installed, no printer exists to look for */
    for(unsigned i=0;i<CP_PRINTERS;i++)
        if(a->config.printers[i].present && !strcasecmp(a->config.printers[i].port,a->add_target))return 1;
    return 0;
}
static uint32_t relay_result(const struct printers *a)
{
    if(relay_connected(a))return 0;
    return a->relay_error ? pp_win32_error(a->relay_error) : PCS_CANCELLED;
}
/* An error of a finished step is the reason the call failed unless a later step connects the printer; EAGAIN is a question for the user. */
static void relay_note(struct printers *a)
{
    if(a->relay && a->error && a->error!=EAGAIN)a->relay_error=a->error;
}
static void point_end(struct printers *a)
{
    pp_install_close(a->install);a->install=NULL;
    pp_package_close(a->point_package);a->point_package=NULL;
    pp_install_unlock(a->install_lock);a->install_lock[0]=0;
    a->install_default=a->install_capture=0;a->install_cancel=0;a->install_ack=0;memset(&a->install_reply,0,sizeof(a->install_reply));
    pp_connect_close(a->point);a->point=NULL;a->hd_mode=0;
}
static uint64_t install_now(void *v){struct printers *a=v;return a->point_ops.now(a->point_ops.ctx);}
static int install_poll(void *v){struct printers *a=v;return a->install_cancel ? -ECANCELED : a->point_ops.poll(a->point_ops.ctx);}
/* No printer uses an external driver yet: those bindings arrive with the installer (printing-point-and-print.md). */
static int install_in_use(void *v,const uint8_t digest[32]){(void)v;(void)digest;return 0;}
/* Delete Printer (continuation 18): the SYSTEM installer broker holds one reference per Point and Print printer; deleting the
 * printer releases it (pointprint_client.h ppc_remove). Host tests replace the seam. */
#if defined(__i386__)
static int release_native(void *v,const uint8_t digest[32],const char *name)
{
    (void)v;struct ppc c;ppc_init(&c,&lgn_client_ciuki);int e=ppc_remove(&c,digest,name);ppc_close(&c);return e;
}
#else
static int release_native(void *v,const uint8_t digest[32],const char *name){(void)v;(void)digest;(void)name;return -ENOSYS;}
#endif
static int (*release_driver)(void *,const uint8_t[32],const char *)=release_native;
/* The removal itself, on the worker thread: cancel the printer's documents, wait for the queue worker to clear them, remove
 * the printer, then release the broker's reference. Sets final_status; returns 0 or -1 with errno. */
static int delete_printer(struct printers *a)
{
    if(a->selected>=CP_PRINTERS || !a->config.printers[a->selected].present || strcmp(a->delete_name,a->config.printers[a->selected].name)){errno=ENODEV;return -1;}
    unsigned slot=a->selected;char name[64];snprintf(name,sizeof(name),"%s",a->config.printers[slot].name);
    struct cp_binding b;int bound=!cp_binding_get(a->root,slot,name,&b);
    (void)cp_purge(a->root,slot);
    int e=-1;unsigned waited=0;
    for(;;){
        e=cp_remove_printer(a->root,slot);
        if(!e || errno!=EBUSY || waited>=a->delete_wait_ms)break;
        struct timespec pause={.tv_sec=0,.tv_nsec=20000000};nanosleep(&pause,NULL);waited+=20;
    }
    if(e){
        int saved=errno;
        const char *why=saved==EBUSY ? _("Documents of this printer are still being canceled. Try again in a moment.") :
            saved==EACCES || saved==EPERM ? _("You do not have permission to delete this printer. Only an administrator can delete a local printer; you can delete your own network printers.") : NULL;
        if(why)snprintf(a->final_status,sizeof(a->final_status),"%s",why);
        errno=saved;return -1;
    }
    if(bound){
        int r=release_driver(a,b.digest,name);
        if(r)snprintf(a->final_status,sizeof(a->final_status),_("Printer \"%s\" deleted. Its installed driver could not be released: %s."),name,ciuki_strerror(-r));
    }
    if(!a->final_status[0])snprintf(a->final_status,sizeof(a->final_status),_("Printer \"%s\" deleted."),name);
    return 0;
}
/* The privileged publication and registration are the SYSTEM installer broker's (apps/printbroker); the printer itself is
 * created here, in the user's own profile, between the broker's COMMIT and FINISH (pointprint_client.h). */
static int install_create(void *v,const struct pp_install_request *r,unsigned *index)
{
    struct printers *a=v;unsigned i=0;
    if(cp_init(a->root))return -(errno?errno:EIO);
    /* Windows XP: a Point and Print connection belongs to the user who made it (HKCU\Printers\Connections) and needs no
     * administrator; a local printer is the machine's and needs the rights of the machine printer list. */
    /* A local-target install (Have Disk) creates its printer on the port the wizard named; a server's printer is the target itself. */
    const char *port=pp_install_target_local(r->target) && r->port[0] ? r->port : r->target;
    if((cp_port_network(port) ? cp_add_connection : cp_add_printer)(a->root,r->printer_name,port,0,&i))return -(errno?errno:EIO);
    /* The default flag and the DOS capture are the user's own queue settings: a failure of either leaves the printer
     * installed and shows in the printer list, never as an installation rollback. */
    if(r->make_default)(void)cp_set_default(a->root,i);
    if(r->capture)(void)cp_capture_set(a->root,r->capture-1,i);
    /* The binding of this printer to the installed generation: the print path reads it (cp_binding_get) and refuses to render
     * the printer as text without a host for the driver. A printer that cannot be bound is not left behind unbound. */
    if(cp_binding_set(a->root,i,r->printer_name,r->manifest_digest,r->model)){int e=errno?errno:EIO;(void)cp_remove_printer(a->root,i);return -e;}
    *index=i;return 0;
}
#if defined(__i386__)
static int install_commit_native(void *v,const struct pp_install_request *r,struct pp_install_result *out)
{
    struct printers *a=v;
    if(!a->point_package)return -EINVAL;
    const char *root=profile_root_path(),*temp=profile_temp();
    if(!root || strncmp(temp,root,strlen(root)) || temp[strlen(root)]!='/')return -EACCES;
    struct ppc c;ppc_init(&c,&lgn_client_ciuki);
    struct pp_install_request q=*r;
    struct pp_metadata *md=calloc(1,sizeof(*md));struct pp_manifest *mf=calloc(1,sizeof(*mf));struct pp_stage *stage=calloc(1,sizeof(*stage));
    int e=!md||!mf||!stage ? -ENOMEM : 0;
    uint8_t nonce[16];
    extern int getentropy(void *,size_t);
    /* The wizard's confirmation becomes the kernel's consent record for exactly this user, queue and manifest. */
    if(!e)e=ppc_consent(&c,q.target,q.manifest_digest,&q.consent_ticket);
    if(!e)e=pp_package_records(a->point_package,md,mf);
    if(!e && getentropy(nonce,sizeof(nonce)))e=-errno;
    if(!e)e=ppc_restage(a->point_package,temp,nonce,stage);
    if(!e){
        e=ppc_install(&c,&q,md,stage,a->install_ack,install_create,a,out,&a->install_reply);
        pp_stage_abort(stage);
        if(e)(void)ppc_revoke(&c,q.target,q.manifest_digest,q.consent_ticket);   /* a refusal leaves no consent behind */
    }else if(q.consent_ticket)(void)ppc_revoke(&c,q.target,q.manifest_digest,q.consent_ticket);
    ppc_close(&c);free(md);free(mf);free(stage);
    return e;
}
#else
/* Host builds have no broker; tests set install_commit_fn. install_create is the production callback of the native build. */
static int install_commit_native(void *v,const struct pp_install_request *r,struct pp_install_result *out){(void)install_create;(void)v;(void)r;(void)out;return -ENOSYS;}
#endif
static int (*install_commit_fn)(void *,const struct pp_install_request *,struct pp_install_result *)=install_commit_native;
static int install_commit(void *v,const struct pp_install_request *r,struct pp_install_result *out){return install_commit_fn(v,r,out);}
static int install_test_page(void *v,unsigned index)
{
    struct printers *a=v;const char *text=_("CiukiOS test page\nIf you can read this, the printer driver and the print queue work.\n");   /* c27: user-visible, translated */
    int r=cp_submit_text(a->root,index,_("Test page"),text,strlen(text),NULL,NULL);
    return r<0 ? -(errno?errno:EIO) : 0;
}
static int point_open(struct printers *a,const char *target)
{
    point_end(a);a->point_dialog=0;
    a->point_inf[0]=0;a->point_answer=POINT_ANSWER_CONFIRM;
    if(a->point_sequence>=(unsigned)(INT_MAX-POINT_CONFIRM))return -EOVERFLOW;
    unsigned sequence=++a->point_sequence;
    if(!a->point_ops.now || a->point_ops.now==point_now){
#if defined(__i386__)
        extern int ciuki_security_self(struct ciuki_credential *);
        if(ciuki_security_self(&a->point_subject))return -errno;
        if(!a->point_subject.session_id || !(a->point_subject.flags&CIUKI_CRED_INTERACTIVE) ||
           a->point_subject.uid==CIUKI_UID_GUEST || a->point_subject.uid==CIUKI_UID_SYSTEM ||
           a->point_subject.uid==CIUKI_UID_INVALID || a->point_subject.primary_gid==CIUKI_GID_GUESTS ||
           a->point_subject.group_count>CIUKI_SECURITY_GROUP_MAX)return -EACCES;
        for(unsigned i=0;i<a->point_subject.group_count;i++)
            if(a->point_subject.groups[i]==CIUKI_GID_GUESTS)return -EACCES;
#endif
        a->point_ops=(struct pp_native_ops){a,point_now,point_live,NULL,NULL};
    }
    int e=pp_install_target_local(target) ? pp_connect_open_local(a->driver_name,&a->point_ops,&a->point)
                                          : pp_connect_open(target,PP_CONNECT_AUTO,&a->point_ops,&a->point);
    if(!e){
        /* One attempt per printer across windows: another live window already running it keeps it. */
        e=pp_install_lock(a->root,target,a->install_lock);
        if(e){pp_connect_close(a->point);a->point=NULL;}
    }
    if(!e)a->point_dialog=POINT_CONFIRM+(int)sequence;
    return e;
}
static int point_stage(struct pp_stage *stage)
{
    /* No global Temp fallback: use the initiating profile's existing Temp. */
    const char *root=profile_root_path(),*temp=profile_temp();
    if(!root || strncmp(temp,root,strlen(root)) || temp[strlen(root)]!='/')return -EACCES;
    uint8_t nonce[16];
    extern int getentropy(void *,size_t);
    if(getentropy(nonce,sizeof(nonce)))return -errno;
    return pp_stage_init(stage,temp,nonce);
}
static int (*prepare_point_stage)(struct pp_stage *)=point_stage;
/* The mounted-disk map has one root per INF disk; the INF decides how many (SetupAPI has no fixed limit). */
static int point_map_reserve(struct printers *a,unsigned n)
{
    if(n<=a->point_map_capacity)return 0;
    if(n>PP_INF_DISKS)return -E2BIG;
    struct pp_local_disk *m=realloc(a->point_map,n*sizeof(*m));if(!m)return -ENOMEM;
    a->point_map=m;a->point_map_capacity=n;return 0;
}
static int point_copy(struct printers *a)
{
    struct pp_stage *stage=calloc(1,sizeof(*stage));if(!stage)return -ENOMEM;
    int e=prepare_point_stage(stage);
    if(!e)e=a->command==POINT_MEDIA ? pp_connect_local_media_disks(a->point,a->point_view.ticket,a->point_inf,
                                                              a->point_map,a->point_map_count,stage) :
                                    pp_connect_copy(a->point,a->point_view.ticket,stage);
    free(stage);return e;
}
static void message(struct du_window *,const struct desk_packet *,void *);
static int launch_handler(struct printers *a,const char *path)
{
    size_t n=strlen(path);if(n>DESK_ARG_MAX)return -ENAMETOOLONG;
    struct ciuki_message m;desk_message(&m,DESK_LAUNCH,(unsigned)(26+n));
    if(!++a->window.request_serial)++a->window.request_serial;
    desk_put32(m.data+4,a->window.request_serial);desk_put32(m.data+8,10);
    memcpy(m.data+12,"shell-open",10);desk_put32(m.data+22,(uint32_t)n);memcpy(m.data+26,path,n);
    if(du_window_queue(&a->window,&m))return -errno;
    a->pending_serial=a->window.request_serial;return 0;
}
static int write_record(const char *path,const struct desk_launch_record *r)
{
    uint8_t *bytes=malloc(DESK_LINK_BYTES);if(!bytes)return -ENOMEM;
    unsigned n=desk_link_encode(r,bytes,DESK_LINK_BYTES);int e=n?0:-EINVAL;
    int fd=e?-1:open(path,O_WRONLY|O_CREAT|O_EXCL,0600);if(!e && fd<0)e=-errno;
    if(fd>=0){
        unsigned at=0;while(!e && at<n){ssize_t done=write(fd,bytes+at,n-at);if(done<0){if(errno==EINTR)continue;e=-errno;}else if(!done)e=-EIO;else at+=(unsigned)done;}
        if(!e && fsync(fd))e=-errno;
        if(close(fd) && !e)e=-errno;
        if(e)unlink(path);
    }
    free(bytes);return e;
}
static int stage_handler(struct printers *a,const struct desk_launch_record *r)
{
    char path[256];int n=snprintf(path,sizeof(path),"%s/printto-%u-%u.lnk",profile_temp(),(unsigned)getpid(),a->handler_count);
    if(n<0 || (unsigned)n>=sizeof(path) || (unsigned)n>DESK_ARG_MAX)return -ENAMETOOLONG;
    int e=write_record(path,r);if(e)return e;
    char *copy=strdup(path);if(!copy){unlink(path);return -ENOMEM;}
    a->handlers[a->handler_count++]=copy;return 0;
}
static int create_shortcut(struct printers *a)
{
    char directory[200];if(!profile_folder(directory,sizeof(directory),"Desktop"))snprintf(directory,sizeof(directory),"%s/Desktop",profile_home()); /* l10n-ignore: profile folder name */
    if(a->selected>=CP_PRINTERS)return -ENODEV;
    const struct cp_printer *p=&a->config.printers[a->selected];
    if(!p->present || strchr(p->name,'"'))return -EINVAL;
    struct desk_launch_record *r=calloc(1,sizeof(*r));if(!r)return -ENOMEM;
    snprintf(r->label,sizeof(r->label),"%s",p->name);strcpy(r->target,"/Programs/printers");r->show=1;
    snprintf(r->arguments,sizeof(r->arguments),"\"--printer=%u:%s\"",a->selected,p->name);
    char name[64];snprintf(name,sizeof(name),"%s",p->name);
    for(char *q=name;*q;q++)if(strchr("/\\:*?<>|",*q) || (unsigned char)*q<32)*q='_';
    int e=-EEXIST;
    for(unsigned i=0;i<1000 && e==-EEXIST;i++){
        if(i)snprintf(a->shortcut,sizeof(a->shortcut),"%s/%s (%u).lnk",directory,name,i);
        else snprintf(a->shortcut,sizeof(a->shortcut),"%s/%s.lnk",directory,name);
        e=write_record(a->shortcut,r);
    }
    free(r);return e;
}
static void drop_free(struct printers *a)
{
    for(unsigned i=0;i<a->drop_count;i++)free(a->drop_paths[i]);
    free(a->drop_paths);a->drop_paths=NULL;a->drop_count=0;
    for(unsigned i=0;i<a->handler_count;i++){unlink(a->handlers[i]);free(a->handlers[i]);}
    free(a->handlers);a->handlers=NULL;a->handler_count=a->handler_next=0;a->pending_serial=0;
    free(a->hd_models);free(a->hd_items);a->hd_models=NULL;a->hd_items=NULL;a->hd_count=0;
}
static int print_file(struct printers *a,const char *path)
{
    struct stat source;if(stat(path,&source))return -1;
    if(!S_ISREG(source.st_mode)){errno=EINVAL;return -1;}
    const struct cp_printer *printer=&a->config.printers[a->selected];
    if(printer->driver>CP_PCL){errno=EINVAL;return -1;}
    struct desk_launch_record *handler=calloc(1,sizeof(*handler));if(!handler){errno=ENOMEM;return -1;}
    int registered=fm_printto(path,printer->name,"CiukiOS native",printer->port,handler); /* l10n-ignore: print handler driver tag */
    if(!registered){int e=stage_handler(a,handler);free(handler);if(e){errno=-e;return -1;}return 1;}
    free(handler);
    if(registered!=-ENOENT && registered!=-ENOEXEC && registered!=-ENOSYS && registered!=-EPIPE){errno=-registered;return -1;}
    const char *ext=strrchr(path,'.');int image=viewer_is_image_name(path);
    int text=ext && (!strcasecmp(ext,".txt") || !strcasecmp(ext,".log") ||
        !strcasecmp(ext,".ini") || !strcasecmp(ext,".csv") || !strcasecmp(ext,".md"));
    if(!image && !text){errno=EOPNOTSUPP;return -1;}
    FILE *f=fopen(path,"rb");if(!f)return -1;
    struct stat st;int e=0;
    if(fstat(fileno(f),&st))e=errno;
    else if(!S_ISREG(st.st_mode))e=EINVAL;
    else if(st.st_size<0 || (uint64_t)st.st_size>CP_MAX_BYTES)e=EFBIG;
    size_t n=e?0:(size_t)st.st_size;uint8_t *data=e?NULL:malloc(n?n:1);
    if(!e && !data)e=ENOMEM;
    if(!e && (fread(data,1,n,f)!=n || ferror(f)))e=EIO;
    if(fclose(f) && !e)e=EIO;
    int result=-1;
    if(!e && image){
        struct viewer_image im={0};int decoded=viewer_decode(data,n,path,&im);
        if(decoded)e=-decoded;
        else {result=cp_submit_image(a->root,a->selected,acc_basename(path),im.pixels,(unsigned)im.width,(unsigned)im.height,NULL,NULL);if(result<0)e=errno;}
        viewer_free(&im);
    }else if(!e){
        if(memchr(data,0,n))e=EILSEQ;
        else {result=cp_submit_text(a->root,a->selected,acc_basename(path),data,n,NULL,NULL);if(result<0)e=errno;}
    }
    free(data);if(e)errno=e;return result<0?-1:0;
}
static int nw_verify_job(struct printers *);
static void background(void *v)
{
    struct printers *a=v;int e=0;
    if(point_command(a->command)){
        if(a->command==POINT_PASSWORD){
            /* The entered password goes only to the initiating session's own connection to the denied share. */
            e=pp_connect_password(a->point,a->point_view.ticket,a->point_user,a->password,a->point_save ? PP_PASSWORD_SAVE : 0u);
            wipe(a->password,sizeof(a->password));wipe(a->point_user,sizeof(a->point_user));
        }else if(a->command==POINT_DETECT)e=pp_install_detect(a->install);
        else if(a->command==POINT_COMMIT){struct pp_install_result done;e=pp_install_commit(a->install,a->name,a->install_default,a->install_capture,&done);}
        else if(a->command==POINT_TESTPAGE)e=pp_install_test_page(a->install);
        else e=a->command==POINT_DISCOVER ? pp_connect_discover(a->point) : point_copy(a);
        a->error=e<0 ? -e : e;return;
    }
    if(cp_init(a->root))e=-1;
    if(!e)switch(a->command){
    case DEFAULT:e=cp_set_default(a->root,a->selected);break;
    case PRINTER_PAUSE:e=cp_printer_pause(a->root,a->selected,!a->config.printers[a->selected].paused);break;
    case PURGE:e=cp_purge(a->root,a->selected);break;
    case PAUSE:e=cp_job_control(a->root,a->id,CP_PAUSE);break;
    case RESUME:e=cp_job_control(a->root,a->id,CP_RESUME);break;
    case CANCEL:e=cp_job_control(a->root,a->id,CP_CANCEL);break;
    case OFFLINE:e=cp_printer_offline(a->root,a->selected,!a->offline);break;
    case RESTART:e=cp_job_control(a->root,a->id,CP_RESTART);break;
    case SAVE_PROPERTIES:e=cp_printer_update(a->root,a->selected,&a->edited);break;
    case DELETE_PRINTER:e=delete_printer(a);break;
    case NW_VERIFY:e=nw_verify_job(a);break;
    case FINISH:{
        unsigned index=0;a->notice=0;e=(a->network ? cp_add_connection : cp_add_printer)(a->root,a->name,a->port,a->driver,&index);   /* a network printer is the user's own connection */
        if(!e && a->network){
            /* An unavailable network printer is added for deferred
             * printing: it works offline and keeps documents here. */
            if(connect_printer(a->port,a->password)){a->notice=errno?errno:EIO;(void)cp_printer_offline(a->root,index,1);}
            if(a->capture_new)e=cp_capture_set(a->root,0,index);
        }
        wipe(a->password,sizeof(a->password));break;
    }
    case CONNECT:
        a->notice=0;
        if(connect_printer(a->config.printers[a->selected].port,a->password))a->notice=errno?errno:EIO;
        else e=cp_printer_offline(a->root,a->selected,0);
        wipe(a->password,sizeof(a->password));break;
    case CAPTURE:
        if(a->capture_port<3)e=cp_capture_set(a->root,(unsigned)a->capture_port,a->selected);
        else for(unsigned port=0;port<3 && !e;port++){unsigned owner;if(!cp_capture_get(a->root,port,&owner) && owner==a->selected)e=cp_capture_set(a->root,port,CP_PRINTERS);}
        break;
    case SHORTCUT:e=create_shortcut(a);if(e)errno=-e;break;
    case PRINT_DROP:
        a->drop_submitted=0;
        if(cp_config_load(a->root,&a->config)){e=-1;break;}
        if(a->selected>=CP_PRINTERS || !a->config.printers[a->selected].present ||
           (a->requested && (!a->requested_name[0] || strcmp(a->requested_name,a->config.printers[a->selected].name)))){errno=ENODEV;e=-1;break;}
        a->handlers=calloc(a->drop_count,sizeof(*a->handlers));if(!a->handlers){errno=ENOMEM;e=-1;break;}
        for(unsigned i=0;i<a->drop_count;i++){
            int printed=print_file(a,a->drop_paths[i]);
            if(printed<0){e=-1;break;}
            if(printed!=1)a->drop_submitted++;
        }
        break;
    }
    a->error=e?errno:0;
    if(cp_config_load(a->root,&a->loaded_config)){a->error=errno;return;}
    a->loaded_offline_mask=0;
    for(unsigned i=0;i<CP_PRINTERS;i++)if(a->loaded_config.printers[i].present){
        int deferred=cp_printer_is_offline(a->root,i);
        if(deferred<0)a->error=errno;
        else if(deferred)a->loaded_offline_mask|=1u<<i;
    }
    a->loaded_offline=(a->loaded_offline_mask>>a->selected)&1;
    for(unsigned port=0;port<3;port++)if(cp_capture_get(a->root,port,&a->loaded_capture[port]))a->loaded_capture[port]=CP_PRINTERS;
    a->loaded_count=0;
    unsigned ids[CP_JOBS];int n=cp_job_ids(a->root,ids);
    for(int i=0;i<n;i++)if(!cp_job_read(a->root,ids[i],&a->loaded_jobs[a->loaded_count])){
        struct cp_details *details=&a->loaded_details[a->loaded_count];
        if(cp_job_details(a->root,ids[i],details))memset(details,0,sizeof(*details));
        a->loaded_count++;
    }
}
static void controls_sync(struct printers *a)
{
    int busy=a->work.started || a->handlers;
    int printer=a->printers && a->selected<CP_PRINTERS && a->config.printers[a->selected].present;
    struct du_widget *jobs=du_get(&a->ui,JOBS);
    int job=printer && jobs && jobs->active<jobs->count;
    const int commands[]={DEFAULT,PRINTER_PAUSE,PURGE,SHORTCUT,OFFLINE,PROPERTIES};
    for(unsigned k=0;k<sizeof(commands)/sizeof(commands[0]);k++) {
        struct du_widget *w=du_get(&a->ui,commands[k]);int disabled=busy || !printer;
        if(w->disabled!=disabled) { w->disabled=disabled;du_invalidate_widget(&a->ui,w->id); }
    }
    for(int id=PAUSE;id<=CANCEL;id++) {
        struct du_widget *w=du_get(&a->ui,id);int disabled=busy || !job;
        if(w->disabled!=disabled) { w->disabled=disabled;du_invalidate_widget(&a->ui,w->id); }
    }
    for(unsigned k=1;k<9;k++) {
        unsigned flags=a->printer_menu[k].flags&~DU_ITEM_DISABLED;
        if(busy || !printer || (k==5 && !cp_port_network(a->config.printers[a->selected].port))) flags|=DU_ITEM_DISABLED;
        a->printer_menu[k].flags=flags;
    }
    for(unsigned k=0;k<4;k++) a->document_menu[k].flags=busy || !job ? DU_ITEM_DISABLED : 0;
    struct du_widget *add=du_get(&a->ui,ADD);
    if(add->disabled!=busy) { add->disabled=busy;du_invalidate_widget(&a->ui,ADD); }
}
static void schedule(struct printers *a,int command)
{
    if(a->work.started || a->handlers)return;a->command=command;
    int e=du_job_start_ui(&a->work,background,a,&a->ui);
    if(e)du_set_text(du_get(&a->ui,STATUS),_("Cannot start print queue worker."));
    else if(command)du_set_text(du_get(&a->ui,STATUS),_("Working..."));
    if(e || command)du_invalidate_widget(&a->ui,STATUS);
    controls_sync(a);
}
/* Submitted stays UTC on disk and in Win32 JOB_INFO. Convert at display
 * time so both historical DST and a later time-zone change are respected. */
static void submitted_text(char out[32],const uint16_t t[8])
{
    static const unsigned before[]={0,31,59,90,120,151,181,212,243,273,304,334};
    out[0]=0;
    unsigned y=t[0],m=t[1],d=t[3];
    if(y<1970 || y>9999 || m<1 || m>12 || d<1 || d>31 || t[4]>23 || t[5]>59 || t[6]>59)return;
    int leap=y%4==0 && (y%100!=0 || y%400==0);
    unsigned days_in=m==2 ? 28u+(unsigned)leap : m==4 || m==6 || m==9 || m==11 ? 30u : 31u;
    if(d>days_in)return;
    int64_t prev=y-1;
    int64_t days=(int64_t)(y-1970)*365+(prev/4-prev/100+prev/400)-(1969/4-1969/100+1969/400);
    days+=before[m-1]+(m>2 ? leap : 0)+d-1;
    int64_t seconds=days*86400+t[4]*3600+t[5]*60+t[6];
    time_t stamp=(time_t)seconds;struct tm local;
    if((int64_t)stamp==seconds && localtime_r(&stamp,&local) && !strftime(out,32,"%x %X",&local))out[0]=0;
}
static void refresh(struct printers *a)
{
    a->printers=0;
    for(unsigned i=0;i<CP_PRINTERS;i++)if(a->config.printers[i].present){
        unsigned k=a->printers++;a->printer_ids[k]=i;
        snprintf(a->labels[k],sizeof(a->labels[k]),"%s%s%s%s",a->config.printers[i].name,i==a->config.default_printer?_(" (Default)"):"",a->config.printers[i].paused?_(" [Paused]"):"",a->offline_mask&(1u<<i)?_(" [Offline]"):"");
        /* A printer bound to a Windows 98 driver prints raw data only until a driver host exists (cp_bound_check): say so. */
        /* fx-pointprint c28: a bound printer prints through its Win16 driver in the spooler's host (w16render.c); only a printer
         * whose binding cannot be read is limited to RAW data (GDI output is refused, print.c cp_bound_check). */
        {struct cp_binding bound;if(cp_binding_get(a->root,i,a->config.printers[i].name,&bound) && errno==EILSEQ){size_t n=strlen(a->labels[k]);snprintf(a->labels[k]+n,sizeof(a->labels[k])-n,"%s",_(" [Raw only]"));}}
        /* Windows 98 shows a captured port as "LPT1: (\\server\printer)". */
        char captured[16]="";for(unsigned port=0;port<3;port++)if(a->capture[port]==i){size_t n=strlen(captured);snprintf(captured+n,sizeof(captured)-n,"%sLPT%u:",n?", ":"",port+1);}
        if(captured[0])snprintf(a->port_labels[k],sizeof(a->port_labels[k]),"%s (%s)",captured,a->config.printers[i].port);
        else snprintf(a->port_labels[k],sizeof(a->port_labels[k]),"%s",a->config.printers[i].port);
        a->printer_items[k].text[0]=a->labels[k];a->printer_items[k].text[1]=a->port_labels[k];
    }
    struct du_widget *w=du_get(&a->ui,LIST);w->items=a->printer_items;w->count=a->printers;if(w->active>=w->count)w->active=0;
    if(a->requested)for(unsigned i=0;i<a->printers;i++)if(a->printer_ids[i]==a->selected)w->active=i;
    if(a->printers && !a->requested)a->selected=a->printer_ids[w->active];
    a->offline=(a->offline_mask>>a->selected)&1;
    unsigned n=0;
    for(unsigned i=0;i<a->count;i++)if(a->jobs[i].printer==a->selected){
        snprintf(a->job_labels[n],sizeof(a->job_labels[n]),"%u",a->jobs[i].id);
        snprintf(a->states[n],sizeof(a->states[n]),"%s",cp_state_name(a->jobs[i].state));
        a->job_items[n].text[0]=a->jobs[i].title;a->job_items[n].text[1]=a->states[n];n++;
        struct cp_details *details=&a->details[i];
        if(details->pages)snprintf(a->pages[n-1],sizeof(a->pages[n-1]),"%u",details->pages);
        else snprintf(a->pages[n-1],sizeof(a->pages[n-1]),"%s","?");
        /* The Size column as the Windows print queue: StrFormatByteSize of the job, "sent/total" while it is being
         * sent (the byte counts formerly in the Status text). */
        char total[20]; ciuki_format_size_as(total,sizeof(total),a->jobs[i].bytes,_("%llu bytes"));
        if(a->jobs[i].offset && a->jobs[i].offset<a->jobs[i].bytes) {
            char sent[20]; ciuki_format_size_as(sent,sizeof(sent),a->jobs[i].offset,_("%llu bytes"));
            snprintf(a->sizes[n-1],sizeof(a->sizes[n-1]),"%s/%s",sent,total);
        } else snprintf(a->sizes[n-1],sizeof(a->sizes[n-1]),"%s",total);
        submitted_text(a->submitted[n-1],details->submitted);
        a->job_items[n-1].text[2]=details->user;a->job_items[n-1].text[3]=a->pages[n-1];
        a->job_items[n-1].text[4]=a->sizes[n-1];a->job_items[n-1].text[5]=a->submitted[n-1];
        a->job_items[n-1].text[6]=a->config.printers[a->selected].port;
    }
    w=du_get(&a->ui,JOBS);w->items=a->job_items;w->count=n;if(w->active>=n)w->active=0;
    /* The outcome of an installation outlives the queue reload that follows it. */
    du_set_text(du_get(&a->ui,STATUS),a->final_status[0]?a->final_status:a->error?cp_error_text(a->error):_("Print jobs continue in the background. Offline jobs retry automatically."));
    a->final_status[0]=0;
    du_set_text(du_get(&a->ui,OFFLINE),a->offline?_("Use Printer Online"):_("Use Printer Offline"));
    du_set_text(du_get(&a->ui,PRINTER_PAUSE),a->config.printers[a->selected].paused?_("Resume Printer"):_("Pause Printer"));
    a->printer_menu[2].flags=a->config.printers[a->selected].paused?DU_ITEM_CHECKED:0;
    a->printer_menu[3].flags=a->offline?DU_ITEM_CHECKED:0;
    if(!a->printers && !a->error) du_set_text(du_get(&a->ui,STATUS),_("No printers are installed. Choose Add Printer to install one."));
    controls_sync(a);
    du_invalidate(&a->ui,(struct du_rect){0,0,660,430});
}
/* Add Printer: "How is this printer attached to your computer?" A network
 * printer takes its network path (\\server\printer), an optional password
 * and whether CiukiDOS-mode programs print to it through LPT1. */
/* Local printer: the Have Disk button, and the driver chosen on the disk named under it. */
static void hd_sync(struct printers *a)
{
    int local=a->wizard && !a->network;
    du_get(&a->ui,HAVE_DISK)->hidden=!local;
    du_get(&a->ui,HD_LABEL)->hidden=!local || !a->hd_model[0];
    if(local && a->hd_model[0]){snprintf(a->hd_label,sizeof(a->hd_label),_("Driver from disk: %s"),a->hd_model);du_set_text(du_get(&a->ui,HD_LABEL),a->hd_label);}
}
static void wizard_kind(struct printers *a)
{
    int network=a->wizard && a->network;
    du_get(&a->ui,KIND)->value=!!a->network;
    du_set_text(du_get(&a->ui,PORT_LABEL),a->network?_("Network path or queue name, for example \\\\server\\printer:"):_("Port or output file:"));
    du_set_text(du_get(&a->ui,PORT),a->network?"\\\\":"/dev/lpt0");
    du_get(&a->ui,PASSWORD)->hidden=!network;du_get(&a->ui,PASSWORD_LABEL)->hidden=!network;du_get(&a->ui,CAPTURE_NEW)->hidden=!network;
    du_set_text(du_get(&a->ui,PASSWORD),"");du_get(&a->ui,CAPTURE_NEW)->value=0;
    hd_sync(a);
}
static void wizard(struct printers *a,int show)
{
    point_end(a);a->point_dialog=0;
    a->wizard=show;
    du_get(&a->ui,SHORTCUT)->hidden=show;
    a->ui.menu_count=show?0:4;
    du_get(&a->ui,OFFLINE)->hidden=show;
    du_get(&a->ui,PROPERTIES)->hidden=show;
    du_get(&a->ui,NAME_LABEL)->hidden=!show;du_get(&a->ui,PORT_LABEL)->hidden=!show;
    for(int id=LIST;id<=CANCEL;id++){struct du_widget *w=du_get(&a->ui,id);if(w)w->hidden=show;}
    for(int id=NAME;id<=INTRO;id++){struct du_widget *w=du_get(&a->ui,id);if(w)w->hidden=!show;}
    du_get(&a->ui,KIND)->hidden=!show;
    du_get(&a->ui,DRIVER_LABEL)->hidden=!show;du_get(&a->ui,KIND_LABEL)->hidden=!show;
    if(show){du_set_text(du_get(&a->ui,NAME),_("My Printer"));a->driver=CP_TEXT;a->local_driver_selected=0;du_get(&a->ui,DRIVER)->value=CP_TEXT;}
    a->hd_model[0]=0;a->hd_dir[0]=0;a->hd_proposed[0]=0;
    a->network=0;wizard_kind(a);
    du_invalidate(&a->ui,(struct du_rect){0,0,660,430});
}
static int printer_add_argument(struct printers *a,const char *argument)
{
    if (!strcmp(argument,"--add")) { a->requested_add=1; return 1; }
    if (strncmp(argument,"--network=",10)) return 0;
    const char *target=argument+10; size_t n=strlen(target);
    if (!n || n>=sizeof(a->add_target)) return -EINVAL;
    for (size_t i=0;i<=n;i++) a->add_target[i]=target[i]=='/' ? '\\' : target[i];
    if (!cp_port_network(a->add_target)) { a->add_target[0]=0; return -EINVAL; }
    a->requested_add=1; return 1;
}
static void printer_add_requested(struct printers *a)
{
    if (!a->requested_add) return;
    wizard(a,1);
    if (*a->add_target) {
        a->network=1; wizard_kind(a); du_set_text(du_get(&a->ui,PORT),a->add_target);
        const char *name=strrchr(a->add_target,'\\');
        du_set_text(du_get(&a->ui,NAME),name ? name+1 : a->add_target);
    }
}
/* fx-pointprint c30: Set&up... in the Properties of a printer bound to a Windows driver: the driver's own dialog in the Win16
 * host (cp_setup_start); idle() polls it and the result is stored as the printer's default DEVMODE. */
static int driver_setup_start(void *v,unsigned printer)
{
    struct printers *a=v;
    if(a->setup_active)return -EBUSY;
    if(cp_setup_start(a->root,printer,&a->setup_run))return -(errno?errno:EIO);
    a->setup_active=1;return 0;
}
static void properties_open(struct printers *a)
{
    a->property.root=a->root;a->property.driver_setup=driver_setup_start;a->property.driver_setup_ctx=a;
    cp_ui_properties(&a->property,&a->ui,a->selected);
}
static void printer_properties(struct printers *a)
{
    if(a->wizard || a->handlers || !a->printers || a->selected>=CP_PRINTERS || !a->config.printers[a->selected].present)return;
    if(a->work.started){
        a->requested=1;a->requested_properties=1;
        snprintf(a->requested_name,sizeof(a->requested_name),"%s",a->config.printers[a->selected].name);
    }else properties_open(a);
}
/* Continuation 21: "Enter Network Password" for NetWare. The print worker (apps/printers/spool.c) cannot ask: it records the server it could not log in to
 * (cp_nwwant_add) and sends the "Open Printer" notification; the queue opens here and asks once. The answer is checked against the server (cp_netware_verify: SAP lookup,
 * connection, bindery login, logout) and what the password list keeps is the stored form of the password (nwcred.h), after which the spooler is rung and the
 * waiting documents print. A refused password asks again, as Windows keeps asking until the user cancels; Cancel leaves the documents waiting on this computer. */
static int nw_verify_native(const char *server,const char *user,const char *password,struct cp_nwcred *out)
{return cp_netware_verify(cp_netware_native_env(),server,user,password,out);}
static int (*nw_verify_fn)(const char *,const char *,const char *,struct cp_nwcred *)=nw_verify_native;
/* Round c25: the same question for an NDS tree (Microsoft Service for NetWare Directory Services): tried first; -ENOTSUP (no preferred tree, or a bindery-only server) leaves it to the bindery check. */
static int nw_verify_nds_native(const char *server,const char *user,const char *password,struct cp_ndscred *out)
{return cp_netware_verify_nds(cp_netware_native_env(),server,user,password,out);}
static int (*nw_verify_nds_fn)(const char *,const char *,const char *,struct cp_ndscred *)=nw_verify_nds_native;
static const char *(*nw_dir_fn)(char *,size_t)=cp_nwcred_dir;
static int nw_password_accept(struct du_ui *u,int button,void *v)
{
    struct printers *a=v;
    const char *user=u->dialog.items[5].text,*password=u->dialog.items[7].text;
    int ok=!button && *user && strlen(user)<sizeof(a->nw_user) && strlen(password)<sizeof(a->nw_password);
    if(!button && !ok)return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("Enter a user name and a password of at most 127 characters."));
    if(ok){snprintf(a->nw_user,sizeof(a->nw_user),"%s",user);snprintf(a->nw_password,sizeof(a->nw_password),"%s",password);a->nw_save=u->dialog.items[10].value;}
    wipe(u->dialog.items[7].text,sizeof(u->dialog.items[7].text));
    return 0;
}
static void nw_prompt(struct printers *a,const char *server)
{
    char prompt[CP_NWCRED_NAME+96];
    if(server!=a->nw_server)snprintf(a->nw_server,sizeof(a->nw_server),"%s",server);   /* (a repeated question passes its own buffer) */
    snprintf(prompt,sizeof(prompt),_("Enter the network password for %s"),server);
    const char *buttons[]={_("OK"),_("Cancel")};
    if(du_form_dialog(&a->ui,NW_DIALOG,_("Enter Network Password"),prompt,500,272,buttons,2,1))return;
    struct du_ui *u=&a->ui;
    u->dialog.accept=nw_password_accept;u->dialog.accept_ctx=a;
    const char *who=getenv("USERNAME");
    du_property_control(u,4,DU_LABEL,0,(struct du_rect){14,66,94,22},_("User name:"));
    du_property_control(u,5,DU_EDIT,9601,(struct du_rect){112,66,370,23},who && strlen(who)<CP_NWCRED_NAME ? who : "");
    du_property_control(u,6,DU_LABEL,0,(struct du_rect){14,98,94,22},_("Password:"));
    du_property_control(u,7,DU_EDIT,9602,(struct du_rect){112,98,370,23},"")->secret=1;
    du_property_control(u,8,DU_LABEL,0,(struct du_rect){14,160,468,36},_("The password is checked with the server for the documents waiting for this printer. Type GUEST with no password to use the guest account."));
    du_property_control(u,9,DU_LABEL,0,(struct du_rect){14,202,468,36},a->nw_tried ? _("The network password is not correct. Try again.") : "");
    du_property_control(u,10,DU_CHECKBOX,9603,(struct du_rect){14,132,468,23},_("Save this password in your password list"))->value=1;
    u->dialog.focus=7;
}
/* The question is asked for a printer whose server the worker recorded and that the user has not just declined. 1 when a dialog opened. */
static int nw_check(struct printers *a)
{
    char dir[256];struct cp_nwwant want[CP_NWWANT_MAX];
    uint64_t now=point_now(NULL);
    if(now<a->nw_next_ms)return 0;
    a->nw_next_ms=now+1000u;
    if(a->work.started || a->handlers || a->wizard || a->point || a->point_dialog || a->ui.dialog.kind || !nw_dir_fn(dir,sizeof(dir)))return 0;
    int n=cp_nwwant_list(dir,want);
    for(int i=0;i<n;i++){
        if(!a->nw_from_queue && !(a->selected<CP_PRINTERS && want[i].printer==a->selected))continue;
        if(!strcasecmp(want[i].server,a->nw_declined))continue;
        a->nw_tried=0;nw_prompt(a,want[i].server);return 1;
    }
    return 0;
}
static int nw_verify_job(struct printers *a)
{
    char dir[256];struct cp_nwcred rec;
    if(!nw_dir_fn(dir,sizeof(dir))){wipe(a->nw_password,sizeof(a->nw_password));errno=ENOENT;return -1;}
    struct cp_ndscred tree;
    int r=nw_verify_nds_fn(a->nw_server,a->nw_user,a->nw_password,&tree);
    if(r!=-ENOTSUP){                                      /* the server is a directory server of the preferred tree: the answer is the directory's */
        wipe(a->nw_password,sizeof(a->nw_password));
        if(r){wipe((char *)&tree,sizeof(tree));errno=-r;return -1;}
        if(!a->nw_save)tree.flags|=CP_NWCRED_SESSION;     /* the box unchecked: kept for this logon session only, never in the stored password list */
        r=cp_nwcred_save_nds(dir,&tree);wipe((char *)&tree,sizeof(tree));
        if(r){errno=-r;return -1;}
        (void)cp_nwwant_remove(dir,a->nw_server);
        (void)cp_service_notify(a->root);
        return 0;
    }
    r=nw_verify_fn(a->nw_server,a->nw_user,a->nw_password,&rec);
    wipe(a->nw_password,sizeof(a->nw_password));
    if(r){wipe((char *)&rec,sizeof(rec));errno=-r;return -1;}
    if(!a->nw_save)rec.flags|=CP_NWCRED_SESSION;        /* the box unchecked: kept for this logon session only, never in the stored password list */
    r=cp_nwcred_save(dir,&rec);wipe((char *)&rec,sizeof(rec));
    if(r){errno=-r;return -1;}
    (void)cp_nwwant_remove(dir,a->nw_server);
    (void)cp_service_notify(a->root);        /* the waiting documents print now, not at the next retry */
    return 0;
}
static int point_dialog_next(struct printers *a,int answer)
{
    a->point_dialog=0;
    if(a->point_sequence>=(unsigned)(INT_MAX-POINT_CONFIRM))return -EOVERFLOW;
    a->point_dialog=POINT_CONFIRM+(int)++a->point_sequence;a->point_answer=answer;return 0;
}
/* A drive that holds removable media (floppy, optical, USB) keeps the tag-file
 * check of the Windows 98 "Insert Disk" prompt; anything else is a fixed source. */
static unsigned point_path_removable(const char *path)
{
#if defined(__i386__)
    if(strncmp(path,"/mnt/",5) || !path[5] || (path[6] && path[6]!='/'))return 0;
    unsigned drive=(unsigned)((path[5]|0x20)-'a');if(drive>=26)return 0;
    struct ciuki_media_state st;memset(&st,0,sizeof(st));st.version=CIUKI_MEDIA_VERSION;st.size=sizeof(st);
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC);if(fd<0)return 0;
    int e=ciuki_devctl(fd,MEDIA_GET_STATE,&st,sizeof(st));(void)close(fd);
    return !e && ((st.removable_mask&(1u<<drive)) || st.type[drive]==CIUKI_MEDIA_FLOPPY ||
                  st.type[drive]==CIUKI_MEDIA_USB || st.type[drive]==CIUKI_MEDIA_OPTICAL) ? PP_LOCAL_REMOVABLE : 0u;
#else
    (void)path;return 0;
#endif
}
static unsigned (*classify_point_path)(const char *)=point_path_removable;
/* The form's values are copied while the dialog still holds them (accept also runs for Cancel); the answer event
 * then only carries the button. Slots follow the shared Enter Network Password sheet of the file dialogs. */
static int point_password_accept(struct du_ui *u,int button,void *v)
{
    struct printers *a=v;
    const char *user=u->dialog.items[5].text,*password=u->dialog.items[7].text;
    int ok=!button && strlen(user)<sizeof(a->point_user) && strlen(password)<sizeof(a->password);
    if(!button && !ok)return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("The user name or password is too long."));
    if(ok){
        snprintf(a->point_user,sizeof(a->point_user),"%s",u->dialog.items[5].hidden ? "" : user);
        snprintf(a->password,sizeof(a->password),"%s",password);a->point_save=u->dialog.items[8].value;
    }
    wipe(u->dialog.items[7].text,sizeof(u->dialog.items[7].text));
    return 0;
}
static void point_password_prompt(struct printers *a)
{
    /* Windows 98 "Enter Network Password" for exactly the share that refused access: a user-level (NT or Samba
     * user security) server takes a user name and a password, a share-level server only a password. The prompt
     * returns until the user cancels. */
    char prompt[PP_PATH+96];
    int user_level=a->point_view.user_level!=0;
    snprintf(prompt,sizeof(prompt),_("Enter the network password for %s"),a->point_view.denied);
    if(point_dialog_next(a,POINT_ANSWER_PASSWORD)){du_set_text(du_get(&a->ui,STATUS),_("Printer setup canceled."));pp_connect_cancel(a->point);return;}
    const char *buttons[]={_("OK"),_("Cancel")};
    if(du_form_dialog(&a->ui,a->point_dialog,_("Enter Network Password"),prompt,500,user_level ? 256 : 224,buttons,2,1)){
        a->point_dialog=0;pp_connect_cancel(a->point);return;
    }
    struct du_ui *u=&a->ui;int row=user_level ? 98 : 66;
    u->dialog.accept=point_password_accept;u->dialog.accept_ctx=a;
    du_property_control(u,4,DU_LABEL,0,(struct du_rect){14,66,94,22},_("User name:"));
    du_property_control(u,5,DU_EDIT,9601,(struct du_rect){112,66,370,23},"");
    du_property_control(u,6,DU_LABEL,0,(struct du_rect){14,row,94,22},_("Password:"));
    du_property_control(u,7,DU_EDIT,9602,(struct du_rect){112,row,370,23},"")->secret=1;
    du_property_control(u,8,DU_CHECKBOX,9603,(struct du_rect){14,row+38,468,23},_("Save this password in your password list"))->value=1;
    du_property_control(u,9,DU_LABEL,0,(struct du_rect){14,row+66,468,36},
        a->point_view.error==-EACCES && a->point_password_tried ? _("The network password is not correct. Try again.") : "");
    if(!user_level)u->dialog.items[4].hidden=u->dialog.items[5].hidden=1;
    u->dialog.focus=user_level ? 5 : 7;
}
/* Windows 98 SetupAPI "Insert Disk": name the disk (description and tag) or the
 * file that cannot be found and offer Retry, Browse and Cancel. Skip is not
 * offered because every listed driver file is required. */
static void point_disk_prompt(struct printers *a)
{
    const struct pp_local_need *n=&a->point_view.need;
    char text[1024];
    if(n->reason==PP_NEED_FILE)
        snprintf(text,sizeof(text),_("The file %s on the disk labeled %s cannot be found. Make sure the disk is inserted, and then click Retry, or click Browse to locate the file."),n->file,n->description);
    else
        snprintf(text,sizeof(text),_("Please insert the disk labeled %s, and then click Retry, or click Browse to choose where its files are."),n->description);
    const char *buttons[]={_("Retry"),_("Browse..."),_("Cancel")};
    if(point_dialog_next(a,POINT_ANSWER_DISK)){pp_connect_cancel(a->point);return;}
    du_message(&a->ui,a->point_dialog,_("Add Printer - Insert Disk"),text,DU_DLG_ICON_WARNING,buttons,3,2,2);
}
static void point_disk_browse(struct printers *a)
{
    const struct pp_local_need *n=&a->point_view.need;
    char pattern[PP_PATH];
    const char *base=n->file;for(const char *p=n->file;*p;p++)if(*p=='\\')base=p+1;
    snprintf(pattern,sizeof(pattern),"%s",*base ? base : n->tag[0] ? n->tag : "*.*");
    const struct du_file_filter filter={_("The file the installation needs"),pattern};
    const struct du_file_options options={.flags=DU_FILE_FILE_MUST_EXIST|DU_FILE_PATH_MUST_EXIST|DU_FILE_NO_NEW_FOLDER,
        .title=_("Locate File"),.folder=a->point_map_count ? profile_root_path() : "/",
        .filters=&filter,.filter_count=1};
    int r=point_dialog_next(a,POINT_ANSWER_BROWSE);
    if(!r)r=du_file_open(&a->ui,a->point_dialog,&options);
    if(r){a->point_dialog=0;pp_connect_cancel(a->point);du_set_text(du_get(&a->ui,STATUS),ciuki_strerror(-r));}
}
/* The chosen file's folder is the disk's root once the sought relative path (or
 * the disk path and tag) is removed, as the SetupAPI "path to source" is. */
static int point_disk_root(const struct pp_local_need *n,const char *chosen,char root[PP_PATH])
{
    size_t length=strlen(chosen);if(chosen[0]!='/' || length>=PP_PATH)return -EINVAL;
    char tail[PP_PATH];
    const char *candidates[2]={n->file,NULL};char alt[PP_PATH];
    if(n->tag[0]){snprintf(alt,sizeof(alt),"%s%s%s",n->disk_path,n->disk_path[0] ? "\\" : "",n->tag);candidates[1]=alt;}
    for(unsigned c=0;c<2;c++){
        if(!candidates[c] || !*candidates[c])continue;
        size_t k=0;tail[k++]='/';
        for(const char *p=candidates[c];*p && k<sizeof(tail)-1;p++)tail[k++]=*p=='\\' ? '/' : *p;
        tail[k]=0;
        if(k<=length && !strcasecmp(chosen+length-k,tail) && length>k){memcpy(root,chosen,length-k);root[length-k]=0;return 0;}
    }
    const char *slash=strrchr(chosen,'/');size_t n2=slash==chosen ? 1u : (size_t)(slash-chosen);
    memcpy(root,chosen,n2);root[n2]=0;return 0;
}
static void point_have_disk(struct printers *a)
{
    int r=point_dialog_next(a,POINT_ANSWER_MEDIA);
    const struct du_file_filter filter={_("Printer installation files (*.inf)"),"*.inf"};
    const struct du_file_options options={.flags=DU_FILE_FILE_MUST_EXIST|DU_FILE_PATH_MUST_EXIST|DU_FILE_NO_NEW_FOLDER,
        .title=_("Have Disk"),.folder=profile_root_path() ? profile_root_path() : "/",
        .filters=&filter,.filter_count=1};
    if(!r)r=du_file_open(&a->ui,a->point_dialog,&options);
    if(r){a->point_dialog=0;du_set_text(du_get(&a->ui,STATUS),ciuki_strerror(-r));}
}
/* Windows XP, under the owner's roles: installing a driver from the computer's own media is an administrator's act (a Standard user installs only through Point and
 * Print from a server), so a Standard user or a guest is told before any question is asked. The broker decides again (defence in depth). */
static int driver_admin_native(void)
{
#if defined(__i386__)
    extern int ciuki_security_self(struct ciuki_credential *);
    struct ciuki_credential c;memset(&c,0,sizeof(c));
    if(ciuki_security_self(&c) || !c.session_id || !(c.flags&CIUKI_CRED_INTERACTIVE) || c.uid==CIUKI_UID_GUEST || c.uid==CIUKI_UID_INVALID ||
       c.primary_gid==CIUKI_GID_GUESTS || c.group_count>CIUKI_SECURITY_GROUP_MAX)return 0;
    int admin=0;
    for(unsigned i=0;i<c.group_count;i++){if(c.groups[i]==CIUKI_GID_GUESTS)return 0;if(c.groups[i]==CIUKI_GID_ADMINISTRATORS)admin=1;}
    return admin || c.uid==CIUKI_UID_SYSTEM;
#else
    return 1;
#endif
}
static int (*driver_admin_fn)(void)=driver_admin_native;
/* ---- Continuation 22: the wizard's Local printer > Have Disk ----
 * Windows 98's Add Printer wizard, Local printer: the manufacturer and model list has a Have Disk button that asks for the disk (a folder with the manufacturer's
 * INF), lists the models of its printer INFs, and the port is the next page. Here the wizard is one page: Have Disk opens the INF file chooser, the models of the
 * INFs of that folder (pp_local_list_models) are listed in a "Have Disk" dialog, and the choice names the driver; Finish installs it from the disk through the
 * consented local path (the administrator's install of the driver broker, printing RAW-only until the Win16 host) and creates the local printer on the port field. */
#define HD_MAX_MODELS 256u
static int hd_models_open(struct printers *a,const char *dir)
{
    free(a->hd_models);free(a->hd_items);a->hd_models=NULL;a->hd_items=NULL;a->hd_count=0;
    struct pp_local_model *m=calloc(HD_MAX_MODELS,sizeof(*m));struct du_item *items=calloc(HD_MAX_MODELS,sizeof(*items));
    if(!m || !items){free(m);free(items);return -ENOMEM;}
    unsigned n=0;int e=pp_local_list_models(dir,m,HD_MAX_MODELS,&n);
    if(e){free(m);free(items);return e;}
    for(unsigned i=0;i<n;i++){items[i].text[0]=m[i].manufacturer;items[i].text[1]=m[i].model;}
    a->hd_models=m;a->hd_items=items;a->hd_count=n;a->hd_pick=0;
    snprintf(a->hd_dir,sizeof(a->hd_dir),"%s",dir);
    return 0;
}
static void hd_changed(struct du_ui *u,const struct du_event *e,void *v)
{
    (void)u;struct printers *a=v;
    if(e->id==HD_LIST && e->type==DU_EV_SELECT && e->index>=0 && (unsigned)e->index<a->hd_count)a->hd_pick=(unsigned)e->index;
}
static void hd_models_dialog(struct printers *a)
{
    const char *buttons[]={_("OK"),_("Cancel")};
    if(du_form_dialog(&a->ui,HD_MODELS,_("Have Disk"),_("Select the manufacturer and model of your printer, and then click OK."),500,300,buttons,2,1))return;
    struct du_ui *u=&a->ui;
    u->dialog.changed=hd_changed;u->dialog.sheet_ctx=a;
    struct du_widget *w=du_property_control(u,4,DU_LISTVIEW,HD_LIST,(struct du_rect){14,56,468,170},"");
    if(!w)return;
    w->view=DU_DETAILS;w->column_count=2;
    w->columns[0]=(struct du_column){_("Manufacturers"),180,0};w->columns[1]=(struct du_column){_("Printers"),270,0};
    w->items=a->hd_items;w->count=a->hd_count;w->active=0;w->selection_active=1;w->inactive_selection=1;
    a->hd_items[0].selected=1;
}
static void hd_browse(struct printers *a)
{
    const struct du_file_filter filter={_("Printer installation files (*.inf)"),"*.inf"};
    const struct du_file_options options={.flags=DU_FILE_FILE_MUST_EXIST|DU_FILE_PATH_MUST_EXIST|DU_FILE_NO_NEW_FOLDER,
        .title=_("Have Disk"),.folder=profile_root_path() ? profile_root_path() : "/",
        .filters=&filter,.filter_count=1};
    int r=du_file_open(&a->ui,HD_BROWSE,&options);
    if(r)du_set_text(du_get(&a->ui,STATUS),ciuki_strerror(-r));
}
/* The INF was chosen: its folder is read for printer models. */
static void hd_browsed(struct printers *a,const char *path)
{
    char dir[PP_PATH];
    if(!path || path[0]!='/' || strlen(path)>=sizeof(dir)){du_set_text(du_get(&a->ui,STATUS),_("Choose an installation INF on a local disk or mounted installation media."));return;}
    snprintf(dir,sizeof(dir),"%s",path);char *slash=strrchr(dir,'/');if(slash==dir)dir[1]=0;else *slash=0;
    int e=hd_models_open(a,dir);
    if(e==-ENOENT)du_set_text(du_get(&a->ui,STATUS),_("No printer models were found in that folder. Choose the folder of the manufacturer's installation disk."));
    else if(e==-E2BIG)du_set_text(du_get(&a->ui,STATUS),_("That folder lists too many printer models or installation files."));
    else if(e){char text[160];snprintf(text,sizeof(text),_("Cannot read the installation disk: %s."),ciuki_strerror(-e));du_set_text(du_get(&a->ui,STATUS),text);}
    else hd_models_dialog(a);
}
static void hd_chosen(struct printers *a)
{
    if(a->hd_pick>=a->hd_count)return;
    snprintf(a->hd_model,sizeof(a->hd_model),"%s",a->hd_models[a->hd_pick].model);
    /* The Add Printer Wizard names the printer after its model (fx-pointprint c23 decision 4): the field starts as "My Printer" and holds the name the
     * wizard proposed for the previous choice; a name the user typed is kept. */
    {
        const char *typed=du_get(&a->ui,NAME)->text;
        if(!typed[0] || !strcmp(typed,_("My Printer")) || (a->hd_proposed[0] && !strcmp(typed,a->hd_proposed))){
            du_set_text(du_get(&a->ui,NAME),a->hd_model);snprintf(a->hd_proposed,sizeof(a->hd_proposed),"%s",a->hd_model);
        }
    }
    a->driver=CP_TEXT;a->local_driver_selected=0;
    hd_sync(a);
    du_set_text(du_get(&a->ui,STATUS),_("Choose Finish to install the printer driver from the disk."));
    du_invalidate(&a->ui,(struct du_rect){0,0,660,430});
}
/* Finish with a driver chosen on a disk: the user is asked once, then the INF's media are copied and the driver and the printer installed. */
static void hd_install_start(struct printers *a,const char *name,const char *port)
{
    if(!driver_admin_fn()){
        du_set_text(du_get(&a->ui,STATUS),_("Only an administrator can install a printer driver from this computer's disks. Nothing was installed."));return;
    }
    snprintf(a->name,sizeof(a->name),"%s",name);snprintf(a->port,sizeof(a->port),"%s",port);a->capture_new=0;
    snprintf(a->driver_dir,sizeof(a->driver_dir),"%s",a->hd_dir);snprintf(a->driver_name,sizeof(a->driver_name),"%s",a->hd_model);
    int e=point_open(a,PP_LOCAL_TARGET);
    if(!e)e=pp_connect_view(a->point,&a->point_view);
    if(e){du_set_text(du_get(&a->ui,STATUS),e==-EBUSY ? _("Setup of this printer is already running in another window.") : _("Cannot start the printer driver installation."));point_end(a);return;}
    a->hd_mode=1;
    char text[PP_PATH+PP_NAME+160];const char *buttons[]={_("Continue"),_("Cancel")};
    snprintf(text,sizeof(text),_("Install the printer driver \"%s\" from %s for the printer \"%s\"?"),a->hd_model,a->hd_dir,a->name);
    du_message(&a->ui,a->point_dialog,_("Add Printer"),text,DU_DLG_ICON_QUESTION,buttons,2,1,1);
}
static void point_stop(struct printers *,const char *);
static void point_default_prompt(struct printers *);
static void point_install_finish(struct printers *);
static void point_after_answers(struct printers *);
static void event(struct du_ui *u,const struct du_event *e,void *v)
{
    struct printers *a=v;
    if(e->type==DU_EV_ACTIVATE && e->id==BACK && a->work.started &&
       (point_command(a->command))){
        a->install_cancel=1;pp_connect_cancel(a->point);du_set_text(du_get(u,STATUS),_("Canceling printer setup..."));return;
    }
    if(e->type==DU_EV_DIALOG && a->point_dialog && e->id==a->point_dialog){
        if(a->work.started || !a->point)return;
        a->point_dialog=0; /* one answer, bound to this window's attempt */
        if(!a->driver_mode && !a->hd_mode && (!a->network || a->local_driver_selected || strcmp(a->point_view.target,du_get(u,PORT)->text))){
            pp_connect_cancel(a->point);du_set_text(du_get(u,STATUS),_("The printer selection changed. Choose Finish to try again."));return;
        }
        if(a->point_answer==POINT_ANSWER_EXISTING){
            /* Keep existing driver (recommended) / Replace existing driver / Cancel. */
            if(e->index==2 || e->index<0){a->install_cancel=1;point_stop(a,_("Printer setup canceled."));return;}
            int r=pp_install_answer(a->install,e->index==0 ? PP_ANSWER_KEEP : PP_ANSWER_REPLACE);
            if(r==-ESTALE){
                /* The server's driver is older than the installed one: a downgrade needs its own answer. */
                const char *buttons[]={_("Yes"),_("No")};
                if(point_dialog_next(a,POINT_ANSWER_DOWNGRADE)){point_stop(a,_("Printer setup canceled."));return;}
                du_message(u,a->point_dialog,_("Add Printer"),_("The installed driver is newer than the driver on the server. Replace it with the older driver?"),
                           DU_DLG_ICON_WARNING,buttons,2,1,1);return;
            }
            if(r==-EBUSY){point_stop(a,_("The installed driver is used by other printers. Remove them or keep the existing driver."));return;}
            if(r){char text[256];snprintf(text,sizeof(text),_("Cannot install the printer: %s. No printer was added."),ciuki_strerror(-r));point_stop(a,text);return;}
            point_after_answers(a);return;
        }
        if(a->point_answer==POINT_ANSWER_DOWNGRADE){
            if(e->index!=0){a->install_cancel=1;point_stop(a,_("Printer setup canceled."));return;}
            int r=pp_install_answer(a->install,PP_ANSWER_REPLACE_DOWNGRADE);
            if(r==-EBUSY){point_stop(a,_("The installed driver is used by other printers. Remove them or keep the existing driver."));return;}
            if(r){char text[256];snprintf(text,sizeof(text),_("Cannot install the printer: %s. No printer was added."),ciuki_strerror(-r));point_stop(a,text);return;}
            point_after_answers(a);return;
        }
        if(a->point_answer==POINT_ANSWER_DEFAULT){
            if(e->index==2 || e->index<0){a->install_cancel=1;point_stop(a,_("Printer setup canceled."));return;}
            /* Name, default flag and DOS capture are applied together, only by the commit. */
            a->install_default=e->index==0;a->install_capture=a->capture_new ? 1u : 0u;
            schedule(a,POINT_COMMIT);return;
        }
        if(a->point_answer==POINT_ANSWER_SIGNATURE){
            if(e->index!=0){a->install_cancel=1;point_stop(a,_("Printer setup canceled."));return;}
            a->install_ack=1;schedule(a,POINT_COMMIT);return;
        }
        if(a->point_answer==POINT_ANSWER_TESTPAGE){
            if(e->index==0){schedule(a,POINT_TESTPAGE);return;}
            point_install_finish(a);return;
        }
        if(a->point_answer==POINT_ANSWER_MEDIA){
            if(e->index!=0){pp_connect_cancel(a->point);du_set_text(du_get(u,STATUS),_("Printer setup canceled."));return;}
            const char *path=e->text ? e->text : "";
            if(path[0]!='/' || strlen(path)>=sizeof(a->point_inf)){
                du_set_text(du_get(u,STATUS),_("Choose an installation INF on a local disk or mounted installation media."));return;
            }
            strcpy(a->point_inf,path);a->point_map_count=0;schedule(a,POINT_MEDIA);return;
        }
        if(a->point_answer==POINT_ANSWER_PASSWORD){
            /* accept already copied the form (password_accept); Cancel ends the attempt. */
            if(e->index!=0){wipe(a->password,sizeof(a->password));wipe(a->point_user,sizeof(a->point_user));
                pp_connect_cancel(a->point);du_set_text(du_get(u,STATUS),_("Printer setup canceled."));return;}
            a->point_password_tried=1;schedule(a,POINT_PASSWORD);return;
        }
        if(a->point_answer==POINT_ANSWER_DISK){
            if(e->index==0){schedule(a,POINT_MEDIA);return;}
            if(e->index==1){point_disk_browse(a);return;}
            pp_connect_cancel(a->point);du_set_text(du_get(u,STATUS),_("Printer setup canceled."));return;
        }
        if(a->point_answer==POINT_ANSWER_BROWSE){
            if(e->index!=0){point_disk_prompt(a);return;} /* back to Insert Disk */
            char root[PP_PATH],folder[PP_PATH];
            int r=point_disk_root(&a->point_view.need,e->text ? e->text : "",root);
            snprintf(folder,sizeof(folder),"%s",a->point_inf);char *slash=strrchr(folder,'/');
            if(slash==folder)folder[1]=0;else if(slash)*slash=0;
            if(!r)r=point_map_reserve(a,a->point_view.need.disk_count);
            if(!r)r=pp_local_need_browse(&a->point_view.need,folder,root,classify_point_path(root),
                                         a->point_map,&a->point_map_count,a->point_map_capacity);
            if(r){du_set_text(du_get(u,STATUS),ciuki_strerror(-r));point_disk_prompt(a);return;}
            schedule(a,POINT_MEDIA);return;
        }
        if(a->point_answer==POINT_ANSWER_RETRY){
            if(e->index==0){schedule(a,POINT_MEDIA);return;}
            if(e->index==1){point_have_disk(a);return;}
            pp_connect_cancel(a->point);du_set_text(du_get(u,STATUS),_("Printer setup canceled."));return;
        }
        int r=pp_connect_confirm(a->point,a->point_view.ticket,e->index==0);
        if(r || e->index!=0){du_set_text(du_get(u,STATUS),_("Printer setup canceled."));return;}
        if(a->driver_mode || a->hd_mode){
            /* No INF is named by AddPrinterDriver or by the wizard's Have Disk page: the directory's own INF that carries the driver. */
            int f=pp_local_find_inf(a->driver_dir,a->driver_name,a->point_inf);
            if(f){a->relay_error=-f;a->point_inf[0]=0;pp_connect_cancel(a->point);du_set_text(du_get(u,STATUS),_("No installation file in that folder describes the printer driver. Nothing was installed."));return;}
            a->point_map_count=0;schedule(a,POINT_MEDIA);return;
        }
        if(!a->point_view.metadata.count){
            du_set_text(du_get(u,STATUS),_("Select a driver for this printer from your installation media."));point_have_disk(a);return;
        }
        schedule(a,POINT_COPY);return;
    }
    if(e->type==DU_EV_DIALOG && e->id==HD_BROWSE){if(e->index==0 && !a->work.started)hd_browsed(a,e->text);return;}
    if(e->type==DU_EV_DIALOG && e->id==HD_MODELS){
        if(e->index==0 && !a->work.started)hd_chosen(a);
        free(a->hd_models);free(a->hd_items);a->hd_models=NULL;a->hd_items=NULL;a->hd_count=0;     /* the list lives as long as its dialog */
        return;
    }
    if(e->type==DU_EV_DIALOG && e->id==NW_DIALOG){
        /* accept already copied the form (nw_password_accept); Cancel keeps the documents waiting and is not asked again in this window. */
        if(e->index!=0 || a->work.started || a->handlers){
            wipe(a->nw_password,sizeof(a->nw_password));
            if(e->index!=0){snprintf(a->nw_declined,sizeof(a->nw_declined),"%s",a->nw_server);
                char text[160];snprintf(text,sizeof(text),_("No password was entered. Documents for %s wait on this computer."),a->nw_server);du_set_text(du_get(u,STATUS),text);}
            return;
        }
        a->nw_tried=1;schedule(a,NW_VERIFY);return;
    }
    if(e->type==DU_EV_DIALOG && e->id==DELETE_DIALOG){
        /* Yes deletes the printer named when the question was asked; any other answer leaves it as it is. */
        if(e->index!=0 || a->work.started || a->handlers)return;
        if(a->selected>=CP_PRINTERS || !a->config.printers[a->selected].present || strcmp(a->delete_name,a->config.printers[a->selected].name)){
            du_set_text(du_get(u,STATUS),_("The selected printer is no longer available."));return;
        }
        schedule(a,DELETE_PRINTER);return;
    }
    if(e->type==DU_EV_DIALOG && (e->id==CONNECT_DIALOG || e->id==CAPTURE_DIALOG)){
        if(e->index!=0){if(e->id==CONNECT_DIALOG)wipe(a->password,sizeof(a->password));return;}
        const char *text=e->text?e->text:"";
        if(e->id==CONNECT_DIALOG){
            if(strlen(text)>=sizeof(a->password)){du_set_text(du_get(u,STATUS),_("The password is too long."));return;}
            snprintf(a->password,sizeof(a->password),"%s",text);schedule(a,CONNECT);return;
        }
        if(!*text)a->capture_port=3;
        else if(!strncasecmp(text,"LPT",3) && text[3]>='1' && text[3]<='3' && (!text[4] || (text[4]==':' && !text[5])))a->capture_port=text[3]-'1';
        else {du_set_text(du_get(u,STATUS),_("Type LPT1, LPT2 or LPT3, or leave the port empty to end the capture."));return;}
        schedule(a,CAPTURE);return;
    }
    if(e->type==DU_EV_DIALOG && cp_ui_event(&a->property,u,e)){
        if(a->property.result && a->property.config){a->edited=a->property.config->printers[a->selected];a->property.result=0;schedule(a,SAVE_PROPERTIES);}
        return;
    }
    if(a->property.active)return;
    if(e->type==DU_EV_DROPFILES){
        if(a->work.started || a->handlers || a->wizard || u->dialog.kind){du_set_text(du_get(u,STATUS),_("Finish the current printer operation before dropping documents."));return;}
        struct du_widget *list=du_get(u,LIST);int hit=du_list_hit(list,e->x,e->y);
        if(!du_contains(du_list_body(list),e->x,e->y) || hit<0 || (unsigned)hit>=a->printers){du_set_text(du_get(u,STATUS),_("Drop documents onto a printer in the list."));return;}
        char path[DU_TEXT_MAX];int folder=0,n=du_drop_entry(0,path,sizeof(path),&folder);
        if(n<=0 || n>128){du_set_text(du_get(u,STATUS),_("Cannot read the dropped documents (maximum 128)."));return;}
        a->drop_paths=calloc((unsigned)n,sizeof(*a->drop_paths));if(!a->drop_paths)return;
        for(int i=0;i<n;i++){
            if(du_drop_entry((unsigned)i,path,sizeof(path),&folder)!=n || folder || !path[0] || strlen(path)>=sizeof(path)-1 || !(a->drop_paths[i]=strdup(path))){
                drop_free(a);du_set_text(du_get(u,STATUS),_("Drop files only; folders and unreadable paths cannot be printed."));return;
            }
            a->drop_count++;
        }
        list->active=hit;du_focus(u,LIST);du_invalidate(u,list->box);
        a->requested=0;a->selected=a->printer_ids[hit];schedule(a,PRINT_DROP);
        if(!a->work.started)drop_free(a);
        return;
    }
    if(e->type==DU_EV_SELECT && e->id==JOBS){controls_sync(a);du_invalidate(u,(struct du_rect){0,0,660,430});return;}
    if(e->type==DU_EV_TICK){if(!a->wizard)schedule(a,0);return;}
    if(e->type==DU_EV_SELECT && e->id==LIST && !a->work.started && !a->handlers){a->requested=0;refresh(a);schedule(a,0);return;}
    if(!a->wizard && !a->handlers && a->printers &&
       e->id==LIST && e->index>=0 && (unsigned)e->index<a->printers &&
       (e->type==DU_EV_CONTEXT || (e->type==DU_EV_OPEN && (e->modifiers&DU_ALT)))){
        du_get(u,LIST)->active=(unsigned)e->index;a->requested=0;refresh(a);
        if(e->type==DU_EV_CONTEXT){if(!a->work.started)du_popup(u,a->printer_menu,9,e->x,e->y,LIST);}
        else printer_properties(a);
        return;
    }
    if(e->type==DU_EV_ACTIVATE && e->id==PROPERTIES){printer_properties(a);return;}
    if(e->type==DU_EV_SELECT && a->wizard && !a->work.started && (e->id==KIND || e->id==DRIVER)) {
        unsigned count=e->id==KIND ? 2u : 3u;
        if(e->index>=0 && (unsigned)e->index<count) {
            if(e->id==KIND) { a->network=e->index;a->hd_model[0]=0;wizard_kind(a); }
            else {
                a->driver=(unsigned)e->index;a->local_driver_selected=1;a->hd_model[0]=0;hd_sync(a);   /* a built-in renderer replaces a driver chosen on a disk */
                if(a->point){
                    pp_connect_cancel(a->point);
                    du_set_text(du_get(u,STATUS),_("The selected printer driver will be used."));
                }
            }
            du_invalidate(u,(struct du_rect){0,0,660,430});
        }
        return;
    }
    if(e->type!=DU_EV_ACTIVATE || a->work.started || a->handlers)return;
    if(e->id==ADD){wizard(a,1);return;}
    if(e->id==HAVE_DISK){if(a->wizard && !a->network)hd_browse(a);return;}
    if(e->id==BACK){wizard(a,0);return;}
    if(e->id==CAPTURE_NEW || e->id==PASSWORD)return;
    if(e->id==CONNECT || e->id==CAPTURE){
        if(!a->printers || a->selected>=CP_PRINTERS || !a->config.printers[a->selected].present)return;
        const char *port=a->config.printers[a->selected].port;
        if(e->id==CONNECT){
            if(!cp_port_network(port)){du_set_text(du_get(u,STATUS),_("Connect applies to network printers (\\\\server\\printer)."));return;}
            char prompt[CP_PATH+48];snprintf(prompt,sizeof(prompt),_("Password for %s:"),port);
            du_input_box(u,CONNECT_DIALOG,_("Enter Network Password"),prompt,"");u->dialog.items[2].secret=1;return;
        }
        du_input_box(u,CAPTURE_DIALOG,_("Capture Printer Port"),_("Send this CiukiDOS-mode port to the selected printer (LPT1, LPT2 or LPT3). Leave it empty to end the capture."),"LPT1");
        return;
    }
    if(e->id==DELETE_PRINTER){
        if(!a->printers || a->selected>=CP_PRINTERS || !a->config.printers[a->selected].present)return;
        unsigned waiting=0;for(unsigned k=0;k<a->count;k++)waiting+=a->jobs[k].printer==a->selected;
        snprintf(a->delete_name,sizeof(a->delete_name),"%s",a->config.printers[a->selected].name);
        char text[512];const char *buttons[]={_("Yes"),_("No")};
        if(waiting)snprintf(text,sizeof(text),P_("Are you sure you want to delete '%s'? Its %u waiting document will be canceled.","Are you sure you want to delete '%s'? Its %u waiting documents will be canceled.",waiting),a->delete_name,waiting);
        else snprintf(text,sizeof(text),_("Are you sure you want to delete '%s'?"),a->delete_name);
        du_message(u,DELETE_DIALOG,_("Delete Printer"),text,DU_DLG_ICON_QUESTION,buttons,2,1,1);return;
    }
    if(e->id==ABOUT){du_message(u,33000,_("Printers"),_("Documents print in the background. Use Printer Offline keeps jobs on this computer. Resume or Restart a document from the Document menu."),DU_DLG_ICON_INFO,NULL,0,0,0);return;}
    if(e->id==FINISH){
        const char *name=du_get(u,NAME)->text,*port=du_get(u,PORT)->text;
        if(!*name || strlen(name)>=sizeof(a->name) || !cp_port_valid(port)){du_set_text(du_get(u,STATUS),_("Enter a printer name and an absolute port/file path or a UNC printer name."));return;}
        if(a->network && !cp_port_network(port)){du_set_text(du_get(u,STATUS),_("Enter the network path of the printer, for example \\\\server\\printer."));return;}
        /* Local printer with a driver chosen on a disk: the install from the disk, then the printer on the port. */
        if(!a->network && a->hd_model[0]){
            if(cp_port_network(port)){du_set_text(du_get(u,STATUS),_("Enter a local port or an absolute output file path for this printer."));return;}
            hd_install_start(a,name,port);return;
        }
        /* Shared network entry uses real discovery before any driver copy.
         * An explicit native renderer selection keeps its existing path. */
        if(a->network && !a->local_driver_selected){
            /* The chosen name and DOS capture wait in the window until the commit applies them. */
            snprintf(a->name,sizeof(a->name),"%s",name);a->capture_new=du_get(u,CAPTURE_NEW)->value;
            int r=point_open(a,port);
            if(r){du_set_text(du_get(u,STATUS),r==-EBUSY ? _("Setup of this printer is already running in another window.") : ciuki_strerror(-r));return;}
            schedule(a,POINT_DISCOVER);return;
        }
        const char *password=du_get(u,PASSWORD)->text;
        if(strlen(password)>=sizeof(a->password)){du_set_text(du_get(u,STATUS),_("The password is too long."));return;}
        int network=a->network,capture=du_get(u,CAPTURE_NEW)->value;
        strcpy(a->name,name);strcpy(a->port,port);snprintf(a->password,sizeof(a->password),"%s",network?password:"");
        wizard(a,0);a->network=network;a->capture_new=network && capture;schedule(a,FINISH);return;
    }
    if((e->id==DEFAULT || e->id==PRINTER_PAUSE || e->id==PURGE || e->id==OFFLINE || e->id==SHORTCUT ||
        (e->id>=PAUSE && e->id<=CANCEL) || e->id==RESTART) &&
       (!a->printers || a->selected>=CP_PRINTERS || !a->config.printers[a->selected].present)) return;
    struct du_widget *j=du_get(u,JOBS);a->id=j->active<j->count?(unsigned)strtoul(a->job_labels[j->active],NULL,10):0;
    if(((e->id>=PAUSE && e->id<=CANCEL) || e->id==RESTART) && !a->id)return;
    schedule(a,e->id);
}
/* ---- P4 steps after a copied package: existing driver, default printer, commit, test page ---- */
static void point_stop(struct printers *a,const char *status){du_set_text(du_get(&a->ui,STATUS),status);pp_install_cancel(a->install);}
/* After the driver questions (Keep/Replace) a printer asks whether it is the default; a driver-only installation has no printer and goes straight to the commit. */
static void point_after_answers(struct printers *a)
{
    if(a->hd_mode){                           /* a local printer: the user's process creates it on the port after the broker installed the driver */
        if(pp_install_set_port(a->install,a->port)){point_stop(a,_("The port is not valid for a local printer."));return;}
        point_default_prompt(a);return;
    }
    if(!a->driver_mode){point_default_prompt(a);return;}
    if(pp_install_set_driver_only(a->install)){point_stop(a,_("Printer driver setup canceled."));return;}
    a->install_default=0;a->install_capture=0;schedule(a,POINT_COMMIT);
}
/* AddPrinterDriver (continuation 21): the server-less Have Disk. The user is asked once; the INF of the named directory that carries the model is found
 * (pp_local_find_inf), its media copied through the same consented local path and the driver installed by the broker (an administrator's act). */
static void point_driver_start(struct printers *a)
{
    if(!driver_admin_fn()){
        a->relay_error=EACCES;
        du_set_text(du_get(&a->ui,STATUS),_("Only an administrator can install a printer driver from this computer's disks. Nothing was installed."));
        return;
    }
    int e=point_open(a,PP_LOCAL_TARGET);
    if(!e)e=pp_connect_view(a->point,&a->point_view);
    if(e){a->relay_error=e<0 ? -e : e;du_set_text(du_get(&a->ui,STATUS),_("Cannot start the printer driver installation."));point_end(a);return;}
    char text[PP_PATH+256];const char *buttons[]={_("Continue"),_("Cancel")};
    snprintf(text,sizeof(text),_("A program asks to install the printer driver \"%s\" from %s. Continue?"),a->driver_name,a->driver_dir);
    du_message(&a->ui,a->point_dialog,_("Add Printer Driver"),text,DU_DLG_ICON_QUESTION,buttons,2,1,1);
}
static void point_default_prompt(struct printers *a)
{
    /* Windows 98 Add Printer: "Do you want your Windows-based programs to use this printer as the default printer?" */
    const char *buttons[]={_("Yes"),_("No"),_("Cancel")};
    if(point_dialog_next(a,POINT_ANSWER_DEFAULT)){point_stop(a,_("Printer setup canceled."));return;}
    du_message(&a->ui,a->point_dialog,_("Add Printer"),_("Do you want your Windows-based programs to use this printer as the default printer?"),
               DU_DLG_ICON_QUESTION,buttons,3,2,2);
}
static void point_existing_prompt(struct printers *a)
{
    struct pp_install_view v;char text[512];
    const char *buttons[]={_("Keep existing driver (recommended)"),_("Replace existing driver"),_("Cancel")};
    if(pp_install_view(a->install,&v)||point_dialog_next(a,POINT_ANSWER_EXISTING)){point_stop(a,_("Printer setup canceled."));return;}
    snprintf(text,sizeof(text),_("A driver for %s is already installed on this computer. Replacing it can affect other printers that use it."),
             a->point_view.metadata.model);
    du_message(&a->ui,a->point_dialog,_("Add Printer"),text,DU_DLG_ICON_QUESTION,buttons,3,0,2);
}
static void point_install_finish(struct printers *a)
{
    snprintf(a->final_status,sizeof(a->final_status),"%s",du_get(&a->ui,STATUS)->text);
    point_end(a);wizard(a,0);schedule(a,0);
}
/* The package is copied: pin it, look for an installed driver of the model and continue with the user's choices.
 * Returns 0 once the detection runs; nothing is applied to the machine or the queue by any of these steps. */
static int point_install_start(struct printers *a)
{
    struct pp_package *package=NULL;
    int e=pp_connect_package(a->point,a->point_view.ticket,&package);
    struct pp_metadata *m=calloc(1,sizeof(*m));struct pp_manifest *mf=calloc(1,sizeof(*mf));
    if(!m || !mf)e=e?e:-ENOMEM;
    if(!e)e=pp_package_records(package,m,mf);
    if(!e)e=pp_install_open(a->store_root,m,mf,NULL,a->point_view.target,a->point_view.ticket,&a->install_ops,&a->install);
    free(m);free(mf);
    if(e){pp_package_close(package);return e;}
    a->point_package=package;a->install_cancel=0;
    schedule(a,POINT_DETECT);
    return 0;
}
/* The broker asks the user about the signature (Windows 98 Driver Signing policy 1): Continue or Cancel. */
static void point_signature_prompt(struct printers *a)
{
    const char *buttons[]={_("Continue"),_("Cancel")};char text[512];
    const char *what=a->install_reply.signature==PP_INVALID_SIGNATURE ? _("The digital signature of the driver software is not valid.") :
                     a->install_reply.signature==PP_UNVERIFIED ? _("The digital signature of the driver software could not be verified.") :
                     _("The driver software has not been digitally signed.");
    if(point_dialog_next(a,POINT_ANSWER_SIGNATURE)){point_stop(a,_("Printer setup canceled."));return;}
    snprintf(text,sizeof(text),_("%s Installing it can make this computer unstable. Do you want to continue the installation?"),what);
    du_message(&a->ui,a->point_dialog,_("Add Printer"),text,DU_DLG_ICON_WARNING,buttons,2,1,1);
}
static void point_install_done(struct printers *a,int command)
{
    char text[320];
    if(command==POINT_DETECT){
        struct pp_install_view v;
        if(a->error){
            snprintf(text,sizeof(text),_("Cannot check the installed printer drivers: %s. No printer was added."),ciuki_strerror(a->error));
            du_set_text(du_get(&a->ui,STATUS),text);point_end(a);return;
        }
        if(pp_install_view(a->install,&v)){point_end(a);return;}
        if(v.existing==PP_EXISTING_DIFFERENT)point_existing_prompt(a);
        else if(pp_install_ready(a->install))point_end(a);
        else point_after_answers(a);
        return;
    }
    if(command==POINT_COMMIT){
        if(a->error){
            if(a->error==ECANCELED)du_set_text(du_get(&a->ui,STATUS),_("Printer setup canceled."));
            else if(a->error==ENOSYS)du_set_text(du_get(&a->ui,STATUS),_("Installing a printer driver from a server is not available on this system yet. No printer was added."));
            else if(a->error==EAGAIN){point_signature_prompt(a);return;}   /* nothing applied: the user decides, the install stays READY */
            else if(a->error==EPERM)du_set_text(du_get(&a->ui,STATUS),_("The driver software is not digitally signed by a publisher this computer trusts, and the system policy does not allow installing it. No printer was added."));
            else if(a->error==EBUSY)du_set_text(du_get(&a->ui,STATUS),_("The installed driver is used by other printers. Remove them or keep the existing driver. No printer was added."));
            else if(a->error==EACCES && (a->driver_mode || a->hd_mode))du_set_text(du_get(&a->ui,STATUS),_("Only an administrator can install a printer driver from this computer's disks. Nothing was installed."));
            else if(a->error==EACCES)du_set_text(du_get(&a->ui,STATUS),_("You do not have permission to install printer drivers. No printer was added."));
            else if(a->error==ESRCH)du_set_text(du_get(&a->ui,STATUS),_("The printer driver installation service is not running. No printer was added."));
            else{snprintf(text,sizeof(text),_("Cannot install the printer: %s. No printer was added."),ciuki_strerror(a->error));du_set_text(du_get(&a->ui,STATUS),text);}
            point_end(a);return;
        }
        if(a->driver_mode){a->driver_installed=1;du_set_text(du_get(&a->ui,STATUS),_("The printer driver was installed."));point_install_finish(a);return;}
        const char *buttons[]={_("Yes"),_("No")};
        if(point_dialog_next(a,POINT_ANSWER_TESTPAGE)){point_install_finish(a);return;}
        du_message(&a->ui,a->point_dialog,_("Add Printer"),_("The printer was installed. Do you want to print a test page?"),
                   DU_DLG_ICON_QUESTION,buttons,2,0,1);
        return;
    }
    /* A test page that fails never undoes an installation. */
    if(a->error){snprintf(text,sizeof(text),_("The printer was installed, but the test page could not be printed: %s."),cp_error_text(a->error));du_set_text(du_get(&a->ui,STATUS),text);}
    else du_set_text(du_get(&a->ui,STATUS),_("The printer was installed and a test page was sent."));
    point_install_finish(a);
}
static void idle(void *v)
{
    struct printers *a=v;
    if(a->setup_active){
        int r=cp_setup_poll(a->root,&a->setup_run);
        if(r){int e=errno;a->setup_active=0;cp_ui_driver_setup_done(&a->property,&a->ui,r,e);}
    }
    if(du_job_ready(&a->work)){
        if(point_command(a->command)){
            int command=a->command;du_job_finish(&a->work);relay_note(a);
            if(command==POINT_DETECT || command==POINT_COMMIT || command==POINT_TESTPAGE){
                point_install_done(a,command);
                if(!a->work.started)a->command=0;      /* a driver-only installation starts its commit at once: that job keeps its command */
                controls_sync(a);
                if(a->close_pending){a->close_pending=0;du_window_close(&a->window);}
                return;
            }
            int r=pp_connect_view(a->point,&a->point_view);
            if(!r && a->point_view.state==PP_CONNECT_CANCELLED){
                du_set_text(du_get(&a->ui,STATUS),_("Printer setup canceled."));
            }else if(!r && a->point_view.state==PP_CONNECT_PASSWORD){
                point_password_prompt(a);
            }else if(!r && command==POINT_PASSWORD && (a->point_view.state==PP_CONNECT_SELECTED || a->point_view.state==PP_CONNECT_COPY)){
                /* Connected: continue the interrupted step with the consent already given. */
                a->point_password_tried=0;a->command=0;
                schedule(a,a->point_view.state==PP_CONNECT_COPY ? POINT_COPY : POINT_DISCOVER);
                return;
            }else if(command==POINT_MEDIA && !r && a->point_view.state==PP_CONNECT_SOURCE && a->point_view.need.reason){
                point_disk_prompt(a);
            }else if(command==POINT_MEDIA && !r && a->point_view.state==PP_CONNECT_SOURCE && a->point_view.error){
                char text[768];const char *buttons[]={_("Retry"),_("Have Disk..."),_("Cancel")};
                snprintf(text,sizeof(text),_("Cannot read the driver files from %s: %s. Insert the required media, retry, or choose another installation INF."),
                         a->point_inf,ciuki_strerror(a->error ? a->error : EIO));
                if(!point_dialog_next(a,POINT_ANSWER_RETRY))
                    du_message(&a->ui,a->point_dialog,_("Add Printer"),text,DU_DLG_ICON_WARNING,buttons,3,2,2);
            }else if(a->error || r){
                char text[256];snprintf(text,sizeof(text),_("Cannot set up the network printer: %s. No printer was added."),ciuki_strerror(a->error ? a->error : -r));
                du_set_text(du_get(&a->ui,STATUS),text);
            }else if(command==POINT_DISCOVER){
                char text[768];const char *buttons[]={_("Continue"),_("Cancel")};
                snprintf(text,sizeof(text),_("Printer: %s\nDriver: %s\nContinue setting up this printer?"),a->point_view.target,a->point_view.metadata.model);
                du_message(&a->ui,a->point_dialog,_("Add Printer"),text,DU_DLG_ICON_QUESTION,buttons,2,1,1);
            }else{
                /* Copying is not installation. Keep all machine/queue state
                 * unchanged until the real broker and printer DDI exist. */
                if(!point_install_start(a)){controls_sync(a);return;}   /* detection runs: keep its command */
                du_set_text(du_get(&a->ui,STATUS),_("This printer driver is not supported. No printer was added."));
            }
            a->command=0;controls_sync(a);
            if(a->close_pending){a->close_pending=0;du_window_close(&a->window);}
            return;
        }
        du_job_finish(&a->work);memcpy(a->capture,a->loaded_capture,sizeof(a->capture));a->config=a->loaded_config;a->offline_mask=a->loaded_offline_mask;a->count=a->loaded_count;memcpy(a->jobs,a->loaded_jobs,a->count*sizeof(a->jobs[0]));memcpy(a->details,a->loaded_details,a->count*sizeof(a->details[0]));refresh(a);
        if(a->requested_properties){
            a->requested_properties=0;
            if(!a->error && a->requested && a->selected<CP_PRINTERS && a->config.printers[a->selected].present &&
               !strcmp(a->requested_name,a->config.printers[a->selected].name)){
                properties_open(a);
            }else du_set_text(du_get(&a->ui,STATUS),_("The selected printer is no longer available."));
        }
        if(a->command==PRINT_DROP){
            char status[256];snprintf(status,sizeof(status),P_("%u of %u document queued%s%s","%u of %u documents queued%s%s",a->drop_count),a->drop_submitted,a->drop_count,a->error?": ":".",a->error?cp_error_text(a->error):"");
            du_set_text(du_get(&a->ui,STATUS),status);
            if(!a->handler_count)drop_free(a);
        }
        if((a->command==FINISH || a->command==CONNECT) && a->notice){
            char status[256];
            snprintf(status,sizeof(status),_("The network printer is not available (%s). %s"),ciuki_strerror(a->notice),
                     a->command==FINISH?_("It was added offline: documents wait on this computer until you choose Use Printer Online."):_("It stays offline."));
            du_set_text(du_get(&a->ui,STATUS),status);
        }
        if(a->command==FINISH)a->network=0;
        if(a->command==NW_VERIFY){
            char text[200];
            if(!a->error){a->nw_declined[0]=0;snprintf(text,sizeof(text),_("The password was saved. Documents for %s print now."),a->nw_server);du_set_text(du_get(&a->ui,STATUS),text);}
            else if(a->error==EACCES)nw_prompt(a,a->nw_server);
            else if(a->error==ENOENT){snprintf(text,sizeof(text),_("The NetWare server %s could not be found. Documents wait on this computer."),a->nw_server);du_set_text(du_get(&a->ui,STATUS),text);snprintf(a->nw_declined,sizeof(a->nw_declined),"%s",a->nw_server);}
            else{snprintf(text,sizeof(text),_("Cannot check the password: %s."),ciuki_strerror(a->error));du_set_text(du_get(&a->ui,STATUS),text);snprintf(a->nw_declined,sizeof(a->nw_declined),"%s",a->nw_server);}
        }
    }
    (void)nw_check(a);
    if(!a->work.started && a->handlers && !a->pending_serial){
        if(a->handler_next<a->handler_count){
            int e=a->dispatch(a,a->handlers[a->handler_next]);
            if(e && e!=-EAGAIN){a->error=-e;a->handler_next++;}
        }else{
            char text[256];snprintf(text,sizeof(text),P_("%u of %u document submitted%s%s","%u of %u documents submitted%s%s",a->drop_count),a->drop_submitted,a->drop_count,a->error?": ":".",a->error?cp_error_text(a->error):"");
            du_set_text(du_get(&a->ui,STATUS),text);drop_free(a);
        }
    }
    controls_sync(a);
    if(a->close_pending && !a->work.started && !a->handlers){a->close_pending=0;du_window_close(&a->window);}
    /* Relay mode: the setup is over (no step, no prompt, no wizard) and the printer is there: hand the result back. */
    if(a->relay && !a->wizard && !a->work.started && !a->handlers && !a->point && !a->point_dialog && relay_connected(a))du_window_close(&a->window);
}
static void message(struct du_window *w,const struct desk_packet *p,void *v)
{
    (void)w;struct printers *a=v;
    if(p->opcode!=DESK_TASK_RESULT || p->request!=DESK_LAUNCH || !a->pending_serial || p->serial!=a->pending_serial)return;
    if(p->result<0)a->error=-p->result;else a->drop_submitted++;
    a->pending_serial=0;a->handler_next++;
}
static int close_request(struct du_window *w,void *v)
{
    (void)w;struct printers *a=v;
    pp_connect_cancel(a->point);
    if(a->work.started || a->handlers){a->close_pending=1;du_set_text(du_get(&a->ui,STATUS),_("Wait for the current printer operation to finish."));return 0;}
    return 1;
}
static int query_end_session(struct du_window *w,uint32_t flags,void *v)
{
    (void)w;(void)flags;struct printers *a=v;
    pp_connect_cancel(a->point);
    if(a->work.started || a->handlers){du_set_text(du_get(&a->ui,STATUS),_("Wait for the current printer operation to finish."));return DU_SESSION_VETO;}
    return DU_SESSION_AGREE;
}
static void setup(struct printers *a)
{
    struct du_ui *u=&a->ui;u->event=event;u->user=a;
    a->printer_menu[0]=(struct du_menu_item){C_("menu:printers printer", "&Add Printer..."),ADD,0,0,0};
    a->printer_menu[1]=(struct du_menu_item){C_("menu:printers printer", "Set as De&fault"),DEFAULT,0,0,0};
    a->printer_menu[2]=(struct du_menu_item){C_("menu:printers printer", "&Pause Printing"),PRINTER_PAUSE,0,0,0};
    a->printer_menu[3]=(struct du_menu_item){C_("menu:printers printer", "Use Printer &Offline"),OFFLINE,0,0,0};
    a->printer_menu[4]=(struct du_menu_item){C_("menu:printers printer", "Cancel All &Documents"),PURGE,0,0,0};
    a->printer_menu[5]=(struct du_menu_item){C_("menu:printers printer", "Co&nnect..."),CONNECT,0,0,0};
    a->printer_menu[6]=(struct du_menu_item){C_("menu:printers printer", "Capture Printer Por&t..."),CAPTURE,0,0,0};
    a->printer_menu[7]=(struct du_menu_item){C_("menu:printers printer", "P&roperties"),PROPERTIES,DU_KEY_ENTER,DU_ALT,0};
    a->printer_menu[8]=(struct du_menu_item){C_("menu:printers printer", "D&elete Printer"),DELETE_PRINTER,DU_KEY_DELETE,0,0};
    a->document_menu[0]=(struct du_menu_item){C_("menu:printers document", "&Pause"),PAUSE,0,0,0};a->document_menu[1]=(struct du_menu_item){C_("menu:printers document", "&Resume"),RESUME,0,0,0};
    a->document_menu[2]=(struct du_menu_item){C_("menu:printers document", "R&estart"),RESTART,0,0,0};a->document_menu[3]=(struct du_menu_item){C_("menu:printers document", "&Cancel"),CANCEL,0,0,0};
    a->view_menu[0]=(struct du_menu_item){C_("menu:printers view", "&Refresh"),REFRESH,DU_KEY_F5,0,0};a->help_menu[0]=(struct du_menu_item){C_("menu:printers help", "&About Printing"),ABOUT,0,0,0};
    a->menus[0]=(struct du_menu){C_("menu:printers", "&Printer"),a->printer_menu,9};a->menus[1]=(struct du_menu){C_("menu:printers", "&Document"),a->document_menu,4};
    a->menus[2]=(struct du_menu){C_("menu:printers", "&View"),a->view_menu,1};a->menus[3]=(struct du_menu){C_("menu:printers", "&Help"),a->help_menu,1};u->menus=a->menus;u->menu_count=4;
    struct du_widget *w=du_add(u,DU_LISTVIEW,LIST,(struct du_rect){12,32,636,80},"");w->view=DU_DETAILS;w->column_count=2;w->columns[0]=(struct du_column){_("Printer"),280,0};w->columns[1]=(struct du_column){_("Port / output file"),330,0};
    du_add(u,DU_BUTTON,ADD,(struct du_rect){12,120,116,26},_("Add Printer..."));
    du_add(u,DU_BUTTON,DEFAULT,(struct du_rect){136,120,120,26},_("Set as Default"));
    du_add(u,DU_BUTTON,PRINTER_PAUSE,(struct du_rect){264,120,164,26},_("Pause / Resume Printer"));
    du_add(u,DU_BUTTON,PURGE,(struct du_rect){436,120,100,26},_("Purge Queue"));
    du_add(u,DU_BUTTON,SHORTCUT,(struct du_rect){544,120,104,26},_("Shortcut"));
    w=du_add(u,DU_LISTVIEW,JOBS,(struct du_rect){12,158,636,174},"");w->view=DU_DETAILS;w->column_count=7;
    w->list_options|=DU_LIST_SCROLL_COLUMNS;
    const char *headings[]={_("Document Name"),_("Status"),_("Owner"),_("Pages"),_("Size"),_("Submitted"),_("Port")};
    unsigned widths[]={146,112,72,44,62,144,100};
    for(unsigned i=0;i<7;i++) {
        unsigned need=(unsigned)du_text_width(headings[i])+18;
        w->columns[i]=(struct du_column){headings[i],widths[i]>need ? widths[i] : need,0};
    }
    du_add(u,DU_BUTTON,PAUSE,(struct du_rect){12,342,100,26},_("Pause Job"));du_add(u,DU_BUTTON,RESUME,(struct du_rect){120,342,100,26},_("Resume Job"));du_add(u,DU_BUTTON,CANCEL,(struct du_rect){228,342,100,26},_("Cancel Job"));
    du_add(u,DU_BUTTON,OFFLINE,(struct du_rect){336,342,204,26},_("Use Printer Offline"));
    du_add(u,DU_BUTTON,PROPERTIES,(struct du_rect){548,342,100,26},_("Properties..."));
    du_add(u,DU_LABEL,STATUS,(struct du_rect){12,382,636,34},_("Reading print queue..."));
    du_add(u,DU_EDIT,NAME,(struct du_rect){12,74,450,26},"");du_add(u,DU_EDIT,PORT,(struct du_rect){12,132,610,26},"");
    w=du_add(u,DU_COMBO,DRIVER,(struct du_rect){12,190,220,24},"");
    const char *const drivers[]={_("Generic Text"),"PostScript","PCL 5"}; /* l10n-ignore: product names */
    for(unsigned k=0;k<3;k++)a->driver_items[k]=(struct du_item){.text={drivers[k]}};
    du_combo_set(w,a->driver_items,3,0);du_add(u,DU_BUTTON,FINISH,(struct du_rect){12,250,100,28},_("Finish"));du_add(u,DU_BUTTON,BACK,(struct du_rect){124,250,100,28},_("Cancel"));
    du_add(u,DU_LABEL,INTRO,(struct du_rect){12,16,626,24},_("Add Printer: choose a local port, file or UNC network printer."));
    du_add(u,DU_LABEL,NAME_LABEL,(struct du_rect){12,54,450,16},_("Printer name:"));
    du_add(u,DU_LABEL,PORT_LABEL,(struct du_rect){12,112,610,16},_("Port or output file:"));
    w=du_add(u,DU_COMBO,KIND,(struct du_rect){472,74,176,24},"");
    a->attachment_items[0]=(struct du_item){.text={_("Local printer")}};
    a->attachment_items[1]=(struct du_item){.text={_("Network printer")}};
    du_combo_set(w,a->attachment_items,2,0);
    /* Keep the attachment label complete in either language and preserve
     * the row's right margin, with the name field taking the remaining room. */
    int local=du_label_width(_("Local printer"));
    int network=du_label_width(_("Network printer"));
    int kind=(local>network ? local : network)+28;if(kind<176)kind=176;
    du_get(u,KIND)->box=(struct du_rect){648-kind,74,kind,24};
    du_get(u,NAME)->box.w=648-kind-20;
    du_add(u,DU_LABEL,PASSWORD_LABEL,(struct du_rect){244,170,404,16},_("Password, if the printer asks for one:"));
    du_add(u,DU_EDIT,PASSWORD,(struct du_rect){244,190,404,26},"")->secret=1;
    du_add(u,DU_CHECKBOX,CAPTURE_NEW,(struct du_rect){12,226,636,18},_("I print from CiukiDOS-mode programs: capture LPT1 to this printer"));
    du_add(u,DU_LABEL,DRIVER_LABEL,(struct du_rect){12,170,220,16},_("&Driver:"));
    du_add(u,DU_LABEL,KIND_LABEL,(struct du_rect){648-kind,54,kind,16},_("&Attachment:"));
    du_add(u,DU_BUTTON,HAVE_DISK,(struct du_rect){244,190,160,26},_("&Have Disk..."));
    du_add(u,DU_LABEL,HD_LABEL,(struct du_rect){12,226,636,18},"");
    /* fx-resize: the Printers folder is a resizable Explorer window on Windows 98; on WM_SIZE its lists fill, the
     * buttons at the far edge and Properties keep their corner, the job buttons and the status line stay under
     * the queue; the Add Printer fields keep their right margin. */
    static const struct { int id; unsigned anchors; } rules[]={
        {LIST,DU_ANCHOR_GROW_X},{SHORTCUT,DU_ANCHOR_RIGHT},{JOBS,DU_ANCHOR_GROW_X|DU_ANCHOR_GROW_Y},
        {PAUSE,DU_ANCHOR_BOTTOM},{RESUME,DU_ANCHOR_BOTTOM},{CANCEL,DU_ANCHOR_BOTTOM},{OFFLINE,DU_ANCHOR_BOTTOM},
        {PROPERTIES,DU_ANCHOR_RIGHT|DU_ANCHOR_BOTTOM},{STATUS,DU_ANCHOR_GROW_X|DU_ANCHOR_BOTTOM},
        {INTRO,DU_ANCHOR_GROW_X},{NAME_LABEL,DU_ANCHOR_GROW_X},{NAME,DU_ANCHOR_GROW_X},{KIND,DU_ANCHOR_RIGHT},{KIND_LABEL,DU_ANCHOR_RIGHT},
        {PORT_LABEL,DU_ANCHOR_GROW_X},{PORT,DU_ANCHOR_GROW_X},{PASSWORD_LABEL,DU_ANCHOR_GROW_X},{PASSWORD,DU_ANCHOR_GROW_X},
        {CAPTURE_NEW,DU_ANCHOR_GROW_X},{HD_LABEL,DU_ANCHOR_GROW_X}};
    for(unsigned k=0;k<sizeof(rules)/sizeof(rules[0]);k++) du_anchor(u,rules[k].id,rules[k].anchors);
    wizard(a,0);
}
int main(int argc,char **argv)
{
    (void)setlocale(LC_TIME, "");
    struct printers *a=calloc(1,sizeof(*a));if(!a)return 1;a->delete_wait_ms=5000;
    int channel=3;
    for(int i=1;i<argc;i++){
        int add=printer_add_argument(a,argv[i]);
        if (add<0) { drop_free(a); free(a); return 2; }
        if (add) continue;
        if(!strncmp(argv[i],"--channel-fd=",13)){char *end;long n=strtol(argv[i]+13,&end,10);if(*end || n<3 || n>=128){free(a);return 2;}channel=(int)n;}
        else if(!strcmp(argv[i],"--test=printers"))continue;
        else if(!strcmp(argv[i],"--properties"))a->requested_properties=1;
        else if(!strcmp(argv[i],"--relay"))a->relay=1;
        else if(!strncmp(argv[i],"--driver-dir=",13)){if(strlen(argv[i]+13)>=sizeof(a->driver_dir) || argv[i][13]!='/'){drop_free(a);free(a);return 2;}strcpy(a->driver_dir,argv[i]+13);}
        else if(!strncmp(argv[i],"--driver-name=",14)){if(strlen(argv[i]+14)>=sizeof(a->driver_name) || !argv[i][14]){drop_free(a);free(a);return 2;}strcpy(a->driver_name,argv[i]+14);}
        else if(!strncmp(argv[i],"--printer=",10)){
            char *end;unsigned long n=strtoul(argv[i]+10,&end,10);
            if(a->requested || end==argv[i]+10 || *end!=':' || !end[1] || strlen(end+1)>=sizeof(a->requested_name) || n>=CP_PRINTERS){free(a);return 2;}
            a->requested=1;a->selected=(unsigned)n;strcpy(a->requested_name,end+1);
        }else if(!strncmp(argv[i],"--queue=",8)){
            /* fx-notify: a print notification's "Open Printer" selects that
             * printer's queue by index (it prints nothing, so no name check). */
            char *end;unsigned long n=strtoul(argv[i]+8,&end,10);
            if(a->requested || end==argv[i]+8 || *end || n>=CP_PRINTERS){free(a);return 2;}
            a->requested=1;a->selected=(unsigned)n;a->requested_name[0]=0;a->nw_from_queue=1;
        }else if(argv[i][0]=='-'){drop_free(a);free(a);return 2;}
        else {
            char path[FM_PATH];if(a->drop_count==128 || acc_native_path(argv[i],path,sizeof(path))<0){drop_free(a);free(a);return 2;}
            char **paths=realloc(a->drop_paths,(a->drop_count+1)*sizeof(*paths));if(!paths){drop_free(a);free(a);return 1;}
            a->drop_paths=paths;a->drop_paths[a->drop_count]=strdup(path);if(!a->drop_paths[a->drop_count]){drop_free(a);free(a);return 1;}a->drop_count++;
        }
    }
    a->driver_mode=*a->driver_dir || *a->driver_name;
    if(a->driver_mode && (!a->relay || !*a->driver_dir || !*a->driver_name || *a->add_target)){drop_free(a);free(a);return a->relay ? pcs_encode(87) : 2;}   /* both parts, with --relay, no printer */
    if(a->relay && !a->driver_mode && !*a->add_target){drop_free(a);free(a);return pcs_encode(87);}   /* --relay needs the --network= target or a driver */
    extern uint32_t files_registry_exchange(const void *,uint32_t,void *,uint32_t,uint32_t *);
    fm_registry_exchange=files_registry_exchange;
    du_registry_exchange=files_registry_exchange;   /* fx-sshchk round 5: Folder Options for the dialogs */
    a->dispatch=launch_handler;
    if(du_window_open_resizable(&a->window,&a->ui,channel,PRINTERS_W,PRINTERS_H,_("Printers"),PRINTERS_W,PRINTERS_H)){drop_free(a);free(a);return 1;}   /* fx-resize */
    setup(a);a->window.message=message;a->window.close_request=close_request;a->window.query_end_session=query_end_session;a->window.user=a;
    a->store_root="/System/PrintDrivers";
    a->install_ops=(struct pp_install_ops){a,install_now,install_poll,install_in_use,install_commit,install_test_page};
    du_window_accept_files(&a->window,1);
    wizard(a,0); printer_add_requested(a);if(a->driver_mode)point_driver_start(a); du_timer_start(&a->ui,1,1000000000ull,1);schedule(a,a->drop_count?PRINT_DROP:0);
    int r=du_run(&a->window,idle,a);pp_connect_cancel(a->point);du_job_finish(&a->work);point_end(a);
    if(a->setup_active){cp_setup_abort(&a->setup_run);a->setup_active=0;}   /* the window closes: the driver's dialog goes with it */
    int status=a->relay ? pcs_encode(relay_result(a)) : r<0;
    free(a->point_map);drop_free(a);cp_ui_destroy(&a->property);du_window_destroy(&a->window);free(a);return status;
}
