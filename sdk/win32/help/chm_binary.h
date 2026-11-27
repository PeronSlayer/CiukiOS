/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Private CHM keyword-index extension; not a public SDK header. Format
 * reference: Free Pascal packages/chm/src/chmtypes.pas and chmreader.pas. */
#ifndef CIUKI_CHM_BINARY_H
#define CIUKI_CHM_BINARY_H
#include <stddef.h>
#include <stdint.h>
struct ciuki_chm_keyword {
    const unsigned char *name, *see_also, *topics;
    size_t name_units, see_also_units;
    uint32_t topic_count, char_index;
    uint16_t depth;
};
typedef int (*ciuki_chm_keyword_fn)(void *, const struct ciuki_chm_keyword *);
int ciuki_chm_keywords(const void *, size_t, ciuki_chm_keyword_fn, void *);
#endif
