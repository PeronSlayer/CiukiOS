/* Private inert binary inspection. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_BINARY_H
#define CIUKI_POINTPRINT_BINARY_H
#include "pointprint.h"

enum pp_binary_kind { PP_BINARY_NE = 1, PP_BINARY_PE };
enum pp_export_kind { PP_EXPORT_CODE = 1, PP_EXPORT_DATA, PP_EXPORT_CONSTANT, PP_EXPORT_FORWARDER };
struct pp_binary;
struct pp_binary_info {
    enum pp_binary_kind kind;
    uint32_t modules, imports, exports, view_bytes;
    uint8_t digest[32];
};
struct pp_binary_import {
    char module[PP_NAME]; /* canonical basename or extensionless Win16 identity */
    char name[256]; /* empty => ordinal, except dependency-only events */
    uint32_t ordinal;
    unsigned dependency; /* one event per module: NE, every module-table entry; PE, every import
                           * descriptor with a non-empty lookup list (an empty one is skipped with its
                           * DLL, as the shared PE walk and Wine 10.0 import_dll do; fx-gta3) */
};
struct pp_binary_export {
    enum pp_export_kind kind;
    uint32_t ordinal;
    char forwarder[256]; /* unresolved MODULE.symbol / MODULE.#ordinal */
};
/* Copy input and inspect without executing/loading guest code. Clears *out on
 * failure. reason is a static diagnostic, not a trust/eligibility verdict.
 * The caller retains exclusive ownership; no concurrent close is permitted. */
int pp_binary_open(const void *, size_t, struct pp_binary **out, const char **reason);
/* Same inspection with the remaining aggregate mapped-view work allowance. */
int pp_binary_open_limit(const void *, size_t, uint32_t view_limit, struct pp_binary **out, const char **reason);
void pp_binary_close(struct pp_binary *);
int pp_binary_info(const struct pp_binary *, struct pp_binary_info *);
/* Visitor records are local copies. Negative errno aborts enumeration; positive
 * returns are invalid. No callback grants binding or installation authority. */
int pp_binary_imports(const struct pp_binary *, void *, int (*)(void *, const struct pp_binary_import *));
/* Exactly one of name or ordinal; PE symbol case is significant, NE follows
 * the existing Win16 loader's case-insensitive name lookup. Output zero on
 * failure. A forwarder still needs separate graph resolution. */
int pp_binary_export(const struct pp_binary *, const char *name, uint32_t ordinal,
                     struct pp_binary_export *);
struct pp_binary_module {
    char file[PP_NAME];
    const struct pp_binary *image;
};
struct pp_binary_links { uint32_t modules, imports, forwarders; };
/* Resolve all declared dependencies and imports against these immutable views
 * and the actual host export oracle. The host callback receives NULL/0 for a
 * module-only check; otherwise exactly one of symbol/ordinal. Return 0 only
 * for a real supported module/export, or negative errno. No missing export is
 * replaced by a stub. Package modules cannot shadow reserved core filenames.
 * Module tables are snapshotted; callbacks must not close any supplied view.
 * This proves graph closure against the oracle, never printer-DDI support,
 * signature trust, installation authority or executable eligibility. */
int pp_binary_link(const struct pp_binary_module *, unsigned count, void *ctx,
                   int (*host)(void *, enum pp_binary_kind, const char *module,
                               const char *symbol, uint32_t ordinal),
                   struct pp_binary_links *);
#endif
