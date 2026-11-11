/* SPDX-License-Identifier: MIT
 * Bounded TIFF 6.0 raw, PackBits, LZW (with horizontal differencing),
 * Modified Huffman and T.4/T.6 data in strips or tiles (section 15), and
 * JPEG: TIFF Technical Note 2 (compression 7, JPEGTables) and the TIFF 6.0
 * section 22 form (compression 6) as libtiff 4.7.1 tif_ojpeg.c reads it:
 * the JPEGInterchangeFormat stream followed by the strips, or a header
 * built from JPEGQTables/DCTables/ACTables with restart markers between
 * strips. TIFF 6.0 sections 2-15 and 22; fax tables carry their own
 * upstream notice. fx-bc-ax9 added tiles and both JPEG forms.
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
        /* BYTE, SHORT, LONG and UNDEFINED (JPEGTables, Wang annotations) */
        unsigned type=vt16(f,at+2),unit=type==3 ? 2 : type==4 ? 4 : type==1 || type==7 ? 1 : 0;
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
int viewer_tiff_tag(const uint8_t *p,size_t n,unsigned page,unsigned tag,const uint8_t **data,size_t *size)
{
    *data=NULL;*size=0;
    int pages=viewer_tiff_pages(p,n);if(pages<0)return pages;if(page>=(unsigned)pages)return -EINVAL;
    struct vt_file f;int e=vt_header(p,n,&f);if(e)return e;uint32_t dir=vt32(f,4);
    for(unsigned i=0;i<page;i++)dir=vt32(f,dir+2+(size_t)vt16(f,dir)*12);
    for(unsigned i=0;i<vt16(f,dir);i++)if(vt16(f,dir+2+(size_t)i*12)==tag) {
        struct vt_tag t=vt_tag(f,dir,tag);
        if(!t.n || t.unit!=1)return -EINVAL;
        *data=p+t.at;*size=t.n;return 0;
    }
    return 0;
}
/* A growable byte buffer for assembled JPEG streams. */
struct vt_jpeg { uint8_t *p;size_t n,cap;int error; };
static void vt_put(struct vt_jpeg *j,const void *data,size_t n)
{
    if(j->error)return;
    if(n>VIEWER_MAX_FILE-j->n) { j->error=-EFBIG;return; }
    if(j->n+n>j->cap) {
        size_t cap=j->cap ? j->cap : 1024;while(cap<j->n+n)cap*=2;
        uint8_t *q=realloc(j->p,cap);if(!q) { j->error=-ENOMEM;return; }
        j->p=q;j->cap=cap;
    }
    memcpy(j->p+j->n,data,n);j->n+=n;
}
static void vt_marker(struct vt_jpeg *j,unsigned marker,const uint8_t *body,size_t n)
{
    uint8_t h[4]={0xff,(uint8_t)marker,(uint8_t)((n+2)>>8),(uint8_t)(n+2)};vt_put(j,h,4);vt_put(j,body,n);
}
/* Decodes an assembled JPEG stream to samples x 8-bit rows (1 or 3). */
static int vt_jpeg_decode(const uint8_t *p,size_t n,unsigned samples,uint8_t *out,unsigned w,unsigned rows)
{
    int iw,ih,comp;
    if(n>0x7fffffff || !stbi_info_from_memory(p,(int)n,&iw,&ih,&comp) || iw<(int)w || ih<(int)rows)return -EINVAL;
    unsigned char *pixels=stbi_load_from_memory(p,(int)n,&iw,&ih,&comp,(int)samples);
    if(!pixels)return -EINVAL;
    for(unsigned y=0;y<rows;y++)memcpy(out+(size_t)y*w*samples,pixels+(size_t)y*(unsigned)iw*samples,(size_t)w*samples);
    stbi_image_free(pixels);return 0;
}
/* Technical Note 2: an abbreviated table-specification stream (JPEGTables)
 * and an abbreviated image stream per strip or tile. */
static int vt_jpeg_segment(struct vt_file f,uint32_t dir,const uint8_t *seg,size_t n,unsigned samples,uint8_t *out,unsigned w,unsigned rows)
{
    struct vt_tag tables=vt_tag(f,dir,347);struct vt_jpeg j={0};
    if(n<4 || seg[0]!=0xff || seg[1]!=0xd8)return -EINVAL;
    if(tables.n) {
        const uint8_t *t=f.p+tables.at;
        if(tables.n<4 || t[0]!=0xff || t[1]!=0xd8 || t[tables.n-2]!=0xff || t[tables.n-1]!=0xd9)return -EINVAL;
        vt_put(&j,t,tables.n-2);vt_put(&j,seg+2,n-2);
    } else vt_put(&j,seg,n);
    int e=j.error ? j.error : vt_jpeg_decode(j.p,j.n,samples,out,w,rows);
    free(j.p);return e;
}
/* Walks the marker segments after SOI; 1 when a start-of-scan follows. */
static int vt_has_scan(const uint8_t *p,size_t n)
{
    size_t i=2;
    while(i+4<=n && p[i]==0xff) {
        unsigned marker=p[i+1];
        if(marker==0xda)return 1;
        if(marker==0xff) { i++;continue; }
        if(marker==0xd8 || marker==0x01 || (marker>=0xd0 && marker<=0xd7)) { i+=2;continue; }
        if(marker==0xd9)return 0;
        i+=2+((size_t)p[i+2]<<8|p[i+3]);
    }
    return 0;
}
/* TIFF 6.0 section 22, read as libtiff 4.7.1 tif_ojpeg.c does: the
 * JPEGInterchangeFormat stream, then the strip data; without it, a header
 * from the table tags (YCbCrSubSampling for 3 components) and restart
 * markers between strips. Decodes the whole image into raw. */
static int vt_ojpeg(struct vt_file f,uint32_t dir,unsigned w,unsigned h,unsigned rows,unsigned samples,unsigned photo,
                    struct vt_tag offsets,struct vt_tag counts,uint8_t *raw)
{
    struct vt_jpeg j={0};uint32_t jif=vt_default(f,dir,513,0),jlen=vt_default(f,dir,514,0);
    unsigned strips=offsets.n;
    if(jif) {
        if(jif>f.n || jlen<4 || jlen>f.n-jif || f.p[jif]!=0xff || f.p[jif+1]!=0xd8)return -EINVAL;
        size_t take=jlen;
        if(f.p[jif+jlen-2]==0xff && f.p[jif+jlen-1]==0xd9 && !vt_has_scan(f.p+jif,jlen))take-=2;
        vt_put(&j,f.p+jif,take);
        if(!vt_has_scan(f.p+jif,jlen) || f.p[jif+jlen-2]!=0xff || f.p[jif+jlen-1]!=0xd9) {
            for(unsigned s=0;s<strips;s++) {
                size_t at=vt_value(f,offsets,s),bytes=vt_value(f,counts,s);
                if(at>f.n || bytes>f.n-at) { free(j.p);return -EINVAL; }
                if(!(at==jif && bytes==jlen))vt_put(&j,f.p+at,bytes);
            }
            static const uint8_t eoi[2]={0xff,0xd9};vt_put(&j,eoi,2);
        }
    } else {
        struct vt_tag q=vt_tag(f,dir,519),dc=vt_tag(f,dir,520),ac=vt_tag(f,dir,521),sub=vt_tag(f,dir,530);
        unsigned components=samples,hs=1,vs=1;
        if(!q.n || q.n!=components || dc.n!=components || ac.n!=components || vt_default(f,dir,512,1)!=1)return -ENOTSUP;
        if(components==3 && photo==6) { hs=sub.n>=1 ? vt_value(f,sub,0) : 2;vs=sub.n>=2 ? vt_value(f,sub,1) : 2; }
        if(!(hs==1 || hs==2 || hs==4) || !(vs==1 || vs==2 || vs==4) || rows%(8*vs) || w>65535 || h>65535)return -ENOTSUP;
        static const uint8_t soi[2]={0xff,0xd8};vt_put(&j,soi,2);
        for(unsigned c=0;c<components;c++) {
            uint32_t at=vt_value(f,q,c);if(at>f.n || f.n-at<64) { free(j.p);return -EINVAL; }
            uint8_t body[65];body[0]=(uint8_t)c;memcpy(body+1,f.p+at,64);vt_marker(&j,0xdb,body,65);
        }
        for(unsigned table=0;table<2;table++)for(unsigned c=0;c<components;c++) {
            uint32_t at=vt_value(f,table ? ac : dc,c);unsigned total=0;
            if(at>f.n || f.n-at<16) { free(j.p);return -EINVAL; }
            for(unsigned i=0;i<16;i++)total+=f.p[at+i];
            if(total>256 || f.n-at-16<total) { free(j.p);return -EINVAL; }
            uint8_t body[1+16+256];body[0]=(uint8_t)(table<<4|c);memcpy(body+1,f.p+at,16+total);vt_marker(&j,0xc4,body,17+total);
        }
        unsigned mcus=((w+8*hs-1)/(8*hs))*(rows/(8*vs));
        if(strips>1) { uint8_t dri[2]={(uint8_t)(mcus>>8),(uint8_t)mcus};if(mcus>65535) { free(j.p);return -ENOTSUP; }vt_marker(&j,0xdd,dri,2); }
        uint8_t sof[6+3*3]={8,(uint8_t)(h>>8),(uint8_t)h,(uint8_t)(w>>8),(uint8_t)w,(uint8_t)components};
        for(unsigned c=0;c<components;c++) { sof[6+3*c]=(uint8_t)c;sof[7+3*c]=(uint8_t)(c ? 0x11 : (hs<<4|vs));sof[8+3*c]=(uint8_t)c; }
        vt_marker(&j,0xc0,sof,6+3*components);
        uint8_t sos[1+2*3+3]={(uint8_t)components};
        for(unsigned c=0;c<components;c++) { sos[1+2*c]=(uint8_t)c;sos[2+2*c]=(uint8_t)(c<<4|c); }
        sos[1+2*components]=0;sos[2+2*components]=63;sos[3+2*components]=0;
        vt_marker(&j,0xda,sos,4+2*components);
        for(unsigned s=0;s<strips;s++) {
            size_t at=vt_value(f,offsets,s),bytes=vt_value(f,counts,s);
            if(at>f.n || bytes>f.n-at) { free(j.p);return -EINVAL; }
            if(s) { uint8_t rst[2]={0xff,(uint8_t)(0xd0+(s-1)%8)};vt_put(&j,rst,2); }
            vt_put(&j,f.p+at,bytes);
        }
        static const uint8_t eoi[2]={0xff,0xd9};vt_put(&j,eoi,2);
    }
    int e=j.error ? j.error : vt_jpeg_decode(j.p,j.n,samples,raw,w,h);
    free(j.p);return e;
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
    unsigned fill=vt_default(f,dir,266,1),fax=compression>=2 && compression<=4,jpeg=compression==6 || compression==7;
    unsigned options=vt_default(f,dir,compression==4 ? 293 : 292,0);
    if(fax && (bits!=1 || samples!=1 || photo>1 || predict!=1 || (compression==3 && (options&~5u)) || (compression==4 && (options&~2u))))return -ENOTSUP;
    /* JPEG: 8-bit gray, RGB or YCbCr (decoded to RGB by the JPEG decoder). */
    if(jpeg && (bits!=8 || predict!=1 || !((samples==1 && photo<=1) || (samples==3 && (photo==2 || photo==6)))))return -ENOTSUP;
    if(jpeg && photo==6)photo=2;
    if(!rows || planar!=1 || orient<1 || orient>8 || (fill!=1 && !(fill==2 && fax)) || vt_default(f,dir,339,1)!=1 || (predict!=1 && predict!=2) || (bits!=1 && bits!=4 && bits!=8) ||
       ((photo==2 && (samples!=3 || bits!=8)) || (photo!=2 && samples!=1)) || photo>3 || (predict==2 && bits!=8))return -ENOTSUP;
    /* Section 15: tiles replace strips; each tile is TileWidth x TileLength,
     * padded at the right and bottom edges. */
    struct vt_tag tile_w=vt_tag(f,dir,322),tile_h=vt_tag(f,dir,323);
    int tiled=tile_w.n || tile_h.n;
    unsigned tw=tiled ? vt_value(f,tile_w,0) : w,th=tiled ? vt_value(f,tile_h,0) : (rows<h ? rows : h);
    if(tiled && (!tile_w.n || !tile_h.n || !tw || !th || tw>VIEWER_MAX_SIDE || th>VIEWER_MAX_SIDE || (uint64_t)tw*th>VIEWER_MAX_PIXELS || compression==6))return -ENOTSUP;
    unsigned across=(w+tw-1)/tw,down=tiled ? (h+th-1)/th : (h-1)/rows+1,segments=across*down;
    struct vt_tag depths=vt_tag(f,dir,258),offsets=vt_tag(f,dir,tiled ? 324 : 273),counts=vt_tag(f,dir,tiled ? 325 : 279),palette=vt_tag(f,dir,320);
    for(unsigned i=0;i<depths.n;i++)if(vt_value(f,depths,i)!=bits)return -ENOTSUP;
    if(offsets.n!=segments || counts.n!=segments || (photo==3 && palette.n!=3u*(1u<<bits)))return -EINVAL;
    size_t stride=((size_t)tw*samples*bits+7)/8;
    /* Old-style JPEG is one stream for the whole image. */
    size_t raw_rows=compression==6 ? h : th;
    uint8_t *raw=malloc(stride*raw_rows);uint32_t *pixels=malloc((size_t)w*h*4);
    if(!raw || !pixels) { free(raw);free(pixels);return -ENOMEM; }
    if(compression==6) { e=vt_ojpeg(f,dir,w,h,rows,samples,vt_default(f,dir,262,0),offsets,counts,raw);segments=e ? 0 : 1;th=h; }
    for(unsigned s=0;s<segments && !e;s++) {
        unsigned x0=(s%across)*tw,y0=(s/across)*th;
        unsigned nr=compression==6 ? h : tiled ? th : (rows<h-y0 ? rows : h-y0);
        if(compression!=6) {
            size_t at=vt_value(f,offsets,s),bytes=vt_value(f,counts,s);
            if(at>n || bytes>n-at) { e=-EINVAL;break; }
            e=fax ? vf_decode(p+at,bytes,raw,tw,nr,compression,options,fill) :
              jpeg ? vt_jpeg_segment(f,dir,p+at,bytes,samples,raw,tw,nr) : vt_unpack(p+at,bytes,raw,stride*nr,compression);
            if(e)break;
        }
        for(unsigned row=0;row<nr && y0+row<h;row++) {
            uint8_t *line=raw+stride*row;
            if(predict==2)for(size_t x=samples;x<stride;x++)line[x]=(uint8_t)(line[x]+line[x-samples]);
            for(unsigned x=0;x<tw && x0+x<w;x++) {
                uint32_t color;
                if(photo==2)color=(uint32_t)line[3*x]<<16|(uint32_t)line[3*x+1]<<8|line[3*x+2];
                else {
                    unsigned shift=8-bits-(x*bits)%8,v=(line[x*bits/8]>>shift)&((1u<<bits)-1);
                    if(photo==3) { unsigned colors=1u<<bits;color=(vt_value(f,palette,v)>>8)<<16|(vt_value(f,palette,v+colors)>>8)<<8|(vt_value(f,palette,v+2*colors)>>8); }
                    else { if(photo==0)v=((1u<<bits)-1)-v;v=v*255/((1u<<bits)-1);color=v*0x010101u; }
                }
                unsigned px=x0+x,py=y0+row;
                unsigned dx=orient==2 || orient==3 ? w-1-px : px,dy=orient==3 || orient==4 ? h-1-py : py;
                pixels[(size_t)dy*w+dx]=color;
            }
        }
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
