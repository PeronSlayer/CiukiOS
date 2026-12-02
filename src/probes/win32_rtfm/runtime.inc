/* fx-cxrtstnw: authored interactive fixtures; no changes to user settings.
 * Microsoft MDI, notification-area and clipboard references are recorded in
 * docs/validation/fx-cxrtstnw.md. SPDX-License-Identifier: LGPL-2.1-or-later */
typedef intptr_t (W32API *runtime_proc)(HANDLE,UINT,WPARAM,LPARAM);
typedef struct { UINT style; runtime_proc proc; int cls_extra,win_extra; HANDLE instance,icon,cursor,brush; const char *menu,*name; } runtime_class;
typedef struct { HANDLE window; UINT message; WPARAM wp; LPARAM lp; DWORD time; int x,y; } runtime_message;
extern uint16_t W32API RegisterClassA(const runtime_class *);
extern HANDLE W32API CreateWindowExA(DWORD,const char *,const char *,DWORD,int,int,int,int,HANDLE,HANDLE,HANDLE,void *);
extern BOOL W32API DestroyWindow(HANDLE);
extern BOOL W32API ShowWindow(HANDLE,int);
extern intptr_t W32API DefWindowProcA(HANDLE,UINT,WPARAM,LPARAM);
extern BOOL W32API GetMessageA(runtime_message *,HANDLE,UINT,UINT);
extern BOOL W32API TranslateMessage(const runtime_message *);
extern intptr_t W32API DispatchMessageA(const runtime_message *);
extern void W32API PostQuitMessage(int);
extern uintptr_t W32API SetTimer(HANDLE,uintptr_t,UINT,void *);
extern BOOL W32API KillTimer(HANDLE,uintptr_t);
extern intptr_t W32API SendMessageA(HANDLE,UINT,WPARAM,LPARAM);
static HANDLE runtime_frame __attribute__((unused));
static unsigned runtime_timeout __attribute__((unused));
static void runtime_log(const char *event,unsigned value)
{
    char line[128]="[rtfm] "; append(line,sizeof(line),mode_name); append(line,sizeof(line)," ");
    append(line,sizeof(line),event); append(line,sizeof(line),"="); append_number(line,sizeof(line),value);
    append(line,sizeof(line),"\n"); stderr_line(line);
}
#if RTFM_MODE == 15
extern BOOL W32API GetWindowRect(HANDLE,void *);
static unsigned sizing_queries,sizing_changes,sizing_min,sizing_max;
static intptr_t W32API runtime_window(HANDLE h,UINT m,WPARAM w,LPARAM l)
{
    if(m==0x24u && l) {
        /* MINMAXINFO: reserved, maximum size/position, minimum/maximum track. */
        int *p=(int *)l;p[6]=220;p[7]=160;p[8]=460;p[9]=320;
        sizing_queries++;return 0;
    }
    if(m==5u) {
        int rect[4];sizing_changes++;runtime_log("changes",sizing_changes);
        if(GetWindowRect(h,rect)) {
            int width=rect[2]-rect[0],height=rect[3]-rect[1];
            sizing_min|=width==220 && height==160;sizing_max|=width==460 && height==320;
        }
    }
    if(m==0x113u) {runtime_timeout=1;PostQuitMessage(0);return 0;}
    if(m==0x10u) {PostQuitMessage(0);return 0;}
    return DefWindowProcA(h,m,w,l);
}
static void run(void)
{
    mode_name="sizing";
    runtime_class cls={0};cls.instance=GetModuleHandleA(0);cls.name="CiukiAreaSizing";cls.proc=runtime_window;
    report(0,!RegisterClassA(&cls));
    runtime_frame=CreateWindowExA(0,cls.name,"CiukiOS sizing check",0x10cf0000u,180,140,340,240,0,0,cls.instance,0);
    report(1,!runtime_frame);if(!runtime_frame)return;
    if(SetTimer(runtime_frame,1,45000,0)) {
        runtime_message msg;int got;
        while((got=GetMessageA(&msg,0,0,0))>0) {TranslateMessage(&msg);DispatchMessageA(&msg);}
        report(2,got<0 || runtime_timeout);KillTimer(runtime_frame,1);
    } else report(2,1);
    runtime_log("queries",sizing_queries);
    report(3,!sizing_queries);report(4,sizing_changes<2);
    report(5,!sizing_min);report(6,!sizing_max);
    DestroyWindow(runtime_frame);
}
#elif RTFM_MODE == 11
extern intptr_t W32API DefFrameProcA(HANDLE,HANDLE,UINT,WPARAM,LPARAM);
extern intptr_t W32API DefMDIChildProcA(HANDLE,UINT,WPARAM,LPARAM);
extern HANDLE W32API CreateMDIWindowA(const char *,const char *,DWORD,int,int,int,int,HANDLE,HANDLE,LPARAM);
extern BOOL W32API TranslateMDISysAccel(HANDLE,runtime_message *);
extern BOOL W32API SetForegroundWindow(HANDLE);
static HANDLE mdi_client,mdi_peer;
static unsigned mdi_ready,mdi_sameapp;
static unsigned mdi_cycles,mdi_closed,mdi_child_menu,mdi_frame_menu;
static intptr_t W32API mdi_child(HANDLE h,UINT m,WPARAM w,LPARAM l)
{
    /* Observe the menu that actually opened, independent of SC_KEYMENU's
     * character parameter (Wine's DefMDIChildProc uses VK_SPACE). */
    if(m==0x117u && ((uintptr_t)l>>16)) { mdi_child_menu++; runtime_log("child_menu",mdi_child_menu); }
    if(m==0x10u) { mdi_closed++; runtime_log("child_close",mdi_closed); }
    return DefMDIChildProcA(h,m,w,l);
}
static intptr_t W32API runtime_window(HANDLE h,UINT m,WPARAM w,LPARAM l)
{
    if(m==6 && (w&65535u) && mdi_ready && h==mdi_peer) {mdi_sameapp++;runtime_log("sameapp",mdi_sameapp);}
    if(h==mdi_peer) return DefWindowProcA(h,m,w,l);
    if(m==0x117u && ((uintptr_t)l>>16)) { mdi_frame_menu++; runtime_log("frame_menu",mdi_frame_menu); }
    if(m==0x113u) { runtime_timeout=1; PostQuitMessage(0); return 0; }
    if(m==0x10u) { PostQuitMessage(0); return 0; }
    return DefFrameProcA(h,mdi_client,m,w,l);
}
static void run(void)
{
    mode_name="mdi";
    runtime_class cls={0}; cls.instance=GetModuleHandleA(0); cls.name="CiukiAreaMDIFrame"; cls.proc=runtime_window;
    report(0,!RegisterClassA(&cls)); cls.name="CiukiAreaMDIChild"; cls.proc=mdi_child;
    report(1,!RegisterClassA(&cls));
    runtime_frame=CreateWindowExA(0,"CiukiAreaMDIFrame","CiukiOS MDI check",0x10cf0000u,120,100,520,360,0,0,cls.instance,0);
    report(2,!runtime_frame); if(!runtime_frame) return;
    struct {HANDLE menu;UINT first;} create={0,100};
    mdi_client=CreateWindowExA(0,"MDICLIENT","",0x50000000u,0,0,500,310,runtime_frame,0,cls.instance,&create);
    HANDLE a=CreateMDIWindowA("CiukiAreaMDIChild","First",0x10cf0000u,10,10,260,180,mdi_client,cls.instance,0);
    HANDLE b=CreateMDIWindowA("CiukiAreaMDIChild","Second",0x10cf0000u,30,30,260,180,mdi_client,cls.instance,0);
    report(3,!mdi_client || !a || !b);
    mdi_peer=CreateWindowExA(0,"CiukiAreaMDIFrame","CiukiOS MDI peer",0x10cf0000u,180,160,300,180,0,0,cls.instance,0);
    report(9,!mdi_peer);
    if(mdi_peer) SetForegroundWindow(runtime_frame);
    mdi_ready=1;
    if(mdi_client && a && b && SetTimer(runtime_frame,1,45000,0)) {
        runtime_message msg; int got;
        while((got=GetMessageA(&msg,0,0,0))>0) {
            HANDLE before=(HANDLE)SendMessageA(mdi_client,0x229u,0,0);
            int cycle=msg.message==0x100u && (msg.wp==0x75u || msg.wp==9);
            if(!TranslateMDISysAccel(mdi_client,&msg)) { TranslateMessage(&msg); DispatchMessageA(&msg); }
            HANDLE after=(HANDLE)SendMessageA(mdi_client,0x229u,0,0);
            if(cycle && before && after && before!=after) {mdi_cycles++;runtime_log("cycle",mdi_cycles);}
        }
        report(4,got<0 || runtime_timeout); KillTimer(runtime_frame,1);
    } else report(4,1);
    report(10,!mdi_sameapp);
    if(mdi_peer)DestroyWindow(mdi_peer);mdi_peer=0;
    report(5,!mdi_cycles); report(6,mdi_closed!=1); report(7,!mdi_child_menu); report(8,!mdi_frame_menu);
    DestroyWindow(runtime_frame);
}
#elif RTFM_MODE == 12
typedef struct { DWORD size; HANDLE window; UINT id,flags,callback; HANDLE icon; char tip[64]; } runtime_notify;
extern BOOL W32API Shell_NotifyIconA(DWORD,void *);
extern HANDLE W32API LoadIconA(HANDLE,const char *);
extern BOOL W32API FlashWindow(HANDLE,BOOL);
extern HANDLE W32API CreatePopupMenu(void);
extern BOOL W32API AppendMenuA(HANDLE,UINT,uintptr_t,const char *);
extern BOOL W32API TrackPopupMenu(HANDLE,UINT,int,int,int,HANDLE,const void *);
extern BOOL W32API DestroyMenu(HANDLE);
extern BOOL W32API GetCursorPos(void *);
static HANDLE tray_menu;
static unsigned tray_menu_shown;
static unsigned tray_left,tray_right;
static intptr_t W32API runtime_window(HANDLE h,UINT m,WPARAM w,LPARAM l)
{
    if(m==0x8001u && w==42) {
        if(l==0x202) {tray_left++;runtime_log("left",tray_left);}
        if(l==0x205) {
            tray_right++;runtime_log("right",tray_right);
            struct {int x,y;} pt={0};
            if(GetCursorPos(&pt) && tray_menu) TrackPopupMenu(tray_menu,0,pt.x,pt.y,0,h,0);
        }
        return 0;
    }
    if(m==0x117u && (HANDLE)w==tray_menu) {tray_menu_shown++;runtime_log("menu",tray_menu_shown);}
    if(m==0x113u) { if(w==2) {FlashWindow(h,1); KillTimer(h,2);runtime_log("attention",1);} else {runtime_timeout=1;PostQuitMessage(0);} return 0; }
    if(m==0x10u) {PostQuitMessage(0);return 0;}
    return DefWindowProcA(h,m,w,l);
}
static void run(void)
{
    mode_name="tray";
    runtime_class cls={0}; cls.instance=GetModuleHandleA(0);cls.name="CiukiAreaTray";cls.proc=runtime_window;
    report(0,!RegisterClassA(&cls));
    runtime_frame=CreateWindowExA(0,cls.name,"CiukiOS tray check",0x10cf0000u,160,120,380,200,0,0,cls.instance,0);
    if(!runtime_frame) {report(1,1);return;}
    runtime_notify icon={sizeof(icon),runtime_frame,42,7,0x8001u,0,"CiukiOS area tray tooltip"};
    icon.icon=LoadIconA(0,(const char *)(uintptr_t)32512);
    tray_menu=CreatePopupMenu();
    report(7,!tray_menu || !AppendMenuA(tray_menu,0,1,"Area check action")); /* l10n-ignore: fixture menu */
    BOOL added=Shell_NotifyIconA(0,&icon);report(2,!added);
    if(added && SetTimer(runtime_frame,1,45000,0) && SetTimer(runtime_frame,2,3000,0)) {
        runtime_message msg;int got;
        while((got=GetMessageA(&msg,0,0,0))>0) {TranslateMessage(&msg);DispatchMessageA(&msg);}
        report(3,got<0 || runtime_timeout);
    } else report(3,1);
    KillTimer(runtime_frame,1);KillTimer(runtime_frame,2);FlashWindow(runtime_frame,0);
    if(added) report(4,!Shell_NotifyIconA(2,&icon));
    report(5,!tray_left);report(6,!tray_right || !tray_menu_shown);
    if(tray_menu) report(8,!DestroyMenu(tray_menu));
    DestroyWindow(runtime_frame);
}
#elif RTFM_MODE == 13
extern BOOL W32API OpenClipboard(HANDLE);
extern BOOL W32API CloseClipboard(void);
extern BOOL W32API EmptyClipboard(void);
extern HANDLE W32API SetClipboardData(UINT,HANDLE);
extern HANDLE W32API GlobalAlloc(UINT,DWORD);
extern HANDLE W32API GlobalFree(HANDLE);
extern void *W32API GlobalLock(HANDLE);
extern BOOL W32API GlobalUnlock(HANDLE);
extern UINT W32API RegisterClipboardFormatA(const char *);
extern HANDLE W32API CreateDIBSection(HANDLE,const void *,UINT,void **,HANDLE,DWORD);
extern BOOL W32API DeleteObject(HANDLE);
extern HANDLE W32API CreatePalette(const void *);
extern HANDLE W32API CreateMetaFileA(const char *);
extern HANDLE W32API CloseMetaFile(HANDLE);
extern BOOL W32API DeleteMetaFile(HANDLE);
extern BOOL W32API Rectangle(HANDLE,int,int,int,int);
static unsigned clip_rendered;
static HANDLE clip_private;
static int clip_put(UINT format,const void *data,unsigned bytes)
{
    HANDLE h=GlobalAlloc(0x42u,bytes); if(!h) return 0;
    void *p=GlobalLock(h);if(!p) {GlobalFree(h);return 0;}
    memcpy(p,data,bytes);GlobalUnlock(h);
    if(!SetClipboardData(format,h)) {GlobalFree(h);return 0;}
    return 1;
}
static intptr_t W32API runtime_window(HANDLE h,UINT m,WPARAM w,LPARAM l)
{
    if(m==0x307u && clip_private) {GlobalFree(clip_private);clip_private=0;}
    if(m==0x305u && w==7) {const char text[]="CiukiFormats42";report(6,!clip_put(7,text,sizeof(text)));clip_rendered++;runtime_log("rendered",clip_rendered);return 0;}
    if(m==0x113u) {runtime_timeout=1;PostQuitMessage(0);return 0;}
    if(m==0x10u) {PostQuitMessage(0);return 0;}
    return DefWindowProcA(h,m,w,l);
}
static void run(void)
{
    mode_name="multiclip";
    runtime_class cls={0};cls.instance=GetModuleHandleA(0);cls.name="CiukiAreaClipboard";cls.proc=runtime_window;
    report(0,!RegisterClassA(&cls));
    runtime_frame=CreateWindowExA(0,cls.name,"CiukiOS formats check",0x10cf0000u,160,120,380,200,0,0,cls.instance,0);
    if(!runtime_frame) {report(1,1);return;}
    if(OpenClipboard(runtime_frame)) {
        report(2,!EmptyClipboard());
        const uint16_t text[]={'C','i','u','k','i','F','o','r','m','a','t','s','4','2',0};
        DWORD locale=0x409;
        report(3,!clip_put(13,text,sizeof(text)) || !clip_put(16,&locale,4));
        /* A 2x2, top-down 32-bit DIB with four independently checked colours. */
        DWORD dib[14]={40,2,(DWORD)-2,0x00200001,0,16,0,0,0,0,0x000000ff,0x0000ff00,0x00ff0000,0x00ffffff};
        report(4,!clip_put(8,dib,sizeof(dib)));
        const char ansi[]="CiukiFormats42";
        report(12,!clip_put(1,ansi,sizeof(ansi)));
        void *pixels=0;HANDLE bitmap=CreateDIBSection(0,dib,0,&pixels,0,0);
        if(bitmap && pixels) memcpy(pixels,dib+10,16);
        if(!bitmap || !pixels || !SetClipboardData(2,bitmap)) {report(13,1);if(bitmap)DeleteObject(bitmap);}
        struct {uint16_t version,count;DWORD entries[2];} palette={0x300,2,{0x000000ff,0x0000ff00}};
        HANDLE pal=CreatePalette(&palette);
        if(!pal || !SetClipboardData(9,pal)) {report(14,1);if(pal)DeleteObject(pal);}
        HANDLE dc=CreateMetaFileA(0),meta=0;
        if(dc) {report(15,!Rectangle(dc,0,0,20,20));meta=CloseMetaFile(dc);}
        struct {int mode,x,y;HANDLE metafile;} picture={8,200,200,meta};
        HANDLE block=meta ? GlobalAlloc(0x42u,sizeof(picture)):0;
        void *p=block ? GlobalLock(block):0;
        if(p) {memcpy(p,&picture,sizeof(picture));GlobalUnlock(block);}
        if(!p || !SetClipboardData(3,block)) {report(15,1);if(block)GlobalFree(block);if(meta)DeleteMetaFile(meta);}
        char path[232];static const char contents[]="Clipboard file 42";
        if(sample("clip.txt",contents,sizeof(contents)-1,path,sizeof(path))) {
            uint8_t drop[512]={20,0,0,0};drop[16]=1;
            unsigned at=20;
            for(unsigned j=0;path[j] && at+4<sizeof(drop);j++,at+=2)drop[at]=(uint8_t)path[j];
            report(16,!clip_put(15,drop,at+4));
        } else report(16,1);
        clip_private=GlobalAlloc(0x42u,4);p=clip_private ? GlobalLock(clip_private):0;
        if(p) {DWORD value=0xabcdef42;memcpy(p,&value,4);GlobalUnlock(clip_private);}
        report(17,!p || !SetClipboardData(0x200,clip_private));
        UINT custom=RegisterClipboardFormatA("CiukiOS.Area.Formats");
        DWORD payload=0x12345678;
        report(5,!custom || !clip_put(custom,&payload,4));
        SetClipboardData(7,0); /* delayed OEM text; native GET must call WM_RENDERFORMAT */
        report(7,!CloseClipboard());
        if(SetTimer(runtime_frame,1,45000,0)) {
            runtime_message msg;int got;
            while((got=GetMessageA(&msg,0,0,0))>0) {TranslateMessage(&msg);DispatchMessageA(&msg);}
            report(8,got<0 || runtime_timeout);KillTimer(runtime_frame,1);
        } else report(8,1);
        report(9,!clip_rendered);
        if(OpenClipboard(runtime_frame)) {report(10,!EmptyClipboard());report(11,!CloseClipboard());} else report(10,1);
    } else report(2,1);
    if(clip_private) {GlobalFree(clip_private);clip_private=0;}
    DestroyWindow(runtime_frame);
}
#elif RTFM_MODE == 14
extern BOOL W32API SetEnvironmentVariableA(const char *,const char *);
extern HANDLE W32API LoadLibraryA(const char *);
extern BOOL W32API FreeLibrary(HANDLE);
extern void *W32API GetProcAddress(HANDLE,const char *);
extern HANDLE W32API CreateDCA(const char *,const char *,const char *,const void *);
extern BOOL W32API DeleteDC(HANDLE);
extern int W32API StartDocA(HANDLE,const void *);
extern int W32API StartPage(HANDLE);
extern int W32API EndPage(HANDLE);
extern int W32API EndDoc(HANDLE);
extern int W32API AbortDoc(HANDLE);
extern BOOL W32API TextOutA(HANDLE,int,int,const char *,int);
extern BOOL W32API Rectangle(HANDLE,int,int,int,int);
static void run(void)
{
    mode_name="print";
    if(!SetEnvironmentVariableA("CIUKI_AREATEST_PRINT_ROOT","/Documents/SelfTest/AreaTest/Print")) {report(0,1);return;}
    HANDLE spool=LoadLibraryA("winspool.drv");
    typedef BOOL (W32API *enum_fn)(DWORD,const char *,DWORD,void *,DWORD,DWORD *,DWORD *);
    enum_fn enumerate=spool ? (enum_fn)GetProcAddress(spool,"EnumPrintersA"):0;
    static uint8_t buffer[4096];DWORD needed=0,count=0;
    if(enumerate) {
        enumerate(2,0,4,0,0,&needed,&count);
        report(1,!needed || needed>sizeof(buffer) || !enumerate(2,0,4,buffer,sizeof(buffer),&needed,&count) || count!=3);
    } else report(1,1);
    static const char *const names[]={"Area Text","Area PS","Area PCL"};
    for(unsigned i=0;i<3;i++) {
        HANDLE dc=CreateDCA("WINSPOOL",names[i],0,0);
        if(!dc) {report(i+2,1);continue;}
        struct {int size;const char *name,*output,*type;DWORD flags;} doc={sizeof(doc),"CiukiOS print fixture",0,0,0};
        int started=StartDocA(dc,&doc)>0;
        unsigned error=!started || StartPage(dc)<=0 || !(i ? Rectangle(dc,72,72,200,140):TextOutA(dc,72,72,"AreaWin32_42",12)) || EndPage(dc)<=0;
        if(started && (error || EndDoc(dc)<=0)) {AbortDoc(dc);error=1;}
        if(!DeleteDC(dc))error=1;
        report(i+2,error);
    }
    if(spool)report(5,!FreeLibrary(spool));
    runtime_log("pages",failed ? 0:3);
}
#endif
