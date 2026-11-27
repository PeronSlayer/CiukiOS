/* SPDX-License-Identifier: MIT
 * Production RGB editing, fault injection and bounded heap accounting.
 * Include the private editor to exercise selections without synthetic UI paths. */
#define CIUKI_SYSTEM_CLIPBOARD 1
#include "../../../apps/paint/paint.c"
#include "../../../third_party/stb/stb_image.h"
#include "../../../third_party/stb/stb_image_write.h"
#include <assert.h>

void *__real_malloc(size_t);
void *__real_calloc(size_t,size_t);
void *__real_realloc(void *,size_t);
void __real_free(void *);
static struct { void *p; size_t n; } allocations[16384];
static size_t live, peak;
static long fail_after=-1;
static int allocation_fails(void)
{
    if (fail_after<0) return 0;
    if (fail_after--) return 0;
    fail_after=-1; return 1;
}
static void account(void *p,size_t n)
{
    if (!p) return;
    for (unsigned i=0;i<sizeof(allocations)/sizeof(*allocations);i++) if (!allocations[i].p) {
        allocations[i].p=p; allocations[i].n=n; live+=n; if (live>peak) peak=live; return;
    }
    assert(!"allocation ledger full");
}
static size_t unaccount(void *p)
{
    if (!p) return 0;
    for (unsigned i=0;i<sizeof(allocations)/sizeof(*allocations);i++) if (allocations[i].p==p) {
        size_t n=allocations[i].n; live-=n; allocations[i].p=NULL; return n;
    }
    assert(!"untracked allocation"); return 0;
}
void *__wrap_malloc(size_t n)
{ if (allocation_fails()) return NULL; void *p=__real_malloc(n); account(p,n); return p; }
void *__wrap_calloc(size_t n,size_t s)
{ if (allocation_fails()) return NULL; void *p=__real_calloc(n,s); account(p,n*s); return p; }
void *__wrap_realloc(void *p,size_t n)
{
    if (allocation_fails()) return NULL;
    size_t before=unaccount(p); void *next=__real_realloc(p,n);
    if (!next && n) account(p,before); else account(next,n);
    return next;
}
void __wrap_free(void *p) { unaccount(p); __real_free(p); }
static struct du_ui host_ui;
static uint32_t surface[PAINT_W*PAINT_H];
static struct clip_store store;
static int transport(void *ctx,struct desk_clip_wire *w,const void *data,struct desk_clip_wire *r,void **out)
{ return clip_request(ctx,1,w,data,r,out); }
static uint32_t sample(int x,int y)
{
    /* 16,777,216 possible values, including low bits and pure blue 255. */
    unsigned i=(unsigned)y*2048+(unsigned)x;
    return (i*0x052731u+255u)&0xffffffu;
}
static void le32(uint8_t *p,unsigned n)
{ for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(n>>(8*i)); }
static void fixture(const char *path,int w,int h)
{
    FILE *f=fopen(path,"wb"); assert(f);
    uint8_t head[54]={0},row[PAINT_MAX_AXIS*3+4]; unsigned stride=((unsigned)w*3+3)&~3u;
    head[0]='B'; head[1]='M'; le32(head+2,54+stride*(unsigned)h); le32(head+10,54);
    le32(head+14,40); le32(head+18,(unsigned)w); le32(head+22,(unsigned)h); head[26]=1; head[28]=24;
    assert(fwrite(head,1,54,f)==54);
    for (int y=h-1;y>=0;y--) {
        memset(row,0,stride);
        for (int x=0;x<w;x++) { uint32_t c=sample(x,y); row[x*3]=(uint8_t)c; row[x*3+1]=(uint8_t)(c>>8); row[x*3+2]=(uint8_t)(c>>16); }
        assert(fwrite(row,1,stride,f)==stride);
    }
    assert(!fclose(f));
}
static void expect_canvas(int w,int h)
{
    assert(cv.w==w && cv.h==h);
    for (int y=0;y<h;y++) for (int x=0;x<w;x++) assert(pixel(x,y)==sample(x,y));
}
static void verify_file(const char *path,int w,int h)
{
    FILE *f=fopen(path,"rb"); assert(f && !fseek(f,0,SEEK_END)); long bytes=ftell(f); rewind(f);
    uint8_t *data=malloc((size_t)bytes); assert(data && fread(data,1,(size_t)bytes,f)==(size_t)bytes && !fclose(f));
    int width,height,channels; uint8_t *rgb=stbi_load_from_memory(data,(int)bytes,&width,&height,&channels,3); free(data);
    assert(rgb && width==w && height==h);
    for (int y=0;y<h;y++) for (int x=0;x<w;x++) {
        size_t at=((size_t)y*w+x)*3; uint32_t c=(uint32_t)rgb[at]<<16 | (uint32_t)rgb[at+1]<<8 | rgb[at+2];
        assert(c==sample(x,y));
    }
    stbi_image_free(rgb);
}
static void png_write(void *arg,void *data,int bytes)
{ assert(fwrite(data,1,(size_t)bytes,arg)==(size_t)bytes); }
static void round_trips(const char *folder)
{
    char bmp[1200],png[1200],out[1200];
    snprintf(bmp,sizeof(bmp),"%s/source.bmp",folder); fixture(bmp,67,53);
    snprintf(png,sizeof(png),"%s/source.png",folder);
    uint8_t rgb[67*53*3];
    for (int y=0;y<53;y++) for (int x=0;x<67;x++) { unsigned c=sample(x,y),at=(unsigned)(y*67+x)*3; rgb[at]=c>>16; rgb[at+1]=c>>8; rgb[at+2]=c; }
    FILE *f=fopen(png,"wb"); assert(f && stbi_write_png_to_func(png_write,f,67,53,3,rgb,67*3) && !fclose(f));
    for (unsigned source=0;source<2;source++) {
        assert(!paint_open(source ? png : bmp)); expect_canvas(67,53);
        /* Save itself defaults to BMP24 on opening an RGB BMP. */
        if (!source) { assert(save_format==PAINT_BMP24); paint_command(M_SAVE); verify_file(bmp,67,53); }
        for (int format=PAINT_BMP24;format<=PAINT_PNG;format++) {
            snprintf(out,sizeof(out),"%s/out-%u-%d",folder,source,format);
            assert(!paint_save(out,(enum paint_format)format)); verify_file(out,67,53); expect_canvas(67,53); remove(out);
        }
    }
    /* Only indexed exports lose colors, and never alter the live canvas. */
    for (int format=PAINT_BMP8;format<=PAINT_GIF;format+=PAINT_GIF-PAINT_BMP8) {
        snprintf(out,sizeof(out),"%s/indexed-%d",folder,format);
        assert(!paint_save(out,(enum paint_format)format)); expect_canvas(67,53);
        struct paint_image im={0}; assert(!paint_read_image(out,&im) && im.w==67 && im.h==53);
        int changed=0; for (int y=0;y<53;y++) for (int x=0;x<67;x++) changed|=im.pixels[y*67+x]!=sample(x,y);
        assert(changed); img_free(&im); remove(out);
    }
    puts("paint RGB: PASS >256 colors, full eight-bit BMP24/PNG input and no-op save, explicit indexed exports");
}
static void indexed_boundaries(const char *folder)
{
    static const unsigned counts[]={1,2,255,256,257};
    char path[1200];
    for (unsigned k=0;k<sizeof(counts)/sizeof(*counts);k++) {
        uint32_t data[257*7]; unsigned count=counts[k];
        for (unsigned i=0;i<257*7;i++) data[i]=(i%count)*0x000f13u;
        struct paint_image im={257,7,data};
        for (unsigned gif=0;gif<2;gif++) {
            snprintf(path,sizeof(path),"%s/boundary-%u-%u",folder,count,gif);
            assert(!paint_write_image(path,gif ? PAINT_GIF : PAINT_BMP8,&im));
            struct paint_image back={0}; assert(!paint_read_image(path,&back) && back.w==257 && back.h==7);
            for (unsigned i=0;i<257*7;i++) {
                assert(data[i]==(i%count)*0x000f13u);
                if (count<=256) assert(back.pixels[i]==data[i]);
            }
            img_free(&back); remove(path);
        }
    }
    puts("paint RGB: PASS exact indexed BMP/GIF exports at 1/2/255/256 colors and bounded quantization at 257");
}
static void editing(const char *folder)
{
    char path[1200]; snprintf(path,sizeof(path),"%s/source.bmp",folder); assert(!paint_open(path));
    for (int kind=1;kind<=6;kind++) {
        transform(kind);
        int w=kind==3 || kind==5 ? 53 : 67,h=kind==3 || kind==5 ? 67 : 53;
        assert(cv.w==w && cv.h==h);
        for (int y=0;y<h;y++) for (int x=0;x<w;x++) {
            uint32_t want=kind==1 ? sample(66-x,y) : kind==2 ? sample(x,52-y) : kind==3 ? sample(y,52-x) :
                          kind==4 ? sample(66-x,52-y) : kind==5 ? sample(66-y,x) : sample(x,y)^0xffffffu;
            assert(pixel(x,y)==want);
        }
        undo(0); expect_canvas(67,53); undo(1); undo(0); expect_canvas(67,53);
    }
    struct paint_image scaled={0}; assert(!paint_stretch_skew(&cv,&scaled,200,100,0,0,0x010305));
    for (int y=0;y<53;y++) for (int x=0;x<134;x++) assert(scaled.pixels[y*134+x]==sample(x/2,y)); img_free(&scaled);
    assert(resize_canvas(80,60));
    for (int y=0;y<60;y++) for (int x=0;x<80;x++) assert(pixel(x,y)==(x<67 && y<53 ? sample(x,y) : bg));
    undo(0); expect_canvas(67,53);
    /* Hundreds of independent drawing colors cannot exhaust a picture palette. */
    for (int i=0;i<300;i++) { define_colour(i&255,(i*3+1)&255,(i*7+3)&255); begin_op(0); plot(i%67,i/67,fg); commit_op(); }
    for (int i=0;i<300;i++) assert(pixel(i%67,i/67)==((unsigned)(i&255)<<16 | (unsigned)((i*3+1)&255)<<8 | (unsigned)((i*7+3)&255)));
    assert(!paint_open(path));
    /* A triangular mask excludes real blue 255 at (0,0) only when the mask says so. */
    sel_on=1; lasso_count=3; lassox[0]=lassoy[0]=0; lassox[1]=60; lassoy[1]=0; lassox[2]=0; lassoy[2]=50;
    selx=sely=0; selw=61; selh=51; lasso_finish(); assert(selection_mask.pixels);
    assert(lift(0)); assert(flt.pixels[0]==255 && flt.pixels[49*61+59]==MASKED_PIXEL);
    transform(6); assert(flt.pixels[0]==(255^0xffffffu) && flt.pixels[49*61+59]==MASKED_PIXEL);
    transform(3); assert(flt.w==51 && flt.h==61);
    assert(flt.pixels[59*51+1]==MASKED_PIXEL);
    candidate_stretch[0]=100; candidate_stretch[1]=100; candidate_stretch[2]=15; candidate_stretch[3]=0;
    stretch_skew_apply(); assert(floating && flt.pixels[0]==MASKED_PIXEL);
    undo(0); expect_canvas(67,53);
    /* Cut's masked area and complete undo, including excluded pixels. */
    sel_on=1; lasso_count=3; selx=sely=0; selw=61; selh=51; lasso_finish();
    assert(copy_selection()); clear_selection(); assert(pixel(0,0)==bg && pixel(59,49)==sample(59,49));
    undo(0); expect_canvas(67,53);
    sel_on=1; selx=sely=0; selw=67; selh=53; assert(copy_selection()); clear_selection();
    assert(pixel(0,0)==bg); undo(0); expect_canvas(67,53);
    paste(); assert(floating); expect_canvas(67,53); drop_selection(); undo(0); expect_canvas(67,53);
    /* Another application supplies arbitrary RGB through the unchanged CF_DIB codec. */
    uint32_t colors[67*53]; for (int y=0;y<53;y++) for (int x=0;x<67;x++) colors[y*67+x]=sample(x,y);
    void *dib; uint32_t bytes; assert(!clip_dib_encode(colors,67,67,53,&dib,&bytes));
    assert(!du_clip_open() && !du_clip_empty() && !du_clip_put(DESK_CF_DIB,dib,bytes) && !du_clip_close()); free(dib);
    paste(); expect_canvas(67,53); assert(!memcmp(flt.pixels,colors,sizeof(colors))); undo(0); expect_canvas(67,53);
    puts("paint RGB: PASS exact drawing, flip/rotate/invert/resize/stretch, mask sentinel, Cut/Undo and cross-client paste");
}
static void faults(const char *folder)
{
    char path[1200],out[1200]; snprintf(path,sizeof(path),"%s/source.bmp",folder); snprintf(out,sizeof(out),"%s/fail.bmp",folder);
    assert(!paint_open(path));
    unsigned failed_opens=0;
    for (long failure=0;failure<8;failure++) {
        fail_after=failure; int r=paint_open(path); fail_after=-1;
        if (r<0) failed_opens++;
        expect_canvas(67,53); /* Decoder format probes can recover from an optional allocation failure. */
    }
    assert(failed_opens>=3);
    fail_after=0; transform(3); fail_after=-1; expect_canvas(67,53); du_dialog_close(ui);
    fail_after=0; assert(!resize_canvas(100,100)); fail_after=-1; expect_canvas(67,53); du_dialog_close(ui);
    for (long failure=0;failure<2;failure++) {
        struct paint_image dst={0}; fail_after=failure;
        assert(paint_stretch_skew(&cv,&dst,200,100,0,0,bg)==-ENOMEM); fail_after=-1;
        assert(!dst.pixels); expect_canvas(67,53);
    }
    /* First row succeeds, next pool growth fails: all changed rows roll back. */
    drop_undo(); pool_free(); begin_op(0); plot(0,0,0x010305);
    fail_after=0; fill_rect(0,0,66,52,0x123457); fail_after=-1; commit_op(); expect_canvas(67,53);
    /* Preview operations obey the same rollback contract. */
    pool_free(); begin_op(1); plot(0,0,0x010305);
    fail_after=0; fill_rect(0,0,66,52,0x123457); fail_after=-1; commit_op(); expect_canvas(67,53);
    /* Paste failure leaves an existing preview and selection intact. */
    sel_on=1; selx=sely=0; selw=67; selh=53; assert(copy_selection()); assert(lift(1));
    uint32_t *before=flt.pixels;
    for (long failure=0;failure<3;failure++) {
        fail_after=failure; paste(); fail_after=-1;
        assert(floating && flt.pixels==before); expect_canvas(67,53); du_dialog_close(ui);
    }
    undo(0); expect_canvas(67,53);
    FILE *f=fopen(out,"wb"); assert(f && fwrite("KEEP",1,4,f)==4 && !fclose(f));
    for (int format=PAINT_BMP8;format<=PAINT_JPEG;format++) {
        fail_after=0; assert(paint_save(out,(enum paint_format)format)==-ENOMEM); fail_after=-1; expect_canvas(67,53);
        char keep[4]; f=fopen(out,"rb"); assert(f && fread(keep,1,4,f)==4 && !memcmp(keep,"KEEP",4) && !fclose(f));
    }
    DIR *dir=opendir(folder); assert(dir); struct dirent *entry;
    while ((entry=readdir(dir))) assert(!strstr(entry->d_name,".paint-"));
    closedir(dir); remove(out);
    puts("paint RGB: PASS failed open/transform/resize/stretch/paste/save and undo-pool growth retain pixels");
}
static void settings_migration(const char *folder)
{
    char path[1200]; snprintf(path,sizeof(path),"%s/settings",folder);
    assert(new_image(67,53));
    uint8_t legacy[LEGACY_SETTINGS_BYTES]={0}; memcpy(legacy,"CIUKPNT1",8); legacy[8]=73;
    for (unsigned i=0;i<LEGACY_COLORS*3;i++) legacy[9+i]=(uint8_t)(i%64);
    memset(legacy+9+79*3,0,3); memset(legacy+9+80*3,63,3);
    for (unsigned i=0;i<NSWATCH;i++) legacy[9+LEGACY_COLORS*3+i]=(uint8_t)(20+i);
    for (unsigned i=0;i<16*3;i++) legacy[9+LEGACY_COLORS*3+NSWATCH+i]=(uint8_t)(i*5+1);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(legacy,1,sizeof(legacy),f)==sizeof(legacy) && !fclose(f));
    assert(!paint_settings_load(path) && jpeg_quality==73);
    for (unsigned i=0;i<NSWATCH;i++) assert(swatch[i]==legacy_rgb(legacy+9+(20+i)*3));
    for (unsigned variant=0;variant<4;variant++) {
        uint8_t bad[LEGACY_SETTINGS_BYTES]; memcpy(bad,legacy,sizeof(bad));
        if (variant==0) bad[9]=64;
        if (variant==1) bad[9+LEGACY_COLORS*3]=LEGACY_COLORS;
        if (variant==2) bad[9+79*3]=1;
        if (variant==3) bad[9+80*3]=62;
        f=fopen(path,"wb"); assert(f && fwrite(bad,1,sizeof(bad),f)==sizeof(bad) && !fclose(f));
        uint32_t old=swatch[0]; assert(paint_settings_load(path)==-EINVAL && swatch[0]==old);
    }
    define_colour(1,3,255); assert(fg==0x0103ff && !settings_save());
    choose_swatches(); assert(!paint_settings_load(path) && swatch[0]==0x0103ff && jpeg_quality==73);
    remove(path); settings_path[0]=0;
    puts("paint RGB: PASS validated legacy settings migration and full eight-bit RGB swatch persistence");
}
static void maximum_memory(const char *folder)
{
    char path[1200],out[1200]; snprintf(path,sizeof(path),"%s/max.bmp",folder); fixture(path,2048,1200);
    peak=live; assert(!paint_open(path)); expect_canvas(2048,1200);
    printf("paint RGB heap: max open peak=%zu bytes\n",peak);
    peak=live; transform(3); assert(cv.w==1200 && cv.h==2048); undo(0); expect_canvas(2048,1200);
    printf("paint RGB heap: max rotation+undo peak=%zu bytes\n",peak);
    drop_undo(); pool_free(); peak=live;
    candidate_stretch[0]=candidate_stretch[1]=100; candidate_stretch[2]=candidate_stretch[3]=0; stretch_skew_apply(); expect_canvas(2048,1200);
    printf("paint RGB heap: max stretch peak=%zu bytes\n",peak);
    drop_undo(); pool_free(); peak=live;
    sel_on=1; selx=sely=0; selw=2048; selh=1200; assert(copy_selection()); paste(); expect_canvas(2048,1200);
    printf("paint RGB heap: max clipboard+paste peak=%zu bytes\n",peak);
    drop_selection(); peak=live;
    snprintf(out,sizeof(out),"%s/max.png",folder); assert(!paint_save(out,PAINT_PNG));
    printf("paint RGB heap: max PNG save peak=%zu bytes\n",peak); assert(peak<192u*1024*1024);
    verify_file(out,2048,1200); expect_canvas(2048,1200); remove(out); remove(path);
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    assert(argc==2); du_init(&host_ui,surface,PAINT_W,PAINT_H); assert(!paint_attach(&host_ui));
    clip_init(&store); du_clip_bind(transport,&store);
    round_trips(argv[1]); indexed_boundaries(argv[1]); editing(argv[1]); faults(argv[1]); settings_migration(argv[1]); maximum_memory(argv[1]);
    paint_detach(); du_clip_bind(NULL,NULL); clip_destroy(&store);
    assert(!live); puts("paint RGB: PASS allocation ledger empty");
    return 0;
}
