/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_NTIMAGE_H
#define CIUKI_NDIS_NTIMAGE_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "../../../sdk/pe/pe.h"
#include "flags.h"
#if defined(__i386__)
#define NDIS_STDCALL __attribute__((stdcall))
#define NDIS_FASTCALL __attribute__((fastcall))
#define NDIS_CDECL __attribute__((cdecl))
#else
/* Native-width builds are structural models, never x86 ABI evidence. */
#define NDIS_STDCALL
#define NDIS_FASTCALL
#define NDIS_CDECL
#endif
#define NDIS_NO_ORDINAL 0u
#define NDIS_IMAGE_LIMIT (4u * 1024u * 1024u)
enum ndis_abi { NDIS_ABI_STDCALL, NDIS_ABI_FASTCALL, NDIS_ABI_CDECL, NDIS_ABI_DATA };
enum ndis_export_kind { NDIS_FUNCTION, NDIS_DATA };
struct ndis_export {
    const char *module, *name;
    uint16_t ordinal, stack_bytes;
    enum ndis_abi abi;
    enum ndis_export_kind kind;
    uint32_t address;
    bool implemented;
};
const struct ndis_export *ndis_exports(size_t *);
/* Ordinal 0 means no reviewed NT5 ordinal mapping, never an inferred index. */
const struct ndis_export *ndis_export_find(const struct ndis_export *, size_t,
                                         const char *, const char *, uint16_t);
uint32_t ndis_export_address(const struct ndis_export *, const char **reason);
/* Counted UTF-16 view; no native-width UNICODE_STRING crosses the PE ABI. */
uint32_t ndis_routine_address(const struct ndis_export *, size_t, const uint16_t *, uint16_t bytes,
                             bool ndis_module);
uint32_t ndis_mm_get_system_routine_address(const uint16_t *, uint16_t);
uint32_t ndis_get_routine_address(const uint16_t *, uint16_t);
/* fx-ndis round 22 (lead decision 2): kernel export drivers (NVIDIA's
 * NVNRM.SYS and NVSNPU.SYS) are images a driver imports by module name.
 * Windows' loader (MiResolveImageReferences, ReactOS 0.4.15
 * ntoskrnl/mm/ARM3/sysldr.c) loads each missing one once from System32 or
 * System32\Drivers, resolves the importer's thunks against its export
 * directory and calls its DllInitialize(RegistryPath) when it exports one
 * (MmCallDllInitialize; a failure unloads it and fails the importer);
 * DriverEntry of an export driver is not called. Here they load into the
 * same isolated host as the driver that imports them; the set lists the
 * modules already loaded there, searched before the host's export table. */
#define NDIS_HOST_MODULES 16u /* eight distinct team miniports, IM/protocols and dependencies */
#define NDIS_MODULE_NAME 32u
struct ntimage;
struct ndis_module_set {
    unsigned count;
    struct { const struct ntimage *image; char name[NDIS_MODULE_NAME]; } module[NDIS_HOST_MODULES];
};
struct ntimage_platform {
    struct pe_ops memory;
    /* Prove private pinned pages at the actual execution VA: supervisor for
     * the old policy, owned user mappings for user_host. Staging may differ.
     * This is not a statement that the driver has DMA-safe access to it. */
    int (*resident)(void *, void *, uint32_t, uint32_t);
    void (*record)(void *, const char *file, const char *module, const char *symbol,
                   uint16_t ordinal, const char *reason);
    const struct ndis_export *exports;
    size_t export_count;
    uint32_t image_budget; /* already reserved from the common 4 MiB F6 budget */
    void (*scan_record)(void *, const char *file, uint32_t rva, const char *reason);
    /* ND14: the returned pointer is a supervisor staging view; base is the
     * distinct process execution VA. resident proves owned user mappings. */
    bool user_host;
    int (*user_import)(void *, const struct ndis_export *, uint32_t *address);
    struct ndis_flag_table *flag_table;
    struct ndis_flag_workspace *flag_workspace;
    int (*seal_code)(void *,const struct pe_image *);
    int (*discard_init)(void *,struct pe_image *);
    /* fx-ndis round 22: export drivers already loaded in this host (NULL:
     * none); every import of a module named here binds to its export. */
    const struct ndis_module_set *modules;
    const struct ndis_vxd_provider *vxd_provider; /* actual leased VM/socket owner, or absent */
};
struct ntimage {
    struct pe_image pe;
    struct pe_error error;
    struct pe_ops ops;
    struct ntimage_platform platform;
    const char *file; /* pinned caller-owned name */
    bool loaded, entered, quarantined, scanned, flags_prepared, init_discarded;
    uint32_t scan_rva;
    uint8_t hash[32];
};
int ntimage_load(struct ntimage *, const void *, uint32_t, const char *, const struct ntimage_platform *);
int ntimage_unload(struct ntimage *);
int ntimage_discard_init(struct ntimage *);
/* Executable code of this image or of an export driver in its module set
 * (fx-ndis round 22: the host's code). */
bool ntimage_executable(const struct ntimage *, uint32_t address);
/* fx-ndis round 22: module names are the upper-case base name (no folder)
 * of at most NDIS_MODULE_NAME-1 characters; 0 when not representable. */
int ndis_module_name(const char *file,char out[NDIS_MODULE_NAME]);
/* The address of an export of a loaded image, by name (case-sensitive, as
 * the NT loader compares) or, when name is NULL, by ordinal (biased by the
 * directory's Base). 0 and *why on: no export directory, no such export,
 * a forwarder (none of the pack's export drivers uses one; refused with
 * its reason rather than guessed), an RVA outside the image. */
int ntimage_export(const struct ntimage *,const char *name,uint16_t ordinal,uint32_t *address,const char **why);
/* DllInitialize/DllUnload of a loaded export driver, 0 when not exported. */
uint32_t ntimage_dll_initialize(const struct ntimage *);
uint32_t ntimage_dll_unload(const struct ntimage *);
/* Each imported module name of a raw PE file, in import-directory order,
 * read without loading it (bounded: 4,096 descriptors, 256-byte names). 0
 * when the file is no i386 PE, the directory is malformed or each() fails. */
int ntimage_dependencies(const void *file,uint32_t bytes,int (*each)(void *,const char *module),void *ctx);
/* The export drivers a root image needs, dependencies first (the order
 * Windows loads them and calls DllInitialize), excluding modules the host's
 * export table provides (NDIS.SYS, NTOSKRNL.EXE, HAL.DLL) and the root.
 * fetch(module) returns the module's file, which must stay valid until the
 * plan returns. Refusals (*why, the module in failed): module-not-found,
 * module-import-cycle, module-limit (more than NDIS_HOST_MODULES-1),
 * module-name, module-malformed. */
struct ndis_module_plan {
    unsigned count;
    char name[NDIS_HOST_MODULES][NDIS_MODULE_NAME];
    char failed[NDIS_MODULE_NAME];
};
int ndis_module_plan(const char *root,const void *file,uint32_t bytes,
                     int (*fetch)(void *,const char *module,const void **file,uint32_t *bytes),void *ctx,
                     struct ndis_module_plan *out,const char **why);
/* Add a loaded image under its module name; 0 when full, not loaded, or the
 * name is already present. */
int ndis_module_add(struct ndis_module_set *,const struct ntimage *,const char *name);
/* fx-ndis round 25: the export drivers' DllUnload when the driver unloads,
 * as Windows unloads a driver image (ReactOS 0.4.15 ntoskrnl/mm/ARM3/
 * sysldr.c MmUnloadSystemImage -> MiDereferenceImports ->
 * MiCallDllUnloadAndUnloadDll). Each image's imports are the host's export
 * drivers it imports, in import-directory order; a module's load count is
 * the number of loaded images importing it. When an image unloads, each of
 * its imports in order loses a reference; one reaching zero has its
 * DllUnload called (none exported: it stays loaded); on success it unloads
 * and its own imports are dereferenced the same way, depth first, before the
 * walk continues; a failure status keeps it loaded with its references.
 * Images are numbered 0..count-1 (the export drivers, as the host's module
 * set) and count (the driver, the walk's root). Pure bookkeeping: the caller
 * runs each DllUnload and reports its status. */
struct ndis_unload_walk {
    unsigned count,depth;
    uint8_t imports[NDIS_HOST_MODULES+1],import[NDIS_HOST_MODULES+1][NDIS_HOST_MODULES];
    uint8_t load_count[NDIS_HOST_MODULES];
    struct { uint8_t image,next; } frame[NDIS_HOST_MODULES+1];
    int pending;
    bool started,unloaded[NDIS_HOST_MODULES],kept[NDIS_HOST_MODULES];
    bool partial;                          /* round 32: a walk from a module (ndis_unload_walk_from) */
};
/* An empty walk over count export drivers (0 when count is over the host's
 * module limit). */
int ndis_unload_walk_init(struct ndis_unload_walk *,unsigned count);
/* Record that image imports module (0 when out of range, a self-import or
 * full; a repeated import is counted once). */
int ndis_unload_walk_import(struct ndis_unload_walk *,unsigned image,unsigned module);
/* The next export driver whose DllUnload must run (the root unloads on the
 * first call), or -1 when the walk is complete. exported(module) says
 * whether the module exports DllUnload. Not called again while one is
 * pending. */
int ndis_unload_walk_next(struct ndis_unload_walk *,bool (*exported)(void *,unsigned),void *);
/* The pending module's DllUnload status: success unloads it. */
int ndis_unload_walk_result(struct ndis_unload_walk *,bool success);
/* fx-ndis round 32 (hot binding): the graph follows images loaded into and
 * unloaded from a running host. grow: one more module slot (the root's
 * imports move up to the new root index). clear: slot module is empty again
 * (no imports, no importers, no outcome), for a removed image or before a
 * new image takes the slot; refused while another image imports it. from:
 * the next ndis_unload_walk_next calls walk from module (an image unloading
 * alone, which nothing imports: a protocol driver leaving a running host),
 * dereferencing its imports as the root's are at the driver's unload; when
 * that walk completes the graph accepts imports and walks again. All 0 when
 * refused (a walk in progress, out of range). */
int ndis_unload_walk_grow(struct ndis_unload_walk *);
int ndis_unload_walk_clear(struct ndis_unload_walk *,unsigned module);
int ndis_unload_walk_from(struct ndis_unload_walk *,unsigned module);
/* Production gate is deliberately closed until ND12 independent exception,
 * nonreturn watchdog and per-profile fence evidence are cross-reviewed. */
bool ndis_execution_available(void);
int ntimage_enter(struct ntimage *, uint32_t driver_object, uint32_t registry_path);
#endif
