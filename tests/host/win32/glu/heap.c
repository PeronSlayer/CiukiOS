/* Win32 heap boundary only; algorithms and nonlocal goto are production.
 * SPDX-License-Identifier: MIT */
#include <w32/kernel32.h>
#include <assert.h>
#include <stdlib.h>
static unsigned live;
int glu_fail_after=-1;
unsigned glu_heap_live(void) { return live; }
static int fail(void) {
  if (glu_fail_after<0) return 0;
  return !glu_fail_after--;
}
HANDLE W32API GetProcessHeap(void) { return (HANDLE)1; }
void *W32API HeapAlloc(HANDLE h,DWORD flags,DWORD n) {
  assert(h==(HANDLE)1 && !(flags&~8u));
  if (fail()) return 0;
  void *p=flags&8 ? calloc(1,n) : malloc(n);
  if(p)live++;
  return p;
}
void *W32API HeapReAlloc(HANDLE h,DWORD flags,void *p,DWORD n) {
  assert(h==(HANDLE)1 && !flags && p);
  if(fail())return 0;
  return realloc(p,n);
}
BOOL W32API HeapFree(HANDLE h,DWORD flags,void *p) {
  assert(h==(HANDLE)1 && !flags);
  if(p) { assert(live);live--;free(p); }
  return 1;
}
