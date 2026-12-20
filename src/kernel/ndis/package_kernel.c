#include <ciuki/system_settings.h>
/* Installed-package gate before image allocation and again before binding.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "package.h"
#include "native.h"
#include "bus.h"            /* fx-ndis round 32: ndis_package_child_buses */
#include "pccard.h"
#include "isa_kernel.h"     /* fx-ndis round 33 (agent E): ndis_package_nonpci */
#include <ciuki/kernel.h>
#include <ciuki/storage.h>
#include <ciuki/net.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/sha256.h>
struct package_reader { struct vfs_table table; char directory[160]; };
extern bool net_native_preferred(const struct pci_func *) __attribute__((weak));
/* A writer holds the SYSTEM store's deny-all handle through durable commit
 * and recovery. Readers retain a deny-write handle until table destruction.
 * Legacy stores without a lock remain readable, but an outstanding BEGIN
 * always closes admission, including a failed recovery on this boot. */
static int catalog_idle(struct package_reader *r,bool take_lock)
{
    char path[240];
    if(take_lock) {
        if(!folder_path(path,sizeof(path),"C:",FOLDER_ID_DRIVERS,"_ndp.lock")) return 0;
        int lock=vfs_open(&r->table,path,VFS_READ,VFS_DENY_WRITE,0);
        if(lock<0 && lock!=-FS_ENOENT && lock!=-FS_ENOTDIR) return 0;
    }
    if(!folder_path(path,sizeof(path),"C:",FOLDER_ID_DRIVERS,"_ndp.transaction/begin.ndp")) return 0;
    int begin=vfs_open(&r->table,path,VFS_READ,VFS_DENY_WRITE,0);
    if(begin>=0) { (void)vfs_close(&r->table,begin);return 0; }
    return begin==-FS_ENOENT || begin==-FS_ENOTDIR;
}
static int read_package(void *arg,const char *name,uint32_t offset,void *out,size_t bytes,size_t *got)
{
    struct package_reader *r=arg; char path[240]; size_t len=strlen(r->directory),n=strlen(name);
    if(!ndp_component(name) || len+n+2>sizeof(path)) return -1;
    memcpy(path,r->directory,len); path[len]='\\'; memcpy(path+len+1,name,n+1);
    int fd=vfs_open(&r->table,path,VFS_READ,VFS_DENY_WRITE,0); if(fd<0) return -1;
    uint64_t position=0; int e=vfs_seek(&r->table,fd,offset,VFS_SEEK_SET,&position);
    if(!e) e=vfs_read(&r->table,fd,out,bytes,got);
    if(vfs_close(&r->table,fd)) e=-1;
    return e;
}
/* fx-ndis round 11 (Round 10 decision 1): another package's INF DelService
 * deleted this package's service (deleted.ndp, sysvc_drivers.c). */
static int service_deleted(struct package_reader *r)
{ uint8_t byte;size_t got=0;return !read_package(r,"deleted.ndp",0,&byte,1,&got) && got==1; }
/* fx-ndis round 26 (lead decision 3): a bus package (and the child package
 * installed below it) binds by its INF hardware ID whatever the function's
 * class, as Windows matches IDs (NVIDIA's MCP2A/CK8 networking functions
 * report class 06/80, other bridge); a miniport package keeps the wired
 * Ethernet class this lane has always required. */
static int match_device(const struct ndp_device *d,const struct pci_func *p,uint32_t kind)
{
    if(!p || (kind==NDP_KIND_MINIPORT && (p->class_code!=2 || p->subclass!=0)) || d->bus!=p->bus || d->slot!=p->dev || d->function!=p->fn ||
       d->vendor!=p->vendor || d->device!=p->device || d->revision!=p->revision || d->sub_vendor!=p->sub_vendor || d->sub_device!=p->sub_device) return 0;
    if(net_native_preferred && net_native_preferred(p)) return 0;
    /* A physically present native adapter keeps priority even when stopped.
     * A clean vacant row after removal no longer owns that PCI function. */
    for(unsigned i=0;i<net_count();i++) {
        const struct netif *n=net_get(i);
        if(n && !n->isa && n->pci.bus==p->bus && n->pci.dev==p->dev && n->pci.fn==p->fn) {
            bool vacant=n->vacant && !n->running && !n->quarantined && !n->irq_attached &&
                !n->dma_phys && !n->servicing && !n->mmio;
            for(unsigned k=0;k<3;k++) if(n->claims[k]>=0) vacant=false;
            if(!vacant) return 0;
        }
    }
    return 1;
}
/* ndp_load allocations: the admission check's request buffers and the
 * installed host's MM_NET records (released with the record's size). */
static void *request_alloc(void *ctx,size_t bytes)
{ (void)ctx;void *p=bytes<=UINT32_MAX?desktop_buffer_alloc((uint32_t)bytes,MM_IO_REQUEST):0;if(p) memset(p,0,bytes);return p; }
static void request_release(void *ctx,void *p,size_t bytes) { (void)ctx;desktop_buffer_free(p,(uint32_t)bytes,MM_IO_REQUEST); }
static void *net_alloc(void *ctx,size_t bytes)
{ (void)ctx;void *p=bytes<=UINT32_MAX?desktop_buffer_alloc((uint32_t)bytes,MM_NET):0;if(p) memset(p,0,bytes);return p; }
static void net_release(void *ctx,void *p,size_t bytes) { (void)ctx;desktop_buffer_free(p,(uint32_t)bytes,MM_NET); }
static const struct ndp_allocator request_allocator={0,request_alloc,request_release};
static const struct ndp_allocator net_allocator={0,net_alloc,net_release};
int ndis_package_admit(const char *path,const uint8_t hash[32],const struct pci_func *p,const uint8_t qualified_seal[32])
{
    const char *prefix=NDP_ROOT "/";
    if(!path || !hash || strncmp(path,prefix,strlen(prefix))) return 0;
    const char *package=path+strlen(prefix),*slash=package;
    while(*slash && *slash!='/') slash++;
    if(!*slash) return 0;
    if(!slash || slash-package>=64 || !ndp_component(slash+1)) return 0;
    char name[64]; memcpy(name,package,(size_t)(slash-package)); name[slash-package]=0;
    if(!ndp_component(name)) return 0;
    size_t name_bytes=strlen(name);
    if((name_bytes>=6 && !strncmp(name+name_bytes-6,".stage",7)) ||
       (name_bytes>=7 && !strncmp(name+name_bytes-7,".remove",8))) return 0;
    struct storage *storage=storage_get();
    if(!storage || !storage->ready || storage->stopped) return 0;
    struct package_reader *r=desktop_buffer_alloc(sizeof(*r),MM_IO_REQUEST); struct ndp_manifest *m=0;
    if(!r) return 0;
    int ok=0; memset(r,0,sizeof(*r));
    if(vfs_table_init(&storage->vfs,&r->table,2)) goto done;
    if(!catalog_idle(r,true)) goto close;
    /* fx-folderids: the package folder is below the DRIVERS folder (ID 49). */
    if(!folder_path(r->directory,sizeof(r->directory),"C:",FOLDER_ID_DRIVERS,name)) goto close;
    uint8_t removed;size_t removed_bytes=0;
    if(!read_package(r,"remove.ndp",0,&removed,1,&removed_bytes)) goto close;
    /* fx-ndis round 14/15: a v9 record of its own length (older files
     * converted, ndp_load). */
    if(ndp_load("manifest.ndp",read_package,r,&request_allocator,&m)) goto close;
    if(!m->enabled || strncmp(m->package,name,sizeof(m->package)) || strncmp(m->files[m->binary].name,slash+1,64) || memcmp(m->files[m->binary].hash,hash,32) ||
       (qualified_seal && memcmp(m->seal,qualified_seal,32))) goto close;
    /* Global declarations become installed authority only with the broker's
     * bound ledger. ndp_verify checks its exact bytes/hash below; a pending
     * BEGIN or live store writer still closes admission. */
    if(m->effect_count) {
        uint8_t zero[32]={0};if(!memcmp(m->ownership_hash,zero,32)) goto close;
    }
    /* A child package's hardware ID is its child's (matched at run time
     * against the IDs the bus driver reports), not a PCI ID. */
    /* fx-ndis round 32: a bus package installed on a devnode below the
     * function names that devnode's ID as a child package does. */
    if(!ndp_device_nonpci(&m->device) && ((m->tail.kind==NDP_KIND_CHILD || (m->tail.kind==NDP_KIND_BUS && ndp_child_id(m->hardware_id)))?!ndp_child_id(m->hardware_id):
       !ndp_id_rank(m->hardware_id,&m->device,0))) goto close;
    int present=p ? system_admit(system_pci_id(p->bus,p->dev,p->fn),m->service) && match_device(&m->device,p,m->tail.kind) : 0;
    if(!p) for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *candidate=pci_get(i);
        if(system_admit(system_pci_id(candidate->bus,candidate->dev,candidate->fn),m->service) && match_device(&m->device,candidate,m->tail.kind)) { present=1; break; }
    }
    if(!p && ndp_device_nonpci(&m->device)) for(unsigned i=0;i<ndis_isa_count();i++) {
        const struct ndis_isa_device *d=ndis_isa_get(i);uint32_t key[8];
        if(d && system_admit(CIUKI_ISA_DEVICE_BASE+i,m->service) && ndis_isa_device_key(&d->id,key) && !memcmp(key,&m->device,sizeof(m->device)) &&
           ndis_isa_id_rank(&d->id,m->hardware_id)) { present=1;break; }
    }
    if(!p && m->device.slot==NDIS_ISA_PCCARD) for(unsigned i=0;i<ndis_pccard_count();i++) {
        if(ndis_pccard_admit(i,m) &&
           system_admit(CIUKI_ISA_DEVICE_BASE+NDIS_ISA_DEVICES+i,m->service)) { present=1;break; }
    }
    if(present && ndp_verify(m,&m->device,read_package,r) && catalog_idle(r,false)) ok=1;
 close: vfs_table_destroy(&r->table);
 done: if(m) desktop_buffer_free(m,m->size,MM_IO_REQUEST); desktop_buffer_free(r,sizeof(*r),MM_IO_REQUEST); return ok;
}
void ndis_package_release(struct ndp_manifest *m)
{ if(m) desktop_buffer_free(m,m->size,MM_NET); }
/* One installed manifest read into a fresh MM_NET record (NULL on any refusal). */
static struct ndp_manifest *package_load(struct package_reader *r)
{
    struct ndp_manifest *m=0;
    return ndp_load("manifest.ndp",read_package,r,&net_allocator,&m)?0:m;
}
int ndis_package_compare_order(const struct ndp_manifest *a,const struct ndp_manifest *b)
{
    struct storage *s=storage_get();
    if(!a || !b || !s || !s->ready || s->stopped) return 0;
    struct search { struct package_reader r;struct vfs_find f;struct fat_entry entry; };
    struct search *q=desktop_buffer_alloc(sizeof(*q),MM_IO_REQUEST);if(!q) return 0;
    memset(q,0,sizeof(*q));int order=0;bool seen_a=false,seen_b=false;
    if(!vfs_table_init(&s->vfs,&q->r.table,2)) {
        char pattern[180];
        if(catalog_idle(&q->r,true) && folder_path(pattern,sizeof(pattern),"C:",FOLDER_ID_DRIVERS,"*")) {
            int e=vfs_find_first(&q->r.table,pattern,FAT_ATTR_DIR|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM,&q->f,&q->entry);
            while(!e) {
                if(q->entry.attr&FAT_ATTR_DIR) {
                    if(!strncmp(q->entry.name,a->package,sizeof(a->package))) { seen_a=true;if(!order) order=-1; }
                    if(!strncmp(q->entry.name,b->package,sizeof(b->package))) { seen_b=true;if(!order) order=1; }
                    if(seen_a && seen_b) break;
                }
                e=vfs_find_next(&q->r.table,&q->f,&q->entry);
            }
            const bool idle=catalog_idle(&q->r,false);
            if(!seen_a || !seen_b || !idle) order=0;
        }
        vfs_table_destroy(&q->r.table);
    }
    desktop_buffer_free(q,sizeof(*q),MM_IO_REQUEST);return order;
}
int ndis_package_find(const struct pci_func *p,struct ndp_manifest **out,char path[240])
{ return ndis_package_find_kind(p,NDP_KIND_MINIPORT,out,path); }
int ndis_package_find_kind(const struct pci_func *p,uint32_t kind,struct ndp_manifest **out,char path[240])
{
    struct storage *s=storage_get();
    if(!p || !out || !path || !s || !s->ready || s->stopped) return 0;
    *out=0;
    struct search { struct package_reader reader;struct vfs_find find;struct fat_entry entry; };
    struct search *q=desktop_buffer_alloc(sizeof(*q),MM_IO_REQUEST);
    if(!q) return 0;
    memset(q,0,sizeof(*q));int found=0;struct ndp_manifest *m=0;
    if(vfs_table_init(&s->vfs,&q->reader.table,2)) goto done;
    if(!catalog_idle(&q->reader,true)) goto close;
    char pattern[180];
    if(!folder_path(pattern,sizeof(pattern),"C:",FOLDER_ID_DRIVERS,"*")) goto close;
    int e=vfs_find_first(&q->reader.table,pattern,FAT_ATTR_DIR|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM,&q->find,&q->entry);
    unsigned scanned=0;
    while(!e && scanned++<4096) {
        const char *name=q->entry.name;size_t n=strlen(name);
        if(m) { ndis_package_release(m);m=0; }
        if((q->entry.attr&FAT_ATTR_DIR) && ndp_component(name) && n<64 &&
           !(n>=6 && !strncmp(name+n-6,".stage",7)) && !(n>=7 && !strncmp(name+n-7,".remove",8)) &&
           folder_path(q->reader.directory,sizeof(q->reader.directory),"C:",FOLDER_ID_DRIVERS,name) &&
           (m=package_load(&q->reader)) &&
           ndp_manifest_valid(m) && m->enabled && !strncmp(name,m->package,sizeof(m->package)) && m->tail.kind==kind &&
           match_device(&m->device,p,kind) && (kind==NDP_KIND_CHILD?ndp_child_id(m->hardware_id):ndp_id_rank(m->hardware_id,&m->device,0)!=0)) {
            if(service_deleted(&q->reader)) {
                klog("[ndis] package %s not loaded: its driver service was deleted by another driver installation",name);
                e=vfs_find_next(&q->reader.table,&q->find,&q->entry);continue;
            }
            char candidate[240];
            ksnprintf(candidate,sizeof(candidate),NDP_ROOT "/%s/%s",name,m->files[m->binary].name);
            if(ndis_package_admit(candidate,m->files[m->binary].hash,p,m->seal)) {
                if(found) {
                    const unsigned rank=ndp_id_rank(m->hardware_id,&m->device,0),old=ndp_id_rank((*out)->hardware_id,&(*out)->device,0);
                    uint32_t date=0,old_date=0;uint64_t version=0,old_version=0;
                    (void)ndis_bus_driver_ver(m->driver_version,&date,&version);
                    (void)ndis_bus_driver_ver((*out)->driver_version,&old_date,&old_version);
                    /* Full ties retain the first INF enumerated. */
                    if(ndis_bus_better(~rank,date,version,~old,old_date,old_version)<=0) {
                        e=vfs_find_next(&q->reader.table,&q->find,&q->entry);continue;
                    }
                }
                ndis_package_release(*out);*out=m;m=0;memcpy(path,candidate,strlen(candidate)+1);found=1;
            }
        }
        e=vfs_find_next(&q->reader.table,&q->find,&q->entry);
    }
    if(!e || (e!=-FS_ENOENT && e!=-FS_ENOTDIR)) found=0;
 close:vfs_table_destroy(&q->reader.table);
 done:desktop_buffer_free(q,sizeof(*q),MM_IO_REQUEST);ndis_package_release(m);
    if(!found) { ndis_package_release(*out);*out=0; }
    return found;
}
/* fx-ndis round 30 (Intel ANS stage (b)): the installed network
 * components that bind an adapter's package (package.h ndp_binds), read as
 * ndis_package_find_kind reads a device's: an enabled valid record of the
 * kind, its service not deleted, every file verified against its hashes,
 * no transaction pending. The first in directory order is taken; another
 * that also binds is logged and not loaded (one protocol per host). The
 * virtual-miniport package of an intermediate driver is the NDP_KIND_VIRTUAL
 * record whose driver image is the protocol's (Intel's ianswxp.sys serves
 * iANSProtocol and iANSMiniport). */
static int component_usable(struct package_reader *r,const struct ndp_manifest *m)
{
    uint8_t removed;size_t removed_bytes=0;
    if(!read_package(r,"remove.ndp",0,&removed,1,&removed_bytes)) return 0;   /* a removal is pending (ndis_package_admit) */
    return !service_deleted(r) && ndp_verify(m,&m->device,read_package,r);
}
/* fx-ndis round 31 (lead decision 2): every installed protocol package that
 * binds the adapter (native.h), as NetCfg binds every protocol whose
 * LowerRange matches (Microsoft "Specifying Binding Interfaces"), up to the
 * binding engine's limit, in package-name order (stable across boots), each
 * with the virtual-miniport package of the same driver image. */
unsigned ndis_package_protocols_for(const struct ndp_manifest *adapter,struct ndis_protocol_package *out,unsigned cap)
{
    struct storage *s=storage_get();
    if(!adapter || !out || !cap || !s || !s->ready || s->stopped) return 0;
    if(cap>NDIS_BIND_PROTOCOLS) cap=NDIS_BIND_PROTOCOLS;
    for(unsigned i=0;i<cap;i++) out[i].protocol=out[i].virtual_package=0;
    struct search { struct package_reader reader;struct vfs_find find;struct fat_entry entry; };
    struct search *q=desktop_buffer_alloc(sizeof(*q),MM_IO_REQUEST);
    if(!q) return 0;
    memset(q,0,sizeof(*q));unsigned found=0;bool failed=false;struct ndp_manifest *m=0;
    if(vfs_table_init(&s->vfs,&q->reader.table,2)) goto done;
    for(unsigned pass=0;pass<2 && (!pass || found) && !failed;pass++) {
        if(!catalog_idle(&q->reader,true)) { failed=true;break; }
        char pattern[180];
        if(!folder_path(pattern,sizeof(pattern),"C:",FOLDER_ID_DRIVERS,"*")) { failed=true;break; }
        int e=vfs_find_first(&q->reader.table,pattern,FAT_ATTR_DIR|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM,&q->find,&q->entry);
        unsigned scanned=0;
        while(!e && scanned++<4096) {
            const char *name=q->entry.name;size_t n=strlen(name);
            if(m) { ndis_package_release(m);m=0; }
            if((q->entry.attr&FAT_ATTR_DIR) && ndp_component(name) && n<64 &&
               !(n>=6 && !strncmp(name+n-6,".stage",7)) && !(n>=7 && !strncmp(name+n-7,".remove",8)) &&
               folder_path(q->reader.directory,sizeof(q->reader.directory),"C:",FOLDER_ID_DRIVERS,name) &&
               (m=package_load(&q->reader)) && ndp_manifest_valid(m) && m->enabled && !strncmp(name,m->package,sizeof(m->package))) {
                if(!pass && m->tail.kind==NDP_KIND_PROTOCOL && ndp_binds(adapter,m) && component_usable(&q->reader,m)) {
                    /* Insert in package-name order; past the limit the last is not loaded. */
                    unsigned at=found;
                    while(at && strncmp(out[at-1].protocol->package,m->package,sizeof(m->package))>0) at--;
                    if(at>=cap) klog("[ndis] protocol %s also binds %s; the host's binding engine holds %u: not loaded",name,adapter->package,cap);
                    else {
                        if(found==cap) { klog("[ndis] protocol %s also binds %s; the host's binding engine holds %u: not loaded",
                                              out[cap-1].protocol->package,adapter->package,cap);ndis_package_release(out[cap-1].protocol);found--; }
                        for(unsigned k=found;k>at;k--) out[k]=out[k-1];
                        out[at].protocol=m;out[at].virtual_package=0;
                        ksnprintf(out[at].path,sizeof(out[at].path),NDP_ROOT "/%s/%s",name,m->files[m->binary].name);
                        m=0;found++;
                    }
                } else if(pass && m->tail.kind==NDP_KIND_VIRTUAL && component_usable(&q->reader,m)) {
                    for(unsigned k=0;k<found;k++) if(!out[k].virtual_package &&
                        !memcmp(m->files[m->binary].hash,out[k].protocol->files[out[k].protocol->binary].hash,32)) { out[k].virtual_package=m;m=0;break; }
                }
            }
            e=vfs_find_next(&q->reader.table,&q->find,&q->entry);
        }
        if(e && e!=-FS_ENOENT && e!=-FS_ENOTDIR) failed=true;
        if(!catalog_idle(&q->reader,false)) failed=true;
    }
    vfs_table_destroy(&q->reader.table);
 done:desktop_buffer_free(q,sizeof(*q),MM_IO_REQUEST);ndis_package_release(m);
    if(failed) {
        for(unsigned k=0;k<found;k++) { ndis_package_release(out[k].protocol);ndis_package_release(out[k].virtual_package);out[k].protocol=out[k].virtual_package=0; }
        found=0;
    }
    return found;
}
/* fx-ndis round 32 (bus.h): the WDM bus packages installed on devnodes
 * below the function (NDP_KIND_BUS records whose hardware ID is a child's
 * device ID: ndis_package_find_kind's bus is the function's own, a PCI
 * ID), read and admitted as ndis_package_find_kind admits a device's
 * package, in package-name order (stable across boots), at most cap. Two of
 * them naming the same devnode ID contradict each other as two packages
 * of one kind on a function do: neither is returned. */
unsigned ndis_package_child_buses(const struct pci_func *p,struct ndis_child_bus_package *out,unsigned cap)
{
    struct storage *s=storage_get();
    if(!p || !out || !cap || !s || !s->ready || s->stopped) return 0;
    for(unsigned i=0;i<cap;i++) out[i].package=0;
    struct search { struct package_reader reader;struct vfs_find find;struct fat_entry entry; };
    struct search *q=desktop_buffer_alloc(sizeof(*q),MM_IO_REQUEST);
    if(!q) return 0;
    memset(q,0,sizeof(*q));unsigned found=0;bool failed=false;struct ndp_manifest *m=0;
    if(vfs_table_init(&s->vfs,&q->reader.table,2)) goto done;
    char pattern[180];
    if(!catalog_idle(&q->reader,true) || !folder_path(pattern,sizeof(pattern),"C:",FOLDER_ID_DRIVERS,"*")) failed=true;
    int e=failed?-FS_ENOENT:vfs_find_first(&q->reader.table,pattern,FAT_ATTR_DIR|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM,&q->find,&q->entry);
    unsigned scanned=0;
    while(!failed && !e && scanned++<4096) {
        const char *name=q->entry.name;size_t n=strlen(name);
        if(m) { ndis_package_release(m);m=0; }
        if((q->entry.attr&FAT_ATTR_DIR) && ndp_component(name) && n<64 &&
           !(n>=6 && !strncmp(name+n-6,".stage",7)) && !(n>=7 && !strncmp(name+n-7,".remove",8)) &&
           folder_path(q->reader.directory,sizeof(q->reader.directory),"C:",FOLDER_ID_DRIVERS,name) &&
           (m=package_load(&q->reader)) && ndp_manifest_valid(m) && m->enabled && !strncmp(name,m->package,sizeof(m->package)) &&
           m->tail.kind==NDP_KIND_BUS && ndp_child_id(m->hardware_id) && match_device(&m->device,p,NDP_KIND_BUS)) {
            char candidate[240];
            ksnprintf(candidate,sizeof(candidate),NDP_ROOT "/%s/%s",name,m->files[m->binary].name);
            if(service_deleted(&q->reader))
                klog("[ndis] package %s not loaded: its driver service was deleted by another driver installation",name);
            else if(ndis_package_admit(candidate,m->files[m->binary].hash,p,m->seal)) {
                int same=-1;
                for(unsigned k=0;k<found;k++) if(!strncmp(out[k].package->hardware_id,m->hardware_id,sizeof(m->hardware_id))) same=(int)k;
                if(same>=0) {
                    klog("[ndis] bus packages %s and %s are both installed on device %s; neither starts",out[same].package->package,name,m->hardware_id);
                    ndis_package_release(out[same].package);
                    for(unsigned k=(unsigned)same;k+1<found;k++) out[k]=out[k+1];
                    out[--found].package=0;
                } else {
                    unsigned at=found;
                    while(at && strncmp(out[at-1].package->package,m->package,sizeof(m->package))>0) at--;
                    if(at>=cap || found==cap) klog("[ndis] bus package %s: the host holds %u child bus drivers; not loaded",name,cap);
                    else {
                        for(unsigned k=found;k>at;k--) out[k]=out[k-1];
                        out[at].package=m;memcpy(out[at].path,candidate,sizeof(candidate));m=0;found++;
                    }
                }
            }
        }
        e=vfs_find_next(&q->reader.table,&q->find,&q->entry);
    }
    if(e && e!=-FS_ENOENT && e!=-FS_ENOTDIR) failed=true;
    if(!failed && !catalog_idle(&q->reader,false)) failed=true;
    vfs_table_destroy(&q->reader.table);
 done:desktop_buffer_free(q,sizeof(*q),MM_IO_REQUEST);ndis_package_release(m);
    if(failed) { for(unsigned k=0;k<found;k++) { ndis_package_release(out[k].package);out[k].package=0; }found=0; }
    return found;
}
/* Round 30: the first of them (package.h). */
int ndis_package_protocol_for(const struct ndp_manifest *adapter,struct ndp_manifest **protocol,char path[240],
                              struct ndp_manifest **virtual_package)
{
    if(!protocol || !path || !virtual_package) return 0;
    *protocol=*virtual_package=0;
    struct ndis_protocol_package list[NDIS_BIND_PROTOCOLS];
    unsigned n=ndis_package_protocols_for(adapter,list,NDIS_BIND_PROTOCOLS);
    for(unsigned k=1;k<n;k++) { ndis_package_release(list[k].protocol);ndis_package_release(list[k].virtual_package); }
    if(!n) return 0;
    *protocol=list[0].protocol;*virtual_package=list[0].virtual_package;memcpy(path,list[0].path,240);return 1;
}
int ndis_package_read_file(const struct ndp_manifest *m,unsigned index,void *out,uint32_t bytes)
{
    struct storage *s=storage_get();
    if(!m || !out || !ndp_manifest_valid(m) || index>=m->file_count || bytes!=m->files[index].bytes ||
       !s || !s->ready || s->stopped) return 0;
    struct package_reader *r=desktop_buffer_alloc(sizeof(*r),MM_IO_REQUEST);if(!r) return 0;
    memset(r,0,sizeof(*r));int ok=0;
    if(vfs_table_init(&s->vfs,&r->table,2)) goto done;
    if(folder_path(r->directory,sizeof(r->directory),"C:",FOLDER_ID_DRIVERS,m->package)) {
        size_t at=0,got=0;
        while(at<bytes && !read_package(r,m->files[index].name,(uint32_t)at,(uint8_t *)out+at,bytes-at,&got) && got && got<=bytes-at) at+=got;
        if(at==bytes) {
            uint8_t digest[32],extra;sha256(out,bytes,digest);
            ok=!memcmp(digest,m->files[index].hash,32) &&
                !read_package(r,m->files[index].name,bytes,&extra,1,&got) && !got;
        }
    }
    vfs_table_destroy(&r->table);
 done:desktop_buffer_free(r,sizeof(*r),MM_IO_REQUEST);return ok;
}
/* Windows compatibility folder (config/native-layout-folders.json ID 77). */
#define FOLDER_ID_COMPAT_WINDOWS 77u
int ndis_package_driver_file(const struct ndp_manifest *m,const char *relative,uint32_t offset,
                             void *out,uint32_t bytes,uint32_t *size)
{
    struct storage *s=storage_get();
    if(!m || !relative || !size || (bytes && !out) || !ndp_manifest_valid(m) || !s || !s->ready || s->stopped) return -EIO;
    struct package_reader *r=desktop_buffer_alloc(sizeof(*r),MM_IO_REQUEST);if(!r) return -EIO;
    memset(r,0,sizeof(*r));int e=-EIO;char path[240];
    if(vfs_table_init(&s->vfs,&r->table,2)) goto done;
    const char *package_name=0;
    bool nested=false;
    for(const char *c=relative;*c;c++) if(*c=='\\') nested=true;
    if(!nested) for(unsigned i=0;i<m->file_count;i++) {
        const char *a=m->files[i].name,*b=relative;
        while(*a && *b && (*a|32)==(*b|32)) { a++;b++; }
        if(!*a && !*b) { package_name=m->files[i].name;break; }
    }
    char leaf[220];
    if(package_name) {
        if(!folder_path(path,sizeof(path),"C:",FOLDER_ID_DRIVERS,m->package) || strlen(path)+strlen(package_name)+2>sizeof(path)) goto close;
        size_t n=strlen(path);path[n]='\\';memcpy(path+n+1,package_name,strlen(package_name)+1);
    } else if(ksnprintf(leaf,sizeof(leaf),"SYSTEM32\\DRIVERS\\%s",relative)>=(int)sizeof(leaf) ||
              !folder_path(path,sizeof(path),"C:",FOLDER_ID_COMPAT_WINDOWS,leaf)) goto close;
    int fd=vfs_open(&r->table,path,VFS_READ,VFS_DENY_WRITE,0);
    if(fd<0) { e=fd==-FS_ENOENT || fd==-FS_ENOTDIR?-ENOENT:-EIO;goto close; }
    uint64_t end=0,position=0;size_t got=0;
    e=vfs_seek(&r->table,fd,0,VFS_SEEK_END,&end)?-EIO:0;
    if(!e && end>UINT32_MAX) e=-EIO;
    if(!e) *size=(uint32_t)end;
    if(!e && bytes && ((uint64_t)offset+bytes>end || vfs_seek(&r->table,fd,offset,VFS_SEEK_SET,&position) ||
       vfs_read(&r->table,fd,out,bytes,&got) || got!=bytes)) e=-EIO;
    if(vfs_close(&r->table,fd)) e=-EIO;
 close:vfs_table_destroy(&r->table);
 done:desktop_buffer_free(r,sizeof(*r),MM_IO_REQUEST);return e;
}
/* fx-ndis round 33 (agent E, lead decision 6; isa_kernel.h): the enabled
 * Net miniport packages installed on non-PCI devices (package.h
 * ndp_device_nonpci), each read and verified as the components are
 * (component_usable: no removal pending, its service not deleted, every
 * file against its hashes), in directory order, at most cap. */
unsigned ndis_package_nonpci(struct ndis_nonpci_package *out,unsigned cap)
{
    struct storage *s=storage_get();
    if(!out || !cap || !s || !s->ready || s->stopped) return 0;
    for(unsigned i=0;i<cap;i++) out[i].package=0;
    struct search { struct package_reader reader;struct vfs_find find;struct fat_entry entry; };
    struct search *q=desktop_buffer_alloc(sizeof(*q),MM_IO_REQUEST);
    if(!q) return 0;
    memset(q,0,sizeof(*q));unsigned found=0;bool failed=false;struct ndp_manifest *m=0;
    if(vfs_table_init(&s->vfs,&q->reader.table,2)) goto done;
    char pattern[180];
    if(!catalog_idle(&q->reader,true) || !folder_path(pattern,sizeof(pattern),"C:",FOLDER_ID_DRIVERS,"*")) failed=true;
    else {
        int e=vfs_find_first(&q->reader.table,pattern,FAT_ATTR_DIR|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM,&q->find,&q->entry);
        unsigned scanned=0;
        while(!e && scanned++<4096 && found<cap) {
            const char *name=q->entry.name;size_t n=strlen(name);
            if(m) { ndis_package_release(m);m=0; }
            if((q->entry.attr&FAT_ATTR_DIR) && ndp_component(name) && n<64 &&
               !(n>=6 && !strncmp(name+n-6,".stage",7)) && !(n>=7 && !strncmp(name+n-7,".remove",8)) &&
               folder_path(q->reader.directory,sizeof(q->reader.directory),"C:",FOLDER_ID_DRIVERS,name) &&
               (m=package_load(&q->reader)) && ndp_manifest_valid(m) && m->enabled && !strncmp(name,m->package,sizeof(m->package)) &&
               m->tail.kind==NDP_KIND_MINIPORT && ndp_device_nonpci(&m->device) && component_usable(&q->reader,m)) {
                out[found].package=m;
                ksnprintf(out[found].path,sizeof(out[found].path),NDP_ROOT "/%s/%s",name,m->files[m->binary].name);
                m=0;found++;
            }
            e=vfs_find_next(&q->reader.table,&q->find,&q->entry);
        }
        if(e && e!=-FS_ENOENT && e!=-FS_ENOTDIR) failed=true;
        if(!catalog_idle(&q->reader,false)) failed=true;
    }
    vfs_table_destroy(&q->reader.table);
 done:desktop_buffer_free(q,sizeof(*q),MM_IO_REQUEST);ndis_package_release(m);
    if(failed) { for(unsigned k=0;k<found;k++) { ndis_package_release(out[k].package);out[k].package=0; } found=0; }
    return found;
}
