/* Private completion notifications; existing transport, no SDK ABI additions.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_PLAY_NOTIFY_H
#define CIUKI_PLAY_NOTIFY_H
#ifndef CIUKI_GL_NATIVE
#include <w32/services.h>
#ifdef W32_HOST_MODEL
#pragma weak w32_diag
#endif
static inline void play_notify(const char *module, const char *event)
{
#ifdef W32_HOST_MODEL
    if (!w32_diag) return;
#endif
    w32_diag("play",module,event);
}
#else
static inline void play_notify(const char *module, const char *event) { (void)module; (void)event; }
#endif
#endif
