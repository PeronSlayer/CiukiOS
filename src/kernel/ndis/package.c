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
    if(m->version==8) {
        size_t total=ndp_registry_bytes(m);const uint8_t *from=ndp_registry_tail(m);
        if(!from || offset>total || bytes>total-offset) return 0;
        if(bytes) memcpy(out,from+offset,bytes);
        return 1;
    }
    if(!ndp_parameter_limit(m->version) || m->parameter_count>ndp_parameter_limit(m->version)) return 0;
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
/* The fixed string fields of a view are the record arrays they point into:
 * key[128], name[64], inf[64], section[96]. */
int ndp_effect_view_valid(const struct ndp_effect_view *e,uint32_t version)
{
    uint32_t limit=version>=8?NDP_VALUE_MAX:NDP_DATA;
    if(!e || e->root<NDP_HKLM || e->root>NDP_HKCR ||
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
        /* v8 (lead decision 8): every helper comes from the CoInstallers
         * section, a DDInstall AddReg line, or both. */
        if(m->version>=8 && !ndp_helper_phases(m,i)) return 0;
    }
    if(m->version>=8) {
        struct ndp_tail_layout l;
        if(!ndp_tail_layout(m,&l) || (m->helper_count<NDP_HELPERS && (l.head->helper_phases>>(2*m->helper_count)))) return 0;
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
/* v8: the in-place v7 arrays are zero, the tail regions are exactly the
 * record length, each datum sits at its canonical offset and padding is
 * zero, so one manifest has one byte image (and one seal). */
static int tail_valid(const struct ndp_manifest *m)
{
    struct ndp_tail_layout l;
    if(!ndp_tail_layout(m,&l) || !zero(l.head->reserved,sizeof(l.head->reserved))) return 0;
    if(!zero(m->parameters,sizeof(m->parameters)) || !zero(m->effects,sizeof(m->effects)) ||
       !zero(m->extra_parameters,sizeof(m->extra_parameters))) return 0;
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
int ndp_manifest_valid(const struct ndp_manifest *m)
{
    uint8_t hash[32];
    if (!m || !ndp_manifest_bytes(m->version,m->size) || m->enabled>1 ||
        !m->file_count || m->file_count>NDP_FILES || m->binary>=m->file_count) return 0;
    if(m->version<=7 && (m->parameter_count>ndp_parameter_limit(m->version) || m->effect_count>NDP_EFFECTS)) return 0;
    if(m->version==1 && m->effect_count) return 0;
    if(m->version>=8 && !tail_valid(m)) return 0;
    if(m->version>=4 && !ciuki_ansi_locale_page(m->language)) return 0;
    if(m->size<sizeof(*m)) {
        const uint8_t *extension=(const uint8_t *)m+m->size;
        for(size_t i=0;i<sizeof(*m)-m->size;i++) if(extension[i]) return 0;
    }
    for(unsigned i=0;i<m->effect_count;i++) {
        struct ndp_effect_view e;
        if(!ndp_effect_at(m,i,&e) || !ndp_effect_view_valid(&e,m->version) ||
           (m->version<4 && (e.operation==NDP_REG_BITS || !ndp_legacy_type(e.value.type)))) return 0;
    }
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
        struct ndp_value_view p;
        if(!ndp_value_at(m,i,&p) || !terminated(p.key,128) || !terminated(p.name,64)) return 0;
        if(p.type==NDP_PRIVATE_KEY) {
            /* v7 (round 13): device/, the device instance key a
             * co-installer writes (SetupDiOpenDevRegKey DIREG_DEV). */
            const char *path=!strncmp(p.key,"adapter/",8)?p.key+8:
                             !strncmp(p.key,"service/",8)?p.key+8:
                             !strncmp(p.key,"eventlog/",9)?p.key+9:
                             m->version>=7 && !strncmp(p.key,"device/",7)?p.key+7:NULL;
            if(!path || !ndp_registry_path(path)) return 0;
            if(m->version==1 || !*path || p.name[0] || p.bytes) return 0;
            if(m->version<=7 && !zero(ndp_parameter_at(m,i)->data,NDP_DATA)) return 0;
        } else if((m->version<4 && !ndp_legacy_type(p.type)) ||
                  (m->version==1 && (p.type==NDP_NONE || p.type==NDP_EXPAND_STRING)) ||
                  !(m->version>=8?ndp_value_valid(p.type,p.data,p.bytes):ndp_data_valid(p.type,p.data,p.bytes))) return 0;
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
size_t ndp_read_size(const char *name,ndp_reader read,void *ctx)
{
    uint32_t head[2];size_t at=0;
    if(!name || !read) return 0;
    while(at<sizeof(head)) {
        size_t got=0;
        if(read(ctx,name,(uint32_t)at,(uint8_t *)head+at,sizeof(head)-at,&got) || !got || got>sizeof(head)-at) return 0;
        at+=got;
    }
    return ndp_manifest_bytes(head[0],head[1]);
}
int ndp_read_manifest_into(struct ndp_manifest *m,size_t capacity,const char *name,ndp_reader read,void *ctx)
{
    if(!m || !name || !read || capacity<sizeof(*m)) return 0;
    memset(m,0,sizeof(*m));size_t at=0,bytes=8;
    while(at<bytes) {
        size_t got=0;
        if(read(ctx,name,(uint32_t)at,(uint8_t *)m+at,bytes-at,&got) || !got || got>bytes-at) return 0;
        at+=got;
        if(at==8) { bytes=ndp_manifest_bytes(m->version,m->size);if(!bytes || bytes>capacity) return 0; }
    }
    uint8_t extra;size_t got=0;
    return !read(ctx,name,(uint32_t)bytes,&extra,1,&got) && !got && ndp_manifest_valid(m);
}
int ndp_read_manifest(struct ndp_manifest *m,const char *name,ndp_reader read,void *ctx)
{ return ndp_read_manifest_into(m,sizeof(*m),name,read,ctx); }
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
    size_t registry_bytes=ndp_registry_bytes(m),at=0;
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
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
#include <stdlib.h>
#include <errno.h>
/* ---- v8 builder (fx-ndis round 14) ---- */
static size_t build_bytes(const struct ndp_build *b)
{
    size_t total=NDP_V7_BYTES+sizeof(struct ndp_tail);
    total+=(size_t)b->count*sizeof(struct ndp_value)+(size_t)b->effect_count*sizeof(struct ndp_effect);
    for(unsigned i=0;i<b->count;i++) total+=ndp_pad4(b->values[i].bytes);
    for(unsigned i=0;i<b->effect_count;i++) total+=ndp_pad4(b->effects[i].value.bytes);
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
void ndp_build_free(struct ndp_build *b)
{
    if(!b) return;
    for(unsigned i=0;i<b->count;i++) free(b->values[i].data);
    for(unsigned i=0;i<b->effect_count;i++) free(b->effects[i].value.data);
    free(b->values);free(b->effects);memset(b,0,sizeof(*b));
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
    b->helper_phases=0;
    for(unsigned i=0;m->version>=7 && i<m->helper_count && i<NDP_HELPERS;i++) b->helper_phases|=ndp_helper_phases(m,i)<<(2*i);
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
    memset(m->parameters,0,sizeof(m->parameters));memset(m->effects,0,sizeof(m->effects));
    memset(m->extra_parameters,0,sizeof(m->extra_parameters));
    memset(NDP_TAIL_MUT(m),0,total-NDP_V7_BYTES);
    m->version=8;m->size=(uint32_t)total;m->parameter_count=b->count;m->effect_count=b->effect_count;
    struct ndp_tail *t=(struct ndp_tail *)NDP_TAIL_MUT(m);
    struct ndp_value *values=(struct ndp_value *)(NDP_TAIL_MUT(m)+sizeof(*t));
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
    return 0;
}
int ndp_build_finish(const struct ndp_build *b,const struct ndp_manifest *header,struct ndp_manifest **out)
{
    if(!b || !header || !out) return -EINVAL;
    *out=NULL;
    size_t total=build_bytes(b);
    if(total>NDP_MANIFEST_MAX) return -E2BIG;
    struct ndp_manifest *m=calloc(1,total);if(!m) return -ENOMEM;
    memcpy(m,header,NDP_V7_BYTES);
    int e=ndp_build_finish_into(b,m,total);
    if(e) { free(m);return e; }
    *out=m;return 0;
}
struct ndp_manifest *ndp_manifest_clone(const struct ndp_manifest *m)
{
    size_t bytes=m?ndp_manifest_bytes(m->version,m->size):0;
    if(!bytes) return NULL;
    size_t cap=bytes<sizeof(*m)?sizeof(*m):bytes;
    struct ndp_manifest *copy=calloc(1,cap);
    if(copy) memcpy(copy,m,bytes);
    return copy;
}
#endif
