/* Host scanout boundary only; production USER/desktop choose when to submit.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fullscreen_model.h"
#include "fullscreen_model_client.h"
#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void *library;
static struct fslife_model *model;
static unsigned sets,frames;
static uint32_t palette[256];
static uint8_t *indexed;
static unsigned indexed_w,indexed_h;
static struct fslife_model *get(void)
{
    const char *path=getenv("CIUKI_FSLIFE_MODEL"),*family=getenv("CIUKI_FSLIFE_FAMILY");
    if(!path)return NULL;
    if(model)return model;
    assert(family);
    library=dlopen(path,RTLD_NOW|RTLD_LOCAL|RTLD_NODELETE); /* driver statics stay reachable, as in the kernel */
    if(!library){fprintf(stderr,"%s\n",dlerror());abort();}
    fslife_open_fn open=(fslife_open_fn)dlsym(library,"fslife_backend_open");assert(open);
    model=open(family);assert(model && !strcmp(model->family,family));return model;
}
void fslife_client_mode(int game)
{
    struct fslife_model *m=get();if(!m)return;
    assert(!m->mode(game));sets++;
    free(indexed);indexed=NULL;indexed_w=indexed_h=0;
    for(unsigned y=0;y<m->height;y++)memset(m->pixels+y*m->pitch,0,m->width*(m->bpp/8));
}
static uint32_t convert(const uint8_t *p,unsigned sb,unsigned db)
{
    uint32_t rgb=0;memcpy(&rgb,p,sb/8);
    if(sb==16 && db==32)rgb=((rgb>>11&31)*255/31<<16)|((rgb>>5&63)*255/63<<8)|((rgb&31)*255/31);
    else if(sb==32 && db==16)rgb=((rgb>>19&31)<<11)|((rgb>>10&63)<<5)|(rgb>>3&31);
    else if(sb==8 && db!=8) {
        rgb=palette[rgb];
        if(db==16)rgb=((rgb>>19&31)<<11)|((rgb>>10&63)<<5)|(rgb>>3&31);
    }
    return db==32?rgb&0xffffffu:rgb; /* XRGB's reserved byte is not colour. */
}
void fslife_client_palette(const void *src,unsigned first,unsigned count)
{
    if(!get())return;
    assert(src && first<=256 && count<=256-first);
    for(unsigned i=0;i<count;i++) {
        const uint8_t *p=(const uint8_t *)src+i*4;
        palette[first+i]=(uint32_t)p[2]<<16|(uint32_t)p[1]<<8|p[0];
    }
    if(indexed)fslife_client_frame(indexed,indexed_w,indexed_h,indexed_w,8);
}
void fslife_client_frame(const void *src,unsigned w,unsigned h,unsigned pitch,unsigned bpp)
{
    struct fslife_model *m=get();if(!m)return;
    assert(src && w && h && (bpp==8 || bpp==16 || bpp==32));
    if(bpp==8) {
        if(w!=indexed_w || h!=indexed_h) {
            free(indexed);indexed=malloc((size_t)w*h);assert(indexed);
            indexed_w=w;indexed_h=h;
        }
        for(unsigned y=0;y<h;y++)memmove(indexed+y*w,(const uint8_t *)src+y*pitch,w);
    } else {free(indexed);indexed=NULL;indexed_w=indexed_h=0;}
    /* A uniform installer page must be produced entirely by the real
     * driver's rectangle callback. For a composed frame that callback owns
     * the complete background; mapped uploads supply the painted details.
     * Check both against the source, without overwriting background pixels
     * on the CPU and concealing a broken driver fill. */
    uint32_t first=convert(src,bpp,m->bpp);
    assert(!m->fill(0,0,m->width,m->height,first));
    /* The fixture models have different geometries. Nearest sampling keeps
     * the complete logical frame, including a small popup, on their VRAM. */
    for(unsigned y=0;y<m->height;y++)for(unsigned x=0;x<m->width;x++) {
        const uint8_t *p=(const uint8_t *)src+(uint64_t)y*h/m->height*pitch+(uint64_t)x*w/m->width*(bpp/8);
        uint32_t value=convert(p,bpp,m->bpp);
        if(value!=first)memcpy(m->pixels+y*m->pitch+x*(m->bpp/8),&value,m->bpp/8);
    }
    for(unsigned y=0;y<m->height;y++)for(unsigned x=0;x<m->width;x++) {
        const uint8_t *p=(const uint8_t *)src+(uint64_t)y*h/m->height*pitch+(uint64_t)x*w/m->width*(bpp/8);
        uint32_t want=convert(p,bpp,m->bpp),have=0;
        memcpy(&have,m->pixels+y*m->pitch+x*(m->bpp/8),m->bpp/8);
        if(m->bpp==32)have&=0xffffffu;
        assert(want==have);
    }
    frames++;
}
void fslife_client_finish(void)
{
    if(!get())return;
    assert(sets && frames);
    printf("PASS fx-fslife actual client family=%s: mode_callbacks=%u driver_frames=%u pixel_oracle=all\n",model->family,sets,frames);
    free(indexed);indexed=NULL;indexed_w=indexed_h=0;
    model->close();model=NULL;assert(!dlclose(library));library=NULL;
}
