/* Borrowed immutable component views. Private; no SDK registration interface.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_VIEWS_H
#define CIUKI_NATIVE_VIEWS_H
#include "path.h"
#include "native_folders.h"
#include "security_policy.h"
#define NL_VIEW_DEPTH 32u
#define NL_VIEW_EXPANSIONS 16u
struct nl_view_ops {
    void *ctx;
    /* All identities are borrowed under the caller's namespace/subject lock.
     * child returns the actual LFN, even for an actual SFN lookup. A retained
     * SFN without a physical entry must be an explicit CALI record. */
    int (*root)(void *,void **);
    int (*child)(void *,void *,const char *,void **,char [FS_NAME_BYTES]);
    int (*check)(void *,void *,const struct security_subject *,unsigned);
    /* Publication verifies physical shadowing, source anchors and bindings.
     * source checks traversal of the protected logical source at lookup time.
     * These mandatory hooks must never use caller env/registry authority. */
    int (*admit)(void *,const struct nl_record *);
    int (*source)(void *,const struct nl_record *,const struct security_subject *);
    /* Physical enumeration of the already resolved object. ENOENT = end.
     * position belongs to the caller and changes only after consuming a row.
     * Return its actual LFN; logical aliases are merged by nl_view_next. */
    int (*next)(void *,void *,uint32_t *position,char [FS_NAME_BYTES]);
};
struct nl_views {
    const struct nl_generation *generation;
    struct nl_view_ops ops;
    bool ready;
};
/* Caller-owned cursor retains the LOGICAL ancestry separately from physical
 * object identity. Own its node references before releasing the namespace
 * lock, and retain its subject. Generation/subject/session changes invalidate
 * the cursor; it never rebinds a held handle to another identity. */
struct nl_view_cursor {
    uint64_t generation;
    const struct security_subject *subject;
    uint32_t uid;
    uint32_t session;
    void *nodes[NL_VIEW_DEPTH+1];
    uint16_t ends[NL_VIEW_DEPTH+1];
    unsigned depth;
    char logical[FS_PATH_BYTES];
};
struct nl_view_result {
    struct nl_view_cursor cursor;
    void *node,*parent;
    char leaf[FS_NAME_BYTES];
};
int nl_views_prepare(struct nl_views *,const struct nl_generation *,const struct nl_view_ops *);
int nl_view_walk(const struct nl_views *,const struct security_subject *,const struct nl_view_cursor *,
                 const char *,bool missing_leaf,struct nl_view_result *);
struct nl_view_iterator {
    uint64_t generation;
    uint32_t physical;
    uint32_t alias;
    bool physical_done;
};
/* Merge physical children and CALI direct children once, retaining logical
 * ancestry. No presentation string is an identity. Start with a zeroed
 * iterator; a changed generation returns ESTALE. EAGAIN is a bounded-yield
 * boundary after skipped/denied rows, with the iterator already advanced. */
int nl_view_next(const struct nl_views *,const struct security_subject *,const struct nl_view_cursor *,
                  struct nl_view_iterator *,struct nl_view_result *);
/* Protected object exceptions are borrowed from CPOL, with no resident array.
 * key/generation/proof MUST come from the retained live object, not a pathname
 * or caller. A replacement or renamed object cannot inherit an exception. */
int nl_view_exception(const struct nl_views *,const char *,uint64_t key,uint64_t owner_generation,
                      const uint8_t proof[32],struct policy_label *);
#endif
