/* SPDX-License-Identifier: MIT
 * fx-nsresponsive: the page context menu's items (context_menu.h). */
#include "l10n.h"
#include "context_menu.h"

static unsigned add(struct du_menu_item *out, unsigned n, const char *label, int id, bool enabled)
{
    out[n] = (struct du_menu_item){ label, id, 0, 0, enabled ? 0u : DU_ITEM_DISABLED };
    return n + 1;
}
static unsigned separator(struct du_menu_item *out, unsigned n)
{
    if (!n || (out[n - 1].flags & DU_ITEM_SEPARATOR)) return n;
    out[n] = (struct du_menu_item){ "", 0, 0, 0, DU_ITEM_SEPARATOR };
    return n + 1;
}

unsigned ciuki_context_menu_build(const struct ciuki_context_hit *hit, struct du_menu_item *out)
{
    unsigned n = 0;
    if (!hit || !out) return 0;
    if (hit->what & CIUKI_CTX_TEXT) {
        bool copy = (hit->edit & CIUKI_CTX_CAN_COPY) != 0, cut = (hit->edit & CIUKI_CTX_CAN_CUT) != 0;
        n = add(out, n, _("&Undo"), CTX_EDIT_UNDO, true);
        n = separator(out, n);
        n = add(out, n, _("Cu&t"), CTX_EDIT_CUT, cut);
        n = add(out, n, _("&Copy"), CTX_EDIT_COPY, copy);
        n = add(out, n, _("&Paste"), CTX_EDIT_PASTE, (hit->edit & CIUKI_CTX_CAN_PASTE) != 0);
        n = add(out, n, _("&Delete"), CTX_EDIT_DELETE, cut);
        n = separator(out, n);
        n = add(out, n, _("Select &All"), CTX_EDIT_SELECT_ALL, true);
        return n;
    }
    if (hit->what & CIUKI_CTX_LINK) {
        n = add(out, n, _("Open Link in New &Tab"), CTX_LINK_TAB, true);
        n = add(out, n, _("Open Link in &New Window"), CTX_LINK_WINDOW, true);
        n = separator(out, n);
        n = add(out, n, _("Copy Link Addr&ess"), CTX_LINK_COPY, true);
        n = add(out, n, _("Save Lin&k As..."), CTX_LINK_SAVE, true);
    }
    if (hit->what & CIUKI_CTX_IMAGE) {
        n = separator(out, n);
        n = add(out, n, _("View &Image"), CTX_IMAGE_VIEW, true);
        n = add(out, n, _("Cop&y Image"), CTX_IMAGE_COPY, true);
        n = add(out, n, _("Copy Image Add&ress"), CTX_IMAGE_COPY_ADDRESS, true);
        n = add(out, n, _("Sa&ve Image As..."), CTX_IMAGE_SAVE, true);
        n = separator(out, n);
        n = add(out, n, _("Set as &Wallpaper"), CTX_IMAGE_WALLPAPER, hit->wallpaper);
    }
    if (hit->what & (CIUKI_CTX_LINK | CIUKI_CTX_IMAGE)) {
        if (hit->what & CIUKI_CTX_SELECTION) { n = separator(out, n); n = add(out, n, _("&Copy"), CTX_COPY, true); }
        return n;
    }
    n = add(out, n, _("&Back"), CTX_BACK, hit->back);
    n = add(out, n, _("&Forward"), CTX_FORWARD, hit->forward);
    n = add(out, n, _("&Reload"), CTX_RELOAD, true);
    n = add(out, n, _("&Stop"), CTX_STOP, hit->loading);
    n = separator(out, n);
    n = add(out, n, _("Sa&ve Page As..."), CTX_SAVE_PAGE, hit->saveable);
    n = add(out, n, _("&Print..."), CTX_PRINT, hit->printable);
    n = add(out, n, _("View Page S&ource"), CTX_VIEW_SOURCE, hit->saveable);
    n = separator(out, n);
    n = add(out, n, _("Select &All"), CTX_SELECT_ALL, true);
    if (hit->what & CIUKI_CTX_SELECTION) n = add(out, n, _("&Copy"), CTX_COPY, true);
    return n;
}

bool ciuki_context_menu_key(unsigned code, unsigned modifiers)
{
    if (modifiers & (DU_CTRL | DU_ALT)) return false;
    return code == DU_KEY_MENU || (code == DU_KEY_F10 && (modifiers & DU_SHIFT));
}
