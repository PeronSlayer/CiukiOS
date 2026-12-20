/* Private Win16 host bridge interface, not a kernel/wire ABI.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_WIN16_UI_INTERNAL_H
#define CIUKI_WIN16_UI_INTERNAL_H
#include "records.h"
#include <stddef.h>
#include <w32/controls.h>

enum w16ui_handle_kind {
    W16UI_WINDOW = 1, W16UI_MENU, W16UI_DC, W16UI_GDI, W16UI_INSTANCE,
    W16UI_ICON, W16UI_CURSOR, W16UI_TASK, W16UI_GLOBAL,
    W16UI_WAVEOUT, W16UI_WAVEIN, W16UI_MIDIOUT, W16UI_MM_TIMER, W16UI_MMIO, W16UI_MIDIIN
};
enum w16ui_class {
    W16UI_UNKNOWN, W16UI_SCALAR, W16UI_HANDLE, W16UI_REPACK,
    W16UI_POINTER, W16UI_RETAINED, W16UI_CALLBACK, W16UI_TRANSFER,
    W16UI_DROP, W16UI_PRIVATE
};
enum w16ui_record {
    W16UI_POINT, W16UI_RECT, W16UI_MSG, W16UI_WNDCLASS, W16UI_CREATE,
    W16UI_PAINT, W16UI_WINDOWPOS, W16UI_DRAWITEM, W16UI_MEASUREITEM,
    W16UI_DELETEITEM, W16UI_COMPAREITEM, W16UI_MINMAX, W16UI_MDICREATE
};
enum w16ui_control {
    W16UI_BUTTON, W16UI_STATIC, W16UI_EDIT, W16UI_LISTBOX, W16UI_COMBOBOX,
    W16UI_SCROLLBAR, W16UI_COMBOLBOX,
    W16UI_CONTROLS
};
/* fx-pointprint c34: W16UI_PROC_HELP, a Win16 MSGBOXCALLBACK (void CALLBACK MsgBoxCallback(LPHELPINFO), FAR PASCAL)
 * entered from USER32's message box with a native HELPINFO (procedures.c w16ui_help16). */
enum w16ui_procedure_kind { W16UI_PROC_WINDOW, W16UI_PROC_DIALOG, W16UI_PROC_TIMER, W16UI_PROC_WORDBREAK, W16UI_PROC_ABORT,
                            W16UI_PROC_HELP };
/* win16fix: W16UI_DEPTH bounds nested 32->16 callback levels (window, dialog,
 * timer and word-break procedures entered from native USER), the contract's
 * 32 levels per task (win16-subsystem-contract.md "Bounds"), counted in
 * w16ui.callback_depth. A level past it is not delivered and its sender gets
 * 0, as Wine 10.0 dlls/win32u/message.c dispatch_win_proc_params does past
 * MAX_WINPROC_RECURSION; it never ends the group. The 16->32 API scopes of
 * one level (the export, its SendMessage/DefWindowProc, the callback entry)
 * are counted in w16ui.depth against W16UI_SCOPES only, a runaway guard that
 * a bounded callback depth cannot reach. Before, the scopes were counted
 * against W16UI_DEPTH: an original window procedure nesting through
 * DefWindowProc (InstallShield's LgoBitmapCls under a mouse burst, upd12f)
 * stopped after 20 levels, well inside the 32 callback levels, with the fatal
 * win16-callback-depth. */
enum { W16UI_HANDLES = 2048, W16UI_CALLBACKS = 512, W16UI_DEPTH = 32,
       W16UI_SCOPES = 4 * W16UI_DEPTH + 16,
       W16UI_COPY_LIMIT = 65536, W16UI_INVALID_HANDLE = 6,
       W16UI_BAD_POINTER = 487, W16UI_SYNC_ONLY = 1159,
       W16UI_UNSUPPORTED = 50, W16UI_NO_MEMORY = 8 };

struct w16ui_handle {
    uintptr_t native;
    uint32_t owner;
    uint16_t kind;
    uint16_t used;
    uint8_t win16;
    uint32_t forgotten;     /* fx-inst-win16: order in which a used==2 entry was retired (0 = oldest) */
};
struct w16ui_callback {
    uint32_t farproc;
    uintptr_t native;
    uint32_t owner;
    uint16_t instance;
    uint16_t used;
    uint16_t procedure_kind;
};
struct w16ui_message;
struct w16ui_call;
enum { W16UI_TRANSFERS = 128, W16UI_TRANSFER_LIMIT = 4u<<20 };
struct w16ui_transfer {
    uintptr_t native, sender, receiver;
    uint16_t guest, item, message;
    uint8_t live, origin, flags, remote;
    /* fx-hostfix round 2: the order of creation (dde_serial when recorded). */
    uint32_t serial;
    /* CF_METAFILEPICT nested ownership follows the outer DDE block. */
    uintptr_t native_pict;
    uint32_t native_mf;
    uint16_t guest_pict,guest_mf;
};
struct w16ui;
struct w16ui_dialog_state {
    struct w16ui_dialog_state *previous;
    uint32_t guest;
    void *native;
    int (*sync)(struct w16ui *,struct w16ui_dialog_state *,int);
    struct w16ui_dialog_state *next_retained;
    uintptr_t window;
};
struct w16ui_resource_scope {
    struct w16ui_resource_scope *previous;
    const uint8_t *bytes;
    uint32_t size;
};
/* read/write validate selectors, limits AND page permissions each time.
 * Allocations never expose a host pointer to a guest. Callback create must
 * produce an executable ANSI thunk on the task's owning worker. A NULL hook
 * is a named failure, never a fake-success implementation. The runtime
 * supplies these hooks over P9; temporary buffers stay live across reentry. */
struct w16ui_dos_regs { uint16_t ax, bx, cx, dx, si, di, ds, es, flags; };   /* fx-win16beta: one INT 21h frame */
struct w16ui_ops {
    int (*read)(void *, uint32_t, void *, uint32_t);
    int (*write)(void *, uint32_t, const void *, uint32_t);
    void *(*allocate)(void *, uint32_t);
    void (*release)(void *, void *);
    int (*callback)(void *, uint32_t, uint16_t, uintptr_t *);
    void (*revoke)(void *, uintptr_t);
    void (*diagnostic)(void *, const char *, uint32_t);
    uint32_t (*window_style)(void *, uintptr_t);
    uintptr_t (*resolve)(void *, const char *, const char *);
    int (*stub16)(void *, uintptr_t, uint32_t *);
    void (*free_stub16)(void *, uint32_t);
    void (*yield)(void *);
    int (*control_text_length)(void *, uintptr_t, unsigned, unsigned);
    int (*queue_size)(void *, unsigned);
    int (*temporary)(void *, uint32_t, uint32_t *);
    void (*free_temporary)(void *, uint32_t);
    int (*enter16)(void *, uint32_t, uint16_t, const struct w16ui_message *, uint32_t *);
    int (*resource)(void *, uint16_t, uint16_t, uint32_t, const uint8_t **, uint32_t *);
    int (*identity32)(void *, unsigned, uint16_t, uintptr_t *);
    int (*identity16)(void *, unsigned, uintptr_t, uint16_t *);
    /* Huge buffers are validated against ONE allocated selector run. */
    int (*huge_read)(void *, uint32_t, void *, uint32_t);
    int (*huge_write)(void *, uint32_t, const void *, uint32_t);
    int (*edit_handle)(void *, uintptr_t, int, uint16_t *);
    int (*transfer)(void *, struct w16ui_call *, struct w16ui_message *, int);
    int (*toolhelp)(void *, unsigned, const uint32_t *, uint32_t *);
    int (*file_resource)(void *,const char *,unsigned,unsigned,const uint8_t **,uint32_t *);
    uint32_t (*extent)(void *,uint32_t);
    int (*global_lock)(void *,uint16_t,uint32_t *,uint32_t *);
    void (*global_unlock)(void *,uint16_t);
    int (*callback_typed)(void *,uint32_t,uint16_t,unsigned,uintptr_t *);
    int (*enter16_typed)(void *,uint32_t,uint16_t,unsigned,const struct w16ui_message *,uint32_t *);
    int (*kernel)(void *,unsigned,const uint32_t *,uint32_t *);
    /* Custom Pascal words in source push order, for non-window callbacks. */
    int (*invoke_words)(void *,uint32_t,uint16_t,const uint16_t *,unsigned,unsigned,uint32_t *);
    int (*post_allowed)(void *,uintptr_t);
    /* Wakes the owning runtime worker; it must call multimedia_poll under
     * the group token before returning to RUN. Never enters guest code here. */
    int (*wake16)(void *,uint16_t);
    int (*file_image)(void *,const char *,const uint8_t **,uint32_t *);
    int (*escaping)(void *);
    int (*named_resource)(void *,uint16_t,const char *,uint32_t,const uint8_t **,uint32_t *);
    int (*poll)(void *);
    /* fx-inst-win16: whether INSTANCE is the instance or module handle of a loaded library (DLL). */
    int (*library_instance)(void *,uint16_t);
    /* fx-win16beta: INT 21h for the calling task on its own DOS session (the current directories, search handles
     * and name space its _lopen and DOS3Call use); 1 when the call ran (CF in flags), 0 when it could not. */
    int (*task_dos)(void *,struct w16ui_dos_regs *);
    /* fx-win16beta: the calling task's DOS environment block (KERNEL.GetDOSEnvironment), 0 for none. */
    uint32_t (*task_environment)(void *);
    /* fx-win16beta: the 16-bit entry (the stub GetProcAddress gives) of a builtin module's export, for the OLECLI
     * object vtable; 1 with *far set, 0 when the module or ordinal is not builtin. */
    int (*builtin_proc)(void *,const char *,uint16_t,uint32_t *);
    /* fx-win16beta: USER.OpenDriver's LoadLibrary16 + GetProcAddress16("DRIVERPROC") on the calling task, the driver
     * list owning the module use: 0 with *module and *proc set, else a load error (127: no DRIVERPROC). driver_free is
     * CloseDriver's FreeLibrary16 of that use. */
    uint32_t (*driver_load)(void *,const char *,uint16_t *,uint32_t *);
    uint32_t (*driver_free)(void *,uint16_t);
};
#define W16UI_WAKE_MESSAGE 0x7ff0u
#define W16UI_WAKE_PARAM 0x57313601u
struct w16ui {
    struct {char name[256],menu[256];uint16_t atom,instance,menu_id;uint32_t menu_far;} class_menus[64];   /* menu_far: fx-win16beta GCL_MENUNAME */
    /* fx-inst-win16 round 3: the string-named classes a guest module registered, to unregister a library's when it is
     * freed (Windows frees a module's window classes with it; a native class of instance 0 would otherwise outlive the
     * library and make the next load of the same DLL fail RegisterClass in its LibMain: OC25.DLL's AfxWnd). */
    struct {char name[64];uint16_t instance;uintptr_t native;uint8_t used;} owned_classes[64];
    /* fx-bc-w16c round 4: DDE/drop block ledger (dde.c). */
    struct w16ui_transfer transfers[W16UI_TRANSFERS];
    int dde_fresh,dde_ack,dde_dispatch;
    unsigned dde_ack_status;
    /* fx-hostfix round 2: the serial of the last transfer recorded. */
    uint32_t dde_serial;
    /* 16-bit clipboard blocks owned by the clipboard (transfer.c). */
    struct {uintptr_t native;uint16_t format,guest;uint8_t live;} clipboard[32];
    uint32_t clipboard_sequence;
    uint8_t clipboard_sequence_valid;
    struct w16ui_ops ops;
    void *opaque;
    struct w16ui_handle handles[W16UI_HANDLES];
    struct w16ui_callback callbacks[W16UI_CALLBACKS];
    uintptr_t controls[W16UI_CONTROLS];
    uint32_t owner;
    uint32_t forgotten_next;   /* fx-inst-win16: next retirement number of the handle table */
    uint32_t group_handles;
    uint32_t error;
    uint32_t depth;
    uint32_t callback_depth;   /* win16fix: nested 32->16 callback levels (W16UI_DEPTH) */
    uint32_t dying;
    uint32_t copies;
    const char *reason;
    struct w16ui_dialog_state *dialog;
    struct w16ui_resource_scope *resource_scope;
    struct w16ui_multimedia *multimedia;
    struct w16ui_mmio *mmio;
    struct w16ui_dialog_state *retained_dialogs;
};
struct w16ui_message {
    uint16_t hwnd;
    uint16_t message;
    uint16_t wparam;
    uint32_t lparam;
};
struct w16ui_call {
    HWND hwnd;
    UINT message;
    WPARAM wparam;
    LPARAM lparam;
};
struct w16ui_export {
    const char *module;
    const char *name;
    const char *arguments;
    uint16_t ordinal;
    uint16_t stack_bytes;
    char result;
    const char *backend;
};
/* Exactly one begin/finish per synchronous call, also on backend failure.
 * Caller-owned scope allows nested callbacks without shared scratch data. */
struct w16ui_scope {
    struct w16ui_call call;
    struct w16ui_message original;
    void *blocks[16];
    uint32_t block_count;
    uint32_t copied;
    uint32_t copy_limit;
    uint32_t copy_far;
    uint32_t copy_bytes;
    uint32_t record;
    uint32_t active;
    uint32_t result_kind;
    uint32_t nccalc_pos;
    void *primary;
    struct {uintptr_t handle;uint8_t *bytes;uint32_t size;} native_globals[2];
    uint32_t native_global_count;
    uintptr_t native_global_unlock;
    uintptr_t native_global_free;
    uint32_t declined;   /* win16fix: a message a 16-bit caller cannot deliver; the call returns 0 */
};
void w16ui_init(struct w16ui *, const struct w16ui_ops *, void *, uint32_t);
int w16ui_fail(struct w16ui *, uint32_t, const char *);
uint8_t w16ui_ansi(uint16_t);
int w16ui_handle32(struct w16ui *, unsigned, uint16_t, uintptr_t *);
int w16ui_handle16(struct w16ui *, unsigned, uintptr_t, uint16_t *);
int w16ui_window32(struct w16ui *, uint16_t, uintptr_t *);
int w16ui_forget(struct w16ui *, unsigned, uint16_t);
int w16ui_callback32(struct w16ui *, uint32_t, uint16_t, uintptr_t *);
int w16ui_callback32_as(struct w16ui *,uint32_t,uint16_t,unsigned,uintptr_t *);
int w16ui_callback_known(struct w16ui *,uint32_t,uintptr_t *);   /* fx-accmisc: lookup only, no relay made */
int w16ui_callback16(struct w16ui *, uintptr_t, uint32_t *);
void w16ui_shutdown(struct w16ui *);
void w16ui_classes_release(struct w16ui *,uint16_t);
unsigned w16ui_message_class(uint16_t);
uint16_t w16ui_control32(const struct w16ui *, uintptr_t, uint16_t);
uint16_t w16ui_control16(uint16_t);
uint32_t w16ui_record_size16(unsigned);
uint32_t w16ui_record_size32(unsigned);
int w16ui_record32(struct w16ui *, unsigned, const void *, void *);
int w16ui_record16(struct w16ui *, unsigned, const void *, void *);
int w16ui_begin(struct w16ui *, struct w16ui_scope *, const struct w16ui_message *, uintptr_t, int);
int w16ui_finish(struct w16ui *, struct w16ui_scope *, intptr_t, uint32_t *);
void w16ui_cancel(struct w16ui *, struct w16ui_scope *);
int w16ui_send(struct w16ui *, const struct w16ui_message *, WNDPROC, int, uint32_t *);
int w16ui_dispatch(struct w16ui *, const struct w16_msg *, uint32_t *);
int w16ui_bind_controls(struct w16ui *);
int w16ui_pack16(struct w16ui *, const struct w16ui_call *, struct w16ui_message *);
int w16ui_deliverable16(unsigned);
int w16ui_call16(struct w16ui *, uint32_t, uint16_t, const struct w16ui_call *, intptr_t *);
int w16ui_call16_as(struct w16ui *,uint32_t,uint16_t,unsigned,const struct w16ui_call *,intptr_t *);
void *w16ui_scope_block(struct w16ui *, struct w16ui_scope *, uint32_t);
void *w16ui_scope_string(struct w16ui *, struct w16ui_scope *, uint32_t, int);
const struct w16ui_export *w16ui_exports(uint32_t *);
const struct w16ui_export *w16ui_find_export(const char *, unsigned, const char *);
int w16ui_export_call(struct w16ui *, const struct w16ui_export *, uint32_t, uint32_t *);
int w16ui_special(struct w16ui *, const struct w16ui_export *, const uint32_t *, struct w16ui_scope *, uintptr_t *);
int w16ui_resource_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_gdi_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_gdi_extra(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
/* fx-inst-win16 (inst16.c): DDEML and the installer USER/GDI exports. */
int w16ui_inst16_owned(const struct w16ui_export *);
int w16ui_inst16_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
void w16ui_inst16_shutdown(struct w16ui *);
/* fx-inst-win16 (instwin16b lane, inst16.c): Setup Toolkit / ACME USER and GDI exports. */
int w16ui_inst16b_owned(const struct w16ui_export *);
int w16ui_inst16b_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
extern void (*w16ui_inst16_shutdown_hook)(struct w16ui *);
int w16ui_dialog_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_print_export(struct w16ui *,uint32_t,struct w16ui_scope *,uintptr_t *);
int w16ui_find_dialog(struct w16ui *,unsigned,uint32_t,uintptr_t *);
int w16ui_modeless_collect(struct w16ui *);
int w16ui_modeless_stop(struct w16ui *);
int w16ui_version_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_image_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_kernel_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_shell_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_multimedia_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_multimedia_poll(struct w16ui *);
/* Stop/reset producers, then call release only after the runtime has joined
 * native workers. Late native entries must still see the revoked ledger. */
int w16ui_multimedia_stop(struct w16ui *);
int w16ui_multimedia_release(struct w16ui *);
int w16ui_multimedia_retire_task(struct w16ui *,uint16_t);
int w16ui_multimedia_extra(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_mmio_stop(struct w16ui *);
int w16ui_mmio_retire_task(struct w16ui *,uint16_t);
int w16ui_read(struct w16ui *,uint32_t,void *,uint32_t);
int w16ui_write(struct w16ui *,uint32_t,const void *,uint32_t);
int w16ui_read_huge(struct w16ui *,uint32_t,void *,uint32_t);
int w16ui_write_huge(struct w16ui *,uint32_t,const void *,uint32_t);
int w16ui_version_query(const uint8_t *,uint32_t,const char *,uint32_t *,uint16_t *);
int w16ui_version_ansi(const uint8_t *,uint32_t,uint8_t *,uint32_t,uint32_t *);
int w16ui_ne_resource(const uint8_t *,uint32_t,unsigned,unsigned,const uint8_t **,uint32_t *);
int w16ui_dialog_template(const uint8_t *,uint32_t,uint8_t *,uint32_t,uint32_t *);
int w16ui_module_image32(struct w16ui *,uint16_t module,uint32_t name,unsigned type,uintptr_t *native);   /* c33: images.c */
int w16ui_help16(struct w16ui *,uint32_t proc,uint16_t instance,const HELPINFO *);   /* c34: procedures.c */
/* fx-pointprint c35 (records.c): the 18-byte Win16 HELPINFO of WM_HELP and of MSGBOXCALLBACK, both directions. */
enum { W16UI_HELPINFO16 = 18 };
int w16ui_helpinfo16(struct w16ui *,const HELPINFO *,uint8_t guest[W16UI_HELPINFO16]);
int w16ui_helpinfo32(struct w16ui *,const uint8_t guest[W16UI_HELPINFO16],HELPINFO *);
int w16ui_menu_template(const uint8_t *,uint32_t,uint8_t *,uint32_t,uint32_t *);
int w16ui_template_handle(struct w16ui *,struct w16ui_scope *,uint16_t,uint32_t,int,uintptr_t *);
int w16ui_get_message(struct w16ui *, uint32_t, uint16_t, uint16_t, uint16_t, unsigned, int, void (*)(void *), int *);
int w16ui_wsprintf(struct w16ui *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_dde32(struct w16ui *,const struct w16ui_message *,struct w16ui_call *,int);
void w16ui_dde_posted(struct w16ui *,const struct w16ui_call *,int);
void w16ui_dde_guest_freed(struct w16ui *,uint16_t);
int w16ui_drop_to16(struct w16ui *,uintptr_t,uint16_t *);
int w16ui_drop_to32(struct w16ui *,uint16_t,uintptr_t *);
int w16ui_block_to32(struct w16ui *,uint16_t,unsigned,uintptr_t *);
int w16ui_block_to16(struct w16ui *,uintptr_t,unsigned,uint16_t *);
int w16ui_guest_alloc(struct w16ui *,unsigned,const void *,uint32_t,uint16_t *);
void w16ui_native_free(struct w16ui *,uintptr_t);
void w16ui_guest_free(struct w16ui *,uint16_t);
uint32_t w16ui_native_size(struct w16ui *,uintptr_t);
int w16ui_transfer_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_transfer_owned(const struct w16ui_export *);
/* fx-is5win16 (compat31.c): Windows 3.1 setup-stub USER/GDI exports. */
int w16ui_compat_owned(const struct w16ui_export *);
int w16ui_win98_owned(const struct w16ui_export *);   /* fx-win16beta: win98api.c */
int w16ui_win98_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_win31_owned(const struct w16ui_export *);   /* fx-win16beta: win31api.c */
int w16ui_comm_owned(const struct w16ui_export *);    /* fx-win16beta: comm16.c, USER.200-215/245 */
int w16ui_comm_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_comm_poll(struct w16ui *);
void w16ui_comm_shutdown(struct w16ui *);
extern void (*w16ui_comm_shutdown_hook)(struct w16ui *);
extern int (*w16ui_comm_poll_hook)(struct w16ui *);
int w16ui_win31_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
void w16ui_win31_shutdown(struct w16ui *);   /* fx-win16beta round 2: the installable-driver list's storage */
extern void (*w16ui_win31_shutdown_hook)(struct w16ui *);   /* set by win31api.c when the list holds storage */
/* fx-win16beta: DefWindowProc's WM_QUERYDROPOBJECT/WM_DROPOBJECT answers (win31api.c, used by DefWindowProc16). */
int w16ui_drag_default(struct w16ui *,uintptr_t,unsigned,uint32_t *);
int w16ui_module_string(struct w16ui *,uint16_t,unsigned,char *,unsigned);   /* special.c: LoadString16 into a host buffer */
void w16ui_win98_shutdown(struct w16ui *);
extern void (*w16ui_win98_shutdown_hook)(struct w16ui *);
int w16ui_ole1_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);   /* fx-win16beta: ole1.c */
void w16ui_ole1_shutdown(struct w16ui *);
extern void (*w16ui_ole1_shutdown_hook)(struct w16ui *);
int w16ui_registry16(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_compat_export(struct w16ui *,const struct w16ui_export *,const uint32_t *,struct w16ui_scope *,uintptr_t *);
int w16ui_dde16(struct w16ui *,const struct w16ui_call *,struct w16ui_message *);
/* bound: dde_serial right after the callback converted the message (callback.c). */
void w16ui_dde_finish(struct w16ui *,const struct w16ui_call *,uint32_t bound);
void w16ui_dde_shutdown(struct w16ui *);
void w16ui_dde_dequeue(struct w16ui *,const struct w16ui_call *);
#endif
