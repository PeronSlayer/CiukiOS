/* Private source-media staging; no installation authority. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_MEDIA_H
#define CIUKI_POINTPRINT_MEDIA_H
#include "pointprint_inf.h"
struct pp_stage;
/* ctx retains the initiating account/session, consented root and immutable INF
 * inputs. snapshot re-reads/re-resolves that source, never echoes a user-owned
 * digest as authorization. open reads one relative path beneath root, with a
 * stable read-only handle; failed open retains none, close retires it even
 * when reporting a remote close error. All IO honors its deadline while blocked.
 * No callback installs, executes, follows referrals or acquires credentials. */
struct pp_media_ops {
    void *ctx;
    uint64_t (*now)(void *);
    int (*poll)(void *);
    int (*snapshot)(void *, uint64_t deadline, struct pp_inf_plan *);
    int (*open)(void *, const char *relative, uint64_t deadline,
                uint32_t *handle, uint32_t *bytes, uint64_t *generation);
    int (*read)(void *, uint32_t, uint32_t offset, void *, unsigned, uint64_t deadline);
    int (*inspect)(void *, uint32_t, uint64_t deadline, uint32_t *bytes, uint64_t *generation);
    int (*close)(void *, uint32_t);
    /* Optional explicit disk selection, before open and with no live file.
     * snapshot independently revalidates the selected roots/media. */
    int (*select)(void *, const struct pp_inf_file *, uint64_t deadline);
};
/* Hash every normalized plan field and raw INF/layout hash, independent of
 * padding/unused array slots, including every typed registry record. Also
 * validates canonical source/dest paths and supported flags/bounds. A digest
 * is provenance, never a trust verdict. */
int pp_media_digest(const struct pp_inf_plan *, enum pp_peer, const char *root, uint8_t out[32]);
/* Same validation/serialization, with the flattened destination metadata for
 * an immutable package snapshot. Both outputs clear on failure; no IO/trust. */
int pp_media_describe(const struct pp_inf_plan *, enum pp_peer, const char *root,
                      struct pp_metadata *, uint8_t binding[32]);
/* Renames/subdirectories, raw files, SZDD A, KWAJ (methods 0-4, whole-member
 * expansion, pointprint_kwaj.h) and INF-named source cabinets into new private
 * staging. Only ENOENT permits underscore/cabinet fallback. Cabinets support
 * NONE/MSZIP/standard LZX in linked sets within the existing bounds; Quantum,
 * the QBasic SZDD variant and other methods are explicit unsupported errors
 * or raw files. No archive name selects a destination. Declared sizes never
 * replace actual limits. Rechecks plan, raw held bytes and expanded bytes;
 * zero manifest on failure. */
int pp_media_copy(const struct pp_inf_plan *, enum pp_peer, const char *root,
                  const struct pp_media_ops *, struct pp_stage *, struct pp_manifest *);
#endif
