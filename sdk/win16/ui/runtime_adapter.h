/* Private P9 integration glue. Include sdk/win16/rt in the include path.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_WIN16_UI_RUNTIME_ADAPTER_H
#define CIUKI_WIN16_UI_RUNTIME_ADAPTER_H
#include <abi16.h>
#include "internal.h"

/* `arguments` points to the first stack byte after the FAR return address;
 * implementation in w16_export has this exact function signature. The RUN
 * loop owns RETF, stack cleanup and AX/DX updates, including nonlocal exits. */
uint32_t w16ui_runtime_invoke(struct w16ui *,const struct w16_export *,uint32_t,uint32_t *);
int w16ui_runtime_export(const char *,unsigned,const char *,struct w16_export *);
int w16ui_runtime_callback(const struct w16ui_message *,uint32_t,unsigned,struct w16_callback_frame *);
#endif
