/* Real facade functions needed by the pinned ActiveScript hosts/engines.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
static DWORD error;
static struct w32_process_parameters parameters;
static struct w32_peb peb;
static struct w32_teb teb;
_Thread_local struct w32_teb *w32_model_teb = &teb;
void W32API SetLastError(DWORD value) { error=value; }
DWORD W32API GetLastError(void) { return error; }
extern int W32API FindStringOrdinal(DWORD,const WCHAR *,int,const WCHAR *,int,BOOL);
extern BOOL W32API IsDBCSLeadByteEx(DWORD,uint8_t);
extern BOOL W32API GetComputerNameW(WCHAR *,DWORD *);
extern int W32API IsTextUnicode(const void *,int,int *);
struct startup {
    DWORD size; void *reserved,*desktop,*title;
    DWORD x,y,width,height,chars_x,chars_y,fill,flags;
    uint16_t show,reserved_bytes; void *reserved2;
    HANDLE input,output,error;
};
extern void W32API GetStartupInfoW(struct startup *);
ULONG k32_wlen(const WCHAR *s) { ULONG n=0;while(s[n])n++;return n; }
int main(void) {
    const WCHAR source[]={'a','B','a','b',0,'b',0}, word[]={'a','b',0};
    assert(FindStringOrdinal(0x00400000,source,6,word,2,1)==0);
    assert(FindStringOrdinal(0x00800000,source,6,word,2,1)==2);
    assert(FindStringOrdinal(0x00400000,source,6,word,2,0)==2);
    assert(FindStringOrdinal(0x00100000,source,6,word,2,0)==-1 && !error);
    assert(FindStringOrdinal(0x00200000,source,4,word,2,1)==2);
    assert(FindStringOrdinal(0x00200000,source,6,word,2,1)==-1 && !error);
    assert(FindStringOrdinal(0x00400000,source,-1,source+4,0,0)==0);
    assert(FindStringOrdinal(0x00800000,source,-1,source+4,0,0)==4);
    const WCHAR zero[]={0,'b'};
    assert(FindStringOrdinal(0x00400000,source,6,zero,2,0)==4);
    assert(FindStringOrdinal(0,source,6,word,2,0)==2 && !error);
    assert(FindStringOrdinal(1,source,6,word,2,0)==-1 && error==1004);
    assert(FindStringOrdinal(0x00400000,0,6,word,2,0)==-1 && error==87);
    const WCHAR upper[]={0xc9,0}, lower[]={0xe9,0};
    assert(FindStringOrdinal(0x00400000,upper,1,lower,1,1)==0);
    for(unsigned c=0;c<256;c++) {
        assert(IsDBCSLeadByteEx(932,c)==((c>=0x81&&c<=0x9f)||(c>=0xe0&&c<=0xfc)));
        assert(IsDBCSLeadByteEx(936,c)==(c>=0x81&&c<=0xfe));
        assert(!IsDBCSLeadByteEx(1252,c));
    }
    assert(!IsDBCSLeadByteEx(123456,0xff) && error==87);
    WCHAR name[16];memset(name,0xa5,sizeof(name));DWORD n=7;
    assert(!GetComputerNameW(name,&n)&&n==8&&error==111&&name[0]==0xa5a5);
    assert(GetComputerNameW(name,&n)&&n==7&&name[0]=='C'&&name[6]=='S'&&!name[7]);
    assert(!GetComputerNameW(0,&n)&&error==87);
    const uint8_t utf16[]={0xff,0xfe,'a',0,'\n',0}, reverse[]={0xfe,0xff,0,'a'};
    int flags=8;assert(IsTextUnicode(utf16,sizeof(utf16),&flags)&&flags==8);
    flags=0xffff;assert(!IsTextUnicode(reverse,sizeof(reverse),&flags)&&(flags&0x80));
    flags=0xffff;assert(!IsTextUnicode(utf16,5,&flags)&&(flags&0x200));
    assert(!IsTextUnicode(0,0,0));
    peb.ProcessParameters=&parameters;teb.ProcessEnvironmentBlock=&peb;
    parameters.StartingX=31;parameters.WindowFlags=0x100;parameters.StandardInput=(void *)12;
    parameters.StandardOutput=(void *)13;parameters.StandardError=(void *)14;
    parameters.WindowTitle.Buffer=(WCHAR *)upper;parameters.DesktopInfo.Buffer=(WCHAR *)lower;
    struct startup startup;memset(&startup,0xa5,sizeof(startup));GetStartupInfoW(&startup);
    assert(startup.size==sizeof(startup)&&startup.x==31&&startup.flags==0x100);
    assert(startup.input==(void *)12&&startup.output==(void *)13&&startup.error==(void *)14);
    assert(startup.title==upper&&startup.desktop==lower&&!startup.reserved&&!startup.reserved2);
    GetStartupInfoW(0);
    puts("PASS WSH facade dependencies: ordinal search, DBCS, identity, Unicode, startup");
}
