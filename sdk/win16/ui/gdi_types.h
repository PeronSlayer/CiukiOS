/* Private native GDI records; handles are DWORD even in the host model.
 * Kept separate from wingdi/user32's incompatible HANDLE typedefs.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_W16UI_GDI_TYPES_H
#define CIUKI_W16UI_GDI_TYPES_H
#include "internal.h"
struct ui_logfont {
    int32_t height,width,escapement,orientation,weight;
    uint8_t italic,underline,strikeout,charset,out_precision,clip_precision,quality,pitch;
    char face[32];
};
struct ui_textmetric {
    int32_t height,ascent,descent,internal_leading,external_leading,average_width,maximum_width,weight;
    int32_t overhang,aspect_x,aspect_y;
    uint8_t first_char,last_char,default_char,break_char,italic,underline,strikeout,pitch,charset;
};
struct ui_bitmap {
    int32_t type,width,height,stride;
    uint16_t planes,bits_per_pixel;
    void *bits;
};
void w16ui_font32(const struct w16_logfont *,struct ui_logfont *);
void w16ui_font16(const struct ui_logfont *,struct w16_logfont *);
void w16ui_metric16(const struct ui_textmetric *,struct w16_textmetric *);
#endif
