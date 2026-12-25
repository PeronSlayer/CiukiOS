/* fx-ndis round 13 (lead decision 1): the SYSTEM REGISTRY participant's
 * device co-installer capture. An INF's CoInstallers32 DLLs run in
 * ndhelper.exe, an isolated Win32 process of the installing administrator;
 * its registry requests go to a detached copy of the live hives (the view),
 * never to the live registry. The view starts as the live registry with the
 * device as SetupAPI shows it to co-installers (its Enum instance key and
 * the Net class key); DIF_REGISTER_COINSTALLERS' default handler adds the
 * driver key with CoInstallers32, DIF_INSTALLDEVICE's the package's own
 * registry effects (the prepared INF plan, its private driver-key, service
 * and event-log values, the SetupAPI driver-key/service values). A second
 * copy (the reference) holds what those default handlers alone produce; the
 * view's differences from it are the co-installers' net changes, recorded
 * as a sealed ndp_capture that the next EXECUTE of the same package applies
 * inside the same SYSTEM transaction (declared, package-owned effects,
 * undone by its rollback and by removal).
 * Sources: Microsoft "Co-installer Operation", "DIF_REGISTER_COINSTALLERS",
 * "DIF_INSTALLDEVICE", "INF DDInstall.CoInstallers Section", "Identifiers
 * for PCI Devices"; Wine 10.0 dlls/setupapi/devinst.c (create_device,
 * open_driver_key, SetupDiOpenDeviceInfoW, SetupDiCallClassInstaller).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "driver_pack.h"
#include "../control/driver_pack.h"
#include <ciuki/sha256.h>
#include <ciuki/abi.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern struct wr_key *rb_user_branch(struct rb_broker *,const struct rb_identity *);
/* Production's existing read-only CM query. A host broker fixture without
 * native syscalls can still reconstruct a removed device from its package. */
extern int ciuki_isa_device(struct ciuki_isa_device *) __attribute__((weak));
/* fx-ndis round 27 (lead decision 5): the device's setup class is the
 * package's (v10 class_name/class_guid: Net for a miniport or child
 * package, the bus INF's own class for a bus package; a converted v9 bus
 * record without one keeps Net, as v9 wrote it). The class key, the
 * driver key below it and the device's Driver value follow it. */
#define NET_GUID NDP_NET_CLASS_GUID
#define CONTROL_CLASS s->class_key
#define DRIVER_KEY s->driver_key
#define SERVICES "System\\CurrentControlSet\\Services"
#define DIF_INSTALLDEVICE 0x02u
#define DIF_INSTALLINTERFACES 0x20u
#define DIF_REGISTER_COINSTALLERS 0x22u
#define DIF_REMOVE 0x05u
enum { CAPTURE_OPEN=1, CAPTURE_JOINED, CAPTURE_ENDED };
/* fx-ndis round 33 (agent D, lead decision 5): a net change kept with its
 * bytes (the views' differences outlive one emit call). */
struct cap_delta { uint32_t root,uid,op,type,bytes;char key[128],name[64];uint8_t *data; };
struct cap_list { struct cap_delta *v;unsigned count,cap;size_t bytes; };
enum { PHASE_REGISTERED=1, PHASE_INSTALLED=2, PHASE_REMOVED=4 };
struct rb_ndp_capture {
    unsigned state,owner_slot,helper_slot,phases,dif_count;
    int removal;   /* round 14 (lead decision 5): a DIF_REMOVE session of the installed package */
    uintptr_t owner,helper;
    struct rb_identity subject;
    uint8_t token[W32R_CAPTURE_TOKEN];
    struct ndp_manifest *base;
    struct ndp_reg_plan *plan;
    struct wr_ndp_batch *view,*reference;
    struct ndp_reg_io view_io,reference_io;
    char instance[96],device[128],service[128],eventlog[128];
    char class_key[96],driver_key[104],driver_value[48];
    uint8_t hardware_ids[NDP_DATA],compatible_ids[NDP_DATA];
    uint32_t hardware_bytes,compatible_bytes;
    char location[64];
    /* fx-ndis round 31 (lead decision 3): a protocol package's session. Its
     * HKR is the network component key (Control\\Network\\{NetTrans}\\
     * {instance}; see names()), it has no devnode (device empty); binding is its
     * per-binding parent (Services\\<service>\\Parameters\\Adapters) and
     * slot[] the virtual adapter slots its notify object may install. */
    int component;
    char binding[160];
    char slot_guid[NDP_VIRTUAL_SLOTS][39],slot_key[NDP_VIRTUAL_SLOTS][112];
    uint32_t difs[NDC_DIF_MAX];
    struct ndp_capture *record;
    /* fx-ndis round 32: a reconfiguration session (the Network panel's
     * Properties, a virtual adapter's removal): the installed record of the
     * same component package. Its private values are in the view from
     * DIF_INSTALLDEVICE on (the configuration the notify object reads, as
     * the driver key and the protocol's keys hold it on Windows), and its
     * captured global effects are carried into the new record. */
    struct ndp_manifest *installed;
    /* fx-ndis round 33 (agent D, lead decision 5): settings written through
     * another component's notify object (INetCfgComponent::RaisePropertyUi
     * on it) belong to that component, as Windows keeps them under its own
     * keys. The helper names the component whose object runs
     * (W32R_CAPTURE_OWNER, its instance GUID); segment is the view's net
     * changes when that began, foreign what such segments changed (one other
     * component: owner_guid; a second refuses END), ended END's net changes,
     * split between the two packages at EXECUTE (rb_ndp_capture_split). */
    int segment_open;
    uint8_t segment_owner[16],foreign_owner[16];
    int foreign_conflict;
    struct cap_list segment,foreign,ended;
    struct ndp_capture *main_record,*companion_record;
};
static int segment_close(struct rb_ndp_capture *);
static int list_emit(void *,const struct wr_ndp_delta *);
static int foreign_change(struct rb_ndp_capture *,const struct cap_delta *);
static int private_place(const struct rb_ndp_capture *,const struct cap_delta *);
static void delta_view(const struct cap_delta *,struct wr_ndp_delta *);
int rb_ndp_capture_owner(struct rb_broker *,unsigned slot,const uint8_t *guid);
static void list_free(struct cap_list *l)
{
    for(unsigned i=0;l && i<l->count;i++) { if(l->v[i].data) memset(l->v[i].data,0,l->v[i].bytes);free(l->v[i].data); }
    if(l) { free(l->v);memset(l,0,sizeof(*l)); }
}
static void session_drop(struct rb_ndp_capture *s)
{
    if(!s) return;
    list_free(&s->segment);list_free(&s->foreign);list_free(&s->ended);
    if(s->main_record) { memset(s->main_record,0,s->main_record->size);free(s->main_record); }
    if(s->companion_record) { memset(s->companion_record,0,s->companion_record->size);free(s->companion_record); }
    wr_ndp_drop(s->view);wr_ndp_drop(s->reference);
    if(s->record) { memset(s->record,0,s->record->size);free(s->record); }
    free(s->plan);free(s->base);free(s->installed);memset(s,0,sizeof(*s));free(s);
}
static int object(struct ndp_reg_object *o,uint32_t root,uint32_t uid,uint32_t kind,const char *key,const char *name)
{
    memset(o,0,sizeof(*o));o->root=root;o->uid=uid;o->kind=kind;
    if(strlen(key)>=sizeof(o->key) || (name && strlen(name)>=sizeof(o->name))) return -E2BIG;
    strcpy(o->key,key);if(name) strcpy(o->name,name);
    return 0;
}
static int same_state(const struct ndp_reg_state *a,const struct ndp_reg_state *b)
{ return a->present==b->present && a->type==b->type && a->bytes==b->bytes && (!a->bytes || !memcmp(a->data,b->data,a->bytes)); }
/* fx-ndis round 15: an object's state into a fresh NDP_VALUE_MAX buffer
 * (freed by the caller, also on error). */
static int read_now(const struct ndp_reg_io *io,const struct ndp_reg_object *o,struct ndp_reg_state *now,uint8_t **buffer)
{
    memset(now,0,sizeof(*now));*buffer=malloc(NDP_VALUE_MAX);
    return *buffer?io->read(io->ctx,o,now,*buffer):-ENOMEM;
}
/* Every ancestor first, as RegCreateKeyEx creates intermediate keys. */
static int ensure_key(const struct ndp_reg_io *io,uint32_t root,uint32_t uid,const char *key)
{
    size_t n=strlen(key);if(n>=128) return -E2BIG;
    for(size_t i=1;i<=n;i++) if(key[i]=='\\' || !key[i]) {
        char part[128];memcpy(part,key,i);part[i]=0;
        struct ndp_reg_object o;int e=object(&o,root,uid,NDP_OBJECT_KEY,part,NULL);if(e) return e;
        struct ndp_reg_state now;uint8_t *buffer;e=read_now(io,&o,&now,&buffer);
        if(e || now.present) { free(buffer);if(e) return e;continue; }
        struct ndp_reg_state to={.present=1};memcpy(to.owner,now.owner,32);
        e=io->compare_exchange(io->ctx,&o,&now,&to);free(buffer);if(e) return e;
    }
    return 0;
}
/* Set exactly (a default handler's write), whatever the object held. */
static int force(const struct ndp_reg_io *io,const struct ndp_reg_object *o,const struct ndp_reg_state *want)
{
    struct ndp_reg_state now;uint8_t *buffer;int e=read_now(io,o,&now,&buffer);if(e) { free(buffer);return e; }
    struct ndp_reg_state to=*want;memcpy(to.owner,now.owner,32);
    if(same_state(&now,&to)) { free(buffer);return 0; }
    if(to.present && (e=ensure_key(io,o->root,o->uid,o->key))) { free(buffer);return e; }
    if(o->kind==NDP_OBJECT_KEY && to.present) { free(buffer);return 0; } /* ensure_key made it */
    /* ensure_key changed only keys; this value's state is still now. */
    e=io->compare_exchange(io->ctx,o,&now,&to);free(buffer);
    /* A key the helper filled stays, as SetupAPI never removes another
     * writer's subkeys. */
    if(e==-ENOTEMPTY && o->kind==NDP_OBJECT_KEY && !to.present) e=0;
    return e;
}
static int put(const struct ndp_reg_io *io,const char *key,const char *name,uint32_t type,const void *data,uint32_t bytes)
{
    struct ndp_reg_object o;int e=object(&o,NDP_HKLM,0,NDP_OBJECT_VALUE,key,name);if(e) return e;
    if(bytes>NDP_VALUE_MAX || !ndp_value_valid(type,data,bytes)) return -E2BIG;
    struct ndp_reg_state want={.present=1,.type=type,.bytes=bytes,.data=data};
    return force(io,&o,&want);
}
static int put_string(const struct ndp_reg_io *io,const char *key,const char *name,const char *text)
{ return put(io,key,name,NDP_STRING,text,(uint32_t)strlen(text)+1); }
static int put_dword(const struct ndp_reg_io *io,const char *key,const char *name,uint32_t value)
{ uint8_t b[4]={(uint8_t)value,(uint8_t)(value>>8),(uint8_t)(value>>16),(uint8_t)(value>>24)};return put(io,key,name,NDP_DWORD,b,4); }
/* A value written only where absent: the class key's own description. */
static int put_absent(const struct ndp_reg_io *io,const char *key,const char *name,const char *text)
{
    struct ndp_reg_object o;int e=object(&o,NDP_HKLM,0,NDP_OBJECT_VALUE,key,name);if(e) return e;
    struct ndp_reg_state now;uint8_t *buffer;e=read_now(io,&o,&now,&buffer);free(buffer);if(e) return e;
    return now.present?0:put_string(io,key,name,text);
}
/* A REG_MULTI_SZ list into out[cap]. */
static uint32_t multi_into(uint8_t *out,size_t cap,const char *const *list,unsigned n)
{
    size_t at=0;
    for(unsigned i=0;i<n;i++) {
        size_t len=strlen(list[i])+1;if(at+len+1>cap) return 0;
        memcpy(out+at,list[i],len);at+=len;
    }
    out[at++]=0;return (uint32_t)at;
}
/* The PCI identifiers Windows' PCI driver reports for a function of class
 * 02/00/00 (Microsoft "Identifiers for PCI Devices"): hardware IDs most
 * specific first, then compatible IDs. */
static int pci_ids(const struct ndp_device *d,uint8_t hw[NDP_DATA],uint32_t *hw_bytes,uint8_t cp[NDP_DATA],uint32_t *cp_bytes)
{
    char a[64],b[64],c[64],e[64],f[64],g[64],h[64],i[64],j[64],k[64],l[64];
    snprintf(a,64,"PCI\\VEN_%04X&DEV_%04X&SUBSYS_%04X%04X&REV_%02X",d->vendor,d->device,d->sub_device,d->sub_vendor,d->revision);
    snprintf(b,64,"PCI\\VEN_%04X&DEV_%04X&SUBSYS_%04X%04X",d->vendor,d->device,d->sub_device,d->sub_vendor);
    snprintf(c,64,"PCI\\VEN_%04X&DEV_%04X&CC_020000",d->vendor,d->device);
    snprintf(e,64,"PCI\\VEN_%04X&DEV_%04X&CC_0200",d->vendor,d->device);
    snprintf(f,64,"PCI\\VEN_%04X&DEV_%04X&REV_%02X",d->vendor,d->device,d->revision);
    snprintf(g,64,"PCI\\VEN_%04X&DEV_%04X",d->vendor,d->device);
    snprintf(h,64,"PCI\\VEN_%04X&CC_020000",d->vendor);
    snprintf(i,64,"PCI\\VEN_%04X&CC_0200",d->vendor);
    snprintf(j,64,"PCI\\VEN_%04X",d->vendor);
    snprintf(k,64,"PCI\\CC_020000");snprintf(l,64,"PCI\\CC_0200");
    const char *hwl[]={a,b,c,e},*cpl[]={f,g,h,i,j,k,l};
    *hw_bytes=multi_into(hw,NDP_DATA,hwl,4);*cp_bytes=multi_into(cp,NDP_DATA,cpl,7);
    return *hw_bytes && *cp_bytes?0:-E2BIG;
}
static uint32_t id_bytes(const char *ids,size_t cap)
{
    for(size_t i=0;i+1<cap;i++) if(!ids[i] && !ids[i+1]) return (uint32_t)i+2;
    return 0;
}
/* Hardware/compatible IDs belong to the bus enumerator, not the setup class
 * or selected INF. Snapshot the CM lists once so both detached views receive
 * the same identity. When a removed device has no inventory row, the sealed
 * selected ID is the only known ID; never manufacture a PCI VEN/DEV tuple
 * from the non-PCI package-key sentinel. */
static int device_identity(struct rb_ndp_capture *s)
{
    if(s->component) return 0;
    const struct ndp_device *d=&s->base->device;
    if(!ndp_device_nonpci(d)) {
        snprintf(s->location,sizeof(s->location),"PCI bus %u, device %u, function %u",d->bus,d->slot,d->function);
        return pci_ids(d,s->hardware_ids,&s->hardware_bytes,s->compatible_ids,&s->compatible_bytes);
    }
    const char *selected[]={s->base->hardware_id};
    s->hardware_bytes=multi_into(s->hardware_ids,sizeof(s->hardware_ids),selected,1);
    s->compatible_bytes=2;
    const char *origin=d->slot==1?"ISA Plug and Play":d->slot==2?"ACPI firmware":d->slot==3?"Plug and Play BIOS":"Root enumerator";
    snprintf(s->location,sizeof(s->location),"%s, instance %u",origin,d->function);
    if(!s->hardware_bytes || !s->base->hardware_id[0]) return -EINVAL;
    if(!ciuki_isa_device) return 0;
    struct ciuki_isa_device *row=calloc(1,sizeof(*row));if(!row) return -ENOMEM;
    int e=0;
    for(unsigned i=0;i<256;i++) {
        *row=(struct ciuki_isa_device){.version=CIUKI_ISA_DEVICE_VERSION,.size=sizeof(*row),.index=i};
        if(ciuki_isa_device(row)) { e=errno==ENOSYS || errno==ENOTSUP?0:-errno;break; }
        if(i>=row->total) break;
        if(row->total>256) { e=-E2BIG;break; }
        const struct ciuki_device_record *v=&row->device;
        const struct ndp_device key={v->bus,v->slot,v->function,v->vendor,v->device,v->sub_vendor,v->sub_device,v->revision};
        if(memcmp(d,&key,sizeof(key))) continue;
        uint32_t hn=id_bytes(row->hardware_ids,sizeof(row->hardware_ids)),cn=id_bytes(row->compatible_ids,sizeof(row->compatible_ids));
        if(!hn || !cn || !row->hardware_ids[0]) { e=-EILSEQ;break; }
        memcpy(s->hardware_ids,row->hardware_ids,hn);s->hardware_bytes=hn;
        memcpy(s->compatible_ids,row->compatible_ids,cn);s->compatible_bytes=cn;
        break;
    }
    free(row);return e;
}
static void names(struct rb_ndp_capture *s)
{
    dp_instance_id(&s->base->device,s->instance);
    snprintf(s->device,sizeof(s->device),"System\\CurrentControlSet\\Enum\\%s",s->instance);
    snprintf(s->service,sizeof(s->service),SERVICES "\\%s",s->base->service);
    snprintf(s->eventlog,sizeof(s->eventlog),SERVICES "\\EventLog\\System\\%s",s->base->service);
    const char *guid=s->base->class_guid[0]?s->base->class_guid:NET_GUID;
    snprintf(s->class_key,sizeof(s->class_key),"System\\CurrentControlSet\\Control\\Class\\%s",guid);
    snprintf(s->driver_key,sizeof(s->driver_key),"%s\\0000",s->class_key);
    snprintf(s->driver_value,sizeof(s->driver_value),"%s\\0000",guid);
    if(s->base->tail.kind==NDP_KIND_PROTOCOL) {
        /* The component's instance key below its class key, as Windows
         * 2000/XP's network class installer creates it for a NetTrans
         * component (NetCfgInstanceId names its instance GUID); ReactOS
         * 0.4.15 netcfgx reads Control\\Network\\{class}\\{instance},
         * whose subkeys (Ndi\\Interfaces) exceed the 128-byte key paths of
         * the package formats. */
        s->component=1;s->instance[0]=s->device[0]=s->driver_value[0]=0;
        snprintf(s->binding,sizeof(s->binding),"%s\\Parameters\\Adapters",s->service);
        for(unsigned n=0;n<NDP_VIRTUAL_SLOTS;n++) {
            char number[5];ndp_virtual_slot(s->base->package,n,s->slot_guid[n],number);
            snprintf(s->slot_key[n],sizeof(s->slot_key[n]),"System\\CurrentControlSet\\Control\\Class\\%s\\%s",NET_GUID,number);
        }
    }
}
/* The device before its driver is installed: Wine's SetupDiOpenDeviceInfoW
 * needs the instance key with ClassGUID; create_device writes ClassGUID and
 * Class (SetupDiClassNameFromGuidW reads the class key's Class value). */
static int synth_device(const struct rb_ndp_capture *s,const struct ndp_reg_io *io)
{
    if(s->component) return 0;      /* round 31: a network component has no devnode */
    const struct ndp_manifest *m=s->base;int e=0;
    const int net=!m->class_name[0] || !strcmp(m->class_name,NDP_NET_CLASS);
    if(!e) e=put_absent(io,CONTROL_CLASS,"Class",net?"Net":m->class_name);
    if(!e && net) e=put_absent(io,CONTROL_CLASS,"","Network adapters");
    if(!e) e=put(io,s->device,"HardwareID",NDP_MULTI_STRING,s->hardware_ids,s->hardware_bytes);
    if(!e) e=put(io,s->device,"CompatibleIDs",NDP_MULTI_STRING,s->compatible_ids,s->compatible_bytes);
    if(!e) e=put_string(io,s->device,"ClassGUID",net?NET_GUID:m->class_guid);
    if(!e) e=put_string(io,s->device,"Class",net?"Net":m->class_name);
    if(!e) e=put_string(io,s->device,"DeviceDesc",m->name);
    if(!e) e=put_string(io,s->device,"Mfg",m->provider);
    if(!e) e=put_string(io,s->device,"LocationInformation",s->location);
    if(!e) e=put_dword(io,s->device,"ConfigFlags",0);
    return e;
}
/* DIF_REGISTER_COINSTALLERS' default handler (SetupDiRegisterCoDeviceInstallers):
 * the driver key with CoInstallers32, named by the instance's Driver value. */
/* The CoInstallers32 entries of the helpers with phase (NDP_HELPER_*). */
/* fx-ndis round 15: every CoInstallers32 entry ("file,entry", at most
 * 63+1+63 bytes) of NDP_HELPERS helpers fits (no 256-byte value bound). */
#define COINSTALLERS_BYTES (NDP_HELPERS*128u+2u)
static uint32_t coinstallers_value(const struct ndp_manifest *m,uint32_t phase,uint8_t value[COINSTALLERS_BYTES],unsigned *count)
{
    char entry[NDP_HELPERS][136];const char *list[NDP_HELPERS];unsigned n=0;
    for(unsigned i=0;i<m->helper_count;i++) if((ndp_helper_phases(m,i)&phase) && (int)i!=ndp_notify_helper(m)) {
        snprintf(entry[n],sizeof(entry[n]),"%s,%s",ndp_destination_name(m,m->helpers[i].file),m->helpers[i].entry);list[n]=entry[n];n++;
    }
    *count=n;
    return n?multi_into(value,COINSTALLERS_BYTES,list,n):0;
}
static int synth_register(const struct rb_ndp_capture *s,const struct ndp_reg_io *io)
{
    const struct ndp_manifest *m=s->base;uint8_t value[COINSTALLERS_BYTES];unsigned count;
    /* fx-ndis round 14: the .CoInstallers section's entries only (a plain
     * DDInstall AddReg line writes its own at DIF_INSTALLDEVICE). */
    uint32_t n=coinstallers_value(m,NDP_HELPER_REGISTERED,value,&count);
    int e=0;
    if(count) { if(!n) return -E2BIG;e=put(io,DRIVER_KEY,"CoInstallers32",NDP_MULTI_STRING,value,n); }
    if(!e && !s->component) e=put_string(io,s->device,"Driver",s->driver_value);
    return e;
}
static int private_target(const struct rb_ndp_capture *s,const char *key,char out[128])
{
    /* Round 31: a protocol's per-binding values and its virtual slots. */
    if(s->component && !strncmp(key,NDP_VIEW_BINDING,8)) {
        int n=snprintf(out,128,"%s%s%s",s->binding,key[8]?"\\":"",key+8);
        return n<0 || n>=128?-E2BIG:0;
    }
    if(s->component && !strncmp(key,NDP_VIEW_INSTANCE,9)) {
        for(unsigned i=0;i<NDP_VIRTUAL_SLOTS;i++) if(!strncmp(key+9,s->slot_guid[i],38) && (!key[47] || key[47]=='\\')) {
            int n=snprintf(out,128,"%s%s",s->slot_key[i],key+47);
            return n<0 || n>=128?-E2BIG:0;
        }
        return -EINVAL;
    }
    const char *base=!strncmp(key,"adapter/",8)?DRIVER_KEY:!strncmp(key,"service/",8)?s->service:
                     !strncmp(key,"eventlog/",9)?s->eventlog:!strncmp(key,"device/",7)?s->device:NULL;
    if(!base) return -EINVAL;
    const char *rest=strchr(key,'/')+1;
    int n=snprintf(out,128,"%s%s%s",base,*rest?"\\":"",rest);
    return n<0 || n>=128?-E2BIG:0;
}
/* DIF_INSTALLDEVICE's default handler: the package's prepared INF plan, its
 * private values where SetupAPI writes them (HKR of the driver key, the
 * service and event-log keys), and what SetupDiInstallDevice and the
 * service installation record for the device. */
static int synth_installed(const struct rb_ndp_capture *s,const struct ndp_reg_io *io,int removal);
static int synth_install(const struct rb_ndp_capture *s,const struct ndp_reg_io *io)
{
    int e=0;
    const struct ndp_reg_change *changes=ndp_reg_plan_changes(s->plan);
    for(unsigned i=0;!e && i<s->plan->count;i++) {
        struct ndp_reg_state after=ndp_reg_slot_state(&changes[i].after,ndp_reg_plan_pool(s->plan));
        e=force(io,&changes[i].object,&after);
    }
    return e?e:synth_installed(s,io,0);
}
/* The installed device's driver-key, service and private values (and, for
 * a removal session, the installed CoInstallers32 list as it stands). */
static int synth_installed(const struct rb_ndp_capture *s,const struct ndp_reg_io *io,int removal)
{
    const struct ndp_manifest *m=s->base;int e=0;
    char date[96]="",version[96]="",match[96],image[128],instance_id[40];
    const char *comma=strchr(m->driver_version,',');
    if(comma) { snprintf(date,sizeof(date),"%.*s",(int)(comma-m->driver_version),m->driver_version);snprintf(version,sizeof(version),"%s",comma+1); }
    else snprintf(date,sizeof(date),"%s",m->driver_version);
    snprintf(match,sizeof(match),"%s",m->hardware_id);for(char *c=match;*c;c++) if(*c>='A' && *c<='Z') *c=(char)(*c+32);
    snprintf(image,sizeof(image),"system32\\DRIVERS\\%s",ndp_destination_name(m,m->binary));
    uint8_t h[32];sha256(m->seal,32,h);
    snprintf(instance_id,sizeof(instance_id),"{%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
             h[0],h[1],h[2],h[3],h[4],h[5],h[6],h[7],h[8],h[9],h[10],h[11],h[12],h[13],h[14],h[15]);
    /* Round 31: a network component's key holds ComponentId, Description
     * and NetCfgInstanceId where an adapter's driver key holds
     * MatchingDeviceId and DriverDesc (ReactOS 0.4.15 netcfgx
     * EnumClientServiceProtocol reads ComponentId, Description,
     * Characteristics and Ndi\\Service there); it has no devnode. */
    if(s->component) {
        char guid[39];ndp_component_guid(m->package,guid);
        if(!e) e=put_string(io,DRIVER_KEY,"ComponentId",match);
        if(!e) e=put_string(io,DRIVER_KEY,"Description",m->name);
        if(!e) e=put_string(io,DRIVER_KEY,"NetCfgInstanceId",guid);
    } else
    if(!e) e=put_string(io,DRIVER_KEY,"DriverDesc",m->name);
    if(!e) e=put_string(io,DRIVER_KEY,"ProviderName",m->provider);
    if(!e) e=put_string(io,DRIVER_KEY,"DriverDate",date);
    if(!e && version[0]) e=put_string(io,DRIVER_KEY,"DriverVersion",version);
    if(!e && !s->component) e=put_string(io,DRIVER_KEY,"MatchingDeviceId",match);
    if(!e) e=put_string(io,DRIVER_KEY,"InfPath",m->inf);
    if(!e) e=put_string(io,DRIVER_KEY,"InfSection",m->install);
    if(!e && !s->component) e=put_string(io,DRIVER_KEY,"NetCfgInstanceId",instance_id);
    if(!e && !s->component) e=put_string(io,s->device,"Service",m->service);
    if(!e) e=put_dword(io,s->service,"Type",1);
    if(!e) e=put_dword(io,s->service,"Start",3);
    if(!e) e=put_dword(io,s->service,"ErrorControl",1);
    if(!e) e=put(io,s->service,"ImagePath",NDP_EXPAND_STRING,image,(uint32_t)strlen(image)+1);
    if(!e) e=put_string(io,s->service,"Group","NDIS");
    if(!e) e=put_string(io,s->service,"DisplayName",m->name);
    for(unsigned i=0;!e && i<m->parameter_count;i++) {
        struct ndp_value_view p;char key[128];
        if(!ndp_value_at(m,i,&p)) { e=-EILSEQ;break; }
        e=private_target(s,p.key,key);if(e) break;
        if(p.type==NDP_PRIVATE_KEY) e=ensure_key(io,NDP_HKLM,0,key);
        else e=put(io,key,p.name,p.type,p.data,p.bytes);
    }
    /* fx-ndis round 14 (lead decision 8): DDInstall's AddReg writes the
     * driver key's CoInstallers32 when it names co-installers itself. */
    if(!e) {
        uint8_t value[COINSTALLERS_BYTES],registered[COINSTALLERS_BYTES];unsigned count,before;
        uint32_t n=coinstallers_value(m,NDP_HELPER_INSTALLED,value,&count),r=coinstallers_value(m,NDP_HELPER_REGISTERED,registered,&before);
        if(count && !n) e=-E2BIG;
        else if(count && (removal || n!=r || memcmp(value,registered,n))) e=put(io,DRIVER_KEY,"CoInstallers32",NDP_MULTI_STRING,value,n);
        if(!e && removal && !s->component) e=put_string(io,s->device,"Driver",s->driver_value);
    }
    return e;
}
/* A key and everything below it, deepest first (SetupDiRemoveDevice deletes
 * the device's instance key and its driver key). */
/* fx-ndis round 32: the installed package's configuration over the INF's
 * defaults: every private value of the installed record where SetupAPI and
 * NetCfg keep it, and the INF-only values the installed record no longer
 * has removed (a value its notify object deleted). The INF-only record
 * (base) and the installed one name the same package. */
static int private_same_view(const struct ndp_value_view *a,const struct ndp_value_view *b)
{ return a->type==NDP_PRIVATE_KEY?b->type==NDP_PRIVATE_KEY && !strcmp(a->key,b->key):
         b->type!=NDP_PRIVATE_KEY && !strcmp(a->key,b->key) && !strcmp(a->name,b->name); }
static int seed_installed(const struct rb_ndp_capture *s,const struct ndp_reg_io *io)
{
    const struct ndp_manifest *m=s->installed,*base=s->base;int e=0;
    for(unsigned i=0;!e && i<base->parameter_count;i++) {
        struct ndp_value_view v,w;char key[128];int kept=0;
        if(!ndp_value_at(base,i,&v)) return -EILSEQ;
        if(v.type==NDP_PRIVATE_KEY) continue;
        for(unsigned k=0;!kept && k<m->parameter_count;k++) { if(!ndp_value_at(m,k,&w)) return -EILSEQ;kept=private_same_view(&v,&w); }
        if(kept) continue;
        e=private_target(s,v.key,key);if(e) break;
        struct ndp_reg_object o;e=object(&o,NDP_HKLM,0,NDP_OBJECT_VALUE,key,v.name);if(e) break;
        struct ndp_reg_state gone={0};e=force(io,&o,&gone);
    }
    for(unsigned i=0;!e && i<m->parameter_count;i++) {
        struct ndp_value_view v;char key[128];
        if(!ndp_value_at(m,i,&v)) return -EILSEQ;
        e=private_target(s,v.key,key);if(e) break;
        if(v.type==NDP_PRIVATE_KEY) e=ensure_key(io,NDP_HKLM,0,key);
        else e=put(io,key,v.name,v.type,v.data,v.bytes);
    }
    return e;
}
static int remove_tree(const struct ndp_reg_io *io,const char *key)
{
    struct ndp_reg_object root;int e=object(&root,NDP_HKLM,0,NDP_OBJECT_KEY,key,NULL);if(e) return e;
    for(unsigned pass=0;pass<4096;pass++) {
        struct ndp_reg_object o={0},deepest={0};unsigned depth=0,found=0;
        for(unsigned i=0;;i++) {
            int r=io->enumerate(io->ctx,&root,i,&o);if(r<0) return r;if(!r) break;
            unsigned d=1;for(const char *c=o.key;*c;c++) if(*c=='\\') d++;
            if(o.kind==NDP_OBJECT_VALUE) d+=1000;   /* values before their key */
            if(!found || d>depth) { deepest=o;depth=d; }
            found=1;
        }
        if(!found) return 0;
        struct ndp_reg_state now,gone={0};uint8_t *buffer;
        if((e=read_now(io,&deepest,&now,&buffer))) { free(buffer);return e; }
        if(!now.present) { free(buffer);return -EIO; }
        e=io->compare_exchange(io->ctx,&deepest,&now,&gone);free(buffer);if(e) return e;
    }
    return -E2BIG;
}
/* DIF_REMOVE's default handler, SetupDiRemoveDevice (Microsoft "DIF_REMOVE":
 * "removes the device from the system"): the instance and driver keys. */
static int synth_remove(const struct rb_ndp_capture *s,const struct ndp_reg_io *io)
{
    int e=s->component?0:remove_tree(io,s->device);
    /* Round 31: a component's key; its notify object removed its own values. */
    return e?e:remove_tree(io,DRIVER_KEY);
}
static void shadow_subject(struct rb_broker *b,struct wr_ndp_batch *batch,const struct rb_identity *c)
{
    struct wr_server *s=wr_ndp_batch_server(batch);
    s->subject.uid=c->uid;s->subject.session=c->session;s->subject.group_count=c->group_count;
    memcpy(s->subject.groups,c->groups,sizeof(c->groups));
    struct wr_key *branch=c->uid?rb_user_branch(b,c):NULL;
    snprintf(s->user_branch,sizeof(s->user_branch),"%s",branch?branch->name:".DEFAULT");
}
int rb_ndp_capture_build(struct rb_broker *b,unsigned slot,struct rb_ndp_participant *p,
                         const struct ndp_manifest *next,const struct ndp_reg_plan *plan,int removal,uint8_t out[64])
{ return rb_ndp_capture_build_from(b,slot,p,next,plan,removal,NULL,out); }
int rb_ndp_capture_build_from(struct rb_broker *b,unsigned slot,struct rb_ndp_participant *p,
                              const struct ndp_manifest *next,const struct ndp_reg_plan *plan,int removal,
                              const struct ndp_manifest *installed,uint8_t out[64])
{
    if(!b || !p || !next || !plan || !out || slot>=RB_LINK_MAX) return -EINVAL;
    /* Round 32: a reconfiguration names the installed record of the same
     * component package (never a removal). */
    if(installed && (removal || !ndp_root_kind(next->tail.kind) || installed->tail.kind!=next->tail.kind ||
                     strcmp(installed->package,next->package) || strcmp(installed->hardware_id,next->hardware_id))) return -EINVAL;
    if(b->ndp_capture) return -EBUSY;
    if(!b->ndp || !b->ndp->entropy) return -EOPNOTSUPP;
    if(next->origin.version || !next->helper_count) return -EINVAL;
    /* A removal reaches the installed CoInstallers32 list (round 14). */
    if(removal) {
        unsigned installed=0;for(unsigned i=0;i<next->helper_count;i++) if(ndp_helper_phases(next,i)&NDP_HELPER_INSTALLED) installed++;
        if(!installed) return -EINVAL;
    }
    struct rb_ndp_capture *s=calloc(1,sizeof(*s));if(!s) return -ENOMEM;
    int e=0;
    s->base=ndp_manifest_clone(next);s->plan=ndp_reg_plan_clone(plan);   /* round 14/15: whole variable-length records */
    if(!s->base || !s->plan) { e=-ENOMEM;goto fail; }
    if(installed && !(s->installed=ndp_manifest_clone(installed))) { e=-ENOMEM;goto fail; }
    names(s);
    e=device_identity(s);if(e) goto fail;
    e=wr_ndp_stage(&p->view,&s->view,&s->view_io);
    if(!e) e=wr_ndp_stage(&p->view,&s->reference,&s->reference_io);
    /* Both copies outlive this request: no pointer into the live tree. */
    if(!e) e=wr_ndp_detach(s->view);
    if(!e) e=wr_ndp_detach(s->reference);
    if(e) goto fail;
    shadow_subject(b,s->view,&p->subject);shadow_subject(b,s->reference,&p->subject);
    s->removal=removal;
    e=synth_device(s,&s->view_io);
    if(!e) e=synth_device(s,&s->reference_io);
    if(removal) {
        /* The live hives already hold the installed package's global values;
         * the device keys and private values come from the manifest. */
        if(!e) e=synth_installed(s,&s->view_io,1);
        if(!e) e=synth_installed(s,&s->reference_io,1);
        if(!e) e=synth_remove(s,&s->reference_io);
        if(!e) s->phases=PHASE_REGISTERED|PHASE_INSTALLED;
    } else {
        if(!e) e=synth_register(s,&s->reference_io);
        if(!e) e=synth_install(s,&s->reference_io);
    }
    if(!e) e=b->ndp->entropy(b->ndp->context,s->token,sizeof(s->token));
    if(e) goto fail;
    s->owner_slot=slot;s->owner=b->links[slot].retained;s->subject=p->subject;s->state=CAPTURE_OPEN;
    s->helper_slot=RB_LINK_MAX;b->ndp_capture=s;
    memset(out,0,64);rb_put32(out,1);rb_put32(out+4,removal?NDS_OLD:NDS_NEXT);rb_put32(out+8,next->helper_count);
    memcpy(out+16,s->token,16);memcpy(out+32,next->seal,32);return 0;
fail:
    session_drop(s);return e;
}
static int owner(const struct rb_broker *b,unsigned slot)
{
    const struct rb_ndp_capture *s=b->ndp_capture;
    return s && slot<RB_LINK_MAX && s->owner_slot==slot && b->links[slot].retained==s->owner;
}
int rb_ndp_capture_helper(struct rb_broker *b,unsigned slot)
{
    const struct rb_ndp_capture *s=b?b->ndp_capture:NULL;
    return s && s->state==CAPTURE_JOINED && slot<RB_LINK_MAX && s->helper_slot==slot && b->links[slot].retained==s->helper;
}
void rb_ndp_capture_abort(struct rb_broker *b,unsigned slot)
{
    if(b && owner(b,slot)) { session_drop(b->ndp_capture);b->ndp_capture=NULL; }
}
void rb_ndp_capture_disconnect(struct rb_broker *b,unsigned slot)
{
    struct rb_ndp_capture *s=b?b->ndp_capture:NULL;if(!s || slot>=RB_LINK_MAX) return;
    if(s->owner_slot==slot) { session_drop(s);b->ndp_capture=NULL;return; }
    if(s->helper_slot==slot) { s->helper_slot=RB_LINK_MAX;s->helper=0; }
}
void rb_ndp_capture_destroy(struct rb_broker *b)
{ if(b) { session_drop(b->ndp_capture);b->ndp_capture=NULL; } }
int rb_ndp_capture_dispatch(struct rb_broker *b,unsigned slot,const void *in,size_t n,void *out,size_t cap,size_t *used)
{
    if(!rb_ndp_capture_helper(b,slot)) return -EACCES;
    return wr_ndp_batch_dispatch(b->ndp_capture->view,b->links[slot].id,in,n,out,cap,used)?-EINVAL:0;
}
static uint32_t win32_error(int e) { return e==-ENOMEM?8u:e==-E2BIG?234u:13u; }
int rb_ndp_capture_w32(struct rb_broker *b,unsigned slot,const struct rb_identity *c,const void *in,size_t n,
                       void *out,size_t cap,size_t *used)
{
    struct w32r_reply r={.version=W32R_VERSION,.error=87};struct w32r_request q;
    if(!b || !c || !out || !used || cap<sizeof(r) || slot>=RB_LINK_MAX) return -EINVAL;
    struct rb_ndp_capture *s=b->ndp_capture;
    if(n<sizeof(q)+2) goto reply;
    memcpy(&q,in,sizeof(q));
    const uint8_t *tail=(const uint8_t *)in+sizeof(q);
    if(q.version!=W32R_VERSION || q.path_bytes!=1 || q.name_bytes!=1 || tail[0] || tail[1] || q.key || q.access || q.flags ||
       n!=sizeof(q)+2+q.data_bytes) goto reply;
    if(!s) { r.error=1;goto reply; }
    if(q.index==W32R_CAPTURE_JOIN) {
        if(q.data_bytes!=W32R_CAPTURE_TOKEN || q.type) goto reply;
        uint8_t diff=0;for(unsigned i=0;i<W32R_CAPTURE_TOKEN;i++) diff|=(uint8_t)(tail[2+i]^s->token[i]);
        /* One helper, of the installing administrator, never the owner link. */
        r.error=s->state!=CAPTURE_OPEN || diff || slot==s->owner_slot || c->uid!=s->subject.uid ||
                c->session!=s->subject.session?5u:0u;
        if(!r.error) { s->state=CAPTURE_JOINED;s->helper_slot=slot;s->helper=b->links[slot].retained; }
    } else if(q.index==W32R_CAPTURE_PHASE) {
        if(q.data_bytes) goto reply;
        if(!rb_ndp_capture_helper(b,slot)) { r.error=5;goto reply; }
        int e=0;
        if(s->removal!=(q.type==DIF_REMOVE)) { r.error=5;goto reply; }
        if(q.type==DIF_REMOVE) {
            if(!(s->phases&PHASE_REMOVED)) e=synth_remove(s,&s->view_io);
            if(!e) s->phases|=PHASE_REMOVED;
        } else if(q.type==DIF_REGISTER_COINSTALLERS) {
            if(!(s->phases&PHASE_REGISTERED)) e=synth_register(s,&s->view_io);
            if(!e) s->phases|=PHASE_REGISTERED;
        } else if(q.type==DIF_INSTALLINTERFACES) {
            if(!(s->phases&PHASE_REGISTERED)) { r.error=5;goto reply; }
        } else if(q.type==DIF_INSTALLDEVICE) {
            if(!(s->phases&PHASE_REGISTERED)) { r.error=5;goto reply; }
            if(!(s->phases&PHASE_INSTALLED)) e=synth_install(s,&s->view_io);
            /* Round 32: a reconfiguration's view holds the installed configuration. */
            if(!e && !(s->phases&PHASE_INSTALLED) && s->installed) e=seed_installed(s,&s->view_io);
            if(!e) s->phases|=PHASE_INSTALLED;
        } else goto reply;
        r.error=e?win32_error(e):0;
        if(!r.error && s->dif_count<NDC_DIF_MAX) s->difs[s->dif_count++]=q.type;
    } else if(q.index==W32R_CAPTURE_OWNER) {
        /* fx-ndis round 33 (agent D): the component whose notify object runs
         * now (its 16-byte instance GUID; none: the run's own component). */
        if(q.type || (q.data_bytes && q.data_bytes!=16)) goto reply;
        int e=rb_ndp_capture_owner(b,slot,q.data_bytes?tail+2:NULL);
        r.error=e==-EACCES?5u:e?win32_error(e):0;
    }
reply:
    memcpy(out,&r,sizeof(r));*used=sizeof(r);return 0;
}
/* The view's differences from the reference, as capture records. */
struct emitter { struct rb_ndp_capture *s;struct dp_capture_builder *r;int error; };
static int below(const char *key,const char *prefix,const char **rest)
{
    size_t n=strlen(prefix);
    for(size_t i=0;i<n;i++) {
        char a=key[i],b=prefix[i];if(a>='a' && a<='z') a=(char)(a-32);if(b>='a' && b<='z') b=(char)(b-32);
        if(a!=b) return 0;
    }
    if(key[n] && key[n]!='\\') return 0;
    *rest=key[n]?key+n+1:key+n;return 1;
}
static int emit(void *ctx,const struct wr_ndp_delta *d)
{
    struct emitter *x=ctx;struct rb_ndp_capture *s=x->s;struct dp_capture_builder *r=x->r;
    const char *rest=NULL,*view=NULL;
    char slot_rest[128];
    if(d->root==NDP_HKLM) {
        if(s->device[0] && below(d->key,s->device,&rest)) view="device/";
        else if(below(d->key,DRIVER_KEY,&rest)) view="adapter/";
        /* Round 31: the per-binding keys and the virtual slots a notify
         * object filled (instance/<GUID>[\\<path>]). */
        else if(s->component && below(d->key,s->binding,&rest) && *rest) view=NDP_VIEW_BINDING;
        else if(s->component) for(unsigned i=0;i<NDP_VIRTUAL_SLOTS && !view;i++) if(below(d->key,s->slot_key[i],&rest)) {
            int n=snprintf(slot_rest,sizeof(slot_rest),"%s%s%s",s->slot_guid[i],*rest?"\\":"",rest);
            if(n<0 || (size_t)n>=sizeof(slot_rest)) return -E2BIG;
            rest=slot_rest;view=NDP_VIEW_INSTANCE;
        }
        if(!view && below(d->key,s->eventlog,&rest)) view="eventlog/";
        else if(!view && below(d->key,s->service,&rest)) view="service/";
    }
    /* A removal keeps only global changes: the device keys and the package's
     * private views go away with it (round 14, lead decision 5). */
    if(view && s->removal) return 0;
    /* fx-ndis round 15 (lead decision 4): no count or 256-byte bound; a
     * value is bounded by NDP_VALUE_MAX, the record by NDP_CAPTURE_MAX. */
    if(view) {
        char key[128];int n=snprintf(key,sizeof(key),"%s%s",view,rest);
        if(n<0 || (size_t)n>=sizeof(key)) return -E2BIG;
        if(d->op==NDC_SET) {
            if(!ndp_value_valid(d->type,d->data,d->bytes)) return -EILSEQ;
            return dp_capture_add_private(r,NDC_SET,key,d->name,d->type,d->data,d->bytes);
        }
        if(d->op==NDC_DELETE) return dp_capture_add_private(r,NDC_DELETE,key,d->name,0,NULL,0);
        return dp_capture_add_private(r,d->op,key,"",d->op==NDC_KEY?NDP_PRIVATE_KEY:0,NULL,0);
    }
    char name[64]="";
    if(d->op==NDC_SET || d->op==NDC_DELETE) snprintf(name,sizeof(name),"%s",d->name);
    struct ndp_effect_view e={d->root,d->op==NDC_SET?NDP_REG_SET:d->op==NDC_DELETE?NDP_REG_DELETE:d->op==NDC_KEY?NDP_REG_KEY:NDP_REG_TREE,
                              0,r->build.effect_count+1,s->base->inf,NDC_SECTION,
                              {d->key,name,d->op==NDC_SET?d->type:0,d->op==NDC_SET?d->bytes:0,d->op==NDC_SET?d->data:NULL}};
    if(!ndp_effect_view_valid(&e,NDP_VERSION)) return -EILSEQ;
    return dp_capture_add_effect(r,&e);
}
int rb_ndp_capture_end(struct rb_broker *b,unsigned slot,uint8_t out[64])
{
    if(!b || !out) return -EINVAL;
    if(!owner(b,slot)) return -ENOENT;
    struct rb_ndp_capture *s=b->ndp_capture;
    if(s->state!=CAPTURE_JOINED || !(s->phases&(s->removal?PHASE_REMOVED:PHASE_INSTALLED))) return -EPROTO;
    struct dp_capture_builder builder;memset(&builder,0,sizeof(builder));
    struct ndp_capture *r=NULL;struct ndp_manifest *check=NULL;
    struct ndc_dif dif[NDC_DIF_MAX];memset(dif,0,sizeof(dif));
    for(unsigned i=0;i<s->dif_count;i++) dif[i].code=s->difs[i];
    struct emitter x={s,&builder,0};
    int e=0;
    /* Round 33 (agent D): the last segment of another component's notify
     * object ends with the run; two other components refuse. */
    if(s->segment_open) e=segment_close(s);
    if(!e && s->foreign_conflict) e=-EXDEV;
    /* Round 32: a reconfiguration keeps the installed record's captured
     * global effects (they stand in the live registry, in both copies), in
     * their order and before this session's own changes, which follow them
     * and so prevail for the same value. */
    if(!e && s->installed) e=dp_capture_carry_effects(&builder,s->installed,s->base->inf);
    /* Round 33: the net changes are kept (EXECUTE splits them between this
     * package and the other component's, rb_ndp_capture_split); the other
     * component's are not this package's, except below its own private
     * keys. */
    list_free(&s->ended);
    if(!e) e=wr_ndp_batch_diff(s->view,s->reference,list_emit,&s->ended);
    for(unsigned i=0;!e && i<s->ended.count;i++) {
        const struct cap_delta *d=&s->ended.v[i];
        if(foreign_change(s,d) && private_place(s,d)!=1) continue;
        struct wr_ndp_delta w;delta_view(d,&w);e=emit(&x,&w);
    }
    if(!e) e=dp_capture_finish(&builder,s->base->seal,s->removal?NDC_REMOVAL:0,dif,s->dif_count,&r);
    dp_capture_builder_free(&builder);
    /* A removal's effects were validated as they were emitted. */
    if(!e && !s->removal) { char why[160];e=dp_capture_apply_new(&check,s->base,r,why); }
    free(check);
    if(e) { if(r) { memset(r,0,r->size);free(r); }return e; }
    /* The copies are no longer needed: EXECUTE applies the record. */
    wr_ndp_drop(s->view);wr_ndp_drop(s->reference);s->view=s->reference=NULL;
    s->record=r;s->state=CAPTURE_ENDED;s->helper_slot=RB_LINK_MAX;s->helper=0;
    memset(out,0,64);rb_put32(out,1);rb_put32(out+4,r->effect_count);rb_put32(out+8,r->private_count);
    rb_put32(out+12,r->dif_count);memcpy(out+32,dp_capture_seal_of(r),32);
    /* Round 33: the other component whose settings were written (its
     * instance GUID; zero: none). */
    if(s->foreign.count) memcpy(out+16,s->foreign_owner,16);
    return 0;
}
const struct ndp_capture *rb_ndp_capture_take(struct rb_broker *b,unsigned slot,const struct ndp_manifest *base)
{
    if(!b || !base || !owner(b,slot)) return NULL;
    const struct rb_ndp_capture *s=b->ndp_capture;
    if(s->state!=CAPTURE_ENDED || !s->record || memcmp(s->record->base_seal,base->seal,32)) return NULL;
    /* Round 33: another component's settings need the two-package
     * transaction (rb_ndp_capture_split with its companion). */
    if(s->foreign.count) return NULL;
    return s->record;
}
/* ---- fx-ndis round 33 (agent D, lead decision 5): settings recorded under
 * their owner ----
 * Microsoft "Displaying and Changing Properties": RaisePropertyUi creates
 * the notify object of the component it is called on, and that object
 * writes the component's own settings (its Parameters key, through
 * INetCfgComponent::OpenParamKey: ReactOS 0.4.15 netcfgx
 * inetcfgcomp_iface.c); the network configuration keeps them with that
 * component, so removing it removes them and removing the component that
 * raised its pages does not. The helper names the component whose object
 * runs (W32R_CAPTURE_OWNER); what changes in the view while it runs is
 * that component's. A two-package SYSTEM transaction then records both
 * packages (driver_pack.c store_prepare, the companion). ---- */
#define CAP_LIST_MAX (3u*W32R_TEXT)
static int list_push(struct cap_list *l,const struct wr_ndp_delta *d)
{
    if(d->bytes>NDP_VALUE_MAX || (d->bytes && !d->data) || l->bytes+sizeof(struct cap_delta)+d->bytes>CAP_LIST_MAX) return -E2BIG;
    if(l->count==l->cap) {
        unsigned cap=l->cap?l->cap*2:64;struct cap_delta *v=realloc(l->v,cap*sizeof(*v));if(!v) return -ENOMEM;
        l->v=v;l->cap=cap;
    }
    struct cap_delta *c=&l->v[l->count];memset(c,0,sizeof(*c));
    c->root=d->root;c->uid=d->uid;c->op=d->op;c->type=d->type;c->bytes=d->bytes;
    memcpy(c->key,d->key,sizeof(c->key));memcpy(c->name,d->name,sizeof(c->name));
    c->key[sizeof(c->key)-1]=c->name[sizeof(c->name)-1]=0;
    if(d->bytes) { c->data=malloc(d->bytes);if(!c->data) return -ENOMEM;memcpy(c->data,d->data,d->bytes); }
    l->count++;l->bytes+=sizeof(*c)+d->bytes;return 0;
}
static int list_emit(void *ctx,const struct wr_ndp_delta *d) { return list_push(ctx,d); }
static int nocase(const char *a,const char *b)
{
    for(;*a && *b;a++,b++) { char x=*a,y=*b;if(x>='a' && x<='z') x=(char)(x-32);if(y>='a' && y<='z') y=(char)(y-32);if(x!=y) return 0; }
    return !*a && !*b;
}
static int value_op(uint32_t op) { return op==NDC_SET || op==NDC_DELETE; }
static int same_object(const struct cap_delta *a,const struct cap_delta *b)
{ return a->root==b->root && a->uid==b->uid && value_op(a->op)==value_op(b->op) && nocase(a->key,b->key) && (!value_op(a->op) || nocase(a->name,b->name)); }
static int delta_same(const struct cap_delta *a,const struct cap_delta *b)
{ return a->op==b->op && a->type==b->type && a->bytes==b->bytes && (!a->bytes || !memcmp(a->data,b->data,a->bytes)); }
static struct cap_delta *list_find(struct cap_list *l,const struct cap_delta *d)
{ for(unsigned i=0;i<l->count;i++) if(same_object(&l->v[i],d)) return &l->v[i];return NULL; }
static void delta_view(const struct cap_delta *c,struct wr_ndp_delta *d)
{
    memset(d,0,sizeof(*d));d->root=c->root;d->uid=c->uid;d->op=c->op;d->type=c->type;d->bytes=c->bytes;d->data=c->data;
    memcpy(d->key,c->key,sizeof(d->key));memcpy(d->name,c->name,sizeof(d->name));
}
/* The segment ends: what the view changed since it began is the segment
 * owner's (the latest state of each object). */
static int segment_close(struct rb_ndp_capture *s)
{
    struct cap_list now={0};
    int e=wr_ndp_batch_diff(s->view,s->reference,list_emit,&now),added=0;
    for(unsigned i=0;!e && i<now.count;i++) {
        const struct cap_delta *before=list_find(&s->segment,&now.v[i]);
        if(before && delta_same(before,&now.v[i])) continue;
        struct cap_delta *had=list_find(&s->foreign,&now.v[i]);
        struct wr_ndp_delta d;delta_view(&now.v[i],&d);
        if(had) {
            uint8_t *data=NULL;
            if(d.bytes && !(data=malloc(d.bytes))) { e=-ENOMEM;break; }
            if(d.bytes) memcpy(data,d.data,d.bytes);
            if(had->data) memset(had->data,0,had->bytes);free(had->data);
            had->op=d.op;had->type=d.type;had->bytes=d.bytes;had->data=data;
        } else e=list_push(&s->foreign,&d);
        added=1;
    }
    static const uint8_t none[16];
    if(!e && added) {
        if(!memcmp(s->foreign_owner,none,16)) memcpy(s->foreign_owner,s->segment_owner,16);
        else if(memcmp(s->foreign_owner,s->segment_owner,16)) s->foreign_conflict=1;
    }
    list_free(&now);list_free(&s->segment);s->segment_open=0;memset(s->segment_owner,0,16);
    return e;
}
int rb_ndp_capture_owner(struct rb_broker *b,unsigned slot,const uint8_t *guid)
{
    struct rb_ndp_capture *s=b?b->ndp_capture:NULL;
    if(!s || !rb_ndp_capture_helper(b,slot) || s->removal) return -EACCES;
    int e=s->segment_open?segment_close(s):0;
    static const uint8_t none[16];
    if(!e && guid && memcmp(guid,none,16)) {
        e=wr_ndp_batch_diff(s->view,s->reference,list_emit,&s->segment);
        if(!e) { memcpy(s->segment_owner,guid,16);s->segment_open=1; }
        else list_free(&s->segment);
    }
    return e;
}
/* A delta another component's notify object made (its latest state). */
static int foreign_change(struct rb_ndp_capture *s,const struct cap_delta *d)
{ const struct cap_delta *f=list_find(&s->foreign,d);return f && delta_same(f,d); }
/* Below one of the package's own private keys (its device, service,
 * event-log, binding and virtual-slot keys): 1; its driver key, which every
 * component of a class shares in the capture's layout (Control\Class\
 * {class}\0000, round 31): 2; elsewhere: 0. */
static int private_place(const struct rb_ndp_capture *s,const struct cap_delta *d)
{
    const char *rest;
    if(d->root!=NDP_HKLM) return 0;
    if(s->device[0] && below(d->key,s->device,&rest)) return 1;
    if(s->component && below(d->key,s->binding,&rest) && *rest) return 1;
    for(unsigned i=0;s->component && i<NDP_VIRTUAL_SLOTS;i++) if(below(d->key,s->slot_key[i],&rest)) return 1;
    if(below(d->key,s->eventlog,&rest) || below(d->key,s->service,&rest)) return 1;
    return below(d->key,DRIVER_KEY,&rest)?2:0;
}
/* The NetCfg instance GUID of a component package, in COM's binary layout
 * (the helper names the owner by it, ncx_guid). */
static int hexval(char c) { return c>='0' && c<='9'?c-'0':c>='a' && c<='f'?c-'a'+10:c>='A' && c<='F'?c-'A'+10:-1; }
static int guid_binary(const char text[39],uint8_t out[16])
{
    static const unsigned at[16]={1,3,5,7, 10,12, 15,17, 20,22, 25,27,29,31,33,35};
    static const unsigned order[16]={3,2,1,0, 5,4, 7,6, 8,9, 10,11,12,13,14,15};
    if(text[0]!='{' || text[37]!='}') return -EINVAL;
    for(unsigned i=0;i<16;i++) {
        int h=hexval(text[at[i]]),l=hexval(text[at[i]+1]);
        if(h<0 || l<0) return -EINVAL;
        out[order[i]]=(uint8_t)(h<<4|l);
    }
    return 0;
}
int rb_ndp_component_guid(const struct ndp_manifest *m,uint8_t out[16])
{ char text[39];ndp_component_guid(m->package,text);return guid_binary(text,out); }
/* The installed configuration of a component relative to its INF, as the
 * reconfiguration session's view holds it (seed_installed): the INF's
 * values the installed record no longer has deleted, then every private
 * value of the installed record. */
static int seed_record(struct dp_capture_builder *r,const struct ndp_manifest *base,const struct ndp_manifest *installed)
{
    int e=0;
    for(unsigned i=0;!e && i<base->parameter_count;i++) {
        struct ndp_value_view v,w;int kept=0;
        if(!ndp_value_at(base,i,&v)) return -EILSEQ;
        if(v.type==NDP_PRIVATE_KEY) continue;
        for(unsigned k=0;!kept && k<installed->parameter_count;k++) { if(!ndp_value_at(installed,k,&w)) return -EILSEQ;kept=private_same_view(&v,&w); }
        if(!kept) e=dp_capture_add_private(r,NDC_DELETE,v.key,v.name,0,NULL,0);
    }
    for(unsigned i=0;!e && i<installed->parameter_count;i++) {
        struct ndp_value_view v;
        if(!ndp_value_at(installed,i,&v)) return -EILSEQ;
        e=v.type==NDP_PRIVATE_KEY?dp_capture_add_private(r,NDC_KEY,v.key,"",NDP_PRIVATE_KEY,NULL,0):
                                  dp_capture_add_private(r,NDC_SET,v.key,v.name,v.type,v.data,v.bytes);
    }
    return e;
}
int rb_ndp_capture_split(struct rb_broker *b,unsigned slot,const struct ndp_manifest *base,const struct ndp_manifest *companion,
                         const struct ndp_manifest *companion_installed,const struct ndp_capture **main_out,
                         const struct ndp_capture **companion_out)
{
    if(!companion_out || (!main_out && !companion)) return -EINVAL;
    if(main_out) *main_out=NULL;
    *companion_out=NULL;
    if(!b || !base || !owner(b,slot)) return -ENOENT;
    struct rb_ndp_capture *s=b->ndp_capture;
    if(s->state!=CAPTURE_ENDED || !s->record || s->removal || memcmp(s->record->base_seal,base->seal,32)) return -ENOENT;
    /* Without a companion, another component's settings have no record. */
    if(!companion) { if(s->foreign.count) return -EXDEV;*main_out=s->record;return 0; }
    if(!ndp_manifest_valid(companion) || !ndp_root_kind(companion->tail.kind) || companion->origin.version ||
       !strcmp(companion->package,base->package) ||
       (companion_installed && (!ndp_manifest_valid(companion_installed) || strcmp(companion_installed->package,companion->package) ||
                                companion_installed->tail.kind!=companion->tail.kind))) return -EINVAL;
    uint8_t guid[16];int e=rb_ndp_component_guid(companion,guid);
    if(e) return e;
    if(s->foreign.count && memcmp(guid,s->foreign_owner,16)) return -EXDEV;
    struct rb_ndp_capture *c=calloc(1,sizeof(*c));
    if(!c) return -ENOMEM;
    c->base=(struct ndp_manifest *)companion;names(c);
    struct dp_capture_builder mb,cb;memset(&mb,0,sizeof(mb));memset(&cb,0,sizeof(cb));
    struct emitter xm={s,&mb,0},xc={c,&cb,0};
    const int recorded=companion->helper_count!=0;   /* a capture belongs to a package with helpers */
    if(s->installed) e=dp_capture_carry_effects(&mb,s->installed,s->base->inf);
    if(!e && recorded && companion_installed) e=dp_capture_carry_effects(&cb,companion_installed,companion->inf);
    if(!e && recorded && companion_installed) e=seed_record(&cb,companion,companion_installed);
    unsigned to_companion=0;
    for(unsigned i=0;!e && i<s->ended.count;i++) {
        const struct cap_delta *d=&s->ended.v[i];
        const int own=private_place(s,d),foreign=foreign_change(s,d);
        int theirs=foreign?own!=1:!own && private_place(c,d)==1;
        if(theirs && !recorded) { if(foreign) { e=-EXDEV;break; }theirs=0; }
        /* Its service and event-log keys themselves are its installation's
         * (AddService creates them from its record), not a setting. */
        if(theirs && d->op==NDC_KEY && d->root==NDP_HKLM && (nocase(d->key,c->service) || nocase(d->key,c->eventlog))) continue;
        struct wr_ndp_delta w;delta_view(d,&w);
        e=emit(theirs?&xc:&xm,&w);to_companion+=(unsigned)theirs;
    }
    struct ndc_dif dif[NDC_DIF_MAX];memset(dif,0,sizeof(dif));
    for(unsigned i=0;i<s->dif_count;i++) dif[i].code=s->difs[i];
    struct ndp_capture *mr=NULL,*cr=NULL;struct ndp_manifest *check=NULL;char why[160];
    if(!e) e=dp_capture_finish(&mb,s->base->seal,0,dif,s->dif_count,&mr);
    if(!e && recorded) e=dp_capture_finish(&cb,companion->seal,0,NULL,0,&cr);
    if(!e) { e=dp_capture_apply_new(&check,s->base,mr,why);free(check);check=NULL; }
    if(!e && cr) { e=dp_capture_apply_new(&check,companion,cr,why);free(check); }
    dp_capture_builder_free(&mb);dp_capture_builder_free(&cb);free(c);
    if(e) { free(mr);free(cr);return e; }
    /* main_out NULL: only the companion's part is wanted (its installed
     * record now known); the initiator's record already in use stays. */
    if(main_out) {
        if(s->main_record) { memset(s->main_record,0,s->main_record->size);free(s->main_record); }
        s->main_record=mr;*main_out=mr;
    } else { memset(mr,0,mr->size);free(mr); }
    if(s->companion_record) { memset(s->companion_record,0,s->companion_record->size);free(s->companion_record); }
    s->companion_record=cr;
    (void)to_companion;
    *companion_out=cr;return 0;
}
