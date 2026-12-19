/* Process-fatal BO invariants contain the retained native execution scope.
 * No kernel panic and no continuation after a failed invariant. MIT. */
#ifndef XDDX_LIBDRM_ASSERT_H
#define XDDX_LIBDRM_ASSERT_H
void xddx_libdrm_abort(void) __attribute__((noreturn));
#undef assert
#define assert(expression) ((expression) ? (void)0 : xddx_libdrm_abort())
#endif
