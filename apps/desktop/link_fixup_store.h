/* Bounded retained before-image for managed link/list rewrites. This file
 * adapter is for drained service work; migration's kernel journal remains
 * responsible for admission and namespace publication.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_LINK_FIXUP_STORE_H
#define CIUKI_LINK_FIXUP_STORE_H
#include <ciuki/sha256.h>
#define NL_FIX_BACKUP ".nlb"
#define NL_FIX_STORE_MAX 24576u
static inline uint32_t nl_fix_get32(const uint8_t *p)
{ return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static inline void nl_fix_put32(uint8_t *p,uint32_t n)
{ for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(n>>(8*i)); }
static inline int nl_fix_write_all(int fd,const void *bytes,size_t n)
{
    size_t at=0;
    while(at<n) {
        ssize_t r=write(fd,(const char *)bytes+at,n-at);
        if(r<0 && errno==EINTR) continue;
        if(r<=0) return r?-errno:-EIO;
        at+=(size_t)r;
    }
    return fsync(fd)?-errno:0;
}
static inline int nl_fix_read_all(const char *path,uint8_t *out,size_t cap,size_t *used)
{
    struct stat st;
    if(nl_fix_lstat(path,&st)) return -errno;
    if(!S_ISREG(st.st_mode)) return -EINVAL;
    if(st.st_size<0 || (uint64_t)st.st_size>cap) return -EFBIG;
    int fd=open(path,O_RDONLY);if(fd<0) return -errno;
    size_t n=0;int error=0;
    while(n<cap) {
        ssize_t r=read(fd,out+n,cap-n);
        if(r<0 && errno==EINTR) continue;
        if(r<0) { error=-errno;break; }
        if(!r) break;
        n+=(size_t)r;
    }
    if(close(fd) && !error) error=-errno;
    if(!error && n!=(size_t)st.st_size) error=-EIO;
    if(!error) *used=n;
    return error;
}
static inline int nl_fix_sync_parent(const char *path)
{
    char parent[1024];size_t n=strlen(path);
    if(n>=sizeof(parent)) return -ENAMETOOLONG;
    memcpy(parent,path,n+1);char *slash=strrchr(parent,'/');
    if(!slash) strcpy(parent,".");else if(slash==parent) slash[1]=0;else *slash=0;
    int fd=open(parent,O_RDONLY);if(fd<0) return -errno;
    int e=fsync(fd)?-errno:0;if(close(fd) && !e) e=-errno;return e;
}
static inline int nl_fix_backup_path(const char *path,char out[1024])
{
    int n=snprintf(out,1024,"%s%s",path,NL_FIX_BACKUP);
    return n<0 || n>=1024?-ENAMETOOLONG:0;
}
/* Header: magic8, before size4, after size4, before SHA32, after SHA32,
 * SHA32 over the first 80 bytes and before payload. Unknown/partial records
 * fail closed. The original file is never changed until this is durable. */
static inline int nl_fix_backup_read(const char *path,uint8_t *backup,size_t *n)
{
    char name[1024];int e=nl_fix_backup_path(path,name);if(e) return e;
    e=nl_fix_read_all(name,backup,NL_FIX_STORE_MAX+112,n);if(e) return e;
    if(*n<112 || memcmp(backup,"CNLFIX1\0",8) || nl_fix_get32(backup+8)!=*n-112 ||
       nl_fix_get32(backup+12)>NL_FIX_STORE_MAX) return -EIO;
    uint8_t hash[32];struct sha256_ctx ctx;
    sha256(backup+112,*n-112,hash);if(memcmp(hash,backup+16,32)) return -EIO;
    sha256_init(&ctx);sha256_update(&ctx,backup,80);sha256_update(&ctx,backup+112,*n-112);sha256_final(&ctx,hash);
    return memcmp(hash,backup+80,32)?-EIO:0;
}
static inline int nl_fix_install(const char *path,const void *bytes,size_t n,mode_t mode)
{
    char temporary[1024];int w=snprintf(temporary,sizeof(temporary),"%s%s",path,NL_FIX_TEMPORARY);
    if(w<0 || (size_t)w>=sizeof(temporary)) return -ENAMETOOLONG;
    /* The retained valid backup owns this temporary name; a restart may
     * discard its incomplete candidate, never the before-image. */
    struct stat st;
    if(!nl_fix_lstat(temporary,&st)) { if(!S_ISREG(st.st_mode)) return -EINVAL;if(unlink(temporary)) return -errno; }
    else if(errno!=ENOENT) return -errno;
    int fd=open(temporary,O_WRONLY|O_CREAT|O_EXCL,mode);if(fd<0) return -errno;
    int e=nl_fix_write_all(fd,bytes,n);if(close(fd) && !e) e=-errno;
    if(!e) e=nl_fix_sync_parent(temporary);
    if(!e && rename(temporary,path)) e=-errno;
    if(!e) e=nl_fix_sync_parent(path);
    return e;
}
static inline int nl_fix_replace(const char *path,const void *bytes,size_t n)
{
    if(n>NL_FIX_STORE_MAX) return -EFBIG;
    uint8_t *b=malloc(NL_FIX_STORE_MAX+112),*current=malloc(NL_FIX_STORE_MAX);
    if(!b || !current) { free(b);free(current);return -ENOMEM; }
    size_t length=0,bn=0;uint8_t before[32],after[32];int e=nl_fix_read_all(path,current,NL_FIX_STORE_MAX,&length);
    if(e) goto done;
    sha256(current,length,before);sha256(bytes,n,after);
    e=nl_fix_backup_read(path,b,&bn);
    if(!e) {
        if(nl_fix_get32(b+12)!=n || memcmp(b+48,after,32) ||
           nl_fix_get32(b+8)!=length || memcmp(b+16,before,32)) { e=-ESTALE;goto done; }
    } else if(e==-ENOENT) {
        memset(b,0,112);memcpy(b,"CNLFIX1\0",8); /* l10n-ignore: binary file magic */nl_fix_put32(b+8,(uint32_t)length);nl_fix_put32(b+12,(uint32_t)n);
        memcpy(b+16,before,32);memcpy(b+48,after,32);memcpy(b+112,current,length);
        struct sha256_ctx ctx;sha256_init(&ctx);sha256_update(&ctx,b,80);sha256_update(&ctx,current,length);sha256_final(&ctx,b+80);
        char name[1024];e=nl_fix_backup_path(path,name);if(e) goto done;
        int fd=open(name,O_WRONLY|O_CREAT|O_EXCL,0600);if(fd<0) { e=-errno;goto done; }
        e=nl_fix_write_all(fd,b,length+112);if(close(fd) && !e) e=-errno;
        if(!e) e=nl_fix_sync_parent(name);
        if(!e) {
            size_t verified=0;e=nl_fix_backup_read(path,b,&verified);
            if(!e && (verified!=length+112 || memcmp(b+16,before,32) || memcmp(b+48,after,32))) e=-EIO;
        }
    }
    if(!e) {
        struct stat st;if(nl_fix_lstat(path,&st)) e=-errno;
        else e=nl_fix_install(path,bytes,n,st.st_mode&0777);
    }
done:
    free(b);free(current);return e;
}
static inline int nl_fix_restore_missing(const char *path)
{
    struct stat st;if(!nl_fix_lstat(path,&st)) return S_ISREG(st.st_mode)?0:-EINVAL;
    if(errno!=ENOENT) return -errno;
    uint8_t *backup=malloc(NL_FIX_STORE_MAX+112);if(!backup) return -ENOMEM;
    size_t n=0;int e=nl_fix_backup_read(path,backup,&n);
    if(e==-ENOENT) e=0;
    else if(!e) e=nl_fix_install(path,backup+112,n-112,0600);
    free(backup);return e;
}
/* Rollback only an unchanged rewritten file. A user's later edits are
 * retained with ESTALE; aliases must stay until the conflict is resolved. */
static inline int nl_fix_rollback_file(const char *path)
{
    uint8_t *b=malloc(NL_FIX_STORE_MAX+112),*current=malloc(NL_FIX_STORE_MAX);
    if(!b || !current) { free(b);free(current);return -ENOMEM; }
    size_t n=0,used=0;int e=nl_fix_backup_read(path,b,&n);
    if(!e) {
        e=nl_fix_read_all(path,current,NL_FIX_STORE_MAX,&used);
        uint8_t hash[32];
        if(!e) {
            sha256(current,used,hash);
            if(used==nl_fix_get32(b+8) && !memcmp(hash,b+16,32)) goto done;
            if(used!=nl_fix_get32(b+12) || memcmp(hash,b+48,32)) e=-ESTALE;
        } else if(e==-ENOENT) e=0;
        if(!e) e=nl_fix_install(path,b+112,n-112,0600);
    }
done:
    free(b);free(current);return e;
}
#endif
