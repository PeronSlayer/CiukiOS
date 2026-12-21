/* Cached namespace/PnP facts; no activation or I/O in the page ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "runtime.h"
#include "accommon.h"
#include "acinterp.h"
#include "device.h"
#include "pnpbios.h"
#include <ciuki/edid.h>
extern int display_monitor_acpi(const uint8_t *,unsigned,unsigned) __attribute__((weak));
extern int display_monitor_acpi_panel(const uint8_t *,unsigned) __attribute__((weak));
static unsigned ddc_devices;
static bool ddc_complete, panel_copied;
/* ACPI Appendix B: _DDC is a buffer-returning output-device method. Never
 * turn on an output or change _DOS/_DSS just to obtain its description.
 * The monitor description comes from the first active output. The LCD copy
 * that Linux v3.3 acpi_video_get_edid(ACPI_VIDEO_DISPLAY_LCD) returns to
 * nouveau_acpi_edid comes from the first LCD-flagged output with _DDC,
 * active or not (drivers/acpi/video.c:1288-1336 checks no _DCS); it never
 * changes the description. Panel: _ADR 0110h or display type 4. */
static void monitor_ddc(ACPI_HANDLE h)
{
    if (!display_monitor_acpi || ddc_devices>=4 || (ddc_complete && (panel_copied || !display_monitor_acpi_panel)) ||
        !fw_has(h,"_DDC")) return;
    uint32_t adr=0,state=0;
    bool lcd=!fw_integer(h,"_ADR",&adr) && (adr==0x110 || ((adr&0x80000000u) && ((adr>>8)&15)==4));
    bool copy=lcd && !panel_copied && display_monitor_acpi_panel;
    if (ddc_complete && !copy) return;
    bool active=!fw_has(h,"_DCS") || (!fw_integer(h,"_DCS",&state) && (state&2));
    bool describe=!ddc_complete && active;
    if (!describe && !copy) return;
    uint32_t panel=lcd ? CIUKI_MONITOR_PANEL|((state&2) ? CIUKI_MONITOR_PANEL_ACTIVE : 0) : 0;
    ddc_devices++;
    unsigned blocks=1;
    for (unsigned pass=0;pass<2;pass++) {
        ACPI_OBJECT arg={.Integer={.Type=ACPI_TYPE_INTEGER,.Value=blocks}};
        ACPI_OBJECT_LIST args={1,&arg};
        ACPI_BUFFER buffer={ACPI_ALLOCATE_BUFFER,NULL};
        fw_budget_stage("_DDC",h);
        ACPI_STATUS s=fw_eval(h,"_DDC",&args,&buffer);
        ACPI_OBJECT *o=buffer.Pointer;
        if (s || !o || o->Type!=ACPI_TYPE_BUFFER || o->Buffer.Length<blocks*128 ||
            !o->Buffer.Pointer || !ciuki_edid_valid(o->Buffer.Pointer)) {
            AcpiOsFree(buffer.Pointer);break;
        }
        /* The LCD copy keeps the base block: nouveau_acpi_edid kmemdups
         * EDID_LENGTH bytes. */
        if (copy && !panel_copied && display_monitor_acpi_panel(o->Buffer.Pointer,128)>=0) panel_copied=true;
        if (!describe) { AcpiOsFree(buffer.Pointer);break; }
        unsigned want=o->Buffer.Pointer[126]+1u;
        if (want>4) want=4;
        /* Keep a valid base even when the larger request is unsupported. */
        if (!pass && want>1) {
            (void)display_monitor_acpi(o->Buffer.Pointer,128,panel);
            blocks=want;AcpiOsFree(buffer.Pointer);continue;
        }
        int accepted=display_monitor_acpi(o->Buffer.Pointer,blocks*128,panel);
        AcpiOsFree(buffer.Pointer);
        if (accepted>=0) ddc_complete=true;
        break;
    }
}

/* fx-bootmap: the inventory records (about 36 KB) are a NORMAL page run taken
 * by the first record of the firmware walk (a task) and kept for the boot;
 * never image storage in the 16 MiB boot map. No run: the walk is marked
 * truncated, as when FW_MAX is reached. */
static struct ciuki_firmware_record *records;
static ACPI_HANDLE handles[FW_MAX];
static uint32_t count, flags = CIUKI_FIRMWARE_PENDING, status, generation = 1, high_water;
static bool complete;
static uint64_t eject_dependents[FW_MAX];
static bool eject_bad[FW_MAX];
static bool eject_unhandled[FW_MAX];
unsigned fw_isa_inventory_id(void *handle)
{
    for(unsigned i=0;i<count;i++) if(handles[i]==handle) return records[i].id;
    return 0;
}
void *fw_isa_inventory_handle(unsigned id)
{ return id && id<=count?handles[id-1]:NULL; }
static uint64_t affected(unsigned source)
{
    if(source==FIRMWARE_ISA_ALL) return UINT64_MAX;
    if(!source || source>count) return 0;
    uint64_t result=UINT64_C(1)<<(source-1),previous;
    do {
        previous=result;
        for(unsigned i=0;i<count;i++) {
            if(records[i].parent && (result&(UINT64_C(1)<<(records[i].parent-1)))) result|=UINT64_C(1)<<i;
            if(result&(UINT64_C(1)<<i)) result|=eject_dependents[i];
        }
    } while(previous!=result);
    return result;
}
bool firmware_isa_affected(unsigned candidate,unsigned source)
{
    if(!fw_os || !candidate || candidate>FW_MAX) return false;
    uint32_t f=fw_os->lock();bool result=!!(affected(source)&(UINT64_C(1)<<(candidate-1)));fw_os->unlock(f);
    return result;
}
bool fw_isa_inventory_ejectable(unsigned id)
{
    if(!id || id>count) return false;
    /* A malformed _EJD cannot safely be associated with an eject target. */
    for(unsigned i=0;i<count;i++) if(eject_bad[i]) return false;
    uint64_t set=affected(id);
    for(unsigned i=0;i<count;i++) if((set&(UINT64_C(1)<<i)) && eject_unhandled[i]) return false;
    return true;
}
void fw_isa_inventory_dependencies(void)
{
    uint64_t dependents[FW_MAX]={0};bool bad[FW_MAX]={0};
    for(unsigned i=0;i<count;i++) {
        ACPI_HANDLE h=handles[i];if(!h) continue;
        if(fw_has(h,"_EJD")) {
            ACPI_BUFFER b={ACPI_ALLOCATE_BUFFER,NULL};ACPI_STATUS s=fw_eval(h,"_EJD",NULL,&b);ACPI_OBJECT *o=b.Pointer;
            ACPI_HANDLE target=NULL;unsigned id=0;
            if(!s && o && o->Type==ACPI_TYPE_STRING && o->String.Pointer &&
               !AcpiGetHandle(h,o->String.Pointer,&target)) id=fw_isa_inventory_id(target);
            if(!id) bad[i]=true;else dependents[id-1]|=UINT64_C(1)<<i;
            AcpiOsFree(b.Pointer);
        }
        if(fw_has(h,"_EDL")) {
            ACPI_BUFFER b={ACPI_ALLOCATE_BUFFER,NULL};ACPI_STATUS s=fw_eval(h,"_EDL",NULL,&b);ACPI_OBJECT *o=b.Pointer;
            if(s || !o || o->Type!=ACPI_TYPE_PACKAGE) bad[i]=true;
            else for(unsigned j=0;j<o->Package.Count;j++) {
                ACPI_OBJECT *r=&o->Package.Elements[j];unsigned id=r->Type==ACPI_TYPE_LOCAL_REFERENCE?fw_isa_inventory_id(r->Reference.Handle):0;
                if(!id) bad[i]=true;else dependents[i]|=UINT64_C(1)<<(id-1);
            }
            AcpiOsFree(b.Pointer);
        }
    }
    uint32_t f=fw_os->lock();memcpy(eject_dependents,dependents,sizeof(dependents));memcpy(eject_bad,bad,sizeof(bad));fw_os->unlock(f);
}
static void text(char *dst, size_t size, const char *src, struct ciuki_firmware_record *r)
{
    size_t n = strlen(src);
    if (n >= size) { n = size - 1; r->flags |= CIUKI_FIRMWARE_TRUNCATED; flags |= CIUKI_FIRMWARE_TRUNCATED; }
    memcpy(dst, src, n); dst[n] = 0;
}
static struct ciuki_firmware_record *append(void)
{
    if (count == FW_MAX) { flags |= CIUKI_FIRMWARE_TRUNCATED; return NULL; }
    if (!records && !(records = fw_inventory_storage(FW_MAX * sizeof(*records)))) { flags |= CIUKI_FIRMWARE_TRUNCATED; return NULL; }
    struct ciuki_firmware_record *r = &records[count++];
    memset(r, 0, sizeof(*r)); r->id = count;
    r->state = CIUKI_FIRMWARE_DISCOVERED; return r;
}
static void unavailable(struct ciuki_firmware_record *r, ACPI_STATUS s)
{
    if (!s || s == AE_NOT_FOUND) return;
    flags |= CIUKI_FIRMWARE_INCOMPLETE;
    r->flags |= CIUKI_FIRMWARE_INCOMPLETE;
    r->state = CIUKI_FIRMWARE_UNSUPPORTED;
    text(r->reason, sizeof(r->reason), s == AE_ACCESS ? "Firmware method requires an owned region or EC service." :
         s == AE_TIME ? "Firmware evaluation budget expired." : s == AE_NO_MEMORY ?
         "Firmware inventory allocation failed." : "Firmware object or resource is invalid or unsupported.", r);
}
static ACPI_STATUS evaluate(ACPI_HANDLE handle, char *name, ACPI_BUFFER *out)
{
    fw_budget_stage(name, handle);
    fw_budget_begin(100000, 250);
    ACPI_STATUS s = AcpiEvaluateObject(handle, name, NULL, out);
    if (fw_error()) s = fw_error();
    fw_budget_end(); return s;
}
static void identifier(ACPI_OBJECT *o, char *out, size_t size, struct ciuki_firmware_record *r)
{
    if (o->Type == ACPI_TYPE_STRING && o->String.Pointer && o->String.Length) {
        /* ACPICA strings terminate, but reject embedded NUL/control bytes. */
        size_t length = o->String.Length;
        if (length >= size) { length = size - 1; r->flags |= CIUKI_FIRMWARE_TRUNCATED; flags |= CIUKI_FIRMWARE_TRUNCATED; }
        for (unsigned i = 0; i < length; i++) if ((unsigned char)o->String.Pointer[i] < 32 ||
            (unsigned char)o->String.Pointer[i] > 126) { unavailable(r, AE_BAD_DATA); return; }
        memcpy(out, o->String.Pointer, length); out[length] = 0;
    } else if (o->Type == ACPI_TYPE_INTEGER && o->Integer.Value <= UINT32_MAX) {
        char id[8]; AcpiExEisaIdToString(id, (UINT32)o->Integer.Value); text(out, size, id, r);
    } else unavailable(r, AE_TYPE);
}
static bool has(ACPI_HANDLE h, char *name)
{ ACPI_HANDLE child; return ACPI_SUCCESS(AcpiGetHandle(h, name, &child)); }
static void withdraw_descendants(unsigned id)
{
    uint64_t set=affected(id);
    for(unsigned i=0;i<count;i++) if(i+1!=id && (set&(UINT64_C(1)<<i))) {
        fw_isa_withdraw(i+1);records[i].state=CIUKI_FIRMWARE_UNSUPPORTED;records[i].resource_count=0;
        text(records[i].reason,sizeof(records[i].reason),"Parent device absent; retained identity has no active resources.",&records[i]);
    }
}
static bool matches(const struct ciuki_firmware_record *r, const char *id)
{
    if (!strcmp(r->hid,id)) return true;
    for (unsigned i = 0; i < r->cid_count; i++) if (!strcmp(r->cid[i],id)) return true;
    return false;
}
static void ids(ACPI_HANDLE h, struct ciuki_firmware_record *r)
{
    ACPI_BUFFER out = {ACPI_ALLOCATE_BUFFER, NULL};
    ACPI_STATUS s = evaluate(h, "_HID", &out);
    if (!s && out.Pointer) identifier(out.Pointer, r->hid, sizeof(r->hid), r);
    unavailable(r, s); AcpiOsFree(out.Pointer);
    out = (ACPI_BUFFER){ACPI_ALLOCATE_BUFFER, NULL}; s = evaluate(h, "_CID", &out);
    if (!s && out.Pointer) {
        ACPI_OBJECT *o = out.Pointer;
        unsigned n = o->Type == ACPI_TYPE_PACKAGE ? o->Package.Count : 1;
        if (n > 4) { r->flags |= CIUKI_FIRMWARE_TRUNCATED; flags |= CIUKI_FIRMWARE_TRUNCATED; n = 4; }
        for (unsigned i = 0; i < n; i++) {
            ACPI_OBJECT *id = o->Type == ACPI_TYPE_PACKAGE ? &o->Package.Elements[i] : o;
            identifier(id, r->cid[r->cid_count], sizeof(r->cid[0]), r);
            if (r->cid[r->cid_count][0]) r->cid_count++;
        }
    }
    unavailable(r, s); AcpiOsFree(out.Pointer);
}
static void extent(struct ciuki_firmware_record *r, unsigned type, uint64_t a, uint64_t n)
{
    if (!n || a > UINT64_MAX - n || (type == 0 && (a > 65535 || n > 65536 - a)) ||
        (type == 1 && (a > UINT32_MAX || n != 1)) || (type == 2 && (a > 7 || n != 1))) {
        unavailable(r, AE_BAD_ADDRESS); return;
    }
    if (r->resource_count == 8) { r->flags |= CIUKI_FIRMWARE_TRUNCATED; flags |= CIUKI_FIRMWARE_TRUNCATED; return; }
    r->resources[r->resource_count++] = (struct ciuki_firmware_resource){type, 0, a, a + n};
    if (type == 1 && r->state == CIUKI_FIRMWARE_DISCOVERED) r->state = CIUKI_FIRMWARE_ROUTING_UNQUALIFIED;
    if (a + n > UINT32_MAX && type == 3) unavailable(r, AE_BAD_ADDRESS); /* retain 64-bit fact */
}
static ACPI_STATUS resource(ACPI_RESOURCE *res, void *ctx)
{
    if (AcpiCiukiBudgetStep()) return fw_error();
    struct ciuki_firmware_record *r = ctx;
    switch (res->Type) {
    case ACPI_RESOURCE_TYPE_IO:
        if (res->Data.Io.Minimum!=res->Data.Io.Maximum) unavailable(r,AE_BAD_DATA);
        else extent(r, 0, res->Data.Io.Minimum, res->Data.Io.AddressLength);
        break;
    case ACPI_RESOURCE_TYPE_FIXED_IO: extent(r, 0, res->Data.FixedIo.Address, res->Data.FixedIo.AddressLength); break;
    case ACPI_RESOURCE_TYPE_IRQ:
        for (unsigned i = 0; i < res->Data.Irq.InterruptCount; i++) {
            unsigned before=r->resource_count; extent(r, 1, res->Data.Irq.Interrupts[i], 1);
            if (r->resource_count>before) r->resources[before].flags=
                (res->Data.Irq.Triggering==ACPI_EDGE_SENSITIVE ? 1u : 0u) |
                (res->Data.Irq.Shareable==ACPI_EXCLUSIVE ? 2u : 0u) |
                (res->Data.Irq.Polarity==ACPI_ACTIVE_HIGH ? 4u : 0u);
        }
        break;
    case ACPI_RESOURCE_TYPE_EXTENDED_IRQ:
        for (unsigned i = 0; i < res->Data.ExtendedIrq.InterruptCount; i++) {
            unsigned before=r->resource_count; extent(r, 1, res->Data.ExtendedIrq.Interrupts[i], 1);
            if (r->resource_count>before) r->resources[before].flags=
                (res->Data.ExtendedIrq.Triggering==ACPI_EDGE_SENSITIVE ? 1u : 0u) |
                (res->Data.ExtendedIrq.Shareable==ACPI_EXCLUSIVE ? 2u : 0u) |
                (res->Data.ExtendedIrq.Polarity==ACPI_ACTIVE_HIGH ? 4u : 0u);
        }
        break;
    case ACPI_RESOURCE_TYPE_DMA:
        for (unsigned i = 0; i < res->Data.Dma.ChannelCount; i++) extent(r, 2, res->Data.Dma.Channels[i], 1);
        break;
    case ACPI_RESOURCE_TYPE_MEMORY24: extent(r, 3, (uint64_t)res->Data.Memory24.Minimum << 8, (uint64_t)res->Data.Memory24.AddressLength << 8); break;
    case ACPI_RESOURCE_TYPE_MEMORY32: extent(r, 3, res->Data.Memory32.Minimum, res->Data.Memory32.AddressLength); break;
    case ACPI_RESOURCE_TYPE_FIXED_MEMORY32: extent(r, 3, res->Data.FixedMemory32.Address, res->Data.FixedMemory32.AddressLength); break;
    case ACPI_RESOURCE_TYPE_ADDRESS16:
    case ACPI_RESOURCE_TYPE_ADDRESS32:
    case ACPI_RESOURCE_TYPE_ADDRESS64: {
        ACPI_RESOURCE_ADDRESS64 a;
        ACPI_STATUS s = AcpiResourceToAddress64(res, &a);
        if (s || a.ResourceType > ACPI_IO_RANGE || a.Address.TranslationOffset ||
            !a.MinAddressFixed || !a.MaxAddressFixed || a.Address.Minimum > a.Address.Maximum) unavailable(r, AE_SUPPORT);
        else if (a.Address.AddressLength) {
            if (a.Address.AddressLength - 1 > a.Address.Maximum - a.Address.Minimum) unavailable(r, AE_BAD_ADDRESS);
            else extent(r, a.ResourceType == ACPI_IO_RANGE ? 0 : 3, a.Address.Minimum, a.Address.AddressLength);
        }
        break;
    }
    case ACPI_RESOURCE_TYPE_END_TAG: break;
    default: unavailable(r, AE_SUPPORT); break;
    }
    return AE_OK;
}
static ACPI_STATUS device(ACPI_HANDLE handle, UINT32 level, void *ctx, void **ret)
{
    (void)ctx; (void)ret;
    if (level == 64) {
        ACPI_HANDLE child;
        if (!AcpiGetNextObject(ACPI_TYPE_ANY, handle, NULL, &child)) flags |= CIUKI_FIRMWARE_TRUNCATED;
    }
    fw_budget_stage("walk", NULL); /* fx-3: a walk failure names the walk, not the last method */
    ACPI_OBJECT_TYPE type; if (AcpiGetType(handle, &type)) return AE_OK;
    if (type != ACPI_TYPE_DEVICE && type != ACPI_TYPE_PROCESSOR && type != ACPI_TYPE_THERMAL && type != ACPI_TYPE_POWER) return AE_OK;
    fw_budget_stage("walk", handle);
    unsigned existing=fw_isa_inventory_id(handle);
    struct ciuki_firmware_record *r=existing?&records[existing-1]:append();if(!r) return AE_CTRL_TERMINATE;
    struct ciuki_firmware_record previous;if(existing) previous=*r;
    if(existing) { memset(r,0,sizeof(*r));r->id=existing;r->state=CIUKI_FIRMWARE_DISCOVERED; }
    handles[r->id-1] = handle; r->origin = CIUKI_FIRMWARE_ACPI;
    ACPI_BUFFER path = {ACPI_ALLOCATE_BUFFER, NULL};
    if (!AcpiGetName(handle, ACPI_FULL_PATHNAME, &path) && path.Pointer) text(r->path, sizeof(r->path), path.Pointer, r);
    else unavailable(r, AE_NO_MEMORY);
    AcpiOsFree(path.Pointer);
    ACPI_HANDLE parent = handle;
    while (!AcpiGetParent(parent, &parent)) {
        for (unsigned i = 0; i < count; i++) if (handles[i] == parent) { r->parent = records[i].id; break; }
        if (r->parent) break;
    }
    text(r->reason, sizeof(r->reason), "Firmware description only; device and power ownership unchanged.", r);
    uint32_t identity_sta=15;
    bool absent=existing && has(handle,"_STA") && !fw_integer(handle,"_STA",&identity_sta) && !(identity_sta&1u);
    if(!absent) ids(handle, r);
    if(existing && (absent || (!r->hid[0] && r->state==CIUKI_FIRMWARE_UNSUPPORTED))) {
        memcpy(r->hid,previous.hid,sizeof(r->hid));memcpy(r->cid,previous.cid,sizeof(r->cid));r->cid_count=previous.cid_count;
    }
    /* A bus-enumerated child without an ACPI resource description needs
     * that bus's driver-removal path. Never eject a live PCI/native owner
     * merely because it was not an ISA candidate. */
    eject_unhandled[r->id-1]=has(handle,"_ADR") && !has(handle,"_CRS");
    if(eject_unhandled[r->id-1] && has(handle,"_STA")) {
        uint32_t sta=15;if(!fw_integer(handle,"_STA",&sta) && !(sta&1)) eject_unhandled[r->id-1]=false;
    }
    /* Keep a hotplug slot's handle even while _STA says absent. The first
     * successful resource collection remains the immutable restore state. */
    if(r->hid[0]) {
        int cached=fw_isa_collect(handle,r->id);
        if(cached) unavailable(r,cached==-12?AE_NO_MEMORY:AE_BAD_DATA);
    }
    fw_nodes_add(r->id - 1, handle, type, r); /* fx-intelops round 2: the display modules' device nodes */
    bool serial=matches(r,"PNP0500") || matches(r,"PNP0501");
    if (serial) {
        ACPI_BUFFER sta={ACPI_ALLOCATE_BUFFER,NULL}; ACPI_STATUS error=evaluate(handle,"_STA",&sta);
        if (!error && (!sta.Pointer || ((ACPI_OBJECT *)sta.Pointer)->Type!=ACPI_TYPE_INTEGER)) error=AE_TYPE;
        bool enabled=error==AE_NOT_FOUND || (!error && (((ACPI_OBJECT *)sta.Pointer)->Integer.Value&3)==3);
        unavailable(r,error); AcpiOsFree(sta.Pointer);
        if (!enabled) {
            r->state=CIUKI_FIRMWARE_UNSUPPORTED;
            text(r->reason,sizeof(r->reason),"Serial device absent, disabled or status unavailable; no activation.",r);
            return AE_OK;
        }
    }
    if(!serial && r->hid[0] && has(handle,"_CRS") && has(handle,"_STA")) {
        uint32_t sta=0;ACPI_STATUS error=fw_integer(handle,"_STA",&sta);
        if(error || !(sta&1u)) {
            if(!error) eject_unhandled[r->id-1]=false;
            unavailable(r,error);r->state=CIUKI_FIRMWARE_UNSUPPORTED;
            text(r->reason,sizeof(r->reason),"Device absent or status unavailable; no activation.",r);
            if(!error && !(sta&8u)) { withdraw_descendants(r->id);return AE_CTRL_DEPTH; }
            return AE_OK;
        }
        if(!(sta&2u)) {
            /* ACPI 6.2.2: inactive _CRS assignments are ignored. Its raw
             * descriptor shapes still form the _SRS template. */
            text(r->reason,sizeof(r->reason),"Device disabled; current resource assignments are inactive.",r);return AE_OK;
        }
    }
    if (matches(r,"PNP0C0C") || matches(r,"PNP0C0E")) r->capabilities |= CIUKI_FW_CAP_BUTTON;
    if (matches(r,"PNP0C09")) r->capabilities |= CIUKI_FW_CAP_EC;
    if (has(handle, "_LID")) r->capabilities |= CIUKI_FW_CAP_LID;
    if (has(handle, "_PSR")) r->capabilities |= CIUKI_FW_CAP_AC;
    if (has(handle, "_BST") || has(handle, "_BIF") || has(handle, "_BIX")) r->capabilities |= CIUKI_FW_CAP_BATTERY;
    if (type == ACPI_TYPE_THERMAL || has(handle, "_TMP")) r->capabilities |= CIUKI_FW_CAP_THERMAL;
    if (type == ACPI_TYPE_POWER || has(handle, "_PS0")) r->capabilities |= CIUKI_FW_CAP_POWER;
    if (has(handle, "_PRW")) r->capabilities |= CIUKI_FW_CAP_WAKE;
    fw_budget_stage("_CRS", handle);
    fw_budget_begin(100000, 250);
    ACPI_STATUS s = AcpiWalkResources(handle, "_CRS", resource, r);
    if (fw_error()) s = fw_error();
    fw_budget_end(); unavailable(r, s);
    return AE_OK;
}
int fw_isa_inventory_requery(unsigned source)
{
    if(!fw_owned || (source!=FIRMWARE_ISA_ALL && (!source || source>count || !handles[source-1]))) return -19;
    ACPI_HANDLE h=source==FIRMWARE_ISA_ALL?ACPI_ROOT_OBJECT:handles[source-1];
    uint32_t f=fw_os->lock();complete=false;generation++;if(!generation) generation=1;fw_os->unlock(f);
    ACPI_STATUS s=AE_OK;
    if(source!=FIRMWARE_ISA_ALL) s=device(h,0,NULL,NULL);
    bool skip=s==AE_CTRL_DEPTH;if(skip) s=AE_OK;
    if(!s && !skip) s=AcpiWalkNamespace(ACPI_TYPE_ANY,h,64,device,NULL,NULL,NULL);
    if(!s) fw_isa_inventory_dependencies();
    f=fw_os->lock();
    if(s) flags|=CIUKI_FIRMWARE_INCOMPLETE;
    complete=true;fw_os->unlock(f);
    return !s?0:s==AE_NO_MEMORY?-12:s==AE_TIME?-110:-5;
}
void fw_pnp_discover(void)
{
    const uint8_t *rom = fw_os->table_map(0xf0000, 65536);
    if (!rom) return;
    for (uint32_t offset = 0; offset <= 65536 - 6; offset += 16) {
        const uint8_t *p = rom + offset;
        bool sig = !memcmp((void *)p, "$PnP", 4); unsigned n = p[5];
        if (!sig) continue;
        if (n < 0x21 || offset + n > 65536) { flags |= CIUKI_FIRMWARE_INCOMPLETE; continue; }
        uint8_t sum = 0; for (unsigned i = 0; i < n; i++) sum += p[i];
        if (sum) { flags |= CIUKI_FIRMWARE_INCOMPLETE; continue; }
        struct ciuki_firmware_record *r = append(); if (!r) break;
        r->origin = CIUKI_FIRMWARE_PNP_BIOS; r->state = CIUKI_FIRMWARE_UNSUPPORTED;
        text(r->path, sizeof(r->path), "PnP BIOS", r); text(r->hid, sizeof(r->hid), "$PnP", r);
        int ready=fw_pnp_prepare(p,n);
        if(!ready) r->state=CIUKI_FIRMWARE_DISCOVERED;
        text(r->reason, sizeof(r->reason), ready?"PnP BIOS entry is invalid; node calls unavailable.":
             "PnP BIOS present; nodes use the serialized firmware broker when ACPI does not own enumeration.", r);
        break;
    }
    fw_os->table_unmap(rom, 65536);
}
uint32_t fw_bios_date_value(const char *d)
{
    if (!d) return 0;
    unsigned part[3] = {0, 0, 0}, digits[3] = {0, 0, 0}, n = 0;
    for (; *d == ' '; d++) {}
    for (; *d && n < 3; d++) {
        if (*d >= '0' && *d <= '9') { part[n] = part[n] * 10u + (unsigned)(*d - '0'); if (++digits[n] > 4) return 0; }
        else if (*d == '/' && digits[n]) n++;
        else break;
    }
    if (n < 2 || !digits[2] || (digits[2] != 2 && digits[2] != 4) || digits[0] > 2 || digits[1] > 2) return 0;
    unsigned year = part[2], month = part[0], day = part[1];
    if (digits[2] == 2) year += year >= 80 ? 1900u : 2000u;
    if (year < 1980 || year > 2099 || !month || month > 12 || !day || day > 31) return 0;
    return year * 10000u + month * 100u + day;
}
int fw_power_rule(const char *date, unsigned apm_version, uint32_t *value)
{
    uint32_t v = fw_bios_date_value(date);
    if (value) *value = v;
    return v && v < FW_RULE_ACPI_DATE && apm_version ? FW_RULE_APM : FW_RULE_ACPI;
}
static void pnp_nodes(void)
{
    struct ndis_cm_requirements *q=fw_os->alloc(sizeof(*q));
    if(!q) { flags|=CIUKI_FIRMWARE_INCOMPLETE;return; }
    for(unsigned handle=0;handle<255;handle++) {
        struct ndis_isa_identity id;struct ndis_cm_assignment boot;
        if(firmware_pnp_resources(handle,&id,q,&boot)) continue;
        struct ciuki_firmware_record *r=append();if(!r) break;
        r->origin=CIUKI_FIRMWARE_PNP_BIOS;
        text(r->path,sizeof(r->path),id.device_id,r);
        text(r->hid,sizeof(r->hid),id.hardware_ids[0]=='*'?id.hardware_ids+1:id.hardware_ids,r);
        for(const char *p=id.compatible_ids;*p && r->cid_count<4;p+=strlen(p)+1)
            text(r->cid[r->cid_count++],sizeof(r->cid[0]),*p=='*'?p+1:p,r);
        text(r->reason,sizeof(r->reason),"PnP BIOS node; Configuration Manager assigns device resources.",r);
        for(unsigned i=0;i<boot.count;i++) {
            const struct ndis_cm_item *x=&boot.item[i];unsigned before=r->resource_count;
            unsigned type=x->type==NDIS_CM_IO?0:x->type==NDIS_CM_IRQ?1:x->type==NDIS_CM_DMA?2:3;
            extent(r,type,x->start,x->length);
            if(type==1 && r->resource_count>before) r->resources[before].flags=
                ((x->flags&NDIS_CM_IRQ_LEVEL)?0u:1u)|((x->flags&NDIS_CM_IRQ_SHARE)?0u:2u)|4u;
        }
    }
    fw_os->free(q);
}
static ACPI_STATUS inventory_run(const struct fw_ops *ops, uint32_t rsdp, bool power)
{
    complete = false; count = 0; flags = 0; status = 0; memset(handles, 0, sizeof(handles));
    memset(eject_dependents,0,sizeof(eject_dependents));memset(eject_bad,0,sizeof(eject_bad));
    memset(eject_unhandled,0,sizeof(eject_unhandled));
    ddc_devices=0;ddc_complete=false;
    fw_nodes_reset();
    fw_bind(ops); fw_runtime = power;
    fw_isa_reset();
    fw_pnp_reset();
    fw_scan_begin();
    fw_classes_reset();
    fw_budget_stage("tables", NULL);
    fw_pnp_discover();
    status = fw_tables_discover(rsdp);
    bool initialized = false, partial = false, apm_rule = false;
    if (!status) {
        fw_budget_stage("load", NULL);
        fw_budget_begin(100000, FW_LOAD_RUN_MS);
        initialized = true; status = AcpiInitializeSubsystem();
        AcpiGbl_EnableInterpreterSlack = FALSE;
        AcpiGbl_EnableTableValidation = TRUE;
        if (!status) status = AcpiInitializeTables(NULL, FW_MAX, FALSE);
        /* fx-e500in: a Compaq Armada E500 (ACPI 1.0 tables) failed here with
         * AE_ACCESS: its DSDT computes OperationRegion bases from CMOS and
         * BIOS ROM words while it loads (osl.c CMOS shim and ROM window now
         * serve those reads). A refusal that remains is recorded instead of
         * failing the whole inventory; the namespace is then partial. */
        if (!status) { fw_load_tolerance(true); status = AcpiLoadTables(); fw_load_tolerance(false); }
        if (fw_error()) status = fw_error();
        partial = !status && fw_load_tolerated();
        fw_budget_end();
        if (!status) fw_pm_blocks_capture(); /* fx-18: APM BIOS port window */
        if (!status) fw_s5_hint_capture();   /* fx-acpioff: \_S5 for the S5 register fallback */
        if (!status) {
            struct ciuki_firmware_record *root = append();
            if (root) {
                handles[count - 1] = AcpiGbl_RootNode; root->origin = CIUKI_FIRMWARE_ACPI;
                text(root->path, sizeof(root->path), "\\", root);
                text(root->reason, sizeof(root->reason), "ACPI description only; SCI state and current power values are unknown.", root);
                if (!(AcpiGbl_FADT.Flags & ACPI_FADT_POWER_BUTTON) || !(AcpiGbl_FADT.Flags & ACPI_FADT_SLEEP_BUTTON)) root->capabilities |= CIUKI_FW_CAP_BUTTON;
                if (has(ACPI_ROOT_OBJECT, "_S5")) root->capabilities |= CIUKI_FW_CAP_POWER;
            }
            fw_budget_stage("walk", NULL);
            status = AcpiWalkNamespace(ACPI_TYPE_ANY, ACPI_ROOT_OBJECT, 64, device, NULL, NULL, NULL);
            if(!status) fw_isa_inventory_dependencies();
        }
        /* A partial namespace is described, never owned: battery, thermal,
         * lid and soft-off stay with the firmware (APM on such a machine).
         * Combined round (IN-2): so is the namespace of a BIOS on which
         * Windows 98 would run APM (fw_power_rule). */
        if (!status && power && fw_power_rule_inputs) {
            char date[16] = ""; unsigned apm = 0;
            if (!fw_power_rule_inputs(date, &apm)) apm_rule = fw_power_rule(date, apm, NULL) == FW_RULE_APM;
        }
        if (!status && power && !partial && !apm_rule) {
            if (flags & CIUKI_FIRMWARE_TRUNCATED) status = AE_LIMIT;
            fw_budget_stage("collect", NULL);
            /* Bind EC first, before dependent thermal/battery AML. */
            for (unsigned pass = 0; pass < 2 && !status; pass++)
                for (unsigned i = 0; i < count && !status; i++) {
                    uint32_t caps = records[i].capabilities;
                    if (!handles[i] || handles[i] == AcpiGbl_RootNode || !!(caps & CIUKI_FW_CAP_EC) != !pass) continue;
                    status = fw_power_collect(handles[i], caps, records[i].id,matches(&records[i],"PNP0C0C"),matches(&records[i],"PNP0C0E"));
                }
            if (!status) { fw_budget_stage("takeover", NULL); status = fw_power_takeover(); }
            if (status) { fw_power.error = status; fw_power_stop(); }
        }
        /* _DDC can depend on the EC. Collect after the owned power/EC
         * services are available, while namespace handles are still live. */
        if (!status) for (unsigned i=0;i<count;i++)
            if (handles[i] && handles[i]!=AcpiGbl_RootNode) monitor_ddc(handles[i]);
        uint32_t live; fw_alloc_stats(&live, &high_water);
        if (initialized && !fw_owned) (void)AcpiTerminate();
    }
    /* A failed ACPI handback is not firmware ownership. Do not enter a
     * legacy BIOS while the power/EC owner remains quarantined. */
    int pnp_status=fw_pnp_scan(fw_owned || fw_power.ownership==CIUKI_POWER_QUARANTINED);
    if(pnp_status) flags|=CIUKI_FIRMWARE_INCOMPLETE;
    if(!pnp_status && !fw_owned) pnp_nodes();
    if (!power && !status && fw_run_error()) status = fw_run_error();
    if (power && (status || partial || apm_rule) && !fw_owned) {
        fw_power.error = status ? status : partial ? AE_ACCESS : AE_OK;
        if (fw_power.ownership == CIUKI_POWER_PENDING) fw_power.ownership = CIUKI_POWER_FIRMWARE;
        fw_power_publish();
    }
    if (status || partial) flags |= CIUKI_FIRMWARE_INCOMPLETE;
    fw_budget_end();
    fw_scan_end();
    if (!fw_owned) { fw_isa_stop();fw_os_cleanup(); fw_runtime = false; }
    if (!power) { fw_power.error = status; fw_power.ownership = CIUKI_POWER_FIRMWARE; fw_power_publish(); }
    complete = true;
    fw_nodes_settle();
    fw_ec_settle(); /* fx-3: ownership decided; a kernel EC quirk may attach */
    return status;
}
ACPI_STATUS fw_inventory_run(const struct fw_ops *ops, uint32_t rsdp) { return inventory_run(ops, rsdp, false); }
ACPI_STATUS fw_inventory_power_run(const struct fw_ops *ops, uint32_t rsdp) { return inventory_run(ops, rsdp, true); }
void fw_inventory_unavailable(ACPI_STATUS error)
{
    count = high_water = fw_table_count = 0;
    flags = CIUKI_FIRMWARE_INCOMPLETE; status = error; complete = true;
    fw_nodes_reset();
    fw_classes_reset(); fw_power.error = error; fw_power.ownership = CIUKI_POWER_FIRMWARE; fw_power_publish();
    fw_nodes_settle();
    fw_ec_settle(); /* fx-3: ownership decided (firmware) */
}
int firmware_inventory_page(struct ciuki_firmware_page *p)
{
    if (p->version != CIUKI_FIRMWARE_VERSION || p->size != sizeof(*p) || p->reserved ||
        p->cursor > count || (!p->generation && p->cursor)) return -22;
    if (p->generation && p->generation != generation) return -11;
    uint32_t cursor = p->cursor;
    memset(p, 0, sizeof(*p)); p->version = CIUKI_FIRMWARE_VERSION; p->size = sizeof(*p);
    p->cursor = cursor; p->generation = generation; p->total = complete ? count : 0;
    p->flags = complete ? flags : CIUKI_FIRMWARE_PENDING; p->status = status;
    p->peak_bytes = high_water; p->table_count = fw_table_count;
    if (!complete) return 0;
    for (; cursor < count && p->count < CIUKI_FIRMWARE_PAGE_RECORDS; cursor++) p->records[p->count++] = records[cursor];
    p->next = cursor < count ? cursor : 0;
    return 0;
}
