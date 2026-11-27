/* Immutable staged bytes and binary graph, never installation authority.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_PACKAGE_H
#define CIUKI_POINTPRINT_PACKAGE_H
#include "pointprint_binary.h"
struct pp_package;
struct pp_stage;
struct pp_native_ops;
struct pp_inf_input;
/* The caller retains subject/session and serializes the source. open returns
 * a stable read-only handle; failures retain none. close retires it even on
 * error. Enforce deadlines inside blocking IO; now is monotonic milliseconds.
 * Callbacks and input records are snapshotted before the first callback. */
struct pp_package_ops {
    void *ctx;
    uint64_t (*now)(void *);
    int (*poll)(void *);
    int (*open)(void *, const char *, uint64_t, uint32_t *, uint32_t *, uint64_t *);
    int (*read)(void *, uint32_t, uint32_t, void *, unsigned, uint64_t);
    int (*inspect)(void *, uint32_t, uint64_t, uint32_t *, uint64_t *);
    int (*close)(void *, uint32_t);
};
/* Pin independently retained metadata, optional media-plan digest and expected
 * manifest; read/hash every listed file into owned immutable bytes. Inspect
 * every MZ file and require valid binaries for driver/config and DLL/DRV/EXE.
 * Success does not mean signed, linked, DDI-compatible or usable. No executable
 * mapping or guest entry call occurs. Failure clears *out and releases all IO.
 * Source callbacks/context are not retained after return. */
int pp_package_open(const struct pp_metadata *, const uint8_t binding[32],
                    const struct pp_manifest *, const struct pp_package_ops *, struct pp_package **out);
void pp_package_close(struct pp_package *);
/* Copies only; callers cannot mutate owned records/bytes/views. read returns
 * a bounded byte count or negative errno, including EOF at file length. */
int pp_package_records(const struct pp_package *, struct pp_metadata *, struct pp_manifest *);
int pp_package_read(const struct pp_package *, unsigned file, uint32_t offset, void *, unsigned);
int pp_package_binary(const struct pp_package *, unsigned file, struct pp_binary_info *);
int pp_package_export(const struct pp_package *, unsigned file, const char *, uint32_t, struct pp_binary_export *);
/* Builds the entire graph from the owned images. The supplied host oracle
 * must reflect the real PE/Win16 host, not unconditional success stubs. The
 * caller supplies current cancellation/lifetime checks through that oracle.
 * Callbacks must not close the package during enumeration. Graph closure grants
 * neither signing trust nor installation/execution rights. */
int pp_package_link(const struct pp_package *, void *,
                    int (*host)(void *, enum pp_binary_kind, const char *, const char *, uint32_t),
                    struct pp_binary_links *);
/* Concrete same-account local staging reader. It uses the retained expected
 * manifest above, never trusts manifest.pp, never installs or deletes staging.
 * now/poll remain valid only during this call; stage inputs are pinned first. */
int pp_stage_package(const struct pp_stage *, const struct pp_metadata *, const uint8_t binding[32],
                     const struct pp_manifest *, void *, uint64_t (*now)(void *), int (*poll)(void *),
                     struct pp_package **out);
/* Existing native private-source downloader plus the checked snapshot handoff.
 * stage must be initialized and unowned. It is cleaned on success/failure;
 * cleanup errors fail without discarding foreign files. Only immutable bytes
 * survive success; no consent/install/export/DDI/signature verdict is supplied. */
int pp_native_package(const struct pp_metadata *, const char *target, const struct pp_native_ops *,
                       struct pp_stage *, struct pp_package **out);
/* Explicit INF/layout source -> native media copy (loose/SZDD/CAB) -> owned
 * binary snapshot. Pins raw INF/layout/model/root/callbacks before callbacks,
 * independently derives metadata and the complete source-plan binding, removes
 * attempt-owned staging, enforces a whole-pipeline deadline. No host-export,
 * DDI, signature, consent or installation verdict is supplied. */
int pp_native_media_package(const struct pp_inf_input *, const struct pp_inf_input *layout,
                             const char *exact_model, enum pp_peer, const char *root,
                             const struct pp_native_ops *, struct pp_stage *, struct pp_package **out);
#endif
