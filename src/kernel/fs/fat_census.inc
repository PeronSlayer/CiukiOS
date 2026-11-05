/* Resumable fixed-volume integrity/recovery. Included only by fat.c.
 * Every turn performs one bounded phase; the public volume remains read-only
 * until every ownership pass and every ordered recovery barrier completes.
 * SPDX-License-Identifier: GPL-2.0-only */
enum background_phase {
    BG_ALLOC, BG_RESET, BG_TREE, BG_CHAIN, BG_CHECK, BG_DIRTY,
    BG_LAST, BG_LOG, BG_LOG_LINK, BG_NORMALIZE, BG_PUBLISH, BG_DETACH,
    BG_RECLAIM, BG_HINTS, BG_CLEAN, BG_FREE
};
struct background_dir { uint32_t dir, cluster, ci, cursor; unsigned kind; };
struct fat_background {
    struct fat_scan_state scan;
    struct background_dir stack[SCAN_DEPTH];
    struct fat_entry file;
    enum background_phase phase;
    unsigned depth, clear, wanted, copy, log;
    uint32_t cluster, length, needed, anchor, power, distance;
    uint32_t check, loaded, directory_loaded, entry_sector, entry_slot;
    unsigned loaded_count, window_budget;
    uint32_t published, original_last, original_a, original_b, pos;
    uint32_t reclaim_first, reclaim_count;
    bool reclaim_loaded;
    bool repair, reclaim, root, directory, log_file, publish;
    uint8_t directory_bytes[512];
};
static void background_end(struct fat_volume *v) {
    struct fat_background *b=v->census->background;
    if (!b) return;
    scan_release(v,&b->scan);
    fs_contig_free(b,sizeof(*b));v->census->background=0;
}
static int background_begin(struct fat_volume *v) {
    struct fat_background *b=fs_contig_alloc(sizeof(*b));
    if (!b) { v->diagnostic="background ownership memory unavailable";return -FS_ENOMEM; }
    memset(b,0,sizeof(*b));b->phase=BG_ALLOC;
    b->loaded=b->directory_loaded=UINT32_MAX;
    v->scan_needed_bytes=(v->scan_extent+7)/8;
    b->wanted=(v->scan_needed_bytes+4095)/4096;if (b->wanted>SCAN_PAGES) b->wanted=SCAN_PAGES;
    v->log_directory=UINT32_MAX;v->census->background=b;return 0;
}
static int background_pair(struct fat_volume *v,uint32_t c,uint32_t *a,uint32_t *other) {
    struct fat_background *b=v->census->background;
    uint32_t sec=c/128;
    uint8_t *runs=v->census->runs;
    if (b->loaded==UINT32_MAX || sec<b->loaded || sec-b->loaded>=b->loaded_count) {
        unsigned first=sec/b->window_budget*b->window_budget;
        unsigned count=v->fat_sectors-first;if (count>b->window_budget) count=b->window_budget;
        int e=census_read(v,v->reserved+(uint64_t)v->active_fat*v->fat_sectors+first,count,runs);
        if (e) return e;
        if (v->fats==2 && !(v->ro_reasons&FAT_RO_ACTIVE_ONLY)) {
            if ((e=census_read(v,v->reserved+(uint64_t)v->fat_sectors+first,count,runs+64u*512u))) return e;
        } else memcpy(runs+64u*512u,runs,count*512u);
        b->loaded=first;b->loaded_count=count;
    }
    unsigned off=(sec-b->loaded)*512+(c%128)*4;
    *a=fs_rd32(runs+off)&0x0fffffffu;
    *other=fs_rd32(runs+64u*512u+off)&0x0fffffffu;return 0;
}
static void background_tree(struct fat_volume *v,struct fat_background *b) {
    b->depth=1;b->stack[0]=(struct background_dir){.dir=v->root,.cluster=v->root};
    b->directory_loaded=b->loaded=UINT32_MAX;b->phase=BG_TREE;
    if (!b->repair) {
        b->root=b->directory=true;b->cluster=b->anchor=v->root;
        b->length=b->distance=b->needed=0;b->power=1;b->phase=BG_CHAIN;
    }
}
static int background_next(struct fat_volume *v,struct fat_background *b) {
    if (!b->depth) {
        if (b->repair) { b->repair=false;b->reclaim=true;b->scan.begin=0;b->clear=0;b->phase=BG_RESET; }
        else { b->check=b->scan.begin<2 ? 2 : b->scan.begin;b->phase=b->reclaim ? BG_RECLAIM : BG_CHECK; }
        return 0;
    }
    struct background_dir *d=&b->stack[b->depth-1];
    if (d->cursor==UINT32_MAX) return -FS_EOPNOTSUPP;
    uint32_t ci=d->cursor/(16u*v->spc);
    if (ci>=v->clusters) return corrupt(v,"directory_limit",d->dir);
    if (ci!=d->ci) {
        uint32_t a,other;int e=background_pair(v,d->cluster,&a,&other);if (e) return e;
        if (eoc(v,a)) { b->depth--;return 0; }
        if (!valid(v,a)) return corrupt(v,"chain_link",a);
        d->cluster=a;d->ci++;return 0;
    }
    uint32_t sec=cluster_sector(v,d->cluster)+(d->cursor/16)%v->spc;
    if (b->directory_loaded!=sec) {
        int e=census_read(v,sec,1,b->directory_bytes);if (e) return e;
        b->directory_loaded=sec;
    }
    const uint8_t *raw=b->directory_bytes+(d->cursor%16)*32;
    uint32_t index=d->cursor++;
    if (!raw[0]) { b->depth--;return 0; }
    if (raw[0]==0xe5 || raw[11]==15 || (raw[11]&FAT_ATTR_VOLUME)) return 0;
    memset(&b->file,0,sizeof(b->file));
    int e=alias_decode(raw,b->file.alias);if (e) return corrupt(v,"directory_alias",d->dir);
    if (path_equal(b->file.alias,".") || path_equal(b->file.alias,"..")) return 0;
    memcpy(b->file.name,b->file.alias,strlen(b->file.alias)+1);
    decode_entry(v,raw,&b->file);b->file.parent=d->dir;b->file.index=index;
    if (b->file.attr&0xc0) return corrupt(v,"directory_attributes",b->file.first);
    b->directory=(b->file.attr&FAT_ATTR_DIR)!=0;b->root=false;
    b->entry_sector=sec;b->entry_slot=index%16;
    if (!b->file.first) return b->directory || b->file.size ? corrupt(v,"missing_chain",0) : 0;
    b->cluster=b->anchor=b->file.first;b->length=b->distance=0;b->power=1;
    uint32_t cb=(uint32_t)v->spc*512;
    b->needed=b->file.size/cb+(b->file.size%cb!=0);
    b->log=3;b->log_file=false;
    if (d->kind==2) {
        const char *names[]={"BOOT.LOG","BOOT1.LOG","BOOT2.LOG"};
        for (unsigned i=0;i<3;i++) if (path_equal(b->file.alias,names[i])) { b->log=i;b->log_file=true; }
    }
    if (!b->repair) b->phase=BG_CHAIN;
    else if (b->directory) {
        if (b->depth==SCAN_DEPTH) return corrupt(v,"directory_depth_limit",b->file.first);
        unsigned kind=b->depth==1 && path_equal(b->file.alias,"SYSTEM") ? 1 :
            d->kind==1 && path_equal(b->file.alias,"LOGS") ? 2 : 0;
        b->stack[b->depth++]=(struct background_dir){.dir=b->file.first,.cluster=b->file.first,.kind=kind};
    } else {
        b->published=b->file.size;b->publish=false;b->phase=BG_LAST;
        b->original_last=0;b->original_a=b->original_b=0;
    }
    return 0;
}
static int background_chain(struct fat_volume *v,struct fat_background *b) {
    uint32_t c=b->cluster,a,other;
    if (!valid(v,c) || b->length>=v->clusters || scan_owned(v,&b->scan,c,true)) return corrupt(v,"chain_owner",c);
    int e=background_pair(v,c,&a,&other);if (e) return e;
    b->length++;
    if (c>=b->scan.begin && c<b->scan.end && a!=other) {
        if (!b->directory && b->length==b->needed && eof_detach(v,c,a,other)) v->ro_reasons|=FAT_RO_DIRTY;
        else v->ro_reasons|=FAT_RO_COPIES;
    }
    if (!b->directory && b->length==b->needed && b->log<3) b->scan.log_eof[b->log]=c;
    if (eoc(v,a)) {
        if (!b->directory && b->length<b->needed) return corrupt(v,"short_chain",c);
        if (!b->directory && b->length>b->needed) v->ro_reasons|=FAT_RO_DIRTY;
        b->phase=BG_TREE;
        if (b->directory && !b->root) {
            if (b->depth==SCAN_DEPTH) return corrupt(v,"directory_depth_limit",c);
            unsigned parent=b->stack[b->depth-1].kind;
            unsigned kind=b->depth==1 && path_equal(b->file.alias,"SYSTEM") ? 1 :
                parent==1 && path_equal(b->file.alias,"LOGS") ? 2 : 0;
            if (kind==2) v->log_directory=b->file.first;
            b->stack[b->depth++]=(struct background_dir){.dir=b->file.first,.cluster=b->file.first,.kind=kind};
        }
        b->root=false;return 0;
    }
    if (!valid(v,a) || a==b->anchor) return corrupt(v,"chain_link",c);
    if (++b->distance==b->power) { b->anchor=a;b->distance=0;b->power*=2; }
    b->cluster=a;return 0;
}
static int background_check(struct fat_volume *v,struct fat_background *b,unsigned budget) {
    unsigned first=b->check/128,limit=(b->scan.end+127)/128,count=limit-first;
    if (count>budget) count=budget;
    int e=census_read(v,v->reserved+(uint64_t)v->active_fat*v->fat_sectors+first,count,v->census->runs);if (e) return e;
    if (v->fats==2 && !(v->ro_reasons&FAT_RO_ACTIVE_ONLY)) {
        if ((e=census_read(v,v->reserved+(uint64_t)v->fat_sectors+first,count,v->census->runs+64u*512u))) return e;
    } else memcpy(v->census->runs+64u*512u,v->census->runs,count*512u);
    uint32_t end=(first+count)*128;if (end>b->scan.end) end=b->scan.end;
    for (;b->check<end;b->check++) {
        uint32_t c=b->check,off=(c-first*128)*4;
        uint32_t a=fs_rd32(v->census->runs+off)&0x0fffffffu,other=fs_rd32(v->census->runs+64u*512u+off)&0x0fffffffu;
        if (!scan_owned(v,&b->scan,c,false) && (a || a!=other) && (a!=mask(v)-8 || a!=other)) v->lost_clusters++;
        if (!(c&127)) fs_service();
    }
    if (b->check<b->scan.end) return 0;
    if (b->scan.end<v->scan_extent) { b->scan.begin=b->scan.end;b->clear=0;b->phase=BG_RESET;return 0; }
    v->scan_complete=true;v->scan_deferred=false;
    if (v->lost_clusters) v->ro_reasons|=FAT_RO_LOST;
    if (v->ro_reasons&~(FAT_RO_REQUEST|FAT_RO_DURABILITY|FAT_RO_DIRTY|FAT_RO_LOST|FAT_RO_IO_FLAG)) b->phase=BG_FREE;
    else if (v->ro_reasons&(FAT_RO_DIRTY|FAT_RO_LOST|FAT_RO_IO_FLAG)) { b->copy=0;b->phase=BG_DIRTY; }
    else b->phase=BG_FREE;
    return 0;
}
static int background_last(struct fat_volume *v,struct fat_background *b) {
    if (!valid(v,b->cluster)) return corrupt(v,"reserved_tail",b->cluster);
    uint32_t a,other;int e=background_pair(v,b->cluster,&a,&other);if (e) return e;
    if (b->needed && ++b->length<b->needed) {
        if (!valid(v,a)) return corrupt(v,"short_chain",b->cluster);
        b->cluster=a;return 0;
    }
    if (!b->original_last && b->needed) {
        b->original_last=b->cluster;b->original_a=a;b->original_b=other;
        if (b->log<3 && b->file.size<BOOTLOG_LIMIT) {
            b->pos=(b->file.size ? b->file.size-1 : 0)&~511u;b->phase=BG_LOG;return 0;
        }
    } else if (!b->needed && b->log<3 && !b->original_a) {
        b->original_a=a;b->original_b=other;b->pos=0;b->phase=BG_LOG;return 0;
    }
    b->publish=b->file.size!=b->published || !b->needed || !eoc(v,a) || a!=other;
    b->phase=b->publish ? BG_NORMALIZE : BG_TREE;return 0;
}
static void background_log_done(struct fat_background *b) {
    b->cluster=b->file.first;b->length=0;b->phase=BG_LAST;b->log=3;
}
static int background_log(struct fat_volume *v,struct fat_background *b) {
    uint8_t sector[512];uint32_t cb=(uint32_t)v->spc*512;
    int e=census_read(v,cluster_sector(v,b->cluster)+(b->pos%cb)/512,1,sector);if (e) return e;
    unsigned length=0;
    while (length<512 && sector[length]) {
        uint8_t ch=sector[length];
        if ((ch<32 && ch!='\t' && ch!='\r' && ch!='\n') || ch==127) { background_log_done(b);return 0; }
        length++;
    }
    for (unsigned i=length;i<512;i++) if (sector[i]) { background_log_done(b);return 0; }
    if (length && b->pos+length>b->file.size) b->file.size=b->pos+length;
    b->needed=b->file.size/cb+(b->file.size%cb!=0);
    b->pos+=512;
    if (b->pos>=BOOTLOG_LIMIT) background_log_done(b);
    else if (!(b->pos%cb)) b->phase=BG_LOG_LINK;
    return 0;
}
/* Reclamation also streams contiguous mirror windows. Process clean sectors
 * together, but retire at most one changed sector pair/barrier in a turn.
 * The private window survives only while this read-only volume owns repair. */
static int background_reclaim(struct fat_volume *v,struct fat_background *b,unsigned budget) {
    uint8_t *runs=v->census->runs;int e=0;
    if (!b->reclaim_loaded) {
        b->reclaim_first=b->check/128;
        b->reclaim_count=(b->scan.end+127)/128-b->reclaim_first;
        if (b->reclaim_count>budget) b->reclaim_count=budget;
        if ((e=census_read(v,v->reserved+b->reclaim_first,b->reclaim_count,runs))) return e;
        if (v->fats==2) {
            if ((e=census_read(v,v->reserved+(uint64_t)v->fat_sectors+b->reclaim_first,b->reclaim_count,runs+64u*512u))) return e;
        } else memcpy(runs+64u*512u,runs,b->reclaim_count*512u);
        b->reclaim_loaded=true;
    }
    uint32_t window_end=(b->reclaim_first+b->reclaim_count)*128;
    if (window_end>b->scan.end) window_end=b->scan.end;
    for (unsigned work=0;work<budget && b->check<window_end;work++) {
        uint32_t first=b->check/128,end=(first+1)*128;if (end>window_end) end=window_end;
        uint8_t *a_bytes=runs+(first-b->reclaim_first)*512u,*b_bytes=a_bytes+64u*512u;
        bool da=false,db=false;
        for (;b->check<end;b->check++) {
            uint32_t c=b->check,off=(c%128)*4;
            uint32_t a=fs_rd32(a_bytes+off)&0x0fffffffu,other=fs_rd32(b_bytes+off)&0x0fffffffu;
            uint32_t n=repair_value(v,&b->scan,c,a,other);
            if (a==n && other==n) continue;
            if (!scan_owned(v,&b->scan,c,false) && !n) {
                v->repaired_lost++;v->free_clusters++;if (c<v->next_free) v->next_free=c;
            }
            if (a!=other) v->repaired_copies++;
            if (a!=n) { fs_wr32(a_bytes+off,(fs_rd32(a_bytes+off)&0xf0000000u)|n);da=true; }
            if (other!=n) { fs_wr32(b_bytes+off,(fs_rd32(b_bytes+off)&0xf0000000u)|n);db=true; }
        }
        fs_service();
        if (da || db) {
            if ((e=publication_stage(v,FAT_P_RECLAIM))) return e;
            if (da && (e=writesec(v,v->reserved+first,a_bytes))) return e;
            if (db && v->fats==2 && (e=writesec(v,v->reserved+v->fat_sectors+first,b_bytes))) return e;
            if ((e=barrier(v))) return e;
            b->loaded=UINT32_MAX;break;
        }
    }
    if (b->check==window_end) b->reclaim_loaded=false;
    if (b->check==b->scan.end) {
        if (b->scan.end<v->scan_extent) { b->scan.begin=b->scan.end;b->clear=0;b->phase=BG_RESET; }
        else b->phase=BG_HINTS;
    }
    return 0;
}
static int background_step(struct fat_volume *v,unsigned budget) {
    struct fat_background *b=v->census->background;int e=0;
    b->window_budget=budget;
    switch (b->phase) {
    case BG_ALLOC:
        if (b->scan.page_count<b->wanted) {
            void *page=fs_normal_page_alloc();
            if (page) { b->scan.pages[b->scan.page_count++]=page;return 0; }
            if (!b->scan.page_count) {
                v->scan_available_bytes=v->cache->workspace_pages*4096;
                if (!v->scan_available_bytes || (e=cache_workspace_begin(v->cache,v->scan_available_bytes))) return e ? e : -FS_ENOMEM;
                b->scan.workspace=true;
            }
        }
        if (!b->scan.workspace) v->scan_available_bytes=b->scan.page_count*4096;
        b->phase=BG_RESET;return 0;
    case BG_RESET: {
        uint32_t count=v->scan_available_bytes*8;
        b->scan.end=v->scan_extent-b->scan.begin<count ? v->scan_extent : b->scan.begin+count;
        unsigned pages=((b->scan.end-b->scan.begin+7)/8+4095)/4096;
        if (b->clear<pages) {
            void *page=b->scan.workspace ? v->cache->workspace[b->clear] : b->scan.pages[b->clear];
            memset(page,0,4096);b->clear++;return 0;
        }
        b->reclaim_loaded=false;
        memset(b->scan.log_eof,0,sizeof(b->scan.log_eof));v->scan_passes++;background_tree(v,b);return 0;
    }
    case BG_TREE: e=background_next(v,b);break;
    case BG_CHAIN:
    case BG_LAST: {
        /* One contiguous mirrored window per turn, then consume its cached
         * links together. Pacing is per window, never per cluster. CPU work
         * is bounded too, even for a chain that revisits the same window. */
        enum background_phase phase=b->phase;
        for (unsigned work=0;work<budget*128u;work++) {
            e=phase==BG_CHAIN ? background_chain(v,b) : background_last(v,b);
            if (e || b->phase!=phase) break;
            if (!(work%128)) fs_service();
            uint32_t sector=b->cluster/128;
            if (sector<b->loaded || sector-b->loaded>=b->loaded_count) break;
        }
        break;
    }
    case BG_CHECK: e=background_check(v,b,budget);break;
    case BG_DIRTY:
        if (!blkdev_durable(v->dev)) { b->phase=BG_FREE;break; }
        e=set_clean_copy(v,b->copy++,false);
        if (!e && b->copy==v->fats) { b->repair=true;background_tree(v,b); }
        break;
    case BG_LOG: e=background_log(v,b);break;
    case BG_LOG_LINK: {
        uint32_t a,other;e=background_pair(v,b->cluster,&a,&other);
        if (!e && eoc(v,a)) background_log_done(b);
        else if (!e && valid(v,a)) { b->cluster=a;b->phase=BG_LOG; }
        else if (!e) e=corrupt(v,"log_recovery_chain",a);
        break;
    }
    case BG_NORMALIZE:
        if (b->file.size>b->published && b->original_last && b->original_a!=b->original_b) {
            e=publication_stage(v,FAT_P_LINK);if (!e) e=set_cluster(v,b->original_last,b->original_a);if (!e) e=barrier(v);
        }
        b->loaded=UINT32_MAX;b->phase=BG_PUBLISH;break;
    case BG_PUBLISH: {
        uint8_t raw[512];e=census_read(v,b->entry_sector,1,raw);
        if (!e) {
            struct fat_entry previous=b->file;previous.size=b->published;
            if (!b->needed) b->file.first=0;
            b->file.chain_generation=chain_stamp(v);b->file.write_cursor=(struct fat_write_cursor){0};
            uint8_t tenths;fs_timestamp(&b->file.times.write_date,&b->file.times.write_time,&tenths);b->file.attr|=FAT_ATTR_ARCHIVE;
            encode_entry(v,raw+b->entry_slot*32,&b->file);
            e=publication_stage(v,FAT_P_DIRECTORY);if (!e) e=writesec(v,b->entry_sector,raw);if (!e) e=barrier(v);
            if (!e) identity_changed(v,&previous,&b->file,FAT_ID_REPAIR);
        }
        b->directory_loaded=UINT32_MAX;b->phase=BG_DETACH;break;
    }
    case BG_DETACH:
        if (b->needed) { e=publication_stage(v,FAT_P_LINK);if (!e) e=set_cluster(v,b->cluster,mask(v));if (!e) e=barrier(v); }
        if (b->original_a!=b->original_b) v->repaired_copies++;
        if (!e && b->log_file) {
            v->repaired_logs++;
            if (klog) klog("[storage] log_repair file=%s action=%s recovered_bytes=%u size=%u",b->file.alias,
                b->file.size>b->published ? "extended" : "finalized",b->file.size-b->published,b->file.size);
        }
        b->loaded=UINT32_MAX;b->phase=BG_TREE;break;
    case BG_RECLAIM: e=background_reclaim(v,b,budget);break;
    case BG_HINTS:
        e=hints(v);b->copy=0;b->phase=BG_CLEAN;break;
    case BG_CLEAN:
        e=set_clean_copy(v,b->copy++,true);
        if (!e && b->copy==v->fats) {
            v->lost_clusters=0;v->ro_reasons&=~(FAT_RO_DIRTY|FAT_RO_LOST|FAT_RO_IO_FLAG);
            v->dirty_recovered=true;b->phase=BG_FREE;
        }
        break;
    case BG_FREE:
        if (b->scan.page_count) { fs_page_free(b->scan.pages[--b->scan.page_count]);return 0; }
        v->mount_pending=v->scan_deferred=false;fat_census_end(v);return 1;
    }
    if (e) { v->readonly=true;v->scan_complete=false;return e; }
    return 0;
}
