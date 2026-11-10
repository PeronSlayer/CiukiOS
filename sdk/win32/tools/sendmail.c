/* SPDX-License-Identifier: MIT -- native Explorer -> installed Simple MAPI.
 * Private PE helper; no transport is substituted for the registered client. */
#include "sendmail_private.h"
extern HANDLE W32API LoadLibraryA(const char *);
extern DWORD W32API ExpandEnvironmentStringsA(const char *,char *,DWORD);
extern LONG W32API RegOpenKeyExA(DWORD,const char *,DWORD,DWORD,DWORD *);
extern LONG W32API RegQueryValueExA(DWORD,const char *,DWORD *,DWORD *,void *,DWORD *);
extern LONG W32API RegCloseKey(DWORD);
extern char *W32API GetCommandLineA(void);
extern void W32API ExitProcess(DWORD);
struct sm_context {
    char native[SM_PATH];
    char manifest[SM_PATH];
    char client[260];
    char key[768];
    char dll[SM_PATH];
    char expanded[SM_PATH];
    WCHAR wide[SM_PATH];
    struct sm_mapi_message message;
};
static unsigned sm_length(const char *s) { unsigned n=0;while(s[n])n++;return n; }
static void sm_copy(char *out,const char *in,unsigned n) { for(unsigned i=0;i<n;i++)out[i]=in[i]; }
static unsigned sm_equal(const char *a,const char *b,unsigned n) { while(n--)if(*a++!=*b++)return 0;return 1; }
static DWORD sm_u32(const unsigned char *p) { return p[0]|(DWORD)p[1]<<8|(DWORD)p[2]<<16|(DWORD)p[3]<<24; }
static DWORD sm_last(DWORD fallback) { DWORD e=GetLastError();return e?e:fallback; }
static DWORD sm_registry(DWORD root,const char *key,const char *value,char *out,DWORD cap,DWORD *type)
{
    DWORD h=0,n=cap,t=0;LONG error=RegOpenKeyExA(root,key,0,0x20019,&h);if(error)return (DWORD)error;
    error=RegQueryValueExA(h,value,0,&t,out,&n);LONG closed=RegCloseKey(h);if(error)return (DWORD)error;if(closed)return (DWORD)closed;
    if((t!=1 && t!=2) || !n || n>cap || out[n-1])return 13;
    for(DWORD i=0;i+1<n;i++)if(!out[i])return 13;
    if(type)*type=t;return 0;
}
static DWORD sm_provider(struct sm_context *c)
{
    const DWORD roots[]={0x80000001u,0x80000002u};DWORD error=2,type=0;unsigned found=0;
    for(unsigned i=0;i<2;i++) {
        error=sm_registry(roots[i],"Software\\Clients\\Mail","",c->client,sizeof(c->client),&type);
        if(error==2 || error==3 || (!error && !c->client[0]))continue;if(error)return error;found=1;break;
    }
    if(!found)return 2;
    unsigned n=sm_length(c->client);
    for(unsigned i=0;i<n;i++)if(c->client[i]=='/' || c->client[i]=='\\')return 13;
    static const char prefix[]="Software\\Clients\\Mail\\";
    sm_copy(c->key,prefix,sizeof(prefix)-1);sm_copy(c->key+sizeof(prefix)-1,c->client,n+1);
    for(unsigned i=0;i<2;i++) {
        error=sm_registry(roots[i],c->key,"DLLPath",c->dll,sizeof(c->dll),&type);
        if(error==2 || error==3)continue;if(error)return error;
        if(!c->dll[0])return 13;
        if(type==2) {
            DWORD used=ExpandEnvironmentStringsA(c->dll,c->expanded,sizeof(c->expanded));
            if(!used)return sm_last(13);if(used>sizeof(c->expanded))return 206;
            sm_copy(c->dll,c->expanded,used);
        }
        unsigned length=sm_length(c->dll);
        if(length<3 || !((c->dll[0]>='A' && c->dll[0]<='Z') || (c->dll[0]>='a' && c->dll[0]<='z')) || c->dll[1]!=':' || (c->dll[2]!='\\' && c->dll[2]!='/'))return 13;
        return 0;
    }
    return 126;
}
static int sm_utf8(const char *text,WCHAR *wide,unsigned cap)
{
    unsigned at=0;
    for(unsigned i=0;text[i];) {
        unsigned cp=(unsigned char)text[i++],extra=0,min=0;
        if(cp>=0xc2 && cp<=0xdf) { cp&=31;extra=1;min=0x80; }
        else if(cp>=0xe0 && cp<=0xef) { cp&=15;extra=2;min=0x800; }
        else if(cp>=0xf0 && cp<=0xf4) { cp&=7;extra=3;min=0x10000; }
        else if(cp>=0x80)return 0;
        for(unsigned j=0;j<extra;j++) { unsigned c=(unsigned char)text[i++];if((c&0xc0)!=0x80)return 0;cp=(cp<<6)|(c&63); }
        if((extra && cp<min) || cp>0x10ffff || (cp>=0xd800 && cp<=0xdfff))return 0;
        if(cp>=0x10000) { if(at+2>=cap)return 0;cp-=0x10000;wide[at++]=(WCHAR)(0xd800+(cp>>10));wide[at++]=(WCHAR)(0xdc00+(cp&1023)); }
        else { if(at+1>=cap)return 0;wide[at++]=(WCHAR)cp; }
    }
    wide[at++]=0;return (int)at;
}
static DWORD sm_dos(struct sm_context *c,const char *native,unsigned n,char *out)
{
    if(!n || n>=1040 || native[0]!='/')return 13;
    unsigned skip=0,at=0;char drive='C';
    if(n>=6 && sm_equal(native,"/mnt/",5) && (n==6 || native[6]=='/')) {
        char letter=native[5];if(letter>='A' && letter<='Z')letter=(char)(letter+32);
        if(letter>='a' && letter<='z') { if(letter=='c')return 13;drive=(char)(letter-32);skip=6; }
    }
    c->expanded[at++]=drive;c->expanded[at++]=':';
    unsigned component=skip+1;
    for(unsigned i=skip;i<n;i++) {
        unsigned char ch=(unsigned char)native[i];if(!ch || ch=='\\' || ch==':' || ch<32)return 13;
        if(ch=='/') {
            if(i>skip && (i==component || (i-component==1 && native[component]=='.') || (i-component==2 && native[component]=='.' && native[component+1]=='.')))return 13;
            component=i+1;
        }
        if(at+1>=SM_PATH)return 206;c->expanded[at++]=ch=='/'?'\\':(char)ch;
    }
    if(n>skip && (n==component || (n-component==1 && native[component]=='.') || (n-component==2 && native[component]=='.' && native[component+1]=='.')))return 13;
    if(n==skip)c->expanded[at++]='\\';c->expanded[at]=0;
    int wide=sm_utf8(c->expanded,c->wide,SM_PATH);if(!wide)return 1113;
    BOOL lossy=0;int used=WideCharToMultiByte(0,0x400,c->wide,wide,out,SM_PATH,0,&lossy);
    if(!used || lossy)return 1113;return 0;
}
static unsigned sm_prefix(const char *path,const char *prefix)
{
    unsigned i=0;
    for(;prefix[i];i++) { char ch=path[i];if(ch>='A' && ch<='Z')ch=(char)(ch+32);if(ch!=prefix[i])return 0; }
    return i;
}
/* fx-settings-save-2: Files writes the selection in the session's personal
 * directory, /Windows/Profiles/<name>/Settings (apps/desktop/personal_dir.h
 * desk_session_handoff), or the machine folder of a profile-less session. */
static int sm_manifest_name(const char *path)
{
    unsigned i=sm_prefix(path,"/system/settings/selection-");
    if(!i) {
        unsigned at=sm_prefix(path,"/windows/profiles/"),name=at;
        if(!at)return 0;
        while(path[at] && path[at]!='/')at++;
        if(at==name || (at-name==1 && path[name]=='.') || (at-name==2 && path[name]=='.' && path[name+1]=='.'))return 0;
        unsigned tail=sm_prefix(path+at,"/settings/selection-");if(!tail)return 0;
        i=at+tail;
    }
    unsigned digits=0;while(path[i]>='0' && path[i]<='9') { i++;if(++digits>10)return 0; }
    return digits && sm_length(path+i)==4 && sm_equal(path+i,".dat",4);
}
DWORD sendmail_run(const char *manifest,DWORD *mapi_error)
{
    *mapi_error=0;if(!manifest || !sm_manifest_name(manifest))return 87;
    HANDLE heap=GetProcessHeap();struct sm_context *c=HeapAlloc(heap,8,sizeof(*c));
    if(!c) {
        /* The validated selection name (a profile name included) fits here, so even allocation
         * failure can remove the sender's private handoff file. */
        char cleanup[300];unsigned at=0;cleanup[at++]='C';cleanup[at++]=':';
        for(unsigned i=0;manifest[i] && at+1<sizeof(cleanup);i++)cleanup[at++]=manifest[i]=='/'?'\\':manifest[i];
        cleanup[at]=0;DeleteFileA(cleanup);return 8;
    }
    DWORD error=sm_dos(c,manifest,sm_length(manifest),c->manifest),count=0;
    unsigned char *data=0;struct sm_mapi_file *files=0;char *paths=0;HANDLE input=K32_INVALID,module=0;unsigned removed=0;
    if(error)goto done;
    input=CreateFileA(c->manifest,0x80000000u,1,0,3,0,0);if(input==K32_INVALID) { error=sm_last(2);goto done; }
    DWORD high=0,size=GetFileSize(input,&high);if(high || size<12 || size>SM_MANIFEST_MAX) { error=13;goto done; }
    data=HeapAlloc(heap,0,size);if(!data) { error=8;goto done; }
    for(DWORD at=0;at<size;) {
        DWORD got=0;if(!ReadFile(input,data+at,size-at,&got,0)) { error=sm_last(30);goto done; }
        if(!got || got>size-at) { error=13;goto done; }at+=got;
    }
    if(!CloseHandle(input)) { input=K32_INVALID;error=sm_last(6);goto done; }input=K32_INVALID;
    if(!DeleteFileA(c->manifest)) { error=sm_last(5);goto done; }removed=1;
    if(!sm_equal((const char *)data,"CIUKSEL1",8) || !(count=sm_u32(data+8)) || count>SM_COUNT) { error=13;goto done; }
    files=HeapAlloc(heap,8,count*sizeof(*files));paths=HeapAlloc(heap,0,count*SM_PATH);
    if(!files || !paths) { error=8;goto done; }
    DWORD at=12;
    for(DWORD i=0;i<count;i++) {
        if(size-at<4) { error=13;goto done; }DWORD n=sm_u32(data+at);at+=4;
        if(!n || n>=1040 || n>size-at) { error=13;goto done; }
        files[i].lpszPathName=paths+i*SM_PATH;
        error=sm_dos(c,(const char *)data+at,n,files[i].lpszPathName);if(error)goto done;
        at+=n;files[i].nPosition=0xffffffffu;
        char *name=files[i].lpszPathName;for(char *p=name;*p;p++)if(*p=='\\')name=p+1;files[i].lpszFileName=name;
        DWORD attrs=GetFileAttributesA(files[i].lpszPathName);if(attrs==0xffffffffu) { error=sm_last(2);goto done; }
        if(attrs&16u) { error=267;goto done; }
    }
    if(at!=size) { error=13;goto done; }
    error=sm_provider(c);if(error)goto done;
    module=LoadLibraryA(c->dll);if(!module) { error=sm_last(126);goto done; }
    sm_mapi_send send=(sm_mapi_send)GetProcAddress(module,"MAPISendMail");if(!send) { error=sm_last(127);goto done; }
    c->message.lpszSubject="Files from CiukiOS";c->message.lpszNoteText="Please see the attached files.";
    c->message.nFileCount=count;c->message.lpFiles=files;
    error=send(0,0,&c->message,SM_MAPI_DIALOG|SM_MAPI_LOGON_UI,0);*mapi_error=error?1u:0u;
 done:
    if(module)FreeLibrary(module);
    if(input!=K32_INVALID)CloseHandle(input);
    if(!removed && c->manifest[0]) { if(!DeleteFileA(c->manifest) && !error)error=sm_last(5); }
    if(paths)HeapFree(heap,0,paths);if(files)HeapFree(heap,0,files);if(data)HeapFree(heap,0,data);HeapFree(heap,0,c);
    return error;
}
const char *sendmail_error(DWORD error,DWORD mapi)
{
    if(mapi) {
        switch(error) {
        case 1:return "Mail composition was cancelled.";
        case 3:return "The mail client could not log on.";
        case 5:return "The mail client has insufficient memory.";
        case 11:return "The mail client could not find an attachment.";
        case 12:return "The mail client could not open an attachment.";
        case 26:return "The registered mail client does not support this Simple MAPI operation.";
        case 28:return "An attachment is too large for the mail client.";
        default:return "The registered mail client could not prepare the message. No delivery is claimed.";
        }
    }
    switch(error) {
    case 2:case 3:return "The selection file, an attachment, or the registered default mail client is unavailable.";
    case 5:return "Access was denied to the selection file, an attachment, or the mail-client registration.";
    case 8:return "There is not enough memory to prepare the mail attachments.";
    case 13:case 87:return "The mail selection or mail-client registration is invalid.";
    case 126:return "The registered Simple MAPI provider DLL could not be loaded.";
    case 127:return "The registered mail client does not export MAPISendMail.";
    case 206:return "A mail-client or attachment path is too long.";
    case 267:return "A folder cannot be attached as a Simple MAPI data file.";
    case 1113:return "An attachment filename cannot be represented in the mail client's ANSI character set.";
    default:return "Windows could not prepare the mail attachments.";
    }
}
#ifndef SENDMAIL_HOST
static const char *sm_word(const char *p,char *out,unsigned cap)
{
    while(*p==' ' || *p=='\t')p++;unsigned quoted=*p=='"';if(quoted)p++;unsigned at=0;
    while(*p && (quoted?*p!='"':*p!=' ' && *p!='\t')) { if(at+1>=cap)return 0;out[at++]=*p++; }
    if(quoted && *p++!='"')return 0;out[at]=0;return p;
}
void W32API entry(void)
{
    char image[260],manifest[80];
    const char *tail=sm_word(GetCommandLineA(),image,sizeof(image));
    DWORD error=87,mapi=0;
    if(tail && (tail=sm_word(tail,manifest,sizeof(manifest)))) {
        while(*tail==' ' || *tail=='\t')tail++;if(!*tail)error=sendmail_run(manifest,&mapi);
    }
    if(error && !(mapi && error==1))MessageBoxA(0,sendmail_error(error,mapi),"Mail Recipient",0x10);
    ExitProcess(error);
}
#endif
