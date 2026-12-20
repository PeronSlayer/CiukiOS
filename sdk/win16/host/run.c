/* P1/P4 RUN dispatcher. No guest instruction executes in the flat host.
 * The real backend enters protected mode through W32_WIN16; host fixtures
 * supply an instruction/event oracle through the same interface.
 * SPDX-License-Identifier: MIT */
#include "host.h"
static uint32_t kernel(struct w16_host *,unsigned,const struct w16_export *);
static uint32_t winmem(struct w16_host *,unsigned,const struct w16_export *);
static uint32_t drivers(struct w16_host *,unsigned,const struct w16_export *);
static void low(uint32_t *r,uint16_t value){*r=(*r&0xffff0000u)|value;}
static uint32_t thunks(struct w16_host *,unsigned,const struct w16_export *);
static uint32_t win87em(struct w16_host *,unsigned,const struct w16_export *);
static uint32_t spool(struct w16_host *,unsigned,const struct w16_export *);
static uint32_t brute(struct w16_host *,unsigned,const struct w16_export *);
static uint32_t dibeng(struct w16_host *,unsigned,const struct w16_export *);
/* fx-win16beta round 2: TOOLHELP (toolhelp16.inc, included before kernel()). */
static uint32_t toolhelp(struct w16_host *,unsigned,const struct w16_export *);
static void th_module_loaded(struct w16_host *,unsigned,unsigned);
static void th_start_dll(struct w16_host *,unsigned,unsigned);
static void th_module_freed(struct w16_host *,unsigned,unsigned);
static void th_forget_module(struct w16_host *,const struct w16_module *);
static void th_instance_loaded(struct w16_host *,unsigned);
static int callback_locked(void *,struct w16_task *,const struct w16_callback_frame *,uint32_t *);
#define K(o,n,c,b,r) {"KERNEL",n,o,W16_EXPORT_STUB,c,b,r,0,0,(void *)kernel}
#define M(n,b) {"WINMEM32",n,0,W16_EXPORT_STUB,W16_CC_PASCAL,b,W16_RET_WORD,0,0,(void *)winmem}
/* fx-bc-w16c: SOUND.DRV and KEYBOARD.DRV, the system driver modules every
 * Windows 3.x/9x session has loaded (Wine 10.0 sound.drv16.spec and
 * keyboard.drv16.spec give ordinals and argument words). Watcom's Win386
 * supervisor imports both; without the modules its load fails. */
#define SND(o,n,b,r) {"SOUND",n,o,W16_EXPORT_STUB,W16_CC_PASCAL,b,r,0,0,(void *)drivers}
#define KBD(o,n,b,r) {"KEYBOARD",n,o,W16_EXPORT_STUB,W16_CC_PASCAL,b,r,0,0,(void *)drivers}
/* fx-pointprint c28: GDI's Print Manager functions a Win16 printer driver imports (Wine 10.0 gdi.exe16.spec 240-247:
 * OpenJob(str str word), WriteSpool(word ptr word), WriteDialog(word str word), CloseJob(word), DeleteJob(word word),
 * GetSpoolJob(word long), StartSpoolPage(word), EndSpoolPage(word)). Behaviour in spool() below. */
#define SPL(o,n,b,r) {"GDI",n,o,W16_EXPORT_STUB,W16_CC_PASCAL,b,r,0,0,(void *)spool}
/* fx-pointprint c29: GDI's services to printer drivers (brute.c): QueryAbort(word word) GDI.155 and the brute functions,
 * ordinals and names of Wine 10.0 gdi.exe16.spec 201-215 (Wine stubs them); the arguments are those of the driver
 * function of the same name (Windows 3.1 DDK, "Brute Functions": "the same parameters and return values as the
 * corresponding driver functions", lpDevice a BITMAP). */
#define BRT(o,n,b,r) {"GDI",n,o,W16_EXPORT_STUB,W16_CC_PASCAL,b,r,0,0,(void *)brute}
/* fx-pointprint c32: the builtin DIBENG (dibeng.c): the names and ordinals Windows 98 SE's DIBENG.DLL exports (its resident
 * names table) and the Windows 95 DDK gives, the argument bytes of the DDK prototypes (each equal to that DLL's RETF n). */
#define DIB(o,n,b,r) {"DIBENG",n,o,W16_EXPORT_STUB,W16_CC_PASCAL,b,r,0,0,(void *)dibeng}
/* fx-win16beta round 2: TOOLHELP.DLL's stack-trace, system-information, notification, interrupt and termination
 * services (toolhelp16.inc; Wine 10.0 toolhelp.dll16.spec ordinals, names and argument words). */
#define TH(o,n,b,r) {"TOOLHELP",n,o,W16_EXPORT_STUB,W16_CC_PASCAL,b,r,0,0,(void *)toolhelp}
const struct w16_export w16_host_kernel_exports[]={
    /* fx-is5win16: KERNEL exports of the InstallShield 5 16-bit stub and
     * its _SETUP.DLL/_ISDEL.EXE (Wine 10.0 krnl386.exe16.spec ordinals and
     * argument words; behaviour in kernel() below). */
    K(1,"FatalExit",W16_CC_PASCAL,2,W16_RET_VOID),
    /* fx-win16beta round 2: the KERNEL functions that raise TOOLHELP notifications (Wine 10.0 krnl386.exe16.spec 115
     * OutputDebugString(str), 324 LogError(word ptr), 325 LogParamError(word ptr ptr)); behaviour in kernel() below. */
    K(115,"OutputDebugString",W16_CC_PASCAL,4,W16_RET_VOID),K(324,"LogError",W16_CC_PASCAL,6,W16_RET_VOID),
    K(325,"LogParamError",W16_CC_PASCAL,10,W16_RET_VOID),
    TH(66,"StackTraceFirst",6,W16_RET_WORD),TH(67,"StackTraceCSIPFirst",12,W16_RET_WORD),TH(68,"StackTraceNext",4,W16_RET_WORD),
    TH(71,"SystemHeapInfo",4,W16_RET_WORD),TH(72,"MemManInfo",4,W16_RET_WORD),TH(73,"NotifyRegister",8,W16_RET_WORD),
    TH(74,"NotifyUnregister",2,W16_RET_WORD),TH(75,"InterruptRegister",6,W16_RET_WORD),TH(76,"InterruptUnRegister",2,W16_RET_WORD),
    TH(77,"TerminateApp",4,W16_RET_VOID),
    K(23,"LockSegment",W16_CC_PASCAL,2,W16_RET_WORD),
    K(24,"UnlockSegment",W16_CC_PASCAL,2,W16_RET_VOID),
    K(107,"SetErrorMode",W16_CC_PASCAL,2,W16_RET_WORD),
    K(131,"GetDOSEnvironment",W16_CC_PASCAL,0,W16_RET_LONG),
    K(137,"FatalAppExit",W16_CC_PASCAL,6,W16_RET_VOID),
    K(169,"GetFreeSpace",W16_CC_PASCAL,2,W16_RET_LONG),
    K(348,"hmemcpy",W16_CC_PASCAL,12,W16_RET_VOID),
    K(349,"_hread",W16_CC_PASCAL,10,W16_RET_LONG),
    K(350,"_hwrite",W16_CC_PASCAL,10,W16_RET_LONG),
    K(4,"LocalInit",W16_CC_PASCAL,6,W16_RET_WORD),
    K(29,"Yield",W16_CC_PASCAL,0,W16_RET_WORD),
    K(30,"WaitEvent",W16_CC_PASCAL,2,W16_RET_WORD),
    K(31,"PostEvent",W16_CC_PASCAL,2,W16_RET_WORD),
    K(33,"LockCurrentTask",W16_CC_PASCAL,2,W16_RET_WORD),
    K(45,"LoadModule",W16_CC_PASCAL,8,W16_RET_WORD),
    K(47,"GetModuleHandle",W16_CC_PASCAL,4,W16_RET_WORD),
    K(50,"GetProcAddress",W16_CC_PASCAL,6,W16_RET_LONG),
    K(51,"MakeProcInstance",W16_CC_PASCAL,6,W16_RET_LONG),
    K(52,"FreeProcInstance",W16_CC_PASCAL,4,W16_RET_VOID),
    K(55,"Catch",W16_CC_REGISTER,0,W16_RET_WORD),
    K(56,"Throw",W16_CC_REGISTER,0,W16_RET_WORD),
    K(74,"OpenFile",W16_CC_PASCAL,10,W16_RET_WORD),
    K(81,"_lclose",W16_CC_PASCAL,2,W16_RET_WORD),
    K(82,"_lread",W16_CC_PASCAL,8,W16_RET_WORD),
    K(83,"_lcreat",W16_CC_PASCAL,6,W16_RET_WORD),
    K(84,"_llseek",W16_CC_PASCAL,8,W16_RET_LONG),
    K(85,"_lopen",W16_CC_PASCAL,6,W16_RET_WORD),
    K(86,"_lwrite",W16_CC_PASCAL,8,W16_RET_WORD),
    K(91,"InitTask",W16_CC_REGISTER,0,W16_RET_WORD),
    K(95,"LoadLibrary",W16_CC_PASCAL,4,W16_RET_WORD),
    K(96,"FreeLibrary",W16_CC_PASCAL,2,W16_RET_VOID),
    K(102,"DOS3Call",W16_CC_REGISTER,0,W16_RET_WORD),
    K(117,"OldYield",W16_CC_PASCAL,0,W16_RET_WORD),
    K(122,"IsTaskLocked",W16_CC_PASCAL,0,W16_RET_WORD),
    K(150,"DirectedYield",W16_CC_PASCAL,2,W16_RET_WORD),
    K(166,"WinExec",W16_CC_PASCAL,6,W16_RET_WORD),
    K(199,"SetHandleCount",W16_CC_PASCAL,2,W16_RET_WORD),
    /* fx-inst-win16: the self-loading interface (Wine 10.0
     * krnl386.exe16.spec 403/404 FarSetOwner/FarGetOwner, 667 EntryAddrProc,
     * 668 MyAlloc, 110 PatchCodeHandle), AccessResource and GetNumTasks. */
    K(403,"FarSetOwner",W16_CC_PASCAL,4,W16_RET_VOID),
    K(404,"FarGetOwner",W16_CC_PASCAL,2,W16_RET_WORD),
    K(667,"EntryAddrProc",W16_CC_PASCAL,4,W16_RET_LONG),
    K(668,"MyAlloc",W16_CC_PASCAL,6,W16_RET_LONG),
    K(110,"PatchCodeHandle",W16_CC_PASCAL,2,W16_RET_LONG),
    K(64,"AccessResource",W16_CC_PASCAL,4,W16_RET_WORD),
    K(152,"GetNumTasks",W16_CC_PASCAL,0,W16_RET_WORD),
    /* fx-pointprint c31: what Windows 98's PSCRIPT.DRV and UNIDRV.DLL import from KERNEL (Wine 10.0 krnl386.exe16.spec:
     * 167 GetExpWinVer(word), 354 GetAppCompatFlags(word) -> long). */
    K(167,"GetExpWinVer",W16_CC_PASCAL,2,W16_RET_WORD),
    K(354,"GetAppCompatFlags",W16_CC_PASCAL,2,W16_RET_LONG),
    /* fx-inst-win16 round 3: what the Visual Basic 4.0 (16-bit) runtime, OC25.DLL and the OLE 2 DLLs import
     * from KERNEL (Wine 10.0 krnl386.exe16.spec: 320 IsTask, 334-337 IsBad*Ptr, 346/347 IsBadHuge*Ptr). */
    K(320,"IsTask",W16_CC_PASCAL,2,W16_RET_WORD),
    /* fx-win16beta: KERNEL exports Windows 98 SE's own 16-bit programs import (Wine 10.0 krnl386.exe16.spec 46
     * FreeModule(word), 360 OpenFileEx(str ptr word) = OpenFile16). 323 IsRomModule and 328 _DebugOutput follow the
     * behaviour observed in Windows 98 SE's KRNL386.EXE of the owner's media (no code taken): IsRomModule answers 0
     * and removes six argument bytes (PROGMAN.EXE pushes a far pointer and a word; Wine's spec says one word), and
     * the retail _DebugOutput returns at once, cdecl, printing nothing. */
    K(46,"FreeModule",W16_CC_PASCAL,2,W16_RET_WORD),
    K(360,"OpenFileEx",W16_CC_PASCAL,10,W16_RET_WORD),
    K(323,"IsRomModule",W16_CC_PASCAL,6,W16_RET_WORD),
    K(328,"_DebugOutput",W16_CC_CDECL,0,W16_RET_VOID),
    K(334,"IsBadReadPtr",W16_CC_PASCAL,6,W16_RET_WORD),
    K(335,"IsBadWritePtr",W16_CC_PASCAL,6,W16_RET_WORD),
    K(336,"IsBadCodePtr",W16_CC_PASCAL,4,W16_RET_WORD),
    K(337,"IsBadStringPtr",W16_CC_PASCAL,6,W16_RET_WORD),
    K(346,"IsBadHugeReadPtr",W16_CC_PASCAL,8,W16_RET_WORD),
    K(347,"IsBadHugeWritePtr",W16_CC_PASCAL,8,W16_RET_WORD),
    /* fx-bc-w16c round 2: Windows 95 generic thunks (KERNEL.513-518, the
     * ordinals of Windows 95/98 and NT WOW; Wine 10.0 krnl386.exe16.spec).
     * CallProc32W pops its variable frame itself; _CallProcEx32W is cdecl. */
    {"KERNEL","LoadLibraryEx32W",513,W16_EXPORT_STUB,W16_CC_PASCAL,12,W16_RET_LONG,0,0,(void *)thunks},
    {"KERNEL","FreeLibrary32W",514,W16_EXPORT_STUB,W16_CC_PASCAL,4,W16_RET_LONG,0,0,(void *)thunks},
    {"KERNEL","GetProcAddress32W",515,W16_EXPORT_STUB,W16_CC_PASCAL,8,W16_RET_LONG,0,0,(void *)thunks},
    {"KERNEL","GetVDMPointer32W",516,W16_EXPORT_STUB,W16_CC_PASCAL,6,W16_RET_LONG,0,0,(void *)thunks},
    {"KERNEL","CallProc32W",517,W16_EXPORT_STUB,W16_CC_PASCAL,12,W16_RET_LONG,0,0,(void *)thunks},
    {"KERNEL","_CallProcEx32W",518,W16_EXPORT_STUB,W16_CC_CDECL,12,W16_RET_LONG,0,0,(void *)thunks},
    /* Flat thunks, 16->32 (SL) direction of the thunk compiler's 16-bit side
     * (Wine 10.0 krnl386.exe16.spec: 630/631 register, 651 Pascal). */
    {"KERNEL","C16ThkSL",630,W16_EXPORT_STUB,W16_CC_REGISTER,0,W16_RET_LONG,0,0,(void *)thunks},
    {"KERNEL","C16ThkSL01",631,W16_EXPORT_STUB,W16_CC_REGISTER,0,W16_RET_LONG,0,0,(void *)thunks},
    {"KERNEL","ThunkConnect16",651,W16_EXPORT_STUB,W16_CC_PASCAL,24,W16_RET_WORD,0,0,(void *)thunks},
    {"USER","InitApp",5,W16_EXPORT_STUB,W16_CC_PASCAL,2,W16_RET_WORD,0,0,(void *)kernel},
    {"USER","UserYield",332,W16_EXPORT_STUB,W16_CC_PASCAL,0,W16_RET_VOID,0,0,(void *)kernel},
    {"LZEXPAND","LZCopy",1,W16_EXPORT_STUB,W16_CC_PASCAL,4,W16_RET_LONG,0,0,(void *)kernel},
    {"LZEXPAND","LZOpenFile",2,W16_EXPORT_STUB,W16_CC_PASCAL,10,W16_RET_WORD,0,0,(void *)kernel},
    {"LZEXPAND","LZInit",3,W16_EXPORT_STUB,W16_CC_PASCAL,2,W16_RET_WORD,0,0,(void *)kernel},
    {"LZEXPAND","LZSeek",4,W16_EXPORT_STUB,W16_CC_PASCAL,8,W16_RET_LONG,0,0,(void *)kernel},
    {"LZEXPAND","LZRead",5,W16_EXPORT_STUB,W16_CC_PASCAL,8,W16_RET_WORD,0,0,(void *)kernel},
    {"LZEXPAND","LZClose",6,W16_EXPORT_STUB,W16_CC_PASCAL,2,W16_RET_WORD,0,0,(void *)kernel},
    {"LZEXPAND","LZStart",7,W16_EXPORT_STUB,W16_CC_PASCAL,0,W16_RET_WORD,0,0,(void *)kernel},
    {"LZEXPAND","CopyLZFile",8,W16_EXPORT_STUB,W16_CC_PASCAL,4,W16_RET_LONG,0,0,(void *)kernel},
    {"LZEXPAND","LZDone",9,W16_EXPORT_STUB,W16_CC_PASCAL,0,W16_RET_WORD,0,0,(void *)kernel},
    {"LZEXPAND","GetExpandedName",10,W16_EXPORT_STUB,W16_CC_PASCAL,8,W16_RET_WORD,0,0,(void *)kernel},
    M("GetWinMem32Version",0),M("Global32Alloc",14),M("Global32Realloc",8),M("Global32Free",4),
    M("Global16PointerAlloc",16),M("Global16PointerFree",8),M("Global32CodeAlias",8),M("Global32CodeAliasFree",6),
    SND(1,"OpenSound",0,W16_RET_WORD),SND(2,"CloseSound",0,W16_RET_VOID),SND(3,"SetVoiceQueueSize",4,W16_RET_WORD),
    SND(4,"SetVoiceNote",8,W16_RET_WORD),SND(5,"SetVoiceAccent",10,W16_RET_WORD),SND(6,"SetVoiceEnvelope",6,W16_RET_WORD),
    SND(7,"SetSoundNoise",4,W16_RET_WORD),SND(8,"SetVoiceSound",8,W16_RET_WORD),SND(9,"StartSound",0,W16_RET_WORD),
    SND(10,"StopSound",0,W16_RET_WORD),SND(11,"WaitSoundState",2,W16_RET_WORD),SND(12,"SyncAllVoices",0,W16_RET_WORD),
    SND(13,"CountVoiceNotes",2,W16_RET_WORD),SND(14,"GetThresholdEvent",0,W16_RET_LONG),SND(15,"GetThresholdStatus",0,W16_RET_WORD),
    SND(16,"SetVoiceThreshold",4,W16_RET_WORD),SND(17,"DoBeep",0,W16_RET_WORD),
    /* fx-inst-win16: WIN87EM.DLL (Wine 10.0 win87em.dll16.spec: 1 register
     * _fpMath, 3-5 pascal __WinEm87Info/Restore/Save (ptr word)). */
    {"WIN87EM","_fpMath",1,W16_EXPORT_STUB,W16_CC_REGISTER,0,W16_RET_WORD,0,0,(void *)win87em},
    {"WIN87EM","__WinEm87Info",3,W16_EXPORT_STUB,W16_CC_PASCAL,6,W16_RET_WORD,0,0,(void *)win87em},
    {"WIN87EM","__WinEm87Restore",4,W16_EXPORT_STUB,W16_CC_PASCAL,6,W16_RET_WORD,0,0,(void *)win87em},
    {"WIN87EM","__WinEm87Save",5,W16_EXPORT_STUB,W16_CC_PASCAL,6,W16_RET_WORD,0,0,(void *)win87em},
    KBD(4,"ToAscii",14,W16_RET_WORD),KBD(5,"AnsiToOem",8,W16_RET_WORD),KBD(6,"OemToAnsi",8,W16_RET_WORD),
    KBD(128,"OemKeyScan",2,W16_RET_LONG),KBD(129,"VkKeyScan",2,W16_RET_WORD),KBD(130,"GetKeyboardType",2,W16_RET_WORD),
    KBD(131,"MapVirtualKey",4,W16_RET_WORD),KBD(132,"GetKBCodePage",0,W16_RET_WORD),KBD(133,"GetKeyNameText",10,W16_RET_WORD),
    KBD(134,"AnsiToOemBuff",10,W16_RET_WORD),KBD(135,"OemToAnsiBuff",10,W16_RET_WORD),
    SPL(240,"OpenJob",10,W16_RET_WORD),SPL(241,"WriteSpool",8,W16_RET_WORD),SPL(242,"WriteDialog",8,W16_RET_WORD),
    SPL(243,"CloseJob",2,W16_RET_WORD),SPL(244,"DeleteJob",4,W16_RET_WORD),SPL(245,"GetSpoolJob",6,W16_RET_LONG),
    SPL(246,"StartSpoolPage",2,W16_RET_WORD),SPL(247,"EndSpoolPage",2,W16_RET_WORD),
    BRT(155,"QueryAbort",4,W16_RET_WORD),
    /* fx-pointprint c31: the printer data (prndata.c; Wine 10.0 gdi.exe16.spec 281/282, the widths every call site of
     * Windows 98 SE's UNIDRV.DLL and PSCRIPT.DRV pushes). */
    BRT(281,"DrvSetPrinterData",20,W16_RET_LONG),BRT(282,"DrvGetPrinterData",24,W16_RET_LONG),
    BRT(201,"DMBITBLT",32,W16_RET_WORD),BRT(202,"DMCOLORINFO",12,W16_RET_LONG),BRT(206,"dmEnumDFonts",16,W16_RET_WORD),
    BRT(207,"DMENUMOBJ",14,W16_RET_WORD),BRT(208,"DMOUTPUT",28,W16_RET_WORD),BRT(209,"DMPIXEL",16,W16_RET_LONG),
    BRT(210,"dmRealizeObject",18,W16_RET_LONG),BRT(211,"DMSTRBLT",30,W16_RET_LONG),BRT(212,"DMSCANLR",14,W16_RET_WORD),
    BRT(214,"DMEXTTEXTOUT",40,W16_RET_LONG),BRT(215,"DMGETCHARWIDTH",24,W16_RET_WORD),
    /* fx-pointprint c30: the TrueType engine (ttengine.c; Windows 3.1 DDK prototypes, Wine 10.0 gdi.exe16.spec names and
     * ordinals; EngineGetGlyphBMP with the seven arguments of Windows 9x, c31: what Windows 98 SE's UNIDRV.DLL and
     * PSCRIPT.DRV push). */
    /* fx-pointprint c34: GDI.299 EngineGetCharWidthEx, GDI.303's entry point in Windows 98 SE's GDI.EXE (glyph-form fonts). */
    BRT(299,"EngineGetCharWidthEx",12,W16_RET_WORD),
    BRT(300,"EngineEnumerateFont",12,W16_RET_WORD),BRT(301,"EngineDeleteFont",4,W16_RET_WORD),BRT(302,"EngineRealizeFont",12,W16_RET_LONG),
    BRT(303,"EngineGetCharWidth",12,W16_RET_WORD),BRT(304,"EngineSetFontContext",6,W16_RET_WORD),BRT(305,"EngineGetGlyphBMP",22,W16_RET_WORD),
    BRT(311,"GetFontData",18,W16_RET_LONG),BRT(315,"EngineRealizeFontExt",16,W16_RET_LONG),BRT(316,"EngineGetCharWidthStr",14,W16_RET_WORD),
    BRT(317,"EngineGetGlyphBmpExt",22,W16_RET_LONG),
    DIB(1,"DIB_BITBLT",32,W16_RET_WORD),DIB(2,"DIB_COLORINFO",12,W16_RET_LONG),DIB(4,"DIB_DISABLE",4,W16_RET_WORD),
    DIB(5,"DIB_ENABLE",18,W16_RET_WORD),DIB(6,"DIB_ENUMDFONTS",16,W16_RET_WORD),DIB(7,"DIB_ENUMOBJ",14,W16_RET_WORD),
    DIB(8,"DIB_OUTPUT",28,W16_RET_WORD),DIB(9,"DIB_PIXEL",16,W16_RET_LONG),DIB(10,"DIB_REALIZEOBJECT",18,W16_RET_LONG),
    DIB(11,"DIB_STRBLT",30,W16_RET_LONG),DIB(12,"DIB_SCANLR",14,W16_RET_WORD),DIB(13,"DIB_DEVICEMODE",12,W16_RET_WORD),
    DIB(14,"DIB_EXTTEXTOUT",40,W16_RET_LONG),DIB(15,"DIB_GETCHARWIDTH",24,W16_RET_WORD),DIB(16,"DIB_DEVICEBITMAP",14,W16_RET_WORD),
    DIB(18,"DIB_SETATTRIBUTE",12,W16_RET_WORD),DIB(19,"DIB_DIBBLT",26,W16_RET_WORD),DIB(20,"DIB_CREATEDIBITMAP",0,W16_RET_WORD),
    DIB(21,"DIB_DIBTODEVICE",32,W16_RET_WORD),DIB(27,"DIB_STRETCHBLT",40,W16_RET_WORD),DIB(28,"DIB_STRETCHDIBITS",50,W16_RET_WORD),
    DIB(29,"DIB_SELECTBITMAP",16,W16_RET_WORD),DIB(30,"DIB_BITMAPBITS",16,W16_RET_LONG),DIB(300,"CREATEDIBPDEVICE",14,W16_RET_LONG),
    DIB(400,"DIB_REALIZEOBJECTEXT",22,W16_RET_LONG),DIB(401,"DIB_DIBBLTEXT",28,W16_RET_WORD),DIB(402,"DIB_ENUMOBJEXT",18,W16_RET_WORD)
};
const uint32_t w16_host_kernel_count=sizeof(w16_host_kernel_exports)/sizeof(w16_host_kernel_exports[0]);
static void view(struct w16_task *t,const struct ciuki_w32_win16_args *f) {
    t->regs=(struct w16_regs){f->eax,f->ebx,f->ecx,f->edx,f->esi,f->edi,f->ebp,f->esp,
        f->cs,f->ss,f->ds,f->es,f->fs,f->gs,(uint16_t)f->eip,(uint16_t)f->eflags};
    t->stack_ss=f->ss;t->stack_sp=(uint16_t)f->esp;
}
static void full(struct ciuki_w32_win16_args *f,const struct w16_regs *r) {
    w16_zero(f,sizeof(*f));f->eax=r->eax;f->ebx=r->ebx;f->ecx=r->ecx;f->edx=r->edx;
    f->esi=r->esi;f->edi=r->edi;f->ebp=r->ebp;f->esp=r->esp;f->eip=r->ip;f->eflags=r->flags;
    f->cs=r->cs;f->ss=r->ss;f->ds=r->ds;f->es=r->es;f->fs=r->fs;f->gs=r->gs;
}
static bool lookup(void *p,uint16_t sel,uint32_t *lo,uint32_t *hi) {
    return w16_sel_descriptor(p,sel,lo,hi)==0;
}
static uint32_t fail(struct w16_host *h,unsigned i,const char *name,uint32_t error) {
    h->failure=name;__atomic_store_n(&h->dying,1,__ATOMIC_RELEASE);
    w16ui_shutdown(&h->ui);
    if(h->ops.fault)h->ops.fault(h->cookie,&h->state[i].frame,name);
    __atomic_add_fetch(&h->epoch,1,__ATOMIC_RELEASE);h->ops.wake(h->cookie,&h->epoch);
    return error;
}
static uint32_t stack_offset(struct w16_host *h,const struct ciuki_w32_win16_args *f) {
    uint32_t lo,hi;
    if(w16_sel_descriptor(&h->selectors,f->ss,&lo,&hi))return f->esp;
    return w16_desc_big(hi)?f->esp:(uint16_t)f->esp;
}
static void set_sp(struct w16_host *h,struct ciuki_w32_win16_args *f,uint32_t sp) {
    uint32_t lo,hi;
    if(!w16_sel_descriptor(&h->selectors,f->ss,&lo,&hi) && !w16_desc_big(hi))
        f->esp=(f->esp&0xffff0000u)|(sp&0xffffu);
    else f->esp=sp;
}
static int escapes_current(struct w16_host *h,unsigned i) {
    struct w16_task *t=&h->tasks[i];struct w16_host_state *s=&h->state[i];
    if(!t->depth)return 0;
    unsigned depth=t->depth-1;
    return s->frame.ss!=s->boundary[depth].ss || stack_offset(h,&s->frame)>s->boundary[depth].sp;
}
/* A callback's saved flat frame remains a selector owner until unwind. */
static void unpin_frame(struct w16_host *h,uint16_t pins[6]) {
    for(unsigned n=0;n<6;n++)if(pins[n]){w16_sel_unpin(&h->selectors,pins[n]);pins[n]=0;}
}
/* fx-inst-win16: a data register may hold a selector of any RPL (a
 * moveable handle is the selector minus one); its entry is pinned. A null
 * selector with RPL bits pins nothing. */
static uint16_t pin_selector(uint16_t sel){return (sel&~3u)?(uint16_t)((sel&4u)?sel|3u:sel):0;}
static uint32_t pin_frame(struct w16_host *h,const struct ciuki_w32_win16_args *f,uint16_t pins[6]) {
    uint16_t sels[6]={f->cs,f->ss,pin_selector(f->ds),pin_selector(f->es),pin_selector(f->fs),pin_selector(f->gs)};
    w16_zero(pins,12);
    for(unsigned n=0;n<6;n++)if(sels[n]) {
        uint32_t e=w16_sel_pin(&h->selectors,sels[n]);
        if(e){unpin_frame(h,pins);return e;}pins[n]=sels[n];
    }
    return 0;
}
static uint32_t memory(struct w16_host *h,uint16_t sel,uint32_t off,void *p,uint32_t bytes,int write) {
    uint32_t linear,e=w16_linear32(&h->selectors,(struct w16_address32){off,sel,0},bytes,write!=0,&linear);
    if(e)return e;
    if(!h->ops.probe(h->cookie,linear,bytes,write))return 487;
    uint8_t *at=h->memory->pointer(h->memory_cookie,linear,bytes);
    if(!at)return 487;
    if(write)w16_copy(at,p,bytes);else w16_copy(p,at,bytes);
    return 0;
}
static uint32_t push(struct w16_host *h,struct ciuki_w32_win16_args *f,uint32_t value,unsigned bytes) {
    uint32_t sp=stack_offset(h,f);
    if(sp<bytes)return 487;
    uint32_t e=memory(h,f->ss,sp-bytes,&value,bytes,1);
    if(!e)set_sp(h,f,sp-bytes);
    return e;
}
static uint32_t return16(struct w16_host *h,struct ciuki_w32_win16_args *f,unsigned arguments) {
    uint16_t ret[2];uint32_t sp=stack_offset(h,f),e=memory(h,f->ss,sp,ret,4,0);
    if(e)return e;
    uint32_t end=sp+4+arguments;
    if(end<sp || !w16_frame_stack_ok(f->ss,end,lookup,&h->selectors) ||
        !w16_frame_code_ok(ret[1],ret[0],lookup,&h->selectors))return 487;
    f->cs=ret[1];f->eip=ret[0];set_sp(h,f,end);return 0;
}
static uint32_t args(struct w16_host *h,const struct ciuki_w32_win16_args *f,unsigned offset,void *p,unsigned bytes) {
    uint32_t sp=stack_offset(h,f);if(sp>UINT32_MAX-4-offset)return 487;
    return memory(h,f->ss,sp+4+offset,p,bytes,0);
}
static uint32_t drive(struct w16_host *,unsigned,int);
static int same_text(const char *a,const char *b) {
    while(*a && *a==*b){a++;b++;}return !*a && !*b;
}
static int builtin_name(struct w16_host *h,const char *path) {
    const char *base=path;for(const char *p=path;*p;p++)if(*p=='/' || *p=='\\')base=p+1;
    char name[W16_MODULE_NAME];unsigned length=0;
    while(base[length] && base[length]!='.' && length+1<sizeof(name)){name[length]=(char)w16_upper(base[length]);length++;}
    if(base[length] && base[length]!='.')return -1;
    name[length]=0;
    if(!w16_upper(name[0]))return -1;
    if(same_text(name,"KRNL386") || same_text(name,"KRNL286"))w16_copy(name,"KERNEL",7);
    for(unsigned b=0;b<h->builtin_count;b++)if(same_text(name,h->builtins[b].name))return (int)b;
    return -1;
}
/* fx-is5win16: the first static import of an NE image that names a
 * builtin module (KERNEL, USER, GDI, ...) without the entry, as
 * "MODULE.ordinal" or "MODULE.NAME"; 0 when every builtin import binds, 1
 * with `out` set when one is missing, an error otherwise. Imports of other
 * NE modules are bound by the loader when those files are loaded. The IS5
 * primary/fallback decision (main.c) uses it before the stub runs, because
 * the loader binds a missing entry as an undefined dynalink instead of
 * refusing the image (Windows 3.x/9x behaviour, KB Q96336). */
uint32_t w16_host_missing_import(struct w16_host *h,const uint8_t *bytes,uint32_t size,char *out,unsigned cap) {
    if(!h || !bytes || !out || cap<16)return 87;
    out[0]=0;
    struct ne_image *n=h->memory->meta_alloc(h->memory_cookie,sizeof(*n));if(!n)return 8;
    struct ne_error e;uint32_t result=0;
    if(ne_parse(bytes,size,n,&e)){h->memory->meta_free(h->memory_cookie,n);return 11;}
    uint32_t names=n->ne_offset+w16_get16(bytes+n->ne_offset+0x2a);
    for(uint32_t r=0;r<n->reloc_count && !result;r++) {
        const struct ne_reloc *x=&n->relocs[r];unsigned kind=x->flags&3;
        if((kind!=1 && kind!=2) || !x->target1 || x->target1>n->module_count)continue;
        const struct ne_string *m=&n->modules[x->target1-1];char module[W16_MODULE_NAME];unsigned length=0;
        while(length<m->length && length+1<sizeof(module)){module[length]=(char)bytes[m->offset+length];length++;}
        module[length]=0;
        int b=builtin_name(h,module);if(b<0)continue;
        const char *name=0;unsigned name_bytes=0;
        if(kind==2) {
            uint32_t at=names+x->target2;if(at>=size || at+1+bytes[at]>size)continue;
            name=(const char *)bytes+at+1;name_bytes=bytes[at];
        }
        if(w16_exports_find(h->builtins[b].exports,h->builtins[b].count,kind==1?x->target2:0,name,name_bytes))continue;
        unsigned at=0;const char *bn=h->builtins[b].name;
        while(*bn && at+2<cap)out[at++]=*bn++;
        if(at+2<cap)out[at++]='.';
        if(kind==2)for(unsigned j=0;j<name_bytes && at+1<cap;j++)out[at++]=name[j];
        else {char digits[6];unsigned d=0,v=x->target2;do{digits[d++]=(char)('0'+v%10);v/=10;}while(v);while(d && at+1<cap)out[at++]=digits[--d];}
        out[at]=0;result=1;
    }
    h->memory->meta_free(h->memory_cookie,n);return result;
}
static uint32_t module_call(struct w16_host *h,unsigned i,unsigned slot,int wep,unsigned reason) {
    struct w16_module *m=&h->loader.modules[slot];
    if(!m->library || !m->image->cs)return 0;
    struct w16_regs regs;uint32_t error=w16_entry_regs(&h->loader,slot,wep?W16_ENTRY_WEP:W16_ENTRY_LIBRARY,
        m->dgroup?m->instance[0]:m->handle,0,h->tasks[i].psp,&regs);
    if(wep && error==127)return 0;
    if(error)return error;
    struct w16_host_state *s=&h->state[i];struct ciuki_w32_win16_args saved=s->frame;
    uint16_t pins[6];if((error=pin_frame(h,&saved,pins)))return error;
    s->escaped=0;full(&s->frame,&regs);s->frame.ss=saved.ss;s->frame.esp=saved.esp;
    if(wep)error=push(h,&s->frame,reason,2);
    unsigned depth=h->tasks[i].depth++;
    if(depth==W16_CALLBACK_DEPTH){h->tasks[i].depth--;s->frame=saved;unpin_frame(h,pins);return 8;}
    /* The WEP argument (nExitType) is the caller's to drop: a library whose WEP is not a RETF 2 (VB40016.DLL's
     * returns with a plain RETF) leaves it on the stack, which Windows ignores (KERNEL resets SS:SP after the call;
     * Wine CallTo16 does too), so the boundary tolerates those two bytes. */
    s->boundary[depth].ss=saved.ss;s->boundary[depth].sp=stack_offset(h,&saved);s->boundary[depth].slack=wep?2:0;
    if(!error)error=push(h,&s->frame,h->stubs.selector,2);
    if(!error)error=push(h,&s->frame,0,2);
    /* A WEP runs while its task is ending (`exiting`), and its API calls are ordinary ones: the "task ends at the
     * next API return" rule of w16_host_event belongs to the program body (VB40016.DLL's WEP calls GetCurrentTask). */
    uint8_t was_exiting=s->exiting;if(wep)s->exiting=0;
    if(!error)error=drive(h,i,1);
    if(wep && !s->exiting)s->exiting=was_exiting;
    if(!wep && !(s->frame.eax&65535) && !error)error=11;
    h->tasks[i].depth--;s->boundary[depth].slack=0;if(!s->escaped)s->frame=saved;view(&h->tasks[i],&s->frame);unpin_frame(h,pins);
    return error;
}
/* fx-inst-win16: NE_OpenFile (Wine 10.0 ne_segment.c): the module file
 * opened read-only, deny-write, as a DOS handle of task i; -1 on failure. */
int32_t w16_host_open_module(struct w16_host *h,unsigned i,unsigned slot) {
    const struct w16_module *m=&h->loader.modules[slot];uint16_t buffer;uint32_t bytes;
    if(!h->ops.dos || w16_global_alloc(&h->globals,W16_GMEM_ZEROINIT,W16_MODULE_PATH,h->tasks[i].handle,&buffer))return -1;
    uint8_t *text=w16_global_pointer(&h->globals,buffer,&bytes);
    for(unsigned n=0;n+1<W16_MODULE_PATH && m->path[n];n++)text[n]=(uint8_t)m->path[n];
    struct ciuki_w32_win16_args r={.eax=0x3d20,.ds=W16_GLOBAL_SELECTOR_OF(buffer),.edx=0};
    uint32_t error=h->ops.dos(h->cookie,&h->tasks[i],&r);
    w16_global_free(&h->globals,buffer);
    return error || (r.eflags&1)?-1:(int32_t)(r.eax&65535);
}
/* WOWCallback16Ex(target, WCB16_PASCAL) of the self-loader on its own
 * stack: SS = DS = ES = the 0xFF00-byte self-loading selector, SP below
 * its top; words are pushed first argument first; DX:AX comes back. */
static uint32_t selfload_call(struct w16_host *h,unsigned i,uint32_t target,const uint16_t *words,unsigned count,
                              uint16_t stack,uint32_t *result) {
    struct w16_host_state *s=&h->state[i];struct w16_task *t=&h->tasks[i];
    if(!(target>>16) || !w16_frame_code_ok((uint16_t)(target>>16),(uint16_t)target,lookup,&h->selectors))
        return fail(h,i,"win16-selfload-entry",11);
    struct ciuki_w32_win16_args saved=s->frame;
    uint16_t pins[6];uint32_t error=pin_frame(h,&saved,pins);if(error)return error;
    unsigned depth=t->depth++;
    if(depth==W16_CALLBACK_DEPTH){t->depth--;unpin_frame(h,pins);return 8;}
    s->escaped=0;
    s->frame.ss=s->frame.ds=s->frame.es=stack;s->frame.fs=s->frame.gs=0;s->frame.esp=0xff00u-0x20u;
    s->boundary[depth].ss=stack;s->boundary[depth].sp=0xff00u-0x20u;s->boundary[depth].slack=0;
    for(unsigned n=0;!error && n<count;n++)error=push(h,&s->frame,words[n],2);
    if(!error)error=push(h,&s->frame,h->stubs.selector,2);
    if(!error)error=push(h,&s->frame,0,2);
    if(!error){s->frame.cs=(uint16_t)(target>>16);s->frame.eip=(uint16_t)target;error=drive(h,i,1);}
    if(!error && s->escaped)error=fail(h,i,"win16-selfload-escaped",1460);
    if(result)*result=((s->frame.edx&65535u)<<16)|(s->frame.eax&65535u);
    t->depth--;s->frame=saved;s->escaped=0;view(t,&s->frame);unpin_frame(h,pins);
    return error;
}
/* fx-inst-win16: Wine 10.0 ne_segment.c NE_LoadAllSegments for a
 * self-loading module: segment 1 is loaded (w16_ldr_load wrote MyAlloc,
 * EntryAddrProc and SetOwner into its header); a 0xFF00-byte selector owned
 * by the module is the loader's stack; BootApp(hModule, hFile) runs, then
 * LoadAppSeg(hModule, hFile, segnum) for each later segment the database
 * does not mark LOADED, its result becoming hSeg (LOADED). Every segment
 * handle then passes w16_ldr_selfload_adopt. A segment with no file data
 * that the self-loader left unallocated gets a zeroed block as
 * NE_CreateSegment would give it. */
uint32_t w16_host_selfload(struct w16_host *h,unsigned i,unsigned slot) {
    struct w16_module *m=&h->loader.modules[slot];struct w16_host_state *s=&h->state[i];
    if(m->state!=W16_MOD_SELFLOAD)return 0;
    if(s->selfloading)return fail(h,i,"win16-selfload-nested",50);
    uint32_t boot,load,error=w16_ldr_selfload_entries(&h->loader,slot,&boot,&load,0);
    if(error)return fail(h,i,"win16-selfload-header",error);
    uint16_t stack;
    if((error=w16_global_alloc(&h->globals,W16_GMEM_ZEROINIT,0xff00u,m->handle,&stack)))return fail(h,i,"win16-selfload-stack",error);
    uint16_t stack_sel=W16_GLOBAL_SELECTOR_OF(stack);
    int32_t file=w16_host_open_module(h,i,slot);
    if(file<0)return fail(h,i,"win16-selfload-open",2);
    s->selfloading=slot+1u;
    uint16_t words[3]={m->handle,(uint16_t)file,0};
    error=selfload_call(h,i,boot,words,2,stack_sel,0);
    for(uint16_t segno=2;!error && segno<=m->image->segment_count;segno++) {
        uint16_t handle=0,flags=0;
        if((error=w16_ldr_db_segment(&h->loader,slot,segno,&handle,&flags,0)))break;
        if(!(flags&W16_NE_SEG_LOADED)) {
            if(m->image->segments[segno-1].sector) {
                uint32_t result=0;words[2]=segno;
                if((error=selfload_call(h,i,load,words,3,stack_sel,&result)))break;
                handle=(uint16_t)result;
            } else if(!handle) {
                const struct ne_segment *g=&m->image->segments[segno-1];
                uint32_t bytes=m->dgroup==segno?m->image->autodata_bytes:g->allocation;
                if((error=w16_global_alloc_ex(&h->globals,W16_GMEM_ZEROINIT,bytes?bytes:1u,m->handle,
                                              (g->flags&NE_SEG_DATA)?0:W16_GBLOCK_CODE,&handle)))break;
            }
            flags|=W16_NE_SEG_LOADED;
            if((error=w16_ldr_db_segment(&h->loader,slot,segno,&handle,&flags,1)))break;
        }
        if((error=w16_ldr_selfload_adopt(&h->loader,slot,segno,handle,h->tasks[i].handle))) {
            error=fail(h,i,"win16-selfload-segment",error);break;
        }
    }
    s->selfloading=0;
    struct ciuki_w32_win16_args close={.eax=0x3e00,.ebx=(uint32_t)file};h->ops.dos(h->cookie,&h->tasks[i],&close);
    if(!error && (error=w16_ldr_selfload_complete(&h->loader,slot)))error=fail(h,i,"win16-selfload-incomplete",error);
    return error;
}
/* fx-bc-w16c round 2: Windows 95 KERNEL calls the exported DllEntryPoint of
 * a 16-bit DLL whose expected Windows version is 4.0 or later, after LibMain
 * with DLL_PROCESS_ATTACH (1) and before WEP with DLL_PROCESS_DETACH (0):
 *   BOOL FAR PASCAL DllEntryPoint(DWORD dwReason, WORD hInst, WORD wDS,
 *                                 WORD wHeapSize, DWORD dwReserved1, WORD wReserved2)
 * (Windows 95 SDK thunk documentation, KB Q154093; Wine 10.0
 * ne_segment.c NE_CallDllEntryPoint, which also ignores the result).
 * Flat-thunk DLLs call ThunkConnect16 from it. */
static uint32_t dll_entry(struct w16_host *h,unsigned i,unsigned slot,uint32_t reason) {
    struct w16_module *m=&h->loader.modules[slot];uint32_t entry;
    if(!m->library || m->image->expected_version<0x400 ||
       w16_ldr_proc(&h->loader,slot,"DllEntryPoint",&entry))return 0;
    uint16_t instance=m->dgroup?m->instance[0]:m->handle,ds=m->dgroup?W16_GLOBAL_SELECTOR_OF(m->instance[0]):0;
    struct w16_host_state *s=&h->state[i];struct ciuki_w32_win16_args saved=s->frame;
    uint16_t pins[6];uint32_t error=pin_frame(h,&saved,pins);if(error)return error;
    unsigned depth=h->tasks[i].depth++;
    if(depth==W16_CALLBACK_DEPTH){h->tasks[i].depth--;unpin_frame(h,pins);return 8;}
    s->escaped=0;s->boundary[depth].ss=saved.ss;s->boundary[depth].sp=stack_offset(h,&saved);
    s->frame.cs=(uint16_t)(entry>>16);s->frame.eip=(uint16_t)entry;s->frame.ds=s->frame.es=ds;s->frame.fs=s->frame.gs=0;
    const uint32_t values[]={reason,instance,ds,m->image->heap,0,0,h->stubs.selector,0};
    const uint8_t sizes[]={4,2,2,2,4,2,2,2};
    for(unsigned n=0;!error && n<sizeof(sizes);n++)error=push(h,&s->frame,values[n],sizes[n]);
    if(!error)error=drive(h,i,1);
    h->tasks[i].depth--;if(!s->escaped)s->frame=saved;view(&h->tasks[i],&s->frame);unpin_frame(h,pins);
    return error;
}
static uint32_t initialize_module(struct w16_host *h,unsigned task,unsigned slot) {
    if(h->initialized[slot])return 0;h->initialized[slot]=1;
    struct w16_module *m=&h->loader.modules[slot];
    if(m->state==W16_MOD_SELFLOAD) {uint32_t error=w16_host_selfload(h,task,slot);if(error){h->initialized[slot]=0;return error;}}
    for(unsigned j=0;j<m->image->module_count;j++)if(m->bindings[j] && !(m->bindings[j]&0x8000)) {
        unsigned dep=(m->bindings[j]&0x3fff)-1;
        if(dep>=W16_MODULES_MAX)return 11;
        uint32_t error=initialize_module(h,task,dep);if(error){h->initialized[slot]=0;return error;}
    }
    th_module_loaded(h,task,slot);th_start_dll(h,task,slot);   /* fx-win16beta round 2: NFY_LOADSEG, NFY_STARTDLL */
    uint32_t error=module_call(h,task,slot,0,0);
    if(!error)error=dll_entry(h,task,slot,1);
    h->initialized[slot]=error?0:2;
    if(!error && m->library) {
        for(unsigned n=0;n<h->init_count;n++)if(h->init_order[n]==slot) {
            for(unsigned j=n+1;j<h->init_count;j++)h->init_order[j-1]=h->init_order[j];h->init_count--;break;
        }
        h->init_order[h->init_count++]=(uint16_t)slot;
    }return error;
}
static void retire_callbacks(struct w16_host *h,uint16_t owner,const struct w16_module *module) {
    for(unsigned i=0;i<W16UI_CALLBACKS;i++) {
        struct w16ui_callback *callback=&h->ui.callbacks[i];if(!callback->used)continue;
        int retiring=owner && callback->owner==owner;
        if(module)for(unsigned j=0;j<module->image->segment_count;j++)
            if((callback->farproc>>16)==module->seg_selector[j])retiring=1;
        if(!retiring)continue;
        if(callback->used==1)h->ui.ops.revoke(h->ui.opaque,callback->native);
        else h->ui.ops.free_stub16(h->ui.opaque,callback->farproc);
        callback->used=0;
    }
}
/* Review r1 F6: 1 when releasing one use of module `slot` would free it while a live task of the group runs it. */
static int module_running(const struct w16_host *h,unsigned slot) {
    if(slot>=W16_MODULES_MAX || h->loader.modules[slot].usage>1)return 0;
    for(unsigned j=0;j<W16_TASKS_MAX;j++)if((h->tasks[j].flags&W16_TASK_LIVE) && h->state[j].slot==slot)return 1;
    return 0;
}
/* Keep every zero-use dependency on the same lifecycle path as its caller.
 * Clear strong edges as they are consumed, so the portable loader's final
 * release cannot bypass WEP or decrement a dependency for a second time. */
uint32_t w16_host_release_module(struct w16_host *h,unsigned task,unsigned slot) {
    if(slot>=W16_MODULES_MAX)return 6;
    struct w16_module *m=&h->loader.modules[slot];
    if(!m->state || !m->usage || h->initialized[slot]==3)return 0;
    if(m->usage>1){w16_ldr_release(&h->loader,slot);return 0;}
    uint8_t initialized=h->initialized[slot];h->initialized[slot]=3;
    uint32_t error=initialized==2?dll_entry(h,task,slot,0):0;
    if(!error && initialized==2)error=module_call(h,task,slot,1,W16_WEP_FREE_DLL);
    if(error){h->initialized[slot]=initialized;return error;}
    /* A WEP may acquire a fresh reference. The current release then only
     * drops its own reference and leaves the module initialized. */
    if(m->usage>1){h->initialized[slot]=initialized;w16_ldr_release(&h->loader,slot);return 0;}
    th_module_freed(h,task,slot);   /* fx-win16beta round 2: NFY_DELMODULE, NFY_FREESEG */
    retire_callbacks(h,0,m);
    th_forget_module(h,m);   /* review r1 F4 */
    if(m->library){w16ui_classes_release(&h->ui,m->handle);for(unsigned j=0;j<W16_TASKS_MAX;j++)w16ui_classes_release(&h->ui,m->instance[j]);}
    for(unsigned j=0;j<m->image->module_count;j++) {
        uint16_t binding=m->bindings[j];
        if(!binding || (binding&0xc000u))continue; /* builtin or weak cycle */
        unsigned dependency=(binding&0x3fffu)-1;
        if(dependency==slot)continue;
        m->bindings[j]=0;
        if((error=w16_host_release_module(h,task,dependency)))return error;
    }
    if(h->library_local[slot]) {
        if(h->binding.local==h->library_local[slot])h->binding.local=0;
        h->memory->meta_free(h->memory_cookie,h->library_local[slot]);h->library_local[slot]=0;
    }
    for(unsigned n=0;n<h->init_count;n++)if(h->init_order[n]==slot) {
        for(unsigned j=n+1;j<h->init_count;j++)h->init_order[j-1]=h->init_order[j];h->init_count--;break;
    }
    h->initialized[slot]=0;w16_ldr_release(&h->loader,slot);return 0;
}
/* The loader frees a module itself when the module's import cycle is
 * collected as a unit (sdk/win16/rt/ldr16.c, review 1514), or when its last
 * use goes outside w16_host_release_module. Run its WEP and drop the host's
 * per-module state then, exactly once (state 3: the host's own release is
 * already doing it). */
void w16_host_retire_module(void *p,uint32_t slot) {
    struct w16_host *h=p;
    if(slot>=W16_MODULES_MAX)return;
    struct w16_module *m=&h->loader.modules[slot];
    uint8_t initialized=h->initialized[slot];
    if(initialized==3)return;
    if(initialized==2) {
        unsigned task=h->binding.current?(unsigned)(h->binding.current-h->tasks):W16_TASKS_MAX;
        if(task<W16_TASKS_MAX && (h->tasks[task].flags&W16_TASK_LIVE)) {
            h->initialized[slot]=3;(void)module_call(h,task,slot,1,W16_WEP_FREE_DLL);
        }
    }
    {   /* fx-win16beta round 2: NFY_DELMODULE, NFY_FREESEG on the task that dropped the last use, when there is one */
        unsigned task=h->binding.current?(unsigned)(h->binding.current-h->tasks):W16_TASKS_MAX;
        if(task<W16_TASKS_MAX && (h->tasks[task].flags&W16_TASK_LIVE))th_module_freed(h,task,slot);else h->notified[slot]=0;
    }
    retire_callbacks(h,0,m);
    th_forget_module(h,m);   /* review r1 F4 */
    if(m->library){w16ui_classes_release(&h->ui,m->handle);for(unsigned j=0;j<W16_TASKS_MAX;j++)w16ui_classes_release(&h->ui,m->instance[j]);}
    if(h->library_local[slot]) {
        if(h->binding.local==h->library_local[slot])h->binding.local=0;
        h->memory->meta_free(h->memory_cookie,h->library_local[slot]);h->library_local[slot]=0;
    }
    for(unsigned n=0;n<h->init_count;n++)if(h->init_order[n]==slot) {
        for(unsigned j=n+1;j<h->init_count;j++)h->init_order[j-1]=h->init_order[j];h->init_count--;break;
    }
    h->initialized[slot]=0;
}
/* fx-inst-win16: LocalAlloc grows the heap with its DS segment (Wine 10.0
 * krnl386.exe16/local.c LOCAL_GrowHeap: GlobalReAlloc16 of the segment, up
 * to 64 KiB) when the heap ends at the segment end. The block keeps its
 * selector; the heap gets the new bytes. */
static uint32_t local_grow(void *p,uint32_t bytes,uint8_t **segment) {
    struct w16_local_grow *g=p;struct w16_host *h=g->host;
    struct w16_global_block *b=w16_global_block_of(&h->globals,g->heap->selector);
    if(!b || bytes>65536u)return 6;
    uint16_t handle=b->handle,selector=b->selector,result=0;
    uint32_t e=w16_global_grow_segment(&h->globals,handle,bytes,&result),n;
    if(e)return e;
    b=w16_global_block_of(&h->globals,result);
    if(!b || b->selector!=selector)return 8;
    *segment=w16_global_pointer(&h->globals,result,&n);
    return *segment && n>=bytes?0:8;
}
/* The local heap of a GlobalAlloc block that is not a module's DGROUP (Wine 10.0 krnl386.exe16/local.c LocalInit16
 * accepts any selector). An entry whose block was freed is dropped; `create` makes one for a live block. */
static struct w16_local_heap *block_heap(struct w16_host *h,uint16_t selector,int create) {
    struct w16_global_block *block=w16_global_block_of(&h->globals,selector);
    int live=block && block->selector==selector,free_slot=-1;
    for(unsigned n=0;n<16;n++) {
        if(h->block_local[n].heap && (!w16_global_block_of(&h->globals,h->block_local[n].selector) ||
           w16_global_block_of(&h->globals,h->block_local[n].selector)->selector!=h->block_local[n].selector)) {
            if(h->binding.local==h->block_local[n].heap)h->binding.local=0;
            h->memory->meta_free(h->memory_cookie,h->block_local[n].heap);h->block_local[n].heap=0;
        }
        if(h->block_local[n].heap && h->block_local[n].selector==selector)return live?h->block_local[n].heap:0;
        if(!h->block_local[n].heap && free_slot<0)free_slot=(int)n;
    }
    if(!create || !live || free_slot<0)return 0;
    struct w16_local_heap *heap=h->memory->meta_alloc(h->memory_cookie,sizeof(*heap));if(!heap)return 0;
    w16_zero(heap,sizeof(*heap));
    h->block_local[free_slot].selector=selector;h->block_local[free_slot].heap=heap;
    return heap;
}
static struct w16_local_heap *local_for(struct w16_host *h,unsigned i,uint16_t ds) {
    if(ds==h->state[i].local.selector || ds==h->tasks[i].dgroup)return &h->state[i].local;
    for(unsigned j=0;j<W16_MODULES_MAX;j++) {
        struct w16_module *m=&h->loader.modules[j];
        if(!m->state || !m->dgroup || m->seg_selector[m->dgroup-1]!=ds)continue;
        if(!h->library_local[j]) {
            struct w16_local_heap *heap=h->memory->meta_alloc(h->memory_cookie,sizeof(*heap));if(!heap)return 0;
            uint32_t bytes;uint8_t *segment=w16_global_pointer(&h->globals,m->instance[0],&bytes);
            if(!segment || w16_local_init(heap,segment,bytes,ds,0,m->image->heap)) {
                h->memory->meta_free(h->memory_cookie,heap);return 0;
            }
            h->library_grow[j]=(struct w16_local_grow){h,heap};heap->grow=local_grow;heap->grow_cookie=&h->library_grow[j];
            h->library_local[j]=heap;
        }
        return h->library_local[j];
    }
    return block_heap(h,ds,0);
}
static uint32_t initialize(struct w16_host *h,unsigned i) {
    struct w16_host_state *s=&h->state[i];struct w16_task *t=&h->tasks[i];
    struct w16_module *m=&h->loader.modules[s->slot];
    uint32_t bytes;uint8_t *segment=w16_global_pointer(&h->globals,t->instance,&bytes);
    if(!segment)return 487;
    uint32_t top=stack_offset(h,&s->frame),stack=m->image->stack;
    if(top<stack || top>65535u)return 87;
    w16_put16(segment+10,(uint16_t)(top-stack));w16_put16(segment+12,(uint16_t)top);w16_put16(segment+14,(uint16_t)top);
    if(m->image->heap) {
        uint32_t e=w16_local_init(&s->local,segment,bytes,t->dgroup,0,m->image->heap);
        if(e)return e;
        s->grow=(struct w16_local_grow){h,&s->local};s->local.grow=local_grow;s->local.grow_cookie=&s->grow;
    }
    uint32_t n;uint8_t *psp=w16_global_pointer(&h->globals,s->psp_block,&n);unsigned tail=0x81;
    psp[0x81u+psp[0x80]]=0; /* Win16 CRTs consume a NUL-terminated command tail. */
    while(tail<0x81u+psp[0x80] && (psp[tail]==' ' || psp[tail]=='\t'))tail++;
    s->frame.eax=1;s->frame.ebx=psp[0x80]?tail:0x80;s->frame.ecx=top-stack;s->frame.edx=t->show;s->frame.es=t->psp;
    th_instance_loaded(h,i);if(h->dying)return 6;   /* fx-win16beta round 2: NFY_LOADSEG of a further instance's DGROUP */
    uint32_t error=initialize_module(h,i,s->slot);
    if(error)return error;
    return push(h,&s->frame,0,2);
}
static uint32_t guest_string(struct w16_host *h,uint32_t p,char *out,unsigned capacity) {
    unsigned available=65536u-(p&65535);if(available>capacity)available=capacity;
    for(unsigned j=0;j<available;j++) {
        uint32_t error=memory(h,(uint16_t)(p>>16),(p&65535)+j,out+j,1,0);if(error)return error;
        if(!out[j])return 0;
    }
    return 87;
}
static uint32_t winmem(struct w16_host *h,unsigned i,const struct w16_export *entry) {
    static const char *const names[]={"GetWinMem32Version","Global32Alloc","Global32Realloc","Global32Free",
        "Global16PointerAlloc","Global16PointerFree","Global32CodeAlias","Global32CodeAliasFree"};
    static const uint8_t sizes[][5]={{0},{4,4,4,2},{2,4,2},{2,2},{2,4,4,4,2},{2,4,2},{2,4,2},{2,2,2}};
    unsigned op;for(op=0;op<8;op++){const char *a=entry->name,*b=names[op];while(*a && *a==*b){a++;b++;}if(!*a && !*b)break;}
    if(op==8)return 127;
    struct ciuki_w32_win16_args *f=&h->state[i].frame;uint32_t a[5]={0},n=entry->arg_bytes,error;
    for(unsigned j=0;j<5 && sizes[op][j];j++) {
        n-=sizes[op][j];if((error=args(h,f,n,&a[j],sizes[op][j])))return error;
    }
    uint32_t parameters[5]={0},pointer=0,result=0;unsigned output_bytes=0;
    for(unsigned j=0;j<5;j++)parameters[j]=a[j];
    if(op==W16_MEM_ALLOC){pointer=a[1];parameters[1]=a[2];parameters[2]=a[3];output_bytes=2;}
    if(op==W16_MEM_CODE){pointer=a[1];parameters[1]=a[2];output_bytes=2;}
    if(op==W16_MEM_POINTER){pointer=a[2];parameters[2]=a[3];parameters[3]=a[4];output_bytes=4;}
    uint32_t value=0;
    if(output_bytes && memory(h,pointer>>16,pointer&65535,&value,output_bytes,1))result=3;
    else result=w16_winmem_call(&h->winmem,op,parameters,&value);
    if(!result && output_bytes && memory(h,pointer>>16,pointer&65535,&value,output_bytes,1)) {
        uint32_t undo[3]={op==W16_MEM_ALLOC?value:parameters[0],value,0},ignored;
        if(op==W16_MEM_ALLOC)undo[1]=0;
        w16_winmem_call(&h->winmem,op==W16_MEM_ALLOC?W16_MEM_FREE:op==W16_MEM_CODE?W16_MEM_CODE_FREE:W16_MEM_POINTER_FREE,undo,&ignored);result=3;
    }
    if(op==W16_MEM_VERSION)result=value;
    if((error=return16(h,f,entry->arg_bytes)))return error;
    f->eax=(f->eax&0xffff0000u)|(result&65535u);return 0;
}
/* SOUND: the Windows 3.1 SDK voice-queue API. Windows 95/98 keep the
 * module for compatibility but no driver owns the voice device, so
 * OpenSound reports S_SERDVNA (-1, device not available) as the SDK
 * documents for a busy/absent device; the queue calls then succeed as
 * no-ops (Wine 10.0 sound.c has the same values) and DoBeep beeps.
 * KEYBOARD: the documented API ordinals call the native USER/KERNEL
 * equivalents on bounded host copies; Inquire/Enable/Disable/SetSpeed are
 * USER's private driver interface and stay undefined dynalinks. */
static uint32_t drivers(struct w16_host *h,unsigned i,const struct w16_export *e) {
    struct ciuki_w32_win16_args *f=&h->state[i].frame;
    uint32_t value=0,error=0,a[5]={0},offset=e->arg_bytes;
    static const uint8_t widths[][5]={[4]={2,2,4,4,2},[5]={4,4},[6]={4,4},[133]={4,4,2},[134]={4,4,2},[135]={4,4,2},
        [128]={2},[129]={2},[130]={2},[131]={2,2}};
    int sound=e->module[0]=='S';
    if(!sound)for(unsigned n=0;n<5 && widths[e->ordinal][n];n++) {
        offset-=widths[e->ordinal][n];if((error=args(h,f,offset,&a[n],widths[e->ordinal][n])))return error;
    }
    uintptr_t native=0;
#define NATIVE(m,n) (native=h->ops.resolve(h->cookie,m,n))
    if(sound) {
        if(e->ordinal==1)value=0xffffu;
        else if(e->ordinal==17 && NATIVE("user32.dll","MessageBeep"))((int (W32API *)(unsigned))native)(0xffffffffu);
    } else switch(e->ordinal) {
    case 4: {
        uint8_t keys[256];uint16_t result=0;
        if((error=memory(h,a[2]>>16,a[2]&65535,keys,256,0)))return error;
        if(!NATIVE("user32.dll","ToAscii"))return 127;
        value=(uint16_t)((int (W32API *)(unsigned,unsigned,const uint8_t *,uint16_t *,unsigned))native)(a[0],a[1],keys,&result,a[4]);
        if((int16_t)value && (error=memory(h,a[3]>>16,a[3]&65535,&result,2,1)))return error;
        break;
    }
    case 5:case 6:case 134:case 135: {
        /* Strings convert up to their NUL; the Buff forms convert nLength
         * bytes, 0 meaning 64 KiB (Windows 3.1 SDK). Converted in bounded
         * chunks, each copied in and out through the selector checks. */
        int ansi=e->ordinal==5 || e->ordinal==134;
        if(!NATIVE("user32.dll",ansi?"CharToOemBuffA":"OemToCharBuffA"))return 127;
        uint32_t total=e->ordinal<128?65536u:(a[2]&65535)?a[2]&65535:65536u,done=0;
        while(done<total) {
            char text[512];uint32_t count=total-done<sizeof(text)?total-done:sizeof(text),end=count;
            if(e->ordinal<128) {
                for(end=0;end<count;end++) {
                    if((error=memory(h,a[0]>>16,(a[0]&65535)+done+end,text+end,1,0)))return error;
                    if(!text[end]){end++;break;}
                }
            } else if((error=memory(h,a[0]>>16,(a[0]&65535)+done,text,count,0)))return error;
            ((int (W32API *)(const char *,char *,unsigned))native)(text,text,end);
            if((error=memory(h,a[1]>>16,(a[1]&65535)+done,text,end,1)))return error;
            done+=end;if(end<count || (e->ordinal<128 && !text[end-1]))break;
        }
        value=e->ordinal<128?0xffffu:1;break;
    }
    case 128:if(NATIVE("user32.dll","OemKeyScan"))value=((uint32_t (W32API *)(unsigned))native)(a[0]&255);else value=0xffffffffu;break;
    case 129:value=NATIVE("user32.dll","VkKeyScanA")?(uint16_t)((int16_t (W32API *)(char))native)((char)a[0]):0xffffu;break;
    case 130:value=NATIVE("user32.dll","GetKeyboardType")?(uint16_t)((int (W32API *)(int))native)((int16_t)a[0]):0;break;
    case 131:value=NATIVE("user32.dll","MapVirtualKeyA")?(uint16_t)((unsigned (W32API *)(unsigned,unsigned))native)(a[0],a[1]):0;break;
    case 132:value=NATIVE("kernel32.dll","GetOEMCP")?(uint16_t)((unsigned (W32API *)(void))native)():437;break;
    case 133: {
        char name[256];unsigned size=a[2]>sizeof(name)?sizeof(name):a[2];
        if(!size || !NATIVE("user32.dll","GetKeyNameTextA"))break;
        value=(uint16_t)((int (W32API *)(int32_t,char *,int))native)((int32_t)a[0],name,(int)size);
        if(value>=size)value=size-1;name[value]=0;
        if((error=memory(h,a[1]>>16,a[1]&65535,name,value+1,1)))return error;break;
    }
    default:return 127;
    }
#undef NATIVE
    if((error=return16(h,f,e->arg_bytes)))return error;
    if(e->returns!=W16_RET_VOID)f->eax=(f->eax&0xffff0000u)|(value&0xffffu);
    if(e->returns==W16_RET_LONG)f->edx=(f->edx&0xffff0000u)|(value>>16);
    view(&h->tasks[i],f);return 0;
}
/* fx-pointprint c28: GDI.240-247, the Print Manager functions of the Windows 3.1 printer-driver interface (DDK, Device Driver
 * Adaptation Guide, "Print Jobs" and "Print Manager Support"). The driver opens the job at STARTDOC with the output port and
 * the title (OpenJob), writes its device data (WriteSpool), brackets pages (StartSpoolPage/EndSpoolPage), and at ENDDOC
 * commits it (CloseJob) or at ABORTDOC removes it (DeleteJob). They go to the host's spool ops (the CiukiOS spooler):
 * Wine 10.0 dlls/gdi.exe16/printdrv.c forwards OpenJob to StartDocA and WriteSpool to the PASSTHROUGH escape of the same
 * spooler instead. Departures from Wine, after the DDK: DeleteJob discards the job (Wine closes it as CloseJob), the
 * pages reach the spooler (Wine's StartSpoolPage/EndSpoolPage are unimplemented FIXMEs returning 1), and the job table
 * holds W16_PRINT_JOBS jobs (Wine 1). WriteDialog shows the driver's message with OK/Cancel as Wine does (MessageBoxA,
 * caption "Printing Error"); GetSpoolJob answers 0 as Wine. A job handle is the table index + 1. */
static uint32_t w16_get32(const uint8_t *p){return (uint32_t)w16_get16(p)|(uint32_t)w16_get16(p+2)<<16;}
static int job_slot(struct w16_host *h,uint16_t handle){return handle && handle<=W16_PRINT_JOBS && h->jobs[handle-1].used?(int)handle-1:-1;}
static uint32_t spool(struct w16_host *h,unsigned i,const struct w16_export *e) {
    struct ciuki_w32_win16_args *f=&h->state[i].frame;
    uint8_t raw[10]={0};uint32_t error=e->arg_bytes?args(h,f,0,raw,e->arg_bytes):0,value=(uint32_t)W16_SP_ERROR;
    if(error)return error;
    /* Pascal: the last argument is at the lowest address. */
    const struct w16_spool_ops *o=h->spool;
    switch(e->ordinal) {
    case 240: { /* OpenJob(lpOutput, lpTitle, hDC): raw = hDC(0) lpTitle(2) lpOutput(6) */
        char output[128]={0},title[128]={0};
        uint32_t po=w16_get32(raw+6),pt=w16_get32(raw+2);uint16_t dc=w16_get16(raw);
        /* A title longer than the buffer is cut, as the Print Manager's queue line is (the job still prints). */
        if(po && (error=guest_string(h,po,output,sizeof(output))) && error!=87)return error;
        if(pt && (error=guest_string(h,pt,title,sizeof(title))) && error!=87)return error;
        output[sizeof(output)-1]=title[sizeof(title)-1]=0;
        unsigned k;for(k=0;k<W16_PRINT_JOBS && h->jobs[k].used;k++);
        if(!o || !o->open){value=(uint32_t)W16_SP_ERROR;break;}
        if(k==W16_PRINT_JOBS){value=(uint32_t)W16_SP_OUTOFMEMORY;break;}
        int32_t id=o->open(h->spool_cookie,output,title,dc);
        if(id<=0){value=(uint32_t)(id<0?id:W16_SP_ERROR);break;}
        h->jobs[k].id=id;h->jobs[k].dc=dc;h->jobs[k].used=1;h->jobs[k].pages=0;value=k+1;break;
    }
    case 241: { /* WriteSpool(hJob, lpData, cch): raw = cch(0) lpData(2) hJob(6) */
        int k=job_slot(h,w16_get16(raw+6));int16_t count=(int16_t)w16_get16(raw);uint32_t p=w16_get32(raw+2);
        if(k<0 || count<0 || !o){value=(uint32_t)W16_SP_ERROR;break;}
        uint8_t chunk[512];uint32_t done=0;int32_t r=0;
        while(done<(uint32_t)count) {
            uint32_t n=(uint32_t)count-done;if(n>sizeof(chunk))n=sizeof(chunk);
            if((error=memory(h,(uint16_t)(p>>16),(p&65535)+done,chunk,n,0)))return error;
            r=o->write(h->spool_cookie,h->jobs[k].id,chunk,n);if(r<0)break;
            done+=n;
        }
        value=(uint32_t)(r<0?r:(int32_t)count);break;
    }
    case 242: { /* WriteDialog(hJob, lpMsg, cchMsg): raw = cch(0) lpMsg(2) hJob(6) */
        char text[256]={0};uint32_t p=w16_get32(raw+2);
        if(p && (error=guest_string(h,p,text,sizeof(text))) && error!=87)return error;
        text[sizeof(text)-1]=0;
        uintptr_t box=h->ops.resolve(h->cookie,"user32.dll","MessageBoxA");value=0;
        if(box) {
            uint32_t depth;w16_host_before_wait(h,&depth);
            value=(uint16_t)((int (W32API *)(uintptr_t,const char *,const char *,unsigned))box)(0,text,"Printing Error",1);
            w16_host_after_wait(h,depth);
        }
        break;
    }
    case 243:case 244: { /* CloseJob(hJob) raw = hJob(0); DeleteJob(hJob, nNotUsed) raw = nNotUsed(0) hJob(2) */
        int k=job_slot(h,w16_get16(raw+(e->ordinal==244?2:0)));
        if(k<0 || !o){value=(uint32_t)W16_SP_ERROR;break;}
        int32_t r=o->finish(h->spool_cookie,h->jobs[k].id,e->ordinal==244);
        h->jobs[k].used=0;value=(uint32_t)(r<0?r:1);break;
    }
    case 245:value=0;break; /* GetSpoolJob: Wine 10.0 answers 0 */
    case 246:case 247: { /* StartSpoolPage/EndSpoolPage(hJob): SP_OK 1 */
        int k=job_slot(h,w16_get16(raw));
        if(k<0 || !o){value=(uint32_t)W16_SP_ERROR;break;}
        int32_t r=o->page?o->page(h->spool_cookie,h->jobs[k].id,e->ordinal==246):1;
        if(e->ordinal==246 && r>=0 && h->jobs[k].pages<255)h->jobs[k].pages++;
        value=(uint32_t)(r<0?r:1);break;
    }
    default:return 127;
    }
    if((error=return16(h,f,e->arg_bytes)))return error;
    f->eax=(f->eax&0xffff0000u)|(value&0xffffu);
    if(e->returns==W16_RET_LONG)f->edx=(f->edx&0xffff0000u)|(value>>16);
    view(&h->tasks[i],f);return 0;
}
/* fx-pointprint c29: the brute functions and QueryAbort (brute.c w16_brute); the arguments are read from the guest stack,
 * the callee pops them (Pascal). A nested far call (dmEnumObj's callback) restores this frame before the return. */
static uint32_t brute(struct w16_host *h,unsigned i,const struct w16_export *e) {
    struct ciuki_w32_win16_args *f=&h->state[i].frame;
    uint8_t raw[40]={0};uint32_t value=0,error=e->arg_bytes>sizeof(raw)?87:e->arg_bytes?args(h,f,0,raw,e->arg_bytes):0;
    if(error)return error;
    if((error=w16_brute(h,i,e->ordinal,raw,e->arg_bytes,&value)))return error;
    f=&h->state[i].frame;
    if((error=return16(h,f,e->arg_bytes)))return error;
    f->eax=(f->eax&0xffff0000u)|(value&0xffffu);
    if(e->returns==W16_RET_LONG)f->edx=(f->edx&0xffff0000u)|(value>>16);
    view(&h->tasks[i],f);return 0;
}
/* fx-pointprint c32: the builtin DIBENG (dibeng.c); StretchDIBits pops 50 argument bytes. */
static uint32_t dibeng(struct w16_host *h,unsigned i,const struct w16_export *e) {
    struct ciuki_w32_win16_args *f=&h->state[i].frame;
    uint8_t raw[64]={0};uint32_t value=0,error=e->arg_bytes>sizeof(raw)?87:e->arg_bytes?args(h,f,0,raw,e->arg_bytes):0;
    if(error)return error;
    if((error=w16_dibeng(h,i,e->ordinal,raw,e->arg_bytes,&value)))return error;
    f=&h->state[i].frame;
    if((error=return16(h,f,e->arg_bytes)))return error;
    f->eax=(f->eax&0xffff0000u)|(value&0xffffu);
    if(e->returns==W16_RET_LONG)f->edx=(f->edx&0xffff0000u)|(value>>16);
    view(&h->tasks[i],f);return 0;
}
uint8_t *w16_host_pointer(struct w16_host *h,uint32_t far,uint32_t bytes,int write) {
    uint32_t linear;
    if(!h || !(far>>16) || !bytes || w16_linear32(&h->selectors,(struct w16_address32){far&65535u,(uint16_t)(far>>16),0},bytes,write!=0,&linear))return 0;
    if(!h->ops.probe(h->cookie,linear,bytes,write))return 0;
    return h->memory->pointer(h->memory_cookie,linear,bytes);
}
uint8_t *w16_host_pointer32(struct w16_host *h,uint16_t selector,uint32_t offset,uint32_t bytes,int write) {
    uint32_t linear;
    if(!h || !selector || !bytes || w16_linear32(&h->selectors,(struct w16_address32){offset,selector,0},bytes,write!=0,&linear))return 0;
    if(!h->ops.probe(h->cookie,linear,bytes,write))return 0;
    return h->memory->pointer(h->memory_cookie,linear,bytes);
}
/* fx-bc-w16c round 2: Windows 95 generic thunks. The paired 32-bit DLL
 * loads into this host process (contract D02 amendment), as Windows 9x
 * loads it into the context its Win16 tasks share, and runs as native flat
 * code: guest selectors map this process's own linear addresses, so a
 * converted 16:16 pointer is the selector base plus offset, exactly the
 * pointer Windows' MapSL gives. Sources: Windows 95 SDK/NT 4.0 SDK
 * wownt16.h (LoadLibraryEx32W, GetProcAddress32W, FreeLibrary32W,
 * GetVDMPointer32W, CallProc32W, _CallProcEx32W, CPEX_DEST_*) and Wine 10.0 krnl386.exe16/thunk.c (argument order, mask
 * bits and stack cleanup):
 * - CallProc32W(p1..pn, lpProc32, fAddressConvert, cParams) is Pascal: the
 *   callee pops 12+4n bytes; mask bit k converts the k-th parameter
 *   counted from the last one (bit 0 = pn); the target is stdcall.
 * - _CallProcEx32W(cParams, fAddressConvert, lpProc32, p1..pn) is cdecl
 *   (caller pops); mask bit k converts p(k+1); bit 31 of cParams
 *   (CPEX_DEST_CDECL) makes the target cdecl.
 * At most 32 parameters (the documented limit); a larger count is the
 * named fault win16-thunk-arguments. A NULL or invalid 16:16 pointer
 * converts to NULL, as GetVDMPointer32W reports an invalid address. */
#define W16_CPEX_DEST_CDECL 0x80000000u
static uint32_t flat_pointer(struct w16_host *h,uint32_t segptr) {
    uint32_t linear=0;
    if(!(segptr>>16) || w16_linear32(&h->selectors,(struct w16_address32){segptr&65535u,(uint16_t)(segptr>>16),0},1,false,&linear))
        return 0;
    return linear;
}
/* Flat thunks (Windows 95 thunk compiler). The 16-bit DLL holds a
 * ThunkDataSL16 ("SL01", checksum, ..., fpData at 10h, spData at 14h,
 * flags2 at 20h, apiDatabase at 28h) and calls ThunkConnect16 from its
 * DllEntryPoint; the 32-bit DLL's DllMain calls KERNEL32 ThunkConnect32
 * with its ThunkDataSL32 (same magic and checksum, data at 0Ch,
 * offsetTargetTable at 20h, relative to the thunk-data name it passes).
 * A thunk entry sets CX = target number * 4, EAX = its stub (nonzero) and
 * EDX = the ThunkDataSL16 and jumps to C16ThkSL01; the first call loads
 * the 32-bit DLL when no ThunkConnect32 has registered targets, and a
 * missing connection returns apiDatabase[n].errorReturnValue after popping
 * nrArgBytes. Layouts and behaviour: Wine 10.0 krnl386.exe16/thunk.c
 * (ThunkConnect16/32, C16ThkSL, C16ThkSL01) and winebuild relay.c
 * (CallFrom16Thunk register contract). This host never patches the stub:
 * every call takes the same checked path. */
static void w16_put32(uint8_t *p,uint32_t v){w16_put16(p,(uint16_t)v);w16_put16(p+2,(uint16_t)(v>>16));}
static int flat_find(struct w16_host *h,uint32_t sl16) {
    for(unsigned n=0;n<W16_FLAT_THUNKS;n++)if(h->flat[n].used && h->flat[n].sl16==sl16)return (int)n;
    return -1;
}
static uint8_t *flat_bytes(struct w16_host *h,uint32_t linear,uint32_t bytes) {
    return linear && h->ops.probe(h->cookie,linear,bytes,0)?h->memory->pointer(h->memory_cookie,linear,bytes):0;
}
static void module_base(const char *path,char *out,unsigned capacity) {
    const char *base=path;for(const char *p=path;*p;p++)if(*p=='/' || *p=='\\' || *p==':')base=p+1;
    unsigned n=0;while(base[n] && base[n]!='.' && n+1<capacity){out[n]=(char)w16_upper(base[n]);n++;}out[n]=0;
}
/* fx-bc-w16c round 3: the task whose thread holds the Win16 lock (the
 * host token) is the one native 32-bit code runs on behalf of: a thunk body
 * called from that task, as Windows 9x runs a flat thunk on the caller's
 * thread under the Win16Mutex. Other threads have no Win16 context. */
static int current_task(struct w16_host *h) {
    uint32_t tid=h->ops.tid(h->cookie);struct w16_task *t=h->binding.current;
    if(!tid || __atomic_load_n(&h->token,__ATOMIC_ACQUIRE)!=tid || !t)return -1;
    unsigned i=(unsigned)(t-h->tasks);
    return i<W16_TASKS_MAX && (t->flags&W16_TASK_LIVE) && h->state[i].tid==tid?(int)i:-1;
}
static uint32_t load_command(struct w16_host *,unsigned,char *,uint32_t,int,int,uint16_t,uint32_t *);
static void native_begin(struct w16_host *h,unsigned i,uint32_t *depth) {
    h->state[i].native_depth++;w16_host_before_wait(h,depth);
}
static void native_end(struct w16_host *h,unsigned i,uint32_t depth) {
    w16_host_after_wait(h,depth);h->state[i].native_depth--;
}
static int native_library(struct w16_host *h,uint32_t module) {
    for(unsigned n=0;n<W16_NATIVE_LIBRARIES;n++)
        if((h->native_libraries[n].uses || h->native_libraries[n].pending) && h->native_libraries[n].module==module)return (int)n;
    return -1;
}
static uint32_t connect32_locked(struct w16_host *,uint32_t,uint32_t,const char *,const char *,uint32_t,uint32_t);
/* KERNEL32 ThunkConnect32 (Wine 10.0 krnl386.exe16/thunk.c, _loadthunk):
 * the 16-bit DLL's exported thunk data must carry the same magic and
 * checksum. SL01 (16->32): ThunkConnect16 must have run; the target table
 * is at the thunk-data name plus offsetTargetTable. LS01 (32->16): the
 * 16-bit DLL is loaded for the calling task when it is not loaded yet (Wine
 * LoadLibrary16), and ThunkDataLS32.targetTable (08h) receives the flat
 * address of ThunkDataLS16.targetTable (MapSL), the table of 16:16 targets
 * KERNEL32's QT_Thunk/FT_Prolog stubs index. */
uint32_t w16_host_thunk_connect32(struct w16_host *h,uint32_t td32,uint32_t name,const char *module16,const char *module32,
                                  uint32_t module,uint32_t reason) {
    int acquired=w16_host_native_enter(h);if(acquired<0)return 0;
    uint32_t result=connect32_locked(h,td32,name,module16,module32,module,reason);
    w16_host_native_leave(h,acquired);return result;
}
static uint32_t connect32_locked(struct w16_host *h,uint32_t td32,uint32_t name,const char *module16,const char *module32,
                                  uint32_t module,uint32_t reason) {
    (void)module32;int task=current_task(h);if(task<0)return 0;
    uint8_t *data=td32 && h->ops.probe(h->cookie,td32,0x24,1)?h->memory->pointer(h->memory_cookie,td32,0x24):0;char text[W16_EXPORT_NAME_MAX],base[W16_MODULE_NAME];
    if(!data || !name || !module16)return 0;
    int ls=data[0]=='L' && data[1]=='S';
    if(!ls && (data[0]!='S' || data[1]!='L'))return 0;
    if(data[2]!='0' || data[3]!='1')return 0;
    uint8_t *at=flat_bytes(h,name,1);unsigned n=0;
    while(at && n+1<sizeof(text) && (at=flat_bytes(h,name+n,1)) && *at){text[n++]=(char)*at;}
    if(!at || *at)return 0;text[n]=0;
    module_base(module16,base,sizeof(base));
    uint32_t slot,segptr;int connection=-1,retained=0;
    if(ls) {
        for(unsigned k=0;k<W16_FLAT_THUNKS;k++)if(h->ls[k].used && h->ls[k].td32==td32 && h->ls[k].module32==module){connection=(int)k;break;}
        /* A retained record identifies one NE partner. Do not let a new
         * module16 silently reuse it (Wine _loadthunk resolves module16
         * before validating the thunk data on each attach). */
        if(connection>=0 && (w16_ldr_find(&h->loader,base,&slot) || slot!=h->ls[connection].slot))return 0;
        if(reason==0) {
            if(connection<0)return 0;
            slot=h->ls[connection].slot;h->ls[connection].used=0;w16_put32(data+8,0);
            return !w16_host_release_module(h,(unsigned)task,slot);
        }
        if(reason!=1)return 1;
        if(connection<0) {
            for(unsigned k=0;k<W16_FLAT_THUNKS;k++)if(!h->ls[k].used){connection=(int)k;break;}
            if(connection<0)return 0;
            /* LoadLibrary16 takes a filename, including spaces. Acquire a
             * reference even when an earlier caller already loaded it. */
            char command[512];unsigned k=0;uint32_t handle=0;command[0]='"';
            while(module16[k] && k+3<sizeof(command)) {if(module16[k]=='"')return 0;command[k+1]=module16[k];k++;}
            if(module16[k])return 0;command[k+1]='"';command[k+2]=0;
            if(load_command(h,(unsigned)task,command,0,0,0,1,&handle) || handle<32 || h->dying)return 0;
            for(slot=0;slot<W16_MODULES_MAX;slot++)if(h->loader.modules[slot].state && h->loader.modules[slot].handle==handle)break;
            if(slot==W16_MODULES_MAX)return 0; /* a builtin is not an NE partner */
            /* The connection owns this use, independently of task handles. */
            h->state[task].library_uses[slot]--;retained=1;
        }
    }
    if(ls && !retained)slot=h->ls[connection].slot;
    else if(!retained && w16_ldr_find(&h->loader,base,&slot))goto refused;
    if(w16_ldr_proc(&h->loader,slot,text,&segptr))goto refused;
    uint32_t sl16=flat_pointer(h,segptr);uint8_t *data16=flat_bytes(h,sl16,ls?0x10:0x2c);
    if(!data16 || w16_get32(data16)!=w16_get32(data) || w16_get32(data16+4)!=w16_get32(data+4))goto refused;
    if(ls) {
        if(reason==1) {
            uint32_t table=flat_pointer(h,w16_get32(data16+8));
            if(!table)goto refused;
            w16_put32(data+8,table);
            h->ls[connection].td32=td32;h->ls[connection].module32=module;h->ls[connection].slot=(uint16_t)slot;
            h->ls[connection].used=1;
        }
        return 1;
    }
    int c=flat_find(h,sl16);
    if(c<0 || !w16_get32(data16+0x10))return 0; /* ThunkConnect16 was not called */
    if(reason==1) {
        if(w16_get32(data+0x20)>UINT32_MAX-name)return 0;
        if(!flat_bytes(h,name+w16_get32(data+0x20),4))return 0;
        w16_put32(data+0x0c,w16_get32(data16+0x10));
        h->flat[c].targets=name+w16_get32(data+0x20);
    } else if(reason==0)h->flat[c].targets=0;
    return 1;
refused:
    if(retained)(void)w16_host_release_module(h,(unsigned)task,slot);
    return 0;
}
static uint32_t flat_call(struct w16_host *h,unsigned i,const struct w16_export *e) {
    struct ciuki_w32_win16_args *f=&h->state[i].frame;
    uint32_t target=0,number=((uint16_t)f->ecx)/4,error;
    if(f->ecx&3)return fail(h,i,"win16-thunk-target",127);
    if(e->ordinal==630) {
        int registered=0;
        for(unsigned n=0;n<W16_FLAT_THUNKS;n++)if(h->flat[n].used && h->flat[n].targets && h->flat[n].targets==f->edx)registered=1;
        if(!registered || f->edx>UINT32_MAX-(uint16_t)f->ecx)return fail(h,i,"win16-thunk-target",127);
        uint8_t *slot=flat_bytes(h,f->edx+(uint16_t)f->ecx,4);if(slot)target=w16_get32(slot);
    } else {
        uint32_t sl16=f->eax?flat_pointer(h,f->edx):f->edx;int c=flat_find(h,sl16);
        if(c<0)return fail(h,i,"win16-thunk-not-connected",1462);
        if(!h->flat[c].targets && !h->flat[c].loading && h->ops.load32 && !h->flat[c].module32) {
            h->flat[c].loading=1;uint32_t depth;native_begin(h,i,&depth);
            uint32_t module=h->ops.load32(h->cookie,h->flat[c].dll32,0,0);native_end(h,i,depth);
            h->flat[c].module32=module;h->flat[c].loading=0;
            if(h->dying)return 6;
        }
        if(h->flat[c].targets) {
            uint8_t *slot=flat_bytes(h,h->flat[c].targets+4*number,4);if(slot)target=w16_get32(slot);
        } else {
            /* No ThunkConnect32: the API database's error value and size. */
            uint8_t *data16=flat_bytes(h,sl16,0x2c);uint8_t *api=data16?flat_bytes(h,flat_pointer(h,w16_get32(data16+0x28))+8*number,8):0;
            if(!api)return fail(h,i,"win16-thunk-not-connected",1462);
            uint32_t value=w16_get32(api+4);
            if((error=return16(h,f,w16_get32(api)&0xffffu)))return error;
            low(&f->eax,(uint16_t)value);low(&f->edx,(uint16_t)(value>>16));view(&h->tasks[i],f);return 0;
        }
    }
    if(!target || !h->ops.call_sl)return fail(h,i,"win16-thunk-target",127);
    uint32_t sp=stack_offset(h,f),frame;uint16_t bp=(uint16_t)f->ebp;
    if(sp<18 || w16_linear32(&h->selectors,(struct w16_address32){sp-18,f->ss,0},22,true,&frame))
        return fail(h,i,"win16-thunk-stack",487);
    if((error=memory(h,f->ss,sp-2,&bp,2,1)))return error;
    uint32_t edx=0,ecx=0,depth;native_begin(h,i,&depth);
    uint32_t eax=h->ops.call_sl(h->cookie,target,frame,&edx,&ecx);native_end(h,i,depth);
    if(h->dying)return 6;
    if((error=return16(h,f,ecx&255u)))return error;
    f->eax=eax;f->edx=edx;f->ecx=ecx&0xffff00ffu;view(&h->tasks[i],f);return 0;
}
static uint32_t thunks(struct w16_host *h,unsigned i,const struct w16_export *e) {
    struct ciuki_w32_win16_args *f=&h->state[i].frame;
    uint32_t a[3]={0},value=0,error=0,pop=e->arg_bytes;
    if(e->ordinal==630 || e->ordinal==631)return flat_call(h,i,e);
    if(e->ordinal!=651 && (error=args(h,f,0,a,e->arg_bytes)))return error;
    switch(e->ordinal) {
    case 651: { /* ThunkConnect16(module16, module32, hInst16, dwReason, TD, thunkfun32, cs) */
        uint32_t td,reason,names[2];uint8_t data[0x24];char dll16[W16_MODULE_PATH],dll32[128];
        if((error=args(h,f,6,&td,4)) || (error=args(h,f,10,&reason,4)) || (error=args(h,f,16,names,8)))return error;
        if(!(td>>16) || (error=memory(h,(uint16_t)(td>>16),td&65535u,data,sizeof(data),0)))return error?error:87;
        if(data[0]=='L' && data[1]=='S' && data[2]=='0' && data[3]=='1'){value=1;break;}
        if(data[0]!='S' || data[1]!='L' || data[2]!='0' || data[3]!='1')break;
        if((error=guest_string(h,names[1],dll16,sizeof(dll16))) || (error=guest_string(h,names[0],dll32,sizeof(dll32))))return error;
        uint32_t sl16=flat_pointer(h,td);int c=flat_find(h,sl16);
        if(reason==1) {
            if(c<0)for(unsigned n=0;n<W16_FLAT_THUNKS;n++)if(!h->flat[n].used){c=(int)n;break;}
            if(c<0)break;
            if(!h->flat[c].used){w16_zero(&h->flat[c],sizeof(h->flat[c]));h->flat[c].used=1;h->flat[c].sl16=sl16;}
            module_base(dll16,h->flat[c].dll16,sizeof(h->flat[c].dll16));w16_copy(h->flat[c].dll32,dll32,sizeof(dll32));
            /* fpData: this host's ThunkDataSL is the 16-bit record itself. */
            uint32_t words[2]={sl16,0};
            if((error=memory(h,(uint16_t)(td>>16),(td&65535u)+0x10,words,8,1)))return error;
            if((w16_get32(data+0x20)&0x80000000u) && h->ops.load32 && !h->flat[c].module32) {
                h->flat[c].loading=1;uint32_t depth;native_begin(h,i,&depth);
                uint32_t module=h->ops.load32(h->cookie,h->flat[c].dll32,0,0);native_end(h,i,depth);
                h->flat[c].module32=module;h->flat[c].loading=0;
                if(h->dying)return 6;
            }
        } else if(reason==0 && c>=0) {
            if(h->flat[c].module32 && h->ops.free32) {
                uint32_t module=h->flat[c].module32,depth;h->flat[c].module32=0;
                native_begin(h,i,&depth);h->ops.free32(h->cookie,module);native_end(h,i,depth);
            }
            w16_zero(&h->flat[c],sizeof(h->flat[c]));
        }
        value=1;break;
    }
    case 513: { /* LoadLibraryEx32W(lpszLibFile, hFile, dwFlags) */
        char path[W16_MODULE_PATH];uint32_t name=a[2];
        if(!name)break;
        if((error=guest_string(h,name,path,sizeof(path))))return error;
        if(h->ops.load32) {
            uint32_t depth;native_begin(h,i,&depth);value=h->ops.load32(h->cookie,path,a[1],a[0]);native_end(h,i,depth);
            if(value && !h->dying) {
                int lib=native_library(h,value);
                if(lib<0)for(unsigned n=0;n<W16_NATIVE_LIBRARIES;n++)if(!h->native_libraries[n].uses && !h->native_libraries[n].pending){lib=(int)n;break;}
                if(lib<0){if(h->ops.free32){uint32_t module=value;native_begin(h,i,&depth);h->ops.free32(h->cookie,module);native_end(h,i,depth);}value=0;}
                else {h->native_libraries[lib].module=value;h->native_libraries[lib].uses++;}
            }
        }
        break;
    }
    case 514: {
        int lib=native_library(h,a[0]);
        if(lib>=0 && h->native_libraries[lib].uses && h->ops.free32) {
            uint32_t retired[W16_NATIVE_PROCS]={0};
            /* Reserve this release before dropping the token. A concurrent
             * release cannot consume the same use or recycle this slot. */
            h->native_libraries[lib].uses--;h->native_libraries[lib].pending++;
            if(!h->native_libraries[lib].uses)
                for(unsigned n=0;n<W16_NATIVE_PROCS;n++)if(h->native_procs[n].module==a[0]) {
                    retired[n]=h->native_procs[n].address;h->native_procs[n].address=0;
                }
            uint32_t depth;native_begin(h,i,&depth);value=h->ops.free32(h->cookie,a[0]);native_end(h,i,depth);
            h->native_libraries[lib].pending--;
            if(!value) {
                h->native_libraries[lib].uses++;
                for(unsigned n=0;n<W16_NATIVE_PROCS;n++)if(retired[n]) {
                    unsigned at=0;
                    for(;at<W16_NATIVE_PROCS;at++)if(h->native_procs[at].module==a[0] && h->native_procs[at].address==retired[n])break;
                    if(at==W16_NATIVE_PROCS)for(at=0;at<W16_NATIVE_PROCS;at++)if(!h->native_procs[at].address)break;
                    if(at<W16_NATIVE_PROCS){h->native_procs[at].module=a[0];h->native_procs[at].address=retired[n];}
                }
            }
        } else if(lib<0 && a[0] && h->ops.free32) {
            /* Native code may supply a valid HMODULE obtained outside
             * LoadLibraryEx32W. The loader, not this cache, validates it. */
            uint32_t depth;native_begin(h,i,&depth);value=h->ops.free32(h->cookie,a[0]);native_end(h,i,depth);
            if(value)for(unsigned n=0;n<W16_NATIVE_PROCS;n++)if(h->native_procs[n].module==a[0])h->native_procs[n].address=0;
        }
        break;
    }
    case 515: { /* GetProcAddress32W(hModule, lpszProc): a name or an ordinal */
        char name[256];uint32_t proc=a[0];
        if(!a[1] || !h->ops.proc32)break;
        if(proc>>16) {
            if((error=guest_string(h,proc,name,sizeof(name))))return error;
            value=h->ops.proc32(h->cookie,a[1],name,0);
        } else value=h->ops.proc32(h->cookie,a[1],0,proc);
        if(value) {
            unsigned n=0;
            for(;n<W16_NATIVE_PROCS;n++)if(h->native_procs[n].address==value && h->native_procs[n].module==a[1])break;
            if(n==W16_NATIVE_PROCS)for(n=0;n<W16_NATIVE_PROCS;n++)if(!h->native_procs[n].address)break;
            if(n==W16_NATIVE_PROCS)value=0;
            else {h->native_procs[n].module=a[1];h->native_procs[n].address=value;}
        }
        break;
    }
    case 516: { /* GetVDMPointer32W(vp, fMode): 1 protected mode, 0 real mode */
        uint16_t mode=(uint16_t)a[0];uint32_t vp=(a[0]>>16)|(a[1]<<16);
        if(mode)value=flat_pointer(h,vp);
        else {
            /* Real-mode segments this host maps, as DPMI 0002h does. */
            uint16_t segment=(uint16_t)(vp>>16),sel=segment==0?h->bios_ivt:segment==0x40?h->bios_bda:segment==0xf000?h->bios_rom:0;
            if(sel)(void)w16_linear32(&h->selectors,(struct w16_address32){vp&65535u,sel,0},1,false,&value);
        }
        break;
    }
    case 517:case 518: {
        uint32_t ex=e->ordinal==518,count=ex?a[0]&~W16_CPEX_DEST_CDECL:a[0],mask=a[1],proc=a[2],params[32];
        if(count>32)return fail(h,i,"win16-thunk-arguments",87);
        for(uint32_t k=0;k<count;k++) {
            uint32_t value32;if((error=args(h,f,12+4*k,&value32,4)))return error;
            if(mask&(1u<<k))value32=flat_pointer(h,value32);
            params[ex?k:count-1-k]=value32;
        }
        if(!ex)pop=12+4*count;
        int known=0;for(unsigned n=0;n<W16_NATIVE_PROCS;n++)if(proc && h->native_procs[n].address==proc)known=1;
        if(proc && !known)return fail(h,i,"win16-thunk-target",127);
        if(proc && h->ops.call32) {
            uint32_t depth;native_begin(h,i,&depth);value=h->ops.call32(h->cookie,proc,params,count,ex && (a[0]&W16_CPEX_DEST_CDECL));native_end(h,i,depth);
        }
        if(h->dying)return 6;
        break;
    }
    default:return 127;
    }
    if(h->dying)return 6;
    if((error=return16(h,f,e->convention==W16_CC_CDECL?0:pop)))return error;
    f->eax=(f->eax&0xffff0000u)|(value&0xffffu);f->edx=(f->edx&0xffff0000u)|(value>>16);
    view(&h->tasks[i],f);return 0;
}
/* fx-bc-w16c round 3: 32->16 flat thunks. KERNEL32 QT_Thunk and FT_Thunk
 * (Wine 10.0 krnl386.exe16/thunk.c; Pietrek, DDJ 1996 "Thunking in
 * Windows 95") run the 16-bit target as a nested call of the task whose
 * thread holds the Win16 lock: the argument block of the 32-bit stack is
 * copied to the task's 16-bit stack, a far return to the host's return stub
 * is pushed, EAX..EDI are loaded and the target runs until it returns.
 * DS/ES/FS/GS keep the task's selectors (the 32-bit flat selectors are not
 * Win16 selectors; exported 16-bit functions load their own DS) and BP keeps
 * the task's value. EAX, ECX and EDX come back; popped is the number of
 * argument bytes the target removed (RETF n of a Pascal function, 0 for
 * cdecl), which QT_Thunk and FT_Thunk add to the 32-bit ESP.
 * FT_Thunk's map: bit n marks the DWORD at offset 2n of the block, a flat
 * pointer into the block (a structure the thunk code copied there), passed
 * as SS:offset of its copy on the 16-bit stack. Word granularity follows
 * Wine's description ("the DWORD starting at ESP+4 + 2*i") and the 16-bit
 * frame, whose far pointers sit at word offsets. After the call the block
 * is copied back from the 16-bit stack with the converted slots restored,
 * so the thunk code reads what the 16-bit target wrote into the structures
 * (Wine copies back its pre-call copy; its comment says "Copy modified
 * buffers back"). A pointer outside the block is the named fault
 * win16-thunk-pointer: Windows dereferences it with SS and the result would
 * be garbage. */
static uint32_t call16_locked(struct w16_host *h,struct w16_call16 *c) {
    int task=current_task(h);
    if(!c)return 87;
    c->popped=0;
    if(task<0)return 5;
    if(h->dying)return 6;
    unsigned i=(unsigned)task;struct w16_task *t=&h->tasks[i];struct w16_host_state *s=&h->state[i];
    uint32_t bytes=c->bytes&~1u,error=0,originals[32]={0};
    if(bytes>W16_CALL16_BYTES || (bytes && !c->args) || (c->flags&~W16_CALL_LONG_RETURN))return 87;
    if(t->depth==W16_CALLBACK_DEPTH)return 8;
    uint8_t block[W16_CALL16_BYTES];
    if(bytes) {
        uint8_t *source=h->ops.probe(h->cookie,c->args,bytes,c->copy_back!=0)?h->memory->pointer(h->memory_cookie,c->args,bytes):0;
        if(!source)return 487;
        w16_copy(block,source,bytes);
    }
    uint16_t selector=(uint16_t)(c->target>>16),offset=(uint16_t)c->target;
    if(!selector || !w16_frame_code_ok(selector,offset,lookup,&h->selectors))return fail(h,i,"win16-thunk-target",87);
    uint32_t base=stack_offset(h,&s->frame);
    if(base<bytes+4)return fail(h,i,"win16-thunk-stack",487);
    uint32_t start=base-bytes;
    for(unsigned n=0;n<32;n++)if(c->map&(1u<<n)) {
        if(2*n+4>bytes)return fail(h,i,"win16-thunk-pointer",87);
        uint32_t pointer=w16_get32(block+2*n);originals[n]=pointer;
        if(!pointer)continue;
        if(pointer<c->args || pointer-c->args>=bytes)return fail(h,i,"win16-thunk-pointer",87);
        w16_put32(block+2*n,((uint32_t)s->frame.ss<<16)|((start+(pointer-c->args))&0xffffu));
    }
    struct ciuki_w32_win16_args saved=s->frame;
    uint16_t pins[6];if((error=pin_frame(h,&saved,pins)))return error;
    s->escaped=0;unsigned depth=t->depth++;
    s->boundary[depth].ss=s->frame.ss;s->boundary[depth].sp=base;s->boundary[depth].slack=(uint16_t)bytes;
    if(bytes && !(error=memory(h,s->frame.ss,start,block,bytes,1)))set_sp(h,&s->frame,start);
    if(c->flags&W16_CALL_LONG_RETURN) {
        /* A 0x66 far return pops EIP (4 bytes) and a 4-byte CS slot. */
        if(!error)error=push(h,&s->frame,h->stubs.selector,4);
        if(!error)error=push(h,&s->frame,0,4);
    } else {
        if(!error)error=push(h,&s->frame,h->stubs.selector,2);
        if(!error)error=push(h,&s->frame,0,2);
    }
    if(!error) {
        s->frame.cs=selector;s->frame.eip=offset;
        s->frame.eax=c->eax;s->frame.ebx=c->ebx;s->frame.ecx=c->ecx;s->frame.edx=c->edx;s->frame.esi=c->esi;s->frame.edi=c->edi;
        error=drive(h,i,1);
    }
    if(!error && !s->escaped) {
        c->esp=stack_offset(h,&s->frame);c->popped=c->esp-start;
        c->eax=s->frame.eax;c->ebx=s->frame.ebx;c->ecx=s->frame.ecx;c->edx=s->frame.edx;
        if(c->copy_back && bytes && !(error=memory(h,saved.ss,start,block,bytes,0))) {
            for(unsigned n=0;n<32;n++)if(c->map&(1u<<n))w16_put32(block+2*n,originals[n]);
            uint8_t *target=h->ops.probe(h->cookie,c->args,bytes,1)?h->memory->pointer(h->memory_cookie,c->args,bytes):0;
            if(target)w16_copy(target,block,bytes);else error=487;
        }
    }
    int escaped=s->escaped;
    t->depth--;s->boundary[depth].slack=0;if(!escaped)s->frame=saved;view(t,&s->frame);unpin_frame(h,pins);
    return error?error:escaped?1460u:0;
}
uint32_t w16_host_call16(struct w16_host *h,struct w16_call16 *c) {
    if(!c)return 87;
    int acquired=w16_host_native_enter(h);if(acquired<0)return 5;
    uint32_t result=call16_locked(h,c);w16_host_native_leave(h,acquired);return result;
}
/* fx-pointprint c28: GDI's far call into a driver entry (the same frame discipline as a 32->16 thunk: the callee returns
 * to the host's return stub; the task's frame is restored afterwards). */
uint32_t w16_host_far_call(struct w16_host *h,unsigned i,uint32_t target,const uint8_t *block,uint32_t bytes,uint32_t *dx_ax) {
    if(!h || i>=W16_TASKS_MAX || current_task(h)!=(int)i)return 5;
    if(h->dying)return 6;
    if(bytes>W16_CALL16_BYTES || (bytes&1u) || (bytes && !block) || !dx_ax)return 87;
    struct w16_task *t=&h->tasks[i];struct w16_host_state *s=&h->state[i];uint32_t error=0;
    if(t->depth==W16_CALLBACK_DEPTH)return 8;
    uint16_t selector=(uint16_t)(target>>16),offset=(uint16_t)target;
    if(!selector || !w16_frame_code_ok(selector,offset,lookup,&h->selectors))return 87;
    uint32_t base=stack_offset(h,&s->frame);
    if(base<bytes+4)return 487;
    uint32_t start=base-bytes;
    struct ciuki_w32_win16_args saved=s->frame;
    uint16_t pins[6];if((error=pin_frame(h,&saved,pins)))return error;
    s->escaped=0;unsigned depth=t->depth++;
    s->boundary[depth].ss=s->frame.ss;s->boundary[depth].sp=base;s->boundary[depth].slack=0;
    if(bytes && !(error=memory(h,s->frame.ss,start,(void *)block,bytes,1)))set_sp(h,&s->frame,start);
    if(!error)error=push(h,&s->frame,h->stubs.selector,2);
    if(!error)error=push(h,&s->frame,0,2);
    if(!error){s->frame.cs=selector;s->frame.eip=offset;error=drive(h,i,1);}
    if(!error && !s->escaped)*dx_ax=((s->frame.edx&0xffffu)<<16)|(s->frame.eax&0xffffu);
    int escaped=s->escaped;
    t->depth--;s->boundary[depth].slack=0;if(!escaped)s->frame=saved;view(t,&s->frame);unpin_frame(h,pins);
    return error?error:escaped?1460u:0;
}
uint32_t w16_host_load_library(struct w16_host *h,unsigned i,const char *path,uint32_t *slot) {
    if(!h || !path || !slot || i>=W16_TASKS_MAX || current_task(h)!=(int)i)return 5;
    const uint8_t *bytes;uint32_t size;char resolved[W16_MODULE_PATH];
    if(!h->loader.open)return 126;
    uint32_t error=h->loader.open(h->loader.open_cookie,path,&bytes,&size,resolved,sizeof(resolved));
    if(error)return error;
    struct w16_load_error load_error;uint32_t s;
    if((error=w16_ldr_load(&h->loader,bytes,size,resolved,h->load_policy,&s,&load_error)))return error;
    if(!h->loader.modules[s].library){(void)w16_ldr_release(&h->loader,s);return 11;}
    error=initialize_module(h,i,s);
    if(error){if(!h->dying)(void)w16_host_release_module(h,i,s);return error;}
    h->state[i].library_uses[s]++;*slot=s;return 0;
}
uint32_t w16_host_free_library(struct w16_host *h,unsigned i,uint32_t slot) {
    if(!h || i>=W16_TASKS_MAX || slot>=W16_MODULES_MAX || current_task(h)!=(int)i)return 5;
    if(!h->state[i].library_uses[slot])return 6;
    h->state[i].library_uses[slot]--;return w16_host_release_module(h,i,slot);
}
/* fx-win16beta: USER.OpenDriver's module (Windows 3.1 SDK, "Installable Drivers"; Wine 10.0 mmsystem.dll16/driver.c
 * DRIVER_TryOpenDriver16): LoadLibrary16 of FILE on the calling task, as KERNEL.95 does, then GetProcAddress16 of
 * "DRIVERPROC". The driver list owns the module use, not the task (an installable driver is system-wide in Windows
 * 3.x/9x and outlives the program that opened it), as a flat-thunk connection owns its NE partner (connect32_locked).
 * 0 with *module and *proc set; 127 for a module without DRIVERPROC (the module is released again); a load error
 * otherwise (2 for a module that is not found, 11 for a bad format, 5 off a Win16 task). A builtin has no DRIVERPROC. */
uint32_t w16_host_driver_load(struct w16_host *h,const char *file,uint16_t *module,uint32_t *proc) {
    if(!h || !file || !module || !proc)return 87;
    int task=current_task(h);if(task<0)return 5;
    char command[W16_MODULE_PATH+3];unsigned k=0;uint32_t handle=0,slot;command[0]='"';
    while(file[k] && k+3<sizeof(command)){if(file[k]=='"')return 123;command[k+1]=file[k];k++;}
    if(file[k] || !k)return 123;
    command[k+1]='"';command[k+2]=0;
    uint32_t error=load_command(h,(unsigned)task,command,0,0,0,1,&handle);
    if(error)return error;
    if(handle<32)return handle?handle:2;
    for(slot=0;slot<W16_MODULES_MAX;slot++)if(h->loader.modules[slot].state && h->loader.modules[slot].handle==handle)break;
    if(slot==W16_MODULES_MAX)return 127;
    if(h->state[task].library_uses[slot])h->state[task].library_uses[slot]--;
    if(w16_ldr_proc(&h->loader,slot,"DRIVERPROC",proc) || !*proc) {
        if(!h->dying)(void)w16_host_release_module(h,(unsigned)task,slot);
        return 127;
    }
    *module=(uint16_t)handle;return 0;
}
/* fx-win16beta: CloseDriver's FreeLibrary16 of a module w16_host_driver_load gave (the driver list's use). */
uint32_t w16_host_driver_free(struct w16_host *h,uint16_t module) {
    if(!h)return 87;
    int task=current_task(h);if(task<0)return 5;
    for(unsigned slot=0;slot<W16_MODULES_MAX;slot++)if(h->loader.modules[slot].state && h->loader.modules[slot].handle==module)
        return h->dying?0:w16_host_release_module(h,(unsigned)task,slot);
    return 6;
}
/* MapLS/UnMapLS/MapSL (KERNEL32 and KERNEL.357-359; Wine 10.0
 * krnl386.exe16/selector.c). MapLS gives a 16:16 alias of a flat pointer:
 * a pointer below 64 KiB is returned as is (Wine: !HIWORD gives LOWORD);
 * otherwise one 64 KiB writable data selector per base, reference counted
 * and kept for reuse. Wine aligns the base to 32 KiB; this host bases it on
 * the pointer's page, because the descriptor SET rule needs the base page
 * mapped (round-1 amendment), so the alias still reaches at least
 * 60 KiB past the pointer. The limit is clipped to the selector window.
 * MapLS needs the Win16 lock (the caller is a task's thread); 0 otherwise. */
static uint32_t map_ls_locked(struct w16_host *h,uint32_t linear) {
    if(!(linear>>16))return linear&0xffffu;
    if(current_task(h)<0 || h->dying)return 0;
    uint32_t base=linear&~(W16_PAGE-1u);int spare=-1;
    for(unsigned n=0;n<W16_MAPLS_MAX;n++) {
        if(h->maps[n].selector && h->maps[n].base==base) {
            if(h->maps[n].count==0xffffu)return 0;
            h->maps[n].count++;return ((uint32_t)h->maps[n].selector<<16)|(linear-base);
        }
        if(!h->maps[n].count && (spare<0 || (!h->maps[spare].selector && h->maps[n].selector)))spare=(int)n;
    }
    if(spare<0 || base<h->selectors.window_low || base>=h->selectors.window_high || !h->ops.probe(h->cookie,base,1,0))return 0;
    uint32_t bytes=h->selectors.window_high-base;if(bytes>W16_TILE)bytes=W16_TILE;
    uint16_t selector;
    if(w16_sel_alloc(&h->selectors,base,bytes,false,true,0,&selector))return 0;
    if(h->maps[spare].selector)w16_sel_free(&h->selectors,h->maps[spare].selector);
    h->maps[spare].base=base;h->maps[spare].selector=selector;h->maps[spare].count=1;
    return ((uint32_t)selector<<16)|(linear-base);
}
uint32_t w16_host_map_ls(struct w16_host *h,uint32_t linear) {
    int acquired=w16_host_native_enter(h);if(acquired<0)return 0;
    uint32_t result=map_ls_locked(h,linear);w16_host_native_leave(h,acquired);return result;
}
void w16_host_unmap_ls(struct w16_host *h,uint32_t segptr) {
    int acquired=w16_host_native_enter(h);if(acquired<0)return;
    uint16_t selector=(uint16_t)(segptr>>16);
    if(selector)for(unsigned n=0;n<W16_MAPLS_MAX;n++)if(h->maps[n].selector==selector){if(h->maps[n].count)h->maps[n].count--;break;}
    w16_host_native_leave(h,acquired);
}
/* MapSL: the selector base plus the offset (Wine), NULL for an invalid
 * selector; a selector of 0 gives the offset itself, as Wine's base 0. */
uint32_t w16_host_map_sl(struct w16_host *h,uint32_t segptr) {
    int acquired=w16_host_native_enter(h);if(acquired<0)return 0;
    uint32_t result=segptr>>16?flat_pointer(h,segptr):segptr;w16_host_native_leave(h,acquired);return result;
}
static uint32_t load_command(struct w16_host *h,unsigned i,char *command,uint32_t parameters,int execute,int dos_exec,uint16_t show,uint32_t *result);
/* fx-pointprint c32: the user's own DIBENG.DLL in the Windows system directory (the only place Windows 9x loads a
 * Known16DLL from), found through the loader's open callback; 1 with its bytes, 0 when there is none. */
static int user_dibeng(struct w16_host *h,unsigned i,const uint8_t **bytes,uint32_t *size,char *resolved,uint32_t cap) {
    char windows[W16_MODULE_PATH],system[W16_MODULE_PATH],file[W16_MODULE_PATH];const char *application,*search;
    if(!h->loader.open)return 0;
    w16_host_search_context(h,i,windows,system,&application,&search);
    unsigned n=0;while(system[n])n++;
    if(!n || n+13>=sizeof(file))return 0;
    w16_copy(file,system,n);if(file[n-1]!='\\' && file[n-1]!='/')file[n++]='\\';
    w16_copy(file+n,"DIBENG.DLL",11);
    if(h->loader.open(h->loader.open_cookie,file,bytes,size,resolved,cap))return 0;
    return *size>=64 && (*bytes)[0]=='M' && (*bytes)[1]=='Z';
}
static uint32_t load(struct w16_host *h,unsigned i,uint32_t name,uint32_t parameters,int execute,int dos_exec,uint16_t show,uint32_t *result) {
    char command[512];
    uint32_t error=guest_string(h,name,command,sizeof(command));if(error)return error;
    return load_command(h,i,command,parameters,execute,dos_exec,show,result);
}
/* The command buffer holds 512 bytes; it is reused for a PE command line. */
/* fx-dosfromwin: Wine 10.0 server/mapping.c get_image_params, as the
 * kernel's w32_dos_kind: MZ without a Windows (NE target 2 or 4) or PE
 * header, or a non-MZ file named .COM, .PIF or .BAT. */
static int w16_dos_suffix(const char *name,const char *suffix) {
    unsigned n=0,k=0;while(name[n])n++;while(suffix[k])k++;
    if(n<=k || name[n-k-1]=='\\' || name[n-k-1]=='/' || name[n-k-1]==':')return 0;
    for(unsigned j=0;j<k;j++){char c=name[n-k+j];if(c>='A' && c<='Z')c=(char)(c-'A'+'a');if(c!=suffix[j])return 0;}
    return 1;
}
static int w16_dos_image(const uint8_t *bytes,uint32_t size,const char *name) {
    if(size>=64 && bytes[0]=='M' && bytes[1]=='Z') {
        uint32_t at=(uint32_t)bytes[60]|((uint32_t)bytes[61]<<8)|((uint32_t)bytes[62]<<16)|((uint32_t)bytes[63]<<24);
        if(at<64 || at>16u*1024*1024 || at>size || size-at<2)return 1;
        if(bytes[at]=='P' && bytes[at+1]=='E')return size-at<4;
        if(bytes[at]=='N' && bytes[at+1]=='E' && size-at>0x36 && (bytes[at+0x36]==2 || bytes[at+0x36]==4))return 0;
        return 1;
    }
    if(size>=4 && bytes[0]==0x7f && bytes[1]=='E' && bytes[2]=='L' && bytes[3]=='F')return 0;
    return w16_dos_suffix(name,".com") || w16_dos_suffix(name,".pif") || w16_dos_suffix(name,".bat");
}
static uint32_t load_command(struct w16_host *h,unsigned i,char *command,uint32_t parameters,int execute,int dos_exec,uint16_t show,uint32_t *result) {
    char path[W16_MODULE_PATH],resolved[W16_MODULE_PATH],tail[128]={0};uint32_t error;
    unsigned n=0,start=command[0]=='"',at=start;
    while(command[at] && (start?command[at]!='"':command[at]!=' ' && command[at]!='\t')) {
        if(n+1==sizeof(path))return 87;path[n++]=command[at++];
    }
    path[n]=0;if(start && command[at]=='"')at++;while(command[at]==' ' || command[at]=='\t')at++;
    unsigned len=0;while(command[at] && len+1<sizeof(tail))tail[len++]=command[at++];
    if(command[at])return 87;
    if(parameters) {
        uint8_t block[14];if((error=memory(h,parameters>>16,parameters&65535,block,14,0)))return error;
        uint32_t cmd=(uint32_t)w16_get16(block+2)|((uint32_t)w16_get16(block+4)<<16);
        if(cmd) {
            uint8_t size;if((error=memory(h,cmd>>16,cmd&65535,&size,1,0)))return error;
            if(size>=sizeof(tail))return 87;
            if((error=memory(h,cmd>>16,(cmd&65535)+1,tail,size,0)))return error;tail[size]=0;
        }
        uint32_t pshow=(uint32_t)w16_get16(block+6)|((uint32_t)w16_get16(block+8)<<16);
        if(pshow && !dos_exec){uint16_t words[2];if((error=memory(h,pshow>>16,pshow&65535,words,4,0)))return error;show=words[1];}
    }
    int builtin=builtin_name(h,path);
    const uint8_t *bytes;uint32_t size;uint32_t policy=h->load_policy;
    /* fx-pointprint c32: DIBENG is the builtin DIB engine unless the user installed Windows' own DIBENG.DLL from their
     * media into the Windows system directory: a Known16DLL, loaded from that directory only (MSBASE.INF
     * HKLM\...\SessionManager\Known16DLLs DIBENG.DLL). Its 32-bit segments load as every module's do (fx-win16beta:
     * the host's policy admits NE 2000h, tasks.c). */
    if(!execute && builtin>=0 && same_text(h->builtins[builtin].name,"DIBENG") && user_dibeng(h,i,&bytes,&size,resolved,sizeof(resolved)))
        goto library;
    if(!execute && builtin>=0){*result=0xff00u+(unsigned)builtin;return 0;}
    if(execute) {
        int extension=0;
        for(unsigned j=0;j<n;j++) {
            if(path[j]=='/' || path[j]=='\\' || path[j]==':')extension=0;
            else if(path[j]=='.')extension=1;
        }
        if(!extension){if(n+4>=sizeof(path))return 87;w16_copy(path+n,".EXE",5);}
    }
    if(!h->loader.open)return 126;
    error=h->loader.open(h->loader.open_cookie,path,&bytes,&size,resolved,sizeof(resolved));if(error){*result=error<32?error:2;return 0;}
    uint32_t pe=size>=64?((uint32_t)bytes[60]|((uint32_t)bytes[61]<<8)|((uint32_t)bytes[62]<<16)|((uint32_t)bytes[63]<<24)):size;
    /* fx-dosfromwin: KERNEL.WinExec/LoadModule of an MS-DOS program (no
     * Windows NE or PE header, or a .COM/.PIF/.BAT that is not MZ) runs it in
     * a DOS window, as Windows 3.1 and 98 hand it to WINOLDAP (Microsoft KB
     * Q83301); before, the NE loader refused it with error 11. The kernel's
     * CreateProcess classifies it with the same rule (w32_dos_kind) and
     * starts the DOS agent; the 16-bit result is an instance above 31. A
     * LoadLibrary of such a file stays error 11. */
    int dos=execute && w16_dos_image(bytes,size,resolved);
    if(dos || (pe<=size && size-pe>=4 && bytes[pe]=='P' && bytes[pe+1]=='E')) {
        /* fx-installcompat: the Win32 child is the file the 16-bit search
         * found (KERNEL.WinExec/LoadModule: current directory, Windows and
         * system directories, the task's directory, PATH; Windows 3.1 SDK),
         * named by its full path. Passing the typed name made CreateProcess
         * search again in the Win32 order (Microsoft Learn, CreateProcessA:
         * the host's application directory first), which can start another
         * file or none; Windows 9x hands the file LoadModule opened to the
         * 32-bit loader. Quoted, so a long name with spaces stays one token. */
        unsigned pos=0;command[pos++]='"';
        for(unsigned j=0;resolved[j];j++)command[pos++]=resolved[j];command[pos++]='"';
        if(tail[0]){command[pos++]=' ';for(unsigned j=0;tail[j];j++)command[pos++]=tail[j];}
        command[pos]=0;*result=h->ops.launch_pe?h->ops.launch_pe(h->cookie,command,show):2;return 0;
    }
    if(execute) {
        uint32_t env_bytes;const char *environment=(const char *)w16_global_pointer(&h->globals,h->state[i].env_block,&env_bytes);
        unsigned task;error=w16_host_task(h,bytes,size,resolved,tail,environment,show,&task);
        *result=error?(error<32?error:11):h->tasks[task].instance;
        /* fx-inst-win16: the parent yields to the new task until it has started (Wine 10.0
         * dlls/krnl386.exe16/ne_module.c NE_CreateThread: DirectedYield16(hTask) until the task has its
         * instance handle). ACME's SETUP.EXE calls FindWindow right after WinExec and cleans up its files
         * when the child's window has not appeared. */
        if(!error)w16_host_yield(h,0);
    } else {
library:;
        struct w16_load_error load_error;uint32_t slot;
        error=w16_ldr_load(&h->loader,bytes,size,resolved,policy,&slot,&load_error);
        if(!error){error=initialize_module(h,i,slot);if(error && !h->dying)(void)w16_host_release_module(h,i,slot);}
        if(!error)h->state[i].library_uses[slot]++;
        *result=error?(error<32?error:11):h->loader.modules[slot].handle;
    }
    return 0;
}
/* fx-is5win16: the address of byte `at` of a huge object (Windows 3.1
 * SDK, "huge pointers": the selector advances by __AHINCR per 64 KiB). */
static uint32_t huge_at(uint32_t base,uint32_t at) {
    uint32_t offset=(base&65535u)+at;
    return ((uint32_t)((base>>16)+(offset>>16)*W16_HUGE_INCREMENT)<<16)|(offset&65535u);
}
static uint32_t huge_transfer(struct w16_host *h,unsigned i,unsigned ordinal,uint16_t handle,uint32_t target,
                              uint32_t source,uint32_t count,uint32_t *value) {
    uint32_t done=0,error=0;uint8_t chunk[1024];
    while(done<count) {
        uint32_t to=huge_at(target,done),n=count-done,room=65536u-(to&65535u);
        if(n>room)n=room;
        if(ordinal==348) {
            uint32_t from=huge_at(source,done);if(n>65536u-(from&65535u))n=65536u-(from&65535u);
            if(n>sizeof(chunk))n=sizeof(chunk);
            if((error=memory(h,(uint16_t)(from>>16),from&65535u,chunk,n,0)) ||
               (error=memory(h,(uint16_t)(to>>16),to&65535u,chunk,n,1)))return error;
            done+=n;continue;
        }
        if(!h->ops.dos)return 50;
        if(n>0x8000u)n=0x8000u;
        struct ciuki_w32_win16_args dos=h->state[i].frame;
        dos.eax=ordinal==349?0x3f00:0x4000;dos.ebx=handle;dos.ecx=n;dos.ds=(uint16_t)(to>>16);dos.edx=to&65535u;
        error=h->ops.dos(h->cookie,&h->tasks[i],&dos);
        if(error || (dos.eflags&1)){*value=done?done:UINT32_MAX;return 0;}
        uint32_t moved=dos.eax&65535u;done+=moved;
        if(moved<n)break;
    }
    *value=done;return 0;
}
#include "toolhelp16.inc"
static uint32_t kernel(struct w16_host *h,unsigned i,const struct w16_export *e) {
    struct w16_host_state *s=&h->state[i];struct w16_task *t=&h->tasks[i];struct ciuki_w32_win16_args *f=&s->frame;
    uint16_t word=0,words[9];uint32_t pointer=0,value=0,error=0;
    if((e->arg_bytes>=2 || e->ordinal==56) && (error=args(h,f,0,&word,2)))return error;
    if(e->ordinal==55 || e->ordinal==56 || e->ordinal==51) {
        if((error=args(h,f,e->ordinal==56 || e->ordinal==51?2:0,&pointer,4)))return error;
    }
    if(e->module[0]=='L') {
        static const uint8_t widths[][3]={{0},{2,2},{4,4,2},{2},{2,4,2},{2,4,2},{2},{0},{2,2},{0},{4,4}};
        uint32_t a[3]={0},offset=e->arg_bytes;
        for(unsigned n=0;n<3 && widths[e->ordinal][n];n++) {
            offset-=widths[e->ordinal][n];if((error=args(h,f,offset,&a[n],widths[e->ordinal][n])))return error;
        }
        value=w16_host_lz(h,i,e->ordinal,a);
    } else if(e->module[0]=='U') {
        if(e->ordinal==332)w16_host_yield(h,0);
        else {h->binding.queue_capacity[i]=8;value=1;}
    } else switch(e->ordinal) {
    case 4: {
        uint16_t end=word,start=0,sel=0;
        if((error=args(h,f,2,&start,2)) || (error=args(h,f,4,&sel,2)))return error;
        if(!sel)sel=f->ds;
        uint32_t base,bytes;if((error=w16_sel_get_base(&h->selectors,sel,&base)) ||
            (error=w16_sel_get_limit(&h->selectors,sel,&bytes)))return error;
        uint8_t *segment=h->memory->pointer(h->memory_cookie,base,bytes+1);
        if(!segment)return 487;
        struct w16_local_heap *heap=local_for(h,i,sel);if(!heap)heap=block_heap(h,sel,1);if(!heap)return 8;
        error=w16_local_init(heap,segment,bytes+1,sel,start,end);value=!error;
        /* fx-inst-win16: the reinitialized heap keeps its growth (LOCAL_GrowHeap). */
        if(!error && heap==&s->local){s->grow=(struct w16_local_grow){h,heap};heap->grow=local_grow;heap->grow_cookie=&s->grow;}
        else if(!error)for(unsigned j=0;j<W16_MODULES_MAX;j++)if(h->library_local[j]==heap) {
            h->library_grow[j]=(struct w16_local_grow){h,heap};heap->grow=local_grow;heap->grow_cookie=&h->library_grow[j];
        }
        if(!error)for(unsigned j=0;j<16;j++)if(h->block_local[j].heap==heap) {
            h->block_local[j].grow=(struct w16_local_grow){h,heap};heap->grow=local_grow;heap->grow_cookie=&h->block_local[j].grow;
        }
        break;
    }
    case 29:case 117:w16_host_yield(h,0);break;
    /* fx-is5win16 (Wine 10.0 dlls/krnl386.exe16). KERNEL.1 FatalExit is a
     * stub in Wine; Windows 3.1 SDK: debugging aid that ends the
     * application. As KERNEL32 FatalExit (Wine kernel32: ExitProcess), the
     * task ends with the given code. KERNEL.137 FatalAppExit (task.c
     * FatalAppExit16): a system-modal MessageBoxA(0,text,NULL,MB_OK) unless
     * the task set SEM_NOGPFAULTERRORBOX, then the task ends (ExitThread
     * 0xff). w16_host_event finishes the task once `exiting` is set. */
    case 1: {   /* fx-win16beta round 2: NFY_RIP to the NF_RIP callbacks first (KB Q107173: Windows 3.1 sends it for a
        FatalExit), NFYRIP {dwSize 14, wIP, wCS, wSS, wBP, wExitCode}: the caller's return address and frame */
        uint16_t ret[2];
        if(h->notify_count && !memory(h,f->ss,stack_offset(h,f),ret,4,0)) {
            uint8_t record[14];w16_put32(record,14);w16_put16(record+4,ret[0]);w16_put16(record+6,ret[1]);
            w16_put16(record+8,f->ss);w16_put16(record+10,(uint16_t)f->ebp);w16_put16(record+12,word);
            th_notify_record(h,i,TH_NFY_RIP,record,14,0,0);
            if(h->dying)return 6;
        }
        s->exit_code=word;s->exiting=1;break;
    }
    /* fx-win16beta round 2: OutputDebugString (Wine 10.0 OutputDebugString16: KERNEL32 OutputDebugStringA of the text)
     * gives NFY_OUTSTR first, dwData the caller's far pointer to the string (TOOLHELP.H). LogError/LogParamError
     * (Wine 10.0 error.c: they only print) give NFY_LOGERROR {dwSize 10, wErrCode, lpInfo} and NFY_LOGPARAMERROR
     * {dwSize 14, wErrCode, lpfnErrorAddr, lpBadParam}, the records of TOOLHELP.H; nothing else happens, as in the
     * retail Windows KERNEL, which shows no message for them. */
    case 115: {
        if((error=args(h,f,0,&pointer,4)))return error;
        if(pointer){(void)th_notify(h,i,TH_NFY_OUTSTR,pointer);if(h->dying)return 6;}
        char text[256]={0};
        if(pointer && (error=guest_string(h,pointer,text,sizeof(text))) && error!=87)return error;
        text[sizeof(text)-1]=0;error=0;
        uintptr_t output=h->ops.resolve(h->cookie,"kernel32.dll","OutputDebugStringA");
        if(output)((void (W32API *)(const char *))output)(text);
        break;
    }
    case 324: case 325: {
        uint32_t far[2]={0,0};uint16_t code=0;uint8_t record[14];unsigned bytes=e->ordinal==324?10u:14u;
        if((error=args(h,f,0,&far[0],4)))return error;
        if(e->ordinal==325 && (error=args(h,f,4,&far[1],4)))return error;
        if((error=args(h,f,e->ordinal==324?4:8,&code,2)))return error;
        w16_put32(record,bytes);w16_put16(record+4,code);
        if(e->ordinal==324)w16_put32(record+6,far[0]);else{w16_put32(record+6,far[1]);w16_put32(record+10,far[0]);}
        th_notify_record(h,i,e->ordinal==324?TH_NFY_LOGERROR:TH_NFY_LOGPARAMERROR,record,bytes,0,0);
        if(h->dying)return 6;
        break;
    }
    case 137: {
        if((error=args(h,f,0,&pointer,4)))return error;
        char text[256]={0};
        if(pointer && (error=guest_string(h,pointer,text,sizeof(text))) && error!=87)return error;
        text[sizeof(text)-1]=0;
        uintptr_t box=(s->error_mode&2u)?0:h->ops.resolve(h->cookie,"user32.dll","MessageBoxA");
        if(box) {
            uint32_t depth;w16_host_before_wait(h,&depth);
            ((int (W32API *)(void *,const char *,const char *,unsigned))box)(0,text,0,0x1000u);
            w16_host_after_wait(h,depth);if(h->dying)return 6;
        }
        error=0;s->exit_code=0xff;s->exiting=1;break;
    }
    /* KERNEL.23/24 LockSegment/UnlockSegment (global.c): -1 names the
     * current DS; an invalid handle gives 0 and leaves nothing locked;
     * otherwise the block's lock count changes and the handle returns. */
    case 23:case 24: {
        uint16_t segment=word==0xffffu?f->ds:word;
        if(!w16_global_block_of(&h->globals,segment) || w16_global_fix(&h->globals,segment,e->ordinal==23))break;
        value=segment;break;
    }
    /* KERNEL.107 SetErrorMode (task.c SetErrorMode16): kept per task and
     * passed to KERNEL32 SetErrorMode, whose previous mode is returned. */
    case 107: {
        uint16_t previous=s->error_mode;s->error_mode=word;
        uintptr_t mode=h->ops.resolve(h->cookie,"kernel32.dll","SetErrorMode");
        value=mode?(uint16_t)((uint32_t (W32API *)(uint32_t))mode)(word):previous;break;
    }
    /* KERNEL.131 GetDOSEnvironment (task.c): a far pointer to the task's
     * environment block (offset 0); w16_host_task ends it with the DOS
     * program-name tail (word 1, path) as Wine's copy does. */
    case 131:value=(uint32_t)s->env_block<<16;break;
    /* KERNEL.169 GetFreeSpace (global.c GetFreeSpace16): GlobalMemoryStatus
     * dwAvailVirtual, at most MAXLONG. */
    case 169: {
        uint32_t status[8]={sizeof(status)};uintptr_t address=h->ops.resolve(h->cookie,"kernel32.dll","GlobalMemoryStatus");
        if(address)((void (W32API *)(uint32_t *))address)(status);
        value=status[7]>0x7fffffffu?0x7fffffffu:status[7];break;
    }
    /* KERNEL.348 hmemcpy, 349 _hread, 350 _hwrite (file.c, global.c):
     * huge transfers. A huge pointer advances by __AHINCR selectors per
     * 64 KiB; _hread clamps the count to the buffer selector's limit
     * (WIN16_hread). File transfers use the task's DOS handles in chunks. */
    case 348:case 349:case 350: {
        uint32_t count,target,source=0;uint16_t handle=0;
        if((error=args(h,f,0,&count,4)) || (error=args(h,f,4,&target,4)))return error;
        if(e->ordinal==348) {if((error=args(h,f,8,&source,4)))return error;uint32_t swap=source;source=target;target=swap;}
        else if((error=args(h,f,8,&handle,2)))return error;
        if((int32_t)count<0){value=UINT32_MAX;break;}
        if(e->ordinal==349) {
            uint32_t limit;if(w16_sel_get_limit(&h->selectors,(uint16_t)(target>>16),&limit) || limit<(target&65535)){value=UINT32_MAX;break;}
            if(count>limit-(target&65535)+1)count=limit-(target&65535)+1;
        }
        error=huge_transfer(h,i,e->ordinal,handle,target,source,count,&value);break;
    }
    case 45:case 95:case 166: {
        uint32_t name,parameters=0;
        if((error=args(h,f,e->ordinal==45?4:e->ordinal==166?2:0,&name,4)))return error;
        if(e->ordinal==45 && (error=args(h,f,0,&parameters,4)))return error;
        error=load(h,i,name,parameters,e->ordinal!=95,0,e->ordinal==166?word:1,&value);
        /* fx-inst-win16: WinExec/LoadModule of a program lets it start before the caller goes on. Win32 WinExec
         * (Microsoft Learn, WinExec: "returns when the started process calls the GetMessage function or a
         * time-out limit is reached") keeps the Windows 3.x behaviour the 16-bit installers rely on: an
         * InstallShield 3 engine starts its decompression server (`_INz0433._MP 0 /S`) and enumerates the
         * windows at once for the server's, so the server must have created its window by then. The caller
         * yields once here; the started task runs to its first message call (the production host's tasks are
         * threads, where the yield is only a scheduling hint). */
        if(!error && e->ordinal!=95 && value>=32)w16_host_yield(h,0);
        break;
    }
    /* FreeModule16 (Wine 10.0 ne_module.c): FreeLibrary's release of the module an instance or module handle names
     * (GetExePtr); TRUE when it was a module. Review r1 F6: the last use of a module a live task of the group runs
     * (FreeModule(hInstance) by the program itself) is not released: the module's code and data stay until the task
     * ends, which releases them, and the call answers FALSE. Windows 3.1 and Wine free the running module, and the
     * task then faults in freed code. */
    case 46:
        for(unsigned slot=0;slot<W16_MODULES_MAX;slot++) {
            struct w16_module *m=&h->loader.modules[slot];int match=m->state && word && m->handle==word;
            for(unsigned k=0;m->state && word && !match && k<W16_TASKS_MAX;k++)match=m->instance[k]==word;
            if(!match)continue;
            if(module_running(h,slot))break;
            error=w16_host_release_module(h,i,slot);
            if(!error && s->library_uses[slot])s->library_uses[slot]--;
            value=!error;error=0;break;
        }
        break;
    case 323:case 328:value=0;break;
    case 96:   /* FreeLibrary: as FreeModule above, never the last use of a module a live task runs (review r1 F6) */
        for(unsigned slot=0;slot<W16_MODULES_MAX;slot++)if(h->loader.modules[slot].state && h->loader.modules[slot].handle==word) {
            if(module_running(h,slot))break;
            error=w16_host_release_module(h,i,slot);
            if(!error && s->library_uses[slot])s->library_uses[slot]--;
            break;
        }
        break;
    case 47: {
        if((error=args(h,f,0,&pointer,4)))return error;
        if(!(pointer>>16)){value=pointer?pointer:t->module;break;}
        char name[W16_MODULE_PATH];if((error=guest_string(h,pointer,name,sizeof(name))))return error;
        int b=builtin_name(h,name);uint32_t slot;
        /* fx-pointprint c32: DIBENG is resident in Windows 9x from boot (SUBASE.INF: system.ini [boot] dibeng.drv=dibeng.dll;
         * UNIDRV.DLL asks GetModuleHandle before LoadLibrary). The first question makes it resident here: the user's own
         * DIBENG.DLL from the system directory when they installed one (load_command), else the builtin engine. */
        if(b>=0 && same_text(h->builtins[b].name,"DIBENG")) {
            char known[16];w16_copy(known,"DIBENG.DLL",11);
            if(!w16_ldr_find_loaded(&h->loader,"DIBENG",&slot))value=h->loader.modules[slot].handle;
            else if((error=load_command(h,i,known,0,0,0,1,&value)))return error;
            else if(value<32)value=0;
        }
        else if(b>=0)value=0xff00u+(unsigned)b;
        else if(!w16_ldr_find_loaded(&h->loader,name,&slot))value=h->loader.modules[slot].handle;
        break;
    }
    case 50: {
        uint16_t module;
        if((error=args(h,f,0,&pointer,4)) || (error=args(h,f,4,&module,2)))return error;
        char name[256]={0};unsigned ordinal=pointer>>16?0:(uint16_t)pointer;
        if(pointer>>16 && (error=guest_string(h,pointer,name,sizeof(name))))return error;
        if(module>=0xff00u && module-0xff00u<h->builtin_count) {
            const struct w16_builtin *b=&h->builtins[module-0xff00u];
            unsigned length=0;while(name[length])length++;
            const struct w16_export *entry=w16_exports_find(b->exports,b->count,(uint16_t)ordinal,name,length);
            if(entry)error=w16_stubs_bind(&h->stubs,(uint16_t)(module-0xff00u),entry,&value);
            if(h->ops.demand)h->ops.demand(h->cookie,b->name,ordinal,name,entry && !error);
        } else for(unsigned slot=0;slot<W16_MODULES_MAX;slot++)if(h->loader.modules[slot].state &&
            (h->loader.modules[slot].handle==module || h->loader.modules[slot].instance[0]==module)) {
            error=name[0]?w16_ldr_proc(&h->loader,slot,name,&value):w16_ldr_entry(&h->loader,slot,(uint16_t)ordinal,&value);
            if(h->ops.demand)h->ops.demand(h->cookie,h->loader.modules[slot].name,ordinal,name,!error);
            if(error==127){error=0;value=0;}break;
        }
        break;
    }
    case 74:case 360: {
        uint32_t name,of;if((error=args(h,f,6,&name,4)) || (error=args(h,f,2,&of,4)))return error;
        value=(uint32_t)w16_host_openfile(h,i,name,of,word);break;
    }
    case 81:case 82:case 83:case 84:case 85:case 86:case 199: {
        if(!h->ops.dos)return 50;
        struct ciuki_w32_win16_args dos=*f;
        if(e->ordinal==81){dos.eax=0x3e00;dos.ebx=word;}
        else if(e->ordinal==199){dos.eax=0x6700;dos.ebx=word;}
        else if(e->ordinal==83 || e->ordinal==85) {
            if((error=args(h,f,2,&pointer,4)))return error;
            dos.ds=(uint16_t)(pointer>>16);dos.edx=(uint16_t)pointer;
            dos.eax=e->ordinal==83?0x3c00:0x3d00|(word&255);dos.ecx=word;
        } else {
            uint16_t handle;if((error=args(h,f,6,&handle,2)) || (error=args(h,f,2,&pointer,4)))return error;
            dos.ebx=handle;
            if(e->ordinal==84){dos.eax=0x4200|(word&255);dos.ecx=pointer>>16;dos.edx=pointer&65535;}
            else {dos.eax=e->ordinal==82?0x3f00:0x4000;dos.ds=(uint16_t)(pointer>>16);dos.edx=(uint16_t)pointer;dos.ecx=word;}
        }
        error=h->ops.dos(h->cookie,t,&dos);
        value=error || (dos.eflags&1)?UINT32_MAX:e->ordinal==84?(dos.edx&65535)<<16|(dos.eax&65535):
            e->ordinal==81?0:e->ordinal==199?word:dos.eax&65535;
        error=0;break;
    }
    case 150:w16_host_yield(h,word);break;
    case 30: {
        for(;;) {
            uint32_t count=__atomic_load_n(&s->events,__ATOMIC_ACQUIRE);
            if(count && __atomic_compare_exchange_n(&s->events,&count,count-1,0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED))break;
            uint32_t depth;w16_host_before_wait(h,&depth);
            if(!count)h->ops.wait(h->cookie,&s->events,0);
            w16_host_after_wait(h,depth);if(h->dying)return 6;
        }break;
    }
    case 31: {
        for(unsigned j=0;j<W16_TASKS_MAX;j++) {
            if((h->tasks[j].flags&W16_TASK_LIVE) && (h->tasks[j].handle==word || (!word && j==i))) {
                __atomic_add_fetch(&h->state[j].events,1,__ATOMIC_RELEASE);
                h->ops.wake(h->cookie,&h->state[j].events);break;
            }
        }
        break;
    }
    case 33:value=h->locked;__atomic_store_n(&h->locked,word?t->handle:0,__ATOMIC_RELEASE);
        __atomic_add_fetch(&h->epoch,1,__ATOMIC_RELEASE);h->ops.wake(h->cookie,&h->epoch);break;
    case 122:value=h->locked;break;
    case 51:error=w16_thunk_make(&s->thunks,pointer,f->ds,false,&value);break;
    /* FreeProcInstance16 is void and ignores an address that is not a live
     * thunk (Wine 10.0 krnl386.exe16/task.c TASK_FreeThunk: a pointer that is
     * in no thunk segment, or a thunk already freed, changes nothing);
     * InstallShield 3's _INST16 frees the same procedure instance twice. */
    case 52:if((error=args(h,f,0,&pointer,4)))return error;(void)w16_thunk_free(&s->thunks,pointer);break;
    case 55: {
        struct ciuki_w32_win16_args after=*f;if((error=return16(h,&after,4)))return error;
        words[0]=(uint16_t)after.eip;words[1]=after.cs;words[2]=(uint16_t)after.esp;words[3]=(uint16_t)after.ebp;
        words[4]=(uint16_t)after.esi;words[5]=(uint16_t)after.edi;words[6]=after.ds;words[7]=0;words[8]=after.ss;
        if((error=memory(h,(uint16_t)(pointer>>16),(uint16_t)pointer,words,sizeof(words),1)))return error;
        break;
    }
    case 56:
        if((error=memory(h,(uint16_t)(pointer>>16),(uint16_t)pointer,words,sizeof(words),0)))return error;
        if(!w16_frame_code_ok(words[1],words[0],lookup,&h->selectors) ||
           !w16_frame_stack_ok(words[8],words[2],lookup,&h->selectors) ||
           !w16_frame_data_ok(words[6],lookup,&h->selectors) ||
           !w16_frame_data_ok(f->es,lookup,&h->selectors))
            return fail(h,i,"win16-throw-invalid-frame",487);
        f->eip=words[0];f->cs=words[1];f->esp=words[2];f->ebp=words[3];f->esi=words[4];f->edi=words[5];f->ds=words[6];f->ss=words[8];
        f->eax=word;s->escaped=(uint8_t)escapes_current(h,i);view(t,f);return 0;
    /* fx-inst-win16, Wine 10.0 global.c FarSetOwner16/FarGetOwner16: the
     * block's owner field; an invalid handle changes nothing / gives 0. */
    case 403: {
        uint16_t handle;if((error=args(h,f,2,&handle,2)))return error;
        struct w16_global_block *block=w16_global_block_of(&h->globals,handle);
        if(block) {
            block->owner=word;
            unsigned index=W16_SEL_INDEX(block->selector),run=h->selectors.entries[index].run;
            for(unsigned n=0;n<(run?run:1u) && index+n<h->selectors.capacity;n++)h->selectors.entries[index+n].owner=word;
        }
        break;
    }
    case 404: {struct w16_global_block *block=w16_global_block_of(&h->globals,word);value=block?block->owner:0;break;}
    /* ne_module.c EntryAddrProc16: NE_GetEntryPointEx of the module, on its
     * database while its self-loader runs. */
    case 667: {
        uint16_t module;if((error=args(h,f,2,&module,2)))return error;
        /* A builtin module (KERNEL, USER, ...: Wine's are NE modules too)
         * gives its export's stub, as GetProcAddress by ordinal does. */
        if(module>=W16_BUILTIN_HANDLE && module-W16_BUILTIN_HANDLE<h->builtin_count) {
            const struct w16_builtin *b=&h->builtins[module-W16_BUILTIN_HANDLE];
            const struct w16_export *entry=w16_exports_find(b->exports,b->count,word,"",0);
            /* An ordinal no builtin exports gets the "Call to Undefined
             * Dynalink" stub the loader binds for imports (fx-bc-w16c), so
             * a call names the import instead of jumping to 0000:0000. */
            if(entry?w16_stubs_bind(&h->stubs,(uint16_t)(module-W16_BUILTIN_HANDLE),entry,&value):
               w16_stubs_bind_undefined(&h->stubs,(uint16_t)(0x8000u|(module-W16_BUILTIN_HANDLE)),word,&value))value=0;
            if(h->ops.demand)h->ops.demand(h->cookie,b->name,word,"",entry && value);
        }
        for(unsigned slot=0;slot<W16_MODULES_MAX;slot++)if(h->loader.modules[slot].state && h->loader.modules[slot].handle==module) {
            if(w16_ldr_db_entry(&h->loader,slot,word,&value))value=0;
            break;
        }
        f->ecx=(f->ecx&0xffff0000u)|module; /* Wine: CURRENT_STACK16->ecx = hModule */
        break;
    }
    /* ne_segment.c MyAlloc16: GlobalAlloc16(NE_Ne2MemFlags(wFlags),
     * wSize << wElem) when wSize or MOVEABLE, a code selector unless the
     * flags say DATA or DATA|ALLOCATED|LOADED; DX:AX = SEL:handle, or
     * handle:0 for a zero size. The block belongs to the module whose
     * self-loader runs (its owner after FarSetOwner in Wine). */
    case 668: {
        uint16_t size,flags;
        if((error=args(h,f,2,&size,2)) || (error=args(h,f,4,&flags,2)))return error;
        uint32_t bytes=word<16u?(uint32_t)size<<word:0;uint16_t handle=0;
        if(size || (flags&0x0010u)) {
            uint16_t memory=W16_GMEM_ZEROINIT;
            if(flags&0x1000u)memory|=W16_GMEM_DISCARDABLE;
            if((flags&0x0010u) || !(flags&(0x0001u|0x0004u|0x0002u)))memory|=W16_GMEM_MOVEABLE;
            int code=(flags&7u)!=1u && (flags&7u)!=7u;
            uint16_t owner=s->selfloading?h->loader.modules[s->selfloading-1u].handle:t->handle;
            if(code && bytes>65536u)bytes=0; /* a code segment is at most 64 KiB */
            if(bytes>W16_GLOBAL_MAX_BYTES || w16_global_alloc_ex(&h->globals,memory,bytes,owner,code?W16_GBLOCK_CODE:0,&handle))handle=0;
        }
        struct w16_global_block *block=handle?w16_global_block_of(&h->globals,handle):0;
        value=!block?0:bytes?((uint32_t)block->selector<<16)|handle:(uint32_t)handle<<16;
        break;
    }
    /* ne_segment.c PatchCodeHandle16: the module owning the selector fixes
     * up the exported prologs of the segment the database names with it;
     * DX:AX = SEL:handle. */
    case 110: {
        struct w16_global_block *block=w16_global_block_of(&h->globals,word);
        uint16_t selector=block?block->selector:word;
        value=((uint32_t)selector<<16)|word;
        if(!block)break;
        for(unsigned slot=0;slot<W16_MODULES_MAX;slot++) {
            struct w16_module *m=&h->loader.modules[slot];
            if(!m->state || m->handle!=block->owner)continue;
            for(uint16_t segno=1;segno<=m->image->segment_count;segno++) {
                uint16_t handle=0;
                if(w16_ldr_db_segment(&h->loader,slot,segno,&handle,0,0) || !handle)continue;
                struct w16_global_block *seg=w16_global_block_of(&h->globals,handle);
                if(!seg || seg->selector!=selector || (m->image->segments[segno-1].flags&NE_SEG_DATA))continue;
                if(m->state==W16_MOD_SELFLOAD && w16_ldr_selfload_adopt(&h->loader,slot,segno,handle,t->handle))break;
                w16_ldr_patch_prologs(&h->loader,slot,segno);break;
            }
            break;
        }
        break;
    }
    /* KERNEL.320 IsTask (Wine 10.0 krnl386.exe16/task.c IsTask16: true for a task database): a live task handle. */
    case 320: {
        for(unsigned j=0;j<W16_TASKS_MAX;j++)
            if((h->tasks[j].flags&W16_TASK_LIVE) && !h->state[j].exiting && h->tasks[j].handle==word){value=1;break;}
        break;
    }
    /* KERNEL.334-337, 346, 347 IsBad*Ptr (Wine 10.0 krnl386.exe16/selector.c, which probes MapSL(ptr) with the
     * Win32 IsBadReadPtr/IsBadWritePtr/IsBadCodePtr/IsBadStringPtrA): TRUE when the range is not accessible through
     * its selector (limit, rights) or its page. A zero length is accessible. The huge forms advance the selector by
     * __AHINCR per 64 KiB tile. IsBadCodePtr probes one byte; IsBadStringPtr stops at the NUL or the length. */
    case 334:case 335:case 336:case 337:case 346:case 347: {
        uint32_t ptr=0,length=0,probe;int write=e->ordinal==335 || e->ordinal==347;
        if(e->ordinal==336){if((error=args(h,f,0,&ptr,4)))return error;length=1;}
        else if(e->ordinal==346 || e->ordinal==347){
            if((error=args(h,f,0,&length,4)) || (error=args(h,f,4,&ptr,4)))return error;
        } else if((error=args(h,f,2,&ptr,4)))return error;
        if(e->ordinal==334 || e->ordinal==335 || e->ordinal==337)length=word;
        uint16_t selector=(uint16_t)(ptr>>16);uint32_t offset=ptr&0xffffu,tile;value=0;
        if(e->ordinal==337) {
            for(uint32_t at=0;at<length;at++) {
                uint8_t c;if(offset+at>0xffffu || memory(h,selector,offset+at,&c,1,0)){value=1;break;}
                if(!c)break;
            }
            break;
        }
        for(tile=0;length && !value;) {
            probe=(e->ordinal==346 || e->ordinal==347) && length>0x10000u-offset?0x10000u-offset:length;
            uint32_t linear;
            if(w16_linear32(&h->selectors,(struct w16_address32){offset,(uint16_t)(selector+tile*W16_HUGE_INCREMENT),0},probe,write,&linear) ||
               !h->ops.probe(h->cookie,linear,probe,write))value=1;
            length-=probe;offset=0;tile++;
            if(e->ordinal!=346 && e->ordinal!=347)break;
        }
        break;
    }
    /* fx-pointprint c31: KERNEL.354 GetAppCompatFlags (Wine 10.0 krnl386.exe16/task.c GetAppCompatFlags16: the task's
     * compatibility flags, read from WIN.INI [Compatibility] when the task is made; 0 = the calling task; 0 for no task)
     * and KERNEL.167 GetExpWinVer (Wine 10.0 krnl386.exe16/ne_module.c GetExpWinVer16: the NE header's expected Windows
     * version of the module, 0 for no module). */
    case 354: {
        for(unsigned j=0;j<W16_TASKS_MAX;j++)
            if((h->tasks[j].flags&W16_TASK_LIVE) && (word?h->tasks[j].handle==word:j==i)){value=h->tasks[j].compat;break;}
        break;
    }
    case 167: {
        for(unsigned slot=0;slot<W16_MODULES_MAX;slot++) {
            const struct w16_module *m=&h->loader.modules[slot];
            int match=m->state && m->image && word && m->handle==word;                 /* GetExePtr: an instance names its module */
            for(unsigned k=0;m->state && m->image && word && !match && k<W16_TASKS_MAX;k++)match=m->instance[k]==word;
            if(match){value=m->image->expected_version;break;}
        }
        break;
    }
    case 152: {unsigned n=0;for(unsigned j=0;j<W16_TASKS_MAX;j++)if((h->tasks[j].flags&W16_TASK_LIVE) && !h->state[j].exiting)n++;value=n;break;}
    /* resource.c AccessResource16: a DOS handle of the module file opened
     * read-only and positioned at the resource; -1 on failure. */
    case 64: {
        uint16_t instance;if((error=args(h,f,2,&instance,2)))return error;
        value=0xffffu;
        for(unsigned slot=0;slot<W16_MODULES_MAX;slot++) {
            struct w16_module *m=&h->loader.modules[slot];int match=m->state && m->handle==instance;
            for(unsigned k=0;m->state && !match && k<W16_TASKS_MAX;k++)match=m->instance[k] && m->instance[k]==instance;
            if(!instance && m->state && slot==s->slot)match=1;
            if(!match)continue;
            uint32_t offset,bytes;
            if(w16_res_locate(&h->loader,slot,word,&offset,&bytes))break;
            int32_t fd=w16_host_open_module(h,i,slot);
            if(fd<0)break;
            struct ciuki_w32_win16_args r={.eax=0x4200,.ebx=(uint32_t)fd,.ecx=offset>>16,.edx=offset&65535u};
            if(h->ops.dos(h->cookie,t,&r) || (r.eflags&1)){r=(struct ciuki_w32_win16_args){.eax=0x3e00,.ebx=(uint32_t)fd};h->ops.dos(h->cookie,t,&r);break;}
            value=(uint16_t)fd;break;
        }
        break;
    }
    case 91:
        if((error=return16(h,f,0)))return error;
        error=initialize(h,i);view(t,f);return error;
    default:return 50;
    }
    if(error)return error;
    if((error=return16(h,f,e->ordinal==55?4:e->arg_bytes)))return error;
    if(e->returns!=W16_RET_VOID)f->eax=(f->eax&0xffff0000u)|(value&0xffffu);
    if(e->returns==W16_RET_LONG)f->edx=(f->edx&0xffff0000u)|(value>>16);
    view(t,f);return 0;
}
#include "win87em.inc"
/* fx-inst-win16: one x87 primitive of win87em.asm, called as a nested far
 * call on the task's stack (CX in, AX out), so it acts on the task's own
 * coprocessor state as Wine's inline FNINIT/FLDCW/FCLEX/FSTSW do. */
static uint32_t fpu_step(struct w16_host *h,unsigned i,uint16_t offset,uint16_t cx,uint16_t *ax) {
    struct w16_host_state *s=&h->state[i];struct w16_task *t=&h->tasks[i];uint32_t error,bytes;
    if(!h->fpu_code) {
        if((error=w16_global_alloc_code(&h->globals,0,sizeof(w87_code),0,&h->fpu_code)))return error;
        w16_copy(w16_global_pointer(&h->globals,h->fpu_code,&bytes),w87_code,sizeof(w87_code));
    }
    struct ciuki_w32_win16_args saved=s->frame;
    uint16_t pins[6];if((error=pin_frame(h,&saved,pins)))return error;
    unsigned depth=t->depth++;
    if(depth==W16_CALLBACK_DEPTH){t->depth--;unpin_frame(h,pins);return 8;}
    s->escaped=0;s->boundary[depth].ss=s->frame.ss;s->boundary[depth].sp=stack_offset(h,&s->frame);s->boundary[depth].slack=0;
    error=push(h,&s->frame,h->stubs.selector,2);
    if(!error)error=push(h,&s->frame,0,2);
    if(!error) {
        s->frame.cs=W16_GLOBAL_SELECTOR_OF(h->fpu_code);s->frame.eip=offset;s->frame.ecx=(s->frame.ecx&0xffff0000u)|cx;
        error=drive(h,i,1);
    }
    if(!error && ax)*ax=(uint16_t)s->frame.eax;
    t->depth--;s->frame=saved;s->escaped=0;view(t,&s->frame);unpin_frame(h,pins);
    return error;
}
/* WIN87EM.1 _fpMath (Wine 10.0 dlls/win87em.dll16/win87em.c): BX selects
 * the operation; the emulator variables are Wine's statics (one per host:
 * the Win16 group shares WIN87EM's data segment). 3-5 are Wine stubs. */
static uint32_t win87em(struct w16_host *h,unsigned i,const struct w16_export *e) {
    struct ciuki_w32_win16_args *f=&h->state[i].frame;uint32_t error=0;
    if(e->ordinal!=1){if((error=return16(h,f,e->arg_bytes)))return error;view(&h->tasks[i],f);return 0;}
    uint16_t ax=(uint16_t)f->eax,dx=(uint16_t)f->edx,status=0;int set_dx=0;
    switch((uint16_t)f->ebx) {
    case 0:case 1:case 2: /* install / init / deinstall: WIN87_Init (+ RefCount) */
        if((uint16_t)f->ebx==0)h->fpu_ref++;
        if(!(error=fpu_step(h,i,W87_INIT,0,0))) {
            ax=0x1332;h->fpu_cw1=ax;ax&=(uint16_t)~0x00c3u;               /* WIN87_SetCtrlWord */
            error=fpu_step(h,i,W87_SETCW,ax,0);h->fpu_cw2=ax;
        }
        if(!error){ax=0;error=fpu_step(h,i,W87_CLEAR,0,0);h->fpu_sw2=0;}  /* WIN87_ClearCtrlWord */
        if((uint16_t)f->ebx==2 && h->fpu_ref)h->fpu_ref--;
        break;
    case 3:break;
    case 4:h->fpu_cw1=ax;ax&=(uint16_t)~0x00c3u;error=fpu_step(h,i,W87_SETCW,ax,0);h->fpu_cw2=ax;break;
    case 5:ax=h->fpu_cw1;break;
    case 6:error=fpu_step(h,i,W87_ROUND,0,0);break;
    case 7:ax=0;dx=0;set_dx=1;break;                 /* Wine leaves FISTP out: 0 */
    case 8:
        ax=0;if(!(error=fpu_step(h,i,W87_STATUS,0,&status)))ax|=status&0x3fu;
        ax=(uint16_t)((ax|h->fpu_sw2)&~0xe000u);h->fpu_sw2=ax;break;
    case 9:ax=0;error=fpu_step(h,i,W87_CLEAR,0,0);h->fpu_sw2=0;break;
    case 10:ax=0;break;
    case 11:dx=0;ax=1;set_dx=1;break;
    case 12:h->fpu_int02=ax;break;
    default:ax=0xffffu;dx=0xffffu;set_dx=1;break;
    }
    if(error)return error;
    f=&h->state[i].frame;
    if((error=return16(h,f,0)))return error;
    f->eax=(f->eax&0xffff0000u)|ax;
    if(set_dx)f->edx=(f->edx&0xffff0000u)|dx;
    view(&h->tasks[i],f);return 0;
}
static uint32_t pair(uint32_t high,uint32_t lo){return ((high&65535u)<<16)|(lo&65535u);}
/* fx-bc-w16c: DPMI 0.9 lets a client build a descriptor in steps (0000h
 * allocates base 0/limit 0, then 0007h/0008h/0009h set base, limit and
 * rights in any order; Watcom's Win386 supervisor presets a selector cache
 * with rights and a 64 KiB limit before giving each entry a base). An
 * intermediate descriptor may lie outside this process's window, which the
 * kernel's SET rule refuses. Windows 9x accepts it; here the parameters are
 * kept and the LDT entry stays not present (a load is a named #NP fault)
 * until the descriptor is valid. Heap-owned selectors keep the strict
 * path: their descriptors belong to the global heap. */
static uint32_t dpmi_descriptor(struct w16_host *h,uint16_t sel,unsigned function,uint32_t value,uint16_t rights) {
    uint32_t index=sel>>3,low,high,error;
    if(!(sel&4) || index>=W16_LDT_CAPACITY)return 6;
    const struct w16_selector *entry=w16_sel_entry(&h->selectors,sel);
    if(!entry || entry->kind==W16_SEL_ALIAS || entry->alias_of || w16_global_block_of(&h->globals,sel))return 87;
    if(h->deferred[index].used){low=h->deferred[index].low;high=h->deferred[index].high;}
    else if((error=w16_sel_descriptor(&h->selectors,sel,&low,&high)))return error;
    if(function==7) {
        low=(low&0xffffu)|(value<<16);high=(high&0x00ffff00u)|(value&0xff000000u)|((value>>16)&0xffu);
    } else if(function==8) {
        uint32_t raw=value,g=0;
        if(value>0xfffffu){if((value&0xfffu)!=0xfffu)return 87;raw=value>>12;g=1;}
        low=(low&0xffff0000u)|(raw&0xffffu);high=(high&~0x008f0000u)|(raw&0xf0000u)|(g<<23);
    } else {
        /* 0009h: type/S/DPL/P from CL, AVL/D-B/G from CH bits 4-7; DPL 3 forced by the caller's rights check. */
        if(!(rights&0x10u) || ((rights>>5)&3u)!=3u || (rights&0x2000u))return 87;
        high=(high&~0x00f0ff00u)|((uint32_t)(rights&0xffu)<<8)|((uint32_t)(rights>>12)<<20);
    }
    /* Apply the Win386 no-wraparound rule when ANY final setter supplies
     * the missing base/rights, independent of descriptor construction order. */
    uint32_t base=w16_desc_base(low,high),limit=w16_desc_limit_bytes(low,high);
    if((high&0x800000u) && base>=CIUKI_W32_LOW && base<CIUKI_W32_APP_LIMIT && limit>CIUKI_W32_APP_LIMIT-base-1u) {
        uint32_t raw=(((CIUKI_W32_APP_LIMIT-base)&~0xfffu)-1u)>>12;
        low=(low&0xffff0000u)|(raw&0xffffu);high=(high&~0xf0000u)|(raw&0xf0000u);
    }
    error=w16_sel_descriptor_set(&h->selectors,sel,low,high);
    if(!error){h->deferred[index].used=0;return 0;}
    if(error!=87 || !w16_desc_present(high))return error;
    /* Keep the client's view; the entry itself is a not-present placeholder. */
    if((error=w16_sel_descriptor_set(&h->selectors,sel,low,high&~0x8000u)))return error;
    h->deferred[index].low=low;h->deferred[index].high=high;h->deferred[index].used=1;
    return 0;
}
/* P3: DPMI 0.9 over this host's LDT and reservations. A 32-bit helper is
 * still part of the same client; it does not create a second DPMI VM. */

/* fx-inst-win16: a Windows 3.x task owns the protected-mode vectors of INT 00h, 02h, 04h, 06h, 07h, 3Eh and 75h:
 * its TDB keeps them (offsets 26h-4Ah) and the kernel switches them with the task, so one task's handler
 * (which its C run time restores at exit) is never what another finds with INT 21h/35h. Every other vector is
 * global. A shared table made the second task restore the first one's stale selector at exit ("Protected mode
 * interrupt problem", wine-devel 2003-10, https://www.winehq.org/pipermail/wine-devel/2003-October/021164.html;
 * Matt Pietrek, Windows Internals, the TDB). A new task starts with none set (the default handlers). */
static uint32_t *vector_slot(struct w16_host *h,unsigned i,unsigned vector) {
    static const uint8_t owned[7]={0x00,0x02,0x04,0x06,0x07,0x3e,0x75};
    for(unsigned n=0;n<7;n++)if(owned[n]==vector && i<W16_TASKS_MAX)return &h->state[i].task_vectors[n];
    return &h->protected_vectors[vector&255];
}
static void dpmi(struct w16_host *h,unsigned i) {
    struct ciuki_w32_win16_args *f=&h->state[i].frame;struct w16_task *t=&h->tasks[i];
    uint16_t function=(uint16_t)f->eax,sel=0,rights=0;uint32_t error=0,value=0;
    uint16_t client=(uint16_t)f->ebx;unsigned index=client>>3;
    int deferred=(client&4) && index<h->selectors.capacity && w16_sel_entry(&h->selectors,client) && h->deferred[index].used;
    const struct w16_selector *entry=w16_sel_entry(&h->selectors,client);
    int standalone=entry && entry->kind!=W16_SEL_ALIAS && !entry->alias_of && !w16_global_block_of(&h->globals,client);
    f->eflags&=~1u;
    switch(function) {
    case 0:
        error=w16_sel_alloc_array(&h->selectors,(uint16_t)f->ecx,t->handle,&sel);low(&f->eax,sel);
        for(unsigned n=0;!error && n<(uint16_t)f->ecx;n++)h->deferred[((sel>>3)+n)%W16_LDT_CAPACITY].used=0;break;
    case 1:
        error=w16_sel_free(&h->selectors,(uint16_t)f->ebx);
        if(!error) {
            /* A data segment register holding the freed selector becomes null
             * (DPMI 1.0 note to 0001h; Wine 10.0 int31.c does the same for
             * Windows clients), so the next RUN entry stays loadable. */
            uint16_t freed=(uint16_t)f->ebx&~3u;
            if((f->ds&~3u)==freed)f->ds=0;
            if((f->es&~3u)==freed)f->es=0;
            if((f->fs&~3u)==freed)f->fs=0;
            if((f->gs&~3u)==freed)f->gs=0;
            h->deferred[((uint16_t)f->ebx>>3)%W16_LDT_CAPACITY].used=0;
        }
        break;
    case 2:
        switch((uint16_t)f->ebx) {
        case 0:sel=h->bios_ivt;break;case 0x40:sel=h->bios_bda;break;case 0xf000:sel=h->bios_rom;break;
        case 0xa000:case 0xb000:case 0xb800:case 0xc000:case 0xd000:case 0xe000:sel=h->bios_zero;break;
        default:error=87;break;
        }
        low(&f->eax,sel);break;
    case 3:low(&f->eax,8);break;
    case 4:case 5:break;
    case 6:
        if(deferred) {
            uint32_t lo=h->deferred[index].low,hi=h->deferred[index].high;
            value=w16_desc_base(lo,hi);
        } else error=w16_sel_get_base(&h->selectors,(uint16_t)f->ebx,&value);low(&f->ecx,(uint16_t)(value>>16));low(&f->edx,(uint16_t)value);break;
    case 7:
        error=standalone?dpmi_descriptor(h,client,7,pair(f->ecx,f->edx),0):w16_sel_set_base(&h->selectors,client,pair(f->ecx,f->edx));break;
    case 8: {
        /* fx-bc-w16c: Windows 9x accepts a 4 GiB limit that wraps past the
         * base. This process's LDT is bounded to its application window, so
         * a larger page-granular request ends at the window instead: the
         * no-wraparound case Win386 already handles for NT and OS/2 hosts
         * (OW 1.9 windpmi.c, WrapAround/__DPMIAlloc). */
        uint32_t limit=pair(f->ecx,f->edx),base=0;
        if(limit>=0xfffffu && (limit&0xfffu)==0xfffu && !w16_sel_get_base(&h->selectors,(uint16_t)f->ebx,&base) &&
           base>=CIUKI_W32_LOW && base<CIUKI_W32_APP_LIMIT && limit>CIUKI_W32_APP_LIMIT-base-1u)
            limit=((CIUKI_W32_APP_LIMIT-base)&~0xfffu)-1u;
        error=standalone?dpmi_descriptor(h,client,8,limit,0):w16_sel_set_limit(&h->selectors,client,limit);break;
    }
    case 9:
        error=standalone?dpmi_descriptor(h,client,9,0,(uint16_t)f->ecx):w16_sel_access_rights(&h->selectors,client,1,(uint16_t)f->ecx,&rights);break;
    case 10:error=w16_sel_alias(&h->selectors,(uint16_t)f->ebx,false,&sel);low(&f->eax,sel);break;
    case 11: {
        uint32_t descriptor[2];error=w16_sel_descriptor(&h->selectors,(uint16_t)f->ebx,descriptor,descriptor+1);
        if(!error)error=memory(h,f->es,(uint16_t)f->edi,descriptor,8,1);break;
    }
    case 12: {
        uint32_t descriptor[2];
        const struct w16_selector *sel=w16_sel_entry(&h->selectors,(uint16_t)f->ebx);
        uint16_t root=(uint16_t)f->ebx;unsigned links=0;
        while(sel && sel->kind==W16_SEL_ALIAS && sel->alias_of && links++<W16_LDT_CAPACITY) {
            root=sel->alias_of;sel=w16_sel_entry(&h->selectors,root);
        }
        if(links>=W16_LDT_CAPACITY || w16_global_block_of(&h->globals,root)){error=5;break;}
        error=memory(h,f->es,(uint16_t)f->edi,descriptor,8,0);
        if(!error)error=w16_sel_descriptor_set(&h->selectors,(uint16_t)f->ebx,descriptor[0],descriptor[1]);
        if(!error)h->deferred[index].used=0;break;
    }
    case 13:error=w16_sel_specific(&h->selectors,(uint16_t)f->ebx,true);low(&f->eax,(uint16_t)f->ebx);break;
    case 0x100:
        error=w16_global_dos_alloc(&h->globals,(f->ebx&65535u)*16,t->handle,&value);
        low(&f->eax,(uint16_t)(value>>16));low(&f->edx,(uint16_t)value);break;
    case 0x101:error=w16_global_dos_free(&h->globals,(uint16_t)f->edx);break;
    case 0x102: {
        struct w16_global_block *block=w16_global_block_of(&h->globals,(uint16_t)f->edx);
        if(!block || !(block->kind&W16_GBLOCK_ARENA)){error=9;break;}
        error=w16_global_realloc(&h->globals,block->handle,(f->ebx&65535u)*16,0,&sel);break;
    }
    case 0x200:case 0x204:
        value=function==0x200?h->real_vectors[f->ebx&255]:*vector_slot(h,i,f->ebx&255);
        if(!value && function==0x204)value=w16_far(h->interrupt_stubs,(uint16_t)((f->ebx&255)*4));
        low(&f->ecx,(uint16_t)(value>>16));low(&f->edx,(uint16_t)value);break;
    case 0x201:case 0x205:
        value=pair(f->ecx,f->edx);
        if(function==0x205 && !w16_frame_code_ok((uint16_t)(value>>16),(uint16_t)value,lookup,&h->selectors))error=87;
        else {
            if(function==0x201)h->real_vectors[f->ebx&255]=value;else *vector_slot(h,i,f->ebx&255)=value;
            if(function==0x201 && h->bios_ivt) {uint32_t bytes;uint8_t *ivt=w16_global_pointer(&h->globals,h->bios_ivt,&bytes);
                for(unsigned b=0;b<4;b++)ivt[(f->ebx&255)*4+b]=(uint8_t)(value>>(8*b));}
        }
        break;
    case 0x303: {
        uint32_t linear;
        if(w16_linear32(&h->selectors,(struct w16_address32){(uint16_t)f->esi,f->ds,0},1,false,&linear) ||
           w16_linear32(&h->selectors,(struct w16_address32){(uint16_t)f->edi,f->es,0},50,true,&linear)) {error=87;break;}
        unsigned n;for(n=0;n<W16_RM_CALLBACKS_MAX;n++)if(!h->real_callbacks[n].used)break;
        if(n==W16_RM_CALLBACKS_MAX){error=8;break;}
        h->real_callbacks[n].used=1;h->real_callbacks[n].procedure=w16_far(f->ds,(uint16_t)f->esi);
        h->real_callbacks[n].registers=w16_far(f->es,(uint16_t)f->edi);
        low(&f->ecx,0xf000);low(&f->edx,(uint16_t)(0xe000+n*16));break;
    }
    case 0x304: {
        unsigned slot=((f->edx&65535)-0xe000)/16;
        if((uint16_t)f->ecx!=0xf000 || (f->edx&15) || slot>=W16_RM_CALLBACKS_MAX || !h->real_callbacks[slot].used)error=87;
        else h->real_callbacks[slot].used=0;break;
    }
    case 0x400:low(&f->eax,0x005a);low(&f->ebx,1);low(&f->ecx,6);low(&f->edx,0x0870);break;
    case 0x500: {
        uint32_t info[12];for(unsigned n=0;n<12;n++)info[n]=UINT32_MAX;
        uintptr_t address=h->ops.resolve(h->cookie,"kernel32.dll","GlobalMemoryStatus");
        if(address) {
            uint32_t status[8]={sizeof(status)};
            ((void (W32API *)(uint32_t *))address)(status);
            info[0]=status[7];info[3]=status[7]/4096;info[4]=status[7]/4096;
            info[5]=status[3]/4096;info[6]=status[2]/4096;info[7]=status[7]/4096;
        }
        error=memory(h,f->es,(uint16_t)f->edi,info,sizeof(info),1);break;
    }
    case 0x501:case 0x502:case 0x503: {
        uint32_t token=pair(f->esi,f->edi),slot=W16_GLOBAL_BLOCKS_MAX;
        for(unsigned n=0;n<W16_GLOBAL_BLOCKS_MAX;n++)if(function==0x501?!h->linear[n].bytes:h->linear[n].token==token && h->linear[n].bytes){slot=n;break;}
        if(slot==W16_GLOBAL_BLOCKS_MAX){error=function==0x501?8:6;break;}
        if(function==0x502) {
            error=h->memory->release(h->memory_cookie,h->linear[slot].base,h->linear[slot].bytes);
            if(!error)h->linear[slot].bytes=0;break;
        }
        uint32_t size=pair(f->ebx,f->ecx),base;
        if(!size || size>CIUKI_W32_APP_LIMIT-CIUKI_W32_LOW-4095){error=87;break;}
        error=h->memory->commit(h->memory_cookie,w16_pages(size),&base);if(error)break;
        if(function==0x503) {
            uint32_t count=size<h->linear[slot].bytes?size:h->linear[slot].bytes;
            uint8_t *old=h->memory->pointer(h->memory_cookie,h->linear[slot].base,count),*to=h->memory->pointer(h->memory_cookie,base,count);
            if(!old || !to){h->memory->release(h->memory_cookie,base,w16_pages(size));error=487;break;}
            w16_copy(to,old,count);h->memory->release(h->memory_cookie,h->linear[slot].base,h->linear[slot].bytes);
        }
        if(!++h->linear_sequence)++h->linear_sequence;
        h->linear[slot].base=base;h->linear[slot].bytes=w16_pages(size);h->linear[slot].token=h->linear_sequence;
        low(&f->ebx,(uint16_t)(base>>16));low(&f->ecx,(uint16_t)base);
        low(&f->esi,(uint16_t)(h->linear_sequence>>16));low(&f->edi,(uint16_t)h->linear_sequence);break;
    }
    case 0x600:case 0x601:case 0x602:case 0x603:case 0x700:case 0x701:case 0x702:case 0x703:break;
    case 0x604:low(&f->ebx,0);low(&f->ecx,4096);break;
    case 0x900:case 0x901:case 0x902:
        low(&f->eax,(uint16_t)t->virtual_if);if(function!=0x902)t->virtual_if=function==0x901;break;
    default:error=50;break;
    }
    if(error){
        f->eflags|=1;
        if(function>=0x100 && function<=0x102) {
            low(&f->eax,(uint16_t)(error==8?8:9));
            uint32_t largest=0,run=0;
            for(unsigned p=0;p<W16_ARENA_PARAGRAPH_END-W16_ARENA_PARAGRAPH_FIRST;p++) {
                run=(h->globals.arena_used[p/8]&(1u<<(p%8)))?0:run+1;if(run>largest)largest=run;
            }
            low(&f->ebx,(uint16_t)largest);
        } else if(function!=0xa00 && function<0xb00)low(&f->eax,(uint16_t)(error==8?0x8012:0x8021));
    }
}
uint32_t w16_host_event(struct w16_host *h,unsigned i,int *done) {
    struct w16_host_state *s=&h->state[i];struct ciuki_w32_win16_args *f=&s->frame;
    struct w16_task *t=&h->tasks[i];*done=0;view(t,f);
    if(f->event==W32_W16_SYSCALL_GATE)return fail(h,i,"int80-from-16bit",50);
    if(f->event==W32_W16_STALE_FRAME)return fail(h,i,"win16-stale-frame",487);
    if(f->event!=W32_W16_EXCEPTION)return fail(h,i,"win16-invalid-event",87);
    if(f->vector==13 && f->error_code==W16_GP_ERROR_CODE(0xf0)) {
        if(h->return32 && f->cs==h->return32 && f->eip==0){*done=1;return 0;}
        if(h->toolhelp_return && f->cs==h->toolhelp_return && f->eip==0)return th_interrupt_return(h,i);   /* toolhelp16.inc */
        int32_t stub=f->eip<=65535u?w16_stubs_lookup(&h->stubs,f->cs,(uint16_t)f->eip):-1;
        if(stub==0){*done=1;return 0;}
        if(stub<0)return fail(h,i,"win16-unknown-stub",127);
        const struct w16_export *e=h->stubs.entries[stub].export_entry;
        if(!e) {
            /* Windows: "Call to Undefined Dynalink", a fatal error of the
             * caller. The trace names the import the loader could not bind. */
            uint16_t binding=h->stubs.entries[stub].module_index;
            const char *module=(binding&0x8000u) && (binding&0x3fffu)<h->builtin_count?h->builtins[binding&0x3fffu].name:
                (binding&0x3fffu) && (binding&0x3fffu)<=W16_MODULES_MAX?h->loader.modules[(binding&0x3fffu)-1].name:"?";
            /* fx-wormsinst: the record grammar of the kernel's demand log is
             * token characters only; the old text "(undefined dynalink)" was
             * rejected there (the trial log showed only `demand op=overflow`)
             * and the import was never named. The name is now "#ordinal" and
             * the miss is a lookup-miss record of the module. */
            if(h->ops.demand)h->ops.demand(h->cookie,module[0]?module:"?",h->stubs.entries[stub].ordinal,0,0);
            return fail(h,i,"win16-undefined-dynalink",127);
        }
        if(e->kind!=W16_EXPORT_STUB)return fail(h,i,"win16-refused-export",127);
        /* fx-inst-win16: the session is ending (an accepted ExitWindows, below): every other task goes down with it at its
         * next system call, as the applications of Windows 3.x/9x do when WM_ENDSESSION has been sent. */
        if(h->session_end && !s->exiting){s->exit_code=0;s->exiting=1;*done=1;return 0;}
        if(h->ops.trace)h->ops.trace(h->cookie,e->module,e->ordinal,e->name);
        /* fx-is5win16: KERNEL.102 DOS3Call is INT 21h (Windows 3.1 SDK:
         * "DOS3Call ... instead of a direct INT 21h"). After its far return
         * it takes the INT 21h path below, so AH=4Ch ends the task, AH=4Bh
         * executes, 25h/35h use the task's vectors, 30h/48h/49h are the
         * host's, and the rest reach the DOS backend, as a direct INT 21h. */
        if(e->implementation==(void *)kernel && e->module[0]=='K' && e->ordinal==102) {
            uint32_t error=return16(h,f,0);if(error)return fail(h,i,"win16-dos3call-return",error);
            goto dos3call;
        }
        if(e->implementation==(void *)kernel || e->implementation==(void *)winmem || e->implementation==(void *)drivers ||
           e->implementation==(void *)thunks || e->implementation==(void *)win87em || e->implementation==(void *)spool ||
           e->implementation==(void *)brute || e->implementation==(void *)dibeng || e->implementation==(void *)toolhelp) {
            uint32_t error=e->implementation==(void *)kernel?kernel(h,i,e):e->implementation==(void *)winmem?winmem(h,i,e):
                e->implementation==(void *)thunks?thunks(h,i,e):e->implementation==(void *)win87em?win87em(h,i,e):
                e->implementation==(void *)spool?spool(h,i,e):e->implementation==(void *)brute?brute(h,i,e):
                e->implementation==(void *)dibeng?dibeng(h,i,e):e->implementation==(void *)toolhelp?toolhelp(h,i,e):drivers(h,i,e);
            /* fx-is5win16: FatalExit/FatalAppExit end the task like INT 21h 4Ch; fx-win16beta round 2: so does
             * TerminateApp of the current task (TOOLHELP.77); review r1: and any service during which a TOOLHELP
             * notification callback ended the task (LogError, OutputDebugString, LoadModule raise them). */
            if(!error && s->exiting && ((e->implementation==(void *)kernel && (e->ordinal==1 || e->ordinal==137)) ||
               e->implementation==(void *)toolhelp || s->terminate==2))*done=1;
            return error?(h->dying?error:fail(h,i,"win16-kernel-service",error)):0;
        }
        uint32_t sp=stack_offset(h,f),result=0,arguments=0;uint16_t alias=0;
        if(sp>UINT32_MAX-4)return fail(h,i,"win16-thunk-stack",487);
        if(sp>65531u || e->arg_bytes>65536u-(sp+4) || e->convention==W16_CC_CDECL) {
            uint32_t lo=0,hi=0,base,error=w16_sel_descriptor(&h->selectors,f->ss,&lo,&hi);
            uint32_t offset=sp+4,limit=w16_desc_limit_bytes(lo,hi);
            if(error || offset>limit || (error=w16_linear32(&h->selectors,
                (struct w16_address32){offset,f->ss,0},e->arg_bytes,false,&base)))
                return fail(h,i,"win16-thunk-stack",487);
            uint32_t bytes=limit-offset>=65535?65536:limit-offset+1;
            error=w16_sel_alloc(&h->selectors,base,bytes,false,false,t->handle,&alias);
            if(error)return fail(h,i,"win16-thunk-stack-alias",error);
            arguments=w16_far(alias,0);
        } else arguments=w16_far(f->ss,(uint16_t)(sp+4));
        h->binding.local=local_for(h,i,f->ds);
        typedef uint32_t (*thunk_fn)(struct w16ui *,const struct w16_export *,uint32_t,uint32_t *);
        uint32_t error=((thunk_fn)e->implementation)(&h->ui,e,arguments,&result);
        if(alias)w16_sel_free(&h->selectors,alias);
        /* fx-win16beta round 2: a task another task terminated (TerminateApp, toolhelp16.inc) ends here: the bridge
         * gave up its wait (ui `escaping`), and no result reaches its code. */
        if(s->terminate && !s->escaped && !s->notifying){s->terminate=2;s->exit_code=0xff;s->exiting=1;*done=1;return 0;}
        if(s->escaped){s->escaped=(uint8_t)escapes_current(h,i);return 0;}
        if(error)return fail(h,i,"win16-api-service",error);
        if((error=return16(h,f,e->convention==W16_CC_CDECL?0:e->arg_bytes)))return fail(h,i,"win16-api-return",error);
        f->eax=(f->eax&0xffff0000u)|(result&0xffffu);
        if(e->returns==W16_RET_LONG)f->edx=(f->edx&0xffff0000u)|(result>>16);
        /* fx-inst-win16: a native service that ended the session (ExitWindowsEx accepted by the shutdown service
         * marks every task `exiting`, as the kernel ends the group) finishes this task at the return. */
        if(s->exiting)*done=1;
        /* fx-inst-win16: ExitWindows and ExitWindowsExec return only when a task refused to end the session (Windows 3.1
         * SDK: the call "does not return" once the applications agreed; WM_QUERYENDSESSION is the veto). An accepted
         * request is the restart the installer asked for (InstallShield 3 finishes with ExitWindows(EW_REBOOTSYSTEM) and
         * treats a return as a failed restart: it ran its own uninstaller and rolled the installation back before the
         * desktop restarted the personality). The calling task ends here, as it does when the real system goes down. */
        if((result&0xffffu) && e->module[0]=='U' && e->module[1]=='S' && e->module[2]=='E' && e->module[3]=='R' && !e->module[4] &&
           (e->ordinal==7 || e->ordinal==246)) {
            s->exit_code=0;s->exiting=1;*done=1;h->session_end=1;
        }
        return 0;
    }
    uint8_t instruction[2];int chained=0;unsigned vector=0;
    if(0) {
dos3call:
        chained=1;vector=0x21;goto interrupt;
    }
    if(f->vector==13 && f->error_code==W16_GP_ERROR_CODE(0xf1) && f->cs==h->interrupt_stubs &&
       f->eip<1024 && !(f->eip&3)) {
        vector=f->eip/4;uint16_t ret[3];uint32_t sp=stack_offset(h,f);
        if(memory(h,f->ss,sp,ret,6,0) || !w16_frame_code_ok(ret[1],ret[0],lookup,&h->selectors) ||
           !w16_frame_stack_ok(f->ss,sp+6,lookup,&h->selectors))return fail(h,i,"win16-interrupt-return",487);
        f->cs=ret[1];f->eip=ret[0];set_sp(h,f,sp+6);f->eflags=(f->eflags&0xffff0000u)|ret[2];
        chained=1;goto interrupt;
    }
    /* fx-win16beta round 2: a processor fault goes to the TOOLHELP interrupt callbacks first (toolhelp16.inc), with
     * TOOLHELP's interrupt numbers (TOOLHELP.H INT_DIV0 0, INT_1 1, INT_3 3, INT_UDINSTR 6, INT_STKFAULT 12,
     * INT_GPFAULT 13, INT_BADPAGEFAULT 14); the default action stays the fault report. A breakpoint is a trap: the
     * frame's IP is the next instruction. */
    if(f->vector!=13 || memory(h,f->cs,f->eip,instruction,2,0)) {
        unsigned number=f->vector;
        if((number<=1 || number==3 || number==6 || (number>=12 && number<=14)) && th_interrupt(h,i,(uint16_t)number,f->eip,"win16-cpu-fault"))return 0;
        return fail(h,i,"win16-cpu-fault",11);
    }
    if(instruction[0]==0xfa || instruction[0]==0xfb) {
        t->virtual_if=instruction[0]==0xfb;f->eip++;return 0;
    }
    if(instruction[0]!=0xcd) {
        if(instruction[0]==0xcc?th_interrupt(h,i,3,f->eip+1u,"win16-protection-fault"):
           th_interrupt(h,i,13,f->eip,"win16-protection-fault"))return 0;
        return fail(h,i,"win16-protection-fault",11);
    }
    vector=instruction[1];
    if(vector>=0x34 && vector<=0x3e) {
        /* x87 emulator forms. The linker added FIxRQQ to the word at the FWAIT and, after a segment override, FJxRQQ
         * to the word one byte later (Open Watcom bld/cg/intel/c/x86obj.c OutFPPatch; values in
         * bld/fpuemu/i86/asm/initemu.asm, names in bld/watcom/h/fppatche.h): `9B D8+n` became `CD 34+n` (FIDRQQ
         * 5C32h), `90 9B` became `CD 3D` (FIWRQQ A23Dh), and `9B <seg> D8+n` became `CD 3C b` (FIERQQ 1632h,
         * FICRQQ 0E32h, FISRQQ 0632h, FIARQQ FE32h), b being D8h+n plus 0 for ES, C0h for CS (FJCRQQ), 80h for SS
         * (FJSRQQ) or 40h for DS (FJARQQ). Every supported CPU has an x87, so the fixups are taken back in place and
         * the native instruction runs (Wine 10.0 krnl386 fpu.c does so for 34h-3Bh and 3Dh). INT 3Eh is no FIxRQQ
         * form (fppatche.h lists none) and a 3Ch byte whose bits 5-3 are not 011 is no ESC: both stay refused. */
        uint8_t form=0;unsigned bytes=vector==0x3c?3u:2u;
        if(vector==0x3e || (vector==0x3c && (memory(h,f->cs,f->eip+2,&form,1,0) || (form&0x38)!=0x18)))
            return fail(h,i,"x87-emulator-form-unsupported",50);
        uint32_t linear;
        if(w16_linear32(&h->selectors,(struct w16_address32){f->eip,f->cs,0},bytes,false,&linear) ||
           !h->ops.probe(h->cookie,linear,bytes,1))return fail(h,i,"x87-emulator-patch-range",487);
        uint8_t *patch=h->memory->pointer(h->memory_cookie,linear,bytes);
        if(!patch)return fail(h,i,"x87-emulator-patch-range",487);
        if(vector==0x3c) {
            static const uint8_t prefix[4]={0x3e,0x36,0x2e,0x26};   /* DS, SS, CS, ES by bits 7-6 */
            patch[0]=0x9b;patch[1]=prefix[form>>6];patch[2]=(uint8_t)(0xd8|(form&7u));
        } else {patch[0]=0x9b;patch[1]=vector==0x3d?0x90:(uint8_t)(0xd8+vector-0x34);}
        return 0; /* retry the patched instruction at the same CS:EIP */
    }
interrupt:
    if(vector==0x31){dpmi(h,i);if(!chained)f->eip+=2;return 0;}
    if(!chained && *vector_slot(h,i,vector)) {
        uint32_t target=*vector_slot(h,i,vector),error=push(h,f,f->eflags,2);
        if(!error)error=push(h,f,f->cs,2);
        if(!error)error=push(h,f,f->eip+2,2);
        if(error)return fail(h,i,"win16-interrupt-stack",error);
        f->cs=(uint16_t)(target>>16);f->eip=(uint16_t)target;return 0;
    }
    if(vector==0x21 && ((f->eax>>8)&255)==0x25) {
        uint32_t target=w16_far(f->ds,(uint16_t)f->edx);
        if(!w16_frame_code_ok(target>>16,(uint16_t)target,lookup,&h->selectors))return fail(h,i,"win16-interrupt-vector",487);
        *vector_slot(h,i,f->eax&255)=target;if(!chained)f->eip+=2;return 0;
    }
    if(vector==0x21 && ((f->eax>>8)&255)==0x35) {
        uint32_t target=*vector_slot(h,i,f->eax&255);
        if(!target)target=w16_far(h->interrupt_stubs,(uint16_t)((f->eax&255)*4));f->es=(uint16_t)(target>>16);low(&f->ebx,(uint16_t)target);if(!chained)f->eip+=2;return 0;
    }
    if(vector==0x21 && ((f->eax>>8)&255)==0x4c){s->exit_code=f->eax&255;s->exiting=1;*done=1;return 0;}
    if(vector==0x21 && ((f->eax>>8)&255)==0x4b) {
        uint32_t result=0,error=(f->eax&255)?1:load(h,i,w16_far(f->ds,(uint16_t)f->edx),
            w16_far(f->es,(uint16_t)f->ebx),1,1,1,&result);
        if(!error && result<32)error=result;
        f->eflags=(f->eflags&~1u)|(error?1u:0u);low(&f->eax,(uint16_t)error);if(!chained)f->eip+=2;return 0;
    }
    if(vector==0x21 && (((f->eax>>8)&255)==0x48 || ((f->eax>>8)&255)==0x49)) {
        uint32_t value=0,error=((f->eax>>8)&255)==0x48?
            w16_global_dos_alloc(&h->globals,(f->ebx&65535u)*16,t->handle,&value):w16_global_dos_free(&h->globals,f->es);
        f->eflags=(f->eflags&~1u)|(error?1u:0u);low(&f->eax,(uint16_t)(error?error:value));if(!chained)f->eip+=2;return 0;
    }
    /* fx-inst-win16 (WinZip Self-Extractor 16-bit): a Win16 program on this
     * Windows 9x host may call the long-file-name interface of DOS3Call
     * (INT 21h AH=71h; WinZip SE 2.x does 7160h then 716Ch on its own image
     * because GetVersion reports DOS 7). The shared DOS file personality
     * has one name space, so the functions whose registers match their
     * short forms are forwarded to that form (7139/713A/713B/7141/7147/7156
     * -> 39/3A/3B/41/47/56, 7143h BL=0/1 -> 43h, 7160h CL=0..2 -> 60h,
     * 716Ch -> 6Ch); the search and volume functions have no short form and
     * reach the personality unchanged (714Eh FindFirst, 714Fh FindNext,
     * 71A1h FindClose, 71A0h volume information: src/kernel/vm/dos_file_lfn.inc,
     * RBIL 714Eh/714Fh/71A0h/71A1h, Wine 10.0 INT21_LongFilename cases 4Eh/4Fh/
     * A0h/A1h); every other subfunction answers as Windows 95 does for a
     * missing LFN function: CF=1, AX=7100h (Wine maps the same set). */
    if(vector==0x21 && ((f->eax>>8)&255)==0x71) {
        unsigned al=f->eax&255,map=0;
        if(al==0x39 || al==0x3a || al==0x3b || al==0x41 || al==0x47 || al==0x56)map=al<<8;
        else if(al==0x43 && (f->ebx&255)<2)map=0x4300u|(f->ebx&255);
        else if(al==0x60 && (f->ecx&255)<3)map=0x6000;
        else if(al==0x6c)map=0x6c00;
        else if(al==0x4e || al==0x4f || al==0xa0 || al==0xa1)map=0x7100u|al;
        if(!map || !h->ops.dos){f->eflags|=1;low(&f->eax,0x7100);if(!chained)f->eip+=2;return 0;}
        low(&f->eax,(uint16_t)map);
    }
    if(vector==0x2f && (f->eax&65535)==0x1600)f->eax=(f->eax&0xffff0000u)|W16_VERSION_INT2F_1600;
    else if(vector==0x2f && (f->eax&65535)==0x160a){low(&f->eax,0);low(&f->ebx,(uint16_t)((W16_VERSION_INT2F_1600<<8)|(W16_VERSION_INT2F_1600>>8)));low(&f->ecx,3);}
    else if(vector==0x2f && (f->eax&65535)==0x1680){w16_host_yield(h,0);low(&f->eax,0);}
    /* fx-bc-w16c: every other multiplex function reaches the end of the
     * INT 2Fh chain with no owner. DOS's default handler returns with the
     * registers unchanged, so an installation check (AL=00h/AX unchanged)
     * reads "not installed": Win386 probes WDEBUG.386 with AX=FA00h this
     * way (OW 1.9 bld/watcom/h/wdebug.h, CheckWin386Debug). */
    else if(vector==0x2f){}
    else if(vector==0x21 && ((f->eax>>8)&255)==0x30)f->eax=(f->eax&0xffff0000u)|0x0a07u;
    else if(vector==0x21 && h->ops.dos) {
        uint32_t error=h->ops.dos(h->cookie,t,f);
        if(error){f->eflags|=1;f->eax=(f->eax&0xffff0000u)|(error&65535);}/* The shared DOS backend owns CF on an ordinary DOS result. */
    } else {
        /* fx-win16beta round 2: INT 3 that the task did not hook is the breakpoint TOOLHELP reports (number 3). */
        if(vector==3 && !chained && th_interrupt(h,i,3,f->eip+2u,"unsupported-interrupt"))return 0;
        return fail(h,i,"unsupported-interrupt",50);
    }
    if(!chained)f->eip+=2;return 0;
}
static uint32_t drive(struct w16_host *h,unsigned i,int callback) {
    struct w16_host_state *s=&h->state[i];struct w16_task *t=&h->tasks[i];
    for(;;) {
        if(h->dying)return 6;
        /* fx-win16beta round 2 (toolhelp16.inc): TerminateApp by another task ends this one where it next runs (a
         * TOOLHELP notification callback running on it finishes first); a task switch reaches the NF_TASKSWITCH
         * callbacks before the task's code runs again, never inside a notification chain. */
        if(s->terminate==1 && !s->exiting && !s->notifying){s->terminate=2;s->exit_code=0xff;s->exiting=1;return 0;}
        if(h->switch_pending && h->notify_count && !s->notifying && h->binding.current==t) {
            th_task_switch(h,i);
            /* review r1 F1 (same class): an NFY_TASKIN/TASKOUT callback that ended this task (TerminateApp(NULL)) */
            if(s->terminate==2 && s->exiting)return 0;
        }
        if(!w16_host_poll(h)) {
            if(s->escaped)return 0;
            return fail(h,i,h->ui.reason?h->ui.reason:"win16-event-delivery",h->ui.error?h->ui.error:50);
        }
        if(h->bios_ivt) {
            uint32_t bytes;uint8_t *bios=w16_global_pointer(&h->globals,h->bios_ivt,&bytes);
            uintptr_t clock=h->clock;
            uint32_t tick=clock?((uint32_t (W32API *)(void))clock)()/55u:0;
            for(unsigned n=0;n<4;n++)bios[0x46c+n]=(uint8_t)(tick>>(8*n));
        }
        /* fx-bc-w16c round 3: a data segment register of a suspended frame
         * (saved across a nested call: callback, DLL entry/WEP, thunk) may
         * hold a selector freed meanwhile, e.g. a Win386 DLL supervisor's
         * flat selectors released by its WEP while the caller's GS still
         * names one. The CPU keeps such a register's cached descriptor until
         * it is reloaded; this host reloads every register at each RUN entry,
         * so the register becomes null, as DPMI 0001h nulls the registers of
         * the current frame. CS and SS stay checked (named fault).
         * fx-bc-w16c round 4, same class: a selector freed while a frame
         * still pinned it (GlobalFree of the block the caller's ES points
         * at, inside a window procedure: sel16.c defers the release and
         * hides the descriptor) is freed for this rule too. */
        uint16_t *data_registers[4]={&s->frame.ds,&s->frame.es,&s->frame.fs,&s->frame.gs};
        for(unsigned n=0;n<4;n++) {
            uint16_t sel=*data_registers[n];
            if((sel&4u) && W16_SEL_INDEX(sel)<h->selectors.capacity &&
               (h->selectors.entries[W16_SEL_INDEX(sel)].kind==W16_SEL_FREE ||
                (h->selectors.entries[W16_SEL_INDEX(sel)].flags&W16_SELF_DEFERRED_FREE)))*data_registers[n]=0;
        }
        uint16_t selectors[6]={s->frame.cs,s->frame.ss,pin_selector(s->frame.ds),pin_selector(s->frame.es),
                               pin_selector(s->frame.fs),pin_selector(s->frame.gs)};
        uint16_t event_pins[6]={0};
        unsigned pinned=0;uint32_t error=0;
        for(;pinned<6;pinned++)if(selectors[pinned] && (error=w16_sel_pin(&h->selectors,selectors[pinned])))break;
        if(error)error=fail(h,i,"win16-stale-frame-selector",error); /* named, never a silent status */
        if(!error) {
            t->flags|=W16_TASK_IN_RUN;error=h->run->run(h->run_cookie,&s->frame);t->flags&=~W16_TASK_IN_RUN;
            if(error)error=fail(h,i,"win16-run-refused",error);
            else {int done=0;error=pin_frame(h,&s->frame,event_pins);
                if(!error)error=w16_host_event(h,i,&done);
                if(!error && callback && t->depth) {
                    uint32_t sp=stack_offset(h,&s->frame);unsigned depth=t->depth-1;
                    if(escapes_current(h,i)) {
                        s->escaped=1;done=1;
                    }
                    /* fx-redsd D3: a task the ended session finishes (an accepted ExitWindows: the caller at the
                     * return, every other task marked `exiting` or at its next system call, w16_host_event) may be
                     * inside callbacks, as InstallShield 3's engine and its decompression server are when the
                     * script's ExitWindows(EW_REBOOTSYSTEM) returns. Windows ends such a task where it stands; here
                     * each callback level is left (callback_locked restores the frame saved at its entry) until the
                     * task ends at depth 0. The balance check stays for a callback that returns, and for a task
                     * that ends itself inside one. */
                    if(done && !s->escaped && !((h->session_end || s->terminate) && s->exiting) &&
                       (s->frame.ss!=s->boundary[depth].ss || sp>s->boundary[depth].sp ||
                        sp+s->boundary[depth].slack<s->boundary[depth].sp))
                        error=fail(h,i,W16_REFUSAL_STACK_IMBALANCE,87);
                }
                if(done && !error)error=UINT32_MAX;
            }
        }
        unpin_frame(h,event_pins);
        while(pinned){pinned--;if(selectors[pinned])w16_sel_unpin(&h->selectors,selectors[pinned]);}
        if(error==UINT32_MAX)return 0;
        if(error)return error;
    }
}
static int callback_locked(void *p,struct w16_task *t,const struct w16_callback_frame *call,uint32_t *result) {
    struct w16_host *h=p;unsigned i=(unsigned)(t-h->tasks);
    if(i>=W16_TASKS_MAX || !call || call->count>16 || t->depth==W16_CALLBACK_DEPTH ||
       h->state[i].tid!=h->ops.tid(h->cookie) || h->token!=h->state[i].tid)return 0;
    struct w16_host_state *s=&h->state[i];struct ciuki_w32_win16_args saved=s->frame;
    /* A window procedure whose MakeProcInstance thunk was freed while its window lived
     * (an installer frees its dialog procedures, then broadcasts a registered message to
     * every window): Windows 3.x kept the thunk bytes and the call went through; here the
     * freed thunk traps (INT 3, thunk16.c), so the delivery is declined and the sender gets
     * 0, as for a dead callback, instead of a fault that ends the group. */
    for(unsigned j=0;j<W16_TASKS_MAX;j++)
        if((h->tasks[j].flags&W16_TASK_LIVE) &&
           w16_thunk_stale(&h->state[j].thunks,(uint16_t)(call->target>>16),(uint16_t)((call->target&65535u)+1u)))return 0;
    uint16_t pins[6];if(pin_frame(h,&saved,pins))return 0;
    s->escaped=0;s->frame.eax=t->regs.eax; /* P4: AX carries MakeProcInstance identity. */
    unsigned depth=t->depth++;s->boundary[depth].ss=s->frame.ss;s->boundary[depth].sp=stack_offset(h,&s->frame);
    uint32_t error=0;
    for(unsigned n=0;n<call->count && !error;n++)error=push(h,&s->frame,call->words[n],2);
    if(!error)error=push(h,&s->frame,h->stubs.selector,2);
    if(!error)error=push(h,&s->frame,0,2);
    if(!error){s->frame.cs=(uint16_t)(call->target>>16);s->frame.eip=(uint16_t)call->target;error=drive(h,i,1);}
    if(result)*result=call->returns==W16_RET_LONG?((s->frame.edx&65535)<<16)|(s->frame.eax&65535):s->frame.eax&65535;
    t->depth--;if(!s->escaped)s->frame=saved;view(t,&s->frame);unpin_frame(h,pins);
    return !error && !s->escaped;
}
int w16_host_callback(void *p,struct w16_task *t,const struct w16_callback_frame *call,uint32_t *result) {
    struct w16_host *h=p;int acquired=w16_host_native_enter(h);if(acquired<0)return 0;
    int result_ok=callback_locked(p,t,call,result);w16_host_native_leave(h,acquired);return result_ok;
}
uint32_t w16_host_call32(struct w16_host *h,unsigned i,struct w16_address32 target,
                        const uint32_t *arguments,unsigned count,uint32_t *result) {
    if(i>=W16_TASKS_MAX || count>16 || (count && !arguments) || target.reserved)return 87;
    struct w16_task *t=&h->tasks[i];struct w16_host_state *s=&h->state[i];
    uint32_t lo,hi,error=w16_sel_descriptor(&h->selectors,target.selector,&lo,&hi);
    if(error || !w16_desc_big(hi) || !w16_frame_code_ok(target.selector,target.offset,lookup,&h->selectors))return 87;
    if(t->depth==W16_CALLBACK_DEPTH || h->token!=s->tid || s->tid!=h->ops.tid(h->cookie))return 5;
    if(!h->return32) {
        uint16_t handle;
        if((error=w16_global_alloc_code(&h->globals,0,4,0,&handle)))return error;
        if((error=w16_sel_width(&h->selectors,handle,true))){w16_global_free(&h->globals,handle);return error;}
        uint32_t bytes;uint8_t *code=w16_global_pointer(&h->globals,handle,&bytes);
        code[0]=0xcd;code[1]=0xf0;code[2]=code[3]=0xcc;h->return32=handle;
    }
    struct ciuki_w32_win16_args saved=s->frame;
    uint16_t pins[6];if((error=pin_frame(h,&saved,pins)))return error;s->escaped=0;
    unsigned depth=t->depth++;s->boundary[depth].ss=s->frame.ss;s->boundary[depth].sp=stack_offset(h,&s->frame);
    for(unsigned n=count;n && !error;n--)error=push(h,&s->frame,arguments[n-1],4);
    if(!error)error=push(h,&s->frame,h->return32,4);
    if(!error)error=push(h,&s->frame,0,4);
    if(!error){s->frame.cs=target.selector;s->frame.eip=target.offset;error=drive(h,i,1);}
    if(result)*result=s->frame.eax;
    t->depth--;if(!s->escaped)s->frame=saved;view(t,&s->frame);unpin_frame(h,pins);
    return error;
}
uint32_t w16_host_execute(struct w16_host *h,unsigned i) {
    if(!w16_host_enter(h,i))return 5;
    struct w16_host_state *s=&h->state[i];
    if(!s->ready && h->loader.modules[s->slot].state==W16_MOD_SELFLOAD) {
        uint32_t error=w16_host_selfload(h,i,s->slot);
        if(!error)error=w16_host_task_entry(h,i);
        if(error){w16_host_leave(h);return error;}
    }
    if(!s->ready) {
        full(&s->frame,&h->tasks[i].regs);
        uint32_t error=push(h,&s->frame,h->stubs.selector,2);
        if(!error)error=push(h,&s->frame,0,2);
        if(error){w16_host_leave(h);return error;}s->ready=1;
        /* fx-win16beta round 2: NFY_STARTTASK, dwData the CS:IP where the task starts (TOOLHELP.H). */
        (void)th_notify(h,i,TH_NFY_STARTTASK,w16_far(s->frame.cs,(uint16_t)s->frame.eip));
    }
    uint32_t error=drive(h,i,0);s->running=0;s->exiting=1;
    /* fx-win16beta round 2: NFY_EXITTASK in the ending task (KB Q125689), LOBYTE(dwData) the exit code, before its
     * resources go; then TOOLHELP forgets the task's own registrations. */
    s->terminate=0;for(unsigned k=0;k<W16_TOOLHELP_FAULTS;k++)s->faults[k].serial=0;
    if(!error && !h->dying)(void)th_notify(h,i,TH_NFY_EXITTASK,s->exit_code&255u);
    th_forget_task(h,h->tasks[i].handle);
    int last=1;
    for(unsigned j=0;j<W16_TASKS_MAX;j++)if(j!=i && (h->tasks[j].flags&W16_TASK_LIVE) && !h->state[j].exiting)last=0;
    if(!error && last)while(h->init_count) {
        unsigned j=h->init_order[--h->init_count];
        if(h->initialized[j]!=2 || !h->loader.modules[j].state)continue;
        error=dll_entry(h,i,j,0);
        if(!error)error=module_call(h,i,j,1,W16_WEP_SYSTEM_EXIT);if(error)break;h->initialized[j]=0;
    }
    if(!error) {
        retire_callbacks(h,h->tasks[i].handle,0);
        unsigned attempt=0;
        while(!w16ui_multimedia_retire_task(&h->ui,h->tasks[i].handle)) {
            if(++attempt==1024){error=fail(h,i,"win16-task-media-drain",50);break;}
            h->ops.pause(h->cookie);
        }
        if(!error && !w16ui_mmio_retire_task(&h->ui,h->tasks[i].handle))error=fail(h,i,"win16-task-mmio-close",50);
        for(unsigned slot=0;!error && slot<W16_MODULES_MAX;slot++)while(s->library_uses[slot]) {
            s->library_uses[slot]--;error=w16_host_release_module(h,i,slot);if(error)break;
        }
        if(!error)error=w16_host_release_module(h,i,s->slot);
    }
    if(!error) {
        struct w16_task *t=&h->tasks[i];
        /* The EXE release may already have freed all its instances. A
         * still-shared MULTIPLEDATA module needs only this task's DGROUP. */
        if(h->loader.modules[s->slot].state && t->instance)
            (void)w16_ldr_free_instance(&h->loader,s->slot,t->instance);
        w16_host_lz_close_task(h,i);
        if(h->ops.dos)error=h->ops.dos(h->cookie,t,0);
        w16_thunks_destroy(&s->thunks);
        if(s->env_block){w16_global_dos_free(&h->globals,s->env_block);s->env_block=0;}
        if(s->psp_block){w16_global_dos_free(&h->globals,s->psp_block);s->psp_block=0;}
        w16_global_free_owner(&h->globals,t->handle);
        if(s->tdb){w16_global_free(&h->globals,s->tdb);s->tdb=0;}
        for(unsigned j=W16_LDT_RESERVED;j<h->selectors.capacity;j++)
            if(h->selectors.entries[j].owner==t->handle && h->selectors.entries[j].kind!=W16_SEL_FREE)
                w16_sel_free(&h->selectors,W16_SEL_OF(j));
        if(h->locked==t->handle)h->locked=0;
        if(h->directed==t->handle)h->directed=0;
        h->binding.native_threads[i]=0;h->binding.queue_capacity[i]=0;h->binding.discard_notify[i]=0;s->tid=0;
        h->binding.current=0;h->binding.local=0;t->flags=0;
    }
    w16_host_leave(h);return error;
}
