/* SPDX-License-Identifier: MIT
 * Keyboard layouts (keymap.h). Tables follow the engravings of the US 101/104
 * and Italian 102/105 PC keyboards (Microsoft "Italian" KBDIT layout: ò@, à#,
 * è[, +], AltGr+E €). */
#include "keymap.h"
#include <string.h>

#include "input_text.h"

int ciuki_keymap_layout(const char *name)
{
    if (!name) return 0;
    for (unsigned i=0;i<CIUKI_LAYOUT_COUNT;i++) {
        const char *a=name, *b=ciuki_keymap_info(i)->code;
        while (*a && *b && (*a==*b || (*a>='A' && *a<='Z' && *a+32==*b))) {a++;b++;}
        if (!*a && !*b) return (int)i;
    }
    return !strcmp(name,"it_IT") ? 1 : 0;
}

const struct ciuki_layout_info *ciuki_keymap_info(unsigned layout)
{
#define INFO(id, code, name, language, klid, hkl) {code,name,language,klid,hkl},
    static const struct ciuki_layout_info info[]={CIUKI_LAYOUTS(INFO)};
#undef INFO
    return layout<CIUKI_LAYOUT_COUNT ? &info[layout] : NULL;
}
int ciuki_keymap_hkl(unsigned hkl)
{
    for (unsigned i=0;i<CIUKI_LAYOUT_COUNT;i++) {
        const struct ciuki_layout_info *info=ciuki_keymap_info(i);
        if (info->hkl==hkl || ((hkl>>16)==0 && (info->hkl&65535)==hkl)) return (int)i;
    }
    return -1;
}

unsigned ciuki_keymap_char(int layout, unsigned code, unsigned mods)
{ return ciuki_input_char(layout,code,mods); }

size_t ciuki_utf8_encode(unsigned cp, char out[5])
{
    if (cp < 0x80) { out[0] = (char)cp; out[1] = 0; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xc0 | cp >> 6); out[1] = (char)(0x80 | (cp & 63)); out[2] = 0; return 2; }
    if (cp >= 0xd800 && cp <= 0xdfff) { out[0] = 0; return 0; }
    if (cp < 0x10000) {
        out[0] = (char)(0xe0 | cp >> 12); out[1] = (char)(0x80 | ((cp >> 6) & 63)); out[2] = (char)(0x80 | (cp & 63)); out[3] = 0;
        return 3;
    }
    if (cp > 0x10ffff) { out[0] = 0; return 0; }
    out[0] = (char)(0xf0 | cp >> 18); out[1] = (char)(0x80 | ((cp >> 12) & 63));
    out[2] = (char)(0x80 | ((cp >> 6) & 63)); out[3] = (char)(0x80 | (cp & 63)); out[4] = 0;
    return 4;
}
