/* Private content store, not a printer installer or authorization boundary.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_STORE_H
#define CIUKI_POINTPRINT_STORE_H
#include "pointprint_package.h"

#define PP_STORE_RECORD_BYTES 24576u
#define PP_STORE_ATTEMPTS 128u
enum pp_store_state { PP_STORE_ABSENT, PP_STORE_VISIBLE, PP_STORE_DURABLE };
struct pp_store_result {
    enum pp_store_state state;
    unsigned reused;
    uint8_t digest[32];
};
struct pp_store_ops {
    void *ctx;
    uint64_t (*now)(void *);
    int (*poll)(void *);
};
/* All calls require an already verified, local, protected directory and one
 * exclusive service writer, including recovery. root/nonce never come from an
 * RPC. The eventual broker must enforce its role, retained subject/session,
 * consent, structural/DDI/trust checks and writer lifetime BEFORE using this
 * helper. It grants no protected file access, executable eligibility, registry
 * registration, queue association or package/job reference. No deletion of
 * published generations is provided. Ordinary-user stores confer no authority.
 *
 * Publish a new p-<manifest digest> directory, with portable versioned records
 * and freshly copied, flushed bytes. Existing generations must validate in full
 * and match the complete record before reuse; never overwrite or repair them.
 * The caller retains the immutable package until return. No source paths are
 * reopened. Inputs/callbacks are pinned before the first callback.
 *
 * Cancellation is checked immediately before rename. After rename no further
 * cancellation is accepted. On a later flush error, state is VISIBLE and the
 * error is returned: the generation must NOT be described as rolled back.
 * DURABLE only means this package directory was flushed, NOT the multi-store
 * printer/registry commit fence. Failure before rename leaves result zero;
 * failed cleanup leaves a recoverable attempt (or repair-needed corruption).
 */
int pp_store_put(const char *root, const uint8_t nonce[16], const struct pp_package *,
                 const uint8_t binding[32], const struct pp_store_ops *, struct pp_store_result *);
/* Revalidate record checksum, metadata/manifest, exact file set, all bytes and
 * binary structure into a new immutable snapshot. No saved usability/trust
 * verdict is accepted. Failure clears *out. */
int pp_store_get(const char *root, const uint8_t digest[32], const struct pp_store_ops *,
                 struct pp_package **out);
/* Published generations of one printer model (case-insensitive exact model string), for installed-driver
 * detection (Keep/Replace). Reads only the checksummed records of p-<digest> directories (no file bytes: pp_store_get
 * revalidates a chosen generation in full), bounded to PP_STORE_ATTEMPTS generations and 4096 entries. A record that
 * cannot be read or whose manifest digest differs from its directory name fails the whole call (fail closed:
 * repair needed), never skipping it. At most `capacity` matches are returned in directory order; *count is the number
 * of matching generations even when it exceeds capacity. Grants no authority and loads no package. */
struct pp_store_entry {
    uint8_t digest[32];     /* the manifest digest, the directory's identity */
    uint32_t revision;
    char model[128];
    char driver[PP_NAME];
};
int pp_store_find(const char *root, const char *model, const struct pp_store_ops *,
                  struct pp_store_entry *out, unsigned capacity, unsigned *count);
/* At exclusive service startup, discard only recognized unpublished t-<nonce>
 * attempts. Validate their intent and complete namespace before deleting any
 * contents. Partial/corrupt intents, links, extra files or unknown entries in
 * an attempt require repair and are preserved. Empty reserved attempt dirs can
 * be removed; a valid intent with no payload dir is also recoverable. Published
 * generations are never deleted. Bounded scan; removed counts completed dirs
 * even when a later attempt fails. Recovery is idempotent across interruptions.
 */
int pp_store_recover(const char *root, const struct pp_store_ops *, unsigned *removed);
#endif
