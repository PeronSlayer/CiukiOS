/* Drive the real desktop worker/launch boundary without a guest.
 * SPDX-License-Identifier: MIT */
#include "../desktop/replay_base.h"
#include "../../../apps/desktop/desktop.h"
#include "../../../apps/desktop/shell.h"
#include "../../../apps/desktop/l10n.h"   /* network_logon.inc marks its notices with _() (as logon_session.c includes it) */
#include <assert.h>
#include <stdarg.h>
#include <stdatomic.h>
static char temp_directory[260];
static const char *test_profile_temp(void) {return temp_directory;}
static unsigned validation=1,policy,script_bytes=8,finishes,launches,prompts,notices;
static int finish_error,missing_job;
static void (*pending_work)(void *);static void *pending_arg;
static int test_open(const char *path,int flags,...)
{
    if(!strcmp(path,"/dev/net"))return 9999;
    mode_t mode=0;if(flags&O_CREAT){va_list a;va_start(a,flags);mode=(mode_t)va_arg(a,int);va_end(a);}
    return open(path,flags,mode);
}
static int test_close(int fd) {return fd==9999 ? 0 : close(fd);}
#define profile_temp test_profile_temp
#define open test_open
#define close test_close
#include "../../../apps/desktop/network_logon.inc"
#undef profile_temp
#undef open
#undef close
int ciuki_devctl(int fd,uint32_t op,void *record,uint32_t size)
{
    assert(fd==9999 && op==NET_LOGON_CONTROL && size==sizeof(struct ciuki_network_logon));
    struct ciuki_network_logon *q=record;assert(q->version==1 && q->size==size);
    if(missing_job){errno=ENOENT;return -1;}
    switch(q->operation) {
    case CIUKI_NETWORK_LOGON_QUERY:q->state=validation;q->flags=policy;q->total=script_bytes;strcpy(q->script,"\\\\Pdc\\NETLOGON\\alice.bat");break;
    case CIUKI_NETWORK_LOGON_READ:assert(!q->offset && q->length>=8);memcpy(q->data,"@echo OK",8);q->length=8;break;
    case CIUKI_NETWORK_LOGON_FINISH:finishes++;finish_error=q->error;break;
    case CIUKI_NETWORK_LOGON_PROMPT:if(!prompts++){strcpy(q->script,"\\\\Target\\share");}break;
    default:assert(0);
    }
    return 0;
}
int desk_worker_spill(void (*run)(void *),void *arg)
{assert(!pending_work);pending_work=run;pending_arg=arg;return 0;}
static void work(void)
{assert(pending_work);void (*run)(void *)=pending_work;pending_work=NULL;run(pending_arg);}
int desk_w32_dos_path(const char *path,char *out,size_t cap,int directory)
{
    assert(!directory && strstr(path,"/netlogon-") && strstr(path,"/LOGON.BAT"));
    int fd=open(path,O_RDONLY);assert(fd>=0);char bytes[9]={0};assert(read(fd,bytes,8)==8 && !strcmp(bytes,"@echo OK"));close(fd);
    assert(cap>22);strcpy(out,"C:\\TEMP\\NETLOG~1\\LOGON.BAT");return 0;
}
void desk_launch_origin(struct desktop *d,unsigned origin,const char *label)
{(void)label;memset(&d->launch_request,0,sizeof(d->launch_request));d->launch_request.origin=origin;}
int desk_task_launch_args(struct desktop *d,const char *name,const char *const *args,unsigned count)
{
    assert(!strcmp(name,"dosbox") && count==11 && d->launch_request.origin==DESK_LAUNCH_LOGON);
    assert(!strcmp(args[0],"--name=Logon script") && !strcmp(args[1],"--waited") && !strcmp(args[3],"C:\\COMMAND.COM"));
    assert(!strcmp(args[5],"/C C:\\TEMP\\NETLOG~1\\LOGON.BAT") && !strcmp(args[10],"--shell"));launches++;
    return 0; /* production asynchronous launch: completion arrives later */
}
int desk_task_launch(struct desktop *d,const char *name,const char *argument)
{(void)d;assert(!strcmp(name,"files") && !strcmp(argument,"--network-password=\\\\Target\\share"));return 101;}
void desk_shell_notice(struct desktop *d,const char *title,const char *text,int error)
{(void)d;(void)title;(void)error;assert(!strstr(text,"UnifiedSecret"));notices++;}
static void scenario(struct desktop *d,unsigned flags)
{
    memset(&domain_job,0,sizeof(domain_job));policy=flags;validation=1;script_bytes=8;
    pending_work=NULL;finishes=launches=prompts=notices=0;finish_error=0;d->now_ns=100;
    assert(!desk_logon_programs_ready());domain_poll(d);assert(pending_work && !launches);work();domain_poll(d);
    assert(launches==1 && domain_job.launching && !domain_job.pid);
    assert(desk_logon_programs_ready()==!(flags&CIUKI_NETWORK_LOGON_SYNC));
    struct desk_launch_request request={.origin=DESK_LAUNCH_LOGON};desk_logon_launched(d,&request,"dosbox",44);
    assert(domain_job.pid==44 && !domain_job.launching);desk_logon_exited(d,43,0);assert(!domain_job.finished);
    desk_logon_exited(d,44,0);domain_poll(d);assert(pending_work);work();assert(finishes==1 && !finish_error);
    domain_poll(d);assert(domain_job.finished==2 && desk_logon_programs_ready() && !domain_job.path[0] && !domain_job.directory[0]);
    /* Prompt consumed from the actual target, then handed to the existing
     * masked Files resource dialog (its toolkit is covered separately). */
    assert(pending_work);work();domain_poll(d);assert(prompts==1);
}
int main(int argc,char **argv)
{
    assert(argc==2 && strlen(argv[1])<sizeof(temp_directory));strcpy(temp_directory,argv[1]);
    struct desktop *d=calloc(1,sizeof(*d));assert(d);scenario(d,1);scenario(d,9);
    memset(&domain_job,0,sizeof(domain_job));pending_work=NULL;script_bytes=0;validation=CIUKI_NETWORK_LOGON_UNAVAILABLE;
    domain_poll(d);work();domain_poll(d);assert(notices && !domain_job.launching);work();domain_poll(d);
    if(pending_work)work();
    memset(&domain_job,0,sizeof(domain_job));pending_work=NULL;missing_job=1;notices=0;
    domain_poll(d);work();domain_poll(d);work();domain_poll(d);assert(!notices && domain_job.finished==2);
    if(pending_work)work();
    free(d);puts("PASS desktop NETLOGON: worker-owned bounded copy, ordinary CiukiDOS COMMAND.COM /C launch, async/sync startup, matching child completion, cleanup and target-specific password dialog dispatch");return 0;
}
