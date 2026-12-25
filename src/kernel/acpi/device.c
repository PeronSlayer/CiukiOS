/* ACPI ISA devnodes. All AML runs on the ACPI owner worker. ACPI 6.5
 * 6.2.2/6.2.12/6.2.16; Linux v6.12 drivers/pnp/pnpacpi/core.c.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "runtime.h"
#include "acclib.h"
#include "device.h"
#include "../ndis/firmware_resources.h"
#include <ciuki/registry.h>

struct isa_node {
    ACPI_HANDLE handle;
    uint8_t *crs,*prs,*original;
    uint32_t crs_bytes,prs_bytes,original_bytes;
    bool present,enabled,original_enabled,changed,uncertain,configurable;
};
static struct isa_node nodes[FW_MAX];
/* 0 free, 1 queued, 2 executing, 3 complete. Caller owns the slot until
 * consuming the result. No pointer to a caller's stack survives return. */
static unsigned state,request_id;
enum operation { APPLY, RESTORE, REQUERY, EJECT, EJECT_FAILED, RESTORE_INACTIVE };
static enum operation request_operation;
static struct ndis_cm_assignment request_assignment;
static int request_result;
bool ndis_installed_firmware_notify(unsigned,unsigned,unsigned) __attribute__((weak));
unsigned registry_count(void) __attribute__((weak));
static unsigned pending_check;

static int error(ACPI_STATUS s)
{ return !s?0:s==AE_NO_MEMORY?-12:s==AE_NOT_FOUND?-2:s==AE_TIME?-110:s==AE_ACCESS?-13:-5; }
static ACPI_STATUS raw(ACPI_HANDLE h,char *name,uint8_t **data,uint32_t *bytes)
{
    ACPI_BUFFER b={ACPI_ALLOCATE_BUFFER,NULL};
    fw_budget_stage(name,h);ACPI_STATUS s=fw_eval(h,name,NULL,&b);
    ACPI_OBJECT *o=b.Pointer;
    if(!s && (!o || o->Type!=ACPI_TYPE_BUFFER || !o->Buffer.Pointer || !o->Buffer.Length)) s=AE_BAD_DATA;
    if(!s) {
        /* Separate from interpreter-owned allocations: cached facts remain
         * valid while the retained namespace handles are live. */
        *data=fw_os->alloc(o->Buffer.Length);
        if(!*data) s=AE_NO_MEMORY;
        else { *bytes=o->Buffer.Length;memcpy(*data,o->Buffer.Pointer,*bytes); }
    }
    AcpiOsFree(b.Pointer);return s;
}
void fw_isa_reset(void)
{
    for(unsigned i=0;i<FW_MAX;i++) {
        if(nodes[i].crs) fw_os->free(nodes[i].crs);
        if(nodes[i].prs) fw_os->free(nodes[i].prs);
        if(nodes[i].original) fw_os->free(nodes[i].original);
    }
    memset(nodes,0,sizeof(nodes));state=0;pending_check=0;
}
static int collect(struct isa_node *d)
{
    ACPI_HANDLE handle=d->handle;
    uint32_t sta=15;ACPI_STATUS s=fw_has(handle,"_STA")?fw_integer(handle,"_STA",&sta):AE_OK;
    if(s) return error(s);
    if(!(sta&1)) {
        uint32_t f=fw_os->lock();d->present=d->enabled=false;fw_os->unlock(f);
        return 0; /* Retain handle, identity and the restore snapshot. */
    }
    uint8_t *crs=NULL,*prs=NULL,*original=NULL;uint32_t crs_bytes=0,prs_bytes=0;
    bool configurable=fw_has(handle,"_SRS");
    s=raw(handle,"_CRS",&crs,&crs_bytes);
    if(!s && fw_has(handle,"_PRS") && configurable) s=raw(handle,"_PRS",&prs,&prs_bytes);
    if(!s && !d->original) {
        original=fw_os->alloc(crs_bytes);
        if(!original) s=AE_NO_MEMORY;else memcpy(original,crs,crs_bytes);
    }
    if(s) { if(crs) fw_os->free(crs);if(prs) fw_os->free(prs);return error(s); }
    uint32_t f=fw_os->lock();uint8_t *old_crs=d->crs,*old_prs=d->prs;
    d->crs=crs;d->crs_bytes=crs_bytes;d->prs=prs;d->prs_bytes=prs_bytes;
    d->present=true;d->enabled=!!(sta&2);d->configurable=configurable;
    if(original) { d->original=original;d->original_bytes=crs_bytes;d->original_enabled=d->enabled; }
    fw_os->unlock(f);
    if(old_crs) fw_os->free(old_crs);if(old_prs) fw_os->free(old_prs);
    return 0;
}
int fw_isa_collect(void *handle,unsigned id)
{
    if(!id || id>FW_MAX || !fw_has(handle,"_CRS")) return 0;
    struct isa_node *d=&nodes[id-1];d->handle=handle;
    int result=collect(d);
    if(result) d->uncertain=true;
    return result;
}
void fw_isa_withdraw(unsigned id)
{
    if(!id || id>FW_MAX) return;
    uint32_t f=fw_os->lock();nodes[id-1].present=nodes[id-1].enabled=false;fw_os->unlock(f);
}
int firmware_isa_original_resources(unsigned id,struct ndis_cm_assignment *out)
{
    if(!fw_os || !id || id>FW_MAX || !out) return -22;
    uint32_t f=fw_os->lock();const struct isa_node *d=&nodes[id-1];int e=0;
    *out=(struct ndis_cm_assignment){.config=NDIS_CM_NO_CONFIG};
    if(!d->original) e=-2;
    else if(d->original_enabled && !ndis_fw_current(d->original,d->original_bytes,out,NULL)) e=-95;
    fw_os->unlock(f);return e;
}
bool firmware_isa_configurable(unsigned id)
{
    if(!fw_os || !fw_owned || !id || id>FW_MAX) return false;
    uint32_t f=fw_os->lock();
    bool result=nodes[id-1].handle && nodes[id-1].present && nodes[id-1].configurable && !nodes[id-1].uncertain;
    fw_os->unlock(f);return result;
}
int firmware_isa_resources(unsigned id,struct ndis_cm_requirements *q,struct ndis_cm_assignment *boot)
{
    if(!id || id>FW_MAX || !q || !boot) return -22;
    if(!fw_os || !fw_owned) return -95; /* no live namespace to apply an ACPI configuration */
    uint32_t lock=fw_os->lock();
    const struct isa_node *d=&nodes[id-1];int result=0;
    if(!d->handle) { fw_os->unlock(lock);return -2; }
    if(d->uncertain) { fw_os->unlock(lock);return -5; }
    if(!d->present) { fw_os->unlock(lock);return -19; }
    if(!d->crs) { fw_os->unlock(lock);return -2; }
    ndis_cm_requirements_init(q);*boot=(struct ndis_cm_assignment){.config=NDIS_CM_NO_CONFIG};
    if(d->prs && !ndis_fw_requirements(d->prs,d->prs_bytes,q,NULL)) result=-95;
    if(d->enabled && !ndis_fw_current(d->crs,d->crs_bytes,boot,NULL)) result=-95;
    fw_os->unlock(lock);return result;
}
static ACPI_STATUS set(struct isa_node *d,const uint8_t *bytes,uint32_t size)
{
    ACPI_OBJECT arg={.Buffer={.Type=ACPI_TYPE_BUFFER,.Length=size,.Pointer=(uint8_t *)bytes}};
    ACPI_OBJECT_LIST args={1,&arg};fw_budget_stage("_SRS",d->handle);
    return fw_eval(d->handle,"_SRS",&args,NULL);
}
static int apply(struct isa_node *d,const struct ndis_cm_assignment *a)
{
    if(d->uncertain) return -5;
    if(!a && !d->changed) return 0;
    if(!d->handle || !d->original) return -19;
    uint32_t live=15;
    ACPI_STATUS status=fw_has(d->handle,"_STA")?fw_integer(d->handle,"_STA",&live):AE_OK;
    if(status) { d->uncertain=true;return error(status); }
    if(!(live&1)) {
        /* ACPI _STA absent implies no resource decoding. There is no
         * device to program; orderly removal still retains its snapshot. */
        d->present=d->enabled=false;
        if(a) return -19;
        d->changed=false;return 0;
    }
    if(!fw_has(d->handle,"_SRS")) {
        struct ndis_cm_assignment current;
        return a && d->enabled && ndis_fw_current(d->crs,d->crs_bytes,&current,NULL) && ndis_fw_same(a,&current)?0:-95;
    }
    uint32_t bytes=a?d->crs_bytes:d->original_bytes;
    uint8_t *buffer=fw_os->alloc(bytes);if(!buffer) return -12;
    if(a && !ndis_fw_encode(d->crs,bytes,a,buffer,bytes)) { fw_os->free(buffer);return -22; }
    if(!a) memcpy(buffer,d->original,bytes);
    /* Mark before AML: even a failed method may have changed hardware. */
    int scope=fw_device_ports_begin();if(scope) { fw_os->free(buffer);return scope; }
    d->changed=true;
    ACPI_STATUS s=set(d,buffer,bytes);
    if(!s && !a && !d->original_enabled) {
        fw_budget_stage("_DIS",d->handle);s=fw_eval(d->handle,"_DIS",NULL,NULL);
    }
    uint32_t sta=15;
    if(!s && fw_has(d->handle,"_STA")) s=fw_integer(d->handle,"_STA",&sta);
    if(!s && (!(sta&1) || (!!(sta&2)!=(a?true:d->original_enabled)))) s=AE_BAD_DATA;
    uint8_t *readback=NULL;uint32_t readback_bytes=0;
    if(!s && (a || d->original_enabled)) {
        s=raw(d->handle,"_CRS",&readback,&readback_bytes);
        struct ndis_cm_assignment actual,wanted;
        if(!s && (!ndis_fw_current(readback,readback_bytes,&actual,NULL) ||
                  (!a && !ndis_fw_current(d->original,d->original_bytes,&wanted,NULL)) ||
                  !ndis_fw_same(a?a:&wanted,&actual))) s=AE_BAD_DATA;
    }
    if(readback) fw_os->free(readback);
    fw_device_ports_end(!s);
    fw_os->free(buffer);
    if(s) { d->uncertain=true;return error(s); }
    d->changed=a!=NULL;
    int result=collect(d);if(result) d->uncertain=true;return result;
}
static ACPI_STATUS argument(ACPI_HANDLE h,char *name,unsigned value)
{
    ACPI_OBJECT arg={.Integer={.Type=ACPI_TYPE_INTEGER,.Value=value}};
    ACPI_OBJECT_LIST args={1,&arg};return fw_eval(h,name,&args,NULL);
}
static int restore_inactive(struct isa_node *d)
{
    if(d->uncertain) return -5;
    if(!d->handle) return -19;
    uint32_t sta=15;ACPI_STATUS s=fw_has(d->handle,"_STA")?fw_integer(d->handle,"_STA",&sta):AE_OK;
    if(s) { d->uncertain=true;return error(s); }
    if(!(sta&1)) { d->present=d->enabled=false;d->changed=false;return 0; }
    if(!(sta&2) && !d->changed) return collect(d);
    /* Check before restoring: _SRS can re-enable an originally active
     * card. Without _DIS we cannot release its decoding resources. */
    if(!fw_has(d->handle,"_DIS") || !fw_has(d->handle,"_STA")) return -95;
    int result=apply(d,NULL);if(result) return result;
    result=fw_device_ports_begin();if(result) return result;
    if(fw_has(d->handle,"_PS3")) s=fw_eval(d->handle,"_PS3",NULL,NULL);
    if(!s) s=fw_eval(d->handle,"_DIS",NULL,NULL);
    if(!s) s=fw_integer(d->handle,"_STA",&sta);
    if(!s && (sta&2)) s=AE_BAD_DATA;
    fw_device_ports_end(!s);
    if(s) { d->uncertain=true;return error(s); }
    d->changed=false;return collect(d);
}
static int ost(ACPI_HANDLE h,unsigned result)
{
    if(!fw_has(h,"_OST")) return 0;
    ACPI_OBJECT args[3]={{.Integer={.Type=ACPI_TYPE_INTEGER,.Value=3}},
        {.Integer={.Type=ACPI_TYPE_INTEGER,.Value=result}},
        {.Buffer={.Type=ACPI_TYPE_BUFFER,.Length=0,.Pointer=NULL}}};
    ACPI_OBJECT_LIST list={3,args};return error(fw_eval(h,"_OST",&list,NULL));
}
bool firmware_isa_eject_supported(unsigned source)
{
    if(!fw_os || !fw_owned || !fw_isa_inventory_ejectable(source)) return false;
    uint32_t f=fw_os->lock();bool supported=true;
    for(unsigned i=0;i<FW_MAX && supported;i++) {
        /* firmware_isa_affected uses the same IRQ lock; do not nest it. */
        fw_os->unlock(f);bool matches=firmware_isa_affected(i+1,source);f=fw_os->lock();
        if(!matches) continue;
        const struct isa_node *d=&nodes[i];if(d->uncertain) { supported=false;break; }
        for(unsigned pass=0;pass<2 && supported;pass++) {
            const uint8_t *p=pass?d->original:d->crs;unsigned bytes=pass?d->original_bytes:d->crs_bytes;
            bool enabled=pass?d->original_enabled:d->present && d->enabled;
            if(!p || !enabled) continue;
            struct ndis_cm_assignment a;
            if(!ndis_fw_current(p,bytes,&a,NULL)) { supported=false;break; }
            if(fw_isa_owner_busy(&a)) supported=false;
        }
    }
    fw_os->unlock(f);return supported;
}
bool fw_isa_owner_busy(const struct ndis_cm_assignment *a)
{
    if(!a || a->count>NDIS_CM_ASSIGNED || !registry_count) return true;
    for(unsigned k=0;k<a->count;k++) {
        const struct ndis_cm_item *x=&a->item[k];
        if(!x->length || x->start>UINT32_MAX-x->length) return true;
        enum res_type type=x->type==NDIS_CM_IO && !(x->flags&NDIS_CM_IO_MEMORY)?RES_PORT:
            x->type==NDIS_CM_IRQ?RES_IRQ:x->type==NDIS_CM_DMA?RES_DMA:RES_MMIO;
        for(unsigned i=0;i<registry_count();i++) {
            const struct resource *r=registry_get(i);
            if(!r || r->type!=type || r->state==RS_FIRMWARE || r->state==RS_DISCOVERED || r->state==RS_RELEASED) continue;
            if(x->start<r->end && r->start<x->start+x->length) return true;
        }
    }
    return false;
}
static int eject(unsigned id)
{
    ACPI_HANDLE h=fw_isa_inventory_handle(id);if(!h) return -19;
    if(!firmware_isa_eject_supported(id)) { ost(h,0x83);return -95; }
    if(!fw_has(h,"_EJ0") || !fw_has(h,"_STA")) { ost(h,0x80);return -95; }
    ACPI_STATUS s=fw_has(h,"_LCK")?argument(h,"_LCK",0):AE_OK;
    /* ACPI _DCK(0) isolates the dock connector before _EJ0. Its return
     * value is ignored for undock, as specified by ACPI 6.5 6.5.2. */
    if(!s && fw_has(h,"_DCK")) s=argument(h,"_DCK",0);
    if(!s) s=argument(h,"_EJ0",1);
    uint32_t sta=15;
    if(!s) s=fw_integer(h,"_STA",&sta);
    if(!s && (sta&1)) s=AE_BAD_DATA; /* 6.3.3: method return alone is not ejection proof. */
    int result=error(s);
    if(!result) result=fw_isa_inventory_requery(FIRMWARE_ISA_ALL);
    int reported=ost(h,result?1:0);if(!result) result=reported;
    if(result && id && id<=FW_MAX) nodes[id-1].uncertain=true;
    return result;
}
bool fw_isa_notify(void *handle,unsigned value)
{
    if(value!=0 && value!=1 && value!=3 && value!=4) return false;
    unsigned id=fw_isa_inventory_id(handle);
    if(value==3) fw_isa_inventory_dependencies(); /* _EDL is evaluated just before removal. */
    if(value==3 && !id) { ost(handle,1);return true; }
    if(value==0) id=FIRMWARE_ISA_ALL;
    if(!id) id=FIRMWARE_ISA_ALL;
    bool queued=ndis_installed_firmware_notify && ndis_installed_firmware_notify(NDIS_ISA_ACPI,id,value==3?FIRMWARE_ISA_EJECT:FIRMWARE_ISA_CHECK);
    if(!queued) {
        if(value==3) ost(handle,1);
        else pending_check=FIRMWARE_ISA_ALL; /* Retry a coalesced rewalk, never lose an eject. */
    }
    return true;
}
void fw_isa_poll(void)
{
    if(pending_check && ndis_installed_firmware_notify &&
       ndis_installed_firmware_notify(NDIS_ISA_ACPI,pending_check,FIRMWARE_ISA_CHECK)) pending_check=0;
    uint32_t flags=fw_os->lock();
    if(state!=1) { fw_os->unlock(flags);return; }
    state=2;fw_os->unlock(flags);
    int result=-95;
    if(fw_owned) {
        if(request_operation==REQUERY) result=fw_isa_inventory_requery(request_id);
        else if(request_operation==EJECT) result=eject(request_id);
        else if(request_operation==EJECT_FAILED) {
            ACPI_HANDLE h=fw_isa_inventory_handle(request_id);result=h?ost(h,1):-19;
        }
        else if(request_operation==RESTORE_INACTIVE) result=restore_inactive(&nodes[request_id-1]);
        else result=apply(&nodes[request_id-1],request_operation==RESTORE?NULL:&request_assignment);
    }
    flags=fw_os->lock();request_result=result;state=3;fw_os->unlock(flags);
}
void fw_isa_stop(void)
{
    uint32_t flags=fw_os->lock();
    if(state==1) { request_result=-95;state=3; }
    fw_os->unlock(flags);
    /* Namespace shutdown withdraws the handles; never leave a stale handle
     * callable after AcpiTerminate. A dirty device cannot be restored here. */
    for(unsigned i=0;i<FW_MAX;i++) {
        flags=fw_os->lock();
        if(nodes[i].crs) fw_os->free(nodes[i].crs);
        if(nodes[i].prs) fw_os->free(nodes[i].prs);
        if(nodes[i].original) fw_os->free(nodes[i].original);
        memset(&nodes[i],0,sizeof(nodes[i]));
        fw_os->unlock(flags);
    }
}
static int request(unsigned id,enum operation operation,const struct ndis_cm_assignment *a)
{
    if(!fw_os || ((!id || id>FW_MAX) && !(id==FIRMWARE_ISA_ALL && operation==REQUERY)) ||
       (a && a->count>NDIS_CM_ASSIGNED)) return -22;
    uint32_t flags=fw_os->lock();
    if(!fw_owned || (operation<REQUERY && !nodes[id-1].handle)) { fw_os->unlock(flags);return -95; }
    if(state) { fw_os->unlock(flags);return -16; }
    request_id=id;request_operation=operation;if(a) request_assignment=*a;
    state=1;fw_os->unlock(flags);
    for(;;) {
        fw_os->pause(1);
        flags=fw_os->lock();
        if(state==3) { int result=request_result;state=0;fw_os->unlock(flags);return result; }
        fw_os->unlock(flags);
    }
}
int firmware_isa_apply(unsigned id,const struct ndis_cm_assignment *a)
{ return request(id,a?APPLY:RESTORE,a); }
int firmware_isa_requery(unsigned id) { return request(id,REQUERY,NULL); }
int firmware_isa_eject(unsigned id) { return request(id,EJECT,NULL); }
int firmware_isa_eject_failed(unsigned id) { return request(id,EJECT_FAILED,NULL); }
int firmware_isa_restore_inactive(unsigned id) { return request(id,RESTORE_INACTIVE,NULL); }
