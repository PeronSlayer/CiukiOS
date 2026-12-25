/* SPDX-License-Identifier: MIT
 * Production adapter with syscall fixtures and real host VFS files. No ATA
 * mutation entry point is supplied: linking one would defeat this boundary. */
#include "../../../apps/setup/native.h"
#include "../../../sdk/libdisk/include/libdisk.h"
#include "../../../apps/accounts/adapter.h"
#include "../../../apps/hwreport/report.h"
#include "../../../apps/hwreport/textframe.h"
#include <ciuki/channel.h>
#include <ciuki/spawn.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <dirent.h>
#include <stdio.h>
#ifdef __linux__
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#endif
#include <unistd.h>
#include <time.h>
#include <pthread.h>
/* fx-isocollect R2: block the real native syscall boundary until the UI
 * delivers Esc. A deadline turns a blocked input thread into a test failure. */
static pthread_mutex_t publication_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t publication_changed=PTHREAD_COND_INITIALIZER;
static pthread_t publication_ui;
static unsigned publication_pause, publication_waiting, publication_released, publication_synced, publication_renames;
static void publication_wait(unsigned op)
{
    if(publication_pause!=op)return;
    assert(!pthread_equal(pthread_self(),publication_ui));
    assert(!pthread_mutex_lock(&publication_lock));
    publication_waiting=op;
    struct timespec deadline;assert(!clock_gettime(CLOCK_REALTIME,&deadline));deadline.tv_sec+=3;
    while(!publication_released)assert(!pthread_cond_timedwait(&publication_changed,&publication_lock,&deadline));
    publication_waiting=0;
    assert(!pthread_mutex_unlock(&publication_lock));
}
int setup_publication_input(struct ciuki_input_event *out)
{
    assert(pthread_equal(pthread_self(),publication_ui));
    assert(!pthread_mutex_lock(&publication_lock));
    int waiting=publication_waiting;
    if(waiting){
        *out=(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=DU_KEY_ESC,.value=1};
        publication_released=1;assert(!pthread_cond_signal(&publication_changed));
    }
    assert(!pthread_mutex_unlock(&publication_lock));
    return waiting;
}
int __real_fsync(int);
int __wrap_fsync(int fd)
{
    publication_wait(1);
    int r=__real_fsync(fd);publication_synced=1;return r;
}
int __real_rename(const char *,const char *);
int __wrap_rename(const char *from,const char *to)
{
    publication_renames++;publication_wait(3);return __real_rename(from,to);
}
void rescue_native_publication(const struct st_host *,unsigned);
void setup_native_host_begin(void);
/* No real network in the disk/input adapter fixture. The uploader has its
 * own authenticated transport and endpoint tests (test_logupload.py). */
void hr_upload_memory(const void *p,size_t n,const char *description,volatile int *cancel,
                      void (*tick)(void *),void *ctx,struct hr_upload_result *result)
{
    (void)p;(void)n;(void)description;(void)cancel;(void)tick;(void)ctx;
    *result=(struct hr_upload_result){.status=HR_UPLOAD_OFFLINE};
}
int setup_native_host_input(struct ciuki_input_event *, uint32_t);
void setup_native_host_finish(void);
#ifdef CIUKI_ISO_SETUP
bool isodevices_setup_live(void);
#endif
static unsigned first_turn, input_reads, idle_calls;
int __real_nanosleep(const struct timespec *, struct timespec *);
int __wrap_nanosleep(const struct timespec *t, struct timespec *remaining)
{
    if (!first_turn) return __real_nanosleep(t, remaining);
    assert(!t->tv_sec && t->tv_nsec == 10000000 && !remaining);
    assert(input_reads == idle_calls + 1); /* one idle per empty UI turn */
    idle_calls++;
    return 0;
}
/* Headless report: the production operations over a pipe and scripted frames. */
static int link_mode, link_pair_fds[2], link_spawns;
static uint8_t link_frames[64][HR_FRAME_MAX]; static size_t link_sizes[64]; static unsigned link_count, link_next;
static int link_capture(void *c,const void *d,size_t n){(void)c;assert(link_count<64);memcpy(link_frames[link_count],d,n);link_sizes[link_count++]=n;return 0;}
int ciuki_channel_pair(int fds[2]){if(pipe(fds))return -1;for(int i=0;i<2;i++)assert(!fcntl(fds[i],F_SETFD,FD_CLOEXEC));link_pair_fds[0]=fds[0];link_pair_fds[1]=fds[1];return 0;}
ciuki_pid_t ciuki_spawn(const char *path,char *const argv[],char *const env[],const struct ciuki_spawn_fd *m,uint32_t n,uint32_t flags){
    assert(!strcmp(path,"/Programs/hwreport")&&argv[0]&&!strcmp(argv[0],"hwreport")&&!strcmp(argv[1],"--rescue")&&!strcmp(argv[2],"--text-fd=3")&&!argv[3]);
    assert(env&&n==1&&m[0].target==3&&m[0].source==link_pair_fds[1]&&!flags);
    assert(fcntl(m->source,F_GETFD)==0);           /* only the child's end lost CLOEXEC */
    assert(fcntl(link_pair_fds[0],F_GETFD)==FD_CLOEXEC);
    link_spawns++;
    if(link_mode==0){errno=ENOENT;return -1;}
    if(link_mode==1){errno=EPERM;return -1;}
    assert(write(m->source,"x",1)==1);return 77;   /* makes the parent end readable */
}
int ciuki_channel_recv(int fd,struct ciuki_message *m,uint32_t flags){
    assert(fd==link_pair_fds[0]&&flags==DONTWAIT);
    if(link_next>=link_count)return 0;
    memset(m,0,sizeof(*m));m->length=(uint32_t)link_sizes[link_next];memcpy(m->data,link_frames[link_next],m->length);link_next++;return 1;
}
int ciuki_proc_terminate(ciuki_pid_t pid,int sig,int fd){(void)pid;(void)sig;(void)fd;assert(!"a clean transfer must not kill the child");return -1;}
int __real_waitpid(pid_t,int *,int);
int __wrap_waitpid(pid_t pid,int *status,int options){assert(pid==77&&options==WNOHANG);*status=0;return pid;}
static uint32_t removable;
static unsigned power_calls, presents;
static unsigned native_width=800,native_height=600;
static uint32_t *native_surface;
static int native_nic;
static int present_errno;
static int power_errno, power_query_result;
static uint32_t source_time_flags=CIUKI_TIME_RTC_LOCAL;
static int32_t source_time_offset=3600;
int ciuki_time_zone(struct ciuki_time_zone *q,uint32_t operation)
{
    assert(operation==CIUKI_TIME_GET);
    *q=(struct ciuki_time_zone){.flags=source_time_flags,.local_seconds=1792710000+source_time_offset,.utc_seconds=1792710000}; return 0;
}
int ciuki_display_info(int fd,struct ciuki_framebuffer_info *v){assert(fd==61);v->width=native_width;v->height=native_height;v->bpp=32;return 0;}
int ciuki_surface_create(uint32_t w,uint32_t h,uint32_t fmt){assert(w==native_width&&h==native_height&&fmt==CIUKI_SURFACE_XRGB8888);return open("/dev/null",O_RDWR);}
void *ciuki_surface_map(int fd,int prot){(void)fd;int zero=open("/dev/zero",O_RDWR);assert(zero>=0);native_surface=mmap(NULL,(size_t)native_width*native_height*4,prot,MAP_PRIVATE,zero,0);close(zero);return native_surface;}
int ciuki_present(int d,int s,const struct ciuki_rect *r){(void)s;assert(d==61&&r->width==native_width&&r->height==native_height);presents++;if(present_errno){errno=present_errno;return -1;}return 0;}
int ciuki_input_read(int fd,struct ciuki_input_event *e,uint32_t cap)
{
    assert(fd==62&&cap);
#ifdef CIUKI_ISO_SETUP
    if(isodevices_setup_live()) {
        int n=setup_native_host_input(e,cap);
        if(n<0){errno=-n;return -1;}return n;
    }
#endif
    if(!first_turn)return 0;
    input_reads++;
    int n=setup_native_host_input(e,cap); /* production grant, no queued event */
    assert(n==-EAGAIN);errno=-n;return -1; /* SDK syscall errno convention */
}
/* Count actual database opens, including cached lookup failures. */
static unsigned pci_database_opens;
FILE *__real_fopen(const char *,const char *);
FILE *__wrap_fopen(const char *path,const char *mode)
{
    if(strstr(path,"/System/hwids/pci-ids.json"))pci_database_opens++;
    return __real_fopen(path,mode);
}
int ciuki_devices(struct ciuki_devices_info *d){
    if(d->version!=CIUKI_DEVICES_VERSION || d->size!=sizeof(*d)){errno=EINVAL;return -1;}
    d->count=native_nic?1:0;
    if(native_nic){
        d->devices[0]=(struct ciuki_device_record){.class_id=CIUKI_DEVICE_NETWORK,.bus_type=CIUKI_BUS_PCI,
            .state=CIUKI_DEVICE_READY,.vendor=0x8086,.device=0x100e,.sub_vendor=0x1028,.sub_device=1};
        strcpy(d->devices[0].name,"PCI function");strcpy(d->devices[0].driver,"e1000");
        if(native_nic==3)d->devices[0].sub_device=3;
        if(native_nic==4)d->devices[0].device=0x100f;
        if(native_nic==2){d->devices[0].bus_type=CIUKI_BUS_PCMCIA;strcpy(d->devices[0].name,"PC Card Ethernet");strcpy(d->devices[0].driver,"ne2000");}
    }
    return 0;
}
int ciuki_display_query(struct ciuki_display_info *d){d->vbe_version=0x200;return 0;}
int ciuki_net_status(struct ciuki_net_state *s){s->present=0;return 0;}
int ciuki_power(uint32_t action){if(action==CIUKI_POWER_QUERY)return power_query_result;assert(action==CIUKI_POWER_REBOOT||action==CIUKI_POWER_OFF);power_calls++;if(power_errno){errno=power_errno;return -1;}return 0;}
int ciuki_power_status(struct ciuki_power_status *s){s->version=CIUKI_POWER_VERSION;s->size=sizeof(*s);s->shutdown_requests=5;return 0;}
int ciuki_proc_list(void *b,uint32_t cap){assert(cap==sizeof(struct ciuki_proc_system));((struct ciuki_proc_system *)b)->usable_pages=32768;return 0;}
int ciuki_devctl(int fd,uint32_t op,void *b,uint32_t cap){
    (void)fd;(void)cap;
    if(op==MEDIA_GET_STATE){if(publication_synced)publication_wait(2);struct ciuki_media_state *s=b;s->removable_mask=removable;s->type['F'-'A']=CIUKI_MEDIA_USB;s->type['D'-'A']=CIUKI_MEDIA_OPTICAL;return 0;}
    if(op==MEDIA_GET_VOLUME){struct ciuki_media_volume *v=b;if(v->drive==5)strcpy(v->label,"Rescue USB");return 0;}
    if(op==MEDIA_CD_STATE){struct ciuki_media_cd_state *s=b;if(s->slot!=2){errno=ENODEV;return -1;}s->present=1;s->mounted=1;s->drive=3;s->generation=7;s->state=CIUKI_CD_READY;return 0;}
    if(op==MEDIA_CD_INFO){struct ciuki_media_cd_info *s=b;assert(s->slot==2&&s->generation==7);strcpy(s->model,"Generic ATAPI");return 0;}
    if(op==MEDIA_CD_TRAY){struct ciuki_media_cd_tray *s=b;assert(s->slot==2&&s->generation==7&&s->action==CIUKI_CD_TRAY_OPEN);return 0;}
    errno=ENOTSUP;return -1;
}
const char *disk_refusal_text(enum disk_refusal r){(void)r;return "supported";}
/* fx-testerlogs round 2: libdisk's read-only raw read, scripted. */
static struct disk_error_info raw_error_info; static unsigned raw_calls; static int raw_fail;
int disk_read_raw(unsigned disk,uint64_t lba,uint32_t count,void *buf)
{
    raw_calls++; memset(&raw_error_info,0,sizeof(raw_error_info));
    if(raw_fail){raw_error_info=(struct disk_error_info){.code=DISK_EIO,.err=EIO,.disk=disk,.lba=lba,.count=count};return DISK_EIO;}
    for(uint32_t i=0;i<count;i++){memset((char *)buf+512u*i,0,512);snprintf((char *)buf+512u*i,512,"disk%u lba%llu",disk,(unsigned long long)(lba+i));}
    return 0;
}
const struct disk_error_info *disk_last_error(void){return &raw_error_info;}
static unsigned native_disk_slot;
int disk_enumerate(struct disk_list *v){
    memset(v,0,sizeof(*v));v->count=DISK_SLOTS;struct disk_entry *d=&v->disk[native_disk_slot];d->disk=native_disk_slot;d->present=d->installable=1;
    strcpy(d->id.model,"Generic disk");strcpy(d->id.serial,"SERIAL");d->id.sector_size=512;d->id.sectors=16*1024*1024;
    if(native_disk_slot>=4){d->id.controller=1;d->id.hardware=0x29228086;d->id.channel=native_disk_slot/2-2;}
    d->partitions=d->volumes=1;d->partition[0]=(struct disk_partition){.type=12,.start=2048,.count=8*1024*1024};
    d->volume[0]=(struct disk_volume){.letter='E',.fs=32,.readonly=true,.partition=1};return 0;
}
static void put(const char *name,const char *bytes,size_t n){char p[1024];snprintf(p,sizeof(p),ST_NATIVE_ROOT "/%s",name);FILE *f=fopen(p,"wb");assert(f);assert(fwrite(bytes,1,n,f)==n);assert(!fclose(f));}
static void directory(const char *name){char p[1024];snprintf(p,sizeof(p),ST_NATIVE_ROOT "/%s",name);assert(!mkdir(p,0700));}
void isodevices_native_files(const uint32_t *portrait)
{
    directory("system");directory("system/assets");directory("dev");
    put("system/assets/ciuki-portrait.xrgb",(const char *)portrait,256*256*4);
    put("dev/media","",0);
}
void isodevices_native_files_finish(void)
{
    assert(!unlink(ST_NATIVE_ROOT "/dev/media"));assert(!rmdir(ST_NATIVE_ROOT "/dev"));
    assert(!unlink(ST_NATIVE_ROOT "/system/assets/ciuki-portrait.xrgb"));
    assert(!rmdir(ST_NATIVE_ROOT "/system/assets"));assert(!rmdir(ST_NATIVE_ROOT "/system"));
}
void native_tests(const uint32_t *portrait)
{
    directory("system");directory("system/assets");directory("SYSTEM");directory("dev");directory("mnt");directory("mnt/d");directory("mnt/d/LICENSES");directory("mnt/e");directory("mnt/e/SYSTEM");directory("mnt/f");
    put("system/assets/ciuki-portrait.xrgb",(const char *)portrait,256*256*4);put("dev/media","",0);
    const char *state="phase=installed release=1111111111111111111111111111111111111111111111111111111111111111 firstboot=pending\n";
    put("mnt/e/SYSTEM/SETUP.STATE",state,strlen(state));
    const char *manifest="{\"boot_image\":{\"files\":[{\"component\":\"system\",\"path\":\"/System/VMM.ELF\",\"size\":4097},{\"component\":\"dos-unified\",\"path\":\"/DOS.IMG\",\"size\":1024}]},\"iso_tree\":[{\"path\":\"SOURCES/CIUKIOS.ZIP\",\"size\":8180}]}";
    put("mnt/d/CDMANIFE.JSN",manifest,strlen(manifest));
    struct st_host h;assert(!st_native_open(&h,61,62));removable=1u<<5;
    {
        native_nic=1;struct ciuki_devices_info *info=calloc(1,sizeof(*info));assert(info);
        info->version=CIUKI_DEVICES_VERSION;info->size=sizeof(*info);
        directory("System");directory("System/hwids");
        const char *ids="{\n\"8086:100e\": \"Intel PRO/1000 MT Desktop Adapter\",\n\"8086:100e:1028:0001\": \"Dell Ethernet Adapter\"\n}\n";
        put("System/hwids/pci-ids.json",ids,strlen(ids));
        pci_database_opens=0;
        for(unsigned i=0;i<32;i++)assert(!h.devices(NULL,info)&&!strcmp(info->devices[0].name,"Dell Ethernet Adapter"));
        assert(pci_database_opens==1);
        native_nic=3;
        for(unsigned i=0;i<32;i++)assert(!h.devices(NULL,info)&&!strcmp(info->devices[0].name,"Intel PRO/1000 MT Desktop Adapter"));
        assert(pci_database_opens==2); /* a different subsystem is a new key */
        assert(!unlink(ST_NATIVE_ROOT "/System/hwids/pci-ids.json"));
        native_nic=4;
        for(unsigned i=0;i<32;i++)assert(!h.devices(NULL,info)&&!strcmp(info->devices[0].name,"e1000"));
        assert(pci_database_opens==3); /* cache a missing database too */
        native_nic=1;assert(!h.devices(NULL,info)&&!strcmp(info->devices[0].name,"Dell Ethernet Adapter"));
        native_nic=2;assert(!h.devices(NULL,info)&&!strcmp(info->devices[0].name,"PC Card Ethernet"));
        assert(pci_database_opens==3);
        native_nic=0;free(info);
        puts("PASS fx-setupnet cached native NIC names (3 opens for 3 identities, repeated refresh and failure): subsystem database match, bound-driver fallback, non-PCI name preserved");
    }
    {
        const char *sample="; Setup answer file sample\n",*licence="source licence\n";
        char bytes[128];size_t length=99;
        put("mnt/d/SETUPINF.TXT",sample,strlen(sample));put("mnt/d/LICENSES/INDEX.TXT",licence,strlen(licence));
        assert(h.file_status&&!h.file_status(NULL,"D:\\"));
        assert(h.file_status(NULL,"D:\\SETUP.INF")==-ENOENT);
        assert(h.read_file(NULL,"D:\\SETUP.INF",bytes,sizeof(bytes),&length)==-ENOENT&&!length);
        assert(!h.read_file(NULL,"D:\\SETUPINF.TXT",bytes,sizeof(bytes),&length)&&length==strlen(sample)&&!memcmp(bytes,sample,length));
        assert(!h.read_file(NULL,"D:\\LICENSES\\INDEX.TXT",bytes,sizeof(bytes),&length)&&length==strlen(licence)&&!memcmp(bytes,licence,length));
        assert(h.read_file(NULL,"D:\\CDMANIFE.JSN",bytes,16,&length)==-EFBIG); /* oversized payload is not absence */
    }
    {
        directory("system/licenses");
        for(unsigned i=0;i<420;i++) {
            char name[96];snprintf(name,sizeof(name),"system/licenses/notice-%04u.txt",i);put(name,"notice\n",7);
        }
        assert(h.list_dir(NULL,"C:\\system\\licenses",NULL,0)==420);
        char (*names)[64]=calloc(420,sizeof(*names));assert(names);
        assert(h.list_dir(NULL,"C:\\system\\licenses",names,256)==-EOVERFLOW);
        assert(h.list_dir(NULL,"C:\\system\\licenses",names,420)==420);
        assert(h.list_dir(NULL,"C:\\system\\licenses",NULL,1)==-EINVAL);
        free(names);
    }
    {
        char name[1024];snprintf(name,sizeof(name),ST_NATIVE_ROOT "/mnt/d/CDMANIFE.JSN");
        struct st_size sizes[SETUP_COMP_COUNT];assert(!h.catalogue(NULL,sizes));
        assert(!unlink(name));assert(h.catalogue(NULL,sizes)==-ENOENT);
        assert(!mkdir(name,0700));assert(h.catalogue(NULL,sizes)==-EISDIR);
        assert(!rmdir(name));put("mnt/d/CDMANIFE.JSN","{",1);assert(h.catalogue(NULL,sizes)==-EINVAL);
        put("mnt/d/CDMANIFE.JSN",manifest,strlen(manifest));
    }
    int32_t offset=0;assert(h.rtc_offset && !h.rtc_offset(h.ctx,&offset) && offset==3600);
    source_time_flags=CIUKI_TIME_RTC_UNSET;
    assert(!h.rtc_offset(h.ctx,&offset) && offset==3600);
    source_time_offset=0; /* read-only fresh CD: kernel still uses UTC0 */
    assert(!h.rtc_offset(h.ctx,&offset) && offset==0);
    struct st_app clock_app={.h=h,.tz=st_zone_find("Europe/Rome")};
    const int64_t walls[]={1794657600,1782907200}; /* 12:00 CET / CEST calendars */
    const int32_t biases[]={3600,7200};
    for (unsigned i=0;i<2;i++) {
        int64_t instant=st_clock_basis(&clock_app,walls[i]);
        assert(instant==walls[i]-biases[i]);
        assert(instant+st_zone_offset(clock_app.tz,60,instant)==walls[i]);
        clock_app.clock_utc=1; assert(st_clock_basis(&clock_app,walls[i])==walls[i]); clock_app.clock_utc=0;
    }
    source_time_flags=0; /* explicit UTC source must preserve its instant */
    assert(h.rtc_offset(h.ctx,&offset)==-ENOTSUP);
    assert(st_clock_basis(&clock_app,walls[0])==walls[0]);
    source_time_flags=CIUKI_TIME_RTC_LOCAL; source_time_offset=3600;
    char data[4096];size_t n=0;
    assert(h.read_file(NULL,"E:\\SYSTEM\\SETUP.STATE",data,sizeof(data),&n)==0&&n==strlen(state));
    assert(h.read_file(NULL,"E:\\SYSTEM\\SETUP.STATE",data,4,&n)==-EFBIG);
    /* Headless hardware report through the production operations. */
    {
        static char text[HR_LINK_MAX]; size_t length=0; char reason[ST_LINK_REASON];
        const struct hr_link_io sender={NULL,link_capture};
        assert(h.report_app&&!hr_link_send(&sender,"native report\n",14,0));
        link_mode=0;assert(h.report_app(NULL,text,sizeof(text),&length,reason)==-ENOENT&&!strcmp(reason,"missing")&&link_spawns==1);
        assert(fcntl(link_pair_fds[0],F_GETFD)==-1&&fcntl(link_pair_fds[1],F_GETFD)==-1);   /* both ends closed */
        link_mode=1;assert(h.report_app(NULL,text,sizeof(text),&length,reason)==-EPERM&&!strcmp(reason,"spawn")&&link_spawns==2);
        assert(fcntl(link_pair_fds[0],F_GETFD)==-1&&fcntl(link_pair_fds[1],F_GETFD)==-1);
        link_mode=2;assert(!h.report_app(NULL,text,sizeof(text),&length,reason)&&length==14&&!memcmp(text,"native report\n",14)&&link_spawns==3);
        assert(fcntl(link_pair_fds[0],F_GETFD)==-1&&fcntl(link_pair_fds[1],F_GETFD)==-1&&link_next==link_count);
    }
    assert(h.write_file(NULL,"E:\\SYSTEM\\SETUP.STATE","bad",3)==-EROFS);
    assert(h.write_file(NULL,"F:\\..\\e\\SYSTEM\\SETUP.STATE","bad",3)==-EROFS);
    assert(h.write_file(NULL,"F:\\..\\..\\SYSTEM\\SETUP.STATE","bad",3)==-EROFS);
    assert(!h.write_file(NULL,"F:\\SETUP.STS","status=complete",15));
    removable=0;assert(h.write_file(NULL,"F:\\SETUP.STS","bad",3)==-EROFS);removable=1u<<5;
    /* fx-testerlogs round 2 (review finding 7): a whole file or nothing. The
     * bytes go to an exclusively created CIUKxxxx.TMP beside the target and
     * replace it with one rename only when written and synced; another
     * program's temporary is never touched. */
    {
        char q[1024],got[64];
        assert(h.publish_file && h.read_sectors);
        put("mnt/f/CIUKILOG.ZIP","earlier",7);put("mnt/f/CIUKILOG.TMP","another program",15);
        assert(!h.publish_file(NULL,"F:\\CIUKILOG.ZIP","complete archive",16,NULL));
        snprintf(q,sizeof(q),ST_NATIVE_ROOT "/mnt/f/CIUKILOG.ZIP");FILE *g=fopen(q,"rb");assert(g);size_t k=fread(got,1,sizeof(got),g);fclose(g);
        assert(k==16 && !memcmp(got,"complete archive",16));
        snprintf(q,sizeof(q),ST_NATIVE_ROOT "/mnt/f/CIUKILOG.TMP");g=fopen(q,"rb");assert(g);k=fread(got,1,sizeof(got),g);fclose(g);
        assert(k==15 && !memcmp(got,"another program",15));
        unsigned temporaries=0;DIR *dir=opendir(ST_NATIVE_ROOT "/mnt/f");assert(dir);struct dirent *e;
        while((e=readdir(dir)))if(!strncmp(e->d_name,"CIUK",4)&&strcmp(e->d_name,"CIUKILOG.TMP")&&strcmp(e->d_name,"CIUKILOG.ZIP"))temporaries++;
        closedir(dir);assert(!temporaries);
        /* Not USB, or the stick removed: refused, the earlier archive kept. */
        assert(h.publish_file(NULL,"E:\\CIUKILOG.ZIP","x",1,NULL)==-EROFS);
        removable=0;assert(h.publish_file(NULL,"F:\\CIUKILOG.ZIP","x",1,NULL)==-EROFS);removable=1u<<5;
        /* A publication that cannot complete (the target is a busy folder): the temporary removed, the target as it was. */
        directory("mnt/f/BUSY.ZIP");directory("mnt/f/BUSY.ZIP/inner");
        assert(h.publish_file(NULL,"F:\\BUSY.ZIP","x",1,NULL)<0);
        struct stat st;snprintf(q,sizeof(q),ST_NATIVE_ROOT "/mnt/f/BUSY.ZIP/inner");assert(!stat(q,&st)&&S_ISDIR(st.st_mode));
        dir=opendir(ST_NATIVE_ROOT "/mnt/f");assert(dir);
        while((e=readdir(dir)))if(!strncmp(e->d_name,"CIUK",4)&&strcmp(e->d_name,"CIUKILOG.TMP")&&strcmp(e->d_name,"CIUKILOG.ZIP"))temporaries++;
        closedir(dir);assert(!temporaries);
        snprintf(q,sizeof(q),ST_NATIVE_ROOT "/mnt/f/CIUKILOG.ZIP");g=fopen(q,"rb");assert(g);k=fread(got,1,sizeof(got),g);fclose(g);
        assert(k==16 && !memcmp(got,"complete archive",16));
        /* Review finding 9: raw sectors through libdisk, read only; its error as a negative errno. */
        uint8_t sector[1024];assert(!h.read_sectors(NULL,0,2048+9,2,sector)&&raw_calls==1&&!strcmp((char *)sector,"disk0 lba2057")&&!strcmp((char *)sector+512,"disk0 lba2058"));
        raw_fail=1;assert(h.read_sectors(NULL,0,2048,1,sector)==-EIO);raw_fail=0;
    }
    /* Production page action -> Rescue builder -> native publisher, real
     * host files. Esc while sync/media is held must leave the previous ZIP
     * byte-for-byte unchanged and remove all owned temporaries. Esc after
     * the atomic rename starts must report the committed archive as saved. */
    for(unsigned pause=1;pause<=3;pause++){
        put("mnt/f/CIUKILOG.ZIP","earlier",7);
        publication_ui=pthread_self();publication_pause=pause;
        publication_waiting=publication_released=publication_synced=publication_renames=0;
        rescue_native_publication(&h,pause);
        publication_pause=0;
        assert(publication_released && publication_renames==(pause==3));
        char name[1024],bytes[8];snprintf(name,sizeof(name),ST_NATIVE_ROOT "/mnt/f/CIUKILOG.ZIP");
        FILE *archive=fopen(name,"rb");assert(archive);size_t got=fread(bytes,1,sizeof(bytes),archive);assert(!fclose(archive));
        if(pause<3)assert(got==7&&!memcmp(bytes,"earlier",7));
        else assert(got==8&&!memcmp(bytes,"PK\3\4",4));
        DIR *dir=opendir(ST_NATIVE_ROOT "/mnt/f");assert(dir);struct dirent *entry;
        while((entry=readdir(dir)))assert(strncmp(entry->d_name,"CIUK",4)||!strcmp(entry->d_name,"CIUKILOG.TMP")||!strcmp(entry->d_name,"CIUKILOG.ZIP"));
        assert(!closedir(dir));
    }
    puts("PASS fx-isocollect R2: Rescue Esc during blocked fsync and media query, syncing/publishing stages, previous ZIP retained, temporary removed, commit result preserved");
    char large[70000];memset(large,'q',sizeof(large));put("mnt/e/SYSTEM/BOOT.LOG",large,sizeof(large));
    /* fx-testerlogs round 3: the raw copy (copy_file) is retired; a file larger than the caller's buffer is -EFBIG. */
    assert(h.read_file(NULL,"E:\\SYSTEM\\BOOT.LOG",data,sizeof(data),&n)==-EFBIG);
    char p[1024];
    assert(!h.read_file(NULL,"E:\\SYSTEM\\SETUP.STATE",data,sizeof(data),&n)&&n==strlen(state)&&!memcmp(data,state,n));
    struct st_size s[SETUP_COMP_COUNT];assert(!h.catalogue(NULL,s));assert(s[0].bytes==4097&&s[0].alloc_bytes==8192&&s[1].bytes==1024&&s[7].bytes==8180);
    struct st_disk d[4];assert(h.disks(NULL,d,4)==1&&d[0].install==ST_INSTALL_DONE&&strlen(d[0].release)==64);
    assert(h.dest_letter(NULL,0)=='E' && !h.dest_letter(NULL,15));
    native_disk_slot=4;
    assert(h.dest_letter(NULL,4)=='E' && !h.dest_letter(NULL,0));
    assert(h.disks(NULL,d,4)==1 && d[0].slot==2 && !d[0].unit && d[0].installable && d[0].hardware==0x29228086);
    native_disk_slot=15;
    assert(h.dest_letter(NULL,15)=='E' && !h.dest_letter(NULL,0));
    assert(h.disks(NULL,d,4)==1 && d[0].slot==7 && d[0].unit==1);
    native_disk_slot=0;
    directory("mnt/e/CiukiOS");directory("mnt/e/CiukiOS/System");directory("mnt/e/CiukiOS/System/Security");
    put("mnt/e/CiukiOS/System/SETUP.STATE",state,strlen(state));
    put("mnt/e/CiukiOS/System/Security/probe","native",6);
    snprintf(p,sizeof(p),ST_NATIVE_ROOT "/mnt/e/SYSTEM/SETUP.STATE");assert(!unlink(p));
    assert(h.disks(NULL,d,4)==1&&d[0].install==ST_INSTALL_DONE&&strlen(d[0].release)==64);
    struct acct_io io;assert(!h.repair_io(NULL,'E',&io));
    assert(!io.read(io.ctx,"probe",data,sizeof(data),&n)&&n==6&&!memcmp(data,"native",6));
    struct st_cd cd;assert(!h.cd(NULL,&cd)&&cd.slot==1&&cd.unit==0&&cd.ready);assert(!h.eject(NULL));assert(h.media_present(NULL)==1);
    struct st_volume v[26];int count=h.volumes(NULL,v,26);assert(count==4);int found=0;for(int i=0;i<count;i++)if(v[i].letter=='F'){assert(v[i].usb&&v[i].writable);found=1;}assert(found);
    uint64_t mem=0;assert(!h.memory(NULL,&mem)&&mem==128*1024);
    uint32_t *pixels=calloc(ST_W*ST_H,4);assert(pixels);
    for(unsigned failure=0;failure<2;failure++){
        if(failure){st_native_close();assert(!st_native_open(&h,61,62));present_errno=EBUSY;}
        int capture[2],saved=dup(2);assert(saved>=0&&!pipe(capture)&&dup2(capture[1],2)==2);close(capture[1]);
        h.present(NULL,pixels,ST_W,ST_H); /* first attempt, including an error */
        present_errno=0;h.present(NULL,pixels,ST_W,ST_H);
        assert(dup2(saved,2)==2);close(saved);
        char lines[512];ssize_t used=read(capture[0],lines,sizeof(lines)-1);assert(used>0);close(capture[0]);lines[used]=0;
        const char *first=strstr(lines,"[setup] first-frame elapsed_ms=");assert(first&&!strstr(first+1,"[setup] first-frame"));
        unsigned long long ms;int result;assert(sscanf(first,"[setup] first-frame elapsed_ms=%llu result=%d",&ms,&result)==2);
        assert(result==(failure?-EBUSY:0));
        assert(!!strstr(lines,"[setup] display present failed")==!!failure);
    }
    free(pixels);assert(presents==4);
    puts("PASS fx-setupshow native: exactly one first-frame elapsed/result record per open, success and failed first present");
    {
        /* Verify the real adapter's centring and wallpaper at every mode,
         * using a unique pixel pattern (away from its pointer overlay). */
        const unsigned modes[][2]={{640,480},{800,600},{1024,768}};
        pixels=malloc(ST_W*ST_H*4);assert(pixels);
        for(unsigned n=0;n<ST_W*ST_H;n++)pixels[n]=n;
        for(unsigned m=0;m<3;m++){
            st_native_close();native_width=modes[m][0];native_height=modes[m][1];
            assert(!st_native_open(&h,61,62));h.present(NULL,pixels,ST_W,ST_H);
            unsigned ox=(native_width-ST_W)/2,oy=(native_height-ST_H)/2;
            for(unsigned y=0;y<ST_H;y++)for(unsigned x=0;x<ST_W;x++) {
                if(x>=ST_W/2&&x<ST_W/2+7&&y>=ST_H/2&&y<ST_H/2+12)continue;
                assert(native_surface[(size_t)(oy+y)*native_width+ox+x]==pixels[y*ST_W+x]);
            }
            if(ox&&oy)assert(native_surface[0]==ST_BACKGROUND);
        }
        free(pixels);st_native_close();native_width=800;native_height=600;
        assert(!st_native_open(&h,61,62));
        puts("PASS fx-setupui native centring: 640x480, 800x600, 1024x768, exact renderer pixels and wallpaper");
    }
    {
        /* Execute app.c's actual first UI turn, including the production
         * native EAGAIN adapter, framebuffer copy and nanosleep idle. */
        st_native_close();assert(!st_native_open(&h,61,62));
        pixels=calloc(ST_W*ST_H,4);assert(pixels);
        struct du_ui *ui=calloc(1,sizeof(*ui));assert(ui);
        struct st_app *app=calloc(1,sizeof(*app));assert(app);
        du_init(ui,pixels,ST_W,ST_H);ui->focused_window=1;
        app->ui=ui;app->h=h;app->power_seen=5;st_goto(app,ST_PAGE_WELCOME);
        assert(ui->dirty);
        setup_native_host_begin();first_turn=1;
        unsigned painted=presents;
        assert(st_turn(app)==0 && !app->quit && app->page==ST_PAGE_WELCOME && !ui->dialog.kind);
        assert(input_reads==1 && presents==painted+1 && idle_calls==1 && !ui->dirty);
        assert(st_turn(app)==0 && !app->quit && app->page==ST_PAGE_WELCOME && !ui->dialog.kind);
        assert(input_reads==2 && presents==painted+1 && idle_calls==2 && !ui->dirty);
        first_turn=0;setup_native_host_finish();
        st_free(app);free(app);free(ui);free(pixels);
        puts("PASS fx-setupshow first UI turn: production empty grant EAGAIN, native adapter, Welcome present without input, continued execution, one 10 ms nanosleep per turn, no idle repaint");
    }
    assert(!h.reboot(NULL)&&power_calls==1);
    struct ciuki_power_status ps={0};assert(!h.power_status(NULL,&ps)&&ps.shutdown_requests==5&&ps.size==sizeof(ps));
    assert(!h.power_off(NULL)&&power_calls==2);
    power_errno=EBUSY;assert(h.power_off(NULL)==-EBUSY && h.reboot(NULL)==-EBUSY);
    power_query_result=CIUKI_POWER_STOPPED|CIUKI_POWER_UNCERTAIN;
    assert(h.power_query(NULL)==power_query_result);
    power_errno=0;power_query_result=0;st_native_close();
    const char *invalid[]={"{}","{\"x\":01}","{\"x\":1,}","{\"x\":true garbage}","{\"x\":\"unterminated}","{\"path\":\"/bad\",\"component\":\"system\",\"size\":18446744073709551615}",
        "{\"path\":\"/bad\",\"component\":\"system\",\"size\":1,\"system_component\":1}",
        "{\"path\":\"/bad\",\"component\":\"system\",\"size\":1,\"system_component\":\"true\"}",
        "{\"path\":\"/bad\",\"component\":\"system\",\"size\":1,\"system_component\":true,\"system_component\":false}",
        "{\"path\":\"/bad\",\"component\":\"\",\"size\":1,\"system_component\":true}",
        "{\"path\":\"/bad\",\"size\":1,\"system_component\":true}",
        "{\"path\":\"/bad\",\"component\":\"unknown\",\"size\":1,\"system_component\":false}"};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++){FILE *in=tmpfile();assert(in);fputs(invalid[i],in);rewind(in);assert(st_manifest_sizes(in,s)<0);fclose(in);}
    /* Every emitted id uses its configuration property, in both layouts and
     * either member order. A future mandatory id needs no mapper edit. */
    const char *ids=getenv("CIUKI_TEST_CD_COMPONENTS");assert(ids&&*ids);
    for(const char *c=ids;*c;){
        const char *e=strchr(c,',');size_t k=e?(size_t)(e-c):strlen(c);
        const char *colon=memchr(c,':',k);assert(colon);int required=colon[1]=='t';
        size_t n=(size_t)(colon-c);assert(n&&n<64);
        for(unsigned layout=0;layout<2;layout++)for(unsigned order=0;order<2;order++){
            char line[512],fields[160];
            if(order)snprintf(fields,sizeof(fields),"\"component\":\"%.*s\",\"system_component\":%.*s",(int)n,c,(int)(k-n-1),colon+1);
            else snprintf(fields,sizeof(fields),"\"system_component\":%.*s,\"component\":\"%.*s\"",(int)(k-n-1),colon+1,(int)n,c);
            snprintf(line,sizeof(line),"{\"components\":{\"rows\":[{\"id\":\"test\",\"system_component\":true}]},\"boot_image\":{\"image_layout\":%u,\"files\":[{\"path\":\"/a\",\"component\":\"system\",\"size\":1},{\"path\":\"/b\",%s%s,\"size\":4097}]}}",layout,fields,layout ? ",\"physical_path\":\"/CiukiOS/System/b\"" : "");
            FILE *in=tmpfile();assert(in);fputs(line,in);rewind(in);
            if(st_manifest_sizes(in,s)){fprintf(stderr,"manifest component not classified: %.*s\n",(int)n,c);assert(0);}
            assert(s[0].files==(unsigned)(required||!strncmp(c,"system:",7)?2:1));
            if(required)assert(s[0].bytes==4098&&s[0].alloc_bytes==12288);
            fclose(in);
        }
        c+=k;if(*c==',')c++;
    }
    puts("PASS production VFS adapter, USB provenance, streaming logs, manifest sizes, generic inventories");
}
