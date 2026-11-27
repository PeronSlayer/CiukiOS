/* Native-to-PE command-line and child-lifetime boundary. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
#include <ciuki/spawn.h>
#include <ciuki/proc.h>
#include "../../../apps/accessories/com_bridge.h"
static int mode,kills,pumps,generic;
ciuki_pid_t ciuki_spawn(const char *program,char *const argv[],char *const env[],const struct ciuki_spawn_fd *fds,uint32_t count,uint32_t flags)
{
    assert(!strcmp(program,"/System/Win32/reconcile.exe"));assert(!fds&&!count&&flags==CIUKI_SPAWN_NEW_GROUP&&env);
    assert(!argv[2]);
    if(!generic)assert(!strcmp(argv[1],"\"C:\\System\\Win32\\reconcile.exe\" \"C:\\Documents\\a b.doc\" \"D:\\case\\input\""));
    if(generic)assert(!strcmp(argv[1],"\"C:\\System\\Win32\\reconcile.exe\" \"link\" \"C:\\Documents\\a b.doc\""));
    if(mode==1){errno=ENOENT;return -1;}
    pid_t child=fork();assert(child>=0);
    if(!child) {
        if(mode==4)for(;;)pause();
        _exit(mode==2?2:mode==3?3:0);
    }
    return child;
}
int ciuki_proc_terminate(ciuki_pid_t pid,int signal,int code)
{(void)code;kills++;return kill(pid,signal);}
static int checkpoint(void *ctx)
{assert(ctx==&mode);pumps++;return mode==4&&pumps>=3?-ECANCELED:0;}
int main(void)
{
    const char *paths[]={"/Documents/a b.doc","/mnt/d/case/input"};
    for(mode=0;mode<=4;mode++) {
        pumps=0;int result=acc_com_worker("/System/Win32/reconcile.exe",paths,2,checkpoint,&mode);
        assert(result==(mode==0?0:mode==1?-ENOENT:mode==2?-ENOSYS:mode==3?-EIO:-ECANCELED));
    }
    assert(kills==1);int status;assert(waitpid(-1,&status,WNOHANG)==-1&&errno==ECHILD);
    const char *bad[]={"/Documents/\"quoted.doc"};
    assert(acc_com_worker("/System/Win32/reconcile.exe",bad,1,NULL,NULL)==-EINVAL);
    generic=1;mode=0;const char *arguments[]={"link","/Documents/a b.doc"};
    assert(!acc_com_run("/System/Win32/reconcile.exe",arguments,2,2|ACC_COM_INTERACTIVE,NULL,NULL));
    puts("PASS COM bridge: PE command line, spaces, removable drives, missing provider, error, cancellation and reaping");
}
