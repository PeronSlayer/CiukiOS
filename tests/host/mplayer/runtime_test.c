#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#include <pthread.h>
#include "../../../apps/mplayer/runtime.h"
#include <ciuki/channel.h>
#include <ciuki/spawn.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static unsigned wakes,sends,kills,closes;
static struct mp_request request;
static int dying,recv_wait,forged,invalid_reply;
int ciuki_channel_pair(int pair[2]){pair[0]=71;pair[1]=72;return 0;}
ciuki_pid_t ciuki_spawn(const char *path,char *const argv[],char *const env[],const struct ciuki_spawn_fd *map,uint32_t n,uint32_t flags)
{
    (void)argv;(void)env;assert(!strcmp(path,"/System/Win32/mplayer.exe"));assert(n==1 && map->source==72 && map->target==3 && !flags);return 42;
}
int ciuki_channel_send(int fd,const struct ciuki_message *m,uint32_t flags)
{assert(fd==71 && !flags && m->length==256);memcpy(&request,m->data,sizeof(request));sends++;return 0;}
int ciuki_channel_recv(int fd,struct ciuki_message *m,uint32_t flags)
{
    assert(fd==71 && !flags);pthread_mutex_lock(&lock);
    if(recv_wait){recv_wait=2;pthread_cond_broadcast(&changed);while(!dying)pthread_cond_wait(&changed,&lock);pthread_mutex_unlock(&lock);return 0;}
    *m=(struct ciuki_message){.length=sizeof(struct mp_reply),.sender_pid=forged?66:42};
    struct mp_reply r={.version=invalid_reply==2?2u:1u,.serial=request.serial+(invalid_reply==1),.kind=invalid_reply==3?MP_CD+1:MP_MIDI,.old_closed=invalid_reply==4?2u:(forged || invalid_reply)?1u:0u};memcpy(m->data,&r,sizeof(r));
    pthread_mutex_unlock(&lock);return 1;
}
int mp_close(int fd){assert(fd==71 || fd==72);closes++;return 0;}
int mp_kill(pid_t pid,int sig){assert(pid==42 && sig==SIGTERM);pthread_mutex_lock(&lock);kills++;dying=1;pthread_cond_broadcast(&changed);pthread_mutex_unlock(&lock);return 0;}
pid_t mp_waitpid(pid_t pid,int *status,int flags){assert(pid==42 && !flags);*status=0;return pid;}
static void wake(void *ctx){(void)ctx;pthread_mutex_lock(&lock);wakes++;pthread_cond_broadcast(&changed);pthread_mutex_unlock(&lock);}
static void result(struct mp_runtime *r,struct mp_reply *out)
{
    pthread_mutex_lock(&lock);while(!wakes)pthread_cond_wait(&changed,&lock);wakes--;pthread_mutex_unlock(&lock);
    assert(mp_runtime_read(r,out)==1);
}
int main(void)
{
    setbuf(stdout,NULL);
    setbuf(stdout,NULL);struct mp_runtime *r=mp_runtime_start(wake,0);assert(r);
    struct mp_request q={.version=1,.serial=9,.operation=MP_STATUS};struct mp_reply reply;
    assert(!mp_runtime_send(r,&q));result(r,&reply);assert(reply.serial==9 && !reply.error && sends==1);
    assert(!mp_runtime_read(r,&reply));
    /* No worker polling: an empty queue leaves send count unchanged. */
    struct timespec pause={0,20000000};nanosleep(&pause,0);assert(sends==1);
    forged=1;q.serial++;assert(!mp_runtime_send(r,&q));result(r,&reply);assert(reply.error==EPIPE && !reply.old_closed);
    mp_runtime_destroy(r);assert(kills==1 && closes==2);
    forged=0;dying=0;recv_wait=1;r=mp_runtime_start(wake,0);assert(r);
    assert(!mp_runtime_send(r,&q));pthread_mutex_lock(&lock);while(recv_wait!=2)pthread_cond_wait(&changed,&lock);pthread_mutex_unlock(&lock);
    mp_runtime_destroy(r);assert(kills==2 && closes==4);
    /* A correctly sourced malformed reply cannot certify old-owner release. */
    forged=recv_wait=0;q.operation=MP_OPEN;q.kind=MP_WAVE;strcpy(q.path,"/embedded");
    for(invalid_reply=1;invalid_reply<=4;invalid_reply++){
        pthread_mutex_lock(&lock);dying=0;wakes=0;pthread_mutex_unlock(&lock);
        r=mp_runtime_start(wake,0);assert(r);q.serial++;assert(!mp_runtime_send(r,&q));result(r,&reply);
        assert(reply.error==EIO && !reply.old_closed);mp_runtime_destroy(r);
    }
    puts("PASS sleeping broker queue, sender validation and close during blocked IPC");
}
