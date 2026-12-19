/* fx-win16beta: the KERNEL, USER, GDI and SHELL exports that Windows 98 SE's own 16-bit programs (CHARMAP, CLIPBRD,
 * CLIPBOOK, FREECELL, MSHEARTS, SOL, SYSEDIT, WINFILE, DEFRAG, UNINSTAL, WINPOPUP, the 16-bit COMMCTRL.DLL and
 * CARDS.DLL they load) and other Windows 3.x/9x programs import and the bridge lacked. Each follows the Wine 10.0
 * 16-bit module named at it (dlls/krnl386.exe16, user.exe16, gdi.exe16, shell.dll16; read only, nothing copied):
 * 16-bit records are widened for the native USER32/GDI32/KERNEL32 call and written back as Wine writes them, and
 * no raw segmented pointer reaches the native side. Where Windows 98 SE's binaries were read (KRNL386.EXE,
 * USER.EXE, GDI.EXE, SHELL.DLL of the owner's media, disassembled locally) the comment says so.
 *
 * The KERNEL file functions use the calling task's DOS session (ops.task_dos), the one its _lopen, OpenFile and
 * DOS3Call use, so a relative name, the current directory and a search handle mean the same thing in all of them,
 * as in Windows 98 where KRNL386 and KERNEL32 share the task's current directory. Names go to that session in the
 * OEM code page (Windows 98 KERNEL32 converts an ANSI name before the file system sees it); found names come back
 * in ANSI.
 * SPDX-License-Identifier: MIT */
#include "internal.h"

#define NATIVE(dll,symbol,ret,params) \
    uintptr_t address=c->ops.resolve(c->opaque,dll,symbol); \
    if(!address)return w16ui_fail(c,127,"win16-native-export-missing"); \
    typedef ret (W32API *function) params; function call=(function)address
static int window(struct w16ui *c,uint32_t value,uintptr_t *native){return w16ui_window32(c,(uint16_t)value,native);}
static int object(struct w16ui *c,unsigned kind,uint32_t value,uintptr_t *native){return w16ui_handle32(c,kind,(uint16_t)value,native);}
static int handle16(struct w16ui *c,unsigned kind,uintptr_t native,uintptr_t *out) {
    uint16_t guest;if(!w16ui_handle16(c,kind,native,&guest))return 0;
    *out=guest;return 1;
}
static void last_error(struct w16ui *c,uint32_t code) {
    uintptr_t address=c->ops.resolve?c->ops.resolve(c->opaque,"kernel32.dll","SetLastError"):0;
    if(address)((void (W32API *)(uint32_t))address)(code);
}
/* A counted guest string: `count` bytes, or up to the NUL when count is negative or 0 with `zero_is_nul`. */
static const char *counted(struct w16ui *c,struct w16ui_scope *s,uint32_t p,int count,unsigned *length) {
    if(count<0) {
        const char *text=w16ui_scope_string(c,s,p,0);if(!text)return 0;
        unsigned n=0;while(text[n])n++;*length=n;return text;
    }
    if((uint32_t)count>65536u-(p&65535u)){w16ui_fail(c,487,"win16-text-count");return 0;}
    char *text=w16ui_scope_block(c,s,(uint32_t)count+1u);
    if(!text || (count && !w16ui_read(c,p,text,(uint32_t)count)))return 0;
    text[count]=0;*length=(unsigned)count;return text;
}
/* POINT16 runs <-> POINT (Wine 10.0 gdi.exe16 DPtoLP16 and user.exe16 MapWindowPoints16 copy each field). */
static POINT *points32(struct w16ui *c,struct w16ui_scope *s,uint32_t p,uint32_t count) {
    if(count>16384u || count*4u>65536u-(p&65535u)){w16ui_fail(c,487,"win16-point-count");return 0;}
    int16_t *guest=w16ui_scope_block(c,s,count*4u+4u);POINT *native=w16ui_scope_block(c,s,count*sizeof(POINT)+sizeof(POINT));
    if(!guest || !native || (count && !w16ui_read(c,p,guest,count*4u)))return 0;
    for(uint32_t i=0;i<count;i++){native[i].x=guest[2*i];native[i].y=guest[2*i+1];}
    return native;
}
static int points16(struct w16ui *c,struct w16ui_scope *s,uint32_t p,const POINT *native,uint32_t count) {
    int16_t *guest=w16ui_scope_block(c,s,count*4u+4u);if(!guest)return 0;
    for(uint32_t i=0;i<count;i++){guest[2*i]=(int16_t)native[i].x;guest[2*i+1]=(int16_t)native[i].y;}
    return !count || w16ui_write(c,p,guest,count*4u);
}

/* ------------------------------------------------------------------ KERNEL files on the task's DOS session */
static int dos(struct w16ui *c,struct w16ui_dos_regs *r) {
    if(!c->ops.task_dos || !c->ops.task_dos(c->opaque,r)){r->flags|=1u;r->ax=31;}   /* ERROR_GEN_FAILURE */
    if(r->flags&1u){last_error(c,r->ax);return 0;}
    return 1;
}
/* The guest name in the OEM code page, in a temporary guest block the DOS session reads (DS:DX). */
static int oem_name(struct w16ui *c,struct w16ui_scope *s,uint32_t name,uint32_t *temporary) {
    *temporary=0;
    if(!name){last_error(c,3);return 2;}   /* ERROR_PATH_NOT_FOUND */
    const char *ansi=w16ui_scope_string(c,s,name,0);if(!ansi)return 0;
    unsigned n=0;while(ansi[n])n++;
    if(n>=260){last_error(c,206);return 2;}   /* ERROR_FILENAME_EXCED_RANGE */
    char *oem=w16ui_scope_block(c,s,n+1);if(!oem)return 0;
    NATIVE("user32.dll","CharToOemBuffA",int,(const char *,char *,uint32_t));
    for(unsigned i=0;i<=n;i++)oem[i]=ansi[i];
    call(ansi,oem,n);oem[n]=0;
    if(!c->ops.temporary || !c->ops.temporary(c->opaque,n+1,temporary))return w16ui_fail(c,8,"win16-file-name-block");
    if(!w16ui_write(c,*temporary,oem,n+1)){c->ops.free_temporary(c->opaque,*temporary);*temporary=0;return 0;}
    return 1;
}
static void release(struct w16ui *c,uint32_t temporary){if(temporary)c->ops.free_temporary(c->opaque,temporary);}
/* WIN32_FIND_DATA, written by INT 21h 714Eh/714Fh with SI=0 in exactly KERNEL32's layout (318 bytes: attributes,
 * three FILETIMEs, size high/low, two reserved DWORDs, cFileName[260], cAlternateFileName[14]); the names come
 * back in ANSI as from FindFirstFileA. */
static int find_ansi(struct w16ui *c,struct w16ui_scope *s,uint32_t data) {
    uint8_t *record=w16ui_scope_block(c,s,318);if(!record || !w16ui_read(c,data,record,318))return 0;
    NATIVE("user32.dll","OemToCharBuffA",int,(const char *,char *,uint32_t));
    unsigned n=0;while(n<260 && record[0x2c+n])n++;call((const char *)record+0x2c,(char *)record+0x2c,n);
    n=0;while(n<14 && record[0x130+n])n++;call((const char *)record+0x130,(char *)record+0x130,n);
    return w16ui_write(c,data,record,318);
}
/* The calling task's current directory as an ANSI "X:\path" (INT 21h 19h and 47h of its DOS session): 1, 0 for a
 * bridge failure, 2 for a DOS error (the last error is set). */
static int task_directory(struct w16ui *c,char path[68]) {
    struct w16ui_dos_regs r={.ax=0x1900};uint32_t block;
    if(!dos(c,&r))return 2;
    path[0]=(char)('A'+(r.ax&255));path[1]=':';path[2]='\\';path[3]=0;
    if(!c->ops.temporary || !c->ops.temporary(c->opaque,64,&block))return w16ui_fail(c,8,"win16-directory-block");
    r=(struct w16ui_dos_regs){.ax=0x4700,.ds=(uint16_t)(block>>16),.si=(uint16_t)block};
    int ok=dos(c,&r);int read=ok && w16ui_read(c,block,path+3,64);release(c,block);
    if(!ok)return 2;
    if(!read)return 0;
    path[67]=0;
    NATIVE("user32.dll","OemToCharBuffA",int,(const char *,char *,uint32_t));
    unsigned n=0;while(path[n])n++;call(path,path,n);
    return 1;
}
static int kernel_files(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    struct w16ui_dos_regs r={0};uint32_t name=0;int ok;
    *out=0;
    switch(e->ordinal) {
    /* CreateDirectory16 (file.c, the reserved pointer ignored as CreateDirectoryA's security attributes are on
     * Windows 9x), RemoveDirectory16, DeleteFile16: INT 21h 39h, 3Ah, 41h. */
    case 144: case 145: case 146:
        if((ok=oem_name(c,s,a[0],&name))!=1)return ok==2;
        r.ax=e->ordinal==144?0x3900:e->ordinal==145?0x3a00:0x4100;r.ds=(uint16_t)(name>>16);r.dx=(uint16_t)name;
        *out=dos(c,&r);release(c,name);return 1;
    /* GetFileAttributes16 / SetFileAttributes16: INT 21h 4300h/4301h; INVALID_FILE_ATTRIBUTES on failure. The
     * settable bits are read-only, hidden, system and archive (FILE_ATTRIBUTE_NORMAL is "none of them"). */
    case 420: case 421:
        if((ok=oem_name(c,s,a[0],&name))!=1){*out=e->ordinal==420?0xffffffffu:0;return ok==2;}
        r.ax=e->ordinal==420?0x4300:0x4301;r.cx=(uint16_t)(e->ordinal==421?a[1]&0x27u:0);r.ds=(uint16_t)(name>>16);r.dx=(uint16_t)name;
        ok=dos(c,&r);release(c,name);
        *out=e->ordinal==420?(ok?r.cx:0xffffffffu):(uint32_t)ok;return 1;
    /* GetCurrentDirectory16 (KERNEL32 semantics): "X:\path"; the length without the NUL, or the size needed with it
     * when the buffer is too small (the buffer then is left alone). INT 21h 19h and 47h. */
    case 411: {
        char path[68];
        if((ok=task_directory(c,path))!=1)return ok==2;
        unsigned n=0;while(path[n])n++;
        if(a[0]>n){if(!w16ui_write(c,a[1],path,n+1))return 0;*out=n;}
        else *out=n+1;
        return 1;
    }
    /* SetCurrentDirectory16 (file.c: SetCurrentDirectoryA, which also makes a named drive current): INT 21h 3Bh,
     * then 0Eh for "X:...". */
    case 412: {
        const char *text=w16ui_scope_string(c,s,a[0],0);if(!text)return 0;
        if((ok=oem_name(c,s,a[0],&name))!=1)return ok==2;
        r.ax=0x3b00;r.ds=(uint16_t)(name>>16);r.dx=(uint16_t)name;ok=dos(c,&r);release(c,name);
        if(ok && text[0] && text[1]==':') {
            unsigned drive=(unsigned)((text[0]|0x20)-'a');
            r=(struct w16ui_dos_regs){.ax=0x0e00,.dx=(uint16_t)drive};
            if(drive<26)ok=dos(c,&r);
        }
        *out=ok;return 1;
    }
    /* FindFirstFile16/FindNextFile16/FindClose16 (file.c: KERNEL32's search under a 16-bit handle): the long-name
     * search of the task's session (INT 21h 714Eh with every file and directory attribute allowed, SI=0 for
     * FILETIMEs; 714Fh; 71A1h). No match is ERROR_FILE_NOT_FOUND for FindFirstFile, as KERNEL32 answers; a
     * failed search gives INVALID_HANDLE_VALUE16. The handle is the session's search handle (1..FFFEh, per task). */
    case 413:
        *out=0xffffu;
        if((ok=oem_name(c,s,a[0],&name))!=1)return ok==2;
        r.ax=0x714e;r.cx=0x0037;r.si=0;r.ds=(uint16_t)(name>>16);r.dx=(uint16_t)name;r.es=(uint16_t)(a[1]>>16);r.di=(uint16_t)a[1];
        ok=dos(c,&r);release(c,name);
        if(!ok){if(r.ax==18)last_error(c,2);return 1;}
        if(!find_ansi(c,s,a[1]))return 0;
        *out=r.ax;return 1;
    case 414:
        if((uint16_t)a[0]==0xffffu){last_error(c,6);return 1;}
        r.ax=0x714f;r.bx=(uint16_t)a[0];r.si=0;r.es=(uint16_t)(a[1]>>16);r.di=(uint16_t)a[1];
        if(!dos(c,&r))return 1;
        if(!find_ansi(c,s,a[1]))return 0;
        *out=1;return 1;
    case 415:
        if((uint16_t)a[0]==0xffffu){last_error(c,6);return 1;}
        r.ax=0x71a1;r.bx=(uint16_t)a[0];*out=dos(c,&r);return 1;
    /* GetDiskFreeSpace16 (file.c: GetDiskFreeSpaceA): INT 21h 36h on the root's drive (NULL: the current one);
     * every non-NULL output DWORD is written. */
    case 422: {
        unsigned drive=0;
        if(a[0]) {
            const char *root=w16ui_scope_string(c,s,a[0],0);if(!root)return 0;
            if(root[0] && root[1]==':')drive=(unsigned)((root[0]|0x20)-'a')+1u;
            if(drive>26){last_error(c,15);return 1;}   /* ERROR_INVALID_DRIVE */
        }
        r.ax=0x3600;r.dx=(uint16_t)drive;
        if(!c->ops.task_dos || !c->ops.task_dos(c->opaque,&r) || r.ax==0xffffu){last_error(c,15);return 1;}
        uint32_t values[4]={r.ax,r.cx,r.bx,r.dx};   /* sectors per cluster, bytes per sector, free, total clusters */
        for(unsigned i=0;i<4;i++)if(a[1+i] && !w16ui_write(c,a[1+i],&values[i],4))return 0;
        *out=1;return 1;
    }
    /* IsPeFormat16 (file.c): whether the file (by name, else the open handle) has an MZ header whose e_lfanew
     * names "PE\0\0". Read through the task's own DOS handles. */
    case 431: {
        uint32_t block;uint16_t handle=(uint16_t)a[1];int opened=0;
        if(!a[0] && handle==0xffffu)return 1;   /* HFILE_ERROR16 */
        if(!c->ops.temporary || !c->ops.temporary(c->opaque,64,&block))return w16ui_fail(c,8,"win16-pe-probe-block");
        if(a[0]) {
            if((ok=oem_name(c,s,a[0],&name))!=1){release(c,block);return ok==2;}
            r.ax=0x3d00;r.ds=(uint16_t)(name>>16);r.dx=(uint16_t)name;ok=dos(c,&r);release(c,name);
            if(!ok){release(c,block);return 1;}
            handle=r.ax;opened=1;
        }
        uint8_t header[64];uint32_t magic=0;
        r=(struct w16ui_dos_regs){.ax=0x4200,.bx=handle};ok=dos(c,&r);
        if(ok){r=(struct w16ui_dos_regs){.ax=0x3f00,.bx=handle,.cx=64,.ds=(uint16_t)(block>>16),.dx=(uint16_t)block};ok=dos(c,&r) && r.ax==64;}
        if(ok)ok=w16ui_read(c,block,header,64) && header[0]=='M' && header[1]=='Z';
        if(ok) {
            uint32_t lfanew=(uint32_t)header[60]|(uint32_t)header[61]<<8|(uint32_t)header[62]<<16|(uint32_t)header[63]<<24;
            r=(struct w16ui_dos_regs){.ax=0x4200,.bx=handle,.cx=(uint16_t)(lfanew>>16),.dx=(uint16_t)lfanew};ok=dos(c,&r);
            if(ok){r=(struct w16ui_dos_regs){.ax=0x3f00,.bx=handle,.cx=4,.ds=(uint16_t)(block>>16),.dx=(uint16_t)block};ok=dos(c,&r) && r.ax==4;}
            if(ok)ok=w16ui_read(c,block,&magic,4);
        }
        if(opened){r=(struct w16ui_dos_regs){.ax=0x3e00,.bx=handle};(void)dos(c,&r);}
        release(c,block);
        *out=ok && magic==0x00004550u;return 1;
    }
    }
    return w16ui_fail(c,50,"win16-kernel-file-export");
}

/* ------------------------------------------------------------------ KERNEL, other */
static int kernel(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    switch(e->ordinal) {
    /* FileCDR: Windows 98 SE KRNL386.EXE's entry is "xor ax,ax; xor dx,dx; retf 4": no change-notification
     * callback is kept and the answer is NULL (Wine 10.0 file.c FileCDR16 answers TRUE as a stub instead). */
    case 130:*out=0;return 1;
    /* GetVersionEx16 (kernel.c): KERNEL32 GetVersionExA into the OSVERSIONINFO16 (the same 148 bytes); a smaller
     * dwOSVersionInfoSize is ERROR_INSUFFICIENT_BUFFER. */
    case 149: {
        uint32_t size;if(!w16ui_read(c,a[0],&size,4))return 0;
        if(size<148){last_error(c,122);*out=0;return 1;}
        uint32_t *info=w16ui_scope_block(c,s,148);if(!info)return 0;
        info[0]=148;for(unsigned i=1;i<37;i++)info[i]=0;
        NATIVE("kernel32.dll","GetVersionExA",int,(void *));
        if(!call(info)){*out=0;return 1;}
        info[0]=size;*out=w16ui_write(c,a[0],info,148);return *out!=0;
    }
    /* lstrcatn16 (kernel.c): src appended while the whole string, NUL included, stays within n bytes. */
    case 352: {
        const char *dst=w16ui_scope_string(c,s,a[0],0);if(!dst)return 0;
        int n=(int16_t)a[2];unsigned length=0;while(dst[length])length++;
        *out=a[0];
        if((n-=(int)length)<=0)return 1;
        const char *src=w16ui_scope_string(c,s,a[1],0);if(!src)return 0;
        unsigned k=0;while(src[k] && (int)k+1<n)k++;
        if(k>65535u-(a[0]&65535u)-length)return w16ui_fail(c,487,"win16-string-output-range");
        const char zero=0;
        return (!k || w16ui_write(c,a[0]+length,src,k)) && w16ui_write(c,a[0]+length+k,&zero,1);
    }
    }
    if(!c->ops.kernel)return w16ui_fail(c,50,"win16-kernel-runtime-unbound");
    uint32_t value;if(!c->ops.kernel(c->opaque,e->ordinal,a,&value))return 0;
    *out=value;return 1;
}

/* ------------------------------------------------------------------ USER */
/* DefFrameProc16 (window.c): DefFrameProcA with the MDI client of the call. The bridge's message conversion
 * (w16ui_send) calls one window procedure, so the client is held for that synchronous call; a nested frame call
 * restores the outer one on return. */
static uintptr_t frame_client,frame_address;
static LRESULT W32API frame_procedure(HWND hwnd,UINT message,WPARAM wp,LPARAM lp) {
    return ((LRESULT (W32API *)(HWND,HWND,UINT,WPARAM,LPARAM))frame_address)(hwnd,(HWND)frame_client,message,wp,lp);
}
/* GrayString16 and LineDDA16, EnumTaskWindows16 (user.c, gdi.c, window.c): the native function calls back into the
 * 16-bit procedure, Pascal, with the words Wine pushes. */
struct relay {struct w16ui *c;uint32_t procedure,data;uintptr_t dc;uint16_t temporary_dc;int failed;};
struct gray_text {struct relay relay;char text[1];};
static BOOL W32API gray_relay(HDC dc,LPARAM parameter,int length) {
    struct relay *g=(struct relay *)parameter;struct w16ui *c=g->c;uint16_t guest;uint32_t result=0;
    if(g->failed || c->dying || !w16ui_handle16(c,W16UI_DC,(uintptr_t)dc,&guest)){g->failed=1;return 0;}
    if((uintptr_t)dc!=g->dc)g->temporary_dc=guest;   /* GrayStringA's own memory DC: forgotten after the call */
    uint16_t words[4]={guest,(uint16_t)(g->data>>16),(uint16_t)g->data,(uint16_t)length};
    if(!c->ops.invoke_words(c->opaque,g->procedure,0,words,4,1,&result)){g->failed=1;return 0;}
    return (uint16_t)result!=0;
}
static BOOL W32API gray_text_relay(HDC dc,LPARAM parameter,int length) {
    struct gray_text *t=(struct gray_text *)(parameter-offsetof(struct gray_text,text));
    return gray_relay(dc,(LPARAM)&t->relay,length);
}
static void W32API line_relay(int x,int y,LPARAM parameter) {
    struct relay *g=(struct relay *)parameter;struct w16ui *c=g->c;uint32_t result;
    if(g->failed || c->dying)return;
    uint16_t words[4]={(uint16_t)x,(uint16_t)y,(uint16_t)(g->data>>16),(uint16_t)g->data};
    if(!c->ops.invoke_words(c->opaque,g->procedure,0,words,4,0,&result))g->failed=1;
}
static BOOL W32API window_relay(HWND hwnd,LPARAM parameter) {
    struct relay *g=(struct relay *)parameter;struct w16ui *c=g->c;uint16_t guest;uint32_t result=0;
    if(g->failed || c->dying || !w16ui_handle16(c,W16UI_WINDOW,(uintptr_t)hwnd,&guest)){g->failed=1;return 0;}
    uint16_t words[3]={guest,(uint16_t)(g->data>>16),(uint16_t)g->data};
    if(!c->ops.invoke_words(c->opaque,g->procedure,0,words,3,1,&result)){g->failed=1;return 0;}
    return (uint16_t)result!=0;
}
/* BeginDeferWindowPos16 .. EndDeferWindowPos16 (window.c): the native HDWP under a 16-bit handle of this group. */
#define DEFER_SLOTS 32u
#define DEFER_BASE 0xde00u
static struct {struct w16ui *ui;uintptr_t native;} defer[DEFER_SLOTS];
static int defer_slot(struct w16ui *c,uint32_t value) {
    unsigned slot=(uint16_t)value-DEFER_BASE;
    if((uint16_t)value<DEFER_BASE || slot>=DEFER_SLOTS || defer[slot].ui!=c || !defer[slot].native)return -1;
    return (int)slot;
}
static uint16_t system_modal[1];   /* SetSysModalWindow16 (window.c): the last window named, per process */
static int scroll_info(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,uintptr_t *out) {
    /* SetScrollInfo16/GetScrollInfo16 (window.c) pass the caller's SCROLLINFO to USER32 unchanged: the Windows 95
     * structure of 32-bit fields (28 bytes) for a 16-bit caller as for a 32-bit one. */
    uintptr_t hwnd;uint32_t info[7];
    if(!window(c,a[0],&hwnd) || !w16ui_read(c,a[2],info,sizeof(info)))return 0;
    if(e->ordinal==475){NATIVE("user32.dll","SetScrollInfo",int,(HWND,int,uint32_t *,int));*out=(uint16_t)call((HWND)hwnd,(int16_t)a[1],info,(uint16_t)a[3]!=0);return 1;}
    NATIVE("user32.dll","GetScrollInfo",int,(HWND,int,uint32_t *));
    *out=call((HWND)hwnd,(int16_t)a[1],info)!=0;
    return !*out || w16ui_write(c,a[2],info,sizeof(info));
}
/* DlgDirList16 / DlgDirListComboBox16 (Wine 10.0 dialog.c: DlgDirListA / DlgDirListComboBoxA). USER32 lists relative
 * to the process's current directory, makes the specification's directory current and leaves the file part in the
 * caller's buffer. A Win16 task's directory lives in its DOS session (KERNEL.411/412 above), so it is made the
 * process's directory for the call, and the directory USER32 leaves current goes back to the session (INT 21h 0Eh
 * and 3Bh), as Windows 98's USER changes the task's own current directory. DDL_DRIVES alone implies DDL_EXCLUSIVE in
 * Win16 (Wine, after the Windows 3.1 documentation). */
static int dir_list(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    uintptr_t hwnd;if(!window(c,a[0],&hwnd))return 0;
    char *spec=0;unsigned n=0;
    if(a[1]) {
        const char *text=w16ui_scope_string(c,s,a[1],0);if(!text)return 0;
        while(text[n])n++;
        spec=w16ui_scope_block(c,s,n+1u);if(!spec)return 0;
        for(unsigned i=0;i<=n;i++)spec[i]=text[i];
    }
    unsigned attributes=(uint16_t)a[4];if(attributes==0x4000u)attributes|=0x8000u;
    char path[68],native[260];int ok=task_directory(c,path);
    if(ok!=1){if(!ok)return 0;*out=0;return 1;}
    {NATIVE("kernel32.dll","SetCurrentDirectoryA",int,(const char *));if(!call(path)){*out=0;return 1;}}
    NATIVE("user32.dll",e->ordinal==100?"DlgDirListA":"DlgDirListComboBoxA",int,(HWND,char *,int,int,unsigned));
    *out=(uint16_t)call((HWND)hwnd,spec,(int16_t)a[2],(int16_t)a[3],attributes);
    if(spec && n){unsigned k=0;while(k<n && spec[k])k++;if(!w16ui_write(c,a[1],spec,k+1u))return 0;}
    {NATIVE("kernel32.dll","GetCurrentDirectoryA",uint32_t,(uint32_t,char *));uint32_t k=call(sizeof(native),native);if(!k || k>=sizeof(native))return 1;}
    if(native[1]!=':')return 1;
    {NATIVE("user32.dll","CharToOemBuffA",int,(const char *,char *,uint32_t));unsigned k=0;while(native[k])k++;call(native,native,k);}
    uint32_t name;unsigned k=0;while(native[k])k++;
    if(!c->ops.temporary || !c->ops.temporary(c->opaque,k+1u,&name))return w16ui_fail(c,8,"win16-file-name-block");
    if(!w16ui_write(c,name,native,k+1u)){release(c,name);return 0;}
    struct w16ui_dos_regs r={.ax=0x0e00,.dx=(uint16_t)((native[0]|0x20)-'a')};
    if(dos(c,&r)){r=(struct w16ui_dos_regs){.ax=0x3b00,.ds=(uint16_t)(name>>16),.dx=(uint16_t)name};dos(c,&r);}
    release(c,name);
    return 1;
}
/* DlgDirSelect16 / DlgDirSelectComboBox16 (128 bytes, Wine) and their Ex forms: DlgDirSelectExA / ...ComboBoxExA. */
static int dir_select(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    uintptr_t hwnd;if(!window(c,a[0],&hwnd))return 0;
    int ex=e->ordinal==422 || e->ordinal==423,combo=e->ordinal==194 || e->ordinal==423;
    int length=ex?(int16_t)a[2]:128,id=(int16_t)(ex?a[3]:a[2]);
    if(length<=0){*out=0;return 1;}
    if((uint32_t)length>65536u-(a[1]&65535u))return w16ui_fail(c,487,"win16-dlgdirselect-buffer");
    char *text=w16ui_scope_block(c,s,(uint32_t)length+1u);if(!text)return 0;
    text[0]=0;
    NATIVE("user32.dll",combo?"DlgDirSelectComboBoxExA":"DlgDirSelectExA",int,(HWND,char *,int,int));
    *out=call((HWND)hwnd,text,length,id)!=0;
    unsigned k=0;while(k+1u<(unsigned)length && text[k])k++;text[k]=0;
    return w16ui_write(c,a[1],text,k+1u);
}
/* USER.499-534, the Windows for Workgroups network interface (Wine 10.0 network.c, winnet16.h). Windows' USER
 * forwards these to the network driver its configuration names; CiukiOS has no 16-bit network driver, so each answers as
 * USER does without one: WN_NOT_SUPPORTED (1), WNetErrorText FALSE, WNetGetCaps the Windows 3.1 interface version
 * and the one connection function the bridge serves (USER.512 WNetGetConnection), WNetGetDirectoryType the drive's
 * type (Wine's implementation), WNetGetUser the logged-on user through MPR (Wine's implementation). The print-job
 * functions 501-511 stay WN_NOT_SUPPORTED: WNetGetCaps(WNNC_PRINTING) answers 0, which tells a program there are
 * none (Windows 3.1 DDK, WNetGetCaps). */
static int wnet(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    switch(e->ordinal) {
    case 499:*out=0;return 1;                                    /* WNetErrorText: no text */
    case 513: {                                                  /* WNetGetCaps */
        uint16_t index=(uint16_t)a[0];
        *out=index==0x0001?0x030au:index==0x0006?0x0004u:0;     /* WNNC_SPEC_VERSION 3.10; WNNC_CON_GetConnections */
        return 1;
    }
    case 516: {                                                  /* WNetGetUser(LPSTR, LPINT16 size): Wine WNetGetUser16 */
        int16_t size;
        if(!a[0] || !a[1] || !w16ui_read(c,a[1],&size,2)){*out=4;return 1;}          /* WN_BAD_POINTER */
        uint32_t room=size>0?(uint32_t)size:0u;
        if(room>65536u-(a[0]&65535u))room=65536u-(a[0]&65535u);
        char *name=w16ui_scope_block(c,s,room+1u);if(!name)return 0;
        uint32_t length=room;
        NATIVE("mpr.dll","WNetGetUserA",uint32_t,(const char *,char *,uint32_t *));
        uint32_t error=call(0,name,&length);
        if(!error){unsigned k=0;while(k<room && name[k])k++;if(k<room)k++;if(!w16ui_write(c,a[0],name,k))return 0;}
        size=(int16_t)(length>32767u?32767u:length);
        if((!error || error==234) && !w16ui_write(c,a[1],&size,2))return 0;
        *out=!error?0:error==234?3:error==487?4:error==1222?1:error==2250?0x30:2;   /* MORE_DATA, BAD_POINTER, NOT_SUPPORTED, NOT_CONNECTED, NET_ERROR */
        return 1;
    }
    case 530: {                                                  /* WNetGetDirectoryType(name, LPINT16 type) */
        const char *name=a[0]?w16ui_scope_string(c,s,a[0],0):0;if(a[0] && !name)return 0;
        char root[4]={0,':','\\',0};const char *query=0;
        if(name && name[0] && name[1]==':'){root[0]=name[0];query=root;}
        NATIVE("kernel32.dll","GetDriveTypeA",unsigned,(const char *));
        unsigned type=call(query);if(type==1)type=call(0);       /* DRIVE_NO_ROOT_DIR: the current drive */
        int16_t value=type==4?1:0;                               /* DRIVE_REMOTE: WNDT_NETWORK, else WNDT_NORMAL */
        if(!w16ui_write(c,a[1],&value,2))return 0;
        *out=0;return 1;
    }
    }
    *out=1;return 1;                                             /* WN_NOT_SUPPORTED */
}
/* ------------------------------------------------------------------ USER.606 FormatMessage */
/* FormatMessage(DWORD dwFlags, LPCSTR lpSource, UINT wMessageId, UINT wLanguageId, LPSTR lpBuffer, UINT nSize, LPDWORD
 * lpArgs), ported from Windows 98 SE USER.EXE ordinal 606 (a 16-bit formatter, disassembled locally; Windows 98 SE
 * PROGMAN.EXE imports it). Wine 10.0's FormatMessage16 (user.exe16) hands each insert's segmented pointer to the host
 * vsnprintf, so only its outline matches. Windows 98's rules, kept here:
 *  - 0 for a language other than 0, a null lpBuffer selector or a flag above 3FFFh; FORMAT_MESSAGE_ALLOCATE_BUFFER
 *    (100h) formats up to 7FFEh bytes into a LocalAlloc(LMEM_ZEROINIT) block of the caller's DS whose handle goes to
 *    *(HLOCAL16 *)lpBuffer (0 when the text is empty), otherwise the text must fit nSize with its NUL;
 *  - the source is lpSource (FROM_STRING 400h, a null selector fails), else LoadString(LOWORD(lpSource) (FROM_HMODULE
 *    800h) or USER (FROM_SYSTEM 1000h), wMessageId, 255 bytes); none of the three fails;
 *  - %1..%99 take the insert's DWORD from lpArgs, read in order as a va_list of DWORDs (inserts already read are
 *    remembered), and print it with wsprintf and the insert's !format! (default %s), which may name up to two '*':
 *    each takes the next DWORD, passed after the insert's own; a !format! of 30 bytes or more fails; with
 *    FORMAT_MESSAGE_IGNORE_INSERTS (200h) or a null lpArgs the insert is copied as "%n", or "%n!format!" when the
 *    format is not %s;
 *  - %0 ends the text, %! %t %b %r give '!', tab, space, CR, '%' then a line feed gives CR LF, any other character
 *    after '%' is itself (after '%' too with IGNORE_INSERTS); a CR (LF) or LF in the text is CR LF with width 0,
 *    else a CR (LF) is a space; with a width (dwFlags low byte) other than FFh a space at or past it breaks the line.
 * The column follows Windows' bookkeeping exactly, including its count after %t. Deviation: USER's string table of
 * FROM_SYSTEM is Windows' own resource, which the builtin USER does not carry: such a message is not found (0), as
 * Windows answers for an id its table lacks. Text past the work buffer fails (Windows writes past its block). */
#define FM_ALLOCATE 0x100u
#define FM_IGNORE_INSERTS 0x200u
#define FM_FROM_STRING 0x400u
#define FM_FROM_HMODULE 0x800u
#define FM_FROM_SYSTEM 0x1000u
static char fm_work[0x10000];  /* Windows' work block, GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, nSize + 1) */
/* One insert through USER.420 wsprintf (format.c), as Windows 98 calls its wsprintf: a far argument list holding the
 * insert's DWORD and the DWORDs its '*' took. */
static int fm_insert(struct w16ui *c,struct w16ui_scope *s,const char *format,const uint32_t values[3],char *text,unsigned *length) {
    uint32_t block=0;uintptr_t written=0;
    if(!c->ops.temporary || !c->ops.temporary(c->opaque,32+12+1024,&block))return w16ui_fail(c,8,"win16-formatmessage-temporary");
    unsigned n=0;while(format[n])n++;
    int ok=w16ui_write(c,block,format,n+1) && w16ui_write(c,block+32,values,12);
    if(ok){uint32_t args[16]={block+44,block};args[15]=block+32;ok=w16ui_wsprintf(c,args,s,&written);}
    if(ok)ok=w16ui_read(c,block+44,text,(unsigned)written+1);
    c->ops.free_temporary(c->opaque,block);
    *length=(unsigned)written;return ok;
}
static int format_message(struct w16ui *c,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    uint32_t flags=a[0],source=a[1],buffer=a[4],args=a[6],cursor=a[6];
    unsigned size=(uint16_t)a[5],width=flags&0xffu,cap,at=0,column=0,insert_at=0,cached=0;
    uint32_t cache[128];char loaded[256],text[1025];const char *p;
    *out=0;
    if((uint16_t)a[3] || !(buffer>>16) || (flags&0xffffc000u))return 1;
    if(flags&FM_ALLOCATE)size=0x7ffe;
    cap=size+1u;
    if(flags&FM_FROM_STRING) {
        if(!(source>>16))return 1;
        if(!(p=w16ui_scope_string(c,s,source,0)))return 0;
    } else if(flags&(FM_FROM_HMODULE|FM_FROM_SYSTEM)) {
        uint16_t module=flags&FM_FROM_HMODULE?(uint16_t)source:0;   /* FROM_SYSTEM: USER's table, not carried */
        if(!w16ui_module_string(c,module,(uint16_t)a[2],loaded,255))return 1;
        p=loaded;
    } else return 1;
#define FM_PUT(ch) do{if(at>=cap)return 1;fm_work[at++]=(char)(ch);}while(0)
    while(*p) {
        if(*p!='%') {
            char ch=*p++;
            if(ch=='\r'){if(*p=='\n')p++;ch=width?' ':'\n';}
            if(ch=='\n' || (ch==' ' && width && width!=0xffu && column>=width)){FM_PUT('\r');FM_PUT('\n');column=0;}
            else {FM_PUT(ch);column++;}
            continue;
        }
        int counted=1;char d=*++p;
        insert_at=at;
        if(d>='1' && d<='9') {
            unsigned number=(unsigned)(d-'0'),f=1,stars=0,n=0;char format[32]={'%'};
            if(*++p>='0' && *p<='9')number=number*10+(unsigned)(*p++-'0');
            if(*p=='!') {
                for(p++;*p!='!';p++) {
                    if(!*p || f>=31)return 1;
                    if(*p=='*' && stars++>1)return 1;
                    format[f++]=*p;
                }
                p++;
            } else format[f++]='s';
            format[f]=0;
            if(!(flags&FM_IGNORE_INSERTS) && (args>>16)) {
                uint32_t values[3]={0,0,0};
                while(cached<number) {
                    if(cached>=sizeof(cache)/sizeof(*cache) || !w16ui_read(c,cursor,&cache[cached],4))return 0;
                    cached++;cursor+=4;
                }
                values[0]=cache[number-1];
                for(unsigned k=0;k<stars;k++) {
                    if(cached>=sizeof(cache)/sizeof(*cache) || !w16ui_read(c,cursor,&cache[cached],4))return 0;
                    values[k+1]=cache[cached++];cursor+=4;
                }
                if(!fm_insert(c,s,format,values,text,&n))return 0;
            } else {   /* "%%%lu" or "%%%lu!%s!" */
                int plain=format[1]=='s' && !format[2];
                text[n++]='%';
                if(number>=10)text[n++]=(char)('0'+number/10);
                text[n++]=(char)('0'+number%10);
                if(!plain){text[n++]='!';for(unsigned k=1;format[k];k++)text[n++]=format[k];text[n++]='!';}
            }
            for(unsigned k=0;k<n;k++)FM_PUT(text[k]);
        }
        else if(d=='0')break;
        else if(!d)return 1;
        else if(d=='!'){FM_PUT('!');p++;}
        else if(d=='t'){FM_PUT('\t');p++;column=(column&7u)?(column+7u)&~7u:column+8u;}
        else if(d=='b'){FM_PUT(' ');p++;}
        else if(d=='r'){FM_PUT('\r');p++;counted=0;}
        else if(d=='\n'){FM_PUT('\r');FM_PUT('\n');p++;counted=0;}
        else {if(flags&FM_IGNORE_INSERTS)FM_PUT('%');FM_PUT(d);p++;}
        column=counted?column+(at-insert_at):0;
    }
    FM_PUT(0);
#undef FM_PUT
    unsigned total=at,length=0;
    while(fm_work[length])length++;   /* lstrcpyn stops at a NUL an insert wrote */
    if(flags&FM_ALLOCATE) {
        uint32_t handle=0,far=0,zero=0,args2[2]={0x40 /* LMEM_ZEROINIT */,total};
        if(!c->ops.kernel || !w16ui_write(c,buffer,&zero,2))return 0;
        if(!c->ops.kernel(c->opaque,5,args2,&handle))return 0;
        if(!(uint16_t)handle)return 1;
        uint32_t lock[1]={handle};
        if(!c->ops.kernel(c->opaque,8,lock,&far) || !far || !w16ui_write(c,far,fm_work,length) || !w16ui_write(c,far+length,&zero,1))return 0;
        (void)c->ops.kernel(c->opaque,9,lock,&far);
        if(total-1) {if(!w16ui_write(c,buffer,&handle,2))return 0;}
        else (void)c->ops.kernel(c->opaque,7,lock,&far);
    } else {
        uint32_t zero=0;
        if(size<total)return 1;
        if(!w16ui_write(c,buffer,fm_work,length) || !w16ui_write(c,buffer+length,&zero,1))return 0;
    }
    *out=total-1;return 1;
}
static int user(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    uintptr_t hwnd=0,other=0;
    if(e->ordinal==606)return format_message(c,a,s,out);
    if(e->ordinal==100 || e->ordinal==195)return dir_list(c,e,a,s,out);
    if(e->ordinal==99 || e->ordinal==194 || e->ordinal==422 || e->ordinal==423)return dir_select(c,e,a,s,out);
    if(e->ordinal>=499 && e->ordinal<=534)return wnet(c,e,a,s,out);
    switch(e->ordinal) {
    /* DumpIcon16 (cursoricon.c): the lengths and bit pointers of a CURSORICONINFO block (12 bytes: hot spot, width,
     * height, bytes per XOR row, planes, bits), its word-aligned AND mask first. */
    case 459: {
        uint16_t info[6];if(!a[0] || !w16ui_read(c,a[0],info,sizeof(info))){*out=0;return 1;}
        uint32_t xor_size=(uint32_t)info[3]*info[4],and_size=(uint32_t)info[3]*(((uint32_t)info[2]+15u)/16u*2u);
        uint32_t and_bits=a[0]+12u,xor_bits=a[0]+12u+and_size;uint16_t length=(uint16_t)(12u+and_size+xor_size);
        if((a[1] && !w16ui_write(c,a[1],&length,2)) || (a[2] && !w16ui_write(c,a[2],&xor_bits,4)) ||
           (a[3] && !w16ui_write(c,a[3],&and_bits,4)))return 0;
        *out=(xor_size&0xffffu)|(xor_size&0xffffu)<<16;return 1;
    }
    /* WindowFromPoint16 / ChildWindowFromPoint16 (window.c): the POINT16 travels by value in a long. */
    case 30: {
        POINT p={(int16_t)a[0],(int16_t)(a[0]>>16)};
        NATIVE("user32.dll","WindowFromPoint",HWND,(POINT));
        return handle16(c,W16UI_WINDOW,(uintptr_t)call(p),out);
    }
    case 191: {
        POINT p={(int16_t)a[1],(int16_t)(a[1]>>16)};
        if(!window(c,a[0],&hwnd))return 0;
        NATIVE("user32.dll","ChildWindowFromPointEx",HWND,(HWND,POINT,unsigned));
        return handle16(c,W16UI_WINDOW,(uintptr_t)call((HWND)hwnd,p,0),out);   /* CWP_ALL, as ChildWindowFromPoint */
    }
    case 258: { /* MapWindowPoints16 */
        uint32_t count=(uint16_t)a[3];
        if(!window(c,a[0],&hwnd) || !window(c,a[1],&other))return 0;
        POINT *p=points32(c,s,a[2],count);if(!p)return 0;
        NATIVE("user32.dll","MapWindowPoints",int,(HWND,HWND,POINT *,unsigned));
        *out=(uint16_t)call((HWND)hwnd,(HWND)other,p,count);
        return points16(c,s,a[2],p,count);
    }
    /* DefDlgProc16, DefMDIChildProc16, DefFrameProc16: the message is converted as for DefWindowProc16 and given to
     * USER32's DefDlgProcA / DefMDIChildProcA / DefFrameProcA. */
    case 308: case 447: {
        uintptr_t procedure=c->ops.resolve(c->opaque,"user32.dll",e->ordinal==308?"DefDlgProcA":"DefMDIChildProcA");
        if(!procedure)return w16ui_fail(c,127,"win16-native-export-missing");
        struct w16ui_message m={(uint16_t)a[0],(uint16_t)a[1],(uint16_t)a[2],a[3]};uint32_t value;
        if(!w16ui_send(c,&m,(WNDPROC)procedure,0,&value))return 0;
        *out=value;return 1;
    }
    case 445: {
        uintptr_t procedure=c->ops.resolve(c->opaque,"user32.dll","DefFrameProcA");
        if(!procedure)return w16ui_fail(c,127,"win16-native-export-missing");
        if(!window(c,a[1],&other))return 0;
        uintptr_t saved_client=frame_client,saved_address=frame_address;
        frame_client=other;frame_address=procedure;
        struct w16ui_message m={(uint16_t)a[0],(uint16_t)a[2],(uint16_t)a[3],a[4]};uint32_t value;
        int ok=w16ui_send(c,&m,frame_procedure,0,&value);
        frame_client=saved_client;frame_address=saved_address;
        if(!ok)return 0;
        *out=value;return 1;
    }
    /* PostAppMessage16 (message.c): the message posted to the task's thread (PostThreadMessageA). A message whose
     * parameters carry a pointer or a handle cannot be posted (ERROR_MESSAGE_SYNC_ONLY), as for PostThreadMessage. */
    case 116: {
        uintptr_t thread;if(!object(c,W16UI_TASK,a[0],&thread))return 0;
        if(!thread){*out=0;return 1;}
        unsigned kind=w16ui_message_class((uint16_t)a[1]);
        if(kind!=W16UI_SCALAR && kind!=W16UI_PRIVATE){last_error(c,1159);*out=0;return 1;}
        NATIVE("user32.dll","PostThreadMessageA",int,(uint32_t,unsigned,uintptr_t,intptr_t));
        *out=call((uint32_t)thread,(uint16_t)a[1],(uint16_t)a[2],(intptr_t)(int32_t)a[3])!=0;return 1;
    }
    case 163: { /* CreateCaret16 (user.c): bitmap 0 (solid) and 1 (gray) are not handles */
        uintptr_t bitmap=(uint16_t)a[1];
        if(!window(c,a[0],&hwnd) || ((uint16_t)a[1]>1 && !object(c,W16UI_GDI,a[1],&bitmap)))return 0;
        NATIVE("user32.dll","CreateCaret",int,(HWND,uintptr_t,int,int));
        call((HWND)hwnd,bitmap,(int16_t)a[2],(int16_t)a[3]);*out=0;return 1;
    }
    case 185: { /* GrayString16 (user.c) */
        uintptr_t dc,brush;
        if(!object(c,W16UI_DC,a[0],&dc) || !object(c,W16UI_GDI,a[1],&brush))return 0;
        int count=(int16_t)a[4],x=(int16_t)a[5],y=(int16_t)a[6],cx=(int16_t)a[7],cy=(int16_t)a[8];unsigned length=0;
        NATIVE("user32.dll","GrayStringA",int,(uintptr_t,uintptr_t,void *,intptr_t,int,int,int,int,int));
        if(!a[2]) {
            if(!a[3]){*out=0;return 1;}
            const char *text=counted(c,s,a[3],count>0?count:-1,&length);if(!text)return 0;
            *out=call(dc,brush,0,(intptr_t)text,count>0?count:(int)length,x,y,cx,cy)!=0;return 1;
        }
        if(!c->ops.invoke_words)return w16ui_fail(c,50,"win16-graystring-procedure");
        struct relay *g;int value;
        if(count==-1 || (count && cx && cy)) {
            g=w16ui_scope_block(c,s,sizeof(*g));if(!g)return 0;
            *g=(struct relay){c,a[2],a[3],dc,0,0};
            value=call(dc,brush,(void *)gray_relay,(intptr_t)g,count,x,y,cx,cy);
        } else {   /* the text is measured by USER32, so it gets the string itself */
            const char *text=counted(c,s,a[3],count?count:-1,&length);if(!text)return 0;
            struct gray_text *t=w16ui_scope_block(c,s,(uint32_t)sizeof(*t)+length);if(!t)return 0;
            t->relay=(struct relay){c,a[2],a[3],dc,0,0};
            for(unsigned i=0;i<length;i++)t->text[i]=text[i];
            t->text[length]=0;g=&t->relay;
            value=call(dc,brush,(void *)gray_text_relay,(intptr_t)t->text,(int)length,x,y,cx,cy);
        }
        if(g->temporary_dc)(void)w16ui_forget(c,W16UI_DC,g->temporary_dc);
        if(g->failed)return 0;
        *out=value!=0;return 1;
    }
    case 188: { /* SetSysModalWindow16 (window.c): the window is recorded and the previous one returned */
        uint16_t previous=system_modal[0];system_modal[0]=(uint16_t)a[0];*out=previous;
        w16ui_win98_shutdown_hook=w16ui_win98_shutdown;return 1;
    }
    case 196: case 197: { /* TabbedTextOut16 / GetTabbedTextExtent16 (user.c): the INT16 tab stops widened */
        uintptr_t dc;if(!object(c,W16UI_DC,a[0],&dc))return 0;
        unsigned at=e->ordinal==196?3:1,length;
        int count=(int16_t)a[at+1],tabs=(int16_t)a[at+2];uint32_t tab_pointer=a[at+3];
        const char *text=counted(c,s,a[at],count<0?0:count,&length);if(!text)return 0;
        int *stops=0;
        if(tabs>0 && tab_pointer) {
            if((uint32_t)tabs*2u>65536u-(tab_pointer&65535u))return w16ui_fail(c,487,"win16-tab-count");
            int16_t *guest=w16ui_scope_block(c,s,(uint32_t)tabs*2u);stops=w16ui_scope_block(c,s,(uint32_t)tabs*sizeof(int));
            if(!guest || !stops || !w16ui_read(c,tab_pointer,guest,(uint32_t)tabs*2u))return 0;
            for(int i=0;i<tabs;i++)stops[i]=guest[i];
        } else if(tabs<0)tabs=0;
        if(e->ordinal==196) {
            NATIVE("user32.dll","TabbedTextOutA",int32_t,(uintptr_t,int,int,const char *,int,int,const int *,int));
            *out=(uint32_t)call(dc,(int16_t)a[1],(int16_t)a[2],text,count<0?0:count,stops?tabs:0,stops,(int16_t)a[7]);return 1;
        }
        NATIVE("user32.dll","GetTabbedTextExtentA",uint32_t,(uintptr_t,const char *,int,int,const int *));
        *out=call(dc,text,count<0?0:count,stops?tabs:0,stops);return 1;
    }
    case 225: { /* EnumTaskWindows16 (window.c): EnumThreadWindows on the task's thread */
        uintptr_t thread;if(!object(c,W16UI_TASK,a[0],&thread))return 0;
        if(!thread){*out=0;return 1;}
        if(!a[1] || !c->ops.invoke_words)return w16ui_fail(c,487,"win16-enumtaskwindows-procedure");
        struct relay g={c,a[1],a[2],0,0,0};
        NATIVE("user32.dll","EnumThreadWindows",int,(uint32_t,BOOL (W32API *)(HWND,LPARAM),LPARAM));
        int value=call((uint32_t)thread,window_relay,(LPARAM)&g);
        if(g.failed)return 0;
        *out=value!=0;return 1;
    }
    case 259: { /* BeginDeferWindowPos16 */
        unsigned slot=0;while(slot<DEFER_SLOTS && defer[slot].native)slot++;
        if(slot==DEFER_SLOTS){last_error(c,8);*out=0;return 1;}
        NATIVE("user32.dll","BeginDeferWindowPos",uintptr_t,(int));
        uintptr_t native=call((int16_t)a[0]);
        if(!native){*out=0;return 1;}
        defer[slot].ui=c;defer[slot].native=native;*out=DEFER_BASE+slot;w16ui_win98_shutdown_hook=w16ui_win98_shutdown;return 1;
    }
    case 260: { /* DeferWindowPos16: insert-after HWND_TOP/BOTTOM/TOPMOST/NOTOPMOST are not handles */
        int slot=defer_slot(c,a[0]);if(slot<0){last_error(c,6);*out=0;return 1;}
        if(!window(c,a[1],&hwnd))return 0;
        uint16_t after=(uint16_t)a[2];
        if(after<=1 || after>=0xfffe)other=after>=0xfffe?(uintptr_t)(intptr_t)(int16_t)after:after;
        else if(!window(c,after,&other))return 0;
        NATIVE("user32.dll","DeferWindowPos",uintptr_t,(uintptr_t,HWND,HWND,int,int,int,int,unsigned));
        uintptr_t native=call(defer[slot].native,(HWND)hwnd,(HWND)other,(int16_t)a[3],(int16_t)a[4],(int16_t)a[5],(int16_t)a[6],(uint16_t)a[7]);
        if(!native){defer[slot].native=0;defer[slot].ui=0;*out=0;return 1;}   /* USER32 freed the structure */
        defer[slot].native=native;*out=(uint16_t)a[0];return 1;
    }
    case 261: { /* EndDeferWindowPos16 */
        int slot=defer_slot(c,a[0]);if(slot<0){last_error(c,6);*out=0;return 1;}
        uintptr_t native=defer[slot].native;defer[slot].native=0;defer[slot].ui=0;
        NATIVE("user32.dll","EndDeferWindowPos",int,(uintptr_t));
        *out=call(native)!=0;return 1;
    }
    case 368: { /* CopyIcon16 (user.c): a copy of the icon; the instance names the owner only */
        uintptr_t icon;if(!object(c,W16UI_ICON,a[1],&icon))return 0;
        NATIVE("user32.dll","CopyIcon",uintptr_t,(uintptr_t));
        return handle16(c,W16UI_ICON,call(icon),out);
    }
    case 397: { /* RegisterClassEx16 (class.c): the WNDCLASS16 inside WNDCLASSEX16 (cbSize, then the same fields,
                 * then hIconSm) registers as RegisterClass16 does. hIconSm is not passed: USER32 derives the class's
                 * small icon from hIcon, as for a NULL hIconSm (a deviation for a class with its own small icon). */
        uint32_t args[1]={a[0]+4u};
        const struct w16ui_export *entry=w16ui_find_export("USER",57,0);
        if(!entry)return w16ui_fail(c,50,"win16-registerclass-unbound");
        return w16ui_special(c,entry,args,s,out);
    }
    case 398: { /* GetClassInfoEx16: GetClassInfo16's record after cbSize, then hIconSm */
        uint32_t args[3]={a[0],a[1],a[2]+4u};
        const struct w16ui_export *entry=w16ui_find_export("USER",404,0);
        if(!entry)return w16ui_fail(c,50,"win16-getclassinfo-unbound");
        if(!w16ui_special(c,entry,args,s,out))return 0;
        if(!*out)return 1;
        uint32_t size=32;uint16_t small=0;
        if(!w16ui_read(c,a[2]+4u+12u,&small,2))return 0;   /* hIcon of the WNDCLASS16: what USER32 uses as hIconSm */
        return w16ui_write(c,a[2],&size,4) && w16ui_write(c,a[2]+30u,&small,2);
    }
    case 407: { /* CreateIcon16 (user.c): word-aligned AND and XOR bitmaps of the given size */
        uint32_t width=(uint16_t)a[1],height=(uint16_t)a[2],planes=(uint8_t)a[3],bits=(uint8_t)a[4];
        uint32_t and_bytes=((width+15u)/16u)*2u*height,xor_bytes=((width*bits+15u)/16u)*2u*height*planes;
        if(width>256 || height>256 || and_bytes>65536u-(a[5]&65535u) || xor_bytes>65536u-(a[6]&65535u))return w16ui_fail(c,87,"win16-icon-size");
        uint8_t *and_bits=w16ui_scope_block(c,s,and_bytes+1),*xor_bits=w16ui_scope_block(c,s,xor_bytes+1);
        if(!and_bits || !xor_bits || !w16ui_read(c,a[5],and_bits,and_bytes) || !w16ui_read(c,a[6],xor_bits,xor_bytes))return 0;
        NATIVE("user32.dll","CreateIcon",uintptr_t,(uintptr_t,int,int,uint8_t,uint8_t,const void *,const void *));
        return handle16(c,W16UI_ICON,call(0,(int)width,(int)height,(uint8_t)planes,(uint8_t)bits,and_bits,xor_bits),out);
    }
    case 475: case 476:return scroll_info(c,e,a,out);
    case 153: { /* ChangeMenu16 (menu.c): MF_APPEND, MF_DELETE, MF_CHANGE, MF_REMOVE, else MF_INSERT */
        uint16_t flags=(uint16_t)a[4];
        if(flags&0x0100u) {   /* MF_APPEND: AppendMenu16(hMenu, flags & ~MF_APPEND, id, data) */
            uint32_t args[4]={a[0],flags&~0x0100u,a[3],a[2]};
            const struct w16ui_export *entry=w16ui_find_export("USER",411,0);
            return entry?w16ui_special(c,entry,args,s,out):w16ui_fail(c,50,"win16-appendmenu-unbound");
        }
        if(flags&0x0200u || flags&0x1000u) {   /* MF_DELETE / MF_REMOVE */
            uintptr_t menu;if(!object(c,W16UI_MENU,a[0],&menu))return 0;
            unsigned position=flags&0x0200u?(uint16_t)a[1]:(flags&0x0400u?(uint16_t)a[1]:(uint16_t)a[3]);
            NATIVE("user32.dll",flags&0x0200u?"DeleteMenu":"RemoveMenu",int,(uintptr_t,unsigned,unsigned));
            *out=call(menu,position,flags&~(0x0200u|0x1000u))!=0;return 1;
        }
        if(flags&0x0080u) {   /* MF_CHANGE: ModifyMenu16(hMenu, pos, flags & ~MF_CHANGE, id, data) */
            uint32_t args[5]={a[0],a[1],flags&~0x0080u,a[3],a[2]};
            const struct w16ui_export *entry=w16ui_find_export("USER",414,0);
            return entry?w16ui_special(c,entry,args,s,out):w16ui_fail(c,50,"win16-modifymenu-unbound");
        }
        uint32_t args[5]={a[0],a[1],flags,a[3],a[2]};   /* InsertMenu16(hMenu, pos, flags, id, data) */
        const struct w16ui_export *entry=w16ui_find_export("USER",410,0);
        return entry?w16ui_special(c,entry,args,s,out):w16ui_fail(c,50,"win16-insertmenu-unbound");
    }
    }
    return w16ui_fail(c,50,"win16-user-export");
}

/* ------------------------------------------------------------------ GDI */
static int gdi(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    uintptr_t dc=0;
    switch(e->ordinal) {
    case 67: case 99: { /* DPtoLP16 / LPtoDP16 */
        uint32_t count=(int16_t)a[2]<0?0:(uint16_t)a[2];
        if(!object(c,W16UI_DC,a[0],&dc))return 0;
        POINT *p=points32(c,s,a[1],count);if(!p)return 0;
        NATIVE("gdi32.dll",e->ordinal==67?"DPtoLP":"LPtoDP",int,(uintptr_t,POINT *,int));
        *out=call(dc,p,(int)count)!=0;
        return !*out || points16(c,s,a[1],p,count);
    }
    case 79: { /* GetDCOrg16: MAKELONG(x, y) of GetDCOrgEx */
        if(!object(c,W16UI_DC,a[0],&dc))return 0;
        POINT p={0,0};
        NATIVE("gdi32.dll","GetDCOrgEx",int,(uintptr_t,POINT *));
        *out=call(dc,&p)?((uint32_t)(uint16_t)p.x|(uint32_t)(uint16_t)p.y<<16):0;return 1;
    }
    case 100: { /* LineDDA16: every point to the 16-bit LINEDDAPROC (x, y, lParam) */
        if(!a[4] || !c->ops.invoke_words)return w16ui_fail(c,487,"win16-linedda-procedure");
        struct relay g={c,a[4],a[5],0,0,0};
        NATIVE("gdi32.dll","LineDDA",int,(int,int,int,int,void (W32API *)(int,int,LPARAM),LPARAM));
        call((int16_t)a[0],(int16_t)a[1],(int16_t)a[2],(int16_t)a[3],line_relay,(LPARAM)&g);
        if(g.failed)return 0;
        *out=0;return 1;
    }
    case 307: { /* GetCharABCWidths16: ABC16 {INT16 abcA; UINT16 abcB; INT16 abcC} per character */
        uint32_t first=(uint16_t)a[1],last=(uint16_t)a[2];
        if(last<first || last-first>=10000u)return w16ui_fail(c,87,"win16-abc-range");
        uint32_t count=last-first+1u;
        if(count*6u>65536u-(a[3]&65535u))return w16ui_fail(c,487,"win16-abc-buffer");
        if(!object(c,W16UI_DC,a[0],&dc))return 0;
        int32_t *abc=w16ui_scope_block(c,s,count*12u);int16_t *guest=w16ui_scope_block(c,s,count*6u);
        if(!abc || !guest)return 0;
        NATIVE("gdi32.dll","GetCharABCWidthsA",int,(uintptr_t,unsigned,unsigned,int32_t *));
        if(!call(dc,first,last,abc)){*out=0;return 1;}
        for(uint32_t i=0;i<count;i++){guest[3*i]=(int16_t)abc[3*i];guest[3*i+1]=(int16_t)abc[3*i+1];guest[3*i+2]=(int16_t)abc[3*i+2];}
        *out=1;return w16ui_write(c,a[3],guest,count*6u);
    }
    case 450: { /* PolyPolygon16: the INT16 counts and their POINT16s widened */
        uint32_t polygons=(uint16_t)a[3],total=0;
        if(!object(c,W16UI_DC,a[0],&dc))return 0;
        if(!polygons || polygons*2u>65536u-(a[2]&65535u)){*out=0;return 1;}
        int16_t *guest=w16ui_scope_block(c,s,polygons*2u);int *counts=w16ui_scope_block(c,s,polygons*sizeof(int));
        if(!guest || !counts || !w16ui_read(c,a[2],guest,polygons*2u))return 0;
        for(uint32_t i=0;i<polygons;i++){if(guest[i]<0){*out=0;return 1;}counts[i]=guest[i];total+=(uint32_t)guest[i];}
        POINT *p=points32(c,s,a[1],total);if(!p)return 0;
        NATIVE("gdi32.dll","PolyPolygon",int,(uintptr_t,const POINT *,const int *,int));
        *out=call(dc,p,counts,(int)polygons)!=0;return 1;
    }
    /* SetObjectOwner16 (gdi.c: no effect in Wine 10.0): the bridge's GDI objects belong to the group, released when
     * it ends, so naming another owner task changes nothing. The handle is checked as Windows checks it. */
    case 461:*out=0;return 1;
    case 462: { /* IsGDIObject16: the Windows 3.x object type (Wine's type_map), 0 for anything else */
        static const uint8_t type_map[]={0,1,2,7,9,4,3,5,6,10,7,1,9,12,0};
        uint16_t guest=(uint16_t)a[0];*out=0;
        if(!guest || guest>=W16UI_HANDLES || c->handles[guest].used!=1 ||
           (c->handles[guest].kind!=W16UI_GDI && c->handles[guest].kind!=W16UI_DC))return 1;
        NATIVE("gdi32.dll","GetObjectType",uint32_t,(uintptr_t));
        uint32_t type=call(c->handles[guest].native);
        *out=type<sizeof(type_map)?type_map[type]:0;return 1;
    }
    case 602: case 603: { /* SetDIBColorTable16 / GetDIBColorTable16: RGBQUADs, the same 4 bytes */
        uint32_t count=(uint16_t)a[2];
        if(count>256u)count=256u;
        if(count*4u>65536u-(a[3]&65535u))return w16ui_fail(c,487,"win16-color-table");
        if(!object(c,W16UI_DC,a[0],&dc))return 0;
        uint32_t *colors=w16ui_scope_block(c,s,count*4u+4u);
        if(!colors || (e->ordinal==602 && count && !w16ui_read(c,a[3],colors,count*4u)))return 0;
        NATIVE("gdi32.dll",e->ordinal==602?"SetDIBColorTable":"GetDIBColorTable",unsigned,(uintptr_t,unsigned,unsigned,uint32_t *));
        *out=(uint16_t)call(dc,(uint16_t)a[1],count,colors);
        return e->ordinal==602 || !*out || w16ui_write(c,a[3],colors,(uint32_t)*out*4u);
    }
    }
    return w16ui_fail(c,50,"win16-gdi-export");
}

/* ------------------------------------------------------------------ SHELL */
static int shell(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    switch(e->ordinal) {
    case 262: { /* DriveType16 (shell.c): GetDriveTypeA of "X:\"; a CD-ROM is DRIVE_REMOTE and no root DRIVE_UNKNOWN in Win16 */
        char root[4]={(char)('A'+(uint16_t)a[0]),':','\\',0};
        if((uint16_t)a[0]>25){*out=0;return 1;}
        NATIVE("kernel32.dll","GetDriveTypeA",unsigned,(const char *));
        unsigned type=call(root);*out=type==5?4:type==1?0:type;return 1;
    }
    case 21: { /* FindExecutable16 (shell.c): FindExecutableA; the HINSTANCE's low word, a success above 32 */
        const char *file=w16ui_scope_string(c,s,a[0],0),*directory=a[1]?w16ui_scope_string(c,s,a[1],0):0;
        char *result=w16ui_scope_block(c,s,260);
        if(!file || (a[1] && !directory) || !result)return 0;
        result[0]=0;
        NATIVE("shell32.dll","FindExecutableA",uintptr_t,(const char *,const char *,char *));
        uintptr_t value=call(file,directory,result);
        unsigned n=0;while(n<259 && result[n])n++;result[n]=0;
        if(n+1>65536u-(a[2]&65535u))return w16ui_fail(c,487,"win16-findexecutable-buffer");
        if(!w16ui_write(c,a[2],result,n+1))return 0;
        *out=value>32?((uint16_t)value>32?(uint16_t)value:33):(uint16_t)value;return 1;
    }
    case 37: { /* DoEnvironmentSubst16 (shell.c): %NAME% from the task's DOS environment, kept when unknown; the high
                * word is 1 when the whole string fit in `length` bytes (it is then replaced), the low word the length
                * with the NUL; the string is matched in the OEM code page as the environment is. */
        uint32_t length=(uint16_t)a[1];
        char *text=w16ui_scope_string(c,s,a[0],0);if(!text)return 0;
        char *buffer=w16ui_scope_block(c,s,length+1);if(!buffer)return 0;
        uint32_t environment=c->ops.task_environment?c->ops.task_environment(c->opaque):0;
        uint32_t used=0,status=0,result_length=length;unsigned at=0;
        {NATIVE("user32.dll","CharToOemBuffA",int,(const char *,char *,uint32_t));unsigned n=0;while(text[n])n++;call(text,text,n);}
        while(text[at] && length && used<=length-1u) {
            if(text[at]!='%'){buffer[used++]=text[at++];continue;}
            unsigned end=at+1;while(text[end] && text[end]!='%')end++;
            unsigned key=end-at-1;
            if(text[end]!='%' || !key)goto done;
            /* KEY=value (or a bare KEY, an empty value) in the environment block, the name compared without case
             * as Wine's SHELL_FindString (_strnicmp) */
            uint32_t value_at=0;int found=0;
            for(uint32_t p=environment;environment && (p&65535u)<65535u;) {
                char line[260];unsigned n=0;
                for(;n<sizeof(line)-1u && (p&65535u)+n<65535u;n++){if(!w16ui_read(c,p+n,&line[n],1))return 0;if(!line[n])break;}
                line[n]=0;if(!n)break;
                unsigned k=0;
                while(k<key && (line[k]>='a' && line[k]<='z'?line[k]-32:line[k])==
                               (text[at+1+k]>='a' && text[at+1+k]<='z'?text[at+1+k]-32:text[at+1+k]))k++;
                if(k==key && (line[k]=='=' || !line[k])){value_at=p+key+(line[k]=='=');found=1;break;}
                p+=n+1u;
            }
            if(found) {
                char value[260];unsigned n=0;
                for(;n<sizeof(value)-1u;n++){if(!w16ui_read(c,value_at+n,&value[n],1))return 0;if(!value[n])break;}
                if(used+n>length-1u)goto done;
                for(unsigned i=0;i<n;i++)buffer[used++]=value[i];
            } else {
                if(used+key+2u>length-1u)goto done;
                for(unsigned i=0;i<key+2u;i++)buffer[used++]=text[at+i];
            }
            at=end+1;
        }
        if(!text[at] && length && used<=length-1u) {
            buffer[used]=0;
            {NATIVE("user32.dll","OemToCharBuffA",int,(const char *,char *,uint32_t));call(buffer,buffer,used);}
            if(!w16ui_write(c,a[0],buffer,used+1u))return 0;
            result_length=used+1u;status=1;
        }
done:
        *out=(result_length&0xffffu)|status<<16;return 1;
    }
    }
    return w16ui_fail(c,50,"win16-shell-export");
}

int w16ui_win98_owned(const struct w16ui_export *e) {
    static const uint16_t kernel_list[]={27,54,105,130,133,144,145,146,149,155,158,180,352,411,412,413,414,415,420,421,422,431};
    static const uint16_t user_list[]={30,99,100,116,153,163,185,188,191,194,195,196,197,225,258,259,260,261,308,368,397,398,407,422,423,445,447,
        459,475,476,499,501,502,503,504,505,506,507,508,509,510,511,513,514,515,516,519,520,523,525,526,527,528,529,530,531,532,533,534,606};
    static const uint16_t gdi_list[]={67,79,99,100,307,450,461,462,602,603};
    static const uint16_t shell_list[]={21,37,262};
    const uint16_t *list=0;unsigned count=0;
    if(e->module[0]=='K'){list=kernel_list;count=sizeof(kernel_list)/sizeof(*kernel_list);}
    else if(e->module[0]=='U' && e->module[1]=='S'){list=user_list;count=sizeof(user_list)/sizeof(*user_list);}
    else if(e->module[0]=='G' && e->module[1]=='D'){list=gdi_list;count=sizeof(gdi_list)/sizeof(*gdi_list);}
    else if(e->module[0]=='S' && e->module[1]=='H'){list=shell_list;count=sizeof(shell_list)/sizeof(*shell_list);}
    for(unsigned n=0;n<count;n++)if(list[n]==e->ordinal)return 1;
    return 0;
}
int w16ui_win98_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    if(e->module[0]=='K') {
        if(e->ordinal==144 || e->ordinal==145 || e->ordinal==146 || (e->ordinal>=411 && e->ordinal<=415) ||
           e->ordinal==420 || e->ordinal==421 || e->ordinal==422 || e->ordinal==431)return kernel_files(c,e,a,s,out);
        return kernel(c,e,a,s,out);
    }
    if(e->module[0]=='U')return user(c,e,a,s,out);
    if(e->module[0]=='G')return gdi(c,e,a,s,out);
    return shell(c,e,a,s,out);
}
/* The group's deferred-position structures go with it (USER32 frees an HDWP that EndDeferWindowPos never got). */
void w16ui_win98_shutdown(struct w16ui *c) {
    for(unsigned slot=0;slot<DEFER_SLOTS;slot++)if(defer[slot].ui==c){defer[slot].ui=0;defer[slot].native=0;}
    system_modal[0]=0;
}
