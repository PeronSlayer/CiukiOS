/* Actual i386 stdcall calls imported from IMM32 (or native sanitizer calls).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/user32/imm.h"
extern DWORD W32API AdapterImm(DWORD, DWORD);
#define EXPECT(c) do { if(!(c)) return __LINE__; } while(0)
int entry(void) {
  HWND a=(HWND)(uintptr_t)AdapterImm(0,0),b=(HWND)(uintptr_t)AdapterImm(0,0);
  EXPECT(a && b);
  HANDLE d=ImmGetContext(a),c=ImmCreateContext();
  EXPECT(d && c && d!=c && ImmGetContext(b)==d);
  EXPECT(ImmAssociateContext(a,0)==d && !ImmGetContext(a));
  EXPECT(!ImmAssociateContext(a,d) && ImmGetContext(a)==d);
  EXPECT(ImmAssociateContext(a,c)==d && ImmGetContext(a)==c);
  EXPECT(!ImmAssociateContext(a,(HANDLE)0xffffffffu) && ImmGetContext(a)==c);
  EXPECT(!ImmGetContext((HWND)0xffffffffu));
  EXPECT(ImmReleaseContext(a,c) && ImmReleaseContext(0,0));
  EXPECT(ImmSetOpenStatus(c,0) && !ImmGetOpenStatus(c));
  EXPECT(!ImmSetOpenStatus(c,1) && !ImmGetOpenStatus(c));
  EXPECT(!ImmIsIME((HANDLE)0x4090409) && !ImmGetDefaultIMEWnd(a));
  EXPECT(!ImmNotifyIME(0,0x15,4,0) && !ImmNotifyIME(c,0x15,4,0));
  EXPECT(!ImmIsUIMessageA(a,0x10f,0,0) && !ImmIsUIMessageW(a,0x10f,0,0));
  unsigned char bytes[4]={0xa5,0xa5,0xa5,0xa5};
  EXPECT(ImmGetCompositionStringA(c,8,bytes,4)==-1);
  EXPECT(ImmGetCompositionStringW(c,8,bytes,4)==-1);
  EXPECT(ImmGetCompositionStringW(0,8,bytes,4)==-2);
  EXPECT(bytes[0]==0xa5 && bytes[3]==0xa5);
  EXPECT(!ImmSetCompositionFontA(c,bytes) && !ImmSetCompositionFontW(c,bytes));
  EXPECT(!ImmSetCompositionWindow(c,bytes));
  AdapterImm(2,2);
  EXPECT(!ImmDestroyContext(c) && !ImmSetOpenStatus(c,0));
  EXPECT(!ImmAssociateContext(a,0));
  HANDLE foreign=ImmCreateContext();EXPECT(foreign);
  AdapterImm(3,0);
  EXPECT(!ImmDestroyContext(foreign));
  AdapterImm(2,1);
  EXPECT(!ImmAssociateContext(a,foreign) && ImmGetContext(a)==c);
  AdapterImm(1,(DWORD)(uintptr_t)a);
  EXPECT(!ImmGetContext(a) && ImmSetOpenStatus(c,0));
  EXPECT(ImmDestroyContext(c) && !ImmDestroyContext(c));
  EXPECT(!ImmDestroyContext(d));
  AdapterImm(3,0);
  EXPECT(!ImmSetOpenStatus(d,0) && !ImmGetContext(b));
  a=(HWND)(uintptr_t)AdapterImm(0,0);
  EXPECT(ImmGetContext(a) && ImmGetContext(a)!=d);
  EXPECT(!ImmAssociateContext(a,c));
  AdapterImm(3,0);
  EXPECT(!AdapterImm(4,0));
  return 0;
}
#ifdef W32_HOST_MODEL
#include <stdio.h>
int main(void) {
  int result=entry();
  if(!result) { puts("PASS IMM contexts");fflush(stdout); }
  return result;
}
#endif
