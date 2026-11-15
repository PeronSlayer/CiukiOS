/* SPDX-License-Identifier: MIT -- OpenType OS/2 code-page bits to native scripts. */
#ifndef CIUKI_DU_FONT_SCRIPTS_H
#define CIUKI_DU_FONT_SCRIPTS_H
#include <ciuki/font.h>
static inline uint32_t du_face_scripts(struct ciuki_font_face *face)
{
    static const uint8_t bits[]={0,1,3,2,5,6,4,7,8,16,17,19,18,20,21,30,31};
    uint32_t codepages[2],mask=0;
    if (ciuki_font_codepages(face,codepages)) return 0;
    for (unsigned i=0;i<sizeof(bits);i++) if (codepages[0]&(1u<<bits[i])) mask|=1u<<i;
    return mask;
}
#endif
