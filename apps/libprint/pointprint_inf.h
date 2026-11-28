/* Inert Windows 9x printer INF source plan. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_INF_H
#define CIUKI_POINTPRINT_INF_H
#include "pointprint.h"

#define PP_INF_TEXT 1024u
#define PP_INF_SECTIONS 256u
#define PP_INF_LINES 2048u
#define PP_INF_DEPTH 8u
#define PP_INF_REGS 128u
#define PP_INF_REG_DATA 512u
#define PP_INF_REG_TOTAL 16384u
/* No bound of its own: an INF cannot name more disks than it has lines (SetupAPI has no limit on
 * SourceDisksNames entries), so the disk table is as large as the INF line bound. */
#define PP_INF_DISKS PP_INF_LINES

enum pp_inf_reg_type { PP_INF_KEY = 0, PP_INF_SZ = 1, PP_INF_BINARY = 3, PP_INF_DWORD = 4 };
/* HKR only: the future printer class installer supplies the relative root.
 * type describes the declared INF data, not a proven Win9x stored key type:
 * SETUPX/SetupAPI translation needs the period class-installer oracle.
 * This record never grants a registry operation or loading a named module. */
struct pp_inf_reg {
    char subkey[256];
    char name[128];
    uint32_t type;
    uint32_t flags;
    uint32_t bytes;
    uint8_t data[PP_INF_REG_DATA];
};

struct pp_inf_input {
    const void *bytes;
    size_t size;
    const char *name; /* canonical basename, not a path */
};
struct pp_inf_file {
    char destination[PP_NAME];
    char source[PP_NAME];
    char subdir[256]; /* disk path + file path, relative to consented media root */
    char disk_path[256]; /* SourceDisksNames path only, never the file subdir */
    char cabinet[PP_PATH]; /* disk path + .cab tag; excludes per-file subdir */
    uint32_t disk;
    uint32_t flags; /* preserved CopyFiles flags, never silently applied */
    uint32_t declared_bytes; /* 0 means unspecified; actual bytes still checked */
    char description[128];
    char tag[PP_NAME];
};
/* One SourceDisksNames entry (the INF's, then its explicit LayoutFile's) that a
 * plan file references or that names a .cab: the only disks that can carry a
 * file or a continuation cabinet. Sorted by id; every file's disk is present
 * and identical. Unreferenced non-cabinet entries are not part of a plan. */
struct pp_inf_disk {
    uint32_t id;
    char description[128];
    char tag[PP_NAME];
    char disk_path[256];
    char cabinet[PP_PATH]; /* disk path + .cab tag, empty otherwise */
};
struct pp_inf_plan {
    char model[128];
    char section[PP_NAME];
    char driver[PP_NAME];
    char data[PP_NAME];
    char config[PP_NAME];
    char help[PP_NAME];
    char datatype[32];
    char catalog[PP_NAME];
    uint8_t inf_digest[32];
    uint8_t layout_digest[32];
    uint8_t media_digest[32]; /* provider-owned explicit root map, zero for legacy single root */
    uint32_t count;
    uint32_t disk_count;
    struct pp_inf_disk disks[PP_INF_DISKS];
    struct pp_inf_file files[PP_FILES];
    uint32_t registry_count;
    struct pp_inf_reg registry[PP_INF_REGS];
};
/* Parse ASCII Windows 95/Chicago Printer INFs, exact case-insensitive model
 * under Manufacturer. Optional layout must be the explicitly named LayoutFile.
 * No IO, execution, registry writes, trust verdict or installation authority.
 * Unknown directives in the selected install/data/version path fail rather
 * than producing an incomplete plan. Typed HKR AddReg is inert plan data;
 * other roots/types/operations, monitors/Include/Needs, OEM 3.x,
 * NT decorations and non-ASCII need explicit extensions; none are ignored.
 * *out is zero on every failure. Allocate this large output off the stack. */
int pp_inf_resolve(const struct pp_inf_input *, const struct pp_inf_input *layout,
                   const char *model, struct pp_inf_plan *out);
/* Continuation 22: the models an INF offers, for the wizard's Have Disk page: manufacturer and model names ([Strings] expanded), INF order, at most cap. 0 and *count,
 * -ENOENT (no model), -E2BIG (more than cap), -EOPNOTSUPP/-EINVAL (not a Windows 9x printer INF). `out` is zeroed on failure. */
struct pp_inf_model { char manufacturer[PP_NAME]; char model[PP_NAME]; };
int pp_inf_models(const struct pp_inf_input *, const struct pp_inf_input *layout, struct pp_inf_model *out, unsigned cap, unsigned *count);
/* Describe table disk `index` as a file-less selection record (disk, tag,
 * description, disk path and cabinet; no source/destination) for the media
 * select callback and prompts. -EINVAL when index is outside the table. */
int pp_inf_disk_file(const struct pp_inf_plan *, unsigned index, struct pp_inf_file *out);
/* Validate the supported Version stanza and return its optional canonical
 * LayoutFile basename. Empty means none. No IO, path following or execution. */
int pp_inf_layout_name(const struct pp_inf_input *, char out[PP_NAME]);
/* Validate and hash only used registry records/bytes, never padding/unused
 * slots. Noncanonical/forged/conflicting records fail; out is zero on error. */
int pp_inf_registry_digest(const struct pp_inf_plan *, uint8_t out[32]);
/* Bridge an extracted flat driver share into the existing copy engine. Source
 * renames/subdirectories require the media copier and return EOPNOTSUPP here.
 * The source root still needs its own native provider authorization. Copy
 * flags survive in plan for the later installer; this bridge never installs.
 * Registry-bearing plans require the complete media binding and are refused. */
int pp_inf_metadata(const struct pp_inf_plan *, enum pp_peer, const char *source,
                    struct pp_metadata *out);
#endif
