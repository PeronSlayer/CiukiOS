/* FAT namespace redo, sharing the existing compaction-log locator and mount
 * overlay. No namespace byte changes before the commit header is durable.
 * SPDX-License-Identifier: GPL-2.0-only */
#define RN_IMAGES 10u
#define RN_LOG_BYTES ((RN_IMAGES+1u)*512u)
static uint32_t df_crc(const uint8_t *,unsigned);
static int df_sector(struct fat_volume *,const struct fat_entry *,unsigned,uint32_t *);
static int df_log(struct fat_volume *,struct fat_entry *,bool);
struct rename_images {
    uint8_t *page[2];
    uint32_t sector[RN_IMAGES], before[RN_IMAGES];
    uint16_t mask[RN_IMAGES];
    unsigned count;
};
static uint8_t *rn_image(struct rename_images *p,unsigned i) {
    return p->page[i/8]+(i%8)*512u;
}
static void rn_free(struct rename_images *p) {
    fs_page_free(p->page[0]); fs_page_free(p->page[1]);
    memset(p,0,sizeof(*p));
}
/* Move, never allocate, the committed plan into the mounted read view.
 * This must also work after cancellation, when recovery I/O is forbidden. */
static void rn_overlay(struct fat_volume *v,struct rename_images *p,uint32_t header_sector) {
    v->defrag_redo=p->page[0]; v->defrag_redo_more=p->page[1];
    v->defrag_redo_count=p->count; v->defrag_log_sector=header_sector;
    for (unsigned i=0;i<p->count;i++) v->defrag_redo_sector[i]=p->sector[i];
    p->page[0]=p->page[1]=0;
    if (v->prepare_cache) memset(v->prepare_cache->count,0,sizeof(v->prepare_cache->count));
}
static int rn_slot(struct fat_volume *v,struct rename_images *p,uint32_t dir,uint32_t index,
                   const uint8_t *entry) {
    uint32_t sector; int e=dir_sector(v,dir,index,&sector); if (e) return e;
    unsigned i=0; while (i<p->count && p->sector[i]!=sector) i++;
    if (i==p->count) {
        if (i==RN_IMAGES) return -FS_ENOSPC;
        if (!p->page[i/8]) { p->page[i/8]=fs_page_alloc(); if (!p->page[i/8]) return -FS_ENOMEM; }
        if ((e=readsec(v,sector,rn_image(p,i)))) return e;
        p->sector[i]=sector; p->before[i]=df_crc(rn_image(p,i),512); p->count++;
    }
    uint8_t *raw=rn_image(p,i)+(index%16)*32;
    if (entry) memcpy(raw,entry,32); else raw[0]=0xe5;
    p->mask[i]|=(uint16_t)(1u<<(index%16)); return 0;
}
static int rn_retire(struct fat_volume *v,struct rename_images *p,const struct fat_entry *file) {
    for (unsigned j=0;j<=file->lfn_count;j++) {
        int e=rn_slot(v,p,file->parent,file->lfn_index+j,0); if (e) return e;
    }
    return 0;
}
static int rn_build(struct fat_volume *v,struct rename_images *p,const struct fat_entry *file,
                    const struct fat_entry *replacement,struct fat_entry *dest,
                    const uint16_t *u,unsigned n,const uint8_t alias[11]) {
    int e=rn_retire(v,p,file); if (e) return e;
    if (replacement && (e=rn_retire(v,p,replacement))) return e;
    uint8_t b[32],sum=checksum(alias);
    for (unsigned j=0;j<dest->lfn_count;j++) {
        unsigned ord=dest->lfn_count-j; memset(b,0,32);
        b[0]=(uint8_t)(ord|(j ? 0 : 64)); b[11]=15; b[13]=sum;
        for (unsigned k=0;k<13;k++) {
            unsigned pos=(ord-1)*13+k; fs_wr16(b+lfn_offsets[k],pos<n ? u[pos] : pos==n ? 0 : 0xffff);
        }
        if ((e=rn_slot(v,p,dest->parent,dest->lfn_index+j,b))) return e;
    }
    memset(b,0,32); memcpy(b,alias,11); encode_entry(v,b,dest);
    if ((e=rn_slot(v,p,dest->parent,dest->index,b))) return e;
    alias_decode(b,dest->alias); if ((e=path_from_ucs2(u,n,dest->name,sizeof(dest->name)))) return e;
    if ((file->attr&FAT_ATTR_DIR) && file->parent!=dest->parent) {
        if ((e=dir_read(v,file->first,1,b))) return e;
        if (memcmp(b,"..         ",11) || b[11]!=FAT_ATTR_DIR) return -FS_EUCLEAN;
        uint32_t parent=dest->parent==v->root ? 0 : dest->parent;
        fs_wr16(b+26,(uint16_t)parent); fs_wr16(b+20,v->type==32 ? (uint16_t)(parent>>16) : 0);
        if ((e=rn_slot(v,p,file->first,1,b))) return e;
    }
    return 0;
}
static int rn_descriptor(struct fat_volume *v,uint8_t *out,const struct fat_entry *file) {
    fs_wr32(out,file->parent); fs_wr32(out+4,file->lfn_index); fs_wr32(out+8,file->lfn_count);
    return dir_read(v,file->parent,file->index,out+12);
}
/* CIUKIDF.LOG allocation/extension is internal work, never publication of
 * the rename caller's file description or an unlink of its source. */
static int rn_log(struct fat_volume *v,struct fat_entry *log) {
    struct fat_transaction *t=v->transaction;
    struct fat_entry *target=t ? t->target : 0;
    void (*visible)(void *,const struct fat_entry *)=t ? t->on_visible : 0;
    if (t) { t->target=0; t->on_visible=0; }
    int e=df_log(v,log,true);
    uint8_t zero[512]={0};
    while (!e && log->size<RN_LOG_BYTES) {
        size_t done; e=fat_write(v,log,log->size,zero,512,&done);
        if (!e && done!=512) e=-FS_EIO;
    }
    if (!e) e=barrier(v);
    if (t) { t->target=target; t->on_visible=visible; t->visible_pending=false; }
    return e;
}
static int rn_commit(struct fat_volume *v,struct rename_images *p,struct fat_entry *log,
                     const struct fat_entry *file,const struct fat_entry *replacement,const struct fat_entry *dest,
                     uint32_t *header_sector) {
    uint8_t h[512]={0}; int e;
    memcpy(h,"CFRLOG1",8); fs_wr32(h+8,1); fs_wr32(h+12,v->volume_serial);
    fs_wr32(h+16,v->clusters); fs_wr32(h+20,v->fat_sectors); fs_wr32(h+24,p->count); fs_wr32(h+28,v->type);
    if ((e=rn_descriptor(v,h+32,file))) return e;
    if (replacement && (e=rn_descriptor(v,h+76,replacement))) return e;
    fs_wr32(h+288,dest->parent); fs_wr32(h+292,dest->lfn_index); fs_wr32(h+296,dest->lfn_count);
    uint8_t *raw=h+300; memset(raw,0,32);
    uint16_t units[16]; unsigned length;
    if ((e=path_to_ucs2(dest->alias,units,16,&length))) return e;
    if (fat_alias_basis(units,length,raw)) return -FS_EIO;
    encode_entry(v,raw,dest);
    fs_wr32(h+332,replacement!=0); fs_wr32(h+336,v->spc); fs_wr32(h+340,v->root);
    fs_wr32(h+344,v->data_sector); fs_wr32(h+348,v->reserved); fs_wr32(h+352,v->fats); fs_wr32(h+356,v->sectors);
    for (unsigned i=0;i<p->count;i++) {
        uint8_t *r=h+128+i*16; fs_wr32(r,p->sector[i]); fs_wr32(r+4,p->before[i]);
        fs_wr32(r+8,df_crc(rn_image(p,i),512)); fs_wr32(r+12,p->mask[i]);
        uint32_t sector; if ((e=df_sector(v,log,i+1,&sector)) || (e=writesec(v,sector,rn_image(p,i)))) return e;
    }
    if ((e=barrier(v))) return e;
    fs_wr32(h+508,df_crc(h,508)); uint32_t sector;
    if ((e=df_sector(v,log,0,&sector))) return e;
    *header_sector=sector;
    if ((e=writesec(v,sector,h))) return e;
    return barrier(v);
}
static int rename_publish(struct fat_volume *v,struct fat_entry *file,struct fat_entry *replacement,
                          struct fat_entry *dest,const uint16_t *u,unsigned n,const uint8_t alias[11]) {
    bool strict=v->transaction && v->transaction->strict_durability;
    bool lazy=v->write_behind;
    struct rename_images plan={0}; struct fat_entry *log=0;
    bool journal_started=false,committed=false; uint32_t header_sector=0; int e=barrier(v);
    if (e) goto out;
again:
    if ((e=slots(v,dest->parent,dest->lfn_count+1,&dest->lfn_index))) goto out;
    dest->index=dest->lfn_index+dest->lfn_count;
    if ((e=rn_build(v,&plan,file,replacement,dest,u,n,alias))) goto out;
    if (plan.count>1) {
        /* A single atomic sector keeps ordinary ordered write-behind.
         * Cross-sector ownership needs hard journal fences instead. */
        v->write_behind=false;
        if (v->transaction) v->transaction->strict_durability=true;
        if ((e=barrier(v))) goto out;
    }
    if (plan.count>1 && !log) {
        if ((file->parent==v->root || !file->parent) && path_equal(file->alias,"CIUKIDF.LOG")) { e=-FS_EBUSY; goto out; }
        if ((replacement && (replacement->parent==v->root || !replacement->parent) && path_equal(replacement->alias,"CIUKIDF.LOG")) ||
            ((dest->parent==v->root || !dest->parent) && path_equal(dest->alias,"CIUKIDF.LOG"))) { e=-FS_EBUSY; goto out; }
        /* One ordinary page; never grow the filesystem-write stack. */
        log=fs_page_alloc(); if (!log) { e=-FS_ENOMEM; goto out; }
        if ((e=rn_log(v,log))) goto out;
        rn_free(&plan); goto again; /* root log allocation can consume slots */
    }
    /* No chunk boundary may expose an intermediate namespace to readers. */
    if (v->transaction && (plan.count>FAT_TX_SECTORS || plan.count>2*v->cache->dirty_budget/512u)) { e=-FS_ENOSPC; goto out; }
    if (log && plan.count>1) {
        journal_started=true;
        if ((e=rn_commit(v,&plan,log,file,replacement,dest,&header_sector))) goto out;
        committed=true;
    }
    if (v->transaction) {
        struct fat_transaction *t=v->transaction;
        t->meta->visible=*dest; t->visible_pending=true;
        if (replacement) { t->meta->unlink_entry=*replacement; t->unlink_pending=true; t->unlink_replacement=true; }
    }
    if ((e=publication_stage(v,FAT_P_RENAME))) goto out;
    for (unsigned i=0;i<plan.count;i++) if ((e=writesec(v,plan.sector[i],rn_image(&plan,i)))) goto out;
    if ((e=barrier(v))) goto out;
    if (!v->transaction && replacement) identity_changed(v,replacement,0,FAT_ID_UNLINK);
    if (log) {
        uint32_t sector; uint8_t zero[512]={0};
        if ((e=df_sector(v,log,0,&sector)) || (e=writesec(v,sector,zero)) || (e=barrier(v))) goto out;
    }
out:
    if (e && committed) {
        rn_overlay(v,&plan,header_sector);
        /* Physical retirement installs the overlay and any still-pending
         * visibility notifications together under the source guard. */
        if (!v->transaction) {
            identity_changed(v,file,dest,FAT_ID_RENAME);
            if (replacement) identity_changed(v,replacement,0,FAT_ID_UNLINK);
        }
    }
    /* A cancelled commit may already be durable. No later writer may reuse
     * the journal or these slots until recovery has resolved it. */
    if (e && journal_started) { v->ro_reasons|=FAT_RO_CORRUPT; fat_revoke_write(v,"rename_recovery",file->first); }
    rn_free(&plan); fs_page_free(log); v->write_behind=lazy;
    if (v->transaction) v->transaction->strict_durability=strict;
    return e;
}
/* Validate the complete after-image slot mask against the declared entry
 * sets. Every current sector must equal its exact before or after hash;
 * unrelated bytes cannot change. Do not repair a stale/foreign log. */
static int rn_check_set(struct fat_volume *v,struct rename_images *p,uint16_t masks[RN_IMAGES],
                        const uint8_t *d,bool retire) {
    uint32_t dir=fs_rd32(d),start=fs_rd32(d+4),count=fs_rd32(d+8);
    if ((dir && !valid(v,dir)) || count>20 || start>UINT32_MAX-count ||
        (dir && dir!=v->root && start<2)) return -FS_EIO;
    for (unsigned j=0;j<=count;j++) {
        uint32_t index=start+j,sector; int e=dir_sector(v,dir,index,&sector); if (e) return e;
        unsigned i=0; while (i<p->count && p->sector[i]!=sector) i++;
        if (i==p->count) return -FS_EIO;
        unsigned slot=index%16; if (masks[i]&(1u<<slot)) return -FS_EIO;
        masks[i]|=(uint16_t)(1u<<slot); const uint8_t *b=rn_image(p,i)+slot*32;
        if (retire) {
            if (b[0]!=0xe5 || (j==count && memcmp(b+1,d+13,31))) return -FS_EIO;
        } else if (j==count) {
            if (memcmp(b,d+12,32) || !b[0] || b[0]==0xe5 || b[11]&FAT_ATTR_VOLUME || b[12]) return -FS_EIO;
        } else if (b[0]!=((count-j)|(j ? 0u : 64u)) || b[11]!=15 || b[12] || b[13]!=checksum(d+12) || fs_rd16(b+26)) return -FS_EIO;
    }
    return 0;
}
static int rename_log_load(struct fat_volume *v,const struct fat_entry *log,const uint8_t h[512],uint32_t hs) {
    struct rename_images plan={0}; int e=-FS_EIO;
    unsigned count=fs_rd32(h+24); uint16_t masks[RN_IMAGES]={0};
    if (log->size!=RN_LOG_BYTES || fs_rd32(h+8)!=1 || fs_rd32(h+12)!=v->volume_serial ||
        fs_rd32(h+16)!=v->clusters || fs_rd32(h+20)!=v->fat_sectors || count<2 || count>RN_IMAGES ||
        fs_rd32(h+28)!=v->type || fs_rd32(h+332)>1 || fs_rd32(h+336)!=v->spc || fs_rd32(h+340)!=v->root ||
        fs_rd32(h+344)!=v->data_sector || fs_rd32(h+348)!=v->reserved || fs_rd32(h+352)!=v->fats ||
        fs_rd32(h+356)!=v->sectors || fs_rd32(h+508)!=df_crc(h,508) ||
        memcmp(h+44+13,h+300+13,19) || h[44+11]!=h[300+11] || h[44]=='.' || (fs_rd32(h+332) && h[88]=='.')) goto out;
    for (unsigned i=0;i<count;i++) {
        const uint8_t *r=h+128+i*16; uint32_t sector=fs_rd32(r);
        if (sector<v->root_sector || sector>=v->sectors || fs_rd32(r+12)>65535 || !fs_rd32(r+12)) goto out;
        for (unsigned j=0;j<i;j++) if (plan.sector[j]==sector) goto out;
        if (!plan.page[i/8]) { plan.page[i/8]=fs_page_alloc(); if (!plan.page[i/8]) { e=-FS_ENOMEM; goto out; } }
        plan.sector[i]=sector; plan.mask[i]=(uint16_t)fs_rd32(r+12); plan.count++;
        uint32_t payload; if ((e=df_sector(v,log,i+1,&payload)) || (e=readsec(v,payload,rn_image(&plan,i)))) goto out;
        uint8_t current[512]; if ((e=readsec(v,sector,current))) goto out;
        uint32_t crc=df_crc(current,512); e=-FS_EIO;
        if (df_crc(rn_image(&plan,i),512)!=fs_rd32(r+8) || (crc!=fs_rd32(r+4) && crc!=fs_rd32(r+8))) goto out;
        for (unsigned j=0;j<16;j++) if (!(plan.mask[i]&(1u<<j)) && memcmp(current+j*32,rn_image(&plan,i)+j*32,32)) goto out;
    }
    if ((e=rn_check_set(v,&plan,masks,h+32,true)) ||
        (fs_rd32(h+332) && (e=rn_check_set(v,&plan,masks,h+76,true))) ||
        (e=rn_check_set(v,&plan,masks,h+288,false))) goto out;
    if ((h[44+11]&FAT_ATTR_DIR) && fs_rd32(h+32)!=fs_rd32(h+288)) {
        uint32_t first=fs_rd16(h+44+26)|(v->type==32 ? (uint32_t)fs_rd16(h+44+20)<<16 : 0),sector;
        if ((e=dir_sector(v,first,1,&sector))) goto out;
        unsigned i=0; while (i<count && plan.sector[i]!=sector) i++;
        e=-FS_EIO; if (i==count || (masks[i]&2)) goto out; masks[i]|=2;
        const uint8_t *b=rn_image(&plan,i)+32;
        uint32_t parent=fs_rd32(h+288); if (parent==v->root) parent=0;
        if (memcmp(b,"..         ",11) || b[11]!=FAT_ATTR_DIR || fs_rd16(b+26)!=(uint16_t)parent ||
            fs_rd16(b+20)!=(v->type==32 ? (uint16_t)(parent>>16) : 0)) goto out;
    }
    e=-FS_EIO;
    for (unsigned i=0;i<count;i++) {
        if (masks[i]!=plan.mask[i]) goto out;
        for (unsigned j=0;j<=RN_IMAGES;j++) {
            uint32_t s; if ((e=df_sector(v,log,j,&s))) goto out;
            e=-FS_EIO; if (s==plan.sector[i]) goto out;
        }
    }
    rn_overlay(v,&plan,hs);
    e=0;
out:
    rn_free(&plan); return e;
}
