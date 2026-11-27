/* SPDX-License-Identifier: MIT
 * Private decoded cursor ownership. Allocated once on installation. */
#ifndef DESK_POINTER_IMAGE_H
#define DESK_POINTER_IMAGE_H
#include "../libdeskui/cursorx.h"
#include <stdio.h>
#include <stdlib.h>
struct desk_pointer_image {
    struct cursorx animation;
    unsigned size, hot_x[CURSORX_FRAMES], hot_y[CURSORX_FRAMES];
    int invert; /* supplied inverted schemes: opaque white XORs the scene */
    uint32_t pixels[];
};
static inline struct desk_pointer_image *desk_pointer_decode(const void *data, unsigned bytes, unsigned size)
{
    if (!data || !bytes || bytes>CURSORX_FILE_MAX || size>CURSORX_EDGE) return NULL;
    struct iconx *x=malloc(sizeof(*x));
    if (!x) return NULL;
    struct iconx_memory memory={data,bytes};
    iconx_init(x,iconx_memory_read,&memory,bytes);
    struct cursorx animation;
    struct desk_pointer_image *p=NULL;
    if (!cursorx_parse(x,&animation)) {
        if (!size && bytes>=22 && animation.offset[0]<=bytes-22) {
            const unsigned char *dir=(const unsigned char *)data+animation.offset[0];
            size=dir[6] ? dir[6] : 256;
        }
        if (!size || size>CURSORX_EDGE) { free(x); return NULL; }
        p=calloc(1,sizeof(*p)+(size_t)animation.frames*size*size*4);
        if (p) {
            p->size=size; p->animation=animation;
            for (unsigned f=0;f<animation.frames;f++) {
                /* Each frame has the decoder's bounded read allowance. */
                x->budget=ICONX_READ_BUDGET;
                if (cursorx_decode(x,&animation,f,size,p->pixels+(size_t)f*size*size,&p->hot_x[f],&p->hot_y[f])) {
                    free(p); p=NULL; break;
                }
            }
        }
    }
    free(x); return p;
}
static inline struct desk_pointer_image *desk_pointer_read(const char *path)
{
    FILE *f=fopen(path,"rb");
    if (!f) return NULL;
    struct desk_pointer_image *p=NULL;
    if (!fseek(f,0,SEEK_END)) {
        long n=ftell(f);
        if (n>0 && n<=(long)CURSORX_FILE_MAX && !fseek(f,0,SEEK_SET)) {
            unsigned char *data=malloc((size_t)n);
            if (data && fread(data,1,(size_t)n,f)==(size_t)n) {
                p=desk_pointer_decode(data,(unsigned)n,0);
            }
            free(data);
        }
    }
    if (fclose(f)) { free(p); p=NULL; }
    return p;
}
#endif
