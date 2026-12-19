/* Private extension of the fx-gtasd HeapAlloc completion. The result is
 * independent of the import observer's finite return gates.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef K32_HEAP_TRACE_H
#define K32_HEAP_TRACE_H
#include "trace_checkpoint.h"

/* fx-gtamenu: ntdll's protection-trace window (protect_trace.c). The kernel
 * keeps a heap boundary only while that window is open (diagnostics.c
 * trace_record_impl answers TRACE_OFF before BEGIN and after END or the
 * graphics handover, and never reopens it), so a SECDRV process that runs
 * on after the window closed made one W32_DIAGNOSTIC system call for every
 * HeapAlloc and HeapSize and two for every HeapFree and HeapReAlloc for the
 * rest of its life. Windows' HeapAlloc enters no kernel at all. */
#ifdef W32_HOST_MODEL
extern int w32_trace_active(void) __attribute__((weak));
#else
extern int w32_trace_active(void);
#endif

static inline int k32_heap_traced(void) {
#ifdef W32_HOST_MODEL
    if (!w32_shim_current || !w32_trace_active) return 0;
#endif
    if (!w32_trace_active()) return 0;
    const struct ciuki_w32_compat *compat = w32_shim_current();
    return compat && (compat->mask & W32_SHIM_BIT(W32_SH_SECDRV));
}

/* Pass only scalar arguments. Capture the return address in the exported
 * API body. The kernel retains these scalars without dereferencing them. */
static inline void k32_heap_trace(const char *api, int before, HANDLE heap, DWORD flags,
                                  DWORD arg3, DWORD arg4, DWORD result, void *caller) {
    struct w32_teb *teb = NtCurrentTeb();
    DWORD saved = teb->LastErrorValue;
    /* Aggregate initializers can call imported memset/memcpy. Those IAT
     * entries have tracing gates of their own, which may allocate. */
    struct ciuki_w32_diagnostic a;
    struct ciuki_w32_trace r;
    volatile uint8_t *bytes = (volatile uint8_t *)&r;
    for (unsigned i = 0; i < sizeof(r); i++) bytes[i] = 0;
    a.header = K32_HEADER(W32_DIAGNOSTIC, a);
    a.kind = CIUKI_W32_DIAG_TRACE;
    a.pid = a.tid = a.status = 0;
    r.event = before ? CIUKI_W32_TRACE_ENTER : CIUKI_W32_TRACE_LEAVE;
    for (unsigned i = 0; i < sizeof("kernel32.dll"); i++) r.module[i] = "kernel32.dll"[i];
    for (unsigned i = 0; api[i] && i + 1 < sizeof(r.symbol); i++) r.symbol[i] = api[i];
    r.value[0] = K32_PTR(heap);
    r.value[1] = flags;
    r.value[2] = arg3;
    r.value[3] = arg4;
    r.value[4] = api[4] == 'R' ? 15 : 7;
    r.value[7] = result;
    r.value[9] = saved;
    r.value[10] = K32_PTR(caller);
    r.value[11] = K32_PTR(teb->ProcessEnvironmentBlock);
    r.value[12] = 1;
    r.value[13] = before;
    for (unsigned i = 0; i < sizeof(r); i++) a.payload[i] = bytes[i];
    w32_observe_resident(&a, sizeof(a), CIUKI_W32_DIAG_TRACE);
    teb->LastErrorValue = saved;
}
#endif
