/* Production native fd/path/syscall/source runtime, with an authored provider.
 * Authored inert binary fixture, no H1 adapter or image build. SPDX-License-Identifier: MIT */
#include <unistd.h>
/* The hosted libc exposes these as self-referencing enum macros; keep
 * its enum declarations before the native ABI's numeric query constants. */
#if !defined(__i386__)
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#endif
#define FD_TABLE_STACK_TEST
/* Keep the process model's scheduler separate from the printer wait probe. */
#define task_sleep_ms pointprint_fixture_sleep_ms
#include "../proc/files_test.c"
#undef task_sleep_ms
#include "../../../src/kernel/fs/network_runtime.h"
#include "../../../src/kernel/fs/network_native.h"
#include "../../../apps/libprint/pointprint.h"
#include "../../../apps/libprint/pointprint_native.h"
#include "../../../apps/libprint/pointprint_stage.h"
#include "../../../apps/libprint/pointprint_inf.h"
#include "../../../apps/libprint/pointprint_package.h"
#include "../../../apps/libprint/pointprint_store.h"
#include "../../../apps/libprint/pointprint_connect.h"
#include <fcntl.h>
#include <sys/stat.h>

static uint32_t source_clock=100;
static unsigned source_pauses;
void task_sleep_ms(uint32_t ms) {CHECK(ms==1);source_pauses++;}
uint32_t fs_host_clock_ms(void) { return source_clock; }
int network_identity(const struct security_subject *s,struct np_identity *out)
{
    if(!s || !security_subject_live(s))return -EACCES;
    const struct ciuki_credential *c=security_subject_credential(s);
    if(!c || !c->session_id)return -EACCES;
    *out=(struct np_identity){c->uid,c->session_id};return 0;
}
int network_session_restore(struct vfs *v,const struct security_subject *s)
{
    (void)v;(void)s;
    const struct vfs_request *request=fs_request_current();
    CHECK(request && request->pause);
    unsigned before=source_pauses;
    request->pause(request->arg);
    CHECK(source_pauses==before+1);
    return 0;
}
static unsigned source_connections,source_disconnects,source_opens,source_closes,source_snapshots,source_reads;
static int source_fault;
static bool source_revoke;
static unsigned source_inf_opens;
static bool source_media,source_media_layout;
static bool source_media_cab;
static unsigned char *source_cab_bytes;
static unsigned source_cab_size;
static bool source_binary;
static unsigned char *source_binary_bytes;
static unsigned source_binary_size;
static struct pp_stage *source_package_stage;
static unsigned source_package_polls,source_package_stop;
static const char source_inf[]=
    "[Version]\nSignature=\"$Chicago$\"\nClass=Printer\n"
    "[Manufacturer]\nAuthored=Models\n[Models]\n\"Authored Printer\"=Install\n"
    "[Install]\nDriverFile=AUTHORED.DRV\nDataFile=AUTHORED.DRV\nConfigFile=AUTHORED.DRV\nCopyFiles=Files\nAddReg=Settings\n"
    "[Settings]\nHKR,Options,Count,0x10001,7\nHKR,Options,Label,,Authored\n"
    "[Files]\nAUTHORED.DRV,SOURCE.DLL\n[DestinationDirs]\nDefaultDestDir=11\n"
    "[SourceDisksFiles]\nSOURCE.DLL=1,,6\n[SourceDisksNames]\n1=Authored,,,disk\n;Authored\n";
static const char source_inf_layout[]=
    "[Version]\nSignature=\"$Chicago$\"\nClass=Printer\nLayoutFile=layout.inf\n"
    "[Manufacturer]\nAuthored=Models\n[Models]\n\"Authored Printer\"=Install\n"
    "[Install]\nDriverFile=AUTHORED.DRV\nDataFile=AUTHORED.DRV\nConfigFile=AUTHORED.DRV\nCopyFiles=Files\nAddReg=Settings\n"
    "[Settings]\nHKR,Options,Count,0x10001,7\nHKR,Options,Label,,Authored\n"
    "[Files]\nAUTHORED.DRV,SOURCE.DLL\n[DestinationDirs]\nDefaultDestDir=11\n";
static const char source_inf_cab[]=
    "[Version]\nSignature=\"$Chicago$\"\nClass=Printer\n"
    "[Manufacturer]\nAuthored=Models\n[Models]\n\"Authored Printer\"=Install\n"
    "[Install]\nDriverFile=AUTHORED.DRV\nDataFile=AUTHORED.DRV\nConfigFile=AUTHORED.DRV\nCopyFiles=Files\nAddReg=Settings\n"
    "[Settings]\nHKR,Options,Count,0x10001,7\nHKR,Options,Label,,Authored\n"
    "[Files]\nAUTHORED.DRV,SOURCE.DLL\n[DestinationDirs]\nDefaultDestDir=11\n"
    "[SourceDisksFiles]\nSOURCE.DLL=1,drivers\n[SourceDisksNames]\n1=Authored,drivers.cab,,disk\n";
static const char source_layout[]="[SourceDisksFiles]\nSOURCE.DLL=1,,6\n[SourceDisksNames]\n1=Authored,,,disk\n";
static const unsigned char source_szdd[]={
    'S','Z','D','D',0x88,0xf0,0x27,0x33,'A','l',6,0,0,0,0x3f,'D','R','I','V','E','R'};
static const void *source_payload(uint32_t fid,unsigned *n)
{
    if(fid==38) {if(source_media_cab) {*n=sizeof(source_inf_cab)-1;return source_inf_cab;}
        if(source_media_layout) {*n=sizeof(source_inf_layout)-1;return source_inf_layout;}
        *n=sizeof(source_inf)-1;return source_inf;}
    if(fid==39) {*n=sizeof(source_layout)-1;return source_layout;}
    if(fid==40) {*n=sizeof(source_szdd);return source_szdd;}
    if(fid==41) {*n=source_cab_size;return source_cab_bytes;}
    CHECK(fid==37);
    if(source_binary) {*n=source_binary_size;return source_binary_bytes;}
    *n=6;return "DRIVER";
}

struct source_connection {unsigned number;bool mapping,ipc;};
static int source_accept(const char *p) {return p[0]=='\\' && p[1]=='\\';}
static void source_unlocked(void) {CHECK(!pthread_mutex_trylock(&vfs.lock));CHECK(!pthread_mutex_unlock(&vfs.lock));}
static int source_connect(void *unused,const struct np_mapping *m,const char *password,void **out)
{
    (void)unused;source_unlocked();
    bool ipc=!strcmp(m->target,"\\\\server\\IPC$");
    bool backup=!strcmp(m->target,"\\\\backup\\print$");
    CHECK(!m->flags && (ipc || backup || !strcmp(m->target,"\\\\server\\print$")));
    CHECK(!strcmp(m->user,backup ? "backup-user" : "first") && !strcmp(password,backup ? "backup-secret" : "source-secret"));
    if(source_fault==1)return -EACCES;
    struct source_connection *c=calloc(1,sizeof(*c));CHECK(c);
    c->number=++source_connections;c->mapping=m->letter!=0;c->ipc=ipc;*out=c;return 0;
}
static void source_disconnect(void *v)
{source_unlocked();CHECK(v);source_disconnects++;free(v);}
static int source_stat(void *v,const char *path,struct np_info *out)
{
    struct source_connection *c=v;source_unlocked();CHECK(c->mapping && !strcmp(path,"\\"));
    *out=(struct np_info){.attributes=16};return 0;
}
static int source_list(void *v,const char *p,np_emit emit,void *arg)
{(void)v;(void)p;(void)emit;(void)arg;CHECK(false);return -EIO;}
static int source_open(void *v,const char *path,unsigned flags,uint32_t *fid,struct np_info *out)
{
    struct source_connection *c=v;source_unlocked();CHECK(!c->mapping);
    unsigned file=37;
    if(source_media) {
        if(!strcmp(path,"\\win40\\0\\layout.inf")) {CHECK(source_media_layout);file=39;}
        else if(!strcmp(path,"\\win40\\0\\printer.inf")) {file=38;source_inf_opens++;}
        else if(source_media_cab && (!strcmp(path,"\\win40\\0\\disk\\drivers\\source.dll") ||
                                   !strcmp(path,"\\win40\\0\\disk\\drivers\\source.dl_")))return -ENOENT;
        else if(source_media_cab && !strcmp(path,"\\win40\\0\\disk\\drivers.cab"))file=41;
        else if(!strcmp(path,"\\win40\\0\\disk\\source.dll"))return -ENOENT;
        else {CHECK(!strcmp(path,"\\win40\\0\\disk\\source.dl_"));file=40;}
    } else CHECK(!strcmp(path,"\\win40\\0\\authored.drv"));
    CHECK(flags==(O_RDONLY|NP_OPEN_SHARE_VALID|(1u<<NP_OPEN_SHARE_SHIFT)));
    if(source_fault==2)return -ENOENT;
    *fid=file;source_opens++;*out=(struct np_info){.size=1,.attributes=32};return 0;
}
static int source_close(void *v,uint32_t fid)
{source_unlocked();CHECK(v && fid>=37 && fid<=41);source_closes++;return source_fault==3 ? -EACCES : 0;}
static int source_io(void *v,uint32_t fid,uint64_t off,void *p,unsigned n,bool write)
{
    source_unlocked();CHECK(v && fid>=37 && fid<=41 && !write);source_reads++;
    if(source_fault==4)return -ETIMEDOUT;
    if(source_fault==5)source_clock+=20000;
    if(source_fault==6)client->subject->live=false;
    if(source_fault==12)client_thread->interrupted=true;
    unsigned bytes;const unsigned char *data=source_payload(fid,&bytes);
    if(off>=bytes)return 0;if(n>bytes-off)n=bytes-(unsigned)off;memcpy(p,data+off,n);
    if(fid==38 && (source_fault==14 || (source_fault==15 && source_inf_opens>=2))) {
        unsigned pos=bytes-2;if(off<=pos && pos<off+n)((unsigned char *)p)[pos-off]='X';
    }
    if(fid==38 && (source_fault==16 || (source_fault==17 && source_inf_opens>=2))) {
        const char *value=strstr((const char *)data,"0x10001,7");CHECK(value);
        unsigned pos=(unsigned)(value-(const char *)data)+8;
        if(off<=pos && pos<off+n)((unsigned char *)p)[pos-off]='8';
    }
    return (int)n;
}
static int source_flush(void *v,uint32_t fid) {(void)v;(void)fid;CHECK(false);return -EIO;}
static int source_truncate(void *v,uint32_t fid,uint64_t bytes) {(void)bytes;return source_flush(v,fid);}
static int source_mutate(void *v,unsigned op,const char *a,const char *b,const struct np_info *i)
{(void)v;(void)op;(void)a;(void)b;(void)i;CHECK(false);return -EIO;}
static int source_lock(void *v,uint32_t f,uint64_t a,uint64_t b,bool x,bool u)
{(void)a;(void)b;(void)x;(void)u;return source_flush(v,f);}
static int source_snapshot(void *v,uint32_t fid,struct np_snapshot *out)
{
    source_unlocked();CHECK(v && fid>=37 && fid<=41);source_snapshots++;
    if(source_fault==7)return -EOPNOTSUPP;
    if(source_fault==8)return -EPROTO;
    if(source_revoke)client->subject->live=false;
    unsigned bytes;source_payload(fid,&bytes);
    *out=(struct np_snapshot){.bytes=bytes,.last_write=UINT64_C(0x123456789abcdef0),.attributes=32};
    if(source_fault==9)out->attributes=16;
    if(source_fault==10)out->bytes=PP_FILE_BYTES+1;
    return 0;
}
static const struct np_ops source_ops={"authored",source_accept,source_connect,source_disconnect,source_stat,source_list,
    source_open,source_close,source_io,source_flush,source_truncate,source_mutate,source_lock,NULL,NULL};
static int source_discover(void *v,const char *queue,unsigned kind,struct pp_metadata *m)
{
    struct source_connection *c=v;source_unlocked();CHECK(c->ipc && !strcmp(queue,"LASER") && kind==1);
    m->peer=PP_NT;strcpy(m->model,"Authored Printer");strcpy(m->environment,PP_ENVIRONMENT);
    if(source_fault==13)return PP_MODEL_ONLY;
    strcpy(m->source,"\\\\server\\print$\\win40\\0");strcpy(m->driver,"authored.drv");
    strcpy(m->data,"authored.drv");strcpy(m->config,"authored.drv");strcpy(m->datatype,"RAW");
    m->count=1;strcpy(m->files[0].name,"authored.drv");return 0;
}
static int source_native_control(void *unused,unsigned op,void *record,unsigned bytes)
{
    (void)unused;
    if(op==NET_PRINT_DISCOVER) {CHECK(bytes==sizeof(struct ciuki_print_discovery));return network_print_control(&vfs,client->subject,record);}
    CHECK(op==NET_PRINT_SOURCE && bytes==sizeof(struct ciuki_print_source));return network_print_source_control(client,&vfs,record);
}
static int source_native_close(void *unused,int fd) {(void)unused;return file_close(client,fd);}
static uint64_t source_native_now(void *unused) {(void)unused;return source_clock;}
static uint64_t source_parent_now(void *unused) {(void)unused;return (uint64_t)source_clock*1000u;}
static int source_native_poll(void *unused)
{
    (void)unused;
    if(source_package_stage && source_package_stage->sealed && ++source_package_polls>=source_package_stop)
        return -ECANCELED;
    return client->subject->live ? 0 : -EACCES;
}
struct connect_fixture { struct pp_connect *connect; unsigned calls, ticks, probes; int error, cancel, positive, clock; };
static uint64_t connect_now(void *v)
{
    struct connect_fixture *f=v;f->ticks++;
    if(f->clock==1)return UINT64_MAX;
    if(f->clock==2)return 1000-f->ticks;
    if(f->clock==3)return f->ticks>1 ? 1000+PP_WORK_MS : 1000;
    return source_native_now(NULL);
}
static int connect_poll(void *v)
{ struct connect_fixture *f=v;return f->positive ? 1 : source_native_poll(NULL); }
static int connect_control(void *v,unsigned op,void *record,unsigned bytes)
{
    struct connect_fixture *f=v;
    if(op==NET_PROVIDER_CONTROL && bytes==sizeof(struct ciuki_network_mapping) &&
       ((struct ciuki_network_mapping *)record)->operation==CIUKI_NETWORK_SECURITY){
        /* The negotiate-only security probe made when the password prompt is entered. */
        struct ciuki_network_mapping *q=record;
        CHECK(!strcmp(q->target,"\\\\server\\LASER") && !q->user[0] && !q->password[0] && !q->index);
        f->probes++;q->index=1;return 0;
    }
    f->calls++;
    if(f->cancel)pp_connect_cancel(f->connect);
    if(op==NET_PRINT_DISCOVER){
        struct ciuki_print_discovery *q=record;
        if(q->kind==CIUKI_PRINT_DISCOVERY_NT && f->error)return f->error;
        if(q->kind==CIUKI_PRINT_DISCOVERY_WIN98){
            /* Authored result to isolate AUTO selection, separate from the
             * suite's actual RAP byte peer and native descriptor provider. */
            q->result=CIUKI_PRINT_DISCOVERY_FILES;q->count=1;
            strcpy(q->model,"Authored Printer");strcpy(q->environment,PP_ENVIRONMENT);
            strcpy(q->source,"\\\\server\\PRINTER$");strcpy(q->driver,"authored.drv");
            strcpy(q->config,"authored.drv");strcpy(q->data,"authored.drv");
            strcpy(q->datatype,"RAW");strcpy(q->files[0],"authored.drv");return 0;
        }
    }
    return source_native_control(NULL,op,record,bytes);
}
static void connect_cases(const struct pp_native_ops *native,struct pp_stage *stage)
{
    struct pp_connect *c=NULL;struct pp_connect_view *view=calloc(1,sizeof(*view));CHECK(view);
    struct pp_package *package=NULL;struct pp_binary_info info;
    const char *bad[]={"", "\\", "server\\LASER", "\\\\server", "\\\\server\\", "\\\\.\\LASER",
        "\\\\server\\..", "\\\\server\\LASER\\other", "\\\\server\\LA%SER", "\\\\ser/ver\\LASER"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++){
        c=(void *)1;CHECK(pp_connect_open(bad[i],PP_CONNECT_AUTO,native,&c)==-EINVAL && !c);
    }
    CHECK(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,native,&c));
    CHECK(!pp_connect_view(c,view) && view->state==PP_CONNECT_SELECTED && !view->ticket);
    CHECK(pp_connect_copy(c,0,stage)==-ESTALE);
    CHECK(!pp_connect_discover(c));CHECK(!pp_connect_view(c,view));uint64_t ticket=view->ticket;
    CHECK(view->state==PP_CONNECT_CONFIRM && !strcmp(view->metadata.model,"Authored Printer"));
    CHECK(pp_connect_copy(c,ticket,stage)==-EINVAL);
    CHECK(pp_connect_confirm(c,ticket+1,1)==-ESTALE);
    CHECK(pp_connect_confirm(c,ticket,2)==-EINVAL);
    CHECK(!pp_connect_confirm(c,ticket,1));
    CHECK(pp_connect_confirm(c,ticket,1)==-EINVAL);
    CHECK(!pp_connect_copy(c,ticket,stage) && !stage->owned);
    CHECK(!pp_connect_view(c,view) && view->state==PP_CONNECT_PACKAGE);
    CHECK(pp_connect_package(c,ticket+1,&package)==-ESTALE && !package);
    CHECK(!pp_connect_package(c,ticket,&package) && package);
    CHECK(!pp_package_binary(package,0,&info) && info.kind==PP_BINARY_NE);pp_package_close(package);
    CHECK(pp_connect_package(c,ticket,&package)==-EINVAL && !package);
    CHECK(!pp_connect_discover(c));CHECK(!pp_connect_view(c,view) && view->ticket==ticket+1);
    CHECK(pp_connect_confirm(c,ticket,1)==-ESTALE);
    CHECK(!pp_connect_confirm(c,view->ticket,0));CHECK(!pp_connect_view(c,view) && view->state==PP_CONNECT_CANCELLED);
    CHECK(pp_connect_discover(c)==-ECANCELED);pp_connect_close(c);

    /* A completed package still belongs to the initiating live session. */
    CHECK(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,native,&c));CHECK(!pp_connect_discover(c));
    CHECK(!pp_connect_view(c,view));CHECK(!pp_connect_confirm(c,view->ticket,1));
    CHECK(!pp_connect_copy(c,view->ticket,stage));client->subject->live=false;
    CHECK(pp_connect_package(c,view->ticket,&package)==-EACCES && !package);
    CHECK(!pp_connect_view(c,view) && view->state==PP_CONNECT_FAILED);client->subject->live=true;pp_connect_close(c);

    /* Cancellation while blocked, stale confirmation, timeout, no auth/error
     * fallback, positive callback refusal, and copied callback table. */
    static const int errors[]={-ENOENT,-ENOSYS,-EOPNOTSUPP,-EACCES,-EPROTO,-ETIMEDOUT,-EIO};
    for(unsigned i=0;i<sizeof(errors)/sizeof(errors[0]);i++){
        struct connect_fixture f={.error=errors[i]};
        struct pp_native_ops ops={&f,connect_now,connect_poll,connect_control,source_native_close};
        CHECK(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_AUTO,&ops,&c));f.connect=c;
        ops.control=NULL; /* retained table is independent of its caller */
        int actual=pp_connect_discover(c);CHECK(!pp_connect_view(c,view));
        if(i<3){CHECK(!actual && f.calls==2 && view->state==PP_CONNECT_CONFIRM && view->metadata.peer==PP_WIN98);}
        else if(errors[i]==-EACCES){
            /* A refusal with the session still live asks for the share's password; no fallback ran. */
            CHECK(actual==-EACCES && f.calls==1 && view->state==PP_CONNECT_PASSWORD && !view->metadata.count);
            CHECK(!strcmp(view->denied,"\\\\server\\LASER") && view->resume==PP_CONNECT_SELECTED);
            CHECK(f.probes==1 && view->user_level==1);
        }
        else {CHECK(actual==errors[i] && f.calls==1 && view->state==PP_CONNECT_FAILED && !view->metadata.count);}
        pp_connect_close(c);
    }
    struct connect_fixture f={.cancel=1};
    struct pp_native_ops ops={&f,connect_now,connect_poll,connect_control,source_native_close};
    CHECK(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_AUTO,&ops,&c));f.connect=c;
    CHECK(pp_connect_discover(c)==-ECANCELED && f.calls==1);
    CHECK(!pp_connect_view(c,view) && view->state==PP_CONNECT_CANCELLED && !view->metadata.count);pp_connect_close(c);
    f=(struct connect_fixture){.positive=1};
    CHECK(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_AUTO,&ops,&c));
    CHECK(pp_connect_discover(c)==-EPROTO && !f.calls);pp_connect_close(c);
    for(int clock=1;clock<=3;clock++){
        f=(struct connect_fixture){.clock=clock};
        CHECK(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_AUTO,&ops,&c));
        CHECK(pp_connect_discover(c)==-ETIMEDOUT && !f.calls);pp_connect_close(c);
    }
    for(unsigned stop=1;stop<=5;stop++){
        CHECK(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,native,&c));CHECK(!pp_connect_discover(c));
        CHECK(!pp_connect_view(c,view));CHECK(!pp_connect_confirm(c,view->ticket,1));
        source_package_stage=stage;source_package_polls=0;source_package_stop=stop;
        CHECK(pp_connect_copy(c,view->ticket,stage)==-ECANCELED);
        CHECK(!stage->owned && !pp_connect_view(c,view) && view->state==PP_CONNECT_CANCELLED);
        source_package_stage=NULL;pp_connect_close(c);
    }
    free(view);CHECK(source_connections==source_disconnects+1);
    puts("PASS shared preparation: real native descriptors/NE snapshot, consent tickets, fresh retry, AUTO NT/RAP, no auth fallback, callback snapshot, copy cancellation and late logoff");
}
static void source_request(struct ciuki_print_source *q,unsigned op,int fd)
{
    memset(q,0,sizeof(*q));q->version=CIUKI_PRINT_SOURCE_VERSION;q->size=sizeof(*q);
    q->operation=op;q->fd=fd;q->timeout_ms=20000;
    if(op==CIUKI_PRINT_SOURCE_OPEN)strcpy(q->path,"\\\\server\\print$\\win40\\0\\authored.drv");
    if(op==CIUKI_PRINT_SOURCE_READ)q->bytes=6;
}
static void source_no_output(const struct ciuki_print_source *q)
{
    CHECK(!q->bytes && !q->file_bytes && !q->last_write && !q->attributes);
    for(unsigned i=0;i<sizeof(q->data);i++)CHECK(!q->data[i]);
}
int main(int argc,char **argv)
{
    CHECK(argc==3);FILE *binary_file=fopen(argv[1],"rb");CHECK(binary_file);
    CHECK(!fseek(binary_file,0,SEEK_END));long binary_size=ftell(binary_file);CHECK(binary_size>0 && binary_size<=PP_FILE_BYTES);
    rewind(binary_file);source_binary_size=(unsigned)binary_size;source_binary_bytes=malloc(source_binary_size);CHECK(source_binary_bytes);
    CHECK(fread(source_binary_bytes,1,source_binary_size,binary_file)==source_binary_size && !fclose(binary_file));
    binary_file=fopen(argv[2],"rb");CHECK(binary_file && !fseek(binary_file,0,SEEK_END));
    binary_size=ftell(binary_file);CHECK(binary_size>0 && binary_size<=PP_FILE_BYTES);
    rewind(binary_file);source_cab_size=(unsigned)binary_size;source_cab_bytes=malloc(source_cab_size);CHECK(source_cab_bytes);
    CHECK(fread(source_cab_bytes,1,source_cab_size,binary_file)==source_cab_size && !fclose(binary_file));
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);controller.state=T_RUNNING;g_current=&controller;proc_init();vfs_init(&vfs);
    space=kzalloc(sizeof(*space));CHECK(space);space->vfs=&vfs;space->next=spaces;spaces=space;
    space->root=node_new(space,0,PX_DIRECTORY);CHECK(space->root);space->root->parent=space->root;space->root->mountpoint=true;
    space->dev=node_new(space,space->root,PX_DEV);CHECK(space->dev);strcpy(space->dev->entry.name,"dev");
    space->net=node_new(space,space->dev,PX_NET);CHECK(space->net);strcpy(space->net->entry.name,"net");
    client_thread=make_process(proc_supervisor(),&client);g_current=client_thread->task;g_current->state=T_RUNNING;
    security_process_release(client);client->subject=kzalloc(sizeof(*client->subject));CHECK(client->subject);
    client->subject->refs=1;client->subject->live=true;
    client->subject->credential=(struct ciuki_credential){.version=1,.size=64,.uid=1000,.session_id=5};
    client->cwd=space->root;px_retain(client->cwd);client->cwd_retain=px_retain;client->cwd_release=px_release;
    CHECK(!vfs_network_register(&vfs,&source_ops,NULL,(struct np_host){0}));
    CHECK(!np_snapshot_register(vfs.network,"authored",source_snapshot));
    CHECK(!np_print_register(vfs.network,"authored",source_discover));
    struct np_mapping map={.letter='Z',.target="\\\\server\\print$",.user="first"};
    struct np_identity who={1000,5};CHECK(!np_map(vfs.network,who,&map,"source-secret"));
    struct ciuki_print_source *q=malloc(sizeof(*q));CHECK(q);
    source_request(q,CIUKI_PRINT_SOURCE_OPEN,0);CHECK(!network_print_source_control(client,&vfs,q));int fd=q->fd;
    CHECK(q->file_bytes==6 && q->last_write==UINT64_C(0x123456789abcdef0));
    struct file_description *d=file_fd(client,fd);CHECK(d && d->subject==client->subject && d->deny==6);
    CHECK(client->fds[fd].flags==FD_CLOEXEC && (d->flags&O_ACCMODE)==O_RDONLY);
    CHECK(source_connections==2 && !source_disconnects);
    CHECK(file_open_flags(NP_OPEN_SOURCE,0)==-EINVAL);
    source_request(q,CIUKI_PRINT_SOURCE_READ,fd);q->offset=1;q->bytes=3;
    CHECK(!network_print_source_control(client,&vfs,q) && q->bytes==3 && !memcmp(q->data,"RIV",3));
    char bytes[8]={0};CHECK(io(fd,bytes,6,false,true,0)==6 && !strcmp(bytes,"DRIVER"));
    CHECK(io(fd,bytes,1,true,true,0)==-EBADF);
    /* One-byte EOF/growth probe at the inclusive file bound. Larger reads or
     * offsets still fail before provider IO. */
    source_request(q,CIUKI_PRINT_SOURCE_READ,fd);q->offset=PP_FILE_BYTES;q->bytes=1;
    CHECK(!network_print_source_control(client,&vfs,q) && !q->bytes);
    source_request(q,CIUKI_PRINT_SOURCE_READ,fd);q->offset=PP_FILE_BYTES;q->bytes=2;
    CHECK(network_print_source_control(client,&vfs,q)==-EINVAL);
    source_request(q,CIUKI_PRINT_SOURCE_READ,fd);q->offset=PP_FILE_BYTES+1;q->bytes=1;
    CHECK(network_print_source_control(client,&vfs,q)==-EINVAL);
    CHECK(np_io(vfs.network,who,d->network_token,0,bytes,1,true)==-EBADF);
    struct np_snapshot snap={.bytes=99};CHECK(np_handle_snapshot(vfs.network,(struct np_identity){1001,6},d->network_token,&snap)==-EBADF && !snap.bytes);
    int duplicate=file_dup(client,fd,0,false,0);CHECK(duplicate>=0);CHECK(!file_close(client,fd));
    unsigned prior_reads=source_reads;client_thread->interrupted=true;
    source_request(q,CIUKI_PRINT_SOURCE_READ,duplicate);CHECK(network_print_source_control(client,&vfs,q)==-ECANCELED);
    source_no_output(q);CHECK(source_reads==prior_reads);client_thread->interrupted=false;
    struct vfs_request expired={.deadline=1,.now=source_parent_now};struct fs_request_scope parent_scope;
    fs_request_enter(&parent_scope,&expired);
    source_request(q,CIUKI_PRINT_SOURCE_READ,duplicate);CHECK(network_print_source_control(client,&vfs,q)==-ETIMEDOUT);
    source_no_output(q);CHECK(source_reads==prior_reads);fs_request_leave(&parent_scope);
    source_request(q,CIUKI_PRINT_SOURCE_SNAPSHOT,duplicate);CHECK(!network_print_source_control(client,&vfs,q));
    CHECK(source_disconnects==0);CHECK(!file_close(client,duplicate));CHECK(source_disconnects==1);
    source_request(q,CIUKI_PRINT_SOURCE_SNAPSHOT,duplicate);CHECK(network_print_source_control(client,&vfs,q)==-EBADF);source_no_output(q);
    bool connected;struct np_mapping queried;CHECK(!np_query(vfs.network,who,0,&queried,&connected) && connected && queried.letter=='Z');
    /* Reject stale/cross-session descriptors and all non-source handles. */
    source_request(q,CIUKI_PRINT_SOURCE_OPEN,0);CHECK(!network_print_source_control(client,&vfs,q));fd=q->fd;
    client->subject->credential.session_id=6;source_request(q,CIUKI_PRINT_SOURCE_READ,fd);
    CHECK(network_print_source_control(client,&vfs,q)==-ESTALE);source_no_output(q);client->subject->credential.session_id=5;
    CHECK(!file_close(client,fd));
    /* The fixture has no mounted local disk; publish the normal device
     * description directly. All source opens still use production path/fd code. */
    int netfd=file_fd_reserve(client);CHECK(netfd>=0);
    struct file_description *net_description=file_description_new(O_RDONLY);CHECK(net_description);
    net_description->node=space->net;px_retain(space->net);
    CHECK(!security_subject_get(client->subject));net_description->subject=client->subject;
    net_description->granted=POLICY_READ;net_description->next=space->descriptions;space->descriptions=net_description;
    CHECK(file_fd_publish(client,netfd,&net_description->object,FD_CLOEXEC)==netfd);
    source_request(q,CIUKI_PRINT_SOURCE_READ,netfd);CHECK(network_print_source_control(client,&vfs,q)==-EINVAL);
    /* Invalid requests never open a transport or retain resources. */
    unsigned before=source_connections;
    for(unsigned bad=0;bad<13;bad++) {
        source_request(q,CIUKI_PRINT_SOURCE_OPEN,0);
        if(bad==0)q->version++;
        if(bad==1)q->size--;
        if(bad==2)q->timeout_ms=20001;
        if(bad==3)q->timeout_ms=0;
        if(bad==4)q->reserved=1;
        if(bad==5)q->data[32767]=1;
        if(bad==6)q->bytes=1;
        if(bad==7)q->offset=1;
        if(bad==8)strcpy(q->path,"\\\\server\\print$\\win40\\0\\..\\authored.drv");
        if(bad==9)strcpy(q->path,"\\\\server\\print$\\win40\\0\\AUTHORED.DRV");
        if(bad==10)strcpy(q->path,"\\\\server\\other\\authored.drv");
        if(bad==11)memset(q->path,'x',sizeof(q->path));
        if(bad==12)q->attributes=1;
        CHECK(network_print_source_control(client,&vfs,q)==-EINVAL);source_no_output(q);
        CHECK(source_connections==before);
    }
    for(source_fault=1;source_fault<=10;source_fault++) {
        if(source_fault>=3 && source_fault<=6)continue;
        static const int expected[]={0,-EACCES,-ENOENT,0,0,0,0,-EOPNOTSUPP,-EPROTO,-EOPNOTSUPP,-EFBIG};
        unsigned descriptions=file_description_count();
        source_request(q,CIUKI_PRINT_SOURCE_OPEN,0);CHECK(network_print_source_control(client,&vfs,q)==expected[source_fault]);
        source_no_output(q);CHECK(file_description_count()==descriptions && source_connections==source_disconnects+1);
    }
    source_fault=0;
    for(int fault=4;fault<=6;fault++) {
        source_request(q,CIUKI_PRINT_SOURCE_OPEN,0);CHECK(!network_print_source_control(client,&vfs,q));fd=q->fd;
        if(fault==5)source_clock=UINT32_MAX-10; /* elapsed budget across tick wrap */
        source_fault=fault;source_request(q,CIUKI_PRINT_SOURCE_READ,fd);
        CHECK(network_print_source_control(client,&vfs,q)==(fault==6 ? -EACCES : -ETIMEDOUT));source_no_output(q);
        source_fault=0;client->subject->live=true;CHECK(!file_close(client,fd));
        CHECK(source_connections==source_disconnects+1);
    }
    source_revoke=true;source_request(q,CIUKI_PRINT_SOURCE_OPEN,0);
    CHECK(network_print_source_control(client,&vfs,q)==-EACCES);source_no_output(q);
    source_revoke=false;client->subject->live=true;CHECK(source_connections==source_disconnects+1);
    source_request(q,CIUKI_PRINT_SOURCE_OPEN,0);CHECK(!network_print_source_control(client,&vfs,q));fd=q->fd;
    source_fault=12;source_request(q,CIUKI_PRINT_SOURCE_READ,fd);CHECK(network_print_source_control(client,&vfs,q)==-ECANCELED);
    source_no_output(q);source_fault=0;client_thread->interrupted=false;CHECK(!file_close(client,fd));
    /* A refused CLOSE still retires only this attempt's private connection. */
    source_request(q,CIUKI_PRINT_SOURCE_OPEN,0);CHECK(!network_print_source_control(client,&vfs,q));fd=q->fd;
    source_fault=3;CHECK(file_close(client,fd)==-EIO);source_fault=0;
    CHECK(source_connections==source_disconnects+1);
    /* User-mode native downloader -> production router/runtime -> real held
     * source descriptors -> flushed, sealed staging. Bytes are authored data,
     * never treated as a usable driver. */
    struct pp_metadata *metadata=calloc(1,sizeof(*metadata));struct pp_manifest *manifest=calloc(1,sizeof(*manifest));
    struct pp_stage *stage=calloc(1,sizeof(*stage));CHECK(metadata && manifest && stage);
    const struct pp_native_ops native={NULL,source_native_now,source_native_poll,source_native_control,source_native_close};
    CHECK(!pp_native_discover("\\\\server\\LASER",PP_NT,&native,source_clock+20000,metadata));
    char temp[]="/tmp/ciuki-pointprint-native-XXXXXX";CHECK(mkdtemp(temp));uint8_t nonce[16]={1};
    CHECK(!pp_stage_init(stage,temp,nonce));
    CHECK(!pp_native_download(metadata,"\\\\server\\LASER",&native,stage,manifest));
    CHECK(stage->owned && stage->sealed && manifest->count==1 && manifest->bytes==6);
    char file[640];snprintf(file,sizeof(file),"%s/authored.drv",stage->path);
    int staged=open(file,O_RDONLY);CHECK(staged>=0);memset(bytes,0,sizeof(bytes));CHECK(read(staged,bytes,6)==6 && !strcmp(bytes,"DRIVER"));CHECK(!close(staged));
    pp_stage_abort(stage);CHECK(source_connections==source_disconnects+1);
    for(unsigned i=0;i<3;i++) {
        static const int faults[]={4,7,13},errors[]={-ETIMEDOUT,-EOPNOTSUPP,-ESTALE};source_fault=faults[i];
        CHECK(pp_native_download(metadata,"\\\\server\\LASER",&native,stage,manifest)==errors[i]);
        CHECK(!stage->owned && !manifest->count && source_connections==source_disconnects+1);
    }

    /* Production private descriptors -> real sealed stage -> owned NE bytes.
     * A successful copy alone cannot turn six arbitrary bytes into a driver. */
    source_fault=0;struct pp_package *package=(void *)1;
    CHECK(pp_native_package(metadata,"\\\\server\\LASER",&native,stage,&package)==-ENOEXEC);
    CHECK(!package && !stage->owned && source_connections==source_disconnects+1);
    source_binary=true;
    CHECK(!pp_native_package(metadata,"\\\\server\\LASER",&native,stage,&package));
    CHECK(package && !stage->owned && source_connections==source_disconnects+1);
    struct pp_binary_info binary_info;CHECK(!pp_package_binary(package,0,&binary_info));CHECK(binary_info.kind==PP_BINARY_NE);
    unsigned char *held=malloc(source_binary_size);CHECK(held);
    CHECK(pp_package_read(package,0,0,held,source_binary_size)==(int)source_binary_size);
    CHECK(!memcmp(held,source_binary_bytes,source_binary_size));free(held);
    struct pp_binary_links links;CHECK(pp_package_link(package,NULL,NULL,&links)==-ENOENT); /* no fabricated host support */
    /* Concrete source-descriptor -> immutable snapshot -> persistent bytes ->
     * fresh snapshot. This scratch root grants no protected-store authority. */
    char store_root[PP_PATH], store_dir[PP_PATH], stored_file[PP_PATH+PP_NAME];
    CHECK(snprintf(store_root,sizeof(store_root),"%s/store",temp)<(int)sizeof(store_root));
    CHECK(!mkdir(store_root,0700));
    const struct pp_store_ops storage={NULL,source_native_now,source_native_poll};
    struct pp_store_result receipt;
    CHECK(!pp_store_put(store_root,nonce,package,NULL,&storage,&receipt));
    CHECK(receipt.state==PP_STORE_DURABLE && !receipt.reused);
    struct pp_package *loaded=NULL;CHECK(!pp_store_get(store_root,receipt.digest,&storage,&loaded));
    held=malloc(source_binary_size);CHECK(held);
    CHECK(pp_package_read(loaded,0,0,held,source_binary_size)==(int)source_binary_size);
    CHECK(!memcmp(held,source_binary_bytes,source_binary_size));free(held);
    CHECK(pp_package_link(loaded,NULL,NULL,&links)==-ENOENT);
    pp_package_close(loaded);
    CHECK(!pp_store_put(store_root,nonce,package,NULL,&storage,&receipt) && receipt.reused);
    unsigned removed=99;CHECK(!pp_store_recover(store_root,&storage,&removed) && !removed);
    static const char hex[]="0123456789abcdef";char digest_hex[65];
    for(unsigned i=0;i<32;i++){digest_hex[2*i]=hex[receipt.digest[i]>>4];digest_hex[2*i+1]=hex[receipt.digest[i]&15];}digest_hex[64]=0;
    CHECK(snprintf(store_dir,sizeof(store_dir),"%s/p-%s",store_root,digest_hex)<(int)sizeof(store_dir));
    CHECK(snprintf(stored_file,sizeof(stored_file),"%s/files/authored.drv",store_dir)<(int)sizeof(stored_file));CHECK(!unlink(stored_file));
    CHECK(snprintf(stored_file,sizeof(stored_file),"%s/files",store_dir)<(int)sizeof(stored_file));CHECK(!rmdir(stored_file));
    CHECK(snprintf(stored_file,sizeof(stored_file),"%s/intent.pp",store_dir)<(int)sizeof(stored_file));CHECK(!unlink(stored_file));
    CHECK(!rmdir(store_dir) && !rmdir(store_root));
    puts("PASS native package persistence: private source descriptors, retained NE bytes, portable store generation, readback/reuse, no fabricated host support");
    pp_package_close(package);
    connect_cases(&native,stage);
    for(unsigned i=0;i<5;i++) {
        static const int faults[]={4,7,13,6,12},errors[]={-ETIMEDOUT,-EOPNOTSUPP,-ESTALE,-EACCES,-ECANCELED};source_fault=faults[i];
        int actual=pp_native_package(metadata,"\\\\server\\LASER",&native,stage,&package);
        if(actual!=errors[i])fprintf(stderr,"native package fault %d returned %d, expected %d\n",source_fault,actual,errors[i]);
        CHECK(actual==errors[i]);
        CHECK(!package && !stage->owned && source_connections==source_disconnects+1);
        client->subject->live=true;client_thread->interrupted=false;
    }
    source_fault=0;
    for(unsigned stop=1;stop<=5;stop++) {
        source_package_stage=stage;source_package_polls=0;source_package_stop=stop;
        CHECK(pp_native_package(metadata,"\\\\server\\LASER",&native,stage,&package)==-ECANCELED);
        CHECK(!package && !stage->owned && source_connections==source_disconnects+1);
        source_package_stage=NULL;
    }
    CHECK(!pp_stage_begin(stage));
    CHECK(pp_native_package(metadata,"\\\\server\\LASER",&native,stage,&package)==-EINVAL);
    CHECK(!package && stage->owned);pp_stage_abort(stage);source_binary=false;
    puts("PASS native package handoff: real source fds, NE snapshot, stage disposal, invalid image, cancel/logoff and preexisting-stage refusal");

    source_fault=0;source_media=true;
    const struct pp_inf_input selected_inf={source_inf,sizeof(source_inf)-1,"printer.inf"};
    CHECK(!pp_native_media_download(&selected_inf,NULL,"Authored Printer",PP_NT,
        "\\\\server\\print$\\win40\\0",&native,stage,manifest));
    CHECK(stage->owned && stage->sealed && manifest->count==1 && manifest->bytes==6);
    snprintf(file,sizeof(file),"%s/authored.drv",stage->path);staged=open(file,O_RDONLY);CHECK(staged>=0);
    memset(bytes,0,sizeof(bytes));CHECK(read(staged,bytes,6)==6 && !strcmp(bytes,"DRIVER"));CHECK(!close(staged));
    pp_stage_abort(stage);CHECK(source_connections==source_disconnects+1);
    for(unsigned i=0;i<8;i++) {
        static const int faults[]={4,7,14,15,16,17,6,13},
            errors[]={-ETIMEDOUT,-EOPNOTSUPP,-ESTALE,-ESTALE,-ESTALE,-ESTALE,-EACCES,0};
        source_inf_opens=0;source_fault=faults[i];
        CHECK(pp_native_media_download(&selected_inf,NULL,"Authored Printer",PP_NT,
            "\\\\server\\print$\\win40\\0",&native,stage,manifest)==errors[i]);
        if(!errors[i]) {CHECK(stage->owned && stage->sealed);pp_stage_abort(stage);}
        else CHECK(!stage->owned && !manifest->count);
        client->subject->live=true;CHECK(source_connections==source_disconnects+1);
    }
    source_fault=0;source_media_layout=true;
    const struct pp_inf_input selected_layout_inf={source_inf_layout,sizeof(source_inf_layout)-1,"printer.inf"};
    const struct pp_inf_input selected_layout={source_layout,sizeof(source_layout)-1,"layout.inf"};
    CHECK(!pp_native_media_download(&selected_layout_inf,&selected_layout,"Authored Printer",PP_NT,
        "\\\\server\\print$\\win40\\0",&native,stage,manifest));
    CHECK(stage->owned && stage->sealed && manifest->bytes==6);pp_stage_abort(stage);
    CHECK(source_connections==source_disconnects+1);
    source_media_layout=false;source_media_cab=true;
    const struct pp_inf_input selected_cab={source_inf_cab,sizeof(source_inf_cab)-1,"printer.inf"};
    CHECK(!pp_native_media_package(&selected_cab,NULL,"Authored Printer",PP_NT,
        "\\\\server\\print$\\win40\\0",&native,stage,&package));
    CHECK(package && !stage->owned && source_connections==source_disconnects+1);
    held=malloc(source_binary_size);CHECK(held);
    CHECK(pp_package_read(package,0,0,held,source_binary_size)==(int)source_binary_size);
    CHECK(!memcmp(held,source_binary_bytes,source_binary_size));free(held);
    CHECK(!pp_package_binary(package,0,&binary_info) && binary_info.kind==PP_BINARY_NE);
    CHECK(pp_package_link(package,NULL,NULL,&links)==-ENOENT);
    pp_package_close(package);
    for(unsigned i=0;i<5;i++) {
        static const int faults[]={4,7,14,6,12},errors[]={-ETIMEDOUT,-EOPNOTSUPP,-ESTALE,-EACCES,-ECANCELED};
        source_inf_opens=0;source_fault=faults[i];
        CHECK(pp_native_media_package(&selected_cab,NULL,"Authored Printer",PP_NT,
            "\\\\server\\print$\\win40\\0",&native,stage,&package)==errors[i]);
        CHECK(!package && !stage->owned && source_connections==source_disconnects+1);
        client->subject->live=true;client_thread->interrupted=false;
    }
    source_fault=0;
    for(unsigned stop=1;stop<=5;stop++) {
        source_package_stage=stage;source_package_polls=0;source_package_stop=stop;
        CHECK(pp_native_media_package(&selected_cab,NULL,"Authored Printer",PP_NT,
            "\\\\server\\print$\\win40\\0",&native,stage,&package)==-ECANCELED);
        CHECK(!package && !stage->owned && source_connections==source_disconnects+1);
        source_package_stage=NULL;
    }
    CHECK(!pp_stage_begin(stage));
    CHECK(pp_native_media_package(&selected_cab,NULL,"Authored Printer",PP_NT,
        "\\\\server\\print$\\win40\\0",&native,stage,&package)==-EINVAL);
    CHECK(!package && stage->owned);pp_stage_abort(stage);
    puts("PASS native media package: INF-bound CAB through real source fds, retained NE bytes, stage disposal, cancel/logoff and no fabricated DDI support");
    struct pp_connect *media_connect=NULL;struct pp_connect_view *media_view=calloc(1,sizeof(*media_view));CHECK(media_view);
    source_fault=13;
    CHECK(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,&native,&media_connect));
    CHECK(!pp_connect_discover(media_connect) && !pp_connect_view(media_connect,media_view));
    CHECK(media_view->state==PP_CONNECT_CONFIRM && !media_view->metadata.count);
    CHECK(!pp_connect_confirm(media_connect,media_view->ticket,1));
    CHECK(!pp_connect_view(media_connect,media_view) && media_view->state==PP_CONNECT_SOURCE);
    CHECK(pp_connect_copy(media_connect,media_view->ticket,stage)==-EINVAL);
    source_fault=0;
    CHECK(!pp_connect_media(media_connect,media_view->ticket,&selected_cab,NULL,
        "\\\\server\\print$\\win40\\0",stage));
    CHECK(!stage->owned && !pp_connect_package(media_connect,media_view->ticket,&package));
    CHECK(!pp_package_binary(package,0,&binary_info) && binary_info.kind==PP_BINARY_NE);
    pp_package_close(package);pp_connect_close(media_connect);free(media_view);
    puts("PASS shared model-only preparation: exact discovered model, explicit INF/CAB source, real native media and owned NE snapshot");
    source_media_cab=false;source_media=false;source_fault=0;CHECK(!rmdir(temp));
    free(metadata);free(manifest);free(stage);
    /* A driver reference on another server never borrows origin credentials. */
    source_request(q,CIUKI_PRINT_SOURCE_OPEN,0);strcpy(q->path,"\\\\backup\\print$\\win40\\0\\authored.drv");
    before=source_connections;CHECK(network_print_source_control(client,&vfs,q)==-EACCES);CHECK(source_connections==before);
    struct np_cached entry={.uid=1000,.session=5,.type=NP_CACHE_NETWORK,.resource="\\\\backup\\print$",
        .user="backup-user",.password="backup-secret"};
    CHECK(!np_cache_unlock(vfs.network,who,&entry,1));
    source_request(q,CIUKI_PRINT_SOURCE_OPEN,0);strcpy(q->path,"\\\\backup\\print$\\win40\\0\\authored.drv");
    CHECK(!network_print_source_control(client,&vfs,q));CHECK(!file_close(client,q->fd));
    CHECK(source_connections==source_disconnects+1);
    /* Complete devctl dispatch and actual copied user record, including a
     * failed output copy after OPEN: the new descriptor is rolled back. */
    struct ciuki_mmap_args mapping=map_args(9*PAGE_SIZE,PROT_READ|PROT_WRITE);
    int32_t address=ua_mmap(client->memory,&mapping);CHECK(address>0);
    unsigned descriptions=file_description_count();source_request(q,CIUKI_PRINT_SOURCE_OPEN,0);
    CHECK(!ua_write(client->memory,(uint32_t)address,q,sizeof(*q)));
    CHECK(!call(CIUKI_SYS_DEVCTL,(uint32_t)netfd,NET_PRINT_SOURCE,(uint32_t)address,sizeof(*q),0));
    CHECK(!ua_read(client->memory,q,(uint32_t)address,sizeof(*q)));fd=q->fd;CHECK(q->file_bytes==6);
    CHECK(!file_close(client,fd) && file_description_count()==descriptions);
    source_request(q,CIUKI_PRINT_SOURCE_OPEN,0);CHECK(!ua_write(client->memory,(uint32_t)address,q,sizeof(*q)));
    CHECK(!ua_mprotect(client->memory,(uint32_t)address,9*PAGE_SIZE,PROT_READ));
    CHECK(call(CIUKI_SYS_DEVCTL,(uint32_t)netfd,NET_PRINT_SOURCE,(uint32_t)address,sizeof(*q),0)==-EFAULT);
    CHECK(file_description_count()==descriptions && source_connections==source_disconnects+1);
    CHECK(!ua_munmap(client->memory,(uint32_t)address,9*PAGE_SIZE));
    /* Logoff immediately retires the private source and ordinary map; a new
     * token cannot revive the old FID. Final close still frees its record. */
    source_request(q,CIUKI_PRINT_SOURCE_OPEN,0);CHECK(!network_print_source_control(client,&vfs,q));fd=q->fd;
    int stale=file_fd(client,fd)->network_token;np_logoff(vfs.network,who);
    CHECK(source_connections==source_disconnects);
    source_request(q,CIUKI_PRINT_SOURCE_READ,fd);CHECK(network_print_source_control(client,&vfs,q)==-ENOTCONN);source_no_output(q);
    CHECK(!file_close(client,fd));CHECK(np_handle_check(vfs.network,who,stale)==-EBADF);
    free(q);all_closed();stop_collect(client);vfs_destroy(&vfs);
    CHECK(!pages_used && heap_blocks==1 && !fs_host_contig_live);free(ram);free(source_binary_bytes);free(source_cab_bytes);
    printf("PASS native source fds: lifecycle, held FIDs, read-only, deadlines, revoke, cancel and mapping isolation (%u opens, %u closes, %u snapshots, %u reads)\n",source_opens,source_closes,source_snapshots,source_reads);
    return 0;
}
