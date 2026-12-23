/* SPDX-License-Identifier: MIT
 * fx-chromeh6 part 4: Mesa 26.2.2 src/gallium/auxiliary/util/u_debug_cb.h
 * (u_default_set_debug_callback stores the callback in pipe_context.debug).
 * 21.3.9's pipe_context has no debug member and its frontends call
 * set_debug_callback only when the driver sets it (st_context.c); the
 * Chrome9 driver emits no debug message, so its context leaves the hook
 * unset (adapted hunk, PATCHES.md). Only the includes remain. */
#include "util/u_debug.h"
#include "pipe/p_context.h"
