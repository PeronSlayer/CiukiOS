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
#include "vxd_provider.h"
#include "pccard.h"
#include "../acpi/device.h"
#include "../acpi/pnpbios.h"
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
extern void ndis_sysdma_kernel_ops(struct ndis_native *) __attribute__((weak));
extern int sysvc_pack_recover(char reason[160]) __attribute__((weak));
extern void ndis_control_inventory_detach(void (*)(void *),void *) __attribute__((weak));
/* fx-ndis round 21 (lead decision 1): NdisWriteConfiguration's record. */
extern int sysvc_pack_config_store(const char *,const uint8_t[32],const void *,size_t) __attribute__((weak));
extern int sysvc_pack_config_load(const char *,const uint8_t[32],void *,size_t,size_t *) __attribute__((weak));
#define IMAGE_BASE 0x10000000u
#define RUNTIME_BASE 0x20000000u
struct installed {
    bool isa_absent; /* retained metadata after a removed non-PCI package */
    bool pci_absent,pci_restart,team_retire_pending; /* retire after member values reach their own packages */
    bool firmware_restart;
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
        /* fx-ndis round 33 (lead decision 2): the removal a package
         * transaction asked for (ndis_installed_component_release), before
         * the transaction deletes its files; its last written values go to
         * release_record. Phase 6: its image could not load because an
         * earlier image of the same name is still held by device objects
         * (decision 7: failed until the restart Windows asks for, code 14). */
        bool release;
    } component[NDIS_BIND_PROTOCOLS];
    unsigned component_count;
    bool components_dirty;
    uint8_t *release_record;size_t release_cap,release_bytes;   /* round 33: a released component's last record */
    /* fx-ndis round 32 (agent H, F's decision 1): a bus package installed on
     * a devnode below this running function, to load into the host (its
     * image, its registration with the bus, a tree walk for its devnode). */
    bool child_buses_dirty;
    /* fx-ndis round 33 (agent B, decision 3c): a loaded devnode bus package
     * that was replaced or removed while its driver drives devnodes, as
     * Windows changes one device's driver (bus.h
     * ndis_bus_host_driver_remove): phase 1 its devnodes leave in place, 2
     * its DriverUnload and image release run (native.h held images; at most
     * due), 3 a removal was vetoed (Windows asks for a restart) or the host
     * restarts: nothing more changes until the next start (child_buses). driver: its index among the bus's drivers; object
     * its DRIVER_OBJECT. child_buses_restart: the running network child lies
     * below one of its devnodes, so the host restarts (rescan). */
    struct { uint8_t phase;unsigned driver;uint32_t object;uint64_t due; } child_bus_replace;
    /* Round 33 (lead, "restart that device alone"): the network child below
     * the replaced devnode: halting (its MiniportHalt, bounded by halt_due)
     * and rebind (1 its devnode selected again, 2 its START, 3
     * MiniportInitialize on the new child PDO; bus.h ndis_bus_host_rebind). */
    struct { bool halting;uint8_t rebind;uint64_t halt_due; } child_net;
    bool child_buses_restart;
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
    unsigned users; /* passive installed operations retaining a socket row */
};
static struct installed *installed[NDIS_HOST_MAX];
static struct task *worker;
static uint32_t generation=1;
static bool release_active(void);
static int service_stop_one(struct installed *);
static void isa_refresh(void);
/* UP exclusion protects admission; sleeping work holds the row until its
 * lexical scope exits, including every early return/continue. Removal closes
 * admission via present before waiting, without holding the IRQ bracket. */
static struct installed *installed_use(struct installed *s)
{
    uint32_t f=irq_save();
    /* A caller may have read the slot immediately before removal ran.
     * Prove membership before dereferencing its possibly retired value. */
    bool found=false;
    for(unsigned i=0;s && i<NDIS_HOST_MAX;i++) if(installed[i]==s) { found=true;break; }
    if(!found) s=NULL;
    if(s && s->native.pccard) {
        if(!s->native.pccard->present || s->users==UINT32_MAX) s=NULL;
        else s->users++;
    }
    irq_restore(f);return s;
}
static void installed_unuse(struct installed **slot)
{
    struct installed *s=*slot;
    if(s && s->native.pccard) { uint32_t f=irq_save();if(s->users) s->users--;irq_restore(f); }
}
static void installed_initial_unuse(struct installed **slot)
{
    struct installed *s=*slot;
    if(s && s->native.pccard) s->native.pccard->starting=false;
    installed_unuse(slot);
}
static void pccard_candidate_unuse(struct ndis_pccard **slot)
{
    if(*slot) (*slot)->starting=false;
}
static struct installed *pccard_installed_use(unsigned index)
{
    uint32_t flags=irq_save();struct ndis_pccard *c=ndis_pccard_get(index);
    struct installed *s=installed_use(c?c->installed:NULL);irq_restore(flags);return s;
}
static unsigned nonpci_count(void)
{
    unsigned cards=ndis_pccard_count();
    return cards?NDIS_ISA_DEVICES+cards:ndis_isa_count();
}
static bool same(const struct pci_func *a,const struct pci_func *b)
{ return a && b && a->bus==b->bus && a->dev==b->dev && a->fn==b->fn; }
static bool same_card(const struct pci_func *a,const struct pci_func *b)
{ return same(a,b) && a->vendor==b->vendor && a->device==b->device && a->sub_vendor==b->sub_vendor &&
    a->sub_device==b->sub_device && a->revision==b->revision; }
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
/* A socket disappearing before bind has never run foreign code. Return
 * its prepared backing and enabler resources instead of retaining a false
 * driver fault. Any failed drain/release falls back to containment below. */
static bool pccard_unentered_stop(struct installed *s)
{
    struct ndis_native *n=&s->native;
    if(!n->pccard || n->host.state!=NDIS_HOST_NEW || n->retained || s->image.entered) return false;
    if((s->prepared || n->memory.vxd_provider) && !ndis_native_discard(n)) return false;
    if(ndis_pccard_cleanup(n->pccard)) return false;
    s->prepared=s->claimed=false;n->host.state=NDIS_HOST_STOPPED;n->host.idle_proved=true;return true;
}
static void stop(void *ctx,const char *why)
{
    struct installed *s=ctx;struct ndis_native *n=&s->native;reason(s,why);
    if(pccard_unentered_stop(s)) return;
    if(n->host.state==NDIS_HOST_LIVE) ndis_host_stop(&n->host,why,0,0,ndis_execution_now());
    else if(s->claimed) {
        uint16_t before,after;
        if(n->nonpci) {
            if(n->hardware) (void)n->hardware->stop(n);
            ndis_isa_quarantine(&n->isa_claims);
        } else (void)ndis_pci_disable(&s->pci,&before,&after);
        for(unsigned k=0;k<s->team_count;k++) (void)ndis_pci_disable(&s->team[k]->pci,&before,&after);   /* round 32: members */
        for(unsigned i=0;i<s->claim_count;i++) (void)registry_quarantine(s->claims[i],s->generations[i]);
        ndis_native_retain_memory(n);
    } else if(s->prepared || n->memory.vxd_provider) {
        if(ndis_native_discard(n) && n->pccard) (void)ndis_pccard_cleanup(n->pccard);
    } else if(n->pccard) (void)ndis_pccard_cleanup(n->pccard);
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
/* fx-ndis round 33 (decision 4): a package's adapter values have an NDIS
 * form (the host's, and each team member's own package). */
static int adapter_values_valid(const struct ndp_manifest *m)
{
    for(unsigned i=0;i<m->parameter_count;i++) {
        struct ndp_value_view p;uint32_t type,bytes;
        if(!ndp_value_at(m,i,&p)) return 0;
        if(strncmp(p.key,"adapter/",128) || p.type==NDP_PRIVATE_KEY) continue;
        if(!ndis_config_type(p.type)) continue;
        if(!ndp_value_valid(p.type,p.data,p.bytes)) return 0;
        (void)ndis_config_measure(&p,&type,&bytes);
    }
    return 1;
}
static int parameters(struct installed *s)
{
    struct ndis_services *out=&s->native.ndis;
    for(unsigned k=0;k<s->team_count;k++) if(!adapter_values_valid(s->team[k]->package)) return 0;   /* round 33 */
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
    if(!strncmp(s->package->class_name,NDP_IRDA_CLASS,sizeof(s->package->class_name)) &&
       !ndis_mp_medium(&s->native.miniport,NDIS_MEDIUM_IRDA)) return 0;
    /* Round 31 (lead decision 2): the components, known before the written
     * values are restored (each protocol's own record, restore_config). */
    for(unsigned c=0;c<NDIS_BIND_PROTOCOLS;c++)
        out->component[c]=(struct ndis_component){c<s->component_count?s->component[c].package:0,c<s->component_count?s->component[c].virtual_package:0,0,0,0,false,false};
    out->component_count=s->component_count;out->component_entry=0;
    s->native.services.bus_parameters=s->bus_package;                  /* round 27: the bus driver's own service key */
    return 1;
}
/* A package's name as a counted UNICODE_STRING in the host pool (its
 * NdisMQueryAdapterInstanceName); 0 on failure. */
static uint32_t package_name_string(struct ndis_native *n,const struct ndp_manifest *m)
{
    unsigned length=(unsigned)strlen(m->name);
    if(!length || length>=sizeof(m->name)) return 0;
    uint8_t data[8+sizeof(m->name)*2]={0};
    size_t produced,required;
    if(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),m->name,length+1,data+8,sizeof(data)-8,
        &produced,&required)!=CIUKI_ANSI_OK) return 0;
    uint32_t at=ndis_nt_pool(&n->nt,0,8+(length+1)*2,0x7369644e);
    if(!at) return 0;
    pe_put16(data,(uint16_t)(length*2));pe_put16(data+2,(uint16_t)((length+1)*2));pe_put32(data+4,at+8);
    if(!n->nt.ops.write(n,at,data,8+(length+1)*2)) { (void)ndis_nt_free(&n->nt,at);return 0; }
    return at;
}
static int instance_name(struct installed *s)
{
    struct ndis_native *n=&s->native;
    uint32_t at=package_name_string(n,s->package);
    if(!at) return 0;
    if(n->ndis.instance_string && !ndis_nt_free(&n->nt,n->ndis.instance_string)) return 0;
    n->ndis.instance_string=at;
    /* Round 33 (decision 4): each team member its own package's name and
     * its own package as its configuration source (view 5, NdisOpenFile). */
    for(unsigned k=0;k<s->team_count;k++) {
        uint32_t name=package_name_string(n,s->team[k]->package);
        if(!name || !ndis_native_member_package(n,k,s->team[k]->package,name)) return 0;
    }
    return 1;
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
        for(unsigned k=0;k<s->team_count;k++) s->team[k]->config_blocked=true;   /* round 33 */
        return 1;
    }
    for(unsigned k=0;k<s->team_count;k++) s->team[k]->config_blocked=false;   /* round 33: this start's own answer */
    void *record=desktop_buffer_alloc(NDIS_CONFIG_RECORD_MAX,MM_NET);
    if(!record) return 0;
    int ok=!s->bus_package || restore_part(s,s->bus_package,NDIS_CONFIG_PART_BUS,record,&s->bus_config_blocked);
    /* Round 33 (decision 4b): each team member's own record (its own
     * driver key) before the host's, so a round-32 host record's copies of a
     * member's values fill only what the member's own record lacks. */
    for(unsigned k=0;ok && k<s->team_count;k++)
        ok=restore_part(s,s->team[k]->package,NDIS_CONFIG_PART_MEMBER(k),record,&s->team[k]->config_blocked);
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
    for(unsigned k=0;k<s->team_count && k<NDIS_TEAM_MEMBERS-1;k++)     /* round 33: each member's own record */
        component|=n->config_member_sequence[k]!=n->config_member_persisted[k];
    if(!sysvc_pack_config_store || (!own && !bus && !component) || now<s->config_retry) return;
    s->config_retry=now>UINT64_MAX-1000000?UINT64_MAX:now+1000000;
    /* Round 28 (lead decision 5): the bus driver's values in the bus
     * package's record, the rest in the host package's. */
    if(bus) persist_part(s,s->bus_package,NDIS_CONFIG_PART_BUS,&s->bus_config_blocked);
    /* Round 31 (lead decision 5): each protocol's values in its own record. */
    for(unsigned c=0;c<s->component_count;c++)
        if(s->component[c].package) persist_part(s,s->component[c].package,NDIS_CONFIG_PART_COMPONENT(c),&s->component[c].config_blocked);
    /* Round 33 (decision 4b): each team member's values in its own
     * package's record (its own driver key), as a host of that device alone
     * keeps them; the members' records before the host's, so a moved
     * round-32 value is never in neither. */
    for(unsigned k=0;k<s->team_count && k<NDIS_TEAM_MEMBERS-1;k++)
        if(n->config_member_sequence[k]!=n->config_member_persisted[k])
            persist_part(s,s->team[k]->package,NDIS_CONFIG_PART_MEMBER(k),&s->team[k]->config_blocked);
    if(own) persist_part(s,s->package,NDIS_CONFIG_PART_OWN,&s->config_blocked);
}
static bool config_saved(const struct installed *s)
{
    const struct ndis_native *n=&s->native;
    if(n->config_sequence!=n->config_persisted || n->config_bus_sequence!=n->config_bus_persisted) return false;
    for(unsigned c=0;c<s->component_count;c++)
        if(n->config_component_sequence[c]!=n->config_component_persisted[c]) return false;
    for(unsigned k=0;k<s->team_count;k++)
        if(n->config_member_sequence[k]!=n->config_member_persisted[k]) return false;
    return true;
}
static bool retire_netif(struct installed *s)
{
    struct ndis_native *n=&s->native;
    if(!n->netif) return true;
    if((n->nonpci && !n->pccard) || n->host.state!=NDIS_HOST_STOPPED || n->retained ||
       !netif_retire_external(n->netif,n,n->host.retired_generation)) return false;
    n->netif=NULL;return true;
}
static bool retire_team(struct installed *l)
{
    if(l->team_count && !config_saved(l)) { l->team_retire_pending=true;return false; }
    for(unsigned k=0;k<l->team_count;k++)
        if(!ndis_native_config_member_split(&l->native,k,&l->team[k]->native)) {
            l->team_retire_pending=true;return false;
        }
    for(unsigned k=0;k<l->team_count;k++) {
        struct installed *m=l->team[k];
        m->leader=NULL;m->member_index=0;m->team_name[0]=0;
        m->activation.state=NDIS_ACT_SKIPPED;
        m->native.host.state=NDIS_HOST_STOPPED; /* members had no separate task */
        m->pci_restart=!m->pci_absent;
    }
    l->team_count=0;memset(l->team,0,sizeof(l->team));l->team_name[0]=0;
    l->team_retire_pending=false;l->pci_restart=!l->pci_absent;
    return true;
}
/* fx-ndis round 24: the export drivers the driver imports (NVIDIA's
 * NVNRM.SYS, NVSNPU.SYS), loaded into the same host first as Windows'
 * MiResolveImageReferences loads them (ReactOS 0.4.15 ntoskrnl/mm/ARM3/
 * sysldr.c): each file from the installed package, else
 * <Windows>\SYSTEM32\DRIVERS (ndis_package_driver_file, where the INF's
 * CopyFiles put it), read once and kept until the host's images are loaded. */
/* fx-ndis round 33 (lead decision 4a, mixed-driver teams: e100 with e1000
 * under one Intel ANS team): the miniport drivers of the group's members
 * that are not the host's own, one per service (a Windows service has one
 * ImagePath: the members of one service share one image and one
 * DriverEntry), each named by the package of its first member, its image
 * read from that package (file, bytes) and planned as a module of the host
 * (planned). */
struct team_drivers {
    const struct ndp_manifest *package[NDIS_TEAM_MEMBERS-1];
    void *file[NDIS_TEAM_MEMBERS-1];uint32_t bytes[NDIS_TEAM_MEMBERS-1];
    bool planned[NDIS_TEAM_MEMBERS-1];
    bool excluded[NDIS_TEAM_MEMBERS-1];     /* round 33 (lead): its image did not load (team_prepare) */
    unsigned count;
};
static bool same_service(const struct ndp_manifest *a,const struct ndp_manifest *b)
{ return a && b && a->service[0] && ciuki_ndis_ansi_compare(a->service,b->service,0); }
/* Member k's driver: -1 the host's own, else its index in t. */
static int team_driver_of(const struct team_drivers *t,const struct installed *s,unsigned k)
{
    const struct ndp_manifest *m=s->team[k]->package;
    if(same_service(m,s->package)) return -1;
    for(unsigned d=0;d<t->count;d++) if(same_service(m,t->package[d])) return (int)d;
    return -1;
}
static void team_drivers_of(const struct installed *s,struct team_drivers *t)
{
    memset(t,0,sizeof(*t));
    for(unsigned k=0;k<s->team_count && t->count<NDIS_TEAM_MEMBERS-1;k++) {
        const struct ndp_manifest *m=s->team[k]->package;bool known=same_service(m,s->package);
        for(unsigned d=0;d<t->count && !known;d++) known=same_service(m,t->package[d]);
        if(!known) t->package[t->count++]=m;
    }
}
struct module_files {
    const struct ndp_manifest *package,*bus;unsigned count; /* round 26: the bus package's files too */
    const struct ndp_manifest *protocol[NDIS_BIND_PROTOCOLS];unsigned protocols;   /* round 30/31: the protocols' */
    const struct ndp_manifest *child_bus[NDIS_BUS_CHILD_PACKAGES];unsigned child_buses;   /* round 32: the child buses' */
    struct team_drivers *team;             /* round 33: the members' other drivers (their packages' files too) */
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
            for(unsigned d=0;m->team && d<m->team->count && !from;d++) {  /* round 33: a member driver's export drivers */
                size=0;
                if(!ndis_package_driver_file(m->team->package[d],name,0,0,0,&size) && size) from=m->team->package[d];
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
static __attribute__((noinline)) int bus_plan(struct installed *s,const void *bus_file,uint32_t bus_bytes,struct module_files *files,struct ndis_module_plan *plan)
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
static __attribute__((noinline)) int protocol_plan(struct installed *s,unsigned c,const void *file,uint32_t bytes,struct module_files *files,struct ndis_module_plan *plan)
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
static __attribute__((noinline)) void child_bus_plan(struct installed *s,struct module_files *files,struct ndis_module_plan *plan)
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
static bool child_bus_order(struct installed *s,unsigned index,const struct ndp_manifest *bus)
{
    if(s->bus_only) return true;
    const int order=ndis_package_compare_order(s->package,bus);
    if(!order) return false;
    struct ndis_bus *b=&s->bus_host->bus;
    if(b->drivers && index<b->driver_count) b->drivers[index].net_precedes=order<0;
    return true;
}
static bool child_bus_drivers(struct installed *s)
{
    struct ndis_native *n=&s->native;
    for(unsigned k=0;k<s->child_bus_count;k++) {
        const struct ndp_manifest *m=s->child_bus[k].package;const struct ntimage *image=0;char name[NDIS_MODULE_NAME],label[128];
        if(!m || !ndis_module_name(m->files[m->binary].name,name)) continue;
        for(unsigned i=0;i<n->module_count;i++) if(n->modules[i] && !strncmp(n->modules[i]->name,name,NDIS_MODULE_NAME)) image=&n->modules[i]->image;
        ksnprintf(label,sizeof(label),"%s",m->name);
        const int d=image?ndis_bus_add_driver(&s->bus_host->bus,m->hardware_id,image->pe.base,image->pe.size,image->pe.base+image->pe.entry,
                                              m->service,label):-1;
        if(d<0) klog("[ndis] %s: bus driver %s for device %s not registered",s->owner,m->service,m->hardware_id);
        else { (void)ndis_bus_driver_dated(&s->bus_host->bus,(unsigned)d,m->driver_version);if(!child_bus_order(s,(unsigned)d,m)) return false; }   /* round 33 (decision 3b) */
    }
    return true;
}
/* fx-ndis round 33 (decision 4a): each member driver's image after the
 * modules planned so far, its own export drivers not loaded already before
 * it (one address space holds them all, as Windows' MmLoadSystemImage
 * loads a driver with its imports). One that cannot be planned is not
 * loaded; its members leave the group (team_drop). */
static __attribute__((noinline)) void team_driver_plan(struct installed *s,struct team_drivers *t,struct module_files *files,struct ndis_module_plan *plan)
{
    for(unsigned d=0;t && d<t->count;d++) {
        t->planned[d]=false;
        if(t->excluded[d]) continue;                                    /* its image did not load (team_prepare) */
        const struct ndp_manifest *m=t->package[d];
        struct ndis_module_plan own,merged=*plan;const char *why=0;char name[NDIS_MODULE_NAME];
        bool ok=t->file[d] && ndis_module_name(m->files[m->binary].name,name) &&
                ndis_module_plan(m->files[m->binary].name,t->file[d],t->bytes[d],module_fetch,files,&own,&why);
        for(unsigned i=0;ok && i<=own.count;i++) {
            const char *module=i<own.count?own.name[i]:name;bool present=false;
            for(unsigned j=0;j<merged.count;j++) if(!strncmp(merged.name[j],module,NDIS_MODULE_NAME)) present=true;
            if(present && i==own.count) ok=false;                      /* another image already has its name */
            if(present) continue;
            if(merged.count>=NDIS_HOST_MODULES-1u) ok=false;
            else memcpy(merged.name[merged.count++],module,NDIS_MODULE_NAME);
        }
        if(ok) { *plan=merged;t->planned[d]=true; }
        else klog("[ndis] %s: team member driver %s not loaded (%s)",s->owner,m->service,why?why:"module-plan");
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
    team_driver_plan(s,files->team,files,&plan);                        /* round 33 */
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
        int driver=-1;char driver_name[NDIS_MODULE_NAME];                 /* round 33: a member driver's own image */
        for(unsigned d=0;files->team && d<files->team->count && driver<0;d++) {
            const struct ndp_manifest *dm=files->team->package[d];
            if(files->team->planned[d] && ndis_module_name(dm->files[dm->binary].name,driver_name) &&
               !strncmp(driver_name,plan.name[i],NDIS_MODULE_NAME)) driver=(int)d;
        }
        if(s->bus_package && ndis_module_name(s->bus_package->files[s->bus_package->binary].name,bus_name) &&
           !strncmp(bus_name,plan.name[i],NDIS_MODULE_NAME)) { data=bus_file;size=bus_bytes; }
        else if(driver>=0) { data=files->team->file[driver];size=files->team->bytes[driver]; }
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
    if(!s->bus_only) ndis_bus_net_dated(&s->bus_host->bus,s->package->driver_version);   /* round 33 (decision 3b) */
    if(!child_bus_drivers(s)) return 0;                                /* catalogue changed during selection */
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
/* fx-ndis round 33 (lead, agent C): the host's images load at once
 * (ndis_native_prepare); when they do not and other drivers were planned,
 * the driver whose image does not load is found by loading without one of
 * them at a time, then without all, as Windows fails only that driver's
 * load (its devices show the problem; MmLoadSystemImage of one driver does
 * not touch another's): its members leave the group (team_drop) and the
 * others start. attempt plans and prepares once (a failed prepare is
 * discarded whole); 1 when one attempt succeeded. */
static int team_prepare(struct team_drivers *t,int (*attempt)(void *),void *ctx)
{
    if(attempt(ctx)) return 1;
    bool any=false;
    for(unsigned d=0;d<t->count;d++) any|=t->planned[d];
    if(!any) return 0;
    for(unsigned d=0;d<t->count;d++) {
        if(!t->planned[d]) continue;
        t->excluded[d]=true;
        if(attempt(ctx)) { klog("[ndis] team member driver %s did not load; its adapters leave the team",t->package[d]->service);return 1; }
        t->excluded[d]=false;
    }
    for(unsigned d=0;d<t->count;d++) t->excluded[d]=true;
    if(attempt(ctx)) { klog("[ndis] the team members' drivers did not load; their adapters leave the team");return 1; }
    return 0;
}
struct prepare_attempt {
    struct installed *s;const void *file;uint32_t bytes;struct module_files *files;
    struct ndis_native_module_source *sources;unsigned *count;const void *bus_file;uint32_t bus_bytes;
    void *const *protocol_file;const uint32_t *protocol_bytes;uint32_t remaining;
};
static int prepare_once(void *ctx)
{
    struct prepare_attempt *a=ctx;struct installed *s=a->s;
    if(generation==UINT32_MAX || s->native.retained) return 0;
    if(s->native.pccard) {
        struct ndis_pccard *c=s->native.pccard;
        if(!ndis_pccard_provider(c,&s->native,generation)) return 0;
        s->native.memory.generation=generation;
        s->native.memory.vxd_provider=&c->backend.provider;
    }
    return modules_plan(s,a->file,a->bytes,a->files,a->sources,a->count,a->bus_file,a->bus_bytes,a->protocol_file,a->protocol_bytes) &&
           ndis_native_prepare(&s->native,&s->image,a->file,a->bytes,s->path,generation++,a->remaining,IMAGE_BASE,RUNTIME_BASE,
                               a->sources,*a->count);
}
/* fx-ndis round 33 (decision 4a): member k leaves the group before the
 * host claims its function (its driver could not be loaded into the host):
 * its attempt record, opened with the group's, is closed, and it shows the
 * problem; Enable starts it alone (ndis_installed_control, SKIPPED). */
static void team_drop(struct installed *s,unsigned k,const char *why)
{
    struct installed *b=s->team[k];
    (void)kattempt_clear(&b->attempt,false);
    for(unsigned j=k;j+1<s->team_count;j++) { s->team[j]=s->team[j+1];s->team[j]->member_index=j; }
    s->team[--s->team_count]=0;
    b->leader=0;b->member_index=0;b->team_name[0]=0;b->activation.state=NDIS_ACT_SKIPPED;reason(b,why);
    klog("[ndis] %s: %s leaves the team (%s)",s->owner,b->owner,why);
    if(!s->team_count) s->team_name[0]=0;
}
static int start(void *ctx)
{
    struct installed *s=ctx;struct ndis_native *n=&s->native;
    if(n->host.state==NDIS_HOST_STOPPED) {
        /* Only the proved orderly path reaches STOPPED. Configuration
         * writes have boot lifetime; driver objects and callback tokens do
         * not survive a fresh DriverEntry. The netif publisher reuses the
         * stopped row by its stable ISA instance path. */
        const struct ndis_isa_identity id=n->isa_id;
        const struct ndis_cm_assignment assignment=n->isa;
        const struct pci_func pci=n->pci;
        const bool nonpci=n->nonpci;
        struct ndis_pccard *pccard=n->pccard;
        struct ndis_config_write *written=n->config_writes;
        struct ndis_config_volatile *volatile_keys=n->config_volatile;
        const uint32_t written_bytes=n->config_write_bytes;
        const uint32_t sequence=n->config_sequence,persisted=n->config_persisted;
        const uint32_t bus_sequence=n->config_bus_sequence,bus_persisted=n->config_bus_persisted;
        uint32_t component_sequence[NDIS_BIND_PROTOCOLS],component_persisted[NDIS_BIND_PROTOCOLS];
        memcpy(component_sequence,n->config_component_sequence,sizeof(component_sequence));
        memcpy(component_persisted,n->config_component_persisted,sizeof(component_persisted));
        memset(n,0,sizeof(*n));n->pccard=pccard;n->nonpci=nonpci;n->isa_id=id;n->isa=assignment;n->pci=pci;
        n->config_writes=written;n->config_volatile=volatile_keys;n->config_write_bytes=written_bytes;
        n->config_sequence=sequence;n->config_persisted=persisted;
        n->config_bus_sequence=bus_sequence;n->config_bus_persisted=bus_persisted;
        memcpy(n->config_component_sequence,component_sequence,sizeof(component_sequence));
        memcpy(n->config_component_persisted,component_persisted,sizeof(component_persisted));
        s->prepared=s->claimed=false;s->claim_count=0;
    }
    if(n->pccard && ndis_pccard_configure(n->pccard)) return 0;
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
    /* Round 33 (decision 4a): the members' other drivers, each image read
     * from its own package. */
    struct team_drivers team;team_drivers_of(s,&team);
    for(unsigned d=0;d<team.count;d++) {
        const struct ndp_manifest *dm=team.package[d];
        team.bytes[d]=dm->files[dm->binary].bytes;
        team.file[d]=team.bytes[d]?desktop_buffer_alloc(team.bytes[d],MM_NET):0;
        if(team.file[d] && !ndis_package_read_file(dm,dm->binary,team.file[d],team.bytes[d])) {
            desktop_buffer_free(team.file[d],team.bytes[d],MM_NET);team.file[d]=0;
        }
    }
    if(files) files->team=&team;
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
        ndis_package_read_file(s->package,s->package->binary,file,bytes);
    if(ok) {   /* round 33 (lead): a member driver that does not load leaves only its own members out */
        struct prepare_attempt attempt={s,file,bytes,files,sources,&module_count,bus_file,bus_bytes,protocol_file,protocol_bytes,remaining};
        ok=team_prepare(&team,prepare_once,&attempt);
    }
    if(files) { module_files_free(files);desktop_buffer_free(files,sizeof(*files),MM_NET); }
    if(bus_file) desktop_buffer_free(bus_file,bus_bytes,MM_NET);
    for(unsigned c=0;c<s->component_count;c++) if(protocol_file[c]) desktop_buffer_free(protocol_file[c],protocol_bytes[c],MM_NET);
    for(unsigned d=0;d<team.count;d++) if(team.file[d]) { desktop_buffer_free(team.file[d],team.bytes[d],MM_NET);team.file[d]=0; }
    desktop_buffer_free(file,bytes,MM_NET);if(!ok) return 0;
    /* Round 33 (decision 4a): a member whose driver could not be loaded
     * leaves the group; the others run. */
    for(unsigned k=s->team_count;k-->0;) {
        const int d=team_driver_of(&team,s,k);
        if(d>=0 && !team.planned[d]) team_drop(s,k,"team_member_driver_not_loaded");
    }
    s->prepared=true;n->worker_context=s;n->wake_worker=wake;n->complete_tx=tx_done;n->packet_admission=&s->activation;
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
    int irq=-1;gen_t irq_generation=0;
    if(n->pccard) {
        n->owner=s->owner;
        if(!ndis_pccard_grants(n)) return 0;
        s->claimed=true;
    } else if(n->nonpci) {
        if(ndis_isa_claim(&n->isa,s->owner,&n->isa_claims)) return 0;
        ndis_isa_pin(s->index);s->claimed=true;n->owner=s->owner;
        if(!ndis_native_isa_setup(n)) return 0;
        if(ndis_sysdma_kernel_ops) ndis_sysdma_kernel_ops(n);
        if(!n->hardware->stop(n) || ndis_isa_activate(s->index,&n->isa,&n->isa_claims)) return 0;
        uint32_t va=0x80000000u;unsigned grant=0;
        for(unsigned i=0;i<n->isa.count;i++) {
            const struct ndis_cm_item *x=&n->isa.item[i];
            const int c=n->isa_claims.handle[i];const gen_t g=n->isa_claims.generation[i];
            if(x->type==NDIS_CM_IRQ) {
                if(x->start==n->pci.irq_line) { irq=c;irq_generation=g; }
            }
            else if(x->type==NDIS_CM_IO && !(x->flags&NDIS_CM_IO_MEMORY)) {
                unsigned k=n->host.port_count;
                if(k>=sizeof(n->host.ports)/sizeof(n->host.ports[0]) || x->start>=65536 || x->length>65536-x->start) return 0;
                n->host.ports[k]=(struct arch_io_range){x->start,x->start+x->length};
                n->port_claim[k]=c;n->port_generation[k]=g;n->host.port_count++;
            } else if(x->type==NDIS_CM_MEM || (x->type==NDIS_CM_IO && (x->flags&NDIS_CM_IO_MEMORY))) {
                if((x->start&4095) || (x->length&4095) || grant>=NDIS_HOST_MAPS || x->length>0xb0000000u-va ||
                   !ndis_user_grant_bar(&n->memory,grant,c,g,x->start,x->length)) return 0;
                n->memory.grant[grant++].view.va=va;va+=x->length;
            }
        }
        if(irq<0) return 0;
    } else {
    irq=claim(s,RES_IRQ,s->pci.irq_line,1,true);if(irq<0) return 0;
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
        irq_generation=s->generations[0];
    }
    struct ndis_channel_shared *shared=P2V(n->runtime_physical+n->shared_address-n->runtime_base);
    if(!ndis_native_bind(n,n->task,&s->image,s->index,irq,irq_generation,s->owner,n->memory.generation,
        n->host.dispatcher,n->host.dispatch_stack[NDIS_HOST_DEPTH-1],NDIS_DISPATCH_STACK_BYTES,shared,!n->nonpci) || !parameters(s) || !instance_name(s)) return 0;
    /* Round 33 (decision 4a): each other driver's DRIVER_OBJECT and
     * RegistryPath (its own service key, as the I/O manager passes them), and
     * the members it drives; its DriverEntry runs at its first member's turn. */
    for(unsigned d=0;d<team.count;d++) {
        if(!team.planned[d]) continue;
        const struct ndp_manifest *dm=team.package[d];const struct ntimage *image=0;char name[NDIS_MODULE_NAME];uint32_t object,key;
        if(!ndis_module_name(dm->files[dm->binary].name,name)) return 0;
        for(unsigned i=0;i<n->module_count;i++) if(n->modules[i] && !strncmp(n->modules[i]->name,name,NDIS_MODULE_NAME)) image=&n->modules[i]->image;
        if(!image || !driver_arguments(s,image,dm->service,&object,&key)) return 0;
        for(unsigned k=0;k<s->team_count;k++)
            if(team_driver_of(&team,s,k)==(int)d && !ndis_native_member_driver(n,k,image->pe.base+image->pe.entry,object,key)) return 0;
        klog("[ndis] %s: team driver %s (%s) loaded for its adapters",s->owner,dm->service,name);
    }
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
        if(n->fullmac) {
            int r=ndis_native_fullmac_admin(n,enabled);
            if(r<0) { n->miniport.admin_transition=false;s->control_busy=false;return 0; }
            pending|=!r;
        }
        if(pending) task_sleep_ms(1);
    }
    uint32_t filter=enabled && !(n->fullmac && n->miniport.medium)?9u:0u;
    int ok=!pending && (n->fullmac?ndis_native_fullmac_oid(n,true,0x1010e,&filter,4):ndis_mp_oid(&n->miniport,true,0x1010e,&filter,4));
    while(ok && n->miniport.control.live && ndis_execution_now()<end && ndis_host_live(&n->host)) { ndis_native_poll(n);task_sleep_ms(1); }
    ok=ok && !n->miniport.control.live && n->miniport.control.status==NDIS_SUCCESS && ndis_host_live(&n->host);
    if(ok && n->fullmac) n->miniport.filter=filter;
    n->miniport.admin_disabled=!enabled;n->miniport.admin_transition=false;s->control_busy=false;
    if(ok && n->netif) { n->netif->running=enabled;n->netif->administratively_down=!enabled;n->netif->stopping=false;n->netif->reason=enabled?"ndis_running":"disabled";net_state_changed(); }
    reason(s,ok?(enabled?"running":"disabled"):"admin_failed");return ok;
}
/* Learn a real ARP peer, then ask for its address with SPA=0 (no guessed local
 * IPv4 address). Only the matching reply and final TX completion pass. */
static void probe(struct installed *s)
{
    struct ndis_native *n=&s->native;unsigned length=0;
    if(n->fullmac && n->miniport.medium) return; /* protocols generate traffic on this medium */
    if(n->miniport.medium==NDIS_MEDIUM_IRDA) {
        if(ndis_irda_poll(&n->irda,&n->channel,&s->activation,ndis_execution_now(),&s->probe_token)<0)
            ndis_activation_fault(&s->activation,"ndis-irda-ring-validation");
        return;
    }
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
        if(!service_stop_one(s)) reason(s,"child_device_gone");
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
 * DriverEntry, AddDevice on the devnode, START, BusRelations). A load
 * failure leaves the host running; the package waits for the next start.
 * fx-ndis round 33 (agent B, decision 3c): a loaded package that was
 * replaced or removed leaves first, in place: the devnodes its driver drives
 * are removed alone (bus.h ndis_bus_host_driver_remove), its DriverUnload
 * and image go as a held driver's (native.h ndis_native_driver_release),
 * then the new package (if any) loads and the walk gives it the devnodes.
 * The network child below one of those devnodes is halted in the running
 * host before its REMOVE and bound again on the new driver's device
 * (child_net_halt, child_net_rebind); a removal relation outside the
 * devnode restarts the host (rescan, child_installed); a vetoed removal
 * needs the restart Windows asks for (code 14 on the devnodes). */
#define NDIS_CHILD_BUS_RELEASE_US 5000000u
static int ndis_installed_devnode_busy_of(struct installed *s,const char *id);
static int child_bus_slot(const struct installed *s,const struct ndp_manifest *m)
{
    const struct ndis_native *n=&s->native;char name[NDIS_MODULE_NAME];int slot=-1;
    if(m && ndis_module_name(m->files[m->binary].name,name))
        for(unsigned i=0;i<n->module_count;i++) if(n->modules[i] && !strncmp(n->modules[i]->name,name,NDIS_MODULE_NAME)) slot=(int)i;
    return slot;
}
static void child_bus_forget(struct installed *s,unsigned j)
{
    ndis_package_release(s->child_bus[j].package);
    for(unsigned k=j+1u;k<s->child_bus_count;k++) s->child_bus[k-1u]=s->child_bus[k];
    memset(&s->child_bus[--s->child_bus_count],0,sizeof(s->child_bus[0]));
}
/* Loaded package j is no longer installed: its driver leaves its devnodes. */
static void child_bus_leave(struct installed *s,unsigned j)
{
    struct ndis_bus_host *h=s->bus_host;struct ndis_native *n=&s->native;
    const struct ndp_manifest *m=s->child_bus[j].package;
    const int slot=child_bus_slot(s,m);int d=-1;
    for(unsigned i=0;slot>=0 && i<h->bus.driver_count;i++) {
        const struct ndis_bus_driver *v=&h->bus.drivers[i];
        if(v->image_start==n->modules[slot]->image.pe.base && v->state!=NDIS_BUS_DRIVER_RETIRED && v->state!=NDIS_BUS_DRIVER_UNLOADED) d=(int)i;
    }
    if(d<0) {                                                            /* never registered: its image only */
        klog("[ndis] %s: bus driver %s for devnode %s leaves (not registered)",s->owner,m->service,m->hardware_id);
        if(slot>=0) (void)ndis_native_module_unload(n,(unsigned)slot);
        child_bus_forget(s,j);s->child_buses_dirty=true;return;
    }
    if(!ndis_bus_host_driver_remove(h,(unsigned)d)) { s->child_buses_dirty=true;return; }   /* busy: the next pass */
    klog("[ndis] %s: bus driver %s leaves devnode %s in place",s->owner,m->service,m->hardware_id);
    s->child_bus_replace.phase=1;s->child_bus_replace.driver=(unsigned)d;s->child_bus_replace.object=0;
    s->child_buses_dirty=true;
}
/* fx-ndis round 33 (lead, decision 3c): the network child lies below the
 * devnode whose driver changes. Windows removes that subtree alone: NDIS
 * gets the child's IRP_MN_REMOVE_DEVICE, unbinds its protocols and calls
 * MiniportHalt (ReactOS 0.4.15 drivers/network/ndis/ndis/miniport.c
 * NdisIDispatchPnp -> NdisIPnPRemoveDevice -> NdisIPnPStopDevice), and
 * after the new bus driver reports the device again NDIS's AddDevice and
 * IRP_MN_START_DEVICE run MiniportInitialize on it. Here the bus removal
 * stops before that REMOVE (bus.h net_halt_wanted); the miniport is halted
 * in the running host (ndis_mp_halt: protocols unbound first; it leaves the
 * binding engine as a Disable's first adapter does, admin_halted), then
 * ndis_bus_net_halted lets the REMOVE go on. Bounded as a protocol unbind
 * plus the halt; a halt that does not end stops the host (a contained
 * fault, attempt record). The driver's registration stays: DriverEntry is
 * not run again, as in agent H's in-host restart (ndis_mp_readapt). */
#define NDIS_CHILD_HALT_US 2000000u
static void child_net_halt(struct installed *s)
{
    struct ndis_native *n=&s->native;struct ndis_miniport *m=&n->miniport;const uint64_t now=ndis_execution_now();
    if(!s->child_net.halting) {
        s->child_net.halting=true;s->child_net.halt_due=now+NDIS_BIND_PENDING_US+NDIS_CHILD_HALT_US;m->admin_halted=true;
        if(n->netif) { n->netif->running=false;n->netif->administratively_down=true;n->netif->reason="child_device_restarting";net_state_changed(); }
        reason(s,"child_device_restarting");
        klog("[ndis] %s: the network device is removed with its parent bus device; its miniport halts",s->owner);
    }
    if(m->state==NDIS_MP_RUNNING) (void)ndis_mp_halt(m);
    if((m->state==NDIS_MP_STOPPED || m->state==NDIS_MP_FAILED) && (!n->upper.live || !n->upper.published)) {
        s->child_net.halting=false;(void)ndis_bus_net_halted(&s->bus_host->bus);return;
    }
    if(now>=s->child_net.halt_due) { s->child_net.halting=false;ndis_host_stop(&n->host,"child-halt-hang",0,0,now); }
}
/* After the replacement and the new driver's walk: NDIS's child again, as at
 * the host's start (bus_step): its devnode selected from the tree, NDIS's
 * AddDevice and START on the new child PDO, then MiniportInitialize on the
 * kept registration (ndis_mp_readapt). No matching device, a failed START or
 * MiniportInitialize is the child's own problem; the bus runs on. */
static void child_net_rebind(struct installed *s)
{
    struct ndis_bus_host *h=s->bus_host;struct ndis_native *n=&s->native;struct ndis_miniport *m=&n->miniport;
    s->child_buses_dirty=true;
    const uint64_t now=ndis_execution_now();int r;
    switch(s->child_net.rebind) {
    case 0:
        if(!ndis_bus_host_rebind(h)) return;                            /* the walk still runs */
        s->child_net.rebind=1;reason(s,"enumerating_child_device");return;
    case 1:
        if((r=ndis_bus_host_poll(h,now,s->package->hardware_id))==-EAGAIN) return;
        if(r || h->state!=NDIS_BUS_HOST_ENUMERATED) break;
        if(h->child==NDIS_BUS_NO_CHILD) { s->child_net.rebind=0;s->child_buses_dirty=false;child_reason(s);return; }
        if(!ndis_bus_host_attach(h)) break;
        n->services.child.name=s->package->name;n->services.child.class_name=s->package->class_name;
        n->services.child.class_guid=s->package->class_guid;
        if(!ndis_bus_host_child_start(h)) break;
        s->child_net.rebind=2;reason(s,"starting_child_device");return;
    case 2:
        if((r=ndis_bus_host_poll(h,now,s->package->hardware_id))==-EAGAIN) return;
        if(r==-ENODEV && h->state==NDIS_BUS_HOST_CHILD_PROBLEM) { s->child_net.rebind=0;s->child_buses_dirty=false;child_reason(s);return; }
        if(r || h->state!=NDIS_BUS_HOST_READY) break;
        if(!ndis_mp_readapt(m)) {
            if(!ndis_host_live(&n->host) || !ndis_bus_host_child_failed(h,NDIS_PNP_PROBLEM_FAILED_START,"initialize-failed")) break;
            s->child_net.rebind=0;s->child_buses_dirty=false;child_reason(s);return;
        }
        s->child_net.rebind=3;reason(s,"initializing");return;
    case 3:
        if(m->state==NDIS_MP_RUNNING) {
            s->child_net.rebind=0;s->child_buses_dirty=false;
            if(n->netif) { n->netif->running=true;n->netif->administratively_down=false;n->netif->reason="ndis_running";net_state_changed(); }
            reason(s,"running");klog("[ndis] %s: the network device runs again on its new bus device",s->owner);
            return;
        }
        if(m->state!=NDIS_MP_STOPPED || !m->init_failed) return;
        if(!ndis_bus_host_child_failed(h,NDIS_PNP_PROBLEM_FAILED_START,"initialize-failed")) break;
        s->child_net.rebind=0;s->child_buses_dirty=false;child_reason(s);return;
    default: break;
    }
    s->child_net.rebind=0;s->child_buses_dirty=false;
    if(ndis_host_live(&n->host)) ndis_activation_fault(&s->activation,"ndis-child-rebind");
}
void ndis_installed_schedule(void);
static void child_bus_replace_step(struct installed *s)
{
    struct ndis_bus_host *h=s->bus_host;struct ndis_native *n=&s->native;
    __typeof__(s->child_bus_replace) *x=&s->child_bus_replace;
    if(x->phase==3) return;                                              /* the restart Windows asks for */
    s->child_buses_dirty=true;                                           /* polled until it ends */
    if(x->phase==1) {
        if(h->replacing || !h->replace_done) {                           /* bus_service drives it */
            if(h->bus.net_halt_wanted && !h->bus.net_halted) child_net_halt(s);   /* round 33 (lead) */
            return;
        }
        h->replace_done=false;
        const struct ndis_bus_driver *v=x->driver<h->bus.driver_count?&h->bus.drivers[x->driver]:0;
        unsigned j=0;
        while(v && j<s->child_bus_count) {
            const int slot=child_bus_slot(s,s->child_bus[j].package);
            if(slot>=0 && n->modules[slot]->image.pe.base==v->image_start) break;
            j++;
        }
        if(h->replace_result==-EXDEV) {
            /* A removal relation outside the devnode's subtree: a wider
             * removal; nothing more until the host's restart (rescan). */
            klog("[ndis] %s: the bus driver's devnode has removal relations outside it; the host restarts",s->owner);
            x->phase=3;s->child_buses_restart=true;s->child_buses_dirty=false;ndis_installed_schedule();return;
        }
        if(h->replace_result!=1 || !v) {
            klog("[ndis] %s: the devnode's removal was vetoed; the new driver needs a restart",s->owner);
            x->phase=3;s->child_buses_dirty=false;return;
        }
        const int slot=j<s->child_bus_count?child_bus_slot(s,s->child_bus[j].package):-1;
        uint32_t unload=0;
        if(v->object && !n->nt.ops.read(n->nt.ops.context,v->object+0x34,&unload,4)) unload=0;
        if(v->object && unload && ndis_native_driver_release(n,v->object,unload,slot)) {
            x->object=v->object;x->due=ndis_execution_now()+NDIS_CHILD_BUS_RELEASE_US;x->phase=2;
        } else {
            /* Never entered: its image goes now; no DriverUnload: it stays
             * loaded (ReactOS IopUnloadDriver), a new image of the same
             * name waits for the restart. */
            if(!v->object && slot>=0) (void)ndis_native_module_unload(n,(unsigned)slot);
            x->phase=0;
        }
        if(j<s->child_bus_count) child_bus_forget(s,j);
        return;
    }
    if(x->phase==2) {
        const int held=ndis_native_driver_held(n,x->object);
        if(held==1 && ndis_execution_now()<x->due) return;
        if(held) klog("[ndis] %s: the old bus driver image stays loaded (%s)",s->owner,held==2?"device objects remain":"unload pending");
        x->phase=0;
    }
}
/* A package that could not load because the image it replaces is still
 * loaded: its devnodes need the restart Windows asks for (code 14). */
static void child_bus_needs_restart(struct installed *s,const struct ndp_manifest *m)
{
    struct ndis_bus *b=&s->bus_host->bus;
    for(unsigned k=0;k<b->children;k++) {
        struct ndis_bus_child *c=&b->child[k];
        if(c->removed || c->gone || c->driver || c->problem || !c->hardware_ok) continue;
        for(const char *id=c->hardware_ids;*id && id<c->hardware_ids+sizeof(c->hardware_ids);id+=strlen(id)+1)
            if(ciuki_ndis_ansi_compare(id,m->hardware_id,0)) { c->problem=NDIS_PNP_PROBLEM_NEED_RESTART;c->problem_reason="restart-needed";break; }
    }
}
static void child_buses_hot(struct installed *s)
{
    if(!s->bus_host || !ndis_host_live(&s->native.host) || s->native.host.depth || s->bus_host->reenumerating) return;
    if(s->child_bus_replace.phase) { child_bus_replace_step(s);if(s->child_bus_replace.phase) return; }
    s->child_buses_dirty=false;
    struct ndis_child_bus_package now[NDIS_BUS_CHILD_PACKAGES];
    const unsigned n=ndis_package_child_buses(&s->pci,now,NDIS_BUS_CHILD_PACKAGES);
    /* Round 33: a loaded package no longer installed leaves first. */
    for(unsigned j=0;j<s->child_bus_count;j++) {
        bool kept=false;
        for(unsigned k=0;k<n;k++) if(same_record(s->child_bus[j].package,now[k].package)) kept=true;
        if(kept) continue;
        for(unsigned k=0;k<n;k++) ndis_package_release(now[k].package);
        child_bus_leave(s,j);return;
    }
    bool added=false;
    for(unsigned k=0;k<n;k++) {
        bool loaded=false;
        for(unsigned j=0;j<s->child_bus_count;j++) if(same_record(s->child_bus[j].package,now[k].package)) loaded=true;
        if(loaded || s->child_bus_count>=NDIS_BUS_CHILD_PACKAGES || ndis_installed_devnode_busy_of(s,now[k].package->hardware_id)) {
            ndis_package_release(now[k].package);continue;
        }
        const struct ndp_manifest *m=now[k].package;unsigned slot=0,count=0;char label[128];
        if(!image_hot_load(s,m,false,&slot,&count)) {
            if(child_bus_slot(s,m)>=0) child_bus_needs_restart(s,m);     /* round 33: its name is still loaded */
            ndis_package_release(now[k].package);continue;
        }
        const struct ntimage *image=&s->native.modules[slot]->image;
        ciuki_ansi_label_utf8(m->name,sizeof(m->name),label,sizeof(label));
        const int d=ndis_bus_add_driver(&s->bus_host->bus,m->hardware_id,image->pe.base,image->pe.size,image->pe.base+image->pe.entry,
                                        m->service,label);
        if(d<0) { (void)ndis_native_module_unload(&s->native,slot);ndis_package_release(now[k].package);continue; }
        (void)ndis_bus_driver_dated(&s->bus_host->bus,(unsigned)d,m->driver_version);   /* round 33 (decision 3b) */
        if(!child_bus_order(s,(unsigned)d,m)) {
            struct ndis_bus *b=&s->bus_host->bus;
            if(b->drivers && b->driver_count==(unsigned)d+1u) { memset(&b->drivers[d],0,sizeof(b->drivers[d]));b->driver_count--; }
            (void)ndis_native_module_unload(&s->native,slot);ndis_package_release(now[k].package);s->child_buses_dirty=true;continue;
        }
        s->child_bus[s->child_bus_count++]=now[k];added=true;
        klog("[ndis] %s: bus driver %s loaded into the running host for devnode %s",s->owner,m->service,m->hardware_id);
    }
    if(added && !ndis_bus_host_walk(s->bus_host)) s->child_buses_dirty=true;   /* the walk when the bus is idle */
    /* Round 33 (lead): NDIS's child again once the new driver's walk ended. */
    if(s->bus_host->rebind || s->child_net.rebind) { if(!added) child_net_rebind(s);else s->child_buses_dirty=true; }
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
/* ---- fx-ndis round 33 (lead decisions 2 and 7) ---- */
/* A package transaction is releasing components (ndis_installed_component_
 * release) and has not ended: the worker does not compare components with
 * the installed packages meanwhile (the store is the transaction's, and the
 * leaving package is still listed). Bounded: a transaction that never ends
 * (its broker died) stops holding the comparison off. */
#define NDIS_RELEASE_HOLD_US 120000000u
static uint64_t release_until;
static bool release_active(void) { return release_until && ndis_execution_now()<release_until; }
/* Driver images whose package change completes after a restart (decision
 * 7), by their SHA-256 (the record's seal changes with its ownership
 * binding; the image does not): an arriving package's image whose module
 * name is held, or a removed one's image that stays held. Runtime only, as
 * the restart clears it. */
#define NDIS_RESTART_IMAGES 8u
static uint8_t restart_image[NDIS_RESTART_IMAGES][32];static bool restart_used[NDIS_RESTART_IMAGES];static unsigned restart_next;
static const uint8_t *image_hash(const struct ndp_manifest *m) { return m->files[m->binary<NDP_FILES?m->binary:0].hash; }
static void restart_mark(const struct ndp_manifest *m)
{
    const uint8_t *hash=image_hash(m);
    for(unsigned j=0;j<NDIS_RESTART_IMAGES;j++) if(restart_used[j] && !memcmp(restart_image[j],hash,32)) return;
    memcpy(restart_image[restart_next],hash,32);restart_used[restart_next]=true;restart_next=(restart_next+1)%NDIS_RESTART_IMAGES;
}
/* An image of pm's module name stays loaded in s's host only because device
 * objects of its driver still exist (native.h held[]: ReactOS 0.4.15
 * IopUnloadDriver keeps a driver whose devices are referenced). */
static bool image_held(const struct installed *s,const struct ndp_manifest *pm)
{
    const struct ndis_native *n=&s->native;char name[NDIS_MODULE_NAME];
    if(!pm || !pm->file_count || pm->binary>=pm->file_count || !ndis_module_name(pm->files[pm->binary].name,name)) return false;
    for(unsigned i=0;i<NDIS_BIND_PROTOCOLS;i++) {
        const int m=n->held[i].module;
        if(n->held[i].live && m>=0 && (unsigned)m<n->module_count && n->modules[m] && !strncmp(n->modules[m]->name,name,NDIS_MODULE_NAME))
            return true;
    }
    return false;
}
/* The released component's newer written values (its record part), for
 * the transaction that asked for the release (one per host and release). */
static void release_record(struct installed *s,const struct installed_component *k,unsigned c)
{
    struct ndis_native *n=&s->native;const unsigned part=NDIS_CONFIG_PART_COMPONENT(c);
    const uint32_t sequence=ndis_native_config_part_sequence(n,part,false);
    if(k->config_blocked || sequence==ndis_native_config_part_sequence(n,part,true)) return;
    if(s->release_record) { klog("[ndis] %s: written values of %s not kept (another released component's are pending)",s->owner,k->package->package);return; }
    size_t cap=NDIS_CONFIG_HEADER+32+(size_t)n->config_write_bytes,bytes=0;
    if(cap>NDIS_CONFIG_RECORD_MAX) cap=NDIS_CONFIG_RECORD_MAX;
    uint8_t *record=desktop_buffer_alloc((uint32_t)cap,MM_NET);
    if(!record) { klog("[ndis] %s: written values of %s not kept (no memory)",s->owner,k->package->package);return; }
    if(!ndis_native_config_record_part(n,part,k->package->seal,record,cap,&bytes)) {
        desktop_buffer_free(record,(uint32_t)cap,MM_NET);klog("[ndis] %s: written values of %s not kept",s->owner,k->package->package);return;
    }
    s->release_record=record;s->release_cap=cap;s->release_bytes=bytes;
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
             * not retried until its package changes. Round 33 (lead
             * decision 7): an earlier image of the same name still held by
             * its device objects (removed or replaced while a handle was
             * open) is the restart Windows asks for: phase 6, code 14. */
            const bool held=image_held(s,list[i].protocol);
            struct installed_component *k=&s->component[slot];memset(k,0,sizeof(*k));
            k->package=list[i].protocol;k->virtual_package=list[i].virtual_package;list[i].protocol=list[i].virtual_package=0;
            k->phase=held?6:4;s->native.component_module[slot]=-1;
            if(held) {
                restart_mark(k->package);
                klog("[ndis] %s: protocol %s waits for a restart: its earlier image is still held by device objects (code 14)",
                     s->owner,k->package->service);
            }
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
     * store refuses them), then out of this host's store. Round 33 (lead
     * decision 2): a removal a package transaction asked for runs while that
     * transaction holds the store; the record goes back to it instead. */
    if(k->release) release_record(s,k,(unsigned)c);
    else if(sysvc_pack_config_store) persist_part(s,k->package,NDIS_CONFIG_PART_COMPONENT(c),&k->config_blocked);
    ndis_native_config_part_clear(n,NDIS_CONFIG_PART_COMPONENT(c));
    klog("[ndis] %s: protocol %s removed from the running host",s->owner,k->package->service);
    ndis_package_release(k->package);ndis_package_release(k->virtual_package);
    memset(k,0,sizeof(*k));memset(&n->ndis.component[c],0,sizeof(n->ndis.component[c]));n->component_module[c]=-1;
    components_trim(s);
    s->components_dirty=true;
}
static bool protocol_work_ready(const struct installed *s)
{
    bool raw=s->native.fullmac && s->native.miniport.medium;
    return (s->activation.state==NDIS_ACT_READY && (s->native.netif || s->native.miniport.medium==NDIS_MEDIUM_IRDA || raw)) ||
        (raw && s->activation.state==NDIS_ACT_TESTING);
}
static void service(void *arg)
{
    (void)arg;
    for(;;) {
        firmware_pnp_poll();
        for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
            struct installed *s __attribute__((cleanup(installed_unuse)))=installed_use(installed[i]);if(!s || s->isa_absent) continue;
            bool retry=!s->native.nonpci && s->native.host.state==NDIS_HOST_STOPPED &&
                (s->pci_restart || s->pci_absent) && !config_saved(s);
            persist_fault(s,ndis_execution_now());persist_config(s,ndis_execution_now());
            if(!s->native.nonpci && s->native.host.state==NDIS_HOST_STOPPED && s->native.netif && retire_netif(s) &&
               (s->pci_absent || s->pci_restart)) { (void)retire_team(s);ndis_installed_schedule(); }
            if(s->team_retire_pending && config_saved(s) && retire_team(s)) ndis_installed_schedule();
            if(retry && config_saved(s)) ndis_installed_schedule();
            if(s->activation.state==NDIS_ACT_BUS) {                     /* round 27: the bus driver's DPCs and timers */
                ndis_native_poll(&s->native);
                if(!ndis_host_live(&s->native.host)) { ndis_activation_fault(&s->activation,"ndis-host-quarantined");continue; }
                if(bus_service(s)) continue;
                /* Round 33 (agent B, decision 3c): devnode bus packages change in place. */
                if(s->child_buses_dirty && !s->control_busy) child_buses_hot(s);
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
                    if(!service_stop_one(s)) reason(s,"removed_by_driver");
                    continue;
                }
                if(s->activation.state==NDIS_ACT_READY && bus_service(s)) continue;
                const bool raw_mac=s->native.fullmac && s->native.miniport.medium;
                if(s->activation.state==NDIS_ACT_TESTING) { reason(s,raw_mac?"waiting_for_protocol_traffic":s->native.miniport.medium==NDIS_MEDIUM_IRDA?"waiting_for_irda_peer":"waiting_for_arp_check");probe(s); }
                ndis_activation_poll(&s->activation,ndis_execution_now());
                if(s->activation.state==NDIS_ACT_READY && !s->native.netif) {
                    s->native.bringup_passed=s->activation.tested;
                    if(raw_mac) reason(s,"running");
                    else if(s->native.miniport.medium==NDIS_MEDIUM_IRDA) {
                        if(ndis_irda_poll(&s->native.irda,&s->native.channel,NULL,ndis_execution_now(),NULL)<0)
                            ndis_activation_fault(&s->activation,"ndis-irda-ring-validation");
                        else reason(s,"running");
                    }
                    else if(!ndis_netif_publish(&s->native)) ndis_activation_fault(&s->activation,"ndis-netif-publish");
                    else reason(s,"running");
                }
                if(protocol_work_ready(s) && protocols_pending(s)) (void)protocol_step(s);
                /* Round 32 (hot binding): a removal in progress is driven to
                 * its end in every live state (an adapter stop waits for
                 * it); new protocols load into a running adapter. */
                else if(components_removing(s)) component_remove_step(s);
                else if(s->components_dirty && protocol_work_ready(s) && !s->control_busy &&
                        !release_active())                                 /* round 33: not while a transaction releases */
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
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && !installed[i]->native.nonpci && same(&installed[i]->pci,p)) {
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
 * again); a devnode without a driver, or no running host: not busy.
 * fx-ndis round 33 (agent B, decision 3c): a driven devnode is no longer
 * busy: the new package replaces its driver in place (child_buses_hot);
 * busy only while a replacement is in progress. */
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
    /* Round 33: a replacement in progress (not one waiting for a restart). */
    if(s->bus_host->replacing || s->child_bus_replace.phase==1 || s->child_bus_replace.phase==2) {
        for(unsigned k=0;k<b->children;k++) if(!b->child[k].removed && devnode_named(&b->child[k],devnode_id)) return 1;
    }
    return 0;
}
int ndis_installed_devnode_busy(const struct pci_func *p,const char *devnode_id)
{
    if(!p || !devnode_id || !devnode_id[0]) return 1;
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && !installed[i]->native.nonpci && same(&installed[i]->pci,p)) {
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
/* Round 33 (agent B): restart is ndis_installed_control (a host test's fake). */
static void child_installed_with(int (*restart)(const struct pci_func *,bool))
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct installed *s=installed[i];struct ndp_manifest *child=0;char path[240];
        /* Round 32: a bus package installed on (or removed from) a devnode
         * below a bus without a running network function restarts it the
         * same way, so the devnode gets (or loses) its driver. */
        if(!s) continue;
        /* fx-ndis round 33 (agent B, decision 3c): the network child lies
         * below a devnode whose driver changes: the host restarts. */
        if(s->child_buses_restart && (s->activation.state==NDIS_ACT_READY || s->activation.state==NDIS_ACT_BUS)) {
            s->child_buses_restart=false;
            if(service_stop_one(s)) continue;
            if(restart(&s->pci,true)) klog("[ndis] %s: devnode driver changed; restart failed",s->owner);
            continue;
        }
        if(s->activation.state!=NDIS_ACT_BUS) continue;
        const bool child_package=s->bus_only && ndis_package_find_kind(&s->pci,NDP_KIND_CHILD,&child,path);
        ndis_package_release(child);
        if(!child_package) {
            /* Round 33: a devnode's bus package changes in place
             * (child_buses_hot from the service loop), as with a network
             * child running. */
            if(child_buses_changed(s)) s->child_buses_dirty=true;
            continue;
        }
        if(service_stop_one(s)) continue;
        if(restart(&s->pci,true)) klog("[ndis] %s: child driver installed; restart failed",s->owner);
    }
}
static void child_installed(void) { child_installed_with(ndis_installed_control); }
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
        if(service_stop_one(s)) continue;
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
static void rescan(void *arg) { (void)arg;child_installed();child_removed();components_changed();teams_regroup();isa_refresh();ndis_installed_start(); }
void ndis_installed_schedule(void) { (void)kmod_worker_queue(rescan,0); }
/* The installed packages of one function (round 26): a miniport package
 * on a wired Ethernet function, or a bus package (any class: it binds by
 * its INF IDs) with the NDIS package installed on its child. Both kinds
 * on one function use rank, DriverVer and package enumeration order. */
/* Round 30 (stage (b)): the protocol that binds the adapter's package. */
static void components(struct installed *s)
{
    for(unsigned c=0;c<NDIS_BIND_PROTOCOLS;c++) {
        ndis_package_release(s->component[c].package);ndis_package_release(s->component[c].virtual_package);
        memset(&s->component[c],0,sizeof(s->component[c]));
    }
    s->component_count=0;
    if(release_active()) { s->components_dirty=true;return; }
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
    memset(&s->child_bus_replace,0,sizeof(s->child_bus_replace));      /* round 33: a start begins without one */
    memset(&s->child_net,0,sizeof(s->child_net));
    for(unsigned k=0;k<s->child_bus_count;k++) ndis_package_release(s->child_bus[k].package);
    memset(s->child_bus,0,sizeof(s->child_bus));
    s->child_bus_count=pci?ndis_package_child_buses(pci,s->child_bus,NDIS_BUS_CHILD_PACKAGES):0;
    for(unsigned k=0;k<s->child_bus_count;k++)
        klog("[ndis] %u:%u.%u: bus driver %s installed on device %s",pci->bus,pci->dev,pci->fn,s->child_bus[k].package->service,
             s->child_bus[k].package->hardware_id);
}
static int lookup(struct installed *s,const struct pci_func *pci)
{
    ndis_package_release(s->bus_package);s->bus_package=NULL;s->bus_only=false;
    struct ndp_manifest *bus=0;char bus_path[240];
    int miniport=pci->class_code==2 && !pci->subclass && ndis_package_find(pci,&s->package,s->path);
    int has_bus=ndis_package_find_kind(pci,NDP_KIND_BUS,&bus,bus_path);
    if(miniport && has_bus) {
        /* fx-ndis round 33 (agent B, decision 3b): Windows' driver selection
         * between the two packages for this one device, not "neither starts":
         * the better hardware-ID rank (ndp_id_rank, larger is better), then
         * the newer DriverVer date, then the higher version (bus.h
         * ndis_bus_better); the first package in INF enumeration order on a full tie. */
        uint32_t mini_date=0,bus_date=0;uint64_t mini_version=0,bus_version=0;
        (void)ndis_bus_driver_ver(s->package->driver_version,&mini_date,&mini_version);
        (void)ndis_bus_driver_ver(bus->driver_version,&bus_date,&bus_version);
        const unsigned mini_rank=ndp_id_rank(s->package->hardware_id,&s->package->device,0);
        const unsigned bus_rank=ndp_id_rank(bus->hardware_id,&bus->device,0);
        const int better=ndis_bus_better(~mini_rank,mini_date,mini_version,~bus_rank,bus_date,bus_version);
        const int order=better?0:ndis_package_compare_order(s->package,bus);
        if(!better && !order) { ndis_package_release(bus);ndis_package_release(s->package);s->package=NULL;return 0; }
        const bool mini_wins=better>0 || (!better && order<0);
        klog("[ndis] %u:%u.%u: a miniport and a bus package are both installed; the %s package is selected",pci->bus,pci->dev,pci->fn,
             mini_wins?"miniport":"bus");
        if(mini_wins) { ndis_package_release(bus);bus=0;has_bus=0; }
        else { ndis_package_release(s->package);s->package=0;miniport=0; }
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
    if(s->native.nonpci) ndis_native_device_name(&s->native,self);else ndis_native_adapter_name(&s->pci,self);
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
/* fx-ndis round 33 (lead decision 4a, mixed-driver teams): two adapters'
 * drivers can share one team host as Windows loads them: one driver per
 * service (the same service names the same image, which serves both, as a
 * Windows service has one ImagePath: the host's copy, the first adapter's),
 * and two services never bring two images of one file name (one module
 * name in the host's address space). e100 with e1000 (E100B, E1000: two
 * services, two images) form one Intel ANS team, as ANS teams adapters of
 * different Intel drivers on Windows. */
static bool team_drivers_compatible(const struct ndp_manifest *a,const struct ndp_manifest *b)
{
    char an[NDIS_MODULE_NAME],bn[NDIS_MODULE_NAME];
    if(!a || !b || a->tail.kind!=NDP_KIND_MINIPORT || b->tail.kind!=NDP_KIND_MINIPORT || !a->service[0] || !b->service[0] ||
       !ndis_module_name(a->files[a->binary].name,an) || !ndis_module_name(b->files[b->binary].name,bn)) return false;
    return same_service(a,b)==!strncmp(an,bn,NDIS_MODULE_NAME);
}
static bool team_accepts(const struct installed *a,const struct installed *b)
{
    if(!team_drivers_compatible(a->package,b->package)) return false;
    for(unsigned k=0;k<a->team_count;k++) if(!team_drivers_compatible(a->team[k]->package,b->package)) return false;
    return true;
}
/* Members join a leader when their drivers can share one host
 * (team_accepts; round 32 required one package, round 33 decision 4a any
 * compatible drivers: each runs its DriverEntry once, MiniportInitialize per
 * adapter) and name the same virtual miniport; a function whose previous
 * boot's attempt is open stays out (it is skipped on its own, as Windows
 * skips a device that hung). Only functions found in this pass group: a
 * running host is regrouped by teams_regroup. */
static void teams_form(struct installed **fresh,unsigned count)
{
    for(unsigned i=0;i<count;i++) {
        struct installed *a=fresh[i];
        if(a->leader || a->team_count || a->bus_package || a->bus_only || !team_name(a,a->team_name) || previous(a)) continue;
        for(unsigned j=i+1;j<count && a->team_count<NDIS_TEAM_MEMBERS-1;j++) {
            struct installed *b=fresh[j];char name[NDIS_BIND_NAME];
            if(b->leader || b->team_count || b->bus_package || b->bus_only || !team_accepts(a,b) || !team_name(b,name) ||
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
    if(s->native.nonpci) ndis_native_device_name(&s->native,self);else ndis_native_adapter_name(&s->pci,self);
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
/* Round 33 (decision 4a): records whose drivers can share a team host. */
static bool same_package(const struct installed *a,const struct installed *b)
{ return a->package && b->package && team_drivers_compatible(a->package,b->package); }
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
        if(!s || s->native.nonpci || s->bus_package || s->bus_only || !regroup_running(s)) continue;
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
static int isa_assignment(struct installed *s)
{
    if(ndis_isa_allocate_exclusive(s->index,NULL)) return -EBUSY;
    const struct ndis_isa_device *d=ndis_isa_get(s->index);if(!d) return -ENODEV;
    s->native.isa=d->assignment;
    for(unsigned k=0;k<d->assignment.count;k++) if(d->assignment.item[k].type==NDIS_CM_IRQ) {
        s->native.pci.irq_line=(uint8_t)d->assignment.item[k].start;return 0;
    }
    return -ENODEV;
}
static void pccard_candidates_with(struct installed **fresh,unsigned *count,struct ndis_nonpci_package *list,unsigned packages)
{
    for(unsigned i=0;i<ndis_pccard_count() && *count<NDIS_HOST_MAX;i++) {
        uint32_t flags=irq_save();
        struct ndis_pccard *c=ndis_pccard_get(i);
        if(!c || !c->present || c->retained || c->starting || c->installed || !pcc_owned(c->device,c->generation)) {
            irq_restore(flags);continue;
        }
        /* Allocation and components() may sleep. Retain the insertion
         * before either, including the interval before installed exists. */
        struct ndis_pccard *pending __attribute__((cleanup(pccard_candidate_unuse)))=c;
        c->starting=true;irq_restore(flags);
        int match=ndis_pccard_package(c,list,packages);if(match<0) continue;
        unsigned slot=0;while(slot<NDIS_HOST_MAX && installed[slot]) slot++;
        if(slot==NDIS_HOST_MAX) break;
        struct installed *s=kpages_alloc_owner(sizeof(*s),MM_NET);if(!s) break;
        if(!c->present || !pcc_owned(c->device,c->generation)) { kpages_free_owner(s,sizeof(*s),MM_NET);continue; }
        memset(s,0,sizeof(*s));s->native.nonpci=true;s->native.pccard=c;s->native.isa_id=c->identity;
        s->index=NDIS_ISA_DEVICES+i;s->package=list[match].package;list[match].package=NULL;
        memcpy(s->path,list[match].path,sizeof(s->path));
        char id[16];uint16_t vendor,product;
        if(!ndis_isa_attempt_id(&c->identity,id,&vendor,&product) || !kattempt_key_make(&s->attempt,id,KATTEMPT_ISAPNP,vendor,product)) {
            ndis_package_release(s->package);kpages_free_owner(s,sizeof(*s),MM_NET);continue;
        }
        ksnprintf(s->owner,sizeof(s->owner),"%s",id);installed[slot]=s;c->installed=s;
        if(!system_admit(CIUKI_ISA_DEVICE_BASE+s->index,s->package->service)) { s->activation.state=NDIS_ACT_SKIPPED;reason(s,"disabled");continue; }
        s->users++;components(s);fresh[(*count)++]=s;pending=NULL; /* initial start returns this hold */
    }
}
static void isa_candidates(struct installed **fresh,unsigned *count)
{
    const unsigned cap=NDIS_HOST_MAX;
    struct ndis_nonpci_package *list=desktop_buffer_alloc(cap*sizeof(*list),MM_NET);
    if(!list) return;
    unsigned packages=ndis_package_nonpci(list,cap);
    (void)ndis_isa_enumerate();(void)ndis_isa_roots_from_packages(list,packages);
    for(unsigned i=0;i<ndis_isa_count();i++) {
        const struct ndis_isa_device *d=ndis_isa_get(i);bool present=false;unsigned slot=0;
        if(!d || d->missing) continue;
        for(unsigned j=0;j<NDIS_HOST_MAX;j++) if(installed[j] && installed[j]->native.nonpci &&
            !strncmp(installed[j]->native.isa_id.device_id,d->id.device_id,sizeof(d->id.device_id)) &&
            !strncmp(installed[j]->native.isa_id.instance,d->id.instance,sizeof(d->id.instance))) present=true;
        while(slot<NDIS_HOST_MAX && installed[slot]) slot++;
        if(present || slot==NDIS_HOST_MAX) continue;
        int package=ndis_isa_package_for(d,list,packages);if(package<0) continue;
        struct installed *s=kpages_alloc_owner(sizeof(*s),MM_NET);if(!s) break;
        memset(s,0,sizeof(*s));s->native.nonpci=true;s->native.isa_id=d->id;s->index=i;
        s->package=list[package].package;list[package].package=0;
        memcpy(s->path,list[package].path,sizeof(s->path));
        if(!ndis_isa_attempt_key(d,&s->attempt)) { ndis_package_release(s->package);kpages_free_owner(s,sizeof(*s),MM_NET);continue; }
        ksnprintf(s->owner,sizeof(s->owner),"%s",s->attempt.id);
        installed[slot]=s;ndis_isa_pin(i);
        if(!system_admit(CIUKI_ISA_DEVICE_BASE+i,s->package->service)) { s->activation.state=NDIS_ACT_SKIPPED;reason(s,"disabled");continue; }
        if(isa_assignment(s)) { s->activation.state=NDIS_ACT_SKIPPED;reason(s,d->why?d->why:"resource-conflict");continue; }
        components(s);fresh[(*count)++]=s;
    }
    pccard_candidates_with(fresh,count,list,packages);
    for(unsigned i=0;i<packages;i++) ndis_package_release(list[i].package);
    desktop_buffer_free(list,cap*sizeof(*list),MM_NET);
}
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
        struct installed *reuse=NULL;
        if(!pci || pci->vendor==0xffff) continue;
        for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && !installed[i]->native.nonpci && same(&installed[i]->pci,pci)) {
            struct installed *s=installed[i];present=true;
            if(!s->pci_absent && s->pci_restart && !s->team_retire_pending &&
               (!s->leader || (!s->leader->team_retire_pending && !s->leader->native.retained &&
                               s->leader->native.host.state==NDIS_HOST_STOPPED)) && !s->native.retained && !s->native.netif &&
               s->native.host.state==NDIS_HOST_STOPPED) reuse=s;
        }
        while(slot<NDIS_HOST_MAX && installed[slot]) slot++;
        /* Clean removed contexts can also supply metadata for a new BDF.
         * Their network row is already detached, so no old row aliases the
         * native object that this insertion is about to reuse. */
        if(!present && !reuse) for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
            struct installed *s=installed[i];
            if(s && !s->native.nonpci && s->pci_absent && !s->leader && !s->team_retire_pending &&
               s->native.host.state==NDIS_HOST_STOPPED && !s->native.retained && !s->native.netif) { reuse=s;slot=i;break; }
        }
        if((present && !reuse) || (!reuse && slot==NDIS_HOST_MAX) || !pci_irq_routed(pci)) continue;
        struct installed *s=reuse?reuse:kpages_alloc_owner(sizeof(*s),MM_NET);if(!s) return;
        if(!reuse) memset(s,0,sizeof(*s));
        if(reuse && !same_card(&s->pci,pci)) {
            /* Flush using the PREVIOUS package and identity. The next
             * card must neither inherit those values nor write them into
             * its own package. Failed store writes stay in the old record
             * for the worker's existing retry path. */
            s->config_retry=0;persist_config(s,ndis_execution_now());
            if(!config_saved(s) || !ndis_native_config_forget(&s->native)) { reason(s,"previous_configuration_not_saved");continue; }
        }
        struct ndp_manifest *old=s->package;s->package=NULL;
        if(!lookup(s,pci)) {
            s->package=old;
            if(!reuse) kpages_free_owner(s,sizeof(*s),MM_NET);
            continue;
        }
        ndis_package_release(old);
        s->pci=*pci;s->native.pci=*pci;s->index=p;ksnprintf(s->owner,sizeof(s->owner),"ndis-%u:%u.%u",pci->bus,pci->dev,pci->fn);
        /* ID is BDF-specific, so identical NICs do not share failure history. */
        char key[16];ksnprintf(key,sizeof(key),"ndis-%02x%02x%u",pci->bus,pci->dev,pci->fn);
        if(!kattempt_key_make(&s->attempt,key,KATTEMPT_PCI,pci->vendor,pci->device)) {
            if(!reuse) { ndis_package_release(s->package);kpages_free_owner(s,sizeof(*s),MM_NET); }
            continue;
        }
        s->pci_absent=s->pci_restart=false;s->activation.state=NDIS_ACT_NEW;
        if(!reuse) installed[slot]=s;
        fresh[count++]=s;
    }
    teams_form(fresh,count);
    isa_candidates(fresh,&count);
    for(unsigned i=0;i<count;i++) {
        struct installed *s __attribute__((cleanup(installed_initial_unuse)))=fresh[i];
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
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && !installed[i]->native.nonpci && same(&installed[i]->pci,p)) {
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
    if(enabled) { ndis_installed_start();for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && !installed[i]->native.nonpci && same(&installed[i]->pci,p)) return installed[i]->activation.state==NDIS_ACT_STARTING?0:-EIO; }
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
/* fx-ndis round 33 (lead decision 2): installed.h. The worker drives each
 * marked component's removal (component_remove_step: ProtocolUnbindAdapter
 * for each binding and the virtual miniports halted, ProtocolUnload,
 * DriverUnload or its deferral while device objects are referenced, the
 * DllUnload walk, the image unload: native.h ndis_native_component_remove,
 * each step bounded, a hang stopping that host as a contained fault); the
 * caller waits for it here. The wait itself has a generous bound only as a
 * guard against a worker that cannot run (each removal step is bounded far
 * below it): past it the transaction is refused and the hosts reload the
 * component if its package stays installed. */
#define NDIS_RELEASE_WAIT_US 90000000u
static bool release_matches(const struct installed_component *k,const struct ndp_manifest *leaving)
{ return k->package && leaving && (same_record(k->package,leaving) || (k->virtual_package && same_record(k->virtual_package,leaving))); }
int ndis_installed_component_release(const struct ndp_manifest *leaving,const struct ndp_manifest *arriving,
                                     int (*keep)(void *,const void *,size_t),void *kctx)
{
    if(!leaving && !arriving) return 0;
    uint32_t marked=0;unsigned count=0;
    uint32_t flags=irq_save();
    if(leaving) {
        release_until=ndis_execution_now()+NDIS_RELEASE_HOLD_US;
        for(unsigned i=0;i<NDIS_HOST_MAX && i<32;i++) {
            struct installed *s=installed[i];
            if(!s || s->leader || !ndis_host_live(&s->native.host)) continue;
            for(unsigned c=0;c<s->component_count;c++) {
                struct installed_component *k=&s->component[c];
                if(!release_matches(k,leaving)) continue;
                k->remove=k->release=true;marked|=1u<<i;count++;
            }
        }
    }
    irq_restore(flags);
    if(count) klog("[ndis] package %s leaves %u running component(s) before its files are deleted",leaving->package,count);
    const uint64_t start=ndis_execution_now();
    for(bool pending=marked!=0;pending;) {
        pending=false;flags=irq_save();
        for(unsigned i=0;i<NDIS_HOST_MAX && i<32;i++) {
            const struct installed *s=installed[i];
            if(!(marked&(1u<<i)) || !s || !ndis_host_live(&s->native.host)) continue;   /* a stopped host released it with its stop */
            for(unsigned c=0;c<s->component_count;c++) if(s->component[c].release && s->component[c].package) pending=true;
        }
        irq_restore(flags);
        if(!pending) break;
        if(ndis_execution_now()-start>=NDIS_RELEASE_WAIT_US) {
            klog("[ndis] package %s: the running components did not leave in time; the transaction is refused",leaving->package);
            return -ETIMEDOUT;
        }
        task_sleep_ms(2);
    }
    int result=0;bool restart=false;
    for(unsigned i=0;i<NDIS_HOST_MAX && i<32;i++) {
        struct installed *s __attribute__((cleanup(installed_unuse)))=installed_use(installed[i]);
        if(!s) continue;
        flags=irq_save();
        uint8_t *record=s->release_record;const size_t cap=s->release_cap,bytes=s->release_bytes;
        s->release_record=0;s->release_cap=s->release_bytes=0;
        irq_restore(flags);
        if(record) {
            const int kept=keep?keep(kctx,record,bytes):0;
            if(kept<0) { klog("[ndis] %s: the released component's written values could not be kept (%d)",s->owner,kept);if(!result) result=kept; }
            desktop_buffer_free(record,(uint32_t)cap,MM_NET);
        }
        if(s->leader || !ndis_host_live(&s->native.host)) continue;
        if(arriving?image_held(s,arriving):image_held(s,leaving)) restart=true;
    }
    if(result) return result;
    if(restart) {
        restart_mark(arriving?arriving:leaving);
        klog("[ndis] package %s: an image of its driver stays held by device objects; the change completes after a restart",
             arriving?arriving->package:leaving->package);
        return 1;
    }
    return 0;
}
void ndis_installed_release_end(void)
{
    if(!release_until) return;
    release_until=0;
    ndis_installed_schedule();   /* each host compares its components with the packages now installed */
}
/* fx-ndis round 33 (lead decision 7): installed.h. */
bool ndis_installed_component_restart(const uint8_t hash[32])
{
    if(!hash) return false;
    bool found=false;uint32_t flags=irq_save();
    for(unsigned j=0;j<NDIS_RESTART_IMAGES && !found;j++) found=restart_used[j] && !memcmp(restart_image[j],hash,32);
    for(unsigned i=0;i<NDIS_HOST_MAX && !found;i++) {
        const struct installed *s=installed[i];
        for(unsigned c=0;s && c<s->component_count && !found;c++) {
            const struct installed_component *k=&s->component[c];
            found=k->phase==6 && k->package && !memcmp(image_hash(k->package),hash,32);
        }
    }
    /* Loaded again since (its adapter restarted, a fresh host): no restart is owed. */
    for(unsigned i=0;i<NDIS_HOST_MAX && found;i++) {
        const struct installed *s=installed[i];
        if(!s || !ndis_host_live(&s->native.host)) continue;
        for(unsigned c=0;c<s->component_count;c++) {
            const struct installed_component *k=&s->component[c];
            if(k->package && k->phase>=1 && k->phase<=3 && !memcmp(image_hash(k->package),hash,32)) found=false;
        }
    }
    irq_restore(flags);return found;
}
const char *ndis_installed_name(const struct pci_func *p)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && !installed[i]->native.nonpci && same(&installed[i]->pci,p)) {
        struct installed *s=installed[i];
        ciuki_ansi_label_utf8(s->package->name,sizeof(s->package->name),s->display_name,sizeof(s->display_name));
        return s->display_name;
    }
    return 0;
}
void ndis_installed_device(const struct pci_func *p,struct ciuki_device_record *d)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && !installed[i]->native.nonpci && same(&installed[i]->pci,p)) {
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
            /* Round 33 (decision 4a): its own driver's DriverEntry failed. */
            const char *driver_problem=group_failed?0:ndis_native_member_problem((struct ndis_native *)&l->native,s->member_index);
            const char *why=group_failed?l->reason:driver_problem?driver_problem:
                !m?(l->activation.state==NDIS_ACT_NEW?"team_member_waiting":"team_member_starting"):
                m->state==NDIS_MP_RUNNING?"team_member_running":m->init_failed?"team_member_initialize_failed":
                m->state==NDIS_MP_STOPPED?(s->reason[0]?s->reason:"disabled"):"team_member_starting";
            ksnprintf(d->reason,sizeof(d->reason),"%s",why);
            d->state=group_failed || driver_problem || (m && m->init_failed)?CIUKI_DEVICE_QUARANTINED:CIUKI_DEVICE_READY;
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

/* Non-PCI inventory: stable device + enumerator instance, never a BDF. */
static struct installed *isa_installed(const struct ndis_isa_device *d)
{
    for(unsigned i=0;d && i<NDIS_HOST_MAX;i++) {
        struct installed *s=installed[i];
        if(s && s->native.nonpci && !strncmp(s->native.isa_id.device_id,d->id.device_id,sizeof(d->id.device_id)) &&
           !strncmp(s->native.isa_id.instance,d->id.instance,sizeof(d->id.instance))) return s;
    }
    return NULL;
}
static int isa_query(struct ciuki_isa_device *out)
{
    if(!out) return -EINVAL;
    unsigned index=out->index;
    memset(out,0,sizeof(*out));out->version=CIUKI_ISA_DEVICE_VERSION;out->size=sizeof(*out);
    out->index=index;out->total=nonpci_count();
    const struct ndis_isa_device *d=ndis_isa_get(index);
    struct ndis_pccard *pc=NULL;
    if(!d && index>=NDIS_ISA_DEVICES) {
        pc=ndis_pccard_get(index-NDIS_ISA_DEVICES);if(!pc) return 0;
    }
    if(!d && !pc) return 0;
    const struct ndis_isa_identity *id=pc?&pc->identity:&d->id;
    const bool allocated=pc?pc->configured:d->allocated;
    const bool missing=pc?!pc->present:d->missing;
    const uint32_t problem=pc?0:d->problem;
    const char *why=pc?NULL:d->why;
    memcpy(out->device_id,id->device_id,sizeof(out->device_id));memcpy(out->instance,id->instance,sizeof(out->instance));
    memcpy(out->hardware_ids,id->hardware_ids,sizeof(out->hardware_ids));
    memcpy(out->compatible_ids,id->compatible_ids,sizeof(out->compatible_ids));
    out->origin=id->origin;out->problem=problem;
    if(allocated) out->flags|=CIUKI_ISA_DEVICE_ALLOCATED;
    struct installed *s=pc?pc->installed:isa_installed(d);
    if(s && s->isa_absent) s=NULL;
    const struct ndis_cm_assignment empty={0};
    const struct ndis_cm_assignment *a=s && (ndis_host_live(&s->native.host) || (pc && allocated))?&s->native.isa:
        d?(allocated?&d->assignment:&d->boot):&empty;
    out->device=(struct ciuki_device_record){.id=CIUKI_ISA_DEVICE_BASE+index,.class_id=CIUKI_DEVICE_NETWORK,
        .bus_type=pc?CIUKI_BUS_PCMCIA:CIUKI_BUS_LEGACY,.state=problem?CIUKI_DEVICE_QUARANTINED:CIUKI_DEVICE_READY,
        .generation=pc?pc->generation:0};
    uint32_t key[8];
    if(ndis_isa_device_key(id,key)) {
        out->device.bus=key[0];out->device.slot=key[1];out->device.function=key[2];out->device.vendor=key[3];
        out->device.device=key[4];out->device.sub_vendor=key[5];out->device.sub_device=key[6];out->device.revision=key[7];
    }
    ksnprintf(out->device.name,sizeof(out->device.name),"%s",id->device_id);
    ksnprintf(out->device.reason,sizeof(out->device.reason),"%s",why?why:"driver-not-installed");
    if(s) {
        ciuki_ansi_label_utf8(s->package->name,sizeof(s->package->name),out->device.name,sizeof(out->device.name));
        ksnprintf(out->device.driver,sizeof(out->device.driver),"%s",s->package->service);
        ciuki_ansi_label_utf8(s->package->name,sizeof(s->package->name),out->device.driver_display_name,sizeof(out->device.driver_display_name));
        ksnprintf(out->device.reason,sizeof(out->device.reason),"%s",s->reason);
        out->device.state=s->activation.state==NDIS_ACT_FAILED || s->activation.state==NDIS_ACT_SKIPPED?
            CIUKI_DEVICE_QUARANTINED:CIUKI_DEVICE_READY;
        if(ndis_host_live(&s->native.host)) out->flags|=CIUKI_ISA_DEVICE_RUNNING;
    }
    if(missing) {
        out->problem=24;out->device.state=CIUKI_DEVICE_QUARANTINED;
        ksnprintf(out->device.reason,sizeof(out->device.reason),"device-not-present");
    }
    for(unsigned i=0;i<a->count && i<CIUKI_ISA_DEVICE_RESOURCES;i++) {
        const struct ndis_cm_item *x=&a->item[i];
        uint32_t type=x->type==NDIS_CM_IO?((x->flags&NDIS_CM_IO_MEMORY)?CIUKI_RESOURCE_MEMORY:CIUKI_RESOURCE_IO):
            x->type==NDIS_CM_MEM?CIUKI_RESOURCE_MEMORY:x->type==NDIS_CM_IRQ?CIUKI_RESOURCE_IRQ:CIUKI_RESOURCE_DMA;
        out->resources[out->resource_count++]=(struct ciuki_device_resource){.type=type,.start=x->start,.end=(uint64_t)x->start+x->length};
        if(i<CIUKI_DEVICE_RESOURCES) out->device.resources[out->device.resource_count++]=out->resources[i];
    }
    return 0;
}
int ndis_installed_isa_query(struct ciuki_isa_device *out)
{
    /* This copied snapshot allocates/sleeps nowhere. Keep both the card
     * identity and its installed row stable until the copy is complete. */
    uint32_t flags=irq_save();int e=isa_query(out);irq_restore(flags);return e;
}
int ndis_installed_isa_record(unsigned i,struct ciuki_device_record *out)
{
    if(!out || i>=nonpci_count()) return 0;
    struct ciuki_isa_device row={.index=i};
    if(ndis_installed_isa_query(&row)) return 0;
    *out=row.device;return 1;
}
static int nonpci_snapshot(const struct ndp_device *key,bool *busy)
{
    if(busy) *busy=true;
    if(!key || !ndp_device_valid(key) || !ndp_device_nonpci(key)) return 0;
    for(unsigned i=0;i<ndis_isa_count();i++) {
        const struct ndis_isa_device *d=ndis_isa_get(i);uint32_t actual[8];
        if(!d || !ndis_isa_device_key(&d->id,actual) || memcmp(actual,key,sizeof(*key))) continue;
        const struct installed *s=isa_installed(d);
        if(busy) *busy=s && !s->isa_absent && (s->control_busy || (s->activation.state!=NDIS_ACT_DISABLED &&
            s->activation.state!=NDIS_ACT_FAILED && s->activation.state!=NDIS_ACT_SKIPPED));
        return 1;
    }
    if(key->slot==NDIS_ISA_PCCARD) for(unsigned i=0;i<ndis_pccard_count();i++) {
        struct ndis_pccard *c=ndis_pccard_get(i);
        if(c && c->present && !c->retained && !memcmp(key,&c->key,sizeof(*key))) {
            struct installed *s=c->installed;
            if(busy) *busy=s && ndis_host_live(&s->native.host);
            return 1;
        }
    }
    if(key->slot==NDIS_ISA_ROOT) { if(busy) *busy=false;return 1; }
    return 0;
}
int ndis_installed_nonpci(const struct ndp_device *key,bool *busy)
{
    uint32_t flags=irq_save();int e=nonpci_snapshot(key,busy);irq_restore(flags);return e;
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
static int service_stop_one(struct installed *s)
{
    /* Round 32 (teams): the service is the driver's, which runs every
     * adapter of the group: stopping it stops the group's host. */
    if(s->leader) return ndis_installed_service_stop(&s->leader->pci);
    struct ndis_native *n=&s->native;
    enum ndis_activation_state state=s->activation.state;
    if(state==NDIS_ACT_NEW || state==NDIS_ACT_SKIPPED || state==NDIS_ACT_FAILED || !ndis_host_live(&n->host)) return 1;
    if(s->control_busy) return -EBUSY;
    s->control_busy=true;
    uint64_t end=ndis_execution_now()+2000000;int e=-EAGAIN;
    const struct ndis_vxd_provider *provider=n->memory.vxd_provider;
    if(provider && provider->remove) {
        int pending;
        /* Removal notifications use the live isolated dispatcher, before
         * ProtocolUnbind/MiniportHalt. The ordinary callback watchdog still
         * contains a routine that never returns; a full queue is retried. */
        do {
            if(provider->generation!=n->host.generation || !ndis_host_live(&n->host)) { pending=-EIO;break; }
            pending=provider->remove(provider->context,provider->generation);
            if(pending==-EAGAIN) { ndis_native_poll(n);task_sleep_ms(1); }
        } while(pending==-EAGAIN);
        if(pending) {
            s->control_busy=false;ndis_activation_fault(&s->activation,"ndis-card-removal-notification-failed");return pending;
        }
        end=ndis_execution_now()+2000000;
    }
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
        while(e==-EAGAIN && (ndis_host_live(&n->host) || (n->host.orderly && n->host.state==NDIS_HOST_FENCING))) {
            if(n->host.orderly) { e=ndis_native_stop(n,"service-stopped");if(e==-EAGAIN) task_sleep_ms(1);continue; }
            ndis_native_poll(n);
            int unloaded=ndis_native_unload(n,ndis_execution_now());
            if(unloaded==-EAGAIN) { task_sleep_ms(1);continue; }
            if(unloaded) { e=-EIO;break; }
            e=ndis_native_stop(n,"service-stopped");
            if(e==-EAGAIN) task_sleep_ms(1);
        }
        if(e==-EAGAIN) e=-EIO;
    } else {
        while(e==-EAGAIN && (ndis_host_live(&n->host) || (n->host.orderly && n->host.state==NDIS_HOST_FENCING))) {
            if(n->host.orderly) { e=ndis_native_stop(n,"service-stopped");if(e==-EAGAIN) task_sleep_ms(1);continue; }
            ndis_native_poll(n);
            /* Round 32 (teams): the members' adapters halt first; agent H:
             * also when the first adapter was halted alone (Disable), the
             * driver unloads only after its last adapter. */
            const bool members_halted=ndis_native_members_halted(n);
            if(n->fullmac) (void)ndis_native_fullmac_halt(n);
            else if(n->miniport.state==NDIS_MP_RUNNING && members_halted) (void)ndis_mp_halt(&n->miniport);
            if(n->miniport.state==NDIS_MP_STOPPED && members_halted) {
                /* Round 25: unload handler and DllUnload first (each bounded). */
                int unloaded=ndis_native_unload(n,ndis_execution_now());
                if(unloaded==-EAGAIN) { task_sleep_ms(1);continue; }
                if(unloaded) { e=-EIO;break; }
                e=ndis_native_stop(n,"service-stopped");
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
    if((!n->nonpci || n->pccard) && n->host.state==NDIS_HOST_STOPPED) (void)retire_netif(s);
    if(n->netif) { n->netif->reason=s->reason;net_state_changed(); }
    if(s->pci_restart && !s->pci_absent) ndis_installed_schedule();
    return 0;
}
static void pccard_unpublish(void *context)
{
    struct installed *s=context;uint32_t flags=irq_save();
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i]==s) installed[i]=NULL;
    s->native.pccard->installed=NULL;irq_restore(flags);
}
int ndis_installed_pccard_remove(struct ndis_pccard *c)
{
    if(!c) return 0;
    while(c->starting) task_sleep_ms(1);
    if(!c->installed) return 0;
    struct installed *s=c->installed;
    while(s->users) task_sleep_ms(1);
    int e=service_stop_one(s);if(e<0) return e;
    if(s->control_busy || s->native.retained) return -EIO;
    if(s->native.host.state==NDIS_HOST_NEW && !s->prepared && !s->native.task)
        s->native.host.state=NDIS_HOST_STOPPED;
    if(s->native.host.state!=NDIS_HOST_STOPPED) return -EIO;
    if(s->activation.attempt) {
        if(!clear(s)) return -EIO;
        s->activation.attempt=false;
    }
    persist_config(s,ndis_execution_now());if(!config_saved(s)) return -EAGAIN;
    if(!retire_netif(s) || !ndis_native_config_forget(&s->native)) return -EIO;
    if(ndis_control_inventory_detach) ndis_control_inventory_detach(pccard_unpublish,s);
    else pccard_unpublish(s); /* small host fixtures have no call-108 table */
    ndis_package_release(s->package);kpages_free_owner(s,sizeof(*s),MM_NET);return 0;
}
/* fx-ndis round 2: system standby of an installed 16-bit PC Card NIC, from
 * pccard.c's suspend_card inside ds.c pcmcia_dev_suspend, after
 * net_power_suspend has put the published adapter in D3. The host's Card
 * Services clients receive PM_SUSPEND (event 0Ch, event mask bit 8) and
 * every callback returns before ds.c releases the configuration, within
 * the same 2 s bound as the adapter's own power change (netif.c). A live
 * host the network layer did not power down, a host being stopped, or a
 * retained host refuses: the PC Card stage resumes what it suspended and
 * the standby is refused (power_quiesce.c). A stopped host has nothing to
 * run. A refusal after PM_SUSPEND was queued queues PM_RESUME, because
 * ds.c does not resume a function whose suspend failed. */
int ndis_installed_pccard_suspend(struct ndis_pccard *c)
{
    if(!c) return 0;
    if(c->starting) return -EBUSY; /* its host is being attached */
    if(!c->installed) return 0;
    struct installed *s __attribute__((cleanup(installed_unuse)))=installed_use(c->installed);
    if(!s) return -EBUSY;
    struct ndis_native *n=&s->native;
    if(c->retained || n->retained || s->control_busy) return -EBUSY;
    if(n->host.state==NDIS_HOST_STOPPED || (n->host.state==NDIS_HOST_NEW && !n->task)) return 0;
    if(n->host.state!=NDIS_HOST_LIVE || !n->netif || !n->netif->suspended) return -EBUSY;
    if(!c->services.clients) return 0;
    const uint64_t end=deadline_after_ms(2000);
    int e;
    while((e=ndis_card_services_power(&c->services,true))==-EAGAIN) {
        if(deadline_passed(end)) return -ETIMEDOUT;
        task_sleep_ms(1);
    }
    if(e) return e==-ENODEV?-EBUSY:e;
    while(ndis_card_services_busy(&c->services)) {
        if(deadline_passed(end) || !ndis_host_live(&n->host)) {
            klog("[ndis] PC Card %s: PM_SUSPEND callbacks did not return; standby refused",c->identity.device_id);
            (void)ndis_card_services_power(&c->services,false);
            return -ETIMEDOUT;
        }
        ndis_native_poll(n);task_sleep_ms(1);
    }
    return 0;
}
/* After ds.c's pcmcia_dev_resume requested the configuration again and
 * pccard_client.c restored the explicit register values: PM_RESUME (0Bh)
 * to the clients, delivered by the host's next polls (no wait: the adapter
 * itself returns to D0 in net_power_resume, after this stage). */
void ndis_installed_pccard_resumed(struct ndis_pccard *c)
{
    if(!c || !c->installed) return;
    struct installed *s __attribute__((cleanup(installed_unuse)))=installed_use(c->installed);
    if(!s || !c->services.clients) return;
    const uint64_t end=deadline_after_ms(2000);
    int e;
    while((e=ndis_card_services_power(&c->services,false))==-EAGAIN && !deadline_passed(end)) task_sleep_ms(1);
    if(e && e!=-ENODEV) klog("[ndis] PC Card %s: PM_RESUME not queued: %d",c->identity.device_id,e);
}
int ndis_installed_service_stop(const struct pci_func *p)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && !installed[i]->native.nonpci && same(&installed[i]->pci,p))
        return service_stop_one(installed[i]);
    return 1;
}
/* registry_pci_remove calls this before withdrawing the function. Halt and
 * unload run while the socket still supplies power. No failed host or its
 * uncertain backing is recycled by insertion. A clean record can be reused
 * only after its network row and configuration references are detached. */
void ndis_installed_removed(const struct pci_func *p)
{
    if(!p) return;
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct installed *s=installed[i];
        if(!s || s->native.nonpci || !same(&s->pci,p) || s->pci_absent) continue;
        struct installed *l=s->leader?s->leader:s;
        const int e=service_stop_one(l);
        s->pci_absent=true;
        if(e<0 || l->native.host.state!=NDIS_HOST_STOPPED) {
            reason(s,"removed_host_retained");
            return;
        }
        if(!retire_netif(l)) { reason(s,"removed_netif_busy");return; }
        /* Keep the old member-to-package mapping until every last Halt/
         * Unload setting write is durable. A busy store uses the worker's
         * existing retry; no peer inherits another adapter's values. */
        if(l->team_count) { l->config_retry=0;persist_config(l,ndis_execution_now()); }
        (void)retire_team(l);
        reason(s,"removed");
        if(l->native.netif) {
            l->native.netif->running=l->native.netif->ready=false;
            l->native.netif->reason=s->reason;net_state_changed();
        }
        ndis_installed_schedule();
        return;
    }
}
void ndis_installed_arrived(const struct pci_func *p)
{
    if(!p) return;
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct installed *s=installed[i];
        if(s && !s->native.nonpci && s->pci_absent && same(&s->pci,p)) {
            s->pci_absent=false;
            s->pci_restart=!s->native.retained && (!s->leader || !s->leader->native.retained);
        }
    }
}
int ndis_installed_nonpci_stop(const struct ndp_device *key)
{
    if(key && key->slot==NDIS_ISA_PCCARD) for(unsigned i=0;i<ndis_pccard_count();i++) {
        uint32_t flags=irq_save();
        struct ndis_pccard *c=ndis_pccard_get(i);
        if(c && !memcmp(&c->key,key,sizeof(*key))) {
            struct installed *s __attribute__((cleanup(installed_unuse)))=installed_use(c->installed);
            irq_restore(flags);
            return s?service_stop_one(s):1;
        }
        irq_restore(flags);
    }
    if(!key || !ndp_device_valid(key) || !ndp_device_nonpci(key)) return -EINVAL;
    for(unsigned i=0;i<ndis_isa_count();i++) {
        const struct ndis_isa_device *node=ndis_isa_get(i);uint32_t actual[8];
        if(!node || !ndis_isa_device_key(&node->id,actual) || memcmp(actual,key,sizeof(*key))) continue;
        struct installed *s=isa_installed(node);return s?service_stop_one(s):1;
    }
    return 1;
}
static int isa_kmod_device(uint32_t id,struct kmod_device *out)
{
    if(!out || id<CIUKI_ISA_DEVICE_BASE) return -ENODEV;
    unsigned index=id-CIUKI_ISA_DEVICE_BASE;
    if(index>=nonpci_count() || index>255) return -ENODEV;
    const struct ndis_isa_device *node=ndis_isa_get(index);uint32_t key[8];
    if(!node) {
        if(index<NDIS_ISA_DEVICES) return -ENODEV;
        struct ndis_pccard *c=ndis_pccard_get(index-NDIS_ISA_DEVICES);
        if(!c || !c->present || c->retained || !pcc_owned(c->device,c->generation)) return -ENODEV;
        /* This CM origin carries the full insertion epoch. Truncating it
         * to fn/reserved would let an old request match after 65536 inserts. */
        *out=(struct kmod_device){.kind=KMOD_DEVICE_CM,.bus=(uint8_t)index,.dev=NDIS_ISA_PCCARD,
            .fn=(uint8_t)c->key.function,.reserved=(uint8_t)(c->key.function>>8),
            .vendor=(uint16_t)c->generation,.device=(uint16_t)(c->generation>>16)};
        return 0;
    }
    if(!ndis_isa_device_key(&node->id,key)) return -ENODEV;
    *out=(struct kmod_device){.kind=KMOD_DEVICE_CM,.bus=(uint8_t)index,.dev=(uint8_t)node->id.origin,
        .fn=(uint8_t)node->source,.reserved=(uint8_t)(node->source>>8),.vendor=(uint16_t)key[3],.device=(uint16_t)key[4]};
    ndis_isa_pin(index);return 0;
}
int ndis_installed_isa_kmod_device(uint32_t id,struct kmod_device *out)
{
    uint32_t flags=irq_save();int e=isa_kmod_device(id,out);irq_restore(flags);return e;
}
static int isa_cancel_stop(struct installed *s)
{
    struct ndis_native *n=&s->native;uint32_t status=0;
    if(!ndis_host_live(&n->host) || !n->binding.adapter[0].live) return 0;
    const uint64_t end=ndis_execution_now()+NDIS_BIND_PENDING_US;
    int e=ndis_bind_pnp_step(&n->binding,0,NDIS_NET_EVENT_CANCEL_REMOVE,&status);
    while(e==-EAGAIN && ndis_host_live(&n->host) && ndis_execution_now()<end) {
        ndis_native_poll(n);task_sleep_ms(1);
        e=ndis_bind_pnp_step(&n->binding,0,NDIS_NET_EVENT_CANCEL_REMOVE,&status);
    }
    if(e!=1) { ndis_host_stop(&n->host,"isa-query-stop-cancel-failed",0,0,ndis_execution_now());return -EIO; }
    return 0;
}
static int isa_query_stop(struct installed *s)
{
    struct ndis_native *n=&s->native;
    if(s->control_busy) return -EBUSY;
    if(!ndis_host_live(&n->host) || !n->binding.adapter[0].live) return 0;
    s->control_busy=true;uint64_t end=ndis_execution_now()+NDIS_BIND_PENDING_US;uint32_t status=0;
    int e=ndis_bind_pnp_step(&n->binding,0,NDIS_NET_EVENT_QUERY_REMOVE,&status);
    while(e==-EAGAIN && ndis_host_live(&n->host) && ndis_execution_now()<end) {
        ndis_native_poll(n);task_sleep_ms(1);
        e=ndis_bind_pnp_step(&n->binding,0,NDIS_NET_EVENT_QUERY_REMOVE,&status);
    }
    if(e!=1 || status!=NDIS_BIND_SUCCESS) {
        /* A veto keeps the adapter operational; undo earlier protocol
         * notifications before returning the refusal to the CM caller. */
        (void)isa_cancel_stop(s);
        s->control_busy=false;return -EBUSY;
    }
    s->control_busy=false;return 0;
}
struct isa_firmware_event { unsigned origin,source,event; };
static bool isa_event_affects(const struct installed *s,const struct isa_firmware_event *e)
{
    if(!s || !s->native.nonpci || s->native.isa_id.origin!=e->origin) return false;
    const struct ndis_isa_device *d=ndis_isa_get(s->index);
    return d && (e->source==FIRMWARE_ISA_ALL || d->source==e->source ||
        (e->origin==NDIS_ISA_ACPI && firmware_isa_affected(d->source,e->source)));
}
/* Firmware callbacks only enqueue this work. AML restore/eject and BIOS
 * calls run from the kmod worker, never from their own firmware worker. */
static int isa_firmware_start(struct installed *s)
{
    int e=isa_assignment(s);if(e) { reason(s,"resource-conflict");return e; }
    components(s);return regroup_start(s);
}
static void isa_firmware_work_with(void *context,int (*restart)(struct installed *),void (*discover)(void))
{
    const struct isa_firmware_event event=*(struct isa_firmware_event *)context;
    desktop_buffer_free(context,sizeof(event),MM_NET);
    bool ok=true;
    bool aborted=false;
    bool queried[NDIS_HOST_MAX]={false};
    /* Query every affected driver before stopping the first one. */
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct installed *s=installed[i];
        if(isa_event_affects(s,&event) && ndis_host_live(&s->native.host)) {
            if(isa_query_stop(s)) ok=false;else queried[i]=true;
        }
    }
    if(!ok) for(unsigned i=0;i<NDIS_HOST_MAX;i++)
        if(queried[i]) { (void)isa_cancel_stop(installed[i]);queried[i]=false; }
    if(ok) for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct installed *s=installed[i];
        if(!isa_event_affects(s,&event) || !ndis_host_live(&s->native.host)) continue;
        s->firmware_restart=true;
        if(service_stop_one(s)<0) { ok=false;reason(s,"firmware_change_requires_restart"); }
    }
    if(event.event==FIRMWARE_ISA_PREPARE) {
        int r=firmware_pnp_respond(ok);
        if(!r && ok) return; /* BIOS commits, then reports CONFIG_CHANGED. */
        aborted=r==0 || r==1; /* 1: a native owner vetoed, BIOS ABORT was sent */
        ok=false;
    }
    if(!ok) {
        for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(queried[i] && ndis_host_live(&installed[i]->native.host)) (void)isa_cancel_stop(installed[i]);
        if(event.event==FIRMWARE_ISA_EJECT) aborted=!firmware_isa_eject_failed(event.source);
        /* Any host whose assignment is uncertain keeps its claims. */
        for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
            struct installed *s=installed[i];if(!isa_event_affects(s,&event) || ndis_host_live(&s->native.host)) continue;
            if(aborted && s->firmware_restart && !s->native.retained && s->native.host.state==NDIS_HOST_STOPPED &&
               system_admit(CIUKI_ISA_DEVICE_BASE+s->index,s->package->service) && !restart(s)) s->firmware_restart=false;
            else reason(s,"firmware_change_requires_restart");
        }
        return;
    }
    int r=event.origin==NDIS_ISA_ACPI?
        (event.event==FIRMWARE_ISA_EJECT?firmware_isa_eject(event.source):firmware_isa_requery(event.source)):
        firmware_pnp_requery();
    if(r && event.event==FIRMWARE_ISA_EJECT) r=firmware_isa_requery(event.source);
    if(!r) r=ndis_isa_requery_cached(event.origin,event.source);
    if(!r) r=ndis_isa_enumerate();
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct installed *s=installed[i];if(!isa_event_affects(s,&event) || !s->firmware_restart) continue;
        const struct ndis_isa_device *d=ndis_isa_get(s->index);
        if(r) { reason(s,"firmware_requery_failed");continue; }
        if(!d || d->missing) { reason(s,"device-not-present");continue; }
        if(s->native.retained || s->native.host.state!=NDIS_HOST_STOPPED) { reason(s,"firmware_change_requires_restart");continue; }
        if(!system_admit(CIUKI_ISA_DEVICE_BASE+s->index,s->package->service)) { reason(s,"disabled");continue; }
        s->firmware_restart=false;
        if(restart(s)) reason(s,"firmware_restart_failed");
    }
    if(!r) discover(); /* newly enumerated children */
}
static void isa_firmware_work(void *context)
{ isa_firmware_work_with(context,isa_firmware_start,ndis_installed_start); }
bool ndis_installed_firmware_notify(unsigned origin,unsigned source,unsigned event)
{
    if((origin!=NDIS_ISA_ACPI && origin!=NDIS_ISA_BIOS) || event<FIRMWARE_ISA_CHECK || event>FIRMWARE_ISA_FAILURE ||
       (event==FIRMWARE_ISA_EJECT && (origin!=NDIS_ISA_ACPI || source==FIRMWARE_ISA_ALL)) ||
       (event==FIRMWARE_ISA_PREPARE && origin!=NDIS_ISA_BIOS)) return false;
    struct isa_firmware_event *e=desktop_buffer_alloc(sizeof(*e),MM_NET);if(!e) return false;
    *e=(struct isa_firmware_event){origin,source,event};
    if(kmod_worker_queue(isa_firmware_work,e)) return true;
    desktop_buffer_free(e,sizeof(*e),MM_NET);return false;
}
int ndis_installed_isa_reconfigure(unsigned index)
{
    const struct ndis_isa_device *node=ndis_isa_get(index);if(!node) return -ENODEV;
    struct installed *s=isa_installed(node);
    if(!s || s->isa_absent || !s->package || !ndis_host_live(&s->native.host)) return -EAGAIN;
    if(!ndis_isa_configurable(index) || s->activation.state==NDIS_ACT_STARTING ||
       (s->activation.state==NDIS_ACT_TESTING && s->activation.attempt)) return -EBUSY;
    int e=isa_query_stop(s);if(e) return e;
    e=service_stop_one(s);if(e) return e;
    if((e=isa_assignment(s))) return e;
    components(s);return regroup_start(s);
}
static void isa_refresh(void)
{
    const unsigned cap=NDIS_HOST_MAX;
    struct ndis_nonpci_package *list=desktop_buffer_alloc(cap*sizeof(*list),MM_NET);if(!list) return;
    unsigned count=ndis_package_nonpci(list,cap);
    (void)ndis_isa_roots_from_packages(list,count);
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct installed *s __attribute__((cleanup(installed_unuse)))=installed_use(installed[i]);if(!s || !s->native.nonpci) continue;
        struct ndis_pccard *pc=s->native.pccard;
        const struct ndis_isa_device *node=pc?NULL:ndis_isa_get(s->index);
        if(!node && !pc) continue; /* a retired root is revived by roots_from_packages */
        int next=pc?ndis_pccard_package(pc,list,count):ndis_isa_package_for(node,list,count);
        struct ndp_manifest *m=next>=0?list[next].package:NULL;
        if(m && !s->isa_absent && s->package && !memcmp(m->seal,s->package->seal,32)) continue;
        if(!m && s->isa_absent) continue;
        if(ndis_host_live(&s->native.host)) {
            if(isa_query_stop(s) || service_stop_one(s)<0) {
                reason(s,"driver_change_requires_restart");continue;
            }
        }
        if(s->native.retained || (s->claimed && s->native.host.state!=NDIS_HOST_STOPPED)) {
            reason(s,"driver_change_requires_restart");continue;
        }
        if(!m) {
            /* Metadata stays pinned while the stopped external netif row
             * refers to it; no old image or resource remains operational. */
            if(node) ndis_isa_stopped(&node->id);
            if(node && ndis_isa_retire(s->index)) { reason(s,"resource_record_removal_failed");continue; }
            s->isa_absent=true;s->activation.state=NDIS_ACT_SKIPPED;reason(s,"driver_removed");
            continue;
        }
        (void)ndis_isa_roots_from_packages(list,count);
        struct ndp_manifest *old=s->package;s->package=m;list[next].package=NULL;
        memcpy(s->path,list[next].path,sizeof(s->path));ndis_package_release(old);s->isa_absent=false;
        if(!system_admit(CIUKI_ISA_DEVICE_BASE+s->index,m->service)) { reason(s,"disabled");continue; }
        if(!pc && isa_assignment(s)) { reason(s,"resource-conflict");continue; }
        components(s);if(regroup_start(s)) reason(s,"driver_update_start_failed");
    }
    for(unsigned i=0;i<count;i++) ndis_package_release(list[i].package);
    desktop_buffer_free(list,cap*sizeof(*list),MM_NET);
}
int ndis_installed_kmod(const struct kmod_device *d,bool enabled)
{
    if(d && d->kind==KMOD_DEVICE_CM) {
        struct kmod_device current;
        if(ndis_installed_isa_kmod_device(CIUKI_ISA_DEVICE_BASE+d->bus,&current) || memcmp(d,&current,sizeof(current))) return -ENODEV;
        const bool pc=d->dev==NDIS_ISA_PCCARD;
        struct installed *s __attribute__((cleanup(installed_unuse)))=pc?pccard_installed_use(d->bus-NDIS_ISA_DEVICES):installed_use(isa_installed(ndis_isa_get(d->bus)));
        if(!s && enabled) {
            ndis_installed_start();
            if(ndis_installed_isa_kmod_device(CIUKI_ISA_DEVICE_BASE+d->bus,&current) || memcmp(d,&current,sizeof(current))) return -ENODEV;
            s=pc?pccard_installed_use(d->bus-NDIS_ISA_DEVICES):installed_use(isa_installed(ndis_isa_get(d->bus)));
            if(s && s->activation.state==NDIS_ACT_STARTING) return 0;
        }
        if(!s) return -ENODEV;
        if(pc && (ndis_installed_isa_kmod_device(CIUKI_ISA_DEVICE_BASE+d->bus,&current) || memcmp(d,&current,sizeof(current)))) return -ENODEV;
        if(s->isa_absent) return -ENODEV;
        if(!enabled) {
            int e=isa_query_stop(s);if(e) return e;
            e=service_stop_one(s);
            if(e>=0) reason(s,"disabled");
            return e<0?e:0;
        }
        if(enabled && s->activation.state==NDIS_ACT_SKIPPED) {
            int e=pc?0:isa_assignment(s);if(e) return e;
            components(s);return regroup_start(s);
        }
        return ndis_activation_enable(&s->activation,enabled)?0:-EBUSY;
    }
    if(!d || d->kind!=KMOD_DEVICE_PCI) return -ENODEV;
    for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if(p && p->bus==d->bus && p->dev==d->dev && p->fn==d->fn && p->vendor==d->vendor && p->device==d->device)
            return ndis_installed_control(p,enabled);
    }
    return -ENODEV;
}
/* fx-ndis round 31 (lead decision 4): host i's native record for call 110
 * (control_syscall.c), NULL when no adapter is installed there. */
struct ndis_native *ndis_installed_native(unsigned i)
{ return i<NDIS_HOST_MAX && installed[i]?&installed[i]->native:0; }
struct ndis_native *ndis_installed_native_acquire(unsigned i)
{
    uint32_t flags=irq_save();
    struct installed *s=installed_use(i<NDIS_HOST_MAX?installed[i]:NULL);
    irq_restore(flags);return s?&s->native:NULL;
}
void ndis_installed_native_release(struct ndis_native **slot)
{
    if(!slot || !*slot) return;
    struct installed *s=(struct installed *)((uint8_t *)*slot - offsetof(struct installed,native));
    installed_unuse(&s);*slot=NULL;
}
