/* SPDX-License-Identifier: MIT
 * Wallpaper disk/cache operations and asynchronous frame ownership. */
#define _POSIX_C_SOURCE 200809L
#include "wallpaper_io.h"
#include "worker_role.h"
#include "personal_dir.h"
#include "../libdeskui/mailbox.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>
/* f1-39 reads regular files in 64 KiB transfers. Writes can still return
 * a page at a time; both loops advance by the actual count and retry EINTR. */
#define WALL_IO_CHUNK (64u * 1024u)
#define WALL_PRELOAD_CHUNK (1024u * 1024u)
/* Bound optional reuse independently of display geometry and source limits.
 * Larger requests still render, but are not retained in these caches. */
#define WALL_FRAME_BYTES (9u * 1024u * 1024u)
#define WALL_SOURCE_BYTES (8u * 1024u * 1024u)
struct wall_frame { char key[DESK_WALL_NAME_MAX]; uint32_t *pixels; size_t bytes; unsigned used; int persisted; };
struct desk_wall_memory {
    struct wall_frame frames[3];
    size_t bytes; unsigned clock;
    struct desk_image source;
    char path[CFG_PATH_MAX];
    int64_t size, mtime;
    uint32_t decode_w, decode_h;
    int decode_mode;
    uint32_t *layer;
    struct desk_wall_request layout;
};
static void wall_activity(struct desk_wall_worker *w,const char *name)
{ if (w) __atomic_store_n(&w->activity,name,__ATOMIC_RELEASE); }
static struct wall_frame *oldest_frame(struct desk_wall_memory *m)
{
    struct wall_frame *old=NULL;
    for (unsigned i=0;i<3;i++) if (m->frames[i].pixels && (!old || m->frames[i].used<old->used)) old=&m->frames[i];
    return old;
}
static void memory_store(struct desk_wall_memory *m,const char *key,const uint32_t *pixels,size_t bytes,int persisted)
{
    if (!m || bytes>WALL_FRAME_BYTES) return;
    while (m->bytes>WALL_FRAME_BYTES-bytes) {
        struct wall_frame *old=oldest_frame(m); m->bytes-=old->bytes; free(old->pixels); memset(old,0,sizeof(*old));
    }
    struct wall_frame *slot=NULL;
    for (unsigned i=0;i<3;i++) if (!m->frames[i].pixels) { slot=&m->frames[i]; break; }
    if (!slot) { slot=oldest_frame(m); m->bytes-=slot->bytes; free(slot->pixels); memset(slot,0,sizeof(*slot)); }
    uint32_t *copy=malloc(bytes); if (!copy) return;
    memcpy(copy,pixels,bytes); strcpy(slot->key,key); slot->pixels=copy; slot->bytes=bytes;
    slot->used=++m->clock; slot->persisted=persisted; m->bytes+=bytes;
}
static void memory_persisted(struct desk_wall_memory *m,const char *key,int persisted)
{
    if (m) for (unsigned i=0;i<3;i++)
        if (m->frames[i].pixels && !strcmp(m->frames[i].key,key)) m->frames[i].persisted=persisted;
}
static void memory_free(struct desk_wall_memory *m)
{
    if (!m) return;
    for (unsigned i=0;i<3;i++) free(m->frames[i].pixels);
    desk_image_free(&m->source); free(m->layer); free(m);
}
static int render_file(struct desk_wall_memory *m,const struct desk_wall_request *r,const struct desk_image *image,
                       uint32_t *pixels,int same_source,void (*stage)(const char *))
{
    size_t bytes=(size_t)r->width*r->height*4;
    if (!m || bytes>WALL_FRAME_BYTES) return 0;
    int reuse=same_source && m->layer && m->layout.width==r->width && m->layout.height==r->height &&
        m->layout.top==r->top && m->layout.bottom==r->bottom && m->layout.mode==r->mode;
    if (!reuse) {
        free(m->layer); m->layer=calloc(1,bytes); if (!m->layer) return 0;
        uint32_t h=r->height, oy=0;
        if (r->mode!=CFG_WALL_TILE && h>r->top+r->bottom) { h-=r->top+r->bottom; oy=r->top; }
        desk_image_scale_layer(image,m->layer+(size_t)oy*r->width,r->width,h,r->mode);
        m->layout=*r;
        if (stage) stage("wallpaper_scaled");
    } else if (stage) stage("wallpaper_layer_reused");
    for (size_t i=0;i<bytes/4;i++) pixels[i]=desk_wallpaper_over(m->layer[i],desk_wallpaper_pattern_pixel(r->pattern,(uint32_t)(i%r->width),(uint32_t)(i/r->width),r->colour));
    return 1;
}

/* SHA-256 of the short, versioned cache identity. All inputs fit four blocks. */
static uint32_t rotate(uint32_t x, unsigned n) { return x>>n | x<<(32-n); }
static uint32_t sha8(const char *text)
{
    static const uint32_t k[64]={
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t state[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    unsigned char blocks[384]={0}; size_t n=strlen(text), length=(n+9+63)&~(size_t)63;
    memcpy(blocks,text,n); blocks[n]=128;
    uint64_t bits=(uint64_t)n*8;
    for (unsigned i=0;i<8;i++) blocks[length-1-i]=(unsigned char)(bits>>(8*i));
    for (size_t pos=0;pos<length;pos+=64) {
        uint32_t w[64];
        for (unsigned i=0;i<16;i++) { const unsigned char *p=blocks+pos+4*i; w[i]=(uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3]; }
        for (unsigned i=16;i<64;i++) {
            uint32_t a=w[i-15],b=w[i-2];
            w[i]=w[i-16]+(rotate(a,7)^rotate(a,18)^(a>>3))+w[i-7]+(rotate(b,17)^rotate(b,19)^(b>>10));
        }
        uint32_t a=state[0],b=state[1],c=state[2],d=state[3],e=state[4],f=state[5],g=state[6],h=state[7];
        for (unsigned i=0;i<64;i++) {
            uint32_t t=h+(rotate(e,6)^rotate(e,11)^rotate(e,25))+((e&f)^(~e&g))+k[i]+w[i];
            uint32_t u=(rotate(a,2)^rotate(a,13)^rotate(a,22))+((a&b)^(a&c)^(b&c));
            h=g; g=f; f=e; e=d+t; d=c; c=b; b=a; a=t+u;
        }
        state[0]+=a; state[1]+=b; state[2]+=c; state[3]+=d; state[4]+=e; state[5]+=f; state[6]+=g; state[7]+=h;
    }
    return state[0];
}
void desk_wall_cache_name(char out[DESK_WALL_NAME_MAX], const struct desk_wall_request *r, uint64_t size, int64_t mtime)
{
    char identity[320];
    /* f2-90b: read-only system sources are identified by path and size only. Their
     * FAT mtime depends on the build host's checkout time and the kernel's
     * timezone handling, so it must not change the seeded frame's name. */
    if (!strncmp(r->path,"/system/",8)) mtime=0;
    snprintf(identity,sizeof(identity),"wallpaper-v1\n%s\n%llu\n%lld\n%ux%u\n%d\n%06x\n%u,%u\n",
             r->path,(unsigned long long)size,(long long)mtime,r->width,r->height,r->mode,r->colour&0xffffffu,r->top,r->bottom);
    if (r->path[0]!='/') snprintf(identity,sizeof(identity),"wallpaper-builtin-v1\n%s\n%ux%u\n%d\n%06x\n%u,%u\n%d,%06x,%d\n",
        r->path,r->width,r->height,r->mode,r->colour&0xffffffu,r->top,r->bottom,
        r->caption_font,r->caption_colour&0xffffffu,!!r->caption_aa);
    if (r->pattern) { size_t used=strlen(identity); snprintf(identity+used,sizeof(identity)-used,"pattern=%d\n",r->pattern); }
    snprintf(out,DESK_WALL_NAME_MAX,"%08x-%ux%u-%s.raw",sha8(identity),r->width,r->height,cfg_mode_names[r->mode]);
}
const char *desk_wall_runtime_cache(char out[512])
{ return desk_personal_path(out,512,"wallpaper-cache"); }
static void cache_record(const char *operation,const char *name,int error)
{
    char line[192];
    int n=snprintf(line,sizeof(line),"[desktop] wallpaper-cache operation=%s key=%s error=%d\n",operation,name,error);
    if (n>0 && (size_t)n<sizeof(line)) (void)write(STDERR_FILENO,line,(size_t)n);
}
static void cache_identity(const char *name,const struct desk_wall_request *r,const struct stat *s)
{
    char line[512];
    int n=snprintf(line,sizeof(line),"[desktop] wallpaper-key key=%s source=\"%s\" size=%llu mtime=%lld\n",
        name,r->path,(unsigned long long)s->st_size,(long long)s->st_mtime);
    if (n>0 && (size_t)n<sizeof(line)) (void)write(STDERR_FILENO,line,(size_t)n);
}
static int join_path(char *out, size_t n, const char *dir, const char *name)
{
    int length=snprintf(out,n,"%s/%s",dir,name);
    return length<0 || (size_t)length>=n ? ENAMETOOLONG : 0;
}
static int raw_name(const char *name)
{
    if (strlen(name)>=DESK_WALL_NAME_MAX || strlen(name)<17) return 0;
    for (unsigned i=0;i<8;i++) if (!strchr("0123456789abcdef",name[i])) return 0;
    return name[8]=='-' && !strcmp(name+strlen(name)-4,".raw") && !strchr(name,'/');
}
static int make_directory(const char *path)
{
    char copy[512]; if (strlen(path)>=sizeof(copy)) return ENAMETOOLONG;
    strcpy(copy,path);
    for (char *p=copy+1;*p;p++) if (*p=='/') {
        *p=0; int e=mkdir(copy,0755) && errno!=EEXIST ? errno : 0; *p='/'; if (e) return e;
    }
    return mkdir(copy,0755) && errno!=EEXIST ? errno : 0;
}
static int write_atomic(const char *path, const void *data, size_t bytes)
{
    char temporary[544]; snprintf(temporary,sizeof(temporary),"%s.new",path);
    int fd=open(temporary,O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0644); if (fd<0) return errno;
    size_t done=0; int error=0;
    while (done<bytes) {
        size_t request=bytes-done<WALL_IO_CHUNK ? bytes-done : WALL_IO_CHUNK;
        ssize_t n=write(fd,(const char *)data+done,request);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) { error=n<0 ? errno : EIO; break; } done+=(size_t)n;
    }
    if (!error && fsync(fd)) error=errno;
    if (!error && rename(temporary,path)) error=errno;
    /* Native fsync commits the volume, including the renamed directory entry.
     * Keep the description open through rename so that commit is not left to
     * a later session sync. POSIX hosts additionally sync the parent below. */
    if (!error && fsync(fd)) error=errno;
    if (close(fd) && !error) error=errno;
    if (!error) {
        char parent[544]; strcpy(parent,path); char *slash=strrchr(parent,'/');
        if (slash) {
            *slash=0; int directory=open(parent,O_RDONLY|O_CLOEXEC);
            if (directory>=0) { if (fsync(directory)) error=errno; close(directory); }
            /* An implementation without directory handles may return EISDIR;
             * the retained native file fsync above commits its FAT volume. */
            else if (errno!=EISDIR) error=errno;
        }
    }
    if (error) unlink(temporary);
    return error;
}
/* Persist a tiny use-order journal: cache hits are promoted as well as writes.
 * The five build seeds are trimmed on first use. Ignore unrelated files. */
static void cache_promote(const char *dir, const char *name,struct desk_wall_memory *memory)
{
    char path[512], keep[3][DESK_WALL_NAME_MAX]={{0}};
    if (join_path(path,sizeof(path),dir,"recent")) return;
    strcpy(keep[0],name); unsigned count=1;
    FILE *f=fopen(path,"r");
    if (f) {
        char line[DESK_WALL_NAME_MAX+2];
        while (count<3 && fgets(line,sizeof(line),f)) {
            line[strcspn(line,"\r\n")]=0;
            if (raw_name(line) && strcmp(line,name) && (count==1 || strcmp(line,keep[1]))) strcpy(keep[count++],line);
        }
        fclose(f);
    }
    DIR *d=opendir(dir); if (!d) return;
    struct dirent *e;
    while ((e=readdir(d)) && count<3) {
        if (!raw_name(e->d_name)) continue;
        unsigned i=0; while (i<count && strcmp(keep[i],e->d_name)) i++;
        if (i==count) strcpy(keep[count++],e->d_name);
    }
    rewinddir(d);
    char journal[3*DESK_WALL_NAME_MAX+1]; size_t n=0;
    for (unsigned i=0;i<count;i++) n+=(size_t)snprintf(journal+n,sizeof(journal)-n,"%s\n",keep[i]);
    if (!write_atomic(path,journal,n)) while ((e=readdir(d))) {
        if (!raw_name(e->d_name)) continue;
        unsigned i=0; while (i<count && strcmp(keep[i],e->d_name)) i++;
        if (i==count && !join_path(path,sizeof(path),dir,e->d_name)) {
            if (!unlink(path) || errno==ENOENT) memory_persisted(memory,e->d_name,0);
        }
    }
    closedir(d);
}
static int read_frame(const char *path, uint32_t *pixels, size_t bytes,struct desk_wall_worker *w)
{
    wall_activity(w,"cache-open");
    int fd=open(path,O_RDONLY|O_CLOEXEC); if (fd<0) return errno;
    wall_activity(w,"cache-stat");
    struct stat s;
    int error=fstat(fd,&s) ? errno : !S_ISREG(s.st_mode) || s.st_size!=(int64_t)bytes ? EINVAL : 0;
    int valid=!error;
    size_t done=0;
    while (valid && done<bytes) {
        size_t request=bytes-done<WALL_IO_CHUNK ? bytes-done : WALL_IO_CHUNK;
        wall_activity(w,"cache-read");
        ssize_t n=read(fd,(char *)pixels+done,request);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) { error=n<0 ? errno : EIO; break; } done+=(size_t)n;
    }
    wall_activity(w,"cache-close"); close(fd); return error ? error : done==bytes ? 0 : EIO;
}
static int wall_prepare(const struct desk_wall_request *r, const char *dir, uint32_t **out, int *hit,
                        void (*stage)(const char *),struct desk_wall_memory *memory,struct desk_wall_worker *w,int *persisted)
{
    *out=NULL; *hit=0; *persisted=0;
    if (!r->width || !r->height || r->width>2048 || r->height>2048 || r->mode<0 || r->mode>=CFG_WALL_MODES || r->pattern<0 || r->pattern>=DESK_WALL_PATTERNS) return EINVAL;
    int file=r->path[0]=='/';
    if (!file && strcmp(r->path,"none") && strcmp(r->path,"ciuki") && strncmp(r->path,"builtin:",8)) return EINVAL;
    struct stat s={0};
    wall_activity(w,"source-stat");
    if (file && stat(r->path,&s)) { int e=errno; cache_record("source-stat","none",e); return e; }
    if (file && (!S_ISREG(s.st_mode) || s.st_size<=0 || s.st_size>DESK_IMAGE_FILE_MAX)) return EFBIG;
    char name[DESK_WALL_NAME_MAX], path[512];
    desk_wall_cache_name(name,r,(uint64_t)s.st_size,(int64_t)s.st_mtime);
    if (w) strcpy(w->prepared_key,name);
    if (dir) cache_identity(name,r,&s);
    size_t bytes=(size_t)r->width*r->height*4;
    uint32_t *pixels=malloc(bytes); if (!pixels) return ENOMEM;
    wall_activity(w,"memory-frame");
    if (memory) for (unsigned i=0;i<3;i++) {
        struct wall_frame *f=&memory->frames[i];
        if (f->pixels && f->bytes==bytes && !strcmp(f->key,name)) {
            memcpy(pixels,f->pixels,bytes); f->used=++memory->clock;
            *out=pixels; *hit=1; *persisted=f->persisted;
            if (stage) stage("wallpaper_memory_read"); return 0;
        }
    }
    int cache_error=dir ? join_path(path,sizeof(path),dir,name) : ENOENT;
    if (dir && !cache_error) cache_error=read_frame(path,pixels,bytes,w);
    if (dir && !cache_error) {
        *out=pixels; *hit=1; *persisted=1;
        if (stage) stage("wallpaper_cache_read");
        wall_activity(w,"memory-store"); memory_store(memory,name,pixels,bytes,1);
        if (!w) cache_promote(dir,name,memory);
        return 0;
    }
    if (dir) cache_record("read-miss",name,cache_error);
    uint32_t decode_h=r->mode!=CFG_WALL_TILE && r->height>r->top+r->bottom ? r->height-r->top-r->bottom : r->height;
    int reuse=file && memory && memory->source.pixels && !strcmp(memory->path,r->path) &&
        memory->size==s.st_size && memory->mtime==s.st_mtime &&
        ((memory->decode_w==r->width && memory->decode_h==decode_h && memory->decode_mode==r->mode) ||
         (r->mode!=CFG_WALL_CENTER && r->mode!=CFG_WALL_TILE && memory->source.width>=r->width &&
          memory->source.height>=decode_h));
    if (memory && file && !reuse) { desk_image_free(&memory->source); memory->path[0]=0; }
    wall_activity(w,"source-open");
    int fd=file && !reuse ? open(r->path,O_RDONLY|O_CLOEXEC) : -1;
    int error=file && !reuse && fd<0 ? errno : 0;
    size_t n=file && !reuse ? (size_t)s.st_size : 0, done=0;
    uint8_t *data=!error && n ? malloc(n) : NULL;
    if (!error && n && !data) error=ENOMEM;
    while (!error && done<n) {
        size_t request=n-done<WALL_IO_CHUNK ? n-done : WALL_IO_CHUNK;
        wall_activity(w,"source-read");
        ssize_t got=read(fd,data+done,request);
        if (got<0 && errno==EINTR) continue;
        if (got<=0) error=got<0 ? errno : EIO; else done+=(size_t)got;
    }
    wall_activity(w,"source-close"); if (fd>=0) close(fd);
    if (!error && stage && file && !reuse) stage("wallpaper_file_read");
    struct desk_image image=reuse ? memory->source : (struct desk_image){0};
    wall_activity(w,"decode");
    if (!error && file && !reuse && desk_image_decode_wallpaper(data,n,r->width,decode_h,r->mode,&image)) error=EINVAL;
    free(data);
    if (!error && stage && file) stage(reuse ? "wallpaper_source_reused" : "wallpaper_decoded");
    wall_activity(w,"scale-blend");
    int layered=!error && file && render_file(memory,r,&image,pixels,reuse,stage);
    if (!error && !layered && desk_wallpaper_render_pattern_styled(pixels,r->width,r->height,r->top,r->bottom,r->path,r->mode,
            r->colour,&image,r->portrait,r->caption_font,r->caption_colour,r->caption_aa,r->pattern)) error=ENOMEM;
    if (!error && !layered && stage) stage("wallpaper_scaled");
    /* Do not commit a frame under a key whose source changed during I/O. */
    struct stat after;
    wall_activity(w,"source-verify");
    if (!error && file && (stat(r->path,&after) || after.st_size!=s.st_size || after.st_mtime!=s.st_mtime)) error=EAGAIN;
    if (!reuse && !error && memory && image.pixels && (size_t)image.width*image.height*4<=WALL_SOURCE_BYTES) {
        memory->source=image; strcpy(memory->path,r->path); memory->size=s.st_size; memory->mtime=s.st_mtime;
        memory->decode_w=r->width; memory->decode_h=decode_h; memory->decode_mode=r->mode;
    } else if (!reuse) desk_image_free(&image);
    if (error) { free(pixels); return error; }
    *out=pixels;
    wall_activity(w,"memory-store");
    memory_store(memory,name,pixels,bytes,0);
    if (!w && dir) {
        int e=make_directory(dir);
        if (!e) e=join_path(path,sizeof(path),dir,name);
        if (!e) e=write_atomic(path,pixels,bytes);
        cache_record("write",name,e);
        if (!e) { memory_persisted(memory,name,1); cache_promote(dir,name,memory); }
    }
    return 0;
}
/* f2-90: synchronous start-up read of the build-seeded native-format frame
 * (XRGB8888, exactly width*height*4 bytes, named by desk_wall_cache_name).
 * One sequential pass of large reads into the frame, no decode, no scaling,
 * no writes, no journal. Any miss (absent, wrong size, short or failed read)
 * returns non-zero with *out NULL: the caller paints the solid colour and
 * leaves the decode to the worker. A frame is never returned half filled. */
int desk_wall_preload(const struct desk_wall_request *r, const char *dir, uint32_t **out, void (*stage)(const char *))
{
    *out=NULL;
    if (!dir || !r->width || !r->height || r->width>2048 || r->height>2048 || r->mode<0 || r->mode>=CFG_WALL_MODES || r->pattern<0 || r->pattern>=DESK_WALL_PATTERNS) return EINVAL;
    int file=r->path[0]=='/';
    if (!file && strcmp(r->path,"none") && strcmp(r->path,"ciuki") && strncmp(r->path,"builtin:",8)) return EINVAL;
    struct stat s={0};
    if (file && stat(r->path,&s)) { int e=errno; cache_record("preload-source-stat","none",e); return e; }
    if (file && (!S_ISREG(s.st_mode) || s.st_size<=0 || s.st_size>DESK_IMAGE_FILE_MAX)) {
        cache_record("preload-source-format","none",EFBIG); return EFBIG;
    }
    char name[DESK_WALL_NAME_MAX], path[512];
    desk_wall_cache_name(name,r,(uint64_t)s.st_size,(int64_t)s.st_mtime);
    cache_identity(name,r,&s);
    if (join_path(path,sizeof(path),dir,name)) return ENAMETOOLONG;
    size_t bytes=(size_t)r->width*r->height*4;
    int fd=open(path,O_RDONLY|O_CLOEXEC); if (fd<0) { int e=errno; cache_record("preload-open",name,e); return e; }
    struct stat f;
    int invalid=fstat(fd,&f) ? errno : !S_ISREG(f.st_mode) || f.st_size!=(int64_t)bytes ? EINVAL : 0;
    if (invalid) { close(fd); cache_record("preload-format",name,invalid); return invalid; }
    uint32_t *pixels=malloc(bytes); if (!pixels) { close(fd); return ENOMEM; }
    size_t done=0; int error=0;
    while (done<bytes) {
        size_t request=bytes-done<WALL_PRELOAD_CHUNK ? bytes-done : WALL_PRELOAD_CHUNK;
        ssize_t n=read(fd,(char *)pixels+done,request);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) { error=n<0 ? errno : EIO; break; }
        done+=(size_t)n;
    }
    close(fd);
    if (error) { free(pixels); cache_record("preload-read",name,error); return error; }
    *out=pixels;
    if (stage) stage("wallpaper_cache_read");
    return 0;
}
int desk_wall_prepare(const struct desk_wall_request *r, const char *dir, uint32_t **out, int *hit, void (*stage)(const char *))
{ int persisted; return wall_prepare(r,dir,out,hit,stage,NULL,NULL,&persisted); }
static void *wall_worker(void *arg)
{
    desk_worker_role("wallpaper");
    struct desk_wall_worker *w=arg;
    wall_activity(w,"mailbox-lock"); pthread_mutex_lock(&w->lock);
    for (;;) {
        while (!w->pending && !w->stopping) {
            wall_activity(w,"mailbox-wait"); pthread_cond_wait(&w->changed,&w->lock);
        }
        if (w->stopping) break;
        struct desk_wall_request r=w->request; unsigned serial=w->serial;
        w->pending=0; w->busy=1; pthread_mutex_unlock(&w->lock);
        uint32_t *pixels; int hit,persisted;
        struct timespec begin,end; clock_gettime(CLOCK_MONOTONIC,&begin);
        int error=wall_prepare(&r,w->cache_dir,&pixels,&hit,w->stage,w->memory,w,&persisted);
        clock_gettime(CLOCK_MONOTONIC,&end);
        /* The UI may free its frame as soon as notified. Retain a separate
         * bounded copy for persistence, then do every write after publication. */
        size_t bytes=(size_t)r.width*r.height*4;
        uint32_t *save=!error && !persisted && w->cache_dir ? malloc(bytes) : NULL;
        if (save) memcpy(save,pixels,bytes);
        int published=0;
        wall_activity(w,"publish-lock"); pthread_mutex_lock(&w->lock);
        uint32_t *old=w->pixels;
        w->pixels=NULL;
        if (!w->stopping && serial==w->serial) {
            published=1; w->pixels=pixels; pixels=NULL; w->ready=1; w->completed_serial=serial; w->error=error; w->cache_hit=hit;
            w->prepare_ns=(uint64_t)(end.tv_sec-begin.tv_sec)*1000000000ull+end.tv_nsec-begin.tv_nsec;
        }
        pthread_mutex_unlock(&w->lock);
        if (w->notify) w->notify(w->notify_ctx);
        wall_activity(w,"release-frame"); free(old); free(pixels);
        if (published && !error && w->cache_dir) {
            char name[DESK_WALL_NAME_MAX],path[512];
            int e=0;
            /* A source changed after publication must never create a frame
             * named with the newer source's metadata. wall_prepare saved the
             * exact identity used to render, including builtins. */
            snprintf(name,sizeof(name),"%s",w->prepared_key);
            wall_activity(w,"cache-persist");
            if (save) {
                e=make_directory(w->cache_dir);
                if (!e) e=join_path(path,sizeof(path),w->cache_dir,name);
                if (!e) e=write_atomic(path,save,bytes);
                cache_record("write",name,e);
                if (!e) memory_persisted(w->memory,name,1);
            } else if (!persisted) { e=ENOMEM; cache_record("write",name,e); }
            if (!e) cache_promote(w->cache_dir,name,w->memory);
        }
        free(save);
        wall_activity(w,"mailbox-lock"); pthread_mutex_lock(&w->lock);
        /* Frame collection is independent; shutdown waits through every write,
         * sync, rename and journal operation, including optional failures. */
        w->busy=0;
    }
    pthread_mutex_unlock(&w->lock); return NULL;
}
int desk_wall_worker_start(struct desk_wall_worker *w, const char *dir, void (*stage)(const char *))
{
    memset(w,0,sizeof(*w)); w->cache_dir=dir; w->stage=stage;
    int e=pthread_mutex_init(&w->lock,NULL); if (e) return e;
    e=pthread_cond_init(&w->changed,NULL); if (e) { pthread_mutex_destroy(&w->lock); return e; }
    w->memory=calloc(1,sizeof(*w->memory)); /* optional; cache failure retains worker rendering */
    e=pthread_create(&w->thread,NULL,wall_worker,w);
    if (e) { memory_free(w->memory); w->memory=NULL; pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock); } return e;
}
unsigned desk_wall_worker_submit(struct desk_wall_worker *w, const struct desk_wall_request *r)
{
    if (du_mailbox_trylock(&w->lock,&w->ui_retry)) return 0;
    w->request=*r; if (!++w->serial) ++w->serial;
    unsigned serial=w->serial; w->pending=1; w->ready=0;
    pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->lock); return serial;
}
int desk_wall_worker_take(struct desk_wall_worker *w, unsigned serial, uint32_t **pixels, int *error, int *hit)
{
    if (du_mailbox_trylock(&w->lock,&w->ui_retry)) return 0;
    int ready=w->ready && w->completed_serial==serial;
    if (ready) { *pixels=w->pixels; w->pixels=NULL; *error=w->error; *hit=w->cache_hit; w->ready=0; }
    pthread_mutex_unlock(&w->lock); return ready;
}
int desk_wall_worker_busy(struct desk_wall_worker *w)
{
    if (du_mailbox_trylock(&w->lock,&w->ui_retry)) return 1;
    int busy=w->busy || w->pending; pthread_mutex_unlock(&w->lock); return busy;
}
void desk_wall_worker_stop(struct desk_wall_worker *w)
{
    pthread_mutex_lock(&w->lock); w->stopping=1; pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->lock);
    pthread_join(w->thread,NULL); free(w->pixels); w->pixels=NULL;
    memory_free(w->memory); w->memory=NULL;
    pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock);
}
