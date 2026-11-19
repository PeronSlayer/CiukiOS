/* Palette, point-array and enumeration adapters. SPDX-License-Identifier: MIT */
#include "gdi_types.h"
struct enumeration {struct w16ui *ui;uint32_t procedure,data;unsigned object;int failed;};
static int callback(struct enumeration *e,const void *data,unsigned bytes,unsigned font,unsigned type) {
    struct w16ui *c=e->ui;uint32_t far=0,result=0;
    if(c->dying || !c->ops.invoke_words || !c->ops.temporary || !c->ops.free_temporary) {
        e->failed=1;w16ui_fail(c,50,"win16-gdi-enumeration-runtime-unbound");return 0;
    }
    struct w16ui_scope scope;const struct w16ui_message empty={0};
    if(!w16ui_begin(c,&scope,&empty,0,0)){e->failed=1;return 0;}
    int ok=c->ops.temporary(c->opaque,bytes,&far) && w16ui_write(c,far,data,bytes);
    uint16_t words[7]={(uint16_t)(far>>16),(uint16_t)far,(uint16_t)(e->data>>16),(uint16_t)e->data};
    unsigned count=4;
    if(font) {
        uint32_t metric=far+font; /* font: offset of the TEXTMETRIC16 after the LOGFONT16 record */
        words[2]=(uint16_t)(metric>>16);words[3]=(uint16_t)metric;words[4]=(uint16_t)type;
        words[5]=(uint16_t)(e->data>>16);words[6]=(uint16_t)e->data;count=7;
    }
    if(ok)ok=c->ops.invoke_words(c->opaque,e->procedure,0,words,count,1,&result);
    if(far)c->ops.free_temporary(c->opaque,far);
    w16ui_cancel(c,&scope);
    if(!ok || c->dying){e->failed=1;return 0;}
    return (int16_t)result;
}
static int W32API enum_font(const struct ui_logfont *font,const struct ui_textmetric *metric,unsigned type,intptr_t parameter) {
    struct enumeration *e=(void *)parameter;
    uint8_t bytes[sizeof(struct w16_logfont)+sizeof(struct w16_textmetric)];
    w16ui_font16(font,(struct w16_logfont *)bytes);
    w16ui_metric16(metric,(struct w16_textmetric *)(bytes+sizeof(struct w16_logfont)));
    return callback(e,bytes,sizeof(bytes),sizeof(struct w16_logfont),type);
}
/* fx-inst-win16: GDI.330 EnumFontFamilies16 (Wine 10.0 gdi.exe16/gdi.c
 * EnumFontFamilies16 -> EnumFontFamiliesEx16 -> enum_font_callback): the
 * procedure gets an ENUMLOGFONTEX16 (LOGFONT16, elfFullName[64],
 * elfStyle[32], elfScript[32]) and a NEWTEXTMETRICEX16 (TEXTMETRIC16,
 * ntmFlags, ntmSizeEM, ntmCellHeight, ntmAvgWidth, FONTSIGNATURE). The
 * native enumeration gives LOGFONTA/TEXTMETRICA: the full name is the face
 * name and the style and script stay empty. */
#define ENUMLOGFONTEX16_BYTES (sizeof(struct w16_logfont)+64u+32u+32u)
static int W32API enum_family(const struct ui_logfont *font,const struct ui_textmetric *metric,unsigned type,intptr_t parameter) {
    struct enumeration *e=(void *)parameter;
    uint8_t bytes[ENUMLOGFONTEX16_BYTES+sizeof(struct w16_textmetric)+10u+24u]={0};
    w16ui_font16(font,(struct w16_logfont *)bytes);
    for(unsigned n=0;n<32 && font->face[n];n++)bytes[sizeof(struct w16_logfont)+n]=(uint8_t)font->face[n];
    w16ui_metric16(metric,(struct w16_textmetric *)(bytes+ENUMLOGFONTEX16_BYTES));
    return callback(e,bytes,sizeof(bytes),ENUMLOGFONTEX16_BYTES,type);
}
static int W32API enum_object(const void *object,intptr_t parameter) {
    struct enumeration *e=(void *)parameter;
    if(e->object==1) {
        const struct {uint32_t style;POINT width;uint32_t color;} *n=object;
        struct w16_logpen g={n->style,n->width.x,n->width.y,n->color};
        return callback(e,&g,sizeof(g),0,0);
    }
    const struct {uint32_t style,color;uintptr_t hatch;} *n=object;
    uint16_t hatch=(uint16_t)n->hatch;
    if(n->style==3 && !w16ui_handle16(e->ui,W16UI_GDI,n->hatch,&hatch)){e->failed=1;return 0;}
    struct w16_logbrush g={n->style,n->color,(int16_t)hatch};
    return callback(e,&g,sizeof(g),0,0);
}
int w16ui_gdi_extra(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,
                       struct w16ui_scope *s,uintptr_t *out) {
    uintptr_t native=0;
    if(e->ordinal==381) {
        uintptr_t procedure=0;
        if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&native) ||
            !w16ui_callback32_as(c,a[1],0,W16UI_PROC_ABORT,&procedure))return 0;
        uintptr_t address=c->ops.resolve(c->opaque,"gdi32.dll","SetAbortProc");
        if(!address)return w16ui_fail(c,127,"win16-gdi-native-export-missing");
        typedef int (W32API *fn)(uint32_t,int(W32API *)(uint32_t,int));
        *out=(uint16_t)((fn)address)((uint32_t)native,(void *)procedure);return 1;
    }
    if(e->ordinal==330) {
        if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&native))return 0;
        if(!a[2] || !c->ops.invoke_words)return w16ui_fail(c,487,"win16-gdi-enumeration-procedure");
        const char *family=a[1]?w16ui_scope_string(c,s,a[1],0):0;if(a[1] && !family)return 0;
        if(family && !family[0]){*out=1;return 1;}       /* Wine: an empty family enumerates nothing */
        struct enumeration state={c,a[2],a[3],0,0};
        uintptr_t address=c->ops.resolve(c->opaque,"gdi32.dll","EnumFontFamiliesA");
        if(!address)return w16ui_fail(c,127,"win16-gdi-native-export-missing");
        typedef int (W32API *fn)(uint32_t,const char *,int(W32API *)(const struct ui_logfont *,const struct ui_textmetric *,unsigned,intptr_t),intptr_t);
        *out=(uint16_t)((fn)address)((uint32_t)native,family,enum_family,(intptr_t)&state);
        return !state.failed;
    }
    if(e->ordinal==70 || e->ordinal==71) {
        if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&native))return 0;
        struct enumeration state={c,a[2],a[3],a[1],0};
        const char *symbol=e->ordinal==70?"EnumFontsA":"EnumObjects";
        uintptr_t address=c->ops.resolve(c->opaque,"gdi32.dll",symbol);
        if(!address)return w16ui_fail(c,127,"win16-gdi-native-export-missing");
        if(!a[2] || !c->ops.invoke_words)return w16ui_fail(c,487,"win16-gdi-enumeration-procedure");
        if(e->ordinal==70) {
            const char *name=w16ui_scope_string(c,s,a[1],0);if(a[1] && !name)return 0;
            typedef int (W32API *fn)(uint32_t,const char *,int(W32API *)(const struct ui_logfont *,const struct ui_textmetric *,unsigned,intptr_t),intptr_t);
            *out=(uint16_t)((fn)address)((uint32_t)native,name,enum_font,(intptr_t)&state);
        } else {
            if(a[1]!=1 && a[1]!=2)return w16ui_fail(c,87,"win16-enumerate-object-type");
            typedef int (W32API *fn)(uint32_t,int,int(W32API *)(const void *,intptr_t),intptr_t);
            *out=(uint16_t)((fn)address)((uint32_t)native,a[1],enum_object,(intptr_t)&state);
        }
        return !state.failed;
    }
    if(e->ordinal==36 || e->ordinal==37 || e->ordinal==63) {
        unsigned index=e->ordinal==63?0:1,count=(uint16_t)a[index+1];
        if(count>8191 || count*4>65536u-(a[index]&65535))return w16ui_fail(c,87,"win16-point-array-count");
        POINT *points=w16ui_scope_block(c,s,count*sizeof(*points));
        if(!points)return 0;
        for(unsigned i=0;i<count;i++) {
            struct w16_point g;if(!w16ui_read(c,a[index]+i*sizeof(g),&g,sizeof(g)))return 0;
            points[i]=(POINT){g.x,g.y};
        }
        const char *symbol=e->ordinal==63?"CreatePolygonRgn":e->ordinal==36?"Polygon":"Polyline";
        uintptr_t address=c->ops.resolve(c->opaque,"gdi32.dll",symbol);
        if(!address)return w16ui_fail(c,127,"win16-gdi-native-export-missing");
        if(e->ordinal==63) {
            typedef uint32_t (W32API *fn)(const POINT *,int,int);uint16_t guest;
            if(!w16ui_handle16(c,W16UI_GDI,((fn)address)(points,count,a[2]),&guest))return 0;
            *out=guest;
        } else {
            if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&native))return 0;
            typedef int (W32API *fn)(uint32_t,const POINT *,int);
            *out=((fn)address)((uint32_t)native,points,count);
        }
        return 1;
    }
    if(e->ordinal==360 || e->ordinal==363 || e->ordinal==364) {
        unsigned count=a[2],bytes=0;uint8_t *data;uintptr_t address;
        if(e->ordinal==360) {
            uint16_t header[2];if(!w16ui_read(c,a[0],header,4))return 0;
            if(header[0]!=0x300 || header[1]>16382)return w16ui_fail(c,87,"win16-palette-header");
            count=header[1];bytes=4+count*4;data=w16ui_scope_block(c,s,bytes);
            if(!data || !w16ui_read(c,a[0],data,bytes))return 0;
            address=c->ops.resolve(c->opaque,"gdi32.dll","CreatePalette");
            if(!address)return w16ui_fail(c,127,"win16-gdi-native-export-missing");
            typedef uint32_t (W32API *fn)(const void *);uint16_t guest;
            if(!w16ui_handle16(c,W16UI_GDI,((fn)address)(data),&guest))return 0;
            *out=guest;return 1;
        }
        if(count>16384 || !w16ui_handle32(c,W16UI_GDI,(uint16_t)a[0],&native))return w16ui_fail(c,87,"win16-palette-count");
        bytes=count*4;data=w16ui_scope_block(c,s,bytes);
        if(!data || (e->ordinal==364 && !w16ui_read(c,a[3],data,bytes)))return 0;
        address=c->ops.resolve(c->opaque,"gdi32.dll",e->ordinal==363?"GetPaletteEntries":"SetPaletteEntries");
        if(!address)return w16ui_fail(c,127,"win16-gdi-native-export-missing");
        typedef unsigned (W32API *fn)(uint32_t,unsigned,unsigned,void *);
        *out=((fn)address)((uint32_t)native,a[1],count,data);
        return e->ordinal!=363 || (*out<=count && w16ui_write(c,a[3],data,(uint32_t)*out*4));
    }
    return w16ui_fail(c,50,"win16-gdi-export");
}
