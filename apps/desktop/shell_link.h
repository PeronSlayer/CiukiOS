/* SPDX-License-Identifier: MIT
 * CiukiOS .lnk v3/v4: magic[8], show, signed icon index, five u32 lengths,
 * u32 hotkey word (low 16 bits the hotkey; fx-areafix-life2: bits 16-17 the
 * console program's "Close on exit", DESK_LINK_CONSOLE_*; fx-openwith round 2:
 * bit 18 the document list of the transient Files-to-desktop hand-off file only:
 * desk_link_encode never writes it and desk_link_decode refuses it, other bits zero);
 * counted UTF-8 label,target,args,cwd,icon. No NULs. With bit 18: u32 count,
 * then per document u32 offset in the arguments, u32 length, the native path.
 * v4 adds 32 bytes of local target identity before the strings. v3 remains readable.
 * This is the f5-15 IShellLink writer hand-off, not MS-SHLLINK decoding. */
#ifndef CIUKI_SHELL_LINK_H
#define CIUKI_SHELL_LINK_H
#include "protocol.h"
#include "file_item.h"
#include <errno.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
/* Self-contained codec: model-only users do not need the desktop wire parser. */
static inline uint32_t desk_link_get32(const uint8_t *p)
{ return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static inline void desk_link_put32(uint8_t *p,uint32_t v)
{ for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i)); }
static inline int desk_link_utf8(const uint8_t *p,unsigned n)
{
    for (unsigned i=0;i<n;) {
        uint32_t c=p[i++],min=0; unsigned extra=0;
        if (c<128) { if (c<32 || c==127) return 0; continue; }
        if (c>=0xc2 && c<0xe0) { c&=31; extra=1; min=128; }
        else if (c>=0xe0 && c<0xf0) { c&=15; extra=2; min=2048; }
        else if (c>=0xf0 && c<=0xf4) { c&=7; extra=3; min=65536; }
        else return 0;
        if (extra>n-i) return 0;
        while(extra--) { unsigned b=p[i++]; if ((b&192)!=128) return 0; c=(c<<6)|(b&63); }
        if(c<min || c>0x10ffff || (c>=0xd800 && c<=0xdfff) || (c>=0x80 && c<0xa0)) return 0;
    }
    return 1;
}
#define DESK_LINK_BYTES 4096u
#define DESK_LAUNCH_DOCS 4u
#define DESK_LAUNCH_DOC_BYTES 604u
#define DESK_LINKS 64u
#define DESK_UNINSTALL_MAX 32u
/* fx-accuninst: DOSC, an MS-DOS program installed in the user's DOS Box
 * (a registered root or the existing C:\GAME fallback on its private C:,
 * location "dosc:C:\actual\root"). */
enum desk_program_kind { DESK_PROGRAM_WIN32, DESK_PROGRAM_GAME, DESK_PROGRAM_DOS, DESK_PROGRAM_NATIVE, DESK_PROGRAM_DOSC };
/* fx-areafix-life2: a console program's window after the program ends, the
 * shortcut's Properties "Close on exit" (Windows 98 PIF Program tab, cwe):
 * the program's own default (the Apps.inf-like table of console_program.h),
 * close, or keep the window open. Stored in bits 16-17 of the hotkey word. */
enum { DESK_LINK_CONSOLE_DEFAULT, DESK_LINK_CONSOLE_CLOSE, DESK_LINK_CONSOLE_KEEP };
struct desk_launch_record {
    char label[64], target[260], arguments[1024], directory[260], icon[260];
    uint32_t show;
    int32_t icon_index;
    uint32_t hotkey;
    uint32_t console;   /* DESK_LINK_CONSOLE_* */
    uint32_t spare;     /* always 0: keeps the record free of padding (records are compared with memcmp) */
    uint64_t target_ino, target_size;
    int64_t target_modified;
    uint32_t target_dev, target_type; /* 0: legacy/no identity; fm_type + 1 */
    /* fx-openwith round 2: the documents Files or the desktop hands an MS-DOS
     * program. Windows 98 gives such a program the document's short (8.3) path;
     * only the desktop knows the DOS Box drive mapping, so the record names each
     * document as a native path (documents: DESK_LAUNCH_DOCS paths, NUL
     * separated) and the byte offset in `arguments` where its DOS path goes
     * (document_at). No text in `arguments` is ever read as a document: what a
     * user types in a shortcut or the Run box is never expanded. A hand-off
     * file carries the field (bit 18 of the flags word); a stored shortcut
     * never has any. */
    uint32_t document_count;
    uint32_t document_at[DESK_LAUNCH_DOCS];
    char documents[DESK_LAUNCH_DOC_BYTES];
};
_Static_assert(sizeof(struct desk_launch_record)==2544,"the launch record has no padding (records are compared with memcmp)");
/* The k-th document path of a record, NULL when there is none. */
static inline const char *desk_launch_document(const struct desk_launch_record *r,unsigned k)
{
    if(k>=r->document_count || k>=DESK_LAUNCH_DOCS)return NULL;
    const char *p=r->documents;
    while(k--)p+=strlen(p)+1;
    return p;
}
/* Bytes of `documents` in use (the paths and their NULs). */
static inline unsigned desk_launch_document_bytes(const struct desk_launch_record *r)
{
    unsigned used=0;
    for(unsigned k=0;k<r->document_count && k<DESK_LAUNCH_DOCS;k++)used+=(unsigned)strlen(r->documents+used)+1;
    return used;
}
/* Names `native` (an absolute native path) as the next document of an MS-DOS
 * program, to be inserted at the end of the arguments as they are now.
 * -E2BIG when the record is full, -EINVAL for anything but an absolute path. */
static inline int desk_launch_add_document(struct desk_launch_record *r,const char *native)
{
    if(!native || native[0]!='/' || r->document_count>=DESK_LAUNCH_DOCS)return native && native[0]=='/' ? -E2BIG : -EINVAL;
    size_t n=strlen(native),used=desk_launch_document_bytes(r);
    if(n>=260 || used+n+1>DESK_LAUNCH_DOC_BYTES)return -E2BIG;
    memcpy(r->documents+used,native,n+1);
    r->document_at[r->document_count++]=(uint32_t)strlen(r->arguments);
    return 0;
}
static inline void desk_launch_clear_documents(struct desk_launch_record *r)
{
    r->document_count=0;memset(r->document_at,0,sizeof(r->document_at));memset(r->documents,0,sizeof(r->documents));
}
/* The invariants of the document field: at most DESK_LAUNCH_DOCS non-empty
 * absolute paths without control characters, offsets that never decrease and
 * stay inside the arguments, and zeros everywhere else (records compare equal
 * with memcmp). */
static inline int desk_launch_documents_valid(const struct desk_launch_record *r)
{
    if(r->document_count>DESK_LAUNCH_DOCS)return 0;
    unsigned used=0,args=0;while(args<sizeof(r->arguments) && r->arguments[args])args++;
    for(unsigned k=0;k<DESK_LAUNCH_DOCS;k++) {
        if(k>=r->document_count){ if(r->document_at[k])return 0; continue; }
        unsigned n=0;while(used+n<DESK_LAUNCH_DOC_BYTES && r->documents[used+n])n++;
        if(!n || used+n>=DESK_LAUNCH_DOC_BYTES || r->documents[used]!='/' || !desk_link_utf8((const uint8_t *)r->documents+used,n))return 0;
        for(unsigned i=0;i<n;i++)if((unsigned char)r->documents[used+i]<32 || r->documents[used+i]==127)return 0;
        if(r->document_at[k]>args || (k && r->document_at[k]<r->document_at[k-1]))return 0;
        used+=n+1;
    }
    for(unsigned i=used;i<DESK_LAUNCH_DOC_BYTES;i++)if(r->documents[i])return 0;
    return 1;
}
/* A chain carries one opaque argument tail. Two tails are ambiguous and
 * refused; an inner link's explicit cwd takes precedence, as in the Files
 * resolver. Never erase the outer tail merely by reading another link. */
static inline int desk_link_inherit(const struct desk_launch_record *outer,struct desk_launch_record *inner)
{
    if(outer->arguments[0] && inner->arguments[0])return 0;
    if(!inner->arguments[0]) {
        strcpy(inner->arguments,outer->arguments);
        /* the documents belong to the tail they were named in */
        inner->document_count=outer->document_count;memcpy(inner->document_at,outer->document_at,sizeof(inner->document_at));
        memcpy(inner->documents,outer->documents,sizeof(inner->documents));
    }
    if(!inner->directory[0])strcpy(inner->directory,outer->directory);
    return 1;
}
struct desk_link_entry {
    struct desk_launch_record launch;
    char source[260]; /* re-read at activation; never launch stale cached bytes */
    unsigned desktop; /* 0 Programs, 1 Desktop, 2 persisted synthetic shell source */
    struct desk_file_item source_item;
    uint64_t source_size;
    int64_t source_modified;
};
struct desk_uninstall_entry {
    char key[260], name[64], command[1284], version[64], publisher[128], location[260];
    uint32_t estimated_kb, no_remove, no_modify, system_component;
    unsigned kind, game, inventory_more;
    uint64_t disk_bytes;
    char licence[260];
    /* fx-exeicons: the icon Add/Remove Programs shows, a libdeskui file
     * icon key (POSIX path, "|index" for an explicit resource); empty: the
     * kind's default. */
    char icon[300];
    char ownership[64]; /* private Add/Remove manifest identity, never a path */
};
/* Cursor order ends in a stable, namespaced identity. Registry locations may
 * be canonicalized by the panel, so they are deliberately not a tie breaker
 * for registry records. A refresh starts a new traversal. */
static inline int desk_program_order(const struct desk_uninstall_entry *a,const struct desk_uninstall_entry *b)
{
    int n=strcasecmp(a->name,b->name);if(n)return n;
    if(a->kind!=b->kind)return a->kind<b->kind ? -1 : 1;
    return strcmp(a->key[0] ? a->key : a->location,b->key[0] ? b->key : b->location);
}
static inline int desk_program_identity(const struct desk_uninstall_entry *a,const struct desk_uninstall_entry *b)
{
    return a->kind==b->kind && !strcmp(a->key[0] ? a->key : a->location,b->key[0] ? b->key : b->location);
}
/* Retain the smallest cap records after a cursor, independent of provider
 * enumeration order. Working memory is exactly the caller's page. */
static inline void desk_program_offer(struct desk_uninstall_entry *out,unsigned cap,unsigned *count,unsigned *more,
    const struct desk_uninstall_entry *after,const struct desk_uninstall_entry *entry)
{
    if(after && desk_program_order(entry,after)<=0)return;
    unsigned at=0;while(at<*count && desk_program_order(out+at,entry)<0)at++;
    if(at<*count && desk_program_identity(out+at,entry))return;
    if(*count==cap)*more=1;
    if(at==cap)return;
    unsigned end=*count<cap ? (*count)++ : cap-1;
    while(end>at){out[end]=out[end-1];end--;}
    out[at]=*entry;out[at].inventory_more=0;
}
static inline int desk_target_url(const char *s)
{
    if (!s || !((*s>='A' && *s<='Z') || (*s>='a' && *s<='z'))) return 0;
    for (unsigned i=1;s[i] && i<32;i++) {
        unsigned c=(unsigned char)s[i];
        if (c==':') return i>1 && s[i+1]; /* a drive letter is a path */
        if (!((c>='A' && c<='Z') || (c>='a' && c<='z') || (c>='0' && c<='9') || c=='+' || c=='-' || c=='.')) return 0;
    }
    return 0;
}
static inline int desk_link_hotkey_valid(uint32_t hotkey)
{
    return !hotkey || (!(hotkey&0xfffff000u) && (hotkey&255u));
}
static inline int desk_launch_valid(const struct desk_launch_record *r)
{
    const char *fields[]={r->label,r->target,r->arguments,r->directory,r->icon};
    const unsigned caps[]={sizeof(r->label),sizeof(r->target),sizeof(r->arguments),sizeof(r->directory),sizeof(r->icon)};
    for (unsigned k=0;k<5;k++) {
        unsigned n=0; while (n<caps[k] && fields[k][n]) n++;
        if (n==caps[k] || !desk_link_utf8((const uint8_t *)fields[k],n) || (k<2 && !n)) return 0;
    }
    if (!desk_target_url(r->target) && r->target[0]!='/' && !((r->target[0]>='A' && r->target[0]<='Z') || (r->target[0]>='a' && r->target[0]<='z'))) return 0;
    if (!desk_target_url(r->target) && r->target[0]!='/' && (r->target[1]!=':' || (r->target[2]!='\\' && r->target[2]!='/'))) return 0;
    return desk_link_hotkey_valid(r->hotkey) && r->console<=DESK_LINK_CONSOLE_KEEP && !r->spare && (r->show==1 || r->show==3 || r->show==7) &&
           desk_launch_documents_valid(r);
}
/* The one decoder body. `handoff` accepts bit 18 (the document list): only the
 * Files-to-desktop hand-off file in the session directory carries it, so the
 * decoder every stored .lnk goes through (desk_link_decode) refuses it. */
static inline int desk_link_decode_as(const uint8_t *bytes, unsigned count, struct desk_launch_record *out, int handoff)
{
    if (!bytes || !out || count<40 || count>DESK_LINK_BYTES) return 0;
    int identity=!memcmp(bytes,"CIUKLNK4",8);
    if ((!identity && memcmp(bytes,"CIUKLNK3",8)) || (identity && count<72)) return 0;
    memset(out,0,sizeof(*out)); out->show=desk_link_get32(bytes+8); out->icon_index=(int32_t)desk_link_get32(bytes+12);
    uint32_t word=desk_link_get32(bytes+36);
    if(word>>19 || (!handoff && (word&(1u<<18))))return 0;
    out->hotkey=word&0xffffu; out->console=(word>>16)&3u;
    int documents=!!(word&(1u<<18));
    char *fields[]={out->label,out->target,out->arguments,out->directory,out->icon};
    const unsigned caps[]={sizeof(out->label),sizeof(out->target),sizeof(out->arguments),sizeof(out->directory),sizeof(out->icon)};
    unsigned offset=identity ? 72 : 40;
    if(identity) {
        out->target_ino=desk_link_get32(bytes+40)|(uint64_t)desk_link_get32(bytes+44)<<32;
        out->target_size=desk_link_get32(bytes+48)|(uint64_t)desk_link_get32(bytes+52)<<32;
        out->target_modified=(int64_t)(desk_link_get32(bytes+56)|(uint64_t)desk_link_get32(bytes+60)<<32);
        out->target_dev=desk_link_get32(bytes+64);out->target_type=desk_link_get32(bytes+68);
        if(out->target_type>3)return 0;
    }
    for (unsigned k=0;k<5;k++) {
        unsigned n=desk_link_get32(bytes+16+k*4);
        if (n>=caps[k] || n>count-offset || !desk_link_utf8(bytes+offset,n)) return 0;
        memcpy(fields[k],bytes+offset,n); offset+=n;
    }
    if(documents) {
        /* fx-openwith round 2: u32 count, then per document u32 offset in the arguments, u32 length, the path */
        if(count-offset<4)return 0;
        uint32_t docs=desk_link_get32(bytes+offset);offset+=4;
        if(!docs || docs>DESK_LAUNCH_DOCS)return 0;
        unsigned used=0;
        for(uint32_t k=0;k<docs;k++) {
            if(count-offset<8)return 0;
            uint32_t at=desk_link_get32(bytes+offset),n=desk_link_get32(bytes+offset+4);offset+=8;
            if(!n || n>=260 || n>count-offset || used+n+1>DESK_LAUNCH_DOC_BYTES)return 0;
            out->document_at[k]=at;memcpy(out->documents+used,bytes+offset,n);used+=n+1;offset+=n;
        }
        out->document_count=docs;
    }
    return offset==count && desk_launch_valid(out);
}
/* Stored shortcuts: desk_link_encode/desk_link_decode. A record that names
 * documents is never encoded (0 is returned) and bit 18 is never accepted, so a
 * .lnk on disk cannot carry the hand-off's document list. The hand-off pair
 * (desk_link_encode_handoff/desk_link_decode_handoff) is for the transient
 * open-<pid>-<n>.lnk file Files writes in the session directory and the desktop
 * removes after resolving it (desk_session_handoff(path,"open-")). */
static inline int desk_link_decode(const uint8_t *bytes, unsigned count, struct desk_launch_record *out)
{ return desk_link_decode_as(bytes,count,out,0); }
static inline int desk_link_decode_handoff(const uint8_t *bytes, unsigned count, struct desk_launch_record *out)
{ return desk_link_decode_as(bytes,count,out,1); }
static inline unsigned desk_link_encode_as(const struct desk_launch_record *r, uint8_t *out, unsigned cap, int handoff)
{
    if (!r || !out || cap<40 || r->target_type>3 || !desk_launch_valid(r) || (!handoff && r->document_count)) return 0;
    const char *fields[]={r->label,r->target,r->arguments,r->directory,r->icon};
    unsigned header=r->target_type ? 72 : 40;
    unsigned total=header;
    for (unsigned k=0;k<5;k++) total+=(unsigned)strlen(fields[k]);
    if (r->document_count) total+=4+8*r->document_count+desk_launch_document_bytes(r)-r->document_count;
    if (total>cap || total>DESK_LINK_BYTES) return 0;
    memset(out,0,header); memcpy(out,header==72 ? "CIUKLNK4" : "CIUKLNK3",8); desk_link_put32(out+8,r->show); desk_link_put32(out+12,(uint32_t)r->icon_index);
    desk_link_put32(out+36,r->hotkey|r->console<<16|(r->document_count ? 1u<<18 : 0u));
    if(header==72) {
        desk_link_put32(out+40,(uint32_t)r->target_ino);desk_link_put32(out+44,(uint32_t)(r->target_ino>>32));
        desk_link_put32(out+48,(uint32_t)r->target_size);desk_link_put32(out+52,(uint32_t)(r->target_size>>32));
        desk_link_put32(out+56,(uint32_t)r->target_modified);desk_link_put32(out+60,(uint32_t)((uint64_t)r->target_modified>>32));
        desk_link_put32(out+64,r->target_dev);desk_link_put32(out+68,r->target_type);
    }
    unsigned offset=header;
    for (unsigned k=0;k<5;k++) { unsigned n=(unsigned)strlen(fields[k]); desk_link_put32(out+16+k*4,n); memcpy(out+offset,fields[k],n); offset+=n; }
    if (r->document_count) {
        desk_link_put32(out+offset,r->document_count); offset+=4;
        for (unsigned k=0;k<r->document_count;k++) {
            const char *path=desk_launch_document(r,k); unsigned n=(unsigned)strlen(path);
            desk_link_put32(out+offset,r->document_at[k]); desk_link_put32(out+offset+4,n); memcpy(out+offset+8,path,n); offset+=8+n;
        }
    }
    return total;
}
static inline unsigned desk_link_encode(const struct desk_launch_record *r, uint8_t *out, unsigned cap)
{ return desk_link_encode_as(r,out,cap,0); }
static inline unsigned desk_link_encode_handoff(const struct desk_launch_record *r, uint8_t *out, unsigned cap)
{ return desk_link_encode_as(r,out,cap,1); }
/* fx-inst-msi: whether a regular file exists at a Windows path on C: (the
 * CiukiOS root); the default probe of desk_uninstall_command. */
static inline int desk_uninstall_system_file(const char *windows)
{
    char native[300]; unsigned n=0;
    if ((windows[0]!='C' && windows[0]!='c') || windows[1]!=':' || windows[2]!='\\') return 0;
    for (const char *p=windows+2;*p;p++) { if (n+1>=sizeof(native)) return 0; native[n++]=*p=='\\' ? '/' : *p; }
    native[n]=0; struct stat st; return !stat(native,&st) && S_ISREG(st.st_mode);
}
/* Preserve the quoted Windows argument tail exactly; never use /bin/sh.
 * Unquoted executables with spaces are rejected instead of trying ambiguous
 * progressively longer paths (which would permit executable substitution).
 * fx-inst-msi: a bare program name (Windows Installer's "MsiExec.exe
 * /X{ProductCode}", IExpress's "RunDll32 advpack.dll,...") is found as
 * CreateProcess finds it on Windows 98, in the system directory and then the
 * Windows directory, with ".exe" appended when it has no extension; the
 * current and the program's own directories are not searched (an
 * unprivileged folder could substitute the program). EXISTS reports whether
 * a candidate Windows path is a file. */
static inline int desk_uninstall_command_in(const char *command, struct desk_launch_record *out,
                                            int (*exists)(const char *))
{
    if (!command || !out) return 0;
    memset(out,0,sizeof(*out)); strcpy(out->label,"Uninstall");   /* l10n-ignore: launch record identity */ out->show=1;
    const char *p=command; while (*p==' ') p++;
    int quoted=*p=='"'; if (quoted) p++;
    unsigned n=0;
    while (*p && (quoted ? *p!='"' : *p!=' ')) {
        if (n+1>=sizeof(out->target)) return 0;
        out->target[n++]=*p++;
    }
    out->target[n]=0;
    if (n && !strchr(out->target,'\\') && !strchr(out->target,'/') && !strchr(out->target,':') && exists) {
        static const char *const folders[]={"C:\\WINDOWS\\SYSTEM\\","C:\\WINDOWS\\"};
        const char *dot=strrchr(out->target,'.'); char name[sizeof(out->target)];
        if (n+5>=sizeof(name)) return 0;
        memcpy(name,out->target,n+1); if (!dot) strcat(name,".exe");
        unsigned found=0;
        for (unsigned k=0;k<2 && !found;k++) {
            char path[sizeof(out->target)];
            if (strlen(folders[k])+strlen(name)>=sizeof(path)) return 0;
            strcpy(path,folders[k]); strcat(path,name);
            if (exists(path)) { strcpy(out->target,path); found=1; }
        }
        if (!found) return 0;
        n=(unsigned)strlen(out->target);
    }
    if (n<4) return 0;
    const char *ext=out->target+n-4;
    if (ext[0]!='.' || !((ext[1]=='e' || ext[1]=='E') && (ext[2]=='x' || ext[2]=='X') && (ext[3]=='e' || ext[3]=='E')))
        return 0;
    if (quoted) { if (*p++!='"') return 0; if (*p && *p!=' ') return 0; }
    while (*p==' ') p++;
    unsigned len=0; while (len<sizeof(out->arguments) && p[len]) len++;
    if (len==sizeof(out->arguments)) return 0;
    memcpy(out->arguments,p,len+1);
    return desk_launch_valid(out);
}
static inline int desk_uninstall_command(const char *command, struct desk_launch_record *out)
{ return desk_uninstall_command_in(command,out,desk_uninstall_system_file); }
#endif
