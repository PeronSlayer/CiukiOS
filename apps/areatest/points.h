/* fx-cxrtstnw: private Files geometry observation. SPDX-License-Identifier: MIT */
#ifndef CIUKI_AREATEST_POINTS_H
#define CIUKI_AREATEST_POINTS_H
#include <stdint.h>
#include <stddef.h>
#define AT_POINT_MAGIC 0x33505441u
struct at_point_record {
    uint32_t magic,pid,serial,dpi,born_lo,born_hi;
    int32_t x,y;
    char folder[260],name[256];
    int32_t list_x,list_y,list_w,list_h,last_bottom;
    uint32_t total,selected,ready;
    int32_t scroll_x,scroll_y,highlight;
    uint32_t checksum;
};
static inline uint32_t at_point_checksum(const struct at_point_record *p) {
    const unsigned char *b=(const unsigned char *)p;uint32_t h=2166136261u;
    for(size_t i=0;i<offsetof(struct at_point_record,checksum);i++)h=(h^b[i])*16777619u;
    return h;
}
#endif
