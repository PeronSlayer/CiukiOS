/* Kernel DDX release profile; no process-abort or panic service. */
#ifndef XDDX_ASSERT_H
#define XDDX_ASSERT_H
#ifdef NDEBUG
#define assert(expression) ((void)0)
#else
#error DDX assertions require an explicitly selected release profile
#endif
#endif
