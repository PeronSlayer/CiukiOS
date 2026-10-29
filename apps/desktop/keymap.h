/* SPDX-License-Identifier: MIT
 * Set-1 scan code to Unicode for the desktop's keyboard layouts (settings.h
 * CFG_KEYS_*), including the installed European and American layouts. Shared by the desktop's own
 * text fields and libdeskui. */
#ifndef CIUKI_DESKTOP_KEYMAP_H
#define CIUKI_DESKTOP_KEYMAP_H
#include <stddef.h>
#include "layout_catalog.h"
#define CIUKI_LAYOUT_ENUM(id, code, name, language, klid, hkl) CIUKI_LAYOUT_##id,
enum ciuki_layout_id { CIUKI_LAYOUTS(CIUKI_LAYOUT_ENUM) };
#undef CIUKI_LAYOUT_ENUM
struct ciuki_layout_info {
    const char *code;
    const char *name;
    const char *language;
    unsigned klid;
    unsigned hkl;
};
const struct ciuki_layout_info *ciuki_keymap_info(unsigned layout);
int ciuki_keymap_hkl(unsigned hkl);
#define CIUKI_KEYMAP_SHIFT 1u
#define CIUKI_KEYMAP_ALTGR 2u
#define CIUKI_KEYMAP_CAPS 4u
/* Returns the code point, or 0 when the key produces no character. */
unsigned ciuki_keymap_char(int layout, unsigned code, unsigned modifiers);
/* Layout index for a settings name (for example "us", "it", "us-intl") or CIUKI_KEYMAP env value; 0 when unknown. */
int ciuki_keymap_layout(const char *name);
/* UTF-8 encoding of a code point; returns the byte count (0 for invalid). */
size_t ciuki_utf8_encode(unsigned cp, char out[5]);
#endif
