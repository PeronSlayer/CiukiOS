/* ACPI ISA devnodes. All AML runs on the ACPI owner worker. ACPI 6.5
 * 6.2.2/6.2.12/6.2.16; Linux v6.12 drivers/pnp/pnpacpi/core.c.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "runtime.h"
#include "acclib.h"
#include "device.h"
#include "../ndis/firmware_resources.h"

struct isa_node {
    ACPI_HANDLE handle;
    uint8_t *crs,*prs;
    uint32_t crs_bytes,prs_bytes;
    bool enabled,changed,uncertain;
};
static struct isa_node nodes[FW_MAX];
/* 0 free, 1 queued, 2 executing, 3 complete. Caller owns the slot until
 * consuming the result. No pointer to a caller's stack survives return. */
static unsigned state,request_id;
static bool restore;
static struct ndis_cm_assignment request_assignment;
static int request_result;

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
    }
    memset(nodes,0,sizeof(nodes));state=0;
}
int fw_isa_collect(void *handle,unsigned id)
{
    if(!id || id>FW_MAX || !fw_has(handle,"_CRS")) return 0;
    uint32_t sta=15;ACPI_STATUS s=fw_has(handle,"_STA")?fw_integer(handle,"_STA",&sta):AE_OK;
    if(s || !(sta&1)) return error(s);
    struct isa_node *d=&nodes[id-1];d->handle=handle;d->enabled=!!(sta&2);
    s=raw(handle,"_CRS",&d->crs,&d->crs_bytes);
    if(s) { d->handle=NULL;return error(s); }
    if(fw_has(handle,"_PRS") && fw_has(handle,"_SRS"))
        s=raw(handle,"_PRS",&d->prs,&d->prs_bytes);
    return error(s);
}
int firmware_isa_resources(unsigned id,struct ndis_cm_requirements *q,struct ndis_cm_assignment *boot)
{
    if(!id || id>FW_MAX || !q || !boot) return -22;
    if(!fw_os || !fw_owned) return -95; /* no live namespace to apply an ACPI configuration */
    uint32_t lock=fw_os->lock();
    const struct isa_node *d=&nodes[id-1];int result=0;
    if(!d->handle || !d->crs) { fw_os->unlock(lock);return -2; }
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
    if(!fw_has(d->handle,"_SRS")) {
        struct ndis_cm_assignment current;
        return a && d->enabled && ndis_fw_current(d->crs,d->crs_bytes,&current,NULL) && ndis_fw_same(a,&current)?0:-95;
    }
    uint8_t *buffer=fw_os->alloc(d->crs_bytes);if(!buffer) return -12;
    if(a && !ndis_fw_encode(d->crs,d->crs_bytes,a,buffer,d->crs_bytes)) { fw_os->free(buffer);return -22; }
    if(!a) memcpy(buffer,d->crs,d->crs_bytes);
    /* Mark before AML: even a failed method may have changed hardware. */
    int scope=fw_device_ports_begin();if(scope) { fw_os->free(buffer);return scope; }
    d->changed=true;
    ACPI_STATUS s=set(d,buffer,d->crs_bytes);
    if(!s && !a && !d->enabled) {
        fw_budget_stage("_DIS",d->handle);s=fw_eval(d->handle,"_DIS",NULL,NULL);
    }
    uint32_t sta=15;
    if(!s && fw_has(d->handle,"_STA")) s=fw_integer(d->handle,"_STA",&sta);
    if(!s && (!(sta&1) || (!!(sta&2)!=(a?true:d->enabled)))) s=AE_BAD_DATA;
    uint8_t *readback=NULL;uint32_t readback_bytes=0;
    if(!s && (a || d->enabled)) {
        s=raw(d->handle,"_CRS",&readback,&readback_bytes);
        struct ndis_cm_assignment actual,wanted;
        if(!s && (!ndis_fw_current(readback,readback_bytes,&actual,NULL) ||
                  (!a && !ndis_fw_current(d->crs,d->crs_bytes,&wanted,NULL)) ||
                  !ndis_fw_same(a?a:&wanted,&actual))) s=AE_BAD_DATA;
    }
    if(readback) fw_os->free(readback);
    fw_device_ports_end(!s);
    fw_os->free(buffer);
    if(s) { d->uncertain=true;return error(s); }
    d->changed=a!=NULL;return 0;
}
void fw_isa_poll(void)
{
    uint32_t flags=fw_os->lock();
    if(state!=1) { fw_os->unlock(flags);return; }
    state=2;fw_os->unlock(flags);
    int result=fw_owned?apply(&nodes[request_id-1],restore?NULL:&request_assignment):-95;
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
        memset(&nodes[i],0,sizeof(nodes[i]));
        fw_os->unlock(flags);
    }
}
int firmware_isa_apply(unsigned id,const struct ndis_cm_assignment *a)
{
    if(!fw_os || !id || id>FW_MAX || (a && a->count>NDIS_CM_ASSIGNED)) return -22;
    uint32_t flags=fw_os->lock();
    if(!fw_owned || !nodes[id-1].handle) { fw_os->unlock(flags);return -95; }
    if(state) { fw_os->unlock(flags);return -16; }
    request_id=id;restore=a==NULL;if(a) request_assignment=*a;
    state=1;fw_os->unlock(flags);
    for(;;) {
        fw_os->pause(1);
        flags=fw_os->lock();
        if(state==3) { int result=request_result;state=0;fw_os->unlock(flags);return result; }
        fw_os->unlock(flags);
    }
}
