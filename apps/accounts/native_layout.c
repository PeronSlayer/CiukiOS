/* ACCOUNT identities and OWNER paths joined by the immutable CAFR/CBND map.
 * SPDX-License-Identifier: MIT */
#include "native_layout.h"
#include "../../src/kernel/fs/owner_layout.h"
#include "../../src/kernel/fs/owner.h"
#include "../../src/kernel/fs/path.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static int occupied(const struct nl_table *t,const char *name,const uint8_t *sfn,uint32_t uid)
{
    if(!t) return 0;
    if(t->kind!=NL_ALLOCATION) return -EINVAL;
    char candidate_short[13]={0}; if(sfn) nl_short_spelling(sfn,candidate_short);
    for(uint32_t i=0;i<t->count;i++) {
        struct nl_record r; struct nl_allocation a;
        int e=nl_table_record(t,i,&r); if(e) return e;
        e=nl_allocation_read(&r,&a); if(e) return e;
        char prior_short[13]; nl_short_spelling(a.short_name,prior_short);
        if(a.uid==uid || path_equal(a.folder,name) || path_equal(prior_short,name) ||
            (sfn && (!memcmp(a.short_name,sfn,11) || path_equal(a.folder,candidate_short)))) return -EEXIST;
    }
    return 0;
}
static int candidate(const struct nl_table *t,struct nl_allocation *a,const struct acct_layout_names *names)
{
    if(!nl_folder_name(a->folder,sizeof(a->folder))) return -EEXIST;
    int e=occupied(t,a->folder,0,a->uid); if(e) return e;
    e=names->candidate(names->ctx,a->folder,a->short_name); if(e) return e;
    if(!nl_short_name(a->short_name)) return -EIO;
    return occupied(t,a->folder,a->short_name,a->uid);
}
int acct_layout_allocate(const struct acct_record *r,const struct nl_allocation *identity,
                          const struct nl_table *retained,bool imported,
                          const struct acct_layout_names *names,struct nl_allocation *out)
{
    if(!r || !identity || !out || !names || !names->candidate || !acct_name_valid(r->name) ||
        !nl_padded(r->name,32) || r->uid!=identity->uid || identity->state==2) return -EINVAL;
    struct nl_allocation a=*identity;
    memset(a.login,0,sizeof(a.login)); memcpy(a.login,r->name,strlen(r->name));
    memset(a.folder,0,sizeof(a.folder)); memcpy(a.folder,r->name,strlen(r->name));
    int e=candidate(retained,&a,names);
    if(e==-EEXIST && imported) {
        memset(a.folder,0,sizeof(a.folder));
        int n=snprintf(a.folder,sizeof(a.folder),"%s-%08x",r->name,r->uid);
        if(n<0 || (size_t)n>=sizeof(a.folder)) return -ENAMETOOLONG;
        e=candidate(retained,&a,names);
    }
    if(e) return e;
    memset(a.root,0,sizeof(a.root));
    int n=snprintf(a.root,sizeof(a.root),"/CiukiOS/Users/%s",a.folder);
    if(n<0 || (size_t)n>=sizeof(a.root)) return -ENAMETOOLONG;
    uint8_t encoded[512]; size_t used=0; e=nl_allocation_encode(&a,encoded,sizeof(encoded),&used);
    if(!e) *out=a;
    return e;
}
struct generation_frame {
    struct acct_db accounts;
    struct owner_request request;
    struct nl_generation generation;
};
static int validate_generation(struct generation_frame *f,unsigned layout,struct nl_blob blob,
                                const struct nl_blob blobs[NL_BLOBS],const struct nl_identity *id)
{
    struct nl_generation *g=&f->generation;
    int e=nl_bundle_read(blob,blobs,id,&g->bundle); if(e) return e;
    struct acct_db *d=&f->accounts;
    e=acct_decode(d,0,blobs[NL_ACCOUNTS].data,blobs[NL_ACCOUNTS].bytes); if(e) return e;
    const uint8_t *account_digest=g->bundle.header.data+128;
    struct nl_owner_snapshot owner;
    e=owner_layout_read(blobs[NL_OWNERS],layout,d->sid,id->volume,d->generation,account_digest,&f->request,&owner);
    if(e) return e;
    const struct nl_table *t=&g->bundle.tables[NL_ALLOCATIONS-NL_ALIASES];
    if(t->count!=owner.count || !t->count || owner.high_uid<d->next_uid) return -EIO;
    unsigned matched=0;
    for(uint32_t i=0;i<t->count;i++) {
        struct nl_record r; struct nl_allocation a;
        e=nl_table_record(t,i,&r); if(e) return e;
        e=nl_allocation_read(&r,&a); if(e) return e;
        if(memcmp(a.sid,d->sid,12) || a.account_generation!=d->generation || memcmp(a.account_sha256,account_digest,32) ||
            (a.uid>=1000 && a.uid>=d->next_uid)) return -EIO;
        const uint8_t *o=owner_layout_profile(&owner,a.uid); if(!o) return -EIO;
        bool retired=nl_u32(o+4)==OWNER_RETIRE || (owner.stride==160 && nl_u32(o+144)==1);
        if(retired!=(a.state==2) || nl_u64(o+8)!=a.owner_key || nl_u64(o+16)!=a.owner_generation ||
            memcmp(o+40,layout?a.root:a.old_root,64)) return -EIO;
        unsigned j=0; while(j<d->count && d->records[j].uid!=a.uid) j++;
        if(j<d->count) { if(a.state==2) return -EIO; matched++; }
        else if(a.state!=2) return -EIO;
    }
    if(matched!=d->count) return -EIO;
    /* Fixed-user aliases are bound to retained allocations, including deleted
     * users. Templates contain no caller-supplied OWNER authority. L3 checks
     * cycles, object proofs, foreign mounts and physical shadowing. */
    const struct nl_table *aliases=&g->bundle.tables[NL_ALIASES-NL_ALIASES];
    for(uint32_t i=0;i<aliases->count;i++) {
        struct nl_record r; e=nl_table_record(aliases,i,&r); if(e) return e;
        const uint8_t *p=r.data;
        if(nl_u64(p+408)!=id->volume || nl_u64(p+416)!=id->volume) return -EIO;
        if(nl_u32(p+424)==2) {
            struct nl_allocation a; e=nl_allocation_find(&g->bundle,nl_u32(p+384),&a); if(e) return e;
            if(nl_u64(p+392)!=a.owner_key || nl_u64(p+400)!=a.owner_generation ||
                (a.state==2 && !(nl_u32(p+428)&1))) return -EIO;
        }
    }
    const struct nl_table *projections=&g->bundle.tables[NL_PROJECTIONS-NL_ALIASES];
    for(uint32_t i=0;i<projections->count;i++) {
        struct nl_record r; e=nl_table_record(projections,i,&r); if(e) return e;
        const struct nl_folder_definition *definition=nl_folder(nl_u32(r.data+68));
        bool personal=definition->path[0]=='P' && (!definition->path[1] || definition->path[1]=='/');
        if(personal!=(nl_u32(r.data+72)==1)) return -EIO;
        if(nl_u32(r.data+72)==1) {
            struct nl_allocation a; e=nl_allocation_find(&g->bundle,nl_u32(r.data+64),&a); if(e) return e;
            if(a.state!=1) return -EIO;
        }
    }
    memcpy(g->sid,d->sid,12); g->layout=layout; g->account_generation=d->generation;
    g->owner_generation=owner.generation; g->verified=true; return 0;
}
int acct_layout_generation(const struct acct_store *s,unsigned layout,struct nl_blob blob,
                            const struct nl_blob blobs[NL_BLOBS],const struct nl_identity *id,struct nl_generation *out)
{
    if(!s || !s->kernel.allocate || !s->kernel.deallocate || !out || !id || !id->volume || layout>1) return -EINVAL;
    struct generation_frame *f=acct_frame_alloc(&s->kernel,sizeof(*f)); if(!f) return -ENOMEM;
    int e=validate_generation(f,layout,blob,blobs,id);
    if(!e) *out=f->generation;
    acct_frame_free(&s->kernel,f,sizeof(*f)); return e;
}
