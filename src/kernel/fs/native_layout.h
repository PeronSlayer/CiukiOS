/* Private revision-1 metadata readers. No installed selector or public setter.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_LAYOUT_H
#define CIUKI_NATIVE_LAYOUT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <ciuki/abi.h>

enum nl_kind { NL_ALIAS, NL_ALLOCATION, NL_TABLE, NL_POLICY, NL_PROJECTION, NL_BUNDLE, NL_KINDS };
enum nl_blob_id { NL_ACCOUNTS, NL_OWNERS, NL_ALIASES, NL_ALLOCATIONS, NL_POLICIES, NL_PROJECTIONS, NL_BLOBS };
struct nl_identity {
    uint64_t sequence;
    uint64_t volume;
    uint64_t transaction;
    uint64_t generation;
};
struct nl_blob { const uint8_t *data; size_t bytes; };
struct nl_record {
    struct nl_identity identity;
    enum nl_kind kind;
    const uint8_t *data;
};
struct nl_table {
    struct nl_record header;
    enum nl_kind kind;
    uint32_t count;
    const uint8_t *records;
};
struct nl_bundle {
    struct nl_record header;
    struct nl_blob blobs[NL_BLOBS];
    struct nl_table tables[4];
};
struct nl_allocation {
    struct nl_identity identity;
    uint32_t uid;
    uint32_t state;
    uint64_t owner_key;
    uint64_t owner_generation;
    uint64_t account_generation;
    uint32_t sid[3];
    char login[32];
    char folder[41];
    uint8_t short_name[11];
    char root[64];
    char old_root[64];
    uint8_t account_sha256[32];
};
/* Views borrow sealed immutable storage. Caller retains it under the namespace
 * generation lock for their entire lifetime, including lookup. Outputs are
 * published only on success. Missing records are errors, never implicit OLD. */
uint32_t nl_u32(const void *);
uint64_t nl_u64(const void *);
void nl_put32(void *, uint32_t);
void nl_put64(void *, uint64_t);
bool nl_zero(const void *, size_t);
bool nl_padded(const void *, size_t);
bool nl_text_equal(const char *,const char *);
bool nl_text_has(const char *,const char *);
bool nl_path(const char *, size_t capacity, bool empty);
bool nl_login(const char *, size_t capacity);
bool nl_folder_name(const char *, size_t capacity);
bool nl_short_name(const uint8_t[11]);
void nl_short_spelling(const uint8_t[11],char[13]);
bool nl_native_root(const char[64]);
bool nl_legacy_root(const char[64]);
int nl_record_read(enum nl_kind, const void *, size_t, const struct nl_identity *, struct nl_record *);
int nl_record_build(enum nl_kind, const struct nl_identity *, const void *body, size_t body_bytes,
                    void *, size_t, size_t *);
int nl_allocation_read(const struct nl_record *, struct nl_allocation *);
int nl_allocation_encode(const struct nl_allocation *, void *, size_t, size_t *);
int nl_table_read(enum nl_kind, struct nl_blob, const struct nl_identity *, struct nl_table *);
int nl_table_record(const struct nl_table *, uint32_t, struct nl_record *);
int nl_bundle_read(struct nl_blob, const struct nl_blob[NL_BLOBS],
                   const struct nl_identity *, struct nl_bundle *);
int nl_allocation_find(const struct nl_bundle *, uint32_t uid, struct nl_allocation *);
#endif
