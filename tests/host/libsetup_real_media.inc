/* Real CD regression: no image copy or source writes. Mount the actual ISO
 * and its embedded FAT partition with the production readers and layout views,
 * then run the complete production transaction on a blank synthetic target.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct {
    int fd;
    struct blkdev dev,optical;
    struct block_cache cache;
    struct fat_volume fat;
    struct fs_ro_volume iso;
    struct vfs vfs;
    struct vfs_table table;
} source;
static int real_read(struct blkdev *dev,uint64_t lba,uint32_t count,void *buf)
{
    int e=blkdev_range(dev,lba,count); if(e)return e;
    e=st_hseek(source.fd,lba*dev->sector_size); if(e)return e;
    unsigned n=count*dev->sector_size,done=0;
    while(done<n) {
        int r=st_hread(source.fd,(char *)buf+done,n-done);
        if(r<=0)return r ? r : -EIO;
        done+=(unsigned)r;
    }
    return 0;
}
static void test_real_media(const char *iso,const char *metadata)
{
    FILE *f=fopen(metadata,"r"); CHECK(f);
    unsigned long long start,sectors,manifest_at,manifest_size;
    CHECK(fscanf(f,"%llu %llu %llu %llu",&start,&sectors,&manifest_at,&manifest_size)==4); CHECK(!fclose(f));
    uint64_t size=0; int directory=0; OK(st_hinfo(iso,&size,&directory)); CHECK(!directory && !(size%512));
    source.fd=st_hopen(iso); CHECK(source.fd>=0);
    source.dev=(struct blkdev){.read=real_read,.sector_size=512,.capacity=size/512};
    source.optical=(struct blkdev){.read=real_read,.sector_size=2048,.capacity=size/2048};
    OK(cache_init(&source.cache,0)); vfs_init(&source.vfs);
    OK(fat_mount(&source.fat,&source.cache,&source.dev,start,sectors,true));
    OK(vfs_attach(&source.vfs,2,&source.fat));
    OK(fs_ro_mount(&source.iso,&iso9660_ops,&source.cache,&source.optical,0,source.optical.capacity));
    OK(vfs_attach_ro(&source.vfs,3,&source.iso));
    /* The on-disc physical boot anchor is HIDDEN|SYSTEM, but the normal
     * namespace projects /System onto the ordinary CiukiOS/System folder. */
    struct fat_entry raw,view; OK(fat_lookup(&source.fat,source.fat.root,"System",&raw)); CHECK(raw.attr==22);
    CHECK(native_layout_probe(&source.vfs,2)==1);
    OK(vfs_table_init(&source.vfs,&source.table,2));
    OK(vfs_stat(&source.table,"C:/System",&view)); CHECK(view.attr==16);
    begin(8388608); real_source=&source.table;
    for(uint64_t offset=0;offset<manifest_size;) {
        unsigned n=manifest_size-offset>2048 ? 2048 : (unsigned)(manifest_size-offset);
        char actual[2048],expected[2048]; int h=s_open(NULL,'D',ST_MANIFEST,false); CHECK(h>=0);
        OK(s_seek(NULL,h,offset)); CHECK(s_read(NULL,h,actual,n)==(int)n); OK(s_close(NULL,h));
        OK(st_hseek(source.fd,manifest_at+offset)); CHECK(st_hread(source.fd,expected,n)==(int)n);
        if(memcmp(actual,expected,n))fprintf(stderr,"manifest bytes differ offset=%llu count=%u\n",(unsigned long long)offset,n);
        CHECK(!memcmp(actual,expected,n)); offset+=n;
    }
    struct st_manifest parsed;
    OK(st_manifest_read(&platform,&parsed,NULL,NULL,NULL)); CHECK(parsed.files && parsed.image_layout==1);
    struct setup_answers a=answers(),defaults; setup_answers_defaults(&defaults);
    a.components=defaults.components; CHECK(a.components==0x5f);
    struct setup_plan plan;
    int e=setup_txn_prepare(&a,&plan);
    if(e) { struct setup_error last; OK(setup_txn_last_error(&last));
        fprintf(stderr,"real ISO prepare: class=%u errno=%d path=%s attempt=%u\n",last.cls,last.err,last.path,last.attempt); }
    OK(e); CHECK(plan.version==SETUP_TXN_VERSION && plan.components==defaults.components);
    CHECK(plan.partition_start==2048);
    CHECK(!S.m.head.writes && !S.m.vol.writes && !source.dev.write);
    printf("PASS real ISO Setup prepare: default components=0x%x, physical /System attr=0x%x, view attr=0x%x, payload=%llu, no writes\n",
        plan.components,raw.attr,view.attr,(unsigned long long)plan.payload_bytes);
    enable_security();
    e=setup_txn_execute(&plan,&callbacks,NULL);
    if(e) { struct setup_error last; OK(setup_txn_last_error(&last));
        fprintf(stderr,"real ISO execute: class=%u errno=%d phase=%u path=%s\n",last.cls,last.err,last.phase,last.path); }
    OK(e); CHECK(!S.opens && !source.dev.write);
    CHECK(S.native_cluster_queries && S.native_cluster_eofs);
    printf("PASS fx-isocopy real ISO: entire selected plan copied, final attributes and raw SHA-256 verified; components=0x%x files=%u bytes=%llu\n",
        plan.components,S.completed_files,(unsigned long long)S.completed_bytes);
    real_source=NULL; end(); free(H.log_data);
    vfs_table_destroy(&source.table); native_layout_release(&source.vfs);
    OK(vfs_detach(&source.vfs,2)); OK(vfs_detach(&source.vfs,3));
    fs_ro_unmount(&source.iso); vfs_destroy(&source.vfs); cache_destroy(&source.cache); OK(st_hclose(source.fd));
}
