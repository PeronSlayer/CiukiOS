/* SPDX-License-Identifier: MIT
 * Quick View (FM-32): which file types the viewer can preview. Shared by the
 * Files and desktop context menus and by /Programs/quickview, so that the
 * "Quick View" entry appears exactly for the types the viewer opens. The
 * decision is by extension, case-insensitive; the viewer itself checks the
 * content (an image that does not decode, an executable without an MZ header)
 * and says so in its window. Design: docs/design/quick-view.md. */
#ifndef CIUKI_DESKTOP_QUICKVIEW_H
#define CIUKI_DESKTOP_QUICKVIEW_H
#include <string.h>
enum desk_qv_kind { DESK_QV_NONE, DESK_QV_TEXT, DESK_QV_IMAGE, DESK_QV_EXE };
static inline int desk_qv_extension(const char *list, const char *path)
{
    const char *slash = strrchr(path, '/'), *dot = strrchr(path, '.');
    if (!dot || (slash && dot < slash) || dot == path || (slash && dot == slash + 1) || !dot[1]) return 0;
    dot++;
    for (const char *token = list; *token;) {
        const char *end = strchr(token, '|'); size_t n = end ? (size_t)(end - token) : strlen(token), k = 0;
        if (strlen(dot) == n) {
            for (; k < n; k++) {
                unsigned c = (unsigned char)dot[k]; if (c >= 'A' && c <= 'Z') c += 32;
                if (c != (unsigned char)token[k]) break;
            }
            if (k == n) return 1;
        }
        if (!end) break;
        token = end + 1;
    }
    return 0;
}
static inline enum desk_qv_kind desk_quickview_kind(const char *path)
{
    if (!path || !*path) return DESK_QV_NONE;
    if (desk_qv_extension("bmp|png|jpg|jpeg|jpe|gif", path)) return DESK_QV_IMAGE;
    if (desk_qv_extension("exe|dll|com|scr|ocx|drv|cpl|ax", path)) return DESK_QV_EXE;
    if (desk_qv_extension("txt|ini|bat|cmd|log|inf|nfo|diz|csv|tsv|reg|lst|cfg|conf|md|"
                          "c|h|cc|cpp|cxx|hpp|hxx|asm|inc|s|py|js|json|xml|htm|html|css|sh|lua|rc|def|mk|sql|"
                          "java|cs|rs|go|pl|rb|pas|bas|vbs|yml|yaml|toml|tex|diff|patch", path)) return DESK_QV_TEXT;
    return DESK_QV_NONE;
}
#endif
