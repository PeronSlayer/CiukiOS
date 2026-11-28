/* SetupAPI destination-file semantics (setup_files.h). Freestanding: no
 * allocation, no I/O, every extent checked before it is read.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "setup_files.h"
#include "package.h"
#include "../../../sdk/private/system_ansi.h"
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
