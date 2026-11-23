/* Real ISO/VFS parser on independently generated media, zero-write counters.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/fs_ro.h>
#include <ciuki/sha256.h>
#include "vfs.h"
#include <stdio.h>
static unsigned failures, writes, flushes, reads, range_rejections, max_read_sectors;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL line %u: %s\n",__LINE__,#x); failures++; } } while (0)
static int disk_read(struct blkdev *d,uint64_t lba,uint32_t n,void *b)
{
    int e=blkdev_range(d,lba,n); if (e) { range_rejections++; return e; }
    FILE *f=d->ctx; reads++;
    if (n>max_read_sectors) max_read_sectors=n;
    return fseek(f,(long)(lba*d->sector_size),SEEK_SET) || fread(b,d->sector_size,n,f)!=n ? -FS_EIO : 0;
}
static int disk_write(struct blkdev *d,uint64_t lba,uint32_t n,const void *b) { (void)d; (void)lba; (void)n; (void)b; writes++; return -FS_EROFS; }
static int disk_flush(struct blkdev *d) { (void)d; flushes++; return -FS_EROFS; }
static struct vfs vfs;
static struct vfs_table table;
static struct fs_ro_volume volume;
static struct block_cache cache;
static char first[FS_PATH_BYTES];
static int walk(uint64_t dir,const char *prefix,unsigned depth)
{
    CHECK(depth<16); if (depth>=16) return -FS_EIO;
    uint32_t cursor=0; struct fs_ro_node n; int e;
    while (!(e=fs_ro_next(&volume,dir,&cursor,&n))) {
        char path[FS_PATH_BYTES]; snprintf(path,sizeof(path),"%s/%s",prefix,n.name);
        char timestamp_path[FS_PATH_BYTES+3]; snprintf(timestamp_path,sizeof(timestamp_path),"D:%s",path);
        struct fat_entry stamp; CHECK(!vfs_stat(&table,timestamp_path,&stamp));
        CHECK(stamp.write_filetime==n.write_time);
        printf("T\t%s\t%llu\t%u\t%u\n",path,(unsigned long long)n.write_time,stamp.times.write_date,stamp.times.write_time);
        if (n.attr&16) { printf("D\t%s\n",path); e=walk(n.id,path,depth+1); if (e) return e; }
        else {
            char full[FS_PATH_BYTES]; snprintf(full,sizeof(full),"D:%s",path);
            if (!first[0]) memcpy(first,full,strlen(full)+1);
            int h=vfs_open(&table,full,VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0); if (h<0) return h;
            struct fat_entry handle_stamp; uint64_t position;
            CHECK(!vfs_handle_stat(&table,h,&handle_stamp,&position));
            CHECK(handle_stamp.times.write_date==stamp.times.write_date && handle_stamp.times.write_time==stamp.times.write_time);
            CHECK(handle_stamp.write_filetime==n.write_time);
            uint8_t data[517],hash[32]; char hex[65]; size_t count; uint64_t size=0;
            struct sha256_ctx ctx; sha256_init(&ctx);
            for (;;) { e=vfs_read(&table,h,data,sizeof(data),&count); if (e || !count) break; sha256_update(&ctx,data,count); size+=count; }
            CHECK(!e && size==n.size); CHECK(!vfs_commit(&table,h)); CHECK(!vfs_close(&table,h));
            sha256_final(&ctx,hash); sha256_hex(hash,hex); printf("F\t%s\t%llu\t%s\n",path,(unsigned long long)size,hex);
            struct fs_ro_node alias; CHECK(!fs_ro_lookup(&volume,dir,n.alias,&alias) && alias.id==n.id);
        }
    }
    return e==-FS_ENOENT ? 0 : e;
}
int main(int argc,char **argv)
{
    CHECK(argc>=2 && argc<=6); if (argc<2 || argc>6) return 2;
    FILE *f=fopen(argv[1],"rb"); CHECK(f); if (!f) return 2;
    fseek(f,0,SEEK_END); long size=ftell(f);
    uint64_t session=argc>2 ? strtoull(argv[2],0,10) : 0;
    unsigned sector_size=argc>3 ? (unsigned)strtoul(argv[3],0,10) : 2048;
    CHECK(sector_size); if (!sector_size) { fclose(f); return 2; }
    struct blkdev dev={.read=disk_read,.write=disk_write,.flush=disk_flush,.sector_size=sector_size,.capacity=(uint64_t)size/sector_size,.media_generation=1,.ctx=f};
    uint64_t sectors=argc>4 ? strtoull(argv[4],0,10) : dev.capacity-session;
    size_t cache_bytes=argc>5 ? strtoul(argv[5],0,10) : 128*1024;
    CHECK(!cache_init(&cache,cache_bytes)); vfs_init(&vfs);
    int e=fs_ro_mount(&volume,&iso9660_ops,&cache,&dev,session,sectors);
    if (e) { printf("REFUSED\t%d\n",e); CHECK(!writes && !flushes && !range_rejections); cache_destroy(&cache); vfs_destroy(&vfs); fclose(f); return failures ? 1 : 0; }
    uint64_t identity=volume.volume_identity; char label[33]; memcpy(label,volume.volume_label,sizeof(label));
    CHECK(volume.volume_serial_valid);
    CHECK(volume.filesystem_flags==(!strcmp(volume.diagnostic,"joliet") ? 0x80004u : 0x80000u));
    printf("VOLUME\tserial=%u\tflags=%u\n",fs_ro_volume_serial(&volume),volume.filesystem_flags);
    struct fs_ro_space space={0}; CHECK(volume.ops->space && !volume.ops->space(&volume,&space));
    CHECK(space.cluster_bytes==2048 && space.total_clusters && space.total_clusters<=sectors && !space.free_clusters);
    CHECK(identity);
    CHECK(!vfs_attach_ro(&vfs,3,&volume)); CHECK(!vfs_table_init(&vfs,&table,2));
    struct fs_ro_node root; CHECK(!volume.ops->root(&volume,&root)); e=walk(root.id,"",0);
    if (e) printf("REFUSED\t%d\n",e);
    else {
        CHECK(first[0]); int h=vfs_open(&table,first,VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
        struct fat_times times={0}; size_t n=0; uint8_t b[1]; uint64_t pos;
        CHECK(vfs_open(&table,first,VFS_WRITE,VFS_DENY_NONE,0)==-FS_EROFS);
        CHECK(vfs_open(&table,"D:/missing",VFS_READ|VFS_CREATE,VFS_DENY_NONE,0)==-FS_EROFS);
        CHECK(vfs_open(&table,first,VFS_WRITE|VFS_TRUNCATE,VFS_DENY_NONE,0)==-FS_EROFS);
        CHECK(vfs_write(&table,h,b,0,&n)==-FS_EROFS && !n);
        CHECK(vfs_truncate(&table,h,0)==-FS_EROFS);
        CHECK(vfs_attrib(&table,first,0)==-FS_EROFS); CHECK(vfs_times(&table,first,&times)==-FS_EROFS);
        CHECK(vfs_delete(&table,first)==-FS_EROFS); CHECK(vfs_rmdir(&table,"D:/")==-FS_EROFS);
        CHECK(vfs_rename(&table,first,first)==-FS_EROFS); CHECK(vfs_mkdir(&table,"D:/missing",0)==-FS_EROFS);
        /* fx-redsd (the f4-media probe's operation 9): an existing name and
         * the root are EROFS too, refused before the lookup (F4 contract). */
        CHECK(vfs_mkdir(&table,first,0)==-FS_EROFS); CHECK(vfs_mkdir(&table,"D:/",0)==-FS_EROFS);
        /* The other refusals keep the NT CDFS order: a missing name is not
         * found (FILE_OPEN walk) before any write is considered. */
        CHECK(vfs_delete(&table,"D:/missing")==-FS_ENOENT); CHECK(vfs_rmdir(&table,"D:/missing")==-FS_ENOENT);
        CHECK(vfs_rename(&table,"D:/missing","D:/other")==-FS_ENOENT);
        /* fx-redsd D1: OPEN_ALWAYS with read access opens an existing file
         * (NT CDFS FILE_OPEN_IF on a found name, Linux O_CREAT without
         * O_EXCL, status 1 "opened"); create-new of it and any write access
         * stay EROFS (CDFS refuses FILE_CREATE before the name walk). */
        unsigned status=0; int again=vfs_open_claim(&table,first,VFS_READ|VFS_CREATE,VFS_DENY_NONE,0,255,&status);
        CHECK(again>=0 && again!=h && status==1); CHECK(!vfs_close(&table,again));
        CHECK(vfs_open(&table,first,VFS_READ|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_NONE,0)==-FS_EROFS);
        CHECK(vfs_open(&table,first,VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0)==-FS_EROFS);
        CHECK(vfs_open(&table,first,VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0)==-FS_EROFS);
        uint64_t free; uint32_t block; CHECK(!vfs_free_space(&table,3,&free,&block) && !free && block==2048);
        struct vfs_find find; struct fat_entry ent;
        CHECK(!vfs_find_first(&table,"D:/*",16,&find,&ent));
        CHECK(!vfs_chdir(&table,"D:/"));
        dev.media_generation++;
        CHECK(vfs_read(&table,h,b,1,&n)==-FS_EIO && !n && !vfs_drive_present(&vfs,3));
        CHECK(vfs_seek(&table,h,0,VFS_SEEK_SET,&pos)==-FS_EIO);
        CHECK(vfs_commit(&table,h)==-FS_EIO); CHECK(vfs_find_next(&table,&find,&ent)==-FS_EIO);
        CHECK(!strcmp(table.cwd[3],"/"));
        CHECK(!fs_ro_mount(&volume,&iso9660_ops,&cache,&dev,session,sectors));
        CHECK(volume.volume_identity==identity && !strcmp(volume.volume_label,label));
        CHECK(!vfs_attach_ro(&vfs,3,&volume));
        CHECK(vfs_read(&table,h,b,1,&n)==-FS_EIO); CHECK(!vfs_close(&table,h));
    }
    vfs_table_destroy(&table); CHECK(!vfs_detach(&vfs,3)); vfs_destroy(&vfs); cache_destroy(&cache);
    CHECK(!writes && !flushes && !range_rejections); printf("COUNTERS\twrites=%u\tflushes=%u\treads=%u\trange_rejections=%u\tmax_read_sectors=%u\n",writes,flushes,reads,range_rejections,max_read_sectors); fclose(f);
    return failures ? 1 : 0;
}
