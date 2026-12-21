/* fx-intelops round 2: the ACPI device nodes of the firmware inventory, for
 * the display modules' Linux ACPI glue (linuxdrm/acpi.c, through the
 * linuxdrm.h platform callbacks acpi_nodes and acpi_evaluate, filled by
 * linuxdrm/kernel.c). Kernel-only header.
 *
 * The inventory's namespace walk (acpi/inventory.c) records every Device,
 * Processor, ThermalZone and PowerResource object, in ACPICA's walk order
 * (a parent before its children). acpi/video.c adds to each Device what
 * Linux's enumerated struct acpi_device carries for the display paths:
 *  - its _ADR (drivers/acpi/scan.c acpi_set_pnp_ids: pnp.bus_address from
 *    acpi_get_object_info, an integer) and its _STA (acpi_bus_get_status,
 *    for a Device or Processor);
 *  - which of the methods drivers/acpi/scan.c acpi_is_video_device and
 *    acpi_backlight_cap_match test it has (_DOD _DOS _ROM _VPO _GPD _SPD,
 *    _BCM _BCL), and _DSM, _WDG (presence only: AcpiGetHandle, no call);
 *  - for a root bridge (PNP0A03/PNP0A08) its bus number
 *    (drivers/acpi/pci_root.c: _CRS's bus range, else _BBN, else 0), from
 *    which the glue finds the PCI companions (drivers/pci/pci-acpi.c
 *    acpi_pci_find_companion: the child of the parent bridge's node whose
 *    _ADR is slot << 16 | function);
 *  - the WMI GUID blocks of a PNP0C14 device's _WDG
 *    (drivers/platform/x86/wmi.c parse_wdg: 20-byte guid_block entries).
 * The table is immutable once the inventory settled (acpi_nodes_count
 * answers -EAGAIN before). AML runs only in the ACPI worker: a module asks
 * for one evaluation at a time (acpi_node_request), the worker evaluates
 * it with its usual budget and region policy at its next poll, and the
 * module collects the answer (acpi_node_result). Evaluation needs the live
 * namespace, i.e. the OS owning ACPI (otherwise -EAGAIN). */
#ifndef CIUKI_ACPI_NODES_H
#define CIUKI_ACPI_NODES_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ckm_export.h"

#define ACPI_NODE_DEVICE 1u        /* ACPI_TYPE_DEVICE */
#define ACPI_NODE_ADR 2u           /* _ADR evaluated to an integer (adr) */
#define ACPI_NODE_ROOT_BRIDGE 4u   /* PNP0A03 / PNP0A08 with its root bus (bbn) */
#define ACPI_NODE_PRESENT 8u       /* _STA bit 0, or no _STA (scan.c acpi_bus_get_status: ACPI_STA_DEFAULT) */
#define ACPI_NODE_ENABLED 16u      /* _STA bit 1 (ACPI_STA_DEVICE_ENABLED), or no _STA */
#define ACPI_NODE_HAS_STA 32u      /* the device has _STA (glue.c find_child_checks tells it apart) */
#define ACPI_NODE_STA_FAILED 64u   /* _STA did not evaluate: Linux creates no struct acpi_device (acpi_add_single_object) */
/* methods: bit i set when the device has the i-th of these */
#define ACPI_NODE_M_DOD (1u << 0)
#define ACPI_NODE_M_DOS (1u << 1)
#define ACPI_NODE_M_ROM (1u << 2)
#define ACPI_NODE_M_VPO (1u << 3)
#define ACPI_NODE_M_GPD (1u << 4)
#define ACPI_NODE_M_SPD (1u << 5)
#define ACPI_NODE_M_BCM (1u << 6)
#define ACPI_NODE_M_BCL (1u << 7)
#define ACPI_NODE_M_DSM (1u << 8)
#define ACPI_NODE_M_WDG (1u << 9)
#define ACPI_NODE_METHODS 10u

struct acpi_node {
    const char *path;              /* full path ("\_SB_.PCI0.GFX0") */
    const char *hid;               /* _HID ("" when absent) */
    const char (*cid)[32];         /* _CID entries */
    unsigned cid_count;
    unsigned parent;               /* index + 1 of the nearest recorded ancestor; 0: none */
    unsigned flags, methods;
    uint32_t adr;
    uint8_t bbn;                   /* ACPI_NODE_ROOT_BRIDGE: the root bus number */
};

#define ACPI_WMI_MAX 32u
struct acpi_wmi_block {            /* wmi.c struct guid_block, and its node */
    unsigned node;                 /* index of the PNP0C14 device */
    uint8_t guid[16];              /* as stored in _WDG (guid_t byte order) */
    char object_id[2];             /* or notify_id, reserved */
    uint8_t instance_count, flags;
};

/* -EAGAIN while the inventory has not settled, else 0 and the counts. */
CKM_EXPORT int acpi_nodes_count(unsigned *nodes, unsigned *wmi_blocks);
CKM_EXPORT int acpi_node_get(unsigned index, struct acpi_node *out);
CKM_EXPORT int acpi_wmi_block_get(unsigned index, struct acpi_wmi_block *out);

/* One evaluation request. `args` is a contiguous block in ACPICA's
 * external object layout (ACPI_OBJECT, acpi/include/actypes.h): `nargs`
 * objects first, then the package elements and the string/buffer bytes
 * they point to, every pointer inside [args, args + bytes); one package
 * level (_DSM's Arg3). object_size is the caller's sizeof(ACPI_OBJECT),
 * checked against the worker's. 0 queued (*ticket set), -EBUSY while
 * another request is pending, -EAGAIN when the OS does not own ACPI,
 * -EINVAL for a bad node, method name or argument block. */
#define ACPI_NODE_ARGS_MAX 4u
#define ACPI_NODE_BLOCK_MAX 1024u
#define ACPI_NODE_RESULT_MAX 4096u
CKM_EXPORT int acpi_node_request(unsigned index, const char method[4], const void *args, size_t bytes,
                                 unsigned nargs, size_t object_size, uint32_t *ticket);
/* The answer of request `ticket`: -EINPROGRESS while queued or running;
 * otherwise 0 and the ACPI status (*status; AE_OK with *used 0 when the
 * method returned nothing), the result copied to `out` (at most `bytes`,
 * the ACPICA external object relocated to `out`: AcpiEvaluateObject's
 * ACPI_ALLOCATE_BUFFER answer), -ENOSPC when it does not fit (*used is the
 * size needed). The request slot is free again after this call answered
 * anything but -EINPROGRESS. */
CKM_EXPORT int acpi_node_result(uint32_t ticket, uint32_t *status, void *out, size_t bytes, size_t *used);
/* Gives up request `ticket` (the caller's wait bound expired): a queued
 * request is dropped, a running one completes and is discarded. */
CKM_EXPORT void acpi_node_cancel(uint32_t ticket);

/* fx-intelops round 2, lead decision 4b (acpi/regions.c): while the Intel
 * display module drives the IGD at bus:devfn, the firmware's AML may read
 * and write its OpRegion [opregion, opregion + bytes) (firmware memory,
 * mapped write-back) and its configuration dwords E4h (ASLE) and E8h
 * (SWSCI), as Linux permits; nothing else changes. One grant at a time
 * (a new one replaces it); revoke ends it. 0, or -EINVAL. */
CKM_EXPORT int acpi_igd_grant(unsigned bus, unsigned devfn, uint32_t opregion, uint32_t bytes);
CKM_EXPORT void acpi_igd_revoke(void);
#endif
