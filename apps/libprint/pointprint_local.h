/* Explicit same-account installation media; no installer. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_LOCAL_H
#define CIUKI_POINTPRINT_LOCAL_H
#include "pointprint_native.h"
struct pp_package;
#define PP_LOCAL_REMOVABLE 1u
struct pp_local_disk {
    uint32_t disk;
    uint32_t flags; /* only PP_LOCAL_REMOVABLE; classification supplied explicitly */
    char root[PP_PATH];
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
#endif
