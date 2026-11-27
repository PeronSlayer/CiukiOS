/* Win16 GDI structure, signed-width and huge-buffer adapters.
 * Native GDI32 owns all drawing and objects. SPDX-License-Identifier: MIT */
#include "gdi_types.h"

#define FONT_FIELDS(X) X(height) X(width) X(escapement) X(orientation) X(weight) \
 X(italic) X(underline) X(strikeout) X(charset) X(out_precision) X(clip_precision) X(quality) X(pitch)
void w16ui_font32(const struct w16_logfont *g,struct ui_logfont *n) {
#define FIELD(f) n->f=g->f;
    FONT_FIELDS(FIELD)
#undef FIELD
    for(unsigned i=0;i<32;i++)n->face[i]=g->face[i];
}
void w16ui_font16(const struct ui_logfont *n,struct w16_logfont *g) {
#define FIELD(f) g->f=n->f;
    FONT_FIELDS(FIELD)
#undef FIELD
    for(unsigned i=0;i<32;i++)g->face[i]=n->face[i];
}
static int handle(struct w16ui *c,unsigned k,uint32_t h,uint32_t *v) {
    uintptr_t p;
    if(!w16ui_handle32(c,k,(uint16_t)h,&p) || p>UINT32_MAX)return 0;
    *v=(uint32_t)p;return 1;
}
static int object(struct w16ui *c,uint32_t n,uintptr_t *out) {
    uint16_t h;
    if(!w16ui_handle16(c,W16UI_GDI,n,&h))return 0;
    *out=h;return 1;
}
void w16ui_metric16(const struct ui_textmetric *n,struct w16_textmetric *g) {
#define FIELD(f) g->f=n->f;
    FIELD(height) FIELD(ascent) FIELD(descent) FIELD(internal_leading) FIELD(external_leading)
    FIELD(average_width) FIELD(maximum_width) FIELD(weight) FIELD(italic) FIELD(underline)
    FIELD(strikeout) FIELD(first_char) FIELD(last_char) FIELD(default_char) FIELD(break_char)
    FIELD(pitch) FIELD(charset) FIELD(overhang) FIELD(aspect_x) FIELD(aspect_y)
#undef FIELD
}
static int metric16(struct w16ui *c,const struct ui_textmetric *n,uint32_t p) {
    struct w16_textmetric g;w16ui_metric16(n,&g);
    return w16ui_write(c,p,&g,sizeof(g));
}
#define LOAD(symbol,ret,params) \
    uintptr_t address=c->ops.resolve(c->opaque,"gdi32.dll",symbol); \
    if(!address)return w16ui_fail(c,127,"win16-gdi-native-export-missing"); \
    typedef ret (W32API *function) params; function call=(function)address
/* BITMAPINFO has identical fixed-width layout in both personalities.
 * Header, palette and pixel products are checked before allocating. */
static int dib_info(struct w16ui *c,struct w16ui_scope *s,uint32_t p,unsigned usage,
                    uint8_t **info,uint32_t *info_bytes,uint32_t *stride,uint32_t *height,uint32_t *image_bytes) {
    uint32_t h[10];
    uint32_t header_size;if(!w16ui_read(c,p,&header_size,4))return 0;
    if(header_size==12) {
        uint16_t core[6];if(!w16ui_read(c,p,core,sizeof(core)))return 0;
        unsigned bpp=core[5],colors=bpp<=8?1u<<bpp:0;
        if(!core[2] || !core[3] || core[4]!=1 || usage>1 || (bpp!=1 && bpp!=4 && bpp!=8 && bpp!=24))
            return w16ui_fail(c,87,"win16-dib-core-header");
        *info_bytes=40+colors*(usage?2:4);*info=w16ui_scope_block(c,s,*info_bytes);
        if(!*info)return 0;
        if(12+colors*(usage?2:3)>65536u-(p&65535))return w16ui_fail(c,487,"win16-dib-core-palette-range");
        uint32_t native[10]={40,core[2],core[3],1u|(bpp<<16),0,0,0,0,0,0};
        for(unsigned i=0;i<40;i++)(*info)[i]=((uint8_t *)native)[i];
        for(unsigned i=0;i<colors;i++)if(!w16ui_read(c,p+12+i*(usage?2:3),*info+40+i*(usage?2:4),usage?2:3))return 0;
        *stride=((core[2]*bpp+31)/32)*4;*height=core[3];*image_bytes=0;return 1;
    }
    if(!w16ui_read(c,p,h,40))return 0;
    int32_t width=(int32_t)h[1],cy=(int32_t)h[2];
    unsigned planes=h[3]&65535,bpp=h[3]>>16;
    if(h[0]!=40 || width<=0 || !cy || cy==INT32_MIN || planes!=1 || usage>1 ||
       (bpp!=1 && bpp!=4 && bpp!=8 && bpp!=16 && bpp!=24 && bpp!=32) || h[4]>3)
        return w16ui_fail(c,87,"win16-dib-header");
    if((h[4]==1 && bpp!=8) || (h[4]==2 && bpp!=4) || ((h[4]==1 || h[4]==2) && (!h[5] || h[5]>0x00ff0000u)))
        return w16ui_fail(c,87,"win16-dib-rle-size");
    uint64_t row=(((uint64_t)(uint32_t)width*bpp+31)/32)*4;
    if(row>0x00ff0000u)return w16ui_fail(c,87,"win16-dib-stride");
    unsigned colors=h[8]?h[8]:bpp<=8?1u<<bpp:0;
    if(colors>256 || (bpp<=8 && colors>(1u<<bpp)))return w16ui_fail(c,87,"win16-dib-palette");
    *info_bytes=40+colors*(usage?2:4)+(h[4]==3?12:0);
    *info=w16ui_scope_block(c,s,*info_bytes);
    *stride=(uint32_t)row;*height=(uint32_t)(cy<0?-cy:cy);
    *image_bytes=h[4]==1 || h[4]==2?h[5]:0;
    return *info && w16ui_read(c,p,*info,*info_bytes);
}
static int dib_copyback(struct w16ui *c,uint32_t p,const uint8_t *info,unsigned bytes,unsigned usage) {
    uint32_t size;if(!w16ui_read(c,p,&size,4))return 0;
    if(size!=12)return w16ui_write(c,p,info,bytes);
    const uint32_t *n=(const uint32_t *)info;
    if(n[1]>65535 || n[2]>65535)return w16ui_fail(c,87,"win16-dib-core-output-extent");
    uint16_t core[6]={12,0,(uint16_t)n[1],(uint16_t)n[2],(uint16_t)n[3],(uint16_t)(n[3]>>16)};
    if(!w16ui_write(c,p,core,12))return 0;
    unsigned colors=(bytes-40)/(usage?2:4);
    if(12+colors*(usage?2:3)>65536u-(p&65535))return w16ui_fail(c,487,"win16-dib-core-palette-range");
    for(unsigned i=0;i<colors;i++)if(!w16ui_write(c,p+12+i*(usage?2:3),info+40+i*(usage?2:4),usage?2:3))return 0;
    return 1;
}
static void *pixels(struct w16ui *c,uint32_t p,uint32_t bytes,int input) {
    if(!p)return 0;
    if(!bytes || bytes>0x00ff0000u || !c->ops.allocate || !c->ops.release) {
        w16ui_fail(c,87,"win16-gdi-buffer-size");return 0;
    }
    void *b=c->ops.allocate(c->opaque,bytes);
    if(!b){w16ui_fail(c,8,"win16-gdi-buffer-allocation");return 0;}
    if(input && !w16ui_read_huge(c,p,b,bytes)){c->ops.release(c->opaque,b);return 0;}
    if(!input){uint8_t *q=b;for(uint32_t i=0;i<bytes;i++)q[i]=0;}
    return b;
}
int w16ui_gdi_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,
                     struct w16ui_scope *s,uintptr_t *out) {
    uint32_t dc=0,obj=0;
    switch(e->ordinal) {
    case 20: {
        if(!handle(c,W16UI_DC,a[0],&dc))return 0;POINT old={0};
        LOAD("MoveToEx",int,(uint32_t,int,int,POINT *));
        call(dc,(int16_t)a[1],(int16_t)a[2],&old);*out=(uint16_t)old.x|((uint32_t)(uint16_t)old.y<<16);return 1;
    }
    case 33: {
        if(!handle(c,W16UI_DC,a[0],&dc))return 0;
        if(a[4]>32767)return w16ui_fail(c,87,"win16-text-count");
        char *text=w16ui_scope_block(c,s,a[4]);if(!text || !w16ui_read(c,a[3],text,a[4]))return 0;
        LOAD("TextOutA",int,(uint32_t,int,int,const char *,int));
        *out=call(dc,(int16_t)a[1],(int16_t)a[2],text,a[4]);return 1;
    }
    case 377: {
        if(!handle(c,W16UI_DC,a[0],&dc))return 0;
        uint16_t size;uint32_t pointers[2];
        if(!w16ui_read(c,a[1],&size,2) || size<10 || !w16ui_read(c,a[1]+2,pointers,8))return 0;
        struct {int size;const char *name,*output,*type;uint32_t flags;} doc={0};
        doc.size=sizeof(doc);doc.name=w16ui_scope_string(c,s,pointers[0],0);doc.output=w16ui_scope_string(c,s,pointers[1],0);
        if((pointers[0] && !doc.name) || (pointers[1] && !doc.output))return 0;
        LOAD("StartDocA",int,(uint32_t,const void *));*out=call(dc,&doc);return 1;
    }
    case 57: {
        struct w16_logfont g;struct ui_logfont n;
        if(!w16ui_read(c,a[0],&g,sizeof(g)))return 0;
        w16ui_font32(&g,&n);
        LOAD("CreateFontIndirectA",uint32_t,(const struct ui_logfont *));
        return object(c,call(&n),out);
    }
    case 93: {
        struct ui_textmetric n={0};
        if(!handle(c,W16UI_DC,a[0],&dc))return 0;
        LOAD("GetTextMetricsA",int,(uint32_t,struct ui_textmetric *));
        *out=call(dc,&n);return !*out || metric16(c,&n,a[1]);
    }
    case 91: case 471: {
        if(!handle(c,W16UI_DC,a[0],&dc))return 0;
        int count=(int16_t)a[2];
        if(count<0)return w16ui_fail(c,87,"win16-text-count");
        char *text=w16ui_scope_block(c,s,(unsigned)count);
        if(!text || !w16ui_read(c,a[1],text,(unsigned)count))return 0;
        POINT size={0};
        LOAD("GetTextExtentPoint32A",int,(uint32_t,const char *,int,POINT *));
        int ok=call(dc,text,count,&size);
        if(e->ordinal==91){*out=(uint16_t)size.x|((uint32_t)(uint16_t)size.y<<16);return 1;}
        struct w16_point g={(int16_t)size.x,(int16_t)size.y};
        *out=ok;return !ok || w16ui_write(c,a[3],&g,sizeof(g));
    }
    case 350: {
        if(!handle(c,W16UI_DC,a[0],&dc) || a[2]<a[1] || a[2]-a[1]>=32768)
            return w16ui_fail(c,87,"win16-char-width-range");
        unsigned count=a[2]-a[1]+1;
        int *widths=w16ui_scope_block(c,s,count*sizeof(int));
        if(!widths)return 0;
        LOAD("GetCharWidthA",int,(uint32_t,unsigned,unsigned,int *));
        *out=call(dc,a[1],a[2],widths);
        for(unsigned i=0;*out && i<count;i++) {
            int16_t w=(int16_t)widths[i];
            if(i*2>65535u-(a[3]&65535) || !w16ui_write(c,a[3]+i*2,&w,2))return 0;
        }
        return 1;
    }
    case 48: case 49: {
        struct w16_bitmap g={0};
        if(e->ordinal==49){if(!w16ui_read(c,a[0],&g,sizeof(g)))return 0;}
        else {
            if(a[2]>255 || a[3]>255)return w16ui_fail(c,87,"win16-bitmap-planes");
            g.width=a[0];g.height=a[1];g.planes=a[2];g.bits_per_pixel=a[3];g.bits=a[4];
        }
        if(g.width<=0 || g.height<=0 || !g.planes || !g.bits_per_pixel)return w16ui_fail(c,87,"win16-bitmap-extent");
        uint64_t row=(((uint64_t)(unsigned)g.width*g.bits_per_pixel+15)/16)*2;
        uint64_t bytes=row*(unsigned)g.height*g.planes;
        if(bytes>0x00ff0000u)return w16ui_fail(c,87,"win16-bitmap-overflow");
        void *bits=pixels(c,g.bits,(uint32_t)bytes,1);
        if(g.bits && !bits)return 0;
        uintptr_t address=c->ops.resolve(c->opaque,"gdi32.dll","CreateBitmap");
        if(!address){if(bits)c->ops.release(c->opaque,bits);return w16ui_fail(c,127,"win16-gdi-native-export-missing");}
        typedef uint32_t (W32API *fn)(int,int,unsigned,unsigned,const void *);
        uint32_t native=((fn)address)(g.width,g.height,g.planes,g.bits_per_pixel,bits);
        if(bits)c->ops.release(c->opaque,bits);
        return object(c,native,out);
    }
    case 50: {
        struct w16_logbrush g;
        if(!w16ui_read(c,a[0],&g,sizeof(g)))return 0;
        struct {uint32_t style,color;uintptr_t hatch;} n={g.style,g.color,(uint16_t)g.hatch};
        if(g.style==3 && !w16ui_handle32(c,W16UI_GDI,(uint16_t)g.hatch,&n.hatch))return 0;
        /* DIB pattern brushes contain global memory, not an integer hatch. */
        if(g.style>=5)return w16ui_fail(c,50,"win16-dib-pattern-brush");
        LOAD("CreateBrushIndirect",uint32_t,(const void *));
        return object(c,call(&n),out);
    }
    case 62: {   /* CreatePenIndirect (GDI.62; fx-bc-w16c round 4 moved it from 61, CreatePen) */
        struct w16_logpen g;
        if(!w16ui_read(c,a[0],&g,sizeof(g)))return 0;
        struct {uint32_t style;POINT width;uint32_t color;} n={g.style,{g.width_x,g.width_y},g.color};
        LOAD("CreatePenIndirect",uint32_t,(const void *));return object(c,call(&n),out);
    }
    case 82: {
        if(!handle(c,W16UI_GDI,a[0],&obj))return 0;
        uintptr_t type_address=c->ops.resolve(c->opaque,"gdi32.dll","GetObjectType");
        if(!type_address)return w16ui_fail(c,127,"win16-gdi-native-export-missing");
        typedef uint32_t (W32API *type_fn)(uint32_t);
        unsigned type=((type_fn)type_address)(obj);
        union {struct ui_logfont font;struct ui_bitmap bitmap;
            struct {uint32_t style;POINT width;uint32_t color;} pen;
            struct {uint32_t style,color;uintptr_t hatch;} brush;} n={0};
        LOAD("GetObjectA",int,(uint32_t,int,void *));
        if(!call(obj,sizeof(n),&n)){*out=0;return 1;}
        uint8_t data[sizeof(struct w16_logfont)]={0};unsigned bytes=0;
        if(type==6){w16ui_font16(&n.font,(struct w16_logfont *)data);bytes=sizeof(struct w16_logfont);}
        else if(type==7) {
            struct w16_bitmap *g=(struct w16_bitmap *)data;
            *g=(struct w16_bitmap){n.bitmap.type,n.bitmap.width,n.bitmap.height,n.bitmap.stride,
                n.bitmap.planes,n.bitmap.bits_per_pixel,0};bytes=sizeof(*g);
        } else if(type==1){struct w16_logpen *g=(struct w16_logpen *)data;
            *g=(struct w16_logpen){n.pen.style,n.pen.width.x,n.pen.width.y,n.pen.color};bytes=sizeof(*g);
        } else if(type==2){struct w16_logbrush *g=(struct w16_logbrush *)data;
            uint16_t hatch=(uint16_t)n.brush.hatch;
            if(n.brush.style==3 && !w16ui_handle16(c,W16UI_GDI,n.brush.hatch,&hatch))return 0;
            *g=(struct w16_logbrush){n.brush.style,n.brush.color,(int16_t)hatch};bytes=sizeof(*g);
        } else return w16ui_fail(c,50,"win16-getobject-type");
        if((int16_t)a[1]<0)return w16ui_fail(c,87,"win16-getobject-size");
        if(bytes>a[1])bytes=a[1];*out=bytes;
        return !bytes || w16ui_write(c,a[2],data,bytes);
    }
    case 74: case 106: {
        if(!handle(c,W16UI_GDI,a[0],&obj))return 0;
        if(!a[1]){*out=0;return 1;}
        void *b=pixels(c,a[2],a[1],e->ordinal==106);
        if(!b)return 0;
        uintptr_t address=c->ops.resolve(c->opaque,"gdi32.dll",e->ordinal==74?"GetBitmapBits":"SetBitmapBits");
        typedef int32_t (W32API *fn)(uint32_t,uint32_t,void *);
        int32_t n=address?((fn)address)(obj,a[1],b):0;
        int ok=address?1:w16ui_fail(c,127,"win16-gdi-native-export-missing");
        if(ok && e->ordinal==74 && n>0)ok=(uint32_t)n<=a[1] && w16ui_write_huge(c,a[2],b,(uint32_t)n);
        c->ops.release(c->opaque,b);*out=(uint32_t)n;return ok;
    }
    case 440: case 441: {
        if(!handle(c,W16UI_DC,a[0],&dc) || !handle(c,W16UI_GDI,a[1],&obj))return 0;
        uint8_t *info;uint32_t info_bytes,row,height,image_bytes;
        uint32_t query[10];
        if(e->ordinal==441 && !a[4]) {
            if(!w16ui_read(c,a[5],query,40))return 0;
            if(query[0]==40 && !(query[3]>>16)) {
                LOAD("GetDIBits",int,(uint32_t,uint32_t,unsigned,unsigned,void *,void *,unsigned));
                *out=(uint16_t)call(dc,obj,a[2],a[3],0,query,a[6]);
                return w16ui_write(c,a[5],query,40);
            }
        }
        if(!dib_info(c,s,a[5],a[6],&info,&info_bytes,&row,&height,&image_bytes))return 0;
        uint64_t bytes=image_bytes?image_bytes:(uint64_t)row*a[3];
        if(a[2]>height || a[3]>height-a[2] || bytes>0x00ff0000u)return w16ui_fail(c,87,"win16-dib-scan-range");
        void *bits=a[4] && bytes?pixels(c,a[4],(uint32_t)bytes,e->ordinal==440):0;
        if(a[4] && bytes && !bits)return 0;
        uintptr_t address=c->ops.resolve(c->opaque,"gdi32.dll",e->ordinal==441?"GetDIBits":"SetDIBits");
        typedef int (W32API *fn)(uint32_t,uint32_t,unsigned,unsigned,void *,void *,unsigned);
        int n=address?((fn)address)(dc,obj,a[2],a[3],bits,info,a[6]):0;
        int ok=address?1:w16ui_fail(c,127,"win16-gdi-native-export-missing");
        if(ok && e->ordinal==441)ok=dib_copyback(c,a[5],info,info_bytes,a[6]);
        if(ok && bits && e->ordinal==441 && n>0)
            ok=(unsigned)n<=a[3] && w16ui_write_huge(c,a[4],bits,image_bytes?image_bytes:row*(unsigned)n);
        if(bits)c->ops.release(c->opaque,bits);*out=(uint16_t)n;return ok;
    }
    case 439: case 442: case 443: {
        if(!handle(c,W16UI_DC,a[0],&dc))return 0;
        unsigned info_index=e->ordinal==439?10:e->ordinal==443?10:4;
        unsigned bits_index=e->ordinal==442?3:9;
        uint8_t *info;uint32_t info_bytes,row,height,image_bytes;
        if(!dib_info(c,s,a[info_index],a[info_index+1],&info,&info_bytes,&row,&height,&image_bytes))return 0;
        uint32_t scans=e->ordinal==443?a[8]:height;
        if(e->ordinal==443 && (a[7]>height || scans>height-a[7]))return w16ui_fail(c,87,"win16-dib-device-scans");
        uint64_t size=image_bytes?image_bytes:(uint64_t)row*scans;
        if(size>0x00ff0000u)return w16ui_fail(c,87,"win16-dib-image-size");
        uint32_t header[10];
        if(e->ordinal==442) {
            uint32_t header_size;if(!w16ui_read(c,a[1],&header_size,4))return 0;
            if(header_size==12) {
                uint16_t core[6];if(!w16ui_read(c,a[1],core,12))return 0;
                for(unsigned i=0;i<10;i++)header[i]=((uint32_t *)info)[i];
                if(core[2]!=header[1] || core[3]!=header[2] || core[4]!=(header[3]&65535) || core[5]!=header[3]>>16)
                    return w16ui_fail(c,87,"win16-dib-create-core-header");
            } else if(!w16ui_read(c,a[1],header,40) || header[0]!=40 || header[1]!=((uint32_t *)info)[1] ||
                header[2]!=((uint32_t *)info)[2])return w16ui_fail(c,87,"win16-dib-create-header");
        }
        void *bits=a[bits_index] && size?pixels(c,a[bits_index],(uint32_t)size,1):0;
        if(a[bits_index] && size && !bits)return 0;
        const char *symbol=e->ordinal==439?"StretchDIBits":e->ordinal==442?"CreateDIBitmap":"SetDIBitsToDevice";
        uintptr_t address=c->ops.resolve(c->opaque,"gdi32.dll",symbol);uintptr_t value=0;
        if(address) {
            if(e->ordinal==439) {
                typedef int (W32API *fn)(uint32_t,int,int,int,int,int,int,int,int,const void *,const void *,unsigned,uint32_t);
                value=(uint16_t)((fn)address)(dc,(int16_t)a[1],(int16_t)a[2],(int16_t)a[3],(int16_t)a[4],
                    (int16_t)a[5],(int16_t)a[6],(int16_t)a[7],(int16_t)a[8],bits,info,a[11],a[12]);
            } else if(e->ordinal==443) {
                typedef int (W32API *fn)(uint32_t,int,int,uint32_t,uint32_t,int,int,unsigned,unsigned,const void *,const void *,unsigned);
                value=(uint16_t)((fn)address)(dc,(int16_t)a[1],(int16_t)a[2],a[3],a[4],(int16_t)a[5],(int16_t)a[6],a[7],a[8],bits,info,a[11]);
            } else {
                typedef uint32_t (W32API *fn)(uint32_t,const void *,uint32_t,const void *,const void *,unsigned);
                value=((fn)address)(dc,header,a[2],bits,info,a[5]);
            }
        }
        if(bits)c->ops.release(c->opaque,bits);
        if(!address)return w16ui_fail(c,127,"win16-gdi-native-export-missing");
        if(e->ordinal==442)return object(c,(uint32_t)value,out);
        *out=value;return 1;
    }
    default:return w16ui_gdi_extra(c,e,a,s,out);
    }
}
