/* Executable Win16 host, private runtime boundary (P1-P6).
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_WIN16_HOST_H
#define CIUKI_WIN16_HOST_H
#include "../rt/mixed16.h"
#include "../ui/runtime_binding.h"
#include "winmem.h"
#define W16_HOST_EXPORTS 2048u
#define W16_FLAT_THUNKS 8u
#define W16_MAPLS_MAX 64u
#define W16_CALL16_BYTES 512u
#define W16_NATIVE_LIBRARIES 64u
#define W16_NATIVE_PROCS 256u
struct w16_host;
/* fx-pointprint c28: the Print Manager side of the Windows 3.1 printer-driver interface. A Win16 printer driver writes its
 * output through GDI's spooler functions (Windows 3.1 DDK, Device Driver Adaptation Guide, "Print Manager Support":
 * OpenJob GDI.240, WriteSpool 241, WriteDialog 242, CloseJob 243, DeleteJob 244, StartSpoolPage 246, EndSpoolPage 247;
 * ordinals and argument words from Wine 10.0 dlls/gdi.exe16/gdi.exe16.spec). The host forwards them here. open returns a
 * job identifier > 0 or an SP_ error (< 0): SP_ERROR -1, SP_APPABORT -2, SP_USERABORT -3, SP_OUTOFDISK -4, SP_OUTOFMEMORY -5
 * (DDK, OpenJob). write returns the bytes taken or an SP_ error. finish commits (remove 0, CloseJob) or discards (remove 1,
 * DeleteJob: "deletes an open job, removing it from the print queue") the job. Without spool ops OpenJob answers SP_ERROR. */
#define W16_PRINT_JOBS 4u
#define W16_SP_ERROR (-1)
#define W16_SP_APPABORT (-2)
#define W16_SP_USERABORT (-3)
#define W16_SP_OUTOFDISK (-4)
#define W16_SP_OUTOFMEMORY (-5)
struct w16_spool_ops {
    int32_t (*open)(void *cookie,const char *output,const char *title,uint16_t dc);
    int32_t (*write)(void *cookie,int32_t job,const uint8_t *data,uint32_t bytes);
    int32_t (*page)(void *cookie,int32_t job,int start);
    int32_t (*finish)(void *cookie,int32_t job,int remove);
};
/* fx-pointprint c29: GDI's records of the printer DCs a driver was given (the hDC of SETABORTPROC/OpenJob, answered by
 * QueryAbort from the job's cancellation flag) and of the raster fonts GDI realized for a driver (brute.c reads their
 * FONTINFO layout: Windows 2.x, or 3.x when the driver set RC_BIGFONT). */
#define W16_PRINT_DCS 4u
#define W16_PRINT_FONTS 8u
struct w16_host_ops {
    uint32_t (*tid)(void *);
    void (*wait)(void *, volatile uint32_t *, uint32_t);
    void (*wake)(void *, volatile uint32_t *);
    void (*pause)(void *);
    uintptr_t (*resolve)(void *, const char *, const char *);
    int (*probe)(void *, uint32_t, uint32_t, int);
    uint32_t (*worker)(void *, struct w16_host *, unsigned, uint32_t *);
    int (*queue_count)(void *, uint32_t, uint32_t *);
    uint32_t (*launch_pe)(void *, const char *, uint16_t);
    uint32_t (*dos)(void *, struct w16_task *, struct ciuki_w32_win16_args *);
    void (*fault)(void *, const struct ciuki_w32_win16_args *, const char *);
    void (*trace)(void *, const char *, unsigned, const char *);
    void (*demand)(void *, const char *, unsigned, const char *, int);
    /* win16fix: a USER bridge refusal the group survives (reason, error), e.g. a nested
     * callback level past W16UI_DEPTH declined with 0; null in fixtures that do not log. */
    void (*diagnostic)(void *, const char *, uint32_t);
    void (*nudge)(void *, uint32_t);
    void (*ack_nudge)(void *);
    /* Join the prior native worker before its task slot is overwritten. */
    void (*reap)(void *,unsigned);
    /* fx-bc-w16c round 2, contract D02 amendment: the paired 32-bit DLL of a
     * generic or flat thunk loads into this host process (LoadLibraryExA,
     * GetProcAddress by name or ordinal, FreeLibrary) and runs as native
     * flat code. call32 pushes count DWORDs (args[0] leftmost) and calls a
     * stdcall target, or a cdecl one when its last argument is nonzero.
     * Null operations fail the request (0) as a host without 32-bit DLLs. */
    uint32_t (*load32)(void *,const char *,uint32_t,uint32_t);
    uint32_t (*free32)(void *,uint32_t);
    uint32_t (*proc32)(void *,uint32_t,const char *,uint32_t);
    uint32_t (*call32)(void *,uint32_t,const uint32_t *,unsigned,int);
    /* Flat thunk 16->32 (C16ThkSL01/C16ThkSL): calls the 32-bit thunk body
     * with EBX = the flat 16-bit frame (EBX+22 = first argument, EBX+18 =
     * the caller's return address) and EBP = the 32-bit return address
     * slot; returns EAX and gives EDX and ECX (CL = argument bytes to pop). */
    uint32_t (*call_sl)(void *,uint32_t,uint32_t,uint32_t *,uint32_t *);
};
/* fx-inst-win16: the cookie of a local heap's growth (Wine 10.0
 * krnl386.exe16/local.c LOCAL_GrowHeap): the host and the heap whose DS
 * segment GlobalReAlloc enlarges, its selector kept. */
struct w16_local_grow {struct w16_host *host;struct w16_local_heap *heap;};
struct w16_host_state {
    struct ciuki_w32_win16_args frame;
    struct w16_local_heap local;
    struct w16_thunk_segment thunks;
    uint16_t tdb, psp_block, env_block;
    uint32_t task_vectors[7];          /* fx-inst-win16: the protected-mode vectors a task owns (TDB), see run.c task_vector */
    uint32_t slot, tid, exit_code;
    volatile uint32_t events;
    volatile uint32_t start;
    volatile uint32_t nudged;
    uint8_t ready, running, waiting, exiting;
    uint8_t escaped;
    /* fx-is5win16: KERNEL.SetErrorMode's per-task mode (Wine 10.0 task.c
     * keeps it in the TDB); FatalAppExit reads SEM_NOGPFAULTERRORBOX. */
    uint16_t error_mode;
    uint16_t library_uses[W16_MODULES_MAX];
    /* fx-inst-win16: module slot + 1 whose self-loader runs now on this
     * task (MyAlloc gives that module its blocks). */
    uint32_t selfloading;
    /* fx-win16beta round 2 (toolhelp16.inc): TerminateApp of this task by another one (it ends where it next runs), and
     * the faults of this task in TOOLHELP interrupt-callback dispatch: the registers at the fault, the failure the
     * default action reports, the serial the callback frame carries (its "handle" word), the interrupt number and the
     * next registration. A fault inside a callback takes the next record, so W16_TOOLHELP_FAULTS nested faults each
     * keep theirs; an older one is overwritten and its callback's return is refused (win16-toolhelp-return). */
    uint8_t terminate;
    /* TOOLHELP notification chains this task runs now (nested ones counted), and the mark a nested chain leaves for
     * the one it interrupted (KB Q99671: that chain ends). */
    uint8_t notifying,notify_broken;
#define W16_TOOLHELP_FAULTS 4u
    struct {struct ciuki_w32_win16_args fault;const char *reason;uint32_t ip;uint16_t serial,number;uint8_t next;} faults[W16_TOOLHELP_FAULTS];
    struct w16_local_grow grow;
    /* Live 16->32 calls on this task's own native thread. Provider reentry
     * temporarily reacquires the token; unrelated workers cannot enter. */
    uint32_t native_depth;
    /* slack: bytes below sp the nested call may leave on return (a 32->16
     * flat-thunk callee pops only the arguments it declares, Wine QT_Thunk). */
    struct {uint16_t ss, slack; uint32_t sp;} boundary[W16_CALLBACK_DEPTH];
};
struct w16_host {
    struct w16_host_ops ops;
    void *cookie;
    const struct w16_memory_ops *memory;
    void *memory_cookie;
    const struct w16_run_ops *run;
    void *run_cookie;
    struct w16_selector_manager selectors;
    struct w16_global_heap globals;
    struct w16_stub_table stubs;
    struct w16_loader loader;
    struct w16_task tasks[W16_TASKS_MAX];
    struct w16_host_state state[W16_TASKS_MAX];
    struct w16ui ui;
    struct w16ui_binding binding;
    struct w16_export exports[W16_HOST_EXPORTS];
    struct w16_builtin builtins[24];   /* fx-win16beta: 17 builtin modules (tasks.c) */
    uint32_t export_count, builtin_count;
    uint32_t load_policy; /* W16_LDR_* for every module of the group (self-load, OSFIXUP, USE32: Windows 98's rules) */
    uint16_t interrupt_stubs;
    uint16_t init_order[W16_MODULES_MAX], init_count;
    uintptr_t clock;
    void *lz[16];
    volatile uint32_t token, epoch, dying;
    uint32_t recursion, directed, locked;
    volatile uint32_t session_end;     /* fx-inst-win16: an accepted ExitWindows ended the session (run.c) */
    uint32_t polling;
    uint8_t initialized[W16_MODULES_MAX];
    struct w16_local_heap *library_local[W16_MODULES_MAX];
    struct w16_local_grow library_grow[W16_MODULES_MAX];
    /* fx-inst-win16 round 3: local heaps another DLL makes in a GlobalAlloc block it owns (the OLE 2 libraries
     * call LocalInit on one); keyed by the block's selector, dropped when the block is gone. */
    struct {uint16_t selector;struct w16_local_heap *heap;struct w16_local_grow grow;} block_local[16];
    const char *failure;
    uint16_t return32;
    uint16_t bios_ivt,bios_bda,bios_rom,bios_zero;
    struct {uint32_t procedure,registers;uint8_t used;} real_callbacks[W16_RM_CALLBACKS_MAX];
    uint32_t protected_vectors[256],real_vectors[256];
    struct {uint32_t base,bytes,token;} linear[W16_GLOBAL_BLOCKS_MAX];
    uint32_t linear_sequence;
    struct w16_winmem winmem;
    /* fx-inst-win16: WIN87EM helper code (win87em.c) and the emulator state
     * Wine 10.0 dlls/win87em.dll16/win87em.c keeps in statics. */
    uint16_t fpu_code;
    uint16_t fpu_ref,fpu_cw1,fpu_cw2,fpu_sw2,fpu_int02;
    /* fx-bc-w16c: DPMI 0007h/0008h/0009h parameters a client set while the
     * descriptor they form is outside this process's window (base 0, an
     * unset limit): kept here, the LDT entry not present, until a later
     * call makes the descriptor valid. */
    struct {uint32_t low,high;uint8_t used;} deferred[W16_LDT_CAPACITY];
    /* fx-bc-w16c round 2: flat-thunk connections (ThunkConnect16 SL01 data
     * of a 16-bit DLL, the paired 32-bit DLL and its target table). */
    struct {uint32_t sl16,targets,module32;char dll16[W16_MODULE_NAME],dll32[128];uint8_t used,loading;} flat[W16_FLAT_THUNKS];
    struct {uint32_t td32,module32;uint16_t slot;uint8_t used;} ls[W16_FLAT_THUNKS];
    struct {uint32_t module,uses,pending;} native_libraries[W16_NATIVE_LIBRARIES];
    struct {uint32_t module,address;} native_procs[W16_NATIVE_PROCS];
    /* fx-bc-w16c round 3: MapLS aliases (Wine selector.c: one 64 KiB data
     * selector per base, reference counted, kept for reuse until the host
     * ends). */
    struct {uint32_t base;uint16_t selector,count;} maps[W16_MAPLS_MAX];
    /* fx-pointprint c28: the print jobs GDI.240-247 opened (OpenJob...) and the spooler they go to. */
    const struct w16_spool_ops *spool;
    void *spool_cookie;
    struct {int32_t id;uint16_t dc;uint8_t used,pages;} jobs[W16_PRINT_JOBS];
    struct {volatile const int *cancel;uint16_t dc;uint8_t used;const void *printer;} print_dcs[W16_PRINT_DCS];   /* c31: printer = its struct w16prn */
    struct {uint16_t selector;uint8_t used,big;} print_fonts[W16_PRINT_FONTS];
    /* fx-pointprint c30: TrueType fonts the engine realized (ttengine.c): the block's selector, the logical font and the
     * rotation of EngineSetFontContext. */
    /* c32: engine (realized by a driver: a 211-byte FONTINFO, the widths of characters 32-255 kept here), font its address */
    /* fx-pointprint c34: glyph_mode (FONTINFO byte 33h bit 2: the driver takes glyph indices), glyphs (the font's glyph count),
     * break_glyph (the space's glyph), default_width (the default character 1Fh's advance); widths: characters 32-255. */
    struct {uint16_t selector;int16_t rotation;uint8_t used,engine,glyph_mode,logfont[50];uint32_t font;uint16_t widths[224],glyphs,break_glyph,default_width;} tt_fonts[W16_PRINT_FONTS];
    uint8_t tt_last;                    /* c31: slot + 1 of the engine font realized last, 0 none (GetFontData without a known DC) */
    /* fx-pointprint c31: the printer data of GDI.281/282 (prndrv.h, prndata.c); null: every call answers
     * ERROR_INVALID_PRINTER_NAME. */
    struct w16_printer_data *printer_data;
    /* fx-win16beta round 2: TOOLHELP.DLL's registrations (toolhelp16.inc), in registration order. Windows keeps one
     * notification and one interrupt callback per task (Microsoft KB Q99671; InterruptUnRegister takes only the task),
     * so W16_TASKS_MAX entries hold every registration this group can make. toolhelp_return is the code the callbacks
     * return to (INT F0h), toolhelp_stack the stack of a low-stack fault; last_task/switch_from/switch_pending carry a task
     * switch to NFY_TASKOUT/NFY_TASKIN; notified marks a module whose NFY_LOADSEG went out. */
    struct {uint32_t callback;uint16_t task,flags;} notify[W16_TASKS_MAX],interrupts[W16_TASKS_MAX];
    uint8_t notify_count,interrupt_count,switch_pending;
    uint16_t toolhelp_return,toolhelp_stack,last_task,switch_from,interrupt_serial;
    uint8_t notified[W16_MODULES_MAX];
};
/* fx-bc-w16c round 3: a 32->16 flat-thunk call (KERNEL32 QT_Thunk and
 * FT_Thunk, Wine 10.0 krnl386.exe16/thunk.c). args is the linear address of
 * the argument block on the 32-bit stack (bytes long, at most
 * W16_CALL16_BYTES); bit n of map marks the DWORD at args+2n as a flat
 * pointer into the block (FT_Thunk), passed as a 16:16 pointer to its copy
 * on the 16-bit stack. eax..edi are loaded for the callee; eax, ecx, edx
 * and popped (argument bytes the callee removed) come back. copy_back
 * returns the block from the 16-bit stack after the call (FT_Thunk).
 * fx-followups1 (Wine 10.0 krnl386.exe16/thunk.c Common32ThkLS and
 * OT_32ThkLSF, which clean the caller's frame from the 16-bit EBX and ESP):
 * ebx and esp come back as well, esp being the callee's SP (an offset in
 * its stack segment) when it returned, so esp - the block's SP is popped.
 * W16_CALL_LONG_RETURN: the callee returns with a 0x66 far return (the
 * "8 byte return address for use with 0x66 lret" of Common32ThkLS): the
 * host pushes a 32-bit offset and a 32-bit selector slot instead of the
 * 16-bit far pair. */
#define W16_CALL_LONG_RETURN 1u
struct w16_call16 {
    uint32_t target, args, bytes, map;
    uint32_t eax, ebx, ecx, edx, esi, edi;
    uint32_t popped, copy_back;
    uint32_t esp, flags;
};
uint32_t w16_host_call16(struct w16_host *, struct w16_call16 *);
uint32_t w16_host_map_ls(struct w16_host *, uint32_t);
void w16_host_unmap_ls(struct w16_host *, uint32_t);
uint32_t w16_host_map_sl(struct w16_host *, uint32_t);
uint32_t w16_host_init(struct w16_host *, const struct w16_host_ops *, void *,
    const struct w16_memory_ops *, void *, const struct w16_ldt_ops *, void *,
    const struct w16_run_ops *, void *, w16_open_fn, void *);
int w16_host_destroy(struct w16_host *, int);
/* fx-inst-win16 (run.c): runs a self-loading module's BootApp and
 * LoadAppSeg (Wine 10.0 NE_LoadAllSegments) on task i, then makes it READY. */
uint32_t w16_host_selfload(struct w16_host *, unsigned, unsigned);
uint32_t w16_host_task_entry(struct w16_host *, unsigned);
int32_t w16_host_open_module(struct w16_host *, unsigned, unsigned);
uint32_t w16_host_task(struct w16_host *, const uint8_t *, uint32_t, const char *,
                       const char *, const char *, uint16_t, unsigned *);
uint32_t w16_host_execute(struct w16_host *, unsigned);
void w16_host_retire_module(void *, uint32_t);
int w16_host_enter(struct w16_host *, unsigned);
void w16_host_leave(struct w16_host *);
void w16_host_yield(struct w16_host *, uint16_t);
int w16_host_poll(struct w16_host *);
void w16_host_before_wait(struct w16_host *, uint32_t *);
void w16_host_after_wait(struct w16_host *, uint32_t);
int w16_host_native_enter(struct w16_host *);
void w16_host_native_leave(struct w16_host *,int);
uint32_t w16_host_compat_flags(struct w16_host *, const char *);
int w16_host_callback(void *, struct w16_task *, const struct w16_callback_frame *, uint32_t *);
/* Used by USE32 extenders: full-width code/stack, independent CS.D and SS.B. */
uint32_t w16_host_call32(struct w16_host *, unsigned, struct w16_address32,
                        const uint32_t *, unsigned, uint32_t *);
uint32_t w16_host_event(struct w16_host *, unsigned, int *);
/* KERNEL32 ThunkConnect32 of a paired 32-bit DLL loaded in this process
 * (linear addresses of its ThunkData32 and of its thunk-data name). */
uint32_t w16_host_thunk_connect32(struct w16_host *, uint32_t, uint32_t, const char *, const char *, uint32_t, uint32_t);
uint32_t w16_host_release_module(struct w16_host *,unsigned,unsigned);
/* fx-is5win16 (run.c): the first builtin import an NE image cannot bind. */
uint32_t w16_host_missing_import(struct w16_host *,const uint8_t *,uint32_t,char *,unsigned);
uint32_t w16_host_lz(struct w16_host *,unsigned,unsigned,const uint32_t *);
void w16_host_lz_close_task(struct w16_host *,unsigned);
void w16_host_lz_destroy(struct w16_host *);
int32_t w16_host_openfile(struct w16_host *,unsigned,uint32_t,uint32_t,unsigned);
/* fx-is5win16 (search.c, files.c): the Windows 3.1 search order for a name without a
 * path (current directory, Windows, system, the task's directory, PATH). */
typedef int (*w16_probe_fn)(void *,const char *,char *,uint32_t);
uint32_t w16_search(const char *,const char *,const char *,const char *,const char *,const char *,
                    w16_probe_fn,void *,char *,uint32_t);
void w16_host_search_context(struct w16_host *,unsigned,char *,char *,const char **,const char **);
/* fx-pointprint c28 (tasks.c, run.c): the printer-driver host's own task. Windows 9x runs a printer driver's DDI on the
 * thread that called GDI (the application, or the spooler playing an enhanced metafile: Windows 98 Resource Kit, ch. 11,
 * "Enhanced Metafile Spooling"); a service task gives that thread a Win16 context (TDB, PSP, a 16-bit stack) without a
 * program module. It is entered at creation (the caller holds the Win16 token) and left by w16_host_service_end. */
uint32_t w16_host_service_task(struct w16_host *,uint32_t stack_bytes,unsigned *task);
void w16_host_service_end(struct w16_host *,unsigned task);
/* fx-win16beta round 2: TOOLHELP forgets the notification and interrupt callbacks a task registered (it ends). */
void w16_host_toolhelp_forget(struct w16_host *,uint16_t task);
/* KERNEL.LoadLibrary/FreeLibrary of a module for `task` (its LibEntry and WEP run on that task); the module is found
 * through the loader's open callback (the Windows 3.1 search order). slot receives the loader slot. */
uint32_t w16_host_load_library(struct w16_host *,unsigned task,const char *path,uint32_t *slot);
uint32_t w16_host_free_library(struct w16_host *,unsigned task,uint32_t slot);
uint32_t w16_host_driver_load(struct w16_host *,const char *file,uint16_t *module,uint32_t *proc);
uint32_t w16_host_driver_free(struct w16_host *,uint16_t module);
/* A far call from the host to a 16-bit procedure on `task`'s stack (GDI calling a driver entry): block holds the Pascal
 * argument bytes as they lie on the stack (the last argument first), bytes even and at most W16_CALL16_BYTES. dx_ax
 * receives DX:AX. Errors: 5 (not the current task), 87 (bad target/block), 487 (stack), 1460 (the callee escaped). A guest
 * fault ends the host as any task fault does (h->dying). */
uint32_t w16_host_far_call(struct w16_host *,unsigned task,uint32_t target,const uint8_t *block,uint32_t bytes,uint32_t *dx_ax);
/* fx-pointprint c29 (run.c): the host view of `bytes` guest bytes at the 16:16 address `far` (through the LDT, the window and
 * the probe; a huge block's later tiles are reached by their own selectors), or 0. */
uint8_t *w16_host_pointer(struct w16_host *,uint32_t far,uint32_t bytes,int write);
/* fx-pointprint c32 (run.c): the same for a 16:32 address (a selector and a 32-bit offset, checked against the selector's
 * limit: the first selector of a huge block spans the block), as the 32-bit code of Windows 9x's DIB engine addresses it. */
uint8_t *w16_host_pointer32(struct w16_host *,uint16_t selector,uint32_t offset,uint32_t bytes,int write);
/* fx-pointprint c32 (dibeng.c): the builtin DIBENG module, CiukiOS's DIB engine (DIB_BitBlt 1 ... CreateDIBPDevice 300,
 * DIB_RealizeObjectExt 400 ...); raw holds the Pascal argument bytes, *value is DX:AX. */
uint32_t w16_dibeng(struct w16_host *,unsigned task,unsigned ordinal,const uint8_t *raw,unsigned bytes,uint32_t *value);
/* fx-pointprint c29 (brute.c): GDI's services to printer drivers, the brute functions dmBitBlt GDI.201 ... dmGetCharWidth 215
 * and QueryAbort 155. raw holds the Pascal argument bytes (the last argument first); *value is DX:AX. */
uint32_t w16_brute(struct w16_host *,unsigned task,unsigned ordinal,const uint8_t *raw,unsigned bytes,uint32_t *value);
#endif
