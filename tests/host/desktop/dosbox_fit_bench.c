/* Scalar host cost of the production Fit scanline kernel. Timings on a
 * modern host are directional, not measured Pentium III performance.
 * argv[1]: assets/fonts/native/INCONSOL.CFN. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/dosbox/fit.h"
#include <assert.h>
#include <stdio.h>
#include <time.h>
#include <string.h>
static uint32_t guest[640*480], dest[640*452];
static unsigned sink;
static unsigned long long now(void)
{
    struct timespec t; assert(!clock_gettime(CLOCK_MONOTONIC,&t));
    return (unsigned long long)t.tv_sec*1000000000u+(unsigned long long)t.tv_nsec;
}
static void run(const char *name, unsigned first, unsigned rows, int area)
{
    const struct db_fit_row *geometry=db_fit_rows();
    unsigned long long start=now();
    for (unsigned frame=0;frame<200;frame++) {
        for (unsigned y=first;y<first+rows;y++) {
            const struct db_fit_row *r=&geometry[y];
            if (area) db_fit_scanline(dest+y*640,guest+r->source*640,r,0);
            else memcpy(dest+y*640,guest+(y*480/452)*640,640*4);
        }
        __asm__ volatile("" : : "r"(dest) : "memory");
        sink+=dest[(first+frame%rows)*640];
    }
    printf("%s rows=%u frames=200 ns_per_frame=%llu sink=%u\n",name,rows,(now()-start)/200,sink);
}
int main(int argc, char **argv)
{
    assert(argc==2);
    for (unsigned i=0;i<640*480;i++) guest[i]=(i*1664525u+1013904223u)&0xffffff;
    run("graphics-nearest",0,452,0); run("graphics-fit",0,452,1);
    memset(guest,0,sizeof(guest));
    uint8_t glyphs[95*32];
    FILE *font=fopen(argv[1],"rb"); assert(font && !fseek(font,64+95,SEEK_SET));
    assert(fread(glyphs,1,sizeof(glyphs),font)==sizeof(glyphs) && !fclose(font));
    const char *line="SET BLASTER=A220  INSTALL.EXE  C:\\>  = . : ;";
    for (unsigned row=0;row<25;row++) for (unsigned col=0;line[col];col++)
        for (unsigned y=0;y<16;y++) {
            unsigned bits=glyphs[((unsigned char)line[col]-32)*32+y*2+1];
            for (unsigned x=0;x<8;x++) if (bits&(128u>>x)) guest[(40+row*16+y)*640+col*8+x]=0xAAAAAA;
        }
    run("text-full-fit",0,452,1); run("text-one-cell-row-fit",60,16,1);
    printf("geometry_bytes=%zu output_pixels=%u\n",sizeof(struct db_fit_row)*452u,640u*452u);
    return 0;
}
