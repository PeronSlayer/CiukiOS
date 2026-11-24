/* Private, content-free toolkit observations. SPDX-License-Identifier: MIT */
#ifndef CIUKI_AREATEST_WIDGETS_H
#define CIUKI_AREATEST_WIDGETS_H
#include <stdint.h>
#include <stddef.h>
#define AT_WIDGET_MAGIC 0x32575441u
#define AT_WIDGET_MAX 256u
struct at_widget_box {int32_t id,x,y,w,h;uint32_t dialog,disabled;};
struct at_widget_record {
    uint32_t magic,pid,dpi,count,tip,help,born_lo,born_hi;
    struct at_widget_box box[AT_WIDGET_MAX];
    uint32_t checksum;
};
static inline uint32_t at_widget_checksum(const struct at_widget_record *p) {
    const unsigned char *b=(const unsigned char *)p;uint32_t h=2166136261u;
    for(size_t i=0;i<offsetof(struct at_widget_record,checksum);i++)h=(h^b[i])*16777619u;
    return h;
}
#endif
