/* SPDX-License-Identifier: MIT
 * fx-syscolor: the active appearance scheme, where Windows keeps it.
 *
 * Windows 98 keeps the user's colour scheme and window metrics in the user's
 * hive: the [colors] section of WIN.INI and the Display Properties' sizes
 * and fonts became HKCU\Control Panel\Colors and HKCU\Control Panel\Desktop
 * \WindowMetrics (Windows 98 Resource Kit, Table 31.8: WIN.INI [desktop] and
 * [Windows] migrate to \Control Panel\Desktop). Programs that read the keys
 * directly see the scheme USER reports (GetSysColor, SPI_GETNONCLIENTMETRICS).
 * Value names and forms follow Wine 10.0 dlls/win32u/sysparams.c:
 *
 *   Colors         one REG_SZ "R G B" (decimal) per COLOR_* index 0..28, named
 *                  as Windows names them ("Scrollbar" ... "GradientInactiveTitle",
 *                  RGB_ENTRY, set_rgb_entry "%u %u %u").
 *   WindowMetrics  REG_SZ sizes in pixels (set_twips_entry stores positive
 *                  pixels; a negative value is read as twips): BorderWidth,
 *                  ScrollWidth, ScrollHeight, CaptionWidth, CaptionHeight,
 *                  SmCaptionWidth, SmCaptionHeight, MenuWidth, MenuHeight,
 *                  IconSpacing, IconVerticalSpacing, and "Shell Icon Size".
 *                  REG_BINARY fonts CaptionFont, SmCaptionFont, MenuFont,
 *                  StatusFont, MessageFont, IconFont as the 50-byte LOGFONT16
 *                  of Windows 9x/ME (get_font_entry: "win9x-winME format").
 *
 * The values are the scheme USER answers (desktop theme.c desk_win32_appearance,
 * with High Contrast applied as USER applies it): one source, no second copy.
 * Header-only, on the w32srv registry records through the caller's exchange
 * function (explorer_settings.h). Frames stay small (4 KiB limit). */
#ifndef CIUKI_DESKTOP_SCHEME_REGISTRY_H
#define CIUKI_DESKTOP_SCHEME_REGISTRY_H
#include <stdio.h>
#include "appearance.h"
#include "explorer_settings.h"

#define DESK_SCHEME_COLORS_KEY "Control Panel\\Colors"                     /* l10n-ignore: registry key */
#define DESK_SCHEME_METRICS_KEY "Control Panel\\Desktop\\WindowMetrics"    /* l10n-ignore: registry key */
#define DESK_SCHEME_DESKTOP_KEY "Control Panel\\Desktop"                   /* l10n-ignore: registry key */
#define DESK_SCHEME_COLOURS 29u
#define DESK_SCHEME_SIZES 12u
#define DESK_SCHEME_FONTS 6u
#define DESK_SCHEME_LOGFONT16 50u

static inline const char *desk_scheme_colour_name(unsigned index)
{
    static const char *const names[DESK_SCHEME_COLOURS] = {
        "Scrollbar", "Background", "ActiveTitle", "InactiveTitle", "Menu", "Window",            /* l10n-ignore: registry values */
        "WindowFrame", "MenuText", "WindowText", "TitleText", "ActiveBorder", "InactiveBorder", /* l10n-ignore: registry values */
        "AppWorkSpace", "Hilight", "HilightText", "ButtonFace", "ButtonShadow", "GrayText",    /* l10n-ignore: registry values */
        "ButtonText", "InactiveTitleText", "ButtonHilight", "ButtonDkShadow", "ButtonLight",   /* l10n-ignore: registry values */
        "InfoText", "InfoWindow", "ButtonAlternateFace", "HotTrackingColor",                   /* l10n-ignore: registry values */
        "GradientActiveTitle", "GradientInactiveTitle"};                                       /* l10n-ignore: registry values */
    return index < DESK_SCHEME_COLOURS ? names[index] : "";
}
/* "R G B" of COLOR_* index (XRGB in the appearance record). */
static inline void desk_scheme_colour_text(const struct appearance *a, unsigned index, char out[16])
{
    uint32_t c = ap_colour(a, (int)index);
    snprintf(out, 16, "%u %u %u", (unsigned)(c >> 16 & 255u), (unsigned)(c >> 8 & 255u), (unsigned)(c & 255u));
}
/* The WindowMetrics sizes, in the order of desk_scheme_size_name, as USER's
 * GetSystemMetrics/SPI_GETNONCLIENTMETRICS/SPI_GETICONMETRICS give them. */
static inline const char *desk_scheme_size_name(unsigned index)
{
    static const char *const names[DESK_SCHEME_SIZES] = {
        "BorderWidth", "ScrollWidth", "ScrollHeight", "CaptionWidth", "CaptionHeight",       /* l10n-ignore: registry values */
        "SmCaptionWidth", "SmCaptionHeight", "MenuWidth", "MenuHeight", "IconSpacing",       /* l10n-ignore: registry values */
        "IconVerticalSpacing", "Shell Icon Size"};                                           /* l10n-ignore: registry values */
    return index < DESK_SCHEME_SIZES ? names[index] : "";
}
static inline int desk_scheme_size(const struct appearance *a, unsigned index)
{
    const struct ap_item *v = a->item;
    switch (index) {
    case 0: return ap_scale(a, v[AP_ACTIVE_BORDER].size);
    case 1: return ap_scale(a, v[AP_SCROLLBAR].size);
    case 2: return ap_scale(a, a->dimension[AP_SCROLL_HEIGHT]);
    case 3: return ap_scale(a, a->dimension[AP_CAPTION_WIDTH]);
    case 4: return ap_scale(a, v[AP_ACTIVE_TITLE].size);
    case 5: return ap_scale(a, a->dimension[AP_SMALL_WIDTH]);
    case 6: return ap_scale(a, v[AP_SMALL_TITLE].size);
    case 7: return ap_scale(a, a->dimension[AP_MENU_WIDTH]);
    case 8: return ap_scale(a, v[AP_MENU].size);
    case 9: return ap_scale(a, v[AP_ICON_X].size);
    case 10: return ap_scale(a, v[AP_ICON_Y].size);
    case 11: return ap_scale(a, (a->effects & AP_LARGE_ICONS) ? 48 : v[AP_ICON].size);
    default: return 0;
    }
}
/* The six WindowMetrics fonts and the appearance item each one is
 * (NONCLIENTMETRICS order, USER system.c: lfStatusFont is the Tooltip item). */
static inline const char *desk_scheme_font_name(unsigned index)
{
    static const char *const names[DESK_SCHEME_FONTS] = {
        "CaptionFont", "SmCaptionFont", "MenuFont", "StatusFont", "MessageFont", "IconFont"}; /* l10n-ignore: registry values */
    return index < DESK_SCHEME_FONTS ? names[index] : "";
}
static inline int desk_scheme_font_item(unsigned index)
{
    static const uint8_t items[DESK_SCHEME_FONTS] = {AP_ACTIVE_TITLE, AP_SMALL_TITLE, AP_MENU, AP_TOOLTIP, AP_MESSAGE, AP_ICON};
    return index < DESK_SCHEME_FONTS ? items[index] : AP_MESSAGE;
}
/* LOGFONT16: lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight (INT16
 * each), lfItalic, lfUnderline, lfStrikeOut, lfCharSet, lfOutPrecision,
 * lfClipPrecision, lfQuality, lfPitchAndFamily, lfFaceName[32]. */
static inline void desk_scheme_logfont16(const struct appearance *a, int item, uint8_t out[DESK_SCHEME_LOGFONT16])
{
    memset(out, 0, DESK_SCHEME_LOGFONT16);
    int32_t height = ap_font_height(a, item);
    unsigned weight = ap_font_weight(a, item);
    out[0] = (uint8_t)((uint32_t)height & 255u); out[1] = (uint8_t)((uint32_t)height >> 8 & 255u);
    out[8] = (uint8_t)(weight & 255u); out[9] = (uint8_t)(weight >> 8);
    out[10] = (uint8_t)ap_font_italic(a, item);
    out[13] = 1;   /* DEFAULT_CHARSET, as SPI_GETNONCLIENTMETRICS reports */
    const char *face = ap_font_face(a->item[item].font);
    size_t n = strlen(face);
    memcpy(out + 18, face, n < 31 ? n : 31);
}
/* fx-xprocwin round 6: HKCU\Control Panel\Desktop "UserPreferencesMask": the registry reference's default
 * with bit 1 (menu animation) from the record's Effects. */
#define DESK_SCHEME_PREFERENCES_DEFAULT 0x80003E9Eu
#define DESK_SCHEME_PREFERENCE_MENU_ANIMATION 0x02u
static inline uint32_t desk_scheme_preferences_mask(const struct appearance *a)
{
    uint32_t mask = DESK_SCHEME_PREFERENCES_DEFAULT & ~DESK_SCHEME_PREFERENCE_MENU_ANIMATION;
    return (a->effects & AP_MENU_ANIMATION) ? mask | DESK_SCHEME_PREFERENCE_MENU_ANIMATION : mask;
}
/* Writes the scheme. 0, or the first -errno (-EPIPE/-ENOSYS: the registry
 * cannot be reached; the caller retries at the next change). */
static inline int desk_scheme_registry_write(desk_explorer_exchange x, const struct appearance *a)
{
    uint32_t key = 0;
    int e = desk_explorer_key(x, W32R_CREATE, DESK_SCHEME_COLORS_KEY, &key);
    if (e) return e;
    for (unsigned i = 0; !e && i < DESK_SCHEME_COLOURS; i++) {
        char text[16]; desk_scheme_colour_text(a, i, text);
        e = desk_explorer_set(x, key, desk_scheme_colour_name(i), 1, text, (unsigned)strlen(text) + 1);
    }
    desk_explorer_close(x, key);
    if (e) return e;
    e = desk_explorer_key(x, W32R_CREATE, DESK_SCHEME_METRICS_KEY, &key);
    if (e) return e;
    for (unsigned i = 0; !e && i < DESK_SCHEME_SIZES; i++) {
        char text[16]; snprintf(text, sizeof(text), "%d", desk_scheme_size(a, i));
        e = desk_explorer_set(x, key, desk_scheme_size_name(i), 1, text, (unsigned)strlen(text) + 1);
    }
    for (unsigned i = 0; !e && i < DESK_SCHEME_FONTS; i++) {
        uint8_t font[DESK_SCHEME_LOGFONT16]; desk_scheme_logfont16(a, desk_scheme_font_item(i), font);
        e = desk_explorer_set(x, key, desk_scheme_font_name(i), 3, font, sizeof(font));
    }
    /* fx-xprocwin round 6 (lead decision 3): the window animation (SPI_SETANIMATION's iMinAnimate) is
     * WindowMetrics "MinAnimate", REG_SZ "0" (disabled) or "1" (enabled, the default) (Windows 2000 Registry
     * Reference, MinAnimate, learn.microsoft.com cc938230: "Determines whether a window animates while being
     * resized", set from Display's Effects tab). */
    if (!e) e = desk_explorer_set(x, key, "MinAnimate", 1, (a->effects & AP_NO_WINDOW_ANIMATION) ? "0" : "1", 2);   /* l10n-ignore: registry value */
    desk_explorer_close(x, key);
    if (e) return e;
    /* fx-xprocwin round 5: two of the Effects a program sets with SystemParametersInfo live under
     * HKCU\Control Panel\Desktop as Windows keeps them: "DragFullWindows" REG_SZ "1"/"0" (Wine 10.0
     * sysparams.c BOOL_ENTRY(DRAGFULLWINDOWS, FALSE, DESKTOP_KEY, "DragFullWindows"); ReactOS sysparams.c
     * SPI_SETDRAGFULLWINDOWS stores VAL_DRAG under KEY_DESKTOP) and "FontSmoothing" REG_SZ "2"/"0" (Wine
     * UINT_ENTRY(FONTSMOOTHING, 2, DESKTOP_KEY, "FontSmoothing"); ReactOS reads VAL_FONTSMOOTHING "== 2").
     * fx-xprocwin round 6 (lead decision 3): menu animation is bit 1 (0x02) of the REG_BINARY
     * UserPreferencesMask (Windows 2000 Registry Reference, UserPreferencesMask, learn.microsoft.com
     * cc957204: bit 1 "Menu animation"; Wine 10.0 USERPREF_ENTRY(MENUANIMATION, 0, 0x02); ReactOS
     * UPM_MENUANIMATION). The other bits keep the reference's default 0x80003E9E (no Windows 98 table was
     * reachable; KB187222 shows Windows 98 keeps the same REG_BINARY value), written as the four
     * little-endian bytes ReactOS stores (RegWriteUserSetting(..., REG_BINARY, &dwRegMask, sizeof(DWORD))). */
    e = desk_explorer_key(x, W32R_CREATE, DESK_SCHEME_DESKTOP_KEY, &key);
    if (e) return e;
    e = desk_explorer_set(x, key, "DragFullWindows", 1, (a->effects & AP_FULL_DRAG) ? "1" : "0", 2);   /* l10n-ignore: registry value */
    if (!e) e = desk_explorer_set(x, key, "FontSmoothing", 1, (a->effects & AP_SMOOTH) ? "2" : "0", 2);  /* l10n-ignore: registry value */
    if (!e) {
        uint32_t mask = desk_scheme_preferences_mask(a);
        uint8_t bytes[4] = {(uint8_t)mask, (uint8_t)(mask >> 8), (uint8_t)(mask >> 16), (uint8_t)(mask >> 24)};
        e = desk_explorer_set(x, key, "UserPreferencesMask", 3, bytes, sizeof(bytes));   /* l10n-ignore: registry value */
    }
    desk_explorer_close(x, key);
    return e;
}
#endif
