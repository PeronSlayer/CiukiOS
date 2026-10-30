/* Exact vertical area filter for the 480 -> 452 DOS window viewport.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_FIT_H
#define CIUKI_DOSBOX_FIT_H
#include <stdint.h>

struct db_fit_row {
    uint16_t source;
    uint8_t first, second;       /* third weight = 120 - first - second */
};

static inline const struct db_fit_row *db_fit_rows(void)
{
    static struct db_fit_row rows[452];
    static int ready;
    if (!ready) {
        for (unsigned y=0;y<452;y++) {
            unsigned start=y*120u, first=113u-start%113u;
            unsigned second=120u-first;
            rows[y]=(struct db_fit_row){(uint16_t)(start/113u),(uint8_t)first,
                                       (uint8_t)(second>113u ? 113u : second)};
        }
        ready=1;
    }
    return rows;
}

static inline uint32_t db_fit_pixel(uint32_t a, uint32_t b, uint32_t c,
                                    unsigned first, unsigned second)
{
    unsigned third=120u-first-second;
    /* Solid backgrounds dominate text screens. No channel arithmetic there. */
    if (a==b && (!third || b==c)) return a;
    unsigned r=(((a>>16)&255u)*first+((b>>16)&255u)*second+((c>>16)&255u)*third+60u)/120u;
    unsigned g=(((a>>8)&255u)*first+((b>>8)&255u)*second+((c>>8)&255u)*third+60u)/120u;
    unsigned blue=((a&255u)*first+(b&255u)*second+(c&255u)*third+60u)/120u;
    return (r<<16)|(g<<8)|blue;
}

/* scroll_x is already clamped to 0..639 by db_source_x. */
static inline void db_fit_scanline(uint32_t *dest, const uint32_t *src,
                                    const struct db_fit_row *row, unsigned scroll_x)
{
    unsigned first=row->first, second=row->second, third=120u-first-second;
    const uint32_t *next=src+640, *last=third ? next+640 : next;
    unsigned count=640u-scroll_x;
    if (!third) {
        /* The common two-row footprint needs only two colours. Express
         * the complementary weight here so the compiler removes the
         * third channel products before entering the pixel loop. */
        for (unsigned x=0;x<count;x++) {
            unsigned sx=x+scroll_x;
            dest[x]=db_fit_pixel(src[sx],next[sx],next[sx],first,120u-first);
        }
    } else {
        for (unsigned x=0;x<count;x++) {
            unsigned sx=x+scroll_x;
            dest[x]=db_fit_pixel(src[sx],next[sx],last[sx],first,second);
        }
    }
    for (unsigned x=count;x<640;x++) dest[x]=dest[count-1];
}
#endif
