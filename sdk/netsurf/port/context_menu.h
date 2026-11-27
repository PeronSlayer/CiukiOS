/* SPDX-License-Identifier: MIT
 * fx-nsresponsive: the page context menu (right click, Shift+F10, the Menu
 * key), modelled on Internet Explorer 6 and Firefox. This module chooses
 * the items for what is under the pointer; chrome.c runs them. It knows the
 * toolkit (libdeskui) only, not NetSurf, so the host frame test renders it
 * (tests/host/netsurf/context_menu_test.c).
 *
 * Groups, in the reference browsers' order:
 * - editable text field: Undo, Cut, Copy, Paste, Delete, Select All
 *   (IE6 and Firefox: the Windows edit control menu);
 * - link: Open Link in New Tab, Open Link in New Window, Copy Link Address,
 *   Save Link As (Firefox; IE6: Open in New Window, Save Target As, Copy
 *   Shortcut);
 * - image: View Image, Copy Image, Save Image As, Copy Image Address,
 *   Set as Wallpaper (IE6: Save Picture As, Set as Background, Copy);
 * - otherwise the page: Back, Forward, Reload, Stop, Save Page As, Print,
 *   View Page Source, Select All, and Copy when text is selected.
 * A linked image shows the link group, then the image group. Unavailable
 * actions are greyed (DU_ITEM_DISABLED), never hidden, as in IE6, except
 * Copy, which the page menu shows only with a selection (Firefox).
 * Accelerators are unique within every menu this module builds (the host
 * test checks every combination, in English and Italian). */
#ifndef CIUKI_NETSURF_CONTEXT_MENU_H
#define CIUKI_NETSURF_CONTEXT_MENU_H
#include <stdbool.h>
#include "apps/libdeskui/deskui.h"

/* What the pointer (or the keyboard focus) is on. */
#define CIUKI_CTX_LINK      1u
#define CIUKI_CTX_IMAGE     2u
#define CIUKI_CTX_TEXT      4u   /* an editable text field (input, textarea) */
#define CIUKI_CTX_SELECTION 8u   /* the page has selected text */
/* Editor state of the text field (NetSurf browser_editor_flags). */
#define CIUKI_CTX_CAN_COPY  1u
#define CIUKI_CTX_CAN_CUT   2u
#define CIUKI_CTX_CAN_PASTE 4u
struct ciuki_context_hit {
    unsigned what;      /* CIUKI_CTX_* bits */
    unsigned edit;      /* CIUKI_CTX_CAN_* for a text field */
    bool back, forward; /* history */
    bool loading;       /* Stop is available */
    bool wallpaper;     /* the image is a complete BMP/PNG/JPEG/GIF picture */
    bool printable;     /* the window can print now */
    bool saveable;      /* the page has a source to save or show */
};

/* Item ids: above every chrome widget id (chrome_ui.h) and the dialogs'. */
enum ciuki_context_id {
    CIUKI_CTX_ID_FIRST = 0x4300,
    CTX_BACK = CIUKI_CTX_ID_FIRST, CTX_FORWARD, CTX_RELOAD, CTX_STOP, CTX_SAVE_PAGE, CTX_PRINT, CTX_VIEW_SOURCE,
    CTX_SELECT_ALL, CTX_COPY,
    CTX_LINK_TAB, CTX_LINK_WINDOW, CTX_LINK_COPY, CTX_LINK_SAVE,
    CTX_IMAGE_VIEW, CTX_IMAGE_COPY, CTX_IMAGE_SAVE, CTX_IMAGE_COPY_ADDRESS, CTX_IMAGE_WALLPAPER,
    CTX_EDIT_UNDO, CTX_EDIT_CUT, CTX_EDIT_COPY, CTX_EDIT_PASTE, CTX_EDIT_DELETE, CTX_EDIT_SELECT_ALL,
    CIUKI_CTX_ID_END
};
#define CIUKI_CONTEXT_ITEMS_MAX 24u
static inline bool ciuki_context_id(int id) { return id >= CIUKI_CTX_ID_FIRST && id < CIUKI_CTX_ID_END; }

/* Fill out[] (at least CIUKI_CONTEXT_ITEMS_MAX entries) with the menu for
 * hit, labels in the UI language; returns the item count (separators
 * included, never leading, trailing or doubled). */
unsigned ciuki_context_menu_build(const struct ciuki_context_hit *hit, struct du_menu_item *out);
/* The keyboard opens the menu: Shift+F10 or the Menu (Application) key,
 * without Ctrl or Alt (Windows "Keyboard shortcuts": SHIFT+F10 displays the
 * shortcut menu for the selected item). */
bool ciuki_context_menu_key(unsigned code, unsigned modifiers);
#endif
