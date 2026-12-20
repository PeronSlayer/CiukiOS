/* fx-bc-ntfsw: host harness driving the NTFS write engine on a file-backed
 * volume image, with a power-cut model. SPDX-License-Identifier: GPL-2.0-only
 *
 *   ntfs_rw_harness IMAGE [--cut N | --cutflush N] [--lost none|all|last|first|odd] [--failwrite N]
 *                   [--paged [--budget PAGES]] CMD...
 *
 * --cutflush N loses power during the N-th flush instead: the --lost subset
 * of that flush's window reaches the media, then every later request fails.
 *
 * Write requests are buffered until the library flushes (the "unflushed
 * window"); a request is atomic, as one device command. --cut N fails the
 * N-th write request and every later one (power loss). Of the window open
 * at that moment, --lost none keeps all of it, --lost all drops it, --lost
 * last drops the newest request, --lost first the oldest and --lost odd
 * every second one (the device
 * reordered them): only flushes order writes.
 * --failwrite N fails only the N-th write request (a transient device
 * error: nothing of it reaches the media, later requests succeed), so a
 * failure path of the engine runs and its result is checked afterwards.
 * --paged (fx-ntfswrite round 3) mounts as the kernel does: a core-sized
 * workspace and a page source (malloc), so run lists grow past 1,036 runs;
 * --budget N gives the source a budget of N far pages. The source's pages
 * still held are printed after every unmount ("PAGES held peak"); a mount
 * that is gone must hold none.
 * Commands: mkdir P | create P | write P OFF LEN SEED | noise P OFF LEN SEED
 * (xorshift32 bytes, incompressible; fx-ntfswrite round 2) | fill P OFF LEN BYTE
 * (LEN copies of BYTE, e.g. zeros) | appends P COUNT LEN SEED
 * (COUNT appends of LEN bytes at the end, one call each) | exact (no
 * preallocation from here on) | truncate P SIZE |
 * rm P | rmdir P | mv A B | attrib P HEX | times P C A W | compress P |
 * uncompress P | forcecompress P (fx-ntfswrite round 3) |
 * cstep P compress|uncompress|forcecompress UNITS MAX FROM (round 4: steps
 * of UNITS units from byte position FROM, at most MAX steps (0: until
 * done), one "STEP position total done" line each; stopping early is a
 * cancel) | sync | umount |
 * manifest | free | writes (requests so far) | check (read-only remount:
 * strict walk of every directory with hashes; ROMOUNT error reason) |
 * rwprobe (fx-ntfslogmerge: a read-write mount attempt, unmounted at once;
 * RWMOUNT error reason). Output lines: OK/ERR per command, CUT, FAILED,
 * FILE, DIR, FREE, AT, WRITES, FLAGS, ROMOUNT, RWMOUNT. */
#define _POSIX_C_SOURCE 200809L
#include <ciuki/ntfs_rw.h>
#include <ciuki/sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

struct pending { uint64_t lba; uint32_t count; uint8_t *data; };
static struct { int fd; uint64_t sectors; uint64_t writes, flushes, cut_at, cutflush, fail_at; bool cut;
    const char *lost; struct pending *window; size_t count, cap; } disk;

static int read_blocks(void *o, uint64_t lba, uint32_t n, void *buf)
{
    (void)o; if (lba+n>disk.sectors) { fprintf(stderr,"read beyond the volume: %llu+%u\n",(unsigned long long)lba,n); return -1; }
    for (uint32_t i=0;i<n;i++) {
        uint8_t *p=(uint8_t *)buf+i*512; bool hit=false; uint64_t s=lba+i;
        for (size_t k=disk.count;k>0 && !hit;k--) {
            const struct pending *w=&disk.window[k-1];
            if (s>=w->lba && s-w->lba<w->count) { memcpy(p,w->data+(s-w->lba)*512,512); hit=true; }
        }
        if (!hit && pread(disk.fd,p,512,(off_t)(s*512))!=512) return -1;
    }
    return 0;
}
/* Applies the window to the image: every request, or a power-loss subset. */
static void apply_window(const char *mode)
{
    for (size_t k=0;k<disk.count;k++) {
        const struct pending *w=&disk.window[k];
        bool keep=!strcmp(mode,"none") || (!strcmp(mode,"last") && k+1<disk.count) || (!strcmp(mode,"odd") && !(k&1)) ||
                  (!strcmp(mode,"first") && k);
        if (keep && pwrite(disk.fd,w->data,(size_t)w->count*512,(off_t)(w->lba*512))!=(ssize_t)w->count*512) { perror("pwrite"); exit(3); }
        free(w->data);
    }
    disk.count=0;
}
static int write_blocks(void *o, uint64_t lba, uint32_t n, const void *buf)
{
    (void)o; if (lba+n>disk.sectors) { fprintf(stderr,"write beyond the volume: %llu+%u\n",(unsigned long long)lba,n); return -1; }
    if (disk.cut) return -1;
    disk.writes++;
    if (disk.fail_at && disk.writes==disk.fail_at) { printf("FAILED %llu\n",(unsigned long long)disk.writes); fflush(stdout); return -1; }
    if (disk.cut_at && disk.writes==disk.cut_at) {
        disk.cut=true; apply_window(disk.lost);
        printf("CUT %llu\n",(unsigned long long)disk.writes); fflush(stdout);
        return -1;
    }
    if (disk.count==disk.cap) { disk.cap=disk.cap ? disk.cap*2 : 1024; disk.window=realloc(disk.window,disk.cap*sizeof(*disk.window)); if (!disk.window) exit(3); }
    struct pending *w=&disk.window[disk.count++];
    w->lba=lba; w->count=n; w->data=malloc((size_t)n*512); if (!w->data) exit(3);
    memcpy(w->data,buf,(size_t)n*512);
    return 0;
}
static int flush_blocks(void *o)
{
    (void)o; if (disk.cut) return -1;
    if (disk.cutflush && disk.flushes+1==disk.cutflush) {
        /* Power lost during this flush: only the --lost subset of its window
         * reached the media. */
        disk.cut=true; apply_window(disk.lost);
        printf("CUT FLUSH %llu\n",(unsigned long long)disk.cutflush); fflush(stdout);
        return -1;
    }
    disk.flushes++; apply_window("none");
    return fsync(disk.fd) ? -1 : 0;
}

static struct ntfs_ro *vol; static void *ws; static uint64_t clock_ft=116444736000000000ULL+(uint64_t)1700000000*10000000ULL;
/* fx-ntfswrite round 3: the paged mount's page source. */
static struct { bool on; uint32_t budget; long held, peak; } paged;
static void *page_alloc(void *ctx, size_t bytes)
{
    (void)ctx; void *p=aligned_alloc(4096,bytes);
    if (p) { memset(p,0,bytes); if (++paged.held>paged.peak) paged.peak=paged.held; }
    return p;
}
static void page_release(void *ctx, void *p, size_t bytes) { (void)ctx; (void)bytes; if (p) { free(p); paged.held--; } }
static uint32_t page_budget(void *ctx) { (void)ctx; return paged.budget; }
static struct ntfs_ro_pages page_source={page_alloc,page_release,0,0};
static void pages_report(void) { if (paged.on) printf("PAGES %ld %ld\n",paged.held,paged.peak); }

/* The reference of name in dir from the listing, for files whose content
 * the reader refuses (lookup reports EOPNOTSUPP); writes then report the
 * engine's own refusal. */
struct find { const char *name; uint64_t ref; };
static int find_emit(void *o, const struct ntfs_ro_entry *e)
{ struct find *f=o; if (!strcmp(e->name,f->name)) f->ref=e->reference; return 0; }
static int find_listed(const struct ntfs_ro_node *dir, const char *name, struct ntfs_ro_node *out)
{
    struct find f={name,0}; int e=ntfs_ro_list(vol,dir,find_emit,&f); if (e) return e;
    if (!f.ref) return -2;
    *out=(struct ntfs_ro_node){.reference=f.ref}; return 0;
}
/* Resolves path. On success *out is the node, *parent its directory and
 * leaf its last component; -2 (ENOENT) on the last component leaves parent
 * and leaf set for a create. */
static int resolve(const char *path, struct ntfs_ro_node *out, struct ntfs_ro_node *parent, char leaf[1024])
{
    struct ntfs_ro_node cur; int e=ntfs_ro_root(vol,&cur); if (e) return e;
    *parent=cur; leaf[0]=0;
    const char *p=path; if (*p=='/') p++;
    while (*p) {
        char name[1024]; size_t n=0;
        while (*p && *p!='/' && n<sizeof(name)-1) name[n++]=*p++;
        name[n]=0; if (*p) p++;
        *parent=cur; strcpy(leaf,name);
        struct ntfs_ro_node next; e=ntfs_ro_lookup(vol,&cur,name,&next);
        if (e==-95 && !*p) e=find_listed(&cur,name,&next); /* content the reader refuses (compressed) */
        if (e) return *p ? (e==-2 ? -20 : e) : e;
        cur=next;
    }
    *out=cur; return 0;
}
static uint8_t pattern(uint64_t off, unsigned seed) { return (uint8_t)((off*131+seed)&0xff); }
/* fx-ntfswrite round 2: bytes LZNT1 cannot shrink (xorshift32 from the seed,
 * independent of the offset), as tests/host/test_ntfs_rw.py noise(). */
static void noise(uint8_t *buf, size_t len, unsigned seed)
{
    uint32_t x=seed*2654435761u+1u; if (!x) x=1;
    for (size_t k=0;k<len;k++) { x^=x<<13; x^=x>>17; x^=x<<5; buf[k]=(uint8_t)x; }
}
static int write_all(const struct ntfs_ro_node *node, uint64_t off, const uint8_t *buf, size_t len)
{
    size_t total=0; int e=0;
    while (!e && total<len) {
        size_t chunk=len-total>1048576 ? 1048576 : len-total, done=0;
        e=ntfs_rw_pwrite(vol,node,off+total,buf+total,chunk,&done); total+=done;
        if (!e && done!=chunk) e=-5;
    }
    return e;
}
static int hash_node(const struct ntfs_ro_node *n, char hex[65], uint64_t *size)
{
    static uint8_t buf[1<<20]; struct sha256_ctx c; sha256_init(&c); uint64_t off=0; *size=0;
    while (off<n->size) { size_t got; int e=ntfs_ro_pread(vol,n,off,buf,sizeof(buf),&got); if (e) return e; if (!got) return -5; sha256_update(&c,buf,got); off+=got; }
    uint8_t d[32]; sha256_final(&c,d); sha256_hex(d,hex); *size=off; return 0;
}
struct list { struct ntfs_ro_entry *v; size_t n, cap; };
static int collect(void *o, const struct ntfs_ro_entry *e)
{
    struct list *l=o;
    if (l->n==l->cap) { l->cap=l->cap ? l->cap*2 : 64; l->v=realloc(l->v,l->cap*sizeof(*l->v)); if (!l->v) exit(3); }
    l->v[l->n++]=*e; return 0;
}
/* Collects each listing first: the library's entry buffer and node state
 * are reused by the recursion. DOS aliases and system files are skipped. */
static int walk_dir(const struct ntfs_ro_node *dir, const char *prefix, unsigned depth)
{
    if (depth>16) return -95;
    struct list l={0,0,0};
    int e=ntfs_ro_list(vol,dir,collect,&l); if (e) { free(l.v); return e; }
    for (size_t i=0;i<l.n && !e;i++) {
        const struct ntfs_ro_entry *x=&l.v[i];
        if ((x->reference&0xffffffffffffULL)<24 || x->name_space==2) continue;
        char path[3072]; snprintf(path,sizeof(path),"%s/%s",prefix,x->name);
        struct ntfs_ro_node n; e=ntfs_ro_open(vol,x->reference,&n);
        /* fx-ntfsbeta: a reparse point or an EFS-encrypted file (index flags
         * 0x400, 0x4000) is listed and never opened, as the kernel lists it. */
        if (e==-95 && (x->file_attributes&0x4400)) { printf("LINK %s %x\n",path,x->file_attributes); e=0; continue; }
        if (e) { printf("BAD %s %d\n",path,e); break; }
        if (n.directory) { printf("DIR %s %x\n",path,x->file_attributes); e=walk_dir(&n,path,depth+1); }
        else { char hex[65]; uint64_t size; e=hash_node(&n,hex,&size); if (e) { printf("BAD %s %d\n",path,e); break; }
               printf("FILE %s %llu %s %x %llx %llx %llx\n",path,(unsigned long long)size,hex,n.attributes,
                      (unsigned long long)n.create_time,(unsigned long long)n.access_time,(unsigned long long)n.write_time); }
    }
    free(l.v); return e;
}

static int mount_rw(void)
{
    enum ntfs_ro_reason reason;
    int e=paged.on ? ntfs_rw_mount_paged(ws,ntfs_ro_core_size(),&page_source,read_blocks,write_blocks,flush_blocks,0,512,disk.sectors,clock_ft,&vol,&reason)
                   : ntfs_rw_mount(ws,ntfs_rw_workspace_size(),read_blocks,write_blocks,flush_blocks,0,512,disk.sectors,clock_ft,&vol,&reason);
    if (e) printf("MOUNT %d reason=%d\n",e,(int)reason);
    return e;
}
static int mount_ro(void)
{
    enum ntfs_ro_reason reason;
    int e=paged.on ? ntfs_ro_mount_paged(ws,ntfs_ro_core_size(),&page_source,read_blocks,0,512,disk.sectors,&vol,&reason)
                   : ntfs_ro_mount(ws,ntfs_rw_workspace_size(),read_blocks,0,512,disk.sectors,&vol,&reason);
    printf("ROMOUNT %d reason=%d\n",e,(int)reason);
    return e;
}

int main(int argc, char **argv)
{
    if (argc<2) { fprintf(stderr,"usage\n"); return 2; }
    disk.lost="none"; int i=2;
    while (i<argc && !strncmp(argv[i],"--",2)) {
        if (!strcmp(argv[i],"--cut") && i+1<argc) { disk.cut_at=strtoull(argv[i+1],0,10); i+=2; }
        else if (!strcmp(argv[i],"--lost") && i+1<argc) { disk.lost=argv[i+1]; i+=2; }
        else if (!strcmp(argv[i],"--cutflush") && i+1<argc) { disk.cutflush=strtoull(argv[i+1],0,10); i+=2; }
        else if (!strcmp(argv[i],"--failwrite") && i+1<argc) { disk.fail_at=strtoull(argv[i+1],0,10); i+=2; }
        else if (!strcmp(argv[i],"--paged")) { paged.on=true; i++; }
        else if (!strcmp(argv[i],"--budget") && i+1<argc) { paged.budget=(uint32_t)strtoul(argv[i+1],0,10); page_source.budget=page_budget; i+=2; }
        else { fprintf(stderr,"bad option %s\n",argv[i]); return 2; }
    }
    disk.fd=open(argv[1],O_RDWR); if (disk.fd<0) { perror(argv[1]); return 2; }
    struct stat st; if (fstat(disk.fd,&st)) return 2; disk.sectors=(uint64_t)st.st_size/512;
    ws=aligned_alloc(64,(ntfs_rw_workspace_size()+63)&~(size_t)63); if (!ws) return 3;
    memset(ws,0,ntfs_rw_workspace_size());
    bool mounted=false; int rc=0;
    for (;i<argc;i++) {
        const char *cmd=argv[i]; int e=0;
        if (!strcmp(cmd,"check")) {
            if (mounted) { ntfs_rw_unmount(vol); mounted=false; }
            apply_window("none");
            e=mount_ro(); if (!e) { struct ntfs_ro_node root; e=ntfs_ro_root(vol,&root); if (!e) e=walk_dir(&root,"",0); ntfs_ro_unmount(vol); }
            pages_report(); if (paged.on && paged.held) e=-12;
            printf("%s check %d\n",e ? "ERR" : "OK",e); if (e) rc=1; continue;
        }
        if (!strcmp(cmd,"rwprobe")) {
            /* fx-ntfslogmerge: whether the library takes the volume
             * read-write as it stands (RWMOUNT 0 reason=0), or refuses it
             * with a reason (dirty, recovery required, hibernated). A
             * refusal is the answer, not an error; a taken mount is
             * unmounted unchanged (WRITES counts any write). */
            if (mounted) { ntfs_rw_unmount(vol); mounted=false; }
            apply_window("none");
            enum ntfs_ro_reason reason=NTFS_RO_INVALID;
            e=paged.on ? ntfs_rw_mount_paged(ws,ntfs_ro_core_size(),&page_source,read_blocks,write_blocks,flush_blocks,0,512,disk.sectors,clock_ft,&vol,&reason)
                       : ntfs_rw_mount(ws,ntfs_rw_workspace_size(),read_blocks,write_blocks,flush_blocks,0,512,disk.sectors,clock_ft,&vol,&reason);
            printf("RWMOUNT %d reason=%d\n",e,(int)reason);
            if (!e) { e=ntfs_rw_unmount(vol); if (e) printf("RWUNMOUNT %d\n",e); }
            else e=0;
            pages_report(); if (paged.on && paged.held) e=-12;
            printf("%s rwprobe %d\n",e ? "ERR" : "OK",e); if (e) rc=1; continue;
        }
        if (!mounted) { if (mount_rw()) { printf("ERR mount\n"); return 1; } mounted=true; }
        struct ntfs_ro_node node,parent; char leaf[1024];
        if (!strcmp(cmd,"mkdir") || !strcmp(cmd,"create")) {
            const char *p=argv[++i]; e=resolve(p,&node,&parent,leaf);
            if (e==-2) e=ntfs_rw_create(vol,&parent,leaf,0x20,!strcmp(cmd,"mkdir"),&node); else if (!e) e=-17;
        } else if (!strcmp(cmd,"exact")) {
            ntfs_rw_preallocate(vol,false);
        } else if (!strcmp(cmd,"appends")) {
            const char *p=argv[++i]; unsigned long count=strtoul(argv[++i],0,10); size_t len=strtoull(argv[++i],0,10);
            unsigned seed=(unsigned)strtoul(argv[++i],0,10);
            e=resolve(p,&node,&parent,leaf);
            uint8_t *buf=malloc(len ? len : 1); uint64_t flushes_before=disk.flushes;
            for (unsigned long k=0;!e && k<count;k++) {
                struct ntfs_ro_node now; e=ntfs_ro_open(vol,node.reference,&now); if (e) break;
                for (size_t b=0;b<len;b++) buf[b]=pattern(now.size+b,seed);
                size_t done=0; e=ntfs_rw_pwrite(vol,&node,now.size,buf,len,&done);
                if (!e && done!=len) e=-5;
            }
            free(buf);
            printf("APPENDS %lu %zu FLUSHES %llu\n",count,len,(unsigned long long)(disk.flushes-flushes_before));
        } else if (!strcmp(cmd,"write")) {
            const char *p=argv[++i]; uint64_t off=strtoull(argv[++i],0,10); size_t len=strtoull(argv[++i],0,10); unsigned seed=(unsigned)strtoul(argv[++i],0,10);
            e=resolve(p,&node,&parent,leaf);
            /* fx-ntfswrite round 3: the pattern is made per 1 MiB call, so a
             * write of any length (a >1 GiB file) needs no buffer of its size. */
            if (!e) { uint8_t *buf=malloc(1048576); if (!buf) exit(3);
                size_t done=0, total=0;
                while (!e && total<len) {
                    size_t chunk=len-total>1048576 ? 1048576 : len-total;
                    for (size_t k=0;k<chunk;k++) buf[k]=pattern(off+total+k,seed);
                    e=ntfs_rw_pwrite(vol,&node,off+total,buf,chunk,&done); total+=done;
                    if (!e && done!=chunk) e=-5;
                }
                free(buf); }
        } else if (!strcmp(cmd,"noise") || !strcmp(cmd,"fill")) {
            const char *p=argv[++i]; uint64_t off=strtoull(argv[++i],0,10); size_t len=strtoull(argv[++i],0,10);
            unsigned arg=(unsigned)strtoul(argv[++i],0,10);
            e=resolve(p,&node,&parent,leaf);
            if (!e) {
                uint8_t *buf=malloc(len ? len : 1); if (!buf) exit(3);
                if (!strcmp(cmd,"noise")) noise(buf,len,arg); else memset(buf,(int)(arg&0xff),len);
                e=write_all(&node,off,buf,len); free(buf);
            }
        } else if (!strcmp(cmd,"truncate")) {
            const char *p=argv[++i]; uint64_t size=strtoull(argv[++i],0,10); e=resolve(p,&node,&parent,leaf); if (!e) e=ntfs_rw_truncate(vol,&node,size);
        } else if (!strcmp(cmd,"rm") || !strcmp(cmd,"rmdir")) {
            const char *p=argv[++i]; e=resolve(p,&node,&parent,leaf); if (!e) e=ntfs_rw_remove(vol,&parent,leaf);
        } else if (!strcmp(cmd,"mv")) {
            const char *a=argv[++i], *b=argv[++i]; struct ntfs_ro_node to_parent, dummy; char to_leaf[1024];
            e=resolve(a,&node,&parent,leaf);
            if (!e) { int t=resolve(b,&dummy,&to_parent,to_leaf); if (t && t!=-2) e=t; else if (!t && dummy.reference!=node.reference) e=-17; }
            if (!e) e=ntfs_rw_rename(vol,&parent,leaf,&to_parent,to_leaf);
        } else if (!strcmp(cmd,"attrib")) {
            const char *p=argv[++i]; unsigned a=(unsigned)strtoul(argv[++i],0,16); e=resolve(p,&node,&parent,leaf); if (!e) e=ntfs_rw_set_attributes(vol,&node,a);
        } else if (!strcmp(cmd,"compress") || !strcmp(cmd,"uncompress") || !strcmp(cmd,"forcecompress")) {
            /* fx-ntfswrite round 3: ntfs_rw_set_compression (COMPACT /C, /U, /C /F). */
            const char *p=argv[++i]; e=resolve(p,&node,&parent,leaf);
            if (!e) e=ntfs_rw_set_compression(vol,&node,strcmp(cmd,"uncompress")!=0,!strcmp(cmd,"forcecompress"));
        } else if (!strcmp(cmd,"cstep")) {
            /* fx-ntfswrite round 4: ntfs_rw_set_compression_step. */
            const char *p=argv[++i], *mode=argv[++i]; uint32_t units=(uint32_t)strtoul(argv[++i],0,10);
            unsigned max=(unsigned)strtoul(argv[++i],0,10), steps=0;
            e=resolve(p,&node,&parent,leaf);
            struct ntfs_rw_cstep st={.position=strtoull(argv[++i],0,10)};
            while (!e && (!max || steps<max)) {
                st.units=units;
                e=ntfs_rw_set_compression_step(vol,&node,strcmp(mode,"uncompress")!=0,!strcmp(mode,"forcecompress"),&st);
                steps++;
                if (!e) printf("STEP %llu %llu %u\n",(unsigned long long)st.position,(unsigned long long)st.total,st.done);
                if (st.done || disk.cut) break;
            }
        } else if (!strcmp(cmd,"times")) {
            const char *p=argv[++i]; uint64_t c=strtoull(argv[++i],0,16), a=strtoull(argv[++i],0,16), w=strtoull(argv[++i],0,16);
            e=resolve(p,&node,&parent,leaf); if (!e) e=ntfs_rw_set_times(vol,&node,c,a,w);
        } else if (!strcmp(cmd,"sync")) e=ntfs_rw_sync(vol);
        else if (!strcmp(cmd,"clock")) { clock_ft=strtoull(argv[++i],0,16); ntfs_rw_clock(vol,clock_ft); }
        else if (!strcmp(cmd,"free")) { uint64_t b; uint32_t cb; e=ntfs_rw_free_space(vol,&b,&cb); if (!e) printf("FREE %llu %u\n",(unsigned long long)b,cb); }
        else if (!strcmp(cmd,"umount")) { e=ntfs_rw_unmount(vol); mounted=false; pages_report(); if (!e && paged.on && paged.held) e=-12; }
        else if (!strcmp(cmd,"label")) {
            /* fx-ntfsbeta round 2: ntfs_rw_set_label; the argument is the
             * label's UTF-16LE bytes in hex ("" for no label). */
            const char *hex=argv[++i]; size_t n=strlen(hex)/4; uint16_t units[200];
            if (strlen(hex)%4 || n>200) { fprintf(stderr,"bad label\n"); return 2; }
            for (size_t k=0;k<n;k++) { unsigned lo,hi; sscanf(hex+k*4,"%2x%2x",&lo,&hi); units[k]=(uint16_t)(lo|hi<<8); }
            e=ntfs_rw_set_label(vol,units,(uint32_t)n);
        } else if (!strcmp(cmd,"getlabel")) {
            char text[200]; e=ntfs_ro_label(vol,text,sizeof(text)); if (!e) printf("LABEL [%s]\n",text);
        }
        else if (!strcmp(cmd,"writes")) printf("AT %llu\n",(unsigned long long)disk.writes);
        else if (!strcmp(cmd,"manifest")) { struct ntfs_ro_node root; e=ntfs_ro_root(vol,&root); if (!e) e=walk_dir(&root,"",0); }
        else { fprintf(stderr,"unknown command %s\n",cmd); return 2; }
        printf("%s %s %d\n",e ? "ERR" : "OK",cmd,e);
        if (e) rc=1;
        if (disk.cut) break;
    }
    if (mounted && !disk.cut) {
        int e=ntfs_rw_unmount(vol); if (!e && paged.on && paged.held) e=-12;
        printf("%s umount %d\n",e ? "ERR" : "OK",e); pages_report(); if (e) rc=1;
    }
    if (!disk.cut) apply_window("none");
    printf("WRITES %llu FLUSHES %llu\n",(unsigned long long)disk.writes,(unsigned long long)disk.flushes);
    fsync(disk.fd); close(disk.fd); free(ws); free(disk.window);
    return rc;
}
