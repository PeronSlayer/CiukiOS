/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_LE_H
#define CIUKI_NDIS_LE_H
/* fx-ndis round 33: the LE (linear executable) format of Windows 3.x/9x
 * virtual device drivers (.vxd/.386), parsed and laid out as Windows 98's
 * VXDLDR loads a dynamically loaded VxD.
 *
 * Sources: IBM "LX - Linear eXecutable Module Format Description" (header,
 * object table, object page table, fixup page/record tables, entry table,
 * resident and non-resident name tables; LE differs in its 24-bit page
 * numbers plus flags and its last-page byte count); Open Watcom
 * bld/watcom/h/exeflat.h (LE page-map entry, the VxD header fields at
 * 0xB8-0xC3, module types 0x28000 static / 0x38000 dynamic VxD, fixup
 * source and target flags); Microsoft Windows 98 Resource Kit "Starting
 * Windows 98" (static VxDs are initialised in real mode by VMM32, the
 * dynamically loaded ones later in protected mode by their device loader:
 * the real-mode initialisation object of a dynamically loaded VxD never
 * runs). Census of every LE file of the Windows 98 SE CABs (274 parsed):
 * page sizes 512 and 4096 (16 and 8192 in the owner's pack), page-map flags
 * 0 only, fixup sources 0x07,
 * 0x08, 0x27, 0x28 only, internal targets only, no import modules.
 *
 * Everything is bounded by the file: no allocation, no recursion. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LE_OBJECTS_MAX 32u
/* Any power of two: Windows 98 SE's VxDs use 512 and 4096, the owner's
 * pack's Lucent modem VxDs 16 (ltcom.vxd, ltvcd.vxd) and 8192 (ltmodem.vxd). */
#define LE_PAGE_MIN 16u
#define LE_PAGE_MAX 65536u
#define LE_IMAGE_MAX (4u * 1024u * 1024u)
#define LE_MODULE_STATIC_VXD 0x00028000u
#define LE_MODULE_DYNAMIC_VXD 0x00038000u
/* Object flags (LX "Object Table"). */
#define LE_OBJ_READ 0x0001u
#define LE_OBJ_WRITE 0x0002u
#define LE_OBJ_EXEC 0x0004u
#define LE_OBJ_RESOURCE 0x0008u
#define LE_OBJ_DISCARD 0x0010u
#define LE_OBJ_SHARED 0x0020u
#define LE_OBJ_ALIAS16 0x1000u
#define LE_OBJ_BIG 0x2000u
/* Fixup kinds reported to the loader's caller. */
enum le_fixup_kind { LE_FIXUP_ABSOLUTE32, LE_FIXUP_RELATIVE32 };

struct le_object {
    uint32_t virtual_size, flags, first_page, pages;
    uint32_t rva, span;  /* layout of a loaded object (span page-aligned) */
    bool loaded;         /* a 32-bit (BIG) object; 16-bit real-mode init objects are not loaded */
};
struct le_info {
    const uint8_t *file;
    uint32_t file_size, header;               /* header: file offset of the LE header */
    uint32_t module_flags, page_size, last_page_bytes, pages, data_pages;
    uint32_t page_map, fixup_pages, fixup_records, fixup_end, entry_table, loader_end;
    uint32_t resident_names, nonresident_names, nonresident_bytes;
    uint16_t device_id, ddk_version, cpu, os;
    unsigned objects;
    struct le_object object[LE_OBJECTS_MAX];
    uint32_t image_size;                      /* end of the last loaded object's span */
    uint32_t fixups;                          /* fixup destinations inside loaded objects */
    uint32_t ddb_rva;                         /* export ordinal 1, the Device Descriptor Block */
    unsigned ddb_object;
    char module[9], ddb_export[16];           /* resident name 0; the ordinal-1 export name */
};
/* The DDB (Windows 95 DDK VMM.INC VxD_Desc_Block). */
struct le_ddb {
    uint16_t sdk_version, device_id;
    uint8_t major, minor;
    char name[9];
    uint32_t init_order, control_rva, service_table_rva, service_count;
};
/* True when the file starts with an MZ header whose e_lfanew names an LE
 * header (cheap; le_parse validates). */
bool le_is(const void *file, uint32_t bytes);
/* Validate the whole file and lay the loaded objects out from rva_base
 * (4 KiB aligned) in object order. 0 and *why on any malformed, unbounded or
 * unsupported structure. info keeps a borrowed pointer to file. */
int le_parse(struct le_info *, const void *file, uint32_t bytes, uint32_t rva_base, const char **why);
/* Copy the loaded objects into image (image_bytes >= info->image_size, the
 * caller's view of RVA 0; bytes outside the objects are left untouched),
 * zero-fill the rest of each span and apply every fixup of the loaded
 * objects with targets at base+rva. each(ctx, rva, kind, target_rva) is told
 * every fixup destination (NULL: none); a non-zero return stops the load.
 * target_rva is the target's RVA plus the record's offset, modulo 2^32 (it
 * may lie outside the image: a folded displacement). */
int le_load(const struct le_info *, uint8_t *image, uint32_t image_bytes, uint32_t base,
            int (*each)(void *, uint32_t rva, enum le_fixup_kind, uint32_t target_rva), void *ctx,
            const char **why);
/* The DDB of a loaded image (le_load done with the same base). Pointers
 * are converted back to RVAs; control_rva must be in a loaded executable
 * object; the service table, when present, must be in a loaded object. */
int le_ddb(const struct le_info *, const uint8_t *image, uint32_t base, struct le_ddb *, const char **why);
/* The object holding rva (1-based), 0 when none is loaded there. */
unsigned le_object_at(const struct le_info *, uint32_t rva);
#endif
