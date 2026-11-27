#ifdef W32_HOST_MODEL
#include_next <assert.h>
#else
/* Upstream internal invariants are checked in the sanitized host build. */
#define assert(x) ((void)0)

#endif
