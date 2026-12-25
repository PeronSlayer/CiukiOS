/* <assert.h> of the Intel UXA composition: C's NDEBUG contract (the release
 * configuration compiles assertions out, config.h NDEBUG as configure.ac
 * 497-498), and an assertion a unit enables itself (uxa/i965_video.c 49-50
 * #undef NDEBUG) ends in the server's contained process-fatal path, as
 * libdrm-intel's do (xddx/include/libdrm/assert.h): no kernel panic, no
 * continuation. Deliberately without an include guard (C11 7.2: assert is
 * redefined at each inclusion by the current NDEBUG). SPDX-License-Identifier: MIT */
void xddx_libdrm_abort(void) __attribute__((noreturn));
#undef assert
#ifdef NDEBUG
#define assert(expression) ((void)0)
#else
#define assert(expression) ((expression) ? (void)0 : xddx_libdrm_abort())
#endif
