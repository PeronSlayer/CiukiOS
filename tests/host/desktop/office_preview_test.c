/* SPDX-License-Identifier: MIT -- independently encoded CFB/PropertySet fixture. */
#include "../../../apps/files/office_preview.h"
#include "metafile_fixture.h"
#include <stdlib.h>
#include <stdio.h>
#include "fake_vfs.h"
#include "../../../apps/files/app.h"
#include "files_wait.h"
static unsigned char document[5632],*property;
static void entry(unsigned char *p,const char *name,unsigned type,unsigned start,unsigned size)
{
    unsigned n=(unsigned)strlen(name);
    for (unsigned i=0;i<n;i++) mf16(p+2*i,(unsigned char)name[i]);
    mf16(p+64,2*(n+1)); p[66]=(unsigned char)type; p[67]=1;
    mf32(p+68,UINT32_MAX); mf32(p+72,UINT32_MAX); mf32(p+76,UINT32_MAX);
    mf32(p+116,start); mf32(p+120,size);
}
static void fixture(unsigned format,const void *data,unsigned size)
{
    assert(size<3900); memset(document,0,sizeof(document));
    static const unsigned char magic[]={0xd0,0xcf,0x11,0xe0,0xa1,0xb1,0x1a,0xe1};
    memcpy(document,magic,8); mf16(document+26,3); mf16(document+28,0xfffe);
    mf16(document+30,9); mf16(document+32,6); mf32(document+44,1); mf32(document+48,1);
    mf32(document+56,4096); mf32(document+60,0xfffffffe); mf32(document+68,0xfffffffe);
    for (unsigned i=0;i<109;i++) mf32(document+76+4*i,UINT32_MAX);
    mf32(document+76,0);
    unsigned char *fat=document+512;
    for (unsigned i=0;i<128;i++) mf32(fat+4*i,UINT32_MAX);
    mf32(fat,0xfffffffd); mf32(fat+4,0xfffffffe);
    for (unsigned i=2;i<10;i++) mf32(fat+4*i,i==9?0xfffffffe:i+1);
    entry(document+1024,"Root Entry",5,0xfffffffe,0); mf32(document+1024+76,1);
    entry(document+1152,"\005SummaryInformation",2,2,4096);
    unsigned char *stream=document+1536;
    mf16(stream,0xfffe); mf32(stream+24,1);
    static const unsigned char guid[]={0xe0,0x85,0x9f,0xf2,0xf9,0x4f,0x68,0x10,0xab,0x91,8,0,0x2b,0x27,0xb3,0xd9};
    memcpy(stream+28,guid,16); mf32(stream+44,48);
    unsigned char *set=stream+48;
    mf32(set,32+size); mf32(set+4,1); mf32(set+8,17); mf32(set+12,16);
    property=set+16;
    mf32(property,0x47); mf32(property+4,8+size); mf32(property+8,UINT32_MAX);
    mf32(property+12,format); memcpy(property+16,data,size);
}
static unsigned raster_calls;
static uint32_t *raster(const unsigned char *p,size_t n)
{
    assert(n==4 && !memcmp(p,"JPEG",4)); raster_calls++;
    uint32_t *out=malloc(64*64*4); assert(out);
    for (unsigned i=0;i<64*64;i++) out[i]=0xff123456;
    return out;
}
static void worker_test(void)
{
    fake_image_tree();
    const char *names[]={"/Documents/Preview.doc","/Documents/Preview.xls","/Documents/Preview.ppt"};
    for (unsigned i=0;i<3;i++) {
        int node=fake_file(names[i],0,0); assert(node>=0 && sizeof(document)<=FAKE_DATA);
        memcpy(fake_nodes[node].data,document,sizeof(document)); fake_nodes[node].meta.size=sizeof(document);
    }
    struct files_app *app=calloc(1,sizeof(*app)); struct du_ui *ui=calloc(1,sizeof(*ui));
    uint32_t *pixels=calloc(760*520,4); assert(app && ui && pixels);
    du_init(ui,pixels,760,520); assert(!files_setup(app,ui,&fake_vfs,"/Documents"));
    assert(!files_navigate(app,"/Documents"));
    files_event(ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=373},app);
    struct du_widget *list=du_get(ui,107); assert(list && list->view==DU_THUMBS);
    unsigned ready=0;
    for (unsigned turn=0;turn<5000 && ready!=3;turn++) {
        files_event(ui,&(struct du_event){.type=DU_EV_TICK,.id=3},app); ready=0;
        for (unsigned i=0;list->previews && i<list->count;i++) if (list->previews[i]) {
            ready++; assert(list->previews[i][20*64+12]==0xffff0000);
        }
        if (ready!=3) { struct timespec pause={0,1000000}; nanosleep(&pause,NULL); }
    }
    assert(ready==3); files_destroy(app); free(app); free(ui); free(pixels);
    puts("PASS S32 worker: DOC/XLS/PPT preview publication through the production asynchronous Files cache");
}
int main(void)
{
    struct mf_fixture wmf=mf_wmf(),emf=mf_emf(); unsigned char packed[4200];
    unsigned n=mf_clip_wmf(packed,&wmf,8,846,635);
    fixture(3,packed,n);
    uint32_t *out=files_office_thumbnail(document,sizeof(document),raster); assert(out);
    assert(!out[0] && out[8*64]==0xffffffff && out[20*64+12]==0xffff0000); free(out);
    unsigned char legacy[4200]={0};mf16(legacy,8);mf16(legacy+2,846);mf16(legacy+4,635);
    memcpy(legacy+8,wmf.b,wmf.n);fixture(3,legacy,wmf.n+8);
    out=files_office_thumbnail(document,sizeof(document),raster);assert(out && out[20*64+12]==0xffff0000);free(out);
    memset(legacy,0,16);mf32(legacy,8);mf32(legacy+4,846);mf32(legacy+8,635);
    memcpy(legacy+16,wmf.b,wmf.n);fixture(3,legacy,wmf.n+16);
    out=files_office_thumbnail(document,sizeof(document),raster);assert(out);free(out);
    mf_dib(legacy);fixture(8,legacy,56);out=files_office_thumbnail(document,sizeof(document),raster);
    assert(out && out[16*64+16]==0xffff0000 && out[16*64+48]==0xff00ff00);free(out);
    fixture(14,emf.b,emf.n); out=files_office_thumbnail(document,sizeof(document),raster); assert(out); free(out);
    fixture(0x333,"JPEG",4); out=files_office_thumbnail(document,sizeof(document),raster);
    assert(out && out[100]==0xff123456 && raster_calls==1); free(out);
    mf32(property+8,0xfffffffe); assert(!files_office_thumbnail(document,sizeof(document),raster));
    mf32(property+8,UINT32_MAX); mf32(property+4,UINT32_MAX); assert(!files_office_thumbnail(document,sizeof(document),raster));
    fixture(3,packed,n); mf32(document+1536+48+12,8); assert(!files_office_thumbnail(document,sizeof(document),raster));
    fixture(3,packed,n); mf32(document+1536+48+8,18); assert(!files_office_thumbnail(document,sizeof(document),raster));
    assert(!files_office_thumbnail(document,1600,raster));
    assert(!files_office_thumbnail(NULL,0,raster));
    mf16(legacy,8);mf16(legacy+2,846);mf16(legacy+4,635);mf16(legacy+6,0);
    memcpy(legacy+8,wmf.b,wmf.n);fixture(3,legacy,wmf.n+8); worker_test();
    puts("PASS S32: Office SummaryInformation WMF/EMF/JPEG thumbnails; bounds, bad property offsets, missing metadata and Macintosh refusal");
    return 0;
}
