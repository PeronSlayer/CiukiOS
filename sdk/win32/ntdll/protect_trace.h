/* Private observer implementation, not a public SDK interface.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef W32_PROTECT_TRACE_H
#define W32_PROTECT_TRACE_H
#include <w32/ldr.h>
#include <ciuki/abi.h>
void w32_trace_begin(void);
int w32_trace_active(void);
void w32_trace_imports(struct w32_loader *,struct w32_module *);
void w32_trace_bound(struct w32_loader *,struct w32_module *);
void w32_trace_drop(struct w32_loader *,struct w32_module *);
void w32_trace_thread_drop(struct w32_teb *);
void w32_trace_loader_drop(struct w32_loader *);
#ifdef W32_HOST_MODEL
int w32_trace_import_entry_only(struct w32_loader *,struct w32_module *,ULONG);
#endif
void w32_trace_seh(ULONG,const struct w32_exception *,const struct w32_context *,
                   const struct w32_context *,uintptr_t,ULONG);
#endif
