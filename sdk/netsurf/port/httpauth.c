/* HTTP Basic, Digest and NTLM authentication values (fx-bc-nw5).
 * RFC 9110 section 11 (challenge grammar), RFC 7617 (Basic), RFC 7616 and
 * RFC 2617 (Digest), MS-NLMP sections 2.2.1, 2.2.2.1, 3.1.5.1.2, 3.3.2 and
 * MS-NTHT (NTLM over HTTP), RFC 1320 (MD4). Hashes other than MD4 come from
 * BearSSL, already linked for TLS. SPDX-License-Identifier: MIT */
#include "httpauth.h"
#include <bearssl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static void wipe(void *p,size_t n) { volatile unsigned char *v=p;while(n--)*v++=0; }
static bool tchar(unsigned c)
{ return (c>='0'&&c<='9')||(c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c&&strchr("!#$%&'*+-.^_`|~",(int)c)); }
static bool b64char(unsigned c)
{ return (c>='0'&&c<='9')||(c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c&&strchr("-._~+/",(int)c)); }

size_t ciuki_auth_base64(const unsigned char *in,size_t n,char *out,size_t cap)
{
    static const char digits[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t need=4*((n+2)/3);if(need+1>cap)return 0;
    size_t at=0;
    for(size_t i=0;i<n;i+=3) {
        unsigned a=in[i],b=i+1<n?in[i+1]:0,c=i+2<n?in[i+2]:0;
        out[at++]=digits[a>>2];out[at++]=digits[((a&3)<<4)|(b>>4)];
        out[at++]=i+1<n?digits[((b&15)<<2)|(c>>6)]:'=';out[at++]=i+2<n?digits[c&63]:'=';
    }
    out[at]=0;return at;
}
static int unbase64(const char *s,size_t n,unsigned char *out,size_t cap)
{
    if(n%4)return -1;
    size_t at=0;unsigned bits=0,count=0,pad=0;
    for(size_t i=0;i<n;i++) {
        unsigned c=(unsigned char)s[i],v;
        if(c=='=') { if(i+2<n || ++pad>2)return -1;continue; }
        if(pad)return -1;
        if(c>='A'&&c<='Z')v=c-'A';else if(c>='a'&&c<='z')v=c-'a'+26;else if(c>='0'&&c<='9')v=c-'0'+52;
        else if(c=='+')v=62;else if(c=='/')v=63;else return -1;
        bits=bits<<6|v;
        if(++count==4) {
            if(at+3>cap)return -1;
            out[at++]=(unsigned char)(bits>>16);out[at++]=(unsigned char)(bits>>8);out[at++]=(unsigned char)bits;count=0;bits=0;
        }
    }
    if(count) {
        if(count==1)return -1;
        bits<<=6*(4-count);
        if(at+count-1>cap)return -1;
        out[at++]=(unsigned char)(bits>>16);if(count==3)out[at++]=(unsigned char)(bits>>8);
    }
    return (int)at;
}

/* ---- challenge parsing (RFC 9110 section 11.2) */
struct param { const char *name,*value;size_t name_bytes,value_bytes;bool quoted; };
/* Copies a token or quoted-string value, removing quoted-pair escapes. */
static bool copy_value(const struct param *p,char *out,size_t cap)
{
    size_t at=0;
    for(size_t i=0;i<p->value_bytes;i++) {
        char c=p->value[i];
        if(p->quoted && c=='\\' && i+1<p->value_bytes)c=p->value[++i];
        if(at+1>=cap)return false;
        out[at++]=c;
    }
    out[at]=0;return true;
}
static bool named(const struct param *p,const char *name)
{ return p->name_bytes==strlen(name) && !strncasecmp(p->name,name,p->name_bytes); }
static bool value_is(const struct param *p,const char *word)
{ return p->value_bytes==strlen(word) && !strncasecmp(p->value,word,p->value_bytes); }
static unsigned rank(const struct ciuki_auth_challenge *c) { return (unsigned)c->scheme; }
struct pending { struct ciuki_auth_challenge c;bool valid,qop_present,unsupported,nonce; };
static void begin(struct pending *p,const char *scheme,size_t n)
{
    memset(&p->c,0,sizeof(p->c));p->valid=true;p->qop_present=p->unsupported=p->nonce=false;
    if(n==5 && !strncasecmp(scheme,"Basic",5))p->c.scheme=CIUKI_AUTH_BASIC;
    else if(n==6 && !strncasecmp(scheme,"Digest",6))p->c.scheme=CIUKI_AUTH_DIGEST;
    else if(n==4 && !strncasecmp(scheme,"NTLM",4))p->c.scheme=CIUKI_AUTH_NTLM;
    else p->unsupported=true;
}
static void param(struct pending *p,const struct param *a)
{
    struct ciuki_auth_challenge *c=&p->c;
    if(p->unsupported)return;
    if(named(a,"realm")) { if(!copy_value(a,c->realm,sizeof(c->realm)))p->unsupported=true;else c->has_realm=true; }
    else if(c->scheme!=CIUKI_AUTH_DIGEST)return;
    else if(named(a,"nonce")) { if(!copy_value(a,c->nonce,sizeof(c->nonce)))p->unsupported=true;else p->nonce=true; }
    else if(named(a,"opaque")) { if(!copy_value(a,c->opaque,sizeof(c->opaque)))p->unsupported=true;else c->has_opaque=true; }
    else if(named(a,"stale"))c->stale=value_is(a,"true");
    else if(named(a,"userhash"))c->userhash=value_is(a,"true");
    else if(named(a,"algorithm")) {
        if(value_is(a,"MD5"));else if(value_is(a,"MD5-sess"))c->sess=true;
        else if(value_is(a,"SHA-256"))c->sha256=true;else if(value_is(a,"SHA-256-sess"))c->sha256=c->sess=true;
        else p->unsupported=true;
    } else if(named(a,"qop")) {
        p->qop_present=true;
        for(size_t i=0;i<a->value_bytes;) {
            while(i<a->value_bytes && (a->value[i]==' '||a->value[i]=='\t'||a->value[i]==','))i++;
            size_t start=i;while(i<a->value_bytes && a->value[i]!=',' && a->value[i]!=' ' && a->value[i]!='\t')i++;
            if(i-start==4 && !strncasecmp(a->value+start,"auth",4))c->qop_auth=true;
        }
    }
}
static int finish_challenge(struct pending *p,struct ciuki_auth_challenge *best)
{
    if(!p->valid)return 0;
    p->valid=false;
    if(p->unsupported)return 0;
    /* RFC 7616 3.3: qop is optional (RFC 2069 compatibility), but only
     * "auth" is implemented: auth-int would hash the entity body. */
    if(p->c.scheme==CIUKI_AUTH_DIGEST && (!p->nonce || !p->c.has_realm || (p->qop_present && !p->c.qop_auth)))return 0;
    /* RFC 7616 3.7: the first supported Digest challenge, the server's most
     * preferred algorithm; across schemes curl's order, Digest>NTLM>Basic. */
    if(rank(&p->c)>rank(best))*best=p->c;
    return 1;
}
int ciuki_auth_parse(const char *s,size_t n,struct ciuki_auth_challenge *best)
{
    struct pending *p=calloc(1,sizeof(*p));if(!p)return -1;
    struct ciuki_auth_challenge *start=malloc(sizeof(*start));if(!start) { free(p);return -1; }
    *start=*best;
    int found=0;size_t i=0;bool error=false;
    while(i<n && !error) {
        while(i<n && (s[i]==' '||s[i]=='\t'||s[i]==','))i++;
        if(i>=n)break;
        size_t a=i;while(i<n && tchar((unsigned char)s[i]))i++;
        size_t name=i-a;if(!name) { error=true;break; }
        size_t after=i;while(i<n && (s[i]==' '||s[i]=='\t'))i++;
        if(i<n && s[i]=='=' && p->valid) {
            /* auth-param of the current challenge, unless token68 padding. */
            size_t v=i+1;while(v<n && (s[v]==' '||s[v]=='\t'))v++;
            struct param q={s+a,NULL,name,0,false};
            if(v<n && s[v]=='"') {
                size_t j=v+1;
                while(j<n && s[j]!='"') { if(s[j]=='\\')j++;j++; }
                if(j>=n) { error=true;break; }
                q.value=s+v+1;q.value_bytes=j-v-1;q.quoted=true;i=j+1;
            } else {
                size_t j=v;while(j<n && tchar((unsigned char)s[j]))j++;
                if(j==v) { error=true;break; }
                q.value=s+v;q.value_bytes=j-v;i=j;
            }
            param(p,&q);
            while(i<n && (s[i]==' '||s[i]=='\t'))i++;
            if(i<n && s[i]!=',') { error=true;break; }
            continue;
        }
        /* A new challenge: scheme [ token68 | auth-param ]. */
        found+=finish_challenge(p,best);
        begin(p,s+a,name);
        i=after;
        if(i<n && s[i]!=' ' && s[i]!='\t' && s[i]!=',') { error=true;break; }
        while(i<n && (s[i]==' '||s[i]=='\t'))i++;
        size_t t=i;while(t<n && b64char((unsigned char)s[t]))t++;
        size_t eq=t;while(eq<n && s[eq]=='=')eq++;
        size_t end=eq;while(end<n && (s[end]==' '||s[end]=='\t'))end++;
        /* token68 (only '=' padding after its characters, then the end or a
         * comma); anything else is read as auth-params by the loop. */
        if(t>i && (end==n || s[end]==',')) {
            if(p->c.scheme==CIUKI_AUTH_NTLM && !p->unsupported) {
                int bytes=unbase64(s+i,eq-i,p->c.token,sizeof(p->c.token));
                if(bytes<0)p->unsupported=true;else p->c.token_bytes=(size_t)bytes;
            }
            i=end;
        }
    }
    if(!error)found+=finish_challenge(p,best);
    if(error) { *best=*start;found=-1; }
    wipe(p,sizeof(*p));free(p);free(start);
    return found;
}

int ciuki_auth_split(const char *userpass,char *user,size_t ucap,char *password,size_t pcap)
{
    const char *colon=userpass?strchr(userpass,':'):NULL;
    if(!colon || (size_t)(colon-userpass)>=ucap || strlen(colon+1)>=pcap || colon==userpass)return -1;
    memcpy(user,userpass,(size_t)(colon-userpass));user[colon-userpass]=0;strcpy(password,colon+1);
    for(const unsigned char *c=(const void *)userpass;*c;c++)if(*c<32 || *c==127)return -1;
    return 0;
}

/* ---- Basic (RFC 7617: UTF-8 user-pass, the user id has no colon) */
int ciuki_auth_basic(char *out,size_t cap,const char *user,const char *password)
{
    size_t u=strlen(user),p=strlen(password);
    if(!u || strchr(user,':') || u+p+1>512)return -1;
    unsigned char plain[513];memcpy(plain,user,u);plain[u]=':';memcpy(plain+u+1,password,p);
    if(cap<7) { wipe(plain,sizeof(plain));return -1; }
    memcpy(out,"Basic ",6);
    size_t n=ciuki_auth_base64(plain,u+1+p,out+6,cap-6);wipe(plain,sizeof(plain));
    return n?0:-1;
}

/* ---- Digest (RFC 7616 section 3.4) */
static void hex(const unsigned char *in,size_t n,char *out)
{ static const char d[]="0123456789abcdef";for(size_t i=0;i<n;i++) { out[2*i]=d[in[i]>>4];out[2*i+1]=d[in[i]&15]; }out[2*n]=0; }
struct digest { const br_hash_class *cls;br_hash_compat_context ctx;size_t bytes; };
static void h_begin(struct digest *d,bool sha) { d->cls=sha?&br_sha256_vtable:&br_md5_vtable;d->bytes=sha?32:16;d->cls->init(&d->ctx.vtable); }
static void h_add(struct digest *d,const char *s) { d->cls->update(&d->ctx.vtable,s,strlen(s)); }
static void h_sep(struct digest *d) { d->cls->update(&d->ctx.vtable,":",1); }
static void h_hex(struct digest *d,char out[65]) { unsigned char raw[32];d->cls->out(&d->ctx.vtable,raw);hex(raw,d->bytes,out);wipe(raw,sizeof(raw)); }
static bool ascii(const char *s) { for(;*s;s++)if((unsigned char)*s>=0x80)return false;return true; }
static bool safe_quoted(const char *s)
{ for(;*s;s++)if((unsigned char)*s<32 || *s=='"' || *s=='\\' || *s==127)return false;return true; }
int ciuki_auth_digest(char *out,size_t cap,const struct ciuki_auth_challenge *c,const char *user,
                      const char *password,const char *method,const char *uri,const char *cnonce,unsigned nc)
{
    if(c->scheme!=CIUKI_AUTH_DIGEST || !*user || !nc || !safe_quoted(uri) || !safe_quoted(cnonce) ||
       !safe_quoted(c->realm) || !safe_quoted(c->nonce) || !safe_quoted(c->opaque))return -1;
    for(const char *m=method;*m;m++)if(!tchar((unsigned char)*m))return -1;
    struct digest d;char ha1[65],ha2[65],response[65],name[65],count[9];
    snprintf(count,sizeof(count),"%08x",nc);
    h_begin(&d,c->sha256);h_add(&d,user);h_sep(&d);h_add(&d,c->realm);h_sep(&d);h_add(&d,password);h_hex(&d,ha1);
    if(c->sess) { h_begin(&d,c->sha256);h_add(&d,ha1);h_sep(&d);h_add(&d,c->nonce);h_sep(&d);h_add(&d,cnonce);h_hex(&d,ha1); }
    h_begin(&d,c->sha256);h_add(&d,method);h_sep(&d);h_add(&d,uri);h_hex(&d,ha2);
    h_begin(&d,c->sha256);h_add(&d,ha1);h_sep(&d);h_add(&d,c->nonce);h_sep(&d);
    if(c->qop_auth) { h_add(&d,count);h_sep(&d);h_add(&d,cnonce);h_sep(&d);h_add(&d,"auth");h_sep(&d); }
    h_add(&d,ha2);h_hex(&d,response);wipe(ha1,sizeof(ha1));
    /* 3.4.4: the user name hash comes after every other hash. A name that
     * cannot be a quoted-string uses username* (RFC 8187), as 3.4 allows. */
    char user_field[600];
    if(c->userhash) { h_begin(&d,c->sha256);h_add(&d,user);h_sep(&d);h_add(&d,c->realm);h_hex(&d,name);snprintf(user_field,sizeof(user_field),"username=\"%s\"",name); }
    else if(safe_quoted(user) && ascii(user))
        snprintf(user_field,sizeof(user_field),"username=\"%s\"",user);
    else {
        size_t at=(size_t)snprintf(user_field,sizeof(user_field),"username*=UTF-8''");
        for(const unsigned char *p=(const void *)user;*p;p++) {
            if(at+4>=sizeof(user_field))return -1;
            if(tchar(*p) && *p!='%' && *p!='\'' && *p!='*')user_field[at++]=(char)*p;
            else at+=(size_t)snprintf(user_field+at,sizeof(user_field)-at,"%%%02X",*p);
        }
        user_field[at]=0;
    }
    const char *algorithm=c->sha256?(c->sess?"SHA-256-sess":"SHA-256"):(c->sess?"MD5-sess":"MD5");
    int n;
    if(c->qop_auth)
        n=snprintf(out,cap,"Digest %s, realm=\"%s\", uri=\"%s\", algorithm=%s, nonce=\"%s\", nc=%s, cnonce=\"%s\", qop=auth, response=\"%s\"%s%s%s%s", /* l10n-ignore: HTTP field */
            user_field,c->realm,uri,algorithm,c->nonce,count,cnonce,response,c->has_opaque?", opaque=\"":"",c->has_opaque?c->opaque:"",c->has_opaque?"\"":"",c->userhash?", userhash=true":""); /* l10n-ignore: HTTP field */
    else
        n=snprintf(out,cap,"Digest %s, realm=\"%s\", uri=\"%s\", algorithm=%s, nonce=\"%s\", response=\"%s\"%s%s%s%s", /* l10n-ignore: HTTP field */
            user_field,c->realm,uri,algorithm,c->nonce,response,c->has_opaque?", opaque=\"":"",c->has_opaque?c->opaque:"",c->has_opaque?"\"":"",c->userhash?", userhash=true":""); /* l10n-ignore: HTTP field */
    return n<0 || (size_t)n>=cap?-1:0;
}

/* ---- MD4 (RFC 1320), only for the NT one-way function */
#define F(x,y,z) (((x)&(y))|(~(x)&(z)))
#define G(x,y,z) (((x)&(y))|((x)&(z))|((y)&(z)))
#define H(x,y,z) ((x)^(y)^(z))
#define ROL(x,s) (((x)<<(s))|((x)>>(32-(s))))
static void md4_block(uint32_t st[4],const unsigned char *b)
{
    uint32_t x[16],a=st[0],bb=st[1],c=st[2],d=st[3];
    for(unsigned i=0;i<16;i++)x[i]=(uint32_t)b[4*i]|(uint32_t)b[4*i+1]<<8|(uint32_t)b[4*i+2]<<16|(uint32_t)b[4*i+3]<<24;
    static const unsigned r1[4]={3,7,11,19},r2[4]={3,5,9,13},r3[4]={3,9,11,15};
    static const unsigned o3[16]={0,8,4,12,2,10,6,14,1,9,5,13,3,11,7,15};
    for(unsigned i=0;i<16;i++) { uint32_t t=a+F(bb,c,d)+x[i];t=ROL(t,r1[i%4]);a=d;d=c;c=bb;bb=t; }
    for(unsigned i=0;i<16;i++) { unsigned k=(i%4)*4+i/4;uint32_t t=a+G(bb,c,d)+x[k]+0x5a827999u;t=ROL(t,r2[i%4]);a=d;d=c;c=bb;bb=t; }
    for(unsigned i=0;i<16;i++) { uint32_t t=a+H(bb,c,d)+x[o3[i]]+0x6ed9eba1u;t=ROL(t,r3[i%4]);a=d;d=c;c=bb;bb=t; }
    st[0]+=a;st[1]+=bb;st[2]+=c;st[3]+=d;wipe(x,sizeof(x));
}
void ciuki_auth_md4(const void *data,size_t n,unsigned char out[16])
{
    uint32_t st[4]={0x67452301u,0xefcdab89u,0x98badcfeu,0x10325476u};
    const unsigned char *p=data;size_t left=n;
    while(left>=64) { md4_block(st,p);p+=64;left-=64; }
    unsigned char tail[128]={0};memcpy(tail,p,left);tail[left]=0x80;
    size_t blocks=left<56?1:2;uint64_t bits=(uint64_t)n*8;
    for(unsigned i=0;i<8;i++)tail[blocks*64-8+i]=(unsigned char)(bits>>(8*i));
    for(size_t i=0;i<blocks;i++)md4_block(st,tail+64*i);
    for(unsigned i=0;i<4;i++)for(unsigned k=0;k<4;k++)out[4*i+k]=(unsigned char)(st[i]>>(8*k));
    wipe(tail,sizeof(tail));wipe(st,sizeof(st));
}

/* ---- NTLM (MS-NLMP) */
/* UTF-8 to UTF-16LE; upper selects the uppercase NTOWFv2 user name. Windows
 * uses RtlUpcaseUnicodeString; this covers ASCII and Latin-1 letters. */
static int utf16(const char *s,bool upper,unsigned char *out,size_t cap)
{
    size_t at=0;const unsigned char *p=(const void *)s;
    while(*p) {
        uint32_t c;unsigned extra;
        if(*p<0x80) { c=*p;extra=0; }
        else if((*p&0xe0)==0xc0) { c=*p&0x1f;extra=1; }
        else if((*p&0xf0)==0xe0) { c=*p&0x0f;extra=2; }
        else if((*p&0xf8)==0xf0) { c=*p&0x07;extra=3; }
        else return -1;
        p++;
        for(unsigned i=0;i<extra;i++,p++) { if((*p&0xc0)!=0x80)return -1;c=c<<6|(*p&0x3f); }
        if(c>0x10ffff || (c>=0xd800 && c<=0xdfff))return -1;
        if(upper && ((c>='a' && c<='z') || (c>=0xe0 && c<=0xfe && c!=0xf7)))c-=32;
        if(c>=0x10000) {
            if(at+4>cap)return -1;
            uint32_t v=c-0x10000,hi=0xd800|(v>>10),lo=0xdc00|(v&0x3ff);
            out[at++]=(unsigned char)hi;out[at++]=(unsigned char)(hi>>8);out[at++]=(unsigned char)lo;out[at++]=(unsigned char)(lo>>8);
        } else { if(at+2>cap)return -1;out[at++]=(unsigned char)c;out[at++]=(unsigned char)(c>>8); }
    }
    return (int)at;
}
static void hmac_md5(const unsigned char *key,size_t key_bytes,const unsigned char *a,size_t an,const unsigned char *b,size_t bn,unsigned char out[16])
{
    br_hmac_key_context kc;br_hmac_context hc;
    br_hmac_key_init(&kc,&br_md5_vtable,key,key_bytes);br_hmac_init(&hc,&kc,0);
    if(an)br_hmac_update(&hc,a,an);if(bn)br_hmac_update(&hc,b,bn);
    br_hmac_out(&hc,out);wipe(&kc,sizeof(kc));wipe(&hc,sizeof(hc));
}
int ciuki_auth_ntowfv2(const char *user,const char *domain,const char *password,unsigned char out[16])
{
    unsigned char pw[512],id[1024],nt[16];
    int pn=utf16(password,false,pw,sizeof(pw));
    int un=utf16(user,true,id,sizeof(id));
    int dn=un<0?-1:utf16(domain,false,id+un,sizeof(id)-(size_t)un);
    if(pn<0 || un<0 || dn<0) { wipe(pw,sizeof(pw));return -1; }
    ciuki_auth_md4(pw,(size_t)pn,nt);
    hmac_md5(nt,16,id,(size_t)(un+dn),NULL,0,out);
    wipe(pw,sizeof(pw));wipe(nt,sizeof(nt));wipe(id,sizeof(id));return 0;
}
int ciuki_auth_ntlmv2_response(const unsigned char key[16],const unsigned char server[8],const unsigned char client[8],
                               uint64_t filetime,const unsigned char *info,size_t info_bytes,
                               unsigned char *out,size_t cap,unsigned char lm[24])
{
    /* temp = 0x01 0x01 Z(6) Time ClientChallenge Z(4) ServerName Z(4) */
    size_t temp_bytes=28+info_bytes+4;
    if(16+temp_bytes>cap)return -1;
    unsigned char *temp=out+16;memset(temp,0,temp_bytes);temp[0]=1;temp[1]=1;
    for(unsigned i=0;i<8;i++)temp[8+i]=(unsigned char)(filetime>>(8*i));
    memcpy(temp+16,client,8);memcpy(temp+28,info,info_bytes);
    hmac_md5(key,16,server,8,temp,temp_bytes,out);
    hmac_md5(key,16,server,8,client,8,lm);memcpy(lm+16,client,8);
    return (int)(16+temp_bytes);
}
static void put16(unsigned char *p,unsigned v) { p[0]=(unsigned char)v;p[1]=(unsigned char)(v>>8); }
static void put32(unsigned char *p,uint32_t v) { for(unsigned i=0;i<4;i++)p[i]=(unsigned char)(v>>(8*i)); }
static unsigned get16(const unsigned char *p) { return (unsigned)p[0]|(unsigned)p[1]<<8; }
static uint32_t get32(const unsigned char *p) { return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
#define NTLMSSP_NEGOTIATE_UNICODE 0x00000001u
#define NTLM_NEGOTIATE_OEM 0x00000002u
#define NTLMSSP_REQUEST_TARGET 0x00000004u
#define NTLMSSP_NEGOTIATE_NTLM 0x00000200u
#define NTLMSSP_NEGOTIATE_ALWAYS_SIGN 0x00008000u
#define NTLMSSP_NEGOTIATE_EXTENDED_SESSIONSECURITY 0x00080000u
#define NTLMSSP_NEGOTIATE_TARGET_INFO 0x00800000u
#define NEGOTIATE_FLAGS (NTLMSSP_NEGOTIATE_UNICODE|NTLM_NEGOTIATE_OEM|NTLMSSP_REQUEST_TARGET|NTLMSSP_NEGOTIATE_NTLM|\
                         NTLMSSP_NEGOTIATE_ALWAYS_SIGN|NTLMSSP_NEGOTIATE_EXTENDED_SESSIONSECURITY)
static const unsigned char signature[8]={'N','T','L','M','S','S','P',0};
int ciuki_auth_ntlm_negotiate(char *out,size_t cap)
{
    /* 2.2.1.1 NEGOTIATE_MESSAGE: no domain or workstation supplied. */
    unsigned char m[32]={0};memcpy(m,signature,8);put32(m+8,1);put32(m+12,NEGOTIATE_FLAGS);
    put32(m+20,32);put32(m+28,32);
    if(cap<6)return -1;memcpy(out,"NTLM ",5);
    return ciuki_auth_base64(m,sizeof(m),out+5,cap-5)?0:-1;
}
int ciuki_auth_ntlm_authenticate(char *out,size_t cap,const struct ciuki_auth_challenge *c,const char *user,
                                 const char *domain,const char *password,const char *workstation,
                                 const unsigned char client[8],uint64_t filetime)
{
    /* 2.2.1.2 CHALLENGE_MESSAGE: signature, type 2, TargetName, flags,
     * ServerChallenge at 24, TargetInfo fields at 40. */
    const unsigned char *t=c->token;size_t n=c->token_bytes;
    if(c->scheme!=CIUKI_AUTH_NTLM || n<32 || memcmp(t,signature,8) || get32(t+8)!=2)return -1;
    uint32_t flags=get32(t+20);
    const unsigned char *info=NULL;size_t info_bytes=0;
    if(n>=48 && (flags&NTLMSSP_NEGOTIATE_TARGET_INFO)) {
        size_t length=get16(t+40),offset=get32(t+44);
        if(offset>n || length>n-offset)return -1;
        info=t+offset;info_bytes=length;
    }
    /* NTLMv2 needs the server's AV pairs; walk them for MsvAvTimestamp. */
    bool timestamp=false;
    for(size_t at=0;info && at+4<=info_bytes;) {
        unsigned id=get16(info+at),len=get16(info+at+2);
        if(at+4+len>info_bytes)return -1;
        if(id==0)break;
        if(id==7 && len==8) { filetime=0;for(unsigned i=0;i<8;i++)filetime|=(uint64_t)info[at+4+i]<<(8*i);timestamp=true; }
        at+=4+len;
    }
    bool unicode=(flags&NTLMSSP_NEGOTIATE_UNICODE)!=0;
    unsigned char *m=calloc(1,4096);if(!m)return -1;
    unsigned char key[16],lm[24];int result=-1;
    if(ciuki_auth_ntowfv2(user,domain,password,key))goto done;
    size_t at=88; /* fixed header incl. Version (8) and MIC (16) */
    int nt=ciuki_auth_ntlmv2_response(key,t+24,client,filetime,info,info_bytes,m+at,4096-at-1024,lm);
    if(nt<0)goto done;
    if(timestamp)memset(lm,0,sizeof(lm));
    size_t nt_off=at;at+=(size_t)nt;
    size_t lm_off=at;memcpy(m+at,lm,24);at+=24;
    size_t fields[3][2];const char *texts[3]={domain,user,workstation};
    for(unsigned i=0;i<3;i++) {
        fields[i][0]=at;int bytes;
        if(unicode)bytes=utf16(texts[i],false,m+at,4096-at);
        else { bytes=(int)strlen(texts[i]);for(int k=0;k<bytes;k++)if((unsigned char)texts[i][k]>=0x80)bytes=-1;if(bytes>=0 && at+(size_t)bytes<=4096)memcpy(m+at,texts[i],(size_t)bytes);else bytes=-1; }
        if(bytes<0)goto done;
        fields[i][1]=(size_t)bytes;at+=(size_t)bytes;
    }
    memcpy(m,signature,8);put32(m+8,3);
    put16(m+12,24);put16(m+14,24);put32(m+16,(uint32_t)lm_off);
    put16(m+20,(unsigned)nt);put16(m+22,(unsigned)nt);put32(m+24,(uint32_t)nt_off);
    unsigned offsets[3]={28,36,44};
    for(unsigned i=0;i<3;i++) { put16(m+offsets[i],(unsigned)fields[i][1]);put16(m+offsets[i]+2,(unsigned)fields[i][1]);put32(m+offsets[i]+4,(uint32_t)fields[i][0]); }
    put32(m+52,(uint32_t)at);/* EncryptedRandomSessionKey: empty, no KEY_EXCH */
    put32(m+60,(flags&NEGOTIATE_FLAGS&~NTLM_NEGOTIATE_OEM)|(unicode?0:NTLM_NEGOTIATE_OEM)|(info?NTLMSSP_NEGOTIATE_TARGET_INFO:0));
    if(cap<6)goto done;
    memcpy(out,"NTLM ",5);
    result=ciuki_auth_base64(m,at,out+5,cap-5)?0:-1;
done:
    wipe(key,sizeof(key));wipe(lm,sizeof(lm));wipe(m,4096);free(m);return result;
}
