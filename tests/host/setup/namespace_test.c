/* fx-setupcd: the production native open/read path on the production Setup
 * C: cdview and D: ISO mounts. Process admission and optical transport only
 * are fixtures. The source bytes and layout marker come from cd_media_tests.
 * SPDX-License-Identifier: GPL-2.0-only */
#define STORAGE_NAMESPACE_LIBRARY
#include "../fs/test_storage_namespace.c"
#include "../security/subject_fixture.h"
#include "../../../src/kernel/fs/native_namespace.h"

struct process *proc_current(void) { return &supervisor; }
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
    int fd=file_open(&supervisor,path,O_RDONLY,0);
    printf("Setup native open path=%s result=%d\n",path,fd<0 ? fd : 0);
    CHECK(fd>=0);
    struct file_description *d=file_fd(&supervisor,fd);char bytes[512];size_t done=0;
    vfs_lock(d->node->space->vfs,0);
    int e=file_io_locked(d,bytes,sizeof(bytes),false,false,0,&done);
    vfs_unlock(d->node->space->vfs);
    OK(e);CHECK(done>0&&done>=strlen(prefix)&&!memcmp(bytes,prefix,strlen(prefix)));
    OK(file_close(&supervisor,fd));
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
    security_fixture_identity(&supervisor,CIUKI_UID_SYSTEM,0,false,CIUKI_SECURITY_ROLE_SETUP);
    supervisor.setup_capability=true;
    OK(files_bootstrap(&s->vfs));
    CHECK(security_credential(&supervisor)->uid==CIUKI_UID_SYSTEM&&security_role(&supervisor)==CIUKI_SECURITY_ROLE_SETUP);
    int fd=file_open(&supervisor,"/mnt/d",O_RDONLY|O_DIRECTORY,0);CHECK(fd>=0);OK(file_close(&supervisor,fd));
    int missing=file_open(&supervisor,"/mnt/d/SETUP.INF",O_RDONLY,0);
    printf("Setup native open path=/mnt/d/SETUP.INF result=%d\n",missing);CHECK(missing==-ENOENT);
    read_prefix("/mnt/d/SETUPINF.TXT","; CiukiOS Setup answer file sample");
    read_prefix("/mnt/d/LICENSES/INDEX.TXT","CiukiOS Setup CD licence texts.");
    read_prefix("/mnt/d/CDMANIFE.JSN","{");
    read_prefix("/system/licenses/WINE-LICENSE","Wine LGPL fixture notice");
    read_prefix("/Programs/hello",""); /* boot-image payload through its native view */
    CHECK(file_open(&supervisor,"/mnt/d/NEW.TXT",O_WRONLY|O_CREAT,0600)==-EROFS);
    namespace_close();native_layout_release(&s->vfs);storage_destroy(s);CHECK(!fclose(f));
    printf("PASS Setup native namespace: SYSTEM/SETUP, read-only C: cdview, D: ISO, layout=%s, absent answers errno=-2, source and payload readable, checks=%u\n",argv[4],checks);
    return 0;
}
