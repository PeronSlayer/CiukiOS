/* SPDX-License-Identifier: MIT
 * Bounded SMB1 peer server. Wire records are decoded bytewise, never cast.
 * Specifications and deliberately unadvertised capabilities: fx-bc-nw2.md. */
#include "../../sdk/private/namespace_walk.h"
#include "share.h"
#include "platform.h"
#include "../libprint/print.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef __CIUKIOS__
#include <ciuki/media.h>
#else
#include <sys/statvfs.h>
#endif
#include <time.h>
#include <unistd.h>

static uint16_t r16(const uint8_t *p) { return p[0]|(uint16_t)p[1]<<8; }
static uint32_t r32(const uint8_t *p) { return r16(p)|(uint32_t)r16(p+2)<<16; }
static uint64_t r64(const uint8_t *p) { return r32(p)|(uint64_t)r32(p+4)<<32; }
static void w16(uint8_t *p,uint16_t v) { p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8); }
static void w32(uint8_t *p,uint32_t v) { w16(p,(uint16_t)v);w16(p+2,(uint16_t)(v>>16)); }
static void w64(uint8_t *p,uint64_t v) { w32(p,(uint32_t)v);w32(p+4,(uint32_t)(v>>32)); }
static int16_t zone(time_t t)
{ struct tm utc;if (!gmtime_r(&t,&utc)) return 0;utc.tm_isdst=-1;return (int16_t)((mktime(&utc)-t)/60); }
static uint64_t ft(time_t t) { return t<0 ? 0 : ((uint64_t)t+11644473600ull)*10000000ull; }
static void dos_time(uint8_t *out,time_t t)
{
    struct tm tm;if (!localtime_r(&t,&tm) || tm.tm_year<80 || tm.tm_year>207) return;
    w16(out,(uint16_t)((tm.tm_year-80)<<9|(tm.tm_mon+1)<<5|tm.tm_mday));w16(out+2,(uint16_t)(tm.tm_hour<<11|tm.tm_min<<5|tm.tm_sec/2));
}
enum { OK=0, BAD=0xc000000d, DENIED=0xc0000022, NOFILE=0xc0000034, BADTREE=0xc00000cc,
       BADFID=0xc0000008, NOSPACE=0xc000007f, EXISTS=0xc0000035, NOTSUP=0xc00000bb,
       SHARING=0xc0000043, NOSESSION=0xc0000203, NOFILES=0x80000006, BAD_DEVICE=0xc00000cb };
static uint32_t error_status(void)
{
    switch (errno) { case ENOENT:return NOFILE;case ENOSPC:return NOSPACE;case EEXIST:return EXISTS;
    case EACCES:case EPERM:case EROFS:return DENIED;case EOPNOTSUPP:case ENOSYS:return NOTSUP;case ENOTEMPTY:return 0xc0000101;
    case ENOTDIR:return 0xc0000103;case EISDIR:return 0xc00000ba;default:return BAD; }
}
static uint32_t attrs(const struct stat *st) { return S_ISDIR(st->st_mode) ? 0x10 : (st->st_mode&S_IWUSR ? 0x20 : 0x21); }
struct space { uint32_t cluster;uint64_t total,free; };
static int space(const char *path,struct space *out)
{
#ifdef __CIUKIOS__
    unsigned drive=2;
    if (!strncmp(path,"/mnt/",5) && path[5]>='a' && path[5]<='z' && (!path[6] || path[6]=='/')) drive=(unsigned)(path[5]-'a');
    struct ciuki_media_space v={.version=CIUKI_MEDIA_VERSION,.size=sizeof(v),.drive=drive};
    int fd=open("/dev/media",O_RDONLY);if (fd<0) return -1;int e=ciuki_devctl(fd,MEDIA_GET_SPACE,&v,sizeof(v));int saved=errno;close(fd);errno=saved;if (e) return -1;
    *out=(struct space){v.cluster_bytes,v.total_clusters,v.free_clusters};return 0;
#else
    struct statvfs v;if (statvfs(path,&v)) return -1;*out=(struct space){(uint32_t)v.f_frsize,v.f_blocks,v.f_bavail};return 0;
#endif
}
void ns_session_init(struct ns_session *s,const uint8_t challenge[8])
{ memset(s,0,sizeof(*s));s->serial=1;memcpy(s->challenge,challenge,8); }
static uint16_t serial(struct ns_session *s)
{
    /* At most 49 live identifiers: wrapping cannot recycle an active UID,
     * tree, handle or search even during a long-lived SMB connection. */
    for (;;) {
        if (!++s->serial) ++s->serial;int used=s->serial==s->uid;
        for (unsigned i=0;i<NS_TREES;i++) used|=s->trees[i].id==s->serial;
        for (unsigned i=0;i<NS_HANDLES;i++) used|=s->handles[i].id==s->serial;
        for (unsigned i=0;i<NS_SEARCHES;i++) used|=s->searches[i].id==s->serial;
        if (!used) return s->serial;
    }
}
static void delete_pending(struct ns_session *s,const char *name,unsigned pending)
{
    /* The daemon serializes requests. Keep one link disposition mirrored in
     * all existing opens, including other trees and connections. No new open
     * may join a pending link, so no separately allocated link table is needed. */
    for (unsigned peer=0;peer<=s->peer_count;peer++) {
        struct ns_session *p=peer ? s->peers[peer-1] : s;if (!p || (peer && p==s)) continue;
        for (unsigned i=0;i<NS_HANDLES;i++) if (p->handles[i].id && !p->handles[i].print && ns_equal(p->handles[i].path,name)) p->handles[i].delete_pending=(uint8_t)pending;
    }
}
static int is_delete_pending(const struct ns_session *s,const char *name)
{
    for (unsigned peer=0;peer<=s->peer_count;peer++) {
        const struct ns_session *p=peer ? s->peers[peer-1] : s;if (!p || (peer && p==s)) continue;
        for (unsigned i=0;i<NS_HANDLES;i++) if (p->handles[i].id && !p->handles[i].print && p->handles[i].delete_pending && ns_equal(p->handles[i].path,name)) return 1;
    }
    return 0;
}
static int pending_path(const struct ns_session *s,const char *name,int target)
{
    char prefix[NS_PATH];strcpy(prefix,name);
    /* Test complete canonical components, including ancestors outside an
     * overlapping export. A pending file named 'a' never matches 'ab'. */
    for (;;) {
        if (target && is_delete_pending(s,prefix)) return 1;
        char *slash=strrchr(prefix,'/');if (!slash || !slash[1]) return 0;
        if (slash==prefix) slash[1]=0;else *slash=0;target=1;
    }
}
/* fx-sessionr2 (fx-brightset follow-up): a close is not a durable commit.
 * CiukiOS's fsync is a whole-volume barrier that freezes every writer's
 * admission (fs/vfs.c FAT_TX_COMMIT), so each shared-file close made a
 * barrier burst while a session started. Windows 98 serves shares through
 * VCACHE's write-behind cache and lazy writer (Resource Kit ch. 10,
 * wrkc10_9.htm, "Disable write-behind caching": off by default; ch. 26,
 * wrkc26_4.htm, "the cache lazy writing"), and Samba's defaults are the
 * same split (smb.conf: "sync always = no", every write is not followed by
 * fsync(); "strict sync = yes", a client's explicit flush request is
 * honoured). Closes, tree disconnects and connection teardown now leave the
 * data to the storage writer; SMB_COM_FLUSH (cmd 5) still commits. */
static int handle_close(struct ns_session *s,struct ns_handle *h)
{
    if (!h->id) return 0;int error=0;
    if (close(h->fd)) error=errno;
    ns_locks_close(s,h->id);
    if (h->delete_on_close) {
        int empty=1;
        if (h->directory) {
            DIR *d=opendir(h->path);
            if (!d) { empty=0;if (!error) error=errno; }
            else { struct dirent *e;while ((e=readdir(d))) if (strcmp(e->d_name,".") && strcmp(e->d_name,"..")) { empty=0;break; }closedir(d); }
        }
        if (empty) delete_pending(s,h->path,1);
    }
    if (h->delete_pending) {
        int others=0;
        for (unsigned peer=0;peer<=s->peer_count;peer++) {
            struct ns_session *p=peer ? s->peers[peer-1] : s;if (!p || (peer && p==s)) continue;
            for (unsigned i=0;i<NS_HANDLES;i++) if (&p->handles[i]!=h && p->handles[i].id && ns_equal(p->handles[i].path,h->path)) { p->handles[i].delete_pending=1;others=1; }
        }
        if (!others) { int result=h->directory ? rmdir(h->path) : unlink(h->path);if (result && !error) error=errno; }
    }
    if (h->print) unlink(h->path); /* Incomplete jobs are never submitted. */
    memset(h,0,sizeof(*h));if (error) { errno=error;return -1; }return 0;
}
void ns_session_close(struct ns_session *s)
{
    for (int i=0;i<NS_HANDLES;i++) handle_close(s,&s->handles[i]);
    for (int i=0;i<NS_SEARCHES;i++) if (s->searches[i].id) { closedir(s->searches[i].dir);s->searches[i].id=0; }
    free(s->transaction.packet);free(s->transaction.seen);memset(&s->transaction,0,sizeof(s->transaction));
    s->lock_deadline=0;s->logged=0;memset(s->trees,0,sizeof(s->trees));
}
struct command {
    const struct ns_config *c;struct ns_browser *browser;struct ns_session *s;
    const uint8_t *packet,*p,*b;size_t size,words,bytes,boff;
    uint8_t *out;size_t off,cap;uint16_t tid,uid;
    struct ns_tree *tree;
};
static struct ns_handle *handle(struct command *q,unsigned id)
{ for (int i=0;i<NS_HANDLES;i++) if (q->s->handles[i].id==id && q->s->handles[i].tree==q->tid) return &q->s->handles[i];return NULL; }
static int string(struct command *q,size_t *pos,char *out,size_t cap,int unicode)
{
    size_t n=0;if (unicode && (*pos&1)) (*pos)++;
    while (*pos<q->boff+q->bytes) {
        unsigned v=q->packet[(*pos)++];
        if (unicode) { if (*pos>=q->boff+q->bytes) return -1;v|=(unsigned)q->packet[(*pos)++]<<8; }
        if (!v) { out[n]=0;return 0; }
        /* Native FAT names are UTF-8. Convert UCS-2 without accepting
         * embedded surrogates, overlong UTF-8 or path separators by alias. */
        unsigned count=v<128 ? 1 : v<2048 ? 2 : 3;
        if (v>=0xd800 && v<=0xdfff) return -1;
        if (n+count>=cap) return -1;
        if (count==1) out[n++]=(char)v;
        else { if (count==3) out[n++]=(char)(0xe0|(v>>12));out[n++]=(char)((count==3 ? 0x80 : 0xc0)|((v>>(count==3 ? 6 : 6))&(count==3 ? 63 : 31)));out[n++]=(char)(0x80|(v&63)); }
    }
    return -1;
}
static size_t put_string(uint8_t *p,const char *s,int unicode)
{
    size_t n=0;
    while (*s) {
        unsigned v=(unsigned char)*s++;
        if (unicode && v>=0xc2 && v<0xe0 && ((unsigned char)*s&0xc0)==0x80) { v=(v&31)<<6|((unsigned char)*s++&63); }
        else if (unicode && v>=0xe0 && v<=0xef && ((unsigned char)s[0]&0xc0)==0x80 && s[1] && ((unsigned char)s[1]&0xc0)==0x80) { v=(v&15)<<12|((unsigned char)s[0]&63)<<6|((unsigned char)s[1]&63);s+=2; }
        p[n++]=(uint8_t)v;if (unicode) p[n++]=(uint8_t)(v>>8);
    }
    p[n++]=0;if (unicode) p[n++]=0;return n;
}
static int block(struct command *q,unsigned words,size_t bytes)
{
    size_t len=1+words*2+2+bytes;
    if (q->off>q->cap || len>q->cap-q->off || bytes>65535) return -1;
    memset(q->out+q->off,0,len);q->out[q->off]=(uint8_t)words;w16(q->out+q->off+1+words*2,(uint16_t)bytes);return (int)len;
}
static uint32_t resolve_path(struct command *q,const struct ns_share *share,const char *name,char out[NS_PATH],int wildcard,int target)
{
    int e=ns_resolve(share,name,out,wildcard);
    /* On a missing/non-directory component the resolver leaves the canonical
     * prefix in out. Check that prefix too, before returning its lookup error. */
    if ((!e || errno==ENOENT || errno==ENOTDIR) && pending_path(q->s,out,target || e)) return 0xc0000056u;
    return e ? error_status() : OK;
}
static uint32_t path(struct command *q,size_t pos,char out[NS_PATH],int wildcard)
{
    char name[NS_PATH];
    if (string(q,&pos,name,sizeof(name),q->s->unicode)) return BAD;
    if (!q->tree || q->tree->share>=NS_SHARES || q->c->shares[q->tree->share].type!=NS_DISK) return DENIED;
    return resolve_path(q,&q->c->shares[q->tree->share],name,out,wildcard,0);
}
static uint32_t relative_path(struct command *q,size_t pos,uint32_t root,char out[NS_PATH])
{
    struct ns_handle *h=root ? handle(q,root) : NULL;
    if (root && (!h || h->print)) return BADFID;
    if (h && !h->directory) return 0xc0000103u;
    if (h && h->delete_pending) return 0xc0000056u;
    if (q->tree->share>=NS_SHARES || q->c->shares[q->tree->share].type!=NS_DISK) return DENIED;
    char name[NS_PATH],base[NS_PATH];
    if (string(q,&pos,name,sizeof(name),q->s->unicode)) return BAD;
    size_t len=strlen(name);while (len && (name[len-1]=='\\' || name[len-1]=='/')) name[--len]=0;
    if (!h) return resolve_path(q,&q->c->shares[q->tree->share],name,out,0,0);
    if (ns_resolve(&q->c->shares[q->tree->share],"",base,0)) return error_status();
    size_t n=strlen(base);
    if (strncmp(base,h->path,n) || (n>1 && h->path[n] && h->path[n]!='/')) return DENIED;
    /* Reuse every component, symlink and secret-path check. The handle was
     * resolved within this export; changing the base cannot escape it. */
    struct ns_share relative={0};strcpy(relative.path,h->path);
    return resolve_path(q,&relative,name,out,0,0);
}
static unsigned share_bits(uint32_t access)
{
    return (access&(0x80000000u|0x20000000u|0x10000000u|1|0x20) ? 1u : 0u) |
           (access&(0x40000000u|0x10000000u|2|4) ? 2u : 0u) | (access&(0x10000u|0x10000000u) ? 4u : 0u);
}
static uint32_t specific_access(uint32_t access)
{
    /* MS-CIFS 2.2.4.64.1: normalize once so every later FID operation
     * checks the same granted rights, including GENERIC_ALL metadata. */
    uint32_t result=access&0x0fffffffu;
    if (access&0x80000000u) result|=0x00100089u;
    if (access&0x40000000u) result|=0x00100116u;
    if (access&0x20000000u) result|=0x001200a0u;
    if (access&0x10000000u) result|=0x001f01bfu;
    return result;
}
static int legacy_access(const char *name,unsigned mode,uint32_t *access,uint32_t *sharing)
{
    unsigned a=mode&7,s=(mode>>4)&7;
    if (a>3 || s>4 || (mode&0xff)==0xff) return -1;
    static const uint32_t modes[]={0x80000000u,0x40000080u,0xc0000000u,0xa0000000u};
    static const uint32_t shares[]={0,0,1,2,3};
    *access=modes[a];*sharing=shares[s];
    if (!s) {
        /* MS-CIFS Appendix A legacy compatibility-mode suffix mapping. */
        const char *suffix=strrchr(name,'.');
        *sharing=suffix && (ns_equal(suffix,".exe") || ns_equal(suffix,".dll") || ns_equal(suffix,".sym") || ns_equal(suffix,".com")) ? 3 : 2;
    }
    return 0;
}
static int data_write(uint32_t access)
{ return !!(access&2); }
static int append_only(uint32_t access)
{ return (access&4) && !data_write(access); }
static uint32_t grant_access(struct command *q,uint32_t *access,int readonly)
{
    *access=specific_access(*access);
    /* Peer sessions never hold SeSecurityPrivilege, for any resource type. */
    if (*access&0x01000000u) return 0xc0000061u;
    if (*access&~0x021f01ffu) return NOTSUP;
    if (*access&0x02000000u) {
        uint32_t allowed=q->tree->write ? 0x001f01bfu : 0x001200a9u;
        if (readonly) allowed&=~6u;
        *access=(*access&~0x02000000u)|allowed;
    }
    if (!q->tree->write && (*access&(2|4|0x10|0x40|0x100|0x10000|0x40000|0x80000))) return DENIED;
    return OK;
}
static int opened(struct command *q,const char *name)
{
    size_t len=strlen(name);
    for (unsigned peer=0;peer<=q->s->peer_count;peer++) {
        struct ns_session *owner=peer ? q->s->peers[peer-1] : q->s;if (!owner || (peer && owner==q->s)) continue;
        for (unsigned i=0;i<NS_HANDLES;i++) { struct ns_handle *h=&owner->handles[i];if (h->id && !strncmp(h->path,name,len) && (!h->path[len] || h->path[len]=='/')) return 1; }
    }
    return 0;
}
static int share_root(struct command *q,const char *name)
{
    char root[NS_PATH];
    /* Compare the same canonical spelling as path(), including configured
     * repeated/trailing slashes. An unresolved root is never deletable. */
    return ns_resolve(&q->c->shares[q->tree->share],"",root,0) || ns_equal(root,name);
}
static uint32_t create(struct command *q,const char *name,uint32_t access,uint32_t sharing,unsigned disposition,unsigned options,struct ns_handle **result,unsigned *action)
{
    if (q->tree->share>=NS_SHARES || q->c->shares[q->tree->share].type!=NS_DISK) return DENIED;
    if (disposition>5 || options&0x00200000u) return NOTSUP;
    if (pending_path(q->s,name,1)) return 0xc0000056u;
    /* Validate privilege/bits before querying the target as well. */
    uint32_t desired=access,e=grant_access(q,&access,0);if (e) return e;
    struct stat st;int exists=!stat(name,&st),directory=!!(options&1);
    if (!exists && errno!=ENOENT) return error_status();
    if (exists && !S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) return DENIED;
    if (desired&0x02000000u) { e=grant_access(q,&desired,exists && !(st.st_mode&S_IWUSR));if (e) return e;access=desired; }
    /* Destructive dispositions imply these rights even when DesiredAccess
     * only asks for attributes. Include them before authorization/sharing,
     * and keep them on the FID for subsequent reverse sharing checks. */
    int destructive=disposition==0 || disposition==4 || disposition==5;
    if (destructive) access|=0x110u|(disposition==0 ? 0x10000u : 2u);
    int write_access=!!(access&(2|4|0x10|0x40|0x100|0x10000|0x40000|0x80000));
    if (write_access && !q->tree->write) return DENIED;
    if ((options&0x1000) && (!(access&0x10000u) || !q->tree->write || share_root(q,name))) return DENIED;
    for (unsigned peer=0;peer<=q->s->peer_count;peer++) {
        struct ns_session *owner=peer ? q->s->peers[peer-1] : q->s;if (!owner || (peer && owner==q->s)) continue;
        for (int i=0;i<NS_HANDLES;i++) {
            struct ns_handle *h=&owner->handles[i];if (!h->id || !ns_equal(h->path,name)) continue;
            if (h->delete_pending) return 0xc0000056u;
            unsigned wants=share_bits(access),held=share_bits(h->access);
            /* Metadata-only opens neither impose nor observe data deny
             * modes (MS-FSA 2.1.5.1.2.2); both operands must participate. */
            if (wants && held && ((wants&~h->sharing) || (held&~sharing))) return SHARING;
        }
    }
    struct ns_handle *h=NULL;for (int i=0;i<NS_HANDLES;i++) if (!q->s->handles[i].id) { h=&q->s->handles[i];break; }
    if (!h) return NOSPACE;
    if (exists && !(st.st_mode&S_IWUSR) && (access&(2|4) || destructive)) return DENIED;
    if (exists && (options&0x1000)) {
        struct ns_metadata m;if (ns_metadata_get(name,&m)) return error_status();
        if (m.attributes&1) return 0xc0000121u;
    }
    if (!q->tree->write && ((!exists && disposition!=1) || disposition==0 || disposition==4 || disposition==5)) return DENIED;
    if (exists && S_ISDIR(st.st_mode) && (disposition==0 || disposition==4 || disposition==5)) return 0xc00000ba;
    if (exists && disposition==2) return EXISTS;
    if (!exists && (disposition==1 || disposition==4)) return NOFILE;
    if (directory && exists && !S_ISDIR(st.st_mode)) return 0xc0000103;
    if ((options&0x40) && exists && S_ISDIR(st.st_mode)) return 0xc00000ba;
    if (directory && !exists && mkdir(name,0777)) return error_status();
    if (exists && S_ISDIR(st.st_mode)) directory=1;
    int flags=directory ? O_RDONLY : (access&(2|4)) || destructive ? O_RDWR : O_RDONLY;
    if (!directory) {
        if (disposition==0 || disposition==2 || disposition==3 || disposition==5) flags|=O_CREAT;
        if (disposition==2) flags|=O_EXCL;
        if (disposition==0 || disposition==4 || disposition==5) flags|=O_TRUNC;
    }
    int fd=open(name,flags,0666);if (fd<0) return error_status();
    *h=(struct ns_handle){.id=serial(q->s),.tree=q->tid,.fd=fd,.access=access,.sharing=sharing,.directory=(uint8_t)(directory || (exists && S_ISDIR(st.st_mode))),.delete_on_close=(uint8_t)!!(options&0x1000)};
    strcpy(h->path,name);*result=h;*action=!exists ? 2 : flags&O_TRUNC ? 3 : 1;return OK;
}
static uint32_t print_open(struct command *q,uint32_t access,struct ns_handle **result)
{
    if (q->tree->share>=NS_SHARES || q->c->shares[q->tree->share].type!=NS_PRINTER || !q->tree->write) return DENIED;
    uint32_t e=grant_access(q,&access,0);if (e) return e;
    struct ns_handle *h=NULL;for (unsigned i=0;i<NS_HANDLES;i++) if (!q->s->handles[i].id) { h=&q->s->handles[i];break; }if (!h) return NOSPACE;
    char title[96]="Network print job";size_t pos=q->boff; /* l10n-ignore: SMB/RAP protocol data or stored defaults */
    if (q->packet[4]==0xc0) { if (q->bytes<2 || q->b[0]!=4) return BAD;pos++; }
    if (q->bytes && string(q,&pos,title,sizeof(title),q->s->unicode)) return BAD;
    char tmp[NS_PATH];snprintf(tmp,sizeof(tmp),"%s/netprint-XXXXXX",getenv("TMPDIR") ? getenv("TMPDIR") : "/system/temp");int fd=mkstemp(tmp);if (fd<0) return error_status();
    *h=(struct ns_handle){.id=serial(q->s),.tree=q->tid,.fd=fd,.access=access,.printer=q->c->shares[q->tree->share].printer,.print=1};strcpy(h->path,tmp);strcpy(h->title,title);*result=h;return OK;
}
static uint32_t trans_reply(struct command *q,const uint8_t *param,size_t pn,const uint8_t *data,size_t dn,int *length)
{
    size_t po=(q->off+23+3)&~3u,doff=(po+pn+3)&~3u;
    if (doff+dn>q->cap) return NOSPACE;
    *length=block(q,10,doff+dn-(q->off+23));if (*length<0) return NOSPACE;
    uint8_t *p=q->out+q->off+1;w16(p,(uint16_t)pn);w16(p+2,(uint16_t)dn);
    w16(p+6,(uint16_t)pn);w16(p+8,(uint16_t)po);w16(p+12,(uint16_t)dn);w16(p+14,(uint16_t)doff);
    if (pn) memcpy(q->out+po,param,pn);if (dn) memcpy(q->out+doff,data,dn);return OK;
}
static int wildcard(const char *pattern,const char *name)
{
    const char *star=NULL,*retry=NULL;if (!strcmp(pattern,"*.*")) pattern="*";
    while (*name) {
        if (*pattern=='?' || (*pattern && ((*pattern|32)==(*name|32)))) { pattern++;name++; }
        else if (*pattern=='*') { star=pattern++;retry=name; }
        else if (star) { pattern=star+1;name=++retry; }
        else return 0;
    }
    while (*pattern=='*') pattern++;return !*pattern;
}
static uint32_t find(struct command *q,unsigned op,const uint8_t *p,size_t pn,size_t maxdata,int *length)
{
    struct ns_search *search=NULL;unsigned count,level,flags;
    if (op==1) {
        if (pn<13) return BAD;count=r16(p+2);flags=r16(p+4);level=r16(p+6);
        if (level!=0x104 && level!=0x103 && level!=0x101 && level!=0x102 && level!=1) return NOTSUP;
        for (int i=0;i<NS_SEARCHES;i++) if (!q->s->searches[i].id) { search=&q->s->searches[i];break; }
        if (!search) return NOSPACE;
        char name[NS_PATH],resolved[NS_PATH];size_t pos=(size_t)(p-q->packet)+12;
        if (string(q,&pos,name,sizeof(name),q->s->unicode)) return BAD;
        char *base=strrchr(name,'\\'),*slash=strrchr(name,'/');if (slash && (!base || slash>base)) base=slash;
        const char *pattern=base ? base+1 : name;
        if (strlen(pattern)>255) return BAD;
        char pat[256];strcpy(pat,pattern);if (base) *base=0;else name[0]=0;
        if (q->tree->share>=NS_SHARES || q->c->shares[q->tree->share].type!=NS_DISK) return DENIED;
        uint32_t e=resolve_path(q,&q->c->shares[q->tree->share],name,resolved,0,1);if (e) return e;
        DIR *dir=opendir(resolved);if (!dir) return error_status();
        *search=(struct ns_search){.id=serial(q->s),.tree=q->tid,.level=(uint16_t)level,.flags=(uint16_t)r16(p),.dir=dir};
        strcpy(search->path,resolved);strcpy(search->pattern,pat);
    } else {
        if (pn<12) return BAD;count=r16(p+2);level=r16(p+4);flags=r16(p+10);
        for (int i=0;i<NS_SEARCHES;i++) if (q->s->searches[i].id==r16(p) && q->s->searches[i].tree==q->tid) search=&q->s->searches[i];
        if (!search || search->level!=level) return BADFID;
    }
    uint8_t *data=q->s->scratch,param[10]={0};memset(data,0,NS_PACKET);size_t used=0,previous=0,last_name=0;unsigned n=0;int end=0;
    if (maxdata>NS_PACKET-256) maxdata=NS_PACKET-256;
    while (n<count) {
        char entry_name[256];
        if (search->pending[0]) { strcpy(entry_name,search->pending);search->pending[0]=0; }
        else { struct dirent *entry=readdir(search->dir);if (!entry) { end=1;break; }if (ciuki_walk_entry_view(entry)) continue;if (strlen(entry->d_name)>=sizeof(entry_name)) continue;strcpy(entry_name,entry->d_name); }
        if (!strcmp(entry_name,".") || !strcmp(entry_name,"..") || !wildcard(search->pattern,entry_name)) continue;
        char full[NS_PATH];if (snprintf(full,sizeof(full),"%s/%s",search->path,entry_name)>=(int)sizeof(full)) continue;
        struct stat st;if (lstat(full,&st) || (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode))) continue;
        if (S_ISDIR(st.st_mode) && !(search->flags&0x10)) continue;
        uint8_t name[768];size_t names=put_string(name,entry_name,q->s->unicode)-(q->s->unicode ? 2 : 1);
        size_t fixed=level==0x104 ? 94 : level==0x103 ? 12 : level==0x102 ? 68 : level==1 ? (flags&4 ? 27 : 23) : 64;
        size_t len=level==1 ? fixed+names+1 : (fixed+names+3)&~3u;
        if (used+len>maxdata) { strcpy(search->pending,entry_name);break; }
        uint8_t *d=data+used;
        if (level==1) {
            if (names>255) continue;
            uint8_t *info=d+(flags&4 ? 4 : 0);dos_time(info,st.st_ctime);dos_time(info+4,st.st_atime);dos_time(info+8,st.st_mtime);
            w32(info+12,(uint32_t)st.st_size);w32(info+16,(uint32_t)st.st_size);w16(info+20,(uint16_t)attrs(&st));info[22]=(uint8_t)names;
        } else {
            if (n) w32(data+previous,(uint32_t)(used-previous));w32(d+4,(uint32_t)n);
            if (level==0x103) w32(d+8,(uint32_t)names);
            else {
                w64(d+8,ft(st.st_ctime));w64(d+16,ft(st.st_atime));w64(d+24,ft(st.st_mtime));w64(d+32,ft(st.st_mtime));
                w64(d+40,(uint64_t)st.st_size);w64(d+48,(uint64_t)st.st_blocks*512);w32(d+56,attrs(&st));w32(d+60,(uint32_t)names);
            }
        }
        memcpy(d+fixed,name,names);last_name=used+fixed;previous=used;used+=len;n++;
    }
    if (!n && !end) return NOSPACE;
    if (op==1) { w16(param,search->id);w16(param+2,(uint16_t)n);w16(param+4,(uint16_t)end);w16(param+8,(uint16_t)last_name); }
    else { w16(param,(uint16_t)n);w16(param+2,(uint16_t)end);w16(param+6,(uint16_t)last_name); }
    if ((flags&1) || ((flags&2) && end)) { closedir(search->dir);search->id=0; }
    return trans_reply(q,param,op==1 ? 10 : 8,data,used,length);
}
static uint32_t transaction(struct command *q,unsigned cmd,int *length)
{
    if (q->words<14) return BAD;
    size_t pn=r16(q->p+18),po=r16(q->p+20),dn=r16(q->p+22),doff=r16(q->p+24),maxdata=r16(q->p+6);
    if (r16(q->p)!=pn || r16(q->p+2)!=dn || po>q->size || pn>q->size-po || doff>q->size || dn>q->size-doff ||
        (pn && po<q->boff) || (dn && doff<q->boff)) return BAD; /* dispatch receives a complete transaction */
    const uint8_t *p=q->packet+po,*data=q->packet+doff;
    if (cmd==0x32) {
        if (q->words!=15 || q->p[26]!=1) return BAD;
        unsigned op=r16(q->p+28);
        if (op==1 || op==2) return find(q,op,p,pn,maxdata,length);
        uint8_t small[256]={0},param[2]={0},*out=small;size_t bytes=0;
        if (op==3) { /* QUERY_FS_INFORMATION */
            if (pn<2 || q->tree->share>=NS_SHARES) return BAD;
            if (q->c->shares[q->tree->share].type!=NS_DISK) return DENIED;
            struct space v;if (space(q->c->shares[q->tree->share].path,&v)) return error_status();
            switch (r16(p)) {
            case 1:w32(out+4,v.cluster/512);w32(out+8,(uint32_t)v.total);w32(out+12,(uint32_t)v.free);w16(out+16,512);bytes=18;break;
            case 2:w32(out,0x4349554b);out[4]=5;memcpy(out+5,"Ciuki",5);bytes=10;break; /* l10n-ignore: SMB/RAP protocol data or stored defaults */
            case 0x103:w64(out,v.total);w64(out+8,v.free);w32(out+16,v.cluster/512);w32(out+20,512);bytes=24;break;
            case 0x102:w64(out,0);w32(out+8,0x4349554b);w32(out+12,12);memcpy(out+18,"C\0i\0u\0k\0i\0\0\0",12);bytes=30;break;
            case 0x105:w32(out,3);w32(out+4,255);w32(out+8,10);memcpy(out+12,"F\0A\0T\0\x33\0\x32\0",10);bytes=22;break;
            default:return NOTSUP;
            }
        } else if (op==5 || op==7) {
            if (pn<(op==5 ? 7u : 4u)) return BAD;
            struct stat st;char file[NS_PATH];unsigned level;
            if (op==5) { uint32_t e=path(q,po+6,file,0);if (e) return e;if (stat(file,&st)) return error_status();level=r16(p); }
            else { struct ns_handle *h=handle(q,r16(p));if (!h) return BADFID;if (fstat(h->fd,&st)) return error_status();level=r16(p+2); }
            if (level==1 || level==2) {
                struct ns_metadata m;if (op==7) strcpy(file,handle(q,r16(p))->path);if (ns_metadata_get(file,&m)) return error_status();
                dos_time(out,(time_t)m.created);dos_time(out+4,(time_t)m.accessed);dos_time(out+8,(time_t)m.modified);w32(out+12,(uint32_t)st.st_size);w32(out+16,(uint32_t)st.st_blocks*512);w16(out+20,(uint16_t)m.attributes);bytes=level==1 ? 22 : 26;
            } else if (level==0x101) {
                struct ns_metadata m;
                if (op==7) { struct ns_handle *h=handle(q,r16(p));strcpy(file,h->path); }
                if (ns_metadata_get(file,&m)) return error_status();
                w64(out,ft((time_t)m.created));w64(out+8,ft((time_t)m.accessed));w64(out+16,ft((time_t)m.modified));w64(out+24,ft((time_t)m.modified));w32(out+32,m.attributes);bytes=40;
            }
            else if (level==0x102) { out[20]=(uint8_t)(op==7 ? handle(q,r16(p))->delete_pending : is_delete_pending(q->s,file));w64(out,(uint64_t)st.st_blocks*512);w64(out+8,(uint64_t)st.st_size);w32(out+16,(uint32_t)st.st_nlink);out[21]=(uint8_t)S_ISDIR(st.st_mode);bytes=24; }
            /* fx-peerqual: SMB_QUERY_FILE_EA_INFO, _NAME_INFO and _ALL_INFO
             * (MS-CIFS 2.2.8.3.5, 2.2.8.3.6, 2.2.8.3.8), the NT LM 0.12 levels a
             * CAP_NT_SMBS client asks for: Samba's smbclient get/allinfo query
             * ALL_INFO after every open. No extended attributes are kept, so
             * EaSize is 0. The name is the share-relative path, as NT servers
             * return it, without a terminator. */
            else if (level==0x103) bytes=4;
            else if (level==0x104 || level==0x107) {
                struct ns_metadata m;if (op==7) strcpy(file,handle(q,r16(p))->path);if (ns_metadata_get(file,&m)) return error_status();
                out=q->s->scratch;memset(out,0,72);size_t at=0;
                if (level==0x107) {
                    w64(out,ft((time_t)m.created));w64(out+8,ft((time_t)m.accessed));w64(out+16,ft((time_t)m.modified));w64(out+24,ft((time_t)m.modified));w32(out+32,m.attributes);
                    w64(out+40,(uint64_t)st.st_blocks*512);w64(out+48,(uint64_t)st.st_size);w32(out+56,(uint32_t)st.st_nlink);
                    out[60]=(uint8_t)(op==7 ? handle(q,r16(p))->delete_pending : is_delete_pending(q->s,file));out[61]=(uint8_t)S_ISDIR(st.st_mode);at=68;
                }
                const char *root=q->c->shares[q->tree->share].path;size_t rn=strlen(root);
                const char *rest=rn>1 && !strncmp(file,root,rn) ? file+rn : file;char name[NS_PATH+2];
                snprintf(name,sizeof(name),"%s%s",*rest=='/' ? "" : "\\",rest);for (char *c=name;*c;c++) if (*c=='/') *c='\\';
                size_t n=put_string(out+at+4,name,q->s->unicode)-(q->s->unicode ? 2 : 1);w32(out+at,(uint32_t)n);bytes=at+4+n;
            }
            else return NOTSUP;
        } else if (op==6 || op==8) {
            if (pn<(op==6 ? 7u : 4u)) return BAD;if (!q->tree->write) return DENIED;
            struct ns_handle *h=NULL;char file[NS_PATH];unsigned level;
            if (op==6) { uint32_t e=path(q,po+6,file,0);if (e) return e;level=r16(p); }
            else { h=handle(q,r16(p));if (!h) return BADFID;strcpy(file,h->path);level=r16(p+2); }
            if (h && h->print) return DENIED;
            if (level==0x104 && op==8 && dn==8 && !r32(data+4)) {
                if (!data_write(h->access)) return DENIED;
                struct stat st;if (fstat(h->fd,&st)) return error_status();
                uint64_t old=(uint64_t)st.st_size,now=r32(data),start=old<now ? old : now;
                if (old!=now) {
                    if (ns_lock_conflict(q->s,h,start,old<now ? now-old : old-now,1)) return 0xc0000054u;
                    struct ns_metadata before;unsigned mask=h->suppress&NS_META_MODIFIED;
                    if (mask && ns_metadata_get(h->path,&before)) return error_status();
                    if (ftruncate(h->fd,(off_t)now)) return error_status();
                    if (mask && ns_metadata_set(h->path,mask,&before)) return error_status();
                }
            } else if (level==0x102 && op==8 && dn==1) {
                if (!(h->access&0x10000u) || share_root(q,file)) return DENIED;
                if (data[0]>1) return BAD;
                if (data[0]) {
                    for (unsigned peer=0;peer<=q->s->peer_count;peer++) {
                        struct ns_session *s=peer ? q->s->peers[peer-1] : q->s;if (!s || (peer && s==q->s)) continue;
                        for (unsigned i=0;i<NS_HANDLES;i++) if (s->handles[i].id && &s->handles[i]!=h && ns_equal(s->handles[i].path,file) && share_bits(s->handles[i].access) && !(s->handles[i].sharing&4)) return SHARING;
                    }
                    struct ns_metadata m;if (ns_metadata_get(file,&m)) return error_status();if (m.attributes&1) return DENIED;
                    if (h->directory) { DIR *d=opendir(file);if (!d) return error_status();struct dirent *e;int empty=1;while ((e=readdir(d))) if (strcmp(e->d_name,".") && strcmp(e->d_name,"..")) { empty=0;break; }closedir(d);if (!empty) return 0xc0000101u; }
                }
                delete_pending(q->s,file,data[0]);
            } else if (level==0x101 && dn==40) {
                if (h && !(h->access&0x100)) return DENIED;
                struct ns_metadata m={0};unsigned mask=0;int64_t *times[]={&m.created,&m.accessed,&m.modified};
                for (unsigned i=0;i<3;i++) { uint64_t t=r64(data+i*8);if (!t) continue;if (t==UINT64_MAX) {
                        if (!h) return BAD;
                        h->suppress|=(uint8_t)(1u<<i);continue;
                    }
                    if (t>INT64_MAX) return BAD;
                    if (h && (h->suppress&(1u<<i))) continue;
                    *times[i]=(int64_t)(t/10000000ull)-11644473600ll;mask|=1u<<i;
                }
                if (r32(data+32)) { m.attributes=r32(data+32);if (m.attributes&~0xb7u) return NOTSUP;mask|=NS_META_ATTRIBUTES; }
                if (mask && ns_metadata_set(file,mask,&m)) return error_status();
            } else return NOTSUP;
        } else return NOTSUP;
        if (bytes>maxdata) return NOSPACE;return trans_reply(q,param,2,out,bytes,length);
    }
    /* RAP over IPC$ \PIPE\LANMAN. Validate the full descriptor pair,
     * rather than treating arbitrary named pipe traffic as enumeration.
     * fx-peerqual: the transaction Name is Unicode (16-bit aligned) when the
     * request sets SMB_FLAGS2_UNICODE (MS-CIFS 2.2.4.33.1), as NT clients and
     * Samba's smbclient do against a server advertising CAP_UNICODE. */
    if (q->tree->share!=NS_SHARES || pn<6) return DENIED;
    size_t pos=q->boff;char pipe[64];if (string(q,&pos,pipe,sizeof(pipe),q->s->unicode) || !ns_equal(pipe,"\\PIPE\\LANMAN")) return NOTSUP;
    unsigned api=r16(p);const uint8_t *end=p+pn,*desc=p+2,*zero=memchr(desc,0,(size_t)(end-desc));if (!zero) return BAD;
    const uint8_t *desc2=zero+1;zero=memchr(desc2,0,(size_t)(end-desc2));if (!zero) return BAD;
    const uint8_t *args=zero+1;uint8_t print_result[8];size_t print_params=0,print_bytes=0;
    if (ns_rap_print(q->c,q->s,api,(const char *)desc,(const char *)desc2,args,(size_t)(end-args),data,dn,q->s->scratch,maxdata<NS_PACKET-256 ? maxdata : NS_PACKET-256,print_result,&print_params,&print_bytes)) return trans_reply(q,print_result,print_params,q->s->scratch,print_bytes,length);
    if ((size_t)(end-args)<4) return BAD;
    if (api==1 || api==13) {
        uint8_t result[6]={0};uint8_t *out=q->s->scratch;memset(out,0,1024);size_t used=0;
        const struct ns_share *share=NULL;
        if (api==1) { const uint8_t *end_name=memchr(args,0,(size_t)(end-args));if (!end_name || (size_t)(end-end_name)<5 || strcmp((const char *)desc,"zWrLh")) return BAD;
            int index=ns_share_find(q->c,(const char *)args);args=end_name+1;
            if (index<0 || !(q->c->shares[index].type ? q->c->printers : q->c->files)) { w16(result,2310);return trans_reply(q,result,6,NULL,0,length); }share=&q->c->shares[index];
        } else if (strcmp((const char *)desc,"WrLh")) return BAD;
        unsigned level=r16(args),receive=r16(args+2);if (maxdata>receive) maxdata=receive;
        if (api==1) {
            const char *format=level==0 ? "B13" : level==1 ? "B13BWz" : level==2 ? "B13BWzWWWzB9B" : "";
            if (!*format || strcmp((const char *)desc2,format)) return NOTSUP;
            used=level==0 ? 13 : level==1 ? 20 : 40;memcpy(out,share->name,strlen(share->name));
            if (level) { w16(out+14,share->type==NS_PRINTER ? 1 : 0);w32(out+16,(uint32_t)used);size_t n=strlen(share->comment)+1;memcpy(out+used,share->comment,n);used+=n; }
            if (level==2) { w16(out+22,4);w32(out+26,(uint32_t)used);size_t n=strlen(share->path)+1;memcpy(out+used,share->path,n);used+=n; } /* password stays empty */
        } else {
            if (level>1 || strcmp((const char *)desc2,level ? "B16BBDz" : "B16")) return NOTSUP;
            used=level ? 26 : 16;memcpy(out,q->c->computer,strlen(q->c->computer));
            if (level) { out[16]=4;out[17]=10;w32(out+18,3|(q->c->printers ? 0x200 : 0));w32(out+22,(uint32_t)used);size_t n=strlen(q->c->comment)+1;memcpy(out+used,q->c->comment,n);used+=n; }
        }
        w16(result+4,(uint16_t)used);if (used>maxdata) { w16(result,234);used=0; }return trans_reply(q,result,6,out,used,length);
    }
    unsigned level=r16(args),receive=r16(args+2);if (maxdata>receive) maxdata=receive;
    uint8_t *out=q->s->scratch,param[8]={0};memset(out,0,NS_PACKET);unsigned count=0,total=0;size_t fixed=0,used=0;
    if (api==0) {
        if (strcmp((const char *)desc,"WrLeh") || (level!=0 && level!=1) || strcmp((const char *)desc2,level ? "B13BWz" : "B13")) return NOTSUP;
        size_t record=level ? 20 : 13;
        for (int i=0;i<NS_SHARES;i++) { const struct ns_share *s=&q->c->shares[i];if (s->present && s->name[strlen(s->name)-1]!='$' && (s->type ? q->c->printers : q->c->files)) total++; }
        fixed=record*total;if (fixed>maxdata || fixed>NS_PACKET) { w16(param,234);w16(param+6,(uint16_t)total);return trans_reply(q,param,8,NULL,0,length); }used=fixed;
        for (int i=0;i<NS_SHARES;i++) {
            const struct ns_share *s=&q->c->shares[i];if (!s->present || s->name[strlen(s->name)-1]=='$' || !(s->type ? q->c->printers : q->c->files)) continue;
            if (level && used+strlen(s->comment)+1>maxdata) break;
            uint8_t *d=out+record*count;memcpy(d,s->name,strlen(s->name));
            if (level) { w16(d+14,s->type ? 1 : 0);w32(d+16,(uint32_t)used);size_t n=strlen(s->comment)+1;memcpy(out+used,s->comment,n);used+=n; }count++;
        }
    } else if (api==104) {
        if (strcmp((const char *)desc,"WrLehDz") || (level!=0 && level!=1) || strcmp((const char *)desc2,level ? "B16BBDz" : "B16") || (size_t)(end-args)<9) return NOTSUP;
        const char *domain=(const char *)args+8;if (!memchr(domain,0,(size_t)(end-(const uint8_t *)domain))) return BAD;
        const char *group=*domain ? domain : q->c->workgroup;
        uint32_t filter=r32(args+4);size_t record=level ? 26 : 16;
        const struct ns_peer *peers=(filter&0x80000000u) && filter!=0xffffffffu ? q->browser->groups : q->browser->peers;
        if (filter!=0xffffffffu) filter&=~0x40000000u;
        for (int i=0;i<NS_PEERS;i++) if (peers[i].name[0] && (peers[i].types&filter) && (peers==q->browser->groups || ns_equal(peers[i].group[0] ? peers[i].group : q->c->workgroup,group))) total++;
        fixed=record*total;if (fixed>maxdata || fixed>NS_PACKET) { w16(param,234);w16(param+6,(uint16_t)total);return trans_reply(q,param,8,NULL,0,length); }used=fixed;
        for (int i=0;i<NS_PEERS;i++) {
            const struct ns_peer *s=&peers[i];if (!s->name[0] || !(s->types&filter) || (peers!=q->browser->groups && !ns_equal(s->group[0] ? s->group : q->c->workgroup,group))) continue;
            size_t n=strlen(s->comment)+1;if (level && (used+n>maxdata || used+n>NS_PACKET)) break;
            uint8_t *d=out+record*count;memcpy(d,s->name,strlen(s->name));if (level) { d[16]=4;d[17]=10;w32(d+18,s->types);w32(d+22,(uint32_t)used);memcpy(out+used,s->comment,n);used+=n; }count++;
        }
    } else return NOTSUP;
    w16(param,count<total ? 234 : 0);w16(param+4,(uint16_t)count);w16(param+6,(uint16_t)total);return trans_reply(q,param,8,out,used,length);
}
static uint32_t command(struct command *q,unsigned cmd,int *length)
{
    if (q->off>q->cap-2048) return NOSPACE;
    uint8_t *o=q->out+q->off+1;const uint8_t *p=q->p;size_t pos=q->boff;*length=0;
    if (cmd==0x72) {
        if (q->words || q->s->negotiated) return BAD;unsigned dialect=0,selected=65535,legacy=65535;
        while (pos<q->boff+q->bytes) { if (q->packet[pos++]!=2) return BAD;char name[64];if (string(q,&pos,name,sizeof(name),0)) return BAD;if (!strcmp(name,"NT LM 0.12")) selected=dialect;else if (!strcmp(name,"LANMAN2.1") || !strcmp(name,"LM1.2X002")) legacy=dialect;dialect++; }
        if (selected==65535 && legacy!=65535) {
            q->s->unicode=0;q->s->negotiated=2;w16(q->out+10,0);
            size_t domain=strlen(q->c->workgroup)+1;*length=block(q,13,8+domain);w16(o,(uint16_t)legacy);w16(o+2,2);w16(o+4,NS_PACKET);w16(o+6,1);w16(o+8,1);w32(o+12,0x4349554b);uint8_t dos[4]={0};dos_time(dos,time(NULL));memcpy(o+16,dos+2,2);memcpy(o+18,dos,2);w16(o+20,(uint16_t)zone(time(NULL)));w16(o+22,8);memcpy(o+28,q->s->challenge,8);put_string(o+36,q->c->workgroup,0);return OK;
        }
        if (selected==65535) { *length=block(q,1,0);w16(o,65535);return OK; }
        size_t domain=(strlen(q->c->workgroup)+1)*(q->s->unicode ? 2u : 1u);
        *length=block(q,17,8+domain);w16(o,(uint16_t)selected);o[2]=2;w16(o+3,1);w16(o+5,1);w32(o+7,NS_PACKET);w32(o+11,0);w32(o+15,0x4349554b);
        w32(o+19,0x00000254); /* Unicode, NT SMBs/status/find; no raw, large IO or signing */
        w64(o+23,ft(time(NULL)));w16(o+31,(uint16_t)zone(time(NULL)));o[33]=8;memcpy(o+36,q->s->challenge,8);put_string(o+44,q->c->workgroup,q->s->unicode);q->s->negotiated=1;return OK;
    }
    if (!q->s->negotiated) return BAD;
    if (cmd==0x73) {
        if (q->words!=(q->s->negotiated==2 ? 10u : 13u)) return BAD;
        if ((size_t)r16(p+14)+(q->s->negotiated==2 ? 0 : r16(p+16))>q->bytes) return BAD;
        if (q->s->logged) return NOSESSION;
        q->s->logged=1;q->s->uid=serial(q->s);w16(q->out+28,q->s->uid);
        size_t factor=q->s->unicode ? 2u : 1u,pad=q->s->unicode ? (q->off+9)&1u : 0u;
        *length=block(q,3,pad+(16+strlen(q->c->workgroup)+1)*factor);o[0]=255;w16(o+4,0);
        size_t at=8+pad;at+=put_string(o+at,"CiukiOS",q->s->unicode);at+=put_string(o+at,"CiukiOS",q->s->unicode);put_string(o+at,q->c->workgroup,q->s->unicode);return OK;
    }
    if (!q->s->logged || q->uid!=q->s->uid) return NOSESSION;
    if (cmd==0x74) { ns_session_close(q->s);*length=block(q,2,0);o[0]=255;return OK; }
    if (cmd==0x2b) { if (q->words!=1 || q->bytes>1024) return BAD;*length=block(q,1,q->bytes);w16(o,1);memcpy(o+4,q->b,q->bytes);return OK; }
    if (cmd==0x75) {
        if (q->words!=4 || r16(p+6)>q->bytes) return BAD;
        size_t password=r16(p+6);pos+=password;char unc[NS_PATH];if (string(q,&pos,unc,sizeof(unc),q->s->unicode)) return BAD;
        /* MS-CIFS 2.2.4.55.1: Service is OEM even in a Unicode request. */
        char requested[8];if (string(q,&pos,requested,sizeof(requested),0)) return BAD;
        if (unc[0]!='\\' || unc[1]!='\\') return BADTREE;char *name=strchr(unc+2,'\\');if (!name || !name[1]) return BADTREE;*name++=0;
        if (!ns_equal(unc+2,q->c->computer) && !strchr(unc+2,'.')) return BADTREE;
        int share=ns_equal(name,"IPC$") ? NS_SHARES : ns_share_find(q->c,name),write=0;
        if (share<0) return BADTREE;
        /* MS-CIFS 3.3.5.45: "A:" disk, "LPT1:" printer, "IPC" named pipe and
         * "?????" any; a mismatch fails with STATUS_BAD_DEVICE_TYPE. */
        if (!ns_equal(requested,"?????") && !ns_equal(requested,share==NS_SHARES ? "IPC" : q->c->shares[share].type ? "LPT1:" : "A:")) return BAD_DEVICE;
        if (share<NS_SHARES) {
            const struct ns_share *s=&q->c->shares[share];if (!(s->type ? q->c->printers : q->c->files)) return DENIED;
            if (s->access==NS_READ) {
                if (s->read_set && !ns_password(s->read_hash,q->s->challenge,q->b,password)) return DENIED;
            } else if (s->access==NS_FULL) {
                if (s->full_set && !ns_password(s->full_hash,q->s->challenge,q->b,password)) return DENIED;write=1;
            } else if (s->full_set && ns_password(s->full_hash,q->s->challenge,q->b,password)) write=1;
            else if (!(s->read_set && ns_password(s->read_hash,q->s->challenge,q->b,password))) return DENIED;
        }
        struct ns_tree *t=NULL;for (int i=0;i<NS_TREES;i++) if (!q->s->trees[i].id) { t=&q->s->trees[i];break; }if (!t) return NOSPACE;
        *t=(struct ns_tree){.id=serial(q->s),.share=(uint8_t)share,.write=(uint8_t)write};w16(q->out+24,t->id);
        const char *service=share==NS_SHARES ? "IPC" : q->c->shares[share].type ? "LPT1:" : "A:";
        size_t sn=strlen(service)+1,at=q->off+9+sn;if (q->s->unicode && (at&1)) at++;
        size_t data=at-(q->off+9)+6*(q->s->unicode ? 2u : 1u);
        *length=block(q,3,data);o[0]=255;w16(o+4,1);memcpy(o+8,service,sn);put_string(q->out+at,"FAT32",q->s->unicode);return OK;
    }
    for (int i=0;i<NS_TREES;i++) if (q->s->trees[i].id==q->tid) q->tree=&q->s->trees[i];
    if (!q->tree) return BADTREE;
    if (cmd==0x71) {
        for (int i=0;i<NS_HANDLES;i++) if (q->s->handles[i].id && q->s->handles[i].tree==q->tid) handle_close(q->s,&q->s->handles[i]);
        for (int i=0;i<NS_SEARCHES;i++) if (q->s->searches[i].id && q->s->searches[i].tree==q->tid) { closedir(q->s->searches[i].dir);q->s->searches[i].id=0; }
        q->tree->id=0;*length=block(q,0,0);return OK;
    }
    if (cmd==0x25 || cmd==0x32) return transaction(q,cmd,length);
    if (cmd==0x24 || cmd==0x0c || cmd==0x0d) {
        if (q->words!=(cmd==0x24 ? 8u : 5u)) return BAD;
        struct ns_handle *h=handle(q,r16(p+(cmd==0x24 ? 4 : 0)));if (!h || h->directory || h->print) return BADFID;
        unsigned un=cmd==0x24 ? r16(p+12) : cmd==0x0d,ln=cmd==0x24 ? r16(p+14) : cmd==0x0c;
        unsigned flags=cmd==0x24 ? p[6] : 0,unit=flags&16 ? 20 : 10;
        if ((flags&~0x13u) || un+ln>NS_LOCKS || (cmd==0x24 && (size_t)(un+ln)*unit!=q->bytes)) return BAD;
        if (!un && !ln) { *length=-2;return OK; }
        struct ns_lock *r=calloc(un+ln,sizeof(*r));if (!r) return NOSPACE;
        for (unsigned i=0;i<un+ln;i++) {
            const uint8_t *d=q->b+i*unit;r[i].shared=(uint8_t)!!(flags&1);
            r[i].pid=cmd==0x24 ? r16(d)|(uint32_t)r16(q->packet+12)<<16 : r16(q->packet+26)|(uint32_t)r16(q->packet+12)<<16;
            r[i].offset=cmd!=0x24 ? r32(p+6) : unit==10 ? r32(d+2) : (uint64_t)r32(d+4)<<32|r32(d+8);
            r[i].length=cmd!=0x24 ? r32(p+2) : unit==10 ? r32(d+6) : (uint64_t)r32(d+12)<<32|r32(d+16);
        }
        uint32_t e=ns_lock_apply(q->s,h,r,un,ln);free(r);
        if (e==0xc0000055u && cmd==0x24 && r32(p+8)) {
            struct timespec t={0};clock_gettime(CLOCK_MONOTONIC,&t);uint64_t now=(uint64_t)t.tv_sec*1000+(unsigned long)t.tv_nsec/1000000;
            if (!q->s->lock_deadline) q->s->lock_deadline=now+(r32(p+8)==UINT32_MAX ? 120000u : r32(p+8));
            if (now<q->s->lock_deadline) return 0xffffffffu;
        }
        q->s->lock_deadline=0;if (e) return e;*length=block(q,cmd==0x24 ? 2 : 0,0);if (cmd==0x24) o[0]=255;return OK;
    }
    if (cmd==0x34) {
        if (q->words!=1) return BAD;
        for (int i=0;i<NS_SEARCHES;i++) if (q->s->searches[i].id==r16(p) && q->s->searches[i].tree==q->tid) { closedir(q->s->searches[i].dir);q->s->searches[i].id=0;*length=block(q,0,0);return OK; }return BADFID;
    }
    if (cmd==2 || cmd==3 || cmd==0x0f) {
        if (q->words!=(cmd==2 ? 2u : 3u) || q->bytes<2 || q->b[0]!=4) return BAD;
        char file[NS_PATH];uint32_t e=path(q,pos+1,file,0);if (e) return e;
        unsigned mode=cmd==2 ? r16(p) : 0x42;uint32_t access,sharing;
        if (legacy_access(file,mode,&access,&sharing)) return BAD;
        struct ns_handle *h;unsigned action;e=create(q,file,access,sharing,cmd==2 ? 1 : cmd==3 ? 5 : 2,0x40,&h,&action);if (e) return e;
        struct ns_metadata m;struct stat st;if (fstat(h->fd,&st) || ns_metadata_get(file,&m)) { handle_close(q->s,h);return error_status(); }
        if (cmd!=2) { m.attributes=r16(p);if (ns_metadata_set(file,NS_META_ATTRIBUTES,&m)) { handle_close(q->s,h);return error_status(); } }
        *length=block(q,cmd==2 ? 7 : 1,0);w16(o,h->id);
        if (cmd==2) { w16(o+2,(uint16_t)m.attributes);w32(o+4,(uint32_t)m.modified);w32(o+8,(uint32_t)st.st_size);w16(o+12,mode&7); }return OK;
    }
    if (cmd==0x0a || cmd==0x0b || cmd==0x12 || cmd==0x22 || cmd==0x23) {
        unsigned wc=cmd==0x0a || cmd==0x0b ? 5 : cmd==0x12 ? 4 : cmd==0x22 ? 7 : 1;
        if (q->words!=wc) return BAD;struct ns_handle *h=handle(q,r16(p));if (!h || h->print || h->directory) return BADFID;
        if (cmd==0x12) { if (r16(p+2)>2) return BAD;off_t n=lseek(h->fd,(int32_t)r32(p+4),(int)r16(p+2));if (n<0) return error_status();*length=block(q,2,0);w32(o,(uint32_t)n);return OK; }
        if (cmd==0x22 || cmd==0x23) {
            struct ns_metadata m;if (ns_metadata_get(h->path,&m)) return error_status();
            if (cmd==0x23) { struct stat st;if (fstat(h->fd,&st)) return error_status();*length=block(q,11,0);dos_time(o,(time_t)m.created);dos_time(o+4,(time_t)m.accessed);dos_time(o+8,(time_t)m.modified);w32(o+12,(uint32_t)st.st_size);w32(o+16,(uint32_t)st.st_blocks*512);w16(o+20,(uint16_t)m.attributes);return OK; }
            if (!q->tree->write || !(h->access&0x100)) return DENIED;
            unsigned mask=0;int64_t *times[]={&m.created,&m.accessed,&m.modified};
            for (unsigned i=0;i<3;i++) if (r16(p+2+4*i) && r16(p+4+4*i) && !(h->suppress&(1u<<i))) {
                unsigned date=r16(p+2+4*i),time=r16(p+4+4*i);struct tm tm={.tm_year=(int)(date>>9)+80,.tm_mon=(int)((date>>5)&15)-1,.tm_mday=(int)(date&31),.tm_hour=(int)(time>>11),.tm_min=(int)((time>>5)&63),.tm_sec=(int)(time&31)*2};
                if (tm.tm_mon<0 || tm.tm_mon>11 || !tm.tm_mday || tm.tm_hour>23 || tm.tm_min>59 || tm.tm_sec>59) return BAD;
                tm.tm_isdst=-1;*times[i]=mktime(&tm);mask|=1u<<i;
            }
            if (mask && ns_metadata_set(h->path,mask,&m)) return error_status();*length=block(q,0,0);return OK;
        }
        uint32_t offset=r32(p+4);size_t n=r16(p+2);
        struct ns_metadata before;unsigned mask=h->suppress&(cmd==0x0a ? NS_META_ACCESSED : NS_META_MODIFIED);
        if (cmd==0x0a) {
            if (!(h->access&1)) return DENIED;if (n>q->cap-q->off-48) n=q->cap-q->off-48;
            if (ns_lock_conflict(q->s,h,offset,n,0)) return 0xc0000054u;if (lseek(h->fd,offset,SEEK_SET)<0) return error_status();
            if (!n) mask=0;if (mask && ns_metadata_get(h->path,&before)) return error_status();
            *length=block(q,5,n+3);ssize_t got=n ? read(h->fd,q->out+q->off+16,n) : 0;if (got<0) return error_status();w16(o,(uint16_t)got);q->out[q->off+13]=1;w16(q->out+q->off+14,(uint16_t)got);w16(q->out+q->off+11,(uint16_t)(got+3));*length=(int)got+16;
        } else {
            if (!q->tree->write || !(h->access&(2|4))) return DENIED;
            if (q->bytes<3 || q->b[0]!=1 || r16(q->b+1)!=n || n!=q->bytes-3) return BAD;
            if (!n && !data_write(h->access)) return DENIED;
            if (append_only(h->access)) {
                off_t end=lseek(h->fd,0,SEEK_END);if (end<0) return error_status();
                if ((uint64_t)end>UINT32_MAX) return NOTSUP;offset=(uint32_t)end;
            }
            if (ns_lock_conflict(q->s,h,offset,n,1)) return 0xc0000054u;
            if (lseek(h->fd,offset,SEEK_SET)<0) return error_status();ssize_t put;
            int truncate=0;if (!n) { struct stat st;if (fstat(h->fd,&st)) return error_status();truncate=(uint64_t)st.st_size!=offset;if (!truncate) mask=0; }
            if (mask && ns_metadata_get(h->path,&before)) return error_status();
            if (!n) { if (truncate && ftruncate(h->fd,offset)) return error_status();put=0; }else { put=write(h->fd,q->b+3,n);if (put<0) return error_status(); }
            *length=block(q,1,0);w16(o,(uint16_t)put);
        }
        if (mask && ns_metadata_set(h->path,mask,&before)) return error_status();return OK;
    }
    if (cmd==0x80) {
        if (q->words || q->tree->share>=NS_SHARES || q->c->shares[q->tree->share].type!=NS_DISK) return BAD;
        struct space v;if (space(q->c->shares[q->tree->share].path,&v)) return error_status();
        while (v.total>65535 && v.cluster<0x1000000u) { v.cluster*=2;v.total/=2;v.free/=2; }
        *length=block(q,5,0);w16(o,(uint16_t)v.total);w16(o+2,(uint16_t)(v.cluster/512));w16(o+4,512);w16(o+6,(uint16_t)v.free);return OK;
    }
    if (cmd==0xa2 || cmd==0x2d) {
        if (q->words!=(cmd==0xa2 ? 24u : 15u)) return BAD;
        char name[NS_PATH];int printer=q->tree->share<NS_SHARES && q->c->shares[q->tree->share].type==NS_PRINTER;
        uint32_t root=cmd==0xa2 ? r32(p+11) : 0;
        if (printer && root) return BADFID;
        uint32_t e=printer ? OK : cmd==0xa2 ? relative_path(q,pos,root,name) : path(q,pos,name,0);if (e) return e;
        uint32_t access,sharing;unsigned disposition,options=0;
        if (cmd==0xa2) { access=r32(p+15);sharing=r32(p+31);disposition=r32(p+35);options=r32(p+39); }
        else {
            unsigned mode=r16(p+6),function=r16(p+16);
            if (legacy_access(printer ? "" : name,mode,&access,&sharing)) return BAD;
            if ((function&~0x13u) || (function&3)>2 || !function) return BAD;
            disposition=(function&3)==2 ? (function&0x10 ? 5 : 4) : (function&3)==1 ? (function&0x10 ? 3 : 1) : 2;
        }
        if (printer && (disposition>5 || (options&(1u|0x1000u|0x00200000u)))) return NOTSUP;
        struct ns_handle *h;unsigned action=2;e=printer ? print_open(q,access,&h) : create(q,name,access,sharing,disposition,options,&h,&action);if (e) return e;
        struct stat st;if (fstat(h->fd,&st)) { handle_close(q->s,h);return error_status(); }
        *length=block(q,cmd==0xa2 ? 34 : 15,0);o[0]=255;
        if (cmd==0xa2) { w16(o+5,h->id);w32(o+7,action);for (int i=0;i<4;i++) w64(o+11+i*8,ft(i==1 ? st.st_atime : st.st_mtime));w32(o+43,attrs(&st));w64(o+47,(uint64_t)st.st_blocks*512);w64(o+55,(uint64_t)st.st_size);o[67]=h->directory; }
        else { w16(o+4,h->id);w16(o+6,(uint16_t)attrs(&st));w32(o+8,(uint32_t)st.st_mtime);w32(o+12,(uint32_t)st.st_size);w16(o+16,(uint16_t)(access&0x40000000u ? 2 : 0));w16(o+22,(uint16_t)action); }
        return OK;
    }
    if (cmd==0x2e || cmd==0x2f || cmd==4 || cmd==5 || cmd==0xc1 || cmd==0xc2) {
        unsigned min=cmd==0x2e ? 10 : cmd==0x2f ? 12 : cmd==4 ? 3 : 1;
        if (q->words<min || (cmd==0x2e && q->words!=10 && q->words!=12) || (cmd==0x2f && q->words!=12 && q->words!=14)) return BAD;
        unsigned id=r16(p+(cmd==0x2e || cmd==0x2f ? 4 : 0));struct ns_handle *h=handle(q,id);if (!h) return BADFID;
        if (cmd==0xc1 && !h->print) return BADFID;
        if (cmd==4 || cmd==0xc2) {
            if (cmd==0xc2 && !h->print) return BADFID;
            /* Submit only an explicitly closed print job; connection
             * teardown cancels. fx-sessionr2: no durable commit on close
             * (handle_close); close()'s own error is still returned. */
            /* MS-CIFS 3.3.5.7: a read-only close still succeeds, but its
             * LastTimeModified cannot change file metadata. */
            if (!h->print && cmd==4 && q->tree->write && (data_write(h->access) || (h->access&4)) && r32(p+2) && r32(p+2)!=UINT32_MAX && !(h->suppress&NS_META_MODIFIED)) {
                struct ns_metadata m={.modified=r32(p+2)};if (ns_metadata_set(h->path,NS_META_MODIFIED,&m)) return error_status();
            }
            if (h->print && (h->access&(2|4)) && cp_submit_file(NULL,h->printer,h->title,h->path,NULL,NULL)<0) return error_status();
            if (handle_close(q->s,h)) return error_status();*length=block(q,0,0);return OK;
        }
        if (cmd==5) { if (fsync(h->fd)) return error_status();*length=block(q,0,0);return OK; }
        if (h->directory) return DENIED;
        if (cmd==0x2e) {
            if (h->print || !(h->access&1)) return DENIED;
            if (q->words==12 && r32(p+20)) return NOTSUP;
            size_t n=r16(p+10),offset=q->off+28;if (n>q->cap-offset) n=q->cap-offset;
            if (ns_lock_conflict(q->s,h,r32(p+6),n,0)) return 0xc0000054u;
            if (lseek(h->fd,(off_t)r32(p+6),SEEK_SET)<0) return error_status();
            struct ns_metadata before;unsigned mask=n ? h->suppress&NS_META_ACCESSED : 0;
            if (mask && ns_metadata_get(h->path,&before)) return error_status();
            *length=block(q,12,n+1);ssize_t got=n ? read(h->fd,q->out+offset,n) : 0;if (got<0) return error_status();
            if (mask && ns_metadata_set(h->path,mask,&before)) return error_status();
            w16(q->out+q->off+25,(uint16_t)(got+1));*length=(int)(28+got);o[0]=255;w16(o+10,(uint16_t)got);w16(o+12,(uint16_t)offset);return OK;
        }
        if (!q->tree->write || !(h->access&(2|4))) return DENIED;
        size_t n,offset;uint32_t where;
        if (cmd==0xc1) { if (q->bytes<3 || q->b[0]!=1 || r16(q->b+1)!=q->bytes-3) return BAD;n=r16(q->b+1);offset=q->boff+3;where=0; }
        else { if ((q->words==14 && r32(p+24)) || r16(p+18)) return NOTSUP;n=r16(p+20);offset=r16(p+22);where=r32(p+6); }
        if (offset<q->boff || offset>q->size || n>q->size-offset) return BAD;
        /* Unlike Core WRITE, a zero-byte AndX write never truncates or
         * touches an IO range. Authorization and packet validation still apply. */
        if (!n && cmd==0x2f) { *length=block(q,6,0);o[0]=255;return OK; }
        if (lseek(h->fd,cmd==0xc1 ? 0 : (off_t)where,cmd==0xc1 ? SEEK_END : SEEK_SET)<0) return error_status();
        if (append_only(h->access) && lseek(h->fd,0,SEEK_END)<0) return error_status();
        if (h->print) { off_t end=lseek(h->fd,0,SEEK_CUR);if (end<0 || (uint64_t)end+n>CP_MAX_BYTES) return NOSPACE; }
        off_t at=lseek(h->fd,0,SEEK_CUR);if (at<0) return error_status();
        if (!h->print && ns_lock_conflict(q->s,h,(uint64_t)at,n,1)) return 0xc0000054u;
        struct ns_metadata before;unsigned mask=n ? h->suppress&NS_META_MODIFIED : 0;
        if (mask && ns_metadata_get(h->path,&before)) return error_status();
        ssize_t put=write(h->fd,q->packet+offset,n);if (put<0) return error_status();
        if (mask && ns_metadata_set(h->path,mask,&before)) return error_status();
        *length=block(q,cmd==0xc1 ? 0 : 6,0);if (cmd!=0xc1) { o[0]=255;w16(o+4,(uint16_t)put); }return OK;
    }
    if (cmd==0xc0) {
        if (q->words!=2 || q->tree->share>=NS_SHARES || q->c->shares[q->tree->share].type!=NS_PRINTER || !q->tree->write) return DENIED;
        struct ns_handle *h;uint32_t e=print_open(q,2,&h);if (e) return e;
        *length=block(q,1,0);w16(o,h->id);return OK;
    }
    if (cmd==0 || cmd==1 || cmd==6 || cmd==7 || cmd==8 || cmd==9 || cmd==0x10) {
        if (q->tree->share>=NS_SHARES || q->c->shares[q->tree->share].type!=NS_DISK) return DENIED;
        if (cmd!=8 && cmd!=0x10 && !q->tree->write) return DENIED;
        if (q->bytes<2 || q->b[0]!=4) return BAD;pos++;
        char file[NS_PATH];uint32_t e=path(q,pos,file,0);if (e) return e;
        if ((cmd==1 || cmd==6 || cmd==7) && share_root(q,file)) return DENIED;
        if ((cmd==1 || cmd==6 || cmd==7) && opened(q,file)) return SHARING;
        int result=0;struct stat st;
        switch (cmd) {
        case 0:result=mkdir(file,0777);break;
        case 1:result=rmdir(file);break;
        case 6:{ struct ns_metadata m;if (ns_metadata_get(file,&m)) return error_status();if (m.attributes&1) return DENIED;result=unlink(file);break; }
        case 7:{ char source[NS_PATH],target[NS_PATH];if (string(q,&pos,source,sizeof(source),q->s->unicode) || pos>=q->size || q->packet[pos++]!=4) return BAD;e=path(q,pos,target,0);if (e) return e;
            if (!stat(target,&st)) return EXISTS;if (errno!=ENOENT) return error_status();result=rename(file,target);break; }
        case 9:{ if (q->words!=8) return BAD;struct ns_metadata m={.attributes=r16(p),.modified=r32(p+2)};unsigned mask=NS_META_ATTRIBUTES|(r32(p+2) && r32(p+2)!=UINT32_MAX ? NS_META_MODIFIED : 0);result=ns_metadata_set(file,mask,&m);break; }
        case 8:if (stat(file,&st)) return error_status();*length=block(q,10,0);w16(o,(uint16_t)attrs(&st));w32(o+2,(uint32_t)st.st_mtime);w32(o+6,(uint32_t)st.st_size);return OK;
        default:result=stat(file,&st);if (!result && !S_ISDIR(st.st_mode)) { errno=ENOTDIR;result=-1; }break;
        }
        if (result) return error_status();*length=block(q,0,0);return OK;
    }
    return NOTSUP;
}
static int andx(unsigned cmd) { return cmd==0x24 || cmd==0x73 || cmd==0x74 || cmd==0x75 || cmd==0xa2 || cmd==0x2d || cmd==0x2e || cmd==0x2f; }
static int dispatch_full(const struct ns_config *c,struct ns_browser *browser,struct ns_session *s,const uint8_t *packet,size_t size,uint8_t *out,size_t cap)
{
    if (size<35 || size>NS_PACKET || cap<NS_PACKET || memcmp(packet,"\xffSMB",4) || packet[9]&0x80) return -1;
    /* Validate every AndX range before executing any side effects. */
    unsigned cmd=packet[4],code=cmd;size_t at=32;unsigned chains=0;
    for (;;) {
        if (at>=size || ++chains>8) return -1;size_t words=packet[at],end=at+1+2*words;
        if (end+2>size || r16(packet+end)>size-end-2) return -1;
        if (!andx(code) || packet[at+1]==255) break;
        if (words<2) return -1;code=packet[at+1];size_t next=r16(packet+at+3);
        if (next<end+2+r16(packet+end) || next>=size || code==0x24) return -1;at=next;
    }
    memcpy(out,packet,32);out[9]|=0x80;w16(out+10,(uint16_t)((r16(packet+10)&0x8001)|0x4000));memset(out+14,0,10);w32(out+5,0);
    s->unicode=s->negotiated!=2 && !!(r16(packet+10)&0x8000);size_t written=32;at=32;code=cmd;int previous=-1;
    for (unsigned step=0;step<chains;step++) {
        size_t words=packet[at],boff=at+3+words*2;int length=0;
        struct command q={.c=c,.browser=browser,.s=s,.packet=packet,.p=packet+at+1,.b=packet+boff,.size=size,.words=words,.bytes=r16(packet+boff-2),.boff=boff,.out=out,.off=written,.cap=cap,.tid=r16(out+24),.uid=step ? s->uid : r16(packet+28)};
        uint32_t e=command(&q,code,&length);
        if (e==0xffffffffu) return -2;
        if (length==-2 && !e) return 0;
        if (e || length<0) { w32(out+5,e ? e : NOSPACE);
            if (s->negotiated==2) {
                unsigned code=e==NOFILE ? 2 : e==DENIED || e==0xc0000061u || e==0xc0000121u ? 5 : e==BADFID ? 6 : e==NOFILES ? 18 : e==SHARING ? 32 : e==0xc0000054u || e==0xc0000055u ? 33 : e==NOSPACE ? 39 : e==EXISTS ? 80 : e==NOTSUP ? 50 : e==0xc000007eu ? 158 : 87;
                w16(out+10,0);out[5]=1;out[6]=0;w16(out+7,(uint16_t)code);
                if (e==BAD_DEVICE) { out[5]=2;w16(out+7,7); } /* ERRSRV/ERRinvdevice */
            }
            out[32]=0;w16(out+33,0);return 35; }
        if (previous>=0) { out[previous]=(uint8_t)code;w16(out+previous+2,(uint16_t)written); }
        previous=andx(code) ? (int)written+1 : -1;written+=(size_t)length;
        if (!andx(code) || packet[at+1]==255) break;
        size_t next=r16(packet+at+3);code=packet[at+1];at=next;
    }
    return (int)written;
}

/* One outstanding transaction per connection (MaxMpxCount=1). Untrusted
 * displacements never address the original transport buffer after receipt. */
static void transaction_clear(struct ns_session *s)
{ free(s->transaction.packet);free(s->transaction.seen);memset(&s->transaction,0,sizeof(s->transaction)); }
static int transaction_error(struct ns_session *s,const uint8_t *p,uint8_t *out,uint32_t status)
{
    transaction_clear(s);memcpy(out,p,32);out[9]|=0x80;w16(out+10,(uint16_t)(r16(p+10)|0x4000));w32(out+5,status);memset(out+32,0,3);return 35;
}
int ns_dispatch(const struct ns_config *c,struct ns_browser *browser,struct ns_session *s,const uint8_t *p,size_t n,uint8_t *out,size_t cap)
{
    if (n<35 || n>NS_PACKET || cap<NS_PACKET || memcmp(p,"\xffSMB",4) || p[9]&0x80) return -1;
    unsigned cmd=p[4];int secondary=cmd==0x26 || cmd==0x33;
    if (cmd!=0x25 && cmd!=0x32 && !secondary) return dispatch_full(c,browser,s,p,n,out,cap);
    size_t words=p[32],boff=35+words*2;
    if (boff>n || r16(p+boff-2)!=n-boff || words<(secondary ? 8u : 14u)) return transaction_error(s,p,out,BAD);
    const uint8_t *w=p+33;size_t pn=r16(w),dn=r16(w+2),pc=r16(w+(secondary ? 4 : 18)),po=r16(w+(secondary ? 6 : 20));
    size_t dc=r16(w+(secondary ? 10 : 22)),dof=r16(w+(secondary ? 12 : 24)),pd=secondary ? r16(w+8) : 0,dd=secondary ? r16(w+14) : 0;
    if ((secondary && words!=(cmd==0x33 ? 9u : 8u)) || pc>pn || dc>dn || pd>pn-pc || dd>dn-dc ||
        (pc && (po<boff || po>n || pc>n-po)) || (dc && (dof<boff || dof>n || dc>n-dof))) return transaction_error(s,p,out,BAD);
    if (!secondary && pn==pc && dn==dc && !s->transaction.packet) return dispatch_full(c,browser,s,p,n,out,cap);
    struct ns_transaction *t=&s->transaction;
    if (!secondary) {
        if (t->packet || !s->logged || r16(p+28)!=s->uid || words!=(cmd==0x32 ? 15u : 14u)) return transaction_error(s,p,out,BAD);
        size_t prefix=boff;
        if (cmd==0x25) { const uint8_t *end=memchr(p+boff,0,n-boff);if (!end) return transaction_error(s,p,out,BAD);prefix=(size_t)(end-p)+1; }
        prefix=(prefix+3)&~3u;
        if (prefix+pn+dn>NS_PACKET || (!pc && !dc)) return transaction_error(s,p,out,NOSPACE);
        t->packet=calloc(1,NS_PACKET);t->seen=calloc(pn+dn,1);
        if (!t->packet || !t->seen) return transaction_error(s,p,out,NOSPACE);
        memcpy(t->packet,p,boff);if (cmd==0x25) memcpy(t->packet+boff,p+boff,prefix< n ? prefix-boff : n-boff);
        t->prefix=prefix;t->pn=pn;t->dn=dn;t->uid=r16(p+28);t->tid=r16(p+24);t->mid=r16(p+30);t->pid=r16(p+26)|(uint32_t)r16(p+12)<<16;t->cmd=cmd;
        uint8_t *w=t->packet+33;w16(w+18,(uint16_t)pn);w16(w+20,(uint16_t)prefix);w16(w+22,(uint16_t)dn);w16(w+24,(uint16_t)(prefix+pn));w16(t->packet+boff-2,(uint16_t)(prefix+pn+dn-boff));
    } else if (!t->packet || cmd!=(t->cmd==0x32 ? 0x33u : 0x26u) || t->pn!=pn || t->dn!=dn || t->uid!=r16(p+28) ||
               t->tid!=r16(p+24) || t->mid!=r16(p+30) || t->pid!=(r16(p+26)|(uint32_t)r16(p+12)<<16) ||
               ((r16(t->packet+10)^r16(p+10))&0x8000) || (!pc && !dc)) return transaction_error(s,p,out,BAD);
    for (size_t i=0;i<pc;i++) if (t->seen[pd+i]) return transaction_error(s,p,out,BAD);
    for (size_t i=0;i<dc;i++) if (t->seen[pn+dd+i]) return transaction_error(s,p,out,BAD);
    if (pc) { memcpy(t->packet+t->prefix+pd,p+po,pc);memset(t->seen+pd,1,pc); }
    if (dc) { memcpy(t->packet+t->prefix+pn+dd,p+dof,dc);memset(t->seen+pn+dd,1,dc); }
    t->got+=pc+dc;
    if (t->got==pn+dn) { int result=dispatch_full(c,browser,s,t->packet,t->prefix+pn+dn,out,cap);transaction_clear(s);return result; }
    if (secondary) return 0;
    memcpy(out,p,32);out[9]|=0x80;w32(out+5,0);memset(out+32,0,3);return 35;
}
