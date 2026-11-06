/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Background EMF page replay using the existing bounded toolkit player.
 * Private spool framing: consecutive standard EMFs (nBytes at offset 48).
 * Input is retained. The worker atomically publishes the complete result. */
#include "internal.h"
#include "../libdeskui/metafile.h"
#include <errno.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
static uint32_t get32(const unsigned char *p)
{return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
/* Generic / Text Only receives standard EMF text, not bitmap OCR. Its
 * character grid is the same 8x16 logical-pixel grid as the printer DC. */
static int text_page(FILE *out,const unsigned char *bytes,unsigned length,int emit)
{
    unsigned width=get32(bytes+72),height=get32(bytes+76);
    if(!width || !height || width>3264 || height>3264){errno=EINVAL;return -1;}
    unsigned cols=width/8,rows=height/16,last=0,at=get32(bytes+4),records=1;
    if(!cols || !rows || at<88 || at>length){errno=EINVAL;return -1;}
    char *grid=malloc((size_t)cols*rows);if(!grid)return -1;memset(grid,' ',(size_t)cols*rows);
    int e=0,ended=0;
    while(at<length){
        if(length-at<8){e=-1;break;}
        const unsigned char *r=bytes+at;unsigned type=get32(r),size=get32(r+4);
        if(size<8 || (size&3) || size>length-at){e=-1;break;}records++;
        if(type==14){if(size<20 || at+size!=length){e=-1;break;}ended=1;at+=size;break;}
        if(type==83 || type==84){
            if(size<76 || get32(r+24)!=1 || get32(r+28)!=0x3f800000 || get32(r+32)!=0x3f800000 || get32(r+52) || get32(r+72)){e=-1;break;}
            unsigned n=get32(r+44),offset=get32(r+48),unit=type==84?2:1;
            if(offset<76 || offset>size || n>(size-offset)/unit){e=-1;break;}
            unsigned x=get32(r+36)/8,y=get32(r+40)/16;
            if(y>=rows || x>=cols || n>cols-x){e=-1;break;}
            for(unsigned k=0;k<n;k++){
                unsigned ch=unit==2?r[offset+2*k]|(unsigned)r[offset+2*k+1]<<8:r[offset+k];
                grid[(size_t)y*cols+x+k]=(char)(ch>=32 && ch<=255?ch:'?');
            }
            if(y+1>last)last=y+1;
        }else if(type!=18 && type!=24 && type!=25 && type!=37 && type!=82){e=-1;break;}
        at+=size;
    }
    if(!ended || records!=get32(bytes+52))e=-1;
    if(!e && emit){for(unsigned y=0;y<last;y++){
        unsigned n=cols;while(n && grid[(size_t)y*cols+n-1]==' ')n--;
        if(fwrite(grid+(size_t)y*cols,1,n,out)!=n || fputs("\r\n",out)==EOF){e=-1;break;}
    }if(!e && fputc(12,out)==EOF)e=-1;}
    free(grid);if(e)errno=EINVAL;return e;
}
int cp_emf_replay(const char *input,const char *output,unsigned driver,const struct cp_page *page)
{
    FILE *in=fopen(input,"rb");if(!in)return -1;
    FILE *out=fopen(output,"wb");if(!out){fclose(in);return -1;}
    unsigned number=0,total=0;int e=0;
    for(;;){
        unsigned char header[88];size_t got=fread(header,1,sizeof(header),in);
        if(!got && feof(in))break;
        uint32_t n=got==sizeof(header)?get32(header+48):0;
        if(got!=sizeof(header) || get32(header)!=1 || get32(header+40)!=0x464d4520u ||
           n<sizeof(header) || n>CP_MAX_BYTES-total || ++number>10000){errno=EINVAL;e=-1;break;}
        unsigned char *bytes=malloc(n);if(!bytes){e=-1;break;}
        for(unsigned i=0;i<sizeof(header);i++)bytes[i]=header[i];
        if(fread(bytes+sizeof(header),1,n-sizeof(header),in)!=n-sizeof(header)){free(bytes);errno=EINVAL;e=-1;break;}
        total+=n;
        int selected_page=(!page->first || number>=page->first) && (!page->last || number<=page->last);
        if(driver==CP_TEXT){e=text_page(out,bytes,n,selected_page);free(bytes);}
        else{
            /* A printer EMF's frame records that page's paper, so ResetDC
             * between pages does not resize earlier pages to the final mode. */
            unsigned frame_w=get32(header+32)-get32(header+24),frame_h=get32(header+36)-get32(header+28);
            unsigned paper_w=(unsigned)(((uint64_t)frame_w*72+1270)/2540),paper_h=(unsigned)(((uint64_t)frame_h*72+1270)/2540);
            uint32_t *pixels=NULL;unsigned w=0,h=0;
            int decoded=du_metafile_render(14,bytes,n,0,0,0,&pixels,&w,&h);free(bytes);
            if(decoded){errno=-decoded;e=-1;break;}
            if(selected_page){
                struct cp_page selected=*page;
                if(paper_w>=144 && paper_w<=2448 && paper_h>=144 && paper_h<=2448){
                    selected.landscape=paper_w>paper_h;
                    selected.width=selected.landscape?paper_h:paper_w;
                    selected.height=selected.landscape?paper_w:paper_h;
                }
                selected.first=selected.last=0;
                /* Printer DCs describe the full paper, including margins. */
                selected.left=selected.right=selected.top=selected.bottom=0;
                e=cp_render_image(out,driver,pixels,w,h,&selected);
            }
            free(pixels);
        }
        if(e)break;
        /* Every driver, including sparse text expanded to a full grid,
         * must obey the same bound before output can be published. */
        long size=ftell(out);if(size<0 || (unsigned long)size>CP_MAX_BYTES){errno=EFBIG;e=-1;break;}
    }
    if(!number){errno=EINVAL;e=-1;}
    if(ferror(in))e=-1;
    if(!e && (fflush(out) || fsync(fileno(out))))e=-1;
    if(fclose(in))e=-1;if(fclose(out))e=-1;
    if(e)unlink(output);
    return e;
}
