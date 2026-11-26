/* fx-kmod K1 host fixtures: the fake kernel export table and the schema
 * table of the fixture module's provider record (i686 layout of
 * fixture_module.c), shared by kmod_loader_test.c and kmod_unload_test.c.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef KMOD_FIXTURE_TABLES_H
#define KMOD_FIXTURE_TABLES_H
/* The fake kernel: exports from fixture_exports.h (sorted by name). */
#define KMOD_FIXTURE_EXPORT(n, a, v, k) { #n, (const void *)(uintptr_t)(a), v, k },
const struct ckm_export kmod_exports[] = {
#include "fixture_exports.h"
};
#undef KMOD_FIXTURE_EXPORT
const uint32_t kmod_exports_count = sizeof(kmod_exports) / sizeof(kmod_exports[0]);
const uint32_t kmod_exports_version = 0x0e0e0e0eu, kmod_layout_version = 0x1a1a1a1au;
#define KLOG 0xc0101000u

/* The fixture's provider record (i686 layout of fixture_module.c). */
static const struct ckm_schema_field driver_fields[] = {
    { "id", 0, 0, 0, CKM_FIELD_STRING, CKM_SCHEMA_NONE, 0, 0 },
    { "name", 4, 0, 0, CKM_FIELD_STRING, CKM_SCHEMA_NONE, 0, 0 },
    { "matches", 8, 6, 12, CKM_FIELD_ARRAY, CKM_SCHEMA_NONE, 4, 0 },
    { "match_count", 12, 4, 0, CKM_FIELD_U32, CKM_SCHEMA_NONE, 0, 0 },
    { "framebuffer_bar", 16, 4, 0, CKM_FIELD_U32, CKM_SCHEMA_NONE, 0, 0 },
    { "probe", 20, 0, 0, CKM_FIELD_CODE, CKM_SCHEMA_NONE, 0, 0 },
    { "modes", 24, 8, 0, CKM_FIELD_DATA, 1, 0, 0 },
    { "attempt_files[0]", 28, 0, 0, CKM_FIELD_STRING, CKM_SCHEMA_NONE, 0, 0 },
    { "attempt_files[1]", 32, 0, 0, CKM_FIELD_STRING, CKM_SCHEMA_NONE, 0, 0 },
    { "attempt_files[2]", 36, 0, 0, CKM_FIELD_STRING, CKM_SCHEMA_NONE, 0, 0 },
    { "attempt_3d_mask", 40, 4, 0, CKM_FIELD_U32, CKM_SCHEMA_NONE, 0, 0 },
    { "log", 44, 0, 0, CKM_FIELD_CODE, CKM_SCHEMA_NONE, 0, 0 },
};
static const struct ckm_schema_field modes_fields[] = {
    { "begin", 0, 0, 0, CKM_FIELD_CODE, CKM_SCHEMA_NONE, 0, 0 },
    { "label", 4, 0, 0, CKM_FIELD_STRING, CKM_SCHEMA_NONE, 0, 0 },
};
const struct ckm_schema kmod_schemas[] = {
    { "fake_driver", 48, 4, sizeof(driver_fields) / sizeof(driver_fields[0]), driver_fields },
    { "fake_modes", 8, 4, 2, modes_fields },
};
const uint32_t kmod_schema_count = 2;
const uint16_t kmod_class_schema[CKM_CLASSES] = { CKM_SCHEMA_NONE, 0, CKM_SCHEMA_NONE, CKM_SCHEMA_NONE };

static bool fixture_exported_code(uint32_t va)
{
    for (uint32_t i = 0; i < kmod_exports_count; i++)
        if (kmod_exports[i].kind == CKM_EXPORT_CODE && (uint32_t)(uintptr_t)kmod_exports[i].addr == va) return true;
    return false;
}
#endif
