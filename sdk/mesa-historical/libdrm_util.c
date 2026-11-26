/* SPDX-License-Identifier: MIT
 * Allocator service for the preserved complete libdrm hash/PRNG utilities.
 * xf86drm.c's drmMalloc zeroes a successful allocation; it is not necessary
 * to import a second OS/device-I/O personality for these two pure utilities. */
#include <stdlib.h>
#include "xf86drm.h"

void *drmMalloc(int bytes)
{
    return bytes < 0 ? NULL : calloc(1, (size_t)bytes);
}

void drmFree(void *pointer)
{
    free(pointer);
}
