/* Immutable borrowed table views; no allocation, storage I/O or activation.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include "native_layout.h"
#include "path.h"
#include <ciuki/sha256.h>

static const enum nl_kind table_kinds[4]={NL_ALIAS,NL_ALLOCATION,NL_POLICY,NL_PROJECTION};
static const char table_magic[4][5]={"CALI","CAFR","CPOL","CPRJ"};
static int folded_compare(const char *a,const char *b)
{
    while(*a && *b) {
        uint16_t x,y;
        if(path_decode(&a,&x) || path_decode(&b,&y)) return 0; /* already validated */
        x=path_upper(x); y=path_upper(y); if(x!=y) return x<y?-1:1;
    }
    return *a?1:*b?-1:0;
}
static int alias_compare(const uint8_t *a,const uint8_t *b)
{
    int c=folded_compare((const char *)a+64,(const char *)b+64); if(c) return c;
    const unsigned fields[]={424,384,392};
    for(unsigned i=0;i<3;i++) {
        uint64_t x=i==2?nl_u64(a+fields[i]):nl_u32(a+fields[i]);
        uint64_t y=i==2?nl_u64(b+fields[i]):nl_u32(b+fields[i]);
        if(x!=y) return x<y?-1:1;
    }
    return 0;
}
int nl_table_record(const struct nl_table *t,uint32_t i,struct nl_record *out)
{
    if(!t || i>=t->count) return -ENOENT;
    return nl_record_read(t->kind,t->records+(size_t)i*512,512,&t->header.identity,out);
}
int nl_table_read(enum nl_kind kind,struct nl_blob blob,const struct nl_identity *id,struct nl_table *out)
{
    if(!out || blob.bytes<512 || !blob.data) return -EINVAL;
    unsigned k=0; while(k<4 && table_kinds[k]!=kind) k++;
    if(k==4) return -EINVAL;
    struct nl_table t={.kind=kind};
    int e=nl_record_read(NL_TABLE,blob.data,512,id,&t.header); if(e) return e;
    const uint8_t *p=blob.data; t.count=nl_u32(p+68); t.records=p+512;
    if(memcmp(p+64,table_magic[k],4) || nl_u64(p+80)!=blob.bytes-512) return -EIO;
    uint8_t sum[32]; sha256(t.records,blob.bytes-512,sum); if(memcmp(sum,p+88,32)) return -EIO;
    unsigned exceptions=0;
    for(uint32_t i=0;i<t.count;i++) {
        struct nl_record r; e=nl_table_record(&t,i,&r); if(e) return e;
        const uint8_t *b=r.data;
        if(kind==NL_ALIAS && i && alias_compare(b-512,b)>=0) return -EIO;
        if(kind==NL_ALLOCATION) {
            if(i && nl_u32(b-512+64)>=nl_u32(b+64)) return -EIO;
            for(uint32_t j=0;j<i;j++) {
                const uint8_t *a=t.records+(size_t)j*512;
                char sa[13],sb[13]; nl_short_spelling(a+181,sa); nl_short_spelling(b+181,sb);
                if(nl_u64(a+72)==nl_u64(b+72) || path_equal((const char *)a+192,(const char *)b+192) ||
                    !memcmp(a+181,b+181,11) || path_equal((const char *)a+140,sb) ||
                    path_equal((const char *)b+140,sa)) return -EIO;
                if(!nl_zero(a+256,64) && !nl_zero(b+256,64) && path_equal((const char *)a+256,(const char *)b+256)) return -EIO;
            }
        }
        if(kind==NL_POLICY && nl_u32(b+228)==2 && ++exceptions>4096) return -ENOSPC;
        if(kind==NL_PROJECTION) for(uint32_t j=0;j<i;j++) {
            const uint8_t *a=t.records+(size_t)j*512;
            if(nl_u32(a+64)==nl_u32(b+64) && nl_u32(a+68)==nl_u32(b+68) && nl_u32(a+72)==nl_u32(b+72)) return -EIO;
        }
    }
    *out=t; return 0;
}
int nl_bundle_read(struct nl_blob blob,const struct nl_blob blobs[NL_BLOBS],const struct nl_identity *id,struct nl_bundle *out)
{
    if(!blobs || !out) return -EINVAL;
    struct nl_bundle b={0}; int e=nl_record_read(NL_BUNDLE,blob.data,blob.bytes,id,&b.header); if(e) return e;
    for(unsigned i=0;i<NL_BLOBS;i++) {
        const uint8_t *d=b.header.data+64+104*i; uint8_t sum[32];
        if(!blobs[i].data || nl_u64(d+96)!=blobs[i].bytes) return -EIO;
        sha256(blobs[i].data,blobs[i].bytes,sum); if(memcmp(sum,d+64,32)) return -EIO;
        b.blobs[i]=blobs[i];
        if(i>=NL_ALIASES) {
            e=nl_table_read(table_kinds[i-NL_ALIASES],blobs[i],&b.header.identity,&b.tables[i-NL_ALIASES]);
            if(e) return e;
        }
    }
    *out=b; return 0;
}
int nl_allocation_find(const struct nl_bundle *b,uint32_t uid,struct nl_allocation *out)
{
    if(!b || !out) return -EINVAL;
    const struct nl_table *t=&b->tables[NL_ALLOCATIONS-NL_ALIASES];
    uint32_t low=0,high=t->count;
    while(low<high) {
        uint32_t mid=low+(high-low)/2;
        uint32_t found=nl_u32(t->records+(size_t)mid*512+64);
        if(found<uid) low=mid+1; else high=mid;
    }
    if(low==t->count || nl_u32(t->records+(size_t)low*512+64)!=uid) return -ENOENT;
    struct nl_record r; int e=nl_table_record(t,low,&r); return e?e:nl_allocation_read(&r,out);
}
