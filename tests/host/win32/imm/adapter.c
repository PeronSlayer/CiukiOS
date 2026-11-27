/* Boundary-only USER state for PE ABI calls. Window lifetime itself is
 * exercised separately by the production USER/kernel harness.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/user32/internal.h"
#include "../../../../sdk/win32/user32/imm.h"
struct u32_window u32_windows[U32_WINDOWS];
static struct u32_thread threads[U32_THREADS];
static DWORD tid=1, error;
static UINT depth;
void u32_lock(void) { depth++; }
void u32_unlock(int *unused) { (void)unused; depth--; }
DWORD u32_tid(void) { return tid; }
void W32API SetLastError(DWORD value) { error=value; }
DWORD W32API GetLastError(void) { return error; }
BOOL u32_fail(DWORD value) { SetLastError(value);return 0; }
struct u32_thread *u32_thread_for(DWORD id) {
  for(UINT i=0;i<U32_THREADS;i++) if(threads[i].id==id) return &threads[i];
  for(UINT i=0;i<U32_THREADS;i++) if(!threads[i].id) {
    threads[i].id=id;return &threads[i];
  }
  u32_fail(8);return 0;
}
struct u32_thread *u32_thread(void) { return u32_thread_for(tid); }
struct u32_window *u32_window(HWND h) {
  if(h) for(UINT i=0;i<U32_WINDOWS;i++) if(u32_windows[i].handle==h) return &u32_windows[i];
  return 0;
}
DWORD W32API AdapterImm(DWORD op, DWORD arg) {
  if(op==0) {
    for(UINT i=0;i<U32_WINDOWS;i++) if(!u32_windows[i].handle) {
      struct u32_window *w=&u32_windows[i];
      w->handle=(HWND)(uintptr_t)(i+1);w->tid=tid;return i+1;
    }
  }
  if(op==1) {
    struct u32_window *w=u32_window((HWND)(uintptr_t)arg);
    if(w) w32_fill(w,0,sizeof(*w));
  }
  if(op==2) tid=arg;
  if(op==3) {
    for(UINT i=0;i<U32_WINDOWS;i++) if(u32_windows[i].tid==tid) w32_fill(&u32_windows[i],0,sizeof(u32_windows[i]));
    u32_imm_cleanup(tid);
    for(UINT i=0;i<U32_THREADS;i++) if(threads[i].id==tid) w32_fill(&threads[i],0,sizeof(threads[i]));
  }
  if(op==4) return depth;
  return 0;
}
