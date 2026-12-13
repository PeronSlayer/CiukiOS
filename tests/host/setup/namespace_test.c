/* fx-setupcd: the production native open/read path on the production Setup
 * C: cdview and D: ISO mounts, with the production credential/role admission
 * and network router. Only optical transport and process scheduling are faked.
 * The source bytes and layout marker come from cd_media_tests.
 * SPDX-License-Identifier: GPL-2.0-only */
#define STORAGE_NAMESPACE_LIBRARY
#include "../fs/test_storage_namespace.c"
#include "../../../src/kernel/fs/native_namespace.h"
#include <dirent.h>

static struct process setup;
static struct process *current = &supervisor;
struct process *proc_current(void) { return current; }
struct process *proc_reserved_at_slot(unsigned slot)
{ return slot==1 ? &setup : 0; }
struct process *proc_find(uint32_t pid) { return pid==2 ? &setup : 0; }
void proc_stop(struct process *p,int code,uint32_t signal)
{ (void)p;(void)code;(void)signal;CHECK(false); }
void proc_notify(void) { }
int setup_namespace_licences(unsigned expected);
#include "namespace_libc.inc"
bool supervisor_output(struct task *t,unsigned stream,const void *b,uint32_t n)
{ (void)t;(void)stream;(void)b;(void)n;return false; }
void proc_launch_volume_read(uint32_t n,size_t done) { (void)n;(void)done; }
void serial_write(const char *s,size_t n) { (void)s;(void)n; }
void console_write(const char *s,size_t n) { (void)s;(void)n; }
static int optical_read(struct blkdev *d,uint64_t lba,uint32_t n,void *out)
{
    int e=blkdev_range(d,lba,n);if(e)return e;
    FILE *f=d->ctx;
    return fseek(f,(long)(lba*2048),SEEK_SET)||fread(out,2048,n,f)!=n ? -FS_EIO : 0;
}
static void read_prefix(const char *path,const char *prefix)
{
    int fd=file_open(&setup,path,O_RDONLY,0);
    printf("Setup native open path=%s result=%d\n",path,fd<0 ? fd : 0);
    CHECK(fd>=0);
    struct file_description *d=file_fd(&setup,fd);char bytes[512];size_t done=0;
    vfs_lock(d->node->space->vfs,0);
    int e=file_io_locked(d,bytes,sizeof(bytes),false,false,0,&done);
    vfs_unlock(d->node->space->vfs);
    OK(e);CHECK(done>0&&done>=strlen(prefix)&&!memcmp(bytes,prefix,strlen(prefix)));
    OK(file_close(&setup,fd));
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IOLBF,0);CHECK(argc==5);
    FILE *f=fopen(argv[1],"rb");CHECK(f);CHECK(!fseek(f,0,SEEK_END));long bytes=ftell(f);CHECK(bytes>0);
    struct blkdev optical={.read=optical_read,.capacity=(uint64_t)bytes/2048,.sector_size=2048,.media_generation=1,.ctx=f};
    struct storage *s=storage_get();OK(storage_setup(s,0));s->setup_mode=true;
    char identity_bytes[128];snprintf(identity_bytes,sizeof(identity_bytes),"%s\n",argv[3]);
    struct cdview_identity identity={(uint32_t)strtoul(argv[2],NULL,0),identity_bytes,(uint32_t)strlen(identity_bytes)};
    const char options[]="safe=0 serial=1 setup=1\n";
    CHECK(storage_setup_identify(s,2,&optical,0,options,sizeof(options)-1,&identity)==2);
    CHECK(s->volumes[2].fat.readonly&&s->vfs.ro_volumes[3]);
    CHECK(native_layout_probe(&s->vfs,2)==atoi(argv[4]));
    /* The supervisor's real admission chain, not fixture_identity: inherit
     * SYSTEM, then acquire the noninheritable role on a private child. */
    supervisor.pid=1;security_init(&supervisor);
    OK(files_bootstrap(&s->vfs));
    struct np_router router;np_init(&router,(struct np_host){0});s->vfs.network=&router;
    setup=(struct process){.pid=2,.ppid=1,.state=PROC_PREPARING};
    OK(security_process_prepare(&setup,&supervisor));
    CHECK(!security_role(&setup)&&!setup.setup_capability);
    CHECK(security_role_prepare(&supervisor,&setup,CIUKI_SECURITY_ROLE_SETUP,"/Programs/setup")==-EPERM);
    memcpy(g_boot.options,options,sizeof(options));
    CHECK(security_role_prepare(&supervisor,&setup,CIUKI_SECURITY_ROLE_SETUP,"/Programs/hello")==-EACCES);
    OK(security_role_prepare(&supervisor,&setup,CIUKI_SECURITY_ROLE_SETUP,"/Programs/setup"));
    setup.cwd=supervisor.cwd;px_retain(setup.cwd);setup.fds=proc_fds_new();CHECK(setup.fds);
    setup.setup_capability=true;setup.state=PROC_LIVE;setup.published=true;current=&setup;
    CHECK(security_credential(&setup)->uid==CIUKI_UID_SYSTEM&&!security_credential(&setup)->session_id&&
          security_role(&setup)==CIUKI_SECURITY_ROLE_SETUP&&security_process_live(&setup));
    /* Run the production application and native directory adapter through
     * this child's real C: enumeration before testing D:. Both regressions
     * must be observable independently on the original sources. */
    int licences=setup_namespace_licences(420);
    int missing=file_open(&setup,"/mnt/d/SETUP.INF",O_RDONLY,0);
    printf("Setup native licences result=%d\n",licences);
    printf("Setup native open path=/mnt/d/SETUP.INF result=%d\n",missing);CHECK(missing==-ENOENT);
    OK(licences);
    int fd=file_open(&setup,"/mnt/d",O_RDONLY|O_DIRECTORY,0);CHECK(fd>=0);OK(file_close(&setup,fd));
    read_prefix("/mnt/d/SETUPINF.TXT","; CiukiOS Setup answer file sample");
    read_prefix("/mnt/d/LICENSES/INDEX.TXT","CiukiOS Setup CD licence texts.");
    read_prefix("/mnt/d/CDMANIFE.JSN","{");
    read_prefix("/system/licenses/WINE-LICENSE","Wine LGPL fixture notice");
    read_prefix("/Programs/hello",""); /* boot-image payload through its native view */
    CHECK(file_open(&setup,"/mnt/d/NEW.TXT",O_WRONLY|O_CREAT,0600)==-EROFS);
    CHECK(file_open(&setup,"//server/share/file",O_RDONLY,0)==-EACCES);
    struct security_subject *subject=setup.subject;setup.subject=0;
    CHECK(file_open(&setup,"/mnt/d/SETUPINF.TXT",O_RDONLY,0)==-EACCES);
    CHECK(file_open(&setup,"/system/licenses/WINE-LICENSE",O_RDONLY,0)==-EACCES);
    setup.subject=subject;
    struct process child={.pid=3,.ppid=2,.state=PROC_PREPARING};
    OK(security_process_prepare(&child,&setup));CHECK(!security_role(&child)&&!child.setup_capability);
    security_process_release(&child);
    security_process_stopping(&setup);
    CHECK(file_open(&setup,"/mnt/d/SETUPINF.TXT",O_RDONLY,0)==-EACCES);
    CHECK(file_open(&setup,"/system/licenses/WINE-LICENSE",O_RDONLY,0)==-EACCES);
    current=&supervisor;
    px_release(setup.cwd);proc_fds_free(setup.fds);security_process_release(&setup);
    for(int i=0;i<CIUKI_OPEN_MAX;i++)if(supervisor.fds[i].object)OK(file_close(&supervisor,i));
    px_release(supervisor.cwd);supervisor.cwd=0;supervisor.fds=0;
    np_destroy(&router);s->vfs.network=0;
    native_layout_release(&s->vfs);storage_destroy(s);CHECK(!fclose(f));
    printf("PASS Setup native namespace: SYSTEM/SETUP, read-only C: cdview, D: ISO, layout=%s, absent answers errno=-2, source and payload readable, checks=%u\n",argv[4],checks);
    return 0;
}
