/* Freestanding assertion reports through the server's fault latch.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_ASSERT_H
#define XDDX_ASSERT_H
void FatalError(const char *, ...);
#define assert(test) ((test) ? (void)0 : FatalError("assertion failed: %s", #test))
#endif
