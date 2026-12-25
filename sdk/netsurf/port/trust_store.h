/* Personal trusted roots shared by Internet Properties and the TLS verifier.
 * Private source interface; no private keys. SPDX-License-Identifier: MIT */
#ifndef CIUKI_TRUST_STORE_H
#define CIUKI_TRUST_STORE_H
#include <bearssl.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
/* The NetSurf build copies this port into its own tree (repository root on
 * the include path); the CiukiOS apps include it in place. */
#if __has_include("src/shared/native_locations.h")
#include "src/shared/native_locations.h"
#else
#include "../../../src/shared/native_locations.h"
#endif
/* fx-updatedist round 3: the machine store's folder by its folder ID. */
#if __has_include("sdk/private/machine_folders.h")
#include "sdk/private/machine_folders.h"
#else
#include "../../private/machine_folders.h"
#endif
#define CIUKI_TRUST_MAX 16
#define CIUKI_TRUST_DER 16384
struct ciuki_trust_cert {
    br_x509_trust_anchor anchor;
    unsigned char der[CIUKI_TRUST_DER],dn[2048],key[1024];
    size_t bytes,dn_bytes;
    int overflow,is_ca;
    char id[65];
};
static inline int ciuki_trust_path(char out[256],int create)
{
#ifdef CIUKI_HOST
    /* Host fixture/host browser only; absent from native binaries. */
    const char *host=getenv("CIUKI_HOST_TRUST_DIR");
    if(host && host[0]=='/' && strlen(host)<256) {
        strcpy(out,host);if(create && mkdir(out,0700) && errno!=EEXIST)return -errno;return 0;
    }
#endif
    const char *profile=getenv("USERPROFILE");
    /* img53L: the committed root of either layout (layout 1: /CiukiOS/Users/<login>,
     * contract folder 29 Settings below it); only layout 0 was accepted. */
    if(!profile || ((strncmp(profile,"/Windows/Profiles/",18) || !profile[18] || strchr(profile+18,'/')) && !nl_location_native_path(profile)) ||
       strstr(profile,"..") || strlen(profile)>100)return -EACCES;
    snprintf(out,256,"%s/Settings/Security",profile);
    if(create && mkdir(out,0700) && errno!=EEXIST)return -errno;
    strcat(out,"/Trusted Roots");
    if(create && mkdir(out,0700) && errno!=EEXIST)return -errno;
    return 0;
}
/* fx-updatedist round 3: the machine trust store, as Windows XP's Local
 * Computer store that Automatic Updates (LocalSystem) uses: the roots an
 * administrator installed for every user, in C:\SYSTEM\SETTINGS\Trusted Roots
 * (folder ID 50, SETTINGS: machine_folders.h ciuki_settings_path gives the
 * native folder on a native session and the layout-0 spelling otherwise,
 * which the kernel's layout view resolves on a native volume). Every
 * session reads it, only administrators write it (the SETTINGS policy).
 * Intermediates live in its Intermediate folder, as in the personal store.
 * CIUKI_HOST tests name a directory instead. */
#define CIUKI_TRUST_MACHINE_ROOT "/System/Settings/Trusted Roots"
static inline int ciuki_trust_machine_path(char out[256])
{
#ifdef CIUKI_HOST
    const char *host=getenv("CIUKI_HOST_MACHINE_TRUST_DIR");
    if(host && host[0]=='/' && strlen(host)<256) { strcpy(out,host);return 0; }
#endif
    const char *path=ciuki_settings_path(CIUKI_TRUST_MACHINE_ROOT,out,256);
    if(path!=out)strcpy(out,path);   /* the layout-0 literal (shorter than 256) */
    return 0;
}
static inline void ciuki_trust_dn(void *ctx,const void *data,size_t n)
{
    struct ciuki_trust_cert *c=ctx;
    if(n>sizeof(c->dn)-c->dn_bytes)c->overflow=1;
    else { memcpy(c->dn+c->dn_bytes,data,n);c->dn_bytes+=n; }
}
static inline void ciuki_trust_der(void *ctx,const void *data,size_t n)
{
    struct ciuki_trust_cert *c=ctx;
    if(n>sizeof(c->der)-c->bytes)c->overflow=1;
    else { memcpy(c->der+c->bytes,data,n);c->bytes+=n; }
}
static inline int ciuki_trust_parse_kind(struct ciuki_trust_cert *c,const void *data,size_t n,int ca_only)
{
    memset(c,0,sizeof(*c));
    if(n && ((const unsigned char *)data)[0]==0x30) {
        if(n>sizeof(c->der))return -EFBIG;
        memcpy(c->der,data,n);c->bytes=n;
    } else {
        br_pem_decoder_context pem;br_pem_decoder_init(&pem);int active=0,done=0;
        const unsigned char *p=data;
        for(size_t i=0;i<n;i++) {
            if(br_pem_decoder_push(&pem,p+i,1)!=1)return -EINVAL;
            int event=br_pem_decoder_event(&pem);
            if(event==BR_PEM_BEGIN_OBJ) {
                if(active || done || strcmp(br_pem_decoder_name(&pem),"CERTIFICATE"))return -EINVAL;
                active=1;br_pem_decoder_setdest(&pem,ciuki_trust_der,c);
            } else if(event==BR_PEM_END_OBJ) { if(!active)return -EINVAL;active=0;done=1; }
            else if(event==BR_PEM_ERROR)return -EINVAL;
        }
        if(active || !done || c->overflow)return -EINVAL;
    }
    /* Require exactly one DER object: decoder completion alone permits
     * trailing bytes. Reject indefinite/non-minimal ASN.1 lengths. */
    if(c->bytes<4 || c->der[0]!=0x30)return -EINVAL;
    size_t head=2,length=c->der[1];
    if(length&128) {
        unsigned octets=(unsigned)(length&127);length=0;
        if(!octets || octets>3 || head+octets>c->bytes || !c->der[head])return -EINVAL;
        for(unsigned i=0;i<octets;i++)length=(length<<8)|c->der[head++];
        if(length<128)return -EINVAL;
    }
    if(length!=c->bytes-head)return -EINVAL;
    br_x509_decoder_context decoder;br_x509_decoder_init(&decoder,ciuki_trust_dn,c);
    br_x509_decoder_push(&decoder,c->der,c->bytes);br_x509_pkey *key=br_x509_decoder_get_pkey(&decoder);
    if(!key || c->overflow || !c->dn_bytes)return -EINVAL;
    c->is_ca=br_x509_decoder_isCA(&decoder);if(ca_only && !c->is_ca)return -EINVAL;
    c->anchor=(br_x509_trust_anchor){.dn={c->dn,c->dn_bytes},.flags=c->is_ca ? BR_X509_TA_CA : 0,.pkey=*key};
    if(key->key_type==BR_KEYTYPE_RSA) {
        size_t a=key->key.rsa.nlen,b=key->key.rsa.elen;if(a+b>sizeof(c->key))return -EFBIG;
        memcpy(c->key,key->key.rsa.n,a);memcpy(c->key+a,key->key.rsa.e,b);
        c->anchor.pkey.key.rsa.n=c->key;c->anchor.pkey.key.rsa.e=c->key+a;
    } else if(key->key_type==BR_KEYTYPE_EC) {
        if(key->key.ec.qlen>sizeof(c->key))return -EFBIG;
        memcpy(c->key,key->key.ec.q,key->key.ec.qlen);c->anchor.pkey.key.ec.q=c->key;
    } else return -EINVAL;
    br_sha256_context hash;unsigned char digest[32];br_sha256_init(&hash);br_sha256_update(&hash,c->der,c->bytes);br_sha256_out(&hash,digest);
    for(unsigned i=0;i<32;i++)snprintf(c->id+2*i,3,"%02x",digest[i]);
    return 0;
}
static inline int ciuki_trust_parse(struct ciuki_trust_cert *c,const void *data,size_t n)
{ return ciuki_trust_parse_kind(c,data,n,1); }
static inline int ciuki_trust_read_kind(const char *path,struct ciuki_trust_cert *c,int ca_only)
{
    FILE *f=fopen(path,"rb");if(!f)return -errno;
    unsigned char *data=malloc(CIUKI_TRUST_DER*2);if(!data) { fclose(f);return -ENOMEM; }
    size_t n=fread(data,1,CIUKI_TRUST_DER*2,f);int e=ferror(f) ? -EIO : fgetc(f)!=EOF ? -EFBIG : 0;
    if(fclose(f) && !e)e=-errno;
    if(!e)e=ciuki_trust_parse_kind(c,data,n,ca_only);free(data);return e;
}
static inline int ciuki_trust_read(const char *path,struct ciuki_trust_cert *c)
{ return ciuki_trust_read_kind(path,c,1); }
static inline int ciuki_trust_id(const char *s)
{
    if(strlen(s)!=64)return 0;
    for(unsigned i=0;i<64;i++)if(!((s[i]>='0' && s[i]<='9') || (s[i]>='a' && s[i]<='f')))return 0;
    return 1;
}
/* On success every returned certificate owns its key/DN. Missing directory
 * means no additional roots. Corrupt stores never add partial trust. */
static inline int ciuki_trust_load_kind(const char *root,struct ciuki_trust_cert **certs,unsigned *count,int ca_only)
{
    *count=0;memset(certs,0,CIUKI_TRUST_MAX*sizeof(*certs));DIR *dir=opendir(root);
    if(!dir)return errno==ENOENT ? 0 : -errno;
    struct dirent *entry;unsigned seen=0;int e=0;
    while((entry=readdir(dir))) {
        if(++seen>256) { e=-E2BIG;break; }
        size_t n=strlen(entry->d_name);if(n!=68 || strcmp(entry->d_name+64,".cer"))continue;
        char id[65];memcpy(id,entry->d_name,64);id[64]=0;if(!ciuki_trust_id(id))continue;
        if(*count==CIUKI_TRUST_MAX) { e=-E2BIG;break; }
        char path[512];if(snprintf(path,sizeof(path),"%s/%s",root,entry->d_name)>=(int)sizeof(path)) { e=-ENAMETOOLONG;break; }
        struct stat st;
#if defined(__CIUKIOS__) && !defined(__linux__)
        /* The native VFS has no symbolic links or lstat syscall. */
        int st_error=stat(path,&st);
#else
        int st_error=lstat(path,&st);
#endif
        if(st_error || !S_ISREG(st.st_mode)) { e=-EINVAL;break; }
        struct ciuki_trust_cert *c=malloc(sizeof(*c));if(!c) { e=-ENOMEM;break; }
        e=ciuki_trust_read_kind(path,c,ca_only);if(!e && strcmp(c->id,id))e=-EINVAL;
        if(e) { free(c);break; }certs[(*count)++]=c;
    }
    if(closedir(dir) && !e)e=-errno;
    if(e) { for(unsigned i=0;i<*count;i++) { free(certs[i]);certs[i]=NULL; }*count=0; }
    return e;
}
static inline int ciuki_trust_load(const char *root,struct ciuki_trust_cert **certs,unsigned *count)
{ return ciuki_trust_load_kind(root,certs,count,1); }
static inline int ciuki_trust_install_kind(const char *root,const struct ciuki_trust_cert *c,int ca_only)
{
    if(!ciuki_trust_id(c->id) || !c->bytes || c->bytes>CIUKI_TRUST_DER)return -EINVAL;
    struct ciuki_trust_cert *existing[CIUKI_TRUST_MAX];unsigned count=0;int e=ciuki_trust_load_kind(root,existing,&count,ca_only),duplicate=0;
    for(unsigned i=0;i<count;i++) { duplicate|=!strcmp(existing[i]->id,c->id);free(existing[i]); }
    if(e)return e;if(duplicate)return -EEXIST;if(count==CIUKI_TRUST_MAX)return -ENOSPC;
    char path[512],temp[512];
    if(snprintf(path,sizeof(path),"%s/%s.cer",root,c->id)>=(int)sizeof(path) || snprintf(temp,sizeof(temp),"%s/.root-XXXXXX",root)>=(int)sizeof(temp))return -ENAMETOOLONG;
    int fd=mkstemp(temp);if(fd<0)return -errno;size_t at=0;
    while(at<c->bytes) { ssize_t n=write(fd,c->der+at,c->bytes-at);if(n<0 && errno==EINTR)continue;if(n<=0) { e=n<0 ? -errno : -EIO;break; }at+=(size_t)n; }
    if(!e && fsync(fd))e=-errno;if(close(fd) && !e)e=-errno;
    if(!e && rename(temp,path))e=-errno;
    if(!e) {
        fd=open(path,O_RDONLY);if(fd<0)e=-errno;
        else { if(fsync(fd))e=-errno;if(close(fd) && !e)e=-errno; }
    }
#if !defined(__CIUKIOS__) || defined(__linux__)
    if(!e) {
        fd=open(root,O_RDONLY);if(fd<0)e=-errno;
        else { if(fsync(fd))e=-errno;if(close(fd) && !e)e=-errno; }
    }
#endif
    if(e)unlink(temp);return e;
}
static inline int ciuki_trust_install(const char *root,const struct ciuki_trust_cert *c)
{ return ciuki_trust_install_kind(root,c,1); }
static inline int ciuki_trust_remove(const char *root,const char *id)
{
    if(!ciuki_trust_id(id))return -EINVAL;char path[512];
    if(snprintf(path,sizeof(path),"%s/%s.cer",root,id)>=(int)sizeof(path))return -ENAMETOOLONG;
    int fd=open(path,O_RDONLY);if(fd<0)return -errno;
    int e=unlink(path) ? -errno : 0;
    /* Native FSYNC flushes the volume namespace even for this retained,
     * now-unlinked handle. The published trust entry is gone before close. */
    if(!e && fsync(fd))e=-errno;if(close(fd) && !e)e=-errno;
#if !defined(__CIUKIOS__) || defined(__linux__)
    if(!e) { fd=open(root,O_RDONLY);if(fd<0)e=-errno;else { if(fsync(fd))e=-errno;if(close(fd) && !e)e=-errno; } }
#endif
    return e;
}
/* Match raw issuer/subject Names; the minimal verifier still proves every
 * signature and constraints. Auxiliary CA certificates are never anchors. */
static inline int ciuki_trust_tlv(const unsigned char **p,size_t *n,unsigned tag,const unsigned char **value,size_t *bytes)
{
    if(*n<2 || (*p)[0]!=tag)return 0;size_t h=2,len=(*p)[1];
    if(len&128) {unsigned b=len&127;len=0;if(!b || b>3 || *n<h+b || !(*p)[h])return 0;
        while(b--)len=(len<<8)|(*p)[h++];if(len<128)return 0;}
    if(len>*n-h)return 0;*value=*p+h;*bytes=len;*p+=h+len;*n-=h+len;return 1;
}
static inline int ciuki_trust_issuer(const unsigned char *der,size_t bytes,const unsigned char **issuer,size_t *issuer_bytes)
{
    const unsigned char *sequence,*tbs,*skip;size_t n,tn,sn;
    if(!ciuki_trust_tlv(&der,&bytes,0x30,&sequence,&n) || bytes || !ciuki_trust_tlv(&sequence,&n,0x30,&tbs,&tn))return 0;
    if(tn && *tbs==0xa0 && !ciuki_trust_tlv(&tbs,&tn,0xa0,&skip,&sn))return 0;
    if(!ciuki_trust_tlv(&tbs,&tn,2,&skip,&sn) || !ciuki_trust_tlv(&tbs,&tn,0x30,&skip,&sn))return 0;
    *issuer=tbs;size_t before=tn;
    if(!ciuki_trust_tlv(&tbs,&tn,0x30,&skip,&sn))return 0;*issuer_bytes=before-tn;return 1;
}
/* Use a candidate issuer only when its key verifies the child's signature.
 * This local edge check is not a trust verdict: the real chain still ends
 * at ROOT and checks all constraints. It also disambiguates equal Names. */
static inline int ciuki_trust_signed_by(const unsigned char *der,size_t bytes,
    const struct ciuki_trust_cert *issuer,uint32_t days,uint32_t seconds)
{
    br_x509_minimal_context *x=malloc(sizeof(*x));if(!x)return 0;
    br_x509_minimal_init_full(x,&issuer->anchor,1);br_x509_minimal_set_time(x,days,seconds);
    x->vtable->start_chain(&x->vtable,NULL);x->vtable->start_cert(&x->vtable,(uint32_t)bytes);
    x->vtable->append(&x->vtable,der,bytes);x->vtable->end_cert(&x->vtable);
    unsigned e=x->vtable->end_chain(&x->vtable);free(x);return e==0;
}
#endif
