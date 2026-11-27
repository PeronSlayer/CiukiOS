/* Native MEDIA_GET_SPACE adapter, production store; no target devices. MIT */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <ciuki/media.h>
static unsigned last_drive,flags,clusters=16;
static int query_error;
int __real_open(const char *,int,...);
int __wrap_open(const char *path,int flags,...)
{ assert(!strcmp(path,"/dev/media"));return __real_open("/dev/null",flags); }
int ciuki_devctl(int fd,uint32_t op,void *buffer,uint32_t size)
{
    (void)fd;assert(op==MEDIA_GET_SPACE && size==sizeof(struct ciuki_media_space));
    struct ciuki_media_space *s=buffer;assert(s->version==CIUKI_MEDIA_VERSION && s->size==size);
    /* Match media_dev.c, including zeroed output fields on input. */
    if(s->drive>=26 || s->flags || s->cluster_bytes || s->total_clusters || s->free_clusters || s->reserved) {
        errno=EINVAL;return -1;
    }
    last_drive=s->drive;s->flags=flags;s->free_clusters=clusters;s->cluster_bytes=1024*1024;
    if(query_error) { errno=EIO;return -1; }return 0;
}
/* Include the implementation to exercise its native room query directly;
 * this file is test code, with no additional library definition linked. */
#include "sdk/netsurf/port/download_store.c"
int main(void)
{
    assert(!disk_room("/Documents",15*1024*1024) && last_drive==2);
    assert(!disk_room("/mnt/d/file",0) && last_drive==3);
    assert(!disk_room("/mnt/E/file",0) && last_drive==4);
    assert(!disk_room("/mnt/a",0) && last_drive==0);
    assert(!disk_room("/mnt/z/file",0) && last_drive==25);
    assert(!disk_room("/mnt",0) && last_drive==2);
    assert(!disk_room("/mnt/downloads",0) && last_drive==2);
    assert(disk_room("/Documents",15*1024*1024+1)<0 && errno==ENOSPC);
    flags=CIUKI_MEDIA_SPACE_COUNTING;assert(disk_room("/Documents",0)<0 && errno==EAGAIN);flags=0;
    query_error=1;assert(disk_room("/Documents",0)<0 && errno==EIO);query_error=0;
    clusters=0;assert(disk_room("/Documents",0)<0 && errno==ENOSPC);
    return 0;
}
