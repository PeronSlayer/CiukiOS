/* Real FAT/VFS and unified IFS over sparse 128/256 MiB block transports. */
static uint8_t large_metadata[617*512];
static struct { uint32_t lba; uint8_t bytes[512]; } large_rows[128];
static unsigned large_used;
static uint32_t large_metadata_sectors;
static int large_read(struct blkdev *dev,uint64_t lba,uint32_t count,void *data) {
    CHECK(!blkdev_range(dev,lba,count));
    for (unsigned n=0;n<count;n++) {
        uint8_t *b=(uint8_t *)data+n*512; memset(b,0,512);
        if (lba+n<large_metadata_sectors) memcpy(b,large_metadata+(lba+n)*512,512);
        for (unsigned i=0;i<large_used;i++) if (large_rows[i].lba==lba+n) memcpy(b,large_rows[i].bytes,512);
    }
    return 0;
}
static int large_write(struct blkdev *dev,uint64_t lba,uint32_t count,const void *data) {
    CHECK(!blkdev_range(dev,lba,count));
    for (unsigned n=0;n<count;n++) {
        unsigned i=0; while (i<large_used && large_rows[i].lba!=lba+n) i++;
        if (i==large_used) { CHECK(large_used<128); large_rows[large_used++].lba=(uint32_t)(lba+n); }
        memcpy(large_rows[i].bytes,(const uint8_t *)data+n*512,512);
    }
    return 0;
}
static int large_flush(struct blkdev *dev) { (void)dev; return 0; }
static int large_mount(void *arg,struct dfv2_ifs *ifs) {
    struct dos_file_volume *v=arg; return dfv2_ifs_map(ifs,2,&v->table,2,false);
}
static void managed_capacity_ifs_tests(void) {
    for (unsigned size=128;size<=256;size*=2) {
        uint32_t sectors=size*2048, fats=size==128 ? 128 : 256;
        large_used=0; cancel_request=false; large_metadata_sectors=73+2*fats+32;
        memset(large_metadata,0,sizeof(large_metadata));
        uint8_t *b=large_metadata; b[0]=0xeb; b[1]=0x3c; b[2]=0x90;
        fs_wr16(b+11,512); b[13]=size==128 ? 8 : 16;
        fs_wr16(b+14,73); b[16]=2; fs_wr16(b+17,512); b[21]=0xf8;
        fs_wr16(b+22,(uint16_t)fats); fs_wr16(b+24,63); fs_wr16(b+26,16);
        fs_wr32(b+32,sectors); fs_wr16(b+510,0xaa55);
        for (unsigned i=0;i<2;i++) {
            uint8_t *fat=b+(73+i*fats)*512; fs_wr16(fat,0xfff8); fs_wr16(fat+2,0xffff);
        }
        struct blkdev dev={.read=large_read,.write=large_write,.flush=large_flush,
            .capacity=sectors,.sector_size=512,.write_cache_state=BLKDEV_CACHE_DISABLED,
            .logical=true,.media_generation=++fixture_generation};
        static struct dos_file_volume private;
        OK(cache_init(&cache,65536)); OK(dos_file_volume_open(&private,&cache,&dev,true));
        CHECK(private.fat.type==16 && !private.fat.readonly && private.fat.sectors==sectors);
        uint8_t data[512], got[512]; memset(data,0x6e,512);
        OK(dos_file_volume_raw(&private,sectors-1,data,true,0));
        OK(dos_file_volume_raw(&private,sectors-1,got,false,0)); CHECK(!memcmp(data,got,512));
        CHECK(dos_file_volume_raw(&private,sectors,got,false,0)==-FS_EINVAL);
        int fd=vfs_open(&private.table,"C:\\LAST.DAT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0x20);
        CHECK(fd>=0); size_t n=0; uint64_t position=0;
        OK(vfs_write(&private.table,fd,data,512,&n)); CHECK(n==512);
        OK(vfs_seek(&private.table,fd,0,VFS_SEEK_SET,&position));
        OK(vfs_read(&private.table,fd,got,512,&n)); CHECK(n==512 && !memcmp(data,got,512));
        OK(vfs_close(&private.table,fd));
        struct dos_unified u={0}; struct dfv2_ifs ifs; struct dfv2_backend back;
        u.layout.cds=(struct dos_file_far){0,0x9000}; u.layout.cds_count=3; u.layout.cds_stride=88;
        u.layout.sda=(struct dos_file_far){0,0x9200}; u.layout.sda_bytes=0x78c;
        u.layout.field[DFV2_DRIVE]=(struct dos_file_far){0x16,0x9200};
        u.layout.drive_dpb=(struct dos_file_far){0,0x9300}; u.layout.lol=(struct dos_file_far){0,0x9400};
        memset(guest+0x90000,0,88*3); memset(guest+0x92000,0,0x78c); guest[0x92016]=2;
        uint8_t *cds=guest+0x90000+2*88; memcpy(cds,"C:\\",4);
        fs_wr16(cds+0x43,0x4000); fs_wr16(cds+0x4f,2);
        struct dfv2_ifs_host host={.mount=large_mount,.arg=&private};
        dfv2_ifs_init(&ifs,&u,&ops,&host,1,fixture_generation);
        dfv2_ifs_backend(&ifs,&back);
        u.staged=&u.layout;
        CHECK(!back.prepare(back.arg,DFV2_EVENT_BIND,0x2000,0));
        back.commit(back.arg,DFV2_EVENT_BIND,0x2000);
        u.staged=0; CHECK(ifs.active && ifs.owned==4);
        struct dfv2_call call={.ax=0x3600,.dx=3,.flags=0x202}; struct dfv2_critical critical={0};
        CHECK(back.request(back.arg,DFV2_ROLE_DIRECT,&call,&critical)==DOS_FILE_DONE);
        CHECK(!(call.flags&1) && call.ax==b[13] && call.cx==512 && call.dx==private.fat.clusters);
        back.destroy(back.arg);
        OK(dos_file_volume_close(&private)); cache_destroy(&cache);
        CHECK(!fs_host_contig_live);
    }
    puts("fx-relbeta2 IFS: PASS 128/256 MiB native FAT, final-sector raw IO, file IO and DOS free-space queries");
}
