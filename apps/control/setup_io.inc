#include "startup_disk.h"
static int startup_disk_work(struct cp_main *m)
{
    if(!self_admin(m))return -EPERM;
    int fd=open("/dev/media",O_RDWR|O_CLOEXEC);if(fd<0)return -errno;
    struct ciuki_media_remove load={.version=CIUKI_MEDIA_VERSION,.size=sizeof(load),.drive=0};
    int error=ciuki_devctl(fd,MEDIA_FLOPPY_LOAD,&load,sizeof(load)) ? -errno : 0;
    struct ciuki_media_format format={.version=CIUKI_MEDIA_VERSION,.size=sizeof(format),.drive=0};
    if(!error && ciuki_devctl(fd,MEDIA_GET_FORMAT,&format,sizeof(format)))error=-errno;
    uint8_t *image=NULL;
    if(!error)error=cp_startup_disk("/system/rescue",format.sectors,&image);
    __atomic_store_n(&m->setup_progress,30,__ATOMIC_RELEASE);notify_completion(m);
    if(!error) {
        struct ciuki_floppy_image request={.version=CIUKI_MEDIA_VERSION,.size=sizeof(request),.drive=0,
            .generation=format.generation,.sectors=format.sectors,.buffer=(uint32_t)(uintptr_t)image};
        error=ciuki_devctl(fd,MEDIA_FLOPPY_WRITE,&request,sizeof(request)) ? -errno : 0;
    }
    free(image);close(fd);
    __atomic_store_n(&m->setup_progress,error ? 0 : 100,__ATOMIC_RELEASE);
    return error;
}
#if defined(__CIUKIOS__) && !defined(__linux__)
/* SYSTEM owns both the mutation and verification update. */
static int component_service(void *ctx,const char *id,const char *path,const char *source,int install)
{
    (void)ctx;
    struct ciuki_component_job r={.version=CIUKI_COMPONENT_VERSION,.size=sizeof(r),.action=(unsigned)install};
    if (strlen(id)>=sizeof(r.component) || strlen(path)>=sizeof(r.path) || strlen(source)>=sizeof(r.source)) return -ENAMETOOLONG;
    strcpy(r.component,id); strcpy(r.path,path); strcpy(r.source,source);
    return ciuki_component_change(&r) ? -errno : 0;
}
#endif
/* CiukiOS Setup worker. SPDX-License-Identifier: MIT */
static void component_forget(void *ctx,const char *label)
{ struct cp_main *m=ctx; cfg_icon_forget(m->setup_cfg,label); }
static int component_persist(void *ctx)
{
    struct cp_main *m=ctx;
    char *data=malloc(CFG_TEXT_MAX); if (!data) return -ENOMEM;
    size_t n=cfg_format(m->setup_cfg,data,CFG_TEXT_MAX);
    /* Never consume the UI's completion channel from this worker. Use a
     * private durable writer; begin excludes outstanding settings writes. */
    char temporary[256]; int length=snprintf(temporary,sizeof(temporary),"%s.cp-setup",profile_settings());
    int e=!n ? EIO : length<0 || length>=(int)sizeof(temporary) ? ENAMETOOLONG :
        cfg_write_at(profile_settings(),temporary,data,n);
    free(data); if (!e) m->setup_saved=1; return -e;
}
static int component_cleanup(void *ctx,const char *path)
{
    /* Win32 accessories with Start menu entries: CD Player, Phone Dialer (fx-tapi) */
    if (strncmp(path,"/Programs/",10) && strcasecmp(path,"/WINDOWS/CDPLAYER.EXE") && strcasecmp(path,"/WINDOWS/DIALER.EXE")) return 0;
    struct cp_program_store store=programs;
    store.ctx=ctx; store.profile=profile_root_path(); store.root=((struct cp_main *)ctx)->setup_root;
    store.forget_icon=component_forget; store.persist=component_persist;
    return cp_program_shortcuts(&store,path);
}
static int component_restored(void *ctx,const char *path)
{
    struct cp_program_store store=programs;
    store.ctx=ctx; store.profile=profile_root_path(); store.root=((struct cp_main *)ctx)->setup_root;
    return cp_program_restore_shortcut(&store,path);
}
static void component_progress(void *ctx,unsigned done,unsigned count)
{
    struct cp_main *m=ctx;
    __atomic_store_n(&m->setup_progress,count ? done*100/count : 0,__ATOMIC_RELEASE);
    notify_completion(m);
}
static void setup_work(void *ctx)
{
    struct cp_main *m=ctx;
    if(m->setup_action==2) {
        memset(&m->setup_next,0,sizeof(m->setup_next));m->setup_next.action=2;
        m->setup_next.error=startup_disk_work(m);
        m->setup_next.progress=__atomic_load_n(&m->setup_progress,__ATOMIC_ACQUIRE);return;
    }
    char retry_path[512];
    int length=snprintf(retry_path,sizeof(retry_path),"%s.components",profile_settings());
    struct cp_component_store store={.root=m->setup_root,.ctx=m,.admin=self_admin,
        .retry_path=retry_path,.cleanup=component_cleanup,.restored=component_restored,.progress=component_progress};
    if (length<0 || length>=(int)sizeof(retry_path)) {
        m->setup_next=(struct cp_setup_result){.action=m->setup_action,.error=-ENAMETOOLONG}; return;
    }
#if defined(__CIUKIOS__) && !defined(__linux__)
    store.service=component_service;
#endif
    /* Search mounted optical sources only. The installed OS sees ISO files;
     * Setup's synthetic C: boot-image view is not a runtime mount service. */
    int media=open("/dev/media",O_RDONLY|O_CLOEXEC);
    if (media>=0) {
        struct ciuki_media_state state={.version=CIUKI_MEDIA_VERSION,.size=sizeof(state)};
        if (!ciuki_devctl(media,MEDIA_GET_STATE,&state,sizeof(state))) {
            for (unsigned d=3;d<26;d++) if (state.type[d]==CIUKI_MEDIA_OPTICAL) {
                char candidate[80]; snprintf(candidate,sizeof(candidate),"/mnt/%c/COMPONEN/SETUP.LST",'a'+d);
                FILE *f=fopen(candidate,"rb");
                if (!f) continue;
                fclose(f); snprintf(m->setup_cd,sizeof(m->setup_cd),"/mnt/%c",'a'+d); store.cd=m->setup_cd; break;
            }
        }
        close(media);
    }
    m->setup_next=(struct cp_setup_result){.action=m->setup_action};
    if (m->setup_action>=0) m->setup_next.error=cp_components_change(&store,m->setup_id,m->setup_action);
    m->setup_next.count=cp_components_list(&store,m->setup_next.rows,CP_COMPONENT_MAX);
    if (m->setup_next.count<0 && !m->setup_next.error) m->setup_next.error=m->setup_next.count;
    m->setup_next.progress=__atomic_load_n(&m->setup_progress,__ATOMIC_ACQUIRE);
}
static int setup_begin_io(void *ctx,int action,const char *id)
{
    struct cp_main *m=ctx;
    if (m->setup_job.started || (action>=0 && (m->program_scan.started || settings_busy(m)))) return -EBUSY;
    if (action<-1 || action>2 || !id || strlen(id)>=sizeof(m->setup_id)) return -EINVAL;
    if (action>=0 && !self_admin(ctx)) return -EPERM;
    if (action>=0 && action!=2) {
        m->setup_cfg=malloc(sizeof(*m->setup_cfg)); if (!m->setup_cfg) return -ENOMEM;
        *m->setup_cfg=m->app.cfg;
    }
    m->setup_saved=0;
    m->setup_action=action; strcpy(m->setup_id,id); m->setup_cd[0]=0;
    __atomic_store_n(&m->setup_progress,0,__ATOMIC_RELEASE);
    int e=cp_job_start(&m->setup_job,setup_work,m,notify_completion,m);
    if (e) { free(m->setup_cfg); m->setup_cfg=NULL; }
    return e;
}
static int setup_poll_io(void *ctx,struct cp_setup_result *out)
{
    struct cp_main *m=ctx;
    if (!cp_job_ready(&m->setup_job)) { out->progress=__atomic_load_n(&m->setup_progress,__ATOMIC_ACQUIRE); return 0; }
    cp_job_finish(&m->setup_job); *out=m->setup_next;
    if (m->setup_saved && m->setup_cfg) memcpy(m->app.cfg.extra,m->setup_cfg->extra,sizeof(m->app.cfg.extra));
    free(m->setup_cfg); m->setup_cfg=NULL; return 1;
}
