/* Installed layout-1 views of the system volume (docs/validation/fx-layout.md
 * R3-2..R3-4). Private: no SDK interface, no caller-supplied authority.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_NAMESPACE_H
#define CIUKI_NATIVE_NAMESPACE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
struct vfs;
struct security_subject;
#define NL_NS_PATH 160u
#define NL_NS_VIEWS 320u
#define NL_NS_MARKER "/System/Update/NATIVE.LAY"
#define NL_NS_MARKER_MAX 65536u
enum { NL_NS_MACHINE=1, NL_NS_USER=2, NL_NS_SESSION=3 };
enum { NL_NS_TOMBSTONE=1u, NL_NS_SUFFIX=2u };
enum { NL_NS_COMPAT=1, NL_NS_DATA=2 }; /* machine compatibility or data link */
struct nl_ns_view {
    char source[NL_NS_PATH]; /* logical, absolute, no trailing slash */
    char target[NL_NS_PATH]; /* physical, or "{profile}/..." for NL_NS_SESSION */
    uint32_t uid;            /* NL_NS_USER only */
    uint16_t length;         /* strlen(source) */
    uint8_t scope, flags, visible, kind;
    /* fx-deskspin: filled by nl_namespace_seal. A nested machine view's
     * logical parent mapped with no user or session (the mapping a listing
     * compares with its directory); parent_state 1: parent_mapped holds it,
     * -1: the view is no child listing entry (not nested, user scope,
     * tombstone, a pinned anchor, or its parent maps nowhere), 0: not sealed. */
    int8_t parent_state;
    bool repeated;           /* a machine view listed under an earlier one's spelling */
    uint32_t leaf_hash;      /* case-folded hash of the leaf name, 0 unknown */
    char parent_mapped[NL_NS_PATH];
};
struct nl_namespace {
    uint64_t generation;
    unsigned count;
    bool sealed;             /* fx-deskspin: every view's parent_* is current */
    struct nl_ns_view *views[NL_NS_VIEWS]; /* one small heap object per view */
};
/* Construction is off-line: a namespace is bound only when complete. */
void nl_namespace_init(struct nl_namespace *,uint64_t generation);
void nl_namespace_free(struct nl_namespace *);
int nl_namespace_add(struct nl_namespace *,const char *source,const char *target,
                     unsigned scope,uint32_t uid,unsigned flags,bool visible);
int nl_namespace_defaults(struct nl_namespace *);
/* fx-deskspin: precompute each nested view's parent mapping once the table is
 * complete (before native_layout_bind). Directory listings then compare one
 * stored path per view instead of mapping every view's parent again (each
 * mapping scans the whole table): listing /Programs of image d6b4284d (55
 * child views) decoded 2.9 million path characters, now 126
 * (docs/validation/fx-deskspin.md). Any later add or refusal clears the
 * seal; an unsealed table is answered exactly as before. */
void nl_namespace_seal(struct nl_namespace *);
/* The builder's sealed baseline marker: header line, "view\tsource\ttarget"
 * rows, "end". Any other byte refuses the whole marker. */
int nl_namespace_marker(struct nl_namespace *,const char *text,size_t bytes);
/* The same parser fed in pieces (the kernel reads the marker in small
 * chunks). A refusal removes every view the marker added. */
struct nl_marker { unsigned state,used,initial; size_t total; char line[2*NL_NS_PATH+16]; };
void nl_marker_begin(struct nl_marker *,const struct nl_namespace *);
int nl_marker_feed(struct nl_marker *,struct nl_namespace *,const char *text,size_t bytes);
int nl_marker_end(struct nl_marker *,struct nl_namespace *);
/* System-volume activation (R3-4), once per boot after the volume is
 * attached and before any system file is opened by name. 0: layout 0;
 * 1: layout 1 bound; -errno: the marker or the tree is not a complete native
 * volume and the volume is withheld (never served as layout 0). */
int native_layout_probe(struct vfs *,unsigned drive);
void native_layout_boot(void);
void native_layout_release(struct vfs *); /* quiescent teardown of the probed table */
/* base and out are absolute logical paths with '/' separators; relative may
 * use either separator. '.' and '..' collapse on the text, clamped at the
 * root. dot reports a final '.' or '..' component (callers that must refuse
 * such a leaf still can). */
int nl_namespace_join(const char *base,const char *relative,char *out,size_t capacity,bool *dot);
/* 0: no view applies (out is a copy); 1: rewritten; -EACCES: tombstone;
 * -ENAMETOOLONG. profile is the caller's committed root or NULL. */
int nl_namespace_map(const struct nl_namespace *,uint32_t uid,const char *profile,
                     const char *logical,char *out,size_t capacity);
/* nl_namespace_map for a retained subject (NULL: kernel work, uid 0, no
 * session). The session root comes from the kernel's committed session
 * descriptor, never from the caller's environment. */
struct security_subject;
int native_layout_map(const struct nl_namespace *,const struct security_subject *,
                      const char *logical,char *out,size_t capacity);
/* Root listing helpers (R3-7): the n-th visible root view's leaf name, and
 * whether a physical root entry is hidden behind a view of the same name. */
const char *nl_namespace_root_view(const struct nl_namespace *,unsigned index);
const char *nl_namespace_root_target(const struct nl_namespace *,unsigned index);
/* Exact searches also expose data aliases omitted from the root browser. */
const char *nl_namespace_root_entry(const struct nl_namespace *,unsigned index,bool exact,const char **target);
bool nl_namespace_root_hidden(const struct nl_namespace *,const char *name);
/* img53L: nested machine views listed under the physical directory their
 * logical parent resolves to (directory: absolute physical path). The n-th
 * such view's leaf name (and target), and whether a physical entry of that
 * directory is hidden behind one of them. */
const char *nl_namespace_child_view(const struct nl_namespace *,const char *directory,unsigned index,const char **target);
bool nl_namespace_child_hidden(const struct nl_namespace *,const char *directory,const char *name);
/* Class of a listed alias (0: ordinary entry). Includes physical placeholders
 * of session views; those entries must never invite a walk into user data. */
unsigned nl_namespace_entry_kind(const struct nl_namespace *,const char *directory,const char *name);
/* The single installed namespace of the system volume. Bound before any
 * client or service resolves a path on it; never rebound while clients run. */
struct vfs;
int native_layout_bind(struct vfs *,unsigned drive,const struct nl_namespace *);
void native_layout_unbind(struct vfs *);
const struct nl_namespace *native_layout_views(const struct vfs *,unsigned drive);
bool native_layout_active(void);
#endif
