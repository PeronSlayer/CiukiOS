/* Private location model. L3/L6 own traversal, publication and activation.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_FOLDERS_H
#define CIUKI_NATIVE_FOLDERS_H
#include "native_layout.h"
struct security_subject;
struct nl_folder_definition {
    uint32_t id;
    const char *key;
    const char *path;
    const char *english;
    const char *resource;
    unsigned policy;
    const char *compatibility[2];
    const char *csidl;
    const char *known_folder;
    const char *registry;
    const char *environment; /* semicolon-separated projection names */
};
struct nl_generation {
    struct nl_bundle bundle;
    uint32_t layout;
    uint32_t sid[3];
    uint64_t account_generation;
    uint64_t owner_generation;
    bool verified;
};
struct nl_folder_result {
    const struct nl_folder_definition *definition;
    uint64_t generation;
    uint64_t owner_key;
    char path[160];
};
const struct nl_folder_definition *nl_folder(uint32_t);
/* Location query under the retained subject and generation lock. Does not
 * authorize opening the returned path. Personal lookup only for self/SYSTEM;
 * SYSTEM has no personal profile. Common queries have uid=0. */
int nl_folder_resolve(const struct nl_generation *,const struct security_subject *,
                      uint32_t folder_id,uint32_t uid,uint64_t generation,struct nl_folder_result *);
#endif
