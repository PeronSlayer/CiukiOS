/* USER/KERNEL OEM agreement, with both production conversion units.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <w32/kernel32.h>
#include "../../../../sdk/win32/user32/unicode.h"
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"OEM:%d: %s\n",__LINE__,#c); exit(1); } } while (0)
static int italian;
static DWORD error;
int k32_ui_language_host(int system) { CHECK(system==1); return italian; }
void W32API SetLastError(DWORD e) { error=e; }
DWORD W32API GetLastError(void) { return error; }
BOOL u32_fail(DWORD e) { SetLastError(e); return 0; }
unsigned u32_scalar(uint8_t c) {
    WCHAR out; CHECK(MultiByteToWideChar(1252,0,(const char *)&c,1,&out,1)==1); return out;
}
int u32_ansi(unsigned c) {
    WCHAR in=(WCHAR)c; char out;
    CHECK(WideCharToMultiByte(1252,0,&in,1,&out,1,0,0)==1); return (uint8_t)out;
}
void w32_diag(const char *a,const char *b,const char *c) { (void)a; (void)b; (void)c; }
DWORD W32API GetOEMCP(void);
BOOL W32API CharToOemA(const char *,char *);
BOOL W32API CharToOemW(const WCHAR *,char *);
BOOL W32API CharToOemBuffA(const char *,char *,DWORD);
BOOL W32API CharToOemBuffW(const WCHAR *,char *,DWORD);
BOOL W32API OemToCharA(const char *,char *);
BOOL W32API OemToCharW(const char *,WCHAR *);
BOOL W32API OemToCharBuffA(const char *,char *,DWORD);
BOOL W32API OemToCharBuffW(const char *,WCHAR *,DWORD);
int main(void) {
    for (italian=0;italian<2;italian++) {
        CHECK(GetOEMCP()==(italian ? 850u : 437u));
        for (unsigned byte=1;byte<256;byte++) {
            char src[2]={(char)byte,0},a[3],oem[3]; WCHAR w[3],expected[2];
            CHECK(MultiByteToWideChar(1,0,src,2,expected,2)==2);
            CHECK(OemToCharW(src,w) && w[0]==expected[0] && !w[1]);
            w[1]=0x7777; CHECK(OemToCharBuffW(src,w,1) && w[0]==expected[0] && w[1]==0x7777);
            CHECK(CharToOemW(expected,oem) && !memcmp(oem,src,2));
            oem[1]='!'; CHECK(CharToOemBuffW(expected,oem,1) && oem[0]==src[0] && oem[1]=='!');
            char ansi[2]; CHECK(WideCharToMultiByte(1252,0,expected,2,ansi,2,0,0)==2);
            CHECK(OemToCharA(src,a) && !memcmp(a,ansi,2));
            a[1]='!'; CHECK(OemToCharBuffA(src,a,1) && a[0]==ansi[0] && a[1]=='!');
            WCHAR ansi_w[2]; char expected_oem[2];
            CHECK(MultiByteToWideChar(1252,0,ansi,2,ansi_w,2)==2);
            CHECK(WideCharToMultiByte(1,0,ansi_w,2,expected_oem,2,0,0)==2);
            CHECK(CharToOemA(ansi,a) && !memcmp(a,expected_oem,2));
            a[1]='!'; CHECK(CharToOemBuffA(ansi,a,1) && a[0]==expected_oem[0] && a[1]=='!');
            memcpy(a,src,2); CHECK(OemToCharA(a,a) && !memcmp(a,ansi,2));
            CHECK(CharToOemA(a,a) && !memcmp(a,expected_oem,2));
        }
        char embedded[3]={'A',0,(char)0xb7},converted[3]; WCHAR wide[3];
        CHECK(OemToCharBuffW(embedded,wide,3) && wide[2]==(italian ? 0xc0 : 0x2556));
        CHECK(CharToOemBuffW(wide,converted,3) && !memcmp(converted,embedded,3));
    }
    puts("PASS USER OEM: all eight APIs agree with KERNEL32 on 437/850, lengths, NUL and in-place ANSI");
    fflush(stdout);
}
