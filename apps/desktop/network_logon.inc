/* fx-netgaps Round 2. The existing launcher worker downloads/publishes the
 * bounded script; the input thread launches a normal user CiukiDOS box.
 * No second command interpreter. Included once by logon_session.c.
 * SPDX-License-Identifier: MIT */
extern int ciuki_devctl(int,uint32_t,void *,uint32_t);
#include <fcntl.h>
#include <stdatomic.h>
#include "win32_adapter.h"
extern int desk_worker_spill(void (*)(void *),void *);
static struct {
    atomic_int work; /* 1 queued/running, 2 completed */
    int operation, initialized, result, notice, launching, finished, batch;
    uint32_t state, flags, pid;
    uint64_t until, next_prompt;
    char directory[260],path[260],executable[104],arguments[126],prompt[260];
    struct desktop *desktop;
} domain_job;
static int domain_call(struct ciuki_network_logon *q)
{
    int fd=open("/dev/net",O_RDONLY);if(fd<0)return -errno;
    q->version=1;q->size=sizeof(*q);
    int e=ciuki_devctl(fd,NET_LOGON_CONTROL,q,sizeof(*q)) ? -errno : 0;close(fd);return e;
}
static void domain_cleanup(void)
{
    if(domain_job.path[0]){(void)unlink(domain_job.path);domain_job.path[0]=0;}
    if(domain_job.directory[0]){(void)rmdir(domain_job.directory);domain_job.directory[0]=0;}
}
static void domain_work(void *unused)
{
    (void)unused;
    struct ciuki_network_logon q={.operation=(uint32_t)domain_job.operation};
    int e=0;
    if(q.operation==CIUKI_NETWORK_LOGON_FINISH) {
        q.error=domain_job.result;e=domain_call(&q);domain_cleanup();
    } else if(q.operation==CIUKI_NETWORK_LOGON_PROMPT) {
        e=domain_call(&q);if(!e)memcpy(domain_job.prompt,q.script,sizeof(domain_job.prompt));
    } else {
        e=domain_call(&q);if(e==-ENOENT)e=0; /* Safe Mode has no network attempt. */
        domain_job.state=q.state;domain_job.flags=q.flags;domain_job.notice=q.error;
        unsigned total=q.total;
        if(!e && total) {
            const char *extension=strrchr(q.script,'.');int batch=extension && (!strcasecmp(extension,".bat") || !strcasecmp(extension,".cmd"));
            if(!extension || (!batch && strcasecmp(extension,".exe") && strcasecmp(extension,".com")))e=-ENOEXEC;
            domain_job.batch=batch;
            int n=snprintf(domain_job.directory,sizeof(domain_job.directory),"%s/netlogon-XXXXXX",profile_temp());
            if(!e && (n<0 || (size_t)n>=sizeof(domain_job.directory)))e=-ENAMETOOLONG;
            if(!e && !mkdtemp(domain_job.directory))e=-errno;
            if(!e) {
                n=snprintf(domain_job.path,sizeof(domain_job.path),"%s/LOGON%s",domain_job.directory,batch ? ".BAT" : !strcasecmp(extension,".exe") ? ".EXE" : ".COM");
                if(n<0 || (size_t)n>=sizeof(domain_job.path))e=-ENAMETOOLONG;
            }
            int fd=e ? -1 : open(domain_job.path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0700);
            if(!e && fd<0)e=-errno;
            for(unsigned offset=0;!e && offset<total;) {
                q=(struct ciuki_network_logon){.operation=CIUKI_NETWORK_LOGON_READ,.offset=offset,.length=sizeof(q.data)};
                e=domain_call(&q);
                if(!e && (!q.length || q.length>total-offset))e=-EIO;
                unsigned written=0;
                while(!e && written<q.length) {
                    ssize_t n=write(fd,q.data+written,q.length-written);
                    if(n<=0)e=n<0 ? -errno : -EIO;else written+=(unsigned)n;
                }
                offset+=written;
            }
            if(fd>=0){if(!e && fsync(fd))e=-errno;int r=close(fd);if(!e && r)e=-errno;}
            char dos_path[104];
            if(!e)e=desk_w32_dos_path(domain_job.path,dos_path,sizeof(dos_path),0);
            if(!e) {
                snprintf(domain_job.executable,sizeof(domain_job.executable),"%s",batch ? "C:\\COMMAND.COM" : dos_path);
                n=snprintf(domain_job.arguments,sizeof(domain_job.arguments),batch ? "/C %s" : "%s",batch ? dos_path : "");
                if(n<0 || (size_t)n>=sizeof(domain_job.arguments))e=-E2BIG;
            }
            if(e)domain_cleanup();
        }
        if(e || !total)domain_job.finished=1;
    }
    domain_job.result=e;
    atomic_store_explicit(&domain_job.work,2,memory_order_release);
    if(domain_job.desktop->wake)domain_job.desktop->wake(domain_job.desktop->wake_ctx);
}
static int domain_submit(struct desktop *d,unsigned operation)
{
    domain_job.desktop=d;domain_job.operation=(int)operation;
    atomic_store(&domain_job.work,1);
    int e=desk_worker_spill(domain_work,NULL);
    if(e)atomic_store(&domain_job.work,0);
    return e;
}
void desk_logon_launched(struct desktop *d,const struct desk_launch_request *r,const char *name,int result)
{
    (void)d;(void)name;
    if(r->origin!=DESK_LAUNCH_LOGON || !domain_job.launching)return;
    domain_job.launching=0;
    if(result>0)domain_job.pid=(uint32_t)result;
    else {domain_job.result=result;domain_job.finished=1;}
}
void desk_logon_exited(struct desktop *d,uint32_t pid,int status)
{
    (void)d;if(!pid || pid!=domain_job.pid)return;
    domain_job.pid=0;domain_job.result=status ? -EIO : 0;domain_job.finished=1;
}
static void domain_poll(struct desktop *d)
{
    if(!domain_job.initialized) {
        if(!domain_submit(d,CIUKI_NETWORK_LOGON_QUERY)){domain_job.initialized=1;domain_job.until=d->now_ns+110000000000ull;}
        return;
    }
    int work=atomic_load_explicit(&domain_job.work,memory_order_acquire);
    if(work==1)return;
    if(work==2) {
        atomic_store(&domain_job.work,0);
        if(domain_job.operation==CIUKI_NETWORK_LOGON_QUERY) {
            if(domain_job.state==CIUKI_NETWORK_LOGON_PASSWORD || domain_job.state==CIUKI_NETWORK_LOGON_UNAVAILABLE)
                desk_shell_notice(d,_("Microsoft Networking"),domain_job.state==CIUKI_NETWORK_LOGON_PASSWORD ?
                    _("The domain did not validate your user name and password. You are logged on locally.") :
                    _("No domain server was available to validate your password. You are logged on locally."),1);
            else if(domain_job.notice || domain_job.result)
                desk_shell_notice(d,_("Logon script"),_("The network logon script could not be read."),1);
            if(!domain_job.finished) {
                char name[96];snprintf(name,sizeof(name),"--name=%s",_("Logon script"));   /* the CiukiDOS window title */
                const char *args[]={name,"--waited","--executable",domain_job.executable,
                    "--arguments",domain_job.arguments,"--directory","C:\\","--profile-key","@PROMPT","--shell"};
                desk_launch_origin(d,DESK_LAUNCH_LOGON,NULL);domain_job.launching=1;
                int e=desk_task_launch_args(d,"dosbox",args,(unsigned)(sizeof(args)/sizeof(*args))-(domain_job.batch ? 0u : 1u));
                if(e>0){domain_job.pid=(uint32_t)e;domain_job.launching=0;}
                if(e<0){domain_job.result=e;domain_job.finished=1;domain_job.launching=0;}
                memset(&d->launch_request,0,sizeof(d->launch_request));
            }
        } else if(domain_job.operation==CIUKI_NETWORK_LOGON_PROMPT && domain_job.prompt[0]) {
            char argument[300];snprintf(argument,sizeof(argument),"--network-password=%s",domain_job.prompt);
            (void)desk_task_launch(d,"files",argument);domain_job.prompt[0]=0;
        } else if(domain_job.operation==CIUKI_NETWORK_LOGON_FINISH) {
            if(domain_job.notice)desk_shell_notice(d,_("Logon script"),_("The network logon script could not be completed."),1);
            domain_job.finished=2;
        }
    }
    if(domain_job.finished==1) {
        domain_job.notice=domain_job.result;
        (void)domain_submit(d,CIUKI_NETWORK_LOGON_FINISH);return;
    }
    if(domain_job.finished<2 && d->now_ns>=domain_job.until) {
        if(domain_job.pid)(void)kill((pid_t)domain_job.pid,SIGTERM);
        domain_job.result=-ETIMEDOUT;domain_job.finished=1;return;
    }
    if(domain_job.finished==2 && d->now_ns>=domain_job.next_prompt) {
        domain_job.next_prompt=d->now_ns+1000000000ull;(void)domain_submit(d,CIUKI_NETWORK_LOGON_PROMPT);
    }
}

int desk_logon_programs_ready(void)
{
    if(!domain_job.initialized)return 0;
    if(domain_job.operation==CIUKI_NETWORK_LOGON_QUERY && atomic_load_explicit(&domain_job.work,memory_order_acquire)==1)return 0;
    return !(domain_job.flags&CIUKI_NETWORK_LOGON_SYNC) || domain_job.finished==2;
}
