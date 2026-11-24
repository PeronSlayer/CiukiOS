/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "settings_io.h"
#include "worker_role.h"
#include "../libdeskui/mailbox.h"
#include "../../sdk/private/machine_folders.h" /* fx-folderids */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__CIUKIOS__) && !defined(__linux__)
#include "desktop_icons_registry.h"
extern uint32_t desk_w32_exchange(const void *,uint32_t,void *,uint32_t,uint32_t *) __attribute__((weak));
static int icons_owned(const char *path)
{
    const char *own=getenv("CIUKI_PROFILE_SETTINGS");
    if(!own || !*own) own=getenv("CIUKI_SETTINGS");
    return own && !strcmp(own,path) && desk_w32_exchange;
}
static int icons_snapshot(const char *path,char *text,size_t cap,size_t *length,int writing)
{
    if(!icons_owned(path)) return 0;
    struct ciuki_settings *cfg=malloc(sizeof(*cfg)); if(!cfg) return ENOMEM;
    cfg_defaults(cfg); cfg_parse(cfg,text,*length);
    int e=cfg_icons_registry(cfg->system_icon_hidden,desk_w32_exchange,writing);
    if(e && !writing) { fprintf(stderr,"[settings] desktop icon registry read error=%d\n",e); e=0; }
    if(!e && !writing) { size_t n=cfg_format(cfg,text,cap); if(!n) e=EFBIG; else *length=n; }
    free(cfg); return e;
}
#endif
const char *const cfg_startup_stage_names[CFG_STARTUP_STAGES]={"entry","settings_read","fonts_icons_ready",
    "first_frame_presented","wallpaper_file_read","wallpaper_decoded","wallpaper_scaled",
    "wallpaper_applied","first_input_handled","wallpaper_cache_read"};
static int io_error(const char *operation,const char *path,int error)
{
    if (!error) error=EIO;
    fprintf(stderr,"[settings] operation=%s path=\"%s\" error=%d\n",operation,path,error);
    errno=error;
    return error;
}
int cfg_read_at(const char *path,char *text,size_t capacity,size_t *length)
{
    *length=0;
    /* fx-folderids: a machine settings path in this session's SETTINGS folder
     * (unchanged for any other path, and outside a native session). */
    char spelled[256];path=ciuki_settings_path(path,spelled,sizeof(spelled));
    FILE *f=fopen(path,"rb");
    if (!f) return errno ? errno : EIO;
    errno=0;
    size_t n=fread(text,1,capacity,f);
    int error=ferror(f) ? (errno ? errno : EIO) : n==capacity ? EFBIG : 0;
    if (fclose(f) && !error) error=errno ? errno : EIO;
    if (!error) *length=n;
#if defined(__CIUKIOS__) && !defined(__linux__)
    if(!error) error=icons_snapshot(path,text,capacity,length,0);
#endif
    return error;
}
int cfg_write_at(const char *path,const char *temporary,const char *text,size_t n)
{
    char spelled[256],spelled_temporary[256]; /* fx-folderids */
    path=ciuki_settings_path(path,spelled,sizeof(spelled));
    temporary=ciuki_settings_path(temporary,spelled_temporary,sizeof(spelled_temporary));
    char unique[512];
    int count=snprintf(unique,sizeof(unique),"%s.XXXXXX",temporary);
    if(count<0 || (size_t)count>=sizeof(unique)) return io_error("temporary",temporary,ENAMETOOLONG);
    char parent[512];size_t length=strlen(path);
    if(length>=sizeof(parent))return io_error("parent",path,ENAMETOOLONG);
    memcpy(parent,path,length+1);char *slash=strrchr(parent,'/');
    if(slash && slash!=parent) { *slash=0; if(mkdir(parent,0755) && errno!=EEXIST)return io_error("mkdir",parent,errno); }
    struct stat temp_info;
    if(!stat(temporary,&temp_info) && S_ISDIR(temp_info.st_mode)) return io_error("open-temporary",temporary,EISDIR);
    int fd=mkstemp(unique);if(fd<0)return io_error("open-temporary",temporary,errno);
    temporary=unique;
    if(fcntl(fd,F_SETFD,FD_CLOEXEC)<0) {
        int error=errno; close(fd); unlink(temporary); return io_error("cloexec-temporary",temporary,error);
    }
    const char *operation="write",*failed_path=temporary;
    int error=0;size_t done=0;
    while(done<n) {
        ssize_t bytes=write(fd,text+done,n-done);
        if(bytes<0 && errno==EINTR)continue;
        if(bytes<=0) { error=bytes<0 ? errno : EIO;break; }
        done+=(size_t)bytes;
    }
    if(!error && fsync(fd)) { error=errno;operation="fsync-temporary"; }
    if(close(fd) && !error) { error=errno;operation="close-temporary"; }
    if(!error && rename(temporary,path)) {
        error=errno;operation="rename";failed_path=path;
        /* Native POSIX rename replaces atomically. Retain the established
         * fallback only for a non-replacing backend's explicit EEXIST. */
        if(error==EEXIST) {
            operation="unlink-destination";
            if(unlink(path)) error=errno;
            else { operation="rename";error=rename(temporary,path) ? errno : 0; }
        }
    }
    if(!error) {
        operation="open-installed";failed_path=path;
        fd=open(path,O_RDONLY|O_CLOEXEC);
        if(fd<0)error=errno;
        else {
            if(fsync(fd)) { error=errno;operation="fsync-installed"; }
            if(close(fd) && !error) { error=errno;operation="close-installed"; }
        }
    }
    if(error) { unlink(temporary);return io_error(operation,failed_path,error); }
    return error;
}
int cfg_write_icons(struct cfg_writer *w,const char *text,size_t n)
{
#if defined(__CIUKIOS__) && !defined(__linux__)
    /* A broker failure is a failed Apply, even if the cache file was saved.
     * Retrying writes the full snapshot to both branches. */
    return icons_snapshot(w->path,(char *)text,n,&n,1);
#else
    (void)w; (void)text; (void)n; return 0;
#endif
}
int cfg_write_file(struct cfg_writer *w,const char *text,size_t n)
{
    int e=cfg_write_at(w->path,w->temporary,text,n);
    return !e && w->after_write ? w->after_write(w,text,n) : e;
}
static void *worker(void *arg)
{
    desk_worker_role("settings");
    struct cfg_writer *w=arg;
    /* Heap scratch: CFG_TEXT_MAX can exceed the native stack frame budget. */
    char *text=w->scratch;
    pthread_mutex_lock(&w->lock);
    for (;;) {
        while (!w->pending && !w->log_pending && !w->stage_pending && !w->read_pending && !w->job_pending && !w->aux_pending && !w->stopping) pthread_cond_wait(&w->changed,&w->lock);
        if (!w->pending && !w->log_pending && !w->stage_pending && !w->read_pending && !w->job_pending && !w->aux_pending && w->stopping) break;
        int job=w->job_pending;
        int aux=!job && w->aux_pending;
        int staging=!job && !aux && w->stage_pending;
        unsigned stage=0; uint64_t us=0; int cached=0;
        if (staging) {
            while (!(w->stage_pending&(1u<<stage))) stage++;
            us=w->stage_us[stage]; cached=!!(w->stage_cached&(1u<<stage)); w->stage_pending&=~(1u<<stage);
        }
        int reading=!job && !aux && !staging && !w->pending && !w->log_pending;
        unsigned read_serial=w->read_serial;
        int logging=!job && !aux && !staging && !w->pending && !reading;
        size_t n=job ? w->job_length : aux ? w->aux_length : logging ? strlen(w->log) : w->length;
        if (!reading && !staging) memcpy(text,job ? (char *)w->job : aux ? (char *)w->aux : logging ? w->log : w->text,n);
        if (job) w->job_pending=0;
        else if (aux) w->aux_pending=0;
        else if (staging) { /* distinct bounded mailbox: startup records never coalesce */ }
        else if (reading) w->read_pending=0;
        else if (logging) w->log_pending=0; else w->pending=0;
        w->busy=1;
        w->activity=aux ? 5 : job ? 3 : reading ? 2 : logging || staging ? 4 : 1;
        pthread_mutex_unlock(&w->lock);
        int e=0;
        if (staging) {
            n=(size_t)snprintf(text,CFG_TEXT_MAX,"[desktop] stage=%s us=%llu%s\n",cfg_startup_stage_names[stage],(unsigned long long)us,
                cached ? (stage==4 ? " cache_hit=1" : " cache_hit=1 skipped=1") : "");
            e=fwrite(text,1,n,stderr)==n ? 0 : EIO;
        } else if (job) e=w->run_job(text,n);
        else if (aux) e=w->run_aux(text,n);
        else if (reading) e=cfg_read_at(w->path,text,CFG_TEXT_MAX,&n);
        else e=logging ? (fwrite(text,1,n,stderr)==n ? 0 : EIO) : w->write(w,text,n);
        pthread_mutex_lock(&w->lock);
        w->busy=0; w->activity=0;
        if (job) {
            if (!w->job_pending) { memcpy(w->job,text,n); w->job_length=n; w->job_error=e; w->job_ready=1; }
        } else if (aux) {
            if (!w->aux_pending) { memcpy(w->aux,text,n); w->aux_length=n; w->aux_error=e; w->aux_ready=1; }
        } else if (reading) {
            if (read_serial==w->read_serial) {
                memcpy(w->read_text,text,n); w->read_length=n; w->read_error=e; w->read_ready=1;
            }
        }
        else if (!logging && !staging && !w->pending) { w->error=e; w->completed=1; }
        pthread_mutex_unlock(&w->lock);
        if (w->notify) w->notify(w->notify_ctx);
        pthread_mutex_lock(&w->lock);
    }
    w->live=0; pthread_mutex_unlock(&w->lock); free(text); return NULL;
}
int cfg_writer_start(struct cfg_writer *w, const char *path, const char *temporary)
{
    w->path=path; w->temporary=temporary;
    w->scratch=malloc(CFG_TEXT_MAX);
    if (!w->scratch) { errno=ENOMEM; return -1; }
    if (!w->write) w->write=cfg_write_file;
    int e=pthread_mutex_init(&w->lock,NULL); if (e) { free(w->scratch); errno=e; return -1; }
    e=pthread_cond_init(&w->changed,NULL);
    if (e) { free(w->scratch); pthread_mutex_destroy(&w->lock); errno=e; return -1; }
    w->live=1;
    e=pthread_create(&w->thread,NULL,worker,w);
    if (e) { free(w->scratch); w->live=0; pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock); errno=e; return -1; }
    return 0;
}
static int ui_lock(struct cfg_writer *w)
{
    int e=du_mailbox_trylock(&w->lock,&w->ui_retry);
    if (e) { errno=e==EBUSY ? EAGAIN : e; return -1; }
    return 0;
}
static int submit(struct cfg_writer *w, const char *text, size_t n, int nonblocking)
{
    if (!n || n>=sizeof(w->text)) { errno=ENOSPC; return -1; }
    if (nonblocking) { if (ui_lock(w)) return -1; }
    else {
        int error=pthread_mutex_lock(&w->lock);
        if (error) { errno=error; return -1; }
    }
    if (!w->live || w->stopping) { pthread_mutex_unlock(&w->lock); errno=EIO; return -1; }
    memcpy(w->text,text,n); w->length=n; w->pending=1; w->completed=0;
    pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->lock); return 0;
}
int cfg_writer_submit(struct cfg_writer *w, const char *text, size_t n)
{ return submit(w,text,n,0); }
int cfg_writer_try_submit(struct cfg_writer *w, const char *text, size_t n)
{ return submit(w,text,n,1); }
int cfg_writer_busy(struct cfg_writer *w)
{
    if (ui_lock(w)) return 1;
    int busy=w->busy || w->pending || w->log_pending || w->stage_pending || w->read_pending || w->job_pending || w->aux_pending;
    pthread_mutex_unlock(&w->lock); return busy;
}
int cfg_writer_log(struct cfg_writer *w, const char *text)
{
    if (ui_lock(w)) return -1;
    if (w->live && !w->stopping) {
        snprintf(w->log,sizeof(w->log),"%s",text); w->log_pending=1; pthread_cond_signal(&w->changed);
    }
    pthread_mutex_unlock(&w->lock); return 0;
}
int cfg_writer_stage(struct cfg_writer *w, unsigned stage, uint64_t us, int cached)
{
    if (stage>=CFG_STARTUP_STAGES) { errno=EINVAL; return -1; }
    if (ui_lock(w)) return -1;
    if (w->live && !w->stopping) {
        w->stage_us[stage]=us; w->stage_pending|=1u<<stage;
        if (cached) w->stage_cached|=1u<<stage; else w->stage_cached&=~(1u<<stage);
        pthread_cond_signal(&w->changed);
    }
    pthread_mutex_unlock(&w->lock); return 0;
}
int cfg_writer_result(struct cfg_writer *w, int *error)
{
    if (ui_lock(w)) return 0;
    int ready=w->completed;
    if (ready) { *error=w->error; w->completed=0; }
    pthread_mutex_unlock(&w->lock); return ready;
}
int cfg_writer_read(struct cfg_writer *w)
{
    if (ui_lock(w)) return -1;
    if (!w->live || w->stopping) { pthread_mutex_unlock(&w->lock); errno=EIO; return -1; }
    ++w->read_serial; w->read_ready=0; w->read_pending=1; pthread_cond_signal(&w->changed);
    pthread_mutex_unlock(&w->lock); return 0;
}
int cfg_writer_read_result(struct cfg_writer *w, char *text, size_t *n, int *error)
{
    if (ui_lock(w)) return 0;
    int ready=w->read_ready;
    if (ready) { *n=w->read_length; *error=w->read_error; memcpy(text,w->read_text,*n); w->read_ready=0; }
    pthread_mutex_unlock(&w->lock); return ready;
}
void cfg_writer_stop(struct cfg_writer *w)
{
    pthread_mutex_lock(&w->lock); w->stopping=1;
    pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->lock);
    pthread_join(w->thread,NULL); pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock);
}
int cfg_writer_job(struct cfg_writer *w, const void *record, size_t n)
{
    if (!w->run_job || !n || n>sizeof(w->job)) { errno=EINVAL; return -1; }
    if (ui_lock(w)) return -1;
    if (!w->live || w->stopping) { pthread_mutex_unlock(&w->lock); errno=EIO; return -1; }
    memcpy(w->job,record,n); w->job_length=n; w->job_pending=1; w->job_ready=0;
    pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->lock); return 0;
}
int cfg_writer_job_result(struct cfg_writer *w, void *record, size_t *n, int *error)
{
    if (ui_lock(w)) return 0;
    int ready=w->job_ready;
    if (ready) { *n=w->job_length; *error=w->job_error; memcpy(record,w->job,*n); w->job_ready=0; }
    pthread_mutex_unlock(&w->lock); return ready;
}
int cfg_writer_aux_submit(struct cfg_writer *w,const void *record,size_t n)
{
    if (!w->run_aux || !n || n>sizeof(w->aux)) { errno=EINVAL; return -1; }
    if (ui_lock(w)) return -1;
    if (!w->live || w->stopping) { pthread_mutex_unlock(&w->lock); errno=EIO; return -1; }
    memcpy(w->aux,record,n); w->aux_length=n; w->aux_pending=1; w->aux_ready=0;
    pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->lock); return 0;
}
int cfg_writer_aux_result(struct cfg_writer *w,void *record,size_t *n,int *error)
{
    if (ui_lock(w)) return 0;
    int ready=w->aux_ready;
    if (ready) { memcpy(record,w->aux,w->aux_length); *n=w->aux_length; *error=w->aux_error; w->aux_ready=0; }
    pthread_mutex_unlock(&w->lock); return ready;
}
