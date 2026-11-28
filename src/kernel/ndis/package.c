/* SPDX-License-Identifier: GPL-2.0-only */
#include "package.h"
#include "reg_effects.h"
#include "../../../sdk/private/registry_names.h"
#include "../../../sdk/private/ndis_names.h"
#include "../include/ciuki/sha256.h"
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
#include <string.h>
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
const char *ndp_destination_name(const struct ndp_manifest *m,unsigned i)
{
    if(!m || i>=m->file_count || i>=NDP_FILES) return NULL;
    return m->version>=6 && m->destination_names[i][0]?m->destination_names[i]:m->files[i].name;
}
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
size_t ndp_manifest_bytes(uint32_t version,uint32_t size)
{
    if(version==1 && size==NDP_V1_BYTES) return NDP_V1_BYTES;
    if(version==2 && size==NDP_V2_BYTES) return NDP_V2_BYTES;
    if(version==3 && size==NDP_V3_BYTES) return NDP_V3_BYTES;
    if(version==4 && size==NDP_V4_BYTES) return NDP_V4_BYTES;
    if(version==5 && size==NDP_V5_BYTES) return NDP_V5_BYTES;
    if(version==6 && size==NDP_V6_BYTES) return NDP_V6_BYTES;
    return version==NDP_VERSION && size==sizeof(struct ndp_manifest)?size:0;
}
int ndp_registry_copy(const struct ndp_manifest *m,size_t offset,void *out,size_t bytes)
{
    if(!m || !ndp_parameter_limit(m->version) || m->parameter_count>ndp_parameter_limit(m->version) || (!out && bytes)) return 0;
    size_t total=m->parameter_count*sizeof(struct ndp_parameter);
    if(offset>total || bytes>total-offset) return 0;
    uint8_t *dest=out;
    while(bytes) {
        size_t inside=offset%sizeof(struct ndp_parameter),n=sizeof(struct ndp_parameter)-inside;
        if(n>bytes) n=bytes;
        memcpy(dest,(const uint8_t *)ndp_parameter_at(m,(unsigned)(offset/sizeof(struct ndp_parameter)))+inside,n);
        dest+=n;offset+=n;bytes-=n;
    }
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
int ndp_effect_valid(const struct ndp_reg_effect *e)
{
    if(!e || e->root<NDP_HKLM || e->root>NDP_HKCR ||
       e->operation<NDP_REG_SET || e->operation>NDP_REG_BITS ||
       (e->flags&~(e->operation==NDP_REG_BITS?NDP_REG_SETBITS:NDP_REG_NOCLOBBER|NDP_REG_APPEND|NDP_REG_OVERWRITE)) ||
       (e->flags&(NDP_REG_NOCLOBBER|NDP_REG_OVERWRITE))==(NDP_REG_NOCLOBBER|NDP_REG_OVERWRITE) ||
       !terminated(e->value.key,sizeof(e->value.key)) || (e->value.key[0] && !ndp_registry_path(e->value.key)) ||
       !terminated(e->value.name,sizeof(e->value.name)) ||
       !terminated(e->inf,sizeof(e->inf)) || !ndp_component(e->inf) ||
       !terminated(e->section,sizeof(e->section)) || !e->section[0] || !e->line) return 0;
    if(!ciuki_reg_ansi_name(e->value.name,sizeof(e->value.name))) return 0;
    if(e->operation==NDP_REG_BITS)
        return e->value.type==NDP_BINARY && e->value.bytes==2;
    if(e->operation==NDP_REG_REMOVE_STRING)
        return !e->flags && e->value.type==NDP_STRING && ndp_data_valid(NDP_STRING,e->value.data,e->value.bytes) &&
               strlen((const char *)e->value.data)+1==e->value.bytes;
    if(e->operation!=NDP_REG_SET)
        return !e->flags && !e->value.type && !e->value.bytes &&
               (e->operation==NDP_REG_DELETE || !e->value.name[0]);
    const struct ndp_parameter *p=&e->value;
    if((e->flags&NDP_REG_APPEND) && p->type!=NDP_MULTI_STRING) return 0;
    return ndp_data_valid(p->type,p->data,p->bytes);
}
int ndp_multi_append(const uint8_t *base,uint32_t base_bytes,const uint8_t *value,uint32_t value_bytes,
                     uint8_t out[NDP_DATA],uint32_t *bytes)
{
    if(!base || !value || !out || !bytes || !ndp_data_valid(NDP_MULTI_STRING,base,base_bytes) ||
       !ndp_data_valid(NDP_MULTI_STRING,value,value_bytes)) return 0;
    uint8_t work[NDP_DATA]={0};memcpy(work,base,base_bytes);
    size_t end=base[0]?base_bytes-1:0;
    for(size_t at=0;value[at];) {
        size_t n=strlen((const char *)value+at)+1;int found=0;
        for(size_t i=0;i<end;i+=strlen((const char *)work+i)+1)
            if(ciuki_ndis_ansi_compare((const char *)work+i,(const char *)value+at,0)) { found=1;break; }
        if(!found) {
            if(n+1>NDP_DATA-end) return 0;
            memcpy(work+end,value+at,n);end+=n;work[end]=0;
        }
        at+=n;
    }
    *bytes=(uint32_t)(end?end+1:2);memcpy(out,work,NDP_DATA);return 1;
}
int ndp_multi_remove(const uint8_t *base,uint32_t base_bytes,const char *remove,uint8_t out[NDP_DATA],uint32_t *bytes)
{
    if(!base || !remove || !out || !bytes || !ndp_data_valid(NDP_MULTI_STRING,base,base_bytes)) return 0;
    uint8_t work[NDP_DATA]={0};size_t end=0;
    for(size_t at=0;base[at];) {
        size_t n=strlen((const char *)base+at)+1;
        if(!ciuki_ndis_ansi_compare((const char *)base+at,remove,0)) { memcpy(work+end,base+at,n);end+=n; }
        at+=n;
    }
    *bytes=(uint32_t)(end?end+1:2);memcpy(out,work,NDP_DATA);return 1;
}
static int zero(const void *p,size_t n) { const uint8_t *b=p;for(size_t i=0;i<n;i++) if(b[i]) return 0;return 1; }
static int optional_relative(const char *s,size_t n) { return terminated(s,n) && (!*s || ndp_relative(s)); }
/* v6 accepts Windows long names below the DIRID root (round 12); the exact
 * v5 reader keeps the strict v5 rule its records were written under. */
static int destination_relative(const struct ndp_manifest *m,const char *s,size_t n)
{ return m->version>=6?terminated(s,n) && (!*s || ndp_long_relative(s)):optional_relative(s,n); }
static int destination_leaf(const struct ndp_manifest *m,const char *s,size_t n)
{ return terminated(s,n) && (m->version>=6?ndp_long_name(s):ndp_component(s)); }
/* Target identity of a destination: DIRID, subdirectory and name, compared
 * case-insensitively with either separator (the FAT namespace folds case). */
static int same_target(uint32_t da,const char *sa,const char *na,uint32_t db,const char *sb,const char *nb)
{
    if(da!=db || !same_id(na,nb)) return 0;
    for(;;) {
        unsigned x=lower((unsigned char)*sa),y=lower((unsigned char)*sb);
        if(x=='/') x='\\';
        if(y=='/') y='\\';
        if(x!=y) return 0;
        if(!x) return 1;
        sa++;sb++;
    }
}
/* v5 file effects (package.h): each declared destination maps, its flags are
 * a documented combination, no two copies name one target, and every unused
 * entry is zero. NODECOMP is not represented: staging always decodes. */
static int file_effects_valid(const struct ndp_manifest *m)
{
    if(m->version<5) return 1;
    if(m->delete_count>NDP_DELETES || m->service_delete_count>NDP_SERVICE_DELETES) return 0;
    for(unsigned i=0;i<NDP_FILES;i++) {
        const struct ndp_destination *d=&m->destinations[i];
        if(i>=m->file_count) { if(!zero(d,sizeof(*d))) return 0;continue; }
        if(!destination_relative(m,d->subdir,sizeof(d->subdir))) return 0;
        /* v6: a long destination name only for a destination, never spelling
         * the store name itself (that is the empty form). */
        const char *long_name=m->version>=6?m->destination_names[i]:"";
        if(m->version>=6 && long_name[0] && (!d->dirid || !destination_leaf(m,long_name,64) || same_id(long_name,m->files[i].name))) return 0;
        if(!d->dirid) { if(d->flags || d->subdir[0]) return 0;continue; }
        if(m->version>=6 && !ndp_long_name(ndp_destination_name(m,i))) return 0; /* CON.dat: a device to Windows */
        if(!ndp_dirid_known(d->dirid) || (d->flags&~NDP_COPYFLG_KNOWN) || (d->flags&NDP_COPYFLG_NODECOMP) ||
           ((d->flags&NDP_COPYFLG_NO_OVERWRITE) && d->flags!=NDP_COPYFLG_NO_OVERWRITE)) return 0;
        for(unsigned j=0;j<i;j++)
            if(m->destinations[j].dirid && same_target(d->dirid,d->subdir,ndp_destination_name(m,i),
                    m->destinations[j].dirid,m->destinations[j].subdir,ndp_destination_name(m,j))) return 0;
    }
    for(unsigned i=m->file_count;m->version>=6 && i<NDP_FILES;i++)
        if(!zero(m->destination_names[i],sizeof(m->destination_names[i]))) return 0;
    for(unsigned i=0;i<NDP_DELETES;i++) {
        const struct ndp_delete *d=&m->deletes[i];
        if(i>=m->delete_count) { if(!zero(d,sizeof(*d))) return 0;continue; }
        if(!ndp_dirid_known(d->dirid) || (d->flags&~NDP_DELFLG_KNOWN) || !destination_relative(m,d->subdir,sizeof(d->subdir)) ||
           !destination_leaf(m,d->name,sizeof(d->name))) return 0;
        for(unsigned j=0;j<i;j++)
            if(same_target(d->dirid,d->subdir,d->name,m->deletes[j].dirid,m->deletes[j].subdir,m->deletes[j].name)) return 0;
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
    if(m->version<7) return 1;
    if(m->helper_count>NDP_HELPERS) return 0;
    for(unsigned i=0;i<NDP_HELPERS;i++) {
        const struct ndp_helper *h=&m->helpers[i];
        if(i>=m->helper_count) { if(!zero(h,sizeof(*h))) return 0;continue; }
        if(h->file>=m->file_count || h->file==m->binary || m->destinations[h->file].dirid!=11 ||
           m->destinations[h->file].subdir[0] ||
           !terminated(h->entry,sizeof(h->entry)) || !ndp_helper_entry(h->entry)) return 0;
        for(unsigned j=0;j<i;j++)
            if(m->helpers[j].file==h->file && same_id(m->helpers[j].entry,h->entry)) return 0;
    }
    return m->helper_count || zero(m->capture_seal,sizeof(m->capture_seal));
}
int ndp_manifest_file_effects(const struct ndp_manifest *m)
{
    if(!m || m->version<5) return 0;
    if(m->delete_count || m->service_delete_count) return 1;
    for(unsigned i=0;i<m->file_count && i<NDP_FILES;i++) if(m->destinations[i].dirid) return 1;
    return 0;
}
static void manifest_hash(const struct ndp_manifest *m,uint8_t hash[32])
{
    struct sha256_ctx ctx;sha256_init(&ctx);
    sha256_update(&ctx,m,offsetof(struct ndp_manifest,seal));
    size_t bytes=ndp_manifest_bytes(m->version,m->size);
    if(bytes>NDP_V1_BYTES)
        sha256_update(&ctx,(const uint8_t *)m+NDP_V1_BYTES,bytes-NDP_V1_BYTES);
    sha256_final(&ctx,hash);
}
void ndp_seal(struct ndp_manifest *m) { manifest_hash(m,m->seal); }
int ndp_manifest_valid(const struct ndp_manifest *m)
{
    uint8_t hash[32];
    if (!m || !ndp_manifest_bytes(m->version,m->size) || m->enabled>1 ||
        !m->file_count || m->file_count>NDP_FILES || m->parameter_count>ndp_parameter_limit(m->version) || m->binary>=m->file_count) return 0;
    if(m->effect_count>NDP_EFFECTS || (m->version==1 && m->effect_count)) return 0;
    if(m->version>=4 && !ciuki_ansi_locale_page(m->language)) return 0;
    const uint8_t *extension=(const uint8_t *)m+m->size;
    for(size_t i=0;i<sizeof(*m)-m->size;i++) if(extension[i]) return 0;
    for(unsigned i=0;i<m->effect_count;i++)
        if(!ndp_effect_valid(&m->effects[i]) ||
           (m->version<4 && (m->effects[i].operation==NDP_REG_BITS || !ndp_legacy_type(m->effects[i].value.type)))) return 0;
#define CHECK(f) if(!terminated(m->f,sizeof(m->f))) return 0
    CHECK(package); CHECK(inf); CHECK(models); CHECK(install); CHECK(services); CHECK(service);
    CHECK(hardware_id); CHECK(name); CHECK(provider); CHECK(driver_version); CHECK(reason);
#undef CHECK
    if(!ndp_component(m->package) || !ndp_component(m->service) || !ndp_component(m->inf) ||
       m->device.bus>255 || m->device.slot>31 || m->device.function>7 || m->device.vendor>65535 ||
       m->device.device>65535 || m->device.sub_vendor>65535 || m->device.sub_device>65535 || m->device.revision>255) return 0;
    for(unsigned i=0;i<m->file_count;i++) {
        if(!terminated(m->files[i].name,64) || !ndp_component(m->files[i].name) ||
           !m->files[i].bytes || m->files[i].bytes>4u*1024*1024) return 0;
        for(unsigned j=0;j<i;j++) {
            const char *a=m->files[i].name,*b=m->files[j].name;
            if(same_id(a,b)) return 0;
        }
    }
    if(!file_effects_valid(m) || !helpers_valid(m)) return 0;
    for(unsigned i=0;i<m->parameter_count;i++) {
        const struct ndp_parameter *p=ndp_parameter_at(m,i);
        if(!terminated(p->key,sizeof(p->key)) || !terminated(p->name,sizeof(p->name))) return 0;
        if(p->type==NDP_PRIVATE_KEY) {
            /* v7 (round 13): device/, the device instance key a
             * co-installer writes (SetupDiOpenDevRegKey DIREG_DEV). */
            const char *path=!strncmp(p->key,"adapter/",8)?p->key+8:
                             !strncmp(p->key,"service/",8)?p->key+8:
                             !strncmp(p->key,"eventlog/",9)?p->key+9:
                             m->version>=7 && !strncmp(p->key,"device/",7)?p->key+7:NULL;
            if(!path || !ndp_registry_path(path)) return 0;
            if(m->version==1 || !*path || p->name[0] || p->bytes) return 0;
            for(unsigned j=0;j<sizeof(p->data);j++) if(p->data[j]) return 0;
        } else if((m->version<4 && !ndp_legacy_type(p->type)) ||
                  (m->version==1 && (p->type==NDP_NONE || p->type==NDP_EXPAND_STRING)) ||
                  !ndp_data_valid(p->type,p->data,p->bytes)) return 0;
        for(unsigned j=0;j<i;j++) {
            const struct ndp_parameter *before=ndp_parameter_at(m,j);
            if(ciuki_ndis_ansi_compare(p->key,before->key,0) && ciuki_ndis_ansi_compare(p->name,before->name,0) &&
               (p->type==NDP_PRIVATE_KEY)==(before->type==NDP_PRIVATE_KEY)) return 0;
        }
    }
    manifest_hash(m,hash);
    return !memcmp(hash,m->seal,32);
}
int ndp_read_manifest(struct ndp_manifest *m,const char *name,ndp_reader read,void *ctx)
{
    if(!m || !name || !read) return 0;
    memset(m,0,sizeof(*m));size_t at=0,bytes=8;
    while(at<bytes) {
        size_t got=0;
        if(read(ctx,name,(uint32_t)at,(uint8_t *)m+at,bytes-at,&got) || !got || got>bytes-at) return 0;
        at+=got;
        if(at==8) { bytes=ndp_manifest_bytes(m->version,m->size);if(!bytes) return 0; }
    }
    uint8_t extra;size_t got=0;
    return !read(ctx,name,(uint32_t)bytes,&extra,1,&got) && !got && ndp_manifest_valid(m);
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
    /* The driver's private registry key is committed with its manifest. */
    size_t registry_bytes=m->parameter_count*sizeof(m->parameters[0]),at=0;
    uint8_t block[512],expected[512];
    while(at<registry_bytes) {
        size_t got=0,want=registry_bytes-at;
        if(want>sizeof(block)) want=sizeof(block);
        if(read(ctx,"registry.ndp",(uint32_t)at,block,want,&got) || !got || got>want ||
           !ndp_registry_copy(m,at,expected,got) || memcmp(block,expected,got)) return 0;
        at+=got;
    }
    size_t got=0;
    if(read(ctx,"registry.ndp",(uint32_t)at,block,1,&got) || got) return 0;
    /* The ownership participant's immutable ledger is part of the installed
     * package integrity, even before its records are used for undo. */
    int owned=0;for(unsigned i=0;i<32;i++) owned|=m->ownership_hash[i];
    if(owned) {
        struct sha256_ctx hash;uint8_t digest[32];sha256_init(&hash);at=0;
        while(at<sizeof(struct ndp_reg_ledger)) {
            size_t want=sizeof(struct ndp_reg_ledger)-at;if(want>sizeof(block)) want=sizeof(block);got=0;
            if(read(ctx,"ownership.ndp",(uint32_t)at,block,want,&got) || !got || got>want) return 0;
            sha256_update(&hash,block,got);at+=got;
        }
        got=0;if(read(ctx,"ownership.ndp",(uint32_t)at,block,1,&got) || got) return 0;
        sha256_final(&hash,digest);if(memcmp(digest,m->ownership_hash,32)) return 0;
    }
    return 1;
}
