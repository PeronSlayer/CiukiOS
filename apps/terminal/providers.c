/* SPDX-License-Identifier: MIT
 * fx-sshcmd: the command interpreter's providers that need no desktop window,
 * shared by the Terminal window (main.c) and the console front-end
 * (console_main.c): the device records of /dev/net, /dev/mixer and
 * /dev/media, the process list, the display query, the file attributes,
 * volume labels and free space (the calls Files uses), FORMAT's editor path,
 * system call 97 of Date/Time Properties and SYSTEMINFO's facts. Each
 * provider's ctx is the front-end, whose first member is its struct terminal. */
#include "terminal.h"
#include "l10n.h"
#include "../../sdk/libdisk/partition_tool.h"
#include <ciuki/net.h>
#include <ciuki/audio.h>
#include <ciuki/proc.h>
#include <ciuki/fileinfo.h>
#include <ciuki/display.h>
#include <ciuki/devices.h>
#include <ciuki/timezone.h>
#include <ciuki/tzdata.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>
static int device(const char *path,uint32_t op,void *record,unsigned bytes)
{
    int fd=open(path,O_RDONLY|O_CLOEXEC); if(fd<0)return -errno;
    int r=ciuki_devctl(fd,op,record,bytes); int error=errno; close(fd); return r ? -error : 0;
}
static int format(void *ctx,int write,struct ciuki_media_format *r)
{
    /* An unmounted fixed partition retains its boot-assigned letter. The
     * shared editor path refuses mounted/system volumes under its lease. */
    if (r->drive>=3) {
        int fixed=pt_format_drive(r->drive,write!=0,r);
        if (fixed!=-ENOENT) {
            if(fixed==1) { term_write((struct terminal *)ctx,_("Restart the computer to use the new drive\n"));return 0; }
            return fixed;
        }
    }
    if (!write && !r->generation) {
        struct ciuki_media_state state={.version=CIUKI_MEDIA_VERSION,.size=sizeof(state)};
        int e=device("/dev/media",MEDIA_GET_STATE,&state,sizeof(state)); if(e)return e;
        r->generation=state.generation[r->drive];
    }
    return device("/dev/media",write ? MEDIA_FORMAT : MEDIA_GET_FORMAT,r,sizeof(*r));
}
static int net(void *ctx,struct ciuki_net_state *s) { (void)ctx; return device("/dev/net",NET_GET_STATE,s,sizeof(*s)); }
static int mixer(void *ctx,struct ciuki_mixer_master *s) { (void)ctx; return device("/dev/mixer",MIXER_GET_MASTER,s,sizeof(*s)); }
/* fx-sshfix M2: with the session of each process (TASKLIST's Session Name/Session#). */
static int processes(void *ctx,void *s,unsigned bytes) { (void)ctx; int n=ciuki_proc_list_sessions(s,bytes); return n<0 ? -errno : n; }
static int display(void *ctx,struct ciuki_display_info *s) { (void)ctx; return ciuki_display_query(s); }
/* G27: ATTRIB, LABEL, VOL and CHKDSK use the same calls as Files (syscall 98 and /dev/media). */
static int attributes(void *ctx,const char *path,uint32_t value) { (void)ctx; return ciuki_set_attributes(path,value) ? -errno : 0; }
/* fx-ntfswrite round 3: COMPACT (system call 98, CIUKI_FILE_INFO_COMPRESSION). */
static int compression(void *ctx,const char *path,int on,int force) { (void)ctx; return ciuki_set_compression(path,on,force) ? -errno : 0; }
/* fx-sshchk round 3: DIR /X */
static int short_name(void *ctx,const char *path,char out[16])
{
    (void)ctx; struct ciuki_file_info info;
    if(ciuki_file_info_get(path,&info)) return -errno;
    if(!(info.mask&CIUKI_FILE_INFO_SHORT_NAME) || !memchr(info.short_name,0,sizeof(info.short_name))) return -ENOENT;
    memcpy(out,info.short_name,sizeof(info.short_name)); return 0;
}
/* fx-ntfsbeta round 2: LABEL/VOL use the 160-byte record: the whole label
 * (long_label), set through long_label under the volume's rules (FAT: 11
 * characters, upper case; NTFS: 32, case kept), decided by the kernel. */
_Static_assert(TERM_LABEL==CIUKI_MEDIA_LABEL_TEXT,"terminal label buffer");
static int label_get(void *ctx,unsigned drive,char out[TERM_LABEL])
{
    (void)ctx; struct ciuki_media_label r={.version=CIUKI_MEDIA_VERSION,.size=sizeof(r),.drive=drive};
    int e=device("/dev/media",MEDIA_GET_LABEL,&r,sizeof(r)); if(!e)snprintf(out,TERM_LABEL,"%s",r.long_label); return e;
}
static int label_set(void *ctx,unsigned drive,const char *label)
{
    (void)ctx; struct ciuki_media_label r={.version=CIUKI_MEDIA_VERSION,.size=sizeof(r),.drive=drive,.flags=CIUKI_MEDIA_LABEL_LONG};
    if(strlen(label)>=sizeof(r.long_label))return -EINVAL; strcpy(r.long_label,label);
    return device("/dev/media",MEDIA_SET_LABEL,&r,sizeof(r));
}
static int space(void *ctx,unsigned drive,uint64_t *total,uint64_t *free_bytes)
{
    (void)ctx; struct ciuki_media_space sp={.version=CIUKI_MEDIA_VERSION,.size=sizeof(sp),.drive=drive};
    int e=device("/dev/media",MEDIA_GET_SPACE,&sp,sizeof(sp)); if(e)return e;
    *total=(uint64_t)sp.cluster_bytes*sp.total_clusters; *free_bytes=(uint64_t)sp.cluster_bytes*sp.free_clusters; return 0;
}
static int cwd(void *ctx,const char *path) { (void)ctx; return chdir(path) ? -errno : 0; }
static time_t now(void *ctx) { (void)ctx; return time(NULL); }
static int disktool(void *ctx,int n,char **a) { return term_disktool((struct terminal *)ctx,n,a); }
/* fx-sshcmd: Date/Time Properties' provider (system call 97); the caller fills the record. */
static int time_zone(void *ctx,struct ciuki_time_zone *q,uint32_t operation) { (void)ctx; return ciuki_time_zone(q,operation) ? -errno : 0; }
/* SYSTEMINFO: the facts System Information shows (uname, the device record's
 * CPU and uptime, BUILD.TXT, the time zone, the network state, the account). */
static int system_info(void *ctx,struct term_system_info *s)
{
    (void)ctx;
    struct utsname u;
    if(!uname(&u)) {
        snprintf(s->host_name,sizeof(s->host_name),"%s",u.nodename); snprintf(s->os_name,sizeof(s->os_name),"%s",u.sysname);
        snprintf(s->os_version,sizeof(s->os_version),"%s",u.version); snprintf(s->build,sizeof(s->build),"%s",u.release);
    }
    snprintf(s->manufacturer,sizeof(s->manufacturer),"%s","CiukiOS");   /* l10n-ignore */
    /* fx-sshchk: the version and build are the running kernel's identity
     * (uname: CIUKI_VERSION from config/version.json, CIUKI_BUILD_ID, the
     * build= of ciuki-status). BUILD.TXT is key=value lines since
     * scripts/build_identity.py (its first line is "schema=1", which
     * SYSTEMINFO printed as the OS Version); its source_commit only stands
     * in when uname fails. */
    if(!s->build[0]) {
        char line[96]="";FILE *f=fopen("/System/BUILD.TXT","r");
        while(f && fgets(line,(int)sizeof(line),f))
            if(!strncmp(line,"source_commit=",14)) { snprintf(s->build,sizeof(s->build),"%.12s",line+14); break; }
        if(f)fclose(f);
    }
    struct ciuki_devices_info *d=calloc(1,sizeof(*d));
    if(d) {
        d->version=CIUKI_DEVICES_VERSION; d->size=sizeof(*d);
        if(!ciuki_devices(d)) {
            s->uptime_ms=d->uptime_ms; s->cpu_family=d->cpu_family; s->cpu_model=d->cpu_model; s->cpu_stepping=d->cpu_stepping;
            snprintf(s->cpu_vendor,sizeof(s->cpu_vendor),"%.15s",d->cpu_vendor); snprintf(s->cpu_brand,sizeof(s->cpu_brand),"%.63s",d->cpu_brand);
            snprintf(s->boot_options,sizeof(s->boot_options),"%.127s",d->boot_options);
            time_t t=time(NULL); if(t>0 && (uint64_t)t>d->uptime_ms/1000)s->boot_time=(uint64_t)t-d->uptime_ms/1000;
        }
        free(d);
    }
    struct ciuki_time_zone q; memset(&q,0,sizeof(q));
    if(!ciuki_time_zone(&q,CIUKI_TIME_GET)) {
        const char *label=q.zone;
        for(size_t i=0;i<sizeof(ciuki_tz_zones)/sizeof(*ciuki_tz_zones);i++)if(!strcmp(ciuki_tz_zones[i].id,q.zone))label=ciuki_tz_zones[i].label;
        snprintf(s->time_zone,sizeof(s->time_zone),"%s",label);
    }
    struct ciuki_net_state n; memset(&n,0,sizeof(n));
    if(!ciuki_net_status(&n)) {
        s->net_present=n.present!=0; s->net_link=n.link==CIUKI_NET_LINK_UP;
        snprintf(s->net_driver,sizeof(s->net_driver),"%.16s",n.driver); memcpy(s->ipv4,n.ipv4,4);
    }
    const char *user=getenv("USER"); if(user)snprintf(s->user,sizeof(s->user),"%s",user);
    return 0;
}
void term_native_providers(struct term_host *h)
{
    h->fs=*fm_native_vfs(); h->net=net; h->network_command=term_network_command; h->mixer=mixer; h->processes=processes; h->display=display;
    h->run=term_run_command; h->registry=term_registry_command; h->format=format; h->cwd=cwd; h->now=now;
    h->attributes=attributes; h->short_name=short_name; h->compression=compression; h->label_get=label_get; h->label_set=label_set; h->space=space; h->disktool=disktool;
    h->time_zone=time_zone; h->system_info=system_info;
    term_users_providers(h); term_system_providers(h); term_settings_providers(h);   /* fx-sshcmd round 2 */
}
