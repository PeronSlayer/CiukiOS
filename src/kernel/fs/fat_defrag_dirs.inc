/* Directory relocation clones a complete subtree before one parent entry
 * publication. Thus every '.'/'..' and child pointer is valid on either side
 * of a cut; only directory clusters are reclaimed, never shared file data.
 * Included by fat.c. SPDX-License-Identifier: GPL-2.0-only */
#define DEFRAG_DIR_PAGE 252u
struct defrag_dir { uint32_t old, fresh, count; };
struct defrag_dir_page {
    struct defrag_dir_page *next;
    unsigned used;
    struct defrag_dir dirs[DEFRAG_DIR_PAGE];
};
_Static_assert(sizeof(struct defrag_dir_page)<=4096,"directory relocation plan page");
static struct defrag_dir *defrag_dir_find(struct defrag_dir_page *p,uint32_t old)
{
    for(;p;p=p->next)for(unsigned i=0;i<p->used;i++)if(p->dirs[i].old==old)return &p->dirs[i];
    return NULL;
}
static int defrag_dir_add(struct fat_volume *v,struct defrag_dir_page **pages,uint32_t old)
{
    if(defrag_dir_find(*pages,old))return -FS_EIO;
    struct defrag_dir_page *p=*pages;
    if(!p || p->used==DEFRAG_DIR_PAGE) {
        p=fs_page_alloc();if(!p)return -FS_ENOMEM;
        memset(p,0,sizeof(*p));p->next=*pages;*pages=p;
    }
    struct defrag_dir *d=&p->dirs[p->used++];d->old=old;
    bool fragmented;return defrag_chain(v,old,&d->count,&fragmented,NULL,0);
}
static int defrag_directory_step(struct fat_volume *v,uint32_t ordinal,uint64_t expected,bool *moved)
{
    if(expected!=v->mutation_sequence)return -FS_EAGAIN;
    int e=writable(v);if(e)return e;
    struct {uint32_t dir,cursor;} stack[SCAN_DEPTH]={{0}};
    unsigned depth=1,index=0;
    struct fat_entry selected={0};bool found=false;
    while(depth && !found) {
        struct fat_entry f;e=fat_next(v,stack[depth-1].dir,&stack[depth-1].cursor,&f);
        if(e==-FS_ENOENT){depth--;continue;}if(e)return e;
        if(!(f.attr&FAT_ATTR_DIR) || path_equal(f.alias,".") || path_equal(f.alias,".."))continue;
        if(index++==ordinal){selected=f;found=true;break;}
        if(depth==SCAN_DEPTH)return -FS_EIO;
        stack[depth].dir=f.first;stack[depth++].cursor=0;
    }
    if(!found)return 1;
    *moved=false;
    uint32_t count;bool fragmented;
    if((e=defrag_chain(v,selected.first,&count,&fragmented,NULL,0)))return e;
    uint32_t free_first=0;
    for(uint32_t c=2;c<selected.first;c++) {uint32_t n;if((e=fat_get_cluster(v,c,&n)))return e;if(!n){free_first=c;break;}}
    if(!fragmented && !free_first)return 0;
    struct defrag_dir_page *pages=NULL;
    e=defrag_dir_add(v,&pages,selected.first);
    depth=1;stack[0].dir=selected.first;stack[0].cursor=0;
    while(!e && depth) {
        fs_service();struct fat_entry f;
        e=fat_next(v,stack[depth-1].dir,&stack[depth-1].cursor,&f);
        if(e==-FS_ENOENT){depth--;e=0;continue;}if(e)break;
        if(!(f.attr&FAT_ATTR_DIR) || path_equal(f.alias,".") || path_equal(f.alias,".."))continue;
        if(depth==SCAN_DEPTH){e=-FS_EIO;break;}
        e=defrag_dir_add(v,&pages,f.first);
        stack[depth].dir=f.first;stack[depth++].cursor=0;
    }
    /* fx-resizeowner: a tree holding a directory whose first cluster is a
     * durable identity (OWNER proofs) stays where it is. The drive is
     * reserved for this step, so no proof is taken of it meanwhile.
     * fx-inuse round 3: so does a tree holding a restart-pinned folder or
     * the folder of a restart-pinned entry (no pin is marked meanwhile:
     * the check that marks one reserves the drive first). */
    bool pinned=false;
    for(struct defrag_dir_page *p=pages;!e && !pinned && (v->pinned_dir || v->pin_slots) && p;p=p->next)
        for(unsigned i=0;i<p->used && !pinned;i++)
            pinned=(v->pinned_dir && v->pinned_dir(v->pinned_ctx,v,p->dirs[i].old)) || defrag_pinned_dir(v,p->dirs[i].old);
    if(pinned) {
        while(pages){struct defrag_dir_page *next=pages->next;fs_page_free(pages);pages=next;}
        return 0;
    }
    uint32_t total=0;
    for(struct defrag_dir_page *p=pages;!e && p;p=p->next)for(unsigned i=0;i<p->used;i++) {
        if(total>v->free_clusters || p->dirs[i].count>v->free_clusters-total){e=-FS_ENOSPC;break;}
        total+=p->dirs[i].count;
    }
    if(e==-FS_ENOSPC)e=0; /* no publication; insufficient temporary space */
    else if(!e) {
        v->next_free=free_first ? free_first : 2;
        /* Reserve every fresh chain before copying references to it. */
        for(struct defrag_dir_page *p=pages;!e && p;p=p->next)for(unsigned i=0;!e && i<p->used;i++)
            e=allocate(v,p->dirs[i].count,true,&p->dirs[i].fresh);
        uint8_t sector[512];
        for(struct defrag_dir_page *p=pages;!e && p;p=p->next)for(unsigned i=0;!e && i<p->used;i++) {
            struct defrag_dir *d=&p->dirs[i];uint32_t old=d->old,fresh=d->fresh;
            for(uint32_t j=0;!e && j<d->count;j++) {
                fs_service();
                for(unsigned s=0;!e && s<v->spc;s++) {
                    e=readsec(v,cluster_sector(v,old)+s,sector);
                    for(unsigned at=0;!e && at<512;at+=32) {
                        uint8_t *b=sector+at;
                        if(!b[0] || b[0]==0xe5 || b[11]==15 || !(b[11]&FAT_ATTR_DIR))continue;
                        uint32_t first=fs_rd16(b+26)|(v->type==32 ? (uint32_t)fs_rd16(b+20)<<16 : 0);
                        struct defrag_dir *target=defrag_dir_find(pages,first);
                        if(target) {fs_wr16(b+26,(uint16_t)target->fresh);if(v->type==32)fs_wr16(b+20,(uint16_t)(target->fresh>>16));}
                    }
                    if(!e)e=writesec(v,cluster_sector(v,fresh)+s,sector);
                }
                if(!e)e=fat_get_cluster(v,old,&old);
                if(!e)e=fat_get_cluster(v,fresh,&fresh);
            }
        }
        if(!e)e=barrier(v);
        if(!e) {selected.first=defrag_dir_find(pages,selected.first)->fresh;e=update(v,&selected);}
        if(!e) {
            *moved=true;
            for(struct defrag_dir_page *p=pages;!e && p;p=p->next)for(unsigned i=0;!e && i<p->used;i++)e=release_chain(v,p->dirs[i].old);
            if(!e)e=hints(v);
        }
        /* On an I/O error, either parent image may be durable. Retain both
         * directory chains for mount recovery rather than guessing which. */
    }
    while(pages){struct defrag_dir_page *next=pages->next;fs_page_free(pages);pages=next;}
    return e;
}
