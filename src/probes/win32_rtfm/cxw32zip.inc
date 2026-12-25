/* Focused Windows 98 witnesses, not whole-library conformance.
 * Sources and limits: docs/validation/fx-cxw32zip.md.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
extern HANDLE W32API LoadLibraryA(const char *);
extern void *W32API GetProcAddress(HANDLE,const char *);
extern BOOL W32API FreeLibrary(HANDLE);
static void witness(const char *part,int ok)
{
    char line[128]="[rtfm] ";append(line,sizeof(line),mode_name);
    append(line,sizeof(line)," ");append(line,sizeof(line),part);
    append(line,sizeof(line),ok ? "=1\n":"=0\n");stderr_line(line);
}
#if RTFM_MODE == 16
static void run(void)
{
    mode_name="loader";
    HANDLE module=LoadLibraryA("kernel32.dll");
    DWORD (W32API *pid)(void)=module ? (DWORD(W32API *)(void))GetProcAddress(module,"GetCurrentProcessId"):0;
    int ok=pid && pid()==GetCurrentProcessId();
    report(0,!ok);witness("import",ok);
    ok=module && !GetProcAddress(module,"CiukiAreaMissingExport42");
    report(1,!ok);witness("missing",ok);
    ok=module && FreeLibrary(module);report(2,!ok);witness("release",ok);
}
#elif RTFM_MODE == 17
extern HANDLE W32API GetStdHandle(DWORD);
extern BOOL W32API GetConsoleMode(HANDLE,DWORD *);
extern BOOL W32API WriteConsoleA(HANDLE,const void *,DWORD,DWORD *,void *);
extern BOOL W32API ReadConsoleA(HANDLE,void *,DWORD,DWORD *,void *);
static void run(void)
{
    mode_name="console";
    HANDLE in=GetStdHandle((DWORD)-10),out=GetStdHandle((DWORD)-11);
    DWORD mode=0,n=0;
    int ok=GetConsoleMode(in,&mode) && (mode&2u) && GetConsoleMode(out,&mode);
    report(0,!ok);witness("handles",ok);
    static const char prompt[]="Console42: type ok and Enter\r\n";
    ok=WriteConsoleA(out,prompt,sizeof(prompt)-1,&n,0) && n==sizeof(prompt)-1;
    report(1,!ok);witness("output",ok);
    char text[16]={0};n=0;
    ok=ReadConsoleA(in,text,sizeof(text),&n,0) && n==4 && same(text,"ok\r\n",4);
    report(2,!ok);witness("input",ok);
}
#elif RTFM_MODE == 18
typedef intptr_t (W32API *cx_send)(HANDLE,UINT,WPARAM,LPARAM);
extern HANDLE W32API CreateWindowExA(DWORD,const char *,const char *,DWORD,int,int,int,int,HANDLE,HANDLE,HANDLE,void *);
extern BOOL W32API DestroyWindow(HANDLE);
extern intptr_t W32API SendMessageA(HANDLE,UINT,WPARAM,LPARAM);
static void run(void)
{
    mode_name="upper";
    HANDLE common=LoadLibraryA("comctl32.dll");
    void (W32API *init)(void)=common ? (void(W32API *)(void))GetProcAddress(common,"InitCommonControls"):0;
    if(init)init();
    HANDLE list=init ? CreateWindowExA(0,"SysListView32","",0,0,0,200,100,0,0,GetModuleHandleA(0),0):0;
    int ok=list && SendMessageA(list,0x1004u,0,0)==0; /* LVM_GETITEMCOUNT */
    if(list)ok=DestroyWindow(list) && ok;
    report(0,!ok);witness("listview",ok);
    HANDLE rich=LoadLibraryA("riched20.dll");
    HANDLE edit=rich ? CreateWindowExA(0,"RichEdit20A","",0,0,0,200,100,0,0,GetModuleHandleA(0),0):0;
    char text[32]={0};
    ok=edit && SendMessageA(edit,0xcu,0,(LPARAM)"Rich42") &&
        SendMessageA(edit,0xdu,sizeof(text),(LPARAM)text)==6 && same(text,"Rich42",7);
    if(edit)ok=DestroyWindow(edit) && ok;
    report(1,!ok);witness("richedit",ok);
    HANDLE shlwapi=LoadLibraryA("shlwapi.dll");
    char *(W32API *combine)(char *,const char *,const char *)=shlwapi ?
        (char *(W32API *)(char *,const char *,const char *))GetProcAddress(shlwapi,"PathCombineA"):0;
    char path[260]={0};
    ok=combine && combine(path,"C:\\Area42","child.txt")==path && equal(path,"C:\\Area42\\child.txt");
    report(2,!ok);witness("path",ok);
    if(shlwapi)report(3,!FreeLibrary(shlwapi));
    if(rich)report(3,!FreeLibrary(rich));
    if(common)report(3,!FreeLibrary(common));
}
#elif RTFM_MODE == 19
/* Private COM declarations: the public SDK ABI is unchanged. */
typedef int32_t cx_hr;
typedef struct {uint32_t a;uint16_t b,c;uint8_t d[8];} cx_guid;
typedef struct cx_obj {const void *const *vt;} cx_obj;
#define CX_CALL(o,n,type) ((type)((o)->vt[n]))
static const cx_guid cx_class={0x21401,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const cx_guid cx_link={0x214ee,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const cx_guid cx_persist={0x10b,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static void cx_release(cx_obj *p) {if(p)CX_CALL(p,2,DWORD(W32API *)(cx_obj *))(p);}
static void run(void)
{
    mode_name="links";
    HANDLE ole=LoadLibraryA("ole32.dll");
    cx_hr (W32API *init)(void *)=ole ? (cx_hr(W32API *)(void *))GetProcAddress(ole,"CoInitialize"):0;
    void (W32API *uninit)(void)=ole ? (void(W32API *)(void))GetProcAddress(ole,"CoUninitialize"):0;
    cx_hr (W32API *create)(const cx_guid *,void *,DWORD,const cx_guid *,void **)=ole ?
        (cx_hr(W32API *)(const cx_guid *,void *,DWORD,const cx_guid *,void **))GetProcAddress(ole,"CoCreateInstance"):0;
    int initialized=init && uninit && init(0)>=0;
    cx_obj *link=0,*persist=0,*copy=0,*load=0;
    int ok=initialized && create && create(&cx_class,0,1,&cx_link,(void **)&link)==0 && link;
    report(0,!ok);witness("com",ok);
    char path[260],icon[260];scratch_path(path,sizeof(path),"roundtrip.lnk");
    uint16_t wide[260];unsigned i=0;do{wide[i]=(unsigned char)path[i];}while(path[i++] && i<260);
    if(link) {
        ok=CX_CALL(link,20,cx_hr(W32API *)(cx_obj *,const char *))(link,"C:\\Area42\\target.exe")==0 &&
           CX_CALL(link,9,cx_hr(W32API *)(cx_obj *,const char *))(link,"C:\\Area42")==0 &&
           CX_CALL(link,11,cx_hr(W32API *)(cx_obj *,const char *))(link,"arg42")==0 &&
           CX_CALL(link,13,cx_hr(W32API *)(cx_obj *,uint16_t))(link,0x641)==0 &&
           CX_CALL(link,15,cx_hr(W32API *)(cx_obj *,int))(link,3)==0 &&
           CX_CALL(link,17,cx_hr(W32API *)(cx_obj *,const char *,int))(link,"C:\\Area42\\icon.ico",2)==0;
        report(1,!ok);witness("set",ok);
        ok=CX_CALL(link,0,cx_hr(W32API *)(cx_obj *,const cx_guid *,void **))(link,&cx_persist,(void **)&persist)==0 && persist;
        if(ok) {
            ok=CX_CALL(persist,6,cx_hr(W32API *)(cx_obj *,const uint16_t *,BOOL))(persist,wide,1)==0;
            /* Even a failed save may have created the file: always clean it. */
            append(written[written_count++],sizeof(*written),path);
        }
        report(2,!ok);witness("save",ok);
    }
    ok=initialized && create && create(&cx_class,0,1,&cx_link,(void **)&copy)==0 && copy &&
       CX_CALL(copy,0,cx_hr(W32API *)(cx_obj *,const cx_guid *,void **))(copy,&cx_persist,(void **)&load)==0 && load &&
       CX_CALL(load,5,cx_hr(W32API *)(cx_obj *,const uint16_t *,DWORD))(load,wide,0)==0;
    report(3,!ok);witness("load",ok);
    if(ok) {
        char target[260]={0},cwd[260]={0},args[64]={0};uint16_t hotkey=0;int show=0,index=0;
        ok=CX_CALL(copy,3,cx_hr(W32API *)(cx_obj *,char *,int,void *,DWORD))(copy,target,sizeof(target),0,4 /* SLGP_RAWPATH */)==0 &&
           CX_CALL(copy,8,cx_hr(W32API *)(cx_obj *,char *,int))(copy,cwd,sizeof(cwd))==0 &&
           CX_CALL(copy,10,cx_hr(W32API *)(cx_obj *,char *,int))(copy,args,sizeof(args))==0 &&
           CX_CALL(copy,12,cx_hr(W32API *)(cx_obj *,uint16_t *))(copy,&hotkey)==0 &&
           CX_CALL(copy,14,cx_hr(W32API *)(cx_obj *,int *))(copy,&show)==0 &&
           CX_CALL(copy,16,cx_hr(W32API *)(cx_obj *,char *,int,int *))(copy,icon,sizeof(icon),&index)==0 &&
           equal(target,"C:\\Area42\\target.exe") && equal(cwd,"C:\\Area42") && same(args,"arg42",6) &&
           hotkey==0x641 && show==3 && index==2 && equal(icon,"C:\\Area42\\icon.ico");
    }
    report(4,!ok);witness("roundtrip",ok);
    cx_release(load);cx_release(copy);cx_release(persist);cx_release(link);
    if(initialized)uninit();if(ole)report(5,!FreeLibrary(ole));
}
#elif RTFM_MODE == 20
extern DWORD W32API GetModuleFileNameA(HANDLE,char *,DWORD);
static void run(void)
{
    mode_name="stage";
    char path[260]={0};DWORD n=GetModuleFileNameA(0,path,sizeof(path));
    int ok=n && n<sizeof(path);unsigned end=ok ? n:0;
    while(end && path[end-1]!='\\' && path[end-1]!='/')end--;
    ok=ok && end;path[end]=0;append(path,sizeof(path),"ran.txt");
    HANDLE file=ok ? CreateFileA(path,0x40000000u,0,0,1,0x80,0):0;
    ok=file && file!=(HANDLE)(intptr_t)-1;
    if(ok) {DWORD done=0;ok=WriteFile(file,"Stage42",7,&done,0) && done==7;ok=CloseHandle(file) && ok;}
    report(0,!ok);witness("ran",ok);
    /* The area driver's scratch transaction owns ran.txt. */
}
#elif RTFM_MODE == 21
typedef intptr_t (W32API *cx_proc)(HANDLE,UINT,WPARAM,LPARAM);
typedef struct {UINT style;cx_proc proc;int cls_extra,win_extra;HANDLE instance,icon,cursor,brush;const char *menu,*name;} cx_class;
typedef struct {HANDLE window;UINT message;WPARAM wp;LPARAM lp;DWORD time;int x,y;} cx_message;
extern uint16_t W32API RegisterClassA(const cx_class *);
extern HANDLE W32API CreateWindowExA(DWORD,const char *,const char *,DWORD,int,int,int,int,HANDLE,HANDLE,HANDLE,void *);
extern BOOL W32API DestroyWindow(HANDLE);
extern intptr_t W32API DefWindowProcA(HANDLE,UINT,WPARAM,LPARAM);
extern BOOL W32API GetMessageA(cx_message *,HANDLE,UINT,UINT);
extern BOOL W32API TranslateMessage(const cx_message *);
extern intptr_t W32API DispatchMessageA(const cx_message *);
extern void W32API PostQuitMessage(int);
static intptr_t W32API cx_window(HANDLE h,UINT m,WPARAM w,LPARAM l)
{
    if(m==0x100u && w==13) {
        witness("armed",1);
        __asm__ volatile("ud2"); /* A real unhandled user fault, no new panic path. */
    }
    if(m==0x10u) {PostQuitMessage(0);return 0;}
    return DefWindowProcA(h,m,w,l);
}
static void run(void)
{
    mode_name="fault";
    cx_class cls={0};cls.instance=GetModuleHandleA(0);cls.name="CiukiAreaFault";cls.proc=cx_window;
    cls.brush=(HANDLE)6; /* COLOR_WINDOW+1: DefWindowProc paints a visible first frame. */
    report(0,!RegisterClassA(&cls));
    HANDLE window=CreateWindowExA(0,cls.name,"CiukiOS fault check",0x10cf0000u,180,140,340,240,0,0,cls.instance,0);
    report(1,!window);if(!window)return;
    cx_message message;int got;
    while((got=GetMessageA(&message,0,0,0))>0) {TranslateMessage(&message);DispatchMessageA(&message);}
    report(2,got<0);DestroyWindow(window);
    report(3,1); /* Closing without faulting cannot pass. */
}
#endif
