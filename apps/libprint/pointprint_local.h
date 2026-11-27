/* Explicit same-account installation media; no installer. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_LOCAL_H
#define CIUKI_POINTPRINT_LOCAL_H
#include "pointprint_native.h"
struct pp_package;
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
#endif
