/* SPDX-License-Identifier: GPL-2.0-only */
#include "ntimage.h"
#include "scan.h"
#include "vxd.h"
#include "vxd_provider.h"
/* Round 33: weak, so host-model binaries built without le.c/vxd.c see a VxD
 * as an unparsable image instead of failing to link; the kernel links every
 * src/kernel/ndis C file (scripts/build_kernel.py). */
#pragma weak le_is
#pragma weak vxd_convert
#pragma weak vxd_release
#pragma weak vxd_device_name
#pragma weak vxd_routines
#pragma weak vxd_client_context
#pragma weak ndis_vxd_provider_available_name
#include <ciuki/sha256.h>
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif
static int refuse(struct ntimage *d,const char *why) {
    pe_fail(&d->pe,why); return 0;
}
static bool own_executable(const struct ntimage *d,uint32_t address) {
    const struct pe_image *p=&d->pe;
    if(address<p->base || address-p->base>=p->size) return false;
    uint32_t rva=address-p->base;
    for(unsigned i=0;i<p->section_count;i++) {
        const struct pe_section *s=&p->sections[i];
        if((s->flags&0x20000000) && rva>=s->rva && rva-s->rva<s->span) return true;
    }
    return false;
}
/* fx-ndis round 22: the host's code is the image and the export drivers
 * loaded beside it (its module set): a callback, DPC or ISR may live in
 * either, as one NT kernel address space holds them all. */
bool ntimage_executable(const struct ntimage *d,uint32_t address) {
    if(own_executable(d,address)) return true;
    const struct ndis_module_set *m=d->platform.modules;
    for(unsigned i=0;m && i<m->count && i<NDIS_HOST_MODULES;i++)
        if(m->module[i].image && m->module[i].image!=d && own_executable(m->module[i].image,address)) return true;
    return false;
}
static int policy(void *ctx,struct pe_image *p) {
    struct ntimage *d=ctx;
    if(p->subsystem!=1) return refuse(d,"kernel-requires-native-subsystem");
    if(!p->entry || !own_executable(d,p->base+p->entry)) return refuse(d,"driver-entry-not-executable");
    if(p->dirs[9].size) return refuse(d,"driver-tls-unsupported");
    if(p->dirs[13].size) return refuse(d,"driver-delay-imports-unsupported");
    if(!d->platform.image_budget || d->platform.image_budget>NDIS_IMAGE_LIMIT ||
       p->size>d->platform.image_budget) return refuse(d,"network-image-budget");
    for(unsigned i=0;i<p->section_count;i++) {
        struct pe_section *s=&p->sections[i];
        if(s->raw && (s->offset>p->file_size || s->raw>p->file_size-s->offset))
            return refuse(d,"driver-section-truncated");
        if(s->raw && s->offset<p->headers) return refuse(d,"driver-raw-header-overlap");
        for(unsigned j=0;j<i;j++) {
            const struct pe_section *a=&p->sections[j];
            if(s->raw && a->raw && s->offset<a->offset+a->raw && a->offset<s->offset+s->raw)
                return refuse(d,"driver-raw-overlap");
        }
    }
    return 1;
}
static void *allocate(void *ctx,uint32_t preferred,uint32_t size,uint32_t *base) {
    struct ntimage *d=ctx; const struct pe_ops *m=&d->platform.memory;
    void *v=m->allocate(m->context,preferred,size,base);
    if(!v) return 0;
    bool range=d->platform.user_host ? (*base>=0x10000u && *base<0xc0000000u &&
        size<=0xc0000000u-*base) : *base>=0xc0000000u;
    if(v && (!d->platform.resident(m->context,v,size,*base) || !range || (*base&4095))) {
        m->release(m->context,v,size);
        refuse(d,d->platform.user_host?"image-not-user-pinned":"image-not-supervisor-pinned"); return 0;
    }
    return v;
}
static void release(void *ctx,void *v,uint32_t n) {
    struct ntimage *d=ctx; const struct pe_ops *m=&d->platform.memory;
    m->release(m->context,v,n);
}
static char upper(char c) { return c>='a' && c<='z'?(char)(c-32):c; }
static bool same_name(const char *a,const char *b) {
    for(;*a && *b;a++,b++) if(upper(*a)!=upper(*b)) return false;
    return !*a && !*b;
}
static bool same_text(const char *a,const char *b) {
    for(;*a && *a==*b;a++,b++) {}
    return *a==*b;
}
static const struct ntimage *loaded_module(const struct ntimage *d,const char *name) {
    const struct ndis_module_set *m=d->platform.modules;
    if(!m || !name) return 0;
    for(unsigned i=0;i<m->count && i<NDIS_HOST_MODULES;i++)
        if(m->module[i].image && same_name(m->module[i].name,name)) return m->module[i].image;
    return 0;
}
static int module(void *ctx,const struct pe_import *i) {
    struct ntimage *d=ctx;
    if(loaded_module(d,i->module)) return 1;
    for(size_t n=0;n<d->platform.export_count;n++) {
        const struct ndis_export *e=&d->platform.exports[n];
        if(ndis_export_find(e,1,i->module,e->name,0)) return 1;
    }
    if(d->platform.record) d->platform.record(d->platform.memory.context,d->file,i->module,
                                              "<module>",0,"unknown-module");
    return refuse(d,"unknown-module");
}
static int symbol(void *ctx,const struct pe_import *i) {
    struct ntimage *d=ctx; const char *why;
    const struct ndis_export *e=ndis_export_find(d->platform.exports,d->platform.export_count,
                                               i->module,i->name,i->ordinal);
    uint32_t address;
    const struct ntimage *exporter=loaded_module(d,i->module);
    if(exporter) {
        /* fx-ndis round 22: an export driver in this host; its code runs
         * in the same process, so the thunk holds its own address. */
        if(!ntimage_export(exporter,i->name,i->ordinal,&address,&why)) address=0;
        else if(d->platform.user_host && (address<0x10000u || address>=0xc0000000u)) { address=0;why="module-export-not-user"; }
    } else if(d->platform.user_host) {
        address=0; why="user-import-unavailable";
        /* Metadata is shared; no kernel export address crosses into the IAT.
         * The allocator policy proves the process-local function/data view. */
        if(!e || !e->implemented || !d->platform.user_import ||
           !d->platform.user_import(d->platform.memory.context,e,&address) ||
           address<0x10000u || address>=0xc0000000u) address=0;
    } else address=ndis_export_address(e,&why);
    if(!address) {
        if(d->platform.record) d->platform.record(d->platform.memory.context,d->file,i->module,
                                                 i->name,i->ordinal,why);
        return refuse(d,why);
    }
    pe_put32(d->pe.image+i->iat,address); return 1;
}
/* fx-ndis round 33: a Windows 9x VxD (LE) loads as the PE32 image
 * vxd_convert makes of it (vxd.h): its dynamic links become imports of the
 * host's NDIS.SYS exports or in-image routines identical to NDIS.VXD's, its
 * Control_Proc is reached through Sys_Dynamic_Device_Init/Exit routines, and
 * the image then takes the path of every .sys miniport below. A link the
 * host does not serve is recorded (device, service) and refuses the load,
 * as an unresolved import does. */
static int vxd_export_served(void *ctx,const char *module,const char *symbol) {
    const struct ntimage *d=ctx;
    if(!strncmp(module,"CIUKIVXD",9)) return ndis_vxd_provider_available_name &&
        ndis_vxd_provider_available_name(d->platform.vxd_provider,symbol);
    const struct ndis_export *e=ndis_export_find(d->platform.exports,d->platform.export_count,module,symbol,NDIS_NO_ORDINAL);
    return e && e->implemented && e->kind==NDIS_FUNCTION;
}
/* "<prefix>XXXX" (four upper-case hex digits) into out[16]. */
static const char *vxd_label(char out[16],const char *prefix,uint16_t value) {
    static const char hex[]="0123456789ABCDEF";
    unsigned n=0;
    while(prefix[n] && n<10) { out[n]=prefix[n];n++; }
    for(unsigned k=0;k<4;k++) out[n++]=hex[(value>>(12-4*k))&15];
    out[n]=0;return out;
}
static void vxd_record(struct ntimage *d,const struct vxd_census *c) {
    if(!d->platform.record) return;
    for(unsigned i=0;i<c->missing && i<VXD_MISSING_MAX;i++) {
        const struct vxd_missing *m=&c->first[i];char dev[16],svc[16];
        const char *device=vxd_device_name?vxd_device_name(m->device):0;
        d->platform.record(d->platform.memory.context,d->file,device?device:vxd_label(dev,"VxD ",m->device),
                           m->name?m->name:vxd_label(svc,"service ",m->service),m->service,m->reason);
    }
}
int ntimage_load(struct ntimage *d,const void *file,uint32_t n,const char *name,
                 const struct ntimage_platform *platform) {
    /* Caller provides a fresh zeroed module; never overwrite a live pin token. */
    if(d->loaded || d->pe.image || d->entered || d->quarantined) return 0;
    if(!platform || !platform->memory.allocate || !platform->memory.release || !platform->resident) return 0;
    if(platform->user_host && platform->flag_table && platform->flag_table->sealed) return 0;
    d->scanned=false; d->scan_rva=0;d->init_discarded=false;
    d->platform=*platform; d->file=name?name:"<unnamed>";
#ifdef CIUKI_NDIS_HOST_MODEL
    if(!d->platform.exports) d->platform.exports=ndis_exports(&d->platform.export_count);
#else
    d->platform.exports=ndis_exports(&d->platform.export_count);
#endif
    d->ops=(struct pe_ops){.context=d,.admit=policy,.allocate=allocate,.release=release};
    /* Round 33: an LE VxD becomes its PE32 image first (vxd.h). */
    const void *image_file=file;uint32_t image_bytes=n;
    uint8_t *converted=0;uint32_t converted_bytes=0;
    struct vxd_allocator vxd_memory={0};
    if(le_is && vxd_convert && le_is(file,n)) {
        struct ndis_flag_workspace *w=d->platform.flag_workspace;
        struct vxd_census census;const char *why=0;
        if(!d->platform.user_host || !w || !w->allocate || !w->release) { d->error.reason="vxd-user-host-only";goto failed; }
        vxd_memory=(struct vxd_allocator){w->context,w->allocate,w->release};
        if(!vxd_convert(file,n,vxd_export_served,d,&vxd_memory,&converted,&converted_bytes,&census,&why)) {
            vxd_record(d,&census);d->error.reason=why?why:"vxd-refused";goto failed;
        }
        const struct ndis_vxd_provider *provider=d->platform.vxd_provider;
        if(provider && provider->vm_client) {
            uint32_t handle=0,client=0;
            if(!provider->vm_client(provider->context,provider->generation,&handle,&client) ||
               !vxd_client_context || !vxd_client_context(converted,converted_bytes,handle,client)) {
                d->error.reason="vxd-system-vm-context";goto failed;
            }
        }
        image_file=converted;image_bytes=converted_bytes;
    }
    if(!pe_parse(&d->pe,image_file,image_bytes,&d->error,&d->ops)) goto failed;
    if(!pe_allocate_image(&d->pe)) goto failed;
    /* All non-certificate directories must cover real sections/headers,
     * including currently unconsumed directories. Never accept a hole. */
    for(unsigned i=0;i<16;i++) if(i!=4 && d->pe.dirs[i].size &&
        !pe_span(&d->pe,d->pe.dirs[i].rva,d->pe.dirs[i].size)) goto failed;
    if(d->platform.flag_workspace) {
        struct ndis_flag_workspace *w=d->platform.flag_workspace;
        w->vxd_graph=converted!=0;w->vxd_exit=0;
        if(converted && vxd_routines) { uint32_t entry; (void)vxd_routines(converted,converted_bytes,&entry,&w->vxd_exit); }
    }
    if(d->platform.user_host && !ndis_flags_prepare(&d->pe,d->platform.flag_workspace)) {
        const struct ndis_flag_workspace *w=d->platform.flag_workspace;
        d->scan_rva=w?w->error_rva:0;refuse(d,w&&w->error_reason?w->error_reason:"flag-patch-arguments");goto failed;
    }
    if(!pe_walk_imports(&d->pe,d,module,symbol)) goto failed;
    sha256(file,n,d->hash);
    if(d->platform.user_host) {
        if(!ndis_flags_patch(&d->pe,d->platform.flag_table,d->platform.flag_workspace,d->hash)) {
            const struct ndis_flag_workspace *w=d->platform.flag_workspace;
            const char *why=w && w->error_reason?w->error_reason:"flag-patch-arguments";
            d->scan_rva=w?w->error_rva:0;
            if(d->platform.scan_record) d->platform.scan_record(d->platform.memory.context,
                                                               d->file,d->scan_rva,why);
            refuse(d,why);goto failed;
        }
        d->flags_prepared=true;
        if(!d->platform.seal_code || !d->platform.seal_code(d->platform.memory.context,&d->pe)) {
            refuse(d,"flag-code-seal-failed");goto failed;
        }
    }
    struct ndis_scan_error scan;
    if(!ndis_scan_image(&d->pe,&scan)) {
        d->scan_rva=scan.rva;
        if(d->platform.scan_record) d->platform.scan_record(d->platform.memory.context,d->file,
                                                           scan.rva,scan.reason);
        /* ND14: diagnostic only. Ring 3, not a linear scan, enforces CPL and
         * port/memory permissions. Never use this result as admission proof. */
    } else {
        d->scanned=true;
    }
    d->loaded=true;
    /* Borrowed file bytes are no longer needed; no dangling input pointer. */
    d->pe.file=0; d->pe.file_size=0;
    if(converted) vxd_release(&vxd_memory,converted,converted_bytes);
    return 1;
failed:
    d->pe.file=0; d->pe.file_size=0;
    if(converted) vxd_release(&vxd_memory,converted,converted_bytes);
    if(d->platform.flag_workspace) { d->platform.flag_workspace->prepared_image=0;ndis_flags_workspace_release(d->platform.flag_workspace); }
    if(d->flags_prepared) { ndis_flags_release(d->platform.flag_table);d->flags_prepared=false; }
    if(d->pe.image) { release(d,d->pe.image,d->pe.size); d->pe.image=0; }
    if(d->platform.record) d->platform.record(d->platform.memory.context,d->file,0,0,0,
                                              d->error.reason?d->error.reason:"load-refused");
    return 0;
}
int ntimage_unload(struct ntimage *d) {
    if(d->entered || d->quarantined) return 0; /* no uncertain callback/DMA reuse */
    if(d->pe.image) { release(d,d->pe.image,d->pe.size); d->pe.image=0; }
    if(d->flags_prepared) { ndis_flags_release(d->platform.flag_table);d->flags_prepared=false; }
    d->loaded=false; d->scanned=false; return 1;
}
int ntimage_discard_init(struct ntimage *d) {
    if(!d || !d->loaded || d->quarantined) return 0;
    if(d->init_discarded) return 1;
    if(!ndis_flags_valid(d) || !d->platform.discard_init ||
       !d->platform.discard_init(d->platform.memory.context,&d->pe)) return 0;
    struct ndis_flag_table *t=d->platform.flag_table;unsigned count=0;
    for(unsigned i=0;i<t->count;i++)
        if(own_executable(d,t->base+ndis_flags_site(t,i)->rva)) *ndis_flags_site_mut(t,count++)=*ndis_flags_site(t,i);
    t->count=count;d->init_discarded=true;
    return ndis_flags_valid(d);
}
/* ---- fx-ndis round 22 (lead decision 2): kernel export drivers ---- */
int ndis_module_name(const char *file,char out[NDIS_MODULE_NAME]) {
    if(!file || !out) return 0;
    const char *base=file;
    for(const char *p=file;*p;p++) if(*p=='/' || *p=='\\' || *p==':') base=p+1;
    size_t n=0;
    while(base[n]) { if(n>=NDIS_MODULE_NAME-1) return 0;out[n]=upper(base[n]);n++; }
    out[n]=0;return n>0;
}
/* Bounds of the loaded image buffer (size bytes from base); no side effect
 * on the image's error record. */
static const uint8_t *image_at(const struct pe_image *p,uint32_t rva,uint32_t n) {
    return p->image && rva<=p->size && n<=p->size-rva?p->image+rva:0;
}
static const char *image_string(const struct pe_image *p,uint32_t rva) {
    for(uint32_t i=0;i<256;i++) {
        const uint8_t *c=image_at(p,rva+i,1);
        if(!c || rva+i<rva) return 0;
        if(!*c) return (const char *)p->image+rva;
    }
    return 0;
}
int ntimage_export(const struct ntimage *m,const char *name,uint16_t ordinal,uint32_t *address,const char **why) {
    const char *reason=0;uint32_t rva=0;
    *address=0;
    const struct pe_image *p=m?&m->pe:0;
    const struct pe_directory d=p?p->dirs[0]:(struct pe_directory){0,0};
    const uint8_t *dir=p && m->loaded && d.size>=40?image_at(p,d.rva,40):0;
    if(!dir) reason="module-exports-missing";
    else {
        uint32_t ordinal_base=pe_u32(dir+16),functions=pe_u32(dir+20),names=pe_u32(dir+24);
        uint32_t function_rva=pe_u32(dir+28),name_rva=pe_u32(dir+32),ordinal_rva=pe_u32(dir+36);
        const uint8_t *function_table=functions<=0x10000u?image_at(p,function_rva,functions*4u):0;
        const uint8_t *name_table=names<=0x10000u?image_at(p,name_rva,names*4u):0;
        const uint8_t *ordinal_table=names<=0x10000u?image_at(p,ordinal_rva,names*2u):0;
        uint32_t index=UINT32_MAX;
        if(!function_table || (names && (!name_table || !ordinal_table))) reason="module-exports-malformed";
        else if(name) {
            for(uint32_t i=0;i<names && index==UINT32_MAX;i++) {
                const char *text=image_string(p,pe_u32(name_table+i*4u));
                if(!text) { reason="module-exports-malformed";break; }
                if(same_text(text,name)) index=pe_u16(ordinal_table+i*2u);
            }
        } else if(ordinal>=ordinal_base) index=(uint32_t)ordinal-ordinal_base;
        if(!reason && index>=functions) reason="module-export-missing";
        if(!reason) {
            rva=pe_u32(function_table+index*4u);
            if(!rva) reason="module-export-missing";
            else if(rva>=d.rva && rva-d.rva<d.size) reason="module-export-forwarder";
            else if(rva>=p->size) reason="module-export-bounds";
        }
    }
    if(why) *why=reason;
    if(reason) return 0;
    *address=p->base+rva;return 1;
}
uint32_t ntimage_dll_initialize(const struct ntimage *m) {
    uint32_t a=0;return ntimage_export(m,"DllInitialize",0,&a,0) && own_executable(m,a)?a:0;
}
uint32_t ntimage_dll_unload(const struct ntimage *m) {
    uint32_t a=0;return ntimage_export(m,"DllUnload",0,&a,0) && own_executable(m,a)?a:0;
}
/* The raw PE headers the dependency walk needs, read directly from the file
 * (no struct pe_image on the stack: the plan recurses per module). */
struct raw_headers { const uint8_t *file; uint32_t bytes,sections,count,import_rva,import_size; };
static int raw_headers(struct raw_headers *h,const void *file,uint32_t bytes) {
    const uint8_t *f=file;
    if(!f || bytes<64 || f[0]!='M' || f[1]!='Z') return 0;
    uint32_t pe=pe_u32(f+60);
    if(pe<64 || pe>bytes || bytes-pe<24 || pe_u32(f+pe)!=0x4550u || pe_u16(f+pe+4)!=0x14cu) return 0;
    uint32_t count=pe_u16(f+pe+6),optional=pe_u16(f+pe+20),opt=pe+24;
    if(!count || count>96 || optional<112 || optional>bytes-opt || pe_u16(f+opt)!=0x10bu ||
       pe_u32(f+opt+92)<2 || (uint64_t)count*40u>bytes-opt-optional) return 0;
    *h=(struct raw_headers){f,bytes,opt+optional,count,pe_u32(f+opt+104),pe_u32(f+opt+108)};
    return 1;
}
/* The file bytes of an RVA inside a section's raw data (imports never live
 * in zero fill), without loading the image. */
static const uint8_t *raw_at(const struct raw_headers *h,uint32_t rva,uint32_t n) {
    for(uint32_t i=0;i<h->count;i++) {
        const uint8_t *s=h->file+h->sections+i*40u;
        uint32_t va=pe_u32(s+12),raw=pe_u32(s+16),offset=pe_u32(s+20);
        if(rva>=va && rva-va<raw && n<=raw-(rva-va) && offset<=h->bytes && raw<=h->bytes-offset)
            return h->file+offset+(rva-va);
    }
    return 0;
}
int ntimage_dependencies(const void *file,uint32_t bytes,int (*each)(void *,const char *module),void *ctx) {
    struct raw_headers p;
    /* Round 33: a VxD's links name host services, never modules. */
    if(each && le_is && le_is(file,bytes)) return 1;
    if(!each || !raw_headers(&p,file,bytes)) return 0;
    for(uint32_t off=0;p.import_size>=20u && off<=p.import_size-20u && off/20u<4096u;off+=20u) {
        const uint8_t *t=raw_at(&p,p.import_rva+off,20);
        if(!t) return 0;
        uint32_t any=0;for(unsigned j=0;j<20;j++) any|=t[j];
        if(!any) return 1;
        uint32_t name=pe_u32(t+12);char text[256];unsigned n=0;
        for(;;n++) {
            const uint8_t *c=n<sizeof(text)?raw_at(&p,name+n,1):0;
            if(!c) return 0;
            text[n]=(char)*c;
            if(!*c) break;
        }
        if(!n || !each(ctx,text)) return 0;
    }
    return 1;
}
struct plan_state {
    int (*fetch)(void *,const char *,const void **,uint32_t *);
    void *ctx;
    struct ndis_module_plan *out;
    char visiting[NDIS_HOST_MODULES][NDIS_MODULE_NAME];
    unsigned depth;
    const char *why;
};
static bool host_module(const char *name) {
    size_t n;const struct ndis_export *t=ndis_exports(&n);
    for(size_t i=0;i<n;i++) if(same_name(t[i].module,name)) return true;
    return false;
}
static int plan_fail(struct plan_state *s,const char *name,const char *why) {
    if(!s->why) {
        s->why=why;size_t n=0;
        while(name && name[n] && n<NDIS_MODULE_NAME-1) { s->out->failed[n]=upper(name[n]);n++; }
        s->out->failed[n]=0;
    }
    return 0;
}
static int plan_visit(struct plan_state *,const char *,const void *,uint32_t);
static int plan_dependency(void *ctx,const char *module) {
    struct plan_state *s=ctx;char name[NDIS_MODULE_NAME];
    /* Import names are base names; one with a folder is not a module. */
    if(!ndis_module_name(module,name) || !same_name(name,module)) return plan_fail(s,module,"module-name");
    if(host_module(name)) return 1;
    for(unsigned i=0;i<s->out->count;i++) if(same_text(s->out->name[i],name)) return 1;
    for(unsigned i=0;i<s->depth;i++) if(same_text(s->visiting[i],name)) return plan_fail(s,name,"module-import-cycle");
    if(s->out->count+s->depth>=NDIS_HOST_MODULES-1u) return plan_fail(s,name,"module-limit");
    const void *file=0;uint32_t bytes=0;
    if(!s->fetch || !s->fetch(s->ctx,name,&file,&bytes) || !file || !bytes) return plan_fail(s,name,"module-not-found");
    if(!plan_visit(s,name,file,bytes)) return 0;
    memcpy(s->out->name[s->out->count++],name,NDIS_MODULE_NAME);
    return 1;
}
static int plan_visit(struct plan_state *s,const char *name,const void *file,uint32_t bytes) {
    memcpy(s->visiting[s->depth++],name,NDIS_MODULE_NAME);
    int ok=ntimage_dependencies(file,bytes,plan_dependency,s);
    s->depth--;
    return ok?1:plan_fail(s,name,"module-malformed");
}
int ndis_module_plan(const char *root,const void *file,uint32_t bytes,
                     int (*fetch)(void *,const char *module,const void **file,uint32_t *bytes),void *ctx,
                     struct ndis_module_plan *out,const char **why) {
    if(!out) return 0;
    memset(out,0,sizeof(*out));
    struct plan_state s={.fetch=fetch,.ctx=ctx,.out=out};
    char name[NDIS_MODULE_NAME];
    int ok=ndis_module_name(root,name)?plan_visit(&s,name,file,bytes):plan_fail(&s,root,"module-name");
    if(why) *why=ok?0:s.why;
    if(!ok) out->count=0;
    return ok;
}
int ndis_unload_walk_init(struct ndis_unload_walk *w,unsigned count) {
    if(!w || count>NDIS_HOST_MODULES-1u) return 0;
    memset(w,0,sizeof(*w));w->count=count;w->pending=-1;return 1;
}
int ndis_unload_walk_import(struct ndis_unload_walk *w,unsigned image,unsigned module) {
    if(!w || w->started || w->count>NDIS_HOST_MODULES-1u || image>w->count || module>=w->count || image==module) return 0;
    for(unsigned i=0;i<w->imports[image];i++) if(w->import[image][i]==module) return 1;
    if(w->imports[image]>=NDIS_HOST_MODULES || w->load_count[module]>=NDIS_HOST_MODULES) return 0;
    w->import[image][w->imports[image]++]=(uint8_t)module;w->load_count[module]++;return 1;
}
int ndis_unload_walk_next(struct ndis_unload_walk *w,bool (*exported)(void *,unsigned),void *ctx) {
    if(!w || !exported || w->pending>=0 || w->count>NDIS_HOST_MODULES-1u) return -1;
    if(!w->started) { w->started=true;w->depth=1;w->frame[0].image=(uint8_t)w->count;w->frame[0].next=0; }
    while(w->depth) {
        unsigned image=w->frame[w->depth-1].image;
        if(w->frame[w->depth-1].next>=w->imports[image]) { w->depth--;continue; }
        unsigned m=w->import[image][w->frame[w->depth-1].next++];
        if(!w->load_count[m] || --w->load_count[m]) continue;
        if(exported(ctx,m)) { w->pending=(int)m;return (int)m; }
        w->kept[m]=true;       /* MiCallDllUnloadAndUnloadDll: no DllUnload, stays loaded */
    }
    /* Round 32: a module's own walk is over: its imports are released and
     * the graph is ready for the next load or walk. */
    if(w->partial) {
        unsigned root=w->frame[0].image;
        w->partial=false;w->started=false;w->imports[root]=0;
    }
    return -1;
}
int ndis_unload_walk_grow(struct ndis_unload_walk *w) {
    if(!w || w->started || w->pending>=0 || w->count>=NDIS_HOST_MODULES-1u) return 0;
    unsigned root=w->count;
    memcpy(w->import[root+1],w->import[root],sizeof(w->import[root]));w->imports[root+1]=w->imports[root];
    memset(w->import[root],0,sizeof(w->import[root]));w->imports[root]=0;
    w->load_count[root]=0;w->unloaded[root]=w->kept[root]=false;
    w->count=root+1;return 1;
}
int ndis_unload_walk_clear(struct ndis_unload_walk *w,unsigned module) {
    if(!w || w->started || w->pending>=0 || module>=w->count || w->load_count[module]) return 0;
    /* A module a walk unloaded released its imports in that walk already. */
    if(!w->unloaded[module]) for(unsigned i=0;i<w->imports[module];i++) {
        unsigned m=w->import[module][i];
        if(m<w->count && w->load_count[m]) w->load_count[m]--;
    }
    memset(w->import[module],0,sizeof(w->import[module]));w->imports[module]=0;
    w->unloaded[module]=w->kept[module]=false;return 1;
}
int ndis_unload_walk_from(struct ndis_unload_walk *w,unsigned module) {
    if(!w || w->started || w->pending>=0 || module>=w->count || w->load_count[module]) return 0;
    w->started=true;w->partial=true;w->depth=1;w->frame[0].image=(uint8_t)module;w->frame[0].next=0;return 1;
}
int ndis_unload_walk_result(struct ndis_unload_walk *w,bool success) {
    if(!w || w->pending<0 || w->depth>NDIS_HOST_MODULES) return 0;
    unsigned m=(unsigned)w->pending;w->pending=-1;
    if(!success) { w->kept[m]=true;return 1; }
    w->unloaded[m]=true;w->frame[w->depth].image=(uint8_t)m;w->frame[w->depth].next=0;w->depth++;return 1;
}
int ndis_module_add(struct ndis_module_set *set,const struct ntimage *m,const char *name) {
    char text[NDIS_MODULE_NAME];
    if(!set || !m || !m->loaded || set->count>=NDIS_HOST_MODULES || !ndis_module_name(name,text)) return 0;
    for(unsigned i=0;i<set->count;i++) if(same_text(set->module[i].name,text)) return 0;
    set->module[set->count].image=m;memcpy(set->module[set->count].name,text,NDIS_MODULE_NAME);set->count++;
    return 1;
}
bool ndis_execution_available(void) { return false; }
int ntimage_enter(struct ntimage *d,uint32_t driver_object,uint32_t registry_path) {
    (void)driver_object; (void)registry_path;
    /* No foreign call can bypass the ND12 cross-review/admission gate. */
    if(d->platform.record) d->platform.record(d->platform.memory.context,d->file,0,0,0,
                                              "independent-callback-containment-unavailable");
    refuse(d,"independent-callback-containment-unavailable");
    ntimage_unload(d);
    return 0;
}
