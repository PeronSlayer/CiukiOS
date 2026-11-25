/* Private compilation-view hooks. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86fbman.h"
int ciuki_r128_kept(void);
int ciuki_r128_loading(void);
void ciuki_r128_memory(ScrnInfoPtr, BoxPtr);
FBAreaPtr ciuki_r128_cursor_area(ScreenPtr, int, int, int, MoveAreaCallbackProcPtr, RemoveAreaCallbackProcPtr, pointer);

int ciuki_r128_pitch(ScrnInfoPtr);
void ciuki_r128_keep_controllers(ScrnInfoPtr);
