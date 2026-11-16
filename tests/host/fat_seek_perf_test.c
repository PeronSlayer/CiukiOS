/* The production seek against pinned FAT identities. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <ciuki/files.h>
#include "../../src/kernel/fs/network_native.h"
static unsigned legacy_checks,cancelled;
static bool identity_live=true;
int px_ro_check_locked(struct px_node *n) { (void)n;legacy_checks++;return -EIO; }
bool vfs_identity_live(struct vfs *v,struct vfs_file_identity *i)
{ (void)v;(void)i;return identity_live; }
void cache_stream_cancel(struct cache_stream *s) { (void)s;cancelled++; }
int np_handle_check(struct np_router *r,struct np_identity id,int token)
{ (void)r;(void)id;(void)token;return 0; }
struct vfs_io_state vfs_io_begin_locked(struct vfs *v) { (void)v;return (struct vfs_io_state){0}; }
void vfs_io_end_locked(struct vfs *v,struct vfs_io_state s) { (void)v;(void)s; }
#include "fat_seek_production.inc"
int main(void)
{
    setbuf(stdout,NULL);
    static struct vfs v;
    struct blkdev dev={0};struct fat_volume fat={.mounted=true,.dev=&dev};
    struct px_namespace space={.vfs=&v};
    struct px_node n={.space=&space,.volume=&fat,.kind=PX_FILE,.drive=2,.generation=19,.entry.size=123456};
    struct file_description d={.node=&n};
    v.volumes[2]=&fat;v.generation[2]=19;
    int64_t out=-99;
    for (unsigned i=0;i<20000;i++) {
        assert(!file_seek_locked(&d,i,SEEK_SET,&out) && out==i);
        assert(!file_seek_locked(&d,0,SEEK_CUR,&out) && out==i);
    }
    assert(!legacy_checks && cancelled==19999);
    assert(!file_seek_locked(&d,-3,SEEK_END,&out) && out==123453);
    assert(file_seek_locked(&d,INT64_MIN,SEEK_CUR,&out)==-EINVAL && out==123453);
    assert(!file_seek_locked(&d,INT64_MAX,SEEK_SET,&out) && out==INT64_MAX);
    assert(file_seek_locked(&d,1,SEEK_CUR,&out)==-EOVERFLOW && out==INT64_MAX);
    assert(file_seek_locked(&d,0,99,&out)==-EINVAL);
    v.generation[2]++;assert(file_seek_locked(&d,0,SEEK_SET,&out)==-EIO);v.generation[2]--;
    dev.quarantined=true;assert(file_seek_locked(&d,0,SEEK_SET,&out)==-EIO);dev.quarantined=false;
    fat.mounted=false;assert(file_seek_locked(&d,0,SEEK_SET,&out)==-EIO);fat.mounted=true;
    identity_live=false;assert(file_seek_locked(&d,0,SEEK_SET,&out)==-EIO);identity_live=true;
    n.drive=26;assert(file_seek_locked(&d,0,SEEK_SET,&out)==-EIO);n.drive=2;
    n.ro=(void *)1;assert(file_seek_locked(&d,0,SEEK_SET,&out)==-EIO && legacy_checks==1);
    puts("FAT seek: 40000 memory-only seeks, no provider/drive checks; unchanged position/overflow, generation, media, identity and legacy-provider rejection PASS");
}
