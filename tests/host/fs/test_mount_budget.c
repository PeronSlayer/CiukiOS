/* Virtual 4/32 GiB layouts; generate sparse sectors, never allocate/copy a
 * whole image. Production FAT code performs every scan/read/write. */
#include "fat.h"
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#define EOC 0x0fffffffu
struct media {
    struct blkdev dev;
    uint32_t total, fat, data, clusters, far;
    unsigned spc, reads, max_read, writes, flushes, saved, chain_length, read_sectors;
    uint64_t command_ms, previous_end;
    bool command_seen;
    bool dirty, diff, cross, cycle, orphan, bad, fail_read, cross_high, live_diff, short_chain;
    bool excess, eof_diff, eof_reverse, empty_file, tail_diff, far_tail, tail_owner;
    bool invalid_hints, logs, broken_log, large_directory, defrag_log;
    unsigned directory_clusters;
    bool directory_lfn;
    uint32_t fsinfo_free;   /* fx-t23logs: the FSInfo free count a clean shutdown wrote (default 0) */
    struct { uint64_t lba;uint8_t bytes[512]; } changes[64];
};
static char memory_record[256];
void klog(const char *fmt,...) {
    if (!strstr(fmt,"memory")) return;
    va_list ap;va_start(ap,fmt);vsnprintf(memory_record,sizeof(memory_record),fmt,ap);va_end(ap);
}
static void put_fat(struct media *m,uint8_t *buf,uint64_t lba,uint32_t n,unsigned copy,uint32_t c,uint32_t val) {
    uint64_t sec=32+(uint64_t)copy*m->fat+c/128;
    if (sec>=lba && sec-lba<n) fs_wr32(buf+(sec-lba)*512+(c%128)*4,val);
}
static int read_blocks(struct blkdev *d,uint64_t lba,uint32_t n,void *out) {
    struct media *m=d->ctx;assert(!blkdev_range(d,lba,n) && n<=128);
    if (m->fail_read) return -FS_EIO;
    m->command_ms+=111+(m->command_seen && lba!=m->previous_end ? 9 : 0);
    m->command_seen=true;m->previous_end=lba+n;
    m->read_sectors+=n;m->reads++;if (n>m->max_read) m->max_read=n;
    uint8_t *buf=out;memset(buf,0,n*512);
    for (unsigned i=0;i<n;i++) {
        uint8_t *b=buf+i*512;uint64_t sec=lba+i;
        if (sec==0 || sec==6) {
            b[0]=0xeb;b[1]=0x58;b[2]=0x90;fs_wr16(b+11,512);b[13]=(uint8_t)m->spc;
            fs_wr16(b+14,32);b[16]=2;b[21]=0xf8;fs_wr32(b+32,m->total);
            fs_wr32(b+36,m->fat);fs_wr32(b+44,2);fs_wr16(b+48,1);fs_wr16(b+50,6);fs_wr16(b+510,0xaa55);
        } else if (sec==1) {
            fs_wr32(b,0x41615252);fs_wr32(b+484,0x61417272);fs_wr32(b+508,0xaa550000);
            /* Deliberately false hints: no used-extent/free-count authority. */
            fs_wr32(b+488,m->invalid_hints ? UINT32_MAX : m->fsinfo_free);
            fs_wr32(b+492,m->invalid_hints ? UINT32_MAX : 2);
        } else if (sec==m->data) {
            uint32_t first=m->cross_high ? m->far : 3;
            memcpy(b,"FIRST   BIN",11);b[11]=FAT_ATTR_ARCHIVE;fs_wr16(b+26,(uint16_t)first);fs_wr16(b+20,(uint16_t)(first>>16));fs_wr32(b+28,512);
            if (m->chain_length) fs_wr32(b+28,m->chain_length*m->spc*512u);
            if (m->cycle) fs_wr32(b+28,3*m->spc*512u); /* cycle within visible data */
            if (m->short_chain) fs_wr32(b+28,2*m->spc*512u);
            if (m->empty_file) fs_wr32(b+28,0);
            if (m->live_diff) fs_wr32(b+28,m->spc*512+512);
            if (m->cross || m->cross_high) {
                memcpy(b+32,"SECOND  BIN",11);b[43]=FAT_ATTR_ARCHIVE;fs_wr16(b+58,(uint16_t)first);
                fs_wr16(b+52,(uint16_t)(first>>16));fs_wr32(b+60,512);
            }
            if (m->tail_owner) {
                memcpy(b+32,"SECOND  BIN",11);b[43]=FAT_ATTR_ARCHIVE;
                fs_wr16(b+58,m->empty_file ? 3 : 4);fs_wr32(b+60,512);
            }
            if(m->logs) { memset(b,0,512);memcpy(b,"SYSTEM     ",11);b[11]=FAT_ATTR_DIR;fs_wr16(b+26,4); }
        } else if (m->logs && sec==m->data+2*m->spc) {
            memcpy(b,"LOGS       ",11);b[11]=FAT_ATTR_DIR;fs_wr16(b+26,5);
        } else if (m->logs && sec==m->data+3*m->spc) {
            memcpy(b,"BOOT    LOG",11);b[11]=FAT_ATTR_ARCHIVE;fs_wr16(b+26,3);fs_wr32(b+28,512);
        } else if (m->logs && sec==m->data+4*m->spc) {
            memcpy(b,"recovered\n",10);if(m->broken_log)b[0]=1;
        } else if (sec==m->data+m->spc) {
            if(m->logs)memcpy(b,"first log\n",10);else memset(b,0x5a,512);
        }
    }
    if(m->large_directory) for(unsigned i=0;i<n;i++) {
        uint64_t sec=lba+i;
        unsigned clusters=m->directory_clusters ? m->directory_clusters : 64;
        if ((sec>=m->data && sec<m->data+m->spc) ||
            (sec>=m->data+98*m->spc && sec<m->data+(97+clusters)*m->spc)) {
            uint8_t *b=buf+i*512;memset(b,0,512);
            for(unsigned slot=0;slot<16;slot++)b[slot*32]=0xe5;
            if (m->directory_lfn) for(unsigned slot=0;slot<16;slot+=2) {
                unsigned ordinal=(unsigned)(sec-m->data)*8+slot/2;
                uint8_t *lfn=b+slot*32,*short_entry=lfn+32;
                char alias[12],name[14];
                snprintf(alias,sizeof(alias),"F%07uDAT",ordinal);
                snprintf(name,sizeof(name),"f%07u.dat",ordinal);
                memset(lfn,0,64);memcpy(short_entry,alias,11);short_entry[11]=FAT_ATTR_ARCHIVE;
                uint8_t sum=0;for(unsigned k=0;k<11;k++)sum=(uint8_t)(((sum&1)?128:0)+(sum>>1)+short_entry[k]);
                lfn[0]=0x41;lfn[11]=15;lfn[13]=sum;
                static const unsigned offsets[]={1,3,5,7,9,14,16,18,20,22,24,28,30};
                for(unsigned k=0;k<13;k++)fs_wr16(lfn+offsets[k],k<12 ? (uint8_t)name[k] : 0);
            }
            if(sec==m->data+(97+clusters)*m->spc-1) {
                b[14*32]=0xe5;
                if(m->defrag_log) {   /* a compaction redo log the mount must not trust: wrong attributes */
                    uint8_t *log=b+13*32;memset(log,0,32);memcpy(log,"CIUKIDF LOG",11);
                    log[11]=FAT_ATTR_ARCHIVE;fs_wr16(log+26,5);fs_wr32(log+28,2560);
                }
                b+=15*32;memset(b,0,32);memcpy(b,"FIRST   BIN",11);b[11]=FAT_ATTR_ARCHIVE;fs_wr16(b+26,3);fs_wr32(b+28,512);
            }
        }
    }
    for (unsigned f=0;f<2;f++) {
        put_fat(m,buf,lba,n,f,0,0x0ffffff8);put_fat(m,buf,lba,n,f,1,m->dirty ? EOC&~0x08000000u : EOC);
        put_fat(m,buf,lba,n,f,2,EOC);put_fat(m,buf,lba,n,f,3,m->cycle ? 4 : EOC);
        if(m->large_directory) {
            unsigned clusters=m->directory_clusters ? m->directory_clusters : 64;
            put_fat(m,buf,lba,n,f,2,100);
            for(uint32_t c=100;c<99+clusters;c++)put_fat(m,buf,lba,n,f,c,c==98+clusters ? EOC : c+1);
        }
        if(m->logs) {
            put_fat(m,buf,lba,n,f,3,m->eof_diff && f==1 ? EOC : 6);
            put_fat(m,buf,lba,n,f,4,EOC);put_fat(m,buf,lba,n,f,5,EOC);put_fat(m,buf,lba,n,f,6,EOC);
        }
        if (m->chain_length) {
            uint64_t base=32+(uint64_t)f*m->fat;
            uint32_t first=lba>base ? (uint32_t)(lba-base)*128u : 0;
            uint32_t end=(uint32_t)(lba+n>base ? lba+n-base : 0)*128u;
            if(first<3)first=3;if(end>3+m->chain_length)end=3+m->chain_length;
            for(uint32_t c=first;c<end;c++)put_fat(m,buf,lba,n,f,c,c+1==3+m->chain_length ? EOC : c+1);
        }
        if (m->cycle) put_fat(m,buf,lba,n,f,4,3);
        if (m->orphan || (m->diff && f==1)) put_fat(m,buf,lba,n,f,m->far,EOC);
        if (m->bad) put_fat(m,buf,lba,n,f,m->far,0x0ffffff7);
        if (m->cross_high) put_fat(m,buf,lba,n,f,m->far,EOC);
        /* This refusal fixture must differ BEFORE published EOF. An EOF
         * EOC/link difference is recoverable after the f0-32 merge. */
        if (m->live_diff) {
            put_fat(m,buf,lba,n,f,3,f ? EOC : 4);put_fat(m,buf,lba,n,f,4,EOC);
        }
        if (m->excess) {
            uint32_t tail=m->far_tail ? m->far : 4;
            bool detached=m->eof_diff && (m->eof_reverse ? f==0 : f==1);
            put_fat(m,buf,lba,n,f,3,detached ? EOC : tail);
            put_fat(m,buf,lba,n,f,tail,m->tail_diff && f==1 ? 5 : EOC);
        }
    }
    for (unsigned j=0;j<m->saved;j++) if (m->changes[j].lba>=lba && m->changes[j].lba-lba<n)
        memcpy(buf+(m->changes[j].lba-lba)*512,m->changes[j].bytes,512);
    return 0;
}
static int write_blocks(struct blkdev *d,uint64_t lba,uint32_t n,const void *buf) {
    struct media *m=d->ctx;assert(!blkdev_range(d,lba,n) && n<=CACHE_WRITEBACK_BLOCKS);m->writes+=n;
    m->command_ms+=111+(m->command_seen && lba!=m->previous_end ? 9 : 0);
    m->command_seen=true;m->previous_end=lba+n;
    for (unsigned k=0;k<n;k++) {
        unsigned i=0;for (;i<m->saved;i++) if (m->changes[i].lba==lba+k) break;
        assert(i<64);if (i==m->saved) m->saved++;
        m->changes[i].lba=lba+k;memcpy(m->changes[i].bytes,(const uint8_t *)buf+k*512,512);
    }
    return 0;
}
static int flush_blocks(struct blkdev *d) { struct media *m=d->ctx;m->flushes++;m->command_ms+=111;return 0; }
static void init(struct media *m,unsigned gib,unsigned spc) {
    memset(m,0,sizeof(*m));m->total=gib*2097152u;m->spc=spc;
    m->fat=((m->total/spc+2)*4u+511)/512;m->data=32+2*m->fat;
    m->clusters=(m->total-m->data)/spc;m->far=m->clusters-3;
    m->dev=(struct blkdev){.read=read_blocks,.write=write_blocks,.flush=flush_blocks,
        .capacity=m->total,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED,.ctx=m};
    memory_record[0]=0;
}
static void readable(struct fat_volume *v) {
    struct fat_entry e;uint8_t bytes[512];size_t done;
    assert(!fat_lookup(v,2,"FIRST.BIN",&e));
    assert(!fat_read(v,&e,0,bytes,sizeof(bytes),&done) && done==512);
    for (unsigned i=0;i<512;i++) assert(bytes[i]==0x5a);
}
static void layout(unsigned gib,unsigned spc,bool dirty) {
    struct media m;struct block_cache cache;struct fat_volume v;
    init(&m,gib,spc);m.dirty=dirty;m.orphan=dirty;
    assert(!cache_init(&cache,128*1024));uint32_t start=fs_now_ms();
    assert(!fat_prepare(&v,&cache,&m.dev,0,m.dev.capacity));
    assert(v.mounted && v.scan_complete && !m.writes && !m.flushes && !v.prepare_cache);
    if (dirty) assert(v.scan_needed_bytes==(v.scan_extent+7)/8 && v.scan_available_bytes<=1024*1024);
    else assert(v.scan_fast && !v.scan_passes && v.free_clusters==v.clusters-2);
    assert(!fat_enable_write(&v) && !v.readonly && !v.prepare_cache);
    if (dirty) { uint32_t n;assert(v.dirty_recovered && v.repaired_lost==1);assert(!fat_get_cluster(&v,m.far,&n) && !n); }
    assert(m.max_read==128);readable(&v);
    printf("PASS F1-70 %u GiB FAT32 spc=%u dirty=%u: clusters=%u bitmap=%u available=%u passes=%u reads=%u max=128 writes=%u host_ms=%u mount_ms=%u repair_ms=%u\n",
        gib,spc,dirty,v.clusters,v.scan_needed_bytes,v.scan_available_bytes,v.scan_passes,m.reads,m.writes,fs_now_ms()-start,v.mount_ms,v.repair_ms);
    assert(!fat_unmount(&v));cache_destroy(&cache);assert(!fs_host_contig_live);
}
static void fallback(void) {
    struct media m;struct block_cache cache;struct fat_volume v;
    init(&m,4,8);m.dirty=m.orphan=true;
    assert(!cache_init(&cache,16384));fs_host_page_fail=1;
    assert(!fat_prepare(&v,&cache,&m.dev,0,m.dev.capacity));
    assert(v.scan_passes>1 && v.scan_available_bytes==4096 && !m.writes);
    assert(strstr(memory_record,"needed_bytes=") && strstr(memory_record,"available_bytes=4096"));
    fs_host_page_fail=1;assert(!fat_enable_write(&v) && !v.readonly && v.repaired_lost==1 && v.scan_passes>1);
    assert(!cache.workspace_in_use);readable(&v);assert(!fat_unmount(&v));cache_destroy(&cache);
    puts("PASS F1-70 bitmap allocation failure: 4 KiB reserved fallback, multiple complete passes, writable repair, needed/available byte record, reservation released");
    init(&m,4,8);m.dirty=true;assert(!cache_init(&cache,16384));
    assert(!cache_workspace_begin(&cache,4096));fs_host_page_fail=1;
    assert(fat_prepare(&v,&cache,&m.dev,0,m.dev.capacity)==-FS_EBUSY && !m.writes && !v.mounted);
    assert(strstr(memory_record,"available_bytes=0") && strstr(memory_record,"error=-16"));
    cache_workspace_end(&cache);cache_destroy(&cache);assert(!fs_host_contig_live);
    puts("PASS F1-70 exhausted fallback: exact memory reason, no writes/publication and private windows released");
    init(&m,4,8);m.dirty=m.orphan=m.cross_high=true;assert(!cache_init(&cache,16384));
    fs_host_page_fail=1;assert(!fat_prepare(&v,&cache,&m.dev,0,m.dev.capacity));
    assert(v.scan_passes>1 && v.ro_reasons&FAT_RO_CORRUPT && !v.scan_complete);
    assert(fat_enable_write(&v)==-FS_EROFS && !m.writes && !m.flushes);
    cache_destroy(&cache);assert(!fs_host_contig_live);
    puts("PASS F1-70 late-pass cross-link: all earlier passes complete, no orphan reclamation or dirty-flag writes before final ownership proof");
}
static void integrity(void) {
    for (unsigned mode=0;mode<7;mode++) {
        struct media m;struct block_cache cache;struct fat_volume v;
        init(&m,4,64);m.dirty=true;
        if (mode==0) m.cross=true;
        if (mode==1) m.cycle=true;
        if (mode==2) m.diff=true;
        if (mode==3) m.bad=true;
        if (mode==4) m.fail_read=true;
        if (mode==5) m.live_diff=true;
        if (mode==6) m.short_chain=true;
        assert(!cache_init(&cache,16384));
        int e=fat_prepare(&v,&cache,&m.dev,0,m.dev.capacity);
        assert(!m.writes && !m.flushes);
        if (mode<2 || mode==6) assert(!e && v.readonly && v.ro_reasons&FAT_RO_CORRUPT && fat_enable_write(&v)==-FS_EROFS && !m.writes);
        if (mode==2) assert(!e && v.lost_clusters==1 && !fat_enable_write(&v) && !v.readonly && v.repaired_copies==1);
        if (mode==3) { uint32_t n;assert(!e && !fat_enable_write(&v) && !fat_get_cluster(&v,m.far,&n) && n==0x0ffffff7); }
        if (mode==4) assert(e==-FS_EIO && !v.mounted);
        if (mode==5) { assert(!e && v.ro_reasons&FAT_RO_COPIES && fat_enable_write(&v)==-FS_EROFS && !m.writes);readable(&v); }
        cache_destroy(&cache);assert(!cache.workspace_in_use && !fs_host_contig_live);
    }
    puts("PASS F1-70 integrity: cross-link/cycle/live-copy disagreement refuse writes, RO file remains readable, high unowned copy difference repaired, bad cluster preserved, read failure not retried");
}
static void tail_recovery(void) {
    for (unsigned lazy=0;lazy<2;lazy++) for (unsigned mode=0;mode<9;mode++) {
        struct media m;struct block_cache cache;struct fat_volume v;
        init(&m,4,8);m.dirty=m.excess=true;
        m.eof_diff=mode==1 || mode==2;m.eof_reverse=mode==2;
        m.empty_file=mode==3 || mode==6 || mode==8;m.orphan=mode==4;
        m.tail_diff=m.far_tail=mode==5 || mode==6;m.tail_owner=mode==7 || mode==8;
        assert(!cache_init(&cache,16384));
        if (mode>=4) fs_host_page_fail=1;
        if (lazy) {
            assert(!fat_mount_lazy(&v,&cache,&m.dev,0,m.dev.capacity));
            assert(v.mount_pending && !m.writes && !m.flushes);
            unsigned turns=0;
            while (v.census) { assert(++turns<100000);assert(fat_census_step(&v,1)>=0); }
            assert(!v.mount_pending);
        } else {
            assert(!fat_prepare(&v,&cache,&m.dev,0,m.dev.capacity));
            assert(!m.writes && !m.flushes);
        }
        if (!v.scan_complete || v.ro_reasons&(FAT_RO_COPIES|FAT_RO_CORRUPT))
            fprintf(stderr,"tail recovery lazy=%u mode=%u complete=%u reasons=%u\n",lazy,mode,v.scan_complete,v.ro_reasons);
        assert(v.scan_complete && !(v.ro_reasons&(FAT_RO_COPIES|FAT_RO_CORRUPT)));
        if (mode>=4 && mode<=6) assert(v.scan_passes>1 && v.scan_available_bytes==4096);
        if (!lazy) assert(v.ro_reasons&FAT_RO_DIRTY);
        if (mode==4 && !lazy) fs_host_page_fail=1;
        assert(!fat_enable_write(&v) && !v.readonly);
        assert(v.repaired_copies==(unsigned)(mode==1 || mode==2 || mode==5 || mode==6));
        unsigned used=1+!m.empty_file+m.tail_owner;
        assert(v.free_clusters==v.clusters-used);
        struct fat_entry file;assert(!fat_lookup(&v,2,"FIRST.BIN",&file));
        assert(file.size==(m.empty_file ? 0 : 512) && file.first==(m.empty_file ? 0 : 3));
        if (m.tail_owner) {
            assert(!fat_lookup(&v,2,"SECOND.BIN",&file));
            assert(file.size==512 && file.first==(m.empty_file ? 3 : 4));
            uint8_t data[512];size_t done;
            assert(!fat_read(&v,&file,0,data,512,&done) && done==512);
            for (unsigned i=0;i<512;i++) assert(data[i]==(m.empty_file ? 0x5a : 0));
        }
        for (unsigned f=0;f<2;f++) {
            uint8_t raw[512];assert(!read_blocks(&m.dev,32+(uint64_t)f*m.fat,1,raw));
            assert((fs_rd32(raw+12)&EOC)==(m.empty_file && !m.tail_owner ? 0 : EOC));
            assert((fs_rd32(raw+16)&EOC)==(mode==7 ? EOC : 0));
            assert(!read_blocks(&m.dev,32+(uint64_t)f*m.fat+m.far/128,1,raw));
            assert(!(fs_rd32(raw+(m.far%128)*4)&EOC));
        }
        if (!m.empty_file) readable(&v);
        assert(!fat_scan(&v) && !v.lost_clusters && !(v.ro_reasons&(FAT_RO_COPIES|FAT_RO_CORRUPT)));
        assert(!fat_unmount(&v));
        cache_destroy(&cache);assert(!cache.workspace_in_use && !fs_host_contig_live);
    }
    puts("PASS sync/lazy visible-prefix recovery: ordinary/zero-size excess, both EOF mirror directions, 4 KiB multipass far-tail divergence reclaimed in both copies, other visible owners/data preserved");
}
static void removable(void) {
    for(unsigned mode=0;mode<10;mode++) {
        struct media m;struct block_cache cache;struct fat_volume v;
        init(&m,4,8);
        if(mode==1 || mode==8) m.dirty=m.orphan=true;
        if(mode==2) m.cross=true; /* clean flag cannot certify ownership */
        if(mode==3) m.cycle=true;
        if(mode==4) m.dirty=m.live_diff=true;
        if(mode==5) m.dev.flush=NULL;
        if(mode==9) m.invalid_hints=true;
        assert(!cache_init(&cache,16384));
        fs_host_contig_fail=1; /* publication needs neither windows nor bitmap */
        assert(!fat_prepare_removable(&v,&cache,&m.dev,0,m.dev.capacity));
        fs_host_contig_fail=0;
        assert(v.mounted && v.readonly && v.scan_deferred && !v.scan_complete && !v.scan_passes);
        assert(m.reads==7 && m.max_read==1 && !m.writes && !m.flushes && !v.prepare_cache);
        /* Zero/unknown hints are advisory. fx-sshdisk: an unknown count is an
         * upper bound (every cluster) until counted, never 0 for "unknown". */
        assert((v.free_unknown ? v.free_clusters==v.clusters : !v.free_clusters) && v.next_free==2);
        { bool known=true; assert(fat_free_estimate(&v,&known)==v.free_clusters && known==!v.free_unknown); }
        v.preparing=false; /* production publication switches to the shared cache */
        if(mode==6) fs_host_contig_fail=1;
        if(mode==7) m.fail_read=true;
        if(mode==8) fs_host_page_fail=1;
        int e=fat_enable_write(&v);
        if(mode==2 || mode==3 || mode==4 || mode==5 || mode==6 || mode==7) {
            assert(e<0 && v.readonly && !m.writes && !m.flushes);
            if(mode==2 || mode==3) assert(v.ro_reasons&FAT_RO_CORRUPT);
            if(mode==4) assert(v.ro_reasons&FAT_RO_COPIES);
            if(mode==5 || mode==6) assert(m.reads==7);
        } else {
            assert(!e && !v.readonly && v.scan_complete && !v.scan_deferred && !v.scan_fast);
            assert(m.reads>7 && m.max_read==128 && v.free_clusters==v.clusters-2);
            if(mode==1 || mode==8) assert(v.dirty_recovered && v.repaired_lost==1);
            if(mode==8) assert(strstr(memory_record,"available_bytes=4096") && strstr(memory_record,"fallback=passes"));
            readable(&v);assert(!fat_unmount(&v));
        }
        fs_host_contig_fail=fs_host_page_fail=0;
        cache_destroy(&cache);assert(!fs_host_contig_live && !cache.workspace_in_use);
    }
    puts("PASS F1-74 removable FAT: 7 single-sector reads, zero allocations/writes/flushes at mount; explicit full ownership upgrade, stale/unknown hints, dirty repair, clean crosslink/cycle and mirror refusal, durability/memory/I/O failure, bounded multipass fallback");
}
static void lazy_fixed(void) {
    for (unsigned mode=0;mode<21;mode++) {
        struct media m;struct block_cache cache;struct fat_volume v;
        init(&m,4,mode==6 ? 64 : 8);
        m.invalid_hints=mode==1;
        m.dirty=m.orphan=mode==2;
        m.live_diff=mode==3;
        if (mode==4) m.dirty=m.cross=true;
        if (mode>=7) { m.dirty=true;m.chain_length=4096;m.orphan=true; }
        if (mode==8) { m.chain_length=0;m.excess=m.eof_diff=true; }
        if (mode==9) m.diff=true;
        if (mode>=10) m.chain_length=0;
        if (mode==10) m.excess=m.eof_diff=m.eof_reverse=true;
        if (mode==11) m.excess=m.empty_file=true;
        if (mode==12) m.cross_high=true;
        if (mode>=14 && mode<=16) { m.logs=true;m.eof_diff=mode==15;m.broken_log=mode==16; }
        if (mode==17) m.large_directory=true;
        if (mode==19) m.cycle=true;
        if (mode==20) m.short_chain=true;
        assert(!cache_init(&cache,128*1024));
        assert(!fat_mount_lazy(&v,&cache,&m.dev,0,m.dev.capacity));
        assert(v.mount_pending && v.census && v.readonly && !v.scan_complete && m.reads<=7 && !m.writes);
        assert(v.free_unknown==m.invalid_hints && (v.free_unknown || !v.free_clusters));
        assert(fat_enable_write(&v)==-FS_EAGAIN && !m.writes);
        if (mode==5) m.fail_read=true;
        if (mode==12 || mode==13) fs_host_page_fail=1;
        struct media unrelated;init(&unrelated,4,8);
        assert(!cache_attach(&cache,&unrelated.dev));
        int e=0;unsigned turns=0,census_commands=0;
        for (unsigned i=0;v.census && i<100000;i++) {
            /* A foreground read and unrelated dirty write are pending on
             * every turn, including ownership, recovery and final cleanup. */
            if (mode!=5 && !m.empty_file && !m.cross_high && !m.logs && !m.large_directory) readable(&v);
            uint8_t log[512]={0};log[0]=(uint8_t)i;
            assert(!cache_write(&cache,&unrelated.dev,unrelated.data+2,log));
            unsigned before=m.read_sectors,commands=m.reads;uint64_t latency=m.command_ms;
            unsigned budget=mode==18 ? 1 : 64;
            e=fat_census_step(&v,budget);turns++;assert(v.readonly);census_commands+=m.reads-commands;
            assert(m.command_ms-latency<=8u*120u);
            assert(!cache_barrier(&cache,&unrelated.dev));
            assert(unrelated.writes==turns);
            /* The final ownership/recovery/cleanup turn has the same bound. */
            assert(m.read_sectors-before<=2*budget);
            if (e<0) break;
        }
        if (mode==2) assert(census_commands<2000); /* includes reclamation of the far orphan */
        if (mode==5) {
            assert(e==-FS_EIO && v.readonly && !m.writes);
            fat_census_end(&v);
        } else {
            if (v.mount_pending || v.census || (!v.scan_complete && mode!=4 && mode!=12 && mode<19))
                fprintf(stderr,"lazy mode=%u result=%d pending=%u census=%u complete=%u reasons=%u extent=%u\n",mode,e,v.mount_pending,v.census!=0,v.scan_complete,v.ro_reasons,v.scan_extent);
            assert(!v.mount_pending && !v.census && (v.scan_complete || mode==4 || mode==12 || mode>=19));
            unsigned activation=m.read_sectors;uint64_t activation_ms=m.command_ms;
            int upgrade=fat_enable_write(&v);
            assert(m.read_sectors-activation<=2 && m.command_ms-activation_ms<=8u*120u);
            if (mode==3 || mode==4 || mode==12 || mode>=19) assert(upgrade==-FS_EROFS && v.readonly && !m.writes);
            else {
                unsigned used=m.logs ? (m.broken_log ? 4 : 5) : m.large_directory ? 65 : 1+(m.chain_length ? m.chain_length : m.empty_file ? 0 : 1);
                assert(!upgrade && !v.readonly && v.free_clusters==v.clusters-used);
                if(m.logs) {
                    struct fat_entry log;assert(!fat_lookup(&v,5,"BOOT.LOG",&log));
                    assert(log.size==(m.broken_log ? 512 : m.spc*512+10) && v.repaired_logs==1);
                    assert(!fat_scan(&v) && !v.lost_clusters && !(v.ro_reasons&(FAT_RO_COPIES|FAT_RO_CORRUPT)));
                }
                if (mode==2) assert(v.dirty_recovered && v.repaired_lost==1);
                assert(!fat_unmount(&v));
            }
        }
        fs_host_page_fail=0;
        assert(!cache_dirty_bytes(&cache,&unrelated.dev));
        cache_destroy(&cache);assert(!fs_host_contig_live);
    }
    puts("PASS lazy fixed FAT32: bounded header/worker windows, valid FSInfo retained, unknown census, dirty recovery, long chains/directories, EOF/log repair, late-pass cross-link refusal, one-sector budgets and I/O failure; foreground reads/unrelated writeback between ALL turns; no writes before proof");
}
/* fx-bc-pwst's compaction redo log lives in the root directory. A lazy fixed
 * mount must not search a 517-sector root at mount time (fx-diskmgmt2 budget):
 * the census finds it in bounded turns before counting or proving anything,
 * and an untrustworthy log fails the census closed with no write. */
static void lazy_defrag_log(void) {
    struct media m;struct block_cache cache;struct fat_volume v;
    init(&m,4,8);m.dirty=m.large_directory=m.defrag_log=true;
    assert(!cache_init(&cache,128*1024));
    assert(!fat_mount_lazy(&v,&cache,&m.dev,0,m.dev.capacity));
    assert(v.mount_pending && v.census && v.readonly && m.reads<=7 && !m.writes);
    int e=0;unsigned turns=0;
    while (!e && turns<1000) {
        unsigned before=m.read_sectors;uint64_t latency=m.command_ms;
        e=fat_census_step(&v,64);turns++;
        assert(m.read_sectors-before<=128 && m.command_ms-latency<=8u*120u && v.readonly && !m.writes);
    }
    assert(e==-FS_EIO && turns>8 && !v.mount_pending && !v.census && v.readonly && !m.writes);
    assert(fat_enable_write(&v)==-FS_EROFS && !m.writes);
    fat_unmount(&v);cache_destroy(&cache);assert(!fs_host_contig_live);
    printf("PASS lazy compaction-log search: 517-sector root searched in %u bounded census turns after a 7-read mount; untrusted log fails closed, no writes\n",turns);
}
static void census_transport_and_memory(void) {
    for(unsigned failure=1;failure<=5;failure++) {
        struct media m;struct block_cache cache;struct fat_volume v;
        init(&m,32,1);assert(!cache_init(&cache,128*1024));
        unsigned pages=fs_host_memory_live();fs_host_contig_fail=failure;
        assert(fat_mount_lazy(&v,&cache,&m.dev,0,m.dev.capacity)==-FS_ENOMEM);
        fs_host_contig_fail=0;
        assert(!v.census && !v.mounted && !m.writes && m.reads<=7 && fs_host_memory_live()==pages);
        cache_destroy(&cache);assert(!fs_host_contig_live);
    }
    struct media m;struct block_cache cache;struct fat_volume v;
    init(&m,32,1);assert(!cache_init(&cache,128*1024));
    assert(!fat_mount_lazy(&v,&cache,&m.dev,0,m.dev.capacity));
    /* The first turn searches the root directory for a compaction redo log
     * (one sector here) before any FAT window is counted. */
    { unsigned commands=m.reads;assert(!fat_census_step(&v,64) && m.reads-commands<=2 && v.census && !v.defrag_find); }
    m.max_read=0;
    for(unsigned turn=0;turn<16;turn++) {
        unsigned commands=m.reads;uint64_t latency=m.command_ms;
        assert(!fat_census_step(&v,64));
        assert(m.reads-commands<=2 && m.command_ms-latency<=240);
    }
    assert(m.max_read==64 && !m.writes);
    /* A dirty sector in the next window is newer than the disk. The
     * census must split the run around it, never overwrite it from media. */
    uint32_t cl=(16*64+7)*128+4;uint8_t bytes[512];
    assert(!read_blocks(&m.dev,v.reserved+cl/128,1,bytes));
    assert(!fs_rd32(bytes+(cl%128)*4));fs_wr32(bytes+(cl%128)*4,EOC);
    assert(!cache_write(&cache,&m.dev,v.reserved+cl/128,bytes));
    assert(!fat_census_step(&v,64) && v.scan_extent==cl+1 && !m.writes);
    fat_census_end(&v);cache_invalidate(&cache,&m.dev,true);cache_destroy(&cache);
    assert(!fs_host_contig_live);
    puts("PASS census transport/memory: <=2 contiguous commands per cold mirrored turn, <=240 ms at 111 ms/command + 9 ms/seek; dirty cached FAT data overrides disk; five large-geometry mount/census allocation failures cleanly release all memory");
}
int main(void) {
    census_transport_and_memory();lazy_fixed();lazy_defrag_log();
    removable();
    layout(4,64,false);layout(4,8,true);layout(32,8,true);layout(32,1,true);
    fallback();integrity();tail_recovery();assert(!fs_host_memory_live());return 0;
}
