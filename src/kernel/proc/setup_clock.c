/* Setup's checked UTC clock/RTC update and boot convention reader.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/security_device.h>
#include <ciuki/desktop.h>
#include <ciuki/clock.h>
#include <ciuki/files.h>
#include <ciuki/setup_mode.h>
#include <ciuki/storage.h>
#include <ciuki/systime.h>
#include <ciuki/tzdefault.h>
#include <ciuki/system_settings.h>
extern bool fs_rtc_store(uint16_t,uint16_t,uint8_t) __attribute__((weak));
static bool leap_year(unsigned y) { return !(y%4) && (y%100 || !(y%400)); }
int file_setup_clock(struct process *p,const struct ciuki_setup_clock *q)
{
    if (!security_device_setup(p) || !setup_mode()) return -EPERM;
    if (!q || q->version!=CIUKI_SETUP_FAT_VERSION || q->size!=sizeof(*q) || q->rtc_local>1 ||
        q->offset_minutes < -720 || q->offset_minutes>840 || q->seconds<0 || q->seconds>3471292799LL) return -EINVAL;
    int64_t rtc=q->seconds+(q->rtc_local ? q->offset_minutes*60 : 0);
    if (rtc<315532800LL || rtc>3471292799LL) return -EINVAL; /* shared reader's 1980..2079 pivot */
    uint64_t days=(uint64_t)rtc/86400,rem=(uint64_t)rtc%86400;
    unsigned year=1970,month=1;
    while (days>=365u+leap_year(year)) { days-=365u+leap_year(year); year++; }
    static const uint8_t months[]={31,28,31,30,31,30,31,31,30,31,30,31};
    while (days>=(unsigned)months[month-1]+(month==2 && leap_year(year))) {
        days-=(unsigned)months[month-1]+(month==2 && leap_year(year)); month++;
    }
    uint16_t date=(uint16_t)((year-1980)<<9|month<<5|(unsigned)(days+1));
    uint16_t time=(uint16_t)((rem/3600)<<11|((rem/60)%60)<<5|(rem%60)/2);
    if (!fs_rtc_store || !fs_rtc_store(date,time,(uint8_t)((rem%2)*100))) return -EIO;
    file_clock_set_utc(q->seconds);
    return 0;
}

/* G1: the SETTINGS folder's clock.cfg store of the time-zone service
 * (proc/timezone.c, codec in lib/tzrule.c). Clock start runs after
 * storage_init but before native process bootstrap. An unset zone is migrated
 * from the machine locale by timezone.c before the qualified RTC is seeded. */
/* fx-folderids: every file of the store sits in the SETTINGS folder (ID 50),
 * placed by system_settings_path (ciuki/system_settings.h). */
#define CLOCK_CFG_LEAF "clock.cfg"
static int clock_path(char out[64],const char *leaf)
{ return system_settings_path(out,64,"C:",leaf) ? 0 : -ENAMETOOLONG; }
static int clock_table(struct vfs_table **out)
{
    struct storage *s=storage_get();
    if (!s || !s->vfs.volumes[2]) return -ENODEV;
    struct vfs_table *t=desktop_buffer_alloc(sizeof(*t),MM_IO_REQUEST);
    if (!t) return -ENOMEM;
    if (vfs_table_init(&s->vfs,t,2)) { desktop_buffer_free(t,sizeof(*t),MM_IO_REQUEST); return -EIO; }
    *out=t; return 0;
}
static int clock_store_read(const char *leaf,char *text,size_t capacity,size_t *length)
{
    char path[64]; int e=clock_path(path,leaf); if (e) return e;
    struct vfs_table *t; e=clock_table(&t); if (e) return e;
    int h=vfs_open(t,path,VFS_READ,VFS_DENY_NONE,0);
    if (h<0) e=h==-FS_ENOENT ? -ENOENT : -EIO;
    else {
        size_t n=0; e=vfs_read(t,h,text,capacity,&n); vfs_close(t,h);
        if (!e && n==capacity) e=-E2BIG;
        if (!e) *length=n; else e=-EIO;
    }
    vfs_table_destroy(t); desktop_buffer_free(t,sizeof(*t),MM_IO_REQUEST); return e;
}
int timezone_store_default(char *zone,size_t capacity)
{
    /* Same ceiling as desktop.cfg (apps/desktop/settings.h). No user profile
     * or process language exists this early in boot: use machine settings. */
    const size_t limit=65536;
    char path[64]; int e=clock_path(path,"desktop.cfg"); if (e) return e;
    struct vfs_table *t; e=clock_table(&t); if (e) return e;
    int h=vfs_open(t,path,VFS_READ,VFS_DENY_NONE,0);
    char *text=0; const char *id=CIUKI_TZ_UTC;
    if (h<0) e=h==-FS_ENOENT ? 0 : -EIO;
    else {
        text=desktop_buffer_alloc(limit+1,MM_IO_REQUEST);
        if (!text) e=-ENOMEM;
        else {
            size_t n=0; e=vfs_read(t,h,text,limit+1,&n);
            if (!e && n>limit) e=-E2BIG;
            if (!e) id=tz_default_settings(text,n);
        }
        int closed=vfs_close(t,h); if (!e && closed) e=-EIO;
    }
    if (!e) {
        size_t n=0; while (id[n]) n++;
        if (n>=capacity) e=-E2BIG;
        else for (size_t i=0;i<=n;i++) zone[i]=id[i];
    }
    if (text) desktop_buffer_free(text,limit+1,MM_IO_REQUEST);
    vfs_table_destroy(t); desktop_buffer_free(t,sizeof(*t),MM_IO_REQUEST); return e;
}
static int clock_store_write(const char *leaf,const char *text,size_t length)
{
    char folder[64],path[64]; int e=clock_path(path,leaf); if (e) return e;
    if (!folder_dir_path(folder,sizeof(folder),"C:",SYSTEM_SETTINGS_FOLDER_ID)) return -ENAMETOOLONG;
    struct vfs_table *t; e=clock_table(&t); if (e) return e;
    e=vfs_mkdir(t,folder,0);
    if (e && e!=-FS_EEXIST) e=-EIO;
    else {
        int h=vfs_open(t,path,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_ALL,0);
        if (h<0) e=-EIO;
        else {
            size_t n=0; e=vfs_write(t,h,text,length,&n);
            if (!e && n!=length) e=-FS_EIO;
            if (!e) e=vfs_commit(t,h);
            int closed=vfs_close(t,h);
            e=e || closed ? -EIO : 0;
        }
    }
    vfs_table_destroy(t); desktop_buffer_free(t,sizeof(*t),MM_IO_REQUEST); return e;
}

int timezone_store_read(char *text,size_t cap,size_t *n)
{ return clock_store_read(CLOCK_CFG_LEAF,text,cap,n); }
int timezone_store_write(const char *text,size_t n)
{ return clock_store_write(CLOCK_CFG_LEAF,text,n); }
int sntp_store_read(char *text,size_t cap,size_t *n)
{ return clock_store_read("sntp.cfg",text,cap,n); }
int sntp_store_write(const char *text,size_t n)
{
    /* The rename is a POSIX-namespace call: its paths carry no drive letter (px_validate refuses ':'). */
    char temp[64], target[64];
    int e = system_settings_path(temp,sizeof(temp),"","sntp.new") &&
            system_settings_path(target,sizeof(target),"","sntp.cfg") ? 0 : -ENAMETOOLONG;
    if (!e) e = clock_store_write("sntp.new",text,n);
    if (e) return e;
    struct storage *s = storage_get();
    struct px_namespace *space;
    e = files_attach(&s->vfs,&space);
    if (e) return e;
    vfs_lock(&s->vfs,0);
    e = px_rename_locked(space,space->root,temp,target);
    vfs_unlock(&s->vfs);
    if (e) return px_error(e);
    struct vfs_table *t; e = clock_table(&t);
    if (!e) { e = vfs_flush_drive(t,2); vfs_table_destroy(t); desktop_buffer_free(t,sizeof(*t),MM_IO_REQUEST); }
    return e ? -EIO : 0;
}
