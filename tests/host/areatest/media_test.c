/* Optional media transport and ownership tests of the production runner helper.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/abi.h>
static struct ciuki_media_state state;
static char filesystems[26][16], created[192];
static int opens,closes,creates,state_reads,open_error,create_error,query_error,swap_after_create,fs_generation_delta;
static struct ciuki_media_cd_state cd;
static unsigned cd_queries;
static int fake_open(const char *path,int flags)
{ assert(!strcmp(path,"/dev/media") && flags==(O_RDONLY|O_CLOEXEC)); if (open_error) { errno=open_error; return -1; } opens++; return 7; }
static int fake_close(int fd) { assert(fd==7); closes++; return 0; }
static int fake_mkdir(const char *path,unsigned mode)
{
    assert(mode==0700); creates++; snprintf(created,sizeof(created),"%s",path);
    if (create_error) { errno=create_error; return -1; }
    if (swap_after_create) state.generation[3]++;
    return 0;
}
static int fake_getpid(void) { return 123; }
static int fake_devctl(int fd,unsigned op,void *out,size_t size)
{
    assert(fd==7);
    if (query_error) { errno=query_error; return -1; }
    if(op==MEDIA_CD_STATE) {
        struct ciuki_media_cd_state *q=out;
        assert(size==sizeof(*q) && q->version==CIUKI_MEDIA_CD_VERSION && q->size==size && q->slot<4);
        cd_queries++;
        if(q->slot!=cd.slot || !cd.present) {errno=ENODEV;return -1;}
        *q=cd;return 0;
    }
    if (op==MEDIA_GET_STATE) {
        struct ciuki_media_state *s=out;
        assert(size==sizeof(*s) && s->size==size && s->version==CIUKI_MEDIA_VERSION);
        *s=state; state_reads++; return 0;
    }
    assert(op==MEDIA_GET_FILESYSTEM);
    struct ciuki_media_filesystem *fs=out;
    assert(size==sizeof(*fs) && fs->size==size && fs->version==CIUKI_MEDIA_VERSION && fs->drive<26);
    if (!filesystems[fs->drive][0]) { errno=ENOENT; return -1; }
    memcpy(fs->name,filesystems[fs->drive],16); fs->generation=state.generation[fs->drive]+(unsigned)fs_generation_delta; return 0;
}
#define open fake_open
#define close fake_close
#define mkdir fake_mkdir
#define getpid fake_getpid
#define ciuki_devctl fake_devctl
#include "../../../apps/areatest/media.inc"
static void reset(void)
{
    assert(opens==closes);
    memset(&state,0,sizeof(state)); memset(filesystems,0,sizeof(filesystems)); memset(created,0,sizeof(created));
    opens=closes=creates=state_reads=open_error=create_error=query_error=swap_after_create=fs_generation_delta=0;
}
int main(void)
{
    struct ui_media m={.drive=-1}; char reason[48];
    assert(ui_media_current(&m) && !opens);
    reset();
    open_error=ENOENT;
    assert(ui_media_prepare(&m,"ntfs",reason,sizeof(reason))==1 && !strcmp(reason,"media_service_absent"));
    open_error=EACCES;
    assert(ui_media_prepare(&m,"ntfs",reason,sizeof(reason))==-EACCES);
    open_error=0;
    assert(ui_media_prepare(&m,"floppy",reason,sizeof(reason))==1 && !strcmp(reason,"floppy_media_absent") && !creates);
    state.type[0]=CIUKI_MEDIA_FLOPPY; /* a drive with no inserted/mounted disk is not a test volume */
    assert(ui_media_prepare(&m,"floppy",reason,sizeof(reason))==1 && !creates);
    state.removable_mask=1; state.generation[0]=19; strcpy(filesystems[0],"FAT12");
    create_error=EROFS;
    assert(ui_media_prepare(&m,"floppy",reason,sizeof(reason))==1 && !strcmp(reason,"floppy_not_writable") && m.drive==-1);
    create_error=0;
    assert(!ui_media_prepare(&m,"floppy",reason,sizeof(reason)) && m.drive==0 && m.generation==19);
    assert(!strcmp(m.path,"/mnt/a/CiukiAreaTest123") && ui_media_current(&m));
    state.generation[0]++;
    assert(!ui_media_current(&m)); /* the caller must never recursively clean a replacement */
    reset(); m=(struct ui_media){.drive=-1};
    strcpy(filesystems[2],"NTFS"); state.generation[2]=4;
    assert(ui_media_prepare(&m,"ntfs",reason,sizeof(reason))==1 && !creates); /* excludes installed C: */
    strcpy(filesystems[3],"NTFS"); state.generation[3]=7;
    create_error=EEXIST;
    assert(ui_media_prepare(&m,"ntfs",reason,sizeof(reason))==-EEXIST && m.drive==-1); /* never reuses/deletes a collision */
    create_error=0;
    assert(!ui_media_prepare(&m,"ntfs",reason,sizeof(reason)) && m.drive==3 && m.generation==7);
    assert(!strcmp(created,"/mnt/d/CiukiAreaTest123") && ui_media_current(&m));
    fs_generation_delta=1;
    assert(!ui_media_current(&m)); /* replacement between the state and filesystem query */
    fs_generation_delta=0;
    filesystems[3][0]=0;
    assert(!ui_media_current(&m)); /* same generation but unmounted is not current */
    reset(); m=(struct ui_media){.drive=-1};
    query_error=EIO;
    assert(ui_media_prepare(&m,"ntfs",reason,sizeof(reason))==-EIO && !creates); /* device error is not absence */
    reset(); m=(struct ui_media){.drive=-1};
    strcpy(filesystems[3],"NTFS"); state.generation[3]=12; swap_after_create=1;
    assert(ui_media_prepare(&m,"ntfs",reason,sizeof(reason))==-ESTALE && m.drive==3 && !ui_media_current(&m));
    assert(opens==closes);
    reset();memset(&cd,0,sizeof(cd));cd_queries=0;
    assert(ui_cdrom_ready(reason,sizeof(reason))==1 && !strcmp(reason,"cdrom_media_absent") && cd_queries==4 && !creates);
    cd.slot=2;cd.present=1;cd.state=CIUKI_CD_READY;
    assert(!ui_cdrom_ready(reason,sizeof(reason)) && !creates);
    cd.fault=1;
    assert(ui_cdrom_ready(reason,sizeof(reason))==-EIO);
    cd.fault=0;cd.state=CIUKI_CD_NOT_READY;
    assert(ui_cdrom_ready(reason,sizeof(reason))==-EAGAIN);
    cd.state=CIUKI_CD_NO_MEDIUM;
    assert(ui_cdrom_ready(reason,sizeof(reason))==1);
    query_error=EIO;
    assert(ui_cdrom_ready(reason,sizeof(reason))==-EIO);
    query_error=0;open_error=ENOENT;
    assert(ui_cdrom_ready(reason,sizeof(reason))==1 && !strcmp(reason,"media_service_absent"));
    open_error=EACCES;
    assert(ui_cdrom_ready(reason,sizeof(reason))==-EACCES);
    assert(opens==closes && !creates);
    puts("PASS areatest optional media");
}
