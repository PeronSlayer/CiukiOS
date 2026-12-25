/* f3-57 live native backend of the unified CiukiDOS binding. See the header
 * and docs/validation/f3-57-unified-file-channel.md (register conventions:
 * K2043 int2f.asm:353-485 and dosfns.c callers; RBIL INT 2F/11xxh).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "dos_unified_ifs.h"
#include "dos_drive.h"
#include "dos_storage_request.h"
#include "../fs/vfs_network.h"
#pragma weak vfs_network_space /* standalone DOS fixtures link no network router */
extern void klog(const char *,...) __attribute__((weak));
/* dos_file_error_from_fs() shares dos_file.c's internal error namespace. */
#define IFS_BAD_POINTER (-207)
#define IFS_BAD_DRIVE (-208)
#define IFS_BAD_MODE (-209)
#define IFS_NO_MORE (-210)
#define IFS_BAD_PARENT (-211)
#define IFS_CURRENT_DIRECTORY (-212)
#define IFS_CHAIN 1                 /* not an owned request: run the original INT 2Fh */
#define IFS_DOS(code) (-(1000+(code)))   /* an explicit DOS error code */
#define SFT_FSHARED 0x8000u
#define SFT_FDATE 0x4000u
#define SFT_FCLEAN 0x0040u
#define O_NOCRIT 0x2000u
#define O_SYNC 0x4000u

static uint32_t lin(struct dos_file_far p) { return ((uint32_t)p.seg<<4)+p.off; }
static struct dos_file_far plus(struct dos_file_far p,unsigned off) { p.off=(uint16_t)(p.off+off); return p; }
static struct dos_file_far at(uint16_t seg,uint16_t off) { return (struct dos_file_far){off,seg}; }
static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0]|p[1]<<8); }
static uint32_t u32(const uint8_t *p) { return u16(p)|(uint32_t)u16(p+2)<<16; }
static void w16(uint8_t *p,uint32_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void w32(uint8_t *p,uint32_t v) { w16(p,v); w16(p+2,v>>16); }
static bool grd(struct dfv2_ifs *s,struct dos_file_far p,void *b,size_t n) {
    if (!n || n>65536u-p.off || !s->ops.check(s->ops.arg,lin(p),n,false)) return false;
    s->ops.read(s->ops.arg,lin(p),b,n); return true;
}
static bool gwr(struct dfv2_ifs *s,struct dos_file_far p,const void *b,size_t n) {
    if (!n || n>65536u-p.off || !s->ops.check(s->ops.arg,lin(p),n,true)) return false;
    s->ops.write(s->ops.arg,lin(p),b,n); return true;
}
/* fx-bc-dos2: an output buffer named by the caller's INT 21h registers in
 * the direct role (USER provenance). With Protected it may not overlap the
 * DOS system area (dos_unified_user_write); SDA/SFT/CDS writes stay gwr. */
static bool ugwr(struct dfv2_ifs *s,struct dos_file_far p,const void *b,size_t n) {
    if (n && n<=65536u-p.off && s->unified && !dos_unified_user_write(s->unified,lin(p),(uint32_t)n)) return false;
    return gwr(s,p,b,n);
}
static const struct dfv2_layout *layout(struct dfv2_ifs *s) { return dos_unified_layout(s->unified); }
static struct dos_file_far sda(struct dfv2_ifs *s,unsigned off) { return plus(layout(s)->sda,off); }
static uint64_t owner(struct dfv2_ifs *s,uint16_t psp) {
    return ((uint64_t)s->generation<<32)|((uint64_t)(s->vm&0xffff)<<16)|psp;
}
static bool cancelled(void *a) { struct dfv2_ifs *s=a; return !s->active || (s->ops.stopped && s->ops.stopped(s->ops.arg)); }
static uint64_t now(void *a) { struct dfv2_ifs *s=a; return s->ops.wall ? s->ops.wall(s->ops.arg) : 0; }
static void pause_(void *a) { struct dfv2_ifs *s=a; if (s->ops.pause) s->ops.pause(s->ops.arg); }
void dfv2_ifs_init(struct dfv2_ifs *s,struct dos_unified *u,const struct dos_file_ops *ops,
                   const struct dfv2_ifs_host *host,uint32_t vm,uint32_t generation) {
    memset(s,0,sizeof(*s)); s->unified=u; s->ops=*ops; if (host) s->host=*host;
    s->vm=vm; s->generation=generation; s->nonce=generation*0x9e3779b1u+0x57u;
}
int dfv2_ifs_map(struct dfv2_ifs *s,unsigned guest,struct vfs_table *t,unsigned native,bool readonly) {
    if (s->active || guest>=26 || native>=26 || !t || !t->vfs || !vfs_drive_present(t->vfs,native)) return IFS_BAD_DRIVE;
    s->view[guest]=(struct dfv2_ifs_view){t,(uint8_t)native,readonly,t->vfs->generation[native],0,false}; return 0;
}
int dfv2_ifs_map_host(struct dfv2_ifs *s,unsigned guest,struct vfs_table *t,unsigned native,const struct dos_host_gate *gate) {
    if (!gate || !gate->check || !gate->retain || !gate->child || !gate->recheck || !gate->release) return -FS_EACCES;
    /* Mutations require the native VFS's retained subject as well as the
     * presentation gate. An unbound/internal table stays read-only. */
    int e=dfv2_ifs_map(s,guest,t,native,true);
    if (!e) {
        s->view[guest].gate=gate;
        struct fat_volume *fat=t->vfs->volumes[native];
        struct fs_ro_volume *other=t->vfs->ro_volumes[native];
        s->view[guest].readonly=!t->subject || (fat && fat->readonly) || (other && !other->writable);
    }
    return e;
}
unsigned dfv2_ifs_held(const struct dfv2_ifs *s) {
    unsigned n=0;
    for (unsigned i=0;i<DFV2_SFT_MAX;i++) n+=s->file[i].used;
    for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) n+=s->search[i].used;
    return n;
}

/* fx-dosvm-beta1: a guest file request has no wall-clock budget, like a
 * native read or write (syscalls_file.c: deadline UINT64_MAX). It ends on
 * completion, a device error or cancellation (VM stop, binding retired).
 * Win98's IFSMGR blocks the VM's thread until VFAT and IOS complete; INT 24h
 * reports device conditions only. Nested storage scopes inherit it. */
static void begin(struct dfv2_ifs *s,uint64_t start) {
    memset(&s->wait,0,sizeof(s->wait)); s->started=start;
    s->request=(struct vfs_request){.arg=s,.deadline=UINT64_MAX,.now=now,.cancelled=cancelled,.pause=pause_,
        .wait=&s->wait,.cleanup_status=&s->cleanup_status,.task=fs_request_identity(0),.operation="dfv2"};
}
static struct vfs_table *use(struct dfv2_ifs *s,struct vfs_table *t,uint16_t psp) {
    t->request=&s->request; t->owner=owner(s,psp); s->request.owner=t->owner; return t;
}
#include "dos_unified_network.inc"
static int view_live(struct dfv2_ifs *s,unsigned g) {
    struct dfv2_ifs_view *v=&s->view[g];
    if(g==26)return v->table&&v->table->vfs->network?0:-FS_ENXIO;
    if(v->network) {
        char root[4]={(char)('A'+v->drive),':','\\',0};char *canonical=s->lfn.resolved;
        int e=vfs_network_resolve?vfs_network_resolve(v->table,root,canonical):0;
        return e>0?0:e?e:-FS_ENXIO;
    }
    return v->generation==v->table->vfs->generation[v->drive] && vfs_drive_present(v->table->vfs,v->drive) ? 0 : -FS_EAGAIN;
}

/* ---- names --------------------------------------------------------- */
static int oem_resolve(struct dfv2_ifs *,struct vfs_table *,char *);
/* FN1/FN2 hold FreeDOS truename output ("C:\DIR\NAME.EXT", K2043
 * newstuff.c). Returns the owned guest drive, IFS_CHAIN or an error. */
static int path(struct dfv2_ifs *s,unsigned off,char native[FS_PATH_BYTES],unsigned *guest) {
    uint8_t b[128]; if (!grd(s,sda(s,off),b,sizeof(b))) return IFS_BAD_POINTER;
    size_t n=0; while (n<sizeof(b) && b[n]) n++;
    if(n<sizeof(b) && n>=5 && b[0]=='\\' && b[1]=='\\') {
        uint16_t units[128];for(unsigned i=0;i<n;i++)units[i]=path_from_oem(b[i],s->ops.country==39 ? 850 : 437);
        int e=path_from_ucs2(units,(unsigned)n,native,FS_PATH_BYTES);
        return e?e:network_unc(s,native,guest);
    }
    if (n==sizeof(b) || n<3 || b[1]!=':' || b[0]<'A' || b[0]>'Z' || b[2]!='\\') return IFS_CHAIN;
    unsigned g=(unsigned)(b[0]-'A');
    if (!(s->owned&(1u<<g)) || !s->view[g].table) return IFS_CHAIN;
    uint16_t units[128];
    for (unsigned i=0;i<n;i++) units[i]=path_from_oem(b[i],s->ops.country==39 ? 850 : 437);
    units[0]=(uint16_t)('A'+s->view[g].drive);
    int e=path_from_ucs2(units,(unsigned)n,native,FS_PATH_BYTES); if (e) return e;
    *guest=g; e=view_live(s,g);
    return e ? e : oem_resolve(s,use(s,s->view[g].table,0),native);
}
static void fcb_name(struct dfv2_ifs *s,const char *name,uint8_t out[11]) {
    memset(out,' ',11);
    if (name[0]=='.' && (!name[1] || (name[1]=='.' && !name[2]))) { memcpy(out,name,strlen(name)); return; }
    unsigned j=0; bool extension=false;
    while (*name) {
        uint16_t ch; if (path_decode(&name,&ch)) break;
        if (ch=='.') { j=8; extension=true; continue; }
        int cp=path_oem(path_upper(ch),s->ops.country==39 ? 850 : 437); if (cp<0) cp=path_oem(ch,s->ops.country==39 ? 850 : 437);
        if (j<(extension ? 11u : 8u)) out[j++]=(uint8_t)(cp<0 ? '_' : cp);
    }
}
static const char *leaf(const char *p) { const char *l=p; for (;*p;p++) if (*p=='\\' || *p==':') l=p+1; return l; }
static const char *plain_short_name(struct dfv2_ifs *s,const struct fat_entry *e) { /* Native FAT may need an LFN for an OEM-850-only uppercase letter.
     * Expose a complete legal 8.3 leaf in the session's page directly;
     * it resolves through the same Unicode VFS name, without disk recoding. */
    if (s->ops.country!=39) return e->alias[0] ? e->alias : e->name;
    const char *p=e->name; unsigned base=0,ext=0,n=0; bool dot=false,valid=true;
    uint16_t upper[12];
    while (*p) {
        uint16_t ch; if (path_decode(&p,&ch)) { valid=false; break; }
        if (n==sizeof(upper)/sizeof(upper[0])) { valid=false; break; }
        uint16_t up=path_upper(ch);
        upper[n++]=path_oem(up,850)>=0 ? up : ch;
        if (ch=='.' && !dot && base) { dot=true; continue; }
        int cp=path_oem(upper[n-1],850);
        bool forbidden=cp<33 || cp==127;
        for (const char *bad=".\"/\\[]:|<>+=;,?*";*bad;bad++) if (cp==*bad) forbidden=true;
        if (forbidden) { valid=false; break; }
        if (dot) ext++; else base++;
    }
    if (valid && base && base<=8 && ext<=3 && (!dot || ext) &&
        !path_from_ucs2(upper,n,s->oem_short,sizeof(s->oem_short))) return s->oem_short;
    /* A stored CP437 alias may use a lowercase vowel whose uppercase was
     * absent from that page. The session's CP850 short form is uppercase. */
    p=e->alias[0] ? e->alias : e->name; n=0;
    while (*p && n<sizeof(upper)/sizeof(upper[0])) {
        uint16_t ch; if (path_decode(&p,&ch)) break;
        uint16_t up=path_upper(ch); upper[n++]=path_oem(up,850)>=0 ? up : ch;
    }
    if (!*p && !path_from_ucs2(upper,n,s->oem_short,sizeof(s->oem_short))) return s->oem_short;
    return e->alias[0] ? e->alias : e->name;
}
#include "dos_unified_oem.inc"
/* Match classic searches against the same CP850 short form returned in the
 * DTA. Native CP437 aliases still govern disk storage and native searches. */
static int oem_find_step(struct dfv2_ifs *s,struct vfs_table *t,struct vfs_find *find,struct fat_entry *ent) {
    memcpy(s->oem_pattern,find->pattern,sizeof(find->pattern));
    memcpy(find->pattern,"*",2);
    int e=vfs_find_next(t,find,ent);
    memcpy(find->pattern,s->oem_pattern,sizeof(find->pattern));
    return e;
}
static int oem_find_filter(struct dfv2_ifs *s,struct vfs_table *t,struct vfs_find *find,struct fat_entry *ent,int e) {
    while (!e) {
        bool match;
        if (ent->attr&FAT_ATTR_VOLUME) match=path_wildcard(find->pattern,ent->name) || path_wildcard(find->pattern,ent->alias);
        else {
            int named=short_name(s,t,find,ent); if (named) return named;
            /* path() resolves a literal generated leaf to its CP437 alias.
             * An original guest mask is always representable in CP850. */
            match=vfs_dos_match(find->pattern,s->oem_short) ||
                (!oem_representable(find->pattern) &&
                 (path_equal(find->pattern,ent->alias) || path_equal(find->pattern,ent->name)));
        }
        if (match) return 0;
        e=oem_find_step(s,t,find,ent);
    }
    return e;
}
static int ifs_find_next(struct dfv2_ifs *s,struct vfs_table *t,struct vfs_find *find,struct fat_entry *ent) {
    if (s->ops.country!=39 || !(find->attr_mask&VFS_FIND_DOS)) return vfs_find_next(t,find,ent);
    return oem_find_filter(s,t,find,ent,oem_find_step(s,t,find,ent));
}
static int ifs_find_first(struct dfv2_ifs *s,struct vfs_table *t,const char *native,uint8_t mask,
                          struct vfs_find *find,struct fat_entry *ent) {
    if (s->ops.country!=39 || !(mask&VFS_FIND_DOS)) return vfs_find_first(t,native,mask,find,ent);
    const char *pattern=leaf(native); size_t n=(size_t)(pattern-native);
    memcpy(s->io,native,n); memcpy(s->io+n,"*",2);
    int e=vfs_find_first_scan(t,(char *)s->io,mask,pattern,find,ent);
    if (e) return e;
    size_t length=strlen(pattern);
    if (length>=sizeof(find->pattern)) return -FS_ENAMETOOLONG;
    memcpy(find->pattern,pattern,length+1);
    return oem_find_filter(s,t,find,ent,0);
}
static bool wildcard(const char *p) { for (;*p;p++) if (*p=='?' || *p=='*') return true; return false; }
/* A missing ancestor is error 3, a missing final component error 2. */
static int path_error(struct vfs_table *t,char *native,int e) {
    if (e!=-FS_ENOENT) return e;
    char *last=0; for (char *p=native+2;*p;p++) if (*p=='\\') last=p;
    if (!last || last==native+2) return e;
    char save=*last; *last=0; struct fat_entry ent; int r=vfs_stat(t,native,&ent); *last=save;
    return r==-FS_ENOENT || r==-FS_ENOTDIR ? IFS_BAD_PARENT : e;
}
/* Devices belong to the guest's installed character-driver chain, including
 * third-party names. Never truncate a long basename or match wildcards. */
static int device_lookup(struct dfv2_ifs *s,const char *name,struct dos_file_far *header,uint16_t *attributes) {
    const char *p=leaf(name); unsigned n=0;
    if (wildcard(p)) return 0;
    for (const char *c=p;*c && *c!='.';) {
        uint16_t ch; if (path_decode(&c,&ch) || ++n>8) return 0;
    }
    if (!n || n>8) return 0;
    uint8_t wanted[11]; fcb_name(s,p,wanted);
    struct dos_file_far dev=layout(s)->nul;
    if (!dev.seg && !dev.off) return 0;
    for (unsigned guard=0;guard<128;guard++) {
        if (dev.off==0xffff) return 0;
        uint8_t b[18]; if (!grd(s,dev,b,sizeof(b))) return IFS_BAD_POINTER;
        bool match=(u16(b+4)&0x8000)!=0;
        for (unsigned i=0;i<8;i++) {
            uint8_t c=b[10+i]; if (!c) c=' '; if (c>='a' && c<='z') c-=32;
            if (c!=wanted[i]) match=false;
        }
        if (match) { *header=dev; *attributes=u16(b+4); return 1; }
        dev=at(u16(b+2),u16(b));
    }
    return -FS_ELOOP;
}
static const struct dos_host_gate *gate_of(struct dfv2_ifs *,unsigned);
static int gate_denied(struct dfv2_ifs *,int);
static int device_parent(struct dfv2_ifs *s,unsigned g,struct vfs_table *t,const char *name) {
    size_t cut=(size_t)(leaf(name)-name);
    if (cut<3) return IFS_BAD_PARENT;
    if (cut>3) cut--;
    char *parent=(char *)s->io; memcpy(parent,name,cut); parent[cut]=0;
    const struct dos_host_gate *gate=gate_of(s,g); int e;
    if (gate && (e=gate->check(gate,t,parent,POLICY_READ)))
        return e==-FS_ENOENT || e==-FS_ENOTDIR ? IFS_BAD_PARENT : gate_denied(s,e);
    e=vfs_stat(t,parent,&s->oem.entry);
    if (e) return e==-FS_ENOENT || e==-FS_ENOTDIR ? IFS_BAD_PARENT : e;
    return s->oem.entry.attr&FAT_ATTR_DIR ? 0 : IFS_BAD_PARENT;
}
static int device_entry(struct dfv2_ifs *s,const char *name,struct fat_entry *entry) {
    uint8_t fcb[11]; fcb_name(s,leaf(name),fcb);
    memset(entry,0,sizeof(*entry)); entry->attr=0x40;
    uint16_t units[8]; unsigned n=0;
    while (n<8 && fcb[n]!=' ') { units[n]=path_from_oem(fcb[n],s->ops.country==39 ? 850 : 437); n++; }
    int e=path_from_ucs2(units,n,entry->name,sizeof(entry->name)); if (e) return e;
    memcpy(entry->alias,entry->name,strlen(entry->name)+1);
    uint8_t tenths; fs_timestamp(&entry->times.write_date,&entry->times.write_time,&tenths);
    return 0;
}

/* fx-bc-dospipe: a bound standard-handle name ("X:\\CIUKI$\\IN" or
 * "X:\\CIUKI$\\OUT" on an owned drive X:, any case) in b: DFV2_STDIO_*+1, or 0. */
static unsigned stdio_match(const struct dfv2_ifs *s,const uint8_t *b,size_t cap) {
    if (!s->stdio.bound || !s->stdio.rw || cap<16) return 0;
    uint8_t up[16];
    for (unsigned i=0;i<sizeof(up);i++) up[i]=b[i]>='a' && b[i]<='z' ? (uint8_t)(b[i]-32) : b[i];
    if (up[1]!=':' || up[0]<'A' || up[0]>'Z' || !(s->owned&(1u<<(up[0]-'A')))) return 0;
    static const char *const names[2]={DFV2_STDIO_NAME_IN,DFV2_STDIO_NAME_OUT};
    for (unsigned w=0;w<2;w++) {
        size_t n=strlen(names[w]);
        if ((s->stdio.bound&(1u<<w)) && !memcmp(up+2,names[w],n) && !up[2+n]) return w+1;
    }
    return 0;
}
static unsigned stdio_name(struct dfv2_ifs *s,struct dos_file_far p) {
    uint8_t b[16]; return s->stdio.bound && grd(s,p,b,sizeof(b)) ? stdio_match(s,b,sizeof(b)) : 0;
}

/* ---- SFT slots ----------------------------------------------------- */
static int slot(struct dfv2_ifs *s,uint16_t seg,uint16_t off) {
    const struct dfv2_layout *l=layout(s); uint32_t want=((uint32_t)seg<<4)+off;
    for (unsigned i=0;i<l->sft_count;i++) if (lin(l->slot[i])==want) return (int)i;
    return -1;
}
struct sft { uint8_t b[59]; };
static bool sft_read(struct dfv2_ifs *s,unsigned i,struct sft *f) { return grd(s,layout(s)->slot[i],f->b,59); }
static bool sft_write(struct dfv2_ifs *s,unsigned i,const struct sft *f) { return gwr(s,layout(s)->slot[i],f->b,59); }
/* The open file named by ES:DI. IFS_CHAIN when it is not an owned remote
 * SFT; a forged/stale owned SFT is error 6 and never reaches native state. */
static int file_lookup(struct dfv2_ifs *s,const struct dfv2_call *k,struct sft *f,struct dfv2_ifs_file **x,unsigned *index,bool pipes) {
    int i=slot(s,k->es,k->di); if (i<0) return IFS_CHAIN;
    if (!sft_read(s,(unsigned)i,f)) return IFS_BAD_POINTER;
    uint16_t flags=u16(f->b+5); unsigned g=flags&0x3f;
    if (!(flags&SFT_FSHARED) || (flags&0x80) || g>=27 || !(s->owned&(1u<<g))) return IFS_CHAIN;
    struct dfv2_ifs_file *r=&s->file[i];
    if (!r->used || r->guest!=g || u32(f->b+0x1b)!=r->nonce) { s->stats.forged++; return -FS_EBADF; }
    /* fx-bc-dospipe: a pipe-bound SFT has no VFS handle; only close, read,
     * write and seek-from-end serve it (invalid function elsewhere). */
    if (r->pipe) { if (!pipes) return IFS_DOS(1); *x=r; *index=(unsigned)i; return 0; }
    if (!s->view[g].network && r->generation!=r->table->vfs->generation[s->view[g].drive]) return -FS_EAGAIN;
    use(s,r->table,u16(f->b+0x31)); *x=r; *index=(unsigned)i; return 0;
}
static int file_of(struct dfv2_ifs *s,const struct dfv2_call *k,struct sft *f,struct dfv2_ifs_file **x,unsigned *index)
{ return file_lookup(s,k,f,x,index,false); }
/* sec-k05: the gate of the view an owned record belongs to (NULL: C:). */
static const struct dos_host_gate *gate_of(struct dfv2_ifs *s,unsigned g) { return g<26 ? s->view[g].gate : 0; }
static int gate_denied(struct dfv2_ifs *s,int e) { if (e==-FS_EACCES) s->stats.denied++; return e; }
static void file_unbind(struct dfv2_ifs *s,struct dfv2_ifs_file *r) {
    const struct dos_host_gate *gate=gate_of(s,r->guest);
    if (r->object && gate) gate->release(gate,r->table,r->object);
    r->object=0;
}
static void release_file(struct dfv2_ifs *s,struct dfv2_ifs_file *r) {
    if (!r->used) return;
    if (r->pipe) { r->used=false; r->pipe=0; s->stats.closes++; return; }   /* the VM keeps the pipe end */
    (void)vfs_close(r->table,r->handle); file_unbind(s,r); r->used=false; s->stats.closes++;
}

/* ---- operations ---------------------------------------------------- */
/* fx-bc-dospipe: open (1116h), create (1117h) or extended open (112Eh) of a
 * bound standard-handle name. IN is read-only and never created or
 * truncated; OUT takes write or read/write access, and a create or truncate
 * keeps the pipe (a pipe has no length). The SFT is an owned redirector SFT
 * with length 0 whose transfers go to the owner's pipe end. */
static int pipe_open(struct dfv2_ifs *s,struct dfv2_call *k,unsigned pipe) {
    unsigned sub=k->ax&255,g=0,status=1;
    uint8_t name[2]; if (!grd(s,sda(s,DFV2_SDA_FN1),name,2)) return IFS_BAD_POINTER;
    g=(unsigned)((name[0]>='a' ? name[0]-32 : name[0])-'A');
    int i=slot(s,k->es,k->di); if (i<0) return IFS_BAD_POINTER;
    struct sft f; if (!sft_read(s,(unsigned)i,&f)) return IFS_BAD_POINTER;
    unsigned mode=u16(f.b+2); bool create=sub==0x17;
    if (sub==0x16) mode=(mode&~0xffu)|(k->arg&0xff);
    else if (sub==0x2e) {
        uint8_t x[6]; if (!grd(s,sda(s,DFV2_SDA_EXT_ACTION),x,6)) return IFS_BAD_POINTER;
        unsigned action=u16(x); mode=u16(x+4);
        if (action&0xff00 || (action&15)>2 || (action>>4)>1) return -FS_EINVAL;
        if (!(action&15)) { if (!(action&0x10)) return -FS_ENOENT; status=2; create=true; }
        else if ((action&15)==2) { status=3; create=true; }
    }
    if ((mode&3)>2 || ((mode>>4)&7)>4) return IFS_BAD_MODE;
    bool in=pipe==DFV2_STDIO_IN+1;
    if (in ? (create || (mode&3)==1) : (mode&3)==0) return -FS_EACCES;
    struct dfv2_ifs_file *r=&s->file[i];
    if (r->used) { release_file(s,r); s->stats.reclaimed++; }
    *r=(struct dfv2_ifs_file){.used=true,.guest=(uint8_t)g,.handle=-1,.nonce=++s->nonce,.pipe=(uint8_t)pipe};
    f.b[4]=0; w16(f.b+5,SFT_FSHARED|SFT_FCLEAN|g);
    w32(f.b+7,0); w16(f.b+0x0b,0); w16(f.b+0x0d,0); w16(f.b+0x0f,0);
    w32(f.b+0x11,0); w32(f.b+0x15,0); w16(f.b+0x19,0); w32(f.b+0x1b,r->nonce); f.b[0x1f]=0;
    memcpy(f.b+0x20,in ? "IN         " : "OUT        ",11);
    if (sub==0x16 || sub==0x2e) w16(f.b+2,(u16(f.b+2)&0xff00)|(mode&0xff));
    if (!sft_write(s,(unsigned)i,&f)) { release_file(s,r); return IFS_BAD_POINTER; }
    if (sub==0x2e) k->cx=(uint16_t)status;
    s->stats.opens++; s->stats.pipe_opens++; return 0;
}
/* Keep the path/SFT scratch off request()'s combined redirector frame. */
static __attribute__((noinline)) int do_open(struct dfv2_ifs *s,struct dfv2_call *k) {
    unsigned sub=k->ax&255,g; char native[FS_PATH_BYTES];
    unsigned pipe=stdio_name(s,sda(s,DFV2_SDA_FN1));
    if (pipe) return pipe_open(s,k,pipe);
    int e=path(s,DFV2_SDA_FN1,native,&g); if (e) return e;
    int i=slot(s,k->es,k->di); if (i<0) return IFS_BAD_POINTER;
    struct sft f; if (!sft_read(s,(unsigned)i,&f)) return IFS_BAD_POINTER;
    unsigned mode=u16(f.b+2),flags=0,attr=0,access;
    if (sub==0x16) mode=(mode&~0xffu)|(k->arg&0xff);
    else if (sub==0x17) { flags=VFS_CREATE|VFS_TRUNCATE|((k->arg&0x100) ? VFS_EXCLUSIVE : 0); attr=k->arg&0xff; }
    else {
        uint8_t x[6]; if (!grd(s,sda(s,DFV2_SDA_EXT_ACTION),x,6)) return IFS_BAD_POINTER;
        /* K2043 dosfns.c:545-552 rebuilds 6Ch DL from O_OPEN/O_TRUNC/O_CREAT;
         * same mapping as the f3-49 6C00h path (dos_file.c). */
        unsigned action=u16(x); attr=u16(x+2)&0xff; mode=u16(x+4);
        if (action&0xff00 || (action&15)>2 || (action>>4)>1) return -FS_EINVAL;
        if (action&0x10) flags|=VFS_CREATE;
        if (!(action&15)) flags|=(flags&VFS_CREATE) ? VFS_EXCLUSIVE : VFS_FAIL_EXISTING;
        if ((action&15)==2) flags|=VFS_TRUNCATE;
    }
    if ((mode&3)>2 || ((mode>>4)&7)>4) return IFS_BAD_MODE;
    access=(mode&3)==0 ? VFS_READ : (mode&3)==1 ? VFS_WRITE : VFS_READ|VFS_WRITE;
    /* fx-redsd D1: 6Ch action 11h (open, create if missing) for reading on a
     * read-only view opens an existing file, as the LFN 716Ch path does
     * (dos_unified_lfn.inc open_first) and as a read-only volume answers an
     * OPEN_ALWAYS read (f4-audio-media-contract.md, 2026-11-23); only the
     * create of a missing name is refused. */
    bool open_first=sub==0x2e && s->view[g].readonly && !(access&VFS_WRITE) && flags==VFS_CREATE;
    if (open_first) flags=0;
    if ((access&VFS_WRITE || flags&(VFS_CREATE|VFS_TRUNCATE)) && s->view[g].readonly) return -FS_EACCES;
    if (sub!=0x16 && (attr&~0x27u)) return -FS_EACCES;  /* volume label / directory creation */
    struct dfv2_ifs_file *r=&s->file[i];
    if (r->used) { release_file(s,r); s->stats.reclaimed++; }   /* the guest reused a slot we still held */
    static const enum vfs_share shares[]={VFS_DENY_ALL,VFS_DENY_ALL,VFS_DENY_WRITE,VFS_DENY_READ,VFS_DENY_NONE};
    struct vfs_table *t=use(s,s->view[g].table,u16(f.b+0x31)); unsigned status=0;
    /* sec-k05: a host view authorizes the actual object (including EXEC,
     * overlay and FCB opens, which all arrive here) before any open. */
    const struct dos_host_gate *gate=gate_of(s,g);
    if (gate && (e=gate->check(gate,t,native,POLICY_READ)) &&
        !(e==-FS_ENOENT && ((flags&VFS_CREATE) || open_first)))
        return e==-FS_ENOENT ? path_error(t,native,e) : gate_denied(s,e);
    int h=vfs_open_claim(t,native,access|flags,shares[(mode>>4)&7],(uint8_t)attr,(mode>>4)&7,&status);
    if (open_first && h==-FS_ENOENT) { e=path_error(t,native,h); return e==-FS_ENOENT ? -FS_EACCES : e; }
    if (h<0) return path_error(t,native,h);
    void *object=0;
    if (gate && (e=gate->retain(gate,t,native,POLICY_READ|(access&VFS_WRITE ? POLICY_WRITE : 0),h,&object))) { (void)vfs_close(t,h); return gate_denied(s,e==-FS_ENOENT ? -FS_EACCES : e); }
    struct fat_entry ent; uint64_t position;
    if ((e=vfs_handle_stat(t,h,&ent,&position))) {
        (void)vfs_close(t,h); if (object) gate->release(gate,t,object); return e;
    }
    *r=(struct dfv2_ifs_file){.used=true,.guest=(uint8_t)g,.handle=h,.nonce=++s->nonce,
        .generation=t->vfs->generation[s->view[g].drive],.table=t,.object=object,
        /* fx-redsd: dirty only when the open created or replaced the file
         * (status 2/3), as dos_file.c's `written`: closing an OPEN_ALWAYS
         * open of an existing file commits nothing. */
        .dirty=(flags&(VFS_CREATE|VFS_TRUNCATE))!=0 && status!=1};
    f.b[4]=ent.attr; w16(f.b+5,SFT_FSHARED|SFT_FCLEAN|g);
    w32(f.b+7,0); w16(f.b+0x0b,0); w16(f.b+0x0d,ent.times.write_time); w16(f.b+0x0f,ent.times.write_date);
    w32(f.b+0x11,ent.size); w32(f.b+0x15,0); w16(f.b+0x19,0); w32(f.b+0x1b,r->nonce); f.b[0x1f]=0;
    if ((e=short_path(s,t,native,&ent))) { release_file(s,r); return e; }
    fcb_name(s,s->oem_short,f.b+0x20);
    if (sub==0x16 || sub==0x2e) w16(f.b+2,(u16(f.b+2)&0xff00)|(mode&0xff));
    if (!sft_write(s,(unsigned)i,&f)) { release_file(s,r); return IFS_BAD_POINTER; }
    if (sub==0x2e) k->cx=(uint16_t)status;
    s->stats.opens++; return 0;
}
/* sec-k05: a date set on a handle (5701h) is a metadata change; a read-only
 * host view (D:/E:) never applies it to the host file (DOS error 5). */
static int apply_times(struct dfv2_ifs *s,struct dfv2_ifs_file *r,const struct sft *f) {
    if (!(u16(f->b+5)&SFT_FDATE)) return 0;
    if (s->view[r->guest].readonly) return -FS_EACCES;
    /* fx-dosclose: FreeDOS FcbClose stamps the SFT with the FCB's date and
     * time at every close (fcbfns.c DosSetFtimeSft before DosCloseSft); for
     * a clean file on a shared volume they repeat the entry's own values.
     * MS-DOS DOS_Close does not stamp a clean file ("File clean or device
     * does not get stamped nor disk looked at", CLOSE.ASM), so that close
     * publishes nothing and cannot fail on a volume whose device failed. */
    if (!r->dirty && !dos_storage_private_close(r->table,r->handle)) {
        struct fat_entry ent;
        if (!vfs_handle_stat(r->table,r->handle,&ent,0) &&
            ent.times.write_date==u16(f->b+0x0f) && ent.times.write_time==u16(f->b+0x0d)) return 0;
    }
    int e=vfs_handle_times(r->table,r->handle,u16(f->b+0x0f),u16(f->b+0x0d));
    if (!e) r->dirty=true;
    return e;
}
static int do_close(struct dfv2_ifs *s,struct dfv2_call *k,bool commit_only) {
    struct sft f; struct dfv2_ifs_file *r=0; unsigned i; int e0=file_lookup(s,k,&f,&r,&i,true); if (e0) return e0;
    if (r->pipe) {   /* fx-bc-dospipe: nothing to commit; the last close frees the slot */
        if (commit_only) return 0;
        unsigned count=u16(f.b);
        if (count>1) { w16(f.b,count-1); return sft_write(s,i,&f) ? 0 : IFS_BAD_POINTER; }
        release_file(s,r); w16(f.b,0); return sft_write(s,i,&f) ? 0 : IFS_BAD_POINTER;
    }
    /* Timestamp publication and final retirement may themselves flush FAT.
     * Keep the whole close in one storage request, including those barriers. */
    struct dos_storage_scope scope; dos_storage_table_enter(&scope,r->table,&s->request);
    int e=apply_times(s,r,&f);
    /* fx-dosclose: a device failure on a shared physical volume whose
     * device holds a recorded write error is final: no Retry can change
     * it. As MS-DOS DOS_Close (SFT freed even when the directory update or
     * the buffer flush fails) and FreeDOS DosClose (JFN freed before any
     * critical error), the close completes and reports the error once. */
    bool final_error=false;
    /* A refused timestamp (read-only view, denied) still closes and reports
     * the error; only a retryable storage failure keeps it for Retry. */
    if (e==-VFS_ETIMEOUT || e==-VFS_ECANCELLED || e==-FS_EAGAIN) goto out;
    if (fs_error_device(e)) {
        if (commit_only || !dos_storage_close_final(r->table,r->handle,e)) goto out;
        final_error=true;
    }
    /* Ordinary physical close accepts metadata into the shared VCACHE.
     * Explicit commit and private logical provider seals remain durable;
     * a failed required commit keeps the description for critical-error Retry. */
    if (!e && (commit_only || (r->dirty && ((u16(f.b+2)&O_SYNC) || r->unbuffered || dos_storage_private_close(r->table,r->handle))))) {
        e=vfs_commit(r->table,r->handle);
        if (e && (commit_only || !fs_error_device(e) || !dos_storage_close_final(r->table,r->handle,e))) goto out;
        if (e) final_error=true; else r->dirty=false;
    }
    /* Only this file's own unreported lazy-write loss is its close's error. */
    if (!e && r->dirty) {
        e=dos_storage_close_status(r->table,r->handle);
        if (e && !fs_error_device(e)) goto out;
        if (e) final_error=true;
    }
    if (commit_only) goto out;
    unsigned count=u16(f.b);
    if (count>1) {
        w16(f.b,count-1);
        if (!sft_write(s,i,&f)) e=IFS_BAD_POINTER; else if (final_error) s->close_report=true;
        goto out;
    }
    /* Last reference (RBIL 2F/1106h: the redirector decrements the count;
     * K2043 dosfns.c:700 does not). Close before publishing count 0. */
    int c=vfs_close(r->table,r->handle);
    if (c && r->table->handles[r->handle]) { e=c; goto out; }
    file_unbind(s,r); r->used=false; s->stats.closes++;
    w16(f.b,0);
    if (!sft_write(s,i,&f)) e=IFS_BAD_POINTER; else if (final_error) s->close_report=true;
    if (!e) e=c;
out:
    dos_storage_leave(&scope); return e;
}
static bool retry_write(struct dfv2_ifs *s,struct dfv2_ifs_file *r,int *error,uint32_t pos) {
    if (*error!=-FS_EAGAIN || !s->write_ready || s->view[r->guest].network) return false;
    /* A native transient is not DOS "drive not ready". vfs_write/truncate
     * has unwound its description, volume and provider ownership here, so
     * the lazy worker can repair/freeze a full journal while admission waits.
     * Preserve genuine media-generation changes and the original budget. */
    if (r->generation!=r->table->vfs->generation[s->view[r->guest].drive]) return false;
    *error=vfs_request_check(&s->request);
    if (!*error) *error=s->write_ready(s->host.arg);
    if (!*error) {
        pause_(s);
        uint64_t position;
        *error=vfs_seek(r->table,r->handle,pos,VFS_SEEK_SET,&position);
    }
    return !*error;
}
/* sec-k05: every transfer rechecks the retained subject and the object's
 * current label (logoff, revocation, policy change deny here). */
static int rw_allowed(struct dfv2_ifs *s,const struct dfv2_ifs_file *r,bool writing) {
    if (writing && s->view[r->guest].readonly) return -FS_EACCES;
    const struct dos_host_gate *gate=gate_of(s,r->guest);
    if (gate) { int denied=r->object ? gate->recheck(gate,r->table,r->object,writing ? POLICY_WRITE : POLICY_READ) : -FS_EACCES;
        if (denied) return gate_denied(s,denied); }
    return 0;
}
/* The transfer of a redirector read/write (1108h/1109h) at the SFT
 * position, into or out of the guest's linear buffer. fx-t34-dos: shared by
 * the gate (buffer = SDA DTA) and the monitor's INT 21h handle path, whose
 * count may exceed 64 KiB for a 32-bit DPMI client's buffer. */
static int rw_transfer(struct dfv2_ifs *s,struct sft *fp,struct dfv2_ifs_file *r,unsigned i,
                       uint32_t buffer,uint32_t want,bool writing,uint32_t *moved) {
    struct sft f=*fp; uint32_t pos=u32(f.b+0x15);
    if (r->unbuffered && ((want|pos)&511u)) return -FS_EINVAL;
    s->request.bypass_vm_cache=r->unbuffered;
    /* Handle I/O buffers advance linearly across offset FFFFh, as K2043's
     * rwblock/adjust_far does. The SDA DTA is not a fixed segmented record.
     * Validate the complete guest range before any transfer or mutation. */
    if (want && !s->ops.check(s->ops.arg,buffer,want,!writing)) return IFS_BAD_POINTER;
    uint64_t position; int e=vfs_seek(r->table,r->handle,pos,VFS_SEEK_SET,&position); if (e) return e;
    size_t total=0;
    if (writing && !want) {
        do { e=vfs_dos_resize(r->table,r->handle,pos); }
        while (retry_write(s,r,&e,pos));
    }
    if (writing && !want && !e) r->dirty=true;
    while (!e && total<want) {
        if ((e=vfs_request_check(&s->request))) break; /* cancellation only */
        size_t n=want-total,done=0; if (n>sizeof(s->io)) n=sizeof(s->io);
        if (writing) { s->ops.read(s->ops.arg,buffer+(uint32_t)total,s->io,n); e=vfs_write(r->table,r->handle,s->io,n,&done); }
        else { e=vfs_read(r->table,r->handle,s->io,n,&done);
            /* Cancellation can arrive during a completed read (including
             * namespace reacquisition): it forbids guest writes. */
            if (done && cancelled(s)) { done=0; e=-VFS_ECANCELLED; }
            if (done) s->ops.write(s->ops.arg,buffer+(uint32_t)total,s->io,done); }
        total+=done;
        if (writing && retry_write(s,r,&e,pos+(uint32_t)total)) continue;
        if (done<n) break;
    }
    if (writing && total) r->dirty=true;
    /* Admission/wait expiries are retryable, not disk-full short writes.
     * Keep the original SFT position: the request replays the same range. */
    if (writing && e && e!=-FS_ENOSPC && !fs_error_device(e)) return e;
    /* fx-dosvm-beta1: an internal wait that ran out of time is slowness, not
     * end of file. Never shorten a read for it; request() replays the read
     * from the unchanged SFT position (the prefix bytes are rewritten). */
    if (!writing && (e==-VFS_ECANCELLED || e==-VFS_ETIMEOUT)) return e;
    /* A completed prefix is a short transfer, including reads whose next
     * native chunk failed. Publish its position/count instead of replaying
     * already delivered bytes. Zero progress still returns the error. */
    if (e && !total) return e;
    struct fat_entry ent; uint64_t now_pos;
    int st=vfs_handle_stat(r->table,r->handle,&ent,&now_pos);
    w32(f.b+0x15,pos+(uint32_t)total);
    if (!st) w32(f.b+0x11,ent.size);
    if (writing) w16(f.b+5,u16(f.b+5)&~SFT_FCLEAN);
    /* O_SYNC failure must also retain the original position for INT24
     * Retry; publish the SFT only after durable completion succeeds. */
    if (writing && ((u16(f.b+2)&O_SYNC) || r->unbuffered)) {
        e=dos_storage_commit(r->table,r->handle,&s->request); if (e) return e;
        r->dirty=false;
    }
    if (!sft_write(s,i,&f)) return IFS_BAD_POINTER;
    if (writing) { s->stats.writes++; s->stats.written_bytes+=total; } else { s->stats.reads++; s->stats.read_bytes+=total; }
    *fp=f; *moved=(uint32_t)total; return 0;
}
/* fx-bc-dospipe: a transfer on a pipe-bound SFT. A read fills the whole
 * count unless the input ends, the semantics of the temporary file through
 * which Windows 98 COMMAND.COM pipes: DOS programs take a short read for the
 * end of the file. A write whose reader has gone is a short write (CF clear,
 * the disk-full convention DOS programs already handle). Cancellation (VM
 * stop, binding retired) without progress is an error and moves nothing. */
static int pipe_transfer(struct dfv2_ifs *s,struct sft *f,struct dfv2_ifs_file *r,unsigned i,
                         uint32_t buffer,uint32_t want,bool writing,uint32_t *moved) {
    unsigned which=r->pipe-1u;
    if (writing!=(which==DFV2_STDIO_OUT)) {
        if (writing) return -FS_EACCES;
        *moved=0; return 0;              /* read/write OUT: nothing to read */
    }
    if (want && !s->ops.check(s->ops.arg,buffer,want,!writing)) return IFS_BAD_POINTER;
    uint32_t total=0; int e=0;
    while (total<want) {
        uint32_t n=want-total; if (n>sizeof(s->io)) n=sizeof(s->io);
        if (writing) s->ops.read(s->ops.arg,buffer+total,s->io,n);
        int got=s->stdio.rw(s->stdio.arg,which,s->io,n,writing,cancelled,s);
        if (got<0 || (uint32_t)got>n) { e=got<0 ? got : -FS_EIO; break; }
        if (!writing && got && cancelled(s)) { e=-VFS_ECANCELLED; break; }
        if (!writing && got) s->ops.write(s->ops.arg,buffer+total,s->io,(size_t)got);
        total+=(uint32_t)got;
        if (!got) break;                 /* end of input, or no reader */
    }
    if (e && !total) return e;
    w32(f->b+0x15,u32(f->b+0x15)+total);
    if (writing) w16(f->b+5,u16(f->b+5)&~SFT_FCLEAN);
    if (!sft_write(s,i,f)) return IFS_BAD_POINTER;
    if (writing) s->stats.pipe_writes++; else s->stats.pipe_reads++;
    s->stats.pipe_bytes+=total; *moved=total; return 0;
}
static int do_rw(struct dfv2_ifs *s,struct dfv2_call *k,bool writing) {
    struct sft f; struct dfv2_ifs_file *r=0; unsigned i; int e0=file_lookup(s,k,&f,&r,&i,true); if (e0) return e0;
    if (r->pipe) {
        uint8_t d[4]; if (!grd(s,sda(s,DFV2_SDA_DTA),d,4)) return IFS_BAD_POINTER;
        uint32_t moved=0; int e=pipe_transfer(s,&f,r,i,lin(at(u16(d+2),u16(d))),k->cx,writing,&moved);
        if (!e) k->cx=(uint16_t)moved;
        return e;
    }
    int e=rw_allowed(s,r,writing); if (e) return e;
    uint8_t d[4]; if (!grd(s,sda(s,DFV2_SDA_DTA),d,4)) return IFS_BAD_POINTER;
    uint32_t moved=0;
    e=rw_transfer(s,&f,r,i,lin(at(u16(d+2),u16(d))),k->cx,writing,&moved); if (e) return e;
    k->cx=(uint16_t)moved; return 0;
}
/* fx-t34-dos: INT 21h AH=3Fh (read) and AH=42h (seek) on a handle of an
 * owned redirector SFT, answered by the monitor before any V86 DOS code
 * runs, as Windows 98's IFSMgr answers file INT 21h calls in ring 0 from
 * its V86 INT 21h hook (DDK: Hook_V86_Int_Chain; IFSMgr's handle-based
 * services). The result is the one K2043 produces for the same call:
 * get_sft_idx (JFT of the current PSP, SDA+10h), idx_to_sft, DosRWSft's
 * access test and remote_rw (1108h, served by rw_transfer exactly as the
 * gate serves it), SftSeek for modes 0-2 and long_check/short_check
 * (AX or DX:AX, CF clear, CritErrCode SUCCESS). Every condition the kernel
 * would act on differently declines (0) before any guest-visible change:
 * InDOS set, a pending INT 24h Retry, a closed/foreign/device handle, a
 * write-only read, an error with no byte moved (the kernel then replays
 * the call and raises its own error or INT 24h), seek-from-end on a shared
 * SFT (remote_lseek). Docs: docs/validation/fx-t34-dos.md. */
static int handle_sft(struct dfv2_ifs *s,uint16_t handle,struct sft *f,struct dfv2_ifs_file **r,unsigned *index,bool outside_dos) {
    const struct dfv2_layout *l=layout(s); uint8_t b[0x38];
    if ((outside_dos && (!grd(s,l->field[DFV2_INDOS],b,1) || b[0])) || !grd(s,l->field[DFV2_PSP],b,2)) return IFS_CHAIN;
    uint16_t psp=u16(b);
    if (!psp || !grd(s,at(psp,0),b,sizeof(b)) || u16(b)!=0x20cd || handle>=u16(b+0x32)) return IFS_CHAIN;
    uint8_t idx;
    if (!grd(s,plus(at(u16(b+0x36),u16(b+0x34)),handle),&idx,1) || idx==0xff || idx>=l->sft_count) return IFS_CHAIN;
    struct dfv2_call k={.es=l->slot[idx].seg,.di=l->slot[idx].off};
    int e=file_of(s,&k,f,r,index);
    if (e) return e;
    return u16(f->b) ? 0 : IFS_CHAIN;   /* sft_count 0: idx_to_sft's closed entry */
}
static int fast_sft(struct dfv2_ifs *s,uint16_t handle,struct sft *f,struct dfv2_ifs_file **r,unsigned *index)
{ return handle_sft(s,handle,f,r,index,true); }
/* fx-bc-nw4: INT 21h AX=5704h-5707h, the MS-DOS 7 last-access and creation
 * times of a handle (Windows 95 SDK "Interrupt 21h Function 5704h-5707h";
 * RBIL #3001-#3004): 5704h CX=0 (no access time), DX=date; 5705h sets the
 * date (CX, a time, is not supported and is ignored); 5706h CX=time, DX=date,
 * SI=10 ms units 0-199; 5707h sets them. K2043 has no 5702h-5707h (error 1),
 * so the claimed direct call answers them for every owned SFT, local or
 * redirected; 5700h/5701h and foreign handles chain to the kernel. */
static int handle_times(struct dfv2_ifs *s,struct dfv2_call *k) {
    unsigned al=k->ax&255;
    if (al<4 || al>7) return IFS_CHAIN;
    struct sft f; struct dfv2_ifs_file *r=0; unsigned i=0;
    int e=handle_sft(s,k->bx,&f,&r,&i,false); if (e) return e;
    struct fat_entry ent;
    if (al==4 || al==6) {
        if ((e=vfs_handle_stat(r->table,r->handle,&ent,0))) return e;
        if (al==4) { k->cx=0; k->dx=ent.times.access_date; }
        else { k->cx=ent.times.create_time; k->dx=ent.times.create_date; k->si=ent.times.create_tenths; }
        return 0;
    }
    if (s->view[r->guest].readonly) return -FS_EACCES;
    struct fat_times times={0};
    if (al==5) times.access_date=k->dx;
    else { if (k->si>199) return IFS_DOS(13); times.create_date=k->dx; times.create_time=k->cx; times.create_tenths=(uint8_t)k->si; }
    e=vfs_handle_set_times(r->table,r->handle,&times,al==5 ? VFS_TIME_ACCESS : VFS_TIME_CREATE);
    if (e==-FS_EINVAL) return IFS_DOS(13);   /* not a valid date/time */
    if (!e) r->dirty=true;
    return e;
}
int dfv2_ifs_handle_fast(struct dfv2_ifs *s,struct dfv2_fast *q) {
    if (!s->active || s->retry.armed || s->unified->pending || s->unified->dead || !s->unified->bound ||
        (q->ah!=0x3f && q->ah!=0x42) || (q->ah==0x42 && q->al>2)) return 0;
    const struct dfv2_layout *l=layout(s);
    begin(s,now(s));
    struct fs_request_scope scope; fs_request_enter(&scope,&s->request);
    struct sft f; struct dfv2_ifs_file *r=0; unsigned i=0;
    int e=fast_sft(s,q->handle,&f,&r,&i);
    uint16_t mode=e ? 0 : u16(f.b+2);
    if (!e && q->ah==0x3f) {
        e=(mode&1u) ? IFS_CHAIN : rw_allowed(s,r,false);   /* DosRWSft: O_WRONLY is DE_ACCESS */
        if (!e) e=rw_transfer(s,&f,r,i,q->buffer,q->count,false,&q->result);
    } else if (!e) {
        uint32_t pos=q->offset;
        if (q->al==1) pos+=u32(f.b+0x15);
        else if (q->al==2 && (mode&(0x30u|0x40u))) e=IFS_CHAIN;   /* remote_lseek, 1121h */
        else if (q->al==2) pos+=u32(f.b+0x11);
        if (!e) { w32(f.b+0x15,pos); e=sft_write(s,i,&f) ? 0 : IFS_BAD_POINTER; }
        q->result=pos;
    }
    fs_request_leave(&scope);
    if (e) { s->stats.fast_declined++; return 0; }
    /* int21_service: CritErrCode = SUCCESS for AH 38h-4Fh (a later 59h). */
    uint8_t zero[2]={0,0}; (void)gwr(s,l->field[DFV2_ERROR],zero,2);
    if (q->ah==0x3f) { s->stats.fast_reads++; s->stats.fast_bytes+=q->result; } else s->stats.fast_seeks++;
    return 1;
}
static int do_lock(struct dfv2_ifs *s,struct dfv2_call *k) {
    struct sft f; struct dfv2_ifs_file *r=0; unsigned i; int e0=file_of(s,k,&f,&r,&i); if (e0) return e0;
    uint8_t p[8]; if (k->cx!=1 || (k->bx&255)>1 || !grd(s,at(k->ds,k->dx),p,8)) return IFS_BAD_POINTER;
    return vfs_lock_range(r->table,r->handle,u32(p),u32(p+4),(k->bx&255)==1);
}
static int do_seek_end(struct dfv2_ifs *s,struct dfv2_call *k) {
    struct sft f; struct dfv2_ifs_file *r=0; unsigned i; int e0=file_lookup(s,k,&f,&r,&i,true); if (e0) return e0;
    if (r->pipe) { k->ax=k->dx; k->dx=k->cx; return 0; }   /* fx-bc-dospipe: length 0, DX:AX = CX:DX */
    struct fat_entry ent; uint64_t pos; int e=vfs_handle_stat(r->table,r->handle,&ent,&pos); if (e) return e;
    uint32_t next=ent.size+(uint32_t)(((uint32_t)k->cx<<16)|k->dx);
    w32(f.b+0x11,ent.size); if (!sft_write(s,i,&f)) return IFS_BAD_POINTER;
    k->dx=(uint16_t)(next>>16); k->ax=(uint16_t)next; return 0;
}
/* fx-bc-nw3: a mapped network drive's space comes from the server
 * (TRANS2_QUERY_FS_INFORMATION through the provider), as Windows 98's
 * redirector answers INT 2Fh/110Ch; DOS sees 16-bit cluster counts. */
static int network_space(struct dfv2_ifs *s,unsigned g,struct dfv2_call *k) {
    if (!vfs_network_space) return -FS_EOPNOTSUPP;
    char root[4]={(char)('A'+g),':','\\',0};
    struct np_volume v; int e=vfs_network_space(use(s,s->view[g].table,0),root,&v); if (e) return e;
    uint32_t cluster=v.cluster_bytes ? v.cluster_bytes : 512,spc=cluster/512 ? cluster/512 : 1;
    uint64_t total=v.total/cluster,avail=v.available/cluster;
    uint32_t t32=total>0xffffffffu ? 0xffffffffu : (uint32_t)total,a32=avail>0xffffffffu ? 0xffffffffu : (uint32_t)avail;
    dos_drive_space(&spc,&t32,&a32);
    k->ax=(uint16_t)((0xf8u<<8)|(spc&255)); k->bx=(uint16_t)t32; k->cx=512; k->dx=(uint16_t)a32; return 0;
}
static int do_space(struct dfv2_ifs *s,struct dfv2_call *k) {
    const struct dfv2_layout *l=layout(s); uint32_t base=lin(l->cds),p=((uint32_t)k->es<<4)+k->di;
    if (p<base || (p-base)%l->cds_stride || (p-base)/l->cds_stride>=l->cds_count) return IFS_CHAIN;
    unsigned g=(p-base)/l->cds_stride;
    if (!(s->owned&(1u<<g))) return IFS_CHAIN;
    int e=view_live(s,g); if (e) return e;
    if (s->view[g].network) return network_space(s,g,k);
    struct vfs_table *t=use(s,s->view[g].table,0); struct fat_volume *vol=t->vfs->volumes[s->view[g].drive];
    uint64_t bytes; uint32_t cluster;
    if ((e=vfs_free_space(t,s->view[g].drive,&bytes,&cluster))) return e;
    uint32_t spc=vol ? vol->spc : cluster/512,total=vol ? vol->clusters : 0,avail=(uint32_t)(bytes/(cluster ? cluster : 512));
    uint8_t media=vol ? vol->media : 0xf8;
    if (!spc) spc=1;
    dos_drive_space(&spc,&total,&avail);
    /* RBIL 110Ch: AL = spc, AH = media. The fork masks AH in 7303h just
     * as upstream DosGetFree already does for 36h. */
    k->ax=(uint16_t)((media<<8)|(spc&255)); k->bx=(uint16_t)total; k->cx=512; k->dx=(uint16_t)avail; return 0;
}
static struct dos_file_far drive_dpb(struct dfv2_ifs *s,unsigned g) {
    return plus(layout(s)->drive_dpb,g*61u);
}
static int refresh_dpb(struct dfv2_ifs *s,unsigned g,bool scan) {
    struct vfs_table *t=use(s,s->view[g].table,0);
    struct fat_volume *v=t->vfs->volumes[s->view[g].drive];
    uint32_t spc=v ? v->spc : 1,total=v ? v->clusters : 0,free=v ? (v->free_unknown ? 0xffffffffu : v->free_clusters) : 0;
    if (scan) {
        uint64_t bytes; uint32_t cluster;
        int e=vfs_free_space(t,s->view[g].drive,&bytes,&cluster); if (e) return e;
        free=v && v->free_unknown ? 0xffffffffu : (uint32_t)(bytes/(cluster ? cluster : 512));
    }
    uint8_t b[61]; struct dos_file_far p=drive_dpb(s,g);
    if (!grd(s,p,b,sizeof(b))) return IFS_BAD_POINTER;
    dos_drive_dpb(b,g,v,total,free,spc);
    return gwr(s,p,b,sizeof(b)) ? 0 : IFS_BAD_POINTER;
}
/* Direct INT 21h claims apply only to the mounted local IFS views. The
 * floppy and unbound kernel retain the upstream dispatcher and driver. */
static int drive_query(struct dfv2_ifs *s,struct dfv2_call *k) {
    unsigned ah=k->ax>>8,al=k->ax&255,g;
    if (ah!=0x1b && ah!=0x1c && ah!=0x1f && ah!=0x32 && ah!=0x36 && ah!=0x44 && ah!=0x69 && ah!=0x73) return IFS_CHAIN;
    if (ah==0x44 && al!=8 && al!=9 && al!=0xd && al!=0xe && al!=0x11) return IFS_CHAIN;
    if (ah==0x73 && al!=2) return IFS_CHAIN;
    uint8_t current;
    if (!grd(s,layout(s)->field[DFV2_DRIVE],&current,1)) return IFS_BAD_POINTER;
    unsigned drive=ah==0x44 || ah==0x69 ? k->bx&255 : k->dx&255;
    if (ah==0x44 && al==0xd && ((k->cx&255)==0x4b || (k->cx&255)==0x6b)) drive=k->bx>>8;
    g=ah==0x1b || ah==0x1f || !drive ? current : drive-1;
    if (g>=26 || !(s->owned&(1u<<g))) return IFS_CHAIN;
    int e=view_live(s,g); if (e) return e;
    if (ah==0x69 || (ah==0x44 && (al==0xd || al==0x11))) {
        unsigned category=ah==0x69 ? 8 : k->cx>>8;
        unsigned minor=ah==0x69 ? (al ? 0x46 : 0x66) : k->cx&255;
        if (ah==0x69 && (al>1 || k->bx>>8)) return -FS_EOPNOTSUPP;
        unsigned n=dos_drive_packet_bytes(category,minor);
        if (ah==0x44 && al==0x11) return n ? 0 : -FS_EOPNOTSUPP;
        if (!n) return dos_drive_control_error(category,minor);
        struct dos_file_far packet=at(k->ds,k->dx); uint8_t b[92]={0};
        /* AH=69h's input level is BH; DS:DX is an output-only record. */
        unsigned input=ah==0x69 ? 0 : minor==0x60 ? 1 : 2;
        if (n>65536u-packet.off || !s->ops.check(s->ops.arg,lin(packet),n,true) ||
            (input && !grd(s,packet,b,input))) return IFS_BAD_POINTER;
        struct vfs_table *t=use(s,s->view[g].table,0);
        e=dos_drive_packet(t,s->view[g].drive,s->view[g].generation,category,minor,b);
        return e ? e : ugwr(s,packet,b,n) ? 0 : IFS_BAD_POINTER;
    }
    if (ah==0x44) {
        if (al==8) k->ax=(s->view[g].table->vfs->drive_flags[s->view[g].drive]&VFS_DRIVE_REMOVABLE) ? 0 : 1;
        else if (al==9) { k->ax=0x300; k->dx=s->view[g].network?0x1200:0x200; } /* direct sector I/O prohibited */
        else k->ax&=0xff00;
        return 0;
    }
    if (s->view[g].network && ah==0x36) {
        /* No DPB exists for a redirected drive; 36h asks the redirector. */
        struct dfv2_call space=*k; struct dos_file_far cds=plus(layout(s)->cds,g*layout(s)->cds_stride);
        space.es=cds.seg; space.di=cds.off;
        if ((e=do_space(s,&space))) return e;
        k->ax=space.ax&255; k->bx=space.dx; k->cx=space.cx; k->dx=space.bx; return 0;
    }
    if ((e=refresh_dpb(s,g,true))) return e;
    struct dos_file_far dp=drive_dpb(s,g);
    if (ah==0x32 || ah==0x1f) {
        k->ax&=0xff00; k->ds=dp.seg; k->bx=dp.off; return 0;
    }
    if (ah==0x73) {
        uint8_t b[63];
        if (k->cx<sizeof(b)) return IFS_DOS(24);
        w16(b,61); if (!grd(s,dp,b+2,61)) return IFS_BAD_POINTER;
        /* RBIL: only the SI=F1A6h signature exposes driver and chain. */
        if (k->si!=0xf1a6) { memset(b+2+0x13,0,4); memset(b+2+0x19,0,4); }
        return ugwr(s,at(k->es,k->di),b,sizeof(b)) ? (k->ax=0,0) : IFS_BAD_POINTER;
    }
    struct dfv2_call space=*k;
    struct dos_file_far cds=plus(layout(s)->cds,g*layout(s)->cds_stride);
    space.es=cds.seg; space.di=cds.off;
    if ((e=do_space(s,&space))) return e;
    k->cx=space.cx;
    if (ah==0x36) { k->ax=space.ax&255; k->bx=space.dx; k->dx=space.bx; }
    else {
        k->ax=(uint16_t)((k->ax&0xff00)|(space.ax&255)); k->dx=space.bx;
        dp=plus(dp,0x17); k->ds=dp.seg; k->bx=dp.off;
    }
    return 0;
}
static int do_attr(struct dfv2_ifs *s,struct dfv2_call *k,bool set) {
    char native[FS_PATH_BYTES]; unsigned g; int e=path(s,DFV2_SDA_FN1,native,&g); if (e) return e;
    struct vfs_table *t=use(s,s->view[g].table,0);
    if (set) {
        if (s->view[g].readonly) return -FS_EACCES;
        if (k->arg&~0x27u) return -FS_EACCES;
        e=vfs_attrib(t,native,(uint8_t)k->arg); return path_error(t,native,e);
    }
    const struct dos_host_gate *gate=gate_of(s,g);
    if (gate && (e=gate->check(gate,t,native,POLICY_READ))) return e==-FS_ENOENT ? path_error(t,native,e) : gate_denied(s,e);
    struct fat_entry ent; e=vfs_stat(t,native,&ent); if (e) return path_error(t,native,e);
    k->ax=ent.attr; k->bx=(uint16_t)(ent.size>>16); k->di=(uint16_t)ent.size;
    k->cx=ent.times.write_time; k->dx=ent.times.write_date; return 0;
}
static bool cds_current(struct dfv2_ifs *s,unsigned g,const char *guest_path) {
    const struct dfv2_layout *l=layout(s); uint8_t c[67];
    for (unsigned i=0;i<l->cds_count && i<26;i++) {
        if (!grd(s,plus(l->cds,i*l->cds_stride),c,sizeof(c))) continue;
        if (c[0]=='A'+g && !strncmp((const char *)c,guest_path,sizeof(c))) return true;
    }
    return false;
}
/* fx-cdslash: K2043's DosChangeDir copies the first SDA name into the CDS
 * once the redirector accepts 1105h (MS-DOS 4.0 $CHDIR does the same with
 * its WFP). Its truename keeps a trailing separator, so INT 21h/3Bh
 * "C:\JAZZ\" (Jazz Jackrabbit's SETUP.EXE) left "C:\JAZZ\" there: the
 * prompt read C:\JAZZ\> and relative names doubled the separator. An owned
 * drive's directory name drops its trailing separators here, except the
 * root's, before the directory is checked. */
static int chdir_name(struct dfv2_ifs *s) {
    struct dos_file_far p=sda(s,DFV2_SDA_FN1); uint8_t b[128];
    if (!grd(s,p,b,sizeof(b))) return IFS_BAD_POINTER;
    size_t n=0; while (n<sizeof(b) && b[n]) n++;
    if (n==sizeof(b) || n<3 || b[1]!=':' || b[0]<'A' || b[0]>'Z' || b[2]!='\\' || !(s->owned&(1u<<(b[0]-'A')))) return 0;
    size_t keep=n; while (keep>3 && (b[keep-1]=='\\' || b[keep-1]=='/')) keep--;
    uint8_t z=0; return keep==n || gwr(s,plus(p,(unsigned)keep),&z,1) ? 0 : IFS_BAD_POINTER;
}
static int do_dir(struct dfv2_ifs *s,struct dfv2_call *k) {
    unsigned sub=k->ax&255,g; char native[FS_PATH_BYTES]; int e=sub==0x05 ? chdir_name(s) : 0; if (e) return e;
    e=path(s,DFV2_SDA_FN1,native,&g); if (e) return e;
    struct vfs_table *t=use(s,s->view[g].table,0);
    if (sub==0x05) {
        if (!native[3]) return 0;
        const struct dos_host_gate *gate=gate_of(s,g);
        if (gate && (e=gate->check(gate,t,native,POLICY_READ)))
            return e==-FS_ENOENT || e==-FS_ENOTDIR ? IFS_BAD_PARENT : gate_denied(s,e);
        struct fat_entry ent; e=vfs_stat(t,native,&ent);
        if (e) return e==-FS_ENOENT || e==-FS_ENOTDIR ? IFS_BAD_PARENT : e;
        return (ent.attr&0x10) ? 0 : IFS_BAD_PARENT;
    }
    if (s->view[g].readonly) return -FS_EACCES;
    if (sub==0x03) { e=vfs_mkdir(t,native,0); return e==-FS_EEXIST ? -FS_EACCES : path_error(t,native,e); }
    char guest[FS_PATH_BYTES]; memcpy(guest,native,FS_PATH_BYTES); guest[0]=(char)('A'+g);
    if (cds_current(s,g,guest)) return IFS_CURRENT_DIRECTORY;
    e=vfs_rmdir(t,native);
    return e==-FS_ENOENT || e==-FS_ENOTDIR ? IFS_BAD_PARENT : e;
}
static int do_rename(struct dfv2_ifs *s,struct dfv2_call *k) {
    (void)k; char from[FS_PATH_BYTES],to[FS_PATH_BYTES]; unsigned g,h;
    int e=path(s,DFV2_SDA_FN1,from,&g); if (e) return e;
    e=path(s,DFV2_SDA_FN2,to,&h); if (e==IFS_CHAIN || (!e && h!=g)) return IFS_DOS(17);
    if (e) return e;
    if (s->view[g].readonly) return -FS_EACCES;
    struct vfs_table *t=use(s,s->view[g].table,0);
    e=vfs_rename(t,from,to); return path_error(t,from,e);
}
static __attribute__((noinline)) int do_delete(struct dfv2_ifs *s,struct dfv2_call *k) {
    (void)k; char native[FS_PATH_BYTES]; unsigned g; int e=path(s,DFV2_SDA_FN1,native,&g); if (e) return e;
    if (s->view[g].readonly) return -FS_EACCES;
    struct vfs_table *t=use(s,s->view[g].table,0);
    if (!wildcard(leaf(native))) { e=vfs_delete(t,native); return path_error(t,native,e); }
    /* Wildcards (RBIL 2F/1113h): delete every normal match, first error stops. */
    unsigned deleted=0;
    for (unsigned guard=0;guard<4096;guard++) {
        struct vfs_find find; struct fat_entry ent;
        e=ifs_find_first(s,t,native,VFS_FIND_DOS,&find,&ent);
        if (e) break;
        const char *actual=ent.alias[0] ? ent.alias : ent.name;
        char victim[FS_PATH_BYTES]; size_t dir=(size_t)(leaf(native)-native),n=strlen(actual);
        if (dir+n+1>FS_PATH_BYTES) return -FS_ENAMETOOLONG;
        memcpy(victim,native,dir); memcpy(victim+dir,actual,n+1);
        if ((e=vfs_delete(t,victim))) return e;
        deleted++;
    }
    return deleted ? 0 : e==-FS_ENOENT ? path_error(t,native,e) : e;
}

/* ---- search: 21-byte SDB (dm_drive|80h, template, attribute, 8 bytes ours)
 * followed by the 32-byte entry FreeDOS's pop_dmp copies (dosfns.c:977). */
static uint16_t search_check(const struct dfv2_ifs_search *c,uint32_t cursor) { return (uint16_t)((c->nonce^(cursor*0x9e3779b1u))>>8); }
static int put_entry(struct dfv2_ifs *s,struct dos_file_far dta,unsigned index,const struct dfv2_ifs_search *c,
                     uint32_t cursor,const struct fat_entry *ent) {
    uint8_t b[53]; memset(b,0,sizeof(b));
    b[0]=(uint8_t)(0x80|c->guest); fcb_name(s,c->find.pattern,b+1); b[12]=c->find.attr_mask&0x3f;
    b[13]=(uint8_t)index; b[14]=(uint8_t)(c->nonce>>24); w32(b+15,cursor); w16(b+19,search_check(c,cursor));
    int e=short_name(s,c->table,&c->find,ent); if (e) return e;
    fcb_name(s,s->oem_short,b+21); b[32]=ent->attr; w16(b+43,ent->times.write_time); w16(b+45,ent->times.write_date);
    w16(b+47,(uint16_t)ent->first); w32(b+49,ent->size);
    return gwr(s,dta,b,sizeof(b)) ? 0 : IFS_BAD_POINTER;
}
/* sec-k05: a gated view lists only entries the retained subject may READ
 * (credential-filtered D:/E:, contract 8.4): stable 8.3 aliases from the
 * real resolver, never a hidden/private name. ENOENT ends the search. */
static int find_filtered(struct dfv2_ifs *s,const struct dos_host_gate *gate,struct vfs_table *t,
                         void *directory,struct vfs_find *find,struct fat_entry *ent,int e) {
    for (unsigned guard=0;gate && !e;guard++) {
        if (guard>=65536u) return -FS_ELOOP;
        int visible=directory ? gate->child(gate,t,directory,ent->alias[0] ? ent->alias : ent->name,POLICY_READ) : -FS_EACCES;
        if (!visible) return 0;
        if (visible!=-FS_EACCES && visible!=-FS_ENOENT && visible!=-FS_ENOTDIR && visible!=-FS_EILSEQ &&
            visible!=-FS_EINVAL && visible!=-FS_ENAMETOOLONG) return visible;
        s->stats.hidden++;
        e=ifs_find_next(s,t,find,ent);
    }
    return e;
}
static void search_drop(struct dfv2_ifs *s,struct dfv2_ifs_search *c) {
    const struct dos_host_gate *gate=gate_of(s,c->guest);
    if (c->directory && gate) gate->release(gate,c->table,c->directory);
    c->directory=0; c->used=false;
}
/* img53L: a DOS device name in an existing directory ("IF EXIST
 * C:\TEMP\NUL", the batch idiom FDAUTO.BAT uses for C:\TEMP). FreeDOS
 * DosFindFirst (kernel/dosfns.c, K2043) hands a redirected drive's search to
 * the redirector before its own IS_DEVICE branch, so the IFS answers for its
 * drives as the kernel does for local ones: one D_DEVICE (40h) entry named
 * by the device, no wildcards, and the next search ends (index FFh). */
static int put_device(struct dfv2_ifs *s,struct dos_file_far dta,unsigned g,const struct fat_entry *entry,uint8_t attr) {
    uint8_t b[53]; memset(b,0,sizeof(b));
    b[0]=(uint8_t)(0x80|g); fcb_name(s,entry->name,b+1);
    memcpy(b+21,b+1,11); b[12]=attr&0x3f; b[13]=0xff; b[32]=0x40;
    w16(b+43,entry->times.write_time); w16(b+45,entry->times.write_date);
    s->stats.finds++;
    return gwr(s,dta,b,sizeof(b)) ? 0 : IFS_BAD_POINTER;
}
static __attribute__((noinline)) int do_find(struct dfv2_ifs *s,bool first) {
    uint8_t d[4]; if (!grd(s,sda(s,DFV2_SDA_DTA),d,4)) return IFS_BAD_POINTER;
    struct dos_file_far dta=at(u16(d+2),u16(d)); struct fat_entry ent; int e;
    for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) {
        struct dfv2_ifs_search *c=&s->search[i];
        if (c->used && c->find.generation!=c->table->vfs->generation[c->find.drive]) search_drop(s,c);
    }
    uint8_t psp_b[2]; if (!grd(s,sda(s,DFV2_SDA_PSP),psp_b,2)) return IFS_BAD_POINTER;
    uint16_t psp=u16(psp_b);
    if (first) {
        char native[FS_PATH_BYTES]; unsigned g; if ((e=path(s,DFV2_SDA_FN1,native,&g))) return e;
        uint8_t attr; if (!grd(s,sda(s,DFV2_SDA_ATTR),&attr,1)) return IFS_BAD_POINTER;
        struct vfs_table *t=use(s,s->view[g].table,psp); struct vfs_find find;
        struct dos_file_far dev; uint16_t dev_attr;
        e=device_lookup(s,native,&dev,&dev_attr);
        if (e<0) return e;
        if (e) {
            if ((e=device_parent(s,g,t,native))) return e;
            if ((e=device_entry(s,native,&ent))) return e;
            return put_device(s,dta,g,&ent,attr);
        }
        const struct dos_host_gate *gate=gate_of(s,g);
        void *directory=0;
        if (gate) {
            /* Enumeration needs READ on the real directory (each ancestor
             * traversed); a private directory is not listed at all.
             * "X:\\DIR\\pattern" -> "X:\\DIR"; the root is "X:\\". */
            char *dir=(char *)s->io; size_t cut=(size_t)(leaf(native)-native);
            if (cut<3) return IFS_BAD_POINTER;
            if (cut>3) cut--;
            memcpy(dir,native,cut); dir[cut]=0;
            if ((e=gate->retain(gate,t,dir,POLICY_READ,-1,&directory)))
                return e==-FS_ENOENT || e==-FS_ENOTDIR ? IFS_BAD_PARENT : gate_denied(s,e);
        }
        e=ifs_find_first(s,t,native,(uint8_t)((attr&0x3f)|VFS_FIND_DOS),&find,&ent);
        if (gate) e=find_filtered(s,gate,t,directory,&find,&ent,e);
        if (e) {
            if (directory) gate->release(gate,t,directory);
            if (e!=-FS_ENOENT) return e; e=path_error(t,native,e);
            return e==-FS_ENOENT ? IFS_DOS(18) : e;
        }
        struct dfv2_ifs_search *c=0; unsigned index=0;
        for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) {
            struct dfv2_ifs_search *o=&s->search[i];
            /* fx-acc28: an fs_ro directory (the CD as E:) is named by
             * ro_directory; its FAT directory field is always 0. */
            if (o->used && !o->lfn && o->psp==psp && o->table==t && o->guest==g && o->find.directory==find.directory &&
                o->find.ro==find.ro && o->find.ro_directory==find.ro_directory &&
                o->find.attr_mask==find.attr_mask && !strncmp(o->find.pattern,find.pattern,sizeof(find.pattern))) { c=o; index=i; break; }
            if (!o->used && !c) { c=o; index=i; }
        }
        if (!c) { /* Explicit LFN handles cannot be evicted by a DTA search. */
            for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) if (!s->search[i].lfn && (!c || s->search[i].stamp<c->stamp)) { c=&s->search[i]; index=i; }
            if (!c) { if (directory) gate->release(gate,t,directory); return IFS_DOS(4); }
            search_drop(s,c);
        }
        if (!c->used) {
            *c=(struct dfv2_ifs_search){.used=true,.guest=(uint8_t)g,.psp=psp,.nonce=++s->nonce*0x2545f491u,.table=t,.find=find,
                .directory=directory};
            directory=0;
        }
        else if (find.cursor>c->find.cursor) c->find.cursor=find.cursor;
        if (directory) gate->release(gate,t,directory);   /* an equal live search already holds one */
        c->stamp=++s->stamp; s->stats.finds++;
        return put_entry(s,dta,index,c,find.cursor,&ent);
    }
    uint8_t b[21]; if (!grd(s,dta,b,sizeof(b))) return IFS_BAD_POINTER;
    unsigned index=b[13]; uint32_t cursor=u32(b+15);
    if ((b[0]&0x80) && index==0xff) return IFS_DOS(18);   /* after a device entry (put_device) */
    if (!(b[0]&0x80) || index>=DFV2_IFS_SEARCHES) return IFS_CHAIN;
    struct dfv2_ifs_search *c=&s->search[index];
    if (!c->used || c->lfn || (uint8_t)(c->nonce>>24)!=b[14] || u16(b+19)!=search_check(c,cursor) || cursor>c->find.cursor ||
        (b[0]&0x7f)!=c->guest) return IFS_DOS(18);
    if (!(s->owned&(1u<<c->guest))) return IFS_CHAIN;
    struct vfs_find find=c->find; find.cursor=cursor;
    use(s,c->table,psp); e=ifs_find_next(s,c->table,&find,&ent);
    const struct dos_host_gate *gate=gate_of(s,c->guest);
    if (gate) e=find_filtered(s,gate,c->table,c->directory,&find,&ent,e);
    if (e) { if (e!=-FS_ENOENT) search_drop(s,c); return e==-FS_ENOENT ? IFS_DOS(18) : e; }
    if (find.cursor>c->find.cursor) c->find.cursor=find.cursor;
    c->stamp=++s->stamp; s->stats.finds++;
    return put_entry(s,dta,index,c,find.cursor,&ent);
}
static void process_end(struct dfv2_ifs *s,uint16_t psp) {
    for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) if (s->search[i].used && s->search[i].psp==psp) search_drop(s,&s->search[i]);
}
static int flush_all(struct dfv2_ifs *s) {
    for (unsigned g=0;g<26;g++) if (s->owned&(1u<<g) && !s->view[g].readonly && !view_live(s,g)) {
        bool duplicate=false;
        for (unsigned h=0;h<g;h++) if (s->owned&(1u<<h) && s->view[h].table==s->view[g].table && s->view[h].drive==s->view[g].drive) duplicate=true;
        if (!duplicate) {
            int e=dos_storage_flush_drive(use(s,s->view[g].table,0),s->view[g].drive,&s->request);
            if (e) return e;
        }
    }
    return 0;
}

/* ---- errors and the critical result ---------------------------------- */
/* f3-61c: name of a failed request for its evidence record (8.3 leaf, no
 * drive or directory; at most 12 characters). */
static void failure_name(struct dfv2_ifs *s,const struct dfv2_call *k,unsigned sub,char out[13]) {
    out[0]=0;
    if (sub==0x06 || sub==0x07 || sub==0x08 || sub==0x09 || sub==0x0a || sub==0x21) {
        int i=slot(s,k->es,k->di); struct sft f;
        if (i<0 || !sft_read(s,(unsigned)i,&f)) return;
        unsigned n=0;
        for (unsigned c=0;c<8 && f.b[0x20+c]!=' ';c++) out[n++]=(char)f.b[0x20+c];
        if (f.b[0x28]!=' ') { out[n++]='.'; for (unsigned c=8;c<11 && f.b[0x20+c]!=' ';c++) out[n++]=(char)f.b[0x20+c]; }
        out[n]=0; return;
    }
    if (sub==0x1c || sub==0x0c) return;   /* find-next, free space: no name */
    uint8_t b[128]; if (!grd(s,sda(s,DFV2_SDA_FN1),b,sizeof(b))) return;
    size_t len=0,start=0; while (len<sizeof(b) && b[len]) { if (b[len]=='\\' || b[len]==':') start=len+1; len++; }
    if (len==sizeof(b)) return;
    unsigned n=0; for (size_t c=start;c<len && n<12;c++) out[n++]=(char)b[c];
    out[n]=0;
}
/* *cause: the extended error (59h class of the failure) for the INT 24h DI. */
static void dos_error(struct dfv2_call *k,int e,bool writing,unsigned *cause) {
    unsigned c;
    if (e<=-1000) c=*cause=(unsigned)(-e-1000);
    else { struct dos_file_error x; dos_file_error_from_fs(&x,e,writing); c=*cause=x.code;
        if (e==-VFS_ESHARE || e==-VFS_ECRITICAL_SHARE) c=5; }  /* as f3-49 (dos_file.c): caller sees 05h */
    k->ax=(uint16_t)c; k->flags|=1;
}
/* The direct hook returns before FreeDOS's error epilogue. Publish the
 * same SDA fields that AH=59h reads, retaining the extended sharing cause. */
static void lfn_extended_error(struct dfv2_ifs *s,int e,bool writing,unsigned code) {
    struct dos_file_error x; dos_file_error_from_fs(&x,e,writing);
    if (e<=-1000) {
        x=(struct dos_file_error){(uint16_t)code,7,4,1};
        switch (code) {
        case 2: case 3: case 18: x.class_=8; x.action=3; x.locus=2; break;
        case 4: x.class_=1; break;
        case 5: case 16: x.class_=3; x.action=3; x.locus=2; break;
        case 15: x.class_=8; x.action=3; x.locus=2; break;
        case 17: x.class_=9; x.action=3; x.locus=2; break;
        case DFV2_FAIL_ON_INT24: x.class_=5; x.action=3; x.locus=2; break;
        }
    }
    uint8_t b[5]={x.locus,0,0,x.action,x.class_}; w16(b+1,x.code);
    (void)gwr(s,sda(s,3),b,sizeof(b));
}
/* fx-dosvm-beta1: device and media conditions only (the INT 24h DI codes
 * 00h-0Ch). Elapsed time is never one: request() waits out VFS_ETIMEOUT. */
static bool critical_error(int e,unsigned sub) {
    return e==-VFS_ECRITICAL_SHARE || e==-FS_EIO || e==-FS_EUCLEAN || e==-FS_EQUARANTINED || e==-FS_EAGAIN || e==-FS_ENXIO ||
           e==-FS_EROFS || (e==-VFS_ELOCK && (sub==0x08 || sub==0x09));
}
static bool same_request(const struct dfv2_call *a,const struct dfv2_call *b) {
    return a->ax==b->ax && a->bx==b->bx && a->cx==b->cx && a->dx==b->dx && a->si==b->si && a->di==b->di &&
           a->ds==b->ds && a->es==b->es && a->frame_ss==b->frame_ss && a->frame_sp==b->frame_sp && a->arg==b->arg;
}
static int dispatch(struct dfv2_ifs *s,struct dfv2_call *k,unsigned sub) {
    switch (sub) {
    case 0x01: case 0x03: case 0x05: return do_dir(s,k);
    case 0x06: return do_close(s,k,false);
    case 0x07: return do_close(s,k,true);
    case 0x08: return do_rw(s,k,false);
    case 0x09: return do_rw(s,k,true);
    case 0x0a: return do_lock(s,k);
    case 0x0c: return do_space(s,k);
    case 0x0e: return do_attr(s,k,true);
    case 0x0f: return do_attr(s,k,false);
    case 0x11: return do_rename(s,k);
    case 0x13: return do_delete(s,k);
    case 0x16: case 0x17: case 0x2e: return do_open(s,k);
    case 0x1b: return do_find(s,true);
    case 0x1c: return do_find(s,false);
    case 0x21: return do_seek_end(s,k);
    case 0x20: { int e=flush_all(s); return e ? e : IFS_CHAIN; } /* other redirectors still flush */
    case 0x22: process_end(s,k->ds); return IFS_CHAIN;    /* DS = terminating PSP */
    default: return IFS_CHAIN;   /* 1100h, 111Dh, 111E/1Fh, 1123h, 1125h: unowned/upstream */
    }
}
#include "dos_unified_lfn.inc"
static enum dos_file_result request(void *arg,unsigned role,struct dfv2_call *k,struct dfv2_critical *c) {
    struct dfv2_ifs *s=arg;
    bool direct=role==DFV2_ROLE_DIRECT;
    if (!s->active || (!direct && (role!=DFV2_ROLE_LOCAL || (k->ax>>8)!=0x11))) return DOS_FILE_CHAIN;
    s->stats.requests++;
    unsigned sub=k->ax&255;
    bool lfn=direct && (k->ax>>8)==0x71;
    if(direct)network_sync(s);
    bool lfn_write=lfn && (sub==0x39 || sub==0x3a || sub==0x41 || sub==0x56 ||
        (sub==0x6c && ((k->bx&3) || (k->dx&0x10) || (k->dx&15)==2)) ||
        (sub==0x43 && ((k->bx&255)==1 || (k->bx&255)==3 || (k->bx&255)==5 || (k->bx&255)==7)));
    bool times_write=direct && (k->ax==0x5705 || k->ax==0x5707); /* fx-bc-nw4 */
    bool durable=times_write || lfn_write || (lfn && sub==0x6c) || (!direct && (sub==0x01 || sub==0x03 || sub==0x05 || sub==0x06 || sub==0x07 ||
        sub==0x09 || sub==0x0e || sub==0x11 || sub==0x13 || sub==0x17 || sub==0x20 || sub==0x2e));
    struct dfv2_call original=*k;
    if (k->retry) {
        if (!s->retry.armed || !same_request(&s->retry.call,k)) {
            s->retry.armed=false; k->ax=0x1f; k->flags|=1;
            if (lfn) lfn_extended_error(s,IFS_DOS(31),false,31);
            return DOS_FILE_DONE;
        }
        s->stats.retries++;
    }
    s->retry.armed=false; s->close_report=false;
    bool mutation=lfn ? lfn_write : times_write || (durable && sub!=0x06 && sub!=0x07 && sub!=0x20);
    uint64_t start=now(s); uint64_t completed;
    uint32_t commits=s->write_progress ? s->write_progress(s->host.arg,&completed) : 0;
    unsigned attempts=0; int e;
    for (;;) {
        attempts++; begin(s,start);
        struct fs_request_scope scope; fs_request_enter(&scope,&s->request);
        bool device=false; e=0;
        if (lfn && sub==0x6c) { e=lfn_device_open(s,k); if (e==IFS_CHAIN) e=0; else device=true; }
        /* 716Ch admits only its actual create/replace/write branch after trying
         * a nonmutating open-or-create. The LFN open routine owns that decision. */
        if (!e && !device && lfn_write && sub!=0x6c) e=lfn_mutation_drive(s,k);
        if (!e && !device && mutation && !(lfn && sub==0x6c) && s->write_ready) e=s->write_ready(s->host.arg);
        if (!e && !device)e=lfn?lfn_service(s,k):direct?(k->ax>>8)==0x5f?network_direct(s,k):(k->ax>>8)==0x57?handle_times(s,k):drive_query(s,k):dispatch(s,k,sub);
        fs_request_leave(&scope);
        /* fx-dosvm-beta1: -VFS_ETIMEOUT here is an internal bounded wait
         * (journal capacity without progress, a command's queue age, a
         * storage scope opened without a DOS parent), never a device error:
         * those arrive as EIO/EQUARANTINED/EROFS/ENXIO/EUCLEAN. Each attempt
         * has unwound its locks, so the request is replayed exactly as the
         * guest's Retry would replay it, until it ends otherwise. */
        if (e!=-VFS_ETIMEOUT || cancelled(s)) break;
        *k=original; s->stats.reattempts++; pause_(s);
    }
    uint64_t elapsed=now(s)-start;
    if (attempts>1 || elapsed>=DOS_FILE_BUDGET_US) {
        s->stats.slow++;
        uint64_t log_time=now(s);
        if (klog && (s->stats.slow<=DFV2_IFS_FAILURES || log_time>=s->slow_log_next)) {
            char name[13]={0};
            if (lfn) lfn_failure_name(s,&original,name); else if (!direct) failure_name(s,&original,sub,name);
            for (unsigned i=0;name[i];i++) if ((uint8_t)name[i]<32 || (uint8_t)name[i]>126) name[i]='?';
            uint32_t after=s->write_progress ? s->write_progress(s->host.arg,&completed) : 0;
            klog("[dosvm] ifs-slow fn=%04x name=%s ms=%u attempts=%u result=%d commits=%u wait=%u wait_ms=%u vm=%u generation=%u",
                 (unsigned)original.ax,name,(unsigned)(elapsed/1000u),attempts,e==IFS_CHAIN ? 0 : e,after-commits,
                 s->wait.valid ? (unsigned)s->wait.reason : 0u,s->wait.valid ? (unsigned)(s->wait.elapsed_us/1000u) : 0u,s->vm,s->generation);
            s->slow_log_next=log_time+1000000u;
        }
    }
    if (e==IFS_CHAIN) { *k=original; s->stats.chained++; return DOS_FILE_CHAIN; }
    s->stats.owned++;
    if (!e) { k->flags&=~1u; return DOS_FILE_DONE; }
    bool writing=lfn_write || times_write || (!direct && (sub==0x09 || sub==0x0e || sub==0x13 || sub==0x11 || sub==0x03 || sub==0x01 || sub==0x17));
    writing|=s->close_report;   /* fx-dosclose: the lost write is a write fault (29) */
    unsigned code; *k=original; dos_error(k,e,writing,&code);
    if (lfn) lfn_extended_error(s,e,writing,code);
    struct dfv2_ifs_failure failure={.fn=original.ax,.error=k->ax};
    if (lfn) lfn_failure_name(s,&original,failure.name);
    else if (!direct) failure_name(s,&original,sub,failure.name);
    if (s->stats.failed<DFV2_IFS_FAILURES) s->failure[s->stats.failed]=failure;
    uint64_t log_time=now(s);
    if (klog && (s->stats.failed<DFV2_IFS_FAILURES || log_time>=s->failure_log_next)) {
        /* Guest-owned names must not inject control characters into serial.
         * Continue sampling after the evidence table fills, so a later disk
         * failure is still visible without an unbounded error-log burst. */
        for (unsigned i=0;failure.name[i];i++)
            if ((uint8_t)failure.name[i]<32 || (uint8_t)failure.name[i]>126) failure.name[i]='?';
        klog("[dosvm] ifs-fail fn=%04x err=%d name=%s dos=%u vm=%u generation=%u",
             (unsigned)failure.fn,e,failure.name,(unsigned)failure.error,s->vm,s->generation);
        s->failure_log_next=log_time+1000000u;
    }
    s->stats.failed++;
    /* DOS critical-error producers (f3-49 DF5 set): genuine INT 24h through
     * the kernel unless the open mode asked for none (O_NOCRIT, 6Ch bit 13). */
    bool nocrit=direct && ((original.ax>>8)==0x69 || (lfn && sub==0x6c && (original.bx&O_NOCRIT)));
    if (!direct && (sub==0x08 || sub==0x09 || sub==0x0a || sub==0x06 || sub==0x07 || sub==0x21)) {
        int i=slot(s,k->es,k->di); struct sft f;
        if (i>=0 && sft_read(s,(unsigned)i,&f)) nocrit=(u16(f.b+2)&O_NOCRIT)!=0;
    } else if (!direct && sub==0x2e) {
        uint8_t m[2]; if (grd(s,sda(s,DFV2_SDA_EXT_MODE),m,2)) nocrit=(u16(m)&O_NOCRIT)!=0;
    }
    if (critical_error(e,sub) && !nocrit && !vfs_request_check(&s->request)) {
        unsigned g=2; char native[FS_PATH_BYTES]; struct sft f; int i=slot(s,k->es,k->di);
        struct sft hf; struct dfv2_ifs_file *hr=0; unsigned hi=0;
        if (lfn) g=s->lfn.drive;
        else if (direct && (original.ax>>8)==0x57) { if (!handle_sft(s,original.bx,&hf,&hr,&hi,false)) g=hr->guest; }
        else if (direct) {
            uint8_t current=2; (void)grd(s,layout(s)->field[DFV2_DRIVE],&current,1);
            unsigned ah=original.ax>>8,drive=ah==0x44 || ah==0x69 ? original.bx&255 : original.dx&255;
            if (ah==0x44 && (original.ax&255)==0xd && ((original.cx&255)==0x4b || (original.cx&255)==0x6b))
                drive=original.bx>>8;
            g=ah==0x1b || ah==0x1f || !drive ? current : drive-1;
        } else if (i>=0 && sft_read(s,(unsigned)i,&f) && (u16(f.b+5)&SFT_FSHARED)) g=u16(f.b+5)&0x3f;
        else { unsigned pg=2; int pe=path(s,DFV2_SDA_FN1,native,&pg); if (pe!=IFS_CHAIN && pe!=IFS_BAD_POINTER) g=pg; }
        /* fx-dosclose: a close that already released its SFT reports a write
         * that cannot be repeated: Fail/Abort only (AH bit 4 clear); FreeDOS
         * CriticalError turns a disallowed Retry into Fail. */
        uint8_t flags=(uint8_t)((s->close_report ? 0x08 : 0x18)|(writing ? 1 : 0));
        c->ax=(uint16_t)(flags<<8|(g&0x1f)); c->di=(uint16_t)(code>=19 && code<=36 ? code-19 : 12);
        c->bp=layout(s)->driver_seg; c->si=0; c->raise=true;
        if (!s->close_report) { s->retry.armed=true; s->retry.call=original; s->retry.call.retry=1; }
        s->stats.critical++;
    }
    return DOS_FILE_DONE;
}
static enum dos_file_result complete(void *arg,unsigned reply,struct dfv2_call *k) {
    (void)arg; (void)reply; k->ax=0x1f; k->flags|=1; return DOS_FILE_DONE;   /* no monitor PENDING producer */
}

/* ---- activation barrier: event 0 phase 1 (after init_kernel, before
 * DoInstall). prepare checks everything and mounts; commit only publishes. */
static int prepare(void *arg,unsigned event,uint16_t psp,uint16_t parent) {
    struct dfv2_ifs *s=arg; (void)psp; (void)parent;
    if (event!=DFV2_EVENT_BIND || !s->unified->staged) return 0;   /* phase 0 and lifecycle: nothing native */
    const struct dfv2_layout *l=s->unified->staged;
    if (s->active || s->mounted) { s->why="activation repeated"; s->stats.refusals++; return 5; }
    if (!lin(l->drive_dpb)) { s->why="no local query DPB bank"; s->stats.refusals++; return 87; }
    if (l->sda_bytes<DFV2_SDA_EXT_MODE+2) { s->why="SDA too short for the redirector fields"; s->stats.refusals++; return 87; }
    memset(s->view,0,sizeof(s->view));
    int e=s->host.mount ? s->host.mount(s->host.arg,s) : -FS_EIO;
    if (e) { s->why="native mount failed"; s->stats.refusals++; memset(s->view,0,sizeof(s->view)); return e<0 ? 31 : e; }
    s->mounted=true;
    uint32_t owned=0; const char *why=0; s->dpb_count=0; s->disk_device=(struct dos_file_far){0,0};
    for (unsigned g=0;g<26 && !why;g++) {
        if (!s->view[g].table) continue;
        if (g>=l->cds_count) { why="owned drive beyond LASTDRIVE"; break; }
        uint8_t c[88]; struct dos_file_far p=plus(l->cds,g*l->cds_stride);
        if (!s->ops.check(s->ops.arg,lin(p),88,true)) { why="CDS not writable"; break; }
        s->ops.read(s->ops.arg,lin(p),c,88);
        uint16_t flags=u16(c+0x43);
        if (flags&0xb000) why="owned drive is already network/JOIN/SUBST";
        else if (g==2 && !(flags&0x4000)) why="C: is not a local drive";
        owned|=1u<<g;
    }
    if (!why && !(owned&(1u<<2))) why="no C: view";
    /* Keep genuine floppy DPBs in the List of Lists. Replace only managed
     * entries; their native FAT bindings must never become host authority. */
    for (unsigned g=0;g<l->cds_count && !why;g++) {
        uint8_t c[88],b[61]; struct dos_file_far p=plus(l->cds,g*l->cds_stride);
        if (!grd(s,p,c,sizeof(c))) { why="CDS not readable"; break; }
        struct dos_file_far dp=at(u16(c+0x47),u16(c+0x45));
        if (g==2 && lin(dp)) {
            if (!grd(s,dp,b,sizeof(b))) { why="bootstrap DPB not readable"; break; }
            s->disk_device=at(u16(b+0x15),u16(b+0x13));
        }
        if (!(owned&(1u<<g)) && (u16(c+0x43)&0xc000)==0x4000 && lin(dp)) {
            if (!s->ops.check(s->ops.arg,lin(dp),61,true)) { why="floppy DPB not writable"; break; }
            bool duplicate=false;
            for (unsigned i=0;i<s->dpb_count;i++) if (lin(s->dpb_chain[i])==lin(dp)) duplicate=true;
            if (!duplicate) s->dpb_chain[s->dpb_count++]=dp;
        }
    }
    for (unsigned g=0;g<26 && !why;g++) if (owned&(1u<<g))
        s->dpb_chain[s->dpb_count++]=plus(l->drive_dpb,g*61u);
    /* Drain: no bootstrap regular file may still be open on an owned drive
     * (CONFIG.SYS is closed; devices are not files). */
    for (unsigned i=0;i<l->sft_count && !why;i++) {
        uint8_t f[59];
        if (!s->ops.check(s->ops.arg,lin(l->slot[i]),59,false)) { why="SFT not readable"; break; }
        s->ops.read(s->ops.arg,lin(l->slot[i]),f,59);
        uint16_t flags=u16(f+5);
        if (u16(f) && !(flags&0x80) && (owned&(1u<<(flags&0x3f)))) why="bootstrap regular file still open on an owned drive";
    }
    if (why) {
        s->why=why; s->stats.refusals++;
        if (s->host.unmount) s->host.unmount(s->host.arg,s);
        s->mounted=false; memset(s->view,0,sizeof(s->view)); return 5;
    }
    s->owned=owned; return 0;
}
static void commit(void *arg,unsigned event,uint16_t psp) {
    struct dfv2_ifs *s=arg; (void)psp;
    if (event!=DFV2_EVENT_BIND || !s->mounted || s->active) return;
    const struct dfv2_layout *l=&s->unified->layout;
    /* Publication: every owned CDS becomes a local physical IFS drive,
     * before the kernel publishes the hooks; the extents were pinned. */
    for (unsigned g=0;g<26;g++) if (s->owned&(1u<<g)) {
        uint8_t c[88]; struct dos_file_far p=plus(l->cds,g*l->cds_stride);
        s->ops.read(s->ops.arg,lin(p),c,88);
        if (!(u16(c+0x43)&0x4000)) {           /* a new drive letter: "X:\" root */
            memset(c,0,88); c[0]=(uint8_t)('A'+g); c[1]=':'; c[2]='\\'; w16(c+0x4f,2);
        }
        w16(c+0x43,DFV2_CDS_IFS);
        struct dos_file_far dp=drive_dpb(s,g);
        w16(c+0x45,dp.off); w16(c+0x47,dp.seg);
        c[0x51]=2;                   /* IFS transport, independent of CDSNETWDRV */
        uint8_t b[61]={0}; b[1]=(uint8_t)g;
        w16(b+0x13,s->disk_device.off); w16(b+0x15,s->disk_device.seg);
        s->ops.write(s->ops.arg,lin(dp),b,sizeof(b));
        (void)refresh_dpb(s,g,false); /* checked resident storage, no I/O */
        s->ops.write(s->ops.arg,lin(p),c,88);
    }
    for (unsigned i=0;i<s->dpb_count;i++) {
        struct dos_file_far next=i+1<s->dpb_count ? s->dpb_chain[i+1] : at(0xffff,0xffff);
        uint8_t b[4]; w16(b,next.off); w16(b+2,next.seg);
        s->ops.write(s->ops.arg,lin(plus(s->dpb_chain[i],0x19)),b,4);
    }
    if (s->dpb_count) {
        uint8_t b[4]; w16(b,s->dpb_chain[0].off); w16(b+2,s->dpb_chain[0].seg);
        s->ops.write(s->ops.arg,lin(l->lol),b,4);
    }
    s->active=true; s->stats.activations++;
}
static void destroy(void *arg) {
    struct dfv2_ifs *s=arg;
    s->active=false; s->retry.armed=false;
    for (unsigned i=0;i<DFV2_SFT_MAX;i++) release_file(s,&s->file[i]);
    for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) search_drop(s,&s->search[i]);
    memset(s->search,0,sizeof(s->search));
    if (s->mounted && s->host.unmount) s->host.unmount(s->host.arg,s);
    s->mounted=false; s->owned=0; memset(s->view,0,sizeof(s->view));
}
void dfv2_ifs_backend(struct dfv2_ifs *s,struct dfv2_backend *b) {
    static const uint8_t claims[32]={
        [0x0e>>3]=1u<<(0x0e&7),
        [0x1b>>3]=(1u<<(0x19&7))|(1u<<(0x1b&7))|(1u<<(0x1c&7))|(1u<<(0x1f&7)),
        [0x32>>3]=(1u<<(0x32&7))|(1u<<(0x36&7)),
        [0x39>>3]=(1u<<(0x39&7))|(1u<<(0x3a&7))|(1u<<(0x3b&7))|(1u<<(0x3c&7))|(1u<<(0x3d&7)),
        [0x41>>3]=(1u<<(0x41&7))|(1u<<(0x43&7))|(1u<<(0x44&7))|(1u<<(0x47&7)),
        [0x4e>>3]=(1u<<(0x4e&7))|(1u<<(0x4f&7)),
        [0x56>>3]=(1u<<(0x56&7))|(1u<<(0x57&7)),   /* fx-bc-nw4: 5704h-5707h */[0x5b>>3]=(1u<<(0x5b&7))|(1u<<(0x5f&7)),
        [0x69>>3]=1u<<(0x69&7)|(1u<<(0x6c&7)),[0x73>>3]=(1u<<(0x73&7))|(1u<<(0x71&7))};
    *b=(struct dfv2_backend){prepare,commit,request,complete,destroy,claims,s};
}
