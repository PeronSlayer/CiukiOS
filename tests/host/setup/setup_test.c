#include "../desktop/tabnav_walk.h"
/* SPDX-License-Identifier: MIT */
#include "../../../apps/setup/setup.h"
#include "../../../apps/setup/native.h"
#include "../../../sdk/libsetup/fake/fake.h"
#include "../../../apps/hwreport/textframe.h"
#include "../../../apps/accounts/accounts.h"
#include "../../../apps/accounts/production.h"
#include "../../../apps/sysrecovery/recovery_set.h"   /* fx-bc-st2 */
#include "../../../apps/sysrecovery/recovery.h"
#include <ciuki/sha256.h>
#include <ciuki/bootstat.h>   /* fx-testerlogs round 2: the raw boot status fixture */
#include "../../../apps/hwreport/bundle.h"   /* hr_crc32_update for the black-box fixture */
#include <ciuki/intl.h>
#include <sys/stat.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void native_tests(const uint32_t *portrait);
void link_tests(void);
int setup_publication_input(struct ciuki_input_event *);
void *__real_malloc(size_t);
void *__real_calloc(size_t,size_t);
static unsigned fail_allocation, allocation;
void *__wrap_malloc(size_t n) { if(fail_allocation && ++allocation==fail_allocation)return NULL;return __real_malloc(n); }
void *__wrap_calloc(size_t n,size_t s) { if(fail_allocation && ++allocation==fail_allocation)return NULL;return __real_calloc(n,s); }
#ifdef CIUKI_ISO_SETUP
#include "../isodevices/device_fixture.h"
#include "../../../apps/setup/native.h"
static bool iso_setup_live;
static struct st_host iso_native;
void isodevices_native_files(const uint32_t *);
void isodevices_native_files_finish(void);
bool isodevices_setup_live(void) {return iso_setup_live;}
void setup_native_host_begin(void);
void setup_native_host_finish(void);
int setup_native_host_input(struct ciuki_input_event *,uint32_t);
#endif
static struct st_app a;
static struct du_ui ui;
static uint32_t pixels[ST_W*ST_H], portrait[256*256];
static const char *folder;
static const char valid[]="[Setup]\nVersion=2\nAcceptLicences=yes\nEraseDisk=yes\nDisk=auto\nReinstall=no\nComponents=dos,windows,netsurf,games,devtools,soundfont,sources\nUserName=Ciuki\nComputerName=CIUKI-PC\nKeyboard=us\nTimeZone=+01:00\nClock=local\nNetwork=dhcp\nIPX=yes\nRestart=wait\n";
struct fixture {
    struct st_disk disks[16]; int disks_n;
    struct st_volume volumes[4]; int volumes_n;
    const char *cd_inf, *usb_inf;
    unsigned reads, writes, enumerations, dialogs, frames;
    int refusal, no_nic, media, reboot, eject, cancel_on_copy;
    /* ACPI power button: kernel request count, power-off calls/failure and
     * how the scripted user answers Setup's power dialog. */
    uint32_t power_requests; int power_off, power_fail, power_on_copy, power_confirm, power_moved, hold_power, hold_dialogs;
    unsigned power_dialogs, copy_power_dialogs, power_kept; int no_error_frame;
    int power_busy, power_error, power_progress, power_queries;
    uint64_t now;
    /* report_app fake: result and reason to return, the text it produces, calls. */
    int report_result, no_report_hook; unsigned report_calls; const char *report_reason, *report_text;
    char records[8192], written[1024], last_path[128], first_path[128];
    /* sec-user-02: entropy failures, the repair store directory per letter. */
    int entropy_fail; unsigned entropy_calls; char repair_root[512]; char repair_letter;
    /* fx-testerlogs: an installed system's logs on E: (legacy or native layout) and the ZIP written. */
    int installed, installed_native; unsigned char *zip; size_t zip_length;
    /* Round 2: published files (whole archives only), a failing publication,
     * raw sector reads of the installed partition and an unreadable sector. */
    unsigned publishes, raw_reads; int publish_error, raw_error_sector, zip_in_place;
    /* Round 3 (review-testerlogs-2): an unreadable crash report, a failing
     * profile-root listing, an "IBM" account, the collection's dialogs. */
    int crash_error, profiles_error, profile_ibm, cancel_on_collect, decline_collect;
    int cd_answer_error, usb_answer_error, source_error, answer_root_error, answer_stat_error;
    int catalogue_error, release_error, licence_list_error, licence_text_error;
    const char *component_manifest;
    unsigned licence_inventory;int licence_changed;
    unsigned collect_dialogs, progress_seen; char collect_text[800];
    /* Round 4: the USB writing's progress steps and a Cancel during it; a
     * native LOGS folder whose listing fails while its files are readable. */
    unsigned write_steps, cancel_on_write, saving_seen; int native_logs_error;
    unsigned native_publication, syncing_seen, publishing_seen;
    unsigned uploads;
} f;
static void tap(unsigned code){st_key(&a,code,1);st_key(&a,code,0);}
static uint64_t mono(void *c){return ((struct fixture *)c)->now;}
static int64_t rtc(void *c){(void)c;return 1792713600;}
static int mem(void *c,uint64_t *k){(void)c;*k=128*1024;return 0;}
static int fb(void *c,unsigned *w,unsigned *h,unsigned *b){(void)c;*w=640;*h=480;*b=32;return f.refusal==ST_STOP_VIDEO ? -1:0;}
static int dev(void *c,struct ciuki_devices_info *d){(void)c;
if(d->version!=CIUKI_DEVICES_VERSION || d->size!=sizeof(*d))return -EINVAL;
#ifdef CIUKI_ISO_SETUP
if(iso_setup_live){iso_detect_snapshot(d);return 0;}
#endif
strcpy(d->cpu_brand,"Generic i686 CPU");d->count=1;d->devices[0].class_id=CIUKI_DEVICE_NETWORK;d->devices[0].state=f.no_nic?CIUKI_DEVICE_ABSENT:CIUKI_DEVICE_READY;strcpy(d->devices[0].name,"Generic PCI Ethernet");return 0;}
static int display(void *c,struct ciuki_display_info *d){(void)c;d->width=640;d->height=480;d->bpp=32;d->vbe_version=0x200;strcpy(d->product,"Generic software display");return 0;}
static int disks(void *c,struct st_disk *out,unsigned cap){(void)c;assert(cap>=4);f.enumerations++;memcpy(out,f.disks,sizeof(f.disks));return f.disks_n;}
static int volumes(void *c,struct st_volume *out,unsigned cap){(void)c;assert(cap>=4);memcpy(out,f.volumes,sizeof(f.volumes));return f.volumes_n;}
static int cd(void *c,struct st_cd *out){(void)c;*out=(struct st_cd){.present=1,.ready=f.refusal!=ST_STOP_NO_CD};strcpy(out->model,"Generic ATAPI CD");return 0;}
static int sizes(void *c,struct st_size *out){(void)c;if(f.catalogue_error)return f.catalogue_error;
    if(f.component_manifest){FILE *m=tmpfile();assert(m);size_t n=strlen(f.component_manifest);assert(fwrite(f.component_manifest,1,n,m)==n);rewind(m);int e=st_manifest_sizes(m,out);assert(!fclose(m));return e;}
    for(unsigned i=0;i<SETUP_COMP_COUNT;i++)out[i]=(struct st_size){.known=1,.bytes=1024*1024*(i+1),.files=10*(i+1)};return 0;}
static int release(void *c,char *out,size_t cap){(void)c;if(f.release_error)return f.release_error;snprintf(out,cap,"%064d",1);return 0;}
/* fx-testerlogs: the installed system (partition E:, disk 0:0) as Rescue reads it. */
static const char *installed_file(const char *path){
    const char *logs=f.installed_native ? "E:\\CiukiOS\\System\\Logs\\" : "E:\\SYSTEM\\LOGS\\";
    size_t k=strlen(logs);
    if(!strncmp(path,logs,k)){
        const char *leaf=path+k;
        if(!strcmp(leaf,"BOOT.LOG"))return "[blackbox] [power] shutdown stage=volumes kind=off\nCiuki VMM F0 build 9\n[hangdiag] previous boot: hardware watchdog reset end=2 phase=2\n"
            "[net] dhcp state=bound ip=192.168.1.9 gw=192.168.1.1\n[display] recovery step=hardware-reset result=0\n"
            "[storage] shutdown busy drive=C holder=namespace pid=9 process=files owner=Mario file=/CiukiOS/Users/Mario/Documents/lettera.doc result=-5\n";   /* round 4: real formats */
        if(!strcmp(leaf,"BOOT1.LOG"))return "Ciuki VMM F0 build 8\n[power] previous shutdown stopped at stage=disk kind=off stages=9 final=1\n[ata] count=2\n";
        if(!strcmp(leaf,"SCANDISK.LOG"))return "ScanDisk lost fragment /CiukiOS/Users/Mario/foto.jpg\n";
        /* Round 2: a report held for a profile-less session (LOGS\Users\u<uid>). */
        if(!strcmp(leaf,"Users\\u000003e8\\WCRASH0.TXT"))return "CiukiOS crash sequence=3\nExecutable: Lettera_Mario.exe\nPID: 31 TID: 31\nException: c0000005\n";
        if(!strcmp(leaf,"CRASH0.TXT"))return "CiukiOS crash sequence=1\n";   /* round 3: read through crash_error */
        return NULL;
    }
    /* Round 2: a profile's own crash report (sec-sysvc A1-10) and its private browser log. */
    if(!strcmp(path,"E:\\CiukiOS\\Users\\Mario\\Local Settings\\Application Data\\CiukiOS\\Logs\\CRASH1.TXT"))
        return "CiukiOS crash sequence=7\nExecutable: Fattura Giulia.exe\nPID: 40 TID: 41\nNative fault\nProgram: Fattura Giulia.exe (PID 40, thread 41)\n";
    if(!strcmp(path,"E:\\CiukiOS\\Users\\Mario\\Local Settings\\Application Data\\CiukiOS\\Logs\\NETSURF.LOG"))return "fetch https://private.example.cloud/\n";
    /* Round 3 (P1-2): an installed game's crash and a private program's. */
    if(!strcmp(path,"E:\\CiukiOS\\Users\\Mario\\Local Settings\\Application Data\\CiukiOS\\Logs\\CRASH2.TXT"))
        return "CiukiOS crash sequence=8\nExecutable: hl.exe\nPID: 50 TID: 50\nNative fault\n";
    if(!strcmp(path,"E:\\CiukiOS\\Users\\Mario\\Local Settings\\Application Data\\CiukiOS\\Logs\\CRASH3.TXT"))
        return "CiukiOS crash sequence=9\nExecutable: diario_privato.exe\nPID: 51 TID: 51\nNative fault\n";
    if(!strcmp(path,f.installed_native ? "E:\\CiukiOS\\System\\BUILD.TXT" : "E:\\SYSTEM\\BUILD.TXT"))return "schema=1\nsource_commit=unknown\n";
    /* fx-updatedist round 8 (review r7 finding 3): the update folder is the physical \SYSTEM\UPDATE on both layouts */
    if(!strcmp(path,"E:\\SYSTEM\\UPDATE\\BASE.TXT"))return "9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08\n";
    return NULL;
}
static int read_file(void *c,const char *path,char *out,size_t cap,size_t *length){
    (void)c;f.reads++;const char *text=NULL;
    if(strstr(path,"licenses\\GPL.TXT")&&f.licence_text_error)return f.licence_text_error;
    if(!strcmp(path,"D:\\SETUP.INF") && (f.cd_answer_error || f.source_error))return f.cd_answer_error ? f.cd_answer_error : f.source_error;
    if(!strcmp(path,"F:\\SETUP.INF") && f.usb_answer_error)return f.usb_answer_error;
    if(!strcmp(path,"D:\\LICENSES\\INDEX.TXT") && f.source_error)return f.source_error;
    if(!strcmp(path,"D:\\SETUP.INF"))text=f.cd_inf;
    if(!strcmp(path,"F:\\SETUP.INF"))text=f.usb_inf;
    if(!strcmp(path,"C:\\system\\licenses\\GPL.TXT"))text="GNU General Public License version 2\nOrigin: Free Software Foundation\n";
    if(!strcmp(path,"D:\\LICENSES\\INDEX.TXT"))text="L0001.TXT  aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa  123  payload:/system/licenses/GPL.TXT\n";
    if(!strcmp(path,"C:\\SYSTEM\\BUILD.TXT"))text="schema=1\nsource_commit=aaaa\nbuild_date=2026-10-23T00:00:00Z\n";
    if(!strcmp(path,"D:\\LICENSES\\SOURCES.TXT"))text="Corresponding source archives: \\SOURCES\\CIUKIOS.ZIP\n";
    if(f.installed && !text)text=installed_file(path);
    if(text && f.crash_error && strstr(path,"LOGS\\CRASH0.TXT"))return f.crash_error;
    if(text && f.crash_error && strstr(path,"Logs\\CRASH0.TXT"))return f.crash_error;
    if(!text)return -ENOENT;
    *length=strlen(text);if(*length>cap)return -EFBIG;memcpy(out,text,*length);return 0;
}
static int file_status(void *c,const char *path){
    (void)c;
    if(path[0]=='D' && f.source_error)return f.source_error;
    if(!strcmp(path,"D:\\") && f.answer_root_error)return f.answer_root_error;
    if(!strcmp(path,"D:\\SETUP.INF") && f.answer_stat_error)return f.answer_stat_error;
    if(!strcmp(path,"D:\\") || !strcmp(path,"F:\\"))return 0;
    if(!strcmp(path,"D:\\SETUP.INF"))return f.cd_inf || f.cd_answer_error ? 0 : -ENOENT;
    if(!strcmp(path,"F:\\SETUP.INF"))return f.usb_inf || f.usb_answer_error ? 0 : -ENOENT;
    return -ENOENT;
}
static int write_file(void *c,const char *path,const char *text,size_t length){
    (void)c;assert(path[0]=='F' && path[1]==':');f.writes++;
    if(strstr(path,"CIUKILOG.ZIP")){f.zip_in_place++;free(f.zip);f.zip=malloc(length);assert(f.zip);memcpy(f.zip,text,length);f.zip_length=length;}
    snprintf(f.last_path,sizeof(f.last_path),"%s",path);if(f.writes==1)snprintf(f.first_path,sizeof(f.first_path),"%s",path);
    if(length>=sizeof(f.written))length=sizeof(f.written)-1;memcpy(f.written,text,length);f.written[length]=0;return 0;
}
/* fx-testerlogs round 2: publication replaces the earlier archive only when
 * it succeeds (production: native.c publish_file, tests/host/setup/native_test.c). */
static int publish_file(void *c,const char *path,const char *text,size_t length,const struct st_write_progress *progress){
    (void)c;assert(path[0]=='F' && path[1]==':');f.publishes++;
    if(f.publish_error)return f.publish_error;
    /* Round 4 (review-testerlogs-3 finding 11): the writing reports progress
     * in chunks and stops at Cancel with nothing published. */
    for(size_t at=0;progress&&at<length;){
        size_t take=length-at<65536?length-at:65536;at+=take;f.write_steps++;
        if(progress->step)progress->step(progress->ctx,ST_WRITE_SAVING,at,length);
        if(strstr(a.status_line,"Saving CIUKILOG.ZIP"))f.saving_seen++;
        if(f.cancel_on_write&&f.write_steps>=f.cancel_on_write&&progress->cancel)*progress->cancel=1;
        if(progress->cancel&&*progress->cancel)return -ECANCELED;
    }
    if(progress&&progress->step){
        progress->step(progress->ctx,ST_WRITE_SYNCING,length,length);
        if(progress->cancel&&*progress->cancel)return -ECANCELED;
        progress->step(progress->ctx,ST_WRITE_PUBLISHING,length,length);
        if(progress->cancel&&*progress->cancel)return -ECANCELED;
    }
    if(strstr(path,"CIUKILOG.ZIP")){free(f.zip);f.zip=malloc(length);assert(f.zip);memcpy(f.zip,text,length);f.zip_length=length;}
    snprintf(f.last_path,sizeof(f.last_path),"%s",path);return 0;
}
/* The installed partition E: (disk 0:0, LBA 2048): FAT32 boot sector,
 * black-box descriptor, boot status and three ring records. */
static uint8_t raw_image[160][512];
static void raw_put32(uint8_t *b,uint32_t v){b[0]=(uint8_t)v;b[1]=(uint8_t)(v>>8);b[2]=(uint8_t)(v>>16);b[3]=(uint8_t)(v>>24);}
static void raw_fixture(void){
    memset(raw_image,0,sizeof(raw_image));
    uint8_t *b=raw_image[0];b[12]=2;b[14]=160;b[48]=1;b[50]=6;b[510]=0x55;b[511]=0xaa;
    uint8_t *d=raw_image[8];memcpy(d,"CBB1",4);raw_put32(d+4,1);raw_put32(d+8,32);raw_put32(d+12,128);raw_put32(d+508,hr_crc32_update(0,d,508));
    struct bootstat_record r={.state=1,.version=BOOTSTAT_VERSION,.active=1u<<BOOTSTAT_DISPLAY,.blamed=1u<<BOOTSTAT_DISPLAY,.failures=2,.boots=41,.completed=39};
    r.fail_count[BOOTSTAT_DISPLAY]=2;bootstat_encode(raw_image[9],&r);
    static const char *const text[]={"[display] recovery step=hardware-reset result=-5 owner=Mario\n","[3d] probe result=ok reason=none error=0\n[net] dhcp ip=192.168.1.9\n",
        "[power] shutdown stage=volumes kind=off\n"};
    for(unsigned i=0;i<3;i++){
        uint8_t *q=raw_image[32+i];size_t n=strlen(text[i]);memcpy(q,"CBR1",4);raw_put32(q+4,i+1);q[12]=(uint8_t)n;memcpy(q+16,text[i],n);
        raw_put32(q+508,hr_crc32_update(0,q,508));
    }
}
static int read_sectors(void *c,unsigned disk,uint64_t lba,uint32_t count,void *buf){
    (void)c;f.raw_reads++;assert(disk==0 && lba>=2048);
    for(uint32_t i=0;i<count;i++){
        uint64_t rel=lba-2048+i;
        if(f.raw_error_sector && rel==(uint64_t)f.raw_error_sector)return -EIO;
        if(rel<160)memcpy((uint8_t *)buf+512u*i,raw_image[rel],512);else memset((uint8_t *)buf+512u*i,0,512);
    }
    return 0;
}
static int list(void *c,const char *path,char (*out)[64],unsigned cap){
    (void)c;
    if(!strcmp(path,"C:\\system\\licenses")&&f.licence_list_error)return f.licence_list_error;
    if(!strcmp(path,"C:\\system\\licenses")&&f.licence_inventory) {
        unsigned n=f.licence_inventory-(out&&f.licence_changed?1:0);
        if(out) {
            if(cap<n)return -EOVERFLOW;
            for(unsigned i=0;i<n;i++)snprintf(out[i],64,"notice-%04u.txt",i);
        } else assert(!cap);
        return (int)n;
    }
    if(!out) { assert(!cap&&!strcmp(path,"C:\\system\\licenses"));return 1; }
    assert(cap);
    if(f.installed && !strncmp(path,"E:\\",3)){
        if(!strcmp(path,"E:\\CiukiOS\\System\\Logs") && !f.installed_native)return -ENOENT;
        if(!strcmp(path,"E:\\CiukiOS\\System\\Logs") && f.native_logs_error)return f.native_logs_error;
        if(!strcmp(path,"E:\\CiukiOS\\System\\Logs") || !strcmp(path,"E:\\SYSTEM\\LOGS")){
            strcpy(out[0],"BOOT.LOG");strcpy(out[1],"BOOT1.LOG");strcpy(out[2],"SCANDISK.LOG");strcpy(out[3],"SSH.LOG");strcpy(out[4],"Users");
            if(f.crash_error){strcpy(out[5],"CRASH0.TXT");return 6;}
            return 5;
        }
        if(!strcmp(path,"E:\\CiukiOS\\System\\Logs\\Users") || !strcmp(path,"E:\\SYSTEM\\LOGS\\Users")){strcpy(out[0],"u000003e8");return 1;}
        if(!strcmp(path,"E:\\CiukiOS\\System\\Logs\\Users\\u000003e8") || !strcmp(path,"E:\\SYSTEM\\LOGS\\Users\\u000003e8")){strcpy(out[0],"WCRASH0.TXT");return 1;}
        if(!strcmp(path,"E:\\CiukiOS\\Users")){if(f.profiles_error)return f.profiles_error;strcpy(out[0],"Mario");strcpy(out[1],"Default");if(f.profile_ibm){strcpy(out[2],"IBM");return 3;}return 2;}
        if(!strcmp(path,"E:\\CiukiOS\\Users\\Mario\\Local Settings\\Application Data\\CiukiOS\\Logs")){
            strcpy(out[0],"CRASH1.TXT");strcpy(out[1],"NETSURF.LOG");strcpy(out[2],"CRASH2.TXT");strcpy(out[3],"CRASH3.TXT");return 4;}
        /* Round 3 (P1-2): a game installed under the program roots of the installed disk. */
        if(!strcmp(path,"E:\\Program Files")){strcpy(out[0],"Valve");return 1;}
        if(!strcmp(path,"E:\\Program Files\\Valve")){strcpy(out[0],"hl.exe");strcpy(out[1],"hl.cfg");return 2;}
        /* Class audit (round 3): the private program also sits on the Windows folder's own Desktop
         * and in a Windows 98 profile; per-user folders give no provenance. */
        if(!strcmp(path,"E:\\WINDOWS")){strcpy(out[0],"Desktop");strcpy(out[1],"Profiles");strcpy(out[2],"SYSTEM");return 3;}
        if(!strcmp(path,"E:\\WINDOWS\\Desktop")){strcpy(out[0],"diario_privato.exe");return 1;}
        if(!strcmp(path,"E:\\WINDOWS\\Profiles")){strcpy(out[0],"Mario");return 1;}
        if(!strcmp(path,"E:\\WINDOWS\\Profiles\\Mario")){strcpy(out[0],"diario_privato.exe");return 1;}
        if(!strcmp(path,"E:\\WINDOWS\\SYSTEM")){strcpy(out[0],"opengl32.dll");return 1;}
        return -ENOENT;
    }
    strcpy(out[0],"GPL.TXT");return 1;
}
static int report_app(void *c,char *buffer,size_t cap,size_t *length,char reason[24]){
    (void)c;f.report_calls++;assert(cap>=HR_LINK_MAX);
    if(f.report_result){snprintf(reason,24,"%s",f.report_reason);return f.report_result;}
    size_t n=strlen(f.report_text);memcpy(buffer,f.report_text,n);*length=n;return 0;
}
static void record(void *c,const char *line){(void)c;size_t k=strlen(f.records);snprintf(f.records+k,sizeof(f.records)-k,"%s\n",line);}
static int eject(void *c){(void)c;f.eject++;return 0;}
static int media(void *c){(void)c;return f.media;}
static int power_result(void){if(f.power_busy){f.power_busy--;return -EBUSY;}return f.power_error;}
static int reboot(void *c){(void)c;f.reboot++;return power_result();}
static int power_off(void *c){(void)c;f.power_off++;return f.power_fail?-EIO:power_result();}
static int power_query(void *c){(void)c;f.power_queries++;return f.power_progress;}
static int power_status(void *c,struct ciuki_power_status *s){
    (void)c;assert(s->version==CIUKI_POWER_VERSION&&s->size==sizeof(*s));
    s->provider=CIUKI_POWER_PROVIDER_ACPI;s->shutdown_requests=f.power_requests;return 0;
}
static char letter(void *c,unsigned disk){(void)disk;(void)c;return 'E';}
static int entropy(void *c,void *out,size_t n){(void)c;f.entropy_calls++;if(f.entropy_fail)return -EAGAIN;for(size_t i=0;i<n;i++)((uint8_t *)out)[i]=(uint8_t)(f.entropy_calls*31u+i*7u+1u);return 0;}
static struct acct_posix_io repair_posix;
static int repair_io(void *c,char l,struct acct_io *out){(void)c;if(!f.repair_root[0]||l!=f.repair_letter)return -ENOENT;return acct_io_posix(&repair_posix,f.repair_root,out);}
/* fx-bc-st2: drive paths of the System Recovery scenario below <folder>/<letter>. */
static int native_path(void *c,const char *dos,char *out,size_t cap){
    (void)c;if(strlen(dos)<3||dos[1]!=':')return -EINVAL;
    int n=snprintf(out,cap,"%s/%c/",folder,dos[0]);
    for(const char *p=dos+3;*p&&n>0&&(size_t)n<cap-1;p++)out[n++]=*p=='\\'?'/':*p;
    if(n<0||(size_t)n>=cap)return -ENAMETOOLONG;out[n]=0;return 0;
}
static void frame(const char *name){
    st_render(&a);tabnav_walk(&ui,name);char path[1024];snprintf(path,sizeof(path),"%s/%s.frame",folder,name);
    FILE *fp=fopen(path,"wb");assert(fp);assert(fwrite(pixels,4,ST_W*ST_H,fp)==ST_W*ST_H);assert(!fclose(fp));
}
static void present(void *c,const uint32_t *p,int w,int h){(void)c;(void)p;assert(w==ST_W&&h==ST_H);f.frames++;}
/* Dialog input is delivered through the ordinary toolkit route. Every
 * retry dialog is captured and checked before sending its default key. */
static int input(void *c,struct ciuki_input_event *out,unsigned cap){
#ifdef CIUKI_ISO_SETUP
    if(iso_setup_live)return iso_native.input(NULL,out,cap);
#endif
    (void)c;assert(cap>=1);
    /* Finalisation must drain input even inside one 50 ms repaint interval. */
    if(!f.native_publication)f.now+=60000000;
    if(f.native_publication&&a.collecting&&!ui.dialog.kind){
        if(strstr(a.status_line,"Syncing the ZIP"))f.syncing_seen++;
        if(strstr(a.status_line,"Publishing CIUKILOG.ZIP"))f.publishing_seen++;
        int stage=setup_publication_input(out);
        if(stage){
            assert((stage==1&&strstr(a.status_line,"Syncing the ZIP")) ||
                   (stage>1&&strstr(a.status_line,"Publishing CIUKILOG.ZIP")));
            return 1;
        }
    }
    /* fx-testerlogs round 3 (P2-12): the collection's progress, Cancel by Esc. */
    if(!ui.dialog.kind && strstr(a.status_line,"Collecting logs:")){
        f.progress_seen++;
        if(f.cancel_on_collect){f.cancel_on_collect=0;*out=(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=DU_KEY_ESC,.value=1};return 1;}
    }
    if(ui.dialog.kind && strstr(ui.dialog.text,"Estimated size")){
        f.collect_dialogs++;snprintf(f.collect_text,sizeof(f.collect_text),"%s",ui.dialog.text);
        if(f.decline_collect){*out=(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=DU_KEY_ESC,.value=1};return 1;}
    }
    if(ui.dialog.kind){
        if(f.hold_dialogs)return 0;
        if(ui.dialog.id==ST_DLG_POWER){
            f.power_dialogs++;
            if(f.hold_power)return 0;
            if(a.executing){
                assert(strstr(ui.dialog.text,"installation is incomplete")&&strstr(ui.dialog.text,"Exit Setup and power off?"));
                if(!f.copy_power_dialogs++)frame("power-during-copy");
                /* The warning defaults to continuing: confirming takes a move. */
                if(f.power_confirm&&!f.power_moved){f.power_moved=1;*out=(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=DU_KEY_LEFT,.value=1};return 1;}
            }
            *out=(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=DU_KEY_ENTER,.value=1};return 1;
        }
        if(ui.dialog.id==ST_DLG_ERROR){
            f.dialogs++;if(a.power_pending)f.power_kept++;
            if(a.error.attempt){assert(strstr(ui.dialog.text,"Attempt"));assert(ui.dialog.count==(a.error.retryable && a.error.attempt<5?2u:1u));}
            if(!f.no_error_frame)frame(ui.dialog.count==2?"error-retry":"error-cancel");
        }
        *out=(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=DU_KEY_ENTER,.value=1};return 1;
    }
    if(f.power_on_copy && a.page==ST_PAGE_COPY && a.progress.phase==SETUP_PHASE_COPY){f.power_on_copy=0;f.power_requests++;return 0;}
    if(f.cancel_on_copy && a.page==ST_PAGE_COPY && a.progress.phase==SETUP_PHASE_COPY){
        f.cancel_on_copy=0;st_action(&a,ST_ID_CANCEL);
        /* Cancellation defaults to Continue: move to Cancel first. */
        *out=(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=DU_KEY_LEFT,.value=1};return 1;
    }
    return 0;
}
static void idle(void *c,uint64_t ns){(void)c;f.now+=ns;}
static void entered(void *c){(void)c;assert(a.page==ST_PAGE_COPY&&a.execute_calls==1&&a.plan_ok);assert(setup_fake.prepare_calls==1);}
static void fixture(void){
    free(f.zip);memset(&f,0,sizeof(f));setup_fake_reset();f.now=1000000000;f.media=1;
    /* fx-testerlogs round 3: the Hardware Report the rescue collection generates itself. */
    f.report_text="CiukiOS Hardware Report\nCIUKIREP.TXT\n\n[CPU]\nVendor: GenuineIntel\nBrand: Generic i686 CPU\n\n[SMBIOS]\nVendor: IBM\nProduct: 2647LG4\nBIOS vendor: IBM\n";
    f.disks_n=1;f.disks[0]=(struct st_disk){.present=1,.sectors=16ull*1024*1024,.sector_size=512,.installable=1,.part_count=2};
    strcpy(f.disks[0].model,"GENERIC ATA");strcpy(f.disks[0].serial,"DISK-0001");
    f.disks[0].parts[0]=(struct st_part){.type=0x0c,.start=2048,.count=4*1024*1024,.letter='E'};strcpy(f.disks[0].parts[0].label,"OLD-DATA");
    f.disks[0].parts[1]=(struct st_part){.type=0x07,.start=4196352,.count=4*1024*1024,.letter='G'};strcpy(f.disks[0].parts[1].label,"ARCHIVE");
    f.volumes_n=2;f.volumes[0]=(struct st_volume){.letter='G',.usb=0,.writable=0};strcpy(f.volumes[0].fs,"NTFS");
    f.volumes[1]=(struct st_volume){.letter='F',.usb=1,.writable=1};strcpy(f.volumes[1].fs,"FAT32");
    setup_fake.plan.disk.sectors=f.disks[0].sectors;strcpy(setup_fake.plan.disk.model,f.disks[0].model);strcpy(setup_fake.plan.disk.serial,f.disks[0].serial);
    memset(setup_fake.plan.disk.table_fingerprint,0xab,32);setup_fake.plan.erased_partitions=2;setup_fake.plan.erased_total=2;
    for(unsigned i=0;i<2;i++){setup_fake.plan.erased[i].type=f.disks[0].parts[i].type;setup_fake.plan.erased[i].start=f.disks[0].parts[i].start;setup_fake.plan.erased[i].count=f.disks[0].parts[i].count;strcpy(setup_fake.plan.erased[i].label,f.disks[0].parts[i].label);}
    setup_fake.plan.partition_start=2048;setup_fake.plan.partition_count=f.disks[0].sectors-2048;setup_fake.plan.required_bytes=101*1024*1024;setup_fake.plan.payload_bytes=36*1024*1024;
    setup_fake.plan.overhead_bytes=1024*1024;setup_fake.plan.reserve_bytes=64*1024*1024;setup_fake.plan.free_after_bytes=7ull*1024*1024*1024;
    memset(setup_fake.plan.source_image_sha,'1',64);memset(setup_fake.plan.source_iso_sha,'2',64);
    setup_fake.entered=entered;
}
static void init(void){
    struct st_host h={.ctx=&f,.monotonic=mono,.realtime=rtc,.input=input,.idle=idle,.present=present,.devices=dev,.memory=mem,.display=display,.framebuffer=fb,.disks=disks,.volumes=volumes,.cd=cd,.catalogue=sizes,.release=release,.read_file=read_file,.file_status=file_status,.write_file=write_file,.list_dir=list,.report_app=f.no_report_hook?NULL:report_app,.record=record,.eject=eject,.media_present=media,.reboot=reboot,.power_off=power_off,.power_status=power_status,.power_query=power_query,.dest_letter=letter,.portrait=portrait,.entropy=entropy,.repair_io=repair_io,.native_path=native_path,.publish_file=publish_file,.read_sectors=read_sectors};
    du_init(&ui,pixels,ST_W,ST_H);ui.focused_window=1;assert(!st_init(&a,&ui,&h));
}
static void no_writes(void){assert(!setup_fake.execute_calls&&!setup_fake.mutations&&!f.writes);}
static void component_availability(void)
{
    /* Media without the optional payload, then media with it. Use the actual
     * CD parser, initial answers, widgets, Defaults, and prepared plan. */
    static const char *const manifests[]={
        "{\"files\":[{\"path\":\"/System/kernel\",\"component\":\"system\",\"size\":1},{\"path\":\"/system/dos/UNIFIED.IMG\",\"component\":\"dos-unified\",\"size\":512}]}",
        "{\"files\":[{\"path\":\"/System/kernel\",\"component\":\"system\",\"size\":1},{\"path\":\"/system/dos/UNIFIED.IMG\",\"component\":\"dos-unified\",\"size\":512},{\"path\":\"/Games/title\",\"component\":\"games\",\"size\":0}]}"
    };
    for(unsigned games=0;games<2;games++){
        fixture();f.component_manifest=manifests[games];init();
        uint32_t expected=SETUP_COMP_SYSTEM|SETUP_COMP_DOS|(games?SETUP_COMP_GAMES:0);
        assert(st_components_available(&a)==expected&&a.answers.components==expected);
        st_goto(&a,ST_PAGE_COMPONENTS);
        assert(!!du_get(&ui,ST_ID_COMP+4)==!!games);
        assert(!du_get(&ui,ST_ID_COMP+2)); /* absent Windows payload */
        if(games){assert(du_get(&ui,ST_ID_COMP+4)->value&&!du_get(&ui,ST_ID_COMP+4)->disabled);}
        st_components_defaults(&a);st_page_collect(&a);assert(a.answers.components==expected);
        /* Defaults cannot restore an absent payload; an unchecked dependency
         * cannot be recovered merely by collecting an old games check. */
        du_get(&ui,ST_ID_COMP+1)->value=0;st_page_collect(&a);
        assert(a.answers.components==SETUP_COMP_SYSTEM);
        st_components_defaults(&a);st_page_collect(&a);
        assert(a.answers.components==expected);
        a.answers.components=SETUP_COMP_ALL; /* also sanitize before prepare */
        st_goto(&a,ST_PAGE_NETWORK);
        st_action(&a,ST_ID_NEXT);
        assert(a.page==ST_PAGE_SUMMARY&&a.plan_ok);
        assert(a.plan.components==expected&&a.plan.answers.components==expected);
        st_free(&a);
        /* Explicit INF selections still cannot request files absent on media. */
        fixture();f.component_manifest=manifests[games];f.cd_inf=valid;init();
        assert(a.answers.components==expected&&!setup_fake.execute_calls);st_free(&a);
    }
    puts("PASS Setup manifest availability: absent/present games, defaults, dependencies, INF and transaction selection");
}
#ifdef CIUKI_ISO_SETUP
static void isodevices_click_next(bool usb)
{
    struct du_widget *next=du_get(&ui,ST_ID_NEXT);assert(next && !next->disabled);
    int x=next->box.x+next->box.w/2,y=next->box.y+next->box.h/2;
    int px=ui.mouse_x,py=ui.mouse_y;
    while(px!=x || py!=y) {
        int dx=x-px,dy=y-py;
        if(dx>127)dx=127;if(dx< -127)dx= -127;
        if(dy>127)dy=127;if(dy< -127)dy= -127;
        iso_topology_pointer(usb,dx,dy,false);st_turn(&a);px+=dx;py+=dy;
        assert(ui.mouse_x==px && ui.mouse_y==py && a.page==ST_PAGE_HARDWARE);
    }
    iso_topology_pointer(usb,0,0,true);st_turn(&a);
    assert(a.page==ST_PAGE_HARDWARE && ui.buttons==1 && ui.capture>=0);
    iso_topology_pointer(usb,0,0,false);st_turn(&a);
    assert(a.page==ST_PAGE_DISK && !ui.buttons && !ui.dialog.kind);
}
#endif
/* Each topology initializes real controllers, then production devices_snapshot
 * builds the inventory consumed by st_init. Keys cross the real input grant. */
static void isodevices_hardware(void)
{
#ifdef CIUKI_ISO_SETUP
    static const char *const names[]={"PS/2", "UHCI", "OHCI", "PS/2+UHCI", "PS/2+OHCI", "PS/2+failed UHCI", "PS/2+failed OHCI"};
    isodevices_native_files(portrait);
    for(unsigned topology=0;topology<7;topology++)for(unsigned state=0;state<3;state++) {
        fixture();iso_topology_begin(topology);iso_net_begin(state);
        if(state!=1)(void)iso_audio_setup(state==2);
        iso_setup_live=true;setup_native_host_begin();assert(!st_native_open(&iso_native,61,62));init();
        assert(a.devices_ok && a.devices.count>4 && a.stop==ST_STOP_NONE && !ui.dialog.kind);
        unsigned checked=0;
        for(unsigned i=0;i<a.row_count;i++) {
            struct st_hw_row *r=&a.rows[i];
            if(!strcmp(r->name,"Input")) {assert(r->mark==ST_MARK_OK);checked++;}
            if(!strcmp(r->name,"Audio") || !strcmp(r->name,"Network")) {
                assert(r->mark==(state?ST_MARK_WARN:ST_MARK_OK));checked++;
            }
        }
        assert(checked==3);st_goto(&a,ST_PAGE_HARDWARE);
        bool usb=topology==1 || topology==2;
        iso_topology_mouse(usb);st_turn(&a);
        assert(ui.mouse_x==ST_W/2+3 && ui.mouse_y==ST_H/2 && !ui.dialog.kind);
        iso_topology_key(usb,true);st_turn(&a);
        assert(a.page==ST_PAGE_DISK && !ui.dialog.kind);
        iso_topology_key(usb,false);st_turn(&a);
        st_goto(&a,ST_PAGE_HARDWARE);isodevices_click_next(usb);
        if(topology==3 || topology==4) {
            st_goto(&a,ST_PAGE_HARDWARE);iso_topology_mouse(true);st_turn(&a);
            iso_topology_key(true,true);st_turn(&a);assert(a.page==ST_PAGE_DISK);
            iso_topology_key(true,false);st_turn(&a);
            st_goto(&a,ST_PAGE_HARDWARE);isodevices_click_next(true);
        }
        no_writes();st_free(&a);
        st_native_close();iso_setup_live=false;setup_native_host_finish();iso_topology_end();iso_net_end();iso_audio_end();
        printf("PASS fx-isodevices Setup %s optional=%u: live inventory -> warnings; real grant -> native pointer accumulation -> position/button/click navigation, keyboard navigation\n",names[topology],state);
    }
    isodevices_native_files_finish();
#endif
}
static void focus(int id){for(unsigned i=0;i<ui.count+1;i++){if(ui.focus>=0&&ui.widgets[ui.focus].id==id)return;tap(DU_KEY_TAB);}assert(!"missing keyboard focus");}
static void type(const char *s){
    static const char keys[]="qwertyuiop";static const char keys2[]="asdfghjkl";static const char keys3[]="zxcvbnm";
    for(;*s;s++){const char *p=strchr(keys,*s);unsigned k=p?0x10+(unsigned)(p-keys):0;
        if(!k&&(p=strchr(keys2,*s)))k=0x1e + (unsigned)(p-keys2);
        if(!k&&(p=strchr(keys3,*s)))k=0x2c+(unsigned)(p-keys3);assert(k);tap(k);}
}
/* sec-user-02: the Passwords page, typed through the masked fields. */
static int all_zero(const void *p,size_t n){const uint8_t *b=p;for(size_t i=0;i<n;i++)if(b[i])return 0;return 1;}
static void passwords(const char *user,const char *recovery){
    assert(a.page==ST_PAGE_ACCOUNT&&!a.acct.seed_ready&&!a.answers.account_seed);
    focus(ST_ID_SECRET);type(user);tap(DU_KEY_TAB);type(user);tap(DU_KEY_TAB);type(recovery);tap(DU_KEY_TAB);type(recovery);
    assert(!strcmp(a.acct.secret[0],user)&&!strcmp(a.acct.secret[3],recovery));
    tap(DU_KEY_F10);
    assert(all_zero(a.acct.secret,sizeof(a.acct.secret)));
    if(a.page==ST_PAGE_NETWORK){assert(a.acct.seed_ready&&a.answers.account_seed==a.acct.seed&&a.answers.account_seed_length==CIUKI_PROVISION_SEED_BYTES);
        assert(!strstr(f.records,user)&&!strstr(f.records,recovery));}
}
static void summary(void){
    tap(DU_KEY_F10);assert(a.page==ST_PAGE_LICENCE);no_writes();
    /* fx-isoinstall's real-CD driver uses exactly this keyboard path. */
    tap(DU_KEY_TAB);assert(ui.widgets[ui.focus].id==ST_ID_ACCEPT);
    tap(DU_KEY_SPACE);tap(DU_KEY_F10);assert(a.page==ST_PAGE_HARDWARE);no_writes();
    tap(DU_KEY_F10);assert(a.page==ST_PAGE_DISK);frame("disk-two-partitions");
    assert(strstr(a.pool,"GENERIC ATA"));
    struct ciuki_input_event mouse={.type=CIUKI_INPUT_MOTION,.value=a.view.box.x+a.view.box.w-8,.value2=a.view.box.y+a.view.box.h-8};st_input_event(&a,&mouse);
    mouse=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=1,.value=1};st_input_event(&a,&mouse);mouse.value=0;st_input_event(&a,&mouse);assert(a.view.scroll>0);
    mouse=(struct ciuki_input_event){.type=CIUKI_INPUT_WHEEL,.value=-1};int wheel_before=a.view.scroll;st_input_event(&a,&mouse);assert(a.view.scroll>wheel_before);tap(DU_KEY_HOME);
    int old_scroll=a.view.scroll;tap(DU_KEY_END);assert(a.view.scroll>old_scroll);frame("disk-warning-scrolled");tap(DU_KEY_HOME);
    assert(du_get(&ui,ST_ID_FREE)->disabled&&du_get(&ui,ST_ID_ADVANCED)->disabled);no_writes();
    tap(DU_KEY_F10);assert(a.page==ST_PAGE_COMPONENTS);tap(DU_KEY_F10);assert(a.page==ST_PAGE_USER);
    /* G1: the Italian keyboard selects Europe/Rome until a zone is picked. */
    assert(a.tz==st_zone_find("Etc/UTC")&&!a.tz_chosen);
    focus(ST_ID_KBD);tap(DU_KEY_UP);assert(a.kbd==0&&a.tz==st_zone_find("Europe/Rome"));
    tap(DU_KEY_DOWN);assert(a.kbd==1&&a.tz==st_zone_find("Etc/UTC"));tap(DU_KEY_UP);
    focus(ST_ID_TZ);tap(DU_KEY_DOWN);assert(a.tz_chosen&&a.tz==st_zone_find("Europe/Rome")+1);tap(DU_KEY_UP);
    focus(ST_ID_KBD);tap(DU_KEY_DOWN);assert(a.tz==st_zone_find("Europe/Rome"));tap(DU_KEY_UP);
    focus(ST_ID_USER);
    type("ciuki");tap(DU_KEY_TAB);type("ciukipc");tap(DU_KEY_F10);assert(a.page==ST_PAGE_ACCOUNT);no_writes();
    passwords("ciukiciuki","rescuedog");assert(a.page==ST_PAGE_NETWORK);no_writes();
    assert(!strcmp(a.answers.tz_zone,"Europe/Rome")&&a.answers.tz_minutes==60&&!strcmp(a.answers.keyboard,"it"));
    tap(DU_KEY_F10);assert(a.page==ST_PAGE_SUMMARY&&a.plan_ok);assert(setup_fake.prepare_calls==1);no_writes();frame("summary");
    assert(a.plan.answers.account_seed==a.acct.seed);
    int shown=0;for(unsigned i=0;i<a.view.count;i++)if(strstr(a.view.lines[i].text,"Password set"))shown=1;assert(shown);
}
static void parser(void){
    struct setup_answers ans;struct setup_inf_status st;
    assert(!setup_inf_parse(valid,strlen(valid),&ans,&st));assert(ans.components==SETUP_COMP_ALL);
    /* sec-user-02: no answer-file transport for the passwords (contract 5.2). */
    assert(setup_inf_complete(&ans,&st)<0&&!strcmp(st.reason,SETUP_ST_MISSING)&&!strcmp(st.key,"UserPassword"));
    {static const uint8_t fake_seed[CIUKI_PROVISION_SEED_BYTES];struct setup_answers seeded=ans;seeded.account_seed=fake_seed;seeded.account_seed_length=sizeof(fake_seed);assert(!setup_inf_complete(&seeded,&st));}
    {char v1[2048];snprintf(v1,sizeof(v1),"%s",valid);assert(v1[16]=='2');v1[16]='1';assert(!setup_inf_parse(v1,strlen(v1),&ans,&st));assert(setup_inf_complete(&ans,&st)<0&&!strcmp(st.key,"UserPassword"));}
    assert(!setup_valid_user("CiukiUser")&&!setup_valid_user("ciukiuser")&&!setup_valid_user("GUEST")&&!setup_valid_user("Administrators")&&!setup_valid_user("SYSTEM")&&!setup_valid_user("CiukiAdministrator"));
    /* fx-accounts2: Windows-like names (MS-SAMR sAMAccountName rules): spaces and accents, 1-20 characters. */
    assert(setup_valid_user("Ciuki Dog")&&setup_valid_user("Ciuk\xc3\xa0")&&setup_valid_user("ciuki_dog-2")&&!setup_valid_user(""));
    assert(setup_valid_user("abcdefghijklmnopqrst")&&!setup_valid_user("abcdefghijklmnopqrstu")&&!setup_valid_user("Ciuki/Dog")&&
           !setup_valid_user("Ciuki.")&&!setup_valid_user("Ciuki ")&&!setup_valid_user("CIUKIUSER"));
    static const struct {const char *text,*reason,*key;} bad[]={
        {"[Other]\nVersion=1\n",SETUP_ST_SECTION,"Other"},{"[Setup]\nVersion=3\n",SETUP_ST_VERSION,"Version"},
        {"[Setup]\nVersion=2\nUserName=CiukiUser\n",SETUP_ST_VALUE,"UserName"},
        {"[Setup]\nVersion=1\nBogus=x\n",SETUP_ST_UNKNOWN_KEY,"Bogus"},{"[Setup]\nVersion=1\nversion=1\n",SETUP_ST_DUPLICATE,"Version"},
        {"[Setup]\n",SETUP_ST_MISSING,"Version"},{"[Setup]\nVersion=1\nKeyboard=zz\n",SETUP_ST_VALUE,"Keyboard"},
        {"[Setup]\nVersion=1\nComponents=games\n",SETUP_ST_DEPENDENCY,"Components"},
        {"[Setup]\nVersion=1\nRestart=maybe\n",SETUP_ST_VALUE,"Restart"},
        {"[Setup]\nVersion=1\nTimeZone=+15:00\n",SETUP_ST_VALUE,"TimeZone"},
        {"[Setup]\nVersion=1\nTimeZone=Mars/Olympus\n",SETUP_ST_VALUE,"TimeZone"},
        {"[Setup]\nVersion=1\nNetwork=static:192.168.0.0/24,,\n",SETUP_ST_VALUE,"Network"},
        {"[Setup]\nVersion=1\nComputerName=1234\n",SETUP_ST_VALUE,"ComputerName"},
        {"[Setup]\nVersion=1\nUserName=\n",SETUP_ST_VALUE,"UserName"},
        {"[Setup]\nVersion=1\nAcceptLicences=no\n",SETUP_ST_VALUE,"AcceptLicences"},
        {"[Setup]\nVersion=1\n[Setup]\n",SETUP_ST_DUPLICATE,"[Setup]"},
        {"[Setup]\nVersion=1\nLanguage=fr\n",SETUP_ST_VALUE,"Language"}};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++){assert(setup_inf_parse(bad[i].text,strlen(bad[i].text),&ans,&st)<0);assert(!strcmp(st.reason,bad[i].reason)&&!strcmp(st.key,bad[i].key));}
    assert(!setup_inf_parse("[setup] ; comment\nversion=1\n",strlen("[setup] ; comment\nversion=1\n"),&ans,&st));assert(setup_inf_complete(&ans,&st)<0&&!strcmp(st.key,"AcceptLicences"));
    struct setup_inf_disk d[16]={{.present=1,.occupied=1}};strcpy(d[0].model,"GENERIC ATA");strcpy(d[0].serial,"DISK-0001");
    assert(!setup_inf_parse(valid,strlen(valid),&ans,&st));assert(!setup_inf_disk_rules(&ans,d,"sha",&st));
    d[1].present=1;assert(setup_inf_disk_rules(&ans,d,"sha",&st)<0&&!strcmp(st.reason,SETUP_ST_AMBIGUOUS));d[1].present=0;
    ans.disk=SETUP_DISK_MATCH;strcpy(ans.disk_model,"other");assert(setup_inf_disk_rules(&ans,d,"sha",&st)<0&&!strcmp(st.reason,SETUP_ST_NOT_FOUND));
    strcpy(ans.disk_model,d[0].model);strcpy(ans.disk_serial,"wrong");assert(setup_inf_disk_rules(&ans,d,"sha",&st)<0);strcpy(ans.disk_serial,d[0].serial);assert(!setup_inf_disk_rules(&ans,d,"sha",&st));
    ans.erase_disk=0;assert(setup_inf_disk_rules(&ans,d,"sha",&st)<0&&!strcmp(st.reason,SETUP_ST_CONSENT));ans.erase_disk=1;
    d[0].installed=1;strcpy(d[0].release,"sha");assert(setup_inf_disk_rules(&ans,d,"sha",&st)<0&&!strcmp(st.reason,SETUP_ST_INSTALLED));ans.reinstall=1;assert(!setup_inf_disk_rules(&ans,d,"sha",&st));
    { /* fx-isosata: all slots and unique matching, including disk 15 alone. */
        struct setup_answers pick=ans;struct setup_inf_disk all[16]={0};all[15]=d[0];
        pick.disk=SETUP_DISK_AUTO;assert(!setup_inf_disk_rules(&pick,all,"sha",&st));
        pick.disk=SETUP_DISK_MATCH;assert(!setup_inf_disk_rules(&pick,all,"sha",&st));
        all[4]=all[15];assert(setup_inf_disk_rules(&pick,all,"sha",&st)<0 && !strcmp(st.reason,SETUP_ST_AMBIGUOUS));
        const char *answer="[Setup]\nVersion=2\nDisk=ATA15\n";
        assert(!setup_inf_parse(answer,strlen(answer),&pick,&st) && pick.disk==SETUP_DISK_SLOT_BASE+15);
        pick.erase_disk=pick.reinstall=1;assert(!setup_inf_disk_rules(&pick,all,"sha",&st));
    }
    /* fx-l10n: Language=en|it (default en), stored lower case. */
    assert(!setup_inf_parse(valid,strlen(valid),&ans,&st)&&!strcmp(ans.language,"en"));
    {const char *it="[Setup]\nVersion=2\nLanguage=IT\n";assert(!setup_inf_parse(it,strlen(it),&ans,&st)&&!strcmp(ans.language,"it")&&(ans.present&(1u<<SETUP_KEY_LANGUAGE)));}
    const char *const policies[]={"eject","wait","force"};for(unsigned i=0;i<3;i++){char text[100];snprintf(text,sizeof(text),"[Setup]\nVersion=1\nRestart=%s\n",policies[i]);assert(!setup_inf_parse(text,strlen(text),&ans,&st));assert((unsigned)ans.restart==i);}
    assert(setup_valid_user("Ciuki")&&!setup_valid_user(" Ciuki")&&!setup_valid_computer("-PC")&&!setup_valid_computer("123"));
    uint8_t ip[4],gw[4]={192,168,1,1},dns[4]={1,1,1,1};assert(!setup_parse_ipv4("192.168.1.2",ip)&&setup_static_valid(ip,24,gw,dns));assert(setup_parse_ipv4("192.168.01.2",ip)<0);
    char ring[SETUP_LOG_BYTES+1];struct setup_log log={0};memset(ring,'x',sizeof(ring)-1);ring[sizeof(ring)-1]=0;setup_log_append(&log,ring);assert(log.dropped==1&&log.length==SETUP_LOG_BYTES);assert(setup_log_copy(&log,ring,sizeof(ring))==SETUP_LOG_BYTES);
    const char *const required[]={"AcceptLicences","Disk","Components","UserName","ComputerName","Keyboard","TimeZone","Network","IPX"};
    for(unsigned i=0;i<sizeof(required)/sizeof(required[0]);i++) {
        char input_text[2048],key[64];snprintf(input_text,sizeof(input_text),"%s",valid);snprintf(key,sizeof(key),"\n%s=",required[i]);
        char *start=strstr(input_text,key);if(start)start++;char *end=start?strchr(start,'\n'):NULL;assert(start&&end);memmove(start,end+1,strlen(end+1)+1);
        assert(!setup_inf_parse(input_text,strlen(input_text),&ans,&st));assert(setup_inf_complete(&ans,&st)<0&&!strcmp(st.reason,SETUP_ST_MISSING)&&!strcmp(st.key,required[i]));
    }
    char oversized[SETUP_INF_MAX_BYTES+1];memset(oversized,'x',sizeof(oversized));assert(setup_inf_parse(oversized,sizeof(oversized),&ans,&st)<0&&!strcmp(st.reason,SETUP_ST_TOO_LARGE));
    assert(st_text_wrap(NULL,DESK_FONT_UI,(struct du_rect){0,0,30,0},15,"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",0)>15);
    /* G1: TimeZone takes a bundled IANA zone (with its DST rule) or a fixed offset. */
    assert(!setup_inf_parse("[Setup]\nVersion=1\nTimeZone=Europe/Rome\n",strlen("[Setup]\nVersion=1\nTimeZone=Europe/Rome\n"),&ans,&st));
    assert(!strcmp(ans.tz_zone,"Europe/Rome")&&ans.tz_minutes==60);
    assert(!setup_inf_parse("[Setup]\nVersion=1\nTimeZone=-05:00\n",strlen("[Setup]\nVersion=1\nTimeZone=-05:00\n"),&ans,&st));
    assert(!ans.tz_zone[0]&&ans.tz_minutes==-300);
    /* Rome in summer and winter, a fixed offset, and the wall-clock inverse. */
    int rome=st_zone_find("Europe/Rome");assert(rome>=0&&st_zone_find("")<0&&st_zone_find("Mars/Olympus")<0);
    assert(st_zone_offset(rome,60,1782900000)==7200&&st_zone_offset(rome,60,1768478400)==3600&&st_zone_offset(-1,-300,1782900000)==-18000);
    assert(st_zone_local_to_utc(rome,60,1782907200)==1782900000&&st_zone_local_to_utc(-1,330,19800)==0);
    puts("PASS strict INF, disk rules, validation, log ring, time zones");
}
/* fx-l10n: every page in Italian (the compiled catalog of run.py through
 * CIUKI_LOCALE_DIR), frames "it-<page>" with the same layout bounds; the
 * Welcome language choice switches Setup and the answer at once. */
static void renders_italian(void){
    assert(getenv("CIUKI_LOCALE_DIR"));
    fixture();init();strcpy(a.answers.user_name,"Ciuki");strcpy(a.answers.computer_name,"CIUKI-PC");
    st_goto(&a,ST_PAGE_WELCOME);
    struct du_widget *it=du_get(&ui,ST_ID_LANG_IT),*en=du_get(&ui,ST_ID_LANG_EN);
    assert(it&&en&&en->value&&!it->value&&ciuki_intl_language()==CIUKI_LANG_EN);
    assert(!st_language_choose(&a,"it")&&!strcmp(a.answers.language,"it")&&ciuki_intl_language()==CIUKI_LANG_IT);
    assert(st_language_choose(&a,"de")<0);
    st_page_build(&a);assert(du_get(&ui,ST_ID_LANG_IT)->value&&!du_get(&ui,ST_ID_LANG_EN)->value);
    assert(!strcmp(ciuki_dgettext("setup","Next >"),"Avanti >"));
    assert(strstr(ciuki_dgettext("setup","Space required: \001%s\001 · available on the selected disk: %s"),"disco selezionato"));
    assert(strstr(ciuki_dgettext("setup","Space required: \001—\001 · available on the selected disk: %s"),"disco selezionato"));
    /* Every zone of tzdata.h has its catalog entry (Windows Italian names). */
    assert(st_zone_names_count==st_zone_count);
    for(unsigned i=0;i<st_zone_count;i++){
        char key[96];size_t n=0;
        for(const char *s=st_zones[i].label;*s;s++){if(s[0]=='&'&&s[1]==' '){memcpy(key+n,"and",3);n+=3;}else key[n++]=*s;}
        key[n]=0;assert(!strcmp(key,st_zone_names[i]));
    }
    assert(!strcmp(st_zone_label((unsigned)st_zone_find("Europe/Rome")),"(GMT+01:00) Amsterdam, Berlino, Berna, Roma, Stoccolma, Vienna"));
    char name[64];
    for(int p=0;p<ST_PAGES;p++){
        if(p==ST_PAGE_SUMMARY){a.plan=setup_fake.plan;a.plan.answers=a.answers;a.plan.components=a.answers.components;}
        if(p==ST_PAGE_COPY){a.progress=(struct setup_progress){.phase=SETUP_PHASE_COPY,.bytes_done=4*1024*1024,.bytes_total=8*1024*1024,.files_done=64,.files_total=128,.elapsed_ms=2000,.eta_ms=2000,.throughput_kbps=2048};a.copy=(struct st_copy_status){.total={48,80},.done={0,64},.active=2};strcpy(a.step,"SYSTEM/test");}
        if(p==ST_PAGE_RESTART){a.dest_letter='E';a.verified_files=128;}
        if(p==ST_PAGE_STATUS){strcpy(a.answers.source,"F:\\SETUP.INF");strcpy(a.status.reason,SETUP_ST_MISSING);strcpy(a.status.key,"UserName");}
        if(p==ST_PAGE_FAILED){a.failed_class=SETUP_ERR_DEST_FLUSH;a.error=(struct setup_error){.cls=SETUP_ERR_DEST_FLUSH,.phase=SETUP_PHASE_COPY,.attempt=1};a.error_valid=1;}
        if(p==ST_PAGE_TEXT)assert(!st_text_load(&a,"Hardware report",NULL,a.report,a.report_length));
        st_goto(&a,(enum st_page)p);snprintf(name,sizeof(name),"it-%s",st_page_name(a.page));frame(name);
        int bottom=st_page_height(&a,a.page);if(bottom>390)printf("Italian overflow: %s bottom=%d\n",name,bottom);assert(bottom<=390);
        for(unsigned i=0;i<ui.count;i++){struct du_rect b=ui.widgets[i].box;assert(b.x>=0&&b.y>=0&&b.x+b.w<=ST_W&&b.y+b.h<=ST_H);}
    }
    assert(!st_language_choose(&a,"en"));st_free(&a);
    puts("PASS Setup Italian: language choice, every page rendered within the layout bounds");
}
static void renders(void){
    fixture();init();strcpy(a.answers.user_name,"Ciuki");strcpy(a.answers.computer_name,"CIUKI-PC");
    for(int p=0;p<ST_PAGES;p++){
        if(p==ST_PAGE_SUMMARY){a.plan=setup_fake.plan;a.plan.answers=a.answers;a.plan.components=a.answers.components;}
        if(p==ST_PAGE_COPY){a.progress=(struct setup_progress){.phase=SETUP_PHASE_COPY,.bytes_done=4*1024*1024,.bytes_total=8*1024*1024,.files_done=64,.files_total=128,.elapsed_ms=2000,.eta_ms=2000,.throughput_kbps=2048};a.copy=(struct st_copy_status){.total={48,80},.done={0,64},.active=2};strcpy(a.step,"SYSTEM/test");}
        if(p==ST_PAGE_RESTART){a.dest_letter='E';a.verified_files=128;}
        if(p==ST_PAGE_STATUS){strcpy(a.answers.source,"F:\\SETUP.INF");strcpy(a.status.reason,SETUP_ST_MISSING);strcpy(a.status.key,"UserName");}
        if(p==ST_PAGE_FAILED){a.failed_class=SETUP_ERR_DEST_FLUSH;a.error=(struct setup_error){.cls=SETUP_ERR_DEST_FLUSH,.phase=SETUP_PHASE_COPY,.attempt=1};a.error_valid=1;}
        if(p==ST_PAGE_TEXT)assert(!st_text_load(&a,"Hardware report",NULL,a.report,a.report_length));
        st_goto(&a,(enum st_page)p);frame(st_page_name(a.page));
        int bottom=st_page_height(&a,a.page);assert(bottom<=390);
        for(unsigned i=0;i<ui.count;i++){struct du_rect b=ui.widgets[i].box;assert(b.x>=0&&b.y>=0&&b.x+b.w<=ST_W&&b.y+b.h<=ST_H);}
        tap(DU_KEY_F1);assert(ui.dialog.kind);tap(DU_KEY_ESC);assert(!ui.dialog.kind);
        if(p==ST_PAGE_COPY)a.executing=1;
        tap(0x3d);assert(ui.dialog.kind);tap(DU_KEY_ESC);assert(!ui.dialog.kind);
        a.executing=0;
        tap(DU_KEY_ESC);if(ui.dialog.kind)tap(DU_KEY_ESC);
        assert(!setup_fake.execute_calls);
    }
    st_goto(&a,ST_PAGE_LICENCE);du_get(&ui,ST_ID_ACCEPT)->value=1;a.answers.accept_licences=1;st_page_build(&a);frame("licence-accepted");
    a.answers.components=SETUP_COMP_SYSTEM;st_goto(&a,ST_PAGE_COMPONENTS);frame("components-disabled");
    st_goto(&a,ST_PAGE_NETWORK);a.net_manual=1;st_page_build(&a);frame("network-manual");
    f.no_nic=1;st_inventory(&a);st_goto(&a,ST_PAGE_NETWORK);frame("network-none");
    st_goto(&a,ST_PAGE_DISK);
    a.disks[0].part_count=16;
    for(unsigned i=0;i<16;i++){a.disks[0].parts[i]=(struct st_part){.type=12,.start=2048+4096*i,.count=4096};snprintf(a.disks[0].parts[i].label,12,"VOLUME%02u",i);}
    st_page_build(&a);assert(a.view.count>=18);tap(DU_KEY_END);frame("disk-sixteen-partitions");
    assert(strstr(a.view.lines[a.view.count-2].text,"VOLUME15"));
    st_free(&a);
}
static void interactive(void){
    fixture();init();summary();
    assert(strstr(f.records,"[setup] page=summary\n"));
    assert(strstr(f.records,"[setup] destination disk=0 install=none\n"));
    setup_fake_progress(SETUP_PHASE_PARTITION,"Partition",1,1,100);
    setup_fake_progress(SETUP_PHASE_COPY,"SYSTEM/test",1048576,4194304,1000);
    setup_fake_progress(SETUP_PHASE_COPY,"SYSTEM/test",1048577,4194304,1001);
    setup_fake_progress(SETUP_PHASE_COPY,"SYSTEM/test",2097152,4194304,1100);
    setup_fake_progress(SETUP_PHASE_COMPLETE,"Complete",4194304,4194304,2000);
    tap(DU_KEY_F10);assert(a.page==ST_PAGE_RESTART&&setup_fake.execute_calls==1);assert(strstr(f.records,"status=complete")&&strstr(f.records,"letter=E"));
    assert(strstr(f.records,"[setup] progress phase=3 bytes=1048576 total=4194304\n"));
    assert(!strstr(f.records,"bytes=1048577"));
    assert(strstr(f.records,"[setup] progress phase=3 bytes=2097152 total=4194304\n"));
    a.answers.restart=SETUP_RESTART_WAIT;tap(DU_KEY_F10);assert(f.eject==1&&!f.reboot);f.now+=100000000000ull;st_turn(&a);assert(!f.reboot);f.media=0;st_turn(&a);assert(f.reboot==1);st_free(&a);
    fixture();init();tap(DU_KEY_TAB);int focused=ui.focus;st_key(&a,DU_KEY_LSHIFT,1);tap(DU_KEY_TAB);st_key(&a,DU_KEY_LSHIFT,0);assert(ui.focus!=focused);
    tap(0x3d);assert(ui.dialog.id==ST_DLG_EXIT);tap(DU_KEY_ESC);assert(!ui.dialog.kind);no_writes();st_free(&a);
    for(int refusal=ST_STOP_VIDEO;refusal<=ST_STOP_DISK;refusal++){fixture();f.refusal=refusal;if(refusal==ST_STOP_NO_DISK)f.disks_n=0;if(refusal==ST_STOP_DISK)f.disks[0].installable=0;init();assert(a.page==ST_PAGE_STOP&&(int)a.stop==refusal);char name[64];snprintf(name,sizeof(name),"hardware-refusal-%d",refusal);frame(name);assert(getenv("CIUKI_LOCALE_DIR")&&!st_language_choose(&a,"it"));st_page_build(&a);snprintf(name,sizeof(name),"it-hardware-refusal-%d",refusal);frame(name);assert(!st_language_choose(&a,"en"));no_writes();tap(DU_KEY_F10);assert(f.reboot==1);no_writes();st_free(&a);}
    fixture();init();st_action(&a,ST_ID_RESCUE);assert(a.page==ST_PAGE_RESCUE);tap(DU_KEY_ESC);assert(a.page==ST_PAGE_WELCOME);no_writes();
    assert(strstr(a.report,"source_commit=aaaa"));st_action(&a,ST_ID_REPORT);assert(a.page==ST_PAGE_TEXT);tap(DU_KEY_ESC);assert(a.page==ST_PAGE_WELCOME);no_writes();st_free(&a);
    fixture();init();summary();tap(DU_KEY_ESC);assert(a.page==ST_PAGE_NETWORK&&!a.plan_ok);no_writes();st_free(&a);
    fixture();init();summary();a.disks[0].part_count=24;setup_fake.plan.erased_partitions=16;setup_fake.plan.erased_total=24;
    st_goto(&a,ST_PAGE_NETWORK);tap(DU_KEY_F10);assert(a.page==ST_PAGE_SUMMARY&&a.plan_ok);
    int omitted=0;for(unsigned i=0;i<a.view.count;i++)if(strstr(a.view.lines[i].text,"and 8 more"))omitted=1;
    assert(omitted);no_writes();st_free(&a);
    for(unsigned policy=SETUP_RESTART_EJECT;policy<=SETUP_RESTART_FORCE;policy++) {
        fixture();init();a.answers.restart=(enum setup_restart)policy;st_goto(&a,ST_PAGE_RESTART);tap(DU_KEY_F10);
        f.now+=61000000000ull;st_turn(&a);
        if(policy==SETUP_RESTART_WAIT){assert(!f.reboot);f.media=0;st_turn(&a);}
        assert(f.reboot==1);st_free(&a);
    }
    puts("PASS keyboard-only completion, refusal no-write paths, all restart policies");
}
static void errors(void){
    const enum setup_error_class classes[]={SETUP_ERR_SOURCE_READ,SETUP_ERR_MEDIA_REMOVED,SETUP_ERR_SOURCE_MISMATCH,SETUP_ERR_DEST_FLUSH,SETUP_ERR_DEST_CHANGED,SETUP_ERR_MEMORY};
    for(unsigned k=0;k<sizeof(classes)/sizeof(classes[0]);k++){
        fixture();init();summary();
        setup_fake_progress(SETUP_PHASE_COPY,"SYSTEM/test",4096,8192,1000);
        if(classes[k]==SETUP_ERR_SOURCE_READ){for(unsigned i=1;i<=5;i++)setup_fake_error(classes[k],i,true);}
        else if(classes[k]==SETUP_ERR_MEDIA_REMOVED){setup_fake_error(classes[k],1,true);setup_fake_progress(SETUP_PHASE_COMPLETE,"Matching disc",8192,8192,2000);}
        else setup_fake_error(classes[k],1,false);
        tap(DU_KEY_F10);assert(setup_fake.execute_calls==1);
        assert(a.page==(classes[k]==SETUP_ERR_MEDIA_REMOVED?ST_PAGE_RESTART:ST_PAGE_FAILED));
        if(classes[k]==SETUP_ERR_SOURCE_READ)assert(setup_fake.errors==5&&setup_fake.retries==4&&f.dialogs==5);
        st_free(&a);
    }
    fixture();init();summary();f.cancel_on_copy=1;setup_fake_progress(SETUP_PHASE_COPY,"SYSTEM/test",4096,8192,1000);setup_fake_progress(SETUP_PHASE_COPY,"SYSTEM/next",8192,16384,2000);setup_fake_progress(SETUP_PHASE_COPY,"SYSTEM/last",16384,16384,3000);tap(DU_KEY_F10);assert(a.page==ST_PAGE_FAILED&&a.failed_class==SETUP_ERR_CANCELLED);assert(setup_fake.cancels==1);st_free(&a);
    puts("PASS retry exhaustion, matching media, nonretryable errors, cancel");
}
static void copy_steps(unsigned n){for(unsigned i=0;i<n;i++)setup_fake_progress(SETUP_PHASE_COPY,"SYSTEM/test",4096*(i+1),4096*n,1000*(i+1));setup_fake_progress(SETUP_PHASE_COMPLETE,"Complete",4096*n,4096*n,1000*(n+1));}
static void power_retries(void)
{
    for (unsigned restart=0;restart<2;restart++) {
        int id=restart ? ST_ID_RESTART : ST_ID_SHUTDOWN;
        for (unsigned persistent=0;persistent<2;persistent++) {
            fixture();init();f.hold_dialogs=1;a.h.input=NULL;
            f.power_busy=persistent ? 100 : 2;
            st_action(&a,id);
            assert(f.reboot+f.power_off==1 && a.power_action && !a.quit);
            /* No early retry; clicks cannot enter installation while waiting. */
            st_action(&a,ST_ID_NEXT);assert(a.page==ST_PAGE_WELCOME);
            f.now+=249000000ull;st_turn(&a);assert(f.reboot+f.power_off==1);
            f.now+=1000000ull;st_turn(&a);assert(f.reboot+f.power_off==2);
            for (unsigned i=0;i<22;i++) { f.now+=250000000ull;st_turn(&a); }
            assert(!a.power_action && !a.power_terminal);
            if (persistent) {
                assert(!a.quit && !a.power_requested && !a.restart_requested);
                assert(f.reboot+f.power_off==21 && f.power_queries==21);
                assert(strstr(ui.dialog.text,"error 16") && strstr(f.records,"refused: -16 progress=0"));
                tap(DU_KEY_ENTER);f.power_busy=0;st_action(&a,id);
                assert(a.quit && f.reboot+f.power_off==22);
            } else assert(a.quit && f.reboot+f.power_off==3 && f.power_queries==2);
            st_free(&a);
        }
        const int progress[]={CIUKI_POWER_STOPPED,CIUKI_POWER_UNCERTAIN,
                              CIUKI_POWER_STOPPED|CIUKI_POWER_UNCERTAIN,-EIO};
        for (unsigned i=0;i<sizeof(progress)/sizeof(progress[0]);i++) {
            fixture();init();f.power_busy=100;f.power_progress=progress[i];
            st_action(&a,id);
            assert(a.power_terminal && !a.power_action && !a.quit && f.power_queries==1);
            assert(strstr(ui.dialog.text,i==0 ? "safe to turn off" : "reset button"));
            for (unsigned j=0;j<24;j++) { f.now+=250000000ull;st_turn(&a); }
            tap(DU_KEY_ENTER);st_action(&a,ST_ID_NEXT);st_action(&a,id);
            assert(a.page==ST_PAGE_WELCOME && ui.dialog.kind && f.reboot+f.power_off==1);
            st_free(&a);
        }
        /* fx-hlautorun: the refusing component QUERY names is in the text. */
        fixture();init();f.power_busy=100;
        f.power_progress=(int)(CIUKI_POWER_UNCERTAIN|CIUKI_POWER_COMPONENT_USB<<CIUKI_POWER_REFUSED_SHIFT);
        st_action(&a,id);
        assert(a.power_terminal && strstr(ui.dialog.text,"reset button") && strstr(ui.dialog.text,"It could not stop a USB controller safely."));
        st_free(&a);
        fixture();init();f.power_error=-ENOTSUP;f.power_progress=CIUKI_POWER_STOPPED;
        st_action(&a,id);
        assert(a.power_terminal && strstr(ui.dialog.text,"safe to turn off") && !strstr(ui.dialog.text,"error"));
        st_free(&a);
    }
    puts("PASS Setup OFF/REBOOT: no-progress retry, busy then success, persistent busy recovers, STOPPED/UNCERTAIN/query failure terminal");
}

static void power_button(void){
    /* Before the copy: Setup's own dialog; Resume keeps Setup, the default
     * powers off through call 73 OFF. Nothing is written to the disk. */
    fixture();init();assert(a.page==ST_PAGE_WELCOME);st_turn(&a);assert(!ui.dialog.kind);
    f.power_requests=1;f.hold_power=1;f.now+=ST_POWER_POLL_NS;st_turn(&a);
    assert(ui.dialog.kind&&ui.dialog.id==ST_DLG_POWER&&!strcmp(ui.dialog.title,"Exit Setup and power off?"));
    assert(strstr(ui.dialog.text,"Nothing has been written to the disk"));frame("power-before-copy");
    assert(strstr(f.records,"[setup] power button request=1 page=welcome"));
    tap(DU_KEY_ESC);assert(!ui.dialog.kind&&!f.power_off&&!a.quit&&strstr(f.records,"power button declined"));
    for(unsigned i=0;i<5;i++){f.now+=ST_POWER_POLL_NS;st_turn(&a);}assert(!ui.dialog.kind); /* one request, one dialog */
    f.power_requests=2;f.now+=ST_POWER_POLL_NS;st_turn(&a);assert(ui.dialog.id==ST_DLG_POWER);
    tap(DU_KEY_ENTER);assert(f.power_off==1&&a.quit&&a.power_requested&&strstr(f.records,"[setup] power off source=button page=welcome"));
    no_writes();st_free(&a);

    /* Another dialog is never replaced: the request waits for it. */
    fixture();init();tap(0x3d);assert(ui.dialog.id==ST_DLG_EXIT);
    f.power_requests=7;f.hold_dialogs=1;f.now+=ST_POWER_POLL_NS;st_turn(&a);assert(ui.dialog.id==ST_DLG_EXIT&&a.power_pending);
    tap(DU_KEY_ESC);f.now+=ST_POWER_POLL_NS;st_turn(&a);assert(ui.dialog.id==ST_DLG_POWER&&!a.power_pending);
    f.power_fail=1;tap(DU_KEY_ENTER);assert(f.power_off==1&&!a.quit&&!a.power_requested&&ui.dialog.kind&&strstr(ui.dialog.text,"Shut down failed (error 5)"));
    no_writes();st_free(&a);

    /* During the copy: an incomplete-installation warning that defaults to
     * continuing. Enter keeps installing. */
    fixture();init();summary();copy_steps(12);f.power_on_copy=1;
    tap(DU_KEY_F10);assert(f.copy_power_dialogs==1&&!f.power_off&&a.page==ST_PAGE_RESTART&&setup_fake.execute_calls==1&&!setup_fake.cancels);
    assert(strstr(f.records,"page=copy")&&strstr(f.records,"status=complete"));st_free(&a);
    /* Explicit confirmation cancels libsetup at its next boundary, then powers off. */
    fixture();init();summary();copy_steps(12);f.power_on_copy=1;f.power_confirm=1;
    tap(DU_KEY_F10);assert(f.copy_power_dialogs==2&&f.power_moved&&setup_fake.cancels==1&&a.failed_class==SETUP_ERR_CANCELLED);
    assert(f.power_off==1&&a.quit&&strstr(f.records,"confirmed during copy")&&strstr(f.records,"power off source=button page=failed"));st_free(&a);
    /* Unanswered when the copy ends: asked again with the post-copy text,
     * and the restart countdown waits for the answer. */
    fixture();init();summary();copy_steps(12);f.power_on_copy=1;f.hold_power=1;
    tap(DU_KEY_F10);assert(a.page==ST_PAGE_RESTART&&f.copy_power_dialogs==0&&f.power_dialogs);
    st_turn(&a);assert(ui.dialog.id==ST_DLG_POWER&&strstr(ui.dialog.text,"If Setup did not complete"));
    f.now+=61000000000ull;st_turn(&a);assert(!f.reboot&&!f.eject&&ui.dialog.id==ST_DLG_POWER);
    tap(DU_KEY_ENTER);assert(f.power_off==1&&a.quit&&!f.reboot);st_free(&a);
    /* A copy error takes the dialog slot; the power request is kept and
     * asked again afterwards, never lost. */
    fixture();init();summary();for(unsigned i=0;i<8;i++)setup_fake_progress(SETUP_PHASE_COPY,"SYSTEM/test",4096*(i+1),65536,1000*(i+1));
    setup_fake_error(SETUP_ERR_SOURCE_READ,1,true);copy_steps(4);f.power_on_copy=1;f.hold_power=1;f.no_error_frame=1;
    tap(DU_KEY_F10);assert(f.power_kept==1&&setup_fake.retries==1&&a.page==ST_PAGE_RESTART&&!f.power_off);
    st_turn(&a);assert(ui.dialog.id==ST_DLG_POWER);tap(DU_KEY_ESC);assert(!ui.dialog.kind&&!f.power_off);st_free(&a);
    puts("PASS power button: Setup dialog, call-73 power off before the copy, incomplete-copy warning with explicit confirmation, no dialog replacement (a copy error keeps the request), restart countdown pause");
}
/* f9-07 amendment 1: the rescue page runs the f9-07 program headless, shows
 * the text it returns, and saves it as CIUKIREP.TXT next to HARDWARE.TXT; any
 * failure falls back to Setup's own report; the other pages keep the own report. */
static void rescue_report(void){
    static const char text[]="CiukiOS Hardware Report\nCIUKIREP.TXT\n\n[CPU]\nVendor: GenuineIntel\n";
    fixture();f.report_text=text;init();st_action(&a,ST_ID_RESCUE);assert(a.page==ST_PAGE_RESCUE);
    st_action(&a,ST_ID_REPORT);
    assert(f.report_calls==1&&a.page==ST_PAGE_TEXT&&a.back_page==ST_PAGE_RESCUE&&a.link_length==sizeof(text)-1);
    char want[96];snprintf(want,sizeof(want),"[rescue] action=hardware_report result=app bytes=%u",(unsigned)sizeof(text)-1);
    assert(strstr(f.records,want)&&!strstr(f.records,"fallback")&&!strstr(f.records,"hardware_view"));
    assert(strstr(a.text.text,"Vendor: GenuineIntel")&&!strstr(a.text.text,"hardware report\r"));
    no_writes();
    /* Save to USB: Setup's HARDWARE.TXT, then the received text as CIUKIREP.TXT. */
    char result[200];assert(!st_save_report(&a,result,sizeof(result)));
    assert(f.writes==2&&!strcmp(f.first_path,"F:\\HARDWARE.TXT")&&!strcmp(f.last_path,"F:\\CIUKIREP.TXT")&&!strcmp(f.written,text));
    assert(strstr(result,"CIUKIREP.TXT")&&strstr(result,"HARDWARE.TXT")&&strstr(f.records,"hardware_export result=ok files=2"));
    tap(DU_KEY_ESC);assert(a.page==ST_PAGE_RESCUE);
    /* A later failure drops the received text: a stale report is never saved. */
    f.report_result=-ETIMEDOUT;f.report_reason="timeout";f.writes=0;
    st_action(&a,ST_ID_REPORT);assert(a.page==ST_PAGE_TEXT&&!a.link_length&&strstr(f.records,"result=fallback reason=timeout"));
    assert(!st_save_report(&a,result,sizeof(result))&&f.writes==1&&!strcmp(f.last_path,"F:\\HARDWARE.TXT"));
    st_free(&a);
    static const struct{int result,hook;const char *text,*reason,*logged;}failures[]={
        {-ENOENT,1,"","missing","missing"},{-ECHILD,1,"","exit","exit"},{-HR_EFRAME,1,"","frame","frame"},{-EPIPE,1,"","closed","closed"},
        {-EIO,1,"","","failed"},{0,1,"","","empty"},{0,0,"","","unavailable"}};
    for(unsigned i=0;i<sizeof(failures)/sizeof(*failures);i++){
        fixture();f.report_result=failures[i].result;f.report_reason=failures[i].reason;f.report_text=failures[i].text;f.no_report_hook=!failures[i].hook;init();
        st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_REPORT);
        snprintf(want,sizeof(want),"[rescue] action=hardware_report result=fallback reason=%s",failures[i].logged);
        assert(strstr(f.records,want)&&!strstr(f.records,"result=app")&&f.report_calls==(failures[i].hook?1u:0u));
        assert(a.page==ST_PAGE_TEXT&&a.back_page==ST_PAGE_RESCUE&&!a.link_length&&strstr(a.text.text,"CiukiOS 1.0 Beta Setup"));
        no_writes();
        /* The fallback page can still save to the USB drive (one file), then returns to the rescue page. */
        assert(!st_save_report(&a,result,sizeof(result))&&f.writes==1&&strstr(f.records,"files=1"));
        tap(DU_KEY_ESC);assert(a.page==ST_PAGE_RESCUE);st_free(&a);
    }
    /* Welcome and stop pages never run the program: they show Setup's own report. */
    fixture();init();st_action(&a,ST_ID_REPORT);assert(a.page==ST_PAGE_TEXT&&!f.report_calls&&!strstr(f.records,"hardware_report")&&strstr(f.records,"hardware_view"));st_free(&a);
    puts("PASS rescue hardware report: received text shown and saved as CIUKIREP.TXT next to HARDWARE.TXT, stale text dropped, fallback reasons, own report on the other pages");
}
/* fx-testerlogs: Rescue > Collect logs to USB writes CIUKILOG.ZIP from the
 * installed disk (read only) to the USB volume only, with the same filter. */
#include "../../../sdk/libzip/ciukizip.h"
static char *zip_entry(const char *name){
    ciukizip *z=NULL;assert(ciukizip_open_mem(&z,f.zip,f.zip_length,NULL)==CIUKIZIP_OK);
    ciukizip_entry e;char *out=NULL;
    if(ciukizip_locate(z,name,1,&e)==CIUKIZIP_OK){out=malloc(e.uncompressed_size+1);assert(out);size_t got=0;
        assert(ciukizip_extract(z,NULL,out,e.uncompressed_size+1,&got)==CIUKIZIP_OK);out[got]=0;}
    ciukizip_close(z);return out;
}
static void upload_log(void *ctx,const void *data,size_t bytes,const char *description,volatile int *cancel,
                       void (*tick)(void *),void *tick_ctx,struct hr_upload_result *result)
{
    (void)ctx;assert(a.page==ST_PAGE_RESCUE && a.collecting && a.upload_requested);
    assert(f.publishes==1 && bytes==f.zip_length && !memcmp(data,f.zip,bytes));
    assert(!strcmp(description,"A Rescue problem") && cancel==&a.collect_cancel && !tick && !tick_ctx);
    f.uploads++;
    *result=(struct hr_upload_result){.status=HR_UPLOAD_OK,.code="ABCD1234",.attempts=1};
}
static void rescue_upload(void)
{
    for(unsigned mode=0;mode<5;mode++) {
        fixture();f.installed=1;init();st_goto(&a,ST_PAGE_RESCUE);
        assert(du_get(a.ui,ST_ID_UPLOAD)->value==1);
        assert(du_get(a.ui,ST_ID_UPLOAD_DESCRIPTION)->kind==DU_EDIT);
        a.h.upload_log=upload_log;
        a.collecting=mode!=1; /* headless collection cannot upload */
        a.upload_requested=mode!=2; /* cleared box */
        if(mode==3)f.publish_error=-EIO;
        if(mode==4)a.page=ST_PAGE_WELCOME; /* no open collection window */
        strcpy(a.upload_description,"A Rescue problem");
        char text[200];int e=st_rescue_collect(&a,text,sizeof(text));
        assert(e==(mode==3 ? -EIO : 0));
        assert(f.uploads==(mode==0 ? 1u : 0u));
        if(mode==0)assert(a.upload_result_valid && a.upload_result.status==HR_UPLOAD_OK && !strcmp(a.upload_result.code,"ABCD1234"));
        st_free(&a);
    }
    puts("PASS logupload Rescue: checked default, optional description, exact published ZIP, no upload after save failure, cleared box, headless or closed window");
}
static void rescue_collect(void){
    for(int native=0;native<2;native++){
        fixture();f.installed=1;f.installed_native=native;raw_fixture();init();
        char result[200];int r=st_rescue_collect(&a,result,sizeof(result));
        assert(!r && f.publishes==1 && !f.writes && !strcmp(f.last_path,"F:\\CIUKILOG.ZIP") && strstr(result,"F:\\CIUKILOG.ZIP"));
        assert(!setup_fake.execute_calls && !setup_fake.mutations && strstr(f.records,"[rescue] action=collect_logs result=ok error=0"));
        static const char *const names[]={"BOOT/BOOT.LOG","BOOT/BOOT1.LOG","LOGS/SCANDISK.LOG","SYSTEM/BUILD.TXT","HARDWARE/SETUPHW.TXT","STATE/RESCUE.LOG",
            "STATE/RECORDS.TXT","STATE/DRIVERS.TXT","README.TXT","MANIFEST.TXT",
            /* round 2 (review finding 9): held and profile crash reports, the raw records */
            "CRASH/u000003e8-WCRASH0.TXT","CRASH/P0-CRASH1.TXT","STATE/RAWRECORDS.TXT",
            /* round 8 (review r7 finding 3): update:BASE.TXT from \SYSTEM\UPDATE in both layouts */
            "SYSTEM/BASE.TXT",0};
        for(unsigned i=0;names[i];i++){
            char *text=zip_entry(names[i]);if(!text){fprintf(stderr,"no %s\n",names[i]);assert(!"rescue entry");}
            assert(!strstr(text,"Mario") && !strstr(text,"192.168.1.9") && !strstr(text,"lettera") && !strstr(text,"foto.jpg") &&
                   !strstr(text,"Lettera") && !strstr(text,"private.example"));
            free(text);
        }
        char *boot=zip_entry("BOOT/BOOT.LOG");assert(strstr(boot,"owner=<program> file=<path> result=-5") && strstr(boot,"ip=<lan-ip>"));free(boot);   /* round 4 */
        char *held=zip_entry("CRASH/u000003e8-WCRASH0.TXT");assert(strstr(held,"Executable: <program>.exe") && strstr(held,"PID: 31"));free(held);
        char *own=zip_entry("CRASH/P0-CRASH1.TXT");assert(strstr(own,"Executable: Fattura Giulia.exe") && strstr(own,"Program: Fattura Giulia.exe (PID 40, thread 41)"));free(own);
        assert(!zip_entry("CRASH/P0-NETSURF.LOG"));
        char *raw=zip_entry("STATE/RAWRECORDS.TXT");
        assert(strstr(raw,"[bootstat] raw version=1 start_in_progress=1 boots=41 completed=39 failures=2 active=display blamed=display"));
        assert(strstr(raw,"[blackbox] [display] recovery step=hardware-reset result=-5 owner=<value>") && strstr(raw,"[blackbox] [net] dhcp ip=<lan-ip>") &&
               strstr(raw,"[blackbox] [power] shutdown stage=") && strstr(raw,"kind=off") && strstr(raw,"raw records=3 newest_serial=3 unreadable_sectors=0"));
        assert(strstr(raw,"request=0x00 update_state=0"));   /* round 4: the decoder's own continuation keys */
        assert(strstr(raw,"recovery step=") < strstr(raw,"shutdown stage="));   /* oldest first */
        free(raw);
        char *manifest=zip_entry("MANIFEST.TXT");
        assert(strstr(manifest,"mode=rescue") && strstr(manifest,"boot 1 BOOT1.LOG end=failed") && strstr(manifest,"missing  BOOT/BOOT2.LOG"));
        assert(!strstr(manifest,"SSH") && strstr(manifest,"missing  HARDWARE") == NULL && strstr(manifest,"plog:0:CRASH1.TXT") && !strstr(manifest,"NETSURF"));
        assert(strstr(manifest,"ok       SYSTEM/BASE.TXT") && !strstr(manifest,"missing  SYSTEM/BASE.TXT"));   /* round 8 */
        { char *base=zip_entry("SYSTEM/BASE.TXT"); assert(base && strstr(base,"9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08")); free(base); }
        free(manifest);
        char *readme=zip_entry("README.TXT");assert(strstr(readme,"installed system"));free(readme);
        free(f.zip);f.zip=NULL;st_free(&a);
    }
    /* No writable USB volume: nothing is read or written. */
    fixture();f.installed=1;f.volumes[1].writable=0;init();char result[200];
    assert(st_rescue_collect(&a,result,sizeof(result))==-1 && !f.writes && !f.publishes && strstr(result,"USB"));st_free(&a);
    /* No installed system on disk 0:0: refused before any write. */
    fixture();f.installed=1;f.disks[0].parts[0].letter=0;f.disks[0].parts[1].letter=0;init();
    assert(st_rescue_collect(&a,result,sizeof(result))==-ENOENT && !f.writes && !f.publishes);st_free(&a);
    /* Review finding 7: a failing publication (full stick, stick removed)
     * leaves the earlier CIUKILOG.ZIP as it was; the archive is never
     * written in place. */
    fixture();f.installed=1;raw_fixture();init();
    static const unsigned char earlier[]="PK earlier archive";
    f.zip=malloc(sizeof(earlier));assert(f.zip);memcpy(f.zip,earlier,sizeof(earlier));f.zip_length=sizeof(earlier);
    f.publish_error=-ENOSPC;
    assert(st_rescue_collect(&a,result,sizeof(result))==-ENOSPC && strstr(result,"error 28") && f.publishes==1 && !f.zip_in_place);
    assert(f.zip_length==sizeof(earlier) && !memcmp(f.zip,earlier,sizeof(earlier)));
    free(f.zip);f.zip=NULL;st_free(&a);
    /* Review finding 9: an unreadable black-box sector costs only its records; the rest is collected and named. */
    fixture();f.installed=1;raw_fixture();f.raw_error_sector=33;init();
    assert(!st_rescue_collect(&a,result,sizeof(result)));
    char *raw=zip_entry("STATE/RAWRECORDS.TXT");
    assert(strstr(raw,"[blackbox] raw sector=33 unreadable error=-5") && strstr(raw,"recovery step=hardware-reset result=-5") && strstr(raw,"shutdown stage=") &&
           !strstr(raw,"[3d] probe") && strstr(raw,"raw records=2 newest_serial=3 unreadable_sectors=1"));
    free(raw);free(f.zip);f.zip=NULL;st_free(&a);
    /* No raw reader (an older host): the archive says what is missing. */
    fixture();f.installed=1;init();a.h.read_sectors=NULL;
    assert(!st_rescue_collect(&a,result,sizeof(result)) && strstr(result,"could not be read"));
    raw=zip_entry("STATE/RAWRECORDS.TXT");assert(raw && strstr(raw,"Not collected: error -38"));free(raw);
    free(f.zip);f.zip=NULL;st_free(&a);
    /* Review finding 8: the page button writes only the filtered archive, no unfiltered copy. */
    fixture();f.installed=1;raw_fixture();init();st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_COPY_LOGS);
    assert(f.publishes==1 && !f.writes && !strcmp(f.last_path,"F:\\CIUKILOG.ZIP") && strstr(a.status_line,"CIUKILOG.ZIP") && f.zip);
    assert(!strstr(f.records,"action=logs_export"));
    free(f.zip);f.zip=NULL;st_free(&a);
    puts("PASS fx-testerlogs rescue: CIUKILOG.ZIP from the installed disk (legacy and native layouts) to USB only, filtered, last failed boot named, refusals write nothing");
    puts("PASS fx-testerlogs rescue round 2: held and profile crash reports, raw boot status and black box (oldest first, unreadable sector named), published only when complete, no unfiltered export from the tester's action");
}
/* fx-testerlogs round 3: build/codex/review-testerlogs-2.md P2-6, P2-8,
 * P2-10, P2-11, P2-12 and P1-2 through the real Rescue adapter. Written
 * against the round-2 interface (st_rescue_collect, the page actions), so
 * the same cases also build against the round-2 sources. */
static int manifest_has(const char *needle){char *m=zip_entry("MANIFEST.TXT");int ok=m&&strstr(m,needle);free(m);return ok;}
static void rescue_collect_round3(void){
    char result[200];
    /* P2-11: collecting right after entering Rescue generates the Hardware Report itself. */
    fixture();f.installed=1;raw_fixture();init();st_action(&a,ST_ID_RESCUE);
    assert(!st_rescue_collect(&a,result,sizeof(result))&&f.report_calls==1);
    char *hw=zip_entry("HARDWARE/CIUKIREP.TXT");assert(hw&&strstr(hw,"CiukiOS Hardware Report")&&!strstr(hw,"Not collected"));free(hw);
    /* Round 5: installed and private programs keep their diagnostic names. */
    char *game=zip_entry("CRASH/P0-CRASH2.TXT"),*own=zip_entry("CRASH/P0-CRASH3.TXT");
    assert(game&&strstr(game,"Executable: hl.exe")&&own&&strstr(own,"Executable: diario_privato.exe"));
    free(game);free(own);free(f.zip);f.zip=NULL;st_free(&a);
    /* P2-6: an account named like the SMBIOS vendor; the report was viewed first, then collected. */
    fixture();f.installed=1;f.profile_ibm=1;raw_fixture();init();st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_REPORT);tap(DU_KEY_ESC);
    assert(a.page==ST_PAGE_RESCUE&&!st_rescue_collect(&a,result,sizeof(result)));
    hw=zip_entry("HARDWARE/CIUKIREP.TXT");
    if(!hw||!strstr(hw,"\nVendor: IBM")||!strstr(hw,"BIOS vendor: IBM")){fprintf(stderr,"P2-6: %s\n",hw?hw:"(none)");assert(!"hardware vendor protected in Rescue");}
    free(hw);free(f.zip);f.zip=NULL;st_free(&a);
    /* P2-8: CRASH0.TXT returns -EIO through the actual adapter: failed with its error, never "ok size=0". */
    fixture();f.installed=1;f.crash_error=-EIO;raw_fixture();init();
    assert(!st_rescue_collect(&a,result,sizeof(result))&&strstr(result,"could not be read"));
    if(!manifest_has("failed   CRASH/CRASH0.TXT")||!manifest_has("cannot be read (error -5)")||manifest_has("ok       CRASH/CRASH0.TXT")){
        char *m=zip_entry("MANIFEST.TXT");fprintf(stderr,"P2-8: %s\n",m?m:"(none)");free(m);assert(!"unreadable crash report failed");}
    free(f.zip);f.zip=NULL;st_free(&a);
    /* P2-10: the profile root cannot be listed (-EIO, -EOVERFLOW) and E:\Users is absent: named in the manifest. */
    for(int k=0;k<2;k++){
        fixture();f.installed=1;f.profiles_error=k?-EOVERFLOW:-EIO;raw_fixture();init();
        assert(!st_rescue_collect(&a,result,sizeof(result)));
        char want[64];snprintf(want,sizeof(want),"cannot be listed (error %d)",f.profiles_error);
        if(!manifest_has("dir:profiles:CiukiOS/Users")||!manifest_has(want)){
            char *m=zip_entry("MANIFEST.TXT");fprintf(stderr,"P2-10: %s\n",m?m:"(none)");free(m);assert(!"profile enumeration failure named");}
        free(f.zip);f.zip=NULL;st_free(&a);
    }
    /* P2-12: the page's action shows the size estimate first, then progress; Esc cancels (nothing published). */
    fixture();f.installed=1;raw_fixture();init();st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_COPY_LOGS);
    assert(f.collect_dialogs==1&&strstr(f.collect_text,"KB")&&strstr(f.collect_text,"removed"));
    assert(f.progress_seen>0&&f.publishes==1&&strstr(a.status_line,"CIUKILOG.ZIP"));
    free(f.zip);f.zip=NULL;st_free(&a);
    fixture();f.installed=1;f.cancel_on_collect=1;raw_fixture();init();st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_COPY_LOGS);
    assert(f.collect_dialogs==1&&f.progress_seen>0&&!f.publishes&&!f.writes&&strstr(f.records,"action=collect_logs result=cancelled"));
    assert(a.page==ST_PAGE_RESCUE&&strstr(a.status_line,"nothing was saved"));
    st_free(&a);
    fixture();f.installed=1;f.decline_collect=1;raw_fixture();init();st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_COPY_LOGS);
    assert(f.collect_dialogs>=1&&!f.publishes&&!f.writes&&!f.progress_seen&&strstr(f.records,"action=collect_logs result=declined"));
    st_free(&a);
    puts("PASS fx-testerlogs rescue round 3: the collection generates the Hardware Report and protects its hardware values, unreadable crash reports and profile enumeration failures named, program names without provenance, size estimate before, progress during, Esc cancels with nothing published");
}
/* fx-testerlogs round 4 (build/codex/review-testerlogs-3.md findings 8 and
 * 11, the lead's st_save_report item). */
static void rescue_collect_round4(void){
    char result[200];
    /* Finding 8: the native LOGS folder cannot be listed (-EIO) but its
     * BOOT.LOG reads: the layout stays native, the log is collected by name
     * and the listing error is named in the manifest. */
    fixture();f.installed=1;f.installed_native=1;f.native_logs_error=-EIO;raw_fixture();init();
    assert(!st_rescue_collect(&a,result,sizeof(result))&&f.zip);
    char *boot=zip_entry("BOOT/BOOT.LOG"),*manifest=zip_entry("MANIFEST.TXT");
    assert(boot&&strstr(boot,"ip=<lan-ip>")&&manifest&&strstr(manifest,"ok       BOOT/BOOT.LOG")&&strstr(manifest,"dir:log:")&&strstr(manifest,"error -5"));
    assert(strstr(f.records,"collect layout native_logs=-5")&&!strstr(f.records,"legacy_logs"));
    free(boot);free(manifest);free(f.zip);f.zip=NULL;st_free(&a);
    /* Neither LOGS folder: the layout decision is named in the manifest. */
    fixture();f.installed=1;f.installed_native=0;raw_fixture();init();
    assert(!st_rescue_collect(&a,result,sizeof(result)));
    free(f.zip);f.zip=NULL;st_free(&a);
    /* Finding 11: writing to the stick reports its progress ("Saving
     * CIUKILOG.ZIP ...") and Cancel during it stops with nothing published. */
    fixture();f.installed=1;raw_fixture();init();st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_COPY_LOGS);
    assert(f.publishes==1&&f.zip&&f.write_steps>0&&f.saving_seen>0);
    free(f.zip);f.zip=NULL;st_free(&a);
    fixture();f.installed=1;f.cancel_on_write=1;raw_fixture();init();st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_COPY_LOGS);
    assert(f.publishes==1&&!f.zip&&f.write_steps==1&&strstr(f.records,"action=collect_logs result=cancelled")&&strstr(a.status_line,"nothing was saved"));
    st_free(&a);
    /* Lead item: Save report to USB goes through the collection's filter
     * (the installed system's names known, the report's hardware values kept). */
    fixture();f.installed=1;f.installed_native=1;
    f.report_text="CiukiOS Hardware Report\nCIUKIREP.TXT\n\n[SMBIOS]\nVendor: IBM\nProduct: 2647LG4\nOwner: Mario\nNetwork 192.168.1.9 Mario-PC\n";
    init();st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_REPORT);assert(a.link_length);tap(DU_KEY_ESC);
    f.writes=0;assert(!st_save_report(&a,result,sizeof(result))&&f.writes==2&&!strcmp(f.last_path,"F:\\CIUKIREP.TXT"));
    assert(!strstr(f.written,"Mario")&&!strstr(f.written,"192.168.1.9")&&strstr(f.written,"Vendor: IBM")&&strstr(f.written,"Product: 2647LG4"));
    assert(strstr(f.records,"action=hardware_export result=ok files=2 filtered=1"));
    st_free(&a);
    puts("PASS fx-testerlogs rescue round 4: a native LOGS folder that cannot be listed stays native (files read by name, error named), USB writing with progress and Cancel (nothing published), Save report to USB filtered");
}
void rescue_native_publication(const struct st_host *native,unsigned pause)
{
    fixture();f.installed=1;raw_fixture();init();st_action(&a,ST_ID_RESCUE);
    a.h.publish_file=native->publish_file;a.upload_disabled=1;f.native_publication=1;
    st_action(&a,ST_ID_COPY_LOGS);
    assert(a.collect_cancel&&!a.collecting&&!f.writes&&!f.uploads&&f.syncing_seen);
    if(pause<3){
        assert(strstr(a.status_line,"nothing was saved")&&strstr(f.records,"action=collect_logs result=cancelled"));
        assert((pause==1)||f.publishing_seen);
    }else assert(f.publishing_seen&&strstr(a.status_line,"Logs collected in F:")&&strstr(f.records,"action=collect_logs result=ok"));
    no_writes();st_free(&a);
}
static void memory_failures(void){
    for(unsigned failure=1;failure<=4;failure++) {
        fixture();fail_allocation=failure;allocation=0;init();fail_allocation=0;
        assert(a.page==ST_PAGE_FAILED&&a.failed_class==SETUP_ERR_MEMORY);no_writes();
        assert(strstr(f.records,"status=stopped reason=memory key=start"));
        if(!a.file){char result[200];assert(st_rescue_collect(&a,result,sizeof(result))<0);no_writes();assert(!f.publishes);}
        st_free(&a);
    }
    fixture();init();summary();setup_fake.prepare_result=-SETUP_ERR_MEMORY;
    tap(DU_KEY_ESC);tap(DU_KEY_F10);assert(a.page==ST_PAGE_FAILED&&a.failed_class==SETUP_ERR_MEMORY);no_writes();st_free(&a);
    puts("PASS start allocation failures and preflight memory stop");
}
static void licence_inventory(void){
    fixture();f.licence_inventory=420;init();assert(a.page==ST_PAGE_WELCOME&&a.licence_count==423); /* one ISO-only notice and two links */
    st_goto(&a,ST_PAGE_LICENCE);
    unsigned shown=0;for(unsigned i=0;i<a.view.count;i++)shown+=a.view.lines[i].entry;
    assert(shown==a.licence_count&&a.view.count>384);
    st_view_key(&a.view,DU_KEY_END);
    assert(!strcmp(a.view.lines[a.view.selected].text,a.licence_labels[a.licence_count-1]));
    st_licence_open(&a,a.licence_count-1);assert(a.page==ST_PAGE_TEXT);
    assert(!strcmp(a.text_title,"D:\\LICENSES\\SOURCES.TXT"));
    no_writes();st_free(&a);
    fixture();f.licence_inventory=420;f.licence_changed=1;init();
    assert(a.page==ST_PAGE_FAILED&&a.failed_class==SETUP_ERR_SOURCE_READ&&!a.licence_count);
    assert(strstr(f.records,"source path=C:\\system\\licenses result=-11"));no_writes();st_free(&a);
    for(unsigned failure=5;failure<=7;failure++) {
        fixture();f.licence_inventory=420;fail_allocation=failure;allocation=0;init();fail_allocation=0;
        assert(a.page==ST_PAGE_FAILED&&a.failed_class==SETUP_ERR_MEMORY&&!a.licence_count);
        assert(strstr(f.records,"status=stopped reason=memory key=LICENSES"));no_writes();st_free(&a);
    }
    puts("PASS 420-notice inventory: all rows reachable, final document opens, changed source and allocation failures stop without writes");
}
static void answer_lookup_errors(void){
    fixture();init();assert(a.page==ST_PAGE_WELCOME&&!a.unattended&&!a.answers_found&&!a.answers.source[0]);
    no_writes();st_free(&a);
    const int media_errors[]={-EIO,-ENODEV,-ENXIO,-EACCES};
    for(unsigned i=0;i<sizeof(media_errors)/sizeof(*media_errors);i++){
        fixture();f.source_error=media_errors[i];f.usb_inf=valid;init();
        assert(a.page==ST_PAGE_FAILED&&a.failed_class==SETUP_ERR_SOURCE_READ&&!a.unattended&&!a.answers_found&&!a.answers.source[0]);
        assert(strstr(f.records,"status=stopped reason=source_read")&&!strstr(f.records,"mode=unattended"));
        no_writes();st_free(&a);
    }
    /* A source that disappears after the license check can also report
     * ENOENT for every path. A readable parent is part of proving absence. */
    fixture();f.answer_root_error=-ENXIO;init();
    assert(a.page==ST_PAGE_FAILED&&a.failed_class==SETUP_ERR_SOURCE_READ&&!a.unattended&&!a.answers_found);
    assert(strstr(f.records,"[setup] source path=D:\\SETUP.INF result=-6"));no_writes();st_free(&a);
    /* Another errno without independent existence is a media/path failure,
     * even if the earlier license read succeeded. */
    fixture();f.cd_answer_error=-EIO;f.answer_stat_error=-ENOENT;init();
    assert(a.page==ST_PAGE_FAILED&&a.failed_class==SETUP_ERR_SOURCE_READ&&!a.unattended&&!a.answers_found);
    no_writes();st_free(&a);
    fixture();f.volumes_n=0;init();assert(a.page==ST_PAGE_WELCOME&&!a.unattended);no_writes();st_free(&a);
    fixture();f.cd_inf=valid;init();assert(a.unattended&&a.answers_found&&a.page==ST_PAGE_STATUS&&!strcmp(a.answers.source,"D:\\SETUP.INF"));
    assert(!strcmp(a.status.key,"UserPassword"));no_writes();st_free(&a);
    fixture();f.usb_inf=valid;init();assert(a.unattended&&a.answers_found&&a.page==ST_PAGE_STATUS&&!strcmp(a.answers.source,"F:\\SETUP.INF"));
    assert(!strcmp(a.status.key,"UserPassword")&&!setup_fake.execute_calls);st_free(&a);
    fixture();init();
    assert(strstr(f.records,"[setup] answers path=D:\\SETUP.INF result=-2") && strstr(f.records,"[setup] answers path=F:\\SETUP.INF result=-2"));
    st_free(&a);
    fixture();f.cd_answer_error=-EACCES;init();
    assert(a.page==ST_PAGE_STATUS&&!strcmp(a.status.reason,SETUP_ST_READ)&&a.answers_found&&a.unattended);
    assert(!strcmp(a.answers.source,"D:\\SETUP.INF"));no_writes();st_free(&a);
    fixture();f.usb_answer_error=-EPERM;init();
    assert(a.page==ST_PAGE_STATUS&&!strcmp(a.status.reason,SETUP_ST_READ)&&a.answers_found&&a.unattended);
    assert(!strcmp(a.answers.source,"F:\\SETUP.INF"));assert(!setup_fake.execute_calls);st_free(&a);
    /* Round 2: metadata remains cached/readable after data access fails.
     * Exercise every native ABI errno, plus host ENOMEDIUM and an unknown
     * result. Only explicit file-access failures may select unattended. */
    const int source_errors[]={
        -EIO,
        -ENODEV,
        -ENXIO,
        -ESRCH,
        -EINTR,
        -E2BIG,
        -ENOEXEC,
        -EBADF,
        -ECHILD,
        -EAGAIN,
        -ENOMEM,
        -EFAULT,
        -EBUSY,
        -EEXIST,
        -EXDEV,
        -ENOTDIR,
        -EISDIR,
        -EINVAL,
        -ENFILE,
        -EMFILE,
        -ENOTTY,
        -ETXTBSY,
        -ENOSPC,
        -ESPIPE,
        -EROFS,
        -EPIPE,
        -EDOM,
        -ERANGE,
        -EDEADLK,
        -ENAMETOOLONG,
        -ENOSYS,
        -ENOTEMPTY,
        -EPROTO,
        -EOVERFLOW,
        -EILSEQ,
        -ESTALE,
        -ENOTSOCK,
        -EDESTADDRREQ,
        -EPROTOTYPE,
        -ENOPROTOOPT,
        -EPROTONOSUPPORT,
        -ESOCKTNOSUPPORT,
        -EAFNOSUPPORT,
        -EADDRINUSE,
        -EADDRNOTAVAIL,
        -ENETDOWN,
        -ENETUNREACH,
        -ECONNABORTED,
        -ECONNRESET,
        -ENOBUFS,
        -EISCONN,
        -ENOTCONN,
        -ECONNREFUSED,
        -EHOSTUNREACH,
        -EALREADY,
        -EINPROGRESS,
        -EMSGSIZE,
        -EOPNOTSUPP,
        -ETIMEDOUT,
        -ECANCELED,
#ifdef ENOMEDIUM
        -ENOMEDIUM,
#endif
        -4095
    };
    for(unsigned i=0;i<sizeof(source_errors)/sizeof(*source_errors);i++)for(int usb=0;usb<2;usb++){
        fixture();if(usb)f.usb_answer_error=source_errors[i];else f.cd_answer_error=source_errors[i];
        init();
        if(a.page!=ST_PAGE_FAILED||a.failed_class!=SETUP_ERR_SOURCE_READ||a.unattended||a.answers_found)
            fprintf(stderr,"answer lookup errno=%d drive=%c cached_file_stat=0 page=%d unattended=%d found=%d\n",
                    source_errors[i],usb?'F':'D',a.page,a.unattended,a.answers_found);
        assert(a.page==ST_PAGE_FAILED&&a.failed_class==SETUP_ERR_SOURCE_READ&&!a.unattended&&!a.answers_found);
        char want[96];snprintf(want,sizeof(want),"[setup] source path=%c:\\SETUP.INF result=%d",usb?'F':'D',source_errors[i]);
        assert(strstr(f.records,want));no_writes();st_free(&a);
    }
    fixture();init();a.h.file_status=NULL;
    assert(st_answers_load(&a)<0&&!a.unattended&&!a.answers_found&&a.failed_class==SETUP_ERR_SOURCE_READ);
    no_writes();st_free(&a);
    for(int denied=0;denied<2;denied++){
        fixture();init();a.h.file_status=NULL;f.cd_answer_error=denied?-EPERM:-EACCES;
        assert(st_answers_load(&a)<0&&!a.unattended&&!a.answers_found&&a.failed_class==SETUP_ERR_SOURCE_READ);
        no_writes();st_free(&a);
    }
    char large_answer[SETUP_INF_MAX_BYTES+2];memset(large_answer,'x',sizeof(large_answer)-1);large_answer[sizeof(large_answer)-1]=0;
    fixture();f.cd_inf=large_answer;init();assert(a.unattended&&a.answers_found&&!strcmp(a.status.reason,SETUP_ST_TOO_LARGE));
    no_writes();st_free(&a);
    const int file_errors[]={-EPERM,-EACCES,-EFBIG};
    for(unsigned i=0;i<sizeof(file_errors)/sizeof(*file_errors);i++){
        fixture();f.cd_answer_error=file_errors[i];init();
        assert(a.unattended&&a.answers_found&&a.page==ST_PAGE_STATUS);
        assert(!strcmp(a.status.reason,file_errors[i]==-EFBIG?SETUP_ST_TOO_LARGE:SETUP_ST_READ));
        no_writes();st_free(&a);
    }
    fixture();f.cd_answer_error=-EACCES;f.answer_stat_error=-ENOENT;init();
    assert(!a.unattended&&!a.answers_found&&a.failed_class==SETUP_ERR_SOURCE_READ);no_writes();st_free(&a);
    for(int what=0;what<4;what++){
        fixture();if(!what)f.catalogue_error=-EACCES;else if(what==1)f.release_error=-ENXIO;else if(what==2)f.source_error=-EIO;else f.licence_list_error=-ENODEV;
        init();assert(a.page==ST_PAGE_FAILED&&!a.unattended&&!a.answers_found);
        assert(strstr(f.records,what==0?"source path=D:\\CDMANIFE.JSN result=-13":what==1?
            "source path=C:\\SYSTEM\\RELEASE.JSON result=-6":what==2?"source path=D:\\LICENSES\\INDEX.TXT result=-5":
            "source path=C:\\system\\licenses result=-19"));
        no_writes();st_free(&a);
    }
    fixture();init();f.licence_text_error=-EIO;
    assert(st_text_load(&a,"Licence","C:\\system\\licenses\\GPL.TXT",NULL,0)==-EIO);
    assert(strstr(f.records,"source path=C:\\system\\licenses\\GPL.TXT result=-5"));no_writes();st_free(&a);
    puts("PASS Setup answer lookup: absent files interactive, unreadable file read status, unreadable source never unattended");
}
static void unattended(void){
    /* sec-user-02 (contract 5.2, M-Q5): a complete answer file still lacks the
     * two passwords; explicitly unattended mode stops before any disk write. */
    fixture();f.cd_inf=valid;f.usb_inf="invalid";init();assert(a.unattended&&a.page==ST_PAGE_STATUS&&!strcmp(a.answers.source,"D:\\SETUP.INF"));
    assert(!strcmp(a.status.reason,SETUP_ST_MISSING)&&!strcmp(a.status.key,"UserPassword")&&strstr(f.records,"status=stopped reason=missing_answer key=UserPassword"));
    for(unsigned i=0;i<12;i++)st_turn(&a);assert(a.page==ST_PAGE_STATUS&&!setup_fake.prepare_calls&&!setup_fake.execute_calls&&!f.writes);st_free(&a);
    fixture();f.usb_inf=valid;init();assert(a.page==ST_PAGE_STATUS&&!strcmp(a.status.key,"UserPassword")&&f.writes==1&&!strcmp(f.last_path,"F:\\SETUP.STS"));
    assert(strstr(f.written,"reason=missing_answer key=UserPassword")&&!setup_fake.execute_calls);st_free(&a);
    fixture();f.usb_inf="[Setup]\nVersion=1\nUnknown=yes\n";init();assert(a.page==ST_PAGE_STATUS);assert(strstr(f.records,"status=stopped reason=unknown_key key=Unknown"));assert(f.writes==1&&!strcmp(f.last_path,"F:\\SETUP.STS"));assert(!setup_fake.execute_calls);st_free(&a);
    fixture();f.usb_inf="[Setup]\nVersion=1\n";init();assert(a.page==ST_PAGE_STATUS&&!strcmp(a.status.reason,SETUP_ST_MISSING));st_free(&a);
    /* fx-testerlogs round 3: the raw copy is retired; the rescue's log export is the filtered archive, USB only. */
    fixture();init();char result[200];assert(!st_rescue_collect(&a,result,sizeof(result)));assert(f.publishes==1&&!f.writes&&!setup_fake.execute_calls);
    assert(!st_save_report(&a,result,sizeof(result))&&f.writes==2);free(f.zip);f.zip=NULL;st_free(&a);   /* HARDWARE.TXT and the report the collection generated */
    fixture();char without_erase[2048];snprintf(without_erase,sizeof(without_erase),"%s",valid);char *erase=strstr(without_erase,"EraseDisk=yes\n");assert(erase);memmove(erase,erase+14,strlen(erase+14)+1);
    f.usb_inf=without_erase;f.disks[0].part_count=0;f.disks[0].occupied=1;init();assert(a.page==ST_PAGE_STATUS&&!strcmp(a.status.reason,SETUP_ST_CONSENT));assert(!setup_fake.execute_calls);st_free(&a);
    puts("PASS CD precedence, unattended completion/status, USB-only rescue");
}
/* sec-user-02: Passwords page rules, wiping, entropy failure and Back. */
static void account_page(void){
    fixture();init();
    tap(DU_KEY_F10);focus(ST_ID_ACCEPT);tap(DU_KEY_SPACE);tap(DU_KEY_F10);tap(DU_KEY_F10);tap(DU_KEY_F10);tap(DU_KEY_F10);assert(a.page==ST_PAGE_USER);
    focus(ST_ID_USER);type("ciukiuser");tap(DU_KEY_TAB);type("pc");tap(DU_KEY_F10);
    assert(a.page==ST_PAGE_USER&&ui.dialog.kind&&strstr(ui.dialog.text,"reserved"));tap(DU_KEY_ENTER);
    struct du_widget *user=du_get(&ui,ST_ID_USER);du_set_text(user,"ciuki");tap(DU_KEY_F10);assert(a.page==ST_PAGE_ACCOUNT);frame("account-empty");
    struct du_event unicode_key={.type=DU_EV_KEY,.id=ST_ID_SECRET,.key=0x1e,.ch=0xe9};
    for(unsigned k=0;k<128;k++)assert(st_page_event(&a,&unicode_key));
    assert(strlen(a.acct.secret[0])==254);
    memset(a.acct.secret,0,sizeof(a.acct.secret));
    /* Mismatched confirmation, too short, mismatched recovery: nothing kept. */
    /* fx-accounts2: any password is accepted (also short or empty); only confirmations that differ stop the page. */
    static const char *const cases[][4]={{"ciukiciuki","ciukiciuk","rescuedog","rescuedog"},{"uno","una","rescuedog","rescuedog"},
        {"ciukiciuki","ciukiciuki","rescuedog","rescuedgo"},{"ciukiciuki","ciukiciuki","dog","cat"}};
    for(unsigned k=0;k<4;k++){
        focus(ST_ID_SECRET);for(unsigned i=0;i<4;i++){type(cases[k][i]);if(i<3)tap(DU_KEY_TAB);}
        if(!k)frame("account-typed");
        tap(DU_KEY_F10);assert(a.page==ST_PAGE_ACCOUNT&&ui.dialog.kind&&!a.acct.seed_ready&&all_zero(a.acct.secret,sizeof(a.acct.secret)));
        tap(DU_KEY_ENTER);assert(!ui.dialog.kind);
    }
    /* Backspace edits the masked field; entropy failure keeps nothing. */
    focus(ST_ID_SECRET);type("ciukiciukix");tap(DU_KEY_BACKSPACE);assert(!strcmp(a.acct.secret[0],"ciukiciuki"));
    tap(DU_KEY_TAB);type("ciukiciuki");tap(DU_KEY_TAB);type("rescuedog");tap(DU_KEY_TAB);type("rescuedog");
    f.entropy_fail=1;tap(DU_KEY_F10);assert(a.page==ST_PAGE_ACCOUNT&&ui.dialog.kind&&strstr(ui.dialog.text,"randomness")&&!a.acct.seed_ready);
    assert(all_zero(&a.acct,sizeof(a.acct)));tap(DU_KEY_ENTER);f.entropy_fail=0;
    passwords("ciao","osso");assert(a.page==ST_PAGE_NETWORK);   /* fx-accounts2: short passwords */
    /* The seed is the exact Setup recipe of the account codec, no CiukiUser. */
    struct acct_db *d=calloc(1,sizeof(*d));assert(d);assert(!acct_decode(d,1,a.acct.seed,sizeof(a.acct.seed)));
    assert(d->origin==2&&d->count==3&&!strcmp(d->records[2].name,"ciuki")&&d->records[2].flags==5&&d->records[0].flags==6&&d->records[1].flags==2);
    uint8_t v[32];assert(!acct_derive("ciao",d->records[2].salt,ACCT_ITERATIONS,v)&&!memcmp(v,d->records[2].verifier,32));
    assert(!acct_derive("osso",d->records[0].salt,ACCT_ITERATIONS,v)&&!memcmp(v,d->records[0].verifier,32));
    /* fx-accounts2: blank passwords and a Windows-like name build a valid seed, marked blank. */
    {
        uint8_t blank_seed[CIUKI_PROVISION_SEED_BYTES];
        assert(!st_seed_build(blank_seed,"Ciuki Dog","","",entropy,&f));
        assert(!acct_decode(d,1,blank_seed,sizeof(blank_seed))&&!strcmp(d->records[2].name,"Ciuki Dog"));
        assert(d->records[2].flags==(5u|ACCT_BLANK)&&d->records[0].flags==(6u|ACCT_BLANK));
        assert(!acct_derive("",d->records[2].salt,ACCT_ITERATIONS,v)&&!memcmp(v,d->records[2].verifier,32));
        assert(st_seed_build(blank_seed,"Ciuki/Dog","","",entropy,&f)==-EINVAL);
    }
    free(d);
    /* Back to the Passwords page clears the seed and starts from empty fields. */
    tap(DU_KEY_ESC);assert(a.page==ST_PAGE_ACCOUNT&&!a.acct.seed_ready&&!a.answers.account_seed&&all_zero(&a.acct,sizeof(a.acct)));
    /* fx-accounts2: empty fields are two blank passwords, accepted (console logon only). */
    tap(DU_KEY_F10);assert(a.page==ST_PAGE_NETWORK&&a.acct.seed_ready);
    {struct acct_db *b=calloc(1,sizeof(*b));assert(b&&!acct_decode(b,1,a.acct.seed,sizeof(a.acct.seed)));
     assert((b->records[2].flags&ACCT_BLANK)&&(b->records[0].flags&ACCT_BLANK));free(b);}
    no_writes();assert(!strstr(a.log.text,"ciukiciuki")&&!strstr(a.log.text,"rescuedog")&&!strstr(a.log.text,"osso"));st_free(&a);
    /* Install success and failure both wipe the seed after libsetup ran. */
    fixture();init();summary();copy_steps(2);tap(DU_KEY_F10);assert(a.page==ST_PAGE_RESTART&&setup_fake.execute_calls==1);
    assert(!a.acct.seed_ready&&all_zero(&a.acct,sizeof(a.acct))&&!a.plan.answers.account_seed);st_free(&a);
    puts("PASS Passwords page: account-name rules, fx-accounts2 any-password policy (short and blank), confirmations, masked fields, entropy failure, wiping on Back/finish, exact Setup seed without CiukiUser");
}
/* A provisioned installation store: CONSUMED bootstrap.state, accounts.db and
 * allocation watermark, written with the account service's codecs. */
static void store_file(const char *root,const char *name,const void *p,size_t n){
    char path[700];snprintf(path,sizeof(path),"%s/%s",root,name);FILE *fp=fopen(path,"wb");assert(fp);assert(fwrite(p,1,n,fp)==n);assert(!fclose(fp));
}
static void provisioned_store(const char *root){
    mkdir(root,0700);
    struct acct_db *d=calloc(1,sizeof(*d));assert(d);
    d->generation=7;d->next_uid=1002;d->count=4;d->origin=2;d->sid[0]=11;d->sid[1]=22;d->sid[2]=33;
    d->records[0]=(struct acct_record){.uid=500,.flags=6,.groups=3,.kdf=1,.iterations=ACCT_ITERATIONS,.name="CiukiAdministrator"};
    d->records[1]=(struct acct_record){.uid=501,.flags=2,.groups=4,.name="Guest"};
    d->records[2]=(struct acct_record){.uid=1000,.flags=5,.groups=3,.kdf=1,.iterations=ACCT_ITERATIONS,.name="Alice"};
    d->records[3]=(struct acct_record){.uid=1001,.flags=5,.groups=2,.kdf=1,.iterations=ACCT_ITERATIONS,.name="Bob"};
    for(unsigned i=0;i<4;i++)if(d->records[i].kdf){memset(d->records[i].salt,(int)(i+1),16);assert(!acct_derive("forgotten1",d->records[i].salt,ACCT_ITERATIONS,d->records[i].verifier));}
    static uint8_t bytes[ACCT_FILE_MAX];size_t n;assert(!acct_encode(d,0,bytes,sizeof(bytes),&n));store_file(root,"accounts.db",bytes,n);
    struct acct_bootstrap b={.state=5,.origin=2,.volume=(uint64_t)2048<<32|0x1234abcdu,.sid={11,22,33},.next_uid=1002,.flags=3,
        .transaction=7,.accounts_generation=7,.owner_generation=3,.generation=9};
    memset(b.seed_digest,0x5a,32);uint8_t state[160];assert(!acct_boot_encode(&b,state,160));store_file(root,"bootstrap.state",state,160);
    uint8_t alloc[96]={0};memcpy(alloc,"CIUKIALC",8);for(unsigned i=0;i<8;i++)alloc[8+i]=(uint8_t)(b.volume>>(8*i));
    for(unsigned j=0;j<3;j++){alloc[16+4*j]=(uint8_t)d->sid[j];}alloc[28]=0xea;alloc[29]=3;alloc[32]=7;sha256(alloc,64,alloc+64);
    store_file(root,"accounts.alloc.0",alloc,96);free(d);
}
static void repair_blank_metadata(void){
    for(unsigned blank=0;blank<2;blank++) {
        char root[600];snprintf(root,sizeof(root),"%s/repair-blank-%u",folder,blank);provisioned_store(root);
        struct acct_posix_io posix;struct acct_io io;assert(!acct_io_posix(&posix,root,&io));
        uint8_t bytes[ACCT_FILE_MAX+128],verify[32];size_t n=0;
        struct acct_db *db=calloc(1,sizeof(*db));assert(db);
        assert(!io.read(io.ctx,"accounts.db",bytes,sizeof(bytes),&n)&&!acct_decode(db,0,bytes,n));
        if(blank)db->records[0].flags|=ACCT_BLANK;
        assert(!acct_derive(blank ? "" : "old",db->records[0].salt,ACCT_ITERATIONS,db->records[0].verifier));
        assert(!acct_encode(db,0,bytes,sizeof(bytes),&n));store_file(root,"accounts.db",bytes,n);
        const char *password=blank ? "new" : "";struct st_repair state;
        f.entropy_fail=0;assert(!st_repair_execute(&io,password,entropy,&f,&state));
        assert(!io.read(io.ctx,"accounts.local",bytes,sizeof(bytes),&n)&&n>128);
        assert(!memcmp(bytes,"CIABLOB1",8)&&!memcmp(bytes+64,"CIACTLC4",8)&&!acct_decode(db,0,bytes+128,n-128));
        assert(!!(db->records[0].flags&ACCT_BLANK)==!password[0]);
        assert(!acct_derive(password,db->records[0].salt,ACCT_ITERATIONS,verify)&&!memcmp(verify,db->records[0].verifier,32));
        free(db);
    }
    puts("PASS offline repair blank -> nonblank and nonblank -> blank metadata and verifiers");
}
static void repair(void){
    repair_blank_metadata();
    char root[600];snprintf(root,sizeof(root),"%s/repair-store",folder);provisioned_store(root);
    fixture();snprintf(f.repair_root,sizeof(f.repair_root),"%s",root);f.repair_letter='E';
    f.volumes_n=3;f.volumes[2]=(struct st_volume){.letter='E',.usb=0,.writable=1};strcpy(f.volumes[2].fs,"FAT32");init();
    st_action(&a,ST_ID_RESCUE);assert(a.page==ST_PAGE_RESCUE);frame("rescue-repair-link");
    focus(ST_ID_REPAIR);tap(DU_KEY_ENTER);assert(a.page==ST_PAGE_REPAIR&&a.repair_volumes==1&&a.repair_letters[0]=='E'&&!a.repair_state);
    assert(strstr(a.repair_status,"intact")&&a.repair.count==4&&a.repair.generation==7);frame("repair");
    /* Mismatch: refused before any write. Decline: nothing written. */
    focus(ST_ID_SECRET);type("newrecovery");tap(DU_KEY_TAB);type("newrecoverx");st_action(&a,ST_ID_REPAIR_RUN);
    assert(ui.dialog.kind&&ui.dialog.id==ST_DLG_MESSAGE&&all_zero(a.acct.secret,sizeof(a.acct.secret)));tap(DU_KEY_ENTER);
    char probe[700];struct stat sb;snprintf(probe,sizeof(probe),"%s/accounts.local",root);assert(stat(probe,&sb));
    focus(ST_ID_SECRET);type("newrecovery");tap(DU_KEY_TAB);type("newrecovery");st_action(&a,ST_ID_REPAIR_RUN);
    assert(ui.dialog.kind&&ui.dialog.id==ST_DLG_REPAIR&&strstr(ui.dialog.text,"drive E:"));frame("repair-confirm");
    tap(DU_KEY_ENTER);assert(!ui.dialog.kind&&stat(probe,&sb)&&all_zero(a.acct.secret,sizeof(a.acct.secret))&&strstr(f.records,"result=declined"));
    /* Confirmed: two reserved generations and the local intent, nothing else. */
    focus(ST_ID_SECRET);type("newrecovery");tap(DU_KEY_TAB);type("newrecovery");st_action(&a,ST_ID_REPAIR_RUN);
    tap(DU_KEY_LEFT);tap(DU_KEY_ENTER);
    assert(a.repair_state==1&&!stat(probe,&sb)&&a.repair.next_generation==9&&strstr(f.records,"action=account_repair result=ok letter=E generation=9"));
    assert(!strstr(f.records,"newrecovery")&&!strstr(a.log.text,"newrecovery")&&all_zero(a.acct.secret,sizeof(a.acct.secret)));frame("repair-done");
    snprintf(probe,sizeof(probe),"%s/accounts.db",root);FILE *fp=fopen(probe,"rb");assert(fp);static uint8_t db_bytes[ACCT_FILE_MAX];size_t dn=fread(db_bytes,1,sizeof(db_bytes),fp);fclose(fp);
    struct acct_db *d=calloc(1,sizeof(*d));assert(d&&!acct_decode(d,0,db_bytes,dn)&&d->generation==7);free(d); /* accounts.db itself untouched */
    st_free(&a);
    /* A second repair before the next start finds the pending change. */
    fixture();snprintf(f.repair_root,sizeof(f.repair_root),"%s",root);f.repair_letter='E';
    f.volumes_n=3;f.volumes[2]=(struct st_volume){.letter='E',.writable=1};init();st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_REPAIR);
    assert(a.page==ST_PAGE_REPAIR&&a.repair_state==2&&strstr(a.repair_status,"waiting to finish")&&du_get(&ui,ST_ID_REPAIR_RUN)->disabled);
    no_writes();st_free(&a);
    /* No installation: no candidate, nothing enabled. */
    fixture();init();st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_REPAIR);assert(a.page==ST_PAGE_REPAIR&&!a.repair_volumes&&du_get(&ui,ST_ID_REPAIR_RUN)->disabled);
    tap(DU_KEY_ESC);assert(a.page==ST_PAGE_RESCUE);no_writes();st_free(&a);
    puts("PASS confirmed account repair: identified installation, backup warning, confirmation, decline/mismatch write nothing, local intent only, pending change refused, secrets wiped and never logged");
}
/* fx-bc-st2: System Recovery from the rescue console, through the real
 * offline transaction, set file and Registry Checker engine. */
static void tree_put(const char *path,const void *p,size_t n){
    char dir[1024];snprintf(dir,sizeof(dir),"%s",path);
    for(char *q=dir+1;*q;q++)if(*q=='/'){*q=0;mkdir(dir,0700);*q='/';}
    FILE *fp=fopen(path,"wb");assert(fp);assert(fwrite(p,1,n,fp)==n);assert(!fclose(fp));
}
static uint8_t *rv_stream[SR_PARTS];static size_t rv_bytes[SR_PARTS];
static struct sr_manifest rv_manifest;
static int rv_valid(void *c,const struct sr_identity *id){(void)c;return id->transaction==rv_manifest.identity.transaction?0:-EAGAIN;}
static int rv_read(void *c,unsigned part,uint64_t at,void *out,unsigned n){(void)c;memcpy(out,rv_stream[part]+at,n);return 0;}
static int rv_fail_step;static const char *rv_fail;
static int rv_fault(void *c,const char *step){(void)c;if(rv_fail&&!strcmp(step,rv_fail)&&!rv_fail_step++)return -EIO;return 0;}
static void recovery_set(const char *path){
    char src[1024];snprintf(src,sizeof(src),"%s/rv-source/system/settings/desktop.cfg",folder);tree_put(src,"wallpaper=Ciuki\n",16);
    snprintf(src,sizeof(src),"%s/rv-source/system/BOOT.CFG",folder);tree_put(src,"safe=0\n",7);
    snprintf(src,sizeof(src),"%s/rv-source",folder);
    assert(!rc_snapshot(src,"System Recovery",1792713600,true,&rv_stream[SR_REGISTRY],&rv_bytes[SR_REGISTRY]));
    static const unsigned sizes[SR_PARTS]={0,864,288,5000};
    for(unsigned i=1;i<SR_PARTS;i++){rv_bytes[i]=sizes[i];rv_stream[i]=malloc(sizes[i]);assert(rv_stream[i]);for(unsigned j=0;j<sizes[i];j++)rv_stream[i][j]=(uint8_t)(j*3+i);}
    memset(&rv_manifest,0,sizeof(rv_manifest));
    rv_manifest.identity=(struct sr_identity){0x1234abcd5678ull,(uint64_t)2048<<32|0x1234abcdu,7,3,{11,22,33}};
    for(unsigned i=0;i<SR_PARTS;i++){rv_manifest.stream[i].bytes=rv_bytes[i];rv_manifest.stream[i].generation=i==1?7:i==2?3:9;sha256(rv_stream[i],rv_bytes[i],rv_manifest.stream[i].digest);}
    char dir[1024];snprintf(dir,sizeof(dir),"%s",path);*strrchr(dir,'/')=0;tree_put(path,"x",1);
    struct sr_source source={NULL,rv_valid,rv_read};assert(!sr_set_write(path,&rv_manifest,&source));
}
static void recovery_scenario(void){
    char set[1024],store[1024],root[1024],probe[1100],said[320];struct stat sb;
    /* fx-sfix-r7 (review P1): the set lives on the installation, in its
     * SYSTEM-only folder; a \CIUKIREC set on another drive (writable by any
     * user of a removable medium) is never offered. */
    snprintf(set,sizeof(set),"%s/E" SR_SET_PATH,folder);recovery_set(set);
    snprintf(probe,sizeof(probe),"%s/F/CIUKIREC/SYSTEM.CRS",folder);tree_put(probe,"legacy",6);
    snprintf(root,sizeof(root),"%s/E",folder);snprintf(store,sizeof(store),"%s/E/System/Security",folder);
    snprintf(probe,sizeof(probe),"%s/E/system/settings/x",folder);tree_put(probe,"",0);
    snprintf(probe,sizeof(probe),"%s/x",store);tree_put(probe,"",0);remove(probe);
    provisioned_store(store);
    uint8_t sid[64]={0};memcpy(sid,"CIUKISID",8);sid[8]=11;sid[12]=22;sid[16]=33;
    uint64_t volume=(uint64_t)2048<<32|0x1234abcdu;for(unsigned i=0;i<8;i++)sid[24+i]=(uint8_t)(volume>>(8*i));
    sha256(sid,32,sid+32);snprintf(probe,sizeof(probe),"%s/machine.sid",store);tree_put(probe,sid,64);
    fixture();snprintf(f.repair_root,sizeof(f.repair_root),"%s",store);f.repair_letter='E';
    f.volumes_n=3;f.volumes[2]=(struct st_volume){.letter='E',.usb=0,.writable=1};strcpy(f.volumes[2].fs,"FAT32");init();
    a.recovery.fault=rv_fault;
    st_action(&a,ST_ID_RESCUE);assert(a.page==ST_PAGE_RESCUE);frame("rescue-recovery-link");
    focus(ST_ID_RECOVERY);tap(DU_KEY_ENTER);
    assert(a.page==ST_PAGE_RECOVERY&&a.recovery.set_count==1&&a.recovery.sets[0].letter=='E'&&a.recovery.target_count==1);
    assert(a.recovery.sids[0][0]==11&&a.recovery.sids[0][1]==22&&a.recovery.sids[0][2]==33);
    assert(a.recovery.targets[0]=='E'&&a.recovery.volumes[0]==volume&&!a.recovery.pending&&!du_get(&ui,ST_ID_RECOVERY_RUN)->disabled);
    frame("recovery");
    /* Decline writes nothing. */
    st_action(&a,ST_ID_RECOVERY_RUN);assert(ui.dialog.kind&&ui.dialog.id==ST_DLG_RECOVERY&&strstr(ui.dialog.text,"drive E:"));
    frame("recovery-confirm");tap(DU_KEY_ESC);
    snprintf(probe,sizeof(probe),"%s/System/Recovery",root);assert(stat(probe,&sb)&&!sr_logon_blocked(root));
    /* A cut after the decision: the next time the page opens it finishes. */
    rv_fail="apply";rv_fail_step=0;
    st_action(&a,ST_ID_RECOVERY_RUN);tap(DU_KEY_LEFT);tap(DU_KEY_ENTER);
    st_recovery_status(&a,said,sizeof(said));assert(a.recovery.state==3&&sr_logon_blocked(root)&&strstr(said,"finishes it"));frame("recovery-interrupted");
    st_action(&a,ST_ID_CLOSE);st_action(&a,ST_ID_RECOVERY);
    assert(a.page==ST_PAGE_RECOVERY&&a.recovery.pending==1&&du_get(&ui,ST_ID_RECOVERY_SET)->disabled);frame("recovery-pending");
    st_action(&a,ST_ID_RECOVERY_RUN);assert(ui.dialog.kind&&strstr(ui.dialog.text,"interrupted"));tap(DU_KEY_LEFT);tap(DU_KEY_ENTER);
    assert(a.recovery.state==1&&a.recovery.job.resumed==1&&strstr(f.records,"action=system_recovery letter=E result=1"));
    frame("recovery-done");
    /* Restored: the CRB is the next start's ScanReg restore, the account,
     * owner and profile streams wait for the account service, logon closed. */
    char pending[16];assert(rc_pending(root,pending)==1);
    static const char *const names[]={"PENDING","ACCOUNT.STM","OWNER.STM","FILES.CBK","RESTORED"};
    for(unsigned i=0;i<5;i++){snprintf(probe,sizeof(probe),"%s/System/Recovery/%s",root,names[i]);assert(!stat(probe,&sb));}
    snprintf(probe,sizeof(probe),"%s/System/Recovery/LEASE",root);assert(stat(probe,&sb));
    struct sr_manifest m;assert(sr_boot_pending_read(root,&m)==1&&m.identity.transaction==rv_manifest.identity.transaction);
    assert(sr_logon_blocked(root));
    snprintf(probe,sizeof(probe),"%s/System/Recovery/ACCOUNT.STM",root);assert(!sr_stream_check(probe,&rv_manifest.stream[SR_ACCOUNTS]));
    /* fx-sfix-r7 (review P0): the rescue page sees a first-start import that
     * never finished and can give it up; the installation keeps its accounts. */
    st_action(&a,ST_ID_CLOSE);st_action(&a,ST_ID_RECOVERY);
    assert(a.page==ST_PAGE_RECOVERY&&a.recovery.pending==4&&!du_get(&ui,ST_ID_RECOVERY_RUN)->disabled);frame("recovery-import-waiting");
    st_action(&a,ST_ID_RECOVERY_RUN);assert(ui.dialog.kind&&strstr(ui.dialog.text,"Cancel the unfinished"));frame("recovery-import-cancel-confirm");
    tap(DU_KEY_LEFT);tap(DU_KEY_ENTER);
    assert(a.recovery.state==4&&!a.recovery.pending&&!sr_logon_blocked(root)&&strstr(f.records,"action=system_recovery_cancel_import letter=E result=0"));
    snprintf(probe,sizeof(probe),"%s/System/Recovery/ACCOUNT.STM",root);assert(stat(probe,&sb));
    snprintf(probe,sizeof(probe),"%s/System/Recovery/RESTORED",root);assert(stat(probe,&sb));frame("recovery-import-cancelled");
    /* A damaged marker: seen as damaged, given up the same way. */
    snprintf(probe,sizeof(probe),"%s/System/Recovery/PENDING",root);tree_put(probe,"damaged",7);assert(sr_logon_blocked(root));
    st_action(&a,ST_ID_CLOSE);st_action(&a,ST_ID_RECOVERY);
    assert(a.recovery.pending==5&&!du_get(&ui,ST_ID_RECOVERY_RUN)->disabled);frame("recovery-import-damaged");
    st_action(&a,ST_ID_RECOVERY_RUN);tap(DU_KEY_LEFT);tap(DU_KEY_ENTER);
    assert(a.recovery.state==4&&!sr_logon_blocked(root));
    st_free(&a);
    /* fx-sfix-r7 (review P1): a set made on another installation (another
     * SID) is refused at the confirmation; nothing is written. */
    rv_manifest.identity.sid[2]=34;
    {struct sr_source source={NULL,rv_valid,rv_read};assert(!sr_set_write(set,&rv_manifest,&source));}
    fixture();snprintf(f.repair_root,sizeof(f.repair_root),"%s",store);f.repair_letter='E';
    f.volumes_n=3;f.volumes[2]=(struct st_volume){.letter='E',.usb=0,.writable=1};strcpy(f.volumes[2].fs,"FAT32");init();
    st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_RECOVERY);assert(a.recovery.set_count==1&&!a.recovery.pending);
    st_action(&a,ST_ID_RECOVERY_RUN);assert(ui.dialog.kind&&strstr(ui.dialog.text,"another CiukiOS installation"));frame("recovery-foreign");
    tap(DU_KEY_ENTER);
    assert(strstr(f.records,"action=system_recovery_refused reason=foreign_installation")&&!sr_logon_blocked(root));
    snprintf(probe,sizeof(probe),"%s/System/Recovery/LEASE",root);assert(stat(probe,&sb));
    st_free(&a);
    rv_manifest.identity.sid[2]=33;
    {struct sr_source source={NULL,rv_valid,rv_read};assert(!sr_set_write(set,&rv_manifest,&source));}
    /* A damaged set is refused before anything is written. */
    FILE *fp=fopen(set,"r+b");assert(fp);assert(!fseek(fp,SR_MANIFEST_BYTES+100,SEEK_SET));int c=fgetc(fp);assert(!fseek(fp,SR_MANIFEST_BYTES+100,SEEK_SET));fputc(c^1,fp);fclose(fp);
    fixture();snprintf(f.repair_root,sizeof(f.repair_root),"%s",store);f.repair_letter='E';
    f.volumes_n=3;f.volumes[2]=(struct st_volume){.letter='E',.usb=0,.writable=1};strcpy(f.volumes[2].fs,"FAT32");init();
    st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_RECOVERY);assert(a.recovery.set_count==1);
    st_action(&a,ST_ID_RECOVERY_RUN);tap(DU_KEY_LEFT);tap(DU_KEY_ENTER);
    st_recovery_status(&a,said,sizeof(said));assert(a.recovery.state==3&&strstr(said,"damaged")&&!sr_logon_blocked(root));frame("recovery-damaged");
    st_language_choose(&a,"it");st_page_build(&a);frame("recovery-it");st_language_choose(&a,"en");
    st_free(&a);
    /* No set and no installation: nothing is enabled. */
    fixture();init();st_action(&a,ST_ID_RESCUE);st_action(&a,ST_ID_RECOVERY);
    assert(a.page==ST_PAGE_RECOVERY&&du_get(&ui,ST_ID_RECOVERY_RUN)->disabled);tap(DU_KEY_ESC);assert(a.page==ST_PAGE_RESCUE);no_writes();st_free(&a);
    for(unsigned i=0;i<SR_PARTS;i++)free(rv_stream[i]);
    puts("PASS System Recovery (Setup): fx-sfix-r7 set only from the installation's SYSTEM-only folder, another installation's set refused, unfinished or damaged first-start import cancelled; set and installation found, confirmation, decline writes nothing, cut after the decision finished on reopen, ScanReg next-start restore and pending first-start import, damaged set refused, logon closed while pending");
}
static int source_bias;
static int source_rtc_offset(void *ctx,int32_t *seconds) { (void)ctx; *seconds=source_bias; return 0; }
static void timezone_defaults(void)
{
    /* Language-only answer files used to stay in UTC until the language
     * page was clicked; Keyboard=us must not defeat Language=it. */
    fixture(); f.cd_inf="[Setup]\nVersion=2\nLanguage=it\nKeyboard=us\n"; init();
    assert(a.tz==st_zone_find("Europe/Rome") && !a.tz_chosen && !a.clock_utc);
    a.unattended=0;
    a.h.rtc_offset=source_rtc_offset;
    source_bias=7200; assert(st_clock_basis(&a,rtc(&f))==rtc(&f));
    source_bias=0; a.clock_utc=1; assert(st_clock_basis(&a,rtc(&f))==rtc(&f)); a.clock_utc=0;
    st_goto(&a, ST_PAGE_USER);
    /* A fresh local RTC was previously read as UTC: Rome must reinterpret
     * that calendar, not add two summer hours and write them back. */
    assert(a.clock_shown==rtc(&f)-7200);
    focus(ST_ID_KBD); tap(DU_KEY_UP); tap(DU_KEY_DOWN);
    assert(a.kbd==1 && a.tz==st_zone_find("Europe/Rome"));
    st_page_collect(&a);
    assert(!strcmp(a.answers.tz_zone,"Europe/Rome") && a.answers.tz_minutes==60 && a.answers.clock==SETUP_CLOCK_LOCAL);
    du_set_text(du_get(&ui,ST_ID_USER),"Ciuki");du_set_text(du_get(&ui,ST_ID_COMPUTER),"CIUKI-PC");
    tap(DU_KEY_F10); assert(a.page==ST_PAGE_ACCOUNT && a.answers.clock_adjust_s==-7200);
    st_free(&a);
    fixture(); f.cd_inf="[Setup]\nVersion=2\nLanguage=it\nTimeZone=Etc/UTC\n"; init();
    assert(a.tz==st_zone_find("Etc/UTC") && a.tz_chosen);
    assert(!st_language_choose(&a,"it") && a.tz==st_zone_find("Etc/UTC")); st_free(&a);
    fixture(); init(); assert(a.tz==st_zone_find("Etc/UTC") && !a.clock_utc);
    assert(!st_language_choose(&a,"it"));
    assert(!strcmp(st_keyboards[a.kbd].id,"it"));
    st_goto(&a,ST_PAGE_USER);st_page_collect(&a);assert(!strcmp(a.answers.keyboard,"it"));
    assert(!st_language_choose(&a,"en")); /* restore the fixture's UI language before frame goldens */
    st_free(&a);
    puts("PASS Setup time-zone defaults: Language=it with US keyboard, keyboard changes, collected Rome/local answers, explicit UTC preserved, English fallback");
}
static void caretblink_case(void)
{
    fixture();init();a.page=ST_PAGE_ACCOUNT;st_page_build(&a);focus(ST_ID_SECRET);
    ui.input_blink_ms=100;ui.now=f.now=1000000000ull;ui.input_caret_on=1;ui.input_caret_deadline=1100000000ull;
    st_render(&a);struct du_rect r=du_active_text_caret(&ui);assert(r.w==1 && r.h>0);
    uint32_t visible=pixels[r.y*ST_W+r.x];
    du_tick(&ui,1100000000ull);assert(!ui.input_caret_on && ui.dirty==3);
    assert(ui.invalid.x==r.x && ui.invalid.y==r.y && ui.invalid.w==r.w && ui.invalid.h==r.h);
    st_render(&a);assert(pixels[r.y*ST_W+r.x]!=visible);
    ui.input_blink_ms=0;ui.input_caret_deadline=0;du_tick(&ui,1200000000ull);
    assert(ui.input_caret_on && du_next_deadline(&ui)==UINT64_MAX);
    ui.input_blink_ms=100;ui.input_caret_deadline=1300000000ull;
    f.now=1300000000ull;ui.dirty=0;st_turn(&a);assert(!ui.input_caret_on); /* real Setup loop ticks */
    du_window_focus(&ui,0);assert(!du_active_text_caret(&ui).w);st_free(&a);
    puts("PASS Setup caret: secret canvas, exact rate, rectangle-only renderer, steady, focus and production loop tick");
}
/* fx-reportdest: focused frames avoid unrelated installer/storage scenarios. */
static void reportdest_frames(void)
{
    for(int it=0;it<2;it++) {
        fixture();init();assert(!st_language_choose(&a,it?"it":"en"));
        st_action(&a,ST_ID_RESCUE);
        const char *help=st_help(ST_PAGE_RESCUE);
        assert(strstr(help,"https://") && strstr(help,it?"modulo":"form"));
        tap(DU_KEY_F1);assert(ui.dialog.kind);
        frame(it?"it-report-destination-help":"report-destination-help");
        tap(DU_KEY_ESC);
        for(int partial=0;partial<2;partial++) {
            st_rescue_result(&a,partial?"CIUKILOG.ZIP (25 KB); MANIFEST.TXT.":"CIUKILOG.ZIP (25 KB).",0);
            assert(ui.dialog.kind && strstr(ui.dialog.text,"https://"));
            assert(strstr(ui.dialog.text,it?"modulo":"form"));
            assert(strstr(ui.dialog.text,it?"descrizione":"description"));
            assert(strstr(ui.dialog.text,it?"casella":"box"));
            if(partial) assert(strstr(ui.dialog.text,"MANIFEST.TXT"));
            frame(it?(partial?"it-report-partial":"it-report-destination"):(partial?"report-partial":"report-destination"));
            tap(DU_KEY_ESC);
        }
        st_rescue_result(&a,"Failed: CIUKILOG.ZIP.",-EIO);
        assert(ui.dialog.kind && !strstr(ui.dialog.text,"https://"));
        tap(DU_KEY_ESC);
        assert(!st_language_choose(&a,"en"));st_free(&a);
    }
}
static void ahci_destination(struct st_disk *d)
{d->slot=2;d->unit=0;d->controller=1;d->hardware=0x29228086;d->channel=0;}
static void disk_selection(void)
{
    /* Native enumeration is ascending disk number; preserve an installable
     * selection, otherwise choose the first installable entry. */
    fixture();ahci_destination(&f.disks[0]);init();st_goto(&a,ST_PAGE_DISK);
    assert(a.stop==ST_STOP_NONE&&st_selected_disk(&a)==&a.disks[0]);
    assert(strstr(f.records,"[setup] destination disk=4 install=none\n"));
    st_action(&a,ST_ID_NEXT);assert(a.answers.disk==SETUP_DISK_SLOT_BASE+4);no_writes();st_free(&a);
    fixture();f.disks_n=2;f.disks[1]=f.disks[0];ahci_destination(&f.disks[1]);
    init();st_goto(&a,ST_PAGE_DISK);assert(st_selected_disk(&a)==&a.disks[0]);
    assert(strstr(f.records,"[setup] destination disk=0 install=none\n"));
    st_action(&a,ST_ID_DISK_NEXT);assert(st_selected_disk(&a)==&a.disks[1]);
    assert(strstr(f.records,"[setup] destination disk=4 install=none\n"));
    st_inventory(&a);assert(st_selected_disk(&a)==&a.disks[1]);
    st_action(&a,ST_ID_NEXT);assert(a.answers.disk==SETUP_DISK_SLOT_BASE+4);no_writes();st_free(&a);
    fixture();f.disks_n=2;f.disks[1]=f.disks[0];ahci_destination(&f.disks[1]);f.disks[0].installable=0;
    init();st_goto(&a,ST_PAGE_DISK);assert(st_selected_disk(&a)==&a.disks[1]);
    assert(strstr(f.records,"[setup] destination disk=4 install=none\n"));
    assert(!strstr(f.records,"[setup] destination disk=0 "));
    st_action(&a,ST_ID_DISK_PREV);assert(st_selected_disk(&a)==&a.disks[0]);
    struct du_widget *next_disk=du_get(a.ui,ST_ID_NEXT);assert(next_disk&&next_disk->disabled);
    assert(!strstr(f.records,"[setup] destination disk=0 "));no_writes();st_free(&a);
    puts("PASS Setup destinations: AHCI-only disk 4, IDE before AHCI, selection retained, refused disk excluded");
    fixture();f.disks_n=2;f.disks[1]=f.disks[0];f.disks[1].slot=7;f.disks[1].unit=1;
    strcpy(f.disks[1].serial,"SATA-15");init();st_goto(&a,ST_PAGE_DISK);
    assert(st_selected_disk(&a)==&a.disks[0]);
    st_action(&a,ST_ID_DISK_NEXT);assert(st_selected_disk(&a)==&a.disks[1]);
    frame("sata-destination");no_writes();
    st_action(&a,ST_ID_NEXT);assert(a.answers.disk==SETUP_DISK_SLOT_BASE+15);no_writes();st_free(&a);
    fixture();f.disks[0].slot=6;f.disks[0].unit=1;init();
    assert(a.stop==ST_STOP_NONE && st_selected_disk(&a)->slot==6);st_free(&a);
    puts("PASS fx-isosata Setup selection: two disks, slot 15 selected, SATA-only hardware accepted");
}
#include "setupui_test.h"
int main(int argc,char **argv){setvbuf(stdout,NULL,_IOLBF,0);assert(argc==3||argc==4);folder=argv[2];FILE *fp=fopen(argv[1],"rb");assert(fp);assert(fread(portrait,4,256*256,fp)==256*256);fclose(fp);component_availability();setupnet_cases();if(argc==4 && !strcmp(argv[3],"--setupui")){setupui_frames();native_tests(portrait);return 0;}if(argc==4 && !strcmp(argv[3],"--isoinstall")){interactive();return 0;}if(argc==4 && !strcmp(argv[3],"--source-lookup")){answer_lookup_errors();licence_inventory();fixture();init();frame("source-welcome");st_free(&a);native_tests(portrait);return 0;}if(argc==4){assert(!strcmp(argv[3],"--reportdest"));reportdest_frames();return 0;}isodevices_hardware();parser();disk_selection();timezone_defaults();caretblink_case();renders();renders_italian();setupui_frames();destination_page();typed_name();interactive();errors();power_retries();power_button();rescue_report();rescue_collect();rescue_upload();rescue_collect_round3();rescue_collect_round4();memory_failures();licence_inventory();answer_lookup_errors();unattended();account_page();repair();recovery_scenario();native_tests(portrait);link_tests();return 0;}
