/* SPDX-License-Identifier: GPL-2.0-only
 * fx-intelops round 2: the Linux v6.1.100 ACPI interface the display
 * modules and drivers/acpi/video_detect.c use, served by the shared layer
 * (linuxdrm/acpi.c) over the kernel's ACPI device nodes
 * (src/kernel/include/ciuki/acpi_nodes.h, through linuxdrm.h acpi_nodes /
 * acpi_node / acpi_wmi_block / acpi_evaluate).
 *
 * Types and codes: ACPICA's (include/acpi/actypes.h, acexcep.h, the
 * lower-case names Linux's ACPICA import uses). union acpi_object keeps
 * every member of ACPICA's, so its size and layout are the kernel ACPICA's
 * ACPI_OBJECT (the evaluation path checks sizeof against the worker's).
 *
 * Services (Linux semantics, cited at each definition in acpi.c):
 *  - the enumerated device tree: acpi_walk_namespace (pre-order, depth,
 *    AE_CTRL_TERMINATE/AE_CTRL_DEPTH), acpi_fetch_acpi_dev,
 *    acpi_match_device_ids (_HID, _CID and scan.c's synthetic LNXVIDEO),
 *    acpi_has_method (the methods the kernel records), acpi_dev_found,
 *    acpi_get_name (full path), acpi_is_video_device (scan.c);
 *  - PCI companions: acpi_get_pci_dev, ACPI_COMPANION/ACPI_HANDLE of a PCI
 *    device (glue.c acpi_pci_find_companion), acpi_find_child_device,
 *    device_get_next_child_node / acpi_fwnode_handle of a companion;
 *  - evaluation in the kernel's ACPI worker: acpi_evaluate_object,
 *    acpi_evaluate_dsm (utils.c), acpi_check_dsm, wmi_evaluate_method
 *    (drivers/platform/x86/wmi.c);
 *  - acpi_osi_is_win8 (osi.c), acpi_video_backlight_string (utils.c,
 *    empty: CiukiOS has no acpi_backlight= parameter). */
#ifndef CIUKI_LINUXDRM_ACPI_H
#define CIUKI_LINUXDRM_ACPI_H

/* ACPICA actypes.h */
typedef void *acpi_handle;
typedef u32 acpi_status;
typedef u32 acpi_object_type;
typedef size_t acpi_size;
typedef u64 acpi_io_address;
typedef char *acpi_string;
#define ACPI_ROOT_OBJECT ((acpi_handle)(~(uintptr_t)0))
#define ACPI_UINT32_MAX 0xFFFFFFFFu
#define ACPI_ALLOCATE_BUFFER ((acpi_size)-1)
#define ACPI_FULL_PATHNAME 0u
#define ACPI_SINGLE_NAME 1u
#define ACPI_TYPE_ANY 0x00u
#define ACPI_TYPE_INTEGER 0x01u
#define ACPI_TYPE_STRING 0x02u
#define ACPI_TYPE_BUFFER 0x03u
#define ACPI_TYPE_PACKAGE 0x04u
#define ACPI_TYPE_DEVICE 0x06u
#define ACPI_TYPE_LOCAL_REFERENCE 0x14u
/* ACPICA acexcep.h */
#define AE_OK 0x0000u
#define AE_ERROR 0x0001u
#define AE_NO_MEMORY 0x0004u
#define AE_NOT_FOUND 0x0005u
#define AE_NOT_EXIST 0x0006u
#define AE_TYPE 0x0008u
#define AE_BUFFER_OVERFLOW 0x000Bu
#define AE_BAD_PARAMETER 0x1001u
#define AE_AML_OPERAND_TYPE 0x3003u
#define AE_CTRL_TERMINATE 0x4004u
#define AE_CTRL_DEPTH 0x4006u
#define AE_CODE_MASK 0xF000u
#define AE_CODE_CONTROL 0x4000u
#define ACPI_SUCCESS(a) (!(a))
#define ACPI_FAILURE(a) (a)

union acpi_object {
    acpi_object_type type;
    struct { acpi_object_type type; u64 value; } integer;
    struct { acpi_object_type type; u32 length; char *pointer; } string;
    struct { acpi_object_type type; u32 length; u8 *pointer; } buffer;
    struct { acpi_object_type type; u32 count; union acpi_object *elements; } package;
    struct { acpi_object_type type; acpi_object_type actual_type; acpi_handle handle; } reference;
    struct { acpi_object_type type; u32 proc_id; acpi_io_address pblk_address; u32 pblk_length; } processor;
    struct { acpi_object_type type; u32 system_level; u32 resource_order; } power_resource;
};
struct acpi_object_list { u32 count; union acpi_object *pointer; };
struct acpi_buffer { acpi_size length; void *pointer; };
#define ACPI_FREE(p) kfree(p)
typedef acpi_status (*acpi_walk_callback)(acpi_handle object, u32 nesting_level, void *context, void **return_value);

/* include/linux/uuid.h guid_t, GUID_INIT */
#ifndef CIUKI_LINUXDRM_GUID_T
#define CIUKI_LINUXDRM_GUID_T
typedef struct { __u8 b[16]; } guid_t;
#define GUID_INIT(a, b, c, d0, d1, d2, d3, d4, d5, d6, d7)                                    \
    ((guid_t){{ (a) & 0xff, ((a) >> 8) & 0xff, ((a) >> 16) & 0xff, ((a) >> 24) & 0xff,          \
                (b) & 0xff, ((b) >> 8) & 0xff, (c) & 0xff, ((c) >> 8) & 0xff,                    \
                (d0), (d1), (d2), (d3), (d4), (d5), (d6), (d7) }})
#endif

/* include/acpi/acpi_bus.h: the enumerated device, reduced to what these
 * paths read. The layer owns one per kernel node, for the boot. */
#define LDRM_ACPI_IDS 6u
struct acpi_device {
    acpi_handle handle;
    struct fwnode_handle fwnode;
    unsigned index;                     /* the kernel node */
    const char *ids[LDRM_ACPI_IDS];     /* pnp ids: _HID, _CID..., LNXVIDEO */
    unsigned id_count;
    u64 bus_address;                    /* _ADR when pnp.type.bus_address */
    bool has_bus_address;
};
struct acpi_device_id { __u8 id[16]; unsigned long driver_data; __u32 cls, cls_msk; };
struct pnp_dev;

/* include/linux/acpi.h 600-604: acpi_is_video_device's capability bits */
#define ACPI_VIDEO_OUTPUT_SWITCHING 0x0001
#define ACPI_VIDEO_DEVICE_POSTING 0x0002
#define ACPI_VIDEO_ROM_AVAILABLE 0x0004
#define ACPI_VIDEO_BACKLIGHT 0x0008
#define ACPI_VIDEO_BACKLIGHT_FORCE_VENDOR 0x0010
#define ACPI_VIDEO_BACKLIGHT_FORCE_VIDEO 0x0020
#define ACPI_VIDEO_OUTPUT_SWITCHING_FORCE_VENDOR 0x0040
#define ACPI_VIDEO_OUTPUT_SWITCHING_FORCE_VIDEO 0x0080
#define ACPI_VIDEO_BACKLIGHT_DMI_VENDOR 0x0100
#define ACPI_VIDEO_BACKLIGHT_DMI_VIDEO 0x0200
#define ACPI_VIDEO_OUTPUT_SWITCHING_DMI_VENDOR 0x0400
#define ACPI_VIDEO_OUTPUT_SWITCHING_DMI_VIDEO 0x0800
#define ACPI_VIDEO_HID "LNXVIDEO"

acpi_status acpi_walk_namespace(acpi_object_type type, acpi_handle start_object, u32 max_depth,
                                acpi_walk_callback descending_callback, acpi_walk_callback ascending_callback,
                                void *context, void **return_value);
struct acpi_device *acpi_fetch_acpi_dev(acpi_handle handle);
int acpi_match_device_ids(struct acpi_device *device, const struct acpi_device_id *ids);
bool acpi_has_method(acpi_handle handle, char *name);
bool acpi_dev_found(const char *hid);
acpi_status acpi_get_name(acpi_handle handle, u32 name_type, struct acpi_buffer *ret_path_ptr);
long acpi_is_video_device(acpi_handle handle);
struct pci_dev *acpi_get_pci_dev(acpi_handle handle);
bool acpi_osi_is_win8(void);
extern char acpi_video_backlight_string[16];
static inline acpi_handle acpi_device_handle(struct acpi_device *adev) { return adev ? adev->handle : NULL; }
/* PCI companions (glue.c acpi_pci_find_companion: the companion of bus:devfn). */
struct acpi_device *ldrm_acpi_pci_companion(unsigned bus, unsigned devfn);
struct acpi_device *acpi_find_child_device(struct acpi_device *parent, u64 address, bool check_children);
struct fwnode_handle *acpi_fwnode_handle(struct acpi_device *adev);
/* drivers/acpi/property.c acpi_get_next_subnode over a companion's children */
struct fwnode_handle *ldrm_acpi_next_child_node(struct acpi_device *parent, struct fwnode_handle *child);
/* Evaluation (the kernel's ACPI worker) */
acpi_status acpi_evaluate_object(acpi_handle handle, acpi_string pathname, struct acpi_object_list *args,
                                 struct acpi_buffer *return_buffer);
union acpi_object *acpi_evaluate_dsm(acpi_handle handle, const guid_t *guid, u64 rev, u64 func,
                                     union acpi_object *argv4);
bool acpi_check_dsm(acpi_handle handle, const guid_t *guid, u64 rev, u64 funcs);
static inline union acpi_object *acpi_evaluate_dsm_typed(acpi_handle handle, const guid_t *guid, u64 rev, u64 func,
                                                         union acpi_object *argv4, acpi_object_type type)
{   /* include/acpi/acpi_bus.h 56-69 */
    union acpi_object *obj = acpi_evaluate_dsm(handle, guid, rev, func, argv4);
    if (obj && obj->type != type) { ACPI_FREE(obj); obj = NULL; }
    return obj;
}
acpi_status wmi_evaluate_method(const char *guid, u8 instance, u32 method_id, const struct acpi_buffer *in,
                                struct acpi_buffer *out);
/* drivers/pci/search.c pci_get_device over the kernel's PCI list (video_detect.c's
 * Portege R100 check): a layer-owned record, valid for the boot; pci_dev_put does
 * nothing for it. */
struct pci_dev *ldrm_acpi_pci_get_device(unsigned int vendor, unsigned int device, struct pci_dev *from);
#endif
