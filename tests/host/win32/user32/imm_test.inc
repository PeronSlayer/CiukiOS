/* Production window and thread lifetime, including explicit NULL state.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/user32/imm.h"
static void test_imm(void) {
  unsigned diagnostics_before=imm_diagnostics;
  HWND a = CreateWindowExA(0,"USER fixture","IMM A",0,0,0,20,20,0,0,0,0);
  const WCHAR cls[] = {'U','S','E','R',' ','f','i','x','t','u','r','e',0};
  const WCHAR title[] = {'I','M','M',' ','W',0};
  HWND b = CreateWindowExW(0,cls,title,0,0,0,20,20,0,0,0,0);
  CHECK(a && b);
  HANDLE def = ImmGetContext(a);
  CHECK(def && ImmGetContext(b)==def && !ImmGetOpenStatus(def));
  CHECK(!ImmIsIME((HANDLE)0x4090409) && !ImmGetDefaultIMEWnd(a));
  CHECK(!ImmIsUIMessageA(a,0x10f,0,0) && !ImmIsUIMessageW(b,0x10f,0,0));
  CHECK(ImmReleaseContext(a,def));
  CHECK(ImmAssociateContext(a,0)==def && !ImmGetContext(a));
  CHECK(!ImmAssociateContext(a,0) && !ImmGetContext(a));
  CHECK(!ImmAssociateContext(a,def) && ImmGetContext(a)==def);
  CHECK(ImmSetOpenStatus(def,0) && !ImmGetOpenStatus(def));
  CHECK(!ImmSetOpenStatus(def,1) && !ImmGetOpenStatus(def));
  CHECK(!ImmDestroyContext(def));
  HANDLE own = ImmCreateContext();
  CHECK(own && own!=def && ImmAssociateContext(a,own)==def);
  CHECK(ImmGetContext(a)==own && ImmGetContext(b)==def);
  CHECK(!ImmAssociateContext(a,(HANDLE)1) && ImmGetContext(a)==own);
  CHECK(!ImmAssociateContext(0,own) && !ImmGetContext(0));
  CHECK(!ImmGetContext((HWND)1) && !ImmDestroyContext((HANDLE)1));
  CHECK(!ImmSetOpenStatus((HANDLE)1,0));
  CHECK(ImmReleaseContext((HWND)1,(HANDLE)1)); /* Wine convention */
  CHECK(!ImmNotifyIME(0,0x15,4,0) && !GetLastError());
  CHECK(!ImmNotifyIME(own,0x15,4,0));
  unsigned char buffer[8];memset(buffer,0xa5,sizeof(buffer));
  CHECK(ImmGetCompositionStringA(own,8,buffer,sizeof(buffer))==-1);
  CHECK(ImmGetCompositionStringW(own,8,buffer,sizeof(buffer))==-1);
  CHECK(ImmGetCompositionStringA(own,8,0,0)==-1);
  CHECK(ImmGetCompositionStringW((HANDLE)1,8,0,0)==-2);
  for (unsigned i=0;i<sizeof(buffer);i++) CHECK(buffer[i]==0xa5);
  CHECK(!ImmSetCompositionFontA(own,buffer));
  CHECK(!ImmSetCompositionFontW(own,buffer));
  CHECK(!ImmSetCompositionWindow(own,buffer));
  ui_kernel_switch(1);
  CHECK(!ImmDestroyContext(own) && !ImmSetOpenStatus(own,0));
  CHECK(!ImmAssociateContext(a,0));
  HWND foreign = CreateWindowExA(0,"USER fixture","IMM thread",0,0,0,20,20,0,0,0,0);
  CHECK(foreign);
  HANDLE foreign_def = ImmGetContext(foreign), foreign_own = ImmCreateContext();
  CHECK(foreign_def && foreign_own && foreign_def!=def);
  CHECK(!ImmAssociateContext(foreign,own) && ImmGetContext(foreign)==foreign_def);
  CHECK(ImmAssociateContext(foreign,foreign_own)==foreign_def);
  w32_user_thread_exit();
  CHECK(!IsWindow(foreign) && !ImmSetOpenStatus(foreign_def,0));
  CHECK(!ImmDestroyContext(foreign_own));
  /* A recycled thread record cannot resurrect the saved default token. */
  foreign_own = ImmCreateContext();
  CHECK(foreign_own && foreign_own!=foreign_def);
  DWORD victim = ui_kernel_tid();
  ui_kernel_switch(0);
  CHECK(ImmGetContext(a)==own);
  w32_user_thread_cleanup(victim);
  ui_kernel_switch(1);
  CHECK(!ImmDestroyContext(foreign_own));
  ui_kernel_switch(0);
  CHECK(DestroyWindow(a) && !ImmGetContext(a));
  CHECK(ImmSetOpenStatus(own,0)); /* window destruction does not own HIMC */
  CHECK(ImmDestroyContext(own) && !ImmDestroyContext(own));
  HWND replacement = CreateWindowExA(0,"USER fixture","IMM new",0,0,0,20,20,0,0,0,0);
  CHECK(replacement && ImmGetContext(replacement)==def);
  CHECK(!ImmAssociateContext(replacement,own) && ImmGetContext(replacement)==def);
  own = ImmCreateContext();
  CHECK(own && ImmAssociateContext(replacement,own)==def);
  CHECK(ImmDestroyContext(own) && !ImmGetContext(replacement));
  CHECK(!ImmAssociateContext(replacement,def) && ImmGetContext(replacement)==def);
  CHECK(DestroyWindow(replacement) && DestroyWindow(b));
  HANDLE held[128];unsigned used=0;
  while (used<128 && (held[used]=ImmCreateContext())) used++;
  CHECK(used>0 && used<128 && GetLastError()==8);
  CHECK(!ImmCreateContext());
  HANDLE stale=held[--used];CHECK(ImmDestroyContext(stale));
  own=ImmCreateContext();CHECK(own && own!=stale);
  CHECK(!ImmDestroyContext(stale) && ImmDestroyContext(own));
  while(used) CHECK(ImmDestroyContext(held[--used]));
  CHECK(imm_diagnostics==diagnostics_before);
  puts("PASS IMM production USER: A/W windows, save/restore, invalid handles, no IME, exhaustion, destruction, normal/forced thread exit");
}
