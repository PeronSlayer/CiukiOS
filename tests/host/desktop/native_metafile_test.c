/* SPDX-License-Identifier: MIT. Native playback independent pixel oracles. */
#include "../../../apps/libdeskui/metafile.h"
#include "metafile_fixture.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
/* Allocation accounting/failure injection supplements sanitizer checks and
 * proves the decoder releases temporary allocations on every failing path. */
static struct { void *p; size_t n; } allocations[64];
static unsigned alloc_calls,fail_at;
static size_t live,peak;
void *__real_malloc(size_t);
void *__real_calloc(size_t,size_t);
void __real_free(void *);
static void *record_allocation(void *p,size_t n)
{
    if (!p) return NULL;
    for (unsigned k=0;k<64;k++) if (!allocations[k].p) {
        allocations[k].p=p;allocations[k].n=n;live+=n;if (live>peak) peak=live;return p;
    }
    assert(0);return NULL;
}
void *__wrap_malloc(size_t n)
{ if (++alloc_calls==fail_at) return NULL;return record_allocation(__real_malloc(n),n); }
void *__wrap_calloc(size_t n,size_t size)
{ if (++alloc_calls==fail_at) return NULL;return record_allocation(__real_calloc(n,size),n*size); }
void __wrap_free(void *p)
{
    if (!p) return;
    for (unsigned k=0;k<64;k++) if (allocations[k].p==p) {
        live-=allocations[k].n;allocations[k].p=NULL;__real_free(p);return;
    }
    assert(0);
}
static void failure(unsigned format,const void *b,size_t n,int expected)
{
    uint32_t *px=(void *)1;unsigned w=9,h=9;
    assert(du_metafile_render(format,b,n,8,0,0,&px,&w,&h)==expected && !px && !w && !h);
}
static void raster_ops(void)
{
    const uint32_t pen=0xff0000,dest=0xffffff;
    const uint32_t expected[]={0,~(pen|dest),~pen&dest,~pen,pen&~dest,~dest,pen^dest,~(pen&dest),
                               pen&dest,~(pen^dest),dest,~pen|dest,pen,pen|~dest,pen|dest,0xffffff};
    for(unsigned mode=1;mode<=16;mode++) {
        struct mf_fixture f=mf_wmf();f.n=18;
        MF_W(&f,0x0103,8);MF_W(&f,0x020c,24,32);MF_W(&f,0x02fa,0,1,0,255,0);MF_W(&f,0x012d,0);
        MF_W(&f,0x0104,mode);MF_W(&f,0x0214,0,0);MF_W(&f,0x0213,0,31);
        mf_w(&f,0,NULL,0);mf32(f.b+6,f.n/2);
        uint32_t *px;unsigned w,h;assert(!du_metafile_render(0,f.b,f.n,8,0,0,&px,&w,&h));
        assert(w==32&&h==24&&px[0]==(expected[mode-1]&0xffffffu));free(px);
    }
    struct mf_fixture f=mf_wmf();f.n=18;
    MF_W(&f,0x0103,8);MF_W(&f,0x020c,24,32);MF_W(&f,0x02fa,1,1,0,255,0);MF_W(&f,0x012d,0);
    MF_W(&f,0x0102,1);MF_W(&f,0x0214,0,0);MF_W(&f,0x0213,0,31);
    mf_w(&f,0,NULL,0);mf32(f.b+6,f.n/2);
    uint32_t *px;unsigned w,h;assert(!du_metafile_render(0,f.b,f.n,8,0,0,&px,&w,&h));
    for(unsigned x=0;x<31;x++)assert(px[x]==(x%8<5?pen:dest));free(px);
    f=mf_wmf();f.n=18;MF_W(&f,0x0103,8);MF_W(&f,0x020c,24,32);
    MF_W(&f,0x02fa,1,1,0,255,0);MF_W(&f,0x012d,0);MF_W(&f,0x0418,20,28,4,4);
    mf_w(&f,0,NULL,0);mf32(f.b+6,f.n/2);failure(0,f.b,f.n,-ENOTSUP);
    f=mf_wmf();f.n=18;MF_W(&f,0x0103,8);MF_W(&f,0x020c,24,32);
    MF_W(&f,0x02fc,0,255,0,0);MF_W(&f,0x012d,0);MF_W(&f,0x012d,0x8008);
    MF_W(&f,0x061c,8,8,20,28,4,4);mf_w(&f,0,NULL,0);mf32(f.b+6,f.n/2);
    assert(!du_metafile_render(0,f.b,f.n,8,0,0,&px,&w,&h));
    assert(px[4*w+4]==dest&&px[4*w+16]==pen&&px[12*w+16]==pen&&px[20*w+16]==dest);free(px);
    f=mf_wmf();f.n=18;MF_W(&f,0x0103,8);MF_W(&f,0x020c,24,32);
    MF_W(&f,0x02fc,0,255,0,0);MF_W(&f,0x012d,0);
    MF_W(&f,0x061d,0x21,0xf0,4,8,3,2);mf_w(&f,0,NULL,0);mf32(f.b+6,f.n/2);
    assert(!du_metafile_render(0,f.b,f.n,8,0,0,&px,&w,&h));
    assert(px[3*w+2]==pen&&px[6*w+9]==pen&&px[7*w+9]==dest);free(px);
    f=mf_wmf();f.n=18;MF_W(&f,0x0103,8);MF_W(&f,0x020c,24,32);
    MF_W(&f,0x02fc,0,255,0,0);MF_W(&f,0x012d,0);MF_W(&f,0x0104,7);
    MF_W(&f,0x041b,20,28,4,4);mf_w(&f,0,NULL,0);mf32(f.b+6,f.n/2);
    assert(!du_metafile_render(0,f.b,f.n,8,0,0,&px,&w,&h));
    assert(px[4*w+4]==dest&&px[4*w+16]==dest&&px[12*w+4]==dest&&px[12*w+16]==0x00ffff);free(px);
    f=mf_wmf();f.n=18;MF_W(&f,0x0103,8);MF_W(&f,0x020c,24,32);
    MF_W(&f,0x02fa,0,1,0,255,0);MF_W(&f,0x012d,0);MF_W(&f,0x0104,7);
    MF_W(&f,0x0325,3,0,0,5,0,5,5);mf_w(&f,0,NULL,0);mf32(f.b+6,f.n/2);
    assert(!du_metafile_render(0,f.b,f.n,8,0,0,&px,&w,&h));
    assert(px[5]==0x00ffff&&px[4]==0x00ffff&&px[5*w+5]==0x00ffff);free(px);
    assert(!live);
}
static void smalltextout(void)
{
    struct mf_fixture f=mf_emf();f.n=88;f.records=1;
    /* MS-EMF 2.3.5.37: UTF-16 A, ETO_NO_RECT, GM_COMPATIBLE, unity scales. */
    MF_E(&f,108,16,1,1,0x100,1,0x3f800000,0x3f800000,'A');
    MF_E(&f,14,0,0,20);mf32(f.b+48,f.n);mf32(f.b+52,f.records);
    failure(14,f.b,f.n,-ENOTSUP);assert(!live);
}
static void final_clip_bounds(void)
{
    for (unsigned op=29;op<=30;op++) {
        struct mf_fixture f=mf_emf();f.n-=20;f.records--;
        MF_E(&f,op,0,0,(1u<<24)+1,24);
        MF_E(&f,14,0,0,20);mf32(f.b+48,f.n);mf32(f.b+52,f.records);
        failure(14,f.b,f.n,-EFBIG);assert(!live);
        /* WMF coordinates fit 16 bits but their mapped result can exceed the limit. */
        f=mf_wmf();f.n-=6;MF_W(&f,0x020e,32767,32767);
        MF_W(&f,op==29?0x0415:0x0416,32767,32767,0,0);
        mf_w(&f,0,NULL,0);mf32(f.b+6,f.n/2);
        failure(0,f.b,f.n,-EFBIG);assert(!live);
    }
}
int main(int argc,char **argv)
{
    if (argc==2) {
        if (!strcmp(argv[1],"smalltextout")) smalltextout();
        else { assert(!strcmp(argv[1],"final-clip"));final_clip_bounds(); }
        puts("PASS native metafile review regression");return 0;
    }
    raster_ops();smalltextout();final_clip_bounds();
    struct mf_fixture wmf=mf_wmf(),emf=mf_emf();uint32_t *px;unsigned w,h;
    assert(!du_metafile_render(0,wmf.b,wmf.n,8,0,0,&px,&w,&h));mf_check(px,w,h);free(px);
    assert(!du_metafile_render(14,emf.b,emf.n,0,0,0,&px,&w,&h));mf_check(px,w,h);free(px);
    for (unsigned format=0;format<=14;format+=14) {
        const struct mf_fixture *f=format?&emf:&wmf;
        alloc_calls=0;assert(!du_metafile_render(format,f->b,f->n,8,0,0,&px,&w,&h));
        unsigned calls=alloc_calls;free(px);assert(!live);
        for (unsigned k=1;k<=calls;k++) {
            alloc_calls=0;fail_at=k;failure(format,f->b,f->n,-ENOMEM);assert(!live);
        }
        fail_at=0;
    }
    uint8_t packed[4200];unsigned n=mf_clip_wmf(packed,&wmf,8,1693,635);
    assert(!du_metafile_render(3,packed,n,0,0,0,&px,&w,&h) && w==64 && h==24);
    assert(px[4*64+8]==0xff0000 && px[4*64+25]==0xff0000 && px[4*64+26]==0xffffff);
    assert(px[3*64+40]==0 && px[3*64+41]==0 && px[3*64+36]==0xffffff);
    assert(px[19*64+32]==0xff0000 && px[19*64+36]==0x00ff00);free(px);
    /* A record can override the clipboard's initial mode; suggested physical
     * dimensions still use the prefix's units. */
    n=mf_clip_wmf(packed,&wmf,2,254,127);
    assert(!du_metafile_render(3,packed,n,0,0,0,&px,&w,&h) && w==96 && h==48);
    assert(px[6*w+12]==0xff0000 && px[6*w+39]==0xffffff);free(px);
    /* Negative extents specify isotropic aspect ratio, not a negative size. */
    struct mf_fixture iso=wmf;mf16(iso.b+24,7);
    n=mf_clip_wmf(packed,&iso,7,-4,-3);
    assert(!du_metafile_render(3,packed,n,0,0,0,&px,&w,&h) && w==32 && h==24);mf_check(px,w,h);free(px);
    n=mf_clip_wmf(packed,&iso,7,-1,-1);
    assert(!du_metafile_render(3,packed,n,0,0,0,&px,&w,&h) && w==32 && h==32);
    assert(px[23*w]==0 && px[31*w]==0xffffff);free(px);
    /* Placeable WMF: physical frame at 32 x 24 pixels, checksum. */
    memset(packed,0,22);mf32(packed,0x9ac6cdd7);mf16(packed+10,32);mf16(packed+12,24);mf16(packed+14,96);
    unsigned sum=0;for (unsigned k=0;k<10;k++) sum^=packed[2*k]|(unsigned)packed[2*k+1]<<8;mf16(packed+20,sum);
    memcpy(packed+22,wmf.b,wmf.n);assert(!du_metafile_render(0,packed,wmf.n+22,8,0,0,&px,&w,&h));mf_check(px,w,h);free(px);
    packed[20]^=1;failure(0,packed,wmf.n+22,-EINVAL);
    failure(0,wmf.b,wmf.n-1,-EINVAL);failure(14,emf.b,emf.n-1,-EINVAL);
    struct mf_fixture bad=wmf;mf32(bad.b+18,0xffffffff);failure(0,bad.b,bad.n,-EINVAL);
    bad=wmf;mf16(bad.b+22,0x7fff);failure(0,bad.b,bad.n,-ENOTSUP);
    bad=emf;mf32(bad.b+88,0x7fffffff);failure(14,bad.b,bad.n,-ENOTSUP);
    bad=emf;mf32(bad.b+92,0xfffffffc);failure(14,bad.b,bad.n,-EINVAL);
    bad=emf;mf32(bad.b+32,0x7fffffff);failure(14,bad.b,bad.n,-EINVAL);
    /* Independent DIB crop and destination-reflection expectations. */
    unsigned dib_at=0;
    for (unsigned at=88;at<emf.n;) {
        unsigned bytes=emf.b[at+4]|(unsigned)emf.b[at+5]<<8;assert(bytes);
        if (emf.b[at]==81) { dib_at=at;break; } at+=bytes;
    }
    assert(dib_at);bad=emf;
    mf32(bad.b+dib_at+32,1);mf32(bad.b+dib_at+36,1);mf32(bad.b+dib_at+40,1);mf32(bad.b+dib_at+44,1);
    assert(!du_metafile_render(14,bad.b,bad.n,0,0,0,&px,&w,&h));
    for (unsigned y=18;y<22;y++) for (unsigned x=16;x<20;x++) assert(px[y*w+x]==0x00ff00);free(px);
    bad=emf;mf32(bad.b+dib_at+24,20);mf32(bad.b+dib_at+72,(unsigned)-4);
    assert(!du_metafile_render(14,bad.b,bad.n,0,0,0,&px,&w,&h));
    assert(px[18*w+16]==0x00ff00 && px[18*w+19]==0xff0000 && px[21*w+19]==0x0000ff);free(px);
    /* Fixed-size state stack and logical-coordinate bounds. */
    bad=wmf;bad.n-=6;for (unsigned k=0;k<17;k++) mf_w(&bad,0x001e,NULL,0);mf_w(&bad,0,NULL,0);mf32(bad.b+6,bad.n/2);failure(0,bad.b,bad.n,-EFBIG);
    /* Fixed mapping units and nonzero logical origins: one physical inch.
     * The expected half-inch red square is independent of the parser. */
    const unsigned units[]={0,96,254,2540,100,1000,1440,96,96};
    for (unsigned mode=1;mode<=8;mode++) {
        bad=wmf;bad.n=18;unsigned unit=units[mode],org=unit/10;
        MF_W(&bad,0x0103,mode);MF_W(&bad,0x020b,org,org);MF_W(&bad,0x020c,unit,unit);
        MF_W(&bad,0x02fc,0,255,0,0);MF_W(&bad,0x012d,0);MF_W(&bad,0x012d,0x8008);
        MF_W(&bad,0x041b,org+unit/2,org+unit/2,org,org);mf_w(&bad,0,NULL,0);mf32(bad.b+6,bad.n/2);
        assert(!du_metafile_render(0,bad.b,bad.n,(int)mode,0,0,&px,&w,&h) && w==96 && h==96);
        if (px[0]!=0xff0000 || px[47*w+47]!=0xff0000 || px[48*w+48]!=0xffffff) fprintf(stderr,"mapping %u pixels %x %x %x\n",mode,px[0],px[47*w+47],px[48*w+48]);
        assert(px[0]==0xff0000 && px[47*w+47]==0xff0000 && px[48*w+48]==0xffffff);free(px);
    }
    /* Filled polygon, excluded clip, and re-selection/deletion of an object. */
    bad=wmf;bad.n-=6;MF_W(&bad,0x02fc,0,0xff00,0,0);MF_W(&bad,0x012d,1);MF_W(&bad,0x012d,0x8008);
    MF_W(&bad,0x0415,15,3,13,1);MF_W(&bad,0x0324,3,0,12,6,12,0,18);
    MF_W(&bad,0x012d,0x8000);MF_W(&bad,0x01f0,1);mf_w(&bad,0,NULL,0);mf32(bad.b+6,bad.n/2);
    assert(!du_metafile_render(0,bad.b,bad.n,8,0,0,&px,&w,&h));
    assert(px[12*w+1]==0x00ff00 && px[13*w+1]==0xffffff && px[16*w+1]==0x00ff00 && px[16*w+5]==0xffffff);free(px);
    /* A single huge line cannot exhaust unbounded drawing time. */
    bad=emf;bad.n-=20;bad.records--;MF_E(&bad,27,(unsigned)-(1<<24),0);MF_E(&bad,54,1<<24,0);
    MF_E(&bad,14,0,0,20);mf32(bad.b+48,bad.n);mf32(bad.b+52,bad.records);failure(14,bad.b,bad.n,-EFBIG);
    uint8_t pal[16]={0};mf16(pal,0x300);mf16(pal+2,3);pal[4]=255;pal[9]=255;pal[14]=255;
    assert(!du_palette_preview(pal,sizeof(pal),&px,&w,&h) && w==60 && h==20);
    assert(px[w+1]==0xff0000 && px[w+21]==0x00ff00 && px[w+41]==0x0000ff && px[0]==0x808080);free(px);
    assert(du_palette_preview(pal,15,&px,&w,&h)==-EINVAL && !px && !w && !h);
    pal[7]=2;assert(du_palette_preview(pal,sizeof(pal),&px,&w,&h)==-ENOTSUP && !px);pal[7]=0;
    failure(0,wmf.b,DU_META_BYTES+1u,-EFBIG);
    n=mf_clip_wmf(packed,&iso,7,-1,-(1<<24));failure(3,packed,n,-EFBIG);
    size_t many_n=18+65537u*6;uint8_t *many=calloc(1,many_n);assert(many);
    memcpy(many,wmf.b,18);mf32(many+6,(unsigned)many_n/2);
    for (unsigned k=0;k<65537;k++) { mf32(many+18+6*k,3);mf16(many+22+6*k,k==65536?0:0x001e); }
    failure(0,many,many_n,-EFBIG);free(many);
    /* Every truncated prefix; deterministic mutation sweep under ASan/UBSan. */
    for (unsigned k=0;k<wmf.n;k++) { assert(du_metafile_render(0,wmf.b,k,8,0,0,&px,&w,&h)<0 && !px); }
    for (unsigned k=0;k<emf.n;k++) { assert(du_metafile_render(14,emf.b,k,0,0,0,&px,&w,&h)<0 && !px); }
    for (unsigned k=0;k<emf.n;k++) for (unsigned bit=0;bit<8;bit++) {
        bad=emf;bad.b[k]^=(uint8_t)(1u<<bit);
        int e=du_metafile_render(14,bad.b,bad.n,0,0,0,&px,&w,&h);
        assert(!e || (!px && !w && !h));free(px);
    }
    assert(!live && peak<DU_META_BYTES+8u*1024*1024);
    puts("PASS native WMF/EMF vector/text/DIB pixels, mapping, clipping, palette and bounded malformed records and allocation failures");fflush(stdout);return 0;
}
