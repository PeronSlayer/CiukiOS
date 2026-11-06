/* SPDX-License-Identifier: MIT
 * Bounded TIFF 6.0 raw, PackBits, LZW, Modified Huffman and T.4/T.6 strips.
 * TIFF 6.0 sections 2-15; fax tables carry their own upstream notice.
 * Private implementation included once by viewer_model.c; every symbol is
 * static except the two viewer_* entry points. No third-party .c inclusion.
 */
#include "viewer_fax.inc"
struct vt_file { const uint8_t *p;size_t n;int big; };
static unsigned vt16(struct vt_file f,size_t at)
{ return at<=f.n && f.n-at>=2 ? f.big ? (unsigned)f.p[at]<<8|f.p[at+1] : (unsigned)f.p[at]|(unsigned)f.p[at+1]<<8 : 0; }
static uint32_t vt32(struct vt_file f,size_t at)
{ return at<=f.n && f.n-at>=4 ? f.big ? (uint32_t)vt16(f,at)<<16|vt16(f,at+2) : vt16(f,at)|(uint32_t)vt16(f,at+2)<<16 : 0; }
static int vt_header(const uint8_t *p,size_t n,struct vt_file *f)
{
    if (!p || n<8 || !((p[0]=='I' && p[1]=='I') || (p[0]=='M' && p[1]=='M')))return -EINVAL;
    *f=(struct vt_file){p,n,p[0]=='M'};return vt16(*f,2)==42 ? 0 : -ENOTSUP;
}
static int vt_directory(struct vt_file f,uint32_t at)
{ return at>=8 && at<=f.n && f.n-at>=6 && vt16(f,at)<=512 && (size_t)vt16(f,at)*12+6<=f.n-at; }
int viewer_tiff_pages(const uint8_t *p,size_t n)
{
    struct vt_file f;int e=vt_header(p,n,&f);if(e)return e;
    uint32_t seen[256],at=vt32(f,4);unsigned count=0;
    while(at) {
        if(count==256)return -EFBIG;
        for(unsigned i=0;i<count;i++)if(seen[i]==at)return -EINVAL;
        if(!vt_directory(f,at))return -EINVAL;
        seen[count++]=at;at=vt32(f,at+2+(size_t)vt16(f,at)*12);
    }
    return count ? (int)count : -EINVAL;
}
struct vt_tag { size_t at;uint32_t n;unsigned unit; };
static struct vt_tag vt_tag(struct vt_file f,uint32_t dir,unsigned id)
{
    for(unsigned i=0;i<vt16(f,dir);i++) {
        size_t at=dir+2+(size_t)i*12;if(vt16(f,at)!=id)continue;
        unsigned type=vt16(f,at+2),unit=type==3 ? 2 : type==4 ? 4 : type==1 ? 1 : 0;
        uint32_t count=vt32(f,at+4);if(!unit || !count || (uint64_t)count*unit>f.n)return (struct vt_tag){0};
        size_t data=(uint64_t)count*unit<=4 ? at+8 : vt32(f,at+8);
        if(data>f.n || (uint64_t)count*unit>f.n-data)return (struct vt_tag){0};
        return (struct vt_tag){data,count,unit};
    }
    return (struct vt_tag){0};
}
static uint32_t vt_value(struct vt_file f,struct vt_tag t,unsigned i)
{ return i>=t.n ? 0 : t.unit==1 ? f.p[t.at+i] : t.unit==2 ? vt16(f,t.at+2u*i) : vt32(f,t.at+4u*i); }
static uint32_t vt_default(struct vt_file f,uint32_t dir,unsigned id,uint32_t fallback)
{ struct vt_tag t=vt_tag(f,dir,id);return t.n ? vt_value(f,t,0) : fallback; }
static int vt_unpack(const uint8_t *p,size_t n,uint8_t *out,size_t want,unsigned compression)
{
    if(compression==1) { if(n<want)return -EINVAL;memcpy(out,p,want);return 0; }
    if(compression==32773) {
        size_t at=0,used=0;
        while(at<n && used<want) {
            unsigned c=p[at++];if(c==128)continue;
            size_t count=c<128 ? c+1 : 257-c;
            if(count>want-used || at>=n || (c<128 && count>n-at))return -EINVAL;
            if(c<128) { memcpy(out+used,p+at,count);at+=count; }else memset(out+used,p[at++],count);
            used+=count;
        }
        return used==want ? 0 : -EINVAL;
    }
    if(compression!=5)return -ENOTSUP;
    struct vt_lzw { uint16_t prefix[4096];uint8_t suffix[4096],stack[4096]; };
    struct vt_lzw *d=malloc(sizeof(*d));if(!d)return -ENOMEM;
    size_t bit=0,used=0;unsigned width=9,next=258,old=4096,first=0;int e=-EINVAL;
    while(bit+width<=n*8) {
        unsigned code=0;for(unsigned i=0;i<width;i++,bit++)code=(code<<1)|((p[bit/8]>>(7-bit%8))&1);
        if(code==256) { width=9;next=258;old=4096;continue; }
        if(code==257) { e=used==want ? 0 : -EINVAL;break; }
        if(code>next || code>=4096 || (code==next && old==4096))break;
        unsigned cur=code,count=0;
        if(cur==next) { d->stack[count++]=(uint8_t)first;cur=old; }
        while(cur>=258 && count<4096) { if(cur>=next)break;d->stack[count++]=d->suffix[cur];cur=d->prefix[cur]; }
        if(cur>=256 || count>=4096)break;
        first=cur;d->stack[count++]=(uint8_t)first;
        if(count>want-used)break;
        while(count)out[used++]=d->stack[--count];
        if(old!=4096 && next<4096) { d->prefix[next]=(uint16_t)old;d->suffix[next++]=(uint8_t)first;if(next==(1u<<width)-1 && width<12)width++; }
        old=code;
    }
    free(d);return e;
}
int viewer_tiff_page(const uint8_t *p,size_t n,unsigned page,struct viewer_image *out)
{
    memset(out,0,sizeof(*out));int pages=viewer_tiff_pages(p,n);if(pages<0)return pages;if(page>=(unsigned)pages)return -EINVAL;
    struct vt_file f;int e=vt_header(p,n,&f);if(e)return e;uint32_t dir=vt32(f,4);
    for(unsigned i=0;i<page;i++)dir=vt32(f,dir+2+(size_t)vt16(f,dir)*12);
    unsigned w=vt_default(f,dir,256,0),h=vt_default(f,dir,257,0),bits=vt_default(f,dir,258,1),photo=vt_default(f,dir,262,0);
    unsigned samples=vt_default(f,dir,277,1),compression=vt_default(f,dir,259,1),rows=vt_default(f,dir,278,h);
    unsigned planar=vt_default(f,dir,284,1),predict=vt_default(f,dir,317,1),orient=vt_default(f,dir,274,1);
    if(!w || !h || w>VIEWER_MAX_SIDE || h>VIEWER_MAX_SIDE || (uint64_t)w*h>VIEWER_MAX_PIXELS)return -EFBIG;
    unsigned fill=vt_default(f,dir,266,1),fax=compression>=2 && compression<=4;
    unsigned options=vt_default(f,dir,compression==4 ? 293 : 292,0);
    if(fax && (bits!=1 || samples!=1 || photo>1 || predict!=1 || (compression==3 && (options&~5u)) || (compression==4 && (options&~2u))))return -ENOTSUP;
    if(!rows || planar!=1 || orient<1 || orient>8 || (fill!=1 && !(fill==2 && fax)) || vt_default(f,dir,339,1)!=1 || (predict!=1 && predict!=2) || (bits!=1 && bits!=4 && bits!=8) ||
       ((photo==2 && (samples!=3 || bits!=8)) || (photo!=2 && samples!=1)) || photo>3 || (predict==2 && bits!=8))return -ENOTSUP;
    struct vt_tag depths=vt_tag(f,dir,258),offsets=vt_tag(f,dir,273),counts=vt_tag(f,dir,279),palette=vt_tag(f,dir,320);
    for(unsigned i=0;i<depths.n;i++)if(vt_value(f,depths,i)!=bits)return -ENOTSUP;
    unsigned strips=(h-1)/rows+1;if(offsets.n!=strips || counts.n!=strips || (photo==3 && palette.n!=3u*(1u<<bits)))return -EINVAL;
    size_t stride=((size_t)w*samples*bits+7)/8;
    uint8_t *raw=malloc(stride*(rows<h ? rows : h));uint32_t *pixels=malloc((size_t)w*h*4);
    if(!raw || !pixels) { free(raw);free(pixels);return -ENOMEM; }
    unsigned y=0;
    for(unsigned s=0;s<strips && !e;s++) {
        size_t at=vt_value(f,offsets,s),bytes=vt_value(f,counts,s);unsigned nr=rows<h-y ? rows : h-y;
        if(at>n || bytes>n-at) { e=-EINVAL;break; }
        e=fax ? vf_decode(p+at,bytes,raw,w,nr,compression,options,fill) : vt_unpack(p+at,bytes,raw,stride*nr,compression);if(e)break;
        for(unsigned row=0;row<nr;row++) {
            uint8_t *line=raw+stride*row;
            if(predict==2)for(size_t x=samples;x<stride;x++)line[x]=(uint8_t)(line[x]+line[x-samples]);
            for(unsigned x=0;x<w;x++) {
                uint32_t color;
                if(photo==2)color=(uint32_t)line[3*x]<<16|(uint32_t)line[3*x+1]<<8|line[3*x+2];
                else {
                    unsigned shift=8-bits-(x*bits)%8,v=(line[x*bits/8]>>shift)&((1u<<bits)-1);
                    if(photo==3) { unsigned colors=1u<<bits;color=(vt_value(f,palette,v)>>8)<<16|(vt_value(f,palette,v+colors)>>8)<<8|(vt_value(f,palette,v+2*colors)>>8); }
                    else { if(photo==0)v=((1u<<bits)-1)-v;v=v*255/((1u<<bits)-1);color=v*0x010101u; }
                }
                unsigned dx=orient==2 || orient==3 ? w-1-x : x,dy=orient==3 || orient==4 ? h-1-y-row : y+row;
                pixels[(size_t)dy*w+dx]=color;
            }
        }
        y+=nr;
    }
    free(raw);if(e) { free(pixels);return e; }
    out->pixels=pixels;out->width=(int)w;out->height=(int)h;strcpy(out->format,"TIFF");
    if(orient>=5) {
        e=viewer_rotate(out,orient==7 || orient==8 ? 3 : 1);
        if(!e && (orient==5 || orient==7))for(int row=0;row<out->height;row++)for(int x=0;x<out->width/2;x++) {
            uint32_t *a=&out->pixels[(size_t)row*out->width+x],*b=&out->pixels[(size_t)row*out->width+out->width-1-x],v=*a;*a=*b;*b=v;
        }
        if(e)viewer_free(out);
    }
    return e;
}
