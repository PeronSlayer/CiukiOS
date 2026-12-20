/* UI bindings over the frozen f5-19b runtime. Private host interface.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_WIN16_UI_RUNTIME_BINDING_H
#define CIUKI_WIN16_UI_RUNTIME_BINDING_H
#include <rt16.h>
#include "runtime_adapter.h"
struct w16ui_binding {
    struct w16ui *ui;
    struct w16_selector_manager *selectors;
    struct w16_global_heap *globals;
    struct w16_local_heap *local;
    struct w16_loader *loader;
    struct w16_stub_table *stubs;
    struct w16_task *tasks;
    uint32_t task_count;
    struct w16_task *current;
    /* KERNEL.GetVersion answer forced by a fixture (instwin16: an installer whose own gate refuses Windows 9x);
     * 0 keeps the Windows 98 answer and the WIN.INI [Compatibility] rule of KERNEL.3. */
    uint32_t get_version;
    /* Probe actual page permissions. Required even when mem.pointer succeeds. */
    int (*probe)(void *,uint32_t,uint32_t,int);
    void *probe_cookie;
    /* Worker entry and token/wait services are owned by the runtime RUN loop. */
    int (*invoke)(void *,struct w16_task *,const struct w16_callback_frame *,uint32_t *);
    void *invoke_cookie;
    /* Authoritative queue counts from the owning native task's queue. */
    int (*queue_count)(void *,uint16_t,uint32_t *);
    void *queue_cookie;
    uint16_t queue_capacity[W16_TASKS_MAX];
    struct {uintptr_t window;uint16_t handle,selector;uint8_t owned;} edits[128];
    uint8_t *procedure_code;
    uint16_t procedure_count;
    uint16_t native_count;
    struct {uint32_t procedure;uint16_t instance;uint8_t live,kind;} procedures[W16_PROC_THUNKS_MAX];
    struct w16_export native_exports[W16_PROC_THUNKS_MAX];
    uintptr_t native_procedures[W16_PROC_THUNKS_MAX];
    uint32_t native_threads[W16_TASKS_MAX];
    uint32_t discard_notify[W16_TASKS_MAX];   /* fx-win16beta: KERNEL.GlobalNotify procedure of each task */
    /* Native thunk bodies run without the Win16 token. Callback relays
     * acquire it before touching shared UI/runtime state. */
    int (*native_enter)(void *);
    void (*native_leave)(void *,int);
    /* fx-win16beta: the task's DOS session (INT 21h) and DOS environment block, owned by the runtime. */
    int (*dos)(void *,struct w16_task *,struct w16ui_dos_regs *);
    uint32_t (*environment)(void *,struct w16_task *);
    void *dos_cookie;
    /* fx-win16beta: a builtin export's 16-bit entry (ops.builtin_proc), dos_cookie its argument. */
    int (*builtin_proc)(void *,const char *,uint16_t,uint32_t *);
    /* fx-win16beta: an installable driver's module and DRIVERPROC (ops.driver_load/driver_free), dos_cookie their argument. */
    uint32_t (*driver_load)(void *,const char *,uint16_t *,uint32_t *);
    uint32_t (*driver_free)(void *,uint16_t);
};
/* Installs selector/global/local/resource/identity adapters into an existing
 * context; leaves its native resolver, thunk allocator and token hooks intact. */
int w16ui_runtime_bind(struct w16ui_binding *,struct w16ui *);
void w16ui_runtime_unbind(struct w16ui_binding *);
int w16ui_runtime_post_allowed(struct w16ui_binding *,uint16_t,uint32_t);
int w16ui_runtime_toolhelp(void *,unsigned,const uint32_t *,uint32_t *);
int w16ui_runtime_kernel(void *,unsigned,const uint32_t *,uint32_t *);
int w16ui_runtime_make_callback(void *,uint32_t,uint16_t,uintptr_t *);
int w16ui_runtime_make_callback_as(void *,uint32_t,uint16_t,unsigned,uintptr_t *);
void w16ui_runtime_revoke_callback(void *,uintptr_t);
int w16ui_runtime_make_stub(void *,uintptr_t,uint32_t *);
void w16ui_runtime_revoke_stub(void *,uint32_t);
int w16ui_runtime_emit_callback(uint8_t *,uint32_t,uint32_t,uint16_t,uint32_t);
int w16ui_runtime_emit_abort(uint8_t *,uint32_t,uint32_t,uint16_t,uint32_t);
int w16ui_runtime_emit_help(uint8_t *,uint32_t,uint32_t,uint16_t,uint32_t);   /* fx-pointprint c34 */
int w16ui_runtime_callback_target(struct w16ui_binding *,uint32_t,unsigned,uint16_t,uint32_t *);
int w16ui_runtime_invoke_callback(struct w16ui_binding *,const struct w16_callback_frame *,uint16_t,uint32_t *);
/* Only after native windows/timers/IPC are removed and callback workers drain. */
int w16ui_runtime_dispose_callbacks(struct w16ui_binding *);
#endif
