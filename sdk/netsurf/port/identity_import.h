/* Bounded PKCS#8 / PKCS#12 admission using BearSSL primitives.
 * RFC 7292 sections 4, B; RFC 8018 sections 5, 6. SPDX-License-Identifier: MIT */
#ifndef CIUKI_IDENTITY_IMPORT_H
#define CIUKI_IDENTITY_IMPORT_H
/* Transfer-file policy: retain ordinary OpenSSL -iter 1000000 compatibility.
 * Charge every derived digest-output block and the authenticated-safe MAC.
 * One 1M AES/SHA256 PFX needs about 3M units; all-3DES/SHA1 about 7M.
 * The counters belong to one import and are shared across all safe contents. */
#define CIUKI_IMPORT_KDF_ROUNDS 1000000u
#define CIUKI_IMPORT_WORK_LIMIT 8000000ull
#define CIUKI_IMPORT_NESTING_LIMIT 8u
static inline int ciuki_import_charge(struct ciuki_identity *id,uint64_t work)
{
    if(id->import_work>CIUKI_IMPORT_WORK_LIMIT || work>CIUKI_IMPORT_WORK_LIMIT-id->import_work)return -EOVERFLOW;
    id->import_work+=work;return 0;
}
static inline size_t ciuki_import_hash_size(const br_hash_class *h)
{ return (h->desc>>BR_HASHDESC_OUT_OFF)&BR_HASHDESC_OUT_MASK; }
struct ciuki_asn { const unsigned char *p;size_t n; };
static inline int ciuki_asn_get(struct ciuki_asn *s,unsigned tag,struct ciuki_asn *v)
{
    if(s->n<2 || s->p[0]!=tag)return 0;
    size_t h=2,n=s->p[1];if(n&128) {unsigned b=n&127;n=0;if(!b || b>3 || s->n<h+b || !s->p[h])return 0;
        while(b--)n=(n<<8)|s->p[h++];if(n<128)return 0;}
    if(n>s->n-h)return 0;*v=(struct ciuki_asn){s->p+h,n};s->p+=h+n;s->n-=h+n;return 1;
}
static inline int ciuki_asn_oid(struct ciuki_asn *s,const char *oid,size_t n)
{struct ciuki_asn v;return ciuki_asn_get(s,6,&v) && v.n==n && !memcmp(v.p,oid,n);}
#define CIUKI_OID(s,literal) ciuki_asn_oid(s,literal,sizeof(literal)-1)
static inline int ciuki_asn_uint(struct ciuki_asn *s,unsigned *out)
{
    struct ciuki_asn v;if(!ciuki_asn_get(s,2,&v) || !v.n || v.n>4 || (v.p[0]&128))return 0;
    unsigned n=0;for(size_t i=0;i<v.n;i++)n=(n<<8)|v.p[i];*out=n;return 1;
}
static inline void ciuki_import_hmac(const br_hash_class *hash,const void *key,size_t kn,
    const void *a,size_t an,const void *b,size_t bn,void *out)
{
    br_hmac_key_context k;br_hmac_context c;br_hmac_key_init(&k,hash,key,kn);br_hmac_init(&c,&k,0);
    br_hmac_update(&c,a,an);br_hmac_update(&c,b,bn);br_hmac_out(&c,out);
    ciuki_identity_erase(&k,sizeof(k));ciuki_identity_erase(&c,sizeof(c));
}
static inline int ciuki_import_pbkdf(struct ciuki_identity *id,const br_hash_class *hash,const char *password,struct ciuki_asn salt,
    unsigned rounds,unsigned char *out,size_t bytes)
{
    if(!rounds || rounds>CIUKI_IMPORT_KDF_ROUNDS || salt.n>256)return -EINVAL;
    size_t h=ciuki_import_hash_size(hash);int budget=ciuki_import_charge(id,(uint64_t)rounds*((bytes+h-1)/h));if(budget)return budget;
    unsigned char u[64],t[64],counter[4];
    for(unsigned block=1;bytes;block++) {
        counter[0]=block>>24;counter[1]=block>>16;counter[2]=block>>8;counter[3]=block;
        ciuki_import_hmac(hash,password,strlen(password),salt.p,salt.n,counter,4,u);memcpy(t,u,h);
        for(unsigned i=1;i<rounds;i++) {ciuki_import_hmac(hash,password,strlen(password),u,h,NULL,0,u);for(size_t j=0;j<h;j++)t[j]^=u[j];}
        size_t n=bytes<h?bytes:h;memcpy(out,t,n);out+=n;bytes-=n;
    }
    ciuki_identity_erase(u,sizeof(u));ciuki_identity_erase(t,sizeof(t));return 0;
}
static inline int ciuki_import_password(const char *password,unsigned char out[258],size_t *bytes)
{
    size_t n=0;const unsigned char *p=(const unsigned char *)password;
    while(*p) {
        unsigned c=*p++;if(c>=128) {
            unsigned extra;if(c>=0xc2 && c<=0xdf) {extra=1;c&=31;}else if(c>=0xe0 && c<=0xef) {extra=2;c&=15;}else return -EINVAL;
            unsigned min=extra==1?128:2048;while(extra--) {if((*p&0xc0)!=0x80)return -EINVAL;c=(c<<6)|(*p++&63);}
            if(c<min || (c>=0xd800 && c<=0xdfff))return -EINVAL;
        }
        if(n>254)return -EFBIG;out[n++]=c>>8;out[n++]=c;
    }
    out[n++]=0;out[n++]=0;*bytes=n;return 0;
}
static inline int ciuki_import_p12kdf(struct ciuki_identity *id,const br_hash_class *hash,const char *password,struct ciuki_asn salt,
    unsigned rounds,unsigned diversifier,unsigned char *out,size_t bytes)
{
    unsigned char pass[258],input[640],d[64],a[64],b[64];size_t pn;
    if(!rounds || rounds>CIUKI_IMPORT_KDF_ROUNDS || salt.n>256)return -EINVAL;
    size_t h=ciuki_import_hash_size(hash);int budget=ciuki_import_charge(id,(uint64_t)rounds*((bytes+h-1)/h));if(budget)return budget;
    int password_error=ciuki_import_password(password,pass,&pn);
    if(password_error) {ciuki_identity_erase(pass,sizeof(pass));return password_error;}
    size_t sn=salt.n?64*((salt.n+63)/64):0,pp=64*((pn+63)/64),n=sn+pp;
    if(n>sizeof(input)) {ciuki_identity_erase(pass,sizeof(pass));return -EFBIG;}
    for(size_t i=0;i<sn;i++)input[i]=salt.p[i%salt.n];for(size_t i=0;i<pp;i++)input[sn+i]=pass[i%pn];memset(d,diversifier,64);
    while(bytes) {
        br_hash_compat_context ctx;hash->init(&ctx.vtable);hash->update(&ctx.vtable,d,64);hash->update(&ctx.vtable,input,n);hash->out(&ctx.vtable,a);
        for(unsigned i=1;i<rounds;i++) {hash->init(&ctx.vtable);hash->update(&ctx.vtable,a,h);hash->out(&ctx.vtable,a);}
        size_t take=bytes<h?bytes:h;memcpy(out,a,take);bytes-=take;out+=take;
        for(unsigned i=0;i<64;i++)b[i]=a[i%h];
        for(size_t j=0;j<n;j+=64) {unsigned carry=1;for(unsigned i=64;i--;) {carry+=input[j+i]+b[i];input[j+i]=carry;carry>>=8;}}
        ciuki_identity_erase(&ctx,sizeof(ctx));
    }
    ciuki_identity_erase(pass,sizeof(pass));ciuki_identity_erase(input,sizeof(input));ciuki_identity_erase(a,sizeof(a));ciuki_identity_erase(b,sizeof(b));return 0;
}
/* RFC 2268 RC2-CBC, exclusively for importing historical PFX safe contents.
 * The PI permutation is algorithm data from RFC 2268 section 2. */
static inline void ciuki_import_rc2(const unsigned char *key,unsigned keybytes,unsigned bits,
    unsigned char iv[16],unsigned char *data,size_t bytes)
{
    static const unsigned char pi[256]={
        0xd9,0x78,0xf9,0xc4,0x19,0xdd,0xb5,0xed,0x28,0xe9,0xfd,0x79,0x4a,0xa0,0xd8,0x9d,
        0xc6,0x7e,0x37,0x83,0x2b,0x76,0x53,0x8e,0x62,0x4c,0x64,0x88,0x44,0x8b,0xfb,0xa2,
        0x17,0x9a,0x59,0xf5,0x87,0xb3,0x4f,0x13,0x61,0x45,0x6d,0x8d,0x09,0x81,0x7d,0x32,
        0xbd,0x8f,0x40,0xeb,0x86,0xb7,0x7b,0x0b,0xf0,0x95,0x21,0x22,0x5c,0x6b,0x4e,0x82,
        0x54,0xd6,0x65,0x93,0xce,0x60,0xb2,0x1c,0x73,0x56,0xc0,0x14,0xa7,0x8c,0xf1,0xdc,
        0x12,0x75,0xca,0x1f,0x3b,0xbe,0xe4,0xd1,0x42,0x3d,0xd4,0x30,0xa3,0x3c,0xb6,0x26,
        0x6f,0xbf,0x0e,0xda,0x46,0x69,0x07,0x57,0x27,0xf2,0x1d,0x9b,0xbc,0x94,0x43,0x03,
        0xf8,0x11,0xc7,0xf6,0x90,0xef,0x3e,0xe7,0x06,0xc3,0xd5,0x2f,0xc8,0x66,0x1e,0xd7,
        0x08,0xe8,0xea,0xde,0x80,0x52,0xee,0xf7,0x84,0xaa,0x72,0xac,0x35,0x4d,0x6a,0x2a,
        0x96,0x1a,0xd2,0x71,0x5a,0x15,0x49,0x74,0x4b,0x9f,0xd0,0x5e,0x04,0x18,0xa4,0xec,
        0xc2,0xe0,0x41,0x6e,0x0f,0x51,0xcb,0xcc,0x24,0x91,0xaf,0x50,0xa1,0xf4,0x70,0x39,
        0x99,0x7c,0x3a,0x85,0x23,0xb8,0xb4,0x7a,0xfc,0x02,0x36,0x5b,0x25,0x55,0x97,0x31,
        0x2d,0x5d,0xfa,0x98,0xe3,0x8a,0x92,0xae,0x05,0xdf,0x29,0x10,0x67,0x6c,0xba,0xc9,
        0xd3,0x00,0xe6,0xcf,0xe1,0x9e,0xa8,0x2c,0x63,0x16,0x01,0x3f,0x58,0xe2,0x89,0xa9,
        0x0d,0x38,0x34,0x1b,0xab,0x33,0xff,0xb0,0xbb,0x48,0x0c,0x5f,0xb9,0xb1,0xcd,0x2e,
        0xc5,0xf3,0xdb,0x47,0xe5,0xa5,0x9c,0x77,0x0a,0xa6,0x20,0x68,0xfe,0x7f,0xc1,0xad};
    unsigned char l[128];uint16_t k[64];memcpy(l,key,keybytes);
    for(unsigned i=keybytes;i<128;i++)l[i]=pi[(l[i-1]+l[i-keybytes])&255];
    unsigned effective=(bits+7)/8;l[128-effective]=pi[l[128-effective]&((1u<<(8+bits-8*effective))-1)];
    for(int i=127-(int)effective;i>=0;i--)l[i]=pi[l[i+1]^l[i+effective]];
    for(unsigned i=0;i<64;i++)k[i]=(uint16_t)(l[2*i]|l[2*i+1]<<8);
    for(size_t at=0;at<bytes;at+=8) {
        unsigned char saved[8];memcpy(saved,data+at,8);uint16_t r[4];
        for(unsigned i=0;i<4;i++)r[i]=(uint16_t)(data[at+2*i]|data[at+2*i+1]<<8);
        unsigned j=64;static const unsigned shift[]={1,2,3,5};
        for(int round=15;round>=0;round--) {
            for(int i=3;i>=0;i--) {unsigned a=(unsigned)i;unsigned rot=shift[a];
                r[a]=(uint16_t)((r[a]>>rot)|(r[a]<<(16-rot)));
                r[a]=(uint16_t)(r[a]-k[--j]-(r[(a+3)&3]&r[(a+2)&3])-((uint16_t)~r[(a+3)&3]&r[(a+1)&3]));}
            if(round==11 || round==5)for(int i=3;i>=0;i--)r[i]=(uint16_t)(r[i]-k[r[(i+3)&3]&63]);
        }
        for(unsigned i=0;i<4;i++) {data[at+2*i]=(unsigned char)r[i]^iv[2*i];data[at+2*i+1]=(unsigned char)(r[i]>>8)^iv[2*i+1];}
        memcpy(iv,saved,8);ciuki_identity_erase(r,sizeof(r));
    }
    ciuki_identity_erase(l,sizeof(l));ciuki_identity_erase(k,sizeof(k));
}
/* Returns decrypted bytes in a separate allocation. No unauthenticated data is
 * published; PFX MAC verification precedes safe-bag parsing. */
static inline int ciuki_import_decrypt(struct ciuki_identity *id,struct ciuki_asn algorithm,struct ciuki_asn cipher,const char *password,
    unsigned char **plain,size_t *bytes)
{
    if(!cipher.n || cipher.n>CIUKI_IDENTITY_BYTES)return -EINVAL;
    struct ciuki_asn original=algorithm,params,salt,iv={0};unsigned rounds,keybytes=0,rc2bits=0;int des=0,e=0;unsigned char key[32]={0},ivbuf[16]={0};
    if(CIUKI_OID(&algorithm,"\x2a\x86\x48\x86\xf7\x0d\x01\x05\x0d")) {
        struct ciuki_asn kdf,scheme,prf;
        if(!ciuki_asn_get(&algorithm,0x30,&params) || algorithm.n || !ciuki_asn_get(&params,0x30,&kdf) ||
            !CIUKI_OID(&kdf,"\x2a\x86\x48\x86\xf7\x0d\x01\x05\x0c") || !ciuki_asn_get(&kdf,0x30,&salt) || kdf.n)return -EINVAL;
        kdf=salt;if(!ciuki_asn_get(&kdf,4,&salt) || !ciuki_asn_uint(&kdf,&rounds))return -EINVAL;
        unsigned explicit_key=0;if(kdf.n && kdf.p[0]==2 && !ciuki_asn_uint(&kdf,&explicit_key))return -EINVAL;
        const br_hash_class *hash=&br_sha1_vtable;
        if(kdf.n) {
            if(!ciuki_asn_get(&kdf,0x30,&prf) || kdf.n)return -EINVAL;
            struct ciuki_asn original_prf=prf;
            if(CIUKI_OID(&prf,"\x2a\x86\x48\x86\xf7\x0d\x02\x09"))hash=&br_sha256_vtable;
            else {prf=original_prf;if(!CIUKI_OID(&prf,"\x2a\x86\x48\x86\xf7\x0d\x02\x07"))return -ENOTSUP;}
            struct ciuki_asn null;if(prf.n && (!ciuki_asn_get(&prf,5,&null) || null.n || prf.n))return -EINVAL;
        }
        if(!ciuki_asn_get(&params,0x30,&scheme) || params.n)return -EINVAL;
        struct ciuki_asn oid;if(!ciuki_asn_get(&scheme,6,&oid) || oid.n!=9 || memcmp(oid.p,"\x60\x86\x48\x01\x65\x03\x04\x01",8))return -EINVAL;
        keybytes=oid.p[8]==2?16:oid.p[8]==22?24:oid.p[8]==42?32:0;
        if(!keybytes || (explicit_key && explicit_key!=keybytes) || !ciuki_asn_get(&scheme,4,&iv) || iv.n!=16 || scheme.n)return -EINVAL;
        if(cipher.n%16)return -EINVAL;
        memcpy(ivbuf,iv.p,16);e=ciuki_import_pbkdf(id,hash,password,salt,rounds,key,keybytes);
    } else {
        /* Historical PKCS#12 SHA1 PBE with TripleDES or RC2 safe bags. */
        algorithm=original;
        struct ciuki_asn oid;
        if(!ciuki_asn_get(&algorithm,6,&oid) || oid.n!=10 || memcmp(oid.p,"\x2a\x86\x48\x86\xf7\x0d\x01\x0c\x01",9) ||
            (oid.p[9]!=3 && oid.p[9]!=4 && oid.p[9]!=5 && oid.p[9]!=6) || !ciuki_asn_get(&algorithm,0x30,&params) || algorithm.n || !ciuki_asn_get(&params,4,&salt) ||
            !ciuki_asn_uint(&params,&rounds) || params.n)return -ENOTSUP;
        if(cipher.n%8)return -EINVAL;
        des=1;keybytes=oid.p[9]==3?24:oid.p[9]==6?5:16;rc2bits=oid.p[9]>=5?keybytes*8:0;e=ciuki_import_p12kdf(id,&br_sha1_vtable,password,salt,rounds,1,key,keybytes);
        if(!e)e=ciuki_import_p12kdf(id,&br_sha1_vtable,password,salt,rounds,2,ivbuf,8);
    }
    if(e) {ciuki_identity_erase(key,sizeof(key));ciuki_identity_erase(ivbuf,sizeof(ivbuf));return e;}
    size_t block=des?8:16;
    unsigned char *out=malloc(cipher.n);if(!out) {ciuki_identity_erase(key,sizeof(key));return -ENOMEM;}memcpy(out,cipher.p,cipher.n);
    if(rc2bits)ciuki_import_rc2(key,keybytes,rc2bits,ivbuf,out,cipher.n);
    else if(des) {br_des_ct_cbcdec_keys ctx;br_des_ct_cbcdec_init(&ctx,key,keybytes);br_des_ct_cbcdec_run(&ctx,ivbuf,out,cipher.n);ciuki_identity_erase(&ctx,sizeof(ctx));}
    else {br_aes_ct_cbcdec_keys ctx;br_aes_ct_cbcdec_init(&ctx,key,keybytes);br_aes_ct_cbcdec_run(&ctx,ivbuf,out,cipher.n);ciuki_identity_erase(&ctx,sizeof(ctx));}
    ciuki_identity_erase(key,sizeof(key));unsigned pad=out[cipher.n-1],bad=!pad || pad>block;
    for(size_t i=0;i<block;i++)if(i<pad && out[cipher.n-1-i]!=pad)bad=1;
    if(bad) {ciuki_identity_erase(out,cipher.n);free(out);return -EACCES;}*plain=out;*bytes=cipher.n-pad;return 0;
}
static inline int ciuki_import_pem(struct ciuki_identity *id,const char *name,struct ciuki_asn value)
{
    int private_key=!strcmp(name,"PRIVATE KEY") || !strcmp(name,"RSA PRIVATE KEY") || !strcmp(name,"EC PRIVATE KEY");
    if(private_key && id->import_keys)return -EINVAL;
    if(private_key)id->import_keys++;
    size_t n=br_pem_encode(NULL,value.p,value.n,name,0);if(n>=sizeof(id->pem)-id->bytes)return -EFBIG;
    br_pem_encode(id->pem+id->bytes,value.p,value.n,name,0);id->bytes+=n;return 0;
}
static inline int ciuki_import_key(struct ciuki_identity *id,struct ciuki_asn value,const char *password)
{
    if(id->import_keys)return -EINVAL; /* Refuse the second key before any KDF. */
    struct ciuki_asn seq,algorithm,cipher;
    if(!ciuki_asn_get(&value,0x30,&seq) || value.n || !ciuki_asn_get(&seq,0x30,&algorithm) || !ciuki_asn_get(&seq,4,&cipher) || seq.n)return -EINVAL;
    unsigned char *plain=NULL;size_t bytes=0;int e=ciuki_import_decrypt(id,algorithm,cipher,password,&plain,&bytes);
    if(!e)e=ciuki_import_pem(id,"PRIVATE KEY",(struct ciuki_asn){plain,bytes}); /* l10n-ignore */
    if(plain) {ciuki_identity_erase(plain,cipher.n);free(plain);}return e;
}
static inline int ciuki_import_bags_depth(struct ciuki_identity *id,struct ciuki_asn safe,const char *password,unsigned depth)
{
    if(depth>CIUKI_IMPORT_NESTING_LIMIT)return -EOVERFLOW;
    struct ciuki_asn seq;if(!ciuki_asn_get(&safe,0x30,&seq) || safe.n)return -EINVAL;
    while(seq.n) {
        struct ciuki_asn bag,oid,value;if(!ciuki_asn_get(&seq,0x30,&bag) || !ciuki_asn_get(&bag,6,&oid) || !ciuki_asn_get(&bag,0xa0,&value))return -EINVAL;
        if(oid.n!=11 || memcmp(oid.p,"\x2a\x86\x48\x86\xf7\x0d\x01\x0c\x0a\x01",10))return -ENOTSUP;
        int e;
        if(oid.p[10]==1)e=ciuki_import_pem(id,"PRIVATE KEY",value); /* l10n-ignore */
        else if(oid.p[10]==2)e=ciuki_import_key(id,value,password);
        else if(oid.p[10]==3) {
            struct ciuki_asn cert,wrapped,der;
            if(!ciuki_asn_get(&value,0x30,&cert) || value.n || !CIUKI_OID(&cert,"\x2a\x86\x48\x86\xf7\x0d\x01\x09\x16\x01") ||
                !ciuki_asn_get(&cert,0xa0,&wrapped) || cert.n || !ciuki_asn_get(&wrapped,4,&der) || wrapped.n)return -EINVAL;
            e=ciuki_import_pem(id,"CERTIFICATE",der);
        } else if(oid.p[10]==6)e=ciuki_import_bags_depth(id,value,password,depth+1);
        else return -ENOTSUP;
        if(e)return e;
        if(bag.n) {struct ciuki_asn attributes;if(!ciuki_asn_get(&bag,0x31,&attributes) || bag.n)return -EINVAL;}
    }
    return 0;
}
static inline int ciuki_import_bags(struct ciuki_identity *id,struct ciuki_asn safe,const char *password)
{ return ciuki_import_bags_depth(id,safe,password,0); }
static inline int ciuki_import_pfx(struct ciuki_identity *id,struct ciuki_asn file,const char *password)
{
    struct ciuki_asn pfx,content,wrapped,auth,mac,info,algorithm,digest,salt;unsigned version,rounds=1;
    if(!ciuki_asn_get(&file,0x30,&pfx) || file.n || !ciuki_asn_uint(&pfx,&version) || version!=3 ||
        !ciuki_asn_get(&pfx,0x30,&content) || !CIUKI_OID(&content,"\x2a\x86\x48\x86\xf7\x0d\x01\x07\x01") ||
        !ciuki_asn_get(&content,0xa0,&wrapped) || content.n || !ciuki_asn_get(&wrapped,4,&auth) || wrapped.n ||
        !ciuki_asn_get(&pfx,0x30,&mac) || pfx.n || !ciuki_asn_get(&mac,0x30,&info) || !ciuki_asn_get(&info,0x30,&algorithm))return -EINVAL;
    struct ciuki_asn oid;if(!ciuki_asn_get(&algorithm,6,&oid))return -EINVAL;
    const br_hash_class *hash=oid.n==5 && !memcmp(oid.p,"\x2b\x0e\x03\x02\x1a",5)?&br_sha1_vtable:
        oid.n==9 && !memcmp(oid.p,"\x60\x86\x48\x01\x65\x03\x04\x02\x01",9)?&br_sha256_vtable:NULL;
    struct ciuki_asn null;if(algorithm.n && (!ciuki_asn_get(&algorithm,5,&null) || null.n || algorithm.n))return -EINVAL;
    if(!hash || !ciuki_asn_get(&info,4,&digest) || info.n || digest.n!=ciuki_import_hash_size(hash) || !ciuki_asn_get(&mac,4,&salt) ||
        (mac.n && !ciuki_asn_uint(&mac,&rounds)) || mac.n)return -EINVAL;
    unsigned char key[64]={0},sum[64]={0};int e=ciuki_import_p12kdf(id,hash,password,salt,rounds,3,key,ciuki_import_hash_size(hash));
    if(!e)e=ciuki_import_charge(id,2+(auth.n+63)/64);
    if(!e)ciuki_import_hmac(hash,key,ciuki_import_hash_size(hash),auth.p,auth.n,NULL,0,sum);
    unsigned bad=0;for(size_t i=0;i<digest.n;i++)bad|=sum[i]^digest.p[i];ciuki_identity_erase(key,sizeof(key));ciuki_identity_erase(sum,sizeof(sum));
    if(e)return e;if(bad)return -EACCES;
    struct ciuki_asn safes;if(!ciuki_asn_get(&auth,0x30,&safes) || auth.n)return -EINVAL;
    while(safes.n) {
        if(!ciuki_asn_get(&safes,0x30,&content) || !ciuki_asn_get(&content,6,&oid) || !ciuki_asn_get(&content,0xa0,&wrapped) || content.n)return -EINVAL;
        if(oid.n!=9 || memcmp(oid.p,"\x2a\x86\x48\x86\xf7\x0d\x01\x07",8))return -ENOTSUP;
        if(oid.p[8]==1) {struct ciuki_asn safe;if(!ciuki_asn_get(&wrapped,4,&safe) || wrapped.n)return -EINVAL;e=ciuki_import_bags(id,safe,password);}
        else if(oid.p[8]==6) {
            struct ciuki_asn encrypted,eci,cipher;unsigned v;
            if(!ciuki_asn_get(&wrapped,0x30,&encrypted) || wrapped.n || !ciuki_asn_uint(&encrypted,&v) || v ||
                !ciuki_asn_get(&encrypted,0x30,&eci) || encrypted.n || !CIUKI_OID(&eci,"\x2a\x86\x48\x86\xf7\x0d\x01\x07\x01") ||
                !ciuki_asn_get(&eci,0x30,&algorithm) || !ciuki_asn_get(&eci,0x80,&cipher) || eci.n)return -EINVAL;
            unsigned char *plain=NULL;size_t bytes=0;e=ciuki_import_decrypt(id,algorithm,cipher,password,&plain,&bytes);
            if(!e)e=ciuki_import_bags(id,(struct ciuki_asn){plain,bytes},password);
            if(plain) {ciuki_identity_erase(plain,cipher.n);free(plain);}
        } else return -ENOTSUP;
        if(e)return e;
    }
    return 0;
}
#endif
