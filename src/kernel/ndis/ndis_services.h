/* Process-local NDIS veneers and bounded adapter services. GPL-2.0-only */
#ifndef CIUKI_NDIS_SERVICES_H
#define CIUKI_NDIS_SERVICES_H
#include "miniport.h"
#include "user_memory.h"
#include "configuration.h"
#include "binding.h"
#include "isa_cm.h"
#include "fullmac.h"
struct ndis_upper;
struct ndis_sysdma;
enum ndis_service_operation {
#define ND(name,args,bytes,implemented) NDIS_OP_##name,
#include "ndis_exports.def"
#undef ND
    NDIS_SERVICE_COUNT
};
struct ndis_service_ops {
    void *context;
    unsigned (*pci)(void *,bool write,unsigned offset,void *,unsigned bytes);
    uint32_t (*port)(void *,unsigned base,unsigned bytes,bool release);
    uint32_t (*mmio)(void *,uint32_t physical,unsigned bytes,bool release);
    unsigned (*resources)(void *,void *out,unsigned capacity);
    void (*log)(void *,uint32_t code,const uint32_t *,unsigned count);
    void (*refuse)(void *,const char *driver); /* optional: records a refused control device */
    /* Optional NdisOpenFile source: the package's own files, then the
     * Windows drivers directory. Reads [offset, offset+bytes) of a relative
     * backslash path and reports the file size; -ENOENT when absent. */
    int (*file)(void *,const char *name,uint32_t offset,void *out,uint32_t bytes,uint32_t *size);
    /* fx-ndis round 20: NdisWriteConfiguration's store, kernel-owned and
     * outliving configuration handles and host restarts, as the adapter's
     * registry key does. config_write stores (key "adapter/<path>", ANSI name,
     * NDP type, bytes) filled by fill(fill_context, buffer, bytes), replacing
     * an earlier value of the same key and name (case-insensitive), and
     * returns an NDIS status; config_value enumerates the stored values,
     * which NdisReadConfiguration reads before the package's. Both absent:
     * writes return NDIS_STATUS_RESOURCES. */
    uint32_t (*config_write)(void *,const char *key,const char *name,uint32_t type,uint32_t bytes,
                             int (*fill)(void *,uint8_t *,uint32_t),void *fill_context);
    int (*config_value)(void *,unsigned index,struct ndp_value_view *out);
    /* fx-ndis round 20, the fx-cardbus interface: the PC Card socket layer's
     * attribute memory of this adapter's card (Card Services, PCCARD_
     * ATTRIBUTE_MEMORY), bytes transferred at offset. Absent: the adapter is
     * not a 16-bit PC Card, and NdisRead/WritePcmciaAttributeMemory transfer
     * nothing (0), as Windows' PCI bus driver answers. */
    unsigned (*attribute)(void *,bool write,uint32_t offset,void *,unsigned bytes);
    /* fx-ndis round 31 (lead decision 4): NdisMRegisterDevice and
     * NdisMDeregisterDevice through the host's NT services (nt_services.h
     * ndis_nt_control_register/_deregister): driver is the DRIVER_OBJECT of
     * the caller's wrapper; the NTSTATUS is returned, *device and *handle
     * set on success. Absent: the honest NDIS_STATUS_NOT_SUPPORTED refusal
     * (refuse) and NDIS_STATUS_FAILURE for any handle. */
    uint32_t (*register_device)(void *,uint32_t driver,uint32_t device_name,uint32_t symbolic_name,uint32_t majors,
                                uint32_t *device,uint32_t *handle);
    uint32_t (*deregister_device)(void *,uint32_t handle);
    /* fx-ndis round 32 (teams), optional: the PCI bus number of the
     * function of the adapter the current call names
     * (ndis_services_adapter); absent: bus_number below. */
    uint32_t (*bus)(void *);
    /* fx-ndis round 32 (agent H, teams: each adapter its own driver key),
     * optional: for a team member named by the current call, its instance
     * tag "@<bus>:<dev>.<fn>" (out[0] 0 for the host's first adapter, and
     * when absent). Its NdisOpenConfiguration view reads the package's
     * "adapter/" values (the INF's defaults) and keeps its writes as
     * "@<bus>:<dev>.<fn>/adapter/<path>" in the package's record. */
    void (*instance)(void *,char out[16]);
    /* fx-ndis round 32 (agent H), optional: the PCI PDO NdisMGetDeviceProperty
     * made for the team member named by the current call, recorded with
     * the host's NT services so IRPs and IoGetDeviceProperty sent to it
     * answer for that member's function (nt_services.h member_pdo). */
    void (*member_pdo)(void *,uint32_t pdo);
    /* fx-ndis round 33 (decision 4b: every adapter instance its own driver
     * key; 4a: a member of another driver has its own INF), optional: the
     * installed package of the team member the current call names (NULL for
     * the host's first adapter, and when absent). Its view 5 reads that
     * package's "adapter/" values (its own INF's defaults), not the host's. */
    const struct ndp_manifest *(*instance_package)(void *);
};
#define NDIS_FILES 4u
#define NDIS_FILE_LIMIT 32768u /* contents live in the bounded NT pool */
#define NDIS_FILE_NOT_FOUND 0xc001001bu
#define NDIS_ERROR_READING_FILE 0xc001001cu
#define NDIS_ALREADY_MAPPED 0xc001001du
struct ndis_services {
    /* A converted NDIS3 VxD uses its own full-MAC registration and binding
     * engine. NULL until the isolated host installed that engine. */
    struct ndis_fullmac *fullmac;
    const struct ndis_cm_assignment *isa;
    bool isa_pnp;
    bool pcmcia;
    uint8_t isa_value[4];
    struct ndis_miniport *miniport;
    struct ndis_service_ops ops;
    uint32_t veneer_base;
    struct { uint32_t handle,maximum,protocol,used;bool live,packet; } pool[16];
    struct { uint32_t address,pool,base,bytes;bool live,packet,vxd; } object[64];
    bool vxd_call; /* scoped to a converted VxD packet/buffer service */
    struct { struct mm_pin pin;uint32_t address,bytes,physical,owner;bool live,cached; } shared[16];
    /* Retained immutable package, owned for at least the host's lifetime.
     * Handles reference a bounded prefix of an adapter/ key in this snapshot.
     * A zero length is the implicit adapter root, including an empty package. */
    const struct ndp_manifest *parameters;
    /* view 0: the adapter's "adapter/" keys; 1: the "service/" view
     * (NdisOpenProtocolConfiguration); 2 (round 30): an IM virtual
     * miniport's own driver key, "virtual/". */
    /* 3 (round 30, lead decision 1): a protocol's per-binding key,
     * Services\<protocol>\Parameters\Adapters\<adapter> ("binding/<adapter>"
     * values of the protocol package's record); binding: that adapter key. */
    /* Round 31: a handle names its key by its path below the view's root
     * (path, at most NDIS_CONFIG_PATH-1 bytes; "" the root itself) and, for
     * the component views 2-4, the component; binding is view 3's adapter
     * ("{GUID}") and view 2's virtual instance ("{GUID}", empty for the
     * host package's "virtual/" values). View 4: the component protocol's
     * own service key. */
#define NDIS_CONFIG_PATH 120u
    /* Round 33 (decision 4b): source, view 5's package (the member's own;
     * NULL the host's parameters), kept by the subkeys opened below it. */
    struct { uint32_t handle;uint8_t view,component;char path[NDIS_CONFIG_PATH];char binding[NDIS_BIND_NAME];
             const struct ndp_manifest *source; } configuration[16];
    struct { uint32_t address,handle; } config_value[32];
    uint32_t resource_list,instance_string;
    struct { uint32_t handle,buffer,bytes;bool mapped; } file[NDIS_FILES];
    bool wrapper_open;
    /* fx-ndis round 20: NdisMGetDeviceProperty's CM_RESOURCE_LISTs (pool,
     * built once) and the adapter's PCI bus number (the binding's). */
    uint32_t resources_raw,resources_translated,bus_number;
    /* fx-ndis round 26 (lead decision 2): below a bus driver, the child's
     * assigned lists (START's AllocatedResources[Translated], host pool,
     * owned by the bus model) replace the PCI function's; child_bytes 0:
     * the child was given no resources (AllocatedResources NULL). */
    bool child_resources;
    uint32_t child_bytes;
    /* fx-ndis round 29: the host's protocol / intermediate-driver binding
     * engine (binding.h), owned by the host; NULL: the protocol and NdisIM
     * calls answer NDIS_STATUS_NOT_SUPPORTED / FAILURE. */
    struct ndis_binding *binding;
    /* fx-ndis round 30: the host's miniports (upper.h); NdisM* calls are
     * routed to the one their adapter handle names. NULL: only miniport. */
    struct ndis_upper *upper;
    /* Round 30 (stage (b)) and round 31 (lead decision 2): the component
     * drivers loaded into the host beside the adapter's miniport: up to
     * NDIS_BIND_PROTOCOLS protocols (NDP_KIND_PROTOCOL records) that bind
     * the adapter, each with the virtual-miniport package (NDP_KIND_VIRTUAL)
     * of its intermediate driver, NULL when it has none. Each DriverEntry
     * gets a wrapper of its own (NdisMInitializeWrapper while component_entry
     * names it), its DRIVER_OBJECT (driver, for NdisMRegisterDevice) and its
     * NdisMRegisterUnloadHandler routine (unload, run by the orderly unload
     * after the miniport halted, native_ndis.c); entered: its DriverEntry
     * succeeded. A NULL protocol with component_count 0 is a host without
     * components: a protocol in the adapter's own package reads that
     * package (round 29). */
    struct ndis_component {
        const struct ndp_manifest *protocol,*virtual_package;
        uint32_t wrapper,unload,driver;
        bool wrapper_closed,entered;
    } component[NDIS_BIND_PROTOCOLS];
    unsigned component_count;
    unsigned component_entry;              /* 1 + the component whose DriverEntry runs; 0 none */
    /* fx-ndis round 32 (teams): the adapter the current call names (a team
     * member, the host's first adapter, or an IM instance); the hardware
     * operations (pci, port, mmio, resources, attribute) act on its
     * function: ndis_services_adapter() tells the host's ops which one. */
    struct ndis_miniport *adapter_call;
    /* fx-ndis round 32 (agent G): the host's system-DMA channels (sysdma.h;
     * NULL: NdisMRegisterDmaChannel answers NDIS_STATUS_RESOURCES, as
     * HalGetAdapter without an adapter), and the NdisIMSwitchToMiniport in
     * effect (its SwitchHandle and the IRQL NdisIMRevertBack restores). */
    struct ndis_sysdma *sysdma;
    struct { uint32_t handle,serial;uint8_t irql;bool live; } im_switch;
};
/* fx-ndis round 32 (teams): the miniport whose hardware the current
 * operation addresses (never NULL on a live services record). */
struct ndis_miniport *ndis_services_adapter(const struct ndis_services *);
int ndis_veneers(void *,uint32_t bytes,uint32_t base,struct ndis_user_export *,unsigned capacity,unsigned *count);
int ndis_services_init(struct ndis_services *,struct ndis_miniport *,const struct ndis_service_ops *,uint32_t veneer_base);
uint32_t ndis_service(struct ndis_services *,uint32_t operation,uint32_t arguments);
/* Round 26: NdisMGetDeviceProperty, NdisMQueryAdapterResources and
 * NdisMPciAssignResources answer from the child's START lists, as NDIS
 * stores Parameters.StartDevice.AllocatedResources (ReactOS 0.4.15
 * drivers/network/ndis/ndis/miniport.c NdisIPnPStartDevice, hardware.c):
 * with none, the queries fail with NDIS_STATUS_FAILURE and the property's
 * lists are NULL. 0 when the lists are invalid. */
/* Round 30: an IM virtual miniport's block gets the same NDIS macro slots
 * (NdisMIndicateReceivePacket, NdisMSendComplete, ...) as the physical
 * miniport's. */
int ndis_services_attach(struct ndis_services *,struct ndis_miniport *);
int ndis_services_child_resources(struct ndis_services *,uint32_t raw,uint32_t translated,uint32_t bytes);
#endif
