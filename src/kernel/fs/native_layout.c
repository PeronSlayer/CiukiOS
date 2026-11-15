/* Revision-1 bounded storage protocol, deliberately independent of path views.
 * Research/decisions: docs/validation/native-layout-l2.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include "native_layout.h"
#include <ciuki/sha256.h>

uint64_t nl_get64(const uint8_t *p) { return fs_rd32(p)|(uint64_t)fs_rd32(p+4)<<32; }
void nl_put64(uint8_t *p,uint64_t x) { fs_wr32(p,(uint32_t)x);fs_wr32(p+4,(uint32_t)(x>>32)); }
static const char *const magic[]={"CLAY","CJCP","CINT","CBND"};
static const uint32_t lengths[]={512,512,NL_INTENT_BYTES,4096};
static const uint32_t ends[]={352,200,63232,688};
static bool zero(const uint8_t *p,size_t n) {
    for (size_t i=0;i<n;i++) if (p[i]) return false;
    return true;
}
static uint32_t crc(const uint8_t *p,size_t n) {
    uint32_t x=UINT32_MAX;
    for (size_t i=0;i<n;i++) {
        x^=i>=48 && i<52 ? 0 : p[i];
        for (unsigned b=0;b<8;b++) x=(x>>1)^(0xedb88320u&(0u-(x&1)));
    }
    return ~x;
}
static bool wire_path(const uint8_t *p,unsigned n) {
    if (*p!='/') return false;
    unsigned at=1,component=1;
    for (;at<n && p[at];at++) {
        if (p[at]<32 || p[at]==':' || p[at]=='\\') return false;
        if (p[at]=='/') {
            if (at==component || (at-component==1 && p[component]=='.') ||
                (at-component==2 && p[component]=='.' && p[component+1]=='.')) return false;
            component=at+1;
        }
    }
    if (at==n || at==component || (at-component==1 && p[component]=='.') ||
        (at-component==2 && p[component]=='.' && p[component+1]=='.')) return false;
    /* Use the production UTF-8/name decoder, with the wire's smaller bound. */
    unsigned begin=1;
    for (unsigned i=1;i<=at;i++) if (i==at || p[i]=='/') {
        char name[160]; uint16_t u[256];unsigned units;
        if (i-begin>=sizeof(name)) return false;
        memcpy(name,p+begin,i-begin);name[i-begin]=0;
        if (path_validate_name(name,u,&units)) return false;
        begin=i+1;
    }
    return zero(p+at,n-at);
}
static bool masked(const uint8_t *p,unsigned b) { return (p[16+b/8]&(1u<<(b%8)))!=0; }
static bool owning(const uint8_t *p) { return p[0] && p[0]!=0xe5 && p[11]!=15 && !(p[11]&FAT_ATTR_VOLUME); }
static int envelope(const uint8_t *p,size_t n,const char *m,unsigned end,uint64_t volume) {
    if (n<64 || memcmp(p,m,4) || fs_rd16(p+4)!=1 || fs_rd16(p+6)!=64 ||
        fs_rd32(p+8)!=n || fs_rd32(p+12) || !nl_get64(p+16) || !nl_get64(p+24) ||
        nl_get64(p+24)!=volume || !nl_get64(p+40) || fs_rd32(p+52)!=end-64 ||
        !zero(p+56,8) || !zero(p+end,n-end) || crc(p,n)!=fs_rd32(p+48)) return -FS_EUCLEAN;
    return 0;
}
int nl_validate(enum nl_kind k,const uint8_t *p,size_t n,uint64_t volume) {
    if ((unsigned)k>NL_BUNDLE || !p || n!=lengths[k]) return -FS_EINVAL;
    int e=envelope(p,n,magic[k],ends[k],volume);if (e) return e;
    if (k==NL_SELECTOR || k==NL_CHECKPOINT) {
        unsigned state=fs_rd32(p+72), direction=fs_rd32(p+76);
        if (state<NL_OLD || state>NL_FINALIZED || direction>2) return -FS_EUCLEAN;
        if ((state<=NL_BRIDGE_STAGED || state==NL_TRIAL_NEW || state==NL_CONFIRMED_NEW || state==NL_FINALIZED) && direction)
            return -FS_EUCLEAN;
        if (state>=NL_PREPARED && state<=NL_METADATA_READY && direction!=1) return -FS_EUCLEAN;
        if ((state==NL_ROLLBACK_REQUESTED || state==NL_ROLLING_BACK) && direction!=2) return -FS_EUCLEAN;
        if (state>=NL_PREPARED && !nl_get64(p+32)) return -FS_EUCLEAN;
    }
    if (k==NL_SELECTOR) {
        unsigned state=fs_rd32(p+72),layout=fs_rd32(p+64);
        if (layout>1 || fs_rd32(p+68)!=1 || !nl_get64(p+80) ||
            (nl_get64(p+88) && nl_get64(p+88)>=nl_get64(p+40)) ||
            (state<=NL_METADATA_READY && layout) ||
            ((state==NL_TRIAL_NEW || state==NL_CONFIRMED_NEW) && layout!=1) ||
            zero(p+96,32) || zero(p+160,32) || zero(p+192,32) ||
            !wire_path(p+224,64) || !wire_path(p+288,64)) return -FS_EUCLEAN;
    } else if (k==NL_CHECKPOINT) {
        uint64_t pending=nl_get64(p+80),settled=nl_get64(p+88);
        unsigned count=fs_rd32(p+100);
        if (fs_rd32(p+64) || fs_rd32(p+68)!=1 || count>NL_LOG_MAX ||
            fs_rd32(p+96)>count || (pending && (pending<=settled || !count)) ||
            (!count && (pending || settled)) || (count && !pending && !settled)) return -FS_EUCLEAN;
        if (pending && fs_rd32(p+72)!=NL_MOVING && fs_rd32(p+72)!=NL_ROLLING_BACK) return -FS_EUCLEAN;
    } else if (k==NL_INTENT) {
        unsigned op=fs_rd32(p+64),count=fs_rd32(p+76);
        if (!nl_get64(p+32) || op<1 || op>3 || fs_rd32(p+68)!=op || fs_rd32(p+72)!=1 ||
            !count || count>NL_PATCH_MAX || !nl_get64(p+80) || !nl_get64(p+88) ||
            !nl_get64(p+112) || zero(p+448,32) || !wire_path(p+128,160) || !wire_path(p+288,160) ||
            !zero(p+512+count*NL_PATCH_BYTES,62720-count*NL_PATCH_BYTES)) return -FS_EUCLEAN;
        uint8_t digest[32];sha256(p+512,count*NL_PATCH_BYTES,digest);
        if (memcmp(digest,p+480,32)) return -FS_EUCLEAN;
        for (unsigned i=0;i<count;i++) {
            const uint8_t *a=p+512+i*NL_PATCH_BYTES;
            unsigned role=fs_rd32(a+8);
            if (!nl_get64(a) || role<1 || role>4 || fs_rd32(a+12)!=512 ||
                zero(a+16,64) || !zero(a+80,16) || (op==1 && role>2) || (op==2 && role==2)) return -FS_EUCLEAN;
            for (unsigned j=0;j<i;j++) if (nl_get64(a)==nl_get64(p+512+j*NL_PATCH_BYTES)) return -FS_EUCLEAN;
            for (unsigned b=0;b<512;b++) if (!masked(a,b) && a[96+b]!=a[608+b]) return -FS_EUCLEAN;
        }
    } else {
        for (unsigned i=0;i<6;i++) {
            const uint8_t *d=p+64+i*104;
            if (!wire_path(d,64) || zero(d+64,32) || !nl_get64(d+96)) return -FS_EUCLEAN;
            for (unsigned j=0;j<i;j++) if (!memcmp(d,p+64+j*104,64)) return -FS_EUCLEAN;
        }
    }
    return 0;
}
int nl_seal(enum nl_kind k,uint8_t *p,size_t n) {
    if ((unsigned)k>NL_BUNDLE || n!=lengths[k] || !p) return -FS_EINVAL;
    memcpy(p,magic[k],4);fs_wr16(p+4,1);fs_wr16(p+6,64);fs_wr32(p+8,(uint32_t)n);
    fs_wr32(p+12,0);fs_wr32(p+52,ends[k]-64);memset(p+56,0,8);
    if (k==NL_INTENT) {
        unsigned count=fs_rd32(p+76);if (!count || count>NL_PATCH_MAX) return -FS_EINVAL;
        sha256(p+512,count*NL_PATCH_BYTES,p+480);
    }
    fs_wr32(p+48,crc(p,n));
    return nl_validate(k,p,n,nl_get64(p+24));
}
static int failed(struct nl_journal *j,int e) { j->poisoned=true;j->opened=false;return e ? e : -FS_EUCLEAN; }
/* Unknown intact format/foreign identity is evidence, never a torn candidate. */
static bool hostile(const uint8_t *p,uint64_t volume) {
    return !zero(p,512) && crc(p,512)==fs_rd32(p+48) &&
        (fs_rd16(p+4)!=1 || nl_get64(p+24)!=volume);
}
static int pair(struct nl_journal *j,enum nl_file base,enum nl_kind kind,uint8_t out[512],unsigned *slot) {
    uint8_t a[512],b[512];
    int e=j->io.read(j->io.ctx,base,0,a,512);if (e) return e;
    e=j->io.read(j->io.ctx,base+1,0,b,512);if (e) return e;
    if (hostile(a,j->io.volume) || hostile(b,j->io.volume)) return -FS_EUCLEAN;
    bool va=!nl_validate(kind,a,512,j->io.volume),vb=!nl_validate(kind,b,512,j->io.volume);
    if ((!va && crc(a,512)==fs_rd32(a+48)) || (!vb && crc(b,512)==fs_rd32(b+48))) return -FS_EUCLEAN;
    if (!va && !vb) return -FS_EUCLEAN;
    if (va && vb && nl_get64(a+16)==nl_get64(b+16) && memcmp(a,b,512)) return -FS_EUCLEAN;
    *slot=vb && (!va || nl_get64(b+16)>nl_get64(a+16)) ? 1 : 0;
    memcpy(out,*slot ? b : a,512);return 0;
}
static int publish_checkpoint(struct nl_journal *j,uint8_t next[512]) {
    uint64_t seq=nl_get64(j->checkpoint+16);
    if (seq==UINT64_MAX) return failed(j,-EOVERFLOW);
    nl_put64(next+16,seq+1);int e=nl_seal(NL_CHECKPOINT,next,512);
    unsigned slot=j->checkpoint_slot^1;uint8_t got[512];
    if (!e) e=j->io.write(j->io.ctx,NL_CHECK0+slot,0,next,512);
    if (!e) e=j->io.barrier(j->io.ctx);
    if (!e) e=j->io.read(j->io.ctx,NL_CHECK0+slot,0,got,512);
    if (!e && memcmp(got,next,512)) e=-FS_EIO;
    if (e) return failed(j,e);
    memcpy(j->checkpoint,next,512);j->checkpoint_slot=slot;return 0;
}
static int checked_write(struct nl_journal *j,enum nl_file f,uint64_t off,const uint8_t *p,size_t n) {
    int e=j->io.write(j->io.ctx,f,off,p,n);if (e) return e;
    if ((e=j->io.barrier(j->io.ctx))) return e;
    uint8_t got[512];
    for (size_t i=0;i<n;i+=512) {
        if ((e=j->io.read(j->io.ctx,f,off+i,got,512))) return e;
        if (memcmp(got,p+i,512)) return -FS_EIO;
    }
    return 0;
}
static int hash_logs(struct nl_journal *j,unsigned count,uint8_t hash[32]) {
    struct sha256_ctx sha;sha256_init(&sha);uint8_t a[512],b[512];
    uint64_t bytes=(uint64_t)count*NL_INTENT_BYTES;
    for (uint64_t off=0;off<bytes;off+=512) {
        int e=j->io.read(j->io.ctx,NL_LOG0,off,a,512);if (e) return e;
        e=j->io.read(j->io.ctx,NL_LOG1,off,b,512);if (e) return e;
        if (memcmp(a,b,512)) return -FS_EUCLEAN;
        sha256_update(&sha,a,512);
    }
    sha256_final(&sha,hash);return 0;
}
static int blob_hash(struct nl_journal *j,const char *path,uint64_t bytes,uint8_t hash[32]) {
    uint8_t buf[512];struct sha256_ctx sha;sha256_init(&sha);
    uint64_t actual=0;int e=j->io.size(j->io.ctx,path,&actual);
    if (e) return e;
    if (!bytes || actual!=bytes) return -FS_EUCLEAN;
    for (uint64_t off=0;off<bytes;) {
        size_t n=bytes-off>sizeof(buf) ? sizeof(buf) : (size_t)(bytes-off);
        e=j->io.blob(j->io.ctx,path,bytes,off,buf,n);if (e) return e;
        sha256_update(&sha,buf,n);off+=n;
    }
    sha256_final(&sha,hash);return 0;
}
static void bundle_path(uint64_t generation,char out[64]) {
    static const char base[]="/System/Update/NLAY/G";
    memcpy(out,base,sizeof(base)-1);unsigned at=sizeof(base)-1;
    for (unsigned i=0;i<16;i++) out[at+i]="0123456789abcdef"[(generation>>((15-i)*4))&15];
    memcpy(out+at+16,"/BUNDLE",8);
}
static int table_check(struct nl_journal *j,const uint8_t *d,const uint8_t *bundle,unsigned index) {
    static const char *const elements[]={"CALI","CAFR","CPOL","CPRJ"};
    static const unsigned record_end[]={432,352,288,240};
    uint64_t bytes=nl_get64(d+96);uint8_t h[512],record[512],sum[32];
    if (bytes<512 || bytes%512) return -FS_EUCLEAN;
    int e=j->io.blob(j->io.ctx,(const char *)d,bytes,0,h,512);if (e) return e;
    if (envelope(h,512,"CTBL",120,j->io.volume) ||
        memcmp(h+64,elements[index],4) || fs_rd32(h+72)!=512 || !zero(h+76,4) ||
        nl_get64(h+80)!=(uint64_t)fs_rd32(h+68)*512 || nl_get64(h+80)!=bytes-512 ||
        memcmp(h+24,bundle+24,24)) return -FS_EUCLEAN;
    struct sha256_ctx sha;sha256_init(&sha);
    for (uint64_t off=512;off<bytes;off+=512) {
        if ((e=j->io.blob(j->io.ctx,(const char *)d,bytes,off,record,512))) return e;
        if (envelope(record,512,elements[index],record_end[index],j->io.volume) ||
            memcmp(record+24,bundle+24,24) || (index==2 && !zero(record+236,4)) ||
            (index==3 && !zero(record+76,4))) return -FS_EUCLEAN;
        sha256_update(&sha,record,512);
    }
    sha256_final(&sha,sum);return memcmp(sum,h+88,32) ? -FS_EUCLEAN : 0;
}
static int selection(struct nl_journal *j,const uint8_t *s) {
    if (memcmp(s+160,j->io.bridge_sha256,32) || memcmp(s+192,j->io.recovery_sha256,32) ||
        zero(j->io.bridge_sha256,32) || zero(j->io.recovery_sha256,32)) return -FS_EUCLEAN;
    uint8_t sum[32];
    for (unsigned i=0;i<2;i++) {
        const char *path=(const char *)s+224+i*64;uint64_t bytes=0;
        int e=j->io.size(j->io.ctx,path,&bytes);if (e) return e;
        if (!bytes || bytes>16u*1024*1024) return -FS_EUCLEAN;
        if ((e=blob_hash(j,path,bytes,sum))) return e;
        if (memcmp(sum,s+160+i*32,32)) return -FS_EUCLEAN;
    }
    uint8_t *bundle=fs_page_alloc();if (!bundle) return -FS_ENOMEM;
    int e=0;
    for (unsigned pass=0;!e && pass<(nl_get64(s+88) ? 2u : 1u);pass++) {
        uint64_t generation=nl_get64(s+(pass ? 88 : 40));
        char path[64];bundle_path(generation,path);
        e=j->io.blob(j->io.ctx,path,4096,0,bundle,4096);
        if (!e) e=nl_validate(NL_BUNDLE,bundle,4096,j->io.volume);
        if (!e && (nl_get64(bundle+40)!=generation || (!pass && memcmp(bundle+24,s+24,24)))) e=-FS_EUCLEAN;
        if (!e && !pass) { sha256(bundle,4096,sum);if (memcmp(sum,s+96,32)) e=-FS_EUCLEAN; }
        for (unsigned i=0;!e && i<6;i++) {
            const uint8_t *d=bundle+64+i*104;
            e=blob_hash(j,(const char *)d,nl_get64(d+96),sum);
            if (!e && memcmp(sum,d+64,32)) e=-FS_EUCLEAN;
            if (!e && i>=2) e=table_check(j,d,bundle,i-2);
        }
        if (!e) e=j->io.metadata(j->io.ctx,bundle);
    }
    fs_page_free(bundle);return e;
}
static int inverse_reference(struct nl_journal *j,const uint8_t *p,unsigned count) {
    uint64_t reference=nl_get64(p+120);if (!reference) return 0;
    uint8_t h[512];
    for (unsigned i=0;i<count;i++) {
        int e=j->io.read(j->io.ctx,NL_LOG0,(uint64_t)i*NL_INTENT_BYTES,h,512);if (e) return e;
        if (nl_get64(h+16)!=reference) continue;
        if (nl_get64(h+120) || fs_rd32(h+64)!=fs_rd32(p+64) || memcmp(h+80,p+80,16) ||
            memcmp(h+448,p+448,32)) return -FS_EUCLEAN;
        return 0;
    }
    return -FS_EUCLEAN;
}
static int validate_logs(struct nl_journal *j) {
    unsigned count=fs_rd32(j->checkpoint+100),inverses=0;
    if (!count) return 0;
    uint8_t *p=fs_contig_alloc(NL_INTENT_BYTES);if (!p) return -FS_ENOMEM;
    uint64_t previous=0;int e=0;
    for (unsigned i=0;!e && i<count;i++) {
        e=j->io.read(j->io.ctx,NL_LOG0,(uint64_t)i*NL_INTENT_BYTES,p,NL_INTENT_BYTES);
        if (!e) e=nl_validate(NL_INTENT,p,NL_INTENT_BYTES,j->io.volume);
        if (!e && (memcmp(p+24,j->checkpoint+24,24) || nl_get64(p+16)<=previous)) e=-FS_EUCLEAN;
        if (!e) e=inverse_reference(j,p,i);
        if (!e) { previous=nl_get64(p+16);if (nl_get64(p+120)) inverses++; }
    }
    if (!e && (inverses!=fs_rd32(j->checkpoint+96) ||
        previous!=(nl_get64(j->checkpoint+80) ? nl_get64(j->checkpoint+80) : nl_get64(j->checkpoint+88)))) e=-FS_EUCLEAN;
    fs_contig_free(p,NL_INTENT_BYTES);return e;
}
int nl_open(struct nl_journal *j,const struct nl_io *io) {
    if (!j || !io || !io->volume || !io->sectors || !io->log_capacity || io->log_capacity>NL_LOG_MAX || io->first_lba>UINT64_MAX-io->sectors ||
        !io->read || !io->write || !io->barrier || !io->sector || !io->pin || !io->proof ||
        !io->blob || !io->size || !io->metadata) return -FS_EINVAL;
    struct nl_io saved=*io;
    memset(j,0,sizeof(*j));j->io=saved;
    int e=pair(j,NL_SELECT0,NL_SELECTOR,j->selector,&j->selector_slot);
    if (!e) e=pair(j,NL_CHECK0,NL_CHECKPOINT,j->checkpoint,&j->checkpoint_slot);
    if (!e && fs_rd32(j->checkpoint+100)>io->log_capacity) e=-FS_EUCLEAN;
    if (!e && nl_get64(j->selector+80)>nl_get64(j->checkpoint+16)) e=-FS_EUCLEAN;
    /* A previous complete selector may precede a newer transaction's arm.
     * It is useful for recovery, but nl_admission withholds all clients until
     * replay/inverse and a matching selector publication. */
    if (!e && nl_get64(j->selector+80)==nl_get64(j->checkpoint+16) &&
        (memcmp(j->selector+24,j->checkpoint+24,24) ||
         memcmp(j->selector+128,j->checkpoint+104,32) ||
         memcmp(j->selector+96,j->checkpoint+168,32) ||
         memcmp(j->selector+72,j->checkpoint+72,8))) e=-FS_EUCLEAN;
    uint8_t hash[32];
    if (!e) e=hash_logs(j,fs_rd32(j->checkpoint+100),hash);
    if (!e && memcmp(hash,j->checkpoint+136,32)) e=-FS_EUCLEAN;
    if (!e) e=validate_logs(j);
    if (!e) e=selection(j,j->selector);
    if (e) return failed(j,e);
    j->opened=true;return 0;
}
static int ready(struct nl_journal *j) { return j && j->opened && !j->poisoned ? 0 : -FS_EROFS; }
/* Validate the COMPLETE sector set before touching any one sector. At replay,
 * every reserved byte must be a before/after value; arbitrary unrelated tears
 * are preserved as evidence. No whole-sector rollback is ever performed. */
static int patches_check(struct nl_journal *j,const uint8_t *p,bool preparing) {
    uint8_t live[512];unsigned count=fs_rd32(p+76);
    for (unsigned i=0;i<count;i++) {
        const uint8_t *a=p+512+i*NL_PATCH_BYTES;uint64_t lba=nl_get64(a);
        if (lba<j->io.first_lba || lba-j->io.first_lba>=j->io.sectors) return -FS_EUCLEAN;
        int e=j->io.sector(j->io.ctx,false,lba,live);if (e) return e;
        for (unsigned b=0;b<512;b++) {
            if ((!masked(a,b) || preparing) ? live[b]!=a[96+b] :
                (live[b]!=a[96+b] && live[b]!=a[608+b])) return -FS_EUCLEAN;
        }
    }
    return j->io.proof(j->io.ctx,p,false);
}
static int apply(struct nl_journal *j,const uint8_t *p) {
    int e=patches_check(j,p,false);if (e) return e;
    unsigned count=fs_rd32(p+76),op=fs_rd32(p+64);uint8_t live[512];
    /* Three durable stages: remove owning SFNs; LFN/parent metadata;
     * finally publish owning destination SFNs. Recovery repeats each stage.
     * Growth uses zeroing -> FAT links -> FSInfo, each behind a barrier. */
    for (unsigned stage=0;stage<3;stage++) {
        for (unsigned i=0;i<count;i++) {
            const uint8_t *a=p+512+i*NL_PATCH_BYTES;unsigned role=fs_rd32(a+8);
            if (op==2) {
                bool inverse=nl_get64(p+120)!=0;
                unsigned first=inverse ? 3 : 1,second=inverse ? 1 : 3;
                if (stage==0 ? role!=first : stage==1 ? role!=second : role!=4) continue;
            }
            if ((e=j->io.sector(j->io.ctx,false,nl_get64(a),live))) return e;
            bool changed=false;
            for (unsigned b=0;b<512;b++) if (masked(a,b)) {
                if (live[b]!=a[96+b] && live[b]!=a[608+b]) return -FS_EUCLEAN;
                unsigned slot=b&~31u;const uint8_t *before=a+96+slot,*after=a+608+slot;
                bool remove=role==1 && owning(before) && after[0]==0xe5;
                bool add=role==1 && !owning(before) && owning(after);
                if (op!=2 && (stage==0 ? !(remove && b==slot) : stage==1 ? add : !add)) continue;
                if (live[b]!=a[608+b]) { live[b]=a[608+b];changed=true; }
            }
            /* Recheck unmasked bytes on EVERY read, including resumed stages. */
            for (unsigned b=0;b<512;b++) if (!masked(a,b) && live[b]!=a[96+b]) return -FS_EUCLEAN;
            if (changed && (e=j->io.sector(j->io.ctx,true,nl_get64(a),live))) return e;
        }
        if ((e=j->io.barrier(j->io.ctx))) return e;
    }
    for (unsigned i=0;i<count;i++) {
        const uint8_t *a=p+512+i*NL_PATCH_BYTES;
        if ((e=j->io.sector(j->io.ctx,false,nl_get64(a),live))) return e;
        if (memcmp(live,a+608,512)) return -FS_EUCLEAN;
    }
    return j->io.proof(j->io.ctx,p,true);
}
static int intent_identity(struct nl_journal *j,const uint8_t *p) {
    int e=nl_validate(NL_INTENT,p,NL_INTENT_BYTES,j->io.volume);if (e) return e;
    if (memcmp(p+24,j->checkpoint+24,24) ||
        (fs_rd32(j->checkpoint+76)==1 ? nl_get64(p+120)!=0 :
         !nl_get64(p+120) || nl_get64(p+120)>=nl_get64(p+16))) return -FS_EUCLEAN;
    return 0;
}
int nl_arm(struct nl_journal *j,const uint8_t *p) {
    int e=ready(j);if (e) return e;
    if (!p) return -FS_EINVAL;
    if (nl_get64(j->checkpoint+80)) return -FS_EBUSY;
    unsigned state=fs_rd32(j->checkpoint+72),count=fs_rd32(j->checkpoint+100);
    if (state!=NL_PREPARED && state!=NL_MOVING && state!=NL_ROLLING_BACK) return -EPERM;
    if (count>=j->io.log_capacity) return -FS_ENOSPC;
    if (nl_get64(j->checkpoint+16)>UINT64_MAX-2 || nl_get64(p+16)<=nl_get64(j->checkpoint+88)) return -EOVERFLOW;
    uint8_t retained[32];e=hash_logs(j,count,retained);
    if (e || memcmp(retained,j->checkpoint+136,32)) return failed(j,e ? e : -FS_EUCLEAN);
    if ((e=intent_identity(j,p)) || (e=patches_check(j,p,true))) return e;
    if ((e=inverse_reference(j,p,count))) return e;
    if ((e=j->io.pin(j->io.ctx,p,true))) return e;
    j->pinned=true;
    enum nl_file files[]={NL_INTENT0,NL_INTENT1,NL_LOG0,NL_LOG1};
    for (unsigned i=0;!e && i<4;i++) e=checked_write(j,files[i],i>=2 ? (uint64_t)count*NL_INTENT_BYTES : 0,p,NL_INTENT_BYTES);
    uint8_t next[512];memcpy(next,j->checkpoint,512);
    if (!e) e=hash_logs(j,count+1,next+136);
    if (e) return failed(j,e);
    fs_wr32(next+72,fs_rd32(next+76)==1 ? NL_MOVING : NL_ROLLING_BACK);
    nl_put64(next+80,nl_get64(p+16));fs_wr32(next+100,count+1);
    if (nl_get64(p+120)) fs_wr32(next+96,fs_rd32(next+96)+1);
    return publish_checkpoint(j,next);
}
int nl_replay(struct nl_journal *j) {
    int e=ready(j);if (e) return e;
    uint64_t pending=nl_get64(j->checkpoint+80);if (!pending) return 0;
    uint8_t retained[32];e=hash_logs(j,fs_rd32(j->checkpoint+100),retained);
    if (e || memcmp(retained,j->checkpoint+136,32)) return failed(j,e ? e : -FS_EUCLEAN);
    uint8_t *p=fs_contig_alloc(NL_INTENT_BYTES);if (!p) return -FS_ENOMEM;
    uint8_t *other=fs_contig_alloc(NL_INTENT_BYTES);
    if (!other) { fs_contig_free(p,NL_INTENT_BYTES);return -FS_ENOMEM; }
    int a=j->io.read(j->io.ctx,NL_INTENT0,0,p,NL_INTENT_BYTES);
    if (!a && crc(p,NL_INTENT_BYTES)==fs_rd32(p+48) && (fs_rd16(p+4)!=1 || nl_get64(p+24)!=j->io.volume)) e=-FS_EUCLEAN;
    if (!a) a=intent_identity(j,p);
    int b=j->io.read(j->io.ctx,NL_INTENT1,0,other,NL_INTENT_BYTES);
    if (!b && crc(other,NL_INTENT_BYTES)==fs_rd32(other+48) && (fs_rd16(other+4)!=1 || nl_get64(other+24)!=j->io.volume)) e=-FS_EUCLEAN;
    if (!b) b=intent_identity(j,other);
    if ((a && b) || (!a && !b && memcmp(p,other,NL_INTENT_BYTES))) e=-FS_EUCLEAN;
    if (!e && a) memcpy(p,other,NL_INTENT_BYTES);
    if (!e && nl_get64(p+16)!=pending) e=-FS_EUCLEAN;
    uint64_t off=(uint64_t)(fs_rd32(j->checkpoint+100)-1)*NL_INTENT_BYTES;
    if (!e) e=j->io.read(j->io.ctx,NL_LOG0,off,other,NL_INTENT_BYTES);
    if (!e && memcmp(p,other,NL_INTENT_BYTES)) e=-FS_EUCLEAN;
    if (!e) e=j->io.pin(j->io.ctx,p,true);
    if (!e) { j->pinned=true;e=apply(j,p); }
    if (!e) {
        uint8_t next[512];memcpy(next,j->checkpoint,512);
        nl_put64(next+80,0);nl_put64(next+88,pending);e=publish_checkpoint(j,next);
    }
    if (!e) e=j->io.pin(j->io.ctx,p,false);
    if (!e) j->pinned=false;
    fs_contig_free(other,NL_INTENT_BYTES);fs_contig_free(p,NL_INTENT_BYTES);
    return e ? failed(j,e) : 0;
}
int nl_publish(struct nl_journal *j,const uint8_t *s) {
    int e=ready(j);if (e) return e;
    if (!s) return -FS_EINVAL;
    if (nl_get64(j->checkpoint+80)) return -FS_EBUSY;
    if (nl_get64(j->selector+16)==UINT64_MAX || nl_get64(s+16)!=nl_get64(j->selector+16)+1) return -EOVERFLOW;
    if ((e=nl_validate(NL_SELECTOR,s,512,j->io.volume))) return e;
    if (nl_get64(s+40)!=nl_get64(j->selector+40)) {
        if (nl_get64(s+40)<nl_get64(j->selector+40) || nl_get64(s+88)!=nl_get64(j->selector+40)) return -FS_EUCLEAN;
    } else if (nl_get64(s+88)!=nl_get64(j->selector+88) && fs_rd32(s+72)!=NL_FINALIZED) return -FS_EUCLEAN;
    if (nl_get64(s+80)!=nl_get64(j->checkpoint+16) || memcmp(s+24,j->checkpoint+24,24) ||
        memcmp(s+128,j->checkpoint+104,32) || memcmp(s+96,j->checkpoint+168,32) ||
        fs_rd32(s+72)!=fs_rd32(j->checkpoint+72) || fs_rd32(s+76)!=fs_rd32(j->checkpoint+76)) return -FS_EUCLEAN;
    if ((e=selection(j,s))) return e;
    unsigned slot=j->selector_slot^1;e=checked_write(j,NL_SELECT0+slot,0,s,512);
    if (e) return failed(j,e);
    memcpy(j->selector,s,512);j->selector_slot=slot;return 0;
}
int nl_checkpoint_publish(struct nl_journal *j,const uint8_t *p) {
    int e=ready(j);if (e) return e;
    if (!p) return -FS_EINVAL;
    if (nl_get64(j->checkpoint+80)) return -FS_EBUSY;
    if ((e=nl_validate(NL_CHECKPOINT,p,512,j->io.volume))) return e;
    const uint8_t *old=j->checkpoint;
    if (nl_get64(old+16)==UINT64_MAX || nl_get64(p+16)!=nl_get64(old+16)+1) return -EOVERFLOW;
    /* A coordinator cannot invent receipts, truncate inverse history, change
     * a retained transaction or substitute a different plan through this API. */
    unsigned from=fs_rd32(old+72),to=fs_rd32(p+72);
    bool starting=from==NL_BRIDGE_STAGED && to==NL_PREPARED && !fs_rd32(old+100);
    if (memcmp(p+80,old+80,24) || (!starting && (memcmp(p+24,old+24,24) || memcmp(p+104,old+104,64)))) return -FS_EUCLEAN;
    if (starting && (nl_get64(old+40)==UINT64_MAX || nl_get64(p+40)!=nl_get64(old+40)+1 ||
        !nl_get64(p+32) || zero(p+104,32))) return -FS_EUCLEAN;
    bool next=(from==NL_OLD && to==NL_BRIDGE_STAGED) ||
        (from==NL_BRIDGE_STAGED && to==NL_PREPARED) ||
        (from==NL_MOVING && to==NL_METADATA_READY) ||
        (from==NL_METADATA_READY && to==NL_TRIAL_NEW) ||
        (from==NL_TRIAL_NEW && to==NL_CONFIRMED_NEW) ||
        ((from>=NL_PREPARED && from<=NL_CONFIRMED_NEW) && to==NL_ROLLBACK_REQUESTED) ||
        (from==NL_ROLLBACK_REQUESTED && to==NL_ROLLING_BACK) ||
        (from==NL_ROLLING_BACK && to==NL_OLD) ||
        ((from==NL_CONFIRMED_NEW || from==NL_OLD) && to==NL_FINALIZED);
    if (!next) return -FS_EINVAL;
    uint8_t copy[512];memcpy(copy,p,512);return publish_checkpoint(j,copy);
}
int nl_admission(const struct nl_journal *j,unsigned *layout) {
    if (!j || !layout || !j->opened || j->poisoned) return -FS_EROFS;
    if (nl_get64(j->checkpoint+80) || nl_get64(j->selector+80)!=nl_get64(j->checkpoint+16) ||
        memcmp(j->selector+24,j->checkpoint+24,24) || memcmp(j->selector+128,j->checkpoint+104,32) ||
        fs_rd32(j->selector+72)!=fs_rd32(j->checkpoint+72) ||
        fs_rd32(j->selector+76)!=fs_rd32(j->checkpoint+76) ||
        memcmp(j->selector+96,j->checkpoint+168,32)) return -FS_EAGAIN;
    unsigned state=fs_rd32(j->selector+72);
    if (state!=NL_OLD && state!=NL_BRIDGE_STAGED && state!=NL_TRIAL_NEW && state!=NL_CONFIRMED_NEW && state!=NL_FINALIZED)
        return -FS_EAGAIN;
    *layout=fs_rd32(j->selector+64);return 0;
}
