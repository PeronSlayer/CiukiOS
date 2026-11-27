/* SPDX-License-Identifier: MIT
 * deskicons test build of libdeskui's fileicon.c with the cache lock exposed, so that a test can hold it as a
 * publishing worker does (the frame after a full-screen lease). Replaces apps/libdeskui/fileicon.c in the link. */
#include "fileicon.c"   /* found through -I <tree>/apps/libdeskui */
pthread_mutex_t *ic_cache_lock(void) { return &C.lock; }
