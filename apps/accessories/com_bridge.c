/* Existing PE spawn, wait and cancellation services; no new syscall ABI.
 * SPDX-License-Identifier: MIT */
#include "com_bridge.h"
#include <sys/wait.h>
#include <signal.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ciuki/spawn.h>
#include <ciuki/proc.h>
extern char **environ;
static int windows_path(const char *in,char *out,size_t cap)
{
    if(!in || in[0]!='/')return -EINVAL;
    char drive='C';const char *rest=in;
    if(!strncmp(in,"/mnt/",5) && in[5]>='a' && in[5]<='z' && in[6]=='/') {drive=(char)(in[5]-'a'+'A');rest=in+6;}
    size_t n=strlen(rest);if(n+3>cap)return -ENAMETOOLONG;
    if(strchr(rest,'"') || strchr(rest,'\\'))return -EINVAL;
    out[0]=drive;out[1]=':';
    for(size_t i=0;i<=n;i++)out[i+2]=rest[i]=='/'?'\\':rest[i];
    return 0;
}
int acc_com_run(const char *program,const char *const *paths,unsigned count,unsigned path_mask,
                   int (*checkpoint)(void *),void *ctx)
{
    if(!program || !paths || !count || count>8)return -EINVAL;
    /* PE spawn's established argc==2 convention carries a full Windows
     * command line. Never pass a native argument vector as that raw line. */
    char *command=malloc((count+1)*2052u);if(!command)return -ENOMEM;
    char *argv[]={(char*)program,command,NULL};int e=0,pid=-1,status=0,finished=0;size_t at=0;
    for(unsigned i=0;!e && i<=count;i++) {
        char path[1024];const char *value=i?paths[i-1]:program;
        if(!i || (path_mask&(1u<<(i-1))))e=windows_path(value,path,sizeof(path));
        else if(!value || strlen(value)>=sizeof(path) || strchr(value,'"') || strchr(value,'\\'))e=-EINVAL;
        else strcpy(path,value);
        if(e)break;
        if(i)command[at++]=' ';command[at++]='"';
        for(size_t j=0;path[j];j++) {
            if(path[j]=='\\' && !path[j+1])command[at++]='\\';
            command[at++]=path[j];
        }
        command[at++]='"';command[at]=0;
    }
    if(!e && checkpoint)e=checkpoint(ctx);
    if(!e) {pid=ciuki_spawn(program,argv,environ,NULL,0,CIUKI_SPAWN_NEW_GROUP);if(pid<0)e=-errno;}
    struct timespec begin,now;
    if(!e && clock_gettime(CLOCK_MONOTONIC,&begin))e=-errno;
    while(!e && !finished) {
        int r=waitpid(pid,&status,WNOHANG);
        if(r==pid){finished=1;break;}
        if(r<0 && errno!=EINTR){e=-errno;break;}
        if(checkpoint)e=checkpoint(ctx);
        if(!e && clock_gettime(CLOCK_MONOTONIC,&now))e=-errno;
        if(!e && !(path_mask&ACC_COM_INTERACTIVE) && (now.tv_sec-begin.tv_sec>=120))e=-ETIMEDOUT;
        if(!e){struct timespec pause={.tv_sec=0,.tv_nsec=10000000};nanosleep(&pause,NULL);}
    }
    if(pid>=0 && !finished) {
        (void)ciuki_proc_terminate(pid,SIGKILL,-1);
        while(waitpid(pid,&status,0)<0 && errno==EINTR) {}
    }
    if(!e) {
        if(!WIFEXITED(status))e=-EIO;
        else if(WEXITSTATUS(status)==2)e=-ENOSYS;
        else if(WEXITSTATUS(status)==4)e=-ECANCELED;
        else if(WEXITSTATUS(status))e=-EIO;
    }
    free(command);return e;
}
int acc_com_worker(const char *program,const char *const *paths,unsigned count,
                   int (*checkpoint)(void *),void *ctx)
{return acc_com_run(program,paths,count,255u,checkpoint,ctx);}
