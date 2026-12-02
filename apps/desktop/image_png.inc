/* SPDX-License-Identifier: MIT
 * Private zlib 1.3.1 inflate; upstream and changes in third_party/zlib-wallpaper/UPSTREAM.md. */
#define Z_SOLO
#define HAVE_MEMCPY
#define NO_GZIP
#define inflate_copyright wall_zlib_inflate_copyright
#define adler32 wall_zlib_adler32
#define adler32_combine wall_zlib_adler32_combine
#define adler32_combine64 wall_zlib_adler32_combine64
#define adler32_z wall_zlib_adler32_z
#define inflate wall_zlib_inflate
#define inflateCodesUsed wall_zlib_inflateCodesUsed
#define inflateCopy wall_zlib_inflateCopy
#define inflateEnd wall_zlib_inflateEnd
#define inflateGetDictionary wall_zlib_inflateGetDictionary
#define inflateGetHeader wall_zlib_inflateGetHeader
#define inflateInit2_ wall_zlib_inflateInit2_
#define inflateInit_ wall_zlib_inflateInit_
#define inflateMark wall_zlib_inflateMark
#define inflatePrime wall_zlib_inflatePrime
#define inflateReset wall_zlib_inflateReset
#define inflateReset2 wall_zlib_inflateReset2
#define inflateResetKeep wall_zlib_inflateResetKeep
#define inflateSetDictionary wall_zlib_inflateSetDictionary
#define inflateSync wall_zlib_inflateSync
#define inflateSyncPoint wall_zlib_inflateSyncPoint
#define inflateUndermine wall_zlib_inflateUndermine
#define inflateValidate wall_zlib_inflateValidate
#define inflate_fast wall_zlib_inflate_fast
#define inflate_table wall_zlib_inflate_table
#include "../../third_party/zlib-wallpaper/adler32.c"
#include "../../third_party/zlib-wallpaper/inftrees.c"
#include "../../third_party/zlib-wallpaper/inffast.c"
#include "../../third_party/zlib-wallpaper/inflate.c"
static void *wall_zalloc(void *opaque,unsigned n,unsigned size)
{ (void)opaque; return calloc(n,size); }
static void wall_zfree(void *opaque,void *p) { (void)opaque; free(p); }
static uint32_t wall_png_u32(const uint8_t *p)
{ return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3]; }
static unsigned wall_png_paeth(unsigned a,unsigned b,unsigned c)
{ int p=(int)a+(int)b-(int)c,pa=abs(p-(int)a),pb=abs(p-(int)b),pc=abs(p-(int)c); return pa<=pb && pa<=pc ? a : pb<=pc ? b : c; }
/* Streaming non-interlaced PNG. Two unfiltered rows plus zlib's
 * 32 KiB dictionary; never a source-sized expanded image. Unsupported PNG
 * layouts retain stb's existing path. Malformed eligible files fail closed. */
static int wall_png_decode(const uint8_t *data,size_t size,uint32_t target_w,uint32_t target_h,struct desk_image *out)
{
    static const uint8_t signature[8]={137,80,78,71,13,10,26,10};
    if (size<33 || memcmp(data,signature,8) || wall_png_u32(data+8)!=13 || memcmp(data+12,"IHDR",4)) return -1;
    unsigned depth=data[24];
    if (data[28]) return -2;
    unsigned type=data[25],channels=type==0 || type==3 ? 1 : type==2 ? 3 : type==4 ? 2 : type==6 ? 4 : 0;
    uint32_t sw=wall_png_u32(data+16),sh=wall_png_u32(data+20);
    if (!channels || (depth!=8 && depth!=16 && !(depth==1 || depth==2 || depth==4)) ||
        (type==3 && depth==16) || (channels>1 && depth<8) || !sw || !sh || sw>DESK_IMAGE_MAX_SIDE || sh>DESK_IMAGE_MAX_SIDE ||
        (uint64_t)sw*sh>DESK_IMAGE_MAX_PIXELS || data[26] || data[27]) return -1;
    unsigned denom=1;
    while (denom<8 && (sw+denom*2-1)/(denom*2)>=target_w && (sh+denom*2-1)/(denom*2)>=target_h) denom*=2;
    if (denom==1) return -2;
    uint32_t w=(sw+denom-1)/denom,h=(sh+denom-1)/denom;
    uint32_t palette[256]; for (unsigned i=0;i<256;i++) palette[i]=0xff000000u;
    unsigned entries=0,trans_entries=0; uint8_t trans[6]={0}; unsigned trans_n=0;
    uint32_t crc_table[256];
    for (unsigned i=0;i<256;i++) { uint32_t v=i; for (unsigned k=0;k<8;k++) v=(v>>1)^((0u-(v&1))&0xedb88320u); crc_table[i]=v; }
    size_t rowbytes=((size_t)sw*channels*depth+7)/8;
    unsigned bpp=(channels*depth+7)/8;
    uint32_t *sums=calloc((size_t)w*4,sizeof(*sums));
    uint8_t *row=malloc(rowbytes+1),*prev=calloc(1,rowbytes);
    uint32_t *pixels=malloc((size_t)w*h*4);
    z_stream z={0}; z.zalloc=wall_zalloc; z.zfree=wall_zfree;
    int initialized=0,error=-1,ended=0,saw_idat=0,idat_closed=0,iend=0;
    uint32_t y=0; size_t filled=0;
    if (!row || !prev || !pixels || !sums || inflateInit(&z)!=Z_OK) goto done;
    initialized=1;
    for (size_t pos=8;pos<size;) {
        if (size-pos<12) goto done;
        uint32_t n=wall_png_u32(data+pos); const uint8_t *kind=data+pos+4,*p=data+pos+8;
        if ((size_t)n>size-pos-12) goto done;
        uint32_t crc=0xffffffffu;
        for (size_t i=0;i<(size_t)n+4;i++) crc=crc_table[(crc^kind[i])&255]^(crc>>8);
        if ((crc^0xffffffffu)!=wall_png_u32(p+n)) goto done;
        if (!memcmp(kind,"IHDR",4)) { if (pos!=8) goto done; }
        else if (!memcmp(kind,"PLTE",4)) {
            if (saw_idat || !n || n%3 || n>768 || entries) goto done;
            entries=n/3;
            for (unsigned i=0;i<entries;i++) palette[i]|=(uint32_t)p[i*3]<<16|(uint32_t)p[i*3+1]<<8|p[i*3+2];
        } else if (!memcmp(kind,"tRNS",4)) {
            if (saw_idat || trans_n || trans_entries) goto done;
            if (type==3) {
                if (!entries || !n || n>entries) goto done;
                trans_entries=n;
                for (unsigned i=0;i<n;i++) palette[i]=(palette[i]&0xffffffu)|(uint32_t)p[i]<<24;
            } else {
                if ((type!=0 || n!=2) && (type!=2 || n!=6)) goto done;
                trans_n=n; memcpy(trans,p,n);
            }
        } else if (!memcmp(kind,"IDAT",4)) {
            if (idat_closed || (type==3 && !entries)) goto done;
            /* PNG 11.2.3: ignore unused compressed-input padding after the
             * validated zlib stream, still checking each chunk's CRC/order. */
            if (ended) { pos+=(size_t)n+12; continue; }
            saw_idat=1; z.next_in=(Bytef *)p; z.avail_in=n;
            do {
                /* After the final row, permit only zlib's trailer. */
                uint8_t extra;
                z.next_out=y<sh ? row+filled : &extra;
                z.avail_out=y<sh ? (uInt)(rowbytes+1-filled) : 1;
                uInt before=z.avail_in,available=z.avail_out;
                int status=inflate(&z,Z_NO_FLUSH);
                size_t got=available-z.avail_out;
                if (y==sh && got) goto done;
                filled+=got;
                if (y<sh && filled==rowbytes+1) {
                    unsigned filter=row[0]; if (filter>4) goto done;
                    for (size_t x=0;x<rowbytes;x++) {
                        unsigned a=x>=bpp ? row[1+x-bpp] : 0,b=prev[x],c=x>=bpp ? prev[x-bpp] : 0;
                        unsigned add=filter==1 ? a : filter==2 ? b : filter==3 ? (a+b)/2 : filter==4 ? wall_png_paeth(a,b,c) : 0;
                        row[x+1]=(uint8_t)(row[x+1]+add);
                    }
                    for (uint32_t x=0;x<sw;x++) {
                        unsigned samples[4]={0};
                        if (depth<8) samples[0]=(row[1+(size_t)x*depth/8]>>(8-depth-(x*depth%8)))&((1u<<depth)-1);
                        else for (unsigned c=0;c<channels;c++) {
                            const uint8_t *sample=row+1+((size_t)x*channels+c)*(depth/8);
                            samples[c]=depth==16 ? (unsigned)sample[0]*256+sample[1] : sample[0];
                        }
                        unsigned alpha,red,green,blue;
                        if (type==3) {
                            if (samples[0]>=entries) goto done;
                            uint32_t v=palette[samples[0]];
                            alpha=v>>24; red=(v>>16)&255; green=(v>>8)&255; blue=v&255;
                        } else {
                            unsigned transparent=trans_n && (type==0 ? samples[0]==(unsigned)trans[0]*256+trans[1] :
                                samples[0]==(unsigned)trans[0]*256+trans[1] && samples[1]==(unsigned)trans[2]*256+trans[3] &&
                                samples[2]==(unsigned)trans[4]*256+trans[5]);
                            alpha=type==4 ? samples[1] : type==6 ? samples[3] : depth==16 ? 65535 : (1u<<depth)-1;
                            if (transparent) alpha=0;
                            red=samples[0]; green=channels<3 ? red : samples[1]; blue=channels<3 ? red : samples[2];
                            if (depth==16) { alpha>>=8; red>>=8; green>>=8; blue>>=8; }
                            else if (depth<8) { unsigned max=(1u<<depth)-1; alpha=alpha*255/max; red=red*255/max; green=green*255/max; blue=blue*255/max; }
                        }
                        uint32_t *sum=sums+(size_t)(x/denom)*4;
                        sum[0]+=alpha; sum[1]+=red*alpha; sum[2]+=green*alpha; sum[3]+=blue*alpha;
                    }
                    if ((y+1)%denom==0 || y+1==sh) for (uint32_t x=0;x<w;x++) {
                        uint32_t *sum=sums+(size_t)x*4;
                        unsigned cols=sw-x*denom<denom ? sw-x*denom : denom,rows=y%denom+1,n=cols*rows;
                        unsigned a=(sum[0]+n/2)/n;
                        uint32_t value=a<<24;
                        if (sum[0]) value|=((sum[1]+sum[0]/2)/sum[0])<<16|((sum[2]+sum[0]/2)/sum[0])<<8|(sum[3]+sum[0]/2)/sum[0];
                        pixels[(size_t)(y/denom)*w+x]=value; memset(sum,0,4*sizeof(*sum));
                    }
                    memcpy(prev,row+1,rowbytes); filled=0; y++;
                }
                if (status==Z_STREAM_END) { ended=1; if (y!=sh || filled) goto done; break; }
                if (status!=Z_OK && status!=Z_BUF_ERROR) goto done;
                if (before==z.avail_in && !got) { if (z.avail_in) goto done; break; }
            } while (z.avail_in || !z.avail_out);
        } else if (!memcmp(kind,"IEND",4)) {
            if (n || !saw_idat || !ended || y!=sh || filled || pos+12!=size) goto done;
            iend=1; break;
        } else {
            if (!(kind[0]&32)) goto done; /* unknown critical chunk */
            if (saw_idat) idat_closed=1;
        }
        pos+=(size_t)n+12;
    }
    if (!iend) goto done;
    out->pixels=pixels; out->width=w; out->height=h; pixels=NULL; error=0;
done:
    if (initialized) inflateEnd(&z);
    free(row); free(prev); free(sums); free(pixels); return error;
}
