/* Private Point and Print metadata and staging interfaces. SPDX-License-Identifier: MIT
 * These are not syscall/SDK records and carry no installation authority.
 * All functions return 0 or negative errno unless documented otherwise. */
#ifndef CIUKI_POINTPRINT_H
#define CIUKI_POINTPRINT_H
#include <stddef.h>
#include <stdint.h>

#define PP_FILES 128u
#define PP_FILE_BYTES (8u * 1024u * 1024u)
#define PP_PACKAGE_BYTES (32u * 1024u * 1024u)
#define PP_METADATA_BYTES 65536u
#define PP_COPY_BYTES 32768u
#define PP_OPERATION_MS 20000u
#define PP_WORK_MS 120000u
#define PP_NAME 64u
#define PP_PATH 512u
#define PP_ENVIRONMENT "Windows 4.0" /* l10n-ignore: Windows 9x print environment name (registry key and wire value) */
#define PP_SIGNING_DEFAULT 0u
/* Discovery succeeded with an exact model but no downloadable Win9x set.
 * No files/defaults are returned; source selection is still required. */
#define PP_MODEL_ONLY 1

/* Continuation 21: the one target that is not a server's queue: "the installation media of this computer" (pointprint_install.h). \\.\LOCAL is a valid
 * kernel consent target and never a network printer name. */
#define PP_LOCAL_TARGET "\\\\.\\LOCAL"
enum pp_peer { PP_NT, PP_WIN98, PP_BINDERY, PP_NDS, PP_LOCAL };
enum pp_signature { PP_UNSIGNED, PP_VERIFIED, PP_INVALID_SIGNATURE, PP_UNVERIFIED };
enum pp_trust_action { PP_ALLOW, PP_WARN, PP_BLOCK };
struct pp_file { char name[PP_NAME]; };
struct pp_metadata {
    enum pp_peer peer;
    uint32_t revision;
    char model[128];
    char environment[32];
    char source[PP_PATH];
    char driver[PP_NAME];
    char data[PP_NAME];
    char config[PP_NAME];
    char help[PP_NAME];
    char monitor[PP_NAME];
    char datatype[32];
    uint32_t count;
    struct pp_file files[PP_FILES];
};
/* No locale-sensitive folding. OEM non-ASCII is an explicit unsupported input. */
int pp_filename(const char *, char out[PP_NAME]);
/* Whitelisted SMB driver-source root, canonical media dirs and basename.
 * This validates a read path only; it grants neither consent nor installation. */
int pp_source_file(const char *);
/* Explicit local/removable source metadata, never a server-discovery root.
 * Canonical absolute native directory; ordinary initiating-user file rights. */
int pp_local_root(const char *);
int pp_metadata_valid(const struct pp_metadata *);
/* Decode the relative-offset, UTF-16LE DRIVER_INFO_3 buffer, not an NDR PDU.
 * source is an independently authorized NT print$/win40/0 or Win98 PRINTER$ root.
 * Clear *out on every failure. Allocate this large output outside the stack. */
int pp_driver_info3(const void *, size_t, enum pp_peer, const char *source, struct pp_metadata *out);
/* RAP DosPrintQGetInfo level 52: response parameters + packed ASCII data.
 * The returned source can name another server; it grants no connection rights. */
int pp_rap_info52(const void *parameters, size_t, const void *data, size_t, struct pp_metadata *out);
/* Policy is the kit's four little-endian binary bytes; missing -> default 0.
 * Malformed policy fails, never silently weakens a configured policy. */
int pp_signing_policy(const void *, size_t, unsigned *);
int pp_signature_action(unsigned, enum pp_signature, enum pp_trust_action *);

struct pp_manifest_file { uint32_t bytes; uint8_t digest[32]; };
struct pp_manifest {
    uint32_t count;
    uint32_t bytes;
    uint8_t metadata[32];
    uint8_t digest[32];
    struct pp_manifest_file files[PP_FILES];
};
/* A provider/stager owns these opaque handles. Bind ctx to the retained
 * subject, session, nonce and source root before calling pp_copy_package.
 * open/inspect operate on stable source handles; snapshot re-discovers the
 * complete listing. poll refuses cancellation/logoff; now is monotonic ms.
 * Every callback must enforce its passed operation deadline while blocked.
 * No callback may install, publish, execute or resolve credentials itself.
 * sink_abort removes only attempt-owned files, including sealed staging. */
struct pp_copy_ops {
    void *ctx;
    uint64_t (*now)(void *);
    int (*poll)(void *);
    int (*snapshot)(void *, uint64_t deadline, struct pp_metadata *);
    int (*open)(void *, const char *, uint64_t deadline, uint32_t *handle, uint32_t *bytes, uint64_t *generation);
    int (*read)(void *, uint32_t handle, uint32_t offset, void *, unsigned bytes, uint64_t deadline);
    int (*inspect)(void *, uint32_t handle, uint64_t deadline, uint32_t *bytes, uint64_t *generation);
    int (*close)(void *, uint32_t handle);
    int (*sink_begin)(void *);
    int (*sink_open)(void *, const char *);
    int (*sink_write)(void *, const void *, unsigned);
    int (*sink_finish)(void *); /* flush/fsync and close one new file */
    int (*sink_seal)(void *, const struct pp_manifest *);
    void (*sink_abort)(void *);
};
int pp_metadata_digest(const struct pp_metadata *, uint8_t digest[32]);
/* Canonical complete-manifest checks, independent of padding/unused slots.
 * Binding is the independently retained media-plan digest, or NULL for a
 * server listing. Neither a digest nor a successful check grants trust. */
int pp_metadata_bound_digest(const struct pp_metadata *, const uint8_t binding[32], uint8_t out[32]);
int pp_manifest_digest(const struct pp_manifest *, uint8_t out[32]);
int pp_manifest_check(const struct pp_metadata *, const uint8_t binding[32], const struct pp_manifest *);
/* A successful copy is staged, never installed or executable. manifest is
 * returned only after sealing; policy/structural/DDI checks still follow. */
int pp_copy_package(const struct pp_metadata *, const struct pp_copy_ops *, struct pp_manifest *);
/* Also bind a pinned source-plan digest; inert provenance, not authority. */
int pp_copy_package_bound(const struct pp_metadata *, const uint8_t binding[32],
                          const struct pp_copy_ops *, struct pp_manifest *);
#endif
