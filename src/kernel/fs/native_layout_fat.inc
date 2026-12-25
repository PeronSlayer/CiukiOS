/* Private FAT adapter, compiled once by fat.c; no copied FAT implementation.
 * SPDX-License-Identifier: GPL-2.0-only */
uint64_t fat_layout_base(const struct fat_volume *v) {
    if (!v || !v->dev) return UINT64_MAX;
    uint64_t base=v->start;const struct blkdev *d=v->dev;
    if (fat_layout_backing_device) {
        struct blkdev *backing=fat_layout_backing_device(v->dev);if (backing) d=backing;
    }
    for (unsigned depth=0;d->request_parent;depth++) {
        const struct blkdev *parent=d->request_parent;
        if (depth>=4 || d->media_generation!=parent->media_generation || parent->quarantined ||
            base>UINT64_MAX-d->request_offset) return UINT64_MAX;
        base+=d->request_offset;d=parent;
    }
    return base>=d->capacity || v->sectors>d->capacity-base ? UINT64_MAX : base;
}
void fat_layout_refresh(struct fat_volume *v) {
    cache_invalidate(v->cache,v->dev,false);
    if (v->prepare_cache) memset(v->prepare_cache->count,0,sizeof(v->prepare_cache->count));
    v->mutation_sequence++; /* all path/chain readers were drained */
}
int fat_layout_probe_step(struct fat_volume *v,unsigned budget) {
    if (v->layout_recovery) return -FS_EUCLEAN;
    if (v->layout_checked) return 1;
    if (!v->layout_depth && !v->layout_cluster && v->type==32) v->layout_cluster=v->root;
    static const char *const parts[]={"SYSTEM     ","UPDATE     ","NLAY       "};
    struct fat_prepare_cache *windows=v->prepare_cache;bool bounded=v->bounded_io;
    v->prepare_cache=0;v->bounded_io=true;v->layout_probe_pending=true;
    int e=0;unsigned used=0,calls=0;
    uint8_t one[512];uint8_t *b=v->census ? v->census->runs : one;
    unsigned capacity=v->census ? 64u : 1u;
    /* A large root must not pay one worker delay and one command per sector
     * before ScanDisk even starts. Borrow the census window for contiguous
     * directory sectors, bounded by both the sector and transport budgets.
     * Standalone probes retain their one-sector stack buffer. */
    while (used<budget && calls<3 && !v->layout_checked) {
        bool fixed=!v->layout_cluster && v->type!=32;
        uint32_t sector;unsigned count;
        if (fixed) {
            if (v->layout_sector>=v->root_entries/16) { v->layout_checked=true;break; }
            sector=v->root_sector+v->layout_sector;
            count=v->root_entries/16-v->layout_sector;
        } else {
            if (v->layout_sector>=v->spc) {
                uint32_t next;e=get_copy(v,v->active_fat,v->layout_cluster,&next);used++;calls++;
                if (e) break;
                if (eoc(v,next)) { v->layout_checked=true;break; }
                if (!valid(v,next) || ++v->layout_clusters>v->clusters) { e=-FS_EUCLEAN;break; }
                v->layout_cluster=next;v->layout_sector=0;
                continue;
            }
            sector=cluster_sector(v,v->layout_cluster)+v->layout_sector;
            count=v->spc-v->layout_sector;
        }
        if (count>capacity) count=capacity;
        if (count>budget-used) count=budget-used;
        e=count==1 ? readsec(v,sector,b) : census_read(v,sector,count,b);
        used+=count;calls++;if (e) break;v->layout_sector+=count;
        for (unsigned i=0;i<count*16u;i++) {
            const uint8_t *entry=b+i*32;
            if (!entry[0]) { v->layout_checked=true;break; }
            if (entry[0]==0xe5 || entry[11]==15 || memcmp(entry,parts[v->layout_depth],11)) continue;
            uint32_t c=fs_rd16(entry+26)|(v->type==32 ? (uint32_t)fs_rd16(entry+20)<<16 : 0);
            if (!(entry[11]&FAT_ATTR_DIR)) {
                /* Ordinary foreign disks may have files named System/Update.
                 * A non-directory NLAY itself remains recovery evidence. */
                if (v->layout_depth<2) v->layout_checked=true;else e=-FS_EUCLEAN;
                break;
            }
            if (!valid(v,c)) { e=-FS_EUCLEAN;break; }
            if (v->layout_depth==2) {
                e=native_layout_mount_recover ? native_layout_mount_recover(v,c) : -FS_EUCLEAN;
                if (!e) v->layout_checked=true;
            } else {
                v->layout_depth++;v->layout_cluster=c;v->layout_sector=v->layout_clusters=0;
            }
            break;
        }
        if (e) break;
    }
    v->prepare_cache=windows;v->bounded_io=bounded;
    if (windows) memset(windows->count,0,sizeof(windows->count));
    v->layout_probe_pending=!v->layout_checked;
    if (e) { v->layout_recovery=true;fat_revoke_write(v,"native_layout_recovery",0); }
    return e ? e : v->layout_checked ? 1 : 0;
}
int fat_layout_probe(struct fat_volume *v) {
    int e;do { e=fat_layout_probe_step(v,3); } while (!e);
    return e<0 ? e : defrag_namespace_ready(v);
}
int fat_layout_file_sector(struct fat_volume *v,const struct fat_entry *file,uint32_t offset,uint64_t *lba) {
    if (!v || !file || !lba || offset%512 || offset>=file->size || file->attr&FAT_ATTR_DIR) return -FS_EINVAL;
    uint32_t c;int e=chain_at(v,file->first,offset/(512u*v->spc),&c);if (e) return e;
    uint64_t base=fat_layout_base(v);if (base==UINT64_MAX) return -FS_EIO;
    *lba=base+cluster_sector(v,c)+(offset/512)%v->spc;return 0;
}
/* The file's chain as runs of consecutive sectors, walked once: count them
 * with out==0, then fill. Chains were proved by fat_layout_files_check. */
int fat_layout_file_extents(struct fat_volume *v,const struct fat_entry *file,struct nl_extent *out,unsigned capacity,unsigned *count) {
    uint64_t base=fat_layout_base(v),end=0;if (base==UINT64_MAX) return -FS_EIO;
    uint32_t clusters=(file->size-1)/(512u*v->spc)+1,c=file->first;unsigned used=0;
    for (uint32_t at=0;at<clusters;at++) {
        if (!valid(v,c)) return -FS_EUCLEAN;
        uint64_t lba=base+cluster_sector(v,c);
        if (used && lba==end) { if (out) out[used-1].count+=v->spc; }
        else {
            if (out) { if (used==capacity) return -FS_ENOSPC;out[used]=(struct nl_extent){lba,at*v->spc,v->spc}; }
            used++;
        }
        end=lba+v->spc;
        uint32_t next;int e=get_copy(v,0,c,&next);if (e) return e;
        c=next;
    }
    *count=used;return 0;
}
int fat_layout_files_check(struct fat_volume *v,const struct fat_entry files[8]) {
    if (v->type!=32) return -FS_EOPNOTSUPP;
    uint32_t last[8];
    for (unsigned i=0;i<8;i++) {
        uint8_t b[32];int e=dir_read(v,files[i].parent,files[i].index,b);if (e) return e;
        uint32_t first=fs_rd16(b+26)|(uint32_t)fs_rd16(b+20)<<16;
        if (!b[0] || b[0]==0xe5 || b[11]!=files[i].attr || first!=files[i].first ||
            fs_rd32(b+28)!=files[i].size) return -FS_EUCLEAN;
        uint32_t count=(files[i].size-1)/(512u*v->spc)+1,c=first;
        if (count>v->clusters) return -FS_EUCLEAN;
        for (uint32_t at=0;at<count;at++) {
            if (!valid(v,c)) return -FS_EUCLEAN;
            uint32_t next;if ((e=get_copy(v,0,c,&next))) return e;
            for (unsigned f=1;f<v->fats;f++) {
                uint32_t other;if ((e=get_copy(v,f,c,&other))) return e;
                if (other!=next) return -FS_EUCLEAN;
            }
            if (at==count-1) { if (!eoc(v,next)) return -FS_EUCLEAN;last[i]=c; }
            else if (!valid(v,next)) return -FS_EUCLEAN;
            c=next;
        }
        /* A singly-linked acyclic FAT chain can intersect another only by
         * sharing its suffix; distinct final clusters prove disjointness. */
        for (unsigned j=0;j<i;j++) if (last[i]==last[j]) return -FS_EUCLEAN;
    }
    return 0;
}
static uint64_t layout_u64(const uint8_t *p) { return fs_rd32(p)|(uint64_t)fs_rd32(p+4)<<32; }
static uint8_t *layout_patch(struct fat_volume *v,uint8_t *out,uint32_t sector,unsigned role,int *error) {
    uint64_t base=fat_layout_base(v);if (base==UINT64_MAX) { *error=-FS_EIO;return 0; }
    unsigned count=fs_rd32(out+76);
    for (unsigned i=0;i<count;i++) {
        uint8_t *p=out+512+i*1120;
        if (layout_u64(p)==base+sector) {
            if (fs_rd32(p+8)!=role) { *error=-FS_EUCLEAN;return 0; }
            return p;
        }
    }
    if (count==56) { *error=-FS_ENOSPC;return 0; }
    uint8_t *p=out+512+count*1120;memset(p,0,1120);
    uint64_t lba=base+sector;fs_wr32(p,(uint32_t)lba);fs_wr32(p+4,(uint32_t)(lba>>32));
    fs_wr32(p+8,role);fs_wr32(p+12,512);
    *error=readsec(v,sector,p+96);if (*error) return 0;
    memcpy(p+608,p+96,512);fs_wr32(out+76,count+1);return p;
}
static int layout_slot(struct fat_volume *v,uint8_t *out,uint32_t parent,uint32_t index,
                        const uint8_t entry[32],unsigned role) {
    uint32_t sector;int e=dir_sector(v,parent,index,&sector);if (e) return e;
    uint8_t *p=layout_patch(v,out,sector,role,&e);if (e) return e;
    unsigned off=(index%16)*32;memcpy(p+608+off,entry,32);
    /* Reserve the complete validated slot, even bytes that stay unchanged. */
    memset(p+16+off/8,255,4);return 0;
}
static int layout_free_slots(struct fat_volume *v,uint32_t parent,unsigned need,uint32_t *at) {
    unsigned run=0;uint8_t b[32];bool end=false;
    uint64_t limit=(uint64_t)v->clusters*v->spc*16;
    for (uint32_t i=0;i<limit && i<UINT32_MAX;i++) {
        int e=dir_read(v,parent,i,b);if (e) return e==-FS_ENOENT ? -FS_ENOSPC : e;
        if (!b[0]) end=true;
        if (end && b[0] && b[0]!=0xe5) return -FS_ENOSPC;
        /* Leave the end marker in place: only physically zero/deleted slots
         * with a following terminator can be exposed. No grow_directory. */
        if (!b[0] || b[0]==0xe5) {
            if (!run) *at=i;
            if (++run==need) {
                if (!b[0]) {
                    e=dir_read(v,parent,i+1,b);
                    if (e || b[0]) return -FS_ENOSPC;
                }
                return 0;
            }
        } else run=0;
    }
    return -FS_ENOSPC;
}
/* Long-name slots that name nothing (an ordinary create or delete cut
 * between its slots leaves them; Microsoft FAT specification, "Long Directory
 * Entries": a set is valid only directly before its short entry with a
 * matching checksum). The relocation reads both directories strictly, so they
 * are freed first, as ScanDisk does. Ordinary cached writes: commit follows. */
static int layout_orphan(struct fat_volume *v,uint32_t dir,uint32_t from,uint32_t to,unsigned *freed) {
    for (uint32_t i=from;i<=to;i++) {
        uint8_t b[32];int e=dir_read(v,dir,i,b);if (e) return e;
        if (!b[0] || b[0]==0xe5 || b[11]!=15) continue;
        b[0]=0xe5;if ((e=dir_write(v,dir,i,b))) return e;
        (*freed)++;
    }
    return 0;
}
int fat_layout_orphans(struct fat_volume *v,uint32_t dir,unsigned *freed) {
    int e=writable(v);if (e) return e;
    if (v->type!=32 || !valid(v,dir)) return -FS_EINVAL;
    uint32_t start=0,i=0;unsigned expected=0,total=0;uint8_t sum=0,b[32];*freed=0;
    uint64_t limit=(uint64_t)v->clusters*v->spc*16;
    for (;i<limit;i++) {
        e=dir_read(v,dir,i,b);if (e==-FS_ENOENT) break;if (e) return e;
        if (b[0] && b[0]!=0xe5 && b[11]==15) {
            unsigned ord=b[0]&31;
            if (b[0]&64) {
                if (total && (e=layout_orphan(v,dir,start,i-1,freed))) return e;
                total=expected=ord;sum=b[13];start=i;
            }
            if (!total || !ord || ord>20 || ord!=expected || b[0]&(0x80|0x20) || b[12] || fs_rd16(b+26) || b[13]!=sum) {
                if ((e=layout_orphan(v,dir,total ? start : i,i,freed))) return e;
                expected=total=0;continue;
            }
            expected--;continue;
        }
        bool owner=b[0] && b[0]!=0xe5 && !(b[11]&FAT_ATTR_VOLUME);
        if (total && !(owner && !expected && sum==checksum(b)) && (e=layout_orphan(v,dir,start,i-1,freed))) return e;
        expected=total=0;
        if (!b[0]) break;
    }
    if (total && i && (e=layout_orphan(v,dir,start,i-1,freed))) return e;
    return 0;
}
int fat_layout_relocation(struct fat_volume *v,const struct fat_entry *file,
                          uint32_t parent,const char *name,uint8_t *out) {
    if (!v || !file || !out || !name || v->type!=32 || !v->mounted ||
        v->transaction || v->transactions || !valid(v,parent) || file->parent==parent ||
        !valid(v,file->parent) || (file->first ? !valid(v,file->first) : (file->size || file->attr&FAT_ATTR_DIR)) ||
        file->lfn_count>20 || file->index-file->lfn_index!=file->lfn_count ||
        fs_rd32(out+76) || (file->name[0]=='.' && (!file->name[1] || (file->name[1]=='.' && !file->name[2])))) return -FS_EINVAL;
    uint16_t u[256];unsigned n;int e=path_validate_name(name,u,&n);if (e) return e;
    /* fx-fatrace: strict names for these walks only (lookup_policy,
     * make_alias_policy); the shared volume's strict_names is never
     * toggled, so no other reader or a policy bind can see or lose it. */
    struct fat_entry now,exists;
    e=lookup_policy(v,file->parent,file->name,&now,true);
    if (e) return e;
    if (now.first!=file->first || now.size!=file->size || now.index!=file->index || now.attr!=file->attr ||
        now.lfn_count!=file->lfn_count || now.lfn_index!=file->lfn_index) return -FS_EAGAIN;
    e=lookup_policy(v,parent,name,&exists,true);
    if (!e) return -FS_EEXIST;if (e!=-FS_ENOENT) return e;
    /* Prevent reparenting into self/descendants and reject stale parent links. */
    if (file->attr&FAT_ATTR_DIR) {
        uint32_t ancestor=parent;
        for (uint32_t steps=0;ancestor!=v->root;steps++) {
            if (ancestor==file->first || steps>=v->clusters) return -FS_EINVAL;
            uint8_t b[32];if ((e=dir_read(v,ancestor,1,b))) return e;
            if (memcmp(b,"..         ",11) || b[11]!=FAT_ATTR_DIR) return -FS_EUCLEAN;
            ancestor=fs_rd16(b+26)|(uint32_t)fs_rd16(b+20)<<16;
            if (!ancestor) ancestor=v->root;
            if (!valid(v,ancestor)) return -FS_EUCLEAN;
        }
    }
    uint8_t alias[11];e=make_alias_policy(v,parent,u,n,alias,0,0,0,true);
    if (e) return e;
    struct fat_entry dest=now;dest.parent=parent;dest.lfn_count=name_lfn_count(name,u,n,alias);
    if ((e=layout_free_slots(v,parent,dest.lfn_count+1,&dest.lfn_index))) return e;
    dest.index=dest.lfn_index+dest.lfn_count;
    for (unsigned j=0;j<=now.lfn_count;j++) {
        uint8_t b[32];if ((e=dir_read(v,now.parent,now.lfn_index+j,b))) return e;
        b[0]=0xe5;if ((e=layout_slot(v,out,now.parent,now.lfn_index+j,b,1))) return e;
    }
    uint8_t sum=checksum(alias);
    for (unsigned j=0;j<dest.lfn_count;j++) {
        uint8_t b[32]={0};unsigned ord=dest.lfn_count-j;
        b[0]=(uint8_t)(ord|(j==0 ? 64 : 0));b[11]=15;b[13]=sum;
        for (unsigned k=0;k<13;k++) { unsigned pos=(ord-1)*13+k;fs_wr16(b+lfn_offsets[k],pos<n ? u[pos] : pos==n ? 0 : 0xffff); }
        if ((e=layout_slot(v,out,parent,dest.lfn_index+j,b,1))) return e;
    }
    uint8_t b[32];if ((e=dir_read(v,now.parent,now.index,b))) return e;
    memcpy(b,alias,11); /* Preserve current timestamps, attributes and size. */
    b[12]=0; /* The new spelling uses Win98 LFNs, never imported NT case bits. */
    if ((e=layout_slot(v,out,parent,dest.index,b,1))) return e;
    if (file->attr&FAT_ATTR_DIR) {
        if ((e=dir_read(v,file->first,1,b))) return e;
        uint32_t previous=fs_rd16(b+26)|(uint32_t)fs_rd16(b+20)<<16;
        if (memcmp(b,"..         ",11) || b[11]!=FAT_ATTR_DIR || previous!=(file->parent==v->root ? 0 : file->parent)) return -FS_EUCLEAN;
        uint32_t next=parent==v->root ? 0 : parent;
        fs_wr16(b+26,(uint16_t)next);fs_wr16(b+20,(uint16_t)(next>>16));
        if ((e=layout_slot(v,out,file->first,1,b,2))) return e;
    }
    fs_wr32(out+64,1);fs_wr32(out+68,1);fs_wr32(out+72,1);
    fs_wr32(out+96,file->first);fs_wr32(out+100,file->size);
    fs_wr32(out+104,file->parent);fs_wr32(out+108,parent);
    return 0;
}
int fat_layout_capacity(struct fat_volume *v,uint32_t directory,uint32_t cluster,uint8_t *out) {
    if (!v || !out || v->type!=32 || !valid(v,directory) || !valid(v,cluster) ||
        v->transactions || v->transaction || fs_rd32(out+76) || !v->scan_complete ||
        v->spc+v->fats+1>56) return -FS_EINVAL;
    uint32_t tail=directory;int e;
    for (uint32_t steps=0;;steps++) {
        uint32_t next;if (steps>=v->clusters) return -FS_EUCLEAN;
        if ((e=get_copy(v,0,tail,&next))) return e;
        for (unsigned f=1;f<v->fats;f++) {
            uint32_t other;if ((e=get_copy(v,f,tail,&other))) return e;
            if (other!=next) return -FS_EUCLEAN;
        }
        if (eoc(v,next)) break;
        if (!valid(v,next)) return -FS_EUCLEAN;
        tail=next;
    }
    for (unsigned f=0;f<v->fats;f++) {
        uint32_t free;if ((e=get_copy(v,f,cluster,&free))) return e;
        if (free) return -FS_EEXIST;
    }
    for (unsigned s=0;s<v->spc;s++) {
        uint8_t *p=layout_patch(v,out,cluster_sector(v,cluster)+s,1,&e);if (e) return e;
        memset(p+16,255,64);memset(p+608,0,512);
    }
    for (unsigned f=0;f<v->fats;f++) for (unsigned which=0;which<2;which++) {
        uint32_t c=which ? cluster : tail;
        uint32_t off=c*4,sector=v->reserved+f*v->fat_sectors+off/512;
        uint8_t *p=layout_patch(v,out,sector,3,&e);if (e) return e;
        unsigned b=off%512;uint32_t before=fs_rd32(p+96+b);
        fs_wr32(p+608+b,(before&0xf0000000u)|(which ? 0x0fffffffu : cluster));
        for (unsigned j=b;j<b+4;j++) p[16+j/8]|=(uint8_t)(1u<<(j%8));
    }
    if (v->fsinfo) {
        uint8_t *p=layout_patch(v,out,v->fsinfo,4,&e);if (e) return e;
        /* Unknown hints until the subsequent ownership census. */
        fs_wr32(p+608+488,UINT32_MAX);fs_wr32(p+608+492,UINT32_MAX);
        p[16+488/8]=255;
    }
    fs_wr32(out+64,2);fs_wr32(out+68,2);fs_wr32(out+72,1);
    fs_wr32(out+96,directory);fs_wr32(out+104,directory);fs_wr32(out+108,directory);
    return 0;
}
static bool layout_masked(const uint8_t *p,unsigned b) { return (p[16+b/8]&(1u<<(b%8)))!=0; }
static bool layout_owner(const uint8_t *p) { return p[0] && p[0]!=0xe5 && p[11]!=15 && !(p[11]&8); }
static int layout_directory_sector(struct fat_volume *v,uint32_t parent,uint64_t lba,uint32_t *index) {
    uint32_t c=parent;
    uint64_t base=fat_layout_base(v);
    if (base==UINT64_MAX || !valid(v,c) || lba<base+v->data_sector || lba-base>=v->sectors) return -FS_EUCLEAN;
    for (uint32_t step=0;step<v->clusters;step++) {
        uint64_t start=base+cluster_sector(v,c);
        if (lba>=start && lba-start<v->spc) {
            uint64_t at=((uint64_t)step*v->spc+lba-start)*16;
            if (at>UINT32_MAX) return -FS_EUCLEAN;
            *index=(uint32_t)at;return 0;
        }
        uint32_t next;int e=get_copy(v,0,c,&next);if (e) return e;
        if (eoc(v,next)) break;
        if (!valid(v,next)) return -FS_EUCLEAN;
        c=next;
    }
    return -FS_ENOENT;
}
static const uint8_t *layout_evidence(struct fat_volume *v,const uint8_t *p,uint32_t parent,uint32_t index,bool after) {
    uint32_t sector;if (dir_sector(v,parent,index,&sector)) return 0;
    uint64_t base=fat_layout_base(v);if (base==UINT64_MAX) return 0;
    for (unsigned i=0;i<fs_rd32(p+76);i++) {
        const uint8_t *a=p+512+i*1120;
        if (layout_u64(a)==base+sector && fs_rd32(a+8)==1 && layout_masked(a,(index%16)*32))
            return a+(after ? 608 : 96)+(index%16)*32;
    }
    return 0;
}
static int layout_lfns(struct fat_volume *v,const uint8_t *p,uint32_t parent,uint32_t sfn,
                        const uint8_t *short_entry,bool after,unsigned *count) {
    uint8_t sum=checksum(short_entry);*count=0;
    for (unsigned ord=1;ord<=20 && sfn>=ord;ord++) {
        const uint8_t *b=layout_evidence(v,p,parent,sfn-ord,after);
        if (!b || b[11]!=15) return ord==1 ? 0 : -FS_EUCLEAN;
        if ((b[0]&~64u)!=ord || b[12] || b[13]!=sum || fs_rd16(b+26)) return -FS_EUCLEAN;
        *count=ord;
        if (b[0]&64) return 0;
    }
    return -FS_EUCLEAN;
}
static int layout_capacity_validate(struct fat_volume *v,const uint8_t *p) {
    uint32_t allocation=0,tail=0;unsigned links[2]={0},allocs[2]={0},zeros=0,hints=0;
    bool inverse=layout_u64(p+120)!=0;
    unsigned count=fs_rd32(p+76);
    uint64_t base=fat_layout_base(v);if (base==UINT64_MAX) return -FS_EIO;
    for (unsigned i=0;i<count;i++) {
        const uint8_t *a=p+512+i*1120;uint64_t lba=layout_u64(a);
        if (fs_rd32(a+8)!=3) continue;
        if (lba<base+v->reserved || lba>=base+v->root_sector) return -FS_EUCLEAN;
        uint64_t rel=lba-base-v->reserved;unsigned f=(unsigned)(rel/v->fat_sectors);
        for (unsigned b=0;b<512;b+=4) {
            unsigned n=0;for (unsigned k=0;k<4;k++) n+=layout_masked(a,b+k);
            if (!n) continue;
            if (n!=4) return -FS_EUCLEAN;
            uint32_t c=(uint32_t)((rel%v->fat_sectors)*128+b/4);
            uint32_t before=fs_rd32(a+96+b),after=fs_rd32(a+608+b);
            if (!valid(v,c) || (before&0xf0000000u)!=(after&0xf0000000u)) return -FS_EUCLEAN;
            before&=0x0fffffff;after&=0x0fffffff;
            if (inverse ? eoc(v,before) && !after : !before && eoc(v,after)) {
                if (allocation && allocation!=c) return -FS_EUCLEAN;
                allocation=c;allocs[f]++;
            } else if (inverse ? valid(v,before) && eoc(v,after) : eoc(v,before) && valid(v,after)) {
                if (tail && tail!=c) return -FS_EUCLEAN;
                tail=c;links[f]++;
            } else return -FS_EUCLEAN;
        }
    }
    if (!allocation || !tail || tail==allocation) return -FS_EUCLEAN;
    for (unsigned f=0;f<v->fats;f++) if (links[f]!=1 || allocs[f]!=1) return -FS_EUCLEAN;
    for (unsigned i=0;i<count;i++) {
        const uint8_t *a=p+512+i*1120;unsigned role=fs_rd32(a+8);uint64_t lba=layout_u64(a);
        if (role==1) {
            uint64_t first=base+cluster_sector(v,allocation);
            if (lba<first || lba-first>=v->spc) return -FS_EUCLEAN;
            for (unsigned b=0;b<512;b++) if (!layout_masked(a,b) || a[608+b] || (inverse && a[96+b])) return -FS_EUCLEAN;
            zeros++;
        } else if (role==3) {
            for (unsigned b=0;b<512;b+=4) if (layout_masked(a,b)) {
                uint32_t before=fs_rd32(a+96+b)&0x0fffffff,after=fs_rd32(a+608+b)&0x0fffffff;
                if (inverse ? before && before<0x0ffffff8 && before!=allocation : before>=0x0ffffff8 && after!=allocation) return -FS_EUCLEAN;
            }
        } else if (role==4) {
            if (!v->fsinfo || lba!=base+v->fsinfo || ++hints>1) return -FS_EUCLEAN;
            for (unsigned b=0;b<512;b++) if (layout_masked(a,b)!=(b>=488 && b<496) ||
                (b>=488 && b<496 && a[608+b]!=255)) return -FS_EUCLEAN;
        } else return -FS_EUCLEAN;
    }
    if (zeros!=v->spc || hints!=(v->fsinfo ? 1u : 0u)) return -FS_EUCLEAN;
    /* Tail must belong to the retained directory; even after a replay has
     * linked allocation, traversing up to tail still proves this anchor. */
    uint32_t index;return layout_directory_sector(v,fs_rd32(p+96),base+cluster_sector(v,tail),&index);
}
int fat_layout_capacity_inverse(struct fat_volume *v,const uint8_t *forward,uint8_t *out) {
    if (!v || !forward || !out || !layout_u64(out+120) || fs_rd32(out+76) ||
        fs_rd32(forward+64)!=2 || layout_u64(forward+120)) return -FS_EINVAL;
    int e=fat_layout_validate(v,forward);if (e) return e;
    uint64_t base=fat_layout_base(v);if (base==UINT64_MAX) return -FS_EIO;
    unsigned count=fs_rd32(forward+76);
    for (unsigned i=0;i<count;i++) {
        const uint8_t *old=forward+512+i*1120;
        uint64_t lba=layout_u64(old);
        if (lba<base || lba-base>=v->sectors) return -FS_EUCLEAN;
        uint8_t *p=layout_patch(v,out,(uint32_t)(lba-base),fs_rd32(old+8),&e);if (e) return e;
        memcpy(p+16,old+16,64);
        for (unsigned b=0;b<512;b++) if (layout_masked(old,b)) {
            /* Reversal is safe only if this capacity is STILL empty and its
             * exact FAT links remain the retained operation's links. Current
             * unrelated bytes are copied afresh, never from the old image. */
            if (p[96+b]!=old[608+b]) return -FS_ENOTEMPTY;
            p[608+b]=fs_rd32(old+8)==3 ? old[96+b] : old[608+b];
        }
    }
    fs_wr32(out+64,2);fs_wr32(out+68,2);fs_wr32(out+72,1);
    fs_wr32(out+96,fs_rd32(forward+96));fs_wr32(out+104,fs_rd32(forward+104));fs_wr32(out+108,fs_rd32(forward+108));
    return fat_layout_validate(v,out);
}
int fat_layout_validate(struct fat_volume *v,const uint8_t *p) {
    if (!v || !p || v->type!=32 || !fs_rd32(p+76) || fs_rd32(p+76)>56) return -FS_EUCLEAN;
    unsigned op=fs_rd32(p+64);
    uint64_t base=fat_layout_base(v);if (base==UINT64_MAX) return -FS_EIO;
    if (op==2) return layout_capacity_validate(v,p);
    /* Metadata rewrites need their managed-object hash validator from L4;
     * this adapter does not authorize arbitrary sector rewrites. */
    if (op!=1) return -FS_EOPNOTSUPP;
    uint32_t source=fs_rd32(p+104),target=fs_rd32(p+108),first=fs_rd32(p+96);
    if (!valid(v,source) || !valid(v,target) || source==target || (first && !valid(v,first))) return -FS_EUCLEAN;
    const uint8_t *old=0,*new=0;uint32_t old_index=0,new_index=0;
    unsigned removed=0,added=0,parents=0,source_slots=0,target_slots=0;
    for (unsigned i=0;i<fs_rd32(p+76);i++) {
        const uint8_t *a=p+512+i*1120;unsigned role=fs_rd32(a+8);uint64_t lba=layout_u64(a);
        if (role==2) {
            if (++parents>1 || lba!=base+cluster_sector(v,first)) return -FS_EUCLEAN;
            for (unsigned b=0;b<512;b++) if (layout_masked(a,b)!=(b>=32 && b<64)) return -FS_EUCLEAN;
            const uint8_t *before=a+96+32,*after=a+608+32;
            if (memcmp(before,"..         ",11) || before[11]!=16 || memcmp(before,after,20) ||
                memcmp(before+22,after+22,4) || memcmp(before+28,after+28,4) ||
                (fs_rd16(before+26)|(uint32_t)fs_rd16(before+20)<<16)!=(source==v->root ? 0 : source) ||
                (fs_rd16(after+26)|(uint32_t)fs_rd16(after+20)<<16)!=(target==v->root ? 0 : target)) return -FS_EUCLEAN;
            continue;
        }
        if (role!=1) return -FS_EUCLEAN;
        uint32_t index=0;bool src=!layout_directory_sector(v,source,lba,&index);
        if (!src && layout_directory_sector(v,target,lba,&index)) return -FS_EUCLEAN;
        for (unsigned b=0;b<512;b+=32) {
            unsigned n=0;for (unsigned k=0;k<32;k++) n+=layout_masked(a,b+k);
            if (!n) continue;
            if (n!=32) return -FS_EUCLEAN;
            const uint8_t *before=a+96+b,*after=a+608+b;
            if (src) {
                if (!before[0] || before[0]==0xe5 || after[0]!=0xe5 || memcmp(before+1,after+1,31)) return -FS_EUCLEAN;
                source_slots++;
                if (layout_owner(before)) { if (++removed>1) return -FS_EUCLEAN;old=before;old_index=index+b/32; }
                else if (before[11]!=15) return -FS_EUCLEAN;
            } else {
                if ((before[0] && before[0]!=0xe5) || !after[0] || after[0]==0xe5) return -FS_EUCLEAN;
                target_slots++;
                if (layout_owner(after)) { if (++added>1) return -FS_EUCLEAN;new=after;new_index=index+b/32; }
                else if (after[11]!=15) return -FS_EUCLEAN;
            }
        }
    }
    if (!old || !new || (!first && ((old[11]&16) || fs_rd32(old+28))) || old[0]=='.' || new[0]=='.' ||
        old[11]!=new[11] || (old[12]!=new[12] && new[12]!=0) || memcmp(old+13,new+13,19) ||
        (fs_rd16(old+26)|(uint32_t)fs_rd16(old+20)<<16)!=first || fs_rd32(old+28)!=fs_rd32(p+100) ||
        parents!=((old[11]&16) ? 1u : 0u)) return -FS_EUCLEAN;
    unsigned old_lfns,new_lfns;int e=layout_lfns(v,p,source,old_index,old,false,&old_lfns);if (e) return e;
    e=layout_lfns(v,p,target,new_index,new,true,&new_lfns);if (e) return e;
    return source_slots!=old_lfns+1 || target_slots!=new_lfns+1 ? -FS_EUCLEAN : 0;
}
