/* Private CTBL/CAFR publication through the account store's forward recovery.
 * Independent L0/L1 readers check these bytes; no kernel or SDK ABI changes.
 * SPDX-License-Identifier: MIT */
#include "../../src/shared/native_locations.h"
#include "../../src/shared/profile_legacy.h"
#define ACFR_MAX 32u
#define ACFR_BYTES (512u*(ACFR_MAX+1u))
#define ACFR_FILE "allocations"
static uint32_t acfr_crc(const uint8_t *p)
{
    uint32_t c=~0u;
    for(unsigned i=0;i<512;i++) {
        c^=i>=48 && i<52?0:p[i];
        for(unsigned k=0;k<8;k++) c=(c>>1)^(0xedb88320u & (0u-(c&1u)));
    }
    return ~c;
}
static void acfr_header(uint8_t *p,const char magic[4],uint64_t sequence,uint64_t volume,uint64_t generation,unsigned span)
{
    memcpy(p,magic,4);p[4]=1;p[6]=64;w32(p+8,512);w64(p+16,sequence);
    w64(p+24,volume);w64(p+32,generation);w64(p+40,generation);w32(p+52,span);w32(p+48,acfr_crc(p));
}
static int acfr_envelope(const uint8_t *p,const char magic[4],uint64_t volume,unsigned span)
{
    return !memcmp(p,magic,4) && p[4]==1 && !p[5] && p[6]==64 && !p[7] && a32(p+8)==512 &&
        !a32(p+12) && a64(p+16) && a64(p+24)==volume && a64(p+32)==a64(p+40) && a64(p+40) &&
        a32(p+48)==acfr_crc(p) && a32(p+52)==span && azero(p+56,8) && azero(p+64+span,448-span);
}
static int acfr_sfn(const uint8_t p[11])
{
    if(p[0]==' ') return 0;
    for(unsigned part=0;part<2;part++) {
        int tail=0;
        for(unsigned i=part?8:0;i<(part?11:8);i++) {
            unsigned c=p[i];if(c==' ') { tail=1;continue; }
            if(tail || !c || !((c>='A' && c<='Z') || (c>='0' && c<='9') || strchr("$%'-_@~`!()^#&",(int)c))) return 0;
        }
    }
    char base[9];unsigned length=0;while(length<8 && p[length]!=' ') { base[length]=(char)p[length];length++; }base[length]=0;
    if(!strcmp(base,"CON") || !strcmp(base,"PRN") || !strcmp(base,"AUX") || !strcmp(base,"NUL")) return 0;
    return !(length==4 && base[3]>='1' && base[3]<='9' && (!strncmp(base,"COM",3) || !strncmp(base,"LPT",3)));
}
static int acfr_legacy(const char *root)
{
    if(!*root) return 1;
    char padded[64]={0}; size_t n=strlen(root);
    if(n>=sizeof(padded)) return 0;
    memcpy(padded,root,n);
    if(nl_legacy_profile_id(padded,NULL)) return 1;
    if(strncmp(root,"/Windows/Profiles/",18)) return 0;
    const char *p=root+18;
    if(*p=='u') {
        if(strlen(++p)!=8) return 0;
        for(;*p;p++) if(!((*p>='0' && *p<='9') || (*p>='a' && *p<='f'))) return 0;
    } else {
        if(!*p) return 0;
        for(;*p;p++) if(*p<'0' || *p>'9') return 0;
    }
    return 1;
}
static int acfr_name_alias(const uint8_t *record,const uint8_t *other)
{
    if(other[189]!=' ') return 0; /* an extension cannot match a login component */
    char alias[64]={0};unsigned i=0;
    while(i<8 && other[181+i]!=' ') { alias[i]=(char)other[181+i];i++; }
    return acct_root_equal((const char *)record+140,alias);
}
static int acfr_validate(const uint8_t *p,size_t n,uint64_t volume)
{
    if(n<512 || !acfr_envelope(p,"CTBL",volume,56) || memcmp(p+64,"CAFR",4) ||
       a32(p+68)>ACFR_MAX || a32(p+72)!=512 || a32(p+76) || a64(p+80)!=n-512 ||
       n!=512u*(1u+a32(p+68))) return -EIO;
    uint8_t sum[32];sha256(p+512,n-512,sum);if(memcmp(sum,p+88,32)) return -EIO;
    for(unsigned i=0;i<a32(p+68);i++) {
        const uint8_t *r=p+512*(i+1);unsigned uid=a32(r+64),state=a32(r+68);
        if(!acfr_envelope(r,"CAFR",volume,288) || a64(r+16)!=a64(p+16) || a64(r+40)!=a64(p+40) ||
           !(uid==500 || uid==501 || (uid>=1000 && uid<UINT32_MAX)) || state<1 || state>3 ||
           !a64(r+72) || !a64(r+80) || !a64(r+88) || azero(r+96,12) ||
           !apadded(r+108,32) || !acct_name_valid((const char *)r+108) || !apadded(r+140,41) ||
           !acfr_sfn(r+181) || !apadded(r+192,64) || !nl_location_native_root((const char *)r+192) ||
           strcmp((const char *)r+140,(const char *)r+207) || !apadded(r+256,64) ||
           !acfr_legacy((const char *)r+256) || azero(r+320,32)) return -EIO;
        if(strcmp((const char *)r+108,(const char *)r+140)) {
            char fallback[41];int k=snprintf(fallback,sizeof(fallback),"%s-%08x",(const char *)r+108,uid);
            /* img53L: a login the folder rule cannot spell (bytes outside
             * ASCII, "..") has the u<uid> folder (acct_profile_root). */
            char plain[16];snprintf(plain,sizeof(plain),"u%08x",uid);
            if(k<0 || (size_t)k>=sizeof(fallback)) return -EIO;
            if(strcmp(fallback,(const char *)r+140) && strcmp(plain,(const char *)r+140)) return -EIO;
        }
        for(unsigned j=0;j<i;j++) {
            const uint8_t *a=p+512*(j+1);
            if(a32(a+64)>=uid || a64(a+72)==a64(r+72) || acct_root_equal((const char *)a+192,(const char *)r+192) ||
               !memcmp(a+181,r+181,11) || acfr_name_alias(a,r) || acfr_name_alias(r,a) ||
               (a[256] && r[256] && acct_root_equal((const char *)a+256,(const char *)r+256))) return -EIO;
        }
    }
    return 0;
}
static int acfr_store(struct acct_store *s,const struct acct_db *d,const struct acct_owner_reply *reply)
{
    int layout=acct_store_layout(s);if(layout<=0) return layout;
    if(!s->owner.profile_names) return -ENOSYS;
    uint8_t *old=s->kernel.allocate(s->kernel.ctx,ACFR_BYTES);
    uint8_t *next=s->kernel.allocate(s->kernel.ctx,ACFR_BYTES);
    uint8_t *account=s->kernel.allocate(s->kernel.ctx,ACCT_FILE_MAX);
    int e=(!old || !next || !account)?-ENOMEM:0;size_t n=0,bytes=0;uint64_t sequence=0;
    if(e) goto done;
    memset(next,0,ACFR_BYTES);
    e=acct_blob_read(s,ACFR_FILE,old,ACFR_BYTES,&n,&sequence);
    if(e==-ENOENT) { e=0;n=0; }
    if(!e && n) e=acfr_validate(old,n,s->volume);
    if(!e && n && (a64(old+16)!=sequence || a64(old+40)>d->generation)) e=-EIO;
    if(e) goto done;
    if(sequence==UINT64_MAX) { e=-EOVERFLOW;goto done; }
    unsigned count=n?a32(old+68):0;
    if(n) memcpy(next+512,old+512,n-512);
    uint8_t digest[32];e=acct_encode(d,0,account,ACCT_FILE_MAX,&bytes);
    if(e) goto done;
    sha256(account,bytes,digest);
    for(unsigned i=0;i<count;i++) w32(next+512*(i+1)+68,2);
    for(unsigned i=0;i<d->count;i++) {
        const struct acct_record *a=&d->records[i];unsigned j=0;
        while(j<count && a32(next+512*(j+1)+64)!=a->uid) j++;
        if(j==count && count==ACFR_MAX) { e=-ENOSPC;goto done; }
        uint8_t *r=next+512*(j+1);char root[64]={0};struct acct_owner_binding binding={0};
        e=s->owner.binding(s->owner.ctx,s->volume,a->uid,root,&binding);
        if(e) goto done;
        if(binding.uid!=a->uid || binding.volume!=s->volume || !binding.key || !binding.generation ||
           binding.action==ACCT_OWNER_RETIRE || !acct_profile_root_valid(root)) { e=-EIO;goto done; }
        /* A retained G32 import may still have a legacy committed root on
         * layout 1. OWNER reserves it; never invent a not-yet-allocated SFN. */
        if(!nl_location_native_root(root)) {
            if(j<count) { e=-EIO;goto done; }
            continue;
        }
        if(j<count) {
            if(a32(r+68)==2 && (n<512u*(j+2u) || a32(old+512*(j+1)+68)==2)) { e=-EIO;goto done; }
            if(a64(r+72)!=binding.key || strcmp((const char *)r+192,root) || memcmp(r+96,d->sid,12)) { e=-EIO;goto done; }
        } else {
            uint8_t short_name[11];char old_root[64]={0};
            int active=s->kernel.active_uid(s->kernel.ctx,a->uid);
            if(active) { e=active<0?active:-EBUSY;goto done; }
            e=s->owner.profile_names(s->owner.ctx,root,short_name,old_root);if(e) goto done;
            if(!acfr_sfn(short_name) || !apadded(old_root,64)) { e=-EIO;goto done; }
            w32(r+64,a->uid);w64(r+72,binding.key);
            for(unsigned k=0;k<3;k++) w32(r+96+4*k,d->sid[k]);
            memcpy(r+108,a->name,32);strcpy((char *)r+140,root+15);memcpy(r+181,short_name,11);
            memcpy(r+192,root,64);memcpy(r+256,old_root,64);count++;
        }
        w32(r+68,1);w64(r+80,binding.generation);
    }
    for(unsigned i=1;i<count;i++) {
        unsigned j=i;uint8_t record[512];memcpy(record,next+512*(i+1),512);
        while(j && a32(next+512*j+64)>a32(record+64)) { memcpy(next+512*(j+1),next+512*j,512);j--; }
        memcpy(next+512*(j+1),record,512);
    }
    for(unsigned i=0;i<count;i++) {
        uint8_t *r=next+512*(i+1);w64(r+88,d->generation);memcpy(r+320,digest,32);
        if(reply && a32(r+68)==2) for(unsigned k=0;k<reply->count;k++)
            if(reply->results[k].uid==a32(r+64) && reply->results[k].action==ACCT_OWNER_RETIRE) {
                if(reply->results[k].key!=a64(r+72)) { e=-EIO;goto done; }
                w64(r+80,reply->results[k].generation);
            }
        acfr_header(r,"CAFR",sequence+1,s->volume,d->generation,288);
    }
    memcpy(next+64,"CAFR",4);w32(next+68,count);w32(next+72,512);w64(next+80,512u*count);
    sha256(next+512,512u*count,next+88);acfr_header(next,"CTBL",sequence+1,s->volume,d->generation,56);
    bytes=512u*(count+1u);e=acfr_validate(next,bytes,s->volume);if(e) goto done;
    if(n==bytes && a64(old+40)==d->generation) {
        int same=1;
        for(unsigned i=0;i<count;i++) if(memcmp(old+512*(i+1)+64,next+512*(i+1)+64,448)) same=0;
        if(same) goto done;
    }
    e=acct_blob_write(s,ACFR_FILE,next,bytes,&sequence);
done:
    if(old) { acct_wipe(old,ACFR_BYTES);s->kernel.deallocate(s->kernel.ctx,old,ACFR_BYTES); }
    if(next) { acct_wipe(next,ACFR_BYTES);s->kernel.deallocate(s->kernel.ctx,next,ACFR_BYTES); }
    if(account) { acct_wipe(account,ACCT_FILE_MAX);s->kernel.deallocate(s->kernel.ctx,account,ACCT_FILE_MAX); }
    return e;
}
int acct_store_allocations(struct acct_store *s,const struct acct_db *d)
{ return acfr_store(s,d,NULL); }
