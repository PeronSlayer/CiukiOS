/* Private detached generation preparation, never called by live management.
 * SPDX-License-Identifier: MIT */
#ifndef ACCT_NATIVE_LAYOUT_H
#define ACCT_NATIVE_LAYOUT_H
#include "accounts.h"
#include "../../src/kernel/fs/native_folders.h"
/* The provider inspects real FAT long/short entries and the retained plan. It
 * returns the ACTUAL reserved/planned alias, EEXIST for either namespace, or
 * another errno. No '~1' prediction is permitted. L4 owns durable reservation. */
struct acct_layout_names {
    void *ctx;
    int (*candidate)(void *,const char *folder,uint8_t actual_short_name[11]);
};
int acct_layout_allocate(const struct acct_record *,const struct nl_allocation *identity,
                          const struct nl_table *retained,bool imported,
                          const struct acct_layout_names *,struct nl_allocation *);
/* Uses the store only for its bounded allocator. No reads/writes of the active
 * account service, no generation selection and no environment authority. */
int acct_layout_generation(const struct acct_store *,unsigned layout,struct nl_blob bundle,
                            const struct nl_blob[NL_BLOBS],const struct nl_identity *,struct nl_generation *);
#endif
