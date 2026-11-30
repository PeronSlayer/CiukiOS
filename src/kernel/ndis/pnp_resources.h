/* fx-ndis round 26 (lead decision 2): the PnP manager's resource assignment
 * for a device a bus driver enumerated inside an isolated NDIS host.
 *
 * Windows asks the child's stack for its boot configuration
 * (IRP_MN_QUERY_RESOURCES, a CM_RESOURCE_LIST) and its requirements
 * (IRP_MN_QUERY_RESOURCE_REQUIREMENTS, an IO_RESOURCE_REQUIREMENTS_LIST)
 * when it enumerates the device (ReactOS 0.4.15 ntoskrnl/io/pnpmgr/
 * devaction.c PiInitializeDevNode), lets the function driver filter the
 * requirements (IRP_MN_FILTER_RESOURCE_REQUIREMENTS, Information preset to
 * the list), then assigns (pnpres.c IopAssignDeviceResources): the boot
 * configuration when it causes no conflict, completed from the requirements
 * (IopFixupResourceListWithRequirements: preferred descriptors, then their
 * IO_RESOURCE_ALTERNATIVE ones, then the next alternative list), and
 * translates it (IopTranslateDeviceResources: the x86 HAL keeps port and
 * memory addresses; an ISA/PCI line L becomes vector 0x30+L at IRQL 27-L,
 * ReactOS hal/halx86 PRIMARY_VECTOR_BASE and VECTOR2IRQL). The raw and
 * translated lists go to the child's stack in IRP_MN_START_DEVICE and are
 * what NDIS gives the miniport (ReactOS drivers/network/ndis/ndis/
 * miniport.c NdisIPnPStartDevice, NdisMQueryAdapterResources,
 * NdisMGetDeviceProperty).
 *
 * The arbiter is the host's: the only resources a child can be given are
 * those of the PCI function the host owns (its BARs and interrupt line), as
 * a multifunction parent's children are given the parent's resources
 * (Microsoft "Using the System-Supplied Multifunction Bus Driver": mf.sys
 * "arbitrates resources, such as I/O ports and IRQs, between the
 * functions"; "Creating Resource Maps for a Multifunction Device"). A descriptor
 * outside them is a conflict (STATUS_CONFLICTING_ADDRESSES, Device Manager
 * problem CM_PROB_NORMAL_CONFLICT); DMA channels and bus numbers are never
 * free. Device-private data is passed through, as Windows passes it. */
#ifndef CIUKI_NDIS_PNP_RESOURCES_H
#define CIUKI_NDIS_PNP_RESOURCES_H
#include <stdbool.h>
#include <stdint.h>
/* CM_RESOURCE_LIST / IO_RESOURCE_REQUIREMENTS_LIST bounds kept per device. */
#define NDIS_PNP_LIST_BYTES 1024u
#define NDIS_PNP_FUNCTION_RANGES 7u
enum { NDIS_PNP_NULL=0,NDIS_PNP_PORT=1,NDIS_PNP_INTERRUPT=2,NDIS_PNP_MEMORY=3,NDIS_PNP_DMA=4,
       NDIS_PNP_DEVICE_SPECIFIC=5,NDIS_PNP_BUS_NUMBER=6,NDIS_PNP_CONFIG_DATA=128,NDIS_PNP_DEVICE_PRIVATE=129 };
#define NDIS_PNP_PREFERRED 0x01u
#define NDIS_PNP_ALTERNATIVE 0x08u
/* Device Manager problem codes (cfg.h). */
#define NDIS_PNP_PROBLEM_FAILED_START 10u
#define NDIS_PNP_PROBLEM_NORMAL_CONFLICT 12u
#define NDIS_PNP_PROBLEM_TRANSLATION_FAILED 36u
/* fx-ndis round 27: the other CM_PROB_* codes the bus host reports
 * (Microsoft cfg.h; ReactOS 0.4.15 sdk/include/reactos/... cfg.h):
 * FAILED_INSTALL (no driver installed for the device), DEVICE_NOT_THERE,
 * HARDWARE_DISABLED, FAILED_DRIVER_ENTRY, FAILED_POST_START. */
#define NDIS_PNP_PROBLEM_FAILED_INSTALL 28u
#define NDIS_PNP_PROBLEM_DEVICE_NOT_THERE 24u
#define NDIS_PNP_PROBLEM_HARDWARE_DISABLED 29u
#define NDIS_PNP_PROBLEM_FAILED_DRIVER_ENTRY 37u
#define NDIS_PNP_PROBLEM_FAILED_POST_START 43u
/* fx-ndis round 32: a child bus's driver (ReactOS 0.4.15 devaction.c
 * PiAttachFilterDriversCallback, PiCallDriverAddDevice; cfg.h):
 * OUT_OF_MEMORY (its DRIVER_OBJECT could not be made), FAILED_ADD (its
 * AddDevice failed, or it has none). */
#define NDIS_PNP_PROBLEM_OUT_OF_MEMORY 3u
#define NDIS_PNP_PROBLEM_FAILED_ADD 31u
/* The PCI function's resources: memory and port ranges, the interrupt line
 * (0: none), the bus number for the lists' full descriptor. */
struct ndis_pnp_function {
    unsigned count;
    struct { uint8_t type; uint32_t start,length; } range[NDIS_PNP_FUNCTION_RANGES];
    uint32_t irq,bus_number;
};
/* The function from a CM_PARTIAL_RESOURCE_LIST (Version, Revision, Count,
 * descriptors) as the host builds it for NdisMQueryAdapterResources. */
int ndis_pnp_function_from_partial(struct ndis_pnp_function *,const uint8_t *partial,uint32_t bytes,uint32_t bus_number);
/* Validate a CM_RESOURCE_LIST of `bytes`: 1 with its exact size in *size
 * (variable-size device-specific descriptors last in their list). */
int ndis_pnp_cm_valid(const uint8_t *list,uint32_t bytes,uint32_t *size);
/* Validate an IO_RESOURCE_REQUIREMENTS_LIST: ListSize within bytes, every
 * alternative list inside it (Count descriptors of 32 bytes). */
int ndis_pnp_io_valid(const uint8_t *list,uint32_t bytes);
/* IopAssignDeviceResources against the function: raw list in raw (0 bytes
 * when the device needs none: DNF_NO_RESOURCE_REQUIRED), translated in
 * translated, both capacity bytes. Returns 1, or 0 with *problem
 * (NDIS_PNP_PROBLEM_*) and *why. boot/requirements may be NULL. */
int ndis_pnp_assign(const struct ndis_pnp_function *,const uint8_t *boot,uint32_t boot_bytes,
                    const uint8_t *requirements,uint32_t requirements_bytes,
                    uint8_t *raw,uint8_t *translated,uint32_t capacity,uint32_t *bytes,
                    uint32_t *problem,const char **why);
/* The CM_RESOURCE_LIST pair of the PCI function itself (one full
 * descriptor, PCIBus and its bus number, the partial list), raw and
 * translated, as NdisMGetDeviceProperty and the bus driver's START see
 * them. 1 with *bytes, 0 when malformed or larger than capacity. */
int ndis_pnp_function_lists(const uint8_t *partial,uint32_t partial_bytes,uint32_t bus_number,
                            uint8_t *raw,uint8_t *translated,uint32_t capacity,uint32_t *bytes);
/* The partial list (List[0].PartialResourceList) of a valid CM_RESOURCE_LIST:
 * its offset and size, for NdisMQueryAdapterResources; 0 when Count is 0. */
int ndis_pnp_partial_of(const uint8_t *list,uint32_t bytes,uint32_t *offset,uint32_t *size);
/* fx-ndis round 28 (lead decision 4): a valid CM_RESOURCE_LIST translated
 * as IopTranslateDeviceResources translates the assignment (the x86 HAL:
 * ports and memory unchanged, line L to vector 0x30+L at IRQL 27-L,
 * affinity kept); out has room for bytes. 1, or 0 when the list is
 * malformed or a line has no translation (IRQ above 15). */
int ndis_pnp_translate(const uint8_t *raw,uint32_t bytes,uint8_t *out);
#endif
