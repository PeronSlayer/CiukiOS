/* One-cluster compaction with a predecessor-link redo log. The new payload
 * and link are durable before the log commits. Mount replays both FAT copies
 * before ownership scanning, then normal orphan reclamation frees the old
 * cluster. No source payload is overwritten. SPDX-License-Identifier: GPL-2.0-only */
#define DF_LOG "CIUKIDF.LOG"
#define DF_LOG_BYTES 2560u
static uint32_t df_crc(const uint8_t *p,unsigned n)
{
    uint32_t crc=~0u;for(unsigned i=0;i<n;i++){crc^=p[i];for(unsigned b=0;b<8;b++)crc=(crc>>1)^(0xedb88320u&(0u-(crc&1)));}return ~crc;
}
static int df_sector(struct fat_volume *v,const struct fat_entry *log,unsigned ordinal,uint32_t *sector)
{
    uint32_t c;int e=chain_at(v,log->first,ordinal/v->spc,&c);
    if(!e)*sector=cluster_sector(v,c)+ordinal%v->spc;return e;
}
static int df_log(struct fat_volume *v,struct fat_entry *log,bool create)
{
    int e=fat_lookup(v,0,DF_LOG,log);
    if(e==-FS_ENOENT && create) {
        e=fat_create(v,0,DF_LOG,FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM,log);
        uint8_t zeros[512]={0};
        for(unsigned i=0;!e && i<DF_LOG_BYTES/512;i++){size_t done;e=fat_write(v,log,i*512,zeros,512,&done);if(!e && done!=512)e=-FS_EIO;}
        if(!e)e=fat_commit(v);
    }
    if(!e && create && log->size<DF_LOG_BYTES) {
        uint8_t zeros[512]={0};
        for(unsigned i=0;!e && i<DF_LOG_BYTES/512;i++){size_t done;e=fat_write(v,log,i*512,zeros,512,&done);if(!e && done!=512)e=-FS_EIO;}
        if(!e)e=fat_commit(v);
    }
    if(!e && ((log->size<DF_LOG_BYTES || log->size>RN_LOG_BYTES || log->size%512) || (log->attr&(FAT_ATTR_DIR|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM))!=(FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM)))e=-FS_EIO;
    return e;
}
static void defrag_redo_forget(struct fat_volume *v)
{
    if(v->defrag_redo)fs_page_free(v->defrag_redo);
    if(v->defrag_redo_more)fs_page_free(v->defrag_redo_more);
    v->defrag_redo=v->defrag_redo_more=0;v->defrag_redo_count=0;
    if(v->prepare_cache)memset(v->prepare_cache->count,0,sizeof(v->prepare_cache->count));
}
static int defrag_redo_apply(struct fat_volume *v)
{
    if(!v->defrag_redo_count)return 0;
    if(!v->dev->write || !blkdev_durable(v->dev))return -FS_EROFS;
    bool readonly=v->readonly;v->readonly=false;
    int e=set_clean(v,false);
    for(unsigned i=0;!e && i<v->defrag_redo_count;i++)
        e=writesec(v,v->defrag_redo_sector[i],defrag_redo_image(v,i));
    if(!e)e=barrier(v);
    if(!e){uint8_t zero[512]={0};e=writesec(v,v->defrag_log_sector,zero);if(!e)e=barrier(v);}
    v->readonly=readonly;
    if(!e)defrag_redo_forget(v);
    return e;
}
static int defrag_compact_entry(struct fat_volume *v,const struct fat_entry *found,bool write)
{
    struct fat_entry log=*found;int e;
    if((log.attr&(FAT_ATTR_DIR|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM))!=(FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM))return -FS_EIO;
    if(log.size<DF_LOG_BYTES) {
        if(!log.size)return 0;
        uint8_t b[512];size_t got=0;e=fat_read(v,&log,0,b,log.size<512 ? log.size : 512,&got);if(e)return e;
        for(size_t i=0;i<got;i++)if(b[i])return -FS_EIO;
        return 0;
    }
    if(log.size>RN_LOG_BYTES || log.size%512)return -FS_EIO;
    uint8_t header[512];uint32_t hs;
    if((e=df_sector(v,&log,0,&hs)) || (e=readsec(v,hs,header)))return e;
    bool empty=true;for(unsigned i=0;i<512;i++)if(header[i])empty=false;if(empty)return 0;
    if(!memcmp(header,"CFRLOG1",8)) {
        e=rename_log_load(v,&log,header,hs);
        return !e && write ? defrag_redo_apply(v) : e;
    }
    uint32_t pred=fs_rd32(header+24),source=fs_rd32(header+28),dest=fs_rd32(header+32),next=fs_rd32(header+36);
    unsigned sectors=offset(v,pred)%512+(v->type==32 ? 4 : 2)>512 ? 2 : 1;
    unsigned records=sectors*v->fats;
    if(records>4 || memcmp(header,"CFDLOG1",8) || fs_rd32(header+8)!=1 || fs_rd32(header+12)!=v->volume_serial ||
        fs_rd32(header+16)!=v->clusters || fs_rd32(header+20)!=v->fat_sectors || fs_rd32(header+40)!=records ||
        fs_rd32(header+508)!=df_crc(header,508) || !valid(v,pred) || !valid(v,source) || !valid(v,dest) ||
        pred==source || pred==dest || source==dest || (!valid(v,next) && !eoc(v,next)))return -FS_EIO;
    uint8_t *redo=fs_page_alloc();if(!redo)return -FS_ENOMEM;
    for(unsigned i=0;i<records;i++) {
        uint32_t sector;if((e=df_sector(v,&log,i+1,&sector)) || (e=readsec(v,sector,redo+i*512u)))break;
        if(df_crc(redo+i*512u,512)!=fs_rd32(header+64+4*i)){e=-FS_EIO;break;}
        v->defrag_redo_sector[i]=v->reserved+(i/sectors)*v->fat_sectors+offset(v,pred)/512+i%sectors;
    }
    for(unsigned f=0;!e && f<v->fats;f++) {
        const uint8_t *p=redo+f*sectors*512u+offset(v,pred)%512;
        uint32_t value=v->type==32 ? fs_rd32(p) : fs_rd16(p);
        if(v->type==12 && (pred&1))value>>=4;
        uint32_t a,b;
        if((value&mask(v))!=dest)e=-FS_EIO;
        if(!e)e=get_copy(v,f,source,&a);
        if(!e)e=get_copy(v,f,dest,&b);
        if(!e && (a!=next || b!=next))e=-FS_EIO;
    }
    if(e){fs_page_free(redo);return e;}
    v->defrag_redo=redo;v->defrag_redo_count=records;v->defrag_log_sector=hs;
    if(v->prepare_cache)memset(v->prepare_cache->count,0,sizeof(v->prepare_cache->count));
    return write ? defrag_redo_apply(v) : 0;
}
static int defrag_compact_recover(struct fat_volume *v,bool write)
{
    if(v->defrag_redo_count)return write ? defrag_redo_apply(v) : 0;
    struct fat_entry log;int e=fat_lookup(v,0,DF_LOG,&log);if(e==-FS_ENOENT)return 0;if(e)return e;
    return defrag_compact_entry(v,&log,write);
}
/* Lazy fixed mounts: the same root-directory search as fat_lookup, resumed
 * across census turns. A turn reads at most `budget` directory sectors in at
 * most three contiguous runs inside root clusters (plus their FAT links), in
 * the census window buffer. 0: searching, 1: done. Loading a found redo log
 * reads its header and bounded payload once: at most four compaction or ten
 * namespace sectors, only after an interrupted operation. */
static int census_read(struct fat_volume *,uint64_t,unsigned,void *);
static int defrag_find_step(struct fat_volume *v,unsigned budget)
{
    static const char alias[11]={'C','I','U','K','I','D','F',' ','L','O','G'};
    uint8_t *b=v->census->runs;
    for(unsigned used=0,runs=0;used<budget && runs<3;runs++) {
        if(v->defrag_find_sector>=v->spc) {
            uint32_t next;int e=get_copy(v,v->active_fat,v->defrag_find_cluster,&next);if(e)return e;
            if(eoc(v,next)){v->defrag_find=false;return 1;}
            if(!valid(v,next) || ++v->defrag_find_clusters>v->clusters)return corrupt(v,"directory_chain",next);
            v->defrag_find_cluster=next;v->defrag_find_sector=0;
        }
        unsigned count=v->spc-v->defrag_find_sector;if(count>budget-used)count=budget-used;
        int e=census_read(v,cluster_sector(v,v->defrag_find_cluster)+v->defrag_find_sector,count,b);if(e)return e;
        v->defrag_find_sector+=count;used+=count;
        for(unsigned i=0;i<count*16u;i++) {
            const uint8_t *raw=b+i*32u;
            if(!raw[0]){v->defrag_find=false;return 1;}
            if(raw[0]==0xe5 || raw[11]==15 || (raw[11]&FAT_ATTR_VOLUME) || memcmp(raw,alias,11))continue;
            struct fat_entry log;memset(&log,0,sizeof(log));decode_entry(v,raw,&log);
            e=defrag_compact_entry(v,&log,false);
            if(e) {
                v->defrag_find=true;v->defrag_find_cluster=v->root;
                v->defrag_find_sector=v->defrag_find_clusters=0;
            } else v->defrag_find=false;
            return e ? e : 1;
        }
    }
    return 0;
}
static int df_link(struct fat_volume *v,const struct fat_entry *log,uint32_t pred,uint32_t source,uint32_t dest,uint32_t next)
{
    uint8_t header[512]={0},data[1024];unsigned bytes=v->type==32 ? 4 : 2;
    unsigned off=offset(v,pred),sectors=(off%512+bytes>512 ? 2 : 1),records=0;
    for(unsigned f=0;f<v->fats;f++) {
        for(unsigned i=0;i<sectors;i++){int e=readsec(v,v->reserved+f*v->fat_sectors+off/512+i,data+i*512);if(e)return e;}
        uint8_t *p=data+off%512;uint32_t old=bytes==4 ? fs_rd32(p) : fs_rd16(p);
        uint32_t value=v->type==12 ? ((pred&1) ? old>>4 : old&0xfff) : old&mask(v);
        if(value!=source)return -FS_EAGAIN;
        if(v->type==12)old=(pred&1) ? (old&15)|(dest<<4) : (old&0xf000)|dest;
        else old=(old&~mask(v))|dest;
        if(bytes==4)fs_wr32(p,old);else fs_wr16(p,(uint16_t)old);
        for(unsigned i=0;i<sectors;i++) {
            uint32_t s;int e=df_sector(v,log,records+1,&s);if(e)return e;
            if((e=writesec(v,s,data+i*512)))return e;
            fs_wr32(header+64+records*4,df_crc(data+i*512,512));records++;
        }
    }
    int e=barrier(v);if(e)return e;
    memcpy(header,"CFDLOG1",8);fs_wr32(header+8,1);fs_wr32(header+12,v->volume_serial);
    fs_wr32(header+16,v->clusters);fs_wr32(header+20,v->fat_sectors);
    fs_wr32(header+24,pred);fs_wr32(header+28,source);fs_wr32(header+32,dest);fs_wr32(header+36,next);
    fs_wr32(header+40,records);fs_wr32(header+508,df_crc(header,508));
    uint32_t hs;if((e=df_sector(v,log,0,&hs)) || (e=writesec(v,hs,header)) || (e=barrier(v)))return e;
    return defrag_compact_recover(v,true);
}
static int defrag_compact_file(struct fat_volume *v,struct fat_entry *file,uint32_t count,bool *moved)
{
    if(path_equal(file->alias,DF_LOG))return 0;
    struct fat_entry log={0};bool have_log=false;
    uint32_t old=file->first,previous=0;int e=0;
    for(uint32_t i=0;!e && i<count;i++) {
        uint32_t next;if((e=fat_get_cluster(v,old,&next)))break;
        uint32_t dest=0;
        for(uint32_t c=2;c<old;c++){if(!(c&127))fs_service();uint32_t n;if((e=fat_get_cluster(v,c,&n)))break;if(!n){dest=c;break;}}
        if(e)break;
        if(!dest){previous=old;old=next;continue;}
        if(previous && !have_log) {
            /* A small journal may itself be fragmented. Keep its allocation
             * toward the free tail, away from the holes being compacted. */
            if(v->free_clusters<(DF_LOG_BYTES+v->spc*512-1)/(v->spc*512)+1)break;
            v->next_free=v->clusters>16 ? v->clusters-14 : 2;
            e=df_log(v,&log,true);if(e)break;have_log=true;
            uint32_t n;if((e=fat_get_cluster(v,dest,&n)))break;
            if(n){i--;continue;} /* root growth/log allocation consumed the hole */
        }
        uint8_t data[512];
        for(unsigned s=0;!e && s<v->spc;s++) {e=readsec(v,cluster_sector(v,old)+s,data);if(!e)e=writesec(v,cluster_sector(v,dest)+s,data);}
        if(!e)e=barrier(v);
        if(!e)e=set_cluster(v,dest,next);
        if(!e)e=barrier(v);
        if(e)break;
        v->free_clusters--;
        if(previous)e=df_link(v,&log,previous,old,dest,next);
        else {file->first=dest;e=update(v,file);}
        if(e)break;
        *moved=true;
        e=set_cluster(v,old,0);if(!e)e=barrier(v);
        if(!e)v->free_clusters++;
        previous=dest;old=next;
    }
    if(!e && have_log)e=fat_remove(v,&log,false);
    if(!e && *moved)e=hints(v);
    return e;
}
