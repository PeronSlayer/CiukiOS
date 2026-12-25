/* SetupAPI destination-file semantics (setup_files.h). Freestanding: no
 * allocation, no I/O, every extent checked before it is read.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "setup_files.h"
#include "package.h"
#include "../../../sdk/private/system_ansi.h"
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif
static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0]|(uint16_t)p[1]<<8); }
static uint32_t u32(const uint8_t *p) { return u16(p)|(uint32_t)u16(p+2)<<16; }
static size_t length(const char *s) { size_t n=0;while(s[n]) n++;return n; }
int ndp_dirid_leaf(uint32_t dirid,const char *subdir,const char *name,char *out,size_t capacity)
{
    if(!name || !out || !capacity || !ndp_long_name(name)) return -22;
    const char *dir=ndp_dirid_folder(dirid);
    if(!dir) return -2;
    if(subdir && *subdir=='\\') subdir++;
    if(subdir && *subdir && !ndp_long_relative(subdir)) return -22;
    const char *parts[3]={dir,subdir?subdir:"",name};
    size_t at=0;
    for(unsigned i=0;i<3;i++) {
        if(!*parts[i]) continue;
        size_t n=length(parts[i]);
        if(at && at+1>=capacity) return -36;
        if(at) out[at++]='\\';
        if(n>=capacity-at) return -36;
        for(size_t k=0;k<n;k++) out[at+k]=parts[i][k]=='/'?'\\':parts[i][k];
        at+=n;
    }
    out[at]=0;return 0;
}
int ndp_ansi_utf8(uint32_t page,const char *ansi,char *out,size_t capacity)
{
    if(!ansi || !out || !capacity) return -22;
    size_t at=0;
    for(const char *p=ansi;*p;p++) {
        uint8_t unit[2];size_t produced=0,required=0;
        if(ciuki_ansi_to_utf16(page,p,1,unit,sizeof(unit),&produced,&required)!=CIUKI_ANSI_OK || produced!=2) return -84;
        uint32_t c=(uint32_t)unit[0]|(uint32_t)unit[1]<<8;
        if(c>=0xd800u && c<=0xdfffu) return -84; /* single-byte pages map into the BMP only */
        uint8_t bytes[3];size_t n;
        if(c<0x80u) { bytes[0]=(uint8_t)c;n=1; }
        else if(c<0x800u) { bytes[0]=(uint8_t)(0xc0u|c>>6);bytes[1]=(uint8_t)(0x80u|(c&63u));n=2; }
        else { bytes[0]=(uint8_t)(0xe0u|c>>12);bytes[1]=(uint8_t)(0x80u|((c>>6)&63u));bytes[2]=(uint8_t)(0x80u|(c&63u));n=3; }
        if(n>=capacity-at) return -36;
        for(size_t k=0;k<n;k++) out[at++]=(char)bytes[k];
    }
    out[at]=0;return 0;
}
struct version_file { ndp_version_reader read; void *ctx; uint32_t size; };
/* Exactly [offset, offset+bytes) of the file, or 0. */
static int get(const struct version_file *f,uint32_t offset,void *out,uint32_t bytes)
{ return offset<=f->size && bytes<=f->size-offset && !f->read(f->ctx,offset,out,bytes); }
/* File offset of [rva, rva+size) inside one section's raw data, or 0. */
static int rva_offset(const struct version_file *f,uint32_t sections,unsigned count,uint32_t rva,uint32_t size,uint32_t *offset)
{
    for(unsigned i=0;i<count;i++) {
        uint8_t h[40];
        if(!get(f,sections+i*40u,h,40)) return 0;
        uint32_t va=u32(h+12),span=u32(h+16),raw=u32(h+20);
        if(rva<va || rva-va>span || size>span-(rva-va)) continue;
        uint64_t file=(uint64_t)raw+(rva-va);
        if(file>f->size || size>f->size-file) return 0;
        *offset=(uint32_t)file;return 1;
    }
    return 0;
}
/* One level of the resource directory at `at` (inside [base, base+bytes)):
 * the first entry with `id` (or any entry) whose kind (subdirectory or data)
 * matches. 1 found, 0 none, -1 malformed. */
static int child(const struct version_file *f,uint32_t base,uint32_t bytes,uint32_t at,uint32_t id,bool any,bool directory,uint32_t *out)
{
    uint8_t h[16];
    if(at>bytes || 16>bytes-at || !get(f,base+at,h,16)) return -1;
    unsigned count=(unsigned)u16(h+12)+u16(h+14);
    if(count>(bytes-at-16)/8) return -1;
    for(unsigned i=0;i<count;i++) {
        uint8_t e[8];
        if(!get(f,base+at+16+i*8,e,8)) return -1;
        uint32_t name=u32(e),value=u32(e+4);
        if((bool)(value>>31)!=directory) continue;
        if(any || name==id) { *out=value&0x7fffffffu;return 1; }
    }
    return 0;
}
int ndp_file_version_read(ndp_version_reader read,void *ctx,uint32_t size,uint32_t *ms,uint32_t *ls)
{
    struct version_file f={read,ctx,size};
    uint8_t dos[64],pe[248];
    if(!read || !ms || !ls || size<64) return 0;
    if(!get(&f,0,dos,64)) return -1;
    if(dos[0]!='M' || dos[1]!='Z') return 0;
    uint32_t at=u32(dos+60);
    if(at>size || 248>size-at) return 0;
    if(!get(&f,at,pe,248)) return -1;
    if(u32(pe)!=0x4550u || u16(pe+24)!=0x10bu) return 0;
    unsigned optional=u16(pe+20),count=u16(pe+6);
    if(optional<224 || !count || count>96 || u32(pe+24+92)<3) return 0; /* NumberOfRvaAndSizes covers the resource entry */
    uint32_t sections=at+24+optional,rva=u32(pe+24+112),bytes=u32(pe+24+116),resource=0;
    if(!rva || !bytes) return 0;
    if(bytes<16 || !rva_offset(&f,sections,count,rva,bytes,&resource)) return -1;
    uint32_t type=0,name=0,leaf=0;
    int r=child(&f,resource,bytes,0,16,false,true,&type);                 /* RT_VERSION */
    if(r<=0) return r;
    if((r=child(&f,resource,bytes,type,0,true,true,&name))<=0) return r<0?-1:0;
    if((r=child(&f,resource,bytes,name,0,true,false,&leaf))<=0) return r<0?-1:0;
    uint8_t entry[16];
    if(leaf>bytes || 16>bytes-leaf || !get(&f,resource+leaf,entry,16)) return -1;
    uint32_t data_rva=u32(entry),data_bytes=u32(entry+4),data=0;
    if(data_bytes<6 || !rva_offset(&f,sections,count,data_rva,data_bytes,&data)) return -1;
    /* VS_VERSIONINFO: wLength, wValueLength, wType, L"VS_VERSION_INFO",
     * padding to 32 bits, then VS_FIXEDFILEINFO (52 bytes). */
    static const char key[]="VS_VERSION_INFO";
    uint8_t v[40+16];
    if(data_bytes<40 || !get(&f,data,v,40)) return -1;
    uint32_t total=u16(v),value=u16(v+2);
    if(total>data_bytes || total<40) return -1;
    for(unsigned i=0;i<sizeof(key);i++) if(u16(v+6+i*2)!=(uint8_t)key[i]) return -1;
    if(value<52) return 0;
    if(40+52>total || !get(&f,data+40,v+40,16)) return -1;
    const uint8_t *fixed=v+40;
    if(u32(fixed)!=0xfeef04bdu) return -1;
    *ms=u32(fixed+8);*ls=u32(fixed+12);return 1;
}
struct memory_image { const uint8_t *image; };
static int memory_read(void *ctx,uint32_t offset,void *out,uint32_t bytes)
{
    const struct memory_image *m=ctx;
    for(uint32_t i=0;i<bytes;i++) ((uint8_t *)out)[i]=m->image[offset+i];
    return 0;
}
int ndp_file_version(const uint8_t *image,size_t bytes,uint32_t *ms,uint32_t *ls)
{
    struct memory_image m={image};
    if(!image || bytes>UINT32_MAX) return 0;
    return ndp_file_version_read(memory_read,&m,(uint32_t)bytes,ms,ls);
}
/* Microsoft INF CopyFiles: NO_OVERWRITE keeps an existing target and
 * "cannot be combined with other flags"; REPLACEONLY copies only over a file
 * already present; without NOVERSIONCHECK a target whose VS_FIXEDFILEINFO is
 * newer is kept (the version dialog is never shown unattended, as
 * NO_VERSION_DIALOG asks), and OVERWRITE_OLDER_ONLY also keeps an equal one;
 * "if the target file is not an executable or resource image, or the file
 * does not contain file version information, then device install assumes
 * that the target file is older" (Wine do_file_copyW likewise compares only
 * when both files carry version data). An open target is replaced at the
 * next restart (Wine: a temporary file and MOVEFILE_DELAY_UNTIL_REBOOT;
 * Microsoft: FORCE_FILE_IN_USE copies "with a temporary name so that it can
 * be renamed and used when the next restart occurs", IN_USE_RENAME completes
 * "during the next system restart" when the target cannot be renamed). */
enum ndp_copy_result ndp_copy_decide(uint32_t flags,const struct ndp_copy_target *t)
{
    if(!t || (flags&~NDP_COPYFLG_KNOWN) || ((flags&NDP_COPYFLG_NO_OVERWRITE) && flags!=NDP_COPYFLG_NO_OVERWRITE))
        return NDP_COPY_REFUSE;
    if(!t->exists) return flags&NDP_COPYFLG_REPLACEONLY?NDP_COPY_KEEP:NDP_COPY_REPLACE;
    if(flags&NDP_COPYFLG_NO_OVERWRITE) return NDP_COPY_KEEP;
    if(!(flags&NDP_COPYFLG_NOVERSIONCHECK) && t->source_versioned && t->target_versioned) {
        bool newer=t->target_ms>t->source_ms || (t->target_ms==t->source_ms && t->target_ls>t->source_ls);
        bool same=t->target_ms==t->source_ms && t->target_ls==t->source_ls;
        if(newer || (same && (flags&NDP_COPYFLG_OVERWRITE_OLDER_ONLY))) return NDP_COPY_KEEP;
    }
    /* REPLACE_BOOT_FILE: "required by the system loader"; the system asks
     * for a restart, so an existing target is replaced at the next one. */
    return t->in_use || (flags&NDP_COPYFLG_REPLACE_BOOT_FILE)?NDP_COPY_AT_RESTART:NDP_COPY_REPLACE;
}
/* Microsoft INF DelFiles: DELFLG_IN_USE (or its NT high-word form) queues
 * the deletion of an open file until restart; otherwise an open file is not
 * deleted. An absent file is success, as SetupAPI's delete queue treats it. */
enum ndp_delete_result ndp_delete_decide(uint32_t flags,bool exists,bool in_use)
{
    if(!exists) return NDP_DELETE_ABSENT;
    if(!in_use) return NDP_DELETE_NOW;
    return flags&(NDP_DELFLG_IN_USE|NDP_DELFLG_IN_USE1)?NDP_DELETE_AT_RESTART:NDP_DELETE_KEEP;
}
/* ---- fx-ndis round 30: INI edits (setup_files.h) ----
 * Sources: Microsoft "INF UpdateInis Directive" (flags 0-3, the wild-card
 * asterisk, omitted old/new entries) and "INF UpdateIniFields Directive"
 * (field delimiters, flag bits 0 and 1); Windows 98 Resource Kit appendix C
 * ([Update INI] and [Update IniFields] sections: "Any previous comments in
 * the line are removed ... spaces, tabs, and commas are used as field
 * delimiters"); Windows 98 SE's own INFs (net.inf, netcli.inf, sb16awe.inf,
 * nettrans.inf) for the forms that occur. Where the text says "that entry",
 * the first matching line in the section is the one changed. */
static size_t text_length(const char *s) { size_t n=0;while(s[n]) n++;return n; }
static unsigned fold(unsigned char c) { return c>='a' && c<='z'?c-32u:c; }
static bool same_text(const uint8_t *a,size_t an,const uint8_t *b,size_t bn)
{
    if(an!=bn) return false;
    for(size_t i=0;i<an;i++) if(fold(a[i])!=fold(b[i])) return false;
    return true;
}
/* '*' matches any run (possibly empty); the rest case-insensitively. */
static bool glob(const uint8_t *p,size_t pn,const uint8_t *s,size_t sn)
{
    size_t pi=0,si=0,star=(size_t)-1,mark=0;
    while(si<sn) {
        if(pi<pn && p[pi]=='*') { star=pi++;mark=si;continue; }
        if(pi<pn && fold(p[pi])==fold(s[si])) { pi++;si++;continue; }
        if(star==(size_t)-1) return false;
        pi=star+1;si=++mark;
    }
    while(pi<pn && p[pi]=='*') pi++;
    return pi==pn;
}
static bool blank(uint8_t c) { return c==' ' || c=='\t'; }
static void trim(const uint8_t **p,size_t *n)
{
    while(*n && blank(**p)) { (*p)++;(*n)--; }
    while(*n && blank((*p)[*n-1])) (*n)--;
}
struct ini_line { size_t start,end,next; };   /* [start,end) text; next: after its line ending */
static bool line_at(const struct ndp_ini_buffer *f,size_t at,struct ini_line *l)
{
    if(at>=f->bytes) return false;
    size_t e=at;while(e<f->bytes && f->data[e]!='\n' && f->data[e]!='\r') e++;
    l->start=at;l->end=e;
    if(e<f->bytes && f->data[e]=='\r') e++;
    if(e<f->bytes && f->data[e]=='\n') e++;
    l->next=e;return true;
}
static const char *newline(const struct ndp_ini_buffer *f)
{
    for(size_t i=0;i<f->bytes;i++) if(f->data[i]=='\n') return i && f->data[i-1]=='\r'?"\r\n":"\n";
    return "\r\n";
}
static bool header(const struct ndp_ini_buffer *f,const struct ini_line *l,const uint8_t **name,size_t *n)
{
    const uint8_t *p=f->data+l->start;size_t k=l->end-l->start;trim(&p,&k);
    if(k<2 || p[0]!='[') return false;
    size_t close=1;while(close<k && p[close]!=']') close++;
    if(close==k) return false;
    *name=p+1;*n=close-1;trim(name,n);return true;
}
/* The section's header line (found) and the offset after its last line. */
struct ini_section { bool found;struct ini_line head;size_t body,end,last_text; bool last_terminated; };
static void section_find(const struct ndp_ini_buffer *f,const char *name,struct ini_section *s)
{
    struct ini_line l;size_t at=0,n=text_length(name);
    *s=(struct ini_section){0};
    while(line_at(f,at,&l)) {
        const uint8_t *h;size_t hn;
        if(header(f,&l,&h,&hn)) {
            if(s->found) return;
            if(same_text(h,hn,(const uint8_t *)name,n)) {
                s->found=true;s->head=l;s->body=s->end=l.next;s->last_text=l.next;s->last_terminated=l.next>l.end;
            }
        } else if(s->found) {
            s->end=l.next;
            const uint8_t *p=f->data+l.start;size_t k=l.end-l.start;trim(&p,&k);
            if(k) { s->last_text=l.next;s->last_terminated=l.next>l.end; }
        }
        at=l.next;
    }
}
/* A slice at the top of the buffer's room, outside every splice until it
 * is given back: new line texts are built there, never on the stack. */
static uint8_t *scratch_take(struct ndp_ini_buffer *f,size_t n)
{ if(n>f->capacity-f->bytes) return 0;f->capacity-=n;return f->data+f->capacity; }
static void scratch_give(struct ndp_ini_buffer *f,size_t n) { f->capacity+=n; }
static int splice(struct ndp_ini_buffer *f,size_t from,size_t to,const uint8_t *text,size_t n)
{
    if(from>to || to>f->bytes) return -22;
    size_t removed=to-from;
    if(n>removed && n-removed>f->capacity-f->bytes) return -28;
    memmove(f->data+from+n,f->data+to,f->bytes-to);
    if(n) memcpy(f->data+from,text,n);
    f->bytes=f->bytes-removed+n;return 0;
}
/* A record: u32 op, section, old, new and anchor lengths, then those
 * bytes. The anchor of a deleted line is the text of the line before it in
 * its section (none: the section's first line), so the undo puts it back
 * where it was. */
static int log_put_at(struct ndp_ini_buffer *log,uint32_t op,const char *section,const uint8_t *old,size_t on,
                      const uint8_t *new_text,size_t nn,const uint8_t *anchor,size_t an)
{
    if(!log) return 0;
    size_t sn=text_length(section);
    if(on>UINT32_MAX/4 || nn>UINT32_MAX/4 || an>UINT32_MAX/4 || 20+sn+on+nn+an>log->capacity-log->bytes) return -28;
    uint32_t h[5]={op,(uint32_t)sn,(uint32_t)on,(uint32_t)nn,(uint32_t)an};
    uint8_t *at=log->data+log->bytes;
    memcpy(at,h,20);at+=20;memcpy(at,section,sn);at+=sn;
    if(on) memcpy(at,old,on);
    at+=on;
    if(nn) memcpy(at,new_text,nn);
    at+=nn;
    if(an) memcpy(at,anchor,an);
    log->bytes+=20+sn+on+nn+an;return 0;
}
static int log_put(struct ndp_ini_buffer *log,uint32_t op,const char *section,const uint8_t *old,size_t on,const uint8_t *new_text,size_t nn)
{ return log_put_at(log,op,section,old,on,new_text,nn,0,0); }
/* Insert a line at the end of the section, creating the section at the end
 * of the file when it is missing (logged as NDP_INI_SECTION). */
static int line_add(struct ndp_ini_buffer *f,const char *section,const uint8_t *text,size_t n,struct ndp_ini_buffer *log)
{
    const char *nl=newline(f);size_t nll=text_length(nl);struct ini_section s;int e;
    section_find(f,section,&s);
    if(!s.found) {
        size_t at=f->bytes,sn=text_length(section);
        if(at && f->data[at-1]!='\n' && f->data[at-1]!='\r' && (e=splice(f,at,at,(const uint8_t *)nl,nll))) return e;
        at=f->bytes;
        if((e=splice(f,at,at,(const uint8_t *)"[",1)) || (e=splice(f,f->bytes,f->bytes,(const uint8_t *)section,sn)) ||
           (e=splice(f,f->bytes,f->bytes,(const uint8_t *)"]",1)) || (e=splice(f,f->bytes,f->bytes,(const uint8_t *)nl,nll)) ||
           (e=log_put(log,NDP_INI_SECTION,section,0,0,0,0))) return e;
        section_find(f,section,&s);
        if(!s.found) return -22;
    }
    size_t at=s.last_text;
    if(!s.last_terminated) {
        if((e=splice(f,at,at,(const uint8_t *)nl,nll))) return e;
        at+=nll;
        if((e=splice(f,at,at,text,n))) return e;
    } else if((e=splice(f,at,at,text,n)) || (e=splice(f,at+n,at+n,(const uint8_t *)nl,nll))) return e;
    return log_put(log,NDP_INI_ADDED,section,0,0,text,n);
}
/* key=value parts of a trimmed text (no '=': all key). */
struct ini_entry { const uint8_t *key,*value;size_t kn,vn;bool eq; };
static void entry_split(const uint8_t *p,size_t n,struct ini_entry *e)
{
    trim(&p,&n);size_t i=0;while(i<n && p[i]!='=') i++;
    e->key=p;e->kn=i;e->eq=i<n;e->value=e->eq?p+i+1:p+n;e->vn=e->eq?n-i-1:0;
    trim(&e->key,&e->kn);trim(&e->value,&e->vn);
}
static bool entry_line(const struct ndp_ini_buffer *f,const struct ini_line *l,struct ini_entry *e)
{
    const uint8_t *p=f->data+l->start;size_t n=l->end-l->start;trim(&p,&n);
    if(!n || p[0]==';') return false;
    entry_split(p,n,e);return true;
}
/* The first line of the section matching spec: its key (with_value: and
 * its value), the asterisk a wild card. skip: a line start to pass over. */
static bool entry_find(const struct ndp_ini_buffer *f,const struct ini_section *s,const struct ini_entry *spec,bool with_value,
                       size_t skip,struct ini_line *out,struct ini_entry *found)
{
    struct ini_line l;size_t at=s->body;
    while(at<s->end && line_at(f,at,&l)) {
        struct ini_entry e;
        if(l.start!=skip && entry_line(f,&l,&e) && glob(spec->key,spec->kn,e.key,e.kn) &&
           (!with_value || glob(spec->value,spec->vn,e.value,e.vn))) { *out=l;*found=e;return true; }
        at=l.next;
    }
    return false;
}
static bool text_present(const struct ndp_ini_buffer *f,const struct ini_section *s,const uint8_t *text,size_t n,struct ini_line *out)
{
    const uint8_t *t=text;size_t tn=n;trim(&t,&tn);
    struct ini_line l;size_t at=s->body;
    while(at<s->end && line_at(f,at,&l)) {
        const uint8_t *p=f->data+l.start;size_t k=l.end-l.start;trim(&p,&k);
        if(k && same_text(p,k,t,tn)) { *out=l;return true; }
        at=l.next;
    }
    return false;
}
static int line_replace(struct ndp_ini_buffer *f,const char *section,const struct ini_line *l,const uint8_t *text,size_t n,
                        struct ndp_ini_buffer *log)
{
    size_t on=l->end-l->start;
    if(on==n && !memcmp(f->data+l->start,text,n)) return 0;
    int e=log_put(log,NDP_INI_REPLACED,section,f->data+l->start,on,text,n);
    return e?e:splice(f,l->start,l->end,text,n);
}
static int line_delete(struct ndp_ini_buffer *f,const char *section,const struct ini_line *l,struct ndp_ini_buffer *log)
{
    struct ini_section s;struct ini_line k;size_t at;const uint8_t *anchor=0;size_t an=0;
    section_find(f,section,&s);
    for(at=s.body;s.found && at<l->start && line_at(f,at,&k);at=k.next) {
        const uint8_t *p=f->data+k.start;size_t n=k.end-k.start;trim(&p,&n);
        if(n) { anchor=p;an=n; }
    }
    int e=log_put_at(log,NDP_INI_DELETED,section,f->data+l->start,l->end-l->start,0,0,anchor,an);
    return e?e:splice(f,l->start,l->next,0,0);
}
static int update_ini(struct ndp_ini_buffer *f,const char *section,const char *old,const char *new_entry,uint32_t flags,
                      struct ndp_ini_buffer *log)
{
    struct ini_entry o,n;struct ini_section s;struct ini_line l,m;struct ini_entry found,other;
    const uint8_t *nt=(const uint8_t *)new_entry;size_t nn=text_length(new_entry);trim(&nt,&nn);
    entry_split((const uint8_t *)old,text_length(old),&o);entry_split(nt,nn,&n);
    section_find(f,section,&s);
    if(!o.kn && !o.eq) {
        /* "To add a new-ini-entry ... unconditionally, omit the old-ini-entry":
         * added unless the section already holds that very line. */
        if(!nn || (s.found && text_present(f,&s,nt,nn,&l))) return 0;
        return line_add(f,section,nt,nn,log);
    }
    if(!s.found) return 0;
    const bool with_value=flags==1 || flags==3;
    if(!entry_find(f,&s,&o,with_value,(size_t)-1,&l,&found)) return 0;
    if(!nn) return line_delete(f,section,&l,log);                     /* "omit the new-ini-entry" */
    if(flags<2) return line_replace(f,section,&l,nt,nn,log);
    /* Flags 2 and 3: the new entry's key (flag 3: key and value) present
     * elsewhere: the old line becomes the new entry and that line goes;
     * absent: the old line takes the new key and keeps its value. */
    if(entry_find(f,&s,&n,flags==3,l.start,&m,&other)) {
        int e=line_replace(f,section,&l,nt,nn,log);
        if(e) return e;
        section_find(f,section,&s);
        if(!entry_find(f,&s,&n,flags==3,(size_t)-1,&l,&found)) return -22;
        /* The replaced line now matches too; delete the other one. */
        if(l.start==m.start || entry_find(f,&s,&n,flags==3,l.start,&m,&other)) return line_delete(f,section,&m,log);
        return 0;
    }
    size_t need=n.kn+1+found.vn;uint8_t *text=scratch_take(f,need);
    if(!text) return -28;
    memcpy(text,n.key,n.kn);text[n.kn]='=';memmove(text+n.kn+1,found.value,found.vn);
    int e=line_replace(f,section,&l,text,need,log);
    scratch_give(f,need);return e;
}
static bool field_delimiter(uint8_t c) { return c==' ' || c=='\t' || c==','; }
static int update_fields(struct ndp_ini_buffer *f,const char *section,const char *profile,const char *old,const char *new_field,
                         uint32_t flags,struct ndp_ini_buffer *log)
{
    struct ini_section s;struct ini_line l;struct ini_entry found,spec;
    size_t on=text_length(old),nn=text_length(new_field),pn=text_length(profile);
    section_find(f,section,&s);
    spec.key=(const uint8_t *)profile;spec.kn=pn;spec.value=0;spec.vn=0;spec.eq=true;
    /* A literal asterisk unless bit 0 makes it a wild card. */
    bool wild=(flags&1)!=0;
    bool have=s.found && entry_find(f,&s,&spec,false,(size_t)-1,&l,&found) && found.eq;
    if(!have) {
        /* Adding a field to a line that is not there creates it. */
        if(on || !nn) return 0;
        uint8_t *line=scratch_take(f,pn+1+nn);
        if(!line) return -28;
        memcpy(line,profile,pn);line[pn]='=';memcpy(line+pn+1,new_field,nn);
        int e=line_add(f,section,line,pn+1+nn,log);
        scratch_give(f,pn+1+nn);return e;
    }
    /* "Any previous comments in the line are removed." */
    const uint8_t *v=found.value;size_t vn=found.vn;
    for(size_t i=0;i<vn;i++) if(v[i]==';') { vn=i;break; }
    while(vn && blank(v[vn-1])) vn--;
    size_t prefix=(size_t)(found.value-(f->data+l.start)),room=prefix+vn+nn+2;
    uint8_t *text=scratch_take(f,room);
    if(!text) return -28;
    memcpy(text,f->data+l.start,prefix);size_t at=prefix;
    bool done=false,present=false;
    for(size_t i=0;i<vn;) {
        size_t d=i;while(d<vn && field_delimiter(v[d])) d++;
        size_t e=d;while(e<vn && !field_delimiter(v[e])) e++;
        if(e==d) { memcpy(text+at,v+i,d-i);at+=d-i;break; }
        bool match=!done && on && (wild?glob((const uint8_t *)old,on,v+d,e-d):same_text((const uint8_t *)old,on,v+d,e-d));
        if(nn && (wild?glob((const uint8_t *)new_field,nn,v+d,e-d):same_text((const uint8_t *)new_field,nn,v+d,e-d))) present=true;
        if(match) {
            done=true;
            if(nn) { memcpy(text+at,v+i,d-i);at+=d-i;memcpy(text+at,new_field,nn);at+=nn; }
            else if(at==prefix) { /* the first field: its following delimiters go with it */
                size_t k=e;while(k<vn && field_delimiter(v[k])) k++;e=k;
            }
        } else { memcpy(text+at,v+i,e-i);at+=e-i; }
        i=e;
    }
    if(!on && nn && !present) {
        if(at>prefix) text[at++]=(flags&2)?',':' ';
        memcpy(text+at,new_field,nn);at+=nn;
    }
    while(at>prefix && field_delimiter(text[at-1])) at--;
    int e=line_replace(f,section,&l,text,at,log);
    scratch_give(f,room);return e;
}
/* Growth: a section header and a line of the fields, twice over; scratch:
 * one rebuilt line, at most the file plus the fields. */
size_t ndp_ini_file_room(const struct ndp_setup_view *v,size_t file_bytes)
{
    size_t n=64+file_bytes;
    for(unsigned i=0;v && i<v->fields;i++) n+=3*text_length(v->field[i])+4;
    return n;
}
size_t ndp_ini_log_room(const struct ndp_setup_view *v,size_t file_bytes)
{ return 3*(16+(v?text_length(v->field[0]):0)+2*ndp_ini_file_room(v,file_bytes)); }
int ndp_ini_apply(struct ndp_ini_buffer *f,const struct ndp_setup_view *v,struct ndp_ini_buffer *log)
{
    if(!f || !v || f->bytes>f->capacity || (log && log->bytes>log->capacity)) return -22;
    uint32_t flags=v->flags&~NDP_DEST_CLASS_INSTALL;
    if(flags>3) return -22;
    if(v->kind==NDP_SETUP_INI && v->fields==3) return update_ini(f,v->field[0],v->field[1],v->field[2],flags,log);
    if(v->kind==NDP_SETUP_INI_FIELDS && v->fields==4) return update_fields(f,v->field[0],v->field[1],v->field[2],v->field[3],flags,log);
    return -22;
}
struct ini_record { uint32_t op;const char *section;const uint8_t *old,*new_text,*anchor;size_t sn,on,nn,an; };
static bool record_at(const uint8_t *log,size_t bytes,size_t *at,struct ini_record *r)
{
    uint32_t h[5];
    if(bytes-*at<20) return false;
    memcpy(h,log+*at,20);
    size_t body=bytes-*at-20;
    if(h[0]<NDP_INI_ADDED || h[0]>NDP_INI_SECTION || !h[1] || h[1]>=96 || h[1]>body || h[2]>body-h[1] || h[3]>body-h[1]-h[2] ||
       h[4]>body-h[1]-h[2]-h[3] || (h[4] && h[0]!=NDP_INI_DELETED)) return false;
    r->op=h[0];r->section=(const char *)log+*at+20;r->sn=h[1];
    r->old=log+*at+20+h[1];r->on=h[2];r->new_text=r->old+h[2];r->nn=h[3];r->anchor=r->new_text+h[3];r->an=h[4];
    for(size_t i=0;i<r->an;i++) if(r->anchor[i]=='\r' || r->anchor[i]=='\n') return false;
    switch(r->op) {
    case NDP_INI_ADDED:if(r->on || !r->nn) return false;break;
    case NDP_INI_DELETED:if(!r->on || r->nn) return false;break;
    case NDP_INI_REPLACED:if(!r->on || !r->nn) return false;break;
    default:if(r->on || r->nn) return false;break;
    }
    for(size_t i=0;i<r->sn;i++) if(!r->section[i] || r->section[i]=='\r' || r->section[i]=='\n') return false;
    for(size_t i=0;i<r->on;i++) if(r->old[i]=='\r' || r->old[i]=='\n') return false;
    for(size_t i=0;i<r->nn;i++) if(r->new_text[i]=='\r' || r->new_text[i]=='\n') return false;
    *at+=20+(size_t)h[1]+h[2]+h[3]+h[4];return true;
}
int ndp_ini_log_valid(const uint8_t *log,size_t bytes)
{
    size_t at=0;struct ini_record r;
    if(!log && bytes) return 0;
    while(at<bytes) if(!record_at(log,bytes,&at,&r)) return 0;
    return 1;
}
size_t ndp_ini_undo_room(const uint8_t *log,size_t bytes)
{
    size_t at=0,n=0;struct ini_record r;
    while(at<bytes && record_at(log,bytes,&at,&r)) n+=r.sn+r.on+16;
    return n;
}
/* Put a deleted line back after its anchor (the section's first line when
 * it has none); a missing anchor: at the section's end. */
static int line_restore(struct ndp_ini_buffer *f,const char *section,const struct ini_record *r)
{
    struct ini_section s;struct ini_line l;
    section_find(f,section,&s);
    if(!s.found || (r->an && !text_present(f,&s,r->anchor,r->an,&l))) return line_add(f,section,r->old,r->on,0);
    const char *nl=newline(f);size_t nll=text_length(nl),at=r->an?l.next:s.body;int e;
    if(r->an && l.next==l.end) { if((e=splice(f,at,at,(const uint8_t *)nl,nll))) return e;at+=nll;return splice(f,at,at,r->old,r->on); }
    if((e=splice(f,at,at,r->old,r->on))) return e;
    return splice(f,at+r->on,at+r->on,(const uint8_t *)nl,nll);
}
int ndp_ini_undo(struct ndp_ini_buffer *f,const uint8_t *log,size_t bytes)
{
    if(!f || f->bytes>f->capacity || !ndp_ini_log_valid(log,bytes)) return -22;
    size_t count=0,at=0;struct ini_record r;
    while(at<bytes && record_at(log,bytes,&at,&r)) count++;
    for(size_t k=count;k--;) {
        at=0;for(size_t i=0;i<=k;i++) (void)record_at(log,bytes,&at,&r);
        char section[96];memcpy(section,r.section,r.sn);section[r.sn]=0;
        struct ini_section s;struct ini_line l;int e=0;
        section_find(f,section,&s);
        switch(r.op) {
        case NDP_INI_ADDED:
            if(s.found && text_present(f,&s,r.new_text,r.nn,&l)) e=splice(f,l.start,l.next,0,0);
            break;
        case NDP_INI_DELETED:
            if(!s.found || !text_present(f,&s,r.old,r.on,&l)) e=line_restore(f,section,&r);
            break;
        case NDP_INI_REPLACED:
            if(s.found && text_present(f,&s,r.new_text,r.nn,&l)) e=splice(f,l.start,l.end,r.old,r.on);
            break;
        case NDP_INI_SECTION:
            if(s.found && s.last_text==s.head.next && s.end==s.body) e=splice(f,s.head.start,s.head.next,0,0);
            break;
        }
        if(e) return e;
    }
    return 0;
}
