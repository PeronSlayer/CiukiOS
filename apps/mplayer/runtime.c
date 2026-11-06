/* A sleeping command queue; all IPC and process waits stay off the UI thread.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#include "runtime.h"
#include <ciuki/channel.h>
#include <ciuki/spawn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#define MP_QUEUE 8
struct mp_runtime {
    pthread_t thread;pthread_mutex_t lock;pthread_cond_t changed;
    struct mp_request queue[MP_QUEUE];unsigned head,count;
    struct mp_reply reply;int published,closing,fd,pid;
    void (*wake)(void *);void *ctx;
};
static int start_broker(struct mp_runtime *r)
{
    int pair[2];if(ciuki_channel_pair(pair))return -errno;
    struct ciuki_spawn_fd map={pair[1],3};
    char *argv[]={"C:\\System\\Win32\\mplayer.exe",NULL};
    extern char **environ;
    int pid=ciuki_spawn("/System/Win32/mplayer.exe",argv,environ,&map,1,0);
    int e=errno;close(pair[1]);if(pid<0){close(pair[0]);return -e;}
    pthread_mutex_lock(&r->lock);
    r->fd=pair[0];r->pid=pid;int closing=r->closing;
    pthread_mutex_unlock(&r->lock);
    if(closing)kill(pid,SIGTERM);
    return 0;
}
static void *worker(void *ctx)
{
    struct mp_runtime *r=ctx;int error=start_broker(r);
    for(;;){
        pthread_mutex_lock(&r->lock);
        while(!r->closing && !r->count)pthread_cond_wait(&r->changed,&r->lock);
        if(r->closing){pthread_mutex_unlock(&r->lock);break;}
        struct mp_request q=r->queue[r->head];r->head=(r->head+1)%MP_QUEUE;r->count--;
        pthread_mutex_unlock(&r->lock);
        struct mp_reply reply={.version=1,.serial=q.serial,.error=error?(uint32_t)-error:0};
        if(!error){
            struct ciuki_message m={.length=sizeof(q)};memcpy(m.data,&q,sizeof(q));
            int n=ciuki_channel_send(r->fd,&m,0);
            if(n>=0)n=ciuki_channel_recv(r->fd,&m,0);
            if(n!=1 || m.length!=sizeof(reply) || m.fd_count || m.sender_pid!=(uint32_t)r->pid)error=-EPIPE;
            else {
                memcpy(&reply,m.data,sizeof(reply));
                if(reply.version!=1 || reply.serial!=q.serial || reply.kind>MP_CD || reply.mode>MP_PAUSED || reply.old_closed>1 || (q.operation!=MP_OPEN && reply.old_closed))error=-EIO;
            }
            if(error){reply.error=(uint32_t)-error;reply.old_closed=0;}
        }
        pthread_mutex_lock(&r->lock);
        /* Do not overwrite a result the UI has not consumed. */
        while(r->published && !r->closing)pthread_cond_wait(&r->changed,&r->lock);
        r->reply=reply;r->published=1;r->wake(r->ctx);
        pthread_mutex_unlock(&r->lock);
    }
    if(r->fd>=0)close(r->fd);
    if(r->pid>0){int status;while(waitpid(r->pid,&status,0)<0 && errno==EINTR){} }
    return NULL;
}
struct mp_runtime *mp_runtime_start(void (*wake)(void *),void *ctx)
{
    struct mp_runtime *r=calloc(1,sizeof(*r));if(!r)return NULL;
    r->fd=-1;r->wake=wake;r->ctx=ctx;
    int e=pthread_mutex_init(&r->lock,0);if(e){free(r);errno=e;return NULL;}
    e=pthread_cond_init(&r->changed,0);if(e){pthread_mutex_destroy(&r->lock);free(r);errno=e;return NULL;}
    e=pthread_create(&r->thread,0,worker,r);
    if(e){pthread_cond_destroy(&r->changed);pthread_mutex_destroy(&r->lock);free(r);errno=e;return NULL;}
    return r;
}
int mp_runtime_send(struct mp_runtime *r,const struct mp_request *q)
{
    pthread_mutex_lock(&r->lock);int e=r->closing?-ECANCELED:r->count==MP_QUEUE?-EBUSY:0;
    if(!e){r->queue[(r->head+r->count++)%MP_QUEUE]=*q;pthread_cond_signal(&r->changed);}
    pthread_mutex_unlock(&r->lock);return e;
}
int mp_runtime_read(struct mp_runtime *r,struct mp_reply *reply)
{
    pthread_mutex_lock(&r->lock);int ready=r->published;
    if(ready){*reply=r->reply;r->published=0;pthread_cond_signal(&r->changed);}
    pthread_mutex_unlock(&r->lock);return ready;
}
void mp_runtime_destroy(struct mp_runtime *r)
{
    if(!r)return;
    pthread_mutex_lock(&r->lock);r->closing=1;int pid=r->pid;pthread_cond_signal(&r->changed);pthread_mutex_unlock(&r->lock);
    /* Channel close wakes the broker; kill also breaks an in-flight IPC wait.
     * The child is private to this player and never owns user documents. */
    if(pid>0)kill(pid,SIGTERM);
    pthread_join(r->thread,0);pthread_cond_destroy(&r->changed);pthread_mutex_destroy(&r->lock);free(r);
}
