/* Per-host TLS client identities. Connection-owned BearSSL keys and chain.
 * This is a private browser/applet interface, not a public SDK ABI.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_CLIENT_IDENTITY_H
#define CIUKI_CLIENT_IDENTITY_H
#include "trust_store.h"
#define CIUKI_IDENTITY_BYTES 131072u
struct ciuki_identity {
    unsigned char pem[CIUKI_IDENTITY_BYTES],block[32768],der[32768];
    size_t bytes,block_bytes,der_bytes;
    br_x509_certificate chain[8];
    unsigned count,key_type,overflow;
    uint64_t import_work;
    unsigned import_keys;
    br_skey_decoder_context key;
    char id[65];
};
static inline void ciuki_identity_erase(void *data,size_t size)
{ volatile unsigned char *p=data;while(size--)*p++=0; }
static inline void ciuki_identity_free(struct ciuki_identity *id)
{ if(id) {ciuki_identity_erase(id,sizeof(*id));free(id);} }
static inline int ciuki_identity_host(const char *s)
{
    size_t n=strlen(s);if(!n || n>253 || s[0]=='.' || s[n-1]=='.')return 0;
    unsigned label=0;int alpha=0;
    for(size_t i=0;i<n;i++) {
        unsigned c=(unsigned char)s[i];
        if(c=='.') {if(!label || s[i-1]=='-')return 0;label=0;continue;}
        if(!((c>='a' && c<='z') || (c>='0' && c<='9') || c=='-') || (!label && c=='-') || ++label>63)return 0;
        alpha|=c>='a' && c<='z';
    }
    return alpha && label && s[n-1]!='-';
}
static inline void ciuki_identity_block(void *ctx,const void *data,size_t n)
{
    struct ciuki_identity *id=ctx;
    if(n>sizeof(id->block)-id->block_bytes)id->overflow=1;
    else {memcpy(id->block+id->block_bytes,data,n);id->block_bytes+=n;}
}
static inline int ciuki_identity_match(struct ciuki_identity *id,const struct ciuki_trust_cert *leaf)
{
    if(id->key_type!=leaf->anchor.pkey.key_type)return 0;
    if(id->key_type==BR_KEYTYPE_RSA) {
        const br_rsa_private_key *key=br_skey_decoder_get_rsa(&id->key);
        br_rsa_compute_modulus modulus=br_rsa_i31_compute_modulus;
        size_t n=modulus(NULL,key);if(n>sizeof(id->block))return 0;
        modulus(id->block,key);
        if(n!=leaf->anchor.pkey.key.rsa.nlen || memcmp(id->block,leaf->anchor.pkey.key.rsa.n,n))return 0;
        /* Computing e from CRT factors only supports p,q == 3 mod 4.
         * General imported RSA keys need an actual sign/verify proof. */
        br_sha256_context hash;unsigned char digest[32],verified[32];
        br_sha256_init(&hash);br_sha256_update(&hash,id->chain[0].data,id->chain[0].data_len);br_sha256_out(&hash,digest);
        int valid=br_rsa_i31_pkcs1_sign(BR_HASH_OID_SHA256,digest,sizeof(digest),key,id->block) &&
            br_rsa_i31_pkcs1_vrfy(id->block,n,BR_HASH_OID_SHA256,sizeof(digest),&leaf->anchor.pkey.key.rsa,verified) &&
            !memcmp(digest,verified,sizeof(digest));
        ciuki_identity_erase(digest,sizeof(digest));ciuki_identity_erase(verified,sizeof(verified));return valid;
    }
    if(id->key_type==BR_KEYTYPE_EC) {
        const br_ec_private_key *key=br_skey_decoder_get_ec(&id->key);
        const br_ec_impl *ec=&br_ec_prime_i31;
        if(key->curve!=leaf->anchor.pkey.key.ec.curve || !(ec->supported_curves&(1u<<key->curve)))return 0;
        size_t n=ec->mulgen(id->block,key->x,key->xlen,key->curve);
        return n==leaf->anchor.pkey.key.ec.qlen && !memcmp(id->block,leaf->anchor.pkey.key.ec.q,n);
    }
    return 0;
}
static inline int ciuki_identity_parse(struct ciuki_identity *id)
{
    br_pem_decoder_context pem;br_pem_decoder_init(&pem);
    int active=0,kind=0;unsigned keys=0;int e=0;
    struct ciuki_trust_cert *leaf=malloc(sizeof(*leaf));if(!leaf)return -ENOMEM;
    for(size_t i=0;!e && i<id->bytes;i++) {
        if(br_pem_decoder_push(&pem,id->pem+i,1)!=1) {e=-EINVAL;break;}
        int event=br_pem_decoder_event(&pem);
        if(event==BR_PEM_BEGIN_OBJ) {
            if(active) {e=-EINVAL;break;}active=1;id->block_bytes=0;id->overflow=0;
            const char *name=br_pem_decoder_name(&pem);
            kind=!strcmp(name,"CERTIFICATE") ? 1 : !strcmp(name,"PRIVATE KEY") ||
                !strcmp(name,"RSA PRIVATE KEY") || !strcmp(name,"EC PRIVATE KEY") ? 2 : 0;
            if(!kind) {e=-EINVAL;break;}
            br_pem_decoder_setdest(&pem,ciuki_identity_block,id);
        } else if(event==BR_PEM_END_OBJ) {
            if(!active || id->overflow || !id->block_bytes) {e=-EINVAL;break;}active=0;
            if(kind==1) {
                if(id->count==8 || id->block_bytes>sizeof(id->der)-id->der_bytes) {e=-EFBIG;break;}
                /* SafeBags need not be ordered as a TLS chain. First admit
                 * each certificate; choose the matching end entity below. */
                e=ciuki_trust_parse_kind(leaf,id->block,id->block_bytes,0);
                if(e)break;
                memcpy(id->der+id->der_bytes,id->block,id->block_bytes);
                id->chain[id->count++]=(br_x509_certificate){id->der+id->der_bytes,id->block_bytes};
                id->der_bytes+=id->block_bytes;
            } else {
                if(keys++) {e=-EINVAL;break;}
                br_skey_decoder_init(&id->key);br_skey_decoder_push(&id->key,id->block,id->block_bytes);
                id->key_type=br_skey_decoder_key_type(&id->key);
                if(br_skey_decoder_last_error(&id->key) || !id->key_type)e=-EINVAL;
            }
        } else if(event==BR_PEM_ERROR)e=-EINVAL;
    }
    if(!e && (active || keys!=1 || !id->count))e=-EINVAL;
    unsigned match=0,selected=0;
    for(unsigned i=0;!e && i<id->count;i++) {
        e=ciuki_trust_parse_kind(leaf,id->chain[i].data,id->chain[i].data_len,0);
        if(!e && !leaf->is_ca && ciuki_identity_match(id,leaf)) {selected=i;match++;strcpy(id->id,leaf->id);}
    }
    if(!e && match!=1)e=-EINVAL;
    if(!e) {
        br_x509_certificate first=id->chain[0];id->chain[0]=id->chain[selected];id->chain[selected]=first;
        for(unsigned at=1;!e && at<id->count;at++) {
            const unsigned char *issuer;size_t issuer_bytes;
            if(!ciuki_trust_issuer(id->chain[at-1].data,id->chain[at-1].data_len,&issuer,&issuer_bytes)) {e=-EINVAL;break;}
            unsigned i;for(i=at;i<id->count;i++) {
                e=ciuki_trust_parse_kind(leaf,id->chain[i].data,id->chain[i].data_len,1);if(e)break;
                if(leaf->dn_bytes==issuer_bytes && !memcmp(leaf->dn,issuer,issuer_bytes))break;
            }
            if(e || i==id->count) {e=-EINVAL;break;}
            br_x509_certificate next=id->chain[at];id->chain[at]=id->chain[i];id->chain[i]=next;
        }
    }
    ciuki_identity_erase(id->block,sizeof(id->block));ciuki_identity_erase(leaf,sizeof(*leaf));free(leaf);return e;
}
#include "identity_import.h"
static inline int ciuki_identity_read_password(const char *path,struct ciuki_identity *id,const char *password)
{
    FILE *f=fopen(path,"rb");if(!f)return -errno;
    id->bytes=fread(id->pem,1,sizeof(id->pem),f);int e=ferror(f) ? -EIO : fgetc(f)!=EOF ? -EFBIG : 0;
    if(fclose(f) && !e)e=-errno;
    if(e)return e;
    unsigned char *source=malloc(id->bytes);if(!source)return -ENOMEM;
    size_t source_bytes=id->bytes;memcpy(source,id->pem,source_bytes);ciuki_identity_erase(id->pem,sizeof(id->pem));id->bytes=0;
    if(source_bytes && source[0]==0x30)e=ciuki_import_pfx(id,(struct ciuki_asn){source,source_bytes},password);
    else {
        br_pem_decoder_context pem;br_pem_decoder_init(&pem);int active=0;char name[80]={0};
        for(size_t i=0;!e && i<source_bytes;i++) {
            if(br_pem_decoder_push(&pem,source+i,1)!=1) {e=-EINVAL;break;}
            int event=br_pem_decoder_event(&pem);
            if(event==BR_PEM_BEGIN_OBJ) {
                active=1;id->block_bytes=0;id->overflow=0;
                snprintf(name,sizeof(name),"%s",br_pem_decoder_name(&pem));br_pem_decoder_setdest(&pem,ciuki_identity_block,id);
            } else if(event==BR_PEM_END_OBJ) {
                active=0;if(id->overflow) {e=-EFBIG;break;}
                struct ciuki_asn value={id->block,id->block_bytes};
                if(!strcmp(name,"ENCRYPTED PRIVATE KEY"))e=ciuki_import_key(id,value,password);
                else if(!strcmp(name,"CERTIFICATE") || !strcmp(name,"PRIVATE KEY") || !strcmp(name,"RSA PRIVATE KEY") || !strcmp(name,"EC PRIVATE KEY"))e=ciuki_import_pem(id,name,value);
                else e=-EINVAL;
            } else if(event==BR_PEM_ERROR)e=-EINVAL;
        }
        if(active)e=-EINVAL;
    }
    ciuki_identity_erase(source,source_bytes);free(source);ciuki_identity_erase(id->block,sizeof(id->block));
    return e ? e : ciuki_identity_parse(id);
}
static inline int ciuki_identity_read(const char *path,struct ciuki_identity *id)
{ return ciuki_identity_read_password(path,id,""); }
static inline int ciuki_identity_directory(const char *root,char out[512],int create)
{
    if(snprintf(out,512,"%s/Personal",root)>=512)return -ENAMETOOLONG;
    if(create && mkdir(out,0700) && errno!=EEXIST)return -errno;return 0;
}
static inline int ciuki_identity_write(const char *directory,const char *name,const void *data,size_t bytes)
{
    char path[768],temp[768];
    if(snprintf(path,sizeof(path),"%s/%s",directory,name)>=(int)sizeof(path) ||
        snprintf(temp,sizeof(temp),"%s/.identity-XXXXXX",directory)>=(int)sizeof(temp))return -ENAMETOOLONG;
    int fd=mkstemp(temp);if(fd<0)return -errno;int e=0;size_t at=0;
    while(at<bytes) {ssize_t n=write(fd,(const unsigned char *)data+at,bytes-at);if(n<0 && errno==EINTR)continue;
        if(n<=0) {e=n<0 ? -errno : -EIO;break;}at+=(size_t)n;}
    if(!e && fsync(fd))e=-errno;if(close(fd) && !e)e=-errno;
    if(!e && rename(temp,path))e=-errno;
    if(!e) {fd=open(path,O_RDONLY);if(fd<0)e=-errno;else {if(fsync(fd))e=-errno;if(close(fd) && !e)e=-errno;}}
#if !defined(__CIUKIOS__) || defined(__linux__)
    if(!e) {fd=open(directory,O_RDONLY);if(fd<0)e=-errno;else {if(fsync(fd))e=-errno;if(close(fd) && !e)e=-errno;}}
#endif
    if(e)unlink(temp);return e;
}
static inline int ciuki_identity_install(const char *root,const char *host,const struct ciuki_identity *id)
{
    if(!ciuki_identity_host(host) || !ciuki_trust_id(id->id))return -EINVAL;
    char directory[512],name[260];int e=ciuki_identity_directory(root,directory,1);if(e)return e;
    DIR *dir=opendir(directory);if(!dir)return -errno;
    unsigned count=0,scanned=0;int exists=0;struct dirent *entry;
    while((entry=readdir(dir))) {
        if(++scanned>512) {e=-E2BIG;break;}
        if(strlen(entry->d_name)!=68 || strcmp(entry->d_name+64,".pem"))continue;
        char key[65];memcpy(key,entry->d_name,64);key[64]=0;if(!ciuki_trust_id(key))continue;
        count++;exists|=!strcmp(key,id->id);
    }
    if(closedir(dir) && !e)e=-errno;if(e)return e;if(count>=CIUKI_TRUST_MAX && !exists)return -ENOSPC;
    snprintf(name,sizeof(name),"%s.pem",id->id);e=ciuki_identity_write(directory,name,id->pem,id->bytes);
    /* Publishing the hostname binding last never exposes a partial key file. */
    if(!e) {snprintf(name,sizeof(name),"%s.id",host);e=ciuki_identity_write(directory,name,id->id,64);}
    return e;
}
static inline int ciuki_identity_load(const char *root,const char *host,struct ciuki_identity **out)
{
    *out=NULL;if(!ciuki_identity_host(host))return 0;
    char directory[512],path[768],key[65];int e=ciuki_identity_directory(root,directory,0);if(e)return e;
    if(snprintf(path,sizeof(path),"%s/%s.id",directory,host)>=(int)sizeof(path))return -ENAMETOOLONG;
    FILE *f=fopen(path,"rb");if(!f)return errno==ENOENT ? 0 : -errno;
    size_t n=fread(key,1,64,f);int extra=fgetc(f),bad=ferror(f);int closed=fclose(f);key[64]=0;
    if(bad || closed || n!=64 || extra!=EOF || !ciuki_trust_id(key))return -EINVAL;
    snprintf(path,sizeof(path),"%s/%s.pem",directory,key);
    struct ciuki_identity *id=calloc(1,sizeof(*id));if(!id)return -ENOMEM;
    e=ciuki_identity_read(path,id);if(!e && strcmp(id->id,key))e=-EINVAL;
    if(e)ciuki_identity_free(id);else *out=id;return e;
}
/* Supply a missing client chain from the auxiliary CA collection. These
 * certificates are sent to the peer; they never become our trust anchors. */
static inline int ciuki_identity_complete(struct ciuki_identity *id,struct ciuki_trust_cert *const *certs,unsigned count,uint32_t days,uint32_t seconds)
{
    unsigned used=0;
    while(id->count && id->count<8) {
        br_x509_certificate *last=&id->chain[id->count-1];const unsigned char *issuer;size_t n;
        if(!ciuki_trust_issuer(last->data,last->data_len,&issuer,&n))return -EINVAL;
        unsigned i;for(i=0;i<count;i++)if(!(used&(1u<<i)) && certs[i]->dn_bytes==n && !memcmp(certs[i]->dn,issuer,n) &&
            !(last->data_len==certs[i]->bytes && !memcmp(last->data,certs[i]->der,last->data_len)) &&
            ciuki_trust_signed_by(last->data,last->data_len,certs[i],days,seconds))break;
        if(i==count)break;used|=1u<<i;struct ciuki_trust_cert *c=certs[i];
        if(c->bytes>sizeof(id->der)-id->der_bytes)return -EFBIG;
        memcpy(id->der+id->der_bytes,c->der,c->bytes);id->chain[id->count++]=(br_x509_certificate){id->der+id->der_bytes,c->bytes};id->der_bytes+=c->bytes;
    }
    return 0;
}
#endif
