/* Resumable fixed-volume integrity/recovery. Included only by fat.c.
 * Every turn performs one bounded phase; the public volume remains read-only
 * until every ownership pass and every ordered recovery barrier completes.
 * SPDX-License-Identifier: GPL-2.0-only */
enum background_phase {
    BG_ALLOC, BG_RESET, BG_TREE, BG_CHAIN, BG_CHECK, BG_DIRTY,
    BG_LAST, BG_LOG, BG_LOG_LINK, BG_NORMALIZE, BG_PUBLISH, BG_DETACH,
    BG_RECLAIM, BG_HINTS, BG_CLEAN, BG_FREE,
    BG_GROW_HEADER, BG_GROW_FAT, BG_GROW_DATA, BG_GROW_LINK, BG_GROW_CLEAR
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
    unsigned loaded_count, directory_count, window_budget;
    uint32_t name_start;
    unsigned name_total, name_expected;
    uint8_t name_sum;
    bool name_run; /* fx-fatrace: the slot before this one is a long-name slot */
    uint16_t name[260];
    uint32_t published, original_last, original_a, original_b, pos, log_zeros;
    uint32_t reclaim_first, reclaim_count;
    uint32_t growth_a, growth_b, growth_target, growth_sector;
    uint32_t growth_tail, growth_probe, growth_probe_a, growth_probe_b, growth_next, growth_steps;
    uint32_t free_count, first_free;
    bool reclaim_loaded;
    bool repair, reclaim, root, directory, log_file, publish, turn_io, needs_repair;
    uint8_t directory_bytes[128u*512u];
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
    v->unproved_tails=false;
    v->scan_needed_bytes=(v->scan_extent+7)/8;
    b->wanted=(v->scan_needed_bytes+4095)/4096;if (b->wanted>SCAN_PAGES) b->wanted=SCAN_PAGES;
    v->log_directory=UINT32_MAX;v->census->background=b;return 0;
}
static int background_pair(struct fat_volume *v,uint32_t c,uint32_t *a,uint32_t *other) {
    struct fat_background *b=v->census->background;
    uint32_t sec=c/128;
    uint8_t *runs=v->census->runs;
    if (b->loaded==UINT32_MAX || sec<b->loaded || sec-b->loaded>=b->loaded_count) {
        if (b->turn_io) return 1; /* yield before a second cold window */
        unsigned first=sec/b->window_budget*b->window_budget;
        unsigned count=v->fat_sectors-first;if (count>b->window_budget) count=b->window_budget;
        int e=census_read(v,v->reserved+(uint64_t)v->active_fat*v->fat_sectors+first,count,runs);
        if (e) return e;
        if (v->fats==2 && !(v->ro_reasons&FAT_RO_ACTIVE_ONLY)) {
            if ((e=census_read(v,v->reserved+(uint64_t)v->fat_sectors+first,count,runs+64u*512u))) return e;
        } else memcpy(runs+64u*512u,runs,count*512u);
        b->loaded=first;b->loaded_count=count;
        b->turn_io=true;
    }
    unsigned off=(sec-b->loaded)*512+(c%128)*4;
    *a=fs_rd32(runs+off)&0x0fffffffu;
    *other=fs_rd32(runs+64u*512u+off)&0x0fffffffu;return 0;
}
static void background_tree(struct fat_volume *v,struct fat_background *b) {
    b->depth=1;b->stack[0]=(struct background_dir){.dir=v->root,.cluster=v->root};
    b->directory_loaded=b->loaded=UINT32_MAX;b->phase=BG_TREE;
    b->name_total=b->name_expected=0;b->name_run=false;
    b->root=b->directory=true;b->cluster=b->anchor=v->root;
    b->length=b->distance=b->needed=0;b->power=1;b->phase=BG_CHAIN;
}
/* Read ahead only through consecutive clusters whose links are already in
 * the validated mirrored FAT window. No speculative data from another file,
 * no extra FAT I/O, and no more than the caller's directory-sector budget. */
static unsigned background_directory_run(struct fat_volume *v,struct fat_background *b,
                                          uint32_t cluster,unsigned offset) {
    unsigned count=v->spc-offset;
    unsigned limit=2u*b->window_budget; /* same total sectors as two FAT copies */
    while (count<limit) {
        uint32_t sector=cluster/128;
        if (b->loaded==UINT32_MAX || sector<b->loaded || sector-b->loaded>=b->loaded_count) break;
        unsigned at=(sector-b->loaded)*512+(cluster%128)*4;
        const uint8_t *runs=v->census->runs;
        uint32_t a=fs_rd32(runs+at)&0x0fffffffu;
        uint32_t other=fs_rd32(runs+64u*512u+at)&0x0fffffffu;
        if (a!=other || a!=cluster+1 || !valid(v,a)) break;
        cluster=a;count+=v->spc;
    }
    return count>limit ? limit : count;
}
/* fx-fatrace: long-name slots that end at a free slot, a label, another
 * long name or the directory's end own nothing (next_entry in fat.c): an
 * observation, never an error, under strict names too. */
static int background_name_end(struct fat_volume *v,struct fat_background *b) {
    if (b->name_total) v->lfn_orphans++;
    b->name_expected=b->name_total=0;b->name_run=false;return 0;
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
        if (eoc(v,a)) { if ((e=background_name_end(v,b))) return e;b->depth--;return 0; }
        if (!valid(v,a)) return corrupt(v,"chain_link",a);
        d->cluster=a;d->ci++;return 0;
    }
    uint32_t sec=cluster_sector(v,d->cluster)+(d->cursor/16)%v->spc;
    if (b->directory_loaded==UINT32_MAX || sec<b->directory_loaded || sec-b->directory_loaded>=b->directory_count) {
        if (b->turn_io) return 1;
        unsigned count=background_directory_run(v,b,d->cluster,(d->cursor/16)%v->spc);
        int e=census_read(v,sec,count,b->directory_bytes);if (e) return e;
        b->directory_loaded=sec;b->directory_count=count;b->turn_io=true;
    }
    const uint8_t *raw=b->directory_bytes+(sec-b->directory_loaded)*512+(d->cursor%16)*32;
    uint32_t index=d->cursor++;
    if (!raw[0]) { int e=background_name_end(v,b);if (e) return e;b->depth--;return 0; }
    if (raw[0]==0xe5 || (raw[11]!=15 && (raw[11]&FAT_ATTR_VOLUME))) return background_name_end(v,b);
    if (raw[11]==15) {
        unsigned ord=raw[0]&31;
        if (raw[0]&64) {
            int e=background_name_end(v,b);if (e) return e;
            b->name_total=b->name_expected=ord;b->name_sum=raw[13];b->name_start=index;
            memset(b->name,0xff,sizeof(b->name));
        }
        b->name_run=true;
        if (!ord || ord>20 || ord!=b->name_expected || raw[0]&(0x80|0x20) ||
            raw[12] || fs_rd16(raw+26) || raw[13]!=b->name_sum) {
            v->lfn_invalid++; /* decided by the slot that ends the run */
            b->name_expected=b->name_total=0;return 0;
        }
        for (unsigned k=0;k<13;k++) b->name[(ord-1)*13+k]=fs_rd16(raw+lfn_offsets[k]);
        b->name_expected--;return 0;
    }
    memset(&b->file,0,sizeof(b->file));
    int e=alias_decode(raw,b->file.alias);if (e) return corrupt(v,"directory_alias",d->dir);
    memcpy(b->file.name,b->file.alias,strlen(b->file.alias)+1);
    b->file.lfn_index=index;
    if (b->name_total && !b->name_expected && b->name_sum==checksum(raw)) {
        unsigned n=0;while (n<b->name_total*13 && b->name[n] && b->name[n]!=0xffff) n++;
        bool ok=n>0 && n<=255;
        if (n<b->name_total*13) {
            if (b->name[n]!=0) ok=false;
            for (unsigned k=n+1;k<b->name_total*13;k++) if (b->name[k]!=0xffff) ok=false;
        }
        if (ok && !path_from_ucs2(b->name,n,b->file.name,sizeof(b->file.name)) &&
            !path_validate_name(b->file.name,b->name,&n)) {
            b->file.lfn_index=b->name_start;b->file.lfn_count=(uint8_t)b->name_total;
        } else {
            v->lfn_invalid++;if (v->strict_names) return -FS_EILSEQ;
            memcpy(b->file.name,b->file.alias,strlen(b->file.alias)+1);
        }
    } else if (b->name_run) {
        /* Damaged long-name slots right before this entry. */
        if (b->name_total) { if (b->name_expected) v->lfn_orphans++;else v->lfn_bad_checksum++; }
        if (v->strict_names) return -FS_EILSEQ;
    }
    b->name_total=b->name_expected=0;b->name_run=false;
    if (path_equal(b->file.alias,".") || path_equal(b->file.alias,"..")) return 0;
    decode_entry(v,raw,&b->file);b->file.parent=d->dir;b->file.index=index;
    if (b->file.attr&0xc0) return corrupt(v,"directory_attributes",b->file.first);
    b->directory=(b->file.attr&FAT_ATTR_DIR)!=0;b->root=false;
    b->entry_sector=sec;b->entry_slot=index%16;
    if (!b->file.first) return b->directory || b->file.size ? corrupt(v,"missing_chain",0) : 0;
    b->cluster=b->anchor=b->file.first;b->length=b->distance=0;b->power=1;
    uint32_t cb=(uint32_t)v->spc*512;
    b->needed=b->file.size/cb+(b->file.size%cb!=0);
    b->log=3;b->log_file=false;b->log_zeros=0;
    if (d->kind==2) {
        const char *names[]={"BOOT.LOG","BOOT1.LOG","BOOT2.LOG"};
        for (unsigned i=0;i<3;i++) if (path_equal(b->file.alias,names[i])) { b->log=i;b->log_file=true; }
    }
    if (b->log_file) b->needs_repair=true; /* recover unpublished log bytes */
    if (!b->repair || b->directory) b->phase=BG_CHAIN;
    else {
        b->published=b->file.size;b->publish=false;b->phase=BG_LAST;
        b->original_last=0;b->original_a=b->original_b=0;
    }
    return 0;
}
static int background_chain_advance(struct fat_volume *v,struct fat_background *b,uint32_t a,uint32_t other) {
    uint32_t c=b->cluster;
    b->phase=BG_CHAIN;
    if (!b->repair && scan_owned(v,&b->scan,c,true)) return corrupt(v,"chain_owner",c);
    b->length++;
    if (c>=b->scan.begin && c<b->scan.end && a!=other) {
        if (!b->directory && b->length==b->needed && eof_detach(v,c,a,other)) {
            v->ro_reasons|=FAT_RO_DIRTY;
            if (!b->log_file) v->unproved_tails=true;
        }
        else v->ro_reasons|=FAT_RO_COPIES;
    }
    if (!b->directory && b->length==b->needed && b->log<3) b->scan.log_eof[b->log]=c;
    if (eoc(v,a)) {
        if (!b->directory && b->length<b->needed) return corrupt(v,"short_chain",c);
        if (!b->directory && b->length>b->needed) { v->ro_reasons|=FAT_RO_DIRTY;b->needs_repair=true; }
        b->phase=BG_TREE;
        if (b->directory && !b->root) {
            if (b->depth==SCAN_DEPTH) return corrupt(v,"directory_depth_limit",c);
            unsigned parent=b->stack[b->depth-1].kind;
            /* Integrity runs before views bind; native logs have one extra
             * physical ancestor. Keep the recognition in this bounded walk. */
            unsigned kind=b->depth==1 && path_equal(b->file.alias,"CIUKIOS") ? 3 :
                (b->depth==1 || parent==3) && path_equal(b->file.alias,"SYSTEM") ? 1 :
                parent==1 && path_equal(b->file.alias,"LOGS") ? 2 : 0;
            if (kind==2) v->log_directory=b->file.first;
            b->stack[b->depth++]=(struct background_dir){.dir=b->file.first,.cluster=b->file.first,.kind=kind};
        }
        b->root=false;return 0;
    }
    if (!valid(v,a)) return corrupt(v,"chain_link",c);
    if (!b->directory && !b->log_file && b->length==b->needed) {
        v->unproved_tails=true;
        v->ro_reasons|=FAT_RO_DIRTY;b->phase=BG_TREE;return 0;
    }
    if (a==b->anchor) return corrupt(v,"chain_link",c);
    if (++b->distance==b->power) { b->anchor=a;b->distance=0;b->power*=2; }
    b->cluster=a;return 0;
}
static int background_chain(struct fat_volume *v,struct fat_background *b) {
    uint32_t c=b->cluster,a,other;
    if (!valid(v,c) || b->length>=v->clusters) return corrupt(v,"chain_owner",c);
    /* Match scan_chain: directories and boot logs prove their full chains;
     * ordinary files claim only their published prefix. Repair walks every
     * directory chain too, even if a 00 slot hides its interrupted growth. */
    if (!b->directory && !b->log_file && !b->needed) {
        v->unproved_tails=true;
        v->ro_reasons|=FAT_RO_DIRTY;b->phase=BG_TREE;return 0;
    }
    int e=background_pair(v,c,&a,&other);if (e) return e;
    if (b->directory && a!=other) {
        uint32_t dir=b->root ? v->root : b->file.first;
        uint32_t target=dir_growth_target(v,dir,c,a,other);
        if (target) {
            b->needs_repair=true;
            b->growth_a=a;b->growth_b=other;b->growth_target=target;
            b->growth_tail=c;b->growth_probe=target;
            b->growth_probe_a=a;b->growth_probe_b=other;b->growth_steps=0;
            b->phase=BG_GROW_HEADER;return 0;
        }
    }
    return background_chain_advance(v,b,a,other);
}
/* Validation and repair use separate bounded turns: one header, one FAT
 * window, then at most the usual two-window budget of zero data per turn.
 * No intent write precedes the complete volume ownership proof. */
static int background_growth(struct fat_volume *v,struct fat_background *b,unsigned budget) {
    int e=0;bool valid_intent=true;
    uint32_t target=b->growth_probe;
    switch (b->phase) {
    case BG_GROW_HEADER: {
        uint8_t record[512];e=census_read(v,cluster_sector(v,target),1,record);if (e) return e;
        valid_intent=dir_growth_header(v,b->root ? v->root : b->file.first,b->growth_tail,
                                      b->growth_probe_a,b->growth_probe_b,target,record);
        b->phase=BG_GROW_FAT;break;
    }
    case BG_GROW_FAT: {
        uint32_t a,other;e=background_pair(v,target,&a,&other);if (e) return e;
        b->growth_next=0;
        if (a!=mask(v) || other!=mask(v)) {
            b->growth_next=dir_growth_target(v,b->root ? v->root : b->file.first,target,a,other);
            valid_intent=b->growth_next!=0;
        }
        b->growth_probe_a=a;b->growth_probe_b=other;
        b->growth_sector=1;b->phase=BG_GROW_DATA;break;
    }
    case BG_GROW_DATA: {
        unsigned count=v->spc-b->growth_sector;if (count>2*budget) count=2*budget;
        if (count) {
            e=census_read(v,cluster_sector(v,target)+b->growth_sector,count,b->directory_bytes);if (e) return e;
            b->directory_loaded=UINT32_MAX;
            for (unsigned i=0;i<count*512;i++) if (b->directory_bytes[i]) { valid_intent=false;break; }
            b->growth_sector+=count;
        }
        if (b->growth_sector==v->spc && valid_intent) {
            if (b->growth_next) {
                if (++b->growth_steps>=v->clusters) { valid_intent=false;break; }
                b->growth_tail=target;b->growth_probe=b->growth_next;b->phase=BG_GROW_HEADER;
            } else if (b->repair) b->phase=BG_GROW_LINK;
            else { v->ro_reasons|=FAT_RO_DIRTY;return background_chain_advance(v,b,b->growth_target,b->growth_target); }
        }
        break;
    }
    case BG_GROW_LINK:
        e=publication_stage(v,FAT_P_LINK);if (!e) e=set_cluster(v,b->cluster,b->growth_target);if (!e) e=barrier(v);
        if (!e) { v->repaired_copies++;b->loaded=UINT32_MAX;b->phase=BG_GROW_CLEAR; }
        break;
    case BG_GROW_CLEAR: {
        uint8_t zero[512]={0};e=publication_stage(v,FAT_P_DATA);
        if (!e) e=writesec(v,cluster_sector(v,b->growth_target),zero);if (!e) e=barrier(v);
        if (!e) { b->directory_loaded=UINT32_MAX;return background_chain_advance(v,b,b->growth_target,b->growth_target); }
        break;
    }
    default: return -FS_EINVAL;
    }
    if (!valid_intent) {
        v->ro_reasons|=FAT_RO_COPIES;
        if (b->repair) { fat_revoke_write(v,"fat_copies",b->cluster);return -FS_EUCLEAN; }
        return background_chain_advance(v,b,b->growth_a,b->growth_b);
    }
    return e;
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
        if (v->census->ownership_first && !a && !other) {
            b->free_count++;if (!b->first_free) b->first_free=c;
        }
        if (!scan_owned(v,&b->scan,c,false) && (a || a!=other) && (a!=mask(v)-8 || a!=other)) v->lost_clusters++;
        if (!(c&127)) fs_service();
    }
    if (b->check<b->scan.end) return 0;
    if (b->scan.end<v->scan_extent) { b->scan.begin=b->scan.end;b->clear=0;b->phase=BG_RESET;return 0; }
    v->scan_complete=true;v->scan_deferred=false;
    if (v->census->ownership_first) {
        v->free_clusters=b->free_count;v->free_unknown=false;
        v->next_free=b->first_free ? b->first_free : 2;
    }
    if (v->lost_clusters) v->ro_reasons|=FAT_RO_LOST;
    if (v->skip_recovery || v->ro_reasons&~(FAT_RO_REQUEST|FAT_RO_DURABILITY|FAT_RO_DIRTY|FAT_RO_LOST|FAT_RO_IO_FLAG)) b->phase=BG_FREE;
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
    /* Match recover_log_size: the largest legitimate zero gap separates
     * the protected prefix from the runtime ring. Reading a whole empty
     * 2.75 MiB reservation one sector per turn delays boot needlessly. */
    b->log_zeros=length ? 0 : b->log_zeros+512;
    if (b->pos>=BOOTLOG_LIMIT || b->log_zeros>BOOTLOG_PROTECTED+BOOTLOG_BATCH) background_log_done(b);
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
    b->window_budget=budget;b->turn_io=false;
    switch (b->phase) {
    case BG_ALLOC:
        if (b->scan.page_count<b->wanted) {
            void *page=fs_normal_page_alloc();
            if (page) { b->scan.pages[b->scan.page_count++]=page;return 0; }
            if (!b->scan.page_count) {
                v->scan_available_bytes=v->cache->workspace_pages*4096;
                if (!v->scan_available_bytes) return -FS_ENOMEM;
                e=cache_workspace_begin(v->cache,v->scan_available_bytes);
                if (e==-FS_EBUSY) return 0; /* another census owns it across turns */
                if (e) return e;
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
    case BG_TREE:
    case BG_CHAIN:
    case BG_LAST: {
        /* Batch slots, empty files and cached chain links in the same turn.
         * One directory or mirrored FAT window may be read; the remaining
         * work is resident, with a CPU bound even for cyclic/dense trees. */
        for (unsigned work=0;work<budget*128u;work++) {
            e=b->phase==BG_TREE ? background_next(v,b) :
                b->phase==BG_CHAIN ? background_chain(v,b) : background_last(v,b);
            if (e==1) { e=0;break; } /* next cold window belongs to next turn */
            if (e || (b->phase!=BG_TREE && b->phase!=BG_CHAIN && b->phase!=BG_LAST)) break;
            if (!(work%128)) fs_service();
        }
        break;
    }
    case BG_CHECK: e=background_check(v,b,budget);break;
    case BG_GROW_HEADER:
    case BG_GROW_FAT:
    case BG_GROW_DATA:
    case BG_GROW_LINK:
    case BG_GROW_CLEAR: e=background_growth(v,b,budget);break;
    case BG_DIRTY:
        if (!blkdev_durable(v->dev)) { b->phase=BG_FREE;break; }
        e=set_clean_copy(v,b->copy++,false);
        if (!e && b->copy==v->fats) {
            /* A dirty flag alone needs no second ownership/reclamation
             * pass. Tails, log recovery and lost allocation retain the
             * existing ordered repair and reconstruction. */
            if (!v->lost_clusters && !v->unproved_tails && !b->needs_repair) b->phase=BG_HINTS;
            else { b->repair=true;background_tree(v,b); }
        }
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
unsigned fat_census_percent(const struct fat_volume *v) {
    const struct fat_census *c=v->census;
    if (!v->mount_pending) return v->scan_complete ? 100u : 0u;
    if (!c) return 0;
    const struct fat_background *b=c->background;
    if (!b) return c->ownership_first ? 0u : (unsigned)((uint64_t)(c->sectors-c->pending)*60/c->sectors);
    if (v->scan_complete) {
        if (b->phase==BG_FREE) return 99;
        if (b->reclaim) return 85u+(unsigned)((uint64_t)b->check*13/v->scan_extent);
        return 85;
    }
    uint32_t checked=b->phase==BG_CHECK ? b->check : b->scan.begin;
    return 5u+(unsigned)((uint64_t)checked*75/v->scan_extent);
}
