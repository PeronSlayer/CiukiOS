/* SPDX-License-Identifier: MIT
 * fx-xprocwin round 5 (lead decision 1): a Win32 program's SystemParametersInfo write of a value the desktop's
 * appearance record holds (SPI_SETDRAGFULLWINDOWS, SPI_SETFONTSMOOTHING, SPI_SETMENUANIMATION,
 * SPI_SETANIMATION, SPI_SETNONCLIENTMETRICS), as USER32 sends it to the desktop (protocol.h
 * DESK_APPEARANCE_SPI) and as the desktop applies it to its own record.
 *
 * USER answers SystemParametersInfo from the Win32 view of the desktop's record (theme.c
 * desk_win32_appearance: Windows' iCaptionHeight 20 for the skin's 24-pixel band, iMenuHeight 18 for its
 * 19-pixel rows, the font faces as names). Until this round USER wrote that view back to desktop.cfg as the
 * desktop's own record, so a program that only re-applied what it had read (GetNonClientMetrics followed by
 * SPI_SETNONCLIENTMETRICS, or any of the effect setters with SPIF_UPDATEINIFILE) left the desktop drawing a
 * 20-pixel band and 18-pixel menus. Now USER sends only what the program changed against what USER had
 * reported, in Win32 units at 96 DPI, and the desktop maps each value back to its own units (ap_spi_apply):
 * the inverse of desk_win32_appearance, so the Win32 view of the result is what the program set. The desktop
 * applies, as Windows does, every value its Display Properties expose (the four Effects boxes, the Appearance
 * sizes and fonts); the NONCLIENTMETRICS widths it does not draw (iScrollHeight, iCaptionWidth,
 * iSmCaptionWidth, iMenuWidth) are kept in the record for USER and the registry copy (scheme_registry.h), and
 * a font face the desktop has no family for keeps the desktop's face.
 *
 * Without SPIF_UPDATEINIFILE the change is the session's (Wine 10.0 dlls/win32u/sysparams.c save_entry writes
 * the volatile key, ReactOS sysparams.c SpiSetInt stores it only with the flag): the desktop draws it and
 * USER answers it, desktop.cfg and HKCU keep the durable value (client.c appearance_spi).
 *
 * Wire (DESK_APPEARANCE_SPI payload, AP_SPI_BYTES, little endian):
 *    0 flags        SPIF_UPDATEINIFILE (1) | SPIF_SENDCHANGE (2)
 *    4 action       37, 73, 75, 42 or 0x1003 (the SystemParametersInfo action)
 *    8 effect_mask  the AP_* effect bits the write sets: AP_FULL_DRAG (37), AP_SMOOTH (75),
 *                   AP_MENU_ANIMATION (0x1003), AP_NO_WINDOW_ANIMATION (73, stored inverted); 0 for 42
 *   12 effects      their values (no bit outside effect_mask)
 *   16 size_mask    bit n: size[n] changed (AP_SPI_SIZES, action 42 only)
 *   20 font_mask    bit n: font n's height, weight and italic changed; bit 8 + n: its face (action 42 only)
 *   24 size[12]     the changed sizes in 96-DPI pixels of the Win32 view (1..128), 0 when absent
 *   36 font[5][4]   points (6..36), style (1 bold, 2 italic), face (AP_SPI_FACE_*), 0; zeros when absent */
#ifndef CIUKI_DESKTOP_APPEARANCE_SPI_H
#define CIUKI_DESKTOP_APPEARANCE_SPI_H
#include <stdint.h>
#include "appearance.h"

#define AP_SPI_BYTES 56u
enum { AP_SPI_BORDER, AP_SPI_SCROLL, AP_SPI_TITLE, AP_SPI_SMALL_TITLE, AP_SPI_MENU,
       AP_SPI_SCROLL_HEIGHT, AP_SPI_CAPTION_WIDTH, AP_SPI_SMALL_WIDTH, AP_SPI_MENU_WIDTH, AP_SPI_SIZES };
/* NONCLIENTMETRICS fonts in structure order: lfCaptionFont, lfSmCaptionFont, lfMenuFont, lfStatusFont,
 * lfMessageFont (the Tooltip item is the status font, USER system.c). */
enum { AP_SPI_FONT_CAPTION, AP_SPI_FONT_SMALL, AP_SPI_FONT_MENU, AP_SPI_FONT_STATUS, AP_SPI_FONT_MESSAGE, AP_SPI_FONTS };
/* The desktop's two families (ap_font_face): Inter and Inconsolata. */
enum { AP_SPI_FACE_PROPORTIONAL = 1, AP_SPI_FACE_FIXED = 2 };
#define AP_SPI_EFFECTS (AP_FULL_DRAG | AP_SMOOTH | AP_MENU_ANIMATION | AP_NO_WINDOW_ANIMATION)
#define AP_SPI_FONT_FACE(n) (1u << (8 + (n)))

struct ap_spi_font { uint8_t points, style, face; };
struct ap_spi {
    uint32_t flags, action, effect_mask, effects, size_mask, font_mask;
    uint8_t size[AP_SPI_SIZES];
    struct ap_spi_font font[AP_SPI_FONTS];
};

static inline int ap_spi_font_item(unsigned n)
{
    static const uint8_t items[AP_SPI_FONTS] = {AP_ACTIVE_TITLE, AP_SMALL_TITLE, AP_MENU, AP_TOOLTIP, AP_MESSAGE};
    return n < AP_SPI_FONTS ? items[n] : AP_MESSAGE;
}
/* The effect bit of an effect setter, 0 for another action. */
static inline uint32_t ap_spi_effect(uint32_t action)
{
    return action == 37 ? AP_FULL_DRAG : action == 75 ? AP_SMOOTH : action == 0x1003 ? AP_MENU_ANIMATION :
           action == 73 ? AP_NO_WINDOW_ANIMATION : 0;
}
static inline void ap_spi_put32(uint8_t *p, uint32_t v)
{ p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static inline uint32_t ap_spi_get32(const uint8_t *p)
{ return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static inline void ap_spi_encode(const struct ap_spi *q, uint8_t out[AP_SPI_BYTES])
{
    for (unsigned k = 0; k < AP_SPI_BYTES; k++) out[k] = 0;
    ap_spi_put32(out, q->flags); ap_spi_put32(out + 4, q->action);
    ap_spi_put32(out + 8, q->effect_mask); ap_spi_put32(out + 12, q->effects);
    ap_spi_put32(out + 16, q->size_mask); ap_spi_put32(out + 20, q->font_mask);
    for (unsigned k = 0; k < AP_SPI_SIZES; k++) out[24 + k] = q->size[k];
    for (unsigned n = 0; n < AP_SPI_FONTS; n++) {
        out[36 + 4 * n] = q->font[n].points; out[37 + 4 * n] = q->font[n].style; out[38 + 4 * n] = q->font[n].face;
    }
}
/* 1 when the bytes are a well-formed write: one action's own fields, present values in range, absent ones
 * and the padding zero. */
static inline int ap_spi_decode(struct ap_spi *q, const uint8_t *b, unsigned n)
{
    if (n != AP_SPI_BYTES) return 0;
    q->flags = ap_spi_get32(b); q->action = ap_spi_get32(b + 4);
    q->effect_mask = ap_spi_get32(b + 8); q->effects = ap_spi_get32(b + 12);
    q->size_mask = ap_spi_get32(b + 16); q->font_mask = ap_spi_get32(b + 20);
    uint32_t effect = ap_spi_effect(q->action);
    if (q->flags > 3 || (q->action != 42 && !effect) || (q->effects & ~q->effect_mask)) return 0;
    if (q->action == 42 ? q->effect_mask != 0 : (q->effect_mask != effect || q->size_mask || q->font_mask)) return 0;
    if (q->size_mask >> AP_SPI_SIZES || (q->font_mask & ~(0x1fu | 0x1f00u))) return 0;
    for (unsigned k = 0; k < 12; k++) {
        uint8_t v = b[24 + k];
        if ((k < AP_SPI_SIZES && (q->size_mask >> k & 1u)) ? (!v || v > 128) : v != 0) return 0;
        if (k < AP_SPI_SIZES) q->size[k] = v;
    }
    for (unsigned f = 0; f < AP_SPI_FONTS; f++) {
        const uint8_t *p = b + 36 + 4 * f;
        int metric = (q->font_mask >> f) & 1u, face = (q->font_mask & AP_SPI_FONT_FACE(f)) != 0;
        if (metric ? (p[0] < 6 || p[0] > 36 || p[1] > 3) : (p[0] || p[1])) return 0;
        if (face ? (p[2] != AP_SPI_FACE_PROPORTIONAL && p[2] != AP_SPI_FACE_FIXED) : p[2] != 0) return 0;
        if (p[3]) return 0;
        q->font[f].points = p[0]; q->font[f].style = p[1]; q->font[f].face = p[2];
    }
    return 1;
}
/* The desktop's font index for a family: the skin's own face for the item when it is of that family (the skin's
 * title face stays the skin's), else the family's plain face (theme.h DESK_FONT_UI 0, DESK_FONT_MONO 3). */
static inline uint8_t ap_spi_face(unsigned family, const struct appearance *skin, int item)
{
    int fixed = family == AP_SPI_FACE_FIXED;
    if (skin) {
        uint8_t own = skin->item[item].font;
        if ((own == 3 || own == 4) == fixed) return own;   /* ap_font_face: 3 and 4 are Inconsolata */
    }
    return fixed ? 3u : 0u;
}
/* Applies the write to the desktop's record `a` (its own units). view: the Win32 view of `a` that USER
 * answers (desk_win32_appearance); skin: the skin's own record when the scheme is a skin (theme.h
 * desk_skin_appearance), NULL for a High Contrast scheme, whose view is the record itself. Each value maps
 * back through desk_win32_appearance's conversions: an iCaptionHeight that is the skin's band less its border
 * and SM_CYBORDER (20) is the skin's band while the border is the skin's; iMenuHeight 18 is the skin's menu
 * rows. A border change keeps the title the program saw. Returns 0, or -1 when the result is not a valid
 * record (it is then left unchanged). */
static inline int ap_spi_apply(struct appearance *a, const struct appearance *view, const struct appearance *skin,
                               const struct ap_spi *q)
{
    struct appearance next = *a, windows;
    ap_default(&windows, 0);
    struct ap_item *v = next.item;
    next.effects = (uint16_t)((next.effects & ~q->effect_mask) | (q->effects & q->effect_mask));
    uint32_t mask = q->size_mask;
    uint8_t size[AP_SPI_SIZES];
    for (unsigned k = 0; k < AP_SPI_SIZES; k++) size[k] = q->size[k];
    if ((mask & 1u << AP_SPI_BORDER) && !(mask & 1u << AP_SPI_TITLE)) {
        mask |= 1u << AP_SPI_TITLE; size[AP_SPI_TITLE] = view->item[AP_ACTIVE_TITLE].size;
    }
    if (mask & 1u << AP_SPI_BORDER) v[AP_ACTIVE_BORDER].size = v[AP_INACTIVE_BORDER].size = size[AP_SPI_BORDER];
    if (mask & 1u << AP_SPI_SCROLL) v[AP_SCROLLBAR].size = size[AP_SPI_SCROLL];
    if (mask & 1u << AP_SPI_TITLE) {
        unsigned title = size[AP_SPI_TITLE];
        if (skin && v[AP_ACTIVE_BORDER].size == skin->item[AP_ACTIVE_BORDER].size &&
            title + skin->item[AP_ACTIVE_BORDER].size + 1u == skin->item[AP_ACTIVE_TITLE].size)
            title = skin->item[AP_ACTIVE_TITLE].size;
        v[AP_ACTIVE_TITLE].size = v[AP_INACTIVE_TITLE].size = (uint8_t)title;
    }
    if (mask & 1u << AP_SPI_SMALL_TITLE) v[AP_SMALL_TITLE].size = size[AP_SPI_SMALL_TITLE];
    if (mask & 1u << AP_SPI_MENU)
        v[AP_MENU].size = skin && size[AP_SPI_MENU] == windows.item[AP_MENU].size ? skin->item[AP_MENU].size : size[AP_SPI_MENU];
    static const uint8_t dimension[4] = {AP_SCROLL_HEIGHT, AP_CAPTION_WIDTH, AP_SMALL_WIDTH, AP_MENU_WIDTH};
    for (unsigned k = 0; k < 4; k++)
        if (mask & 1u << (AP_SPI_SCROLL_HEIGHT + k)) next.dimension[dimension[k]] = size[AP_SPI_SCROLL_HEIGHT + k];
    for (unsigned f = 0; f < AP_SPI_FONTS; f++) {
        int item = ap_spi_font_item(f);
        for (int twin = 0; twin < (f == AP_SPI_FONT_CAPTION ? 2 : 1); twin++) {
            struct ap_item *t = &v[twin ? AP_INACTIVE_TITLE : item];
            if (q->font_mask >> f & 1u) { t->points = q->font[f].points; t->style = q->font[f].style; }
            if (q->font_mask & AP_SPI_FONT_FACE(f)) t->font = ap_spi_face(q->font[f].face, skin, twin ? AP_INACTIVE_TITLE : item);
        }
    }
    if (!ap_valid(&next)) return -1;
    *a = next;
    return 0;
}
#endif
