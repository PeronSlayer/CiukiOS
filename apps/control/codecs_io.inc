/* Native worker: private PE driver owner, authenticated bounded channel.
 * completion_lock also protects the child PID against close/reap reuse.
 * SPDX-License-Identifier: MIT */
#include <ciuki/spawn.h>
#include <signal.h>
#include <sys/wait.h>
extern ciuki_pid_t ciuki_spawn(const char *,char *const [],char *const [],const struct ciuki_spawn_fd *,uint32_t,uint32_t) __attribute__((weak));
static void codec_work(void *ctx){
    struct cp_main *m=ctx;struct cpc_result *out=&m->codec_result;
    memset(out,0,sizeof(*out));int pair[2],pid=0,e=0;
    if(!ciuki_spawn){out->error=ENOSYS;return;}
    if(ciuki_channel_pair(pair)){out->error=(unsigned)errno;return;}
    struct ciuki_spawn_fd map={pair[1],3};char *argv[]={"C:\\System\\Win32\\codecs.exe",NULL};extern char **environ;
    pid=ciuki_spawn("/System/Win32/codecs.exe",argv,environ,&map,1,0);e=errno;close(pair[1]);
    if(pid<0){close(pair[0]);out->error=(unsigned)e;return;}
    pthread_mutex_lock(&m->completion_lock);m->codec_pid=pid;if(m->codec_closing)kill(pid,SIGTERM);pthread_mutex_unlock(&m->completion_lock);
    struct ciuki_message msg={0};e=0;
    for(unsigned part=0;!e && part<CPC_REQUEST_FRAGMENTS;part++){
        msg.length=cpc_fragment_size(part);
        memcpy(msg.data,(const unsigned char *)&m->codec_request+part*256,msg.length);
        if(ciuki_channel_send(pair[0],&msg,0)<0)e=EPIPE;
    }
    unsigned expected=1;
    for(unsigned i=0;!e && i<expected;i++){
        if(ciuki_channel_recv(pair[0],&msg,0)!=1 || msg.length!=sizeof(struct cpc_row) || msg.fd_count || msg.sender_pid!=(uint32_t)pid){e=EPIPE;break;}
        struct cpc_row row;memcpy(&row,msg.data,sizeof(row));
        if(row.version!=1 || row.serial!=m->codec_request.serial || row.count>CPC_MAX ||
           (i && row.count!=out->count) || (!row.count && i) ||
           (row.count && (row.kind<CPC_AUDIO || row.kind>CPC_VIDEO)) ||
           !memchr(row.alias,0,sizeof(row.alias)) || !memchr(row.name,0,sizeof(row.name)) || !memchr(row.path,0,sizeof(row.path))){e=EIO;break;}
        if(!i){out->count=row.count;out->error=row.error;out->flags=row.flags&CPC_RESTART;expected=row.count?row.count:1;}
        else if(row.error!=out->error){e=EIO;break;}
        if(row.count)out->rows[i]=row;
    }
    close(pair[0]);
    /* On malformed/truncated replies, terminate the private helper before
     * waiting. On normal replies it has already finished driver callbacks. */
    pthread_mutex_lock(&m->completion_lock);if(e)kill(pid,SIGTERM);pthread_mutex_unlock(&m->completion_lock);
    for(unsigned elapsed=0;;elapsed++){
        int status;pthread_mutex_lock(&m->completion_lock);
        int ended=waitpid(pid,&status,WNOHANG);
        if(ended==pid || (ended<0 && errno!=EINTR)){m->codec_pid=0;pthread_mutex_unlock(&m->completion_lock);break;}
        if(elapsed==500){kill(pid,SIGKILL);if(!e)e=EPIPE;}
        pthread_mutex_unlock(&m->completion_lock);poll(NULL,0,10);
    }
    if(e){out->error=(unsigned)e;out->count=0;}
}
static int codec_begin(void *ctx,const struct cpc_request *q){
    struct cp_main *m=ctx;if(m->codec_job.started)return -EBUSY;
    m->codec_request=*q;return cp_job_start(&m->codec_job,codec_work,m,notify_completion,m);
}
static int codec_poll_io(void *ctx,struct cpc_result *out){
    struct cp_main *m=ctx;if(!cp_job_ready(&m->codec_job))return 0;
    cp_job_finish(&m->codec_job);*out=m->codec_result;return 1;
}
static void codec_stop(struct cp_main *m){
    pthread_mutex_lock(&m->completion_lock);m->codec_closing=1;if(m->codec_pid>0)kill(m->codec_pid,SIGTERM);pthread_mutex_unlock(&m->completion_lock);
    cp_job_finish(&m->codec_job);
}
