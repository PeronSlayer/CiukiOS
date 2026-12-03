/* Private host boundary: actual family models own their registers and VRAM.
 * No kernel or SDK ABI. SPDX-License-Identifier: GPL-2.0-only */
#ifndef FSLIFE_MODEL_H
#define FSLIFE_MODEL_H
#include <stdint.h>
#include <stddef.h>
struct fslife_model {
    const char *family;
    unsigned width, height, pitch, bpp;
    uint8_t *pixels;
    int (*mode)(int game);
    int (*fill)(unsigned x,unsigned y,unsigned w,unsigned h,uint32_t colour);
    void (*close)(void);
};
typedef struct fslife_model *(*fslife_open_fn)(const char *);
#endif
