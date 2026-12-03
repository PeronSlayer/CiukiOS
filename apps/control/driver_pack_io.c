/* Local media adapter. FAT/ISO target has no links; the POSIX host adapter
 * walks pinned directory descriptors with O_NOFOLLOW. SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "../../sdk/private/namespace_walk.h"
#include "driver_pack.h"
#include "../../sdk/private/system_ansi.h"
#include "../../sdk/private/registry_names.h"
#include "../../sdk/private/pack_stream.h"
#include "../../sdk/libciuki/regional_model.h"
#include "../../src/kernel/include/ciuki/sha256.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "l10n.h"
static dp_fault inject;
static void *inject_ctx;
void dp_test_fault(dp_fault fn,void *ctx) { inject=fn; inject_ctx=ctx; }
static int fault(const char *op) { if(inject && inject(op,inject_ctx)) { errno=EIO; return 1; } return 0; }
static unsigned lower(unsigned char c) { return c>='A' && c<='Z'?c+32u:c; }
static int equal(const char *a,const char *b)
{ while(*a && lower((unsigned char)*a)==lower((unsigned char)*b)) { a++; b++; } return *a==*b; }
static int join(char out[DP_PATH],const char *a,const char *b)
{ if(snprintf(out,DP_PATH,"%s%s%s",a,strcmp(a,"/")?"/":"",b)>=(int)DP_PATH) { errno=ENAMETOOLONG; return -1; } return 0; }
static int no_links(const char *path,int directory)
{
    if(!path || path[0]!='/') { errno=EINVAL; return -1; }
    char copy[DP_PATH]; if(strlen(path)>=sizeof(copy)) { errno=ENAMETOOLONG; return -1; } strcpy(copy,path);
    for(char *c=copy+1;;c++) if(*c=='/' || !*c) {
        int last=!*c; char saved=*c; *c=0; struct stat st;
#ifdef DP_NATIVE_VFS
        int r=stat(copy,&st);
#else
        int r=lstat(copy,&st);
#endif
        if(r || (!last && !S_ISDIR(st.st_mode)) || (last && (directory ? !S_ISDIR(st.st_mode) : !S_ISREG(st.st_mode)))) { if(!r) errno=EINVAL; return -1; }
        *c=saved; if(last) return 0;
    }
}
static int root_ok(const char *root)
{
    if(!root || root[0]!='/' || strlen(root)>=DP_PATH || strstr(root,"/../") || strstr(root,"/./") || strstr(root,"//") ||
       (strlen(root)>1 && root[strlen(root)-1]=='/')) { errno=EINVAL; return -1; }
    const char *last=strrchr(root,'/'); if(last && (!strcmp(last,"/..") || !strcmp(last,"/."))) { errno=EINVAL; return -1; }
    return no_links(root,1);
}
static int source_open(const char *root,const char *relative)
{
    if(!ndp_source_relative(relative)) { errno=EINVAL; return -1; }
    if(root_ok(root)) return -1;
#ifndef DP_NATIVE_VFS
    /* Pin every component, including root's ancestors, against symlink swaps. */
    int fd=open("/",O_RDONLY|O_DIRECTORY|O_CLOEXEC); if(fd<0) return -1;
    char path[DP_PATH]; if(join(path,root,relative)) { close(fd); return -1; }
    char *at=path+1;
    while(*at) {
        char *slash=strchr(at,'/'); if(slash) *slash=0;
        /* Windows media are case insensitive. Resolve one unique spelling;
         * case-colliding host files are rejected, never picked randomly. */
        char actual[256]; actual[0]=0;
        int duplicate=0,scan_fd=dup(fd); DIR *directory=scan_fd>=0?fdopendir(scan_fd):NULL;
        if(!directory) { if(scan_fd>=0) close(scan_fd); close(fd); return -1; }
        struct dirent *entry;
        while((entry=readdir(directory))) if(equal(entry->d_name,at)) { if(actual[0]) duplicate=1; else snprintf(actual,sizeof(actual),"%s",entry->d_name); }
        int closed=closedir(directory);
        if(closed || duplicate || !actual[0]) { close(fd); if(!closed) errno=duplicate?EINVAL:ENOENT; return -1; }
        int next=openat(fd,actual,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|(slash?O_DIRECTORY:0));
        int saved=errno; close(fd); errno=saved; if(next<0) return -1; fd=next;
        if(!slash) break;
        at=slash+1;
    }
#else
    char path[DP_PATH]; if(join(path,root,relative) || no_links(path,0)) return -1;
    int fd=open(path,O_RDONLY|O_CLOEXEC); if(fd<0) return -1;
#endif
    struct stat st; if(fstat(fd,&st) || !S_ISREG(st.st_mode)) { close(fd); errno=EINVAL; return -1; } return fd;
}
struct media_stream { int fd;struct ciuki_pack_stream stream; };
static void *media_alloc(void *ctx,uint32_t bytes)
{ (void)ctx;return malloc(bytes); }
static void media_release(void *ctx,void *memory,uint32_t bytes)
{ (void)ctx;(void)bytes;free(memory); }
static int media_read(void *ctx,uint32_t at,void *out,uint32_t bytes)
{
    struct media_stream *m=ctx;
    if(fault("read") || lseek(m->fd,at,SEEK_SET)<0) return -1;
    uint8_t *p=out;while(bytes) { ssize_t n=read(m->fd,p,bytes);if(n<=0) return -1;p+=n;bytes-=(uint32_t)n; }
    return 0;
}
/* limit: ndp_file_limit of the package file (round 16: an INF has none). */
static struct media_stream *media_open(const char *root,const char *name,uint32_t limit)
{
    char archive[192];const char *member;
    int selection=ciuki_pack_source_path(name,archive,&member);
    if(selection<0) { errno=EINVAL;return NULL; }
    int fd=source_open(root,archive);
    if(fd<0 && errno==ENOENT && !selection) {
        char compressed[192];size_t n=strlen(name);
        if(!n || n>=sizeof(compressed)) { errno=EINVAL;return NULL; }
        memcpy(compressed,name,n+1);compressed[n-1]='_';fd=source_open(root,compressed);
    }
    if(fd<0) return NULL;
    struct media_stream *m=malloc(sizeof(*m));if(!m) { close(fd);errno=ENOMEM;return NULL; }
    m->fd=fd;struct stat st;
    if(fstat(fd,&st) || st.st_size<=0 || (uint64_t)st.st_size>limit ||
       ciuki_pack_stream_init_limit(&m->stream,(uint32_t)st.st_size,media_read,m,member,media_alloc,media_release,NULL,limit)) {
        close(fd);free(m);errno=EINVAL;return NULL;
    }
    return m;
}
static int media_close(struct media_stream *m,int result)
{
    uint8_t extra;
    if(!result && (lseek(m->fd,m->stream.source_bytes,SEEK_SET)<0 || read(m->fd,&extra,1)!=0)) result=-EIO;
    if(close(m->fd) && !result) result=-EIO;free(m);return result;
}
struct fetch_output { uint8_t *out;uint32_t at,bytes; };
static int fetch_write(void *ctx,const void *data,uint32_t bytes)
{
    struct fetch_output *f=ctx;if(bytes>f->bytes-f->at) return -1;
    memcpy(f->out+f->at,data,bytes);f->at+=bytes;return 0;
}
static int fetch(void *ctx,const char *name,uint8_t **out,size_t *length)
{
    /* An INF the parser reads (round 16, lead decision 2): bounded only by
     * memory; a failed allocation is a clean -ENOMEM. */
    *out=NULL;*length=0;struct media_stream *m=media_open(ctx,name,NDP_INF_LIMIT);if(!m) return -errno;
    struct fetch_output f={.bytes=m->stream.bytes};f.out=malloc(f.bytes);
    int e=f.out?ciuki_pack_stream_copy(&m->stream,fetch_write,&f):-ENOMEM;
    e=media_close(m,e);if(e) { free(f.out);return e; }*out=f.out;*length=f.at;return 0;
}
/* fx-ndis round 30: the machine's INI file an Ini2Reg entry names, by its
 * Win32 path (drive C: is the VFS root, another drive /mnt/<letter>, the
 * inverse of dp_win32_path), read whole: bounded by memory, as SetupX's
 * profile API reads it. -ENOENT when it is not there. */
static int machine_ini(void *ctx,const char *win32,uint8_t **out,size_t *length)
{
    (void)ctx;*out=NULL;*length=0;
    char d=(char)(win32[0]&~32),native[DP_PATH],utf8[DP_PATH];
    if(d<'A' || d>'Z' || win32[1]!=':' || win32[2]!='\\') return -EINVAL;
    if(!ciuki_reg_name_convert(win32+2,0,utf8,sizeof(utf8))) return -EINVAL;
    for(char *c=utf8;*c;c++) if(*c=='\\') *c='/';
    char mount[8]="";
    if(d!='C') snprintf(mount,sizeof(mount),"/mnt/%c",(char)(d|32));
    if(snprintf(native,sizeof(native),"%s%s",mount,utf8)>=(int)sizeof(native)) return -ENAMETOOLONG;
    int fd=open(native,O_RDONLY|O_CLOEXEC);
    if(fd<0) return errno==ENOENT || errno==ENOTDIR?-ENOENT:-errno;
    struct stat st;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || (uint64_t)st.st_size>NDP_INF_LIMIT) { close(fd);return -EINVAL; }
    size_t bytes=(size_t)st.st_size,at=0;uint8_t *data=malloc(bytes?bytes:1);
    if(!data) { close(fd);return -ENOMEM; }
    while(at<bytes) {
        ssize_t n=read(fd,data+at,bytes-at);
        if(n<=0) { free(data);close(fd);return n<0?-errno:-EIO; }
        at+=(size_t)n;
    }
    close(fd);*out=data;*length=bytes;return 0;
}
struct hash_output { struct sha256_ctx hash;uint32_t at;int fd;uint8_t dos[64],pe[94]; };
static int hash_write(void *ctx,const void *data,uint32_t bytes)
{
    struct hash_output *h=ctx;
    if(h->at<sizeof(h->dos)) {
        size_t n=sizeof(h->dos)-h->at;if(n>bytes) n=bytes;memcpy(h->dos+h->at,data,n);
    }
    if(h->at+bytes>=sizeof(h->dos)) {
        uint32_t offset=(uint32_t)h->dos[60]|((uint32_t)h->dos[61]<<8)|((uint32_t)h->dos[62]<<16)|((uint32_t)h->dos[63]<<24);
        if(offset<=UINT32_MAX-sizeof(h->pe)) {
            uint32_t start=h->at>offset?h->at:offset,end=h->at+bytes;
            if(end>offset+sizeof(h->pe)) end=offset+sizeof(h->pe);
            if(end>start) memcpy(h->pe+start-offset,(const uint8_t *)data+start-h->at,end-start);
        }
    }
    if(h->fd>=0) {
        const uint8_t *p=data;uint32_t left=bytes;
        while(left) { if(fault("write")) return -1;ssize_t n=write(h->fd,p,left);if(n<=0) return -1;p+=n;left-=(uint32_t)n; }
    }
    sha256_update(&h->hash,data,bytes);h->at+=bytes;return 0;
}
static int hash_file(const char *root,const char *name,uint32_t limit,uint32_t *size,uint8_t hash[32],int binary)
{
    struct media_stream *m=media_open(root,name,limit);if(!m) return -errno;
    struct hash_output h={.fd=-1};sha256_init(&h.hash);
    int e=ciuki_pack_stream_copy(&m->stream,hash_write,&h);
    /* Capture only DOS and PE header intersections, even for a large DOS stub. */
    if(!e && binary) {
        uint32_t at=(uint32_t)h.dos[60]|((uint32_t)h.dos[61]<<8)|((uint32_t)h.dos[62]<<16)|((uint32_t)h.dos[63]<<24);
        if(h.at<64 || h.dos[0]!='M' || h.dos[1]!='Z' || at>h.at || h.at-at<94) e=-EINVAL;
        else { const uint8_t *pe=h.pe;
            /* fx-ndis round 33: or a Windows 9x VxD (LE header, operating
             * system 4, a VxD module type: le.h), which the importer has
             * checked as the host loads it (driver_pack.c win9x_vxd). */
            if(pe[0]=='L' && pe[1]=='E') {
                uint32_t type=((uint32_t)pe[16]|(uint32_t)pe[17]<<8|(uint32_t)pe[18]<<16|(uint32_t)pe[19]<<24)&0x38000u;
                if(pe[10]!=4 || pe[11] || (type!=0x28000u && type!=0x38000u)) e=-EINVAL;
            } else if(memcmp(pe,"PE\0\0",4) || pe[4]!=0x4c || pe[5]!=1 || pe[24]!=0x0b || pe[25]!=1 || pe[92]!=1 || pe[93]) e=-EINVAL;
        }
    }
    *size=h.at;sha256_final(&h.hash,hash);return media_close(m,e);
}
int dp_machine_language(const char *path,uint32_t *language)
{
    if(!path || !language || path[0]!='/' || strlen(path)>=DP_PATH) return -EINVAL;
    char folder[DP_PATH];strcpy(folder,path);char *name=strrchr(folder,'/');
    if(!name || !name[1]) return -EINVAL;
    char leaf[64];if(strlen(name+1)>=sizeof(leaf)) return -ENAMETOOLONG;
    strcpy(leaf,name+1);if(name==folder) name[1]=0;else *name=0;
    int fd=source_open(folder,leaf);
    if(fd<0) { if(errno!=ENOENT) return -errno;*language=0x0409u;return 0; }
    struct regional region;reg_defaults(&region,0);
    struct stat st;int error=0;
    if(fstat(fd,&st)) error=-errno;
    else if(st.st_size<0 || (uint64_t)st.st_size>REG_FILE_MAX) error=-EFBIG;
    char bytes[512],line[160];size_t used=0,total=0;int long_line=0;
    while(!error) {
        if(fault("locale-read")) { error=-EIO;break; }
        ssize_t n=read(fd,bytes,sizeof(bytes));if(n<0) { error=-errno;break; }
        if(!n) { if(total!=(uint64_t)st.st_size) error=-EIO;break; }
        total+=(size_t)n;if(total>REG_FILE_MAX) { error=-EFBIG;break; }
        for(ssize_t i=0;i<n;i++) {
            if(!bytes[i]) { error=-EILSEQ;break; }
            if(bytes[i]=='\n') {
                if(!long_line) { line[used]=0;reg_line(&region,line); }
                used=0;long_line=0;
            } else if(used+1<sizeof(line)) line[used++]=bytes[i];else long_line=1;
        }
    }
    if(!error && used && !long_line) { line[used]=0;reg_line(&region,line); }
    if(close(fd) && !error) error=-errno;
    if(!error) *language=region.italian?0x0410u:0x0409u;
    return error;
}
/* Round 18: the deepest folder two absolute paths share (whole components). */
static void common_folder(const char *a,const char *b,char out[DP_PATH])
{
    size_t i=0,last=0;
    while(a[i] && a[i]==b[i]) { if(a[i]=='/') last=i; i++; }
    if((!a[i] || a[i]=='/') && (!b[i] || b[i]=='/')) last=i;
    if(!last) { strcpy(out,"/");return; }
    memcpy(out,a,last);out[last]=0;
}
/* path below folder (folder is path itself or one of its parents). */
static const char *below(const char *path,const char *folder)
{
    size_t n=strcmp(folder,"/")?strlen(folder):0;
    return path[n]=='/'?path+n+1:path+n;
}
static int rebase(char out[192],const char *base,const char *name)
{
    int n=snprintf(out,192,"%s%s%s",base,*base?"/":"",name);
    return n<0 || n>=192 || !ndp_source_relative(out)?-ENAMETOOLONG:0;
}
int dp_preview(struct dp_plan *plan,const char *root,const char *inf,const struct ndp_device *dev,char reason[160])
{ return dp_preview_media(plan,root,inf,dev,NULL,DP_MEDIA_CANCELLED,reason); }
/* fx-ndis round 27: with child IDs (hardware non-NULL), the INF is
 * previewed for a bus driver's child device (dp_parse_child_media). */
static int preview_media(struct dp_plan *plan,const char *root,const char *inf,const struct ndp_device *dev,
                         const char *hardware,const char *compatible,const char *component,const struct dp_root_model *root_model,unsigned instance,
                         const char *disk,unsigned media_flags,char reason[160]);
int dp_preview_media(struct dp_plan *plan,const char *root,const char *inf,const struct ndp_device *dev,const char *disk,
                     unsigned media_flags,char reason[160])
{ return preview_media(plan,root,inf,dev,NULL,NULL,NULL,NULL,0,disk,media_flags,reason); }
int dp_preview_root_media(struct dp_plan *plan,const char *root,const char *inf,unsigned instance,const struct dp_root_model *model,
                          const char *disk,unsigned flags,char reason[160])
{
    static const struct ndp_device none;
    if(!model || !model->id[0] || !model->manufacturer[0]) return -EINVAL;
    return preview_media(plan,root,inf,&none,NULL,NULL,NULL,model,instance,disk,flags,reason);
}
/* fx-ndis round 31 (lead decision 3): a component INF's model by its
 * component ID (Network control panel, Add > Have Disk). */
int dp_preview_component(struct dp_plan *plan,const char *root,const char *inf,const char *component,char reason[160])
{
    static const struct ndp_device none;
    if(!component || !*component) { snprintf(reason,160,"%s",_("No model of the INF has that component ID."));return -EINVAL; }
    return preview_media(plan,root,inf,&none,NULL,NULL,component,NULL,0,NULL,0,reason);
}
/* fx-ndis round 32: driver_pack.h. */
int dp_preview_installed(struct dp_plan *plan,const char *store,const struct ndp_manifest *installed,char reason[160])
{
    if(!plan || !installed || !reason || !ndp_root_kind(installed->tail.kind) || root_ok(store) || !ndp_component(installed->package)) {
        if(reason) snprintf(reason,160,_("Invalid driver package location or selection."));
        return -EINVAL;
    }
    char folder[DP_PATH];if(join(folder,store,installed->package)) return -errno;
    /* The INF exactly as installed: its record's language, its media
     * (DIRID 1 unchanged), its component ID. */
    char component[sizeof(installed->hardware_id)+1]={0};memcpy(component,installed->hardware_id,sizeof(installed->hardware_id));
    dp_set_ini_reader(machine_ini,NULL);
    int r=dp_parse_component_media(plan,installed->inf,component,2,installed->language,installed->media[0]?installed->media:NULL,
                                   DP_PARSE_NT_ONLY,fetch,folder,reason);
    if(r) return r;
    const struct ndp_manifest *m=&plan->manifest;
    if(strcmp(m->package,installed->package) || m->file_count!=installed->file_count || m->tail.kind!=installed->tail.kind) {
        snprintf(reason,160,_("The installed package no longer matches its INF. Install it again from its media."));return -EILSEQ;
    }
    /* Each file from the store copy, under its own name (the store keeps
     * them flat), identical to the installed one. */
    for(unsigned i=0;i<m->file_count;i++) {
        struct ndp_file *file=&plan->manifest.files[i];const struct ndp_file *was=&installed->files[i];
        uint32_t bytes;uint8_t hash[32];
        if(strcmp(file->name,was->name) || hash_file(folder,file->name,ndp_file_limit(file->name),&bytes,hash,i==m->binary) ||
           bytes!=was->bytes || memcmp(hash,was->hash,32)) {
            snprintf(reason,160,_("The installed package's files changed. Install it again from its media."));return -EILSEQ;
        }
        file->bytes=bytes;memcpy(file->hash,hash,32);
        snprintf(plan->source[i],sizeof(plan->source[i]),"%s",file->name);plan->cabinet[i][0]=0;plan->cabinet_only[i]=0;
    }
    snprintf(plan->root,sizeof(plan->root),"%s",folder);
    ndp_seal(&plan->manifest);reason[0]=0;return 0;
}
int dp_preview_child_media(struct dp_plan *plan,const char *root,const char *inf,const struct ndp_device *dev,
                           const char *hardware,const char *compatible,const char *disk,unsigned media_flags,char reason[160])
{
    if(!hardware) { snprintf(reason,160,"%s",_("No model matches the child device's IDs."));return -EINVAL; }
    return preview_media(plan,root,inf,dev,hardware,compatible,NULL,NULL,0,disk,media_flags,reason);
}
static int preview_media(struct dp_plan *plan,const char *root,const char *inf,const struct ndp_device *dev,
                         const char *hardware,const char *compatible,const char *component,const struct dp_root_model *root_model,unsigned instance,
                         const char *disk,unsigned media_flags,char reason[160])
{
    if(root_ok(root) || !ndp_source_relative(inf)) { snprintf(reason,160,_("Select a local folder or mounted CD with safe INF paths.")); return -EINVAL; }
    char folder[DP_PATH]; if(strlen(root)>=sizeof(folder)) return -ENAMETOOLONG; strcpy(folder,root);
    const char *name=strrchr(inf,'/'); char prefix[192]="";
    if(name) { size_t n=(size_t)(name-inf); if(n>=sizeof(prefix)) return -ENAMETOOLONG; memcpy(prefix,inf,n); prefix[n]=0; if(join(folder,root,prefix)) return -errno; name++; }
    else name=inf;
    uint32_t language;int r=dp_machine_language(REG_FILE,&language);
    if(r) { snprintf(reason,160,_("Cannot read the system locale for INF installation."));return r; }
    /* fx-ndis round 17 (lead decision 1): DIRID 1 is this folder, as Win32
     * names it. A folder Win32 cannot name in the system code page has no
     * DIRID 1 (an INF that uses it is refused with the DIRID named). */
    char media[NDP_MEDIA];if(dp_win32_path(folder,media,sizeof(media))) media[0]=0;
    /* Round 17 (lead decision 3): the Windows 98 install of a Windows 4 INF
     * when its files are on the media, else its NT install. Round 18 (lead
     * decision 1): a missing Windows 98 file is first asked for as Windows
     * 98 Setup asks (DP_NEED_MEDIA); the location the user gives is where
     * the missing files are read (Wine 10.0 setupapi queue.c: the NEEDMEDIA
     * path becomes the disk's root for its later files); the NT install is
     * used when the user cancels. */
    dp_set_ini_reader(machine_ini,NULL);   /* round 30: Ini2Reg reads the machine's INI files */
    int disk_ok=disk && *disk && !root_ok(disk);
    char missing[160]="";uint8_t from_disk[NDP_FILES];
    for(unsigned flags=0;;flags=DP_PARSE_NT_ONLY) {
        r=root_model?dp_parse_root_media(plan,name,instance,root_model->id,root_model->manufacturer,2,language,media,flags,fetch,folder,reason):
          component?dp_parse_component_media(plan,name,component,2,language,media,flags,fetch,folder,reason):
          hardware?(ndp_device_nonpci(dev)?dp_parse_nonpci_media(plan,name,dev,hardware,compatible,2,language,media,flags,fetch,folder,reason):
                    dp_parse_child_media(plan,name,dev,hardware,compatible,2,language,media,flags,fetch,folder,reason)):
                   dp_parse_media(plan,name,dev,2,language,media,flags,fetch,folder,reason);
        /* No NT install either: the Windows 98 install's missing file. */
        if(r==-EINVAL && flags && !plan->nt_alternative) { snprintf(reason,160,"%s",missing);return r; }
        if(r) return r;
        int retry=0;memset(from_disk,0,sizeof(from_disk));
        for(unsigned i=0;i<plan->manifest.file_count;i++) {
            struct ndp_file *file=&plan->manifest.files[i];
            uint32_t bytes; uint8_t hash[32];
            int e=plan->cabinet_only[i]?-ENOENT:hash_file(folder,plan->source[i],ndp_file_limit(plan->manifest.files[i].name),&bytes,hash,i==plan->manifest.binary);
            if(e==-ENOENT && plan->cabinet[i][0]) {
                e=hash_file(folder,plan->cabinet[i],ndp_file_limit(plan->manifest.files[i].name),&bytes,hash,i==plan->manifest.binary);
                if(!e) strcpy(plan->source[i],plan->cabinet[i]);
                else if(e==-ENOENT) {
                    /* The declared cabinet may be in the disk path or at the
                     * distribution root. Resolve only these two named places. */
                    char archive[192],candidate[192];const char *member;
                    if(ciuki_pack_source_path(plan->cabinet[i],archive,&member)==1) {
                        const char *base=strrchr(archive,'/');
                        if(base && snprintf(candidate,sizeof(candidate),"%s/%s",base+1,member)<(int)sizeof(candidate)) {
                            e=hash_file(folder,candidate,ndp_file_limit(plan->manifest.files[i].name),&bytes,hash,i==plan->manifest.binary);
                            if(!e) strcpy(plan->source[i],candidate);
                        }
                    }
                }
            }
            if(e==-ENOENT && !flags && plan->win98) {
                /* Round 18: the disk location the user gave, the file's
                 * declared path below it, then its name alone. */
                const char *leaf=strrchr(plan->source[i],'/');leaf=leaf?leaf+1:plan->source[i];
                if(disk_ok) {
                    e=hash_file(disk,plan->source[i],ndp_file_limit(file->name),&bytes,hash,i==plan->manifest.binary);
                    if(!e) from_disk[i]=1;
                    else if(e==-ENOENT && leaf!=plan->source[i]) {
                        e=hash_file(disk,leaf,ndp_file_limit(file->name),&bytes,hash,i==plan->manifest.binary);
                        if(!e) { memmove(plan->source[i],leaf,strlen(leaf)+1);from_disk[i]=1; }
                    }
                }
                if(e==-ENOENT && (media_flags&DP_MEDIA_CANCELLED)) {
                    snprintf(missing,sizeof(missing),_("Invalid, unsafe or oversized dependency: %.64s"),plan->source[i]);retry=1;break;
                }
                if(e==-ENOENT) {
                    snprintf(plan->need_file,sizeof(plan->need_file),"%s",leaf);
                    snprintf(plan->need_disk,sizeof(plan->need_disk),"%s",plan->disk[i]);
                    snprintf(plan->need_path,sizeof(plan->need_path),"%s",disk && *disk?disk:folder);
                    snprintf(reason,160,_("The Windows 98 file %.64s is not on the installation media."),leaf);
                    return DP_NEED_MEDIA;
                }
            }
            if(e || (plan->source_size[i] && plan->source_size[i]!=bytes)) { snprintf(reason,160,_("Invalid, unsafe or oversized dependency: %.64s"),plan->source[i]); return -EINVAL; }
            if(file->bytes && (file->bytes!=bytes || memcmp(file->hash,hash,32))) { snprintf(reason,160,_("Source INF changed during selection; select the package again.")); return -EINVAL; }
            file->bytes=bytes; memcpy(file->hash,hash,32);
            if(*prefix && !from_disk[i]) { char source[192]; if(snprintf(source,sizeof(source),"%s/%s",prefix,plan->source[i])>=(int)sizeof(source)) return -ENAMETOOLONG; strcpy(plan->source[i],source); }
        }
        if(!retry) break;
    }
    /* Round 18: every source relative to one folder, the installation's
     * root (the transaction reads root/source as the user). */
    snprintf(plan->root,sizeof(plan->root),"%s",root);
    int any=0;for(unsigned i=0;i<plan->manifest.file_count;i++) any|=from_disk[i];
    if(any) {
        char common[DP_PATH];common_folder(root,disk,common);
        const char *root_part=below(root,common),*disk_part=below(disk,common);
        for(unsigned i=0;i<plan->manifest.file_count;i++) {
            char source[192];
            if(rebase(source,from_disk[i]?disk_part:root_part,plan->source[i])) {
                snprintf(reason,160,_("The Windows 98 files' location and the INF folder are too far apart; copy them into one folder."));
                return -ENAMETOOLONG;
            }
            strcpy(plan->source[i],source);
        }
        strcpy(plan->root,common);
    }
    ndp_seal(&plan->manifest); snprintf(reason,160,"%s",plan->manifest.reason); return 0;
}
static int scan(const char *root,const char *prefix,char names[][192],unsigned cap,unsigned *count,unsigned *entries,unsigned depth)
{
    if(depth>8) return -E2BIG;
    char path[DP_PATH]; if(*prefix ? join(path,root,prefix) : (strcpy(path,root),0)) return -errno;
    if(no_links(path,1)) return -errno;
    DIR *dir=opendir(path); if(!dir) return -errno;
    int result=0; struct dirent *de;
    while((de=readdir(dir))) {
        if(ciuki_walk_entry_view(de)) continue;
        if(!strcmp(de->d_name,".") || !strcmp(de->d_name,"..")) continue;
        if(++*entries>4096) { result=-E2BIG; break; }
        if(!ndp_component(de->d_name)) continue;
        char relative[192]; if(snprintf(relative,sizeof(relative),"%s%s%s",prefix,*prefix?"/":"",de->d_name)>=(int)sizeof(relative) || join(path,root,relative)) { result=-ENAMETOOLONG; break; }
        struct stat st;
#ifdef DP_NATIVE_VFS
        if(stat(path,&st)) { result=-errno; break; }
#else
        if(lstat(path,&st)) { result=-errno; break; }
#endif
        if(S_ISDIR(st.st_mode)) { result=scan(root,relative,names,cap,count,entries,depth+1); if(result) break; }
        else if(S_ISREG(st.st_mode)) {
            const char *ext=strrchr(de->d_name,'.'); if(!ext || !equal(ext,".inf")) continue;
            if(*count==cap) { result=-E2BIG; break; } strcpy(names[(*count)++],relative);
        }
    }
    if(closedir(dir) && !result) result=-errno;
    return result;
}
static int order(const void *a,const void *b) { return strcmp(a,b); }
int dp_scan(const char *root,char names[][192],unsigned cap)
{
    if(root_ok(root)) return -errno;
    unsigned count=0,entries=0; int r=scan(root,"",names,cap,&count,&entries,0);
    if(r) return r;
    qsort(names,count,sizeof(names[0]),order); return (int)count;
}
static int write_all(int fd,const void *bytes,size_t length)
{
    const uint8_t *p=bytes;
    while(length) { if(fault("write")) return -1; ssize_t n=write(fd,p,length); if(n<=0) return -1; p+=n; length-=(size_t)n; }
    return 0;
}
static int write_file_pair(const char *dir,const char *name,const void *bytes,size_t length,const void *tail,size_t extra)
{
    char path[DP_PATH]; if(join(path,dir,name) || fault("create")) return -1;
    int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600); if(fd<0) return -1;
    int r=write_all(fd,bytes,length); if(!r) r=write_all(fd,tail,extra);
    if(!r && (fault("fsync") || fsync(fd))) r=-1;
    if(close(fd)) r=-1;
    return r;
}
static int write_file(const char *dir,const char *name,const void *bytes,size_t length)
{ return write_file_pair(dir,name,bytes,length,NULL,0); }
static int copy_named(const char *source,const char *relative,const char *stage,const char *name,const struct ndp_file *file,
                      int remove_failed)
{
    struct media_stream *m=media_open(source,relative,ndp_file_limit(file->name));if(!m) return -1;
    char path[DP_PATH]; int to=-1,r=-1;
    if(join(path,stage,name) || fault("create")) goto done;
    to=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600); if(to<0) goto done;
    struct hash_output h={.fd=to};uint8_t hash[32];sha256_init(&h.hash);
    if(m->stream.bytes!=file->bytes || ciuki_pack_stream_copy(&m->stream,hash_write,&h)) goto done;
    sha256_final(&h.hash,hash);
    if(h.at!=file->bytes || memcmp(hash,file->hash,32) || fault("fsync") || fsync(to)) goto done;
    r=0;
 done:
    r=media_close(m,r);
    if(to>=0 && close(to)) r=-1;
    /* Only a file this call created is removed (round 13 extraction). */
    if(r && to>=0 && remove_failed && unlink(path) && errno!=ENOENT) r=-1;
    return r;
}
static int copy_file(const char *source,const char *relative,const char *stage,const struct ndp_file *file)
{ return copy_named(source,relative,stage,file->name,file,0); }
/* fx-ndis round 13: the verified bytes of package file i, read from the
 * selected media exactly as staging reads them (a plain, compressed or
 * cabinet source), into dir/name, created exclusively. A copy whose size or
 * SHA-256 differs from the manifest is removed again. */
int dp_extract_verified(const struct dp_plan *plan,unsigned i,const char *root,const char *dir,const char *name)
{
    if(!plan || i>=plan->manifest.file_count || !name || !ndp_long_name(name) ||
       !memchr(plan->source[i],0,sizeof(plan->source[i])) || !ndp_source_relative(plan->source[i]) || root_ok(root)) return -EINVAL;
    char path[DP_PATH];if(join(path,dir,name)) return -ENAMETOOLONG;
    errno=0;
    if(!copy_named(root,plan->source[i],dir,name,&plan->manifest.files[i],1)) return 0;
    return errno?-errno:-EIO;
}
int dp_extract_installed(const struct ndp_manifest *installed,unsigned i,const char *store,const char *dir,const char *name)
{
    if(!installed || i>=installed->file_count || !name || !ndp_long_name(name) || !ndp_root_kind(installed->tail.kind) ||
       !ndp_component(installed->package) || !ndp_source_relative(installed->files[i].name) || root_ok(store)) return -EINVAL;
    char folder[DP_PATH],path[DP_PATH];
    if(join(folder,store,installed->package) || join(path,dir,name)) return -ENAMETOOLONG;
    errno=0;
    if(!copy_named(folder,installed->files[i].name,dir,name,&installed->files[i],1)) return 0;
    return errno?-errno:-EIO;
}
struct read_context { const char *directory; };
static int reader(void *ctx,const char *name,uint32_t offset,void *out,size_t cap,size_t *got)
{
    struct read_context *c=ctx; int fd=source_open(c->directory,name); if(fd<0) return -errno;
    ssize_t n=pread(fd,out,cap,offset); int r=n<0 ? -errno : 0; if(!r) *got=(size_t)n;
    if(close(fd) && !r) r=-errno;
    return r;
}
static int cleanup(const char *dir,const struct ndp_manifest *m)
{
    int r=0; char path[DP_PATH];
    for(unsigned i=0;i<m->file_count;i++) { if(join(path,dir,m->files[i].name)) return -1; if(fault("unlink") || (unlink(path) && errno!=ENOENT)) r=-1; }
    if(join(path,dir,"registry.ndp")) return -1;
    if(fault("unlink") || (unlink(path) && errno!=ENOENT)) r=-1;
    /* Retain the validated inventory if a dependency could not be removed. */
    if(r) return r;
    if(join(path,dir,"transaction.ndp")) return -1;
    if(fault("unlink") || (unlink(path) && errno!=ENOENT)) return -1;
    if(join(path,dir,"manifest.ndp")) return -1;
    if(fault("unlink") || (unlink(path) && errno!=ENOENT)) return -1;
    if(fault("rmdir") || rmdir(dir)) r=-1;
    return r;
}
/* A record allocated at its own length (fx-ndis round 15: v9; a v1-v8
 * file is converted, ndp_load). */
static struct ndp_manifest *load_new(const char *dir,const char *name,int *error)
{
    struct read_context ctx={dir};
    return ndp_load_malloc(name,reader,&ctx,error);
}
/* The package of dev: its directory and its manifest (malloc'ed, *m). */
static int device_package_kind(const struct ndp_device *dev,int child,const char *store,char out[DP_PATH],struct ndp_manifest **m,int removed)
{
    *m=NULL;
    if(root_ok(store)) return -errno;
    DIR *dir=opendir(store); if(!dir) return -errno;
    struct dirent *de; int found=0,r=0; char candidate[DP_PATH];
    while((de=readdir(dir))) {
        size_t len=strlen(de->d_name);
        int tombstone=len>7 && !strcmp(de->d_name+len-7,".remove");
        if(!ndp_component(de->d_name) || strstr(de->d_name,".stage") || tombstone!=removed) continue;
        if(join(candidate,store,de->d_name)) { r=-errno; break; }
        int e;struct ndp_manifest *c=load_new(candidate,"manifest.ndp",&e);
        if(!c) { if(e==-ENOMEM) { r=e;break; } continue; }
        /* fx-ndis round 27: a device's package is its function's; a child
         * package (a bus driver's child device) is not it. Round 28: child
         * selects the package installed on the function's child device. */
        /* Round 31: child NDP_KIND_PROTOCOL or NDP_KIND_VIRTUAL selects the
         * component of that kind (all-zero device). */
        /* Round 32: a bus package installed on a devnode below the
         * function (ndp_child_bus) is neither: its row names it. */
        int match=!memcmp(&c->device,dev,sizeof(*dev)) &&
                  (ndp_root_kind((uint32_t)child)?c->tail.kind==(uint32_t)child:
                   !ndp_root_kind(c->tail.kind) && !ndp_child_bus(c->tail.kind,c->hardware_id) &&
                   (c->tail.kind==NDP_KIND_CHILD)==!!child);free(c);
        if(!match) continue;
        if(found++) { r=-EEXIST; break; } strcpy(out,candidate);
    }
    if(closedir(dir) && !r) r=-errno;
    if(r) return r;
    if(!found) return -ENOENT;
    *m=load_new(out,"manifest.ndp",&r);
    return *m?0:r;
}
static int device_package(const struct ndp_device *dev,const char *store,char out[DP_PATH],struct ndp_manifest **m,int removed)
{ return device_package_kind(dev,0,store,out,m,removed); }
/* fx-ndis round 31: the component models of one INF of the folder root. */
int dp_folder_component_models(const char *root,const char *inf,const char *class_name,struct dp_model *out,unsigned cap,char reason[160])
{
    if(root_ok(root) || !ndp_source_relative(inf)) { snprintf(reason,160,_("Select a local folder or mounted CD with safe INF paths.")); return -EINVAL; }
    char folder[DP_PATH];if(strlen(root)>=sizeof(folder)) return -ENAMETOOLONG;strcpy(folder,root);
    const char *name=strrchr(inf,'/');char prefix[192]="";
    if(name) { size_t n=(size_t)(name-inf);if(n>=sizeof(prefix)) return -ENAMETOOLONG;memcpy(prefix,inf,n);prefix[n]=0;if(join(folder,root,prefix)) return -errno;name++; }
    else name=inf;
    return dp_component_models(name,class_name,2,fetch,folder,out,cap,reason);
}
int dp_folder_root_models(const char *root,const char *inf,struct dp_root_model **out,char reason[160])
{
    if(!out) return -EINVAL;
    *out=NULL;
    if(root_ok(root) || !ndp_source_relative(inf)) { snprintf(reason,160,_("Select a local folder or mounted CD with safe INF paths."));return -EINVAL; }
    char folder[DP_PATH];if(strlen(root)>=sizeof(folder)) return -ENAMETOOLONG;strcpy(folder,root);
    const char *name=strrchr(inf,'/');char prefix[192]="";
    if(name) { size_t n=(size_t)(name-inf);if(n>=sizeof(prefix)) return -ENAMETOOLONG;memcpy(prefix,inf,n);prefix[n]=0;if(join(folder,root,prefix)) return -errno;name++; }
    else name=inf;
    return dp_root_models(name,2,fetch,folder,out,reason);
}
/* fx-ndis round 31: driver_pack.h. Bounded by the store's own entries. */
int dp_installed_all(const char *store,struct ndp_manifest ***out)
{
    if(!out) return -EINVAL;
    *out=NULL;
    if(root_ok(store)) return errno==ENOENT?0:-errno;
    DIR *dir=opendir(store);if(!dir) return errno==ENOENT?0:-errno;
    struct dirent *de;unsigned n=0,cap=0;int r=0;char candidate[DP_PATH];struct ndp_manifest **list=NULL;
    while((de=readdir(dir))) {
        size_t len=strlen(de->d_name);int error;
        if(!ndp_component(de->d_name) || strstr(de->d_name,".stage") || (len>7 && !strcmp(de->d_name+len-7,".remove"))) continue;
        struct ndp_manifest *m=join(candidate,store,de->d_name)?NULL:load_new(candidate,"manifest.ndp",&error);
        if(!m) continue;
        if(n==cap) {
            unsigned grow=cap?cap*2:8;struct ndp_manifest **bigger=realloc(list,grow*sizeof(*list));
            if(!bigger) { free(m);r=-ENOMEM;break; }
            list=bigger;cap=grow;
        }
        list[n++]=m;
    }
    if(closedir(dir) && !r) r=-errno;
    if(r) { for(unsigned i=0;i<n;i++) free(list[i]);free(list);return r; }
    *out=list;return (int)n;
}
int dp_catalog(const char *store,struct dp_entry *out,unsigned capacity)
{
    if(root_ok(store)) return errno==ENOENT ? 0 : -errno;
    DIR *dir=opendir(store); if(!dir) return errno==ENOENT ? 0 : -errno;
    struct dirent *de; unsigned n=0; char candidate[DP_PATH];
    while(n<capacity && (de=readdir(dir))) {
        size_t len=strlen(de->d_name);int error;
        if(!ndp_component(de->d_name) || strstr(de->d_name,".stage") || (len>7 && !strcmp(de->d_name+len-7,".remove"))) continue;
        struct ndp_manifest *m=join(candidate,store,de->d_name)?NULL:load_new(candidate,"manifest.ndp",&error);
        if(!m) continue;
        struct dp_entry e; ciuki_ansi_label_utf8(m->name,sizeof(m->name),e.name,sizeof(e.name)); snprintf(e.service,sizeof(e.service),"%s",m->service);
        free(m);
        unsigned k=n++; while(k && strcmp(out[k-1].name,e.name)>0) { out[k]=out[k-1]; k--; }
        out[k]=e;
    }
    if(closedir(dir)) return -errno;
    return (int)n;
}
int dp_installed(const struct ndp_device *dev,const char *store)
{
    struct ndp_manifest *m; char path[DP_PATH]; int r=device_package(dev,store,path,&m,0); free(m); return r;
}
/* out has room for capacity bytes (a struct dp_plan's manifest:
 * DP_MANIFEST_CAPACITY); -E2BIG when the installed record is longer. */
int dp_details(const struct ndp_device *dev,const char *store,struct ndp_manifest *out,size_t capacity)
{
    if(!dev || !out || capacity<sizeof(*out)) return -EINVAL;
    struct ndp_manifest *m;char path[DP_PATH];int r=device_package(dev,store,path,&m,0);
    size_t bytes=r?0:m->size;
    if(!r && bytes>capacity) r=-E2BIG;
    if(!r) memcpy(out,m,bytes);
    free(m);return r;
}
struct ndp_manifest *dp_installed_manifest(const struct ndp_device *dev,const char *store,int *error)
{ return dp_installed_manifest_child(dev,0,store,error); }
struct ndp_manifest *dp_installed_manifest_kind(const struct ndp_device *dev,uint32_t kind,const char *store,int *error)
{ return dp_installed_manifest_child(dev,ndp_root_kind(kind)?(int)kind:kind==NDP_KIND_CHILD,store,error); }
struct ndp_manifest *dp_installed_manifest_child(const struct ndp_device *dev,int child,const char *store,int *error)
{
    int scratch;if(!error) error=&scratch;
    if(!dev) { *error=-EINVAL;return NULL; }
    struct ndp_manifest *m;char path[DP_PATH];*error=device_package_kind(dev,child,store,path,&m,0);
    return *error?NULL:m;
}
int dp_installed_service(const struct ndp_device *dev,const char *store,char service[64])
{
    if(!dev || !service) return -EINVAL;
    struct ndp_manifest *m;char path[DP_PATH];int r=device_package(dev,store,path,&m,0);
    if(!r) memcpy(service,m->service,64);
    free(m);return r;
}
int dp_service_deleted(const struct ndp_device *dev,const char *store,char by[64])
{
    if(!dev || !by) return -EINVAL;
    by[0]=0;char path[DP_PATH],marker[DP_PATH];
    struct ndp_manifest *m;
    int e=device_package(dev,store,path,&m,0);free(m);
    if(e) return e;
    if(join(marker,path,"deleted.ndp")) return -errno;
    struct ndp_deleted_marker d;
    int fd=open(marker,O_RDONLY);if(fd<0) return errno==ENOENT?0:-errno;
    ssize_t got=read(fd,&d,sizeof(d));close(fd);
    if(got==(ssize_t)sizeof(d) && !memcmp(d.magic,"NDS1",4) && memchr(d.by,0,sizeof(d.by))) snprintf(by,64,"%s",d.by);
    else snprintf(by,64,"%s","?");
    return 1;
}
int dp_install(const struct dp_plan *plan,const char *root,const char *store,char reason[160])
{
    if(!plan) return -EINVAL;
    const struct ndp_manifest *m=&plan->manifest;
    if(!ndp_manifest_valid(m) || m->version!=NDP_VERSION || m->origin.version ||
       strcmp(m->reason,m->enabled?NDP_QUALIFIED:NDP_DISABLED) || root_ok(root) || root_ok(store)) { snprintf(reason,160,_("Invalid or unauthorized package plan.")); return -EINVAL; }
    if(!ndp_manifest_local_only(m)) { snprintf(reason,160,_("Global registry effects require the SYSTEM registry transaction participant.")); return -EOPNOTSUPP; }
    /* fx-ndis round 11: INF-named destination files, DelFiles and DelService
     * are applied only by the SYSTEM driver-pack transaction. */
    if(ndp_manifest_file_effects(m)) { snprintf(reason,160,_("Destination files require the SYSTEM driver package transaction.")); return -EOPNOTSUPP; }
    for(unsigned i=0;i<m->file_count;i++) if(!memchr(plan->source[i],0,sizeof(plan->source[i])) || !ndp_source_relative(plan->source[i])) {
        snprintf(reason,160,_("Unsafe source path in package plan.")); return -EINVAL;
    }
    int exists=dp_installed(&m->device,store);
    if(exists!=-ENOENT) { snprintf(reason,160,_("Remove the existing package explicitly before replacement.")); return exists ? exists : -EEXIST; }
    char final[DP_PATH],stage[DP_PATH],stage_name[80];
    snprintf(stage_name,sizeof(stage_name),"%s.stage",m->package);
    if(join(final,store,m->package) || join(stage,store,stage_name)) return -errno;
    struct stat existing;
    if(!stat(final,&existing) || errno!=ENOENT) { snprintf(reason,160,_("The package directory already exists; no files were replaced.")); return -EEXIST; }
    if(!stat(stage,&existing)) {
        int error;struct ndp_manifest *old=load_new(stage,"transaction.ndp",&error); int recovered=old &&
            !old->enabled && !memcmp(old->seal,m->seal,32) && !cleanup(stage,old);
        free(old);
        if(!recovered) { snprintf(reason,160,_("An incomplete staging directory needs review before retry.")); return -EBUSY; }
    }
    if(fault("mkdir") || mkdir(stage,0700)) { snprintf(reason,160,_("Staging directory is unavailable; no installed package changed.")); return -errno; }
    int r=-EIO;
    if(write_file(stage,"transaction.ndp",m,m->size)) goto rollback;
    for(unsigned i=0;i<m->file_count;i++) if(copy_file(root,plan->source[i],stage,&m->files[i])) goto rollback;
    /* registry.ndp: the tail's value records and pool (a native v9 record). */
    if(write_file(stage,"registry.ndp",ndp_registry_tail(m),ndp_registry_bytes(m)) ||
       write_file(stage,"manifest.ndp",m,m->size)) goto rollback;
    struct read_context ctx={stage};
    if(fault("verify") || !ndp_verify(m,&m->device,reader,&ctx)) goto rollback;
    char transaction[DP_PATH];
    if(join(transaction,stage,"transaction.ndp") || fault("transaction-remove") || unlink(transaction) || fault("rename") || rename(stage,final)) goto rollback;
    snprintf(reason,160,"%s",m->reason); return 0;
 rollback:
    if(cleanup(stage,m)) snprintf(reason,160,_("Install failed; staging cleanup needs retry. No manifest was committed."));
    else snprintf(reason,160,_("Install failed and was rolled back; no installed package changed."));
    return r;
}
int dp_uninstall_checked(const struct ndp_device *dev,const char *store,dp_busy_check busy,void *ctx,char reason[160])
{
    struct ndp_manifest *m=NULL;
    char path[DP_PATH],removed[DP_PATH]; int r=device_package(dev,store,path,&m,0);
    if(r==-ENOENT) {
        r=device_package(dev,store,path,&m,1);
        if(!r && (!m->enabled || (busy && !busy(ctx,dev)))) { r=cleanup(path,m) ? -EIO : 0; snprintf(reason,160,r?_("Removal cleanup needs retry."):_("Driver package removed.")); goto done; }
        if(r==-ENOENT && !root_ok(store)) {
            /* A failed final rmdir can leave only an empty tombstone. Its
             * BDF suffix identifies the removal request; rmdir cannot delete
             * any unexpected files. */
            char suffix[40]; snprintf(suffix,sizeof(suffix),"-%02x-%02x-%x.remove",dev->bus,dev->slot,dev->function);
            DIR *dir=opendir(store); struct dirent *entry; int recovered=0;
            if(dir) {
                while((entry=readdir(dir))) {
                    size_t len=strlen(entry->d_name),n=strlen(suffix);
                    if(ndp_component(entry->d_name) && len>n && !strcmp(entry->d_name+len-n,suffix) &&
                       !join(path,store,entry->d_name) && !rmdir(path)) recovered=1;
                }
                if(closedir(dir)) recovered=0;
            }
            if(recovered) { r=0; snprintf(reason,160,_("Driver package removed.")); goto done; }
        }
    }
    if(r) { snprintf(reason,160,_("No removable package found.")); goto done; }
    /* A missing/failed observation cannot prove a qualified host inactive. */
    if(m->enabled && (!busy || busy(ctx,dev))) { r=-EBUSY; snprintf(reason,160,_("An active or quarantined package requires a successful host stop first.")); goto done; }
    if(snprintf(removed,sizeof(removed),"%s.remove",path)>=(int)sizeof(removed)) { r=-ENAMETOOLONG; goto done; }
    if(fault("remove-rename") || rename(path,removed)) { r=-errno; snprintf(reason,160,_("Removal failed; installed package retained.")); goto done; }
    r=cleanup(removed,m) ? -EIO : 0;
    snprintf(reason,160,r ? _("Package disabled; removal cleanup needs retry.") : _("Driver package removed. Native driver remains the default."));
 done: free(m); return r;
}
int dp_uninstall(const struct ndp_device *dev,const char *store,char reason[160])
{ return dp_uninstall_checked(dev,store,NULL,NULL,reason); }
