/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_VXD_H
#define CIUKI_NDIS_VXD_H
/* fx-ndis round 33: Windows 9x network VxDs (LE, le.h) in the isolated NDIS
 * host. A VxD reaches other VxDs' services through dynamic links: INT 20h
 * followed by a doubleword holding the device ID (high word), the service
 * number (low 15 bits) and, in bit 15, the VxDJmp form. VMM resolves a link
 * the first time it executes and replaces its six bytes with an indirect
 * call (VxDCall) or jump (VxDJmp) through the service table (Russinovich
 * and Cogswell, "Examining VxD Service Hooking", Dr. Dobb's Journal, May
 * 1996; Microsoft Windows 3.1 DDK Virtual Device Adaptation Guide, VMMcall/
 * VxDcall; Ralf Brown's Interrupt List 61, INT 20h tables 01265-01294).
 *
 * The NDIS device (0028h) services are numbered as the Windows 98 SE
 * NDIS.VXD's own DDB service table orders them; vxd.c's table names each
 * from that file: a service whose table entry reaches the same code as the
 * NDIS.SYS export NDIS.VXD registers for PE drivers (_PELDR_AddExportTable)
 * is that export (98 of 162), the rest carry the names of Ralf Brown's table
 * 01292 (services 00h-49h; 28 of them agree with the export names). The
 * calling convention of a shared service is the export's (stdcall, as NT);
 * service 00h (NdisGetVersion) is register-based (CF clear, EAX version).
 *
 * vxd_convert turns a VxD whose every referenced link the host serves into a
 * PE32 native image in memory, so the production NT-image path
 * (ntimage_load: relocation to the host's user VA, import binding, flag
 * sites, code seal, containment) loads it as it loads a .sys miniport. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "le.h"

#define VXD_DEVICE_VMM 0x0001u
#define VXD_DEVICE_NDIS 0x0028u
#define VXD_NDIS_SERVICES 162u            /* Windows 98 SE NDIS.VXD DDB_Service_Table_Size */
#define VXD_SYS_DYNAMIC_DEVICE_INIT 0x1Bu  /* Windows 95/98 DDK VMM.H control messages */
#define VXD_SYS_DYNAMIC_DEVICE_EXIT 0x1Cu
#define VXD_PREFERRED_BASE 0x00010000u
#define VXD_MISSING_MAX 8u

enum vxd_service_kind {
    VXD_UNKNOWN,
    VXD_REGISTER,   /* register convention, served by an in-image routine identical to NDIS.VXD's */
    VXD_TRIVIAL,    /* NDIS.VXD's own code is a bare return: served by the same return in the image */
    VXD_SHARED,     /* same code as the NDIS.SYS export of that name: bound to the host's export */
    VXD_OWN,        /* NDIS.VXD code of its own (Windows 9x VxD ABI): not served yet */
};
struct vxd_service {
    uint16_t number;
    uint8_t kind;
    uint8_t mac;        /* NDIS 3.0 MAC/protocol interface (full MAC drivers, not miniports) */
    const char *name;   /* NULL: neither source names it */
};
/* The NDIS service, NULL for another device or an out-of-table number. */
const struct vxd_service *vxd_ndis_service(uint16_t number);
/* The actual host import for a service: a shared NT export or a private
 * full-MAC mediation name. NULL when it needs another VxD implementation. */
const char *vxd_ndis_host_export(uint16_t number);
/* CIUKIVXD provider names for register-convention services. */
const char *vxd_register_host_export(uint16_t device,uint16_t service);
/* The device's name from Ralf Brown's VxD tables, NULL when unknown. */
const char *vxd_device_name(uint16_t device);

struct vxd_missing {
    uint16_t device, service;
    const char *name;    /* service name or NULL */
    const char *reason;  /* vxd-device-not-provided, vxd-ndis-mac-interface, vxd-ndis-vxd-abi, vxd-ndis-not-implemented, vxd-ndis-unknown-service */
};
struct vxd_census {
    char module[9], ddb_name[9];
    uint16_t ddk_version;
    bool dynamic;                 /* module type 38000h (dynamically loadable) */
    unsigned sites, links;        /* INT 20h sites; distinct device:service links */
    unsigned referenced;          /* links some code reaches */
    unsigned imported, in_image;  /* referenced links bound to host exports / served by in-image routines */
    unsigned trapped;             /* unreferenced, unserved links: their sites trap if ever run */
    bool ndis_mac;                /* NdisRegisterMac (0028:0033) is referenced: an NDIS 3 full MAC driver */
    unsigned missing;             /* referenced links the host does not serve */
    struct vxd_missing first[VXD_MISSING_MAX];
};
/* The host's export of a shared service: 1 when module!name is implemented. */
typedef int (*vxd_served)(void *, const char *module, const char *name);
struct vxd_allocator {
    void *context;
    void *(*allocate)(void *, uint32_t bytes);   /* zeroed or not; vxd fills what it uses */
    void (*release)(void *, void *, uint32_t bytes);
};
/* Census only (the Control Panel's install check): parse, lay out, find the
 * links, decide which are served. 1 when the file is a well-formed VxD
 * (census filled); 0 and *why otherwise. */
int vxd_check(const void *file, uint32_t bytes, vxd_served served, void *ctx, const struct vxd_allocator *,
              struct vxd_census *, const char **why);
/* The PE32 image of a dynamic VxD whose referenced links are all served. Static
 * VxDs require the separate original boot/System VM provider, and refuse with
 * vxd-static-boot-provider-required. *pe is the
 * allocator's buffer of *pe_bytes bytes (release it with vxd_release). 0 and
 * *why (vxd-links-not-provided when census->missing) otherwise. */
int vxd_convert(const void *file, uint32_t bytes, vxd_served served, void *ctx, const struct vxd_allocator *,
                uint8_t **pe, uint32_t *pe_bytes, struct vxd_census *, const char **why);
void vxd_release(const struct vxd_allocator *, uint8_t *pe, uint32_t pe_bytes);
/* The routine RVAs of a converted image (vxd_convert's layout): the
 * DriverEntry routine (Sys_Dynamic_Device_Init through Control_Proc) and the
 * DriverUnload routine (Sys_Dynamic_Device_Exit) it stores in the
 * DRIVER_OBJECT. 0 when pe is not a converted VxD. */
int vxd_routines(const uint8_t *pe, uint32_t pe_bytes, uint32_t *entry_rva, uint32_t *exit_rva);
/* Before relocation/sealing only: dynamic Control_Proc receives the actual
 * System VM handle and its saved client, supplied by a live native owner. */
int vxd_client_context(uint8_t *pe,uint32_t bytes,uint32_t handle,uint32_t client);
#endif
