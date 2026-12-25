/* Production game-disc preparation, with media transport at its boundary.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <ciuki/abi.h>
#define AT_REPORT_DIR "/test"
static struct ciuki_media_state state;
static struct ciuki_media_image mounted;
static unsigned mounts, lists, roots, opens, closes;
static int media_error, query_error, root_error, mount_error, stale, malformed_list, swap_on_open;
static int fake_open(const char *path,int flags)
{
    if (!strcmp(path,"/dev/media")) {
        assert(flags==(O_RDONLY|O_CLOEXEC));
        if (media_error) {errno=media_error;return -1;}
        opens++;return 7;
    }
    assert(!strncmp(path,"/mnt/",5) && path[5]>='d' && path[5]<='z' && !path[6]);
    assert(flags==(O_RDONLY|O_DIRECTORY|O_CLOEXEC));
    roots++;
    if (root_error) {errno=root_error;return -1;}
    if (swap_on_open) state.generation[(unsigned)(path[5]-'a')]++;
    opens++;return 8;
}
static int fake_close(int fd) {assert(fd==7 || fd==8);closes++;return 0;}
static int fake_devctl(int fd,unsigned op,void *out,unsigned size)
{
    assert(fd==7);
    if (query_error) {errno=query_error;return -1;}
    if (op==MEDIA_GET_STATE) {assert(size==sizeof(state));memcpy(out,&state,size);return 0;}
    if (op==MEDIA_GET_FILESYSTEM) {
        struct ciuki_media_filesystem *q=out;
        assert(size==sizeof(*q) && q->drive<26);
        if (!(state.removable_mask&(1u<<q->drive))) {errno=ENOENT;return -1;}
        q->generation=state.generation[q->drive]+stale;
        strcpy(q->name,"ISO9660");return 0;
    }
    struct ciuki_media_image *q=out;
    assert(size==sizeof(*q) && q->version==CIUKI_MEDIA_IMAGE_VERSION && q->size==size);
    if (op==MEDIA_IMAGE_LIST) {
        lists++;
        if (!mounted.path[0] || q->drive>mounted.drive) {errno=ENOENT;return -1;}
        *q=mounted;
        if (malformed_list) q->drive=27;
        return 0;
    }
    assert(op==MEDIA_IMAGE_MOUNT && q->path[0]=='/');mounts++;
    if (mount_error) {errno=mount_error;return -1;}
    q->drive=4;q->generation=42;mounted=*q;
    state.type[4]=CIUKI_MEDIA_OPTICAL;state.removable_mask|=1u<<4;state.generation[4]=42;
    return 0;
}
#define open fake_open
#define close fake_close
#define ciuki_devctl fake_devctl
#include "../../../apps/areatest/game_media.inc"
static void reset(void)
{
    assert(opens==closes);
    memset(&state,0,sizeof(state));memset(&mounted,0,sizeof(mounted));
    mounts=lists=roots=opens=closes=0;
    media_error=query_error=root_error=mount_error=stale=malformed_list=swap_on_open=0;
}
int main(void)
{
    char path[CIUKI_MEDIA_IMAGE_PATH];unsigned drive=26;uint32_t generation=0;
    assert(!game_disc_path("/disc.iso\r\n",11,path,sizeof(path)) && !strcmp(path,"/disc.iso"));
    assert(!game_disc_path("C:\\disc.iso",11,path,sizeof(path)));
    assert(game_disc_path("relative.iso",12,path,sizeof(path))==-EINVAL);
    assert(game_disc_path("/one\n/two",9,path,sizeof(path))==-EINVAL);
    assert(game_disc_path("/one\0two",8,path,sizeof(path))==-EINVAL);
    assert(game_disc_path("",0,path,sizeof(path))==-EINVAL);
    assert(game_disc_path("/long",5,path,5)==-EINVAL);
    assert(game_disc_same("/mnt/c/disc.iso","C:\\DISC.ISO"));
    assert(!game_disc_same("/one.iso","/two.iso"));
    reset();assert(game_disc_prepare(NULL,&drive,&generation)==1 && !mounts && !roots);
    /* A physical ATAPI device without a mounted data filesystem is absent. */
    state.type[3]=CIUKI_MEDIA_OPTICAL;
    assert(game_disc_prepare(NULL,&drive,&generation)==1 && !roots);
    state.removable_mask=1u<<3;state.generation[3]=17;
    assert(!game_disc_prepare(NULL,&drive,&generation) && drive==3 && generation==17 && !mounts);
    reset();assert(!game_disc_prepare("/disc.iso",&drive,&generation));
    assert(mounts==1 && drive==4 && generation==42 && roots==1);
    assert(!game_disc_prepare("/disc.iso",&drive,&generation) && mounts==1); /* shared mounted image */
    strcpy(mounted.path,"C:/disc.iso");
    assert(!game_disc_prepare("/mnt/c/disc.iso",&drive,&generation) && mounts==1); /* kernel path normalization */
    stale=1;assert(game_disc_prepare(NULL,&drive,&generation)==-ESTALE);stale=0;
    swap_on_open=1;assert(game_disc_prepare(NULL,&drive,&generation)==-ESTALE);swap_on_open=0;
    root_error=EACCES;assert(game_disc_prepare(NULL,&drive,&generation)==-EACCES);
    reset();mount_error=ENOENT;
    assert(game_disc_prepare("/missing.iso",&drive,&generation)==1 && mounts==1);
    /* A real disc can satisfy an unavailable configured image. */
    state.type[3]=CIUKI_MEDIA_OPTICAL;state.removable_mask=1u<<3;state.generation[3]=11;
    assert(!game_disc_prepare("/missing.iso",&drive,&generation) && drive==3);
    mount_error=EACCES;assert(game_disc_prepare("/disc.iso",&drive,&generation)==-EACCES);
    mount_error=EIO;assert(game_disc_prepare("/disc.iso",&drive,&generation)==-EIO);
    reset();query_error=EIO;assert(game_disc_prepare(NULL,&drive,&generation)==-EIO);
    reset();media_error=ENOENT;assert(game_disc_prepare(NULL,&drive,&generation)==1);
    media_error=EACCES;assert(game_disc_prepare(NULL,&drive,&generation)==-EACCES);
    reset();strcpy(mounted.path,"/disc.iso");mounted.drive=4;malformed_list=1;
    assert(game_disc_prepare("/disc.iso",&drive,&generation)==-EIO && !mounts);
    assert(opens==closes);
    puts("PASS game media: physical and global image prerequisites, reuse, mount, absence, errors and generations");
}
