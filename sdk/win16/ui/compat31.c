/* fx-is5win16: USER and GDI exports that Windows 3.1 setup stubs import
 * (the InstallShield 5 16-bit SETUP.EXE, its _SETUP.DLL and _ISDEL.EXE;
 * docs/validation/fx-is5win16.md). Each one follows Wine 10.0's 16-bit
 * module (dlls/user.exe16/user.c, message.c, window.c; dlls/gdi.exe16/
 * gdi.c): 16-bit records are widened to the native USER32/GDI32 call and
 * written back the way Wine writes them. No raw segmented pointer reaches
 * the native side; every guest copy is bounded by its segment.
 * SPDX-License-Identifier: MIT */
#include "internal.h"

static int handle(struct w16ui *c,unsigned kind,uint32_t value,uintptr_t *native) {
    if(kind==W16UI_WINDOW)return w16ui_window32(c,(uint16_t)value,native);
    return w16ui_handle32(c,kind,(uint16_t)value,native);
}
#define NATIVE(dll,symbol,ret,params) \
    uintptr_t address=c->ops.resolve(c->opaque,dll,symbol); \
    if(!address)return w16ui_fail(c,127,"win16-native-export-missing"); \
    typedef ret (W32API *function) params; function call=(function)address
/* RECT16 <-> RECT, as Wine's DrawText16/ExtTextOut16 copy the fields. */
static int rect32(struct w16ui *c,uint32_t p,RECT *r) {
    int16_t g[4];if(!w16ui_read(c,p,g,sizeof(g)))return 0;
    r->left=g[0];r->top=g[1];r->right=g[2];r->bottom=g[3];return 1;
}
static int rect16(struct w16ui *c,uint32_t p,const RECT *r) {
    int16_t g[4]={(int16_t)r->left,(int16_t)r->top,(int16_t)r->right,(int16_t)r->bottom};
    return w16ui_write(c,p,g,sizeof(g));
}
/* A counted guest string: `count` bytes, or up to the NUL when count is
 * -1 (DrawText16 passes the count through to DrawTextA). */
static const char *counted(struct w16ui *c,struct w16ui_scope *s,uint32_t p,int count) {
    if(count<0)return w16ui_scope_string(c,s,p,0);
    if((uint32_t)count>65536u-(p&65535u)){w16ui_fail(c,487,"win16-text-count");return 0;}
    char *text=w16ui_scope_block(c,s,(uint32_t)count+1);
    if(!text || (count && !w16ui_read(c,p,text,(uint32_t)count)))return 0;
    text[count]=0;return text;
}
static int empty16(const int16_t *r){return r[0]>=r[2] || r[1]>=r[3];}
/* USER.373 SubtractRect16 (Wine 10.0 user.c), on the 16-bit records. */
static int subtract16(int16_t *dest,const int16_t *src1,const int16_t *src2) {
    if(empty16(src1)){dest[0]=dest[1]=dest[2]=dest[3]=0;return 0;}
    for(unsigned n=0;n<4;n++)dest[n]=src1[n];
    int16_t tmp[4];
    if(empty16(src1) || empty16(src2) || src1[0]>=src2[2] || src2[0]>=src1[2] || src1[1]>=src2[3] || src2[1]>=src1[3])return 1;
    tmp[0]=src1[0]>src2[0]?src1[0]:src2[0];tmp[2]=src1[2]<src2[2]?src1[2]:src2[2];
    tmp[1]=src1[1]>src2[1]?src1[1]:src2[1];tmp[3]=src1[3]<src2[3]?src1[3]:src2[3];
    if(tmp[0]==dest[0] && tmp[1]==dest[1] && tmp[2]==dest[2] && tmp[3]==dest[3]) {
        dest[0]=dest[1]=dest[2]=dest[3]=0;return 0;
    }
    if(tmp[1]==dest[1] && tmp[3]==dest[3]) {
        if(tmp[0]==dest[0])dest[0]=tmp[2];
        else if(tmp[2]==dest[2])dest[2]=tmp[0];
    } else if(tmp[0]==dest[0] && tmp[2]==dest[2]) {
        if(tmp[1]==dest[1])dest[1]=tmp[3];
        else if(tmp[3]==dest[3])dest[3]=tmp[1];
    }
    return 1;
}
struct placement32 {uint32_t length,flags,show;POINT minimum,maximum;RECT normal;};
static int text_case(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    int upper=e->ordinal==431 || e->ordinal==437;
    if(e->ordinal==431 || e->ordinal==432) {
        /* AnsiUpper16/AnsiLower16: a high word of 0 converts one character
         * (CharUpperA semantics), otherwise the string in place. */
        if(!(a[0]>>16)) {
            NATIVE("user32.dll",upper?"CharUpperA":"CharLowerA",char *,(char *));
            *out=(uint32_t)(uintptr_t)call((char *)(uintptr_t)(a[0]&0xffffu))&0xffffu;return 1;
        }
        char *text=w16ui_scope_string(c,s,a[0],0);if(!text)return 0;
        uint32_t n=0;while(text[n])n++;
        NATIVE("user32.dll",upper?"CharUpperBuffA":"CharLowerBuffA",uint32_t,(char *,uint32_t));
        call(text,n);if(n && !w16ui_write(c,a[0],text,n))return 0;
        *out=a[0];return 1;
    }
    /* AnsiUpperBuff16/AnsiLowerBuff16: a length of 0 means 65536 bytes;
     * the result is the length passed. The segment bounds the span. */
    uint32_t length=(uint16_t)a[1]?(uint16_t)a[1]:65536u;
    if(length>65536u-(a[0]&65535u))length=65536u-(a[0]&65535u);
    char *text=w16ui_scope_block(c,s,length);if(!text || !w16ui_read(c,a[0],text,length))return 0;
    NATIVE("user32.dll",upper?"CharUpperBuffA":"CharLowerBuffA",uint32_t,(char *,uint32_t));
    call(text,length);if(!w16ui_write(c,a[0],text,length))return 0;
    *out=(uint16_t)a[1];return 1;
}
static int text_step(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    if(e->ordinal==472) {
        /* AnsiNext16: current + (CharNextA(ptr) - ptr); a NUL does not advance. */
        char bytes[3]={0};uint32_t p=a[0];
        if(!w16ui_read(c,p,bytes,1))return 0;
        if(bytes[0] && (p&65535u)<65535u && !w16ui_read(c,p+1,bytes+1,1))return 0;
        NATIVE("user32.dll","CharNextA",char *,(const char *));
        *out=p+(uint32_t)(call(bytes)-bytes);return 1;
    }
    /* AnsiPrev16: current - (ptr - CharPrevA(start, ptr)), over the span of
     * the one segment both pointers name; at or before start it is start. */
    uint32_t start=a[0],current=a[1];
    if((start>>16)!=(current>>16) || (current&65535u)<=(start&65535u)){*out=(start>>16)==(current>>16)?start:current;return 1;}
    uint32_t n=(current&65535u)-(start&65535u);
    char *text=w16ui_scope_block(c,s,n+1);if(!text || !w16ui_read(c,start,text,n))return 0;text[n]=0;
    NATIVE("user32.dll","CharPrevA",char *,(const char *,const char *));
    *out=current-(uint32_t)((text+n)-call(text,text+n));return 1;
}
int w16ui_compat_owned(const struct w16ui_export *e) {
    static const uint16_t user[]={85,90,244,282,283,370,371,373,431,432,437,438,472,473},gdi[]={150,351,375};
    const uint16_t *list=e->module[0]=='U'?user:e->module[0]=='G' && e->module[1]=='D'?gdi:0;
    unsigned count=list==user?sizeof(user)/sizeof(*user):list?sizeof(gdi)/sizeof(*gdi):0;
    for(unsigned n=0;n<count;n++)if(list[n]==e->ordinal)return 1;
    return 0;
}
int w16ui_compat_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    uintptr_t window=0,dc=0,object=0;
    if(e->module[0]=='G') switch(e->ordinal) {
    case 150: { /* UnrealizeObject16: UnrealizeObject(HGDIOBJ_32(obj)). */
        if(!handle(c,W16UI_GDI,a[0],&object) || object>UINT32_MAX)return 0;
        NATIVE("gdi32.dll","UnrealizeObject",int,(uint32_t));*out=call((uint32_t)object)!=0;return 1;
    }
    case 351: { /* ExtTextOut16: RECT16 and INT16 widths widened for ExtTextOutA. */
        if(!handle(c,W16UI_DC,a[0],&dc) || dc>UINT32_MAX)return 0;
        uint32_t count=(uint16_t)a[6];RECT rect,*clip=0;
        if(a[4]){if(!rect32(c,a[4],&rect))return 0;clip=&rect;}
        const char *text=counted(c,s,a[5],(int)count);if(!text)return 0;
        int *dx=0;
        if(a[7] && count) {
            if(count*2u>65536u-(a[7]&65535u))return w16ui_fail(c,487,"win16-text-widths");
            int16_t *narrow=w16ui_scope_block(c,s,count*2u);dx=w16ui_scope_block(c,s,count*(uint32_t)sizeof(int));
            if(!narrow || !dx || !w16ui_read(c,a[7],narrow,count*2u))return 0;
            for(uint32_t n=0;n<count;n++)dx[n]=narrow[n];
        }
        NATIVE("gdi32.dll","ExtTextOutA",int,(uint32_t,int,int,unsigned,const RECT *,const char *,unsigned,const int *));
        *out=call((uint32_t)dc,(int16_t)a[1],(int16_t)a[2],(uint16_t)a[3],clip,text,count,dx)!=0;return 1;
    }
    case 375: { /* GetSystemPaletteEntries16: PALETTEENTRY is 4 bytes in both. */
        if(!handle(c,W16UI_DC,a[0],&dc) || dc>UINT32_MAX)return 0;
        uint32_t count=(uint16_t)a[2];uint8_t *entries=0;
        if(a[3]) {
            if(count*4u>65536u-(a[3]&65535u))return w16ui_fail(c,487,"win16-palette-range");
            entries=w16ui_scope_block(c,s,count*4u+4u);if(!entries)return 0;
        }
        NATIVE("gdi32.dll","GetSystemPaletteEntries",unsigned,(uint32_t,unsigned,unsigned,void *));
        unsigned n=call((uint32_t)dc,(uint16_t)a[1],count,entries);
        if(entries && n>count)n=count;
        if(entries && n && !w16ui_write(c,a[3],entries,n*4u))return 0;
        *out=(uint16_t)n;return 1;
    }
    default:return w16ui_fail(c,50,"win16-special-export-unimplemented");
    }
    switch(e->ordinal) {
    case 85: { /* DrawText16 (user.c). */
        if(!handle(c,W16UI_DC,a[0],&dc))return 0;
        int count=(int16_t)a[2];const char *text=counted(c,s,a[1],count);if(!text)return 0;
        RECT rect,*area=0;if(a[3]){if(!rect32(c,a[3],&rect))return 0;area=&rect;}
        NATIVE("user32.dll","DrawTextA",int,(HDC,const char *,int,RECT *,unsigned));
        int value=call((HDC)dc,text,count,area,(uint16_t)a[4]);
        if(area && !rect16(c,a[3],area))return 0;
        *out=(uint16_t)(int16_t)value;return 1;
    }
    case 90: { /* IsDialogMessage16 (message.c). */
        struct w16_msg guest;MSG native;
        if(!handle(c,W16UI_WINDOW,a[0],&window) || !w16ui_read(c,a[1],&guest,sizeof(guest)) ||
           !w16ui_record32(c,W16UI_MSG,&guest,&native))return 0;
        if(guest.message==0x100 || guest.message==0x102 || guest.message==0x106) { /* WM_KEYDOWN, WM_CHAR, WM_SYSCHAR */
            NATIVE("user32.dll","IsDialogMessageA",BOOL,(HWND,MSG *));*out=call((HWND)window,&native)!=0;return 1;
        }
        if((HWND)window!=native.hwnd) {
            NATIVE("user32.dll","IsChild",BOOL,(HWND,HWND));
            if(!call((HWND)window,native.hwnd)){*out=0;return 1;}
        }
        {NATIVE("user32.dll","TranslateMessage",BOOL,(const MSG *));call(&native);}
        uint32_t value;if(!w16ui_dispatch(c,&guest,&value))return 0;
        *out=1;return 1;
    }
    case 244: { /* EqualRect16: field compare of the two RECT16s. */
        int16_t x[4],y[4];if(!w16ui_read(c,a[0],x,8) || !w16ui_read(c,a[1],y,8))return 0;
        *out=x[0]==y[0] && x[1]==y[1] && x[2]==y[2] && x[3]==y[3];return 1;
    }
    case 373: {
        int16_t dest[4],x[4],y[4];
        if(!w16ui_read(c,a[1],x,8) || !w16ui_read(c,a[2],y,8))return 0;
        *out=(uint32_t)subtract16(dest,x,y);return w16ui_write(c,a[0],dest,8);
    }
    case 282: { /* SelectPalette16: GDI32 SelectPalette (HPALETTE_16 of the old). */
        uint16_t old;
        if(!handle(c,W16UI_DC,a[0],&dc) || !handle(c,W16UI_GDI,a[1],&object) || dc>UINT32_MAX || object>UINT32_MAX)return 0;
        NATIVE("gdi32.dll","SelectPalette",uint32_t,(uint32_t,uint32_t,int));
        uint32_t previous=call((uint32_t)dc,(uint32_t)object,(uint16_t)a[2]!=0);
        if(!previous){*out=0;return 1;}
        if(!w16ui_handle16(c,W16UI_GDI,previous,&old))return 0;
        *out=old;return 1;
    }
    case 283: { /* RealizePalette16 (Wine: UserRealizePalette, the GDI call). */
        if(!handle(c,W16UI_DC,a[0],&dc) || dc>UINT32_MAX)return 0;
        NATIVE("gdi32.dll","RealizePalette",unsigned,(uint32_t));*out=(uint16_t)call((uint32_t)dc);return 1;
    }
    case 370: case 371: { /* Get/SetWindowPlacement16 (window.c), WINDOWPLACEMENT16 is 22 bytes. */
        if(!handle(c,W16UI_WINDOW,a[0],&window))return 0;
        struct placement32 p={sizeof(p),0,0,{0,0},{0,0},{0,0,0,0}};int16_t g[11];
        if(e->ordinal==371) {
            if(!a[1]){*out=0;return 1;}
            if(!w16ui_read(c,a[1],g,sizeof(g)))return 0;
            p.flags=(uint16_t)g[1];p.show=(uint16_t)g[2];p.minimum.x=g[3];p.minimum.y=g[4];p.maximum.x=g[5];p.maximum.y=g[6];
            p.normal.left=g[7];p.normal.top=g[8];p.normal.right=g[9];p.normal.bottom=g[10];
            NATIVE("user32.dll","SetWindowPlacement",BOOL,(HWND,const struct placement32 *));
            *out=call((HWND)window,&p)!=0;return 1;
        }
        NATIVE("user32.dll","GetWindowPlacement",BOOL,(HWND,struct placement32 *));
        if(!call((HWND)window,&p)){*out=0;return 1;}
        int16_t v[11]={22,(int16_t)p.flags,(int16_t)p.show,(int16_t)p.minimum.x,(int16_t)p.minimum.y,(int16_t)p.maximum.x,
            (int16_t)p.maximum.y,(int16_t)p.normal.left,(int16_t)p.normal.top,(int16_t)p.normal.right,(int16_t)p.normal.bottom};
        if(!w16ui_write(c,a[1],v,sizeof(v)))return 0;
        *out=1;return 1;
    }
    case 431: case 432: case 437: case 438:return text_case(c,e,a,s,out);
    case 472: case 473:return text_step(c,e,a,s,out);
    default:return w16ui_fail(c,50,"win16-special-export-unimplemented");
    }
}
