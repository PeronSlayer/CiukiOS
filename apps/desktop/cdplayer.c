/* Win32 CD Player offered by AutoPlay, through the public MCI interface.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/user32.h>
#include <w32/kernel32.h>
#include "../../sdk/win32/audio/mci.h"
#include "cdplayer_model.h"
#include <w32/ui_language.h>   /* upd13b: Windows 98 Italian wording in an Italian session */
extern char *W32API GetCommandLineA(void);
extern HANDLE W32API GetModuleHandleA(const char *);
extern void W32API ExitProcess(uint32_t);
extern uint32_t W32API mciSendStringA(const char *, char *, uint32_t, uintptr_t);
extern BOOL W32API mciGetErrorStringA(uint32_t, char *, uint32_t);
extern int W32API MessageBoxA(HWND, const char *, const char *, UINT);
extern DWORD W32API GetPrivateProfileStringA(const char *,const char *,const char *,char *,DWORD,const char *);
extern BOOL W32API WritePrivateProfileSectionA(const char *,const char *,const char *);
extern int W32API GetWindowTextA(HWND,char *,int);
static HWND display,track_list,repeat_button,random_button,artist_edit,title_edit,name_edit;
static char database_section[8192];
static struct cdp_player cd;
enum { IO_OPEN, IO_REFRESH, IO_COMMAND, IO_PLAY, IO_POSITION, IO_CLOSE };
/* Only one device request at a time. The worker owns this snapshot until
 * its handle signals; the UI never waits for a device or touches its data.
 * The message loop waits on that handle with the queue, so a completion is
 * handled at once, never on a later poll. Close hides the window
 * immediately, cancels further queries, and closes the device on the worker
 * before exiting (Windows 9x: closing cdaudio stops analog playback).
 * fx-cdclose: Close is bounded. A request that does not complete within
 * CLOSE_GRACE_MS (a drive spinning up, in error or not answering) is
 * abandoned: the window is destroyed and process exit ends the worker. */
static HANDLE io_thread;
static struct {
    HWND window;
    struct cdp_player player;
    unsigned operation,opened,media_changed;
    uint32_t error;
    char open[32],command[64],position[64];
} io;
static unsigned opened,empty_ticks,advance_pending;
static unsigned closing,destroying;
enum { POLL_TIMER=1, CLOSE_TIMER=2, CLOSE_GRACE_MS=2000 };
#define CDP_INFINITE 0xffffffffu
#define CDP_WAIT_FAILED 0xffffffffu
static char open_command[32]="open cdaudio alias cd";
static void db_get(void *ctx,const char *section,const char *key,char *out,unsigned cap)
{ (void)ctx; GetPrivateProfileStringA(section,key,"",out,cap,"C:\\System\\cdplayer.ini"); }
static int db_put(void *ctx,const char *section,const char *text)
{ (void)ctx; return WritePrivateProfileSectionA(section,text,"C:\\System\\cdplayer.ini"); }
static const struct cdp_database database={0,db_get,db_put};
static uint32_t send(void *ctx,const char *s,char *out,uint32_t cap)
{
    if (__atomic_load_n(&closing,__ATOMIC_ACQUIRE) && io.operation!=IO_CLOSE) return MCIERR_DEVICE_NOT_READY;
    return mciSendStringA(s,out,cap,(uintptr_t)ctx);
}
static void error(HWND h,uint32_t e)
{
    if (e) { char text[160]; if (!mciGetErrorStringA(e,text,sizeof(text))) cdp_text(text,W32_TEXT("The CD operation failed.","Operazione sul CD non riuscita.")); MessageBoxA(h,text,W32_TEXT("CD Player","Lettore CD"),0x10); }
}
/* The UI snapshot can predate a replacement while a request is pending.
 * Query the refreshed driver's TOC identity on the worker, including before
 * PLAY, and publish only a complete model of the currently loaded disc. */
static uint32_t device_media(int reload)
{
    char identity[32]={0};
    uint32_t e=send(io.window,"info cd identity",identity,sizeof(identity));
    if (e) { cdp_clear(&io.player); io.media_changed=1; return e; }
    if (!reload && io.player.tracks && cdp_equal(identity,io.player.media_id)) return 0;
    io.media_changed=1;
    e=cdp_load(&io.player);
    if (!e) cdp_database_load(&io.player,&database);
    return e;
}
static DWORD W32API device_work(void *unused)
{
    (void)unused;
    if (io.operation==IO_CLOSE) {
        (void)send(io.window,"close cd",0,0); io.opened=0; return 0;
    }
    if (io.operation==IO_OPEN) {
        cdp_clear(&io.player);
        io.error=send(io.window,io.open,0,0);
        if (io.error) return 0;
        io.opened=1;
        io.error=send(io.window,"set cd time format tmsf",0,0);
        if (io.error) return 0;
    }
    if (io.operation==IO_OPEN || io.operation==IO_REFRESH) {
        io.error=device_media(1);
    } else if (io.operation==IO_COMMAND) {
        /* Resume starts playback too: never apply an old disc's request to
         * replacement media. Stop/eject remain available with an empty tray. */
        if (cdp_equal(io.command,"resume cd")) io.error=device_media(0);
        if (!io.error && !io.media_changed) io.error=send(io.window,io.command,0,0);
    }
    else {
        io.error=device_media(0);
        if (!io.error && io.operation==IO_PLAY) {
            /* A Play selected on the previous disc is discarded. The new
             * track list is shown; a fresh selection can start playback. */
            if (!io.media_changed) io.error=cdp_play(&io.player);
        } else if (!io.error) io.error=send(io.window,"status cd position",io.position,sizeof(io.position));
    }
    if (io.operation!=IO_OPEN && io.operation!=IO_REFRESH) {
        uint32_t media_error=device_media(0); /* also check a failed request's snapshot */
        if (!io.error) io.error=media_error;
        if (io.media_changed && io.operation==IO_PLAY) (void)send(io.window,"stop cd",0,0);
    }
    if (io.error==MCIERR_DEVICE_NOT_READY) cdp_clear(&io.player);
    return 0;
}
static int device_start(HWND h,unsigned operation,const char *command)
{
    if (io_thread) return 0;
    io.window=h; io.player=cd; io.operation=operation; io.opened=opened; io.error=0; io.media_changed=0; io.position[0]=0;
    cdp_text(io.open,open_command);
    cdp_text(io.command,command ? command : "");
    io_thread=CreateThread(0,65536,device_work,0,0,0);
    if (!io_thread) SetWindowTextA(display,W32_TEXT("The CD worker could not be started.","Impossibile avviare il controllo del CD."));
    return io_thread!=0;
}
static void command(HWND h,const char *s) { (void)device_start(h,IO_COMMAND,s); }
static void selection(void) {
    SendMessageA(track_list,0x186,cd.track ? cd.track-1 : (WPARAM)-1,0);
    SetWindowTextA(name_edit,cd.names[cd.track]);
}
static void play(HWND h) { if (cd.track) (void)device_start(h,IO_PLAY,0); selection(); }
static void show_tracks(void)
{
    SendMessageA(track_list,0x184,0,0); /* LB_RESETCONTENT */
    for (unsigned i=1;i<=cd.tracks;i++) {
        char text[64]; cdp_label(&cd,i,text); SendMessageA(track_list,0x180,0,(LPARAM)text);
    }
    selection();
}
static void refresh(HWND h)
{
    (void)device_start(h,opened ? IO_REFRESH : IO_OPEN,0);
}
static void finish_close(HWND h)
{
    if (destroying) return;
    destroying=1; KillTimer(h,CLOSE_TIMER); DestroyWindow(h);
}
/* The device is closed on the worker; if that cannot start, exit anyway. */
static void close_device(HWND h)
{
    if (!opened || !device_start(h,IO_CLOSE,0)) finish_close(h);
}
static void device_poll(HWND h,int query)
{
    if (destroying) return;
    if (!io_thread && __atomic_load_n(&closing,__ATOMIC_ACQUIRE)) { close_device(h); return; }
    if (io_thread) {
        if (WaitForSingleObject(io_thread,0)!=0) return;
        CloseHandle(io_thread); io_thread=0;
        cd=io.player; opened=io.opened;
        if (__atomic_load_n(&closing,__ATOMIC_ACQUIRE)) {
            /* The completed request was the device close: done. */
            if (io.operation==IO_CLOSE) finish_close(h); else close_device(h);
            return;
        }
        if (io.media_changed) advance_pending=0;
        if (io.operation==IO_OPEN || io.operation==IO_REFRESH || io.media_changed || !cd.tracks) {
            SetWindowTextA(artist_edit,cd.artist); SetWindowTextA(title_edit,cd.title); show_tracks();
        }
        if (io.error==MCIERR_DEVICE_NOT_READY || (!io.error && !cd.tracks)) SetWindowTextA(display,W32_TEXT("No disc","Nessun disco"));
        else if (io.error) {
            /* Automatic open/refresh/poll failures never steal focus. */
            if (io.operation==IO_PLAY || io.operation==IO_COMMAND) error(h,io.error);
            else SetWindowTextA(display,W32_TEXT("CD drive unavailable","Unit\xe0 CD non disponibile"));
        } else if (io.operation==IO_POSITION && !io.media_changed) {
            char text[160]; char *s=cdp_track(cdp_text(text,W32_TEXT("Track ","Traccia ")),cd.track);
            s=cdp_text(s,"    "); s=cdp_text(s,io.position); s=cdp_text(s," / ");
            cdp_text(s,cd.length[cd.track]); SetWindowTextA(display,text);
        } else SetWindowTextA(display,cd.track ? W32_TEXT("Audio CD","CD audio") : W32_TEXT("No audio tracks","Nessuna traccia audio"));
        if (!io.error && io.operation==IO_OPEN && cd.track) { play(h); return; }
    }
    if (advance_pending) { advance_pending=0; if (cdp_advance(&cd,1,1)) { play(h); return; } }
    if (!query) return;
    if (opened && cd.tracks) (void)device_start(h,IO_POSITION,0);
    else if (++empty_ticks>=8) { empty_ticks=0; refresh(h); }
}
static LRESULT W32API window_proc(HWND h,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==0x111) {
        if (__atomic_load_n(&closing,__ATOMIC_ACQUIRE)) return 0;
        device_poll(h,0);
        if (io_thread) return 0;
        switch (wp&0xffff) {
        case 1: play(h); break;
        case 2: command(h,"pause cd"); break;
        case 3: command(h,"resume cd"); break;
        case 4: command(h,"stop cd"); break;
        case 5: if (cdp_advance(&cd,-1,0)) selection(); break;
        case 6: if (cdp_advance(&cd,1,0)) selection(); break;
        case 7: command(h,"set cd door open"); break;
        case 8:
            if ((wp>>16)==1) { /* LBN_SELCHANGE */
                LRESULT row=SendMessageA(track_list,0x188,0,0);
                if (row>=0 && (unsigned)row<cd.tracks && cd.audio[row+1]) cd.track=(unsigned)row+1;
                selection();
            }
            break;
        /* upd13b: check boxes, as Windows 98 CD Player's Continuous Play and Random Order (a push button whose
         * caption carried "On"/"Off" broke design-language principle 4). BM_GETCHECK. */
        case 9: cd.repeat=SendMessageA(repeat_button,0xf0,0,0)==1; break;
        case 10: cd.random=SendMessageA(random_button,0xf0,0,0)==1; break;
        case 11: refresh(h); break;
        case 15:
            if (!cd.track) break;
            GetWindowTextA(artist_edit,cd.artist,sizeof(cd.artist));
            GetWindowTextA(title_edit,cd.title,sizeof(cd.title));
            GetWindowTextA(name_edit,cd.names[cd.track],sizeof(cd.names[cd.track]));
            if (!cdp_database_save(&cd,&database,database_section,sizeof(database_section)))
                MessageBoxA(h,W32_TEXT("The disc names could not be saved. Your edits are still in this window.","Impossibile salvare i nomi del disco. Le modifiche sono ancora in questa finestra."),W32_TEXT("CD Player","Lettore CD"),0x10);
            show_tracks(); break;
        }
        return 0;
    }
    if (msg==MM_MCINOTIFY && wp==MCI_NOTIFY_SUCCESSFUL) {
        advance_pending=1;
        return 0;
    }
    if (msg==WM_TIMER) {
        /* Close deadline: the pending request is abandoned, not awaited. */
        if (wp==CLOSE_TIMER) { if (__atomic_load_n(&closing,__ATOMIC_ACQUIRE)) finish_close(h); return 0; }
        device_poll(h,1);
        return 0;
    }
    /* Closing never reports: a device already gone (media change, ejected
     * drive) is no error for the user, as Windows CD Player exits silently.
     * acc-accounts 2026-10-29: the late box took the focus from the next program. */
    if (msg==WM_CLOSE) {
        if (__atomic_load_n(&closing,__ATOMIC_ACQUIRE)) return 0;
        __atomic_store_n(&closing,1,__ATOMIC_RELEASE); ShowWindow(h,0);
        SetTimer(h,CLOSE_TIMER,CLOSE_GRACE_MS,0);
        device_poll(h,0);
        return 0;
    }
    if (msg==WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(h,msg,wp,lp);
}
/* GetMessage plus the worker handle (MsgWaitForMultipleObjectsEx, MWMO_
 * INPUTAVAILABLE): a finished request is taken over immediately, also after
 * Close, so no completion waits for the next timer tick. */
static void message_loop(HWND h)
{
    for (;;) {
        MSG m;
        while (PeekMessageA(&m,0,0,0,PM_REMOVE)) {
            if (m.message==WM_QUIT) return;
            TranslateMessage(&m); DispatchMessageA(&m);
        }
        HANDLE worker=destroying ? 0 : io_thread; /* an abandoned worker no longer wakes us */
        DWORD r=MsgWaitForMultipleObjectsEx(worker ? 1 : 0,&worker,CDP_INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if (worker && r==0) device_poll(h,0);
        else if (r==CDP_WAIT_FAILED) {
            /* Never spin on a failing wait: block for the next message. */
            if (GetMessageA(&m,0,0,0)<=0) return;
            TranslateMessage(&m); DispatchMessageA(&m);
        }
    }
}
void W32API entry(void)
{
    HANDLE instance=GetModuleHandleA(0);
    WNDCLASSA wc={0}; wc.lpfnWndProc=window_proc; wc.hInstance=instance;
    wc.hbrBackground=(HBRUSH)(uintptr_t)16; wc.lpszClassName="CiukiCDPlayer";
    if (!RegisterClassA(&wc)) ExitProcess(1);
    HWND h=CreateWindowExA(0,wc.lpszClassName,W32_TEXT("CD Player","Lettore CD"),0x00ca0000u,100,100,540,470,0,0,instance,0);
    if (!h) ExitProcess(1);
    /* Without --slot=N the first CD drive, as Windows CD Player opens; slot 0
     * is not always a CD (acc-accounts 2026-10-29: the drive was slot 2 and
     * "cdaudio!@0" failed with MCIERR_DEVICE_NOT_INSTALLED). */
    const char *s=GetCommandLineA();
    for (;*s;s++) if (s[0]=='-' && s[1]=='-' && s[2]=='s' && s[3]=='l' && s[4]=='o' && s[5]=='t' && s[6]=='=' && s[7]>='0' && s[7]<='3') { cdp_text(open_command,"open cdaudio!@0 alias cd"); open_command[14]=s[7]; break; }
    cd.command=send; cd.ctx=h; cd.seed=1;
    display=CreateWindowExA(0,"STATIC",W32_TEXT("Audio CD","CD audio"),0x50000000u,12,12,508,24,h,0,instance,0);
    track_list=CreateWindowExA(0,"LISTBOX","",0x50a10001u,12,44,508,144,h,(HANDLE)(uintptr_t)8,instance,0);
    const char *labels[]={W32_TEXT("Play","Riproduci"),W32_TEXT("Pause","Pausa"),W32_TEXT("Resume","Riprendi"),W32_TEXT("Stop","Interrompi"),
                          W32_TEXT("Previous","Precedente"),W32_TEXT("Next","Successiva"),W32_TEXT("Eject","Espelli")};
    for (unsigned i=0;i<7;i++) CreateWindowExA(0,"BUTTON",labels[i],0x50010000u,12+(int)i*73,200,70,26,h,(HANDLE)(uintptr_t)(i+1),instance,0);
    repeat_button=CreateWindowExA(0,"BUTTON",W32_TEXT("&Continuous play","Riproduzione &continua"),0x50010003u,12,240,180,26,h,(HANDLE)(uintptr_t)9,instance,0);
    random_button=CreateWindowExA(0,"BUTTON",W32_TEXT("&Random order","Ordine &casuale"),0x50010003u,200,240,150,26,h,(HANDLE)(uintptr_t)10,instance,0);
    CreateWindowExA(0,"BUTTON",W32_TEXT("Refresh disc","Aggiorna disco"),0x50010000u,370,240,150,26,h,(HANDLE)(uintptr_t)11,instance,0);
    const char *fields[]={W32_TEXT("Artist:","Artista:"),W32_TEXT("Title:","Titolo:"),W32_TEXT("Track name:","Nome traccia:")};
    HWND *edits[]={&artist_edit,&title_edit,&name_edit};
    for (unsigned i=0;i<3;i++) {
        CreateWindowExA(0,"STATIC",fields[i],0x50000000u,12,282+(int)i*30,96,22,h,0,instance,0);
        *edits[i]=CreateWindowExA(0x200,"EDIT","",0x50010080u,112,280+(int)i*30,408,24,h,(HANDLE)(uintptr_t)(12+i),instance,0);
        SendMessageA(*edits[i],0xc5,i==2 ? 31 : 63,0); /* EM_SETLIMITTEXT */
    }
    CreateWindowExA(0,"BUTTON",W32_TEXT("Save disc names","Salva nomi del disco"),0x50010000u,320,376,200,26,h,(HANDLE)(uintptr_t)15,instance,0);
    SetWindowTextA(display,W32_TEXT("Opening CD drive...","Apertura dell'unit\xe0 CD..."));
    ShowWindow(h,1); SetTimer(h,POLL_TIMER,250,0); refresh(h);
    message_loop(h);
    ExitProcess(0);
}
