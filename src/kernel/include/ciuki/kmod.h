/* Loadable kernel driver modules: the Windows 98 dynamic VxD model
 * (docs/design/kernel-modules.md, fx-kmod; KM1-KM18). Kernel internal: no
 * part of this header is user ABI. The user ABI changes only for Device
 * Manager (abi.h ciuki_driver_catalog / ciuki_driver_control, KM13).
 *
 * Layout of this header:
 *   1. export markers (KM4), shared with every module-facing header;
 *   2. the module descriptor and .ckm.meta records (KM2, KM3);
 *   3. the generated tables: exports, schemas, manifest (KM4, KM7);
 *   4. the ELF loader core, pure and hosted-testable (KM5, KM9 steps 6-11);
 *   5. lifecycle: load, bindings, entries, unbind, release (KM8-KM10);
 *   6. module records and fault attribution (KM12);
 *   7. memory: module band, run protection, retired runs (KM6);
 *   8. platform hooks (kmod_platform.c in the kernel, fakes in host tests).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_KMOD_H
#define CIUKI_KMOD_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* ---- 1. Export markers (KM4): see <ciuki/ckm_export.h> ---------------- */
#include <ciuki/ckm_export.h>
#include <ciuki/ledger.h>          /* enum mm_owner: the checked free's exact prototype */

/* ---- 2. Descriptor and declarative records ----------------------------- */
#define CKM_MAGIC         0x314D4B43u  /* "CKM1" */
#define CKM_CONTRACT      1u
#define CKM_PROVIDERS_MAX 8u
#define CKM_NAME_BYTES    13u          /* 8.3 + NUL */
#define CKM_ID_BYTES      16u          /* provider ID, 1..15 chars of the DM8 key grammar */
#define CKM_DISPLAY_NAME_BYTES 48u     /* Device Manager name, at most 47 chars */
/* A declared attempt leaf, at most 35 chars: the DM8 keyed-leaf grammar
 * "accel-<id, 1-15>-<vvvv>-<dddd>.cfg" (attempt.c display_attempt_key_path)
 * and the 3D owners' "accel-3d-<owner>-<vvvv>-%04x.cfg" keys (fx-kmod K2:
 * accel-3d-vmwaresvga-15ad-%04x.cfg is 33 chars; 32 bytes refused it). */
#define CKM_ATTEMPT_FILE_BYTES 36u
#define CKM_ATTEMPT_FILES 3u           /* == DISPLAY_ATTEMPT_FILES */
#define CKM_VERSION_NAME_BYTES 60u     /* .ckm.versions record name field */
enum ckm_class { CKM_DISPLAY = 1, CKM_AUDIO = 2, CKM_NET = 3, CKM_ADDIN = 4 };
#define CKM_CLASSES 5u                 /* kernel-private provider classes */

struct ckm_provider {
    uint32_t class;                 /* equals the module's class */
    uint32_t meta;                  /* its record among the module's manifest providers */
    const void *ops;                /* the class schema, inside the read-only run */
};
struct ckm_module_info {            /* section .ckm.info, symbol ckm_module */
    uint32_t magic, size, contract;
    uint32_t exports_version;       /* KM4 whole-table version built against */
    uint32_t layout_version;        /* KM4 ckm_layout: these structs and the class schemas */
    char name[CKM_NAME_BYTES];      /* 8.3 file name; equals the manifest record */
    int (*init)(void);              /* NULL, or 0 / -errno */
    void (*exit)(void);             /* required when init is set; KM10 step 9 */
    uint32_t provider_count;        /* 1..CKM_PROVIDERS_MAX; equals the manifest */
    const struct ckm_provider *providers;
};
/* The descriptor as the i686 module lays it out. The loader reads relocated
 * fields at these offsets (host fixtures run on 64-bit hosts). */
#define CKM_INFO_OFF_MAGIC      0u
#define CKM_INFO_OFF_SIZE       4u
#define CKM_INFO_OFF_CONTRACT   8u
#define CKM_INFO_OFF_EXPORTS    12u
#define CKM_INFO_OFF_LAYOUT     16u
#define CKM_INFO_OFF_NAME       20u
#define CKM_INFO_OFF_INIT       36u
#define CKM_INFO_OFF_EXIT       40u
#define CKM_INFO_OFF_COUNT      44u
#define CKM_INFO_OFF_PROVIDERS  48u
#define CKM_INFO_BYTES          52u
#define CKM_PROVIDER_BYTES      12u
#define CKM_PROVIDER_OFF_CLASS  0u
#define CKM_PROVIDER_OFF_META   4u
#define CKM_PROVIDER_OFF_OPS    8u
#if !__STDC_HOSTED__ || defined(__i386__)
_Static_assert(sizeof(struct ckm_module_info) == CKM_INFO_BYTES, "ckm_module_info i686 size");
_Static_assert(__builtin_offsetof(struct ckm_module_info, init) == CKM_INFO_OFF_INIT, "ckm init");
_Static_assert(__builtin_offsetof(struct ckm_module_info, providers) == CKM_INFO_OFF_PROVIDERS, "ckm providers");
_Static_assert(sizeof(struct ckm_provider) == CKM_PROVIDER_BYTES, "ckm_provider i686 size");
#endif

/* .ckm.meta (non-allocated in the shipped module; KM2). Fixed 192-byte
 * records, strings inline, no pointers: the build parses them without
 * relocations and copies them into the manifest. Kinds: */
#define CKM_META_PROVIDER  1u
#define CKM_META_PCI       2u
#define CKM_META_ISAPNP    3u
#define CKM_META_COMPANION 4u
#define CKM_META_BYTES     192u
#define CKM_ANY16          0xFFFFu
struct ckm_meta_provider {          /* kind CKM_META_PROVIDER */
    uint32_t kind, index;           /* index: the provider's position in ckm_module_info.providers */
    uint32_t class_id, framebuffer_bar;  /* framebuffer_bar: display owns() BAR before the load */
    char id[CKM_ID_BYTES];
    char name[CKM_DISPLAY_NAME_BYTES];
    char attempt_files[CKM_ATTEMPT_FILES][CKM_ATTEMPT_FILE_BYTES];
    uint32_t attempt_3d_mask;       /* fx-kmod K2: the record ends here (192 bytes; K1's reserved[3] became leaf bytes) */
};
/* Display PCI records may name the framebuffer BAR of their device when it
 * differs from the provider's (fx-xddxinteg round 4: the X.Org Cirrus DDX's
 * framebuffer_bar_for; upstream lg_driver.c 492-499: the Laguna GD5462,
 * GD5464 and GD5464BD decode the frame in BAR 1, the GD5465 and the Alpine
 * chips in BAR 0). The registry's stub
 * owns() reads it before the load; the class verify (KM9 step 15.1) proves
 * the loaded driver's framebuffer_bar_for agrees. */
#define CKM_FB_BAR_PROVIDER 0u      /* the provider's framebuffer_bar */
#define CKM_FB_BAR(n) ((uint8_t)((n) + 1u))   /* BAR n, 0..5 */
struct ckm_meta_device {            /* kind CKM_META_PCI or CKM_META_ISAPNP */
    uint32_t kind, provider;        /* provider: index within the module */
    uint16_t vendor, device;        /* PCI vendor/device; ISA PnP: EISA vendor (compressed) / product */
    uint16_t subvendor, subdevice;  /* CKM_ANY16: any */
    uint8_t class_code, class_mask, subclass, subclass_mask, prog_if, prog_if_mask;
    uint8_t framebuffer_bar;        /* display PCI only: CKM_FB_BAR_PROVIDER or CKM_FB_BAR(n) */
    uint8_t reserved8[1];
    uint32_t reserved[42];
};
struct ckm_meta_companion {         /* kind CKM_META_COMPANION (KM8) */
    uint32_t kind, provider;
    uint16_t master_vendor, master_device, sub_vendor, sub_device;
    uint8_t fn_first, fn_last;      /* subordinate function range on the master's bus/device */
    uint8_t reserved8[2];
    uint32_t reserved[43];
};
_Static_assert(sizeof(struct ckm_meta_provider) == CKM_META_BYTES, "meta provider record");
_Static_assert(sizeof(struct ckm_meta_device) == CKM_META_BYTES, "meta device record");
_Static_assert(sizeof(struct ckm_meta_companion) == CKM_META_BYTES, "meta companion record");

/* Declaration macros for a module's own source (one translation unit per
 * module, drivers/<family>/module.c). `used` keeps each record; the build
 * moves .ckm.meta out of the allocated image. */
#define CKM__META(tag) __attribute__((used, section(".ckm.meta"), aligned(4))) static const
#define CKM_PROVIDER(tag, ...) CKM__META(tag) struct ckm_meta_provider ckm_meta_provider_##tag = \
    { .kind = CKM_META_PROVIDER, __VA_ARGS__ }
#define CKM_PCI_IDS(tag, ...) CKM__META(tag) struct ckm_meta_device ckm_meta_pci_##tag[] = { __VA_ARGS__ }
#define CKM_PCI_ID(provider_, vendor_, device_, class_, class_mask_) \
    { .kind = CKM_META_PCI, .provider = (provider_), .vendor = (vendor_), .device = (device_), \
      .subvendor = CKM_ANY16, .subdevice = CKM_ANY16, .class_code = (class_), .class_mask = (class_mask_) }
/* A display PCI id whose device decodes its framebuffer in BAR `bar_` instead of the provider's. */
#define CKM_PCI_ID_BAR(provider_, vendor_, device_, class_, class_mask_, bar_) \
    { .kind = CKM_META_PCI, .provider = (provider_), .vendor = (vendor_), .device = (device_), \
      .subvendor = CKM_ANY16, .subdevice = CKM_ANY16, .class_code = (class_), .class_mask = (class_mask_), \
      .framebuffer_bar = CKM_FB_BAR(bar_) }
#define CKM_ISAPNP_IDS(tag, ...) CKM__META(tag) struct ckm_meta_device ckm_meta_isapnp_##tag[] = { __VA_ARGS__ }
#define CKM_ISAPNP_ID(provider_, vendor_, product_) \
    { .kind = CKM_META_ISAPNP, .provider = (provider_), .vendor = (vendor_), .device = (product_), \
      .subvendor = CKM_ANY16, .subdevice = CKM_ANY16 }
#define CKM_COMPANION(tag, ...) CKM__META(tag) struct ckm_meta_companion ckm_meta_companion_##tag[] = { __VA_ARGS__ }
/* The one entry: `CKM_MODULE(...)` defines `ckm_module` in .ckm.info. */
#define CKM_MODULE __attribute__((used, section(".ckm.info"), aligned(4))) const struct ckm_module_info ckm_module

/* .ckm.versions (non-allocated): imports with names shorter than 60 bytes
 * (Linux __versions). Longer names use .ckm.versions_ext: repeated LE u32
 * version + full NUL-terminated name, no padding, strictly name-sorted.
 * No C struct overlays the variable-length or potentially unaligned data. */
struct ckm_version_record {
    uint32_t version;
    char name[CKM_VERSION_NAME_BYTES];
};
_Static_assert(sizeof(struct ckm_version_record) == 64, "ckm.versions record");

/* ---- 3. Generated tables (the .c units in build/f0/kmod-generated) -------
 * kmod_exports.c: name-sorted, unique; addr is the symbol (or its
 * CKM_EXPORT_AS replacement); kind tells code from data. */
#define CKM_EXPORT_CODE 1u
#define CKM_EXPORT_DATA 2u
struct ckm_export {
    const char *name;
    const void *addr;
    uint32_t version;
    uint32_t kind;
};
extern const struct ckm_export kmod_exports[];
extern const uint32_t kmod_exports_count;
extern const uint32_t kmod_exports_version, kmod_layout_version;

/* kmod_schemas.c: for each schema, its pointer members (KM4 step 3, KM9 step
 * 11). Offsets and sizes are i686. A CKM_FIELD_ARRAY member's element count
 * is the integer member at count_offset (count_size 1, 2 or 4 bytes); an
 * inline array of pointers is emitted as one field per element. */
#define CKM_FIELD_CODE   1u   /* NULL, module text, or an exported kernel function */
#define CKM_FIELD_STRING 2u   /* NULL, or a NUL-terminated string inside the RO run */
#define CKM_FIELD_DATA   3u   /* NULL, or one object of elem_size inside the RO run */
#define CKM_FIELD_ARRAY  4u   /* NULL (count 0), or count objects of elem_size inside the RO run */
#define CKM_FIELD_U32    5u   /* a 4-byte integer member of a schema ROOT, by name: the loader
                               * compares e.g. attempt_3d_mask and framebuffer_bar with the manifest */
#define CKM_SCHEMA_NONE  0xFFFFu
struct ckm_schema_field {
    const char *name;
    uint32_t offset, elem_size, count_offset;
    uint16_t kind, schema;          /* schema: the pointee's schema index, or CKM_SCHEMA_NONE */
    uint16_t count_size, reserved;
};
struct ckm_schema {
    const char *name;
    uint32_t size, align, field_count;
    const struct ckm_schema_field *fields;
};
extern const struct ckm_schema kmod_schemas[];
extern const uint32_t kmod_schema_count;
extern const uint16_t kmod_class_schema[CKM_CLASSES];   /* class -> schema, or CKM_SCHEMA_NONE */
#define CKM_SCHEMA_DEPTH 4u

/* kmod_manifest.c: one blob in the .kmod_manifest output section (KM7,
 * linker.ld), between __kmod_manifest_start and __kmod_manifest_end.
 * Little-endian, every table 4-byte aligned; scripts/kmod_build.py packs
 * the same layout (tests/host/kmod_manifest_test checks both sides). */
#define KMOD_MANIFEST_MAGIC   0x314D4D4Bu  /* "KMM1" */
#define KMOD_MANIFEST_VERSION 1u
struct kmod_manifest_header {
    uint32_t magic, version, size;
    uint32_t module_count, provider_count, device_count, companion_count;
    uint32_t exports_version, layout_version;
    uint32_t module_offset, provider_offset, device_offset, companion_offset;
    uint32_t reserved[3];
};
struct kmod_manifest_module {
    char name[16];                  /* 8.3, upper case, NUL-padded */
    uint32_t class_id;
    uint32_t file_size;
    uint8_t sha256[32];
    uint32_t ro_pages, rw_pages;
    uint32_t first_provider, provider_count;
    uint32_t first_device, device_count;
    uint32_t first_companion, companion_count;
};
struct kmod_manifest_provider {
    char id[CKM_ID_BYTES];
    char name[CKM_DISPLAY_NAME_BYTES];
    char attempt_files[CKM_ATTEMPT_FILES][CKM_ATTEMPT_FILE_BYTES];
    uint32_t class_id, module, index, framebuffer_bar, attempt_3d_mask;
};
struct kmod_manifest_device {
    uint32_t kind;                  /* CKM_META_PCI or CKM_META_ISAPNP */
    uint32_t provider;              /* manifest provider index (KM8 policy) */
    uint16_t vendor, device, subvendor, subdevice;
    uint8_t class_code, class_mask, subclass, subclass_mask, prog_if, prog_if_mask;
    uint8_t framebuffer_bar;        /* the meta record's: CKM_FB_BAR_PROVIDER or CKM_FB_BAR(n) */
    uint8_t reserved[1];
};
struct kmod_manifest_companion {
    uint32_t provider;              /* manifest provider index */
    uint16_t master_vendor, master_device, sub_vendor, sub_device;
    uint8_t fn_first, fn_last, reserved[2];
};
_Static_assert(sizeof(struct kmod_manifest_header) == 64, "manifest header");
_Static_assert(sizeof(struct kmod_manifest_module) == 88, "manifest module");
_Static_assert(sizeof(struct kmod_manifest_provider) == 192, "manifest provider");
_Static_assert(sizeof(struct kmod_manifest_device) == 24, "manifest device");
_Static_assert(sizeof(struct kmod_manifest_companion) == 16, "manifest companion");
/* A validated view of a manifest blob. kmod_manifest_parse checks magic,
 * version, size, counts, table bounds and cross references (each module's
 * ranges, each provider's module, each device's provider) with checked
 * arithmetic; false leaves *out zeroed. */
struct kmod_manifest {
    const struct kmod_manifest_header *header;
    const struct kmod_manifest_module *modules;
    const struct kmod_manifest_provider *providers;
    const struct kmod_manifest_device *devices;
    const struct kmod_manifest_companion *companions;
};
bool kmod_manifest_parse(const void *blob, size_t bytes, struct kmod_manifest *out);
/* The running kernel's manifest (parsed once at kmod_init; empty when the
 * section is absent or invalid, which is logged). */
const struct kmod_manifest *kmod_manifest(void);
/* Manifest lookups. -1 when absent. */
int kmod_manifest_module_find(const struct kmod_manifest *, const char *name);
int kmod_manifest_provider_find(const struct kmod_manifest *, unsigned class_id, const char *id);

/* ---- 4. ELF loader core (core/kmod_elf.c) -------------------------------
 * Pure: no allocation, no I/O, no logging. Addresses are i686 virtual
 * addresses (uint32_t); buffers are where the bytes are written (equal to
 * the addresses in the kernel, separate in host tests). */
enum kmod_reason {
    KMOD_OK = 0,
    KMOD_R_SAFE_MODE, KMOD_R_CLASS_SKIPPED, KMOD_R_POLICY, KMOD_R_ASD_SKIPPED,
    KMOD_R_ATTEMPT_MARKER, KMOD_R_MEMORY, KMOD_R_FILE_OPEN, KMOD_R_FILE_SIZE,
    KMOD_R_FILE_READ, KMOD_R_HASH, KMOD_R_ELF_HEADER, KMOD_R_ELF_SECTION,
    KMOD_R_ELF_SYMBOL, KMOD_R_WX_SECTION, KMOD_R_DESCRIPTOR, KMOD_R_IMPORT_MISSING,
    KMOD_R_IMPORT_VERSION, KMOD_R_LAYOUT, KMOD_R_RELOCATION_TYPE, KMOD_R_RELOCATION_RANGE,
    KMOD_R_CONTRACT, KMOD_R_EXPORTS_VERSION, KMOD_R_LAYOUT_VERSION, KMOD_R_PROVIDER,
    KMOD_R_SCHEMA, KMOD_R_META, KMOD_R_CHECKPOINT, KMOD_R_INIT, KMOD_R_VOLUME_NOT_READY,
    KMOD_R_DEFUNCT, KMOD_R_UNKNOWN_MODULE, KMOD_R_BUSY, KMOD_R_NOT_BOUND,
    KMOD_REASONS
};
const char *kmod_reason_name(enum kmod_reason);   /* the fixed `reason=` value */
struct kmod_error {
    enum kmod_reason reason;
    int error;                      /* -errno where one applies */
    uint32_t type;                  /* relocation type for KMOD_R_RELOCATION_TYPE */
    char symbol[CKM_VERSION_NAME_BYTES];  /* first import_missing / import_version name, bounded diagnostic copy */
    char field[32];                 /* schema / meta / elf: the field or section */
    unsigned missing;               /* import_missing: how many imports were unresolved */
};

#define KMOD_ELF_SECTIONS_MAX 256u
#define KMOD_MISSING_REPORT 16u
/* Placement of one allocated section. */
struct kmod_section_place {
    uint8_t run;                    /* 0 not placed, 1 RO, 2 RW */
    uint32_t offset;                /* within its run */
};
struct kmod_elf {
    const uint8_t *file;
    uint32_t size;
    uint32_t shnum, shstrndx, symtab, strtab, versions, info;
    uint32_t versions_ext;          /* optional full-name version section */
    uint32_t symbols;               /* symbol count */
    uint32_t descriptor_symbol, descriptor_offset;  /* within .ckm.info's section */
    uint32_t ro_bytes, text_bytes, rw_bytes;        /* text first in the RO run */
    uint32_t ro_pages, rw_pages;
    uint32_t imports, relocations;
    struct kmod_section_place place[KMOD_ELF_SECTIONS_MAX];
};
/* Export lookup: by name (binary search over kmod_exports by default). */
typedef const struct ckm_export *(*kmod_export_lookup_fn)(const char *name, void *ctx);
const struct ckm_export *kmod_export_find(const char *name, void *ctx);  /* kmod_exports[] */
/* Steps 6 and 7: header, sections, strings, symbols, KM2 rules, layout and
 * the descriptor symbol. */
int kmod_elf_check(const uint8_t *file, uint32_t size, struct kmod_elf *elf, struct kmod_error *err);
/* Step 8: resolve and version-check every import; every unresolved import
 * is counted (the first KMOD_MISSING_REPORT reported through `report`). */
int kmod_elf_imports(struct kmod_elf *elf, kmod_export_lookup_fn lookup, void *ctx,
                     void (*report)(const char *symbol, enum kmod_reason, void *), void *report_ctx,
                     struct kmod_error *err);
/* Step 10: copy sections, zero bss, apply relocations. ro_va/rw_va are the
 * run addresses; ro_buf/rw_buf hold ro_pages/rw_pages * 4096 bytes. */
int kmod_elf_place(const struct kmod_elf *elf, uint32_t ro_va, uint8_t *ro_buf,
                   uint32_t rw_va, uint8_t *rw_buf, kmod_export_lookup_fn lookup, void *ctx,
                   struct kmod_error *err);
/* Step 11: the relocated descriptor against its runs, the schema table and
 * the manifest (no module code runs). `exported_code` tells whether a code
 * pointer is an exported kernel function. Fills *info with host copies of
 * the validated scalar fields. */
struct kmod_info_copy {
    uint32_t init, exit, providers, provider_count;
    uint32_t provider_ops[CKM_PROVIDERS_MAX];
    char name[CKM_NAME_BYTES];
};
struct kmod_validate_ctx {
    const struct kmod_manifest *manifest;
    unsigned module;                /* manifest module index */
    uint32_t ro_va, rw_va;
    const uint8_t *ro_buf;          /* the RO run as relocated */
    const struct ckm_schema *schemas;
    uint32_t schema_count;
    const uint16_t *class_schema;
    uint32_t exports_version, layout_version;
    bool (*exported_code)(uint32_t address, void *ctx);
    void *ctx;
};
int kmod_elf_validate(const struct kmod_elf *elf, const struct kmod_validate_ctx *v,
                      struct kmod_info_copy *info, struct kmod_error *err);

/* ---- 5. Lifecycle (core/kmod.c) ----------------------------------------- */
/* A device a binding is for. */
#define KMOD_DEVICE_PCI    1u
#define KMOD_DEVICE_ISAPNP 2u
/* fx-kmod K2: the Device Manager control request (kmod_request.c) accepts a
 * listed device of every bus, as Windows 98 Device Manager does. Two kinds
 * that no binding ever holds: CLASS is the loader's accelerator record
 * (CIUKI_DEVICE_ACCELERATOR_ID), which stands for every binding of the class
 * named in .bus (CKM_DISPLAY); OTHER is any other listed device the hardware
 * profile governs (a legacy port, a USB device, the SB16), whose built-in
 * driver reads the persisted setting at the next start. */
#define KMOD_DEVICE_CLASS  3u
#define KMOD_DEVICE_OTHER  4u
#define KMOD_DEVICE_CM     5u /* enumerator-backed NDIS node, not a PCI BDF */
struct kmod_device {
    uint32_t kind;
    uint8_t bus, dev, fn, reserved;
    uint16_t vendor, device;        /* PCI ids, or EISA vendor/product */
};
/* Binding handles are {index, generation} (KM10.3). Index KMOD_BINDINGS_MAX
 * with generation 0 is the null handle. */
#define KMOD_BINDINGS_MAX 32u
#define KMOD_MODULES_MAX  24u
struct kmod_binding { uint32_t index, generation; };
#define KMOD_BINDING_NONE ((struct kmod_binding){ KMOD_BINDINGS_MAX, 0 })
enum kmod_module_state { KMOD_FREE, KMOD_LOADING, KMOD_LIVE, KMOD_GOING, KMOD_RELEASED, KMOD_DEFUNCT };
enum kmod_binding_state { KMOD_B_FREE, KMOD_B_PENDING, KMOD_B_BOUND, KMOD_B_STOPPING,
                          KMOD_B_QUARANTINED, KMOD_B_ENDED };
/* Who runs a load: the attempt context recorded in the CKA1 entry (KM11). */
#define KMOD_CONTEXT_DRIVERS_INIT 1u
#define KMOD_CONTEXT_WORKER       2u
#define KMOD_CONTEXT_DISPLAY      3u   /* the display marker worker (DM8 key) */
/* KM8/KM9: admit, attempt (display: already begun by the marker worker),
 * load, init and hand back one PENDING binding for `provider` (a manifest
 * provider index) on `dev`. *ops receives the provider's class schema
 * pointer (module RO memory) for the subsystem. Returns 0 or -errno with
 * *err filled; on refusal the device keeps its class fallback. A module
 * already LIVE is reused (KM8 "Duplicates"). Task context, may sleep. */
int kmod_bind(uint32_t provider, const struct kmod_device *dev, uint32_t context,
              struct kmod_binding *out, const void **ops, struct kmod_error *err);
/* The subsystem retained the provider (commit) or did not (reject). A
 * module with no binding left after a reject is released (KM9 step 16). */
void kmod_binding_commit(struct kmod_binding);
void kmod_binding_reject(struct kmod_binding, const char *reason);
/* Audio/network: the binding's activation returned (KM11): CLEAR the
 * device-keyed attempt and hand the class bracket back. Display clears its
 * DM8 marker itself. Idempotent; reject also clears. */
void kmod_binding_activated(struct kmod_binding);
/* Unlocked entries into provider code (drm_dev_enter/exit). Never waits. */
bool kmod_enter(struct kmod_binding);
void kmod_leave(struct kmod_binding);
/* True when the handle names a live binding (PENDING, BOUND, STOPPING or
 * QUARANTINED) of this generation. */
bool kmod_binding_valid(struct kmod_binding);
enum kmod_binding_state kmod_binding_state(struct kmod_binding);
/* Module index (manifest) and provider index of a binding, -1 when stale. */
int kmod_binding_module(struct kmod_binding);
int kmod_binding_provider(struct kmod_binding);
/* Class unbind operations, registered by each subsystem (KM10.4). The
 * kmod worker calls them in order; refusal reasons are static labels. */
enum kmod_trigger { KMOD_TRIGGER_DISABLE = 1, KMOD_TRIGGER_REMOVE, KMOD_TRIGGER_OVERRIDE,
                    KMOD_TRIGGER_POLICY, KMOD_TRIGGER_OWNER };
const char *kmod_trigger_name(enum kmod_trigger);
#define KMOD_FENCE_OK      0       /* fenced; the class may already be past step 4's commit point */
#define KMOD_FENCE_REFUSED 1       /* reversible refusal: the class undid itself */
struct kmod_class_ops {
    /* KM9 step 15.1, the first module code of a load (after protect,
     * publish and the checkpoint): behavioural agreement with the
     * manifest, e.g. display companion() on every display function of the
     * slot. 0, or -1 with *field ("companion"): the load is refused with
     * `meta field=<field>` and no exit runs. NULL: nothing to check. */
    int (*verify)(uint32_t provider, const void *ops, const struct kmod_device *, const char **field);
    /* Step 1, no side effect: 0, or 1 with *reason (busy_*). */
    int (*query)(struct kmod_binding, const char **reason);
    /* Step 3, reversible. Before its first irreversible call into module
     * code the class calls kmod_unbind_commit_point (record + checkpoint).
     * KMOD_FENCE_REFUSED: undone, *reason set (busy_change). */
    int (*fence)(struct kmod_binding, const char **reason);
    /* Step 4, after the commit point: stop the device and release its
     * resources (interrupts, timers, tasks/work, claims, remove). 0, or
     * -errno with *reason (stop, handback, retained_on_free); on failure
     * the class has quarantined the device. */
    int (*stop)(struct kmod_binding, const char **reason);
    /* Step 5: clear every retained pointer of the 10.7.1 class table. */
    void (*clear)(struct kmod_binding);
    /* Slot check (10.7 rule 2): retained slots pointing into [lo, hi). */
    unsigned (*slot_references)(uint32_t lo, uint32_t hi);
    /* Run the class's selection again for `dev` (Enable, a driver
     * override, LOAD_MODULE, KM10.2/KM10.9). Worker context. 0 or -errno. */
    int (*rebind)(const struct kmod_device *, struct kmod_error *);
};
void kmod_class_register(unsigned class_id, const struct kmod_class_ops *);
/* Called by a class fence/stop just before its first irreversible call
 * into module code: writes `[kmod] unbind` and runs blackbox_checkpoint()
 * once per unbind (KM10.4 step 4, KM12). */
void kmod_unbind_commit_point(struct kmod_binding);
/* KM10.4 + KM10.5: end one binding in the kmod worker's context, then
 * release the module when no binding is left. Returns 0, or -EBUSY/-EIO
 * with *err: reason KMOD_R_BUSY (a KM10.8 refusal: field = the step,
 * symbol = the reason text), KMOD_R_DEFUNCT, or KMOD_R_NOT_BOUND. */
int kmod_unbind(struct kmod_binding, enum kmod_trigger, struct kmod_error *err);
/* End every binding of a module (the owner's explicit unload). */
int kmod_unload(const char *name, enum kmod_trigger, struct kmod_error *err);
/* KM13 control actions (CIUKI_DRIVER_UNLOAD_MODULE .. BIND_DEVICE), run in
 * the kmod worker by the request table (core/kmod_request.c): UNLOAD ends
 * every binding of module `name`; LOAD asks each class to rebind the
 * unbound devices the module's IDs match; UNBIND/BIND act on `dev` through
 * kmod_unbind / the class rebind. 0 or -errno with *err. */
int kmod_request_execute(uint32_t action, const struct kmod_device *dev, const char *name,
                         struct kmod_error *err);
/* Boot (kmod_platform.c kmod_init): adopt the manifest blob, then log the
 * `[kmod] manifest` record. */
void kmod_init_manifest(const void *blob, size_t bytes);
void kmod_init_report(void);
/* For subsystems: the binding of a device, or KMOD_BINDING_NONE. */
struct kmod_binding kmod_binding_of(const struct kmod_device *dev);
/* Module state for Device Manager and the request worker. */
struct kmod_module_status {
    char name[CKM_NAME_BYTES];
    enum kmod_module_state state;
    uint32_t bindings, loads, unloads, ro_bytes, rw_bytes;
    uint8_t sha256[8];
    char reason[48];                /* last refusal: "<reason>" or "<step>:<reason>" */
};
/* Fills the status of manifest module `module`; false when out of range. */
bool kmod_module_status(unsigned module, struct kmod_module_status *out);
/* Advanced on every load, unload, refusal and request completion. */
uint32_t kmod_generation(void);
/* Boot: parse the manifest, log `[kmod] manifest ...`, start the worker.
 * Safe Mode logs `[kmod] state=disabled reason=safe_mode` once. */
void kmod_init(void) __attribute__((weak));
/* KM11: the boot pass of audio and network module loads, after hangdiag
 * and hungtask have started (core/init.c). Both weak: fixtures that build
 * init.c without the loader skip them. */
void kmod_boot_pass(void) __attribute__((weak));
/* The kmod worker runs `fn(arg)` in its own task (unbind, later loads,
 * control requests). False when the queue is full. */
bool kmod_worker_queue(void (*fn)(void *), void *arg);
bool kmod_worker_current(void);
/* Checked frees (KM10.4 step 4.5): a module's free imports resolve here
 * (CKM_EXPORT_AS). A range holding a live registration is kept and the
 * current unbind fails with retained_on_free. */
CKM_EXPORT_AS(kfree) void kmod_checked_kfree(void *p);
CKM_EXPORT_AS(pmm_free_owned) void kmod_checked_pmm_free_owned(uint32_t phys, enum mm_owner owner);
CKM_EXPORT_AS(pmm_free) void kmod_checked_pmm_free(uint32_t phys);

/* Retained-reference scanners (KM10.7): each counts entries whose code,
 * context, owner or storage address lies in [lo, hi). Weak: a subsystem
 * that is not linked contributes nothing. kmod.c sums them in its scan and
 * its checked frees. `kind` names the table in records. */
unsigned irq_chain_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned ktimer_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned ksync_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned task_references(uint32_t lo, uint32_t hi) __attribute__((weak));   /* entry, arg, control block, stack */
unsigned task_stack_references(uint32_t lo, uint32_t hi) __attribute__((weak));   /* saved EIP / EBP chain in text */
unsigned kwork_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned hangdiag_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned gameport_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned dri1_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned ksync_order_references(uint32_t lo, uint32_t hi) __attribute__((weak));
/* fx-kmod K2 (KM10.7.1 display rows; the display class's slot scan calls
 * them): the 3D service and its DRM client (core/render3d_transport.c), the
 * Linux DRM adapter's registered owner and clients (linuxdrm/adapter.c), and
 * the kernel's one X server (xddx/xserver.c: the current run, the screen
 * procedures, privates and DRI1 screen records a module's port left). They
 * are the scanners of the RETAINS tables render3d, linuxdrm and xddx. */
unsigned render3d_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned linuxdrm_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned xddx_references(uint32_t lo, uint32_t hi) __attribute__((weak));
/* Historical transaction providers can outlive native X attachment. */
unsigned gpuhist_dri_owner_references(uint32_t lo, uint32_t hi) __attribute__((weak));
/* Drop lock-order records whose init site lies in [lo, hi) (KM10.7.1). */
void ksync_order_forget(uint32_t lo, uint32_t hi) __attribute__((weak));
/* fx-kmod K2: drop the X server's ScrnInfo private slots that a module in
 * [lo, hi) allocated (xddx/xserver.c), at release, like ksync_order_forget. */
void xddx_forget(uint32_t lo, uint32_t hi) __attribute__((weak));

/* ---- 6. Records and fault attribution (KM12) ---------------------------
 * The readers below are weak so host fixtures that link output.c, hangdiag.c
 * or sync.c without kmod.c keep linking; callers test them first. */
enum kmod_record_state { KMOD_REC_FREE = 0, KMOD_REC_LIVE, KMOD_REC_UNLOADING,
                         KMOD_REC_UNLOADED, KMOD_REC_DEFUNCT };
struct kmod_record {
    uint32_t seq;                   /* odd while a slot is rewritten */
    uint32_t state;                 /* enum kmod_record_state */
    char name[CKM_NAME_BYTES];
    uint32_t ro_base, ro_bytes, text_bytes, rw_base, rw_bytes;
    uint8_t sha256[8];
    uint32_t loads;
};
/* NMI-safe copy of slot i (seqlock); false when FREE or torn. */
bool kmod_record_copy(unsigned i, struct kmod_record *out);
/* "<NAME>+0x<off>" (or "... unloaded") when address lies in a record's RO
 * range; false otherwise. NMI-safe; never touches module memory. */
bool kmod_symbolize(uint32_t address, char *out, size_t size) __attribute__((weak));
/* panic_frame's group=modules lines (KM12), through `emit`. NMI-safe. */
void kmod_panic_records(void (*emit)(const char *line, void *ctx), void *ctx) __attribute__((weak));
/* The module whose RO range holds `address` (any record state), into
 * name[CKM_NAME_BYTES]; false when none. */
bool kmod_owner_of(uint32_t address, char *name) __attribute__((weak));
/* One read-only module text page for the protection probe, or 0. */
uint32_t kmod_probe_ro_page(void) __attribute__((weak));

/* ---- 7. Memory (KM6) ---------------------------------------------------
 * The module band is physical [16 MiB, 24 MiB): 4 KiB PTEs, ordinary
 * NORMAL memory served "band last", RO runs always taken from it. */
#define KMOD_BAND_START 0x01000000u
#define KMOD_BAND_END   0x01800000u
#define KMOD_RETIRED_MAX_PAGES 256u
static inline bool kmod_band_contains(uint32_t phys)
{ return phys >= KMOD_BAND_START && phys < KMOD_BAND_END; }
/* The only two protection changes of a band run (KM6 table). */
void kmod_run_unprotect(uint32_t va, uint32_t pages);
void kmod_run_return(uint32_t va, uint32_t pages);
/* The reclaim worker's step (reclaim_slice): returns at most one retired
 * run to the PMM; true when it returned one. Never from reclaim_wake. */
bool kmod_reclaim_step(void) __attribute__((weak));
/* Pages held by retired runs. */
uint32_t kmod_retired_pages(void);

/* ---- 8. Platform hooks ----------------------------------------------------
 * core/kmod_platform.c in the kernel; host tests define fakes. Each is a
 * thin adapter so kmod.c stays hosted-testable. */
/* Step 4: read Y/Modules/<name>, or the rollback set's copy (KM16), whole:
 * the first candidate whose size and SHA-256 equal the record; handle and
 * table closed on every path (kmod_read_candidates). */
int kmod_plat_read(const char *name, uint32_t expect_size, const uint8_t expect_sha256[32],
                   uint8_t **buf, uint32_t *size, enum kmod_reason *reason);
#define KMOD_FILE_MAX_BYTES (16u * 1024u * 1024u)
struct vfs;
int kmod_read_candidates(struct vfs *vfs, const char *const *paths, unsigned count, uint32_t size,
                         const uint8_t sha256[32], uint8_t **buf, uint32_t *out_size, enum kmod_reason *why);
void kmod_plat_buffer_free(uint8_t *buf, uint32_t size);
/* fx-commitwait round 2: wait=true may sleep until the pagefile grows
 * (ciuki/commit.h ledger_admit) and is never called with kmod_lock held:
 * kmod_bind admits a load's commitment before it takes the lock. wait=false
 * never sleeps (allowed under kmod_lock). */
bool kmod_plat_commit(uint32_t pages, bool wait);
void kmod_plat_uncommit(uint32_t pages);
/* RO run from the band (physically contiguous, mapped by the direct map,
 * writable); RW run any NORMAL pages. Return the kernel VA, 0 on failure. */
uint32_t kmod_plat_band_alloc(uint32_t pages);
uint32_t kmod_plat_rw_alloc(uint32_t pages);
void kmod_plat_pages_free(uint32_t va, uint32_t pages);  /* pages must be writable */
/* vmm_kernel_protect over a band run, with INVLPG per page. */
void kmod_plat_protect(uint32_t va, uint32_t pages, bool writable);
/* Host view of a run's bytes (the kernel returns va itself). */
uint8_t *kmod_plat_bytes(uint32_t va);
int kmod_plat_checkpoint(void);           /* blackbox_checkpoint() */
bool kmod_plat_store_writable(void);      /* a writable boot-status store is bound */
bool kmod_plat_safe_mode(void);
bool kmod_plat_class_skipped(unsigned class_id);
/* KM8 class and device policy for a manifest provider id. */
bool kmod_plat_admit(unsigned class_id, const char *provider_id, const struct kmod_device *);
/* KM11: device-keyed attempts for audio/network (CKA1); display's DM8
 * marker is begun by its worker. begin: 0 / -errno; held: ASD retained. */
bool kmod_plat_attempt_held(const char *provider_id, const struct kmod_device *);
int kmod_plat_attempt_begin(const char *provider_id, const struct kmod_device *, uint32_t context);
void kmod_plat_attempt_clear(const char *provider_id, const struct kmod_device *);
/* Bootstat class bracket handover (KM11 "No double count"). */
void kmod_plat_class_bracket(unsigned class_id, bool active);
bool kmod_plat_volume_ready(void);
bool kmod_plat_exported_code(uint32_t address);
/* Calls into module code (init at KM9 step 15.2, exit at KM10.5 step 9).
 * The kernel calls the address; host fixtures trace and simulate. */
int kmod_plat_call_init(uint32_t fn);
void kmod_plat_call_exit(uint32_t fn);
uint64_t kmod_plat_ms(void);
void kmod_plat_yield(void);               /* the drain's wait step */
/* kmod_lock (a kmutex) and the short irq_save section of the retired list
 * and the entry counts. */
void kmod_plat_lock(void);
void kmod_plat_unlock(void);
uint32_t kmod_plat_irq_save(void);
void kmod_plat_irq_restore(uint32_t);
/* The kmod worker task: started once by kmod_init; woken when work is
 * queued; its loop calls kmod_worker_run_one. */
bool kmod_plat_worker_start(void);
void kmod_plat_worker_wake(void);
bool kmod_plat_worker_current(void);
/* Device enumeration for LOAD_MODULE: PCI function i, false past the end. */
bool kmod_plat_pci_device(unsigned i, struct kmod_device *out, uint8_t *class_code);
/* One queued worker item; false when the queue is empty. */
bool kmod_worker_run_one(void);
/* Kernel-side page protection, exported for host fixtures' fake PTEs. */
void vmm_kernel_protect(void *va, uint32_t pages, bool writable);

#endif
