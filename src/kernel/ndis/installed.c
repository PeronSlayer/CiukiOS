/* fx-ndis: installed INF -> blocked ring-3 host -> functional admission.
 * No vendor payload, evidence table or ring-0 foreign call.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "installed.h"
#include "native.h"
#include "activation.h"
#include "probe.h"
#include "package.h"
#include "netif.h"
#include "fence.h"
#include "config_store.h"
#include "bus.h"
#include "execution.h"
#include "../../../sdk/private/system_ansi.h"
#include "../../../sdk/private/ndis_names.h"
#include <ciuki/kernel.h>
#include <ciuki/kpages.h>
#include <ciuki/kmod.h>
#include <ciuki/desktop.h>
#include <ciuki/keyed_attempt.h>
#include <ciuki/system_settings.h>
#include <ciuki/net_control.h>
#include <ciuki/cpu.h>
/* The SYSTEM store is absent from small host lifecycle fixtures. */
extern int sysvc_pack_recover(char reason[160]) __attribute__((weak));
/* fx-ndis round 21 (lead decision 1): NdisWriteConfiguration's record. */
extern int sysvc_pack_config_store(const char *,const uint8_t[32],const void *,size_t) __attribute__((weak));
extern int sysvc_pack_config_load(const char *,const uint8_t[32],void *,size_t,size_t *) __attribute__((weak));
#define IMAGE_BASE 0x10000000u
#define RUNTIME_BASE 0x20000000u
struct installed {
    struct ndis_native native;
    struct ntimage image;
    struct ndis_flag_table flags;
    struct ndis_flag_workspace workspace;
    struct ndp_manifest *package;   /* fx-ndis round 14: a record of its own length (ndis_package_find) */
    struct ndis_activation activation;
    struct kattempt_key attempt;
    struct pci_func pci;
    char path[240],owner[32],reason[80];
    char display_name[384];
    unsigned index;
    int claims[7*NDIS_TEAM_MEMBERS];gen_t generations[7*NDIS_TEAM_MEMBERS];unsigned claim_count;   /* round 32: members' too */
    uint32_t probe_token;
    uint64_t fault_retry,config_retry;
    uint8_t peer_mac[6],peer_ip[4],frame[NDIS_RING_FRAME];
    /* fx-ndis round 24: export-driver records (network-owned pages, reused
     * by a later start of this adapter while no image of theirs is loaded). */
    struct ndis_native_module *module[NDIS_HOST_MODULES];
    bool prepared,claimed,control_busy,fault_marked,config_blocked,bus_config_blocked;
    /* fx-ndis round 26 (lead decision 3): the WDM bus package installed on
     * this function (package is then the NDIS package of its child), its
     * PnP sequence (network-owned, kept with the adapter), and the
     * miniport's DriverEntry arguments, held until the child is bound. */
    struct ndp_manifest *bus_package;
    char bus_path[240];
    struct ndis_bus_host *bus_host;
    uint32_t mp_driver,mp_path;
    bool bus_ready;
    /* fx-ndis round 27 (lead decision 3): a bus package installed without a
     * child package: package is then the bus package itself, its driver
     * the host's image, and the bus runs alone (its children wait for a
     * driver, as Windows shows them). */
    bool bus_only;
    /* fx-ndis round 32 (bus.h "Round 32"): the bus packages installed on
     * devnodes below the function (ndis_package_child_buses), their images
     * loaded with the modules (child_bus_plan) and registered with the bus
     * host (ndis_bus_add_driver) as the function drivers of the devnodes
     * they match. */
    struct ndis_child_bus_package child_bus[NDIS_BUS_CHILD_PACKAGES];
    unsigned child_bus_count;
    /* fx-ndis round 30 (Intel ANS stage (b)): the installed protocol package
     * that binds this adapter (package_kernel.c ndis_package_protocol_for)
     * and the virtual-miniport package of the same driver image. Its image
     * loads into this host with the export drivers; its DriverEntry runs
     * once the adapter's miniport runs and is published (NetCfg binds a
     * protocol to a started adapter), then the binding engine binds it.
     * protocol_phase: 0 none, 1 loaded, 2 DriverEntry running, 3 entered,
     * 4 failed (the adapter keeps running, as a protocol whose DriverEntry
     * fails does not load on Windows). */
    /* Round 31 (lead decision 2): every protocol that binds, up to the
     * binding engine's limit (package_kernel.c ndis_package_protocols_for),
     * each a component of its own (ndis_services.h component[i]): its own
     * module, DriverEntry, DRIVER_OBJECT, wrapper, service key, virtual
     * package and written-value record (config_blocked). DriverEntries run
     * one at a time, in that order. */
    /* Round 32 (hot binding): phase 5 removing (ndis_native_component_
     * remove runs); remove: the refresh found its package removed, disabled
     * or replaced. components_dirty: an install, removal or enable
     * happened (rescan); the worker compares the running components with
     * the installed ones and loads or removes the difference at once. */
    struct installed_component {
        struct ndp_manifest *package,*virtual_package;
        char path[240];
        uint32_t token;uint64_t due;
        uint8_t phase;
        bool config_blocked,remove;
    } component[NDIS_BIND_PROTOCOLS];
    unsigned component_count;
    bool components_dirty;
    /* fx-ndis round 32 (agent H, F's decision 1): a bus package installed on
     * a devnode below this running function, to load into the host (its
     * image, its registration with the bus, a tree walk for its devnode). */
    bool child_buses_dirty;
    /* fx-ndis round 32 (teams, round 31 lead decision 1): the physical
     * adapters whose protocol per-binding keys ("binding/<adapter>"
     * UpperBindings) name one virtual miniport form a team, started in one
     * host: the first eligible function (PCI order) is the leader and runs
     * the host; each other member's record points to it (leader) and holds
     * its index in the leader's native.member[]. team_name: the virtual
     * miniport "\Device\{GUID}" the team was formed on. */
    struct installed *leader;
    unsigned member_index;
    struct installed *team[NDIS_TEAM_MEMBERS-1];
    unsigned team_count;
    char team_name[NDIS_BIND_NAME];
};
static struct installed *installed[NDIS_HOST_MAX];
static struct task *worker;
static uint32_t generation=1;
static bool same(const struct pci_func *a,const struct pci_func *b)
{ return a && b && a->bus==b->bus && a->dev==b->dev && a->fn==b->fn; }
static void reason(struct installed *s,const char *text)
{ ksnprintf(s->reason,sizeof(s->reason),"%s",text); }
static bool previous(void *ctx)
{
    struct installed *s=ctx;struct kattempt_status status;
    /* A previous-boot open marker skips the very next boot, before CKA1's
     * general two-failure policy. Explicit Enable may clear that history. */
    return !kattempt_bound() || kattempt_status(&s->attempt,&status) || status.open || status.held || kattempt_held(&s->attempt);
}
/* Round 32 (teams): the group is one isolation unit, so its start opens
 * (and its success clears) the attempt record of every member function: a
 * hang of the group host leaves each member's record open, and the next
 * boot skips each of them (ndis_installed_start forms the group from the
 * functions whose records are clear). */
static int begin(void *ctx)
{
    struct installed *s=ctx;
    const uint32_t context=g_current && !strncmp(g_current->name,"kmod",5)?KATTEMPT_CTX_WORKER:KATTEMPT_CTX_DRIVERS_INIT;
    if(kattempt_begin(&s->attempt,context)) return 0;
    for(unsigned k=0;k<s->team_count;k++) if(kattempt_begin(&s->team[k]->attempt,context)) return 0;
    return 1;
}
static int clear(void *ctx)
{
    struct installed *s=ctx;int ok=kattempt_clear(&s->attempt,false)==0;
    for(unsigned k=0;k<s->team_count;k++) ok=kattempt_clear(&s->team[k]->attempt,false)==0 && ok;
    return ok;
}
static void stop(void *ctx,const char *why)
{
    struct installed *s=ctx;struct ndis_native *n=&s->native;reason(s,why);
    if(n->host.state==NDIS_HOST_LIVE) ndis_host_stop(&n->host,why,0,0,ndis_execution_now());
    else if(s->claimed) {
        uint16_t before,after;(void)ndis_pci_disable(&s->pci,&before,&after);
        for(unsigned k=0;k<s->team_count;k++) (void)ndis_pci_disable(&s->team[k]->pci,&before,&after);   /* round 32: members */
        for(unsigned i=0;i<s->claim_count;i++) (void)registry_quarantine(s->claims[i],s->generations[i]);
        ndis_native_retain_memory(n);
    } else if(s->prepared) (void)ndis_native_discard(n);
    if(n->netif) { n->netif->running=n->netif->ready=false;n->netif->quarantined=true;n->netif->reason=s->reason;net_state_changed(); }
}
static void wake(void *ctx) { (void)ctx; /* bounded worker polling; never starts a raw task */ }
static void tx_done(void *ctx,uint32_t token,int status)
{
    struct installed *s=ctx;
    if(token==s->probe_token) { s->probe_token=0;ndis_activation_packet(&s->activation,true,status==0); }
}
static int claim(struct installed *s,enum res_type type,uint32_t base,uint32_t bytes,bool shared)
{
    if(!bytes || bytes>UINT32_MAX-base || s->claim_count==sizeof(s->claims)/sizeof(s->claims[0])) return -1;
    int c=registry_claim(type,base,base+bytes,s->owner,shared);if(c<0) return -1;
    const struct resource *r=registry_get((unsigned)c);if(!r) return -1;
    unsigned i=s->claim_count++;s->claims[i]=c;s->generations[i]=r->generation;
    return registry_activate(c,r->generation)?-1:c;
}
static int parameters(struct installed *s)
{
    struct ndis_services *out=&s->native.ndis;
    for(unsigned i=0;i<s->package->parameter_count;i++) {
        struct ndp_value_view p;uint32_t type,bytes;
        if(!ndp_value_at(s->package,i,&p)) return 0;
        if(strncmp(p.key,"adapter/",128) || p.type==NDP_PRIVATE_KEY) continue;
        /* Registry metadata need not have an NDIS parameter representation.
         * These stored types return ordinary failure if the driver reads them;
         * their mere presence is not an initialization failure. */
        if(!ndis_config_type(p.type)) continue;
        /* A string longer than a UNICODE_STRING has no NDIS form: reading
         * it fails, as on Windows; it does not fail the adapter. */
        if(!ndp_value_valid(p.type,p.data,p.bytes)) return 0;
        (void)ndis_config_measure(&p,&type,&bytes);
    }
    out->parameters=s->package;s->native.services.parameters=s->package;
    /* Round 31 (lead decision 2): the components, known before the written
     * values are restored (each protocol's own record, restore_config). */
    for(unsigned c=0;c<NDIS_BIND_PROTOCOLS;c++)
        out->component[c]=(struct ndis_component){c<s->component_count?s->component[c].package:0,c<s->component_count?s->component[c].virtual_package:0,0,0,0,false,false};
    out->component_count=s->component_count;out->component_entry=0;
    s->native.services.bus_parameters=s->bus_package;                  /* round 27: the bus driver's own service key */
    return 1;
}
static int instance_name(struct installed *s)
{
    struct ndis_native *n=&s->native;
    unsigned length=(unsigned)strlen(s->package->name);
    if(!length || length>=sizeof(s->package->name)) return 0;
    uint8_t data[8+sizeof(s->package->name)*2]={0};
    size_t produced,required;
    if(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),s->package->name,length+1,data+8,sizeof(data)-8,
        &produced,&required)!=CIUKI_ANSI_OK) return 0;
    uint32_t at=ndis_nt_pool(&n->nt,0,8+(length+1)*2,0x7369644e);
    if(!at) return 0;
    pe_put16(data,(uint16_t)(length*2));pe_put16(data+2,(uint16_t)((length+1)*2));pe_put32(data+4,at+8);
    if(!n->nt.ops.write(n,at,data,8+(length+1)*2)) { (void)ndis_nt_free(&n->nt,at);return 0; }
    if(n->ndis.instance_string && !ndis_nt_free(&n->nt,n->ndis.instance_string)) return 0;
    n->ndis.instance_string=at;return 1;
}
/* fx-ndis round 20: a relocation table larger than the workspace's initial
 * array grows into network-owned pages for the load (flags.h). */
static void *workspace_allocate(void *ctx,uint32_t bytes) { (void)ctx;return desktop_buffer_alloc(bytes,MM_NET); }
static void workspace_release(void *ctx,void *p,uint32_t bytes) { (void)ctx;desktop_buffer_free(p,bytes,MM_NET); }
/* fx-ndis round 21 (lead decision 1): the values the driver wrote in an
 * earlier boot, read before DriverEntry/MiniportInitialize as Windows'
 * NdisReadConfiguration finds them in the adapter's key. No record is the
 * first boot; an unreadable store (not an absent or invalid record) blocks
 * this boot's persistence, so a later write never replaces values that
 * could not be read. A restore that runs out of memory fails the start. */
/* Round 28 (lead decision 5): with a child bound, the bus package's own
 * record first (the bus driver's service-key values), then the child
 * package's; a round-27 child record's "bus/" entries fill only what the
 * bus record lacks, and the next store moves them to the bus record. */
static int restore_part(struct installed *s,const struct ndp_manifest *m,unsigned part,void *record,bool *blocked)
{
    size_t bytes=0;
    int e=sysvc_pack_config_load(m->package,m->seal,record,NDIS_CONFIG_RECORD_MAX,&bytes);
    if(!e) return ndis_native_config_restore_part(&s->native,part,m->seal,record,bytes);
    if(e!=-ENOENT) { *blocked=true;klog("[ndis] %s: written configuration of %s unreadable (%d); kept for this boot only",s->owner,m->package,e); }
    return 1;
}
static int restore_config(struct installed *s)
{
    if(!sysvc_pack_config_load) {
        s->config_blocked=s->bus_config_blocked=true;
        for(unsigned c=0;c<s->component_count;c++) s->component[c].config_blocked=true;
        return 1;
    }
    void *record=desktop_buffer_alloc(NDIS_CONFIG_RECORD_MAX,MM_NET);
    if(!record) return 0;
    int ok=!s->bus_package || restore_part(s,s->bus_package,NDIS_CONFIG_PART_BUS,record,&s->bus_config_blocked);
    /* Round 31 (lead decision 5): each protocol's own record before the
     * adapter's, so a round-30 adapter record's moved values fill only what
     * the protocol's lacks. */
    for(unsigned c=0;ok && c<s->component_count;c++)
        if(s->component[c].package) ok=restore_part(s,s->component[c].package,NDIS_CONFIG_PART_COMPONENT(c),record,&s->component[c].config_blocked);
    if(ok) ok=restore_part(s,s->package,NDIS_CONFIG_PART_OWN,record,&s->config_blocked);
    desktop_buffer_free(record,NDIS_CONFIG_RECORD_MAX,MM_NET);
    return ok;
}
/* The worker makes newer written values durable, at most once a second per
 * adapter; a busy store (a package transaction, an admission reader) is
 * retried, a removed or replaced package ends it. */
static void persist_part(struct installed *s,const struct ndp_manifest *m,unsigned part,bool *blocked)
{
    struct ndis_native *n=&s->native;
    const uint32_t sequence=ndis_native_config_part_sequence(n,part,false);
    if(*blocked || sequence==ndis_native_config_part_sequence(n,part,true)) return;
    /* Re-keying adds at most 4 bytes per bus value; each value costs more
     * than that in config_write_bytes, so twice the bound holds the record. */
    size_t cap=NDIS_CONFIG_HEADER+32+(size_t)n->config_write_bytes*(part==NDIS_CONFIG_PART_BUS?2u:1u),bytes=0;   /* a component's keys shrink */
    if(cap>NDIS_CONFIG_RECORD_MAX) cap=NDIS_CONFIG_RECORD_MAX;
    uint8_t *record=desktop_buffer_alloc((uint32_t)cap,MM_NET);
    if(!record) return;
    int e=ndis_native_config_record_part(n,part,m->seal,record,cap,&bytes)?
        sysvc_pack_config_store(m->package,m->seal,record,bytes):-EINVAL;
    desktop_buffer_free(record,(uint32_t)cap,MM_NET);
    if(!e) ndis_native_config_part_persisted(n,part,sequence);
    else if(e==-ESTALE || e==-EINVAL) { *blocked=true;klog("[ndis] %s: written configuration of %s not kept (%d)",s->owner,m->package,e); }
}
static void persist_config(struct installed *s,uint64_t now)
{
    struct ndis_native *n=&s->native;
    const bool own=n->config_sequence!=n->config_persisted,bus=s->bus_package && n->config_bus_sequence!=n->config_bus_persisted;
    bool component=false;
    for(unsigned c=0;c<s->component_count;c++)
        component|=s->component[c].package && n->config_component_sequence[c]!=n->config_component_persisted[c];
    if(!sysvc_pack_config_store || (!own && !bus && !component) || now<s->config_retry) return;
    s->config_retry=now>UINT64_MAX-1000000?UINT64_MAX:now+1000000;
    /* Round 28 (lead decision 5): the bus driver's values in the bus
     * package's record, the rest in the host package's. */
    if(bus) persist_part(s,s->bus_package,NDIS_CONFIG_PART_BUS,&s->bus_config_blocked);
    /* Round 31 (lead decision 5): each protocol's values in its own record. */
    for(unsigned c=0;c<s->component_count;c++)
        if(s->component[c].package) persist_part(s,s->component[c].package,NDIS_CONFIG_PART_COMPONENT(c),&s->component[c].config_blocked);
    if(own) persist_part(s,s->package,NDIS_CONFIG_PART_OWN,&s->config_blocked);
}
/* fx-ndis round 24: the export drivers the driver imports (NVIDIA's
 * NVNRM.SYS, NVSNPU.SYS), loaded into the same host first as Windows'
 * MiResolveImageReferences loads them (ReactOS 0.4.15 ntoskrnl/mm/ARM3/
 * sysldr.c): each file from the installed package, else
 * <Windows>\SYSTEM32\DRIVERS (ndis_package_driver_file, where the INF's
 * CopyFiles put it), read once and kept until the host's images are loaded. */
struct module_files {
    const struct ndp_manifest *package,*bus;unsigned count; /* round 26: the bus package's files too */
    const struct ndp_manifest *protocol[NDIS_BIND_PROTOCOLS];unsigned protocols;   /* round 30/31: the protocols' */
    const struct ndp_manifest *child_bus[NDIS_BUS_CHILD_PACKAGES];unsigned child_buses;   /* round 32: the child buses' */
    struct { char name[NDIS_MODULE_NAME];void *file;uint32_t bytes; } file[NDIS_HOST_MODULES*2];
};
static int module_fetch(void *ctx,const char *module,const void **file,uint32_t *bytes)
{
    struct module_files *m=ctx;char name[NDIS_MODULE_NAME];
    if(!ndis_module_name(module,name)) return 0;
    for(unsigned i=0;i<m->count;i++) if(!strncmp(m->file[i].name,name,NDIS_MODULE_NAME)) {
        *file=m->file[i].file;*bytes=m->file[i].bytes;return 1;
    }
    uint32_t size=0;
    const struct ndp_manifest *from=m->package;
    if(m->count==NDIS_HOST_MODULES*2) return 0;
    if(ndis_package_driver_file(from,name,0,0,0,&size) || !size) {
        size=0;from=m->bus;
        if(!from || ndis_package_driver_file(from,name,0,0,0,&size) || !size) {
            from=0;
            for(unsigned k=0;k<m->protocols && !from;k++) {
                size=0;
                if(m->protocol[k] && !ndis_package_driver_file(m->protocol[k],name,0,0,0,&size) && size) from=m->protocol[k];
            }
            for(unsigned k=0;k<m->child_buses && !from;k++) {             /* round 32 */
                size=0;
                if(m->child_bus[k] && !ndis_package_driver_file(m->child_bus[k],name,0,0,0,&size) && size) from=m->child_bus[k];
            }
            if(!from) return 0;
        }
    }
    if(size>NDIS_IMAGE_LIMIT) return 0;
    void *data=desktop_buffer_alloc(size,MM_NET);
    if(!data) return 0;
    uint32_t got=0;
    if(ndis_package_driver_file(from,name,0,data,size,&got) || got!=size) { desktop_buffer_free(data,size,MM_NET);return 0; }
    memcpy(m->file[m->count].name,name,NDIS_MODULE_NAME);m->file[m->count].file=data;m->file[m->count].bytes=size;m->count++;
    *file=data;*bytes=size;return 1;
}
static void module_files_free(struct module_files *m)
{ for(unsigned i=0;i<m->count;i++) desktop_buffer_free(m->file[i].file,m->file[i].bytes,MM_NET);m->count=0; }
/* Round 26: with a bus package, the bus driver loads first as a module
 * (its own export drivers before it), then the miniport's export drivers
 * not loaded already: one kernel address space holds them all. */
static int bus_plan(struct installed *s,const void *bus_file,uint32_t bus_bytes,struct module_files *files,struct ndis_module_plan *plan)
{
    struct ndis_module_plan own;const char *why=0;
    const char *bus_name=s->bus_package->files[s->bus_package->binary].name;
    if(!ndis_module_plan(bus_name,bus_file,bus_bytes,module_fetch,files,&own,&why)) {
        klog("[ndis] %s: bus driver import %s not loaded (%s)",s->owner,own.failed,why?why:"module-plan");return 0;
    }
    char name[NDIS_MODULE_NAME];
    if(!ndis_module_name(bus_name,name) || own.count+1u+plan->count>NDIS_HOST_MODULES-1u) return 0;
    struct ndis_module_plan merged=own;
    memcpy(merged.name[merged.count++],name,NDIS_MODULE_NAME);
    for(unsigned i=0;i<plan->count;i++) {
        bool present=false;
        for(unsigned j=0;j<merged.count;j++) if(!strncmp(merged.name[j],plan->name[i],NDIS_MODULE_NAME)) present=true;
        if(present) continue;
        if(merged.count>=NDIS_HOST_MODULES-1u) return 0;
        memcpy(merged.name[merged.count++],plan->name[i],NDIS_MODULE_NAME);
    }
    *plan=merged;return 1;
}
/* Round 30 (stage (b)): the protocol driver's image after every other
 * module, its own export drivers not loaded already before it. A protocol
 * whose image cannot be planned is not loaded; the adapter still starts. */
static int protocol_plan(struct installed *s,unsigned c,const void *file,uint32_t bytes,struct module_files *files,struct ndis_module_plan *plan)
{
    struct ndis_module_plan own,merged=*plan;const char *why=0;char name[NDIS_MODULE_NAME],primary[NDIS_MODULE_NAME];
    const struct ndp_manifest *pm=s->component[c].package;
    const char *protocol_name=pm->files[pm->binary].name;
    if(!ndis_module_name(protocol_name,name) || !ndis_module_name(s->package->files[s->package->binary].name,primary) ||
       !strncmp(name,primary,NDIS_MODULE_NAME)) return 0;
    for(unsigned i=0;i<plan->count;i++) if(!strncmp(plan->name[i],name,NDIS_MODULE_NAME)) return 0;
    if(!ndis_module_plan(protocol_name,file,bytes,module_fetch,files,&own,&why)) {
        klog("[ndis] %s: protocol import %s not loaded (%s)",s->owner,own.failed,why?why:"module-plan");return 0;
    }
    for(unsigned i=0;i<own.count;i++) {
        bool present=false;
        for(unsigned j=0;j<merged.count;j++) if(!strncmp(merged.name[j],own.name[i],NDIS_MODULE_NAME)) present=true;
        if(present) continue;
        if(merged.count>=NDIS_HOST_MODULES-1u) return 0;
        memcpy(merged.name[merged.count++],own.name[i],NDIS_MODULE_NAME);
    }
    if(merged.count>=NDIS_HOST_MODULES-1u) return 0;
    memcpy(merged.name[merged.count++],name,NDIS_MODULE_NAME);
    *plan=merged;return 1;
}
/* fx-ndis round 32: each child bus package's image after the modules
 * planned so far, its own export drivers not loaded already before it (one
 * kernel address space holds them all, as round 26's bus driver). A package
 * whose image cannot be planned is not loaded: the devnodes it matches have
 * no driver (Device Manager's code 28), the host starts. */
static void child_bus_plan(struct installed *s,struct module_files *files,struct ndis_module_plan *plan)
{
    for(unsigned k=0;k<s->child_bus_count;k++) {
        const struct ndp_manifest *m=s->child_bus[k].package;
        struct ndis_module_plan own,merged=*plan;const char *why=0;const void *data=0;uint32_t size=0;char name[NDIS_MODULE_NAME];
        bool ok=m && ndis_module_name(m->files[m->binary].name,name) && module_fetch(files,name,&data,&size) &&
                ndis_module_plan(m->files[m->binary].name,data,size,module_fetch,files,&own,&why);
        for(unsigned i=0;ok && i<=own.count;i++) {
            const char *module=i<own.count?own.name[i]:name;bool present=false;
            for(unsigned j=0;j<merged.count;j++) if(!strncmp(merged.name[j],module,NDIS_MODULE_NAME)) present=true;
            if(present) continue;
            if(merged.count>=NDIS_HOST_MODULES-1u) ok=false;
            else memcpy(merged.name[merged.count++],module,NDIS_MODULE_NAME);
        }
        if(ok) *plan=merged;
        else klog("[ndis] %s: bus driver %s for device %s not loaded (%s)",s->owner,m?m->service:"?",m?m->hardware_id:"?",why?why:"module-plan");
    }
}
/* fx-ndis round 32: register each loaded child bus driver with the bus
 * host (its image among the host's modules), after ndis_bus_host_begin. */
static void child_bus_drivers(struct installed *s)
{
    struct ndis_native *n=&s->native;
    for(unsigned k=0;k<s->child_bus_count;k++) {
        const struct ndp_manifest *m=s->child_bus[k].package;const struct ntimage *image=0;char name[NDIS_MODULE_NAME],label[128];
        if(!m || !ndis_module_name(m->files[m->binary].name,name)) continue;
        for(unsigned i=0;i<n->module_count;i++) if(n->modules[i] && !strncmp(n->modules[i]->name,name,NDIS_MODULE_NAME)) image=&n->modules[i]->image;
        ksnprintf(label,sizeof(label),"%s",m->name);
        if(!image || ndis_bus_add_driver(&s->bus_host->bus,m->hardware_id,image->pe.base,image->pe.size,image->pe.base+image->pe.entry,
                                         m->service,label)<0)
            klog("[ndis] %s: bus driver %s for device %s not registered",s->owner,m->service,m->hardware_id);
    }
}
static int modules_plan(struct installed *s,const void *file,uint32_t bytes,struct module_files *files,
                        struct ndis_native_module_source *sources,unsigned *count,const void *bus_file,uint32_t bus_bytes,
                        void *const *protocol_file,const uint32_t *protocol_bytes)
{
    struct ndis_module_plan plan;const char *why=0;*count=0;
    if(!ndis_module_plan(s->package->files[s->package->binary].name,file,bytes,module_fetch,files,&plan,&why)) {
        klog("[ndis] %s: export driver %s not loaded (%s)",s->owner,plan.failed,why?why:"module-plan");return 0;
    }
    if(s->bus_package && !bus_plan(s,bus_file,bus_bytes,files,&plan)) return 0;
    child_bus_plan(s,files,&plan);                                     /* round 32 */
    for(unsigned c=0;c<s->component_count;c++) {
        struct installed_component *k=&s->component[c];
        if(!k->package) continue;
        struct ndis_module_plan saved=plan;
        if(protocol_file[c] && protocol_plan(s,c,protocol_file[c],protocol_bytes[c],files,&plan)) k->phase=1;
        else { plan=saved;k->phase=4;klog("[ndis] %s: protocol %s not loaded",s->owner,k->package->service); }
    }
    for(unsigned i=0;i<plan.count;i++) {
        if(s->module[i] && s->module[i]->image.loaded) return 0;       /* still held by a retained host */
        if(!s->module[i] && !(s->module[i]=desktop_buffer_alloc(sizeof(*s->module[i]),MM_NET))) return 0;
        memset(s->module[i],0,sizeof(*s->module[i]));
        const void *data;uint32_t size;
        char bus_name[NDIS_MODULE_NAME],protocol_name[NDIS_MODULE_NAME];int from=-1;
        for(unsigned c=0;c<s->component_count && from<0;c++) {
            const struct ndp_manifest *pm=s->component[c].package;
            if(s->component[c].phase==1 && ndis_module_name(pm->files[pm->binary].name,protocol_name) &&
               !strncmp(protocol_name,plan.name[i],NDIS_MODULE_NAME)) from=(int)c;
        }
        if(s->bus_package && ndis_module_name(s->bus_package->files[s->bus_package->binary].name,bus_name) &&
           !strncmp(bus_name,plan.name[i],NDIS_MODULE_NAME)) { data=bus_file;size=bus_bytes; }
        else if(from>=0) { data=protocol_file[from];size=protocol_bytes[from]; }
        else if(!module_fetch(files,plan.name[i],&data,&size)) return 0;
        sources[i]=(struct ndis_native_module_source){plan.name[i],data,size,s->module[i]};
    }
    *count=plan.count;return 1;
}
/* MmCallDllInitialize: DllInitialize(RegistryPath) of each export driver
 * that exports one, dependencies first, at PASSIVE_LEVEL in the host before
 * the driver's DriverEntry, RegistryPath "\Registry\Machine\System\
 * CurrentControlSet\Services\<base name without extension>" (freed after
 * the call, as the loader frees it). A failure status fails the start, as
 * it fails the importer's load on Windows; no answer within 2 s is a hang. */
/* Round 32: mask selects the modules (bit i: modules[i]); hot: a load into
 * the running host, where a failure status fails only that load (the
 * caller unloads it, as MmLoadSystemImage unloads an export driver whose
 * DllInitialize fails) instead of the start. */
static int modules_initialize_mask(struct installed *s,uint32_t mask,bool hot);
static int modules_initialize(struct installed *s) { return modules_initialize_mask(s,UINT32_MAX,false); }
static int modules_initialize_mask(struct installed *s,uint32_t mask,bool hot)
{
    struct ndis_native *n=&s->native;
    for(unsigned i=0;i<n->module_count;i++) {
        if(!n->modules[i] || !(mask&(1u<<i))) continue;
        const struct ntimage *image=&n->modules[i]->image;
        uint32_t routine=ntimage_dll_initialize(image);
        if(!routine) continue;
        char key[128],base[NDIS_MODULE_NAME];uint16_t text[128];size_t units,required;
        memcpy(base,n->modules[i]->name,NDIS_MODULE_NAME);
        for(char *c=base;*c;c++) if(*c=='.') { *c=0;break; }
        ksnprintf(key,sizeof(key),"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\%s",base);
        if(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),key,strlen(key)+1,text,sizeof(text),&units,&required)!=CIUKI_ANSI_OK) return 0;
        uint32_t path=ndis_nt_pool(&n->nt,0,8+(uint32_t)units,0x7273644cu),token=0,status=0;   /* 'Ldsr' */
        struct ndis_nt_string string={(uint16_t)(units-2),(uint16_t)units,path+8};
        if(!path || !n->nt.ops.write(n,path,&string,8) || !n->nt.ops.write(n,path+8,text,(uint32_t)units) ||
           !ndis_native_enqueue(n,NDIS_HOST_LIFECYCLE,routine,1,&path,ndis_execution_now(),&token)) return 0;
        uint64_t end=ndis_execution_now()+2000000;bool done=false;
        while(!done && ndis_host_live(&n->host) && ndis_execution_now()<end) {
            ndis_native_poll(n);done=ndis_native_take_result(n,n->host.generation,token,&status);
            if(!done) task_sleep_ms(1);
        }
        if(!done) {
            if(ndis_host_live(&n->host)) ndis_host_stop(&n->host,"dll-initialize-hang",0,routine,ndis_execution_now());
            return 0;
        }
        (void)ndis_nt_free(&n->nt,path);
        if(status&0x80000000u) {
            klog("[ndis] %s: %s DllInitialize failed (%x)",s->owner,n->modules[i]->name,status);
            if(!hot) ndis_host_stop(&n->host,"dll-initialize-failed",0,routine,ndis_execution_now());
            return 0;
        }
    }
    return 1;
}
/* fx-ndis round 26 (lead decision 3): the bus driver's PnP sequence in
 * the host, before the child's miniport (bus.h ndis_bus_host_*): its image
 * is the module the bus package names, the function's resources the list
 * NdisMQueryAdapterResources would give a miniport of the function. */
static int bus_begin(struct installed *s,uint32_t driver,uint32_t path)
{
    struct ndis_native *n=&s->native;const struct ntimage *image=0;char name[NDIS_MODULE_NAME];
    const struct ndp_manifest *bus=s->bus_only?s->package:s->bus_package;
    if(s->bus_only) image=&s->image;                                   /* round 27: the bus driver is the host's image */
    else {
        if(!ndis_module_name(bus->files[bus->binary].name,name)) return 0;
        for(unsigned i=0;i<n->module_count;i++) if(n->modules[i] && !strncmp(n->modules[i]->name,name,NDIS_MODULE_NAME)) image=&n->modules[i]->image;
    }
    uint8_t partial[128];
    unsigned bytes=image?n->ndis.ops.resources(n->ndis.ops.context,partial,sizeof(partial)):0;
    if(!bytes || bytes>sizeof(partial)) return 0;
    if(!s->bus_host && !(s->bus_host=kpages_alloc_owner(sizeof(*s->bus_host),MM_NET))) return 0;
    struct ndis_bus_ops ops;ndis_native_bus_ops(n,&ops);
    if(!ndis_bus_host_begin(s->bus_host,&n->services,&n->ndis,&ops,image->pe.base,image->pe.size,image->pe.base+image->pe.entry,
                            bus->service,partial,bytes,s->pci.bus)) return 0;
    n->bus_host=s->bus_host;s->mp_driver=driver;s->mp_path=path;s->bus_ready=false;
    child_bus_drivers(s);                                              /* round 32 */
    reason(s,"starting_bus_driver");return 1;
}
/* DriverEntry's arguments: a DRIVER_OBJECT for the image and its
 * RegistryPath, the driver's service key, as the NT I/O manager passes them
 * (fx-ndis round 20; ZwOpenKey serves that view). Round 30: also for a
 * protocol driver's image loaded as a module. */
static int driver_arguments(struct installed *s,const struct ntimage *image,const char *service,uint32_t *driver,uint32_t *path)
{
    struct ndis_native *n=&s->native;
    char key[160];uint16_t text[160];size_t units,required;
    ksnprintf(key,sizeof(key),"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\%s",service);
    if(!service[0] || ciuki_ansi_to_utf16(ciuki_system_ansi_page(),key,strlen(key)+1,text,sizeof(text),&units,&required)!=CIUKI_ANSI_OK)
        return 0;
    *driver=ndis_nt_pool(&n->nt,0,168,0x7369644e);*path=ndis_nt_pool(&n->nt,0,8+(uint32_t)units,0x7369644e);
    struct ndis_nt_string string={(uint16_t)(units-2),(uint16_t)units,*path+8};
    uint8_t object[168]={0};pe_put16(object,4);pe_put16(object+2,sizeof(object));
    pe_put32(object+12,image->pe.base);pe_put32(object+16,image->pe.size);pe_put32(object+44,image->pe.base+image->pe.entry);
    ndis_nt_driver_dispatch_init(&n->services,object);       /* round 26: IopInvalidDeviceRequest, as the I/O manager */
    return *driver && *path && n->nt.ops.write(n,*driver,object,sizeof(object)) && n->nt.ops.write(n,*path,&string,8) &&
           n->nt.ops.write(n,*path+8,text,(uint32_t)units);
}
static int start(void *ctx)
{
    struct installed *s=ctx;struct ndis_native *n=&s->native;
    uint32_t bytes=s->package->files[s->package->binary].bytes;
    void *file=desktop_buffer_alloc(bytes,MM_NET);if(!file) return 0;
    uint32_t used=ndis_net_resident_pages();
    uint32_t remaining=used<NDIS_NET_BUDGET_PAGES?(NDIS_NET_BUDGET_PAGES-used)*4096u:0;
    n->memory.flag_table=&s->flags;n->memory.flag_workspace=&s->workspace;
    s->workspace.context=s;s->workspace.allocate=workspace_allocate;s->workspace.release=workspace_release;
    struct module_files *files=desktop_buffer_alloc(sizeof(*files),MM_NET);
    struct ndis_native_module_source sources[NDIS_HOST_MODULES];unsigned module_count=0;
    if(files) {
        memset(files,0,sizeof(*files));files->package=s->package;files->bus=s->bus_package;
        for(unsigned c=0;c<s->component_count;c++) files->protocol[c]=s->component[c].package;
        files->protocols=s->component_count;
        for(unsigned k=0;k<s->child_bus_count;k++) files->child_bus[k]=s->child_bus[k].package;   /* round 32 */
        files->child_buses=s->child_bus_count;
    }
    /* Round 30: each protocol driver's image, read from its own package. */
    void *protocol_file[NDIS_BIND_PROTOCOLS]={0};uint32_t protocol_bytes[NDIS_BIND_PROTOCOLS]={0};
    for(unsigned c=0;c<s->component_count;c++) {
        struct installed_component *k=&s->component[c];k->phase=0;
        protocol_bytes[c]=k->package?k->package->files[k->package->binary].bytes:0;
        protocol_file[c]=protocol_bytes[c]?desktop_buffer_alloc(protocol_bytes[c],MM_NET):0;
        if(protocol_file[c] && !ndis_package_read_file(k->package,k->package->binary,protocol_file[c],protocol_bytes[c])) {
            desktop_buffer_free(protocol_file[c],protocol_bytes[c],MM_NET);protocol_file[c]=0;
        }
    }
    /* Round 26: the bus driver's image, read from its own package. */
    const uint32_t bus_bytes=s->bus_package?s->bus_package->files[s->bus_package->binary].bytes:0;
    void *bus_file=bus_bytes?desktop_buffer_alloc(bus_bytes,MM_NET):0;
    int ok=files && (!s->bus_package || (bus_file && ndis_package_read_file(s->bus_package,s->bus_package->binary,bus_file,bus_bytes))) &&
        ndis_package_read_file(s->package,s->package->binary,file,bytes) && generation!=UINT32_MAX &&
        modules_plan(s,file,bytes,files,sources,&module_count,bus_file,bus_bytes,protocol_file,protocol_bytes) &&
        ndis_native_prepare(n,&s->image,file,bytes,s->path,generation++,remaining,IMAGE_BASE,RUNTIME_BASE,sources,module_count);
    if(files) { module_files_free(files);desktop_buffer_free(files,sizeof(*files),MM_NET); }
    if(bus_file) desktop_buffer_free(bus_file,bus_bytes,MM_NET);
    for(unsigned c=0;c<s->component_count;c++) if(protocol_file[c]) desktop_buffer_free(protocol_file[c],protocol_bytes[c],MM_NET);
    desktop_buffer_free(file,bytes,MM_NET);if(!ok) return 0;
    s->prepared=true;n->worker_context=s;n->wake_worker=wake;n->complete_tx=tx_done;
    /* Round 32: each component's image slot (its hot removal walks and
     * unloads from it). */
    for(unsigned c=0;c<NDIS_BIND_PROTOCOLS;c++) {
        n->component_module[c]=-1;
        const struct ndp_manifest *pm=c<s->component_count?s->component[c].package:0;char name[NDIS_MODULE_NAME];
        if(!pm || s->component[c].phase!=1 || !ndis_module_name(pm->files[pm->binary].name,name)) continue;
        for(unsigned i=0;i<n->module_count;i++) if(n->modules[i] && !strncmp(n->modules[i]->name,name,NDIS_MODULE_NAME)) n->component_module[c]=(int8_t)i;
    }
    memset(&n->hot,0,sizeof(n->hot));
    /* Claims become active before any decode/port grant. Hardware is still
     * bus-master-disabled; no driver's code has executed. */
    int irq=claim(s,RES_IRQ,s->pci.irq_line,1,true);if(irq<0) return 0;
    s->claimed=true;
    uint32_t va=0x80000000u;unsigned grant=0;
    /* Round 32 (teams): the members' functions are claimed by the same
     * owner (a member on another line claims that line) and their BARs
     * join the host's ranges; f 0 is the leader's own function. */
    n->member_count=0;
    for(unsigned f=0;f<=s->team_count;f++) {
        const struct pci_func *fp=f?&s->team[f-1]->pci:&s->pci;
        for(unsigned bar=0;bar<6;bar++) {
            uint32_t extent=pci_bar_bytes(fp,bar);if(!extent) continue;
            bool io=!!(fp->bar[bar]&1);uint32_t base=fp->bar[bar]&(io?~3u:~15u);
            if(!base || (io && (base>=65536 || extent>65536-base))) return 0;
            if(io && n->host.port_count>=sizeof(n->host.ports)/sizeof(n->host.ports[0])) return 0;
            int c=claim(s,io?RES_PORT:RES_MMIO,base,extent,false);if(c<0) return 0;
            const struct resource *r=registry_get((unsigned)c);
            if(io) {
                unsigned j=n->host.port_count++;n->host.ports[j]=(struct arch_io_range){base,base+extent};
                n->port_claim[j]=c;n->port_generation[j]=r->generation;
            } else {
                if((base&4095) || (extent&4095) || extent>0xb0000000u-va || grant>=NDIS_HOST_MAPS ||
                   !ndis_user_grant_bar(&n->memory,grant,c,r->generation,base,extent)) return 0;
                n->memory.grant[grant++].view.va=va;va+=extent;
            }
        }
        if(!f) continue;
        int line=irq;gen_t line_generation=s->generations[0];
        if(fp->irq_line!=s->pci.irq_line) {
            line=claim(s,RES_IRQ,fp->irq_line,1,true);if(line<0) return 0;
            line_generation=s->generations[s->claim_count-1];
        }
        if(!ndis_native_member_join(n,fp,line,line_generation)) {
            klog("[ndis] %s: team member %u:%u.%u could not join",s->owner,fp->bus,fp->dev,fp->fn);return 0;
        }
        s->team[f-1]->member_index=f-1;reason(s->team[f-1],"team_member_starting");
    }
    if(!ndis_native_pci_decode(n,false) || !ndis_native_pci_intx_mask(n,true)) return 0;
    struct ndis_channel_shared *shared=P2V(n->runtime_physical+n->shared_address-n->runtime_base);
    if(!ndis_native_bind(n,n->task,&s->image,s->index,irq,s->generations[0],s->owner,n->memory.generation,
        n->host.dispatcher,n->host.dispatch_stack[NDIS_HOST_DEPTH-1],NDIS_DISPATCH_STACK_BYTES,shared,true) || !parameters(s) || !instance_name(s)) return 0;
    /* Round 27: a bus package alone runs only its bus driver. */
    if(s->bus_only) return restore_config(s) && modules_initialize(s) && bus_begin(s,0,0);
    uint32_t driver,path;
    if(!driver_arguments(s,&s->image,s->package->service,&driver,&path)) return 0;
    if(!restore_config(s)) return 0;
    if(!modules_initialize(s)) return 0;
    if(s->bus_package) return bus_begin(s,driver,path);
    reason(s,"initializing");return ndis_native_miniport_start(n,driver,path);
}
/* fx-ndis round 27 (lead decisions 3 and 4): the bus driver's bring-up and
 * enumeration, then, in Windows' order, the child's miniport DriverEntry,
 * NDIS's AddDevice on the child PDO, the child's START (with the
 * post-start pass), and MiniportInitialize. A bus problem is not a hang:
 * the attempt closes, the device shows the problem and the host stops. A
 * child's problem (no child package, no matching child, a conflict, a
 * failed START or post-start state, a failed DriverEntry or
 * MiniportInitialize) keeps the bus running (2: NDIS_ACT_BUS) and shows
 * the child's problem, as Windows does. */
static void child_reason(struct installed *s)
{
    const struct ndis_bus_host *h=s->bus_host;
    ksnprintf(s->reason,sizeof(s->reason),"bus_running_child_problem_%u:%s",(unsigned)h->child_problem,
              h->child_reason?h->child_reason:"unknown");
}
static int bus_step(struct installed *s)
{
    struct ndis_native *n=&s->native;struct ndis_bus_host *h=s->bus_host;
    int r=ndis_bus_host_poll(h,ndis_execution_now(),s->bus_only?NULL:s->package->hardware_id);
    if(r==-EAGAIN) return 0;
    if(r==-ENODEV && h->state==NDIS_BUS_HOST_CHILD_PROBLEM) { child_reason(s);return 2; }
    if(r==-ENODEV) {
        if(s->activation.attempt && clear(s)) s->activation.attempt=false;
        ksnprintf(s->reason,sizeof(s->reason),"bus_device_problem_%u:%s",(unsigned)h->problem,h->reason?h->reason:"unknown");
        return -1;
    }
    if(r) return -1;
    if(h->state==NDIS_BUS_HOST_READY) {
        s->bus_ready=true;reason(s,"initializing");
        return ndis_mp_initialize(&n->miniport)?0:-1;
    }
    if(h->state!=NDIS_BUS_HOST_ENUMERATED) return 0;
    if(h->child==NDIS_BUS_NO_CHILD) { child_reason(s);return 2; }
    struct ndis_miniport *m=&n->miniport;
    if(m->state==NDIS_MP_NEW) {
        m->hold_initialize=true;reason(s,"starting_child_driver");
        return ndis_native_miniport_start(n,s->mp_driver,s->mp_path)?0:-1;
    }
    if(m->entry_failed) {
        if(!ndis_bus_host_child_failed(h,NDIS_PNP_PROBLEM_FAILED_DRIVER_ENTRY,"driver-entry-failed")) return -1;
        child_reason(s);return 2;
    }
    if(!m->entry_done) return 0;
    if(!ndis_bus_host_attach(h)) return -1;
    /* Setup's registry values of the installed child (IoGetDeviceProperty). */
    n->services.child.name=s->package->name;n->services.child.class_name=s->package->class_name;
    n->services.child.class_guid=s->package->class_guid;
    if(!ndis_bus_host_child_start(h)) return -1;
    reason(s,"starting_child_device");return 0;
}
static int initialized(void *ctx)
{
    struct installed *s=ctx;ndis_native_poll(&s->native);
    if(!ndis_host_live(&s->native.host) || s->native.miniport.state==NDIS_MP_FAILED) return -1;
    if((s->bus_package || s->bus_only) && !s->bus_ready) return bus_step(s);
    if(s->bus_package && s->native.miniport.init_failed) {
        if(!ndis_bus_host_child_failed(s->bus_host,NDIS_PNP_PROBLEM_FAILED_START,"initialize-failed")) return -1;
        child_reason(s);return 2;
    }
    return s->native.miniport.state==NDIS_MP_RUNNING;
}
/* fx-ndis round 32 (agent H, E's decision 2): Disable of a team's first
 * adapter removes that adapter alone, as Windows removes one device's stack
 * (its protocols unbound, MiniportHalt; upper.h ndis_upper_first_disable):
 * the group's host, its claims and its other adapters stay. Bounded as a
 * protocol unbind (NDIS_BIND_PENDING_US) plus the halt; a halt that does not
 * finish is a hang (the activation's fault path stops the group). Enable
 * runs MiniportInitialize again on the adapter's block. */
static int team_first_admin(struct installed *s,bool enabled)
{
    struct ndis_native *n=&s->native;
    const bool feeds=ndis_native_first_feeds(n);
    s->control_busy=true;
    if(!enabled && n->netif && feeds) { n->netif->running=false;n->netif->administratively_down=true;n->netif->reason="disabled";net_state_changed(); }
    uint64_t end=ndis_execution_now()+NDIS_BIND_PENDING_US+2000000;int ok=0;
    while(ndis_host_live(&n->host) && ndis_execution_now()<end) {
        if(enabled?ndis_native_first_disable(n,false):
           (ndis_native_first_disable(n,true) && n->miniport.state==NDIS_MP_STOPPED && !n->upper.published)) { ok=1;break; }
        ndis_native_poll(n);task_sleep_ms(1);
    }
    ok=ok && ndis_host_live(&n->host);
    n->miniport.admin_disabled=ok && !enabled;s->control_busy=false;
    if(ok && enabled && n->netif && feeds) { n->netif->administratively_down=false;n->netif->reason="ndis_running";net_state_changed(); }
    reason(s,ok?(enabled?"running":"disabled"):"admin_failed");return ok;
}
static int admin(void *ctx,bool enabled)
{
    struct installed *s=ctx;struct ndis_native *n=&s->native;
    if(s->control_busy || !ndis_host_live(&n->host)) return 0;
    if(s->team_count && n->upper.live && n->upper.member_count) return team_first_admin(s,enabled);
    s->control_busy=true;n->miniport.admin_transition=true;
    if(n->netif) n->netif->stopping=true;
    uint64_t end=ndis_execution_now()+2000000;bool pending=true;
    while(pending && ndis_execution_now()<end && ndis_host_live(&n->host)) {
        ndis_native_poll(n);pending=n->miniport.control.live;
        for(unsigned i=0;i<NDIS_RING_SLOTS;i++) pending|=n->miniport.tx[i].live;
        if(pending) task_sleep_ms(1);
    }
    uint32_t filter=enabled?9u:0u;
    int ok=!pending && ndis_mp_oid(&n->miniport,true,0x1010e,&filter,4);
    while(ok && n->miniport.control.live && ndis_execution_now()<end && ndis_host_live(&n->host)) { ndis_native_poll(n);task_sleep_ms(1); }
    ok=ok && !n->miniport.control.live && n->miniport.control.status==NDIS_SUCCESS && ndis_host_live(&n->host);
    n->miniport.admin_disabled=!enabled;n->miniport.admin_transition=false;s->control_busy=false;
    if(ok && n->netif) { n->netif->running=enabled;n->netif->administratively_down=!enabled;n->netif->stopping=false;n->netif->reason=enabled?"ndis_running":"disabled";net_state_changed(); }
    reason(s,ok?(enabled?"running":"disabled"):"admin_failed");return ok;
}
/* Learn a real ARP peer, then ask for its address with SPA=0 (no guessed local
 * IPv4 address). Only the matching reply and final TX completion pass. */
static void probe(struct installed *s)
{
    struct ndis_native *n=&s->native;unsigned length=0;
    int r=ndis_channel_receive(&n->channel,s->frame,&length);if(r<0) { ndis_activation_fault(&s->activation,"ndis-ring-validation");return; }
    if(!r) return;
    if(s->activation.attempt) {
        if(ndis_arp_checked(s->frame,length,n->miniport.address,s->peer_mac,s->peer_ip))
            ndis_activation_packet(&s->activation,false,true);
        return;
    }
    if(!ndis_arp_peer(s->frame,length,n->miniport.address,s->peer_mac,s->peer_ip) ||
       !ndis_activation_probe(&s->activation,ndis_execution_now())) return;
    /* The copied, validated ARP already proves this miniport's RX path.
     * Admission still waits for final completion of the outgoing probe;
     * a peer choosing not to reply is not a NIC fault. */
    ndis_activation_packet(&s->activation,false,true);
    ndis_arp_probe(s->frame,n->miniport.address,s->peer_ip);
    if(ndis_channel_send(&n->channel,s->frame,60,&s->probe_token)!=1) ndis_activation_fault(&s->activation,"ndis-probe-submit");
}
static void persist_fault(struct installed *s,uint64_t now)
{
    if(s->activation.state!=NDIS_ACT_FAILED || s->activation.attempt || s->fault_marked || now<s->fault_retry) return;
    /* A transient storage failure must not permanently lose the runtime
     * marker. Retry at most once per second, only from passive context. */
    s->fault_marked=begin(s);
    s->fault_retry=now>UINT64_MAX-1000000?UINT64_MAX:now+1000000;
}
/* Round 28: a running bus's re-enumeration after IoInvalidateDeviceRelations
 * (bus.h ndis_bus_host_service). A fault stops the host as every other one;
 * the bound child vanishing (a surprise removal of the network device) halts
 * the miniport and removes the bus in order, as NDIS halts an adapter whose
 * device is surprise-removed, and Device Manager shows the reason. 1 when
 * the host left its state. */
static int bus_service(struct installed *s)
{
    if(!s->bus_host || s->control_busy) return 0;
    int r=ndis_bus_host_service(s->bus_host,ndis_execution_now());
    if(r==-EIO) { ndis_activation_fault(&s->activation,"ndis-bus-reenumeration");return 1; }
    if(!r && s->bus_host->child_gone) {
        s->bus_host->child_gone=false;
        klog("[ndis] %s: the bus driver no longer reports the network device; stopping it",s->owner);
        if(!ndis_installed_service_stop(&s->pci)) reason(s,"child_device_gone");
        return 1;
    }
    return 0;
}
/* Round 30 (stage (b)): the protocol driver's DriverEntry, once the
 * adapter runs and is published, at PASSIVE_LEVEL in the host with its own
 * DRIVER_OBJECT and service key (Services\<its service>), its
 * NdisMInitializeWrapper answered with a wrapper of its own; its
 * configuration views are its package's (ndis_services.h
 * component[i].protocol, .virtual_package). A failure status leaves the
 * adapter running without it; no answer within NDIS_PROTOCOL_ENTRY_US is a
 * hang, contained as every host fault (the host stops; the attempt record
 * applies). The binding engine then binds it (binding.c). */
#define NDIS_PROTOCOL_ENTRY_US 5000000u
/* The root-enumerated virtual miniports of the intermediate driver above
 * this adapter: the device names its configuration lists as UpperBindings
 * under the protocol's per-binding key (Services\<protocol>\Parameters\
 * Adapters\<adapter>, the "binding/<adapter>" values of its record; the
 * DDK passthru sample's PtBindAdapter reads this value to name the virtual
 * miniport it initializes, and NetCfg or the driver's notify object writes
 * it). Each one is a devnode of the virtual package's driver that PnP
 * starts: the engine runs its MiniportInitialize once the driver asks for
 * it (NdisIMInitializeDeviceInstanceEx). Without an installed virtual
 * package no devnode has a driver and none starts. Returns the count. */
static unsigned root_instances(struct installed *s,unsigned c)
{
    struct ndis_native *n=&s->native;const struct ndp_manifest *m=s->component[c].package;unsigned started=0;
    if(!m || !s->component[c].virtual_package || strncmp(n->upper.name,"\\Device\\",8) || !n->upper.name[8]) return 0;
    char key[8+NDIS_BIND_NAME];ksnprintf(key,sizeof(key),"binding/%s",n->upper.name+8);
    for(unsigned i=0;i<m->parameter_count;i++) {
        struct ndp_value_view v;
        if(!ndp_value_at(m,i,&v) || (v.type!=NDP_STRING && v.type!=NDP_MULTI_STRING) || !v.bytes || v.data[v.bytes-1] ||
           !ciuki_ndis_ansi_compare(v.key,key,0) || !ciuki_ndis_ansi_compare(v.name,"UpperBindings",0)) continue;
        for(uint32_t at=0;at<v.bytes && v.data[at];) {
            const char *name=(const char *)v.data+at;size_t length=strlen(name);at+=(uint32_t)length+1;
            if(length<9 || length>=NDIS_BIND_NAME || strncmp(name,"\\Device\\",8)) continue;
            (void)ndis_bind_instance_add(&n->binding,name,0);       /* already requested by the driver: kept */
            if(ndis_bind_instance_started(&n->binding,name,true)) started++;
            if(v.type==NDP_STRING) break;
        }
    }
    return started;
}
/* Round 31 (lead decision 2): the components' DriverEntries one at a time,
 * in their order (the wrapper NdisMInitializeWrapper hands out is the
 * running component's): the one entering is polled, else the next loaded
 * one starts. Returns whether a component still has to enter. */
static bool protocol_step(struct installed *s)
{
    struct ndis_native *n=&s->native;
    int c=-1;
    for(unsigned i=0;i<s->component_count && c<0;i++) if(s->component[i].phase==2) c=(int)i;
    for(unsigned i=0;i<s->component_count && c<0;i++) if(s->component[i].phase==1) c=(int)i;
    if(c<0) return false;
    struct installed_component *k=&s->component[c];const struct ndp_manifest *m=k->package;
    struct ndis_component *nc=&n->ndis.component[c];
    if(k->phase==1) {
        const struct ntimage *image=0;char name[NDIS_MODULE_NAME];uint32_t driver=0,path=0,args[2];
        const int slot=n->component_module[c];                       /* round 32: set when its image loaded */
        if(slot>=0 && (unsigned)slot<n->module_count && n->modules[slot]) image=&n->modules[slot]->image;
        else if(ndis_module_name(m->files[m->binary].name,name))
            for(unsigned i=0;i<n->module_count;i++) if(n->modules[i] && !strncmp(n->modules[i]->name,name,NDIS_MODULE_NAME)) image=&n->modules[i]->image;
        if(!image || !driver_arguments(s,image,m->service,&driver,&path)) { k->phase=4;klog("[ndis] %s: protocol %s not started",s->owner,m->service);return true; }
        args[0]=driver;args[1]=path;n->ndis.component_entry=(unsigned)c+1;nc->driver=driver;   /* round 31: NdisMRegisterDevice, DriverUnload */
        if(!ndis_native_enqueue(n,NDIS_HOST_LIFECYCLE,image->pe.base+image->pe.entry,2,args,ndis_execution_now(),&k->token)) {
            n->ndis.component_entry=0;k->phase=4;return true;
        }
        k->due=ndis_execution_now()+NDIS_PROTOCOL_ENTRY_US;k->phase=2;return true;
    }
    uint32_t status=0;
    if(ndis_native_take_result(n,n->host.generation,k->token,&status)) {
        n->ndis.component_entry=0;
        if(status&0x80000000u) {
            /* No unload follows a failed DriverEntry (the I/O manager unloads
             * only a loaded driver). */
            k->phase=4;nc->unload=0;klog("[ndis] %s: protocol %s DriverEntry failed (%x)",s->owner,m->service,status);return true;
        }
        k->phase=3;nc->entered=true;
        klog("[ndis] %s: protocol %s started, %u virtual miniport(s)",s->owner,m->service,root_instances(s,(unsigned)c));return true;
    }
    if(ndis_execution_now()>=k->due && ndis_host_live(&n->host)) {
        n->ndis.component_entry=0;k->phase=4;
        ndis_host_stop(&n->host,"protocol-driver-entry-hang",0,0,ndis_execution_now());
    }
    return true;
}
static bool protocols_pending(const struct installed *s)
{
    for(unsigned c=0;c<s->component_count;c++) if(s->component[c].phase==1 || s->component[c].phase==2) return true;
    return false;
}
/* ---- fx-ndis round 32 (hot binding) ----------------------------------
 * A protocol (or intermediate) driver installed, enabled, disabled, updated
 * or removed while its adapter's host runs takes effect at once, as on
 * Windows 2000/XP, whose NetCfg starts or stops the driver's service and
 * NDIS binds it (NdisRegisterProtocol: "NDIS calls ProtocolBindAdapter for
 * each adapter", Microsoft NdisRegisterProtocol; binding.c bind_pass) or
 * unbinds it (ProtocolUnbindAdapter for each binding, then ProtocolUnload,
 * then the driver unloads: native.h ndis_native_component_remove) without
 * a restart. Windows 98 asks for a restart after network component changes;
 * the lead's round-32 decision follows NDIS 5, which the pack's drivers
 * expect. The rescan after a package transaction marks every host
 * (components_dirty); the worker compares the components running with the
 * protocols the installed packages now bind (ndis_package_protocols_for):
 * a component whose package is gone, disabled or replaced (another seal) is
 * removed first, then each new one is loaded, one at a time. */
static bool same_record(const struct ndp_manifest *a,const struct ndp_manifest *b)
{
    if(!a || !b) return a==b;
    return !strncmp(a->package,b->package,sizeof(a->package)) && !memcmp(a->seal,b->seal,sizeof(a->seal));
}
static bool component_is(const struct installed_component *k,const struct ndis_protocol_package *p)
{ return k->package && same_record(k->package,p->protocol) && same_record(k->virtual_package,p->virtual_package); }
static void components_trim(struct installed *s)
{
    unsigned count=s->component_count;
    while(count && !s->component[count-1].package) count--;
    s->component_count=count;s->native.ndis.component_count=count;
}
/* Its image (and the export drivers it needs that the host lacks) into
 * the running host, their DllInitialize, its written values; then
 * protocol_step runs its DriverEntry. 0: not loaded (the host runs on). */
/* Round 32: an image (a protocol's, or agent H: a devnode bus package's)
 * and the export drivers it needs that the host lacks, loaded into the
 * running host with their DllInitialize; *slot its module slot, *loaded the
 * images loaded. 0: not loaded (the host runs on). */
static int image_hot_load(struct installed *s,const struct ndp_manifest *pm,bool protocol,unsigned *slot,unsigned *loaded)
{
    struct ndis_native *n=&s->native;
    const uint32_t bytes=pm->files[pm->binary].bytes;char name[NDIS_MODULE_NAME];
    if(!bytes || bytes>NDIS_IMAGE_LIMIT || !ndis_module_name(pm->files[pm->binary].name,name)) return 0;
    for(unsigned i=0;i<n->module_count;i++) if(n->modules[i] && !strncmp(n->modules[i]->name,name,NDIS_MODULE_NAME)) return 0;
    void *file=desktop_buffer_alloc(bytes,MM_NET);
    struct module_files *files=desktop_buffer_alloc(sizeof(*files),MM_NET);
    struct ndis_module_plan plan;struct ndis_native_module_source sources[NDIS_HOST_MODULES];
    struct ndis_native_module *records[NDIS_HOST_MODULES]={0};unsigned count=0,index[NDIS_HOST_MODULES];int ok=0;
    if(file && files && ndis_package_read_file(pm,pm->binary,file,bytes)) {
        memset(files,0,sizeof(*files));files->package=s->package;files->bus=s->bus_package;
        if(protocol) { files->protocol[0]=pm;files->protocols=1; } else { files->child_bus[0]=pm;files->child_buses=1; }
        const char *why=0;
        if(!ndis_module_plan(pm->files[pm->binary].name,file,bytes,module_fetch,files,&plan,&why))
            klog("[ndis] %s: %s import %s not loaded (%s)",s->owner,protocol?"protocol":"bus driver",plan.failed,why?why:"module-plan");
        else ok=1;
        /* Dependencies first, then the image; modules the host
         * holds already are shared, as one kernel address space shares them. */
        for(unsigned i=0;ok && i<=plan.count;i++) {
            const char *module=i<plan.count?plan.name[i]:name;bool present=false;
            for(unsigned j=0;j<n->module_count;j++) if(n->modules[j] && !strncmp(n->modules[j]->name,module,NDIS_MODULE_NAME)) present=true;
            if(present) continue;
            const void *data=file;uint32_t size=bytes;
            if((i<plan.count && !module_fetch(files,module,&data,&size)) || count==NDIS_HOST_MODULES ||
               !(records[count]=desktop_buffer_alloc(sizeof(struct ndis_native_module),MM_NET))) { ok=0;break; }
            sources[count]=(struct ndis_native_module_source){module,data,size,records[count]};count++;
        }
    }
    const uint32_t used=ndis_net_resident_pages();
    const uint32_t budget=used<NDIS_NET_BUDGET_PAGES?(NDIS_NET_BUDGET_PAGES-used)*4096u:0;
    if(ok) ok=count && ndis_native_modules_load(n,sources,count,budget,index);
    if(files) { module_files_free(files);desktop_buffer_free(files,sizeof(*files),MM_NET); }
    if(file) desktop_buffer_free(file,bytes,MM_NET);
    if(!ok) {
        for(unsigned i=0;i<count;i++) if(records[i]) desktop_buffer_free(records[i],sizeof(*records[i]),MM_NET);
        klog("[ndis] %s: %s %s could not be loaded into the running host",s->owner,protocol?"protocol":"bus driver",pm->service);return 0;
    }
    uint32_t mask=0;
    for(unsigned i=0;i<count;i++) {
        const unsigned at=index[i];
        if(s->module[at] && s->module[at]!=records[i]) desktop_buffer_free(s->module[at],sizeof(*s->module[at]),MM_NET);
        s->module[at]=records[i];
        if(i+1<count) mask|=1u<<at;
    }
    if(mask && !modules_initialize_mask(s,mask,true)) {
        if(!ndis_host_live(&n->host)) return 0;                           /* a DllInitialize hang stopped it */
        for(unsigned i=count;i--;) (void)ndis_native_module_unload(n,index[i]);
        klog("[ndis] %s: %s not loaded (an export driver's DllInitialize failed)",s->owner,pm->service);return 0;
    }
    *slot=index[count-1];*loaded=count;return 1;
}
/* fx-ndis round 32 (agent H, F's decision 1): a bus package installed on a
 * devnode below a function whose network child runs is loaded into the
 * running host at once, as Windows installs a driver on one devnode without
 * stopping its siblings: its image (image_hot_load), its registration with
 * the bus (ndis_bus_add_driver), then a tree walk (ndis_bus_host_walk:
 * DriverEntry, AddDevice on the devnode, START, BusRelations). Only devnodes
 * without a driver take one now; a package replacing or removing a running
 * devnode driver (refused while it runs: ndis_installed_devnode_busy) takes
 * effect when the host starts again. A load failure leaves the host
 * running; the package waits for the next start. */
static int ndis_installed_devnode_busy_of(struct installed *s,const char *id);
static void child_buses_hot(struct installed *s)
{
    if(!s->bus_host || !ndis_host_live(&s->native.host) || s->native.host.depth || s->bus_host->reenumerating) return;
    s->child_buses_dirty=false;
    struct ndis_child_bus_package now[NDIS_BUS_CHILD_PACKAGES];
    const unsigned n=ndis_package_child_buses(&s->pci,now,NDIS_BUS_CHILD_PACKAGES);
    bool added=false;
    for(unsigned k=0;k<n;k++) {
        bool loaded=false;
        for(unsigned j=0;j<s->child_bus_count;j++) if(same_record(s->child_bus[j].package,now[k].package)) loaded=true;
        if(loaded || s->child_bus_count>=NDIS_BUS_CHILD_PACKAGES || ndis_installed_devnode_busy_of(s,now[k].package->hardware_id)) {
            ndis_package_release(now[k].package);continue;
        }
        const struct ndp_manifest *m=now[k].package;unsigned slot=0,count=0;char label[128];
        if(!image_hot_load(s,m,false,&slot,&count)) { ndis_package_release(now[k].package);continue; }
        const struct ntimage *image=&s->native.modules[slot]->image;
        ciuki_ansi_label_utf8(m->name,sizeof(m->name),label,sizeof(label));
        if(ndis_bus_add_driver(&s->bus_host->bus,m->hardware_id,image->pe.base,image->pe.size,image->pe.base+image->pe.entry,m->service,label)<0) {
            (void)ndis_native_module_unload(&s->native,slot);ndis_package_release(now[k].package);continue;
        }
        s->child_bus[s->child_bus_count++]=now[k];added=true;
        klog("[ndis] %s: bus driver %s loaded into the running host for devnode %s",s->owner,m->service,m->hardware_id);
    }
    if(added && !ndis_bus_host_walk(s->bus_host)) s->child_buses_dirty=true;   /* the walk when the bus is idle */
}
static int component_load(struct installed *s,unsigned c,struct ndis_protocol_package *p)
{
    struct ndis_native *n=&s->native;unsigned slot=0,count=0;
    if(!image_hot_load(s,p->protocol,true,&slot,&count)) return 0;
    struct installed_component *k=&s->component[c];
    memset(k,0,sizeof(*k));
    k->package=p->protocol;k->virtual_package=p->virtual_package;memcpy(k->path,p->path,sizeof(k->path));
    p->protocol=p->virtual_package=0;                                      /* the component owns the records now */
    n->component_module[c]=(int8_t)slot;
    n->ndis.component[c]=(struct ndis_component){k->package,k->virtual_package,0,0,0,false,false};
    if(c>=s->component_count) s->component_count=c+1;
    n->ndis.component_count=s->component_count;
    n->config_component_sequence[c]=n->config_component_persisted[c]=0;
    void *record=sysvc_pack_config_load?desktop_buffer_alloc(NDIS_CONFIG_RECORD_MAX,MM_NET):0;
    if(!record || !restore_part(s,k->package,NDIS_CONFIG_PART_COMPONENT(c),record,&k->config_blocked)) k->config_blocked=true;
    if(record) desktop_buffer_free(record,NDIS_CONFIG_RECORD_MAX,MM_NET);
    k->phase=1;
    klog("[ndis] %s: protocol %s loaded into the running host (%u image(s))",s->owner,k->package->service,count);
    return 1;
}
static void components_refresh(struct installed *s)
{
    s->components_dirty=false;
    if(s->bus_only || !s->package) return;
    struct ndis_protocol_package list[NDIS_BIND_PROTOCOLS];
    memset(list,0,sizeof(list));
    const unsigned count=ndis_package_protocols_for(s->package,list,NDIS_BIND_PROTOCOLS);
    bool removing=false;
    for(unsigned c=0;c<s->component_count;c++) {
        struct installed_component *k=&s->component[c];bool listed=false;
        for(unsigned i=0;i<count && !listed;i++) listed=component_is(k,&list[i]);
        if(k->package && k->phase!=5 && !listed) { k->remove=true;removing=true; }
    }
    if(removing) s->components_dirty=true;                               /* the new ones after the removals */
    else for(unsigned i=0;i<count;i++) {
        bool loaded=false;
        for(unsigned c=0;c<s->component_count && !loaded;c++) loaded=component_is(&s->component[c],&list[i]);
        if(loaded) continue;
        unsigned slot=0;while(slot<NDIS_BIND_PROTOCOLS && s->component[slot].package) slot++;
        if(slot==NDIS_BIND_PROTOCOLS) { klog("[ndis] %s: protocol %s not loaded (binding engine limit)",s->owner,list[i].protocol->service);continue; }
        if(!component_load(s,slot,&list[i])) {
            if(!ndis_host_live(&s->native.host)) break;
            /* Known and failed, as a protocol whose load fails on Windows:
             * not retried until its package changes. */
            struct installed_component *k=&s->component[slot];memset(k,0,sizeof(*k));
            k->package=list[i].protocol;k->virtual_package=list[i].virtual_package;list[i].protocol=list[i].virtual_package=0;
            k->phase=4;s->native.component_module[slot]=-1;
            if(slot>=s->component_count) s->component_count=slot+1;
            s->native.ndis.component[slot]=(struct ndis_component){0};s->native.ndis.component_count=s->component_count;
            continue;
        }
        s->components_dirty=true;break;                                    /* the next after this one's DriverEntry */
    }
    for(unsigned i=0;i<count;i++) { ndis_package_release(list[i].protocol);ndis_package_release(list[i].virtual_package); }
}
static bool components_removing(const struct installed *s)
{
    for(unsigned c=0;c<s->component_count;c++) if(s->component[c].phase==5 || (s->component[c].package && s->component[c].remove)) return true;
    return false;
}
/* The host stopped while a component left it: the removal ends with the
 * host (its next start reads the installed packages again). */
static void component_abort(struct installed *s)
{
    for(unsigned c=0;c<s->component_count;c++) if(s->component[c].phase==5) { s->component[c].phase=4;s->control_busy=false; }
}
/* One step of the current removal (phase 5), or the start of the next. */
static void component_remove_step(struct installed *s)
{
    struct ndis_native *n=&s->native;int c=-1;
    for(unsigned i=0;i<s->component_count && c<0;i++) if(s->component[i].phase==5) c=(int)i;
    if(c<0) {
        for(unsigned i=0;i<s->component_count && c<0;i++) if(s->component[i].package && s->component[i].remove) c=(int)i;
        if(c<0 || s->control_busy) return;
        s->control_busy=true;s->component[c].phase=5;
        klog("[ndis] %s: protocol %s leaves the running host",s->owner,s->component[c].package->service);
    }
    struct installed_component *k=&s->component[c];
    int r=0;
    if(n->component_module[c]>=0 || n->ndis.component[c].entered) r=ndis_native_component_remove(n,(unsigned)c,ndis_execution_now());
    if(r==-EAGAIN) return;
    s->control_busy=false;
    if(r) { klog("[ndis] %s: protocol %s removal stopped the host (%d)",s->owner,k->package->service,r);return; }
    /* Its written values: made durable (its package may be gone: then the
     * store refuses them), then out of this host's store. */
    if(sysvc_pack_config_store) persist_part(s,k->package,NDIS_CONFIG_PART_COMPONENT(c),&k->config_blocked);
    ndis_native_config_part_clear(n,NDIS_CONFIG_PART_COMPONENT(c));
    klog("[ndis] %s: protocol %s removed from the running host",s->owner,k->package->service);
    ndis_package_release(k->package);ndis_package_release(k->virtual_package);
    memset(k,0,sizeof(*k));memset(&n->ndis.component[c],0,sizeof(n->ndis.component[c]));n->component_module[c]=-1;
    components_trim(s);
    s->components_dirty=true;
}
static void service(void *arg)
{
    (void)arg;
    for(;;) {
        for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
            struct installed *s=installed[i];if(!s) continue;
            persist_fault(s,ndis_execution_now());persist_config(s,ndis_execution_now());
            if(s->activation.state==NDIS_ACT_BUS) {                     /* round 27: the bus driver's DPCs and timers */
                ndis_native_poll(&s->native);
                if(!ndis_host_live(&s->native.host)) { ndis_activation_fault(&s->activation,"ndis-host-quarantined");continue; }
                bus_service(s);
                continue;
            }
            if(s->activation.state==NDIS_ACT_STARTING || s->activation.state==NDIS_ACT_TESTING ||
               s->activation.state==NDIS_ACT_READY || s->activation.state==NDIS_ACT_DISABLED) {
                ndis_native_poll(&s->native);
                if(!ndis_host_live(&s->native.host)) { component_abort(s);ndis_activation_fault(&s->activation,"ndis-host-quarantined");continue; }
                /* Round 32 (teams): a member's NdisMRemoveMiniport halts that
                 * adapter alone, reported stopped by its driver. */
                for(unsigned k=0;k<s->team_count;k++) {
                    struct ndis_miniport *m=ndis_native_member_miniport(&s->native,k);
                    if(m && m->remove_requested && m->state==NDIS_MP_RUNNING && ndis_native_member_disable(&s->native,k,true))
                        reason(s->team[k],"removed_by_driver");
                }
                if(s->native.miniport.remove_requested && !s->control_busy && s->activation.state!=NDIS_ACT_STARTING) {
                    /* NdisMRemoveMiniport: halt as a service stop does, then
                     * report the device stopped by its driver. */
                    if(!ndis_installed_service_stop(&s->pci)) reason(s,"removed_by_driver");
                    continue;
                }
                if(s->activation.state==NDIS_ACT_READY && bus_service(s)) continue;
                if(s->activation.state==NDIS_ACT_TESTING) { reason(s,"waiting_for_arp_check");probe(s); }
                ndis_activation_poll(&s->activation,ndis_execution_now());
                if(s->activation.state==NDIS_ACT_READY && !s->native.netif) {
                    s->native.bringup_passed=s->activation.tested;
                    if(!ndis_netif_publish(&s->native)) ndis_activation_fault(&s->activation,"ndis-netif-publish");
                    else reason(s,"running");
                }
                if(s->activation.state==NDIS_ACT_READY && s->native.netif && protocols_pending(s)) (void)protocol_step(s);
                /* Round 32 (hot binding): a removal in progress is driven to
                 * its end in every live state (an adapter stop waits for
                 * it); new protocols load into a running adapter. */
                else if(components_removing(s)) component_remove_step(s);
                else if(s->components_dirty && s->activation.state==NDIS_ACT_READY && s->native.netif && !s->control_busy)
                    components_refresh(s);
                else if(s->child_buses_dirty && s->activation.state==NDIS_ACT_READY && !s->control_busy) child_buses_hot(s);
                if(s->activation.state==NDIS_ACT_DISABLED) { unsigned bytes; (void)ndis_channel_receive(&s->native.channel,s->frame,&bytes); }
            }
        }
        task_sleep_ms(2);
    }
}
bool ndis_installed_replaceable(const struct pci_func *p)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && same(&installed[i]->pci,p)) {
        /* Round 32 (teams): a member's package is the group host's image. */
        if(installed[i]->leader) return ndis_installed_replaceable(&installed[i]->leader->pci);
        struct installed *s=installed[i];struct ndis_native *n=&s->native;
        /* Round 27: a bus running alone has no network function in flight;
         * a child package installs beside it (child_installed restarts it). */
        if(s->activation.state==NDIS_ACT_BUS && s->bus_only && !s->control_busy) return true;
        /* Round 28: a child with a problem (the bus runs, the child's
         * miniport is not running) is removable as Windows uninstalls a
         * problem devnode; child_removed restarts the bus alone. */
        if(s->activation.state==NDIS_ACT_BUS && !s->bus_only && !s->control_busy) return true;
        if(s->activation.state!=NDIS_ACT_DISABLED || s->control_busy || !ndis_host_live(&n->host) ||
           n->miniport.control.live || n->host.depth || n->host.count || n->host.irq_pending) return false;
        for(unsigned j=0;j<NDIS_RING_SLOTS;j++) if(n->miniport.tx[j].live || n->miniport.returns[j].live) return false;
        return true;
    }
    return false;
}
/* fx-ndis round 32 (agent H, F's decision 1): Windows changes one
 * devnode's driver without stopping the function's other devnodes. A bus
 * package for the devnode devnode_id is busy only while the host's control
 * path is busy, while a tree walk or re-enumeration runs, or while that
 * devnode is driven now (replacing its running driver removes its stack:
 * not done while it runs; the package takes effect when the host starts
 * again); a devnode without a driver, or no running host: not busy. */
static bool devnode_named(const struct ndis_bus_child *c,const char *id)
{
    if(c->device_ok && ciuki_ndis_ansi_compare(c->device_id,id,0)) return true;
    for(const char *h=c->hardware_ok?c->hardware_ids:0;h && *h && h<c->hardware_ids+sizeof(c->hardware_ids);h+=strlen(h)+1)
        if(ciuki_ndis_ansi_compare(h,id,0)) return true;
    return false;
}
static int ndis_installed_devnode_busy_of(struct installed *s,const char *devnode_id)
{
    if(s->control_busy) return 1;
    if(!ndis_host_live(&s->native.host) || !s->bus_host) return 0;
    const struct ndis_bus *b=&s->bus_host->bus;
    if(b->walking || s->bus_host->reenumerating) return 1;
    for(unsigned k=0;k<b->children;k++) {
        const struct ndis_bus_child *c=&b->child[k];
        if(!c->removed && !c->gone && c->driver && devnode_named(c,devnode_id)) return 1;
    }
    return 0;
}
int ndis_installed_devnode_busy(const struct pci_func *p,const char *devnode_id)
{
    if(!p || !devnode_id || !devnode_id[0]) return 1;
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && same(&installed[i]->pci,p)) {
        return ndis_installed_devnode_busy_of(installed[i]->leader?installed[i]->leader:installed[i],devnode_id);
    }
    return 0;
}
/* Round 27: a child package installed while its bus runs alone starts the
 * child as Windows starts a newly installed devnode: the bus-only host is
 * stopped in order (bus removal, DriverUnload) and started again with the
 * bus and the child package. */
/* fx-ndis round 32: the bus packages installed on devnodes below the
 * function differ from the ones the host loaded (one installed, removed or
 * replaced). */
static bool child_buses_changed(const struct installed *s)
{
    struct ndis_child_bus_package now[NDIS_BUS_CHILD_PACKAGES];
    const unsigned n=ndis_package_child_buses(&s->pci,now,NDIS_BUS_CHILD_PACKAGES);
    bool changed=n!=s->child_bus_count;
    for(unsigned k=0;k<n;k++) {
        const struct ndp_manifest *was=k<s->child_bus_count?s->child_bus[k].package:0;
        if(!was || strncmp(was->package,now[k].package->package,sizeof(was->package)) || memcmp(was->seal,now[k].package->seal,32)) changed=true;
        ndis_package_release(now[k].package);
    }
    return changed;
}
static void child_installed(void)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct installed *s=installed[i];struct ndp_manifest *child=0;char path[240];
        /* Round 32: a bus package installed on (or removed from) a devnode
         * below a bus without a running network function restarts it the
         * same way, so the devnode gets (or loses) its driver. */
        if(!s || s->activation.state!=NDIS_ACT_BUS) continue;
        if(!(s->bus_only && ndis_package_find_kind(&s->pci,NDP_KIND_CHILD,&child,path)) && !child_buses_changed(s)) continue;
        ndis_package_release(child);
        if(ndis_installed_service_stop(&s->pci)) continue;
        if(ndis_installed_control(&s->pci,true)) klog("[ndis] %s: child driver installed; restart failed",s->owner);
    }
}
/* Round 28 (lead decision 1): a child package removed from Device Manager.
 * Windows sends the child's stack IRP_MN_REMOVE_DEVICE and keeps the bus
 * running with the child shown as a device without a driver (code 28).
 * Here the host holding the bus and the removed child's miniport (disabled
 * or with a child problem) is stopped in order and started again with the
 * bus alone (lookup: bus_only). */
static void child_removed_with(int (*restart)(const struct pci_func *,bool))
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct installed *s=installed[i];struct ndp_manifest *child=0;char path[240];
        if(!s || s->bus_only || !s->bus_package ||
           (s->activation.state!=NDIS_ACT_DISABLED && s->activation.state!=NDIS_ACT_BUS)) continue;
        if(ndis_package_find_kind(&s->pci,NDP_KIND_CHILD,&child,path)) { ndis_package_release(child);continue; }
        if(ndis_installed_service_stop(&s->pci)) continue;
        if(restart(&s->pci,true)) klog("[ndis] %s: child driver removed; bus restart failed",s->owner);
        else klog("[ndis] %s: child driver removed; the bus driver runs alone",s->owner);
    }
}
static void child_removed(void) { child_removed_with(ndis_installed_control); }
/* Round 32 (hot binding): every running host compares its components with
 * the installed packages at its next worker pass. */
static void components_changed(void)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i]) {
        installed[i]->components_dirty=true;
        /* Round 32 (agent H): a devnode bus package beside a running network child. */
        if(installed[i]->bus_host && installed[i]->activation.state==NDIS_ACT_READY) installed[i]->child_buses_dirty=true;
    }
}
static void teams_regroup(void);
static void rescan(void *arg) { (void)arg;child_installed();child_removed();components_changed();teams_regroup();ndis_installed_start(); }
void ndis_installed_schedule(void) { (void)kmod_worker_queue(rescan,0); }
/* The installed packages of one function (round 26): a miniport package
 * on a wired Ethernet function, or a bus package (any class: it binds by
 * its INF IDs) with the NDIS package installed on its child. Both kinds
 * on one function are contradictory: neither starts. */
/* Round 30 (stage (b)): the protocol that binds the adapter's package. */
static void components(struct installed *s)
{
    for(unsigned c=0;c<NDIS_BIND_PROTOCOLS;c++) {
        ndis_package_release(s->component[c].package);ndis_package_release(s->component[c].virtual_package);
        memset(&s->component[c],0,sizeof(s->component[c]));
    }
    s->component_count=0;
    /* Round 32: no component image is loaded until start() places them. */
    for(unsigned c=0;c<NDIS_BIND_PROTOCOLS;c++) s->native.component_module[c]=-1;
    if(s->bus_only) return;
    /* Round 31 (lead decision 2): every protocol that binds, up to the
     * binding engine's limit. */
    struct ndis_protocol_package list[NDIS_BIND_PROTOCOLS];
    unsigned n=ndis_package_protocols_for(s->package,list,NDIS_BIND_PROTOCOLS);
    for(unsigned c=0;c<n;c++) {
        s->component[c].package=list[c].protocol;s->component[c].virtual_package=list[c].virtual_package;
        memcpy(s->component[c].path,list[c].path,sizeof(s->component[c].path));
        klog("[ndis] %s: protocol %s binds %s%s",list[c].protocol->package,list[c].protocol->service,s->package->package,
             list[c].virtual_package?" (with its virtual miniport package)":"");
    }
    s->component_count=n;
}
/* fx-ndis round 32: the bus packages on devnodes below the function
 * (bus.h ndis_package_child_buses), replacing the earlier list. */
static void child_buses(struct installed *s,const struct pci_func *pci)
{
    for(unsigned k=0;k<s->child_bus_count;k++) ndis_package_release(s->child_bus[k].package);
    memset(s->child_bus,0,sizeof(s->child_bus));
    s->child_bus_count=pci?ndis_package_child_buses(pci,s->child_bus,NDIS_BUS_CHILD_PACKAGES):0;
    for(unsigned k=0;k<s->child_bus_count;k++)
        klog("[ndis] %u:%u.%u: bus driver %s installed on device %s",pci->bus,pci->dev,pci->fn,s->child_bus[k].package->service,
             s->child_bus[k].package->hardware_id);
}
static int lookup(struct installed *s,const struct pci_func *pci)
{
    struct ndp_manifest *bus=0;char bus_path[240];
    const int miniport=pci->class_code==2 && !pci->subclass && ndis_package_find(pci,&s->package,s->path);
    const int has_bus=ndis_package_find_kind(pci,NDP_KIND_BUS,&bus,bus_path);
    if(miniport && has_bus) {
        klog("[ndis] %u:%u.%u: a miniport and a bus package are both installed; neither starts",pci->bus,pci->dev,pci->fn);
        ndis_package_release(s->package);ndis_package_release(bus);s->package=0;return 0;
    }
    if(miniport) { child_buses(s,0);components(s);return 1; }
    if(!has_bus) return 0;
    child_buses(s,pci);                                                /* round 32 */
    if(!ndis_package_find_kind(pci,NDP_KIND_CHILD,&s->package,s->path)) {
        /* Round 27 (lead decision 3): the bus runs alone; its children are
         * devices without a driver until a child package is installed. */
        klog("[ndis] %u:%u.%u: bus driver %s installed; no driver is installed for its child device",pci->bus,pci->dev,pci->fn,bus->service);
        ndis_package_release(s->bus_package);s->bus_package=0;
        s->package=bus;memcpy(s->path,bus_path,sizeof(s->path));s->bus_only=true;return 1;
    }
    s->bus_only=false;
    ndis_package_release(s->bus_package);s->bus_package=bus;memcpy(s->bus_path,bus_path,sizeof(s->bus_path));
    components(s);return 1;
}
/* fx-ndis round 32 (teams): the virtual miniport this function's
 * protocol per-binding key names first ("binding/{GUID}" UpperBindings of
 * a component with a virtual-miniport package, as Intel ANS's notify object
 * writes them: ANSP2KXP.INF's protocol binds below, its virtual miniports
 * above), or "" when none. */
static bool team_name(const struct installed *s,char out[NDIS_BIND_NAME])
{
    char self[NDIS_BIND_NAME],key[8+NDIS_BIND_NAME];out[0]=0;
    ndis_native_adapter_name(&s->pci,self);
    if(strncmp(self,"\\Device\\",8)) return false;
    ksnprintf(key,sizeof(key),"binding/%s",self+8);
    for(unsigned c=0;c<s->component_count;c++) {
        const struct ndp_manifest *m=s->component[c].package;
        if(!m || !s->component[c].virtual_package) continue;
        for(unsigned i=0;i<m->parameter_count;i++) {
            struct ndp_value_view v;
            if(!ndp_value_at(m,i,&v) || (v.type!=NDP_STRING && v.type!=NDP_MULTI_STRING) || !v.bytes || v.data[v.bytes-1] ||
               !ciuki_ndis_ansi_compare(v.key,key,0) || !ciuki_ndis_ansi_compare(v.name,"UpperBindings",0)) continue;
            const char *name=(const char *)v.data;size_t length=strlen(name);
            if(length<9 || length>=NDIS_BIND_NAME || strncmp(name,"\\Device\\",8)) continue;
            memcpy(out,name,length+1);return true;
        }
    }
    return false;
}
/* Members join a leader when they run the same package (one miniport
 * driver image in the host: NdisMRegisterMiniport once, MiniportInitialize
 * per adapter) and name the same virtual miniport; a function whose
 * previous boot's attempt is open stays out (it is skipped on its own, as
 * Windows skips a device that hung). Only functions found in this pass
 * group: a running host is not regrouped (a team configured while its
 * adapters run forms at their next start). */
static void teams_form(struct installed **fresh,unsigned count)
{
    for(unsigned i=0;i<count;i++) {
        struct installed *a=fresh[i];
        if(a->leader || a->team_count || a->bus_package || a->bus_only || !team_name(a,a->team_name) || previous(a)) continue;
        for(unsigned j=i+1;j<count && a->team_count<NDIS_TEAM_MEMBERS-1;j++) {
            struct installed *b=fresh[j];char name[NDIS_BIND_NAME];
            if(b->leader || b->team_count || b->bus_package || b->bus_only || strncmp(a->package->package,b->package->package,sizeof(a->package->package)) ||
               memcmp(a->package->seal,b->package->seal,sizeof(a->package->seal)) || !team_name(b,name) ||
               !ciuki_ndis_ansi_compare(name,a->team_name,0) || previous(b)) continue;
            memcpy(b->team_name,name,sizeof(name));
            b->leader=a;b->member_index=a->team_count;a->team[a->team_count++]=b;
            reason(b,"team_member_waiting");
            klog("[ndis] %s: team %s: %s joins the host",a->owner,a->team_name,b->owner);
        }
    }
}
/* ---- fx-ndis round 32 (agent H, E's remaining item): teams regrouped
 * while their adapters run ---------------------------------------------
 * A team configured (or dissolved) while its adapters run takes effect at
 * once, as Windows binds an intermediate driver to adapters dynamically
 * (Microsoft "Dynamic Binding in an Intermediate Driver": the notify
 * object's binding changes are applied without a restart): the hosts
 * involved stop in order (each group's own service stop: members halt
 * first, the driver unloads after its last adapter; bounded, a hang is a
 * fault as for any stop) and the new groups start, each in one host. Only
 * running records take part (a host starting, failed, skipped or disabled
 * is left as it is). want: the virtual miniport the function's protocol
 * per-binding UpperBindings now names (the installed packages). */
static bool team_wanted(struct installed *s,char out[NDIS_BIND_NAME])
{
    char self[NDIS_BIND_NAME],key[8+NDIS_BIND_NAME];out[0]=0;
    ndis_native_adapter_name(&s->pci,self);
    if(strncmp(self,"\\Device\\",8) || !s->package) return false;
    ksnprintf(key,sizeof(key),"binding/%s",self+8);
    struct ndis_protocol_package list[NDIS_BIND_PROTOCOLS];
    const unsigned n=ndis_package_protocols_for(s->package,list,NDIS_BIND_PROTOCOLS);
    for(unsigned c=0;c<n;c++) {
        const struct ndp_manifest *m=list[c].protocol;
        for(unsigned i=0;!out[0] && list[c].virtual_package && i<m->parameter_count;i++) {
            struct ndp_value_view v;
            if(!ndp_value_at(m,i,&v) || (v.type!=NDP_STRING && v.type!=NDP_MULTI_STRING) || !v.bytes || v.data[v.bytes-1] ||
               !ciuki_ndis_ansi_compare(v.key,key,0) || !ciuki_ndis_ansi_compare(v.name,"UpperBindings",0)) continue;
            const char *name=(const char *)v.data;size_t length=strlen(name);
            if(length>=9 && length<NDIS_BIND_NAME && !strncmp(name,"\\Device\\",8)) memcpy(out,name,length+1);
        }
    }
    for(unsigned c=0;c<n;c++) { ndis_package_release(list[c].protocol);ndis_package_release(list[c].virtual_package); }
    return out[0]!=0;
}
static bool regroup_running(const struct installed *s)
{
    const struct installed *l=s->leader?s->leader:s;
    return l->activation.state==NDIS_ACT_READY || l->activation.state==NDIS_ACT_TESTING;
}
static bool same_package(const struct installed *a,const struct installed *b)
{ return a->package && b->package && same_record(a->package,b->package); }
static int regroup_start(struct installed *s)
{
    if(kattempt_retry(&s->attempt)) return -EIO;
    s->activation.state=NDIS_ACT_NEW;struct ndis_activation_ops ops={s,previous,begin,clear,start,initialized,admin,stop};
    return ndis_activation_start(&s->activation,&ops,ndis_execution_now())?0:-EIO;
}
/* The record's packages and components as installed now (a protocol
 * update carries the new UpperBindings). */
static int regroup_refresh(struct installed *s)
{
    struct ndp_manifest *old=s->package;s->package=0;
    if(!lookup(s,&s->pci)) { s->package=old;return 0; }
    ndis_package_release(old);return 1;
}
static unsigned teams_regroup_with(int (*halt)(const struct pci_func *),int (*restart)(struct installed *),
                                   bool (*want)(struct installed *,char out[NDIS_BIND_NAME]),int (*refresh)(struct installed *))
{
    struct installed *all[NDIS_HOST_MAX];char wanted[NDIS_HOST_MAX][NDIS_BIND_NAME];bool change[NDIS_HOST_MAX];unsigned n=0;
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct installed *s=installed[i];
        if(!s || s->bus_package || s->bus_only || !regroup_running(s)) continue;
        all[n]=s;change[n]=false;if(!want(s,wanted[n])) wanted[n][0]=0;n++;
    }
    /* Each record's wanted group: the running records of its package that
     * name the same virtual miniport (two at least); a change when it is
     * not the group the record is in now. */
    for(unsigned i=0;i<n;i++) {
        unsigned size=1;
        for(unsigned j=0;j<n;j++) if(j!=i && wanted[i][0] && same_package(all[i],all[j]) && ciuki_ndis_ansi_compare(wanted[i],wanted[j],0)) size++;
        const char *name=size>1?wanted[i]:"";
        const struct installed *l=all[i]->leader?all[i]->leader:all[i];
        const char *now=l->team_count?l->team_name:"";const unsigned now_size=l->team_count+1u;
        if(!ciuki_ndis_ansi_compare(name,now,0) || (size>1 && size!=now_size)) change[i]=true;
    }
    /* A change moves the record's whole current group and wanted group. */
    for(unsigned pass=0;pass<2;pass++) for(unsigned i=0;i<n;i++) if(change[i]) for(unsigned j=0;j<n;j++) {
        const struct installed *li=all[i]->leader?all[i]->leader:all[i],*lj=all[j]->leader?all[j]->leader:all[j];
        if(li==lj || (wanted[i][0] && same_package(all[i],all[j]) && ciuki_ndis_ansi_compare(wanted[i],wanted[j],0))) change[j]=true;
    }
    unsigned moved=0;
    for(unsigned i=0;i<n;i++) if(change[i] && !all[i]->leader) {
        const int e=halt(&all[i]->pci);
        if(e<0) klog("[ndis] %s: team regrouping: the host did not stop (%d)",all[i]->owner,e);
    }
    struct installed *fresh[NDIS_HOST_MAX],*was[NDIS_HOST_MAX];unsigned count=0;
    for(unsigned i=0;i<n;i++) was[i]=all[i]->leader?all[i]->leader:all[i];
    for(unsigned i=0;i<n;i++) if(change[i]) {
        struct installed *s=all[i];
        /* Its group's host stopped (a member's state is its leader's). */
        const bool stopped=was[i]->activation.state==NDIS_ACT_SKIPPED;
        s->leader=0;s->team_count=0;memset(s->team,0,sizeof(s->team));s->member_index=0;s->team_name[0]=0;
        if(!stopped) continue;                                             /* its stop failed: left to the fault path */
        s->activation.state=NDIS_ACT_SKIPPED;
        if(!refresh(s)) continue;
        fresh[count++]=s;moved++;
    }
    teams_form(fresh,count);
    for(unsigned i=0;i<count;i++) {
        if(fresh[i]->leader) continue;
        if(restart(fresh[i])) reason(fresh[i],"team_regroup_start_failed");
        else klog("[ndis] %s: started again for the team change%s%s",fresh[i]->owner,fresh[i]->team_count?" as team ":"",
                  fresh[i]->team_count?fresh[i]->team_name:"");
    }
    return moved;
}
static void teams_regroup(void) { (void)teams_regroup_with(ndis_installed_service_stop,regroup_start,team_wanted,regroup_refresh); }
void ndis_installed_start(void)
{
    char recovery_reason[160];
    if(sysvc_pack_recover && sysvc_pack_recover(recovery_reason)) {
        klog("[ndis] %s",recovery_reason);return;
    }
    if(g_boot.flags&CBI_F_SAFE_MODE) return;
    if(!worker) { worker=task_create_kernel("ndis-control",service,0,P_DEVICE);if(!worker) return;task_start(worker); }
    /* Round 32 (teams): every new function first, then the groups, then
     * the starts (a member never starts a host of its own). */
    struct installed *fresh[NDIS_HOST_MAX];unsigned count=0;
    for(unsigned p=0;p<pci_count();p++) {
        const struct pci_func *pci=pci_get(p);bool present=false;unsigned slot=0;
        for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && same(&installed[i]->pci,pci)) present=true;
        while(slot<NDIS_HOST_MAX && installed[slot]) slot++;
        if(present || slot==NDIS_HOST_MAX || !pci || !pci_irq_routed(pci)) continue;
        struct installed *s=kpages_alloc_owner(sizeof(*s),MM_NET);if(!s) return;
        memset(s,0,sizeof(*s));
        if(!lookup(s,pci)) { kpages_free_owner(s,sizeof(*s),MM_NET);continue; }
        s->pci=*pci;s->native.pci=*pci;s->index=p;ksnprintf(s->owner,sizeof(s->owner),"ndis-%u:%u.%u",pci->bus,pci->dev,pci->fn);
        /* ID is BDF-specific, so identical NICs do not share failure history. */
        char key[16];ksnprintf(key,sizeof(key),"ndis-%02x%02x%u",pci->bus,pci->dev,pci->fn);
        if(!kattempt_key_make(&s->attempt,key,KATTEMPT_PCI,pci->vendor,pci->device)) { kpages_free_owner(s,sizeof(*s),MM_NET);continue; }
        installed[slot]=s;fresh[count++]=s;
    }
    teams_form(fresh,count);
    for(unsigned i=0;i<count;i++) {
        struct installed *s=fresh[i];
        if(s->leader) continue;
        struct ndis_activation_ops ops={s,previous,begin,clear,start,initialized,admin,stop};
        if(!ndis_activation_start(&s->activation,&ops,ndis_execution_now())) reason(s,s->activation.state==NDIS_ACT_SKIPPED?"previous_attempt_or_store_unavailable":"start_failed");
    }
}
/* Round 32 (teams): Disable halts this adapter alone (its protocols
 * unbound first: ProtocolUnbindAdapter, then MiniportHalt), as Windows
 * removes a disabled device's stack while the driver keeps its other
 * adapters; Enable runs its MiniportInitialize again. */
static int member_control(struct installed *s,bool enabled)
{
    struct installed *l=s->leader;
    if(!ndis_host_live(&l->native.host) || l->control_busy) return -EBUSY;
    if(!ndis_native_member_disable(&l->native,s->member_index,!enabled)) return -EIO;
    reason(s,enabled?"team_member_starting":"disabled");return 0;
}
int ndis_installed_control(const struct pci_func *p,bool enabled)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && same(&installed[i]->pci,p)) {
        struct installed *s=installed[i];
        if(s->leader) return member_control(s,enabled);                    /* round 32: teams */
        if(enabled && s->activation.state==NDIS_ACT_SKIPPED) {
            /* No host has run for this skipped instance. An update may have
             * replaced its manifest since boot; use the committed package. */
            struct ndp_manifest *old=s->package;s->package=0;
            if(!lookup(s,p)) { s->package=old;return -ENODEV; }
            ndis_package_release(old);
            if(kattempt_retry(&s->attempt)) return -EIO;
            s->activation.state=NDIS_ACT_NEW;struct ndis_activation_ops ops={s,previous,begin,clear,start,initialized,admin,stop};
            return ndis_activation_start(&s->activation,&ops,ndis_execution_now())?0:-EIO;
        }
        /* Round 27: disabling a bus that runs alone stops its host, as
         * Windows removes a disabled device's stack. */
        if(!enabled && s->activation.state==NDIS_ACT_BUS) {
            int e=ndis_installed_service_stop(p);
            if(!e) reason(s,"disabled");
            return e>0?0:e;
        }
        return ndis_activation_enable(&s->activation,enabled)?0:-EBUSY;
    }
    if(enabled) { ndis_installed_start();for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && same(&installed[i]->pci,p)) return installed[i]->activation.state==NDIS_ACT_STARTING?0:-EIO; }
    return -ENODEV;
}
/* fx-ndis round 30 (Intel ANS stage (b)) refused component updates and
 * removals while a protocol was loaded. Round 32 (hot binding): a loaded
 * protocol leaves its host right after the transaction (the rescan), so
 * only a component in transition is busy: its image loading, its
 * DriverEntry running (phases 1-2) or its removal running (phase 5); the
 * SYSTEM store (syscalls_sysvc.c pack_busy) then answers "busy, retry". */
bool ndis_installed_components_busy(void)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        const struct installed *s=installed[i];
        if(!s || s->native.host.state!=NDIS_HOST_LIVE) continue;
        for(unsigned c=0;c<s->component_count;c++) {
            const uint8_t phase=s->component[c].phase;
            if(s->component[c].package && (phase==1 || phase==2 || phase==5)) return true;
        }
    }
    return false;
}
const char *ndis_installed_name(const struct pci_func *p)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && same(&installed[i]->pci,p)) {
        struct installed *s=installed[i];
        ciuki_ansi_label_utf8(s->package->name,sizeof(s->package->name),s->display_name,sizeof(s->display_name));
        return s->display_name;
    }
    return 0;
}
void ndis_installed_device(const struct pci_func *p,struct ciuki_device_record *d)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && same(&installed[i]->pci,p)) {
        struct installed *s=installed[i];
        /* Round 27: a bus package's function is the bus driver's device, a
         * System device named by its INF (Windows lists nvnetbus under its
         * own class; the child adapter is its own row: ndis_installed_children). */
        const struct ndp_manifest *m=s->bus_package?s->bus_package:s->package;
        ciuki_ansi_label_utf8(m->name,sizeof(m->name),d->name,sizeof(d->name));
        ksnprintf(d->driver,sizeof(d->driver),"%s",m->service);
        ciuki_ansi_label_utf8(m->name,sizeof(m->name),d->driver_display_name,sizeof(d->driver_display_name));
        ksnprintf(d->reason,sizeof(d->reason),"%s",s->reason);
        if(s->bus_package || s->bus_only) d->class_id=CIUKI_DEVICE_SYSTEM;
        d->state=(s->activation.state==NDIS_ACT_FAILED || s->activation.state==NDIS_ACT_SKIPPED)?
            CIUKI_DEVICE_QUARANTINED:CIUKI_DEVICE_READY;
        if(s->leader) {
            /* Round 32 (teams): a member is reported from its group's host:
             * its own adapter's state, the group's when the host failed. */
            const struct installed *l=s->leader;
            const struct ndis_miniport *m=ndis_native_member_miniport((struct ndis_native *)&l->native,s->member_index);
            const bool group_failed=l->activation.state==NDIS_ACT_FAILED || l->activation.state==NDIS_ACT_SKIPPED ||
                                    (l->activation.state!=NDIS_ACT_NEW && !ndis_host_live(&l->native.host));
            const char *why=group_failed?l->reason:!m?(l->activation.state==NDIS_ACT_NEW?"team_member_waiting":"team_member_starting"):
                m->state==NDIS_MP_RUNNING?"team_member_running":m->init_failed?"team_member_initialize_failed":
                m->state==NDIS_MP_STOPPED?(s->reason[0]?s->reason:"disabled"):"team_member_starting";
            ksnprintf(d->reason,sizeof(d->reason),"%s",why);
            d->state=group_failed || (m && m->init_failed)?CIUKI_DEVICE_QUARANTINED:CIUKI_DEVICE_READY;
        } else if(s->team_count && ndis_host_live(&s->native.host) && s->native.upper.member_count) {
            /* Round 32 (agent H): the first adapter halted alone, restarting
             * or failed to restart while its group runs. */
            const struct ndis_miniport *m=&s->native.miniport;
            if(m->init_failed) { ksnprintf(d->reason,sizeof(d->reason),"team_first_initialize_failed");d->state=CIUKI_DEVICE_QUARANTINED; }
            else if(m->state==NDIS_MP_REGISTERED || m->state==NDIS_MP_INITIALIZING || m->state==NDIS_MP_CONFIGURING)
                ksnprintf(d->reason,sizeof(d->reason),"team_first_starting");
        }
        return;
    }
}

/* fx-ndis round 27: Device Manager's view of a bus driver's children
 * (ndis_installed_children). A device text is UTF-16 from the driver:
 * UTF-8 here, bounded, an unpaired surrogate as U+FFFD. */
static void text_utf8(const uint16_t *in,unsigned units,char *out,unsigned cap)
{
    unsigned at=0;
    for(unsigned i=0;i<units && in[i];i++) {
        uint32_t c=in[i];
        if(c>=0xd800 && c<0xdc00 && i+1<units && in[i+1]>=0xdc00 && in[i+1]<0xe000) { c=0x10000u+((c-0xd800u)<<10)+(in[i+1]-0xdc00u);i++; }
        else if(c>=0xd800 && c<0xe000) c=0xfffd;
        unsigned n=c<0x80?1:c<0x800?2:c<0x10000?3:4;
        if(at+n+1>cap) break;
        if(n==1) out[at++]=(char)c;
        else if(n==2) { out[at++]=(char)(0xc0|c>>6);out[at++]=(char)(0x80|(c&63)); }
        else if(n==3) { out[at++]=(char)(0xe0|c>>12);out[at++]=(char)(0x80|((c>>6)&63));out[at++]=(char)(0x80|(c&63)); }
        else { out[at++]=(char)(0xf0|c>>18);out[at++]=(char)(0x80|((c>>12)&63));out[at++]=(char)(0x80|((c>>6)&63));out[at++]=(char)(0x80|(c&63)); }
    }
    out[at]=0;
}
/* A multi-sz list into out[cap]: whole strings only, double-NUL ended. */
static void multi_copy(const char *in,unsigned in_cap,char *out,unsigned cap)
{
    unsigned at=0,i=0;
    while(i<in_cap && in[i]) {
        unsigned n=0;
        while(i+n<in_cap && in[i+n]) n++;
        if(i+n>=in_cap || at+n+2>cap) break;
        memcpy(out+at,in+i,n+1);at+=n+1;i+=n+1;
    }
    out[at]=0;if(at+1<cap) out[at+1]=0;
}
/* One devnode's record for user space (versions 1 and 2). */
static void child_record(const struct installed *s,const struct ndis_bus_host *h,unsigned k,struct ciuki_bus_child *o)
{
    const struct ndis_bus_child *c=&h->bus.child[k];
    const bool bound=!s->bus_only && k==h->child;
    /* Round 32: a devnode a bus package drives (a child bus) shows that
     * package's INF name and service, and its own problem. */
    const struct ndis_bus_driver *driver=c->driver && c->driver<=h->bus.driver_count?&h->bus.drivers[c->driver-1u]:0;
    memset(o,0,sizeof(*o));
    o->index=k;o->started=c->started;o->capabilities=c->capabilities;o->device_state=c->device_state;
    o->flags=(bound || driver?CIUKI_BUS_CHILD_DRIVER:0u)|(driver?CIUKI_BUS_CHILD_BUS:0u)|(c->removed?CIUKI_BUS_CHILD_REMOVED:0u)|
             (c->device_state&NDIS_PNP_DEVICE_DONT_DISPLAY_IN_UI?CIUKI_BUS_CHILD_HIDDEN:0u)|
             (c->device_state&NDIS_PNP_DEVICE_NOT_DISABLEABLE?CIUKI_BUS_CHILD_NOT_DISABLEABLE:0u);
    ksnprintf(o->device_id,sizeof(o->device_id),"%s",c->device_id);
    ksnprintf(o->instance_id,sizeof(o->instance_id),"%s",c->instance_id);
    if(c->hardware_ok) multi_copy(c->hardware_ids,sizeof(c->hardware_ids),o->hardware_ids,sizeof(o->hardware_ids));
    if(c->compatible_ok) multi_copy(c->compatible_ids,sizeof(c->compatible_ids),o->compatible_ids,sizeof(o->compatible_ids));
    text_utf8(c->description,NDIS_BUS_TEXT,o->description,sizeof(o->description));
    text_utf8(c->location,NDIS_BUS_TEXT,o->location,sizeof(o->location));
    if(bound) {
        ciuki_ansi_label_utf8(s->package->name,sizeof(s->package->name),o->driver_name,sizeof(o->driver_name));
        ksnprintf(o->service,sizeof(o->service),"%s",s->package->service);
        o->problem=h->state==NDIS_BUS_HOST_CHILD_PROBLEM?h->child_problem:c->problem;
        ksnprintf(o->reason,sizeof(o->reason),"%s",h->state==NDIS_BUS_HOST_CHILD_PROBLEM && h->child_reason?h->child_reason:
                  c->problem_reason?c->problem_reason:s->reason);
    } else if(driver) {
        ciuki_ansi_label_utf8(driver->name,sizeof(driver->name),o->driver_name,sizeof(o->driver_name));
        ksnprintf(o->service,sizeof(o->service),"%s",driver->service);
        o->problem=c->problem;
        ksnprintf(o->reason,sizeof(o->reason),"%s",c->problem_reason?c->problem_reason:c->started?"running":"starting");
    } else {
        /* No driver bound: Windows shows it under "Other devices" with
         * code 28 until a driver is installed. */
        o->problem=c->problem?c->problem:NDIS_PNP_PROBLEM_FAILED_INSTALL;
        ksnprintf(o->reason,sizeof(o->reason),"%s",c->problem_reason?c->problem_reason:"no-driver-installed");
    }
}
/* The header fields common to both versions; the bus host whose children
 * are valid (running), or NULL. Called with interrupts saved by the caller
 * for one consistent view of the host's records. */
static const struct installed *children_host(uint32_t bus,uint32_t slot,uint32_t function)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        const struct installed *s=installed[i];
        if(s && s->pci.bus==bus && s->pci.dev==slot && s->pci.fn==function && (s->bus_package || s->bus_only)) return s;
    }
    return 0;
}
static bool children_running(const struct installed *s,const struct ndis_bus_host *h)
{
    return h && (s->activation.state==NDIS_ACT_STARTING || s->activation.state==NDIS_ACT_TESTING ||
        s->activation.state==NDIS_ACT_READY || s->activation.state==NDIS_ACT_DISABLED || s->activation.state==NDIS_ACT_BUS) &&
        (h->state==NDIS_BUS_HOST_ENUMERATED || h->state==NDIS_BUS_HOST_ATTACHED || h->state==NDIS_BUS_HOST_STARTING ||
         h->state==NDIS_BUS_HOST_READY || h->state==NDIS_BUS_HOST_CHILD_PROBLEM);
}
static void children_header(const struct installed *s,uint32_t *flags,uint32_t *problem,char *name,unsigned name_bytes,
                            char *service,unsigned service_bytes,char *reason,unsigned reason_bytes)
{
    const struct ndp_manifest *bus=s->bus_package?s->bus_package:s->package;
    *flags=CIUKI_DEVICE_CHILDREN_BUS;
    ciuki_ansi_label_utf8(bus->name,sizeof(bus->name),name,name_bytes);
    ksnprintf(service,service_bytes,"%s",bus->service);
    ksnprintf(reason,reason_bytes,"%s",s->reason);
    if(s->bus_host && s->bus_host->state==NDIS_BUS_HOST_PROBLEM) *problem=s->bus_host->problem;
}
int ndis_installed_children(struct ciuki_device_children *out)
{
    const struct installed *s=children_host(out->bus,out->slot,out->function);
    if(!s) return 0;
    children_header(s,&out->flags,&out->problem,out->bus_name,sizeof(out->bus_name),out->bus_service,sizeof(out->bus_service),
                    out->reason,sizeof(out->reason));
    uint32_t flags=irq_save();                                         /* one consistent view of the host's records */
    const struct ndis_bus_host *h=s->bus_host;
    if(children_running(s,h)) {
        out->flags|=CIUKI_DEVICE_CHILDREN_RUNNING;
        /* Round 32: the PnP manager's order (a devnode before its children). */
        for(unsigned k=ndis_bus_preorder_next(&h->bus,NDIS_BUS_NO_CHILD);k<h->bus.children && out->count<CIUKI_DEVICE_CHILDREN_MAX;
            k=ndis_bus_preorder_next(&h->bus,k)) child_record(s,h,k,&out->children[out->count++]);
    }
    irq_restore(flags);
    return 0;
}
/* Round 30 (lead decision 5): any number of devnodes, a page at a time.
 * Round 32: the whole devnode tree in the PnP manager's order (depth
 * first, a devnode before its children: first counts positions in it),
 * each with its parent's devnode index (CIUKI_BUS_CHILD_ROOT below the
 * function's bus driver) and the number of devnodes it reported itself. */
int ndis_installed_children_page(struct ciuki_device_children_page *out)
{
    const struct installed *s=children_host(out->bus,out->slot,out->function);
    if(!s) return 0;
    children_header(s,&out->flags,&out->problem,out->bus_name,sizeof(out->bus_name),out->bus_service,sizeof(out->bus_service),
                    out->reason,sizeof(out->reason));
    uint32_t flags=irq_save();
    const struct ndis_bus_host *h=s->bus_host;
    if(children_running(s,h)) {
        out->flags|=CIUKI_DEVICE_CHILDREN_RUNNING;out->total=h->bus.children;
        unsigned k=ndis_bus_preorder_next(&h->bus,NDIS_BUS_NO_CHILD);
        for(unsigned position=0;position<out->first && k<h->bus.children;position++) k=ndis_bus_preorder_next(&h->bus,k);
        for(;k<h->bus.children && out->count<CIUKI_DEVICE_CHILDREN_PAGE;k=ndis_bus_preorder_next(&h->bus,k)) {
            unsigned n=out->count++;
            child_record(s,h,k,&out->children[n]);
            const unsigned up=ndis_bus_parent(&h->bus,k);
            out->parent[n]=up==NDIS_BUS_NO_CHILD?CIUKI_BUS_CHILD_ROOT:up;out->reported[n]=h->bus.child[k].grandchildren;
        }
    }
    irq_restore(flags);
    return 0;
}

/* fx-ndis round 12 (lead decision 1). SetupAPI's DelService with
 * SPSVCINST_STOPSERVICE sends SERVICE_CONTROL_STOP before deleting the
 * service; NDIS stops a miniport driver by halting each initialized
 * adapter (MiniportHalt) before the driver unloads. So: a published
 * interface leaves the network stack through netif_stop, whose NDIS stop
 * (netif.c) halts the miniport and then stops and fences the host; an
 * adapter not yet published is halted here the same way; one still
 * initializing has its host stopped (NDIS halts only an initialized
 * adapter). A completed stop is not a fault: its attempt is closed and the
 * instance stays stopped (SKIPPED, "service_stopped"); the deleted service
 * is not admitted again (package_kernel.c), as Windows does not start a
 * deleted service. A halt that does not complete within the control
 * deadline is a fault: quarantine and the durable attempt record. */
int ndis_installed_service_stop(const struct pci_func *p)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && same(&installed[i]->pci,p)) {
        /* Round 32 (teams): the service is the driver's, which runs every
         * adapter of the group: stopping it stops the group's host. */
        if(installed[i]->leader) return ndis_installed_service_stop(&installed[i]->leader->pci);
        struct installed *s=installed[i];struct ndis_native *n=&s->native;
        enum ndis_activation_state state=s->activation.state;
        if(state==NDIS_ACT_NEW || state==NDIS_ACT_SKIPPED || state==NDIS_ACT_FAILED || !ndis_host_live(&n->host)) return 1;
        if(s->control_busy) return -EBUSY;
        s->control_busy=true;
        uint64_t end=ndis_execution_now()+2000000;int e=-EAGAIN;
        if(n->netif) {
            while(e==-EAGAIN) {
                e=netif_stop(n->netif);
                /* Round 25: the unload routines after the halt carry their own bound. */
                if(e==-EAGAIN) { if(ndis_execution_now()>=end && n->miniport.state!=NDIS_MP_STOPPED) { e=-ETIMEDOUT;break; } task_sleep_ms(1); }
            }
        } else if(state==NDIS_ACT_STARTING) {
            ndis_host_stop(&n->host,"service-stopped",0,0,ndis_execution_now());e=0;
        } else if(state==NDIS_ACT_BUS) {
            /* Round 27: no network function; the bus is removed and its
             * driver unloaded (each routine bounded), then the host stops. */
            while(e==-EAGAIN && ndis_host_live(&n->host)) {
                ndis_native_poll(n);
                int unloaded=ndis_native_unload(n,ndis_execution_now());
                if(unloaded==-EAGAIN) { task_sleep_ms(1);continue; }
                if(unloaded) { e=-EIO;break; }
                ndis_host_stop(&n->host,"service-stopped",0,0,ndis_execution_now());e=0;
            }
            if(e==-EAGAIN) e=-EIO;
        } else {
            while(e==-EAGAIN && ndis_host_live(&n->host)) {
                ndis_native_poll(n);
                /* Round 32 (teams): the members' adapters halt first; agent H:
                 * also when the first adapter was halted alone (Disable), the
                 * driver unloads only after its last adapter. */
                const bool members_halted=ndis_native_members_halted(n);
                if(n->miniport.state==NDIS_MP_RUNNING && members_halted) (void)ndis_mp_halt(&n->miniport);
                if(n->miniport.state==NDIS_MP_STOPPED && members_halted) {
                    /* Round 25: unload handler and DllUnload first (each bounded). */
                    int unloaded=ndis_native_unload(n,ndis_execution_now());
                    if(unloaded==-EAGAIN) { task_sleep_ms(1);continue; }
                    if(unloaded) { e=-EIO;break; }
                    ndis_host_stop(&n->host,"service-stopped",0,0,ndis_execution_now());e=0;
                }
                else if(ndis_execution_now()>=end) e=-ETIMEDOUT;
                else task_sleep_ms(1);
            }
            if(e==-EAGAIN) e=-EIO; /* the host left LIVE on its own: a fault */
        }
        s->control_busy=false;
        if(!e && (n->host.state==NDIS_HOST_LIVE || !n->host.idle_proved)) e=-EIO;
        if(e) { ndis_activation_fault(&s->activation,e==-ETIMEDOUT?"ndis-service-stop-timeout":"ndis-service-stop-failed");return e; }
        if(s->activation.attempt) { (void)clear(s);s->activation.attempt=false; }
        s->activation.state=NDIS_ACT_SKIPPED;reason(s,"service_stopped");
        if(n->netif) { n->netif->reason=s->reason;net_state_changed(); }
        return 0;
    }
    return 1;
}
int ndis_installed_kmod(const struct kmod_device *d,bool enabled)
{
    if(!d || d->kind!=KMOD_DEVICE_PCI) return -ENODEV;
    for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if(p && p->bus==d->bus && p->dev==d->dev && p->fn==d->fn && p->vendor==d->vendor && p->device==d->device)
            return ndis_installed_control(p,enabled);
    }
    return -ENODEV;
}
/* fx-ndis round 31 (lead decision 4): host i's native record for call 108
 * (control_syscall.c), NULL when no adapter is installed there. */
struct ndis_native *ndis_installed_native(unsigned i)
{ return i<NDIS_HOST_MAX && installed[i]?&installed[i]->native:0; }
