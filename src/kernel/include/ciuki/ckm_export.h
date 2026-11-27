/* Module export markers (docs/design/kernel-modules.md KM4).
 * In every ordinary compile each marker expands to nothing. The export
 * generator (scripts/kmod_exports.py) parses the headers with its own scan
 * definitions of these macros (clang deprecated("...") attributes, whose
 * strings its JSON AST dump shows; annotate strings are not dumped), so the
 * compiler finds the marked declarations, not text matching. The
 * CKM_EXPORTS_SCAN branch below mirrors those definitions;
 * kmod_exports.py check_marker_header keeps the names and arity in step.
 *   CKM_EXPORT                      an ordinary export;
 *   CKM_EXPORT_RETAINS(table, rel)  a registration that stores a caller's
 *                                   pointer; `rel` is its paired release and
 *                                   <table>_references its scanner (KM10.7);
 *   CKM_EXPORT_AS(name)             modules importing `name` resolve to this
 *                                   declaration instead (checked frees);
 *   CKM_SCHEMA(class)               a provider class schema root (KM3/KM4);
 *   CKM_COUNTED_BY(member)          on a pointer member of a schema record:
 *                                   an array of `member` elements.
 * Placement: before a function or object declaration; between `struct` and
 * the tag for CKM_SCHEMA; after the declarator for CKM_COUNTED_BY.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_CKM_EXPORT_H
#define CIUKI_CKM_EXPORT_H
#ifdef CKM_EXPORTS_SCAN
#define CKM_EXPORT __attribute__((deprecated("ckm_export")))
#define CKM_EXPORT_RETAINS(table, release) __attribute__((deprecated("ckm_export;ckm_retains:" #table ":" #release)))
#define CKM_EXPORT_AS(name) __attribute__((deprecated("ckm_export_as:" #name)))
#define CKM_SCHEMA(cls) __attribute__((deprecated("ckm_schema:" #cls)))
#define CKM_COUNTED_BY(member) __attribute__((deprecated("ckm_counted_by:" #member)))
#else
#define CKM_EXPORT
#define CKM_EXPORT_RETAINS(table, release)
#define CKM_EXPORT_AS(name)
#define CKM_SCHEMA(cls)
#define CKM_COUNTED_BY(member)
#endif
#endif
