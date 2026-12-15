/* Private API-boundary trace checkpoints, including GetProcAddress results
 * and ordinal imports. No exported interface or application buffer access.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef K32_TRACE_CHECKPOINT_H
#define K32_TRACE_CHECKPOINT_H
#include <w32/shims.h>
#include "../services/observation.h"
#ifdef W32_HOST_MODEL
extern const struct ciuki_w32_compat *w32_shim_current(void) __attribute__((weak));
#endif
static inline void k32_trace_before(const char *symbol, DWORD scalar) {
#ifdef W32_HOST_MODEL
  if (!w32_shim_current) return;
#endif
  const struct ciuki_w32_compat *compat=w32_shim_current();
  if (!compat || !(compat->mask&W32_SHIM_BIT(W32_SH_SECDRV))) return;
  DWORD saved=GetLastError();
  struct ciuki_w32_diagnostic a={.header=K32_HEADER(W32_DIAGNOSTIC,a),.kind=CIUKI_W32_DIAG_TRACE};
  struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_ENTER,.module="kernel32.dll"};
  for (unsigned i=0;symbol[i]&&i+1<sizeof(r.symbol);i++) r.symbol[i]=symbol[i];
  r.value[0]=scalar;r.value[4]=1;r.value[9]=saved;r.value[12]=1;r.value[13]=1;
  /* id=0 denotes this actual boundary, not the import observer's entry.
   * Kernel checks shim/window/budget; a closed window remains closed. */
  for (unsigned i=0;i<sizeof(r);i++) a.payload[i]=((const uint8_t *)&r)[i];
  w32_ciuki_call(&a,sizeof(a));
  SetLastError(saved);
}
/* A real completion, even when the import observer has exhausted its
 * continuation slots. Scalars only: never inspect heap or caller memory.
 * id=0 identifies an API boundary; entry_only=0 makes the result usable. */
static inline void k32_trace_heap_result(HANDLE heap, DWORD flags, DWORD bytes, void *result) {
#ifdef W32_HOST_MODEL
  if (!w32_shim_current) return;
#endif
  const struct ciuki_w32_compat *compat=w32_shim_current();
  if (!compat || !(compat->mask&W32_SHIM_BIT(W32_SH_SECDRV))) return;
  DWORD saved=GetLastError();
  struct ciuki_w32_diagnostic a={.header=K32_HEADER(W32_DIAGNOSTIC,a),.kind=CIUKI_W32_DIAG_TRACE};
  struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_LEAVE,.module="kernel32.dll",.symbol="HeapAlloc"};
  r.value[0]=K32_PTR(heap);r.value[1]=flags;r.value[2]=bytes;r.value[4]=7;
  r.value[7]=K32_PTR(result);r.value[9]=saved;r.value[12]=1;
  for (unsigned i=0;i<sizeof(r);i++) a.payload[i]=((const uint8_t *)&r)[i];
  /* HeapAlloc may run from DllMain with the loader lock held. */
  w32_observe_resident(&a,sizeof(a),CIUKI_W32_DIAG_TRACE);
  SetLastError(saved);
}
#endif
