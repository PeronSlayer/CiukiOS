/* Cross-consumer system ANSI oracle; no driver execution. SPDX-License-Identifier: MIT */
#include "sdk/private/system_ansi.h"
#include <w32/kernel32.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>
static DWORD error;
void W32API SetLastError(DWORD e) { error=e; }
DWORD W32API GetLastError(void) { return error; }
uint32_t w32_strlen(const char *s) { return s?(uint32_t)strlen(s):0; }
void w32_diag(const char *e,const char *m,const char *n) { (void)e;(void)m;(void)n; }
extern DWORD W32API GetACP(void);
static int ui;
int k32_ui_language_host(int system) { (void)system;return ui; }
static void put16(uint8_t *b,uint32_t c) { b[0]=(uint8_t)c;b[1]=(uint8_t)(c>>8); }
int main(void)
{
    /* Independent Windows byte->Unicode oracle, not a second production table. */
    static const uint16_t special[32]={
        0x20ac,0x81,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,
        0x2c6,0x2030,0x160,0x2039,0x152,0x8d,0x17d,0x8f,
        0x90,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,
        0x2dc,0x2122,0x161,0x203a,0x153,0x9d,0x17e,0x178};
    int inverse[65536];
    for(unsigned c=0;c<65536;c++) inverse[c]=-1;
    for(unsigned b=0;b<256;b++) inverse[b>=128 && b<160?special[b-128]:b]=(int)b;
    assert(ciuki_ansi_locale_page(0x0409)==1252 && ciuki_ansi_locale_page(0x0410)==1252);
    assert(!ciuki_ansi_locale_page(0x0411) && !ciuki_ansi_locale_page(0));
    for(ui=0;ui<2;ui++) assert(GetACP()==ciuki_system_ansi_page() && GetACP()==1252);
    for(uint32_t c=0;c<65536;c++) {
        uint8_t in[3],out[3]={0xcc,0xcc,0xcc};size_t produced=9,required=9;
        put16(in+1,c); /* deliberately unaligned input */
        enum ciuki_ansi_result status=ciuki_ansi_from_utf16(GetACP(),in+1,1,out+1,1,&produced,&required);
        if(c>=0xd800 && c<=0xdfff) assert(status==CIUKI_ANSI_INVALID);
        else if(inverse[c]<0) assert(status==CIUKI_ANSI_UNREPRESENTABLE);
        else {
            assert(status==CIUKI_ANSI_OK && produced==1 && required==1 && out[1]==inverse[c]);
            WCHAR w=(WCHAR)c,back=0;char byte=0;BOOL used=1;
            assert(WideCharToMultiByte(0,0,&w,1,&byte,1,0,&used)==1 && !used && (uint8_t)byte==out[1]);
            assert(MultiByteToWideChar(0,0,&byte,1,&back,1)==1 && back==w);
            continue;
        }
        assert(!produced && !required && out[0]==0xcc && out[1]==0xcc && out[2]==0xcc);
    }
    uint8_t in[8];put16(in,'A');put16(in+2,0);put16(in+4,0x20ac);put16(in+6,0xe8);
    uint8_t out[8];memset(out,0xcc,sizeof(out));size_t produced,required;
    assert(ciuki_ansi_from_utf16(1252,in,4,0,0,&produced,&required)==CIUKI_ANSI_OK && !produced && required==4);
    for(size_t n=0;n<4;n++) {
        assert(ciuki_ansi_from_utf16(1252,in,4,out,n,&produced,&required)==CIUKI_ANSI_SHORT);
        assert(!produced && required==4);
        for(unsigned i=0;i<8;i++) assert(out[i]==0xcc);
    }
    assert(ciuki_ansi_from_utf16(1252,in,4,out,4,&produced,&required)==CIUKI_ANSI_OK);
    assert(produced==4 && required==4 && !memcmp(out,"A\0\200\350",4) && out[4]==0xcc);
    assert(ciuki_ansi_from_utf16(1252,in,4,in+1,4,&produced,&required)==CIUKI_ANSI_INVALID);
    assert(ciuki_ansi_from_utf16(1252,0,1,out,8,&produced,&required)==CIUKI_ANSI_INVALID);
    assert(ciuki_ansi_from_utf16(1252,in,1,0,1,&produced,&required)==CIUKI_ANSI_INVALID);
    assert(ciuki_ansi_from_utf16(1252,in,SIZE_MAX,out,8,&produced,&required)==CIUKI_ANSI_INVALID);
    assert(ciuki_ansi_from_utf16(1252,(void *)(UINTPTR_MAX-1),2,out,8,&produced,&required)==CIUKI_ANSI_INVALID);
    assert(ciuki_ansi_from_utf16(1252,in,1,(void *)(UINTPTR_MAX-1),8,&produced,&required)==CIUKI_ANSI_INVALID);
    assert(ciuki_ansi_from_utf16(932,in,1,out,8,&produced,&required)==CIUKI_ANSI_UNSUPPORTED);
    assert(ciuki_ansi_from_utf16(1252,0,0,0,0,&produced,&required)==CIUKI_ANSI_OK && !produced && !required);
    put16(in,0xd83d);put16(in+2,0xde00);
    assert(ciuki_ansi_from_utf16(1252,in,2,out,8,&produced,&required)==CIUKI_ANSI_UNREPRESENTABLE);
    put16(in+4,0xd800);
    assert(ciuki_ansi_from_utf16(1252,in,3,out,8,&produced,&required)==CIUKI_ANSI_INVALID);
    uint8_t bytes[256],wide_bytes[512],back_bytes[256];
    for(unsigned i=0;i<256;i++) bytes[i]=(uint8_t)i;
    memset(wide_bytes,0xcc,sizeof(wide_bytes));
    assert(ciuki_ansi_to_utf16(1252,bytes,256,NULL,0,&produced,&required)==CIUKI_ANSI_OK && !produced && required==512);
    assert(ciuki_ansi_to_utf16(1252,bytes,256,wide_bytes,511,&produced,&required)==CIUKI_ANSI_SHORT && !produced && required==512);
    for(unsigned i=0;i<512;i++) assert(wide_bytes[i]==0xcc);
    assert(ciuki_ansi_to_utf16(1252,bytes,256,wide_bytes,512,&produced,&required)==CIUKI_ANSI_OK && produced==512);
    assert(ciuki_ansi_from_utf16(1252,wide_bytes,256,back_bytes,256,&produced,&required)==CIUKI_ANSI_OK && !memcmp(bytes,back_bytes,256));
    assert(ciuki_ansi_to_utf16(1252,bytes,256,bytes,256,&produced,&required)==CIUKI_ANSI_INVALID);
    assert(ciuki_ansi_to_utf16(1252,NULL,1,wide_bytes,512,&produced,&required)==CIUKI_ANSI_INVALID);
    assert(ciuki_ansi_to_utf16(1252,bytes,SIZE_MAX,wide_bytes,512,&produced,&required)==CIUKI_ANSI_INVALID);
    assert(ciuki_ansi_to_utf16(1252,(void *)(UINTPTR_MAX-1),2,wide_bytes,512,&produced,&required)==CIUKI_ANSI_INVALID);
    assert(ciuki_ansi_to_utf16(1252,bytes,1,(void *)(UINTPTR_MAX-1),8,&produced,&required)==CIUKI_ANSI_INVALID);
    assert(ciuki_ansi_to_utf16(932,bytes,1,wide_bytes,512,&produced,&required)==CIUKI_ANSI_UNSUPPORTED);
    assert(ciuki_ansi_to_utf16(1252,NULL,0,NULL,0,&produced,&required)==CIUKI_ANSI_OK && !produced && !required);
    const char label[]="A\200\223\350";
    const char utf8[]="A\342\202\254\342\200\234\303\250";
    char display[16];
    for(size_t cap=0;cap<sizeof(display);cap++) {
        memset(display,0x7f,sizeof(display));size_t n=ciuki_ansi_label_utf8(label,sizeof(label),display,cap);
        if(!cap) { assert(!n && display[0]==0x7f);continue; }
        size_t expected=cap>9?9:cap>7?7:cap>4?4:cap>1?1:0;
        assert(n==expected && !memcmp(display,utf8,n) && !display[n] && display[cap]==0x7f);
    }
    assert(ciuki_ansi_label_utf8(label,2,display,sizeof(display))==4 && !strcmp(display,"A\342\202\254"));
    /* Public Win32 retains explicit replacement and short-buffer behavior. */
    WCHAR unrepresentable=0x100;BOOL used=0;char b=0;
    assert(WideCharToMultiByte(0,0,&unrepresentable,1,&b,1,0,&used)==1 && used && b=='?');
    WCHAR two[2]={'A','B'};
    assert(!WideCharToMultiByte(0,0,two,2,&b,1,0,&used) && b=='A' && error==122);
    puts("PASS system ANSI: 65536 UTF-16 units, 256 kernel32 round trips, bounds, atomic refusal, UI independence");
    return 0;
}
