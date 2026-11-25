/* Library sources use NDEBUG; no kernel panic path. SPDX-License-Identifier: MIT */
#ifdef NDEBUG
#define assert(expr) ((void)0)
#else
#error "A DDX library must handle errors without assertions"
#endif
