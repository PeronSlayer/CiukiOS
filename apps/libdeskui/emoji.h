/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESKUI_EMOJI_H
#define CIUKI_DESKUI_EMOJI_H
#include <stddef.h>
#include <stdint.h>

/* Twemoji 16.0.1 / Unicode Emoji 16.0, CLDR 46. Pointers are borrowed for
 * process lifetime. Category IDs and atlas cells belong to this release;
 * persist the UTF-8 sequence, never an index. language="it" selects Italian,
 * everything else selects English. Enumeration contains fully qualified RGI
 * sequences, including skin-tone/ZWJ variants, with CLDR names and keywords.
 * Metadata and lookup never open files. */
struct du_emoji_entry {
    uint32_t cell;
    uint32_t category;
    const char *sequence;
    const char *name;
    const char *keywords;
};
unsigned du_emoji_count(void);
unsigned du_emoji_category_count(void);
/* Category headings are English UI labels; invalid IDs return NULL. */
const char *du_emoji_category_name(unsigned category);
int du_emoji_get(unsigned index, const char *language, struct du_emoji_entry *out);
/* Inspect the first display cluster, bounded by bytes or NUL. Invalid UTF-8
 * consumes one byte. used may be NULL. Return the atlas cell, or -1 for text
 * presentation/unsupported base. A missing combination falls back to its base
 * and still consumes the whole cluster. VS15 always selects text. */
int du_emoji_lookup(const char *utf8, size_t bytes, size_t *used);
/* Emoji-tailored grapheme navigation (UTS #51 / UAX #29 emoji rules).
 * Non-emoji text keeps the UI's existing scalar boundaries. */
size_t du_emoji_cluster(const char *utf8, size_t bytes);
size_t du_emoji_previous(const char *utf8, size_t position);
#endif
