/* fx-joliet83: print every entry of a Joliet CD with the 8.3 alias the VFS view
 * gives it, and prove each alias resolves to the same node (driver lookup,
 * view lookup, VFS stat and open through the alias path).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/fs_ro.h>
#include "vfs.h"
#include <stdio.h>
static unsigned failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL line %u: %s\n",__LINE__,#x); failures++; } } while (0)
static int disk_read(struct blkdev *d,uint64_t lba,uint32_t n,void *b)
{
    int e=blkdev_range(d,lba,n); if (e) return e;
    FILE *f=d->ctx;
    return fseek(f,(long)(lba*d->sector_size),SEEK_SET) || fread(b,d->sector_size,n,f)!=n ? -FS_EIO : 0;
}
static int disk_write(struct blkdev *d,uint64_t l,uint32_t n,const void *b) { (void)d;(void)l;(void)n;(void)b; return -FS_EROFS; }
static int disk_flush(struct blkdev *d) { (void)d; return -FS_EROFS; }
static struct vfs vfs;
static struct vfs_table table;
static struct fs_ro_volume volume;
static struct block_cache cache;
static void walk(uint64_t dir,const char *path,const char *spath,unsigned depth)
{
    CHECK(depth<16); if (depth>=16) return;
    uint32_t cursor=0; struct fs_ro_node n; int e;
    while (!(e=fs_ro_next(&volume,dir,&cursor,&n))) {
        char p[FS_PATH_BYTES],sp[FS_PATH_BYTES];
        snprintf(p,sizeof(p),"%s/%s",path,n.name); snprintf(sp,sizeof(sp),"%s/%s",spath,n.alias);
        printf("A\t%s\t%s\t%s\n",p,sp,n.alias);
        struct fs_ro_node hit;
        CHECK(!fs_ro_lookup(&volume,dir,n.name,&hit) && hit.id==n.id);
        CHECK(!fs_ro_lookup(&volume,dir,n.alias,&hit) && hit.id==n.id);
        char full[FS_PATH_BYTES]; snprintf(full,sizeof(full),"D:%s",sp);
        struct fat_entry st; CHECK(!vfs_stat(&table,full,&st));
        if (n.attr&16) walk(n.id,p,sp,depth+1);
        else { int h=vfs_open(&table,full,VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0); if (h>=0) CHECK(!vfs_close(&table,h)); }
    }
    CHECK(e==-FS_ENOENT);
}
int main(int argc,char **argv)
{
    CHECK(argc==2); if (argc!=2) return 2;
    FILE *f=fopen(argv[1],"rb"); CHECK(f); if (!f) return 2;
    fseek(f,0,SEEK_END); long size=ftell(f);
    struct blkdev dev={.read=disk_read,.write=disk_write,.flush=disk_flush,.sector_size=2048,.capacity=(uint64_t)size/2048,.media_generation=1,.ctx=f};
    CHECK(!cache_init(&cache,128*1024)); vfs_init(&vfs);
    CHECK(!fs_ro_mount(&volume,&iso9660_ops,&cache,&dev,0,dev.capacity));
    CHECK(!vfs_attach_ro(&vfs,3,&volume)); CHECK(!vfs_table_init(&vfs,&table,2));
    struct fs_ro_node root; CHECK(!volume.ops->root(&volume,&root));
    printf("MODE\t%s\n",volume.diagnostic);
    walk(root.id,"","",0);
    vfs_table_destroy(&table); CHECK(!vfs_detach(&vfs,3)); vfs_destroy(&vfs); cache_destroy(&cache); fclose(f);
    return failures ? 1 : 0;
}
