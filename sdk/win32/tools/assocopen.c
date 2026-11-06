/* Native shell -> shared Win32 ShellExecute association handoff.
 * The native process never receives the Win32 message-gate authority.
 * SPDX-License-Identifier: MIT */
#include <w32/shell.h>
extern char *W32API GetCommandLineA(void);
extern void W32API ExitProcess(unsigned int) __attribute__((noreturn));
extern BOOL W32API ShellExecuteExA(SHELL_EXECUTE *);
static const char *word(const char *p,char *out,unsigned cap) {
    while(*p==' ' || *p=='\t')p++;
    int quoted=*p=='"';if(quoted)p++;
    unsigned n=0;
    while(*p && (quoted?*p!='"':*p!=' ' && *p!='\t')) {
        if(n+1>=cap)return 0;
        out[n++]=*p++;
    }
    if(quoted && *p++!='"')return 0;
    out[n]=0;return p;
}
void W32API entry(void) {
    char image[260],native[260],verb[64],file[264];
    const char *p=word(GetCommandLineA(),image,sizeof(image));
    if(!p || !(p=word(p,native,sizeof(native))) || !(p=word(p,verb,sizeof(verb))))ExitProcess(87);
    while(*p==' ' || *p=='\t')p++;
    if(*p || native[0]!='/')ExitProcess(87);
    unsigned at=0,skip=0;
    if(native[0]=='/' && native[1]=='m' && native[2]=='n' && native[3]=='t' && native[4]=='/' &&
       native[5]>='a' && native[5]<='z' && native[6]=='/') {
        file[at++]=(char)(native[5]-32);file[at++]=':';skip=6;
    } else {file[at++]='C';file[at++]=':';}
    for(unsigned i=skip;native[i];i++) {
        if(at+1>=sizeof(file))ExitProcess(206);
        file[at++]=native[i]=='/'?'\\':native[i];
    }
    file[at]=0;
    SHELL_EXECUTE a={.size=sizeof(a),.file=file,.verb=verb[0]?verb:0,.show=1};
    if(!ShellExecuteExA(&a)) {
        MessageBoxA(0,"The program could not complete the file's DDE action.","Open document",0x10);
        ExitProcess(GetLastError()?GetLastError():1156);
    }
    ExitProcess(0);
}
