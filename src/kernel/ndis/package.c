/* SPDX-License-Identifier: GPL-2.0-only */
#include "package.h"
#include "reg_effects.h"
#include "../../../sdk/private/registry_names.h"
#include "../../../sdk/private/ndis_names.h"
#include "../include/ciuki/sha256.h"
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
#include <string.h>
#include <errno.h>
#else
#include <ciuki/kernel.h>
#endif
int ndp_component(const char *p)
{
    size_t n=0;
    if (!p || !*p || *p=='.') return 0;
    for (; p[n]; n++) {
        unsigned char c=(unsigned char)p[n];
        if (!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.')) return 0;
        if (n>=63) return 0;
    }
    return p[n-1]!='.';
}
int ndp_relative(const char *p)
{
    char component[64]; size_t n=0;
    if (!p || !*p) return 0;
    for (;;) {
        if (*p=='/' || *p=='\\' || !*p) {
            component[n]=0;
            if (!ndp_component(component)) return 0;
            n=0; if (!*p) return 1;
        } else { if(n>=63) return 0; component[n++]=*p; }
        p++;
    }
}
static int terminated(const char *s,size_t n) { for(size_t i=0;i<n;i++) if(!s[i]) return 1; return 0; }
static unsigned lower(unsigned char c) { return c>='A' && c<='Z'?c+32u:c; }
/* fx-ndis round 12 (lead decision 2). Windows long names (Microsoft "Naming
 * Files, Paths, and Namespaces"; the FAT LFN character set): any character
 * except NUL-0x1F and " * / : < > ? \ |, no trailing space or period, and
 * not a reserved device name (CON, PRN, AUX, NUL, COM1-COM9, LPT1-LPT9, also
 * followed by an extension). DEL (0x7F) is refused too: CiukiOS's VFS
 * (fs/path.c path_validate_name) rejects it, so it could never be created.
 * Bytes 0x80-0xFF are ANSI letters of the manifest's code page; the SYSTEM
 * transaction converts them to the VFS's UTF-8 (setup_files.h). */
static int reserved_device(const char *p,size_t n)
{
    size_t base=0;while(base<n && p[base]!='.') base++;
    while(base && p[base-1]==' ') base--;
    char upper[5];
    if(base<3 || base>4) return 0;
    for(size_t i=0;i<base;i++) { unsigned c=(unsigned char)p[i];upper[i]=(char)(c>='a' && c<='z'?c-32u:c); }
    if(base==3) return !memcmp(upper,"CON",3) || !memcmp(upper,"PRN",3) || !memcmp(upper,"AUX",3) || !memcmp(upper,"NUL",3);
    return (!memcmp(upper,"COM",3) || !memcmp(upper,"LPT",3)) && upper[3]>='1' && upper[3]<='9';
}
static int long_component(const char *p,size_t n)
{
    if(!n || n>63 || p[n-1]==' ' || p[n-1]=='.') return 0;
    for(size_t i=0;i<n;i++) {
        unsigned char c=(unsigned char)p[i];
        if(c<0x20 || c==0x7f || c=='"' || c=='*' || c=='/' || c==':' || c=='<' || c=='>' || c=='?' || c=='\\' || c=='|') return 0;
    }
    return !reserved_device(p,n);
}
int ndp_long_name(const char *p)
{
    if(!p) return 0;
    size_t n=0;while(p[n] && n<64) n++;
    return n<64 && long_component(p,n);
}
int ndp_long_relative(const char *p)
{
    if(!p) return 0;
    if(*p=='\\') p++;
    if(!*p) return 0;
    for(;;) {
        size_t n=0;while(p[n] && p[n]!='\\' && p[n]!='/') n++;
        if(!long_component(p,n)) return 0;
        if(!p[n]) return 1;
        p+=n+1;
    }
}
/* fx-ndis round 19 (lead decision 4): a package source path below the
 * installation root, as Windows names a file on its media: Windows long-name
 * components (spaces and code-page or UTF-8 letters included, the reserved
 * characters and device names excluded), '/' or '\\' separated, no leading
 * separator; "." and ".." are no component (a trailing period is invalid),
 * so a source never leaves the root. */
int ndp_source_relative(const char *p)
{ return p && *p!='/' && *p!='\\' && ndp_long_relative(p); }
static int same_id(const char *a,const char *b)
{
    while(*a && *b && lower((unsigned char)*a)==lower((unsigned char)*b)) { a++;b++; }
    return !*a && !*b;
}
static char *hex_id(char *p,uint32_t v,unsigned digits)
{
    static const char hex[]="0123456789ABCDEF";
    while(digits) *p++=hex[(v>>(--digits*4))&15];
    *p=0;return p;
}
unsigned ndp_id_rank(const char *id,const struct ndp_device *d,unsigned compatible)
{
    if(!id || !d || d->vendor>65535 || d->device>65535 || d->sub_vendor>65535 ||
       d->sub_device>65535 || d->revision>255) return 0;
    char s[96],*p=s;const char *prefix="PCI\\VEN_";
    while(*prefix) *p++=*prefix++;
    p=hex_id(p,d->vendor,4);memcpy(p,"&DEV_",5);p=hex_id(p+5,d->device,4);
    unsigned rank=0;
    if(same_id(id,s)) rank=5;
    memcpy(p,"&REV_",5);hex_id(p+5,d->revision,2);
    if(same_id(id,s)) rank=4;
    memcpy(p,"&SUBSYS_",8);char *end=hex_id(p+8,d->sub_device,4);end=hex_id(end,d->sub_vendor,4);
    if(same_id(id,s)) rank=6;
    memcpy(end,"&REV_",5);hex_id(end+5,d->revision,2);
    if(same_id(id,s)) rank=7;
    /* Wired PCI Ethernet class-compatible IDs, after vendor/device IDs. */
    if(!rank) {
        p=s;memcpy(p,"PCI\\VEN_",8);p=hex_id(p+8,d->vendor,4);
        if(same_id(id,s)) rank=1;
        memcpy(p,"&CC_0200",9);if(same_id(id,s)) rank=2;
        if(same_id(id,"PCI\\CC_0200")) rank=1;
    }
    return rank ? rank+(compatible?0u:16u) : 0;
}
int ndp_registry_copy(const struct ndp_manifest *m,size_t offset,void *out,size_t bytes)
{
    if(!m || (!out && bytes)) return 0;
    size_t total=ndp_registry_bytes(m);const uint8_t *from=ndp_registry_tail(m);
    if(!from || offset>total || bytes>total-offset) return 0;
    if(bytes) memcpy(out,from+offset,bytes);
    return 1;
}
/* A registry path: components separated by single backslashes. Windows
 * allows "any other printable character" in a key name (Microsoft
 * "Structure of the Registry"), so ':', '*' and '?' are accepted (3Com
 * W9XEL90X.INF: Software\InstalledOptions\3Com\NIC\3Com\???). '/' stays
 * refused because it separates the package's private views ("adapter/");
 * "." and ".." components are refused as traversal. */
int ndp_registry_path(const char *s)
{
    size_t component=0;
    if(!s) return 0;
    for(;*s;s++) {
        unsigned char c=(unsigned char)*s;
        if(c=='\\') { if(!component) return 0; component=0; }
        else {
            if(c<32 || c==127 || c=='/' ||
               (c=='.' && !component && (!s[1] || s[1]=='.' || s[1]=='\\'))) return 0;
            component++;
        }
    }
    return component!=0;
}
/* The fixed string fields of a view are the record arrays they point into:
 * key[128], name[64], inf[64], section[96]. */
int ndp_effect_view_valid(const struct ndp_effect_view *view,uint32_t version)
{
    uint32_t limit=version>=8?NDP_VALUE_MAX:NDP_DATA;
    if(!view) return 0;
    /* v10 (round 27): a class installation's change; the other rules apply
     * to it without the flag. */
    struct ndp_effect_view plain=*view;const struct ndp_effect_view *e=&plain;
    if(plain.flags&NDP_REG_CLASS_INSTALL) {
        /* Round 28 (lead decision 2): BitReg too. */
        if(version<10 || (plain.operation!=NDP_REG_SET && plain.operation!=NDP_REG_DELETE &&
                          plain.operation!=NDP_REG_TREE && plain.operation!=NDP_REG_KEY && plain.operation!=NDP_REG_BITS)) return 0;
        plain.flags&=~NDP_REG_CLASS_INSTALL;
    }
    if(e->root<NDP_HKLM || e->root>NDP_HKCR ||
       e->operation<NDP_REG_SET || e->operation>NDP_REG_BITS ||
       (e->flags&~(e->operation==NDP_REG_BITS?NDP_REG_SETBITS:NDP_REG_NOCLOBBER|NDP_REG_APPEND|NDP_REG_OVERWRITE)) ||
       (e->flags&(NDP_REG_NOCLOBBER|NDP_REG_OVERWRITE))==(NDP_REG_NOCLOBBER|NDP_REG_OVERWRITE) ||
       !terminated(e->value.key,128) || (e->value.key[0] && !ndp_registry_path(e->value.key)) ||
       !terminated(e->value.name,64) ||
       !terminated(e->inf,64) || !ndp_component(e->inf) ||
       !terminated(e->section,96) || !e->section[0] || !e->line || e->value.bytes>limit) return 0;
    if(!ciuki_reg_ansi_name(e->value.name,64)) return 0;
    if(e->operation==NDP_REG_BITS)
        return e->value.type==NDP_BINARY && e->value.bytes==2;
    const uint8_t *data=e->value.data;uint32_t bytes=e->value.bytes;
    if(e->operation==NDP_REG_REMOVE_STRING) {
        if(e->flags || e->value.type!=NDP_STRING || !ndp_value_valid(NDP_STRING,data,bytes)) return 0;
        for(uint32_t i=0;i+1<bytes;i++) if(!data[i]) return 0;
        return 1;
    }
    if(e->operation!=NDP_REG_SET)
        return !e->flags && !e->value.type && !bytes &&
               (e->operation==NDP_REG_DELETE || !e->value.name[0]);
    if((e->flags&NDP_REG_APPEND) && e->value.type!=NDP_MULTI_STRING) return 0;
    return ndp_value_valid(e->value.type,data,bytes);
}
static void effect_view(const struct ndp_reg_effect *e,struct ndp_effect_view *v)
{
    v->root=e->root;v->operation=e->operation;v->flags=e->flags;v->line=e->line;v->inf=e->inf;v->section=e->section;
    v->value.key=e->value.key;v->value.name=e->value.name;v->value.type=e->value.type;
    v->value.bytes=e->value.bytes;v->value.data=e->value.data;
}
int ndp_effect_valid(const struct ndp_reg_effect *e)
{
    if(!e) return 0;
    struct ndp_effect_view v;effect_view(e,&v);
    return ndp_effect_view_valid(&v,7);
}
/* In place in out[0..cap): the result is built after a copy of base, and
 * out may not alias the inputs. Nothing beyond the result is promised on
 * refusal (callers discard out then). */
int ndp_multi_append_into(const uint8_t *base,uint32_t base_bytes,const uint8_t *value,uint32_t value_bytes,
                          uint8_t *out,uint32_t cap,uint32_t *bytes)
{
    if(!base || !value || !out || !bytes || cap<2 || cap>NDP_VALUE_MAX || base_bytes>cap ||
       !ndp_value_valid(NDP_MULTI_STRING,base,base_bytes) || !ndp_value_valid(NDP_MULTI_STRING,value,value_bytes)) return 0;
    memmove(out,base,base_bytes);
    size_t end=base[0]?base_bytes-1:0;out[end]=0;
    for(size_t at=0;value[at];) {
        size_t n=strlen((const char *)value+at)+1;int found=0;
        for(size_t i=0;i<end;i+=strlen((const char *)out+i)+1)
            if(ciuki_ndis_ansi_compare((const char *)out+i,(const char *)value+at,0)) { found=1;break; }
        if(!found) {
            if(n+1>cap-end) return 0;
            memcpy(out+end,value+at,n);end+=n;out[end]=0;
        }
        at+=n;
    }
    if(!end) { out[0]=0;out[1]=0; }
    *bytes=(uint32_t)(end?end+1:2);return 1;
}
int ndp_multi_remove_into(const uint8_t *base,uint32_t base_bytes,const char *remove,uint8_t *out,uint32_t cap,uint32_t *bytes)
{
    if(!base || !remove || !out || !bytes || cap<2 || cap>NDP_VALUE_MAX || base_bytes>cap ||
       !ndp_value_valid(NDP_MULTI_STRING,base,base_bytes)) return 0;
    size_t end=0;
    for(size_t at=0;base[at];) {
        size_t n=strlen((const char *)base+at)+1;
        if(!ciuki_ndis_ansi_compare((const char *)base+at,remove,0)) { memmove(out+end,base+at,n);end+=n; }
        at+=n;
    }
    out[end]=0;if(!end) out[1]=0;
    *bytes=(uint32_t)(end?end+1:2);return 1;
}
int ndp_multi_append(const uint8_t *base,uint32_t base_bytes,const uint8_t *value,uint32_t value_bytes,
                     uint8_t out[NDP_DATA],uint32_t *bytes)
{
    if(!base || !value || !out || !bytes || !ndp_data_valid(NDP_MULTI_STRING,base,base_bytes) ||
       !ndp_data_valid(NDP_MULTI_STRING,value,value_bytes)) return 0;
    uint8_t work[NDP_DATA]={0};uint32_t n;
    if(!ndp_multi_append_into(base,base_bytes,value,value_bytes,work,NDP_DATA,&n)) return 0;
    memcpy(out,work,NDP_DATA);*bytes=n;return 1;
}
int ndp_multi_remove(const uint8_t *base,uint32_t base_bytes,const char *remove,uint8_t out[NDP_DATA],uint32_t *bytes)
{
    if(!base || !remove || !out || !bytes || !ndp_data_valid(NDP_MULTI_STRING,base,base_bytes)) return 0;
    uint8_t work[NDP_DATA]={0};uint32_t n;
    if(!ndp_multi_remove_into(base,base_bytes,remove,work,NDP_DATA,&n)) return 0;
    memcpy(out,work,NDP_DATA);*bytes=n;return 1;
}
static int zero(const void *p,size_t n) { const uint8_t *b=p;for(size_t i=0;i<n;i++) if(b[i]) return 0;return 1; }
static int optional_relative(const char *s,size_t n) { return terminated(s,n) && (!*s || ndp_relative(s)); }
/* v6 accepts Windows long names below the DIRID root (round 12); the exact
 * v5 reader keeps the strict v5 rule its records were written under. */
static int destination_relative(const struct ndp_manifest *m,const char *s,size_t n)
{ return ndp_rules(m)>=6?terminated(s,n) && (!*s || ndp_long_relative(s)):optional_relative(s,n); }
/* Round 19 (lead decision 2): DIRID -1 on another volume carries its drive
 * ("D:" or "D:\\path", long-name components); v9 only. */
static int destination_dir(const struct ndp_manifest *m,uint32_t dirid,const char *s,size_t n)
{
    if(dirid==NDP_DIRID_ABSOLUTE && terminated(s,n) && ndp_drive_form(s) && ndp_rules(m)>=9)
        return (s[0]&~32)!='C' && (!s[2] || ndp_long_relative(s+3));
    return destination_relative(m,s,n);
}
static int destination_leaf(const struct ndp_manifest *m,const char *s,size_t n)
{ return terminated(s,n) && (ndp_rules(m)>=6?ndp_long_name(s):ndp_component(s)); }
/* Target identity of a destination: its path below the volume root
 * (package.h ndp_dirid_folder, then subdirectory and name), compared
 * case-insensitively with either separator (the FAT namespace folds case).
 * fx-ndis round 18: by path, not DIRID, as several DIRIDs name one folder
 * (10 and 25, 24 and -1 with "WINDOWS", 16422 and 24 with "Program Files"). */
/* A destination resolvable for this manifest (round 19: DIRID 1 with the
 * recorded media folder, DIRID -1 on any volume). */
static int destination_known(const struct ndp_manifest *m,uint32_t dirid,const char *subdir)
{ char path[300];return !ndp_destination_win32(m,dirid,subdir,"",path,sizeof(path)); }
static size_t target_path(const struct ndp_manifest *m,uint32_t dirid,const char *subdir,const char *name,char out[300])
{
    if(ndp_destination_win32(m,dirid,subdir,name,out,300)) return 0;
    size_t n=0;for(;out[n];n++) out[n]=(char)lower((unsigned char)out[n]);
    return n;
}
static int same_target(const struct ndp_manifest *m,uint32_t da,const char *sa,const char *na,uint32_t db,const char *sb,const char *nb)
{
    char a[300],b[300];size_t n=target_path(m,da,sa,na,a);
    if(!n || n!=target_path(m,db,sb,nb,b)) return 0;
    for(size_t i=0;i<n;i++) if(a[i]!=b[i]) return 0;
    return 1;
}
/* v5 file effects (package.h): each declared destination maps, its flags are
 * a documented combination, no two copies name one target, and every unused
 * entry is zero. NODECOMP is not represented: staging always decodes. */
static int file_effects_valid(const struct ndp_manifest *m)
{
    uint32_t rules=ndp_rules(m);
    if(rules<5) return 1;
    if(m->delete_count>NDP_DELETES || m->service_delete_count>NDP_SERVICE_DELETES) return 0;
    for(unsigned i=0;i<NDP_FILES;i++) {
        const struct ndp_destination *d=&m->destinations[i];
        if(i>=m->file_count) { if(!zero(d,sizeof(*d))) return 0;continue; }
        if(!destination_dir(m,d->dirid,d->subdir,sizeof(d->subdir))) return 0;
        /* v6: a long destination name only for a destination, never spelling
         * the store name itself (that is the empty form). */
        const char *long_name=m->destination_names[i];
        if(long_name[0] && (!d->dirid || !destination_leaf(m,long_name,64) || same_id(long_name,m->files[i].name))) return 0;
        if(!d->dirid) { if(d->flags || d->subdir[0]) return 0;continue; }
        if(rules>=6 && !ndp_long_name(ndp_destination_name(m,i))) return 0; /* CON.dat: a device to Windows */
        /* Round 28: the class-installation bit (v10) beside the COPYFLG_ set. */
        const uint32_t flags=d->flags&~(rules>=10?NDP_DEST_CLASS_INSTALL:0u);
        if(!destination_known(m,d->dirid,d->subdir) || (flags&~NDP_COPYFLG_KNOWN) || (flags&NDP_COPYFLG_NODECOMP) ||
           ((flags&NDP_COPYFLG_NO_OVERWRITE) && flags!=NDP_COPYFLG_NO_OVERWRITE)) return 0;
        for(unsigned j=0;j<i;j++)
            if(m->destinations[j].dirid && same_target(m,d->dirid,d->subdir,ndp_destination_name(m,i),
                    m->destinations[j].dirid,m->destinations[j].subdir,ndp_destination_name(m,j))) return 0;
    }
    for(unsigned i=m->file_count;i<NDP_FILES;i++)
        if(!zero(m->destination_names[i],sizeof(m->destination_names[i]))) return 0;
    for(unsigned i=0;i<NDP_DELETES;i++) {
        const struct ndp_delete *d=&m->deletes[i];
        if(i>=m->delete_count) { if(!zero(d,sizeof(*d))) return 0;continue; }
        if(!destination_known(m,d->dirid,d->subdir) || (d->flags&~(NDP_DELFLG_KNOWN|(rules>=10?NDP_DEST_CLASS_INSTALL:0u))) ||
           !destination_dir(m,d->dirid,d->subdir,sizeof(d->subdir)) ||
           !destination_leaf(m,d->name,sizeof(d->name))) return 0;
        for(unsigned j=0;j<i;j++)
            if(same_target(m,d->dirid,d->subdir,d->name,m->deletes[j].dirid,m->deletes[j].subdir,m->deletes[j].name)) return 0;
    }
    for(unsigned i=0;i<NDP_SERVICE_DELETES;i++) {
        const struct ndp_service_delete *d=&m->service_deletes[i];
        if(i>=m->service_delete_count) { if(!zero(d,sizeof(*d))) return 0;continue; }
        if(!terminated(d->name,sizeof(d->name)) || !ndp_component(d->name) || same_id(d->name,m->service) ||
           !terminated(d->event_type,sizeof(d->event_type)) || !terminated(d->event_name,sizeof(d->event_name)) ||
           (d->event_type[0] && !same_id(d->event_type,"System") && !same_id(d->event_type,"Security") &&
            !same_id(d->event_type,"Application")) || (d->event_name[0] && !ndp_component(d->event_name))) return 0;
        for(unsigned j=0;j<i;j++) if(same_id(d->name,m->service_deletes[j].name)) return 0;
    }
    return 1;
}
int ndp_helper_entry(const char *s)
{
    if(!s) return 0;
    size_t n=0;
    for(;n<64 && s[n];n++) {
        unsigned char c=(unsigned char)s[n];
        if(c<=0x20 || c>=0x7f || c==',' || c=='"' || c==';') return 0;
    }
    return n && n<64;
}
/* v7 co-installers (package.h): each entry names one of the package's
 * files copied to the system directory, DIRID 11 (Microsoft INF
 * DDInstall.CoInstallers: "All co-installer files must be copied into the
 * %SystemRoot%\system32 directory"), with a valid entry point; unused
 * entries are zero; a capture exists only for a package with helpers. */
static int helpers_valid(const struct ndp_manifest *m)
{
    uint32_t rules=ndp_rules(m);
    if(rules<7) return 1;            /* legacy_zero: no helper fields */
    if(m->helper_count>NDP_HELPERS) return 0;
    for(unsigned i=0;i<NDP_HELPERS;i++) {
        const struct ndp_helper *h=&m->helpers[i];
        if(i>=m->helper_count) { if(!zero(h,sizeof(*h))) return 0;continue; }
        if(h->file>=m->file_count || h->file==m->binary || m->destinations[h->file].dirid!=11 ||
           m->destinations[h->file].subdir[0] ||
           !terminated(h->entry,sizeof(h->entry)) || !ndp_helper_entry(h->entry)) return 0;
        for(unsigned j=0;j<i;j++)
            if(m->helpers[j].file==h->file && same_id(m->helpers[j].entry,h->entry)) return 0;
        /* v8 (lead decision 8): every helper comes from the CoInstallers
         * section, a DDInstall AddReg line, or both; a v7 file's helpers
         * are registered by the section only. */
        uint32_t phases=ndp_helper_phases(m,i);
        if(rules==7?phases!=NDP_HELPER_REGISTERED:!phases) return 0;
    }
    if(m->helper_count<NDP_HELPERS && (m->tail.helper_phases>>(2*m->helper_count))) return 0;
    return m->helper_count || zero(m->capture_seal,sizeof(m->capture_seal));
}
/* A converted v1-v7 record has zero in every field its version did not
 * have (the zero extension of its file). */
static int legacy_zero(const struct ndp_manifest *m,uint32_t rules)
{
    if(rules<2 && (m->effect_count || !zero(m->ownership_hash,32))) return 0;
    if(rules<4 && m->language) return 0;
    if(rules<5 && (!zero(m->destinations,sizeof(m->destinations)) || m->delete_count || m->service_delete_count ||
                   !zero(m->deletes,sizeof(m->deletes)) || !zero(m->service_deletes,sizeof(m->service_deletes)))) return 0;
    if(rules<6 && !zero(m->destination_names,sizeof(m->destination_names))) return 0;
    if(rules<7 && (m->helper_count || !zero(m->helpers,sizeof(m->helpers)) || !zero(m->capture_seal,32) ||
                   m->tail.helper_phases)) return 0;
    if(rules<11 && (m->tail.setup_count || m->tail.setup_pool)) return 0;
    return 1;
}
int ndp_manifest_file_effects(const struct ndp_manifest *m)
{
    if(!m || m->version<5) return 0;
    if(m->delete_count || m->service_delete_count || ndp_setup_count(m)) return 1;
    for(unsigned i=0;i<m->file_count && i<NDP_FILES;i++) if(m->destinations[i].dirid) return 1;
    return 0;
}
/* v9: SHA-256 of every byte of the record except the seal. */
static void manifest_hash(const struct ndp_manifest *m,uint8_t hash[32])
{
    struct sha256_ctx ctx;sha256_init(&ctx);
    sha256_update(&ctx,m,offsetof(struct ndp_manifest,seal));
    size_t after=offsetof(struct ndp_manifest,seal)+sizeof(m->seal),bytes=ndp_manifest_bytes(m->version,m->size);
    if(bytes>after) sha256_update(&ctx,(const uint8_t *)m+after,bytes-after);
    sha256_final(&ctx,hash);
}
/* v1-v8 file seal: the v1 prefix up to the seal, then the file from the v1
 * length on. */
static void legacy_hash(const uint8_t *raw,size_t bytes,uint8_t hash[32])
{
    struct sha256_ctx ctx;sha256_init(&ctx);
    sha256_update(&ctx,raw,offsetof(struct ndp_manifest_v7,seal));
    if(bytes>NDP_V1_BYTES) sha256_update(&ctx,raw+NDP_V1_BYTES,bytes-NDP_V1_BYTES);
    sha256_final(&ctx,hash);
}
void ndp_seal(struct ndp_manifest *m) { manifest_hash(m,m->seal); }
void ndp_legacy_seal(void *raw,size_t bytes)
{ if(raw && bytes>=NDP_V1_BYTES) legacy_hash(raw,bytes,((struct ndp_manifest_v7 *)raw)->seal); }
/* v11 (fx-ndis round 30): one setup record. Its target resolves as a
 * DelFiles target does; its text is canonical (NUL padded fixed fields, the
 * exact field count); a RENAME names another file of the same folder; an
 * INI entry changes something (an old or a new entry) and no field holds a
 * line break or a NUL, which would split the INI line it writes. */
static int padded(const char *s,size_t n) { size_t k=0;while(k<n && s[k]) k++;return k<n && zero(s+k,n-k); }
static int line_text(const char *s) { for(;*s;s++) if(*s=='\r' || *s=='\n') return 0;return 1; }
static int setup_valid(const struct ndp_manifest *m,unsigned i)
{
    struct ndp_tail_layout l;struct ndp_setup_view v;
    if(!ndp_tail_layout(m,&l) || !ndp_setup_at(m,i,&v)) return 0;
    const struct ndp_setup *r=&l.setups[i];
    const uint32_t flags=v.flags&~NDP_DEST_CLASS_INSTALL;
    if(!padded(r->inf,sizeof(r->inf)) || !padded(r->section,sizeof(r->section)) || !padded(r->subdir,sizeof(r->subdir)) ||
       !padded(r->name,sizeof(r->name)) || !ndp_component(r->inf) || !r->section[0] ||
       !destination_known(m,v.dirid,v.subdir) || !destination_dir(m,v.dirid,r->subdir,sizeof(r->subdir)) ||
       !destination_leaf(m,r->name,sizeof(r->name))) return 0;
    for(unsigned f=0;f<v.fields;f++) if(!line_text(v.field[f])) return 0;
    switch(v.kind) {
    case NDP_SETUP_RENAME:
        return !flags && ndp_long_name(v.field[0]) && !same_id(v.field[0],v.name);
    case NDP_SETUP_INI:
        return flags<=3 && v.field[0][0] && (v.field[1][0] || v.field[2][0]) && (flags<2 || (v.field[1][0] && v.field[2][0]));
    case NDP_SETUP_INI_FIELDS:
        return flags<=3 && v.field[0][0] && v.field[1][0] && (v.field[2][0] || v.field[3][0]);
    default:return 0;
    }
}
/* The tail regions are exactly the record length, each datum sits at its
 * canonical offset and padding is zero, so one manifest has one byte image
 * (and one seal). */
static int tail_valid(const struct ndp_manifest *m)
{
    struct ndp_tail_layout l;
    if(!ndp_tail_layout(m,&l) || !zero(l.head->reserved,sizeof(l.head->reserved))) return 0;
    {
        uint32_t at=0;
        for(unsigned i=0;i<l.head->setup_count;i++) {
            const struct ndp_setup *r=&l.setups[i];
            if(r->offset!=at || ndp_pad4(r->bytes)>l.head->setup_pool-at || !setup_valid(m,i) ||
               !zero(l.setup_pool+at+r->bytes,ndp_pad4(r->bytes)-r->bytes)) return 0;
            at+=ndp_pad4(r->bytes);
        }
        if(at!=l.head->setup_pool) return 0;
    }
    /* Round 26: a known kind; a converted v1-v8 record is a miniport's. */
    if(l.head->kind>NDP_KIND_VIRTUAL || (m->origin.version && m->origin.version<9 && l.head->kind)) return 0;   /* round 30: PROTOCOL, VIRTUAL */
    for(unsigned pass=0;pass<2;pass++) {
        unsigned count=pass?m->effect_count:m->parameter_count;uint32_t at=0,pool=pass?l.head->effect_pool:l.head->value_pool;
        const uint8_t *data=pass?l.effect_pool:l.value_pool;
        for(unsigned i=0;i<count;i++) {
            const struct ndp_value *v=pass?&l.effects[i].value:&l.values[i];
            if(v->offset!=at || v->reserved || v->bytes>NDP_VALUE_MAX || ndp_pad4(v->bytes)>pool-at) return 0;
            if(!zero(data+at+v->bytes,ndp_pad4(v->bytes)-v->bytes)) return 0;
            at+=ndp_pad4(v->bytes);
        }
        if(at!=pool) return 0;
    }
    return 1;
}
/* A native record has a zero origin; a converted one names a file version
 * 1-8 with the exact lengths that version's files have. */
static int origin_valid(const struct ndp_manifest *m)
{
    const struct ndp_origin *o=&m->origin;
    if(!o->version) return zero(o,sizeof(*o));
    if(o->version>10 || o->reserved || ndp_file_bytes(o->version,o->manifest_bytes)!=o->manifest_bytes) return 0;
    /* fx-ndis round 30: v10, the v11 record itself (no setup records). */
    if(o->version==10) return o->registry_bytes==ndp_registry_bytes(m) && o->manifest_bytes==m->size;
    if(o->version<=7) return o->registry_bytes==(size_t)m->parameter_count*sizeof(struct ndp_parameter);
    /* fx-ndis round 27: v9, the v10 header without the class fields. */
    if(o->version==9)
        return o->registry_bytes==ndp_registry_bytes(m) && o->manifest_bytes==NDP_V9_HEADER_BYTES+(m->size-sizeof(struct ndp_manifest));
    /* v8: the tail is the file's tail verbatim. */
    return o->registry_bytes==ndp_registry_bytes(m) &&
           o->manifest_bytes==NDP_V7_BYTES+sizeof(struct ndp_tail)+(m->size-sizeof(struct ndp_manifest));
}
int ndp_manifest_valid(const struct ndp_manifest *m)
{
    uint8_t hash[32];
    if (!m || !ndp_manifest_bytes(m->version,m->size) || m->enabled>1 ||
        !m->file_count || m->file_count>NDP_FILES || m->binary>=m->file_count) return 0;
    uint32_t rules=ndp_rules(m);
    if(!origin_valid(m) || !legacy_zero(m,rules) || !tail_valid(m)) return 0;
    if(rules<=7 && (m->parameter_count>ndp_parameter_limit(rules) || m->effect_count>NDP_EFFECTS)) return 0;
    if(rules>=4 && !ciuki_ansi_locale_page(m->language)) return 0;
    /* ownership.ndp: present exactly with its hash; a converted record's
     * ledger is the fixed v1 ledger those versions wrote. */
    if(zero(m->ownership_hash,32)?m->ownership_bytes!=0:
       (!m->ownership_bytes || m->ownership_bytes>NDP_MANIFEST_MAX ||
        (m->origin.version && m->origin.version<9?m->ownership_bytes!=NDP_REG_LEDGER_V2_BYTES:
                                                    m->ownership_bytes<NDP_REG_LEDGER_EMPTY))) return 0;
    for(unsigned i=0;i<m->effect_count;i++) {
        struct ndp_effect_view e;
        if(!ndp_effect_at(m,i,&e) || !ndp_effect_view_valid(&e,rules) ||
           (rules<4 && (e.operation==NDP_REG_BITS || !ndp_legacy_type(e.value.type)))) return 0;
    }
#define CHECK(f) if(!terminated(m->f,sizeof(m->f))) return 0
    CHECK(package); CHECK(inf); CHECK(models); CHECK(install); CHECK(services); CHECK(service);
    CHECK(hardware_id); CHECK(name); CHECK(provider); CHECK(driver_version); CHECK(reason);
#undef CHECK
    /* Round 26: a child package names its child's device ID. */
    if(m->tail.kind==NDP_KIND_CHILD && !ndp_child_id(m->hardware_id)) return 0;
    /* Round 30 (stage (b)): a component installed without a device names
     * its component ID and no device. */
    if(m->tail.kind>NDP_KIND_VIRTUAL) return 0;
    if(ndp_root_kind(m->tail.kind) && (!ndp_component_id(m->hardware_id) || !zero(&m->device,sizeof(m->device)))) return 0;
    /* Round 17: DIRID 1's folder; a converted v1-v8 record has none. */
    if(!ndp_media_valid(m->media) || (m->origin.version && m->origin.version<9 && m->media[0])) return 0;
    /* Round 27 (v10): the INF's setup class. A miniport or child package
     * is Net; a bus package names its own class; only a converted v9 bus
     * record has none. */
    if(!ndp_class_name_valid(m->class_name) || !ndp_class_guid_valid(m->class_guid) ||
       !m->class_name[0]!=!m->class_guid[0]) return 0;
    /* Round 32: a component record is NetTrans, NetClient or NetService. */
    if(m->tail.kind==NDP_KIND_PROTOCOL?
       (memcmp(m->class_name,NDP_NETTRANS_CLASS,sizeof(NDP_NETTRANS_CLASS)) ||
        memcmp(m->class_guid,NDP_NETTRANS_CLASS_GUID,sizeof(NDP_NETTRANS_CLASS_GUID))) &&
       (memcmp(m->class_name,NDP_NETCLIENT_CLASS,sizeof(NDP_NETCLIENT_CLASS)) ||
        memcmp(m->class_guid,NDP_NETCLIENT_CLASS_GUID,sizeof(NDP_NETCLIENT_CLASS_GUID))) &&
       (memcmp(m->class_name,NDP_NETSERVICE_CLASS,sizeof(NDP_NETSERVICE_CLASS)) ||
        memcmp(m->class_guid,NDP_NETSERVICE_CLASS_GUID,sizeof(NDP_NETSERVICE_CLASS_GUID))):
       m->tail.kind!=NDP_KIND_BUS?memcmp(m->class_name,NDP_NET_CLASS,sizeof(NDP_NET_CLASS)) ||
                                  memcmp(m->class_guid,NDP_NET_CLASS_GUID,sizeof(NDP_NET_CLASS_GUID)):
       !m->class_name[0] && m->origin.version!=9) return 0;
    if(!ndp_component(m->package) || !ndp_component(m->service) || !ndp_component(m->inf) ||
       m->device.bus>255 || m->device.slot>31 || m->device.function>7 || m->device.vendor>65535 ||
       m->device.device>65535 || m->device.sub_vendor>65535 || m->device.sub_device>65535 || m->device.revision>255) return 0;
    for(unsigned i=0;i<m->file_count;i++) {
        if(!terminated(m->files[i].name,64) || !ndp_component(m->files[i].name) ||
           !m->files[i].bytes || m->files[i].bytes>ndp_file_limit(m->files[i].name)) return 0;
        for(unsigned j=0;j<i;j++) {
            const char *a=m->files[i].name,*b=m->files[j].name;
            if(same_id(a,b)) return 0;
        }
    }
    for(unsigned i=m->file_count;rules>=9 && i<NDP_FILES;i++) if(!zero(&m->files[i],sizeof(m->files[i]))) return 0;
    if(!file_effects_valid(m) || !helpers_valid(m)) return 0;
    for(unsigned i=0;i<m->parameter_count;i++) {
        struct ndp_value_view p;
        if(!ndp_value_at(m,i,&p) || !terminated(p.key,128) || !terminated(p.name,64)) return 0;
        if(p.type==NDP_PRIVATE_KEY) {
            /* v7 (round 13): device/, the device instance key a
             * co-installer writes (SetupDiOpenDevRegKey DIREG_DEV). */
            const char *path=!strncmp(p.key,"adapter/",8)?p.key+8:
                             !strncmp(p.key,"service/",8)?p.key+8:
                             !strncmp(p.key,"eventlog/",9)?p.key+9:
                             rules>=7 && !strncmp(p.key,"device/",7)?p.key+7:
                             /* round 31: a protocol's per-binding and virtual-slot views */
                             rules>=11 && !strncmp(p.key,NDP_VIEW_BINDING,8)?p.key+8:
                             rules>=11 && !strncmp(p.key,NDP_VIEW_INSTANCE,9)?p.key+9:NULL;
            if(!path || !ndp_registry_path(path)) return 0;
            if(rules==1 || !*path || p.name[0] || p.bytes) return 0;
        } else if((rules<4 && !ndp_legacy_type(p.type)) ||
                  (rules==1 && (p.type==NDP_NONE || p.type==NDP_EXPAND_STRING)) ||
                  !(rules>=8?ndp_value_valid(p.type,p.data,p.bytes):ndp_data_valid(p.type,p.data,p.bytes))) return 0;
        for(unsigned j=0;j<i;j++) {
            struct ndp_value_view before;
            if(!ndp_value_at(m,j,&before)) return 0;
            if(ciuki_ndis_ansi_compare(p.key,before.key,0) && ciuki_ndis_ansi_compare(p.name,before.name,0) &&
               (p.type==NDP_PRIVATE_KEY)==(before.type==NDP_PRIVATE_KEY)) return 0;
        }
    }
    manifest_hash(m,hash);
    return !memcmp(hash,m->seal,32);
}
/* fx-ndis round 30 (stage (b)): NetCfg's binding interfaces (package.h). */
static unsigned char lower_case(unsigned char c) { return c>='A' && c<='Z'?(unsigned char)(c+32):c; }
int ndp_interface_range(const struct ndp_manifest *m,int upper,char *out,size_t capacity)
{
    if(!m || !out || !capacity) return 0;
    out[0]=0;
    const char *want=upper?"UpperRange":"LowerRange";
    for(unsigned i=0;i<m->parameter_count;i++) {
        struct ndp_value_view v;
        if(!ndp_value_at(m,i,&v)) return 0;
        if(v.type!=NDP_STRING || !ciuki_ndis_ansi_compare(v.key,"adapter/Ndi\\Interfaces",0) ||
           !ciuki_ndis_ansi_compare(v.name,want,0)) continue;
        if(!v.bytes || v.bytes>capacity || v.data[v.bytes-1]) return 0;
        memcpy(out,v.data,v.bytes);return 1;
    }
    return 0;
}
/* fx-ndis round 31: notify objects and NetCfg identities (package.h). */
int ndp_notify_helper(const struct ndp_manifest *m)
{
    if(!m || m->version!=NDP_VERSION || m->tail.kind!=NDP_KIND_PROTOCOL) return -1;
    static const char entry[]=NDP_NOTIFY_ENTRY;
    for(unsigned i=0;i<m->helper_count && i<NDP_HELPERS;i++) if(!memcmp(m->helpers[i].entry,entry,sizeof(entry))) return (int)i;
    return -1;
}
int ndp_notify_clsid(const struct ndp_manifest *m,char out[39])
{
    if(!out || ndp_notify_helper(m)<0) return 0;
    for(unsigned i=0;i<m->parameter_count;i++) {
        struct ndp_value_view v;
        if(!ndp_value_at(m,i,&v)) return 0;
        if(v.type!=NDP_STRING || !ciuki_ndis_ansi_compare(v.key,"adapter/Ndi",0) || !ciuki_ndis_ansi_compare(v.name,"ClsID",0)) continue;
        if(v.bytes!=39 || v.data[38] || v.data[0]!='{' || v.data[37]!='}') return 0;
        memcpy(out,v.data,39);return 1;
    }
    return 0;
}
static void netcfg_guid(const char *identity,char out[39])
{
    static const char hex[]="0123456789ABCDEF";
    uint8_t b[32];sha256(identity,strlen(identity),b);
    b[6]=(uint8_t)((b[6]&0x0f)|0x80);    /* version 8 */
    b[8]=(uint8_t)((b[8]&0x3f)|0x80);    /* variant 10 */
    char *p=out;*p++='{';
    for(unsigned i=0;i<16;i++) { if(i==4 || i==6 || i==8 || i==10) *p++='-';*p++=hex[b[i]>>4];*p++=hex[b[i]&15]; }
    *p++='}';*p=0;
}
static size_t put_text(char *out,size_t at,size_t cap,const char *text)
{ while(*text && at+1<cap) out[at++]=*text++;out[at]=0;return at; }
static size_t put_hex(char *out,size_t at,size_t cap,uint32_t v,unsigned digits)
{
    static const char hex[]="0123456789abcdef";
    for(unsigned i=digits;i-- && at+1<cap;) out[at++]=hex[(v>>(4*i))&15];
    out[at]=0;return at;
}
void ndp_adapter_guid(const struct ndp_device *d,char out[39])
{
    /* "ciukios-netcfg:BB:SS.F:VVVV:DDDD:SVSV:SDSD", the identity the
     * adapter's host has named itself by since round 30. */
    char id[64];size_t at=put_text(id,0,sizeof(id),"ciukios-netcfg:");
    at=put_hex(id,at,sizeof(id),d->bus,2);at=put_text(id,at,sizeof(id),":");at=put_hex(id,at,sizeof(id),d->slot,2);
    at=put_text(id,at,sizeof(id),".");at=put_hex(id,at,sizeof(id),d->function,1);
    const uint32_t ids[4]={d->vendor,d->device,d->sub_vendor,d->sub_device};
    for(unsigned i=0;i<4;i++) { at=put_text(id,at,sizeof(id),":");at=put_hex(id,at,sizeof(id),ids[i],4); }
    netcfg_guid(id,out);
}
void ndp_component_guid(const char *package,char out[39])
{
    char id[96];size_t at=put_text(id,0,sizeof(id),"ciukios-netcfg-component:");put_text(id,at,sizeof(id),package?package:"");
    netcfg_guid(id,out);
}
void ndp_virtual_slot(const char *protocol_package,unsigned n,char guid[39],char driver_key[5])
{
    char id[112];size_t at=put_text(id,0,sizeof(id),"ciukios-netcfg-virtual:");at=put_text(id,at,sizeof(id),protocol_package?protocol_package:"");
    at=put_text(id,at,sizeof(id),":");put_hex(id,at,sizeof(id),n,2);
    netcfg_guid(id,guid);
    unsigned k=100+n;
    driver_key[0]=(char)('0'+k/1000%10);driver_key[1]=(char)('0'+k/100%10);driver_key[2]=(char)('0'+k/10%10);driver_key[3]=(char)('0'+k%10);driver_key[4]=0;
}
/* The next comma-separated name of list from *at, blanks trimmed. */
static int range_next(const char **at,const char **name,size_t *n)
{
    const char *s=*at;
    while(*s==' ' || *s=='\t' || *s==',') s++;
    if(!*s) return 0;
    const char *e=s;while(*e && *e!=',') e++;
    *at=e;
    while(e>s && (e[-1]==' ' || e[-1]=='\t')) e--;
    *name=s;*n=(size_t)(e-s);return 1;
}
static int range_same(const char *a,size_t an,const char *b,size_t bn)
{
    if(an!=bn) return 0;
    for(size_t i=0;i<an;i++) if(lower_case((unsigned char)a[i])!=lower_case((unsigned char)b[i])) return 0;
    return 1;
}
int ndp_ranges_bind(const char *lower_upper,const char *upper_lower)
{
    if(!lower_upper || !upper_lower) return 0;
    const char *a=lower_upper,*x;size_t xn;
    while(range_next(&a,&x,&xn)) {
        if(range_same(x,xn,"noupper",7) || range_same(x,xn,"nolower",7)) continue;
        const char *b=upper_lower,*y;size_t yn;
        while(range_next(&b,&y,&yn)) if(range_same(x,xn,y,yn)) return 1;
    }
    return 0;
}
int ndp_binds(const struct ndp_manifest *lower,const struct ndp_manifest *upper)
{
    char up[256],low[256];
    if(!lower || !upper || upper->tail.kind!=NDP_KIND_PROTOCOL || lower->tail.kind==NDP_KIND_PROTOCOL ||
       lower->tail.kind==NDP_KIND_BUS) return 0;
    return ndp_interface_range(lower,1,up,sizeof(up)) && ndp_interface_range(upper,0,low,sizeof(low)) && ndp_ranges_bind(up,low);
}
int ndp_manifest_local_only(const struct ndp_manifest *m)
{
    if(!m || m->effect_count) return 0;
    /* v7: co-installers run only inside the REGISTRY participant's capture. */
    if(m->version>=7 && m->helper_count) return 0;
    for(unsigned i=0;i<sizeof(m->ownership_hash);i++) if(m->ownership_hash[i]) return 0;
    return 1;
}
int ndp_verify(const struct ndp_manifest *m,const struct ndp_device *d,ndp_reader read,void *ctx)
{
    if(!d || !read || !ndp_manifest_valid(m) || memcmp(d,&m->device,sizeof(*d))) return 0;
    for(unsigned i=0;i<m->file_count;i++) {
        struct sha256_ctx hash; uint8_t block[512],digest[32]; uint32_t at=0;
        sha256_init(&hash);
        while(at<m->files[i].bytes) {
            size_t got=0,want=m->files[i].bytes-at;
            if(want>sizeof(block)) want=sizeof(block);
            if(read(ctx,m->files[i].name,at,block,want,&got) || !got || got>want) return 0;
            sha256_update(&hash,block,got); at+=(uint32_t)got;
        }
        size_t got=0;
        if(read(ctx,m->files[i].name,at,block,1,&got) || got) return 0;
        sha256_final(&hash,digest);
        if(memcmp(digest,m->files[i].hash,32)) return 0;
    }
    /* The driver's private registry key is committed with its manifest: a
     * v9 package's registry.ndp is its value region; a converted record's
     * is the file its version wrote, bound by origin.registry. */
    size_t registry_bytes=ndp_disk_registry_bytes(m),at=0;
    uint8_t block[512],expected[512];
    struct sha256_ctx registry;sha256_init(&registry);
    while(at<registry_bytes) {
        size_t got=0,want=registry_bytes-at;
        if(want>sizeof(block)) want=sizeof(block);
        if(read(ctx,"registry.ndp",(uint32_t)at,block,want,&got) || !got || got>want) return 0;
        if(m->origin.version) sha256_update(&registry,block,got);
        else if(!ndp_registry_copy(m,at,expected,got) || memcmp(block,expected,got)) return 0;
        at+=got;
    }
    size_t got=0;
    if(read(ctx,"registry.ndp",(uint32_t)at,block,1,&got) || got) return 0;
    if(m->origin.version) {
        uint8_t digest[32];sha256_final(&registry,digest);
        if(memcmp(digest,m->origin.registry,32)) return 0;
    }
    /* The ownership participant's immutable ledger is part of the installed
     * package integrity, even before its records are used for undo. */
    int owned=0;for(unsigned i=0;i<32;i++) owned|=m->ownership_hash[i];
    if(owned) {
        struct sha256_ctx hash;uint8_t digest[32];sha256_init(&hash);at=0;
        while(at<m->ownership_bytes) {
            size_t want=m->ownership_bytes-at;if(want>sizeof(block)) want=sizeof(block);got=0;
            if(read(ctx,"ownership.ndp",(uint32_t)at,block,want,&got) || !got || got>want) return 0;
            sha256_update(&hash,block,got);at+=got;
        }
        got=0;if(read(ctx,"ownership.ndp",(uint32_t)at,block,1,&got) || got) return 0;
        sha256_final(&hash,digest);if(memcmp(digest,m->ownership_hash,32)) return 0;
    }
    return 1;
}
/* ---- v9 conversion of v1-v8 files (fx-ndis round 15) ---- */
#ifndef EIO
#define EIO 5
#endif
static void put_view(struct ndp_value *out,const char key[128],const char name[64],uint32_t type,uint32_t bytes,
                     const uint8_t *data,uint8_t *pool,uint32_t *at)
{
    memcpy(out->key,key,sizeof(out->key));memcpy(out->name,name,sizeof(out->name));
    out->type=type;out->bytes=bytes;out->offset=*at;
    if(bytes) memcpy(pool+*at,data,bytes);
    *at+=ndp_pad4(bytes);
}
static uint32_t raw_word(const void *raw,size_t at) { uint32_t v;memcpy(&v,(const uint8_t *)raw+at,4);return v; }
size_t ndp_upgrade_bytes(const void *raw,size_t bytes,size_t raw_capacity)
{
    if(!raw || bytes<8 || raw_capacity<bytes) return 0;
    uint32_t version=raw_word(raw,0),size=raw_word(raw,4);
    if(!ndp_file_bytes(version,size) || ndp_file_bytes(version,size)!=bytes) return 0;
    if(version==NDP_VERSION || version==10) return bytes;
    if(version==9) return bytes+(NDP_V10_HEADER_BYTES-NDP_V9_HEADER_BYTES);
    if(raw_capacity<NDP_V7_BYTES) return 0;
    const struct ndp_manifest_v7 *r=raw;
    if(version==8) return sizeof(struct ndp_manifest)+(bytes-NDP_V7_BYTES-sizeof(struct ndp_tail));
    unsigned limit=ndp_parameter_limit(version),effects=version>1?r->effect_count:0;
    if(r->parameter_count>limit || effects>NDP_EFFECTS) return 0;
    size_t total=sizeof(struct ndp_manifest)+(size_t)r->parameter_count*sizeof(struct ndp_value)+(size_t)effects*sizeof(struct ndp_effect);
    for(unsigned i=0;i<r->parameter_count;i++) {
        const struct ndp_parameter *q=ndp_parameter_at(r,i);
        if(q->bytes>NDP_DATA) return 0;
        total+=ndp_pad4(q->bytes);
    }
    for(unsigned i=0;i<effects;i++) { if(r->effects[i].value.bytes>NDP_DATA) return 0;total+=ndp_pad4(r->effects[i].value.bytes); }
    return total<=NDP_MANIFEST_MAX?total:0;
}
int ndp_upgrade(const void *raw,size_t bytes,size_t raw_capacity,struct ndp_manifest *out,size_t capacity)
{
    size_t total=ndp_upgrade_bytes(raw,bytes,raw_capacity);
    const uint8_t *in=raw,*o=(const uint8_t *)out;
    if(!total || !out || capacity<total || (o<in+raw_capacity && in<o+capacity)) return 0;
    uint32_t version=raw_word(raw,0);
    if(version==NDP_VERSION) {
        memcpy(out,raw,bytes);
        return zero(&out->origin,sizeof(out->origin)) && ndp_manifest_valid(out);
    }
    if(version==10) {
        /* fx-ndis round 30: a v10 file is the v11 record with no setup
         * records (its tail's former reserved bytes are zero). Its own seal
         * (every byte but the seal) and zero origin are checked on the
         * file; origin then binds it. */
        const size_t seal_at=offsetof(struct ndp_manifest,seal);
        struct sha256_ctx ctx;uint8_t hash[32];
        memcpy(out,raw,bytes);
        if(!zero(&out->origin,sizeof(out->origin)) || out->tail.setup_count || out->tail.setup_pool) return 0;
        sha256_init(&ctx);sha256_update(&ctx,in,seal_at);sha256_update(&ctx,in+seal_at+32,bytes-seal_at-32);sha256_final(&ctx,hash);
        if(memcmp(hash,in+seal_at,32)) return 0;
        out->version=NDP_VERSION;
        struct ndp_origin *origin=&out->origin;
        origin->version=10;origin->manifest_bytes=(uint32_t)bytes;memcpy(origin->seal,in+seal_at,32);
        origin->registry_bytes=(uint32_t)ndp_registry_bytes(out);
        if(!origin->registry_bytes && out->parameter_count) return 0;
        sha256_init(&ctx);sha256_update(&ctx,NDP_TAIL(out),origin->registry_bytes);sha256_final(&ctx,origin->registry);
        ndp_seal(out);
        return ndp_manifest_valid(out);
    }
    if(version==9) {
        /* fx-ndis round 27 (lead decision 5): a v9 file is the v10 record
         * without the class fields. Its own seal (v9: every byte but the
         * seal) and zero origin are checked on the file; origin then binds
         * it, and the class is the one its kind implies (Net for a
         * miniport or child package; none recorded for a bus package). */
        const size_t prefix=NDP_V9_PREFIX_BYTES,seal_at=offsetof(struct ndp_manifest,seal);
        struct ndp_origin file_origin;struct sha256_ctx ctx;uint8_t hash[32];
        memcpy(&file_origin,in+prefix,sizeof(file_origin));
        if(!zero(&file_origin,sizeof(file_origin))) return 0;
        sha256_init(&ctx);sha256_update(&ctx,in,seal_at);sha256_update(&ctx,in+seal_at+32,bytes-seal_at-32);sha256_final(&ctx,hash);
        if(memcmp(hash,in+seal_at,32)) return 0;
        memset(out,0,total);
        memcpy(out,in,prefix);
        out->version=NDP_VERSION;out->size=(uint32_t)total;
        memcpy(&out->tail,in+prefix+sizeof(file_origin),sizeof(out->tail));
        memcpy(NDP_TAIL_MUT(out),in+NDP_V9_HEADER_BYTES,bytes-NDP_V9_HEADER_BYTES);
        if(out->tail.kind!=NDP_KIND_BUS) {
            memcpy(out->class_name,NDP_NET_CLASS,sizeof(NDP_NET_CLASS));
            memcpy(out->class_guid,NDP_NET_CLASS_GUID,sizeof(NDP_NET_CLASS_GUID));
        }
        struct ndp_origin *origin=&out->origin;
        origin->version=9;origin->manifest_bytes=(uint32_t)bytes;memcpy(origin->seal,in+seal_at,32);
        origin->registry_bytes=(uint32_t)ndp_registry_bytes(out);
        if(!origin->registry_bytes && out->parameter_count) return 0;
        sha256_init(&ctx);sha256_update(&ctx,NDP_TAIL(out),origin->registry_bytes);sha256_final(&ctx,origin->registry);
        ndp_seal(out);
        return ndp_manifest_valid(out);
    }
    const struct ndp_manifest_v7 *r=raw;uint8_t hash[32];
    /* The v1-v8 reader's rules on the file itself: its zero extension,
     * its seal, zero data in private keys (v1-v7), zero arrays (v8). */
    if(bytes<NDP_V7_BYTES && !zero(in+bytes,NDP_V7_BYTES-bytes)) return 0;
    legacy_hash(in,bytes,hash);
    if(memcmp(hash,r->seal,32)) return 0;
    memset(out,0,total);
    out->version=NDP_VERSION;out->size=(uint32_t)total;out->enabled=r->enabled;out->file_count=r->file_count;
    out->parameter_count=r->parameter_count;out->binary=r->binary;out->device=r->device;
#define COPY(f) memcpy(out->f,r->f,sizeof(out->f))
    COPY(package);COPY(inf);COPY(models);COPY(install);COPY(services);COPY(service);COPY(hardware_id);COPY(name);
    COPY(provider);COPY(driver_version);COPY(reason);COPY(files);COPY(ownership_hash);
    COPY(destinations);COPY(deletes);COPY(service_deletes);COPY(destination_names);COPY(helpers);COPY(capture_seal);
#undef COPY
    out->effect_count=version>1?r->effect_count:0;out->language=r->language;
    /* Round 27: every v1-v8 package was a Net-class miniport's. */
    memcpy(out->class_name,NDP_NET_CLASS,sizeof(NDP_NET_CLASS));memcpy(out->class_guid,NDP_NET_CLASS_GUID,sizeof(NDP_NET_CLASS_GUID));
    out->delete_count=r->delete_count;out->service_delete_count=r->service_delete_count;out->helper_count=r->helper_count;
    if(!zero(out->ownership_hash,32)) out->ownership_bytes=NDP_REG_LEDGER_V2_BYTES;
    struct ndp_origin *origin=&out->origin;
    origin->version=version;origin->manifest_bytes=(uint32_t)bytes;memcpy(origin->seal,r->seal,32);
    struct sha256_ctx registry;sha256_init(&registry);
    if(version==8) {
        if(!zero(r->parameters,sizeof(r->parameters)) || !zero(r->effects,sizeof(r->effects)) ||
           !zero(r->extra_parameters,sizeof(r->extra_parameters))) return 0;
        memcpy(&out->tail,in+NDP_V7_BYTES,sizeof(out->tail));
        memcpy(NDP_TAIL_MUT(out),in+NDP_V7_BYTES+sizeof(struct ndp_tail),total-sizeof(struct ndp_manifest));
        origin->registry_bytes=(uint32_t)((size_t)out->parameter_count*sizeof(struct ndp_value)+out->tail.value_pool);
        if(origin->registry_bytes>total-sizeof(struct ndp_manifest)) return 0;
        sha256_update(&registry,NDP_TAIL(out),origin->registry_bytes);
    } else {
        struct ndp_value *values=(struct ndp_value *)NDP_TAIL_MUT(out);
        uint8_t *pool=(uint8_t *)(values+out->parameter_count);uint32_t at=0;
        for(unsigned i=0;i<out->parameter_count;i++) {
            const struct ndp_parameter *q=ndp_parameter_at(r,i);
            if(q->type==NDP_PRIVATE_KEY && !zero(q->data,NDP_DATA)) return 0;
            put_view(&values[i],q->key,q->name,q->type,q->bytes,q->data,pool,&at);
            sha256_update(&registry,q,sizeof(*q));
        }
        out->tail.value_pool=at;
        struct ndp_effect *effects=(struct ndp_effect *)(pool+at);
        uint8_t *effect_pool=(uint8_t *)(effects+out->effect_count);at=0;
        for(unsigned i=0;i<out->effect_count;i++) {
            const struct ndp_reg_effect *x=&r->effects[i];struct ndp_effect *y=&effects[i];
            y->root=x->root;y->operation=x->operation;y->flags=x->flags;y->line=x->line;
            memcpy(y->inf,x->inf,sizeof(y->inf));memcpy(y->section,x->section,sizeof(y->section));
            put_view(&y->value,x->value.key,x->value.name,x->value.type,x->value.bytes,x->value.data,effect_pool,&at);
        }
        out->tail.effect_pool=at;
        origin->registry_bytes=(uint32_t)((size_t)out->parameter_count*sizeof(struct ndp_parameter));
        /* v7 helpers are registered by the CoInstallers section. */
        if(version==7) {
            if(out->helper_count>NDP_HELPERS) return 0;
            for(unsigned i=0;i<out->helper_count;i++) out->tail.helper_phases|=NDP_HELPER_REGISTERED<<(2*i);
        }
    }
    sha256_final(&registry,origin->registry);
    ndp_seal(out);
    return ndp_manifest_valid(out);
}
static int read_exact(ndp_reader read,void *ctx,const char *name,size_t at,void *out,size_t bytes)
{
    size_t done=0;
    while(done<bytes) {
        size_t got=0;
        if(read(ctx,name,(uint32_t)(at+done),(uint8_t *)out+done,bytes-done,&got)) return -EIO;
        if(!got || got>bytes-done) return -EINVAL;
        done+=got;
    }
    return 0;
}
int ndp_load(const char *name,ndp_reader read,void *ctx,const struct ndp_allocator *a,struct ndp_manifest **out)
{
    if(!out) return -EINVAL;
    *out=NULL;
    if(!name || !read || !a || !a->alloc || !a->release) return -EINVAL;
    uint32_t head[2];
    int e=read_exact(read,ctx,name,0,head,sizeof(head));
    if(e) return e;
    size_t bytes=ndp_file_bytes(head[0],head[1]);
    if(!bytes) return -EINVAL;
    size_t cap=head[0]>=9||bytes>=NDP_V7_BYTES?bytes:NDP_V7_BYTES;
    uint8_t *raw=a->alloc(a->ctx,cap);
    if(!raw) return -ENOMEM;
    memset(raw,0,cap);
    e=read_exact(read,ctx,name,0,raw,bytes);
    uint8_t extra;size_t got=0;
    if(!e && (read(ctx,name,(uint32_t)bytes,&extra,1,&got) || got)) e=-EINVAL;
    if(!e && (raw_word(raw,0)!=head[0] || raw_word(raw,4)!=head[1])) e=-EINVAL;
    if(!e && head[0]==NDP_VERSION) {
        struct ndp_manifest *m=(struct ndp_manifest *)raw;
        if(zero(&m->origin,sizeof(m->origin)) && ndp_manifest_valid(m)) { *out=m;return 0; }
        e=-EINVAL;
    }
    struct ndp_manifest *m=NULL;size_t total=0;
    if(!e) { total=ndp_upgrade_bytes(raw,bytes,cap);if(!total) e=-EINVAL; }
    if(!e && !(m=a->alloc(a->ctx,total))) e=-ENOMEM;
    if(!e && !ndp_upgrade(raw,bytes,cap,m,total)) e=-EINVAL;
    a->release(a->ctx,raw,cap);
    if(e) { if(m) a->release(a->ctx,m,total);return e; }
    *out=m;return 0;
}
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
#include <stdlib.h>
#include <errno.h>
/* ---- v8 builder (fx-ndis round 14) ---- */
static size_t build_bytes(const struct ndp_build *b)
{
    size_t total=sizeof(struct ndp_manifest);
    total+=(size_t)b->count*sizeof(struct ndp_value)+(size_t)b->effect_count*sizeof(struct ndp_effect);
    for(unsigned i=0;i<b->count;i++) total+=ndp_pad4(b->values[i].bytes);
    for(unsigned i=0;i<b->effect_count;i++) total+=ndp_pad4(b->effects[i].value.bytes);
    total+=(size_t)b->setup_count*sizeof(struct ndp_setup);
    for(unsigned i=0;i<b->setup_count;i++) total+=ndp_pad4(b->setups[i].record.bytes);
    return total;
}
static int entry_set(struct ndp_entry *e,const char *key,const char *name,uint32_t type,const uint8_t *data,uint32_t bytes)
{
    if(!key || !name || strlen(key)>=sizeof(e->key) || strlen(name)>=sizeof(e->name) || bytes>NDP_VALUE_MAX || (bytes && !data))
        return bytes>NDP_VALUE_MAX?-E2BIG:-EINVAL;
    uint8_t *copy=NULL;
    if(bytes) { copy=malloc(bytes);if(!copy) return -ENOMEM;memcpy(copy,data,bytes); }
    char k[128],n[64];strcpy(k,key);strcpy(n,name);   /* key/name may alias e */
    free(e->data);memset(e,0,sizeof(*e));
    strcpy(e->key,k);strcpy(e->name,n);e->type=type;e->bytes=bytes;e->data=copy;
    return 0;
}
int ndp_build_put(struct ndp_build *b,unsigned index,const char *key,const char *name,uint32_t type,const uint8_t *data,uint32_t bytes)
{
    if(!b || index>b->count) return -EINVAL;
    if(index==b->count) {
        if(b->count==b->cap) {
            unsigned cap=b->cap?b->cap*2:64;
            if(cap>(1u<<20)) return -E2BIG;
            struct ndp_entry *grown=realloc(b->values,cap*sizeof(*grown));if(!grown) return -ENOMEM;
            b->values=grown;b->cap=cap;
        }
        memset(&b->values[b->count],0,sizeof(b->values[0]));
        int e=entry_set(&b->values[b->count],key,name,type,data,bytes);if(e) return e;
        b->count++;
        if(build_bytes(b)>NDP_MANIFEST_MAX) { ndp_build_erase(b,b->count-1);return -E2BIG; }
        return 0;
    }
    uint32_t old=b->values[index].bytes;
    if(build_bytes(b)-ndp_pad4(old)+ndp_pad4(bytes)>NDP_MANIFEST_MAX) return -E2BIG;
    return entry_set(&b->values[index],key,name,type,data,bytes);
}
void ndp_build_erase(struct ndp_build *b,unsigned index)
{
    if(!b || index>=b->count) return;
    free(b->values[index].data);
    memmove(&b->values[index],&b->values[index+1],(b->count-index-1)*sizeof(b->values[0]));
    b->count--;memset(&b->values[b->count],0,sizeof(b->values[0]));
}
int ndp_build_effect(struct ndp_build *b,const struct ndp_effect_view *v)
{
    if(!b || !v || !v->inf || !v->section || strlen(v->inf)>=64 || strlen(v->section)>=96) return -EINVAL;
    if(b->effect_count==b->effect_cap) {
        unsigned cap=b->effect_cap?b->effect_cap*2:32;
        if(cap>(1u<<20)) return -E2BIG;
        struct ndp_entry_effect *grown=realloc(b->effects,cap*sizeof(*grown));if(!grown) return -ENOMEM;
        b->effects=grown;b->effect_cap=cap;
    }
    struct ndp_entry_effect *e=&b->effects[b->effect_count];memset(e,0,sizeof(*e));
    e->root=v->root;e->operation=v->operation;e->flags=v->flags;e->line=v->line;
    strcpy(e->inf,v->inf);strcpy(e->section,v->section);
    int r=entry_set(&e->value,v->value.key,v->value.name,v->value.type,v->value.data,v->value.bytes);if(r) return r;
    b->effect_count++;
    if(build_bytes(b)>NDP_MANIFEST_MAX) { b->effect_count--;free(e->value.data);memset(e,0,sizeof(*e));return -E2BIG; }
    return 0;
}
int ndp_build_setup(struct ndp_build *b,const struct ndp_setup_view *v)
{
    unsigned want=v?NDP_SETUP_FIELDS(v->kind):0;
    if(!b || !want || !v->inf || !v->section || !v->subdir || !v->name || strlen(v->inf)>=64 || strlen(v->section)>=96 ||
       strlen(v->subdir)>=64 || strlen(v->name)>=64) return -EINVAL;
    size_t bytes=0;
    for(unsigned f=0;f<want;f++) {
        if(!v->field[f]) return -EINVAL;
        size_t n=strlen(v->field[f]);
        if(n>=NDP_SETUP_FIELD_MAX) return -E2BIG;
        bytes+=n+1;
    }
    if(b->setup_count==b->setup_cap) {
        unsigned cap=b->setup_cap?b->setup_cap*2:16;
        if(cap>(1u<<20)) return -E2BIG;
        struct ndp_entry_setup *grown=realloc(b->setups,cap*sizeof(*grown));if(!grown) return -ENOMEM;
        b->setups=grown;b->setup_cap=cap;
    }
    struct ndp_entry_setup *e=&b->setups[b->setup_count];memset(e,0,sizeof(*e));
    e->data=malloc(bytes);if(!e->data) return -ENOMEM;
    size_t at=0;
    for(unsigned f=0;f<want;f++) { size_t n=strlen(v->field[f])+1;memcpy(e->data+at,v->field[f],n);at+=n; }
    e->record.kind=v->kind;e->record.flags=v->flags;e->record.dirid=v->dirid;e->record.line=v->line;e->record.bytes=(uint32_t)bytes;
    strcpy(e->record.inf,v->inf);strcpy(e->record.section,v->section);strcpy(e->record.subdir,v->subdir);strcpy(e->record.name,v->name);
    b->setup_count++;
    if(build_bytes(b)>NDP_MANIFEST_MAX) { b->setup_count--;free(e->data);memset(e,0,sizeof(*e));return -E2BIG; }
    return 0;
}
void ndp_build_free(struct ndp_build *b)
{
    if(!b) return;
    for(unsigned i=0;i<b->count;i++) free(b->values[i].data);
    for(unsigned i=0;i<b->effect_count;i++) free(b->effects[i].value.data);
    for(unsigned i=0;i<b->setup_count;i++) free(b->setups[i].data);
    free(b->values);free(b->effects);free(b->setups);memset(b,0,sizeof(*b));
}
int ndp_build_load(struct ndp_build *b,const struct ndp_manifest *m)
{
    if(!b || !m) return -EINVAL;
    ndp_build_free(b);
    for(unsigned i=0;i<m->parameter_count;i++) {
        struct ndp_value_view v;int e;
        if(!ndp_value_at(m,i,&v)) { ndp_build_free(b);return -EILSEQ; }
        if((e=ndp_build_put(b,b->count,v.key,v.name,v.type,v.data,v.bytes))) { ndp_build_free(b);return e; }
    }
    for(unsigned i=0;i<m->effect_count;i++) {
        struct ndp_effect_view v;int e;
        if(!ndp_effect_at(m,i,&v)) { ndp_build_free(b);return -EILSEQ; }
        if((e=ndp_build_effect(b,&v))) { ndp_build_free(b);return e; }
    }
    for(unsigned i=0;i<ndp_setup_count(m);i++) {
        struct ndp_setup_view v;int e;
        if(!ndp_setup_at(m,i,&v)) { ndp_build_free(b);return -EILSEQ; }
        if((e=ndp_build_setup(b,&v))) { ndp_build_free(b);return e; }
    }
    b->helper_phases=0;
    for(unsigned i=0;i<m->helper_count && i<NDP_HELPERS;i++) b->helper_phases|=ndp_helper_phases(m,i)<<(2*i);
    return 0;
}
static void put_value(struct ndp_value *out,const struct ndp_entry *e,uint8_t *pool,uint32_t *at)
{
    memcpy(out->key,e->key,sizeof(out->key));memcpy(out->name,e->name,sizeof(out->name));
    out->type=e->type;out->bytes=e->bytes;out->offset=*at;
    if(e->bytes) memcpy(pool+*at,e->data,e->bytes);
    *at+=ndp_pad4(e->bytes);
}
size_t ndp_build_bytes(const struct ndp_build *b) { return b?build_bytes(b):0; }
int ndp_build_finish_into(const struct ndp_build *b,struct ndp_manifest *m,size_t capacity)
{
    if(!b || !m) return -EINVAL;
    size_t total=build_bytes(b);
    if(total>NDP_MANIFEST_MAX || total>capacity) return -E2BIG;
    memset(NDP_TAIL_MUT(m),0,total-sizeof(*m));
    memset(&m->origin,0,sizeof(m->origin));memset(&m->tail,0,sizeof(m->tail));
    m->version=NDP_VERSION;m->size=(uint32_t)total;m->parameter_count=b->count;m->effect_count=b->effect_count;
    struct ndp_tail *t=&m->tail;
    struct ndp_value *values=(struct ndp_value *)NDP_TAIL_MUT(m);
    uint8_t *pool=(uint8_t *)(values+b->count);uint32_t at=0;
    for(unsigned i=0;i<b->count;i++) put_value(&values[i],&b->values[i],pool,&at);
    t->value_pool=at;
    struct ndp_effect *effects=(struct ndp_effect *)(pool+at);
    uint8_t *effect_pool=(uint8_t *)(effects+b->effect_count);at=0;
    for(unsigned i=0;i<b->effect_count;i++) {
        const struct ndp_entry_effect *e=&b->effects[i];struct ndp_effect *r=&effects[i];
        r->root=e->root;r->operation=e->operation;r->flags=e->flags;r->line=e->line;
        memcpy(r->inf,e->inf,sizeof(r->inf));memcpy(r->section,e->section,sizeof(r->section));
        put_value(&r->value,&e->value,effect_pool,&at);
    }
    t->effect_pool=at;t->helper_phases=b->helper_phases;
    struct ndp_setup *setups=(struct ndp_setup *)(effect_pool+at);
    uint8_t *setup_pool=(uint8_t *)(setups+b->setup_count);at=0;
    for(unsigned i=0;i<b->setup_count;i++) {
        setups[i]=b->setups[i].record;setups[i].offset=at;
        memcpy(setup_pool+at,b->setups[i].data,b->setups[i].record.bytes);at+=ndp_pad4(b->setups[i].record.bytes);
    }
    t->setup_count=b->setup_count;t->setup_pool=at;
    return 0;
}
int ndp_build_finish(const struct ndp_build *b,const struct ndp_manifest *header,struct ndp_manifest **out)
{
    if(!b || !header || !out) return -EINVAL;
    *out=NULL;
    size_t total=build_bytes(b);
    if(total>NDP_MANIFEST_MAX) return -E2BIG;
    struct ndp_manifest *m=calloc(1,total);if(!m) return -ENOMEM;
    memcpy(m,header,sizeof(*m));
    int e=ndp_build_finish_into(b,m,total);
    if(e) { free(m);return e; }
    *out=m;return 0;
}
struct ndp_manifest *ndp_manifest_clone(const struct ndp_manifest *m)
{
    size_t bytes=m?ndp_manifest_bytes(m->version,m->size):0;
    if(!bytes) return NULL;
    struct ndp_manifest *copy=malloc(bytes);
    if(copy) memcpy(copy,m,bytes);
    return copy;
}
static void *heap_alloc(void *ctx,size_t bytes) { (void)ctx;return calloc(1,bytes); }
static void heap_release(void *ctx,void *p,size_t bytes) { (void)ctx;(void)bytes;free(p); }
struct ndp_manifest *ndp_load_malloc(const char *name,ndp_reader read,void *ctx,int *error)
{
    static const struct ndp_allocator heap={0,heap_alloc,heap_release};
    struct ndp_manifest *m=NULL;int e=ndp_load(name,read,ctx,&heap,&m);
    if(error) *error=e;
    return m;
}
#endif
