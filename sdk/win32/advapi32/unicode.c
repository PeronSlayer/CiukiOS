/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#ifdef W32_HOST_MODEL
#define IMPORT
#else
#define IMPORT __declspec(dllimport)
#endif
IMPORT uint8_t W32API RtlIsTextUnicode(const void *, int, int *);
int W32API IsTextUnicode(const void *buffer, int bytes, int *tests)
{
    return RtlIsTextUnicode(buffer,bytes,tests) != 0;
}
