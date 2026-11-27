/* SPDX-License-Identifier: MIT
 * Keyboard layouts as data: Set-1 scan codes (the codes the desktop input
 * path delivers) to Unicode code points, for the internal append-only desktop catalog, with Shift, Caps Lock
 * (letters only) and AltGr (right Alt). The setting and its wiring into text
 * input belong to the desktop shell; du_key_char (US, ASCII) is unchanged. */
#ifndef CIUKI_DESKUI_KEYMAP_H
#define CIUKI_DESKUI_KEYMAP_H
#include <stddef.h>
#include <stdint.h>
#include "../desktop/layout_catalog.h"
#define DU_LAYOUT_ENUM(id, code, name, language, klid, hkl) DU_LAYOUT_##id,
enum du_layout { CIUKI_LAYOUTS(DU_LAYOUT_ENUM) DU_LAYOUT_COUNT };
#undef DU_LAYOUT_ENUM
struct du_layout_info { const char *code, *name; };
extern const struct du_layout_info du_layouts[DU_LAYOUT_COUNT];
#define DU_KEYMAP_SHIFT 1u
#define DU_KEYMAP_ALTGR 2u
#define DU_KEYMAP_CAPS 4u
/* Code point for a key press, or 0 when the key produces no character. */
uint32_t du_keymap(enum du_layout, unsigned scancode, unsigned state);
/* Catalog code (case-insensitive) to the layout; -1 when unknown. */
int du_layout_find(const char *code);
/* UTF-8 encoding of a code point (1..4 bytes, NUL terminated); 0 for invalid. */
size_t du_utf8_encode(uint32_t cp, char out[5]);
#endif
