/* Only the heap boundary: do not import kernel ABI macros into the C CRT. */
#include "windef.h"
void *W32API GetProcessHeap(void);
void *W32API HeapAlloc(void *,uint32_t,uint32_t);
void *W32API HeapReAlloc(void *,uint32_t,void *,uint32_t);
int W32API HeapFree(void *,uint32_t,void *);
static inline void *glu_bounded_alloc(void *h,uint32_t flags,uint32_t n) {
  return n<=64u*1024*1024 ? HeapAlloc(h,flags,n) : 0;
}
static inline void *glu_bounded_realloc(void *h,uint32_t flags,void *p,uint32_t n) {
  return n<=64u*1024*1024 ? HeapReAlloc(h,flags,p,n) : 0;
}
#define HeapAlloc glu_bounded_alloc
#define HeapReAlloc glu_bounded_realloc
