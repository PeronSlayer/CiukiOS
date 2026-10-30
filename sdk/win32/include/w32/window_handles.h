/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_W32_WINDOW_HANDLES_H
#define CIUKI_W32_WINDOW_HANDLES_H
#include <stdint.h>
/* HWND is a void pointer, including in the host facade. */
#define HWND_MESSAGE ((void *)(intptr_t)-3)
#endif
