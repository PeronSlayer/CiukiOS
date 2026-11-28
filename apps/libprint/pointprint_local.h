/* Explicit same-account installation media; no installer. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_LOCAL_H
#define CIUKI_POINTPRINT_LOCAL_H
#include "pointprint_native.h"
#include "pointprint_inf.h"
struct pp_package;
#define PP_LOCAL_REMOVABLE 1u
struct pp_local_disk {
    uint32_t disk;
    uint32_t flags; /* only PP_LOCAL_REMOVABLE; classification supplied explicitly */
    char root[PP_PATH];
};
/* Why a source attempt needs the user: the Windows 98 SetupAPI "Insert Disk"
 * situations. PP_NEED_UNMAPPED: a plan disk (file or continuation cabinet) has
 * no root; PP_NEED_TAG: a removable root does not carry the disk's tag file;
 * PP_NEED_FILE: the disk is present but the sought file/cabinet is not. Only
 * ENOENT outcomes raise a need; integrity, lifetime and size failures never do. */
enum pp_local_need_reason { PP_NEED_NONE = 0, PP_NEED_UNMAPPED = 1, PP_NEED_TAG = 2, PP_NEED_FILE = 3 };
struct pp_local_need {
    uint32_t reason;
    uint32_t disk;
    char description[128]; /* SourceDisksNames description, for the prompt text */
    char tag[PP_NAME];
    char root[PP_PATH];    /* mapped root of that disk, or the INF directory when unmapped */
    char disk_path[256];   /* SourceDisksNames path under the root */
    char file[PP_PATH];    /* relative path last sought (PP_NEED_FILE), else empty */
    uint32_t disk_count;
    uint32_t disks[PP_INF_DISKS]; /* every plan disk id: a complete map needs one root each */
};
/* The user selects one absolute INF. Its directory is the only source root;
 * an explicitly declared LayoutFile is read there, never searched elsewhere.
 * Resolve only the retained exact discovered model. Read loose/SZDD/CAB media
 * through held regular-file descriptors and the existing two-pass copier.
 * No discovery/source-control calls or credential/mapping/registry/queue writes;
 * paths on existing mounted filesystems keep ordinary initiating-user rights.
 * now/poll must retain the initiating session. IO has pre/post deadline and
 * lifetime checks; local disk syscall latency remains the native VFS's bound.
 * Success returns immutable bytes/structure only, and disposes private staging.
 * The source INF path, model and callback table are copied before callbacks.
 * stage must be initialized and unowned. All outputs clear on failure. */
int pp_local_media_package(const char *inf_path, const char *exact_model,
                            const struct pp_native_ops *, struct pp_stage *, struct pp_package **);
/* Explicit simultaneously mounted roots, exactly one per selected INF disk.
 * Inputs are copied before callbacks, canonicalized by disk ID and bound into
 * the source plan. Removable roots recheck declared tags; fixed roots retain
 * ordinary loose-file/cabinet semantics. No mounting, guessing or UI callback.
 * NULL/0 preserves the single-root operation above. */
int pp_local_media_package_disks(const char *inf_path, const char *exact_model,
                                  const struct pp_local_disk *, unsigned count,
                                  const struct pp_native_ops *, struct pp_stage *, struct pp_package **);
/* Same operation, additionally reporting the media the user must supply when an
 * ENOENT outcome stems from missing media. need is zeroed first and stays zero
 * on success and on every other failure. The caller (the wizard) shows the
 * Retry/Browse/Cancel prompt and starts a fresh attempt: each attempt re-reads
 * and re-binds the whole source, so a changed answer never mixes with an earlier
 * snapshot. Windows' Skip is not offered: every listed file is required. */
int pp_local_media_package_need(const char *inf_path, const char *exact_model,
                                const struct pp_local_disk *, unsigned count,
                                const struct pp_native_ops *, struct pp_stage *, struct pp_package **,
                                struct pp_local_need *need);
/* Browse answer: map `need->disk` to new_root (absolute, flags 0 or
 * PP_LOCAL_REMOVABLE). An empty map is first completed with every plan disk at
 * default_root (the INF directory, fixed), as the legacy single-root attempt
 * implied. cap bounds map; *count is updated. Retry needs no call: the caller
 * repeats the attempt with the same map. -EINVAL for a need that is not active. */
int pp_local_need_browse(const struct pp_local_need *need, const char *default_root,
                         const char *new_root, uint32_t flags,
                         struct pp_local_disk *map, unsigned *count, unsigned cap);
/* Continuation 21: AddPrinterDriver names a directory and a driver name, not an INF. The INF of `dir` (an absolute native directory, read as the initiating user,
 * no recursion, at most 64 *.inf files) whose [Manufacturer]/model sections resolve `model` exactly (pp_inf_resolve: the same check the copy repeats), its optional
 * LayoutFile read from the same directory; the first in case-insensitive name order when several do. The result is only a selection: the real read is the held,
 * no-symlink traversal of pp_local_media_package_need. 0 and the path in out, -ENOENT (no INF resolves the model), -E2BIG (more than 64 INFs), -EINVAL, -errno. */
int pp_local_find_inf(const char *dir, const char *model, char out[PP_PATH]);
/* Continuation 22: the Have Disk page's model list. Every Windows 9x printer INF of `dir` (same reading rules and bounds as pp_local_find_inf; other *.inf files are
 * skipped, not errors) contributes its models in INF-name order; a model named by several INFs is listed once, with the first INF, which is also the one
 * pp_local_find_inf resolves it to. At most cap entries: 0 and *count, -ENOENT (no printer model on the disk), -E2BIG (more than cap models or 64 INFs), -EINVAL, -errno.
 * `out` is zeroed on failure. A selection only: the copy repeats the full check. */
struct pp_local_model { char manufacturer[PP_NAME]; char model[PP_NAME]; char inf[PP_NAME]; };
int pp_local_list_models(const char *dir, struct pp_local_model *out, unsigned cap, unsigned *count);
#endif
