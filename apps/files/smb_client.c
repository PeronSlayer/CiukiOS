/* Bounded SMB1/CIFS client. MS-CIFS 2.2, RFC 1002 4.3.
 * Original implementation. SPDX-License-Identifier: MIT */
#include "smb_client.h"
#ifdef CIUKI_SMB_KERNEL
#include <ciuki/abi.h>
#include "../../src/kernel/fs/fs_port.h"
static const char *strchr(const char *s,int c)
{ do { if((unsigned char)*s==(unsigned char)c) return s; } while(*s++); return 0; }
static int strcmp(const char *a,const char *b) { return strncmp(a,b,(size_t)-1); }
#define snprintf ksnprintf
static void *smb_allocate(size_t n)
{
    size_t *p=fs_contig_alloc(n+sizeof(uint64_t)); if(!p) return 0;
    *p=n+sizeof(uint64_t); return (unsigned char *)p+sizeof(uint64_t);
}
static void smb_free(void *v)
{
    if(v) { size_t *p=(void *)((unsigned char *)v-sizeof(uint64_t)); fs_contig_free(p,*p); }
}
#define malloc smb_allocate
#define free smb_free
#else
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#endif
/* The native SDK exports a smaller errno set than the host. */
#ifndef EPROTO
#define EPROTO EIO
#endif
#ifndef EXDEV
#define EXDEV 18
#endif
#ifndef ENODATA
#define ENODATA ENOENT
#endif

static uint16_t get16(const unsigned char *p) { return p[0]|(uint16_t)p[1]<<8; }
static uint32_t get32(const unsigned char *p) { return get16(p)|(uint32_t)get16(p+2)<<16; }
static uint64_t get64(const unsigned char *p) { return get32(p)|(uint64_t)get32(p+4)<<32; }
static void put16(unsigned char *p,uint16_t v) { p[0]=v;p[1]=v>>8; }
static void put32(unsigned char *p,uint32_t v) { put16(p,v);put16(p+2,v>>16); }
static void put64(unsigned char *p,uint64_t v) { put32(p,v);put32(p+4,v>>32); }
static int separator(char c) { return c=='/'||c=='\\'; }
static int utf16(const char *s,unsigned char *out,size_t cap,size_t *bytes,int terminate)
{
    size_t n=0;
    while(*s) {
        uint32_t c=(unsigned char)*s++;unsigned continuation=0;
        if(c>=0xc2 && c<=0xdf) { c&=31;continuation=1; }
        else if(c>=0xe0 && c<=0xef) { c&=15;continuation=2; }
        else if(c>=0xf0 && c<=0xf4) { c&=7;continuation=3; }
        else if(c>=128)return -EILSEQ;
        for(unsigned j=0;j<continuation;j++) { unsigned b=(unsigned char)*s++;if((b&0xc0)!=0x80)return -EILSEQ;c=(c<<6)|(b&63); }
        if((continuation==1&&c<128)||(continuation==2&&c<2048)||(continuation==3&&c<65536)||c>0x10ffff||(c>=0xd800&&c<=0xdfff))return -EILSEQ;
        if(n+(c>65535?4u:2u)>cap)return -ENAMETOOLONG;
        if(c>65535) { c-=65536;put16(out+n,0xd800|(c>>10));n+=2;c=0xdc00|(c&1023); }
        put16(out+n,(uint16_t)c);n+=2;
    }
    if(terminate) { if(n+2>cap)return -ENAMETOOLONG;put16(out+n,0);n+=2; }
    *bytes=n;return 0;
}
static int utf8_name(const unsigned char *s,size_t bytes,int unicode,char *out,size_t cap)
{
    size_t n=0;
    if(unicode && (bytes&1))return -EPROTO;
    for(size_t i=0;i<bytes;) {
        uint32_t c=unicode?get16(s+i):s[i];i+=unicode?2:1;
        if(c>=0xd800&&c<=0xdbff) {
            if(!unicode||i+2>bytes)return -EPROTO;
            unsigned low=get16(s+i);if(low<0xdc00||low>0xdfff)return -EPROTO;
            i+=2;c=65536+((c-0xd800)<<10)+low-0xdc00;
        } else if(c>=0xdc00&&c<=0xdfff)return -EPROTO;
        if(!c || c=='/' || c=='\\' || c<32 || (!unicode&&c>=128))return -EILSEQ;
        unsigned need=c<128?1:c<2048?2:c<65536?3:4;
        if(n+need>=cap)return -ENAMETOOLONG;
        if(need==1)out[n++]=(char)c;
        else { out[n++]=(char)((need==2?0xc0:need==3?0xe0:0xf0)|(c>>(6*(need-1))));for(unsigned j=need-1;j;j--)out[n++]=(char)(0x80|((c>>(6*(j-1)))&63)); }
    }
    out[n]=0;return n?0:-EPROTO;
}
#include "smb_auth.inc"

int smb_normalize(const char *in,char out[SMB_PATH])
{
    if(!in || strlen(in)>=SMB_PATH)return -ENAMETOOLONG;
    char tmp[SMB_PATH];size_t n=1;tmp[0]='\\';
    while(*in) {
        while(separator(*in))in++;
        size_t k=0;while(in[k]&&!separator(in[k]))k++;
        if(!k)break;
        if(k==1&&in[0]=='.') { in+=k;continue; }
        if(k==2&&in[0]=='.'&&in[1]=='.') {
            if(n==1)return -EACCES;
            while(n>1&&tmp[n-1]!='\\')n--;if(n>1)n--;
            in+=k;continue;
        }
        for(size_t i=0;i<k;i++)if((unsigned char)in[i]<32||strchr(":*?\"<>|",in[i]))return -EINVAL;
        if(n+(n>1)+k>=sizeof(tmp))return -ENAMETOOLONG;
        if(n>1)tmp[n++]='\\';memcpy(tmp+n,in,k);n+=k;in+=k;
    }
    tmp[n]=0;memcpy(out,tmp,n+1);return 0;
}
int smb_parse_unc(const char *in,struct smb_path *out)
{
    if(!in || !out || !separator(in[0]) || !separator(in[1]) || separator(in[2]))return -EINVAL;
    struct smb_path p={0};const char *s=in+2;size_t n=0;
    while(s[n]&&!separator(s[n]))n++;
    if(!n||n>=sizeof(p.server)||!s[n])return -EINVAL;
    for(size_t i=0;i<n;i++)if((unsigned char)s[i]<=32||strchr(":*?\"<>|",s[i]))return -EINVAL;
    if((n==1&&*s=='.')||(n==2&&!memcmp(s,"..",2)))return -EINVAL;
    memcpy(p.server,s,n);s+=n+1;n=0;
    while(s[n]&&!separator(s[n]))n++;
    if(!n||n>=sizeof(p.share))return -EINVAL;
    for(size_t i=0;i<n;i++)if((unsigned char)s[i]<32||strchr(":*?\"<>|",s[i]))return -EINVAL;
    if((n==1&&*s=='.')||(n==2&&!memcmp(s,"..",2)))return -EINVAL;
    memcpy(p.share,s,n);int r=smb_normalize(s+n,p.path);if(!r)*out=p;return r;
}
static int poison(struct smb_client *c,int error)
{ c->dead=1;smb_wipe(c->signing_key,sizeof(c->signing_key));c->signing_bytes=0;return error; }
/* MS-CIFS 3.1.5.1: the transport header is excluded, the signature is
 * replaced by sequence || zero, and only the first eight MD5 bytes travel. */
static void signature(struct smb_client *c,size_t n,uint32_t seq,unsigned char out[16])
{
    struct smb_md5_state md5;unsigned char sequence[8]={0};put32(sequence,seq);
    smb_md5_init(&md5);smb_md5_update(&md5,c->signing_key,c->signing_bytes);
    smb_md5_update(&md5,c->wire,14);smb_md5_update(&md5,sequence,8);
    smb_md5_update(&md5,c->wire+22,n-22);smb_md5_final(&md5,out);
}
static int transfer(struct smb_client *c,void *buf,size_t n,int writing)
{
    unsigned char *p=buf;
    while(n) {
        int r=writing?c->io.send(c->io.ctx,p,n):c->io.recv(c->io.ctx,p,n);
        if(r<=0)return poison(c,r?r:-ECONNRESET);
        if((size_t)r>n)return poison(c,-EPROTO);
        p+=r;n-=(unsigned)r;
    }
    return 0;
}
static int status_error(struct smb_client *c)
{
    const unsigned char *p=c->wire;uint32_t status=get32(p+5);
    if(!status)return 0;
    if(!(get16(p+10)&0x4000)) {
        unsigned cls=p[5],code=get16(p+7);
        if(cls==1) { switch(code) { case 2:case 3:return -ENOENT;case 5:case 12:return -EACCES;case 32:return -EBUSY;case 33:return -EAGAIN;case 80:case 183:return -EEXIST;case 145:return -ENOTEMPTY;case 18:return -ENODATA;case 112:return -ENOSPC;
            case 1:case 124:return -EOPNOTSUPP; } } /* ERRbadfunc, ERRunknownlevel (fx-bc-nw4) */
        if(cls==2 && (code==2||code==4))return -EACCES;
        if(cls==2 && code==0xffff)return -EOPNOTSUPP; /* ERRSRV/ERRnosupport */
        if(cls==2 && code==7)return -ENODEV; /* ERRSRV/ERRinvdevice */
        return -EIO;
    }
    switch(status) {
    case 0xc000000f:case 0xc0000034:case 0xc000003a:case 0xc00000cc:return -ENOENT;
    case 0xc0000022:case 0xc000006d:case 0xc000006a:case 0xc0000072:return -EACCES;
    case 0xc0000035:return -EEXIST;
    case 0xc0000043:return -EBUSY;
    case 0xc0000054:case 0xc0000055:return -EAGAIN;
    case 0xc000007f:return -ENOSPC;
    case 0xc0000101:return -ENOTEMPTY;
    case 0xc00000ba:return -EISDIR;
    case 0xc0000103:return -ENOTDIR;
    case 0x80000006:return -ENODATA;
    case 0xc00000bb:return -ENOTSUP;
    /* fx-bc-nw4: an information level the server does not implement. */
    case 0xc0000002:case 0xc0000003:case 0xc0000148:return -EOPNOTSUPP;
    case 0xc0000008:return -EBADF;
    case 0xc0000257:return -EXDEV; /* STATUS_PATH_NOT_COVERED: a DFS link on another server (MS-DFSC 3.1.5.1) */
    case 0xc00000cb:case 0xc0000010:return -ENODEV; /* BAD_DEVICE_TYPE, INVALID_DEVICE_REQUEST */
    default:return -EIO;
    }
}
static int norm_path(struct smb_client *c,const char *in,char out[SMB_PATH]);
static void begin(struct smb_client *c,unsigned command,unsigned wc)
{
    memset(c->wire,0,SMB_WIRE);memcpy(c->wire,"\xffSMB",4);c->wire[4]=(unsigned char)command;
    c->wire[9]=0x18;put16(c->wire+10,c->flags2);put16(c->wire+24,c->tid);put16(c->wire+26,1);
    put16(c->wire+28,c->uid);put16(c->wire+30,++c->mid);c->wire[32]=(unsigned char)wc;
    c->data=35+wc*2;c->length=c->data;
}
static int append(struct smb_client *c,const void *p,size_t n)
{
    if(n>SMB_WIRE-c->length)return -EMSGSIZE;
    memcpy(c->wire+c->length,p,n);c->length+=n;return 0;
}
static int string(struct smb_client *c,const char *p,int oem)
{
    if(!oem && (c->flags2&0x8000)) {
        if(c->length&1) { int r=append(c,"",1);if(r)return r; }
        size_t n;int r=utf16(p,c->wire+c->length,SMB_WIRE-c->length,&n,1);if(r)return r;c->length+=n;return 0;
    }
    for(const unsigned char *s=(const void *)p;*s;s++)if(*s>=128)return -EILSEQ;
    return append(c,p,strlen(p)+1);
}
static int receive(struct smb_client *c,unsigned cmd)
{
    unsigned char hdr[4];size_t n=0;int r;
    for(unsigned keepalive=0;keepalive<32;keepalive++) {
        if((r=transfer(c,hdr,4,0)))return r;
        n=(size_t)hdr[1]<<16|(size_t)hdr[2]<<8|hdr[3];
        if(hdr[0]==0x85&&!n)continue;
        if(hdr[0]||n<35||n>SMB_WIRE)return poison(c,-EPROTO);
        break;
    }
    if(!n)return poison(c,-EPROTO);
    if((r=transfer(c,c->wire,n,0)))return r;
    const unsigned char *p=c->wire;
    if(c->signing_bytes) {
        unsigned char expected[16];signature(c,n,c->signing_reply,expected);
        unsigned difference=0;for(unsigned i=0;i<8;i++)difference|=expected[i]^p[14+i];
        smb_wipe(expected,sizeof(expected));
        if(difference)return poison(c,-EPROTO);
    }
    if(memcmp(p,"\xffSMB",4)||p[4]!=cmd||!(p[9]&0x80)||get16(p+30)!=c->mid||get16(p+26)!=1 ||
       (cmd!=0x73 && cmd!=0x72 && get16(p+28)!=c->uid) ||
       (c->connected && cmd!=0x75 && get16(p+24)!=c->tid))return poison(c,-EPROTO);
    c->length=n;c->data=35+(size_t)p[32]*2;
    if(c->data>n)return poison(c,-EPROTO);
    c->bytes=get16(p+c->data-2);
    if(c->bytes!=n-c->data)return poison(c,-EPROTO);
    return status_error(c);
}
static int request(struct smb_client *c)
{
    if(c->dead)return -ENOTCONN;
    unsigned cmd=c->wire[4];size_t n=c->length;
    if(n>c->max_buffer && cmd!=0x72)return -EMSGSIZE;
    put16(c->wire+c->data-2,(uint16_t)(n-c->data));
    if(c->signing_bytes) {
        unsigned char digest[16];c->signing_reply=c->signing_next+1;
        c->signing_next+=2;
        if(cmd==0x73)memcpy(c->wire+14,"BSRSPYL ",8);
        else { signature(c,n,c->signing_reply-1,digest);memcpy(c->wire+14,digest,8); }
        smb_wipe(digest,sizeof(digest));
    }
    unsigned char hdr[4]={0,(unsigned char)(n>>16),(unsigned char)(n>>8),(unsigned char)n};
    int r=transfer(c,hdr,4,1);if(!r)r=transfer(c,c->wire,n,1);if(!r)r=receive(c,cmd);return r;
}
/* A DFS tree takes full "\\server\\share\\path" names (MS-DFSC 3.1.4.1 step 8); a plain tree the share-relative path. */
static int norm_path(struct smb_client *c,const char *in,char out[SMB_PATH])
{
    char tmp[SMB_PATH];int r=smb_normalize(in,tmp);if(r)return r;
    if(!c->dfs) { memcpy(out,tmp,strlen(tmp)+1);return 0; }
    size_t prefix=strlen(c->dfs_prefix),rest=strcmp(tmp,"\\")?strlen(tmp):0;
    if(prefix+rest>=SMB_PATH)return -ENAMETOOLONG;
    /* The share root is the prefix alone ("\\server\\share", no trailing separator): tmp is then "\\", so its
     * terminator is not at tmp[rest] and the name must be closed here. */
    memcpy(out,c->dfs_prefix,prefix);memcpy(out+prefix,tmp,rest);out[prefix+rest]=0;return 0;
}
static int words(struct smb_client *c,unsigned n) { return c->wire[32]>=n?0:poison(c,-EPROTO); }
static int64_t unix_time(uint64_t t) { return t>=116444736000000000ull?(int64_t)((t-116444736000000000ull)/10000000):0; }
static uint32_t unix_ms(uint64_t t) { return t>=116444736000000000ull?(uint32_t)((t-116444736000000000ull)%10000000/10000):0; }
/* fx-bc-nw4: creation, last-access and last-write FILETIMEs in a row
 * (SMB_QUERY_FILE_BASIC_INFO, NT_CREATE_ANDX, FIND_FILE_BOTH_DIRECTORY_INFO). */
static void file_times(struct smb_info *i,const unsigned char *p)
{ i->created=unix_time(get64(p));i->created_ms=unix_ms(get64(p));i->accessed=unix_time(get64(p+8));i->modified=unix_time(get64(p+16)); }
static void basic_info(struct smb_info *i,const unsigned char *p)
{ file_times(i,p);i->attributes=get32(p+32); }
/* Core UTIME fields are seconds since 1970 in the server's local time
 * (Samba pull_dos_date3 adds the negotiated zone offset). */
static int64_t server_utime(const struct smb_client *c,uint32_t t)
{ return t ? (int64_t)t+(int64_t)c->time_zone*60 : 0; }

static int session(struct smb_client *,struct smb_io,const struct smb_path *,const char *,const char *,const char *,
                   int (*)(void *,void *,size_t),void *,int);
int smb_session(struct smb_client *c,struct smb_io io,const struct smb_path *path,const char *user,const char *password,const char *domain)
{ return session(c,io,path,user,password,domain,0,0,0); }
int smb_session_random(struct smb_client *c,struct smb_io io,const struct smb_path *path,const char *user,const char *password,const char *domain,
                       int (*random)(void *,void *,size_t),void *random_ctx)
{ return session(c,io,path,user,password,domain,random,random_ctx,0); }
int smb_session_printer(struct smb_client *c,struct smb_io io,const struct smb_path *path,const char *user,const char *password,const char *domain,
                        int (*random)(void *,void *,size_t),void *random_ctx)
{ return session(c,io,path,user,password,domain,random,random_ctx,1); }
/* Windows 98 "Enter Network Password" asks for a user name only when the server uses user-level security. The
 * NEGOTIATE reply (MS-CIFS 2.2.4.52.2, SecurityMode bit 0: 1 user level, 0 share level) tells which; no session is
 * set up, no credential is sent. The connection is unusable afterwards: the owner closes it. */
int smb_server_security(struct smb_client *c,struct smb_io io,unsigned *user_level)
{
    if(!c||!user_level||!io.send||!io.recv)return -EINVAL;
    *user_level=0;
    *c=(struct smb_client){.io=io,.max_buffer=SMB_WIRE,.flags2=0x4005};
    begin(c,0x72,0);int r=append(c,"\2NT LM 0.12",12);if(!r)r=request(c);  /* l10n-ignore */
    if(r)return r;if((r=words(c,17)))return r;
    unsigned char *p=c->wire+33;
    if(get16(p)!=0)return poison(c,-EPROTONOSUPPORT);
    *user_level=p[2]&1u;c->dead=1;
    return 0;
}
static int session(struct smb_client *c,struct smb_io io,const struct smb_path *path,const char *user,const char *password,const char *domain,
                   int (*random)(void *,void *,size_t),void *random_ctx,int printer)
{
    if(!c||!path||!user||!password||!domain||!io.send||!io.recv)return -EINVAL;
    if(printer && (!strcmp(path->share,"IPC$")||!strcmp(path->share,"ipc$")))return -EINVAL;
    *c=(struct smb_client){.io=io,.max_buffer=SMB_WIRE,.flags2=0x4005};
    begin(c,0x72,0);int r=append(c,"\2NT LM 0.12",12);if(!r)r=request(c);  /* l10n-ignore */
    c->flags2&=~4u; /* Signing is activated only after selecting a user key. */
    if(r)return r;if((r=words(c,17)))return r;
    unsigned char *p=c->wire+33;
    if(get16(p)!=0)return poison(c,-EPROTONOSUPPORT);
    c->security=p[2];c->max_buffer=get32(p+7);c->session_key=get32(p+15);c->caps=get32(p+19);
    if(c->max_buffer<1024)return poison(c,-EPROTO);
    if(c->max_buffer>SMB_WIRE)c->max_buffer=SMB_WIRE;
    if(c->security&2) { if(p[33]!=8||c->bytes<8)return poison(c,-EPROTO);memcpy(c->challenge,c->wire+c->data,8); }
    else if(*password)return poison(c,-EACCES); /* never leak a plaintext password */
    if(c->caps&4)c->flags2|=0x8000;
    c->time_zone=(int16_t)get16(p+31);
    uint64_t server_time=get64(p+23);
    unsigned char lm[24]={0},nt[560]={0},nonce[8]={0},key[16]={0},target[512]={0};
    if((r=smb_password_responses(password,c->challenge,lm,nt)))return r;
    if(!(c->security&1)&&*password) {
        int oem=strlen(password)<=14;
        for(const unsigned char *s=(const void *)password;*s;s++)if(*s>=128)oem=0;
        if(!oem) { smb_wipe(lm,sizeof(lm));smb_wipe(nt,sizeof(nt));return -ENOTSUP; }
    }
    int authenticated=(*user && (c->security&1)),encrypted=!!(c->security&2);
    if((c->security&8) && (!authenticated||!encrypted)) { r=-EACCES;goto done; }
    unsigned lm_size=authenticated&&encrypted?24:1,nt_size=authenticated&&encrypted?24:0;
    if(authenticated&&encrypted&&random) {
        size_t domain_bytes=0,nt_bytes=0;
        r=random(random_ctx,nonce,sizeof(nonce));
        if(r>0)r=-EIO;
        if(!r)r=utf16(domain,target+4,sizeof(target)-8,&domain_bytes,0);
        if(!r) {
            put16(target,2);put16(target+2,(uint16_t)domain_bytes);
            r=smb_ntlmv2(password,user,domain,c->challenge,nonce,server_time,target,domain_bytes+8,
                          lm,nt,sizeof(nt),&nt_bytes,key);
            nt_size=(unsigned)nt_bytes;
        }
        if(r)goto done;
    }
    if(authenticated && encrypted && (c->security&12)) {
        if(!random) {
            unsigned char unicode[512],hash[16];size_t count;
            r=utf16(password,unicode,sizeof(unicode),&count,0);
            if(!r) { smb_md4(unicode,count,hash);smb_md4(hash,16,key); }
            smb_wipe(unicode,sizeof(unicode));smb_wipe(hash,sizeof(hash));
            if(r)goto done;
        }
        memcpy(c->signing_key,key,16);memcpy(c->signing_key+16,nt,nt_size);
        c->signing_bytes=16+nt_size;c->flags2|=4;
    }
    begin(c,0x73,13);p=c->wire+33;p[0]=0xff;put16(p+4,(uint16_t)c->max_buffer);put16(p+6,1);put16(p+8,1);
    put32(p+10,c->session_key);put16(p+14,(uint16_t)lm_size);put16(p+16,(uint16_t)nt_size);
    put32(p+22,c->caps&(4|8|16|64|512));
    r=append(c,authenticated?lm:(const unsigned char *)"",lm_size);
    if(!r&&nt_size)r=append(c,nt,nt_size);
    if(!r)r=string(c,(c->security&1)?user:"",0);if(!r)r=string(c,domain,0);if(!r)r=string(c,"CiukiOS",0);if(!r)r=string(c,"CiukiOS",0);
    if(!r)r=request(c);
    if(!r)r=words(c,3);
    if(!r && *user && (c->security&1) && (get16(c->wire+37)&1))r=-EACCES; /* guest downgrade */
    if(r)goto done;
    c->uid=get16(c->wire+28);
    begin(c,0x75,4);p=c->wire+33;p[0]=0xff;
    unsigned password_size=!(c->security&1)&&encrypted&&*password?24:1;
    put16(p+6,(uint16_t)password_size);r=append(c,password_size==24?lm:(const unsigned char *)"",password_size);
    char tree[520];int n=snprintf(tree,sizeof(tree),"\\\\%s\\%s",path->server,path->share);
    if(n<0||(size_t)n>=sizeof(tree))r=-ENAMETOOLONG;
    c->ipc=!strcmp(path->share,"IPC$")||!strcmp(path->share,"ipc$");c->printer=printer;
    if(!r)r=string(c,tree,0);if(!r)r=string(c,c->ipc?"IPC":printer?"LPT1:":"A:",1);if(!r)r=request(c);
    if(!r)r=words(c,3);
    if(!r) {
        c->tid=get16(c->wire+24);c->connected=1;
        /* MS-DFSC 2.1: CAP_DFS server and SMB_SHARE_IS_IN_DFS tree: from now on DFS path names. */
        if((c->caps&0x1000) && (get16(c->wire+37)&2) && !c->ipc && !printer) {
            int m=snprintf(c->dfs_prefix,sizeof(c->dfs_prefix),"\\%s\\%s",path->server,path->share);
            if(m>0 && (size_t)m<sizeof(c->dfs_prefix)) { c->dfs=1;c->flags2|=0x1000; }
        }
    }
done:
    if(r) { smb_wipe(c->signing_key,sizeof(c->signing_key));c->signing_bytes=0; }
    smb_wipe(lm,sizeof(lm));smb_wipe(nt,sizeof(nt));smb_wipe(nonce,sizeof(nonce));
    smb_wipe(key,sizeof(key));smb_wipe(target,sizeof(target));smb_wipe(c->wire,sizeof(c->wire));return r;
}
int smb_disconnect(struct smb_client *c)
{
    if(!c->connected)return 0;
    begin(c,0x71,0);int r=request(c);c->connected=0;
    smb_wipe(c->signing_key,sizeof(c->signing_key));c->signing_bytes=0;return r;
}
int smb_tree_connect(struct smb_client *c,const char *server,const char *share,struct smb_tree *out)
{
    if(!c||!server||!share||!out||!*server||!*share)return -EINVAL;
    if(!c->connected||c->dead)return -ENOTCONN;
    if(!(c->security&1)||c->printer)return -EACCES;                          /* share-level trees need the share password */
    char tree[520];int n=snprintf(tree,sizeof(tree),"\\\\%s\\%s",server,share);
    if(n<0||(size_t)n>=sizeof(tree))return -ENAMETOOLONG;
    int ipc=!strcmp(share,"IPC$")||!strcmp(share,"ipc$");
    begin(c,0x75,4);unsigned char *p=c->wire+33;p[0]=0xff;put16(p+6,1);
    int r=append(c,"",1);if(!r)r=string(c,tree,0);if(!r)r=string(c,ipc?"IPC":"A:",1);if(!r)r=request(c);
    if(!r)r=words(c,3);if(r)return r;
    *out=(struct smb_tree){.tid=get16(c->wire+24),.ipc=ipc};
    if((c->caps&0x1000)&&(get16(c->wire+37)&2)&&!ipc) {
        int m=snprintf(out->dfs_prefix,sizeof(out->dfs_prefix),"\\%s\\%s",server,share);
        if(m>0&&(size_t)m<sizeof(out->dfs_prefix))out->dfs=1;
    }
    return 0;
}
void smb_tree_swap(struct smb_client *c,struct smb_tree *t)
{
    struct smb_tree active={.tid=c->tid,.ipc=c->ipc,.dfs=c->dfs};memcpy(active.dfs_prefix,c->dfs_prefix,sizeof(active.dfs_prefix));
    c->tid=t->tid;c->ipc=t->ipc;c->dfs=t->dfs;memcpy(c->dfs_prefix,t->dfs_prefix,sizeof(c->dfs_prefix));
    c->flags2=(uint16_t)(t->dfs?c->flags2|0x1000:c->flags2&~0x1000u);*t=active;
}
int smb_tree_disconnect(struct smb_client *c,struct smb_tree *t)
{
    if(!c||!t)return -EINVAL;if(!c->connected||c->dead)return 0;
    smb_tree_swap(c,t);begin(c,0x71,0);int r=request(c);smb_tree_swap(c,t);return r;
}
int smb_close(struct smb_client *c,uint16_t fid)
{ begin(c,4,3);put16(c->wire+33,fid);put32(c->wire+35,0xffffffff);return request(c); }
int smb_print_open(struct smb_client *c,const char *identifier,uint16_t *fid)
{
    if(!c->printer||!identifier||!fid)return -EINVAL;
    /* SetupLength 0; Mode 1 = binary: the server MUST NOT modify the data. */
    begin(c,0xc0,2);put16(c->wire+33,0);put16(c->wire+35,1);
    int r=append(c,"\4",1);if(!r)r=string(c,identifier,0);if(!r)r=request(c);if(r)return r;
    if((r=words(c,1)))return r;*fid=get16(c->wire+33);return 0;
}
int smb_flush(struct smb_client *c,uint16_t fid)
{ begin(c,5,1);put16(c->wire+33,fid);return request(c); }
int smb_open(struct smb_client *c,const char *path,int flags,uint16_t *fid,struct smb_info *info)
{
    char normalized[SMB_PATH];int r=norm_path(c,path,normalized);if(r)return r;
    if(!fid||!info)return -EINVAL;
    if(c->caps&16) {
        begin(c,0xa2,24);unsigned char *p=c->wire+33;p[0]=0xff;
        unsigned mode=flags&O_ACCMODE;uint32_t access=mode==O_RDONLY?0x80000000:mode==O_WRONLY?0x40000000:0xc0000000;
        if(flags&SMB_OPEN_DELETE_ON_CLOSE) access|=0x10000;
        put32(p+15,access);
        put32(p+27,0x80);put32(p+31,(flags&SMB_OPEN_SHARE_VALID) ? ((unsigned)flags>>SMB_OPEN_SHARE_SHIFT)&7u : 3u);
        unsigned disposition=(flags&O_CREAT)?(flags&O_EXCL)?2:(flags&O_TRUNC)?5:3:(flags&O_TRUNC)?4:1;
        put32(p+35,disposition);put32(p+39,0x40|((flags&SMB_OPEN_DELETE_ON_CLOSE)?0x1000u:0));put32(p+43,2);
        size_t start=c->length+(!!(c->flags2&0x8000)&&(c->length&1));r=string(c,normalized,0);
        if(r)return r;put16(p+5,(uint16_t)(c->length-start-((c->flags2&0x8000)?2:1)));
        if((r=request(c))||(r=words(c,34)))return r;
        p=c->wire+33;*fid=get16(p+5);*info=(struct smb_info){.size=get64(p+55),.allocated=get64(p+47),.attributes=get32(p+43)};
        file_times(info,p+11);
        return 0;
    }
    if(flags&SMB_OPEN_DELETE_ON_CLOSE) return -EOPNOTSUPP;
    begin(c,0x2d,15);unsigned char *p=c->wire+33;p[0]=0xff;
    unsigned share=4;
    if(flags&SMB_OPEN_SHARE_VALID) { unsigned allowed=((unsigned)flags>>SMB_OPEN_SHARE_SHIFT)&3u;
        share=allowed==3 ? 4 : allowed==1 ? 2 : allowed==2 ? 3 : 1; }
    put16(p+6,(uint16_t)((share<<4)|(flags&O_ACCMODE)));put16(p+8,0x16);put16(p+10,0x20);
    unsigned function=flags&O_CREAT?0x10:0;function|=(flags&O_EXCL)?0:(flags&O_TRUNC)?2:1;put16(p+16,(uint16_t)function);
    if((r=string(c,normalized,0))||(r=request(c))||(r=words(c,15)))return r;
    p=c->wire+33;*fid=get16(p+4);*info=(struct smb_info){.size=get32(p+12),.modified=server_utime(c,get32(p+8)),.attributes=get16(p+6)};return 0;
}
int smb_read(struct smb_client *c,uint16_t fid,uint64_t offset,void *out,unsigned n)
{
    if(!n)return 0;if((offset>UINT32_MAX && !(c->caps&8))||n>UINT64_MAX-offset)return -EFBIG;
    unsigned max=c->max_buffer>128?c->max_buffer-128:0;if(n>SMB_CHUNK)n=SMB_CHUNK;if(n>max)n=max;if(!n)return -EMSGSIZE;
    int large=!!(c->caps&8);
    begin(c,0x2e,large?12:10);unsigned char *p=c->wire+33;p[0]=0xff;put16(p+4,fid);put32(p+6,(uint32_t)offset);put16(p+10,(uint16_t)n);if(large)put32(p+20,(uint32_t)(offset>>32));
    int r=request(c);if(r)return r;if((r=words(c,12)))return r;p=c->wire+33;
    unsigned size=get16(p+10),at=get16(p+12);
    if(get16(p+14)||size>n||(size&&(at<c->data||at>c->length||size>c->length-at)))return poison(c,-EPROTO);
    if(size)memcpy(out,c->wire+at,size);return (int)size;
}
int smb_write(struct smb_client *c,uint16_t fid,uint64_t offset,const void *in,unsigned n)
{
    if(!n)return 0;if((offset>UINT32_MAX && !(c->caps&8))||n>UINT64_MAX-offset)return -EFBIG;
    unsigned max=c->max_buffer>128?c->max_buffer-128:0;if(n>SMB_CHUNK)n=SMB_CHUNK;if(n>max)n=max;if(!n)return -EMSGSIZE;
    int large=!!(c->caps&8);
    begin(c,0x2f,large?14:12);unsigned char *p=c->wire+33;p[0]=0xff;put16(p+4,fid);put32(p+6,(uint32_t)offset);
    put16(p+20,(uint16_t)n);put16(p+22,large?64:60);if(large)put32(p+24,(uint32_t)(offset>>32));
    int r=append(c,"",1);if(!r)r=append(c,in,n);if(!r)r=request(c);if(r)return r;if((r=words(c,6)))return r;
    p=c->wire+33;unsigned written=get16(p+4)|(unsigned)get16(p+8)<<16;
    if(!written||written>n)return poison(c,-EPROTO);return (int)written;
}
/* Transaction2 fragments are assembled monotonically and bounded by the
 * requested maxima; no holes, overlap, displacement wrap or unbounded loop. */
static int transaction(struct smb_client *c,unsigned sub,int rap,const void *params,unsigned pn,const void *data,unsigned dn,
                  unsigned char *po,unsigned *pl,unsigned char *out,unsigned *ol)
{
    unsigned pc=*pl,dc=*ol;*pl=*ol=0;
    unsigned command=rap?0x25:0x32;
    begin(c,command,rap?14:15);unsigned char *p=c->wire+33;
    put16(p,(uint16_t)pn);put16(p+2,(uint16_t)dn);put16(p+4,(uint16_t)pc);put16(p+6,(uint16_t)dc);
    put16(p+18,(uint16_t)pn);int r;
    if(rap) { r=string(c,"\\PIPE\\LANMAN",0);while(!r&&(c->length&3))r=append(c,"",1); }
    else { p[26]=1;put16(p+28,(uint16_t)sub);r=append(c,"\0\0",3); }
    put16(p+20,(uint16_t)c->length);if(!r)r=append(c,params,pn);
    while(!r&&(c->length&3))r=append(c,"",1);
    put16(p+22,(uint16_t)dn);put16(p+24,dn?(uint16_t)c->length:0);if(!r&&dn)r=append(c,data,dn);
    if(!r)r=request(c);if(r)return r;
    unsigned tp=0,td=0;
    for(unsigned fragment=0;fragment<128;fragment++) {
        if((r=words(c,10)))return r;p=c->wire+33;
        unsigned totalp=get16(p),totald=get16(p+2),np=get16(p+6),ap=get16(p+8),dp=get16(p+10),nd=get16(p+12),ad=get16(p+14),dd=get16(p+16);
        if(!fragment) { tp=totalp;td=totald; }
        if(totalp!=tp||totald!=td||tp>pc||td>dc ||
           (np&&(dp!=*pl||dp>tp||np>tp-dp||ap<c->data||ap>c->length||np>c->length-ap)) ||
           (nd&&(dd!=*ol||dd>td||nd>td-dd||ad<c->data||ad>c->length||nd>c->length-ad)) ||
           (np&&nd&&ap<ad+nd&&ad<ap+np) || (!np&&!nd&&(tp||td)))return poison(c,-EPROTO);
        if(np)memcpy(po+dp,c->wire+ap,np);if(nd)memcpy(out+dd,c->wire+ad,nd);*pl+=np;*ol+=nd;
        if(*pl==tp&&*ol==td)return 0;
        if((r=receive(c,command)))return r;
    }
    return poison(c,-EPROTO);
}
static int trans2(struct smb_client *c,unsigned sub,const void *params,unsigned pn,const void *data,unsigned dn,
                  unsigned char *po,unsigned *pl,unsigned char *out,unsigned *ol)
{ return transaction(c,sub,0,params,pn,data,dn,po,pl,out,ol); }
/* ---- DFS referral client (MS-DFSC 2.2.2, 2.2.4, 2.2.5; fx-gap61 NW-12) ---- */
/* A null-terminated UTF-16LE string at data[off] (whole string inside the buffer) as UTF-8, backslashes kept. */
static int unicode_string(const unsigned char *data,size_t size,size_t off,char *out,size_t cap)
{
    size_t n=0;
    if(off>=size||(off&1))return -EPROTO;
    for(size_t i=off;;i+=2) {
        if(i+2>size)return -EPROTO;
        uint32_t ch=get16(data+i);
        if(!ch)break;
        if(ch>=0xd800&&ch<=0xdbff) {
            if(i+4>size)return -EPROTO;unsigned low=get16(data+i+2);if(low<0xdc00||low>0xdfff)return -EPROTO;
            ch=65536+((ch-0xd800)<<10)+low-0xdc00;i+=2;
        } else if(ch>=0xdc00&&ch<=0xdfff)return -EPROTO;
        if(ch<32)return -EILSEQ;
        unsigned need=ch<128?1:ch<2048?2:ch<65536?3:4;
        if(n+need>=cap)return -ENAMETOOLONG;
        if(need==1)out[n++]=(char)ch;
        else { out[n++]=(char)((need==2?0xc0:need==3?0xe0:0xf0)|(ch>>(6*(need-1))));for(unsigned j=need-1;j;j--)out[n++]=(char)(0x80|((ch>>(6*(j-1)))&63)); }
    }
    out[n]=0;return 0;
}
struct dfs_work {
    unsigned char params[SMB_PATH*2+8],tail[SMB_PATH*2+2];
    char request[SMB_PATH],rest[SMB_PATH],address[SMB_DFS_UNC],unc[SMB_DFS_UNC];
    struct smb_path check;
};
static int dfs_parse(struct smb_client *c,struct smb_dfs *out,struct dfs_work *w,unsigned dl,size_t request_bytes)
{
    /* RESP_GET_DFS_REFERRAL: PathConsumed (bytes of the request prefix matched), NumberOfReferrals, flags. */
    if(dl<8)return poison(c,-EPROTO);
    unsigned consumed=get16(out->raw),entries=get16(out->raw+2);out->flags=get32(out->raw+4);
    if((consumed&1)||consumed>request_bytes-2||!entries||entries>64)return poison(c,-EPROTO);
    {   /* the unconsumed rest of the request path, back to UTF-8 */
        size_t units=request_bytes-2-consumed;memcpy(w->tail,w->params+2+consumed,units);put16(w->tail+units,0);
        int r=unicode_string(w->tail,units+2,0,w->rest,sizeof(w->rest));if(r)return poison(c,r);
    }
    size_t at=8;
    for(unsigned i=0;i<entries;i++) {
        if(at+4>dl)return poison(c,-EPROTO);
        unsigned version=get16(out->raw+at),size=get16(out->raw+at+2);
        if(version<1||version>4||size<8||size>dl-at||(out->version&&out->version!=version))return poison(c,-EPROTO);
        out->version=version;unsigned type=get16(out->raw+at+4),flags=get16(out->raw+at+6),skip=0;
        size_t target=0;
        if(version==1) { if(size<10)return poison(c,-EPROTO);target=at+8; }
        else if(version==2) {
            if(size<22)return poison(c,-EPROTO);out->ttl=get32(out->raw+at+12);target=at+get16(out->raw+at+20);
        } else {
            if(size<12)return poison(c,-EPROTO);out->ttl=get32(out->raw+at+8);
            if(flags&2)skip=1;                                                   /* NameListReferral: a domain/DC list, not a target */
            else { if(size<34)return poison(c,-EPROTO);target=at+get16(out->raw+at+16); }
        }
        if(!skip&&out->count<SMB_DFS_TARGETS) {
            int r=unicode_string(out->raw,dl,target,w->address,sizeof(w->address));if(r)return poison(c,r);
            int n=snprintf(w->unc,sizeof(w->unc),"%s%s%s",w->address[0]=='\\'&&w->address[1]!='\\'?"\\":"",w->address,w->rest);
            if(n<0||(size_t)n>=sizeof(w->unc))return poison(c,-ENAMETOOLONG);
            /* The target must be a well-formed \\server\share path; a hostile server cannot name anything else. */
            if(smb_parse_unc(w->unc,&w->check))return poison(c,-EPROTO);
            memcpy(out->target[out->count].unc,w->unc,strlen(w->unc)+1);out->count++;out->root=type==1;
        }
        at+=size;
    }
    size_t whole=strlen(w->request),rest=strlen(w->rest);
    if(rest>whole||memcmp(w->request+whole-rest,w->rest,rest))return poison(c,-EPROTO);
    out->rest=(unsigned)rest;out->consumed=(unsigned)(whole-rest);
    return out->count?0:poison(c,-EPROTO);
}
int smb_dfs_referral(struct smb_client *c,const char *dfs_path,struct smb_dfs *out)
{
    if(!c||!c->connected||!dfs_path||!out||!separator(dfs_path[0]))return -EINVAL;
    while(separator(dfs_path[0])&&separator(dfs_path[1]))dfs_path++;           /* \\server\share -> \server\share */
    size_t length=strlen(dfs_path);if(length<3||length>=SMB_PATH)return -ENAMETOOLONG;
    struct dfs_work *w=malloc(sizeof(*w));if(!w)return -ENOMEM;
    unsigned char reply[4];unsigned pn,pl=sizeof(reply),dl=sizeof(out->raw);size_t bytes=0;
    for(size_t i=0;i<=length;i++)w->request[i]=dfs_path[i]=='/'?'\\':dfs_path[i];
    memset(out,0,offsetof(struct smb_dfs,raw));put16(w->params,3);                // MaxReferralLevel: versions 1 to 3
    int r=utf16(w->request,w->params+2,sizeof(w->params)-2,&bytes,1);pn=2+(unsigned)bytes;
    if(!r)r=trans2(c,0x10,w->params,pn,NULL,0,reply,&pl,out->raw,&dl);
    if(!r)r=dfs_parse(c,out,w,dl,bytes);
    smb_wipe(w,sizeof(*w));free(w);
    if(r)memset(out,0,offsetof(struct smb_dfs,raw));return r;
}
int smb_shares(struct smb_client *c,smb_emit emit,void *ctx)
{
    if(!c->ipc||!emit)return -EINVAL;
    unsigned char params[19]={0,0,'W','r','L','e','h',0,'B','1','3','B','W','z',0,1,0,0,0};
    unsigned char response[8];unsigned pn=sizeof(response),dn=SMB_WIRE-128;
    unsigned char *data=malloc(dn);if(!data)return -ENOMEM;put16(params+17,(uint16_t)dn);
    int r=transaction(c,0,1,params,sizeof(params),0,0,response,&pn,data,&dn);
    if(!r) {
        if(pn<8)r=poison(c,-EPROTO);
        else {
            unsigned status=get16(response),count=get16(response+4),total=get16(response+6);
            if(status==234||count<total)r=-EOVERFLOW; /* RAP has no resume token. */
            else if(status)r=status==5?-EACCES:-EIO;
            else if(count>dn/20)r=poison(c,-EPROTO);
            else for(unsigned i=0;!r&&i<count;i++) {
                const unsigned char *entry=data+20*i;unsigned n=0;while(n<13&&entry[n])n++;
                if(n==13) { r=poison(c,-EPROTO);break; }
                unsigned type=get16(entry+14)&15;if(type>1)continue;
                char name[40];r=utf8_name(entry,n,0,name,sizeof(name));
                if(!r&&(!name[0]||strchr(name,'\\')||strchr(name,'/')||strchr(name,':')))r=poison(c,-EPROTO);
                struct smb_info info={.attributes=type==0?16u:0u};
                if(!r)r=emit(ctx,name,&info);
            }
        }
    }free(data);return r;
}
/* MS-RAP 2.5.4 opcode 70; Samba check_printq_info/fill_printq_info_52
 * documents the Win9x level-52 extension, WzzzzzzzzN with z subrecords.
 * Keep this typed operation on the initiating authenticated IPC$ tree. */
int smb_print_driver52(struct smb_client *c,const char *queue,unsigned char reply[6],void *data,unsigned *bytes)
{
    if(!bytes)return -EINVAL;
    unsigned cap=*bytes;*bytes=0;
    if(reply)memset(reply,0,6);
    if(!c||!queue||!reply||!data||!cap||cap>65535)return -EINVAL;
    if(!c->ipc||c->printer)return -EINVAL;
    size_t n=strlen(queue);if(!n||n>127)return -EINVAL;
    for(size_t i=0;i<n;i++)if((unsigned char)queue[i]<33||(unsigned char)queue[i]>=127||strchr("\\/:*?\"<>|%",queue[i]))return -EINVAL;
    unsigned char params[160]={0};put16(params,70);
    memcpy(params+2,"zWrLh",6);memcpy(params+8,"WzzzzzzzzN",11);
    memcpy(params+19,queue,n+1);unsigned at=20+(unsigned)n;
    put16(params+at,52);put16(params+at+2,(uint16_t)cap);memcpy(params+at+4,"z",2);
    unsigned pn=6,dn=cap;
    int e=transaction(c,0,1,params,at+6,0,0,reply,&pn,data,&dn);
    if(!e && pn!=6)e=poison(c,-EPROTO);
    if(e) { memset(reply,0,6);memset(data,0,cap);return e; }
    *bytes=dn;return 0;
}
int smb_spoolss_open(struct smb_client *c,uint16_t *fid)
{
    if(!c||!fid||!c->ipc||c->printer)return -EINVAL;
    *fid=0;
    uint16_t opened=0;struct smb_info info;
    int r=smb_open(c,"\\spoolss",O_RDWR,&opened,&info);
    if(r)return r;
    /* TRANS_SET_NMPIPE_STATE: two setup words, two parameter bytes (0:
     * byte read mode, blocking). Keep the pipe distinct from driver files. */
    begin(c,0x25,16);unsigned char *p=c->wire+33;
    put16(p,2);p[26]=2;put16(p+28,1);put16(p+30,opened);
    r=string(c,"\\PIPE\\",0);
    while(!r&&(c->length&3))r=append(c,"",1);
    put16(p+18,2);put16(p+20,(uint16_t)c->length);
    if(!r)r=append(c,"\0",2);
    if(!r)r=request(c);
    if(!r)r=words(c,10);
    if(!r) {
        p=c->wire+33;
        if(get16(p)||get16(p+2)||get16(p+6)||get16(p+12)||p[18])r=poison(c,-EPROTO);
    }
    if(r) { if(!c->dead)(void)smb_close(c,opened);return r; }
    *fid=opened;return 0;
}
/* ---- RAP NetWkstaUserLogon (fx-gap61 round 3, NW-12) ---- */
static const unsigned char *find_nul(const unsigned char *p,size_t n) { for(size_t i=0;i<n;i++)if(!p[i])return p+i;return NULL; }
static int rap_string(const unsigned char *data,unsigned dn,unsigned converter,uint32_t pointer,char *out,size_t cap)
{
    out[0]=0;unsigned low=pointer&0xffffu;if(!low)return 0;                     /* NULL pointer: empty string */
    if(low<converter||low-converter>=dn)return -EPROTO;
    const unsigned char *s=data+(low-converter),*end=find_nul(s,dn-(low-converter));if(!end)return -EPROTO;
    size_t n=(size_t)(end-s);if(n>=cap)return -ENAMETOOLONG;
    for(size_t i=0;i<n;i++)if(s[i]<32||s[i]>=127)return -EILSEQ;               /* OEM text beyond ASCII is refused */
    memcpy(out,s,n);out[n]=0;return 0;
}
int smb_wksta_user_logon(struct smb_client *c,const char *user,const char *workstation,struct smb_logon_info *out)
{
    if(!c||!user||!workstation||!out)return -EINVAL;
    if(!c->ipc)return -EINVAL;
    size_t un=strlen(user),wn=strlen(workstation);
    if(!un||un>20||!wn||wn>15)return -EINVAL;
    unsigned char params[96]={0};put16(params,132);
    memcpy(params+2,"OOWb54WrLh",11);memcpy(params+13,"WB21BWDWWDDDDDDDzzzD",21);put16(params+34,1);
    /* user_logon_req_1: name[21] pad password[15] pad workstation[16], upper case (Samba cli_NetWkstaUserLogon) */
    for(size_t i=0;i<un;i++) { unsigned char ch=(unsigned char)user[i];if(ch<33||ch>=127)return -EILSEQ;params[36+i]=(unsigned char)(ch>='a'&&ch<='z'?ch-32:ch); }
    for(size_t i=0;i<wn;i++) { unsigned char ch=(unsigned char)workstation[i];if(ch<33||ch>=127)return -EILSEQ;params[74+i]=(unsigned char)(ch>='a'&&ch<='z'?ch-32:ch); }
    unsigned dn=4096;put16(params+90,(uint16_t)dn);put16(params+92,(uint16_t)dn);
    unsigned char reply[8],*data=malloc(dn);if(!data)return -ENOMEM;unsigned pl=sizeof(reply);
    int r=transaction(c,0,1,params,94,0,0,reply,&pl,data,&dn);
    if(!r) {
        if(pl<6)r=poison(c,-EPROTO);
        else {
            unsigned status=get16(reply),converter=get16(reply+2);
            if(status==5||status==86||status==2221||status==1326)r=-EACCES;      /* access denied, bad password, no such user */
            else if(status==234)r=-EOVERFLOW;
            else if(status)r=-EIO;
            else if(dn<78)r=poison(c,-EPROTO);
            else {
                memset(out,0,sizeof(*out));out->code=get16(data);
                const unsigned char *name=data+2,*end=find_nul(name,21);if(!end) { r=poison(c,-EPROTO);goto done; }
                for(const unsigned char *q=name;q<end;q++)if(*q<32||*q>=127) { r=poison(c,-EPROTO);goto done; }
                memcpy(out->name,name,(size_t)(end-name));
                out->privilege=get16(data+24);out->flags=get32(data+26);out->password_age=get32(data+50);
                if(out->privilege>2) { r=poison(c,-EPROTO);goto done; }
                r=rap_string(data,dn,converter,get32(data+62),out->computer,sizeof(out->computer));
                if(!r)r=rap_string(data,dn,converter,get32(data+66),out->domain,sizeof(out->domain));
                if(!r)r=rap_string(data,dn,converter,get32(data+70),out->script,sizeof(out->script));
                if(r==-EPROTO)r=poison(c,r);
            }
        }
    }
done:
    if(r)memset(out,0,sizeof(*out));
    free(data);return r;
}
int smb_logon_script_unc(const char *controller,const char *script,char *out,size_t cap)
{
    if(!controller||!script||!out||!cap)return -EINVAL;
    out[0]=0;if(!*script)return -ENOENT;
    if(!*controller||strchr(controller,'\\')||strchr(controller,'/'))return -EINVAL;
    if(separator(script[0])||strchr(script,':'))return -EACCES;               /* only a path relative to NETLOGON */
    for(const char *p=script;*p;) {
        size_t k=0;while(p[k]&&!separator(p[k]))k++;
        if(!k||(k==1&&p[0]=='.')||(k==2&&p[0]=='.'&&p[1]=='.'))return -EACCES;
        for(size_t i=0;i<k;i++)if((unsigned char)p[i]<32||strchr("*?\"<>|",p[i]))return -EACCES;
        p+=k;if(*p)p++;if(!*p&&separator(p[-1]))return -EACCES;
    }
    int n=snprintf(out,cap,"\\\\%s\\NETLOGON\\%s",controller,script);
    if(n<0||(size_t)n>=cap) { out[0]=0;return -ENAMETOOLONG; }
    for(char *p=out;*p;p++)if(*p=='/')*p='\\';
    return 0;
}
static int path_params(struct smb_client *c,const char *path,unsigned level,unsigned char *p,unsigned *n)
{
    char norm[SMB_PATH];int r=norm_path(c,path,norm);if(r)return r;
    memset(p,0,6);put16(p,(uint16_t)level);
    if(c->flags2&0x8000) { size_t bytes;r=utf16(norm,p+6,SMB_PATH*2,&bytes,1);*n=6+(unsigned)bytes; }
    else { size_t bytes=strlen(norm)+1;for(size_t i=0;i<bytes;i++)if((unsigned char)norm[i]>=128)return -EILSEQ;memcpy(p+6,norm,bytes);*n=6+(unsigned)bytes; }
    return r;
}
int smb_stat(struct smb_client *c,const char *path,struct smb_info *info)
{
    if(!info)return -EINVAL;
    if(c->caps&16) {
        unsigned char params[SMB_PATH*2+8],reply[4],data[1024];unsigned pn,pl=sizeof(reply),dl=sizeof(data);
        int r=path_params(c,path,0x107,params,&pn);if(r)return r;
        r=trans2(c,5,params,pn,NULL,0,reply,&pl,data,&dl);if(r)return r;
        if(dl<64)return poison(c,-EPROTO);
        *info=(struct smb_info){.size=get64(data+48),.allocated=get64(data+40)};basic_info(info,data);return 0;
    }
    char norm[SMB_PATH];int r=norm_path(c,path,norm);if(r)return r;
    begin(c,8,0);r=append(c,"\4",1);if(!r)r=string(c,norm,0);if(!r)r=request(c);if(r)return r;if((r=words(c,10)))return r;
    *info=(struct smb_info){.attributes=get16(c->wire+33),.modified=server_utime(c,get32(c->wire+35)),.size=get32(c->wire+39)};return 0;
}
int smb_file_snapshot(struct smb_client *c,uint16_t fid,uint64_t *bytes,uint64_t *stamp,uint32_t *attributes)
{
    if(bytes)*bytes=0;if(stamp)*stamp=0;if(attributes)*attributes=0;
    if(!c||!bytes||!stamp||!attributes)return -EINVAL;
    if(!c->connected||c->dead)return -ENOTCONN;
    if(c->ipc||c->printer)return -EOPNOTSUPP;
    unsigned char params[4],reply[4],data[1024];unsigned pl=sizeof(reply),dl=sizeof(data);
    put16(params,fid);put16(params+2,(c->caps&16)?0x107:1);
    int r=trans2(c,7,params,sizeof(params),NULL,0,reply,&pl,data,&dl);if(r)return r;
    if(c->caps&16) {
        /* ALL_INFO has a 72-byte fixed part; the last DWORD is the byte
         * length of its Unicode filename. Ignore the name, validate bounds. */
        if(dl<72 || (get32(data+68)&1) || get32(data+68)>dl-72 || data[60]>1 || data[61]>1)return poison(c,-EPROTO);
        *bytes=get64(data+48);*stamp=get64(data+16);*attributes=get32(data+32);
        if(data[61])*attributes|=0x10;
        /* A file being deleted cannot be a stable package source. */
        if(data[60]) { *bytes=*stamp=0;*attributes=0;return -ESTALE; }
    } else {
        if(dl<22)return poison(c,-EPROTO);
        *bytes=get32(data+12);*stamp=get32(data+8);*attributes=get16(data+20);
    }
    return 0;
}
static int path_command(struct smb_client *c,unsigned cmd,const char *path)
{
    char norm[SMB_PATH];int r=norm_path(c,path,norm);if(r)return r;
    begin(c,cmd,cmd==6?1:0);if(cmd==6)put16(c->wire+33,0x37);
    r=append(c,"\4",1);if(!r)r=string(c,norm,0);if(!r)r=request(c);return r;
}
int smb_mkdir(struct smb_client *c,const char *p) { return path_command(c,0,p); }
int smb_rmdir(struct smb_client *c,const char *p) { return path_command(c,1,p); }
int smb_unlink(struct smb_client *c,const char *p) { return path_command(c,6,p); }
int smb_rename(struct smb_client *c,const char *a,const char *b)
{
    char from[SMB_PATH],to[SMB_PATH];int r=norm_path(c,a,from);if(!r)r=norm_path(c,b,to);if(r)return r;
    begin(c,7,1);put16(c->wire+33,0x37);r=append(c,"\4",1);if(!r)r=string(c,from,0);if(!r)r=append(c,"\4",1);if(!r)r=string(c,to,0);if(!r)r=request(c);return r;
}
int smb_truncate(struct smb_client *c,uint16_t fid,uint64_t size)
{
    unsigned char params[6]={0},data[8],reply[4],out[4];unsigned pl=sizeof(reply),ol=sizeof(out);
    put16(params,fid);put16(params+2,0x104);put64(data,size);
    return trans2(c,8,params,6,data,8,reply,&pl,out,&ol);
}
int smb_set_info(struct smb_client *c,const char *path,const struct smb_info *info)
{ return smb_set_basic(c,path,-1,info,SMB_SET_ATTRIBUTES|SMB_SET_MODIFIED); }
/* ---- fx-bc-nw4: timestamp and attribute setting (MS-CIFS 3.2.4.13). */
static int valid_time(int64_t t) { return t>0 && (uint64_t)t<(UINT64_MAX-116444736000000000ull)/10000000-1; }
static uint64_t filetime(int64_t t,uint32_t ms) { return (uint64_t)t*10000000+(uint64_t)ms*10000+116444736000000000ull; }
/* Days since 1970-01-01 to the civil date (H. Hinnant, chrono-compatible
 * low-level date algorithms, days_from_civil inverse). */
static void civil(int64_t days,int64_t *year,unsigned *month,unsigned *day)
{
    days+=719468;int64_t era=(days>=0?days:days-146096)/146097;unsigned doe=(unsigned)(days-era*146097);
    unsigned yoe=(doe-doe/1460+doe/36524-doe/146096)/365,doy=doe-(365*yoe+yoe/4-yoe/100),mp=(5*doy+2)/153;
    *day=doy-(153*mp+2)/5+1;*month=mp<10?mp+3:mp-9;*year=(int64_t)yoe+era*400+(*month<=2);
}
/* MS-CIFS 2.2.1.4.1/2: SMB_DATE day 0-4, month 5-8, year-1980 9-15;
 * SMB_TIME two-second units 0-4, minutes 5-10, hours 11-15. The fields hold
 * the server's local time: local = UTC - zone (Samba make_dos_date). */
uint32_t smb_dos_datetime(int64_t utc,int zone_minutes)
{
    int64_t local=utc-(int64_t)zone_minutes*60;if(local<0)return 0;
    int64_t year;unsigned month,day,seconds=(unsigned)(local%86400);civil(local/86400,&year,&month,&day);
    if(year<1980 || year>2107)return 0;
    uint32_t date=(uint32_t)((year-1980)<<9)|(month<<5)|day,time=((seconds/3600)<<11)|((seconds/60%60)<<5)|(seconds%60/2);
    return date<<16|time;
}
static int set_params(struct smb_client *c,const char *path,int fid,unsigned level,unsigned char *params,unsigned *pn)
{
    if(fid<0)return path_params(c,path,level,params,pn);
    memset(params,0,6);put16(params,(uint16_t)fid);put16(params+2,(uint16_t)level);*pn=6;return 0;
}
static int set_nt(struct smb_client *c,const char *path,int fid,const struct smb_info *i,unsigned mask)
{
    unsigned char params[SMB_PATH*2+8],data[40]={0},reply[4],out[4];unsigned pn,pl=sizeof(reply),ol=sizeof(out);
    int r=set_params(c,path,fid,0x101,params,&pn);if(r)return r;
    if(mask&SMB_SET_CREATED)put64(data,filetime(i->created,i->created_ms));
    if(mask&SMB_SET_ACCESSED)put64(data+8,filetime(i->accessed,0));
    if(mask&SMB_SET_MODIFIED)put64(data+16,filetime(i->modified,0));
    if(mask&SMB_SET_ATTRIBUTES)put32(data+32,i->attributes&0x37u?i->attributes&0x37u:0x80u);
    return trans2(c,fid<0?6:8,params,pn,data,40,reply,&pl,out,&ol);
}
static int set_standard(struct smb_client *c,const char *path,int fid,const struct smb_info *i,unsigned mask)
{
    unsigned char params[SMB_PATH*2+8],data[22]={0},reply[4],out[4];unsigned pn,pl=sizeof(reply),ol=sizeof(out);
    static const unsigned bits[3]={SMB_SET_CREATED,SMB_SET_ACCESSED,SMB_SET_MODIFIED};
    const int64_t when[3]={i->created,i->accessed,i->modified};
    for(unsigned k=0;k<3;k++)if(mask&bits[k]) {
        uint32_t stamp=smb_dos_datetime(when[k],c->time_zone);if(!stamp)return -EINVAL;
        put16(data+4*k,(uint16_t)(stamp>>16));put16(data+4*k+2,(uint16_t)stamp);
    }
    int r=set_params(c,path,fid,1,params,&pn);if(r)return r;
    return trans2(c,fid<0?6:8,params,pn,data,sizeof(data),reply,&pl,out,&ol);
}
static int set_attributes(struct smb_client *c,const char *path,uint32_t attributes)
{
    char norm[SMB_PATH];int r=norm_path(c,path,norm);if(r)return r;
    /* MS-CIFS 2.2.4.10.1: LastWriteTime 0 leaves the time unchanged. */
    begin(c,9,8);put16(c->wire+33,(uint16_t)(attributes&0x37u));
    r=append(c,"\4",1);if(!r)r=string(c,norm,0);if(!r)r=request(c);return r;
}
int smb_set_basic(struct smb_client *c,const char *path,int fid,const struct smb_info *i,unsigned mask)
{
    if(!c || !path || !i || !mask || (mask&~15u) || fid>65535 || ((mask&SMB_SET_CREATED) && (!valid_time(i->created) || i->created_ms>999)) ||
       ((mask&SMB_SET_ACCESSED) && !valid_time(i->accessed)) || ((mask&SMB_SET_MODIFIED) && !valid_time(i->modified)))return -EINVAL;
    if(c->ipc || c->printer)return -EOPNOTSUPP;
    int r=-EOPNOTSUPP;
    if(c->caps&16) {
        r=set_nt(c,path,fid,i,mask);
        if((r!=-EOPNOTSUPP && r!=-ENOTSUP) || c->dead)return r;
    }
    /* Windows 9x server: SMB_INFO_STANDARD for the times, then the core
     * attribute command (SMB_INFO_STANDARD carries no attributes). */
    r=0;
    if(mask&(SMB_SET_CREATED|SMB_SET_ACCESSED|SMB_SET_MODIFIED))r=set_standard(c,path,fid,i,mask);
    if(!r && (mask&SMB_SET_ATTRIBUTES))r=set_attributes(c,path,i->attributes);
    return r;
}
static int fs_info(struct smb_client *c,unsigned level,unsigned char *out,unsigned *bytes)
{
    unsigned char params[2],reply[4];unsigned pl=sizeof(reply);put16(params,(uint16_t)level);
    return trans2(c,3,params,2,NULL,0,reply,&pl,out,bytes);
}
int smb_volume(struct smb_client *c,struct smb_volume *v)
{
    if(!v || c->ipc || c->printer)return -EOPNOTSUPP;
    *v=(struct smb_volume){.max_component=12};memcpy(v->filesystem,"FAT",4);
    unsigned char data[512];unsigned n=sizeof(data);int r=-EOPNOTSUPP;
    if(c->caps&16) {
        r=fs_info(c,0x103,data,&n);
        if(!r && n>=24) {
            uint64_t total=get64(data),free_units=get64(data+8);uint32_t spu=get32(data+16),bps=get32(data+20);
            if(!spu || !bps || bps>65536 || spu>65536)return poison(c,-EPROTO);
            uint64_t unit=(uint64_t)spu*bps;
            if(total>UINT64_MAX/unit || free_units>total)return poison(c,-EPROTO);
            v->sector_bytes=bps;v->cluster_bytes=(uint32_t)unit;v->total=total*unit;v->free_bytes=v->available=free_units*unit;
        } else if(!r) return poison(c,-EPROTO);
        if(c->dead)return r;
    }
    if(r) {
        n=sizeof(data);r=fs_info(c,1,data,&n);if(r)return r;
        if(n<18)return poison(c,-EPROTO);
        uint32_t spu=get32(data+4),units=get32(data+8),avail=get32(data+12);unsigned bps=get16(data+16);
        if(!spu || !bps || spu>65536 || avail>units)return poison(c,-EPROTO);
        uint64_t unit=(uint64_t)spu*bps;
        v->sector_bytes=bps;v->cluster_bytes=(uint32_t)unit;v->total=units*unit;v->free_bytes=v->available=avail*unit;
    }
    /* Label and serial: optional information, never a reason to fail. */
    n=sizeof(data);
    if((c->caps&16) && !fs_info(c,0x102,data,&n) && n>=18) {
        uint32_t length=get32(data+12);v->serial=get32(data+8);
        if(length<=n-18 && length<=2*32)(void)utf8_name(data+18,length,1,v->label,sizeof(v->label));
    } else if(!c->dead) {
        n=sizeof(data);
        if(!fs_info(c,2,data,&n) && n>=5) {
            int unicode=(c->flags2&0x8000)!=0;unsigned length=data[4]*(unicode?2u:1u);v->serial=get32(data);
            if(length<=n-5 && length<=64)(void)utf8_name(data+5,length,unicode,v->label,sizeof(v->label));
        }
    }
    if(c->dead)return -EPROTO;
    n=sizeof(data);
    if((c->caps&16) && !fs_info(c,0x105,data,&n) && n>=12) {
        uint32_t length=get32(data+8);v->flags=get32(data);
        if(get32(data+4) && get32(data+4)<=255)v->max_component=get32(data+4);
        char name[16];if(length<=n-12 && length<=2*15 && !utf8_name(data+12,length,1,name,sizeof(name)))memcpy(v->filesystem,name,sizeof(name));
    }
    if(c->dead)return -EPROTO;
    return 0;
}
int smb_lock(struct smb_client *c,uint16_t fid,uint64_t start,uint64_t length,int unlock)
{ return smb_lock_ex(c,fid,start,length,1,unlock); }
int smb_lock_ex(struct smb_client *c,uint16_t fid,uint64_t start,uint64_t length,int exclusive,int unlock)
{
    if(!length||start>UINT64_MAX-length)return -EINVAL;
    begin(c,0x24,8);unsigned char *p=c->wire+33;p[0]=0xff;put16(p+4,fid);p[6]=(unsigned char)(0x10 | (!exclusive&&!unlock ? 1 : 0));
    put16(p+(unlock?12:14),1);unsigned char range[20]={0};put16(range,1);put32(range+4,(uint32_t)(start>>32));put32(range+8,(uint32_t)start);put32(range+12,(uint32_t)(length>>32));put32(range+16,(uint32_t)length);
    int r=append(c,range,sizeof(range));if(!r)r=request(c);return r;
}
static int find_close(struct smb_client *c,uint16_t sid)
{ begin(c,0x34,1);put16(c->wire+33,sid);return request(c); }
int smb_list(struct smb_client *c,const char *path,smb_emit emit,void *ctx)
{
    char norm[SMB_PATH],pattern[SMB_PATH];int r=norm_path(c,path,norm);if(r)return r;
    size_t length=strlen(norm);if(length+3>=sizeof(pattern))return -ENAMETOOLONG;
    memcpy(pattern,norm,length);if(length>1)pattern[length++]='\\';memcpy(pattern+length,"*",2);
    struct find_buffer { unsigned char params[SMB_PATH*2+16],reply[16],data[SMB_CHUNK];char name[SMB_PATH]; };
    struct find_buffer *buffer=malloc(sizeof(*buffer));if(!buffer)return -ENOMEM;
    unsigned char *params=buffer->params,*reply=buffer->reply,*data=buffer->data;unsigned pn=12;memset(params,0,12);
    put16(params,0x37);put16(params+2,128);put16(params+4,2);put16(params+6,0x104);
    if(c->flags2&0x8000) { size_t bytes;r=utf16(pattern,params+12,sizeof(buffer->params)-12,&bytes,1);if(!r)pn+=(unsigned)bytes; }
    else { for(const unsigned char *p=(const void *)pattern;*p;p++)if(*p>=128)r=-EILSEQ;size_t bytes=strlen(pattern)+1;memcpy(params+12,pattern,bytes);pn+=(unsigned)bytes; }
    if(r) { free(buffer);return r; }
    uint16_t sid=0;int opened=0,ended=0;
    for(unsigned page=0;page<65536;page++) {
        unsigned pl=sizeof(buffer->reply),dl=sizeof(buffer->data);r=trans2(c,page?2:1,params,pn,NULL,0,reply,&pl,data,&dl);
        if(r==-ENOENT||r==-ENODATA) { r=0;ended=1;break; }if(r)break;
        if(pl<(page?8u:10u)) { r=poison(c,-EPROTO);break; }
        if(!page) { sid=get16(reply);opened=1; }
        unsigned count=get16(reply+(page?0:2));ended=!!get16(reply+(page?2:4));size_t at=0;
        if(!count&&!ended) { r=poison(c,-EPROTO);break; }
        for(unsigned i=0;i<count;i++) {
            if(at>dl||dl-at<94) { r=poison(c,-EPROTO);break; }
            const unsigned char *e=data+at;unsigned next=get32(e),bytes=get32(e+60);
            /* fx-peerqual: MS-CIFS 2.2.8.1.7 asks for a zero NextEntryOffset on the
             * last entry, but Samba sends the aligned entry size there. SearchCount
             * ends the walk, so a last offset is accepted when it is zero or stays
             * inside this response; any other entry must chain within it. */
            if(bytes>dl-at-94 || ((i+1<count || next) && (next<94+bytes||next>dl-at))) { r=poison(c,-EPROTO);break; }
            char *name=buffer->name;r=utf8_name(e+94,bytes,!!(c->flags2&0x8000),name,sizeof(buffer->name));if(r)break;
            struct smb_info info={.size=get64(e+40),.allocated=get64(e+48),.attributes=get32(e+56)};file_times(&info,e+8);
            unsigned short_bytes=e[68];
            if(short_bytes>24 || (short_bytes&1)) { r=poison(c,-EPROTO);break; }
            if(short_bytes) { r=utf8_name(e+70,short_bytes,1,info.alias,sizeof(info.alias));if(r)break; }
            if(strcmp(name,".")&&strcmp(name,".."))r=emit(ctx,name,&info);
            if(r)break;at+=next;
        }
        if(r||ended)break;
        memset(params,0,14);put16(params,sid);put16(params+2,128);put16(params+4,0x104);put16(params+10,10);pn=(c->flags2&0x8000)?14:13;
    }
    if(!r&&!ended)r=-EOVERFLOW;
    if(opened&&!ended&&!c->dead) { int close_error=find_close(c,sid);if(!r)r=close_error; }
    free(buffer);return r;
}

/* MS-RAP 2.5.8.1.1/3.2.5.14, SMB_COM_TRANSACTION to LANMAN on IPC$.
 * This is the historical RAP password operation, not a reconnect request.
 * Bounds and every response offset are checked before consuming a result.
 * A mutating request is sent exactly once, including after a lost reply. */
int smb_change_password(struct smb_client *c,const char *user,const char *old,const char *replacement)
{
    if(!c || !user || !old || !replacement || !*user || strlen(user)>127 || strlen(old)>14 || strlen(replacement)>14 || !*replacement)return -EINVAL;
    for(const unsigned char *s=(const void *)user;*s;s++)if(*s<32 || *s>=127)return -EILSEQ;
    for(unsigned field=0;field<2;field++)for(const unsigned char *s=(const void *)(field ? replacement : old);*s;s++)if(*s<32 || *s>=127)return -EILSEQ;
    uint8_t params[180]={0};put16(params,0x73);memcpy(params+2,"zb16b16WW",10);
    unsigned n=13;size_t u=strlen(user)+1;memcpy(params+n,user,u);n+=(unsigned)u;
    memcpy(params+n,old,strlen(old));n+=16;memcpy(params+n,replacement,strlen(replacement));n+=16;
    put16(params+n,0);put16(params+n+2,(uint16_t)strlen(replacement));n+=4;
    begin(c,0x25,14);uint8_t *p=c->wire+33;
    put16(p,(uint16_t)n);put16(p+4,4);put16(p+6,0);put32(p+12,10000);
    int e=append(c,"\\PIPE\\LANMAN",13);
    while(!e && c->length&3)e=append(c,"",1);
    put16(p+18,(uint16_t)n);put16(p+20,(uint16_t)c->length);
    if(!e)e=append(c,params,n);smb_wipe(params,sizeof(params));
    if(!e)e=request(c);
    if(!e)e=words(c,10);
    if(!e) {
        p=c->wire+33;unsigned total=get16(p),count=get16(p+6),offset=get16(p+8);
        if(total!=4 || count!=4 || get16(p+10) || get16(p+2) || get16(p+12) || offset<c->data || offset>c->length || 4>c->length-offset)e=poison(c,-EPROTO);
        else {unsigned result=get16(c->wire+offset);e=result==0 ? 0 : result==5 || result==86 ? -EACCES : result==2221 ? -ENOENT : result==2245 ? -EINVAL : -EIO;}
    }
    /* Requests and response buffers may contain clear RAP secrets. */
    smb_wipe(c->wire,sizeof(c->wire));return e;
}
