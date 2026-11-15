/* Both existing OWNER snapshot codecs, checked without mutating their bytes.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include "owner_layout.h"
#include "owner.h"
#include "path.h"
#include <ciuki/sha256.h>

static bool uid_valid(uint32_t uid)
{ return uid==500 || uid==501 || (uid>=1000 && uid<UINT32_MAX); }
static int record_valid(const uint8_t *p,unsigned layout,bool profile,unsigned stride,
                        uint64_t volume,uint64_t generation,uint64_t key,uint64_t locator)
{
    uint32_t uid=nl_u32(p),action=nl_u32(p+4);
    if((!uid_valid(uid) && (profile || uid)) || (action!=OWNER_CREATE && action!=OWNER_RETIRE && action!=OWNER_KEEP) ||
        !nl_u64(p+8) || nl_u64(p+8)>key || !nl_u64(p+16) || nl_u64(p+16)>generation ||
        nl_u64(p+24)!=volume || !nl_u64(p+32) || nl_u64(p+32)>locator || !nl_zero(p+104,8)) return -EIO;
    if(profile) {
        if(layout ? !nl_native_root((const char *)p+40) : !nl_legacy_root((const char *)p+40)) return -EIO;
    } else if(!nl_path((const char *)p+40,64,false) || p[40]!='/' || !p[41] || nl_text_has((const char *)p+41,"/")) return -EIO;
    if(stride==160 && (nl_u32(p+144)>1 || !nl_zero(p+148,12) || (!profile && nl_zero(p+112,32)))) return -EIO;
    return 0;
}
static int reply_valid(const uint8_t *p,size_t n,const struct owner_request *q,uint64_t generation,unsigned state)
{
    if(n!=96+32*(size_t)q->count || nl_u32(p)!=1 || nl_u32(p+4)!=96 || nl_u32(p+8)!=state ||
        nl_u32(p+12)!=q->count || memcmp(p+16,q->sid,12) || nl_u32(p+28) || nl_u64(p+32)!=q->volume ||
        nl_u64(p+40)!=q->transaction || nl_u64(p+48)!=generation || !nl_zero(p+56,8) || memcmp(p+64,q->digest,32)) return -EIO;
    for(unsigned i=0;i<q->count;i++) {
        const uint8_t *r=p+96+32*i; const struct owner_binding *b=&q->bindings[i];
        if(nl_u32(r)!=b->uid || nl_u32(r+4)!=i || !nl_u64(r+8) ||
            (b->action!=OWNER_CREATE && nl_u64(r+8)!=b->key) ||
            nl_u64(r+16)!=(b->action==OWNER_KEEP?b->generation:generation) || nl_u32(r+24)!=b->action || nl_u32(r+28)) return -EIO;
    }
    return 0;
}
int owner_layout_read(struct nl_blob blob,unsigned layout,const uint32_t sid[3],uint64_t volume,
                      uint64_t account_generation,const uint8_t account_sha256[32],
                      struct owner_request *q,struct nl_owner_snapshot *out)
{
    const uint8_t *p=blob.data; size_t n=blob.bytes;
    if(!p || !q || !out || !sid || !account_sha256 || layout>1 || n<160 || !volume || !account_generation) return -EINVAL;
    bool store=!memcmp(p,"CIUKIOWN",8),checkpoint=!memcmp(p,"CIUKIOCP",8);
    unsigned version=nl_u32(p+8),header=store?224:160,stride=store?160:112;
    if((!store && !checkpoint) || (store ? version!=1 : (version!=1 && version!=2)) ||
        n<header || nl_u32(p+12)!=header || memcmp(p+24,sid,12) || nl_u64(p+40)!=volume) return -EIO;
    uint32_t count=nl_u32(p+(store?36:16)),roots=nl_u32(p+(store?108:140)),receipts=nl_u32(p+(store?112:20));
    uint64_t generation=nl_u64(p+(store?48:96)),high=nl_u64(p+(store?56:104));
    uint64_t key=nl_u64(p+(store?64:112)),locator=nl_u64(p+(store?72:120));
    uint64_t floor=nl_u64(p+(store?88:48)),transaction=nl_u64(p+(store?80:128));
    if(!generation || generation>high || !floor || floor>transaction || account_generation>transaction ||
        count>32 || roots>256 || receipts>(store?1024u:256u)) return -EIO;
    size_t at=header;
    if(store) {
        uint8_t sum[32],zero[32]={0}; struct sha256_ctx hash;
        sha256_init(&hash); sha256_update(&hash,p,128); sha256_update(&hash,zero,32);
        sha256_update(&hash,p+160,n-160); sha256_final(&hash,sum);
        if(memcmp(sum,p+128,32) || !nl_u64(p+16) || nl_u32(p+124) || nl_u32(p+172) || nl_u32(p+188) ||
            nl_u64(p+176)!=account_generation || memcmp(p+192,account_sha256,32) || nl_u64(p+96)>transaction ||
            nl_u32(p+120)>2 || nl_u32(p+104)<1000) return -EIO;
        if(nl_u32(p+116)!=UINT32_MAX || nl_u64(p+160) || nl_u32(p+168) || nl_u32(p+184) || nl_u32(p+120)==1) return -EBUSY;
        if(nl_u32(p+120)==2) {
            unsigned op;
            if(n-at<160 || owner_request_decode_layout(q,&op,p+at,160,layout) || op!=OWNER_CHECKPOINT ||
                memcmp(q->sid,sid,12) || q->volume!=volume || q->transaction!=floor ||
                q->accounts_generation>account_generation) return -EIO;
            at+=160;
        }
    } else if(nl_u32(p+36) || nl_u64(p+56)!=account_generation || memcmp(p+64,account_sha256,32) ||
        (version==1 ? !nl_zero(p+140,20) : (!roots || !nl_zero(p+144,16))) || nl_u32(p+136)<1000) return -EIO;
    if((size_t)count*stride>n-at) return -EIO;
    const uint8_t *profiles=p+at; at+=(size_t)count*stride;
    if((size_t)roots*160>n-at) return -EIO;
    const uint8_t *root_records=p+at; at+=(size_t)roots*160;
    for(unsigned i=0;i<count+roots;i++) {
        bool profile=i<count;
        const uint8_t *r=profile?profiles+(size_t)i*stride:root_records+(size_t)(i-count)*160;
        int e=record_valid(r,layout,profile,profile?stride:160,volume,profile?generation:high,key,locator); if(e) return e;
        if(checkpoint && nl_u32(r+4)!=OWNER_CREATE && nl_u32(r+4)!=OWNER_RETIRE) return -EIO;
        if(checkpoint && !profile && !nl_zero(r+144,16)) return -EIO;
        if(profile && i && nl_u32(r-stride)>=nl_u32(r)) return -EIO;
        for(unsigned j=0;j<i;j++) {
            const uint8_t *a=j<count?profiles+(size_t)j*stride:root_records+(size_t)(j-count)*160;
            if(nl_u64(a+8)==nl_u64(r+8) || nl_u64(a+32)==nl_u64(r+32) ||
                (profile && path_equal((const char *)a+40,(const char *)r+40))) return -EIO;
        }
    }
    uint64_t prior=floor;
    for(unsigned i=0;i<receipts;i++) {
        unsigned op,state; size_t bytes,reply_bytes=0; uint64_t g,owner_g;
        if(store) {
            if(n-at<32) return -EIO;
            g=nl_u64(p+at); owner_g=nl_u64(p+at+8); state=nl_u32(p+at+16);
            unsigned c=nl_u32(p+at+20); bytes=nl_u32(p+at+24);
            if(!c || c>32 || bytes!=160+128*c || nl_u32(p+at+28)) return -EIO;
            reply_bytes=32*c; at+=32;
        } else {
            if(n-at<8) return -EIO;
            bytes=nl_u32(p+at); reply_bytes=nl_u32(p+at+4); at+=8;
            g=0; owner_g=0; state=0;
        }
        if(bytes>n-at || reply_bytes>n-at-bytes || owner_request_decode_layout(q,&op,p+at,bytes,layout) ||
            memcmp(q->sid,sid,12) || q->volume!=volume || !q->count || q->transaction<=prior || q->transaction>transaction) return -EIO;
        if(!store) {
            if(reply_bytes<96) return -EIO;
            state=nl_u32(p+at+bytes+8); owner_g=nl_u64(p+at+bytes+48); g=q->transaction;
        }
        if(g!=q->transaction || !owner_g || owner_g>high || (state!=OWNER_COMMITTED && state!=OWNER_ABORTED)) return -EIO;
        if(store) {
            for(unsigned j=0;j<q->count;j++) {
                const uint8_t *r=p+at+bytes+32*j;
                if(nl_u32(r)!=q->bindings[j].uid || nl_u32(r+4)!=j || !nl_u64(r+8) || nl_u64(r+8)>key ||
                    (q->bindings[j].action!=OWNER_CREATE && nl_u64(r+8)!=q->bindings[j].key) ||
                    nl_u64(r+16)!=(q->bindings[j].action==OWNER_KEEP?q->bindings[j].generation:owner_g) ||
                    nl_u32(r+24)!=q->bindings[j].action || nl_u32(r+28)) return -EIO;
            }
        } else {
            if(reply_valid(p+at+bytes,reply_bytes,q,owner_g,state)) return -EIO;
            for(unsigned j=0;j<q->count;j++) if(nl_u64(p+at+bytes+96+32*j+8)>key) return -EIO;
        }
        prior=g; at+=bytes+reply_bytes;
    }
    if(at!=n) return -EIO;
    *out=(struct nl_owner_snapshot){profiles,count,stride,generation,nl_u32(p+(store?104:136))}; return 0;
}
const uint8_t *owner_layout_profile(const struct nl_owner_snapshot *s,uint32_t uid)
{
    if(!s) return 0;
    for(unsigned i=0;i<s->count;i++) {
        const uint8_t *p=s->profiles+(size_t)i*s->stride; if(nl_u32(p)==uid) return p;
    }
    return 0;
}
