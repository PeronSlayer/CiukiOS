/* Private USER/IMM implementation interface; not an SDK header.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef U32_IMM_H
#define U32_IMM_H
#include <w32/user32.h>
HANDLE W32API ImmCreateContext(void);
BOOL W32API ImmDestroyContext(HANDLE);
HANDLE W32API ImmAssociateContext(HWND, HANDLE);
HANDLE W32API ImmGetContext(HWND);
BOOL W32API ImmReleaseContext(HWND, HANDLE);
BOOL W32API ImmSetOpenStatus(HANDLE, BOOL);
BOOL W32API ImmGetOpenStatus(HANDLE);
BOOL W32API ImmNotifyIME(HANDLE, DWORD, DWORD, DWORD);
BOOL W32API ImmIsIME(HANDLE);
HWND W32API ImmGetDefaultIMEWnd(HWND);
LONG W32API ImmGetCompositionStringA(HANDLE, DWORD, void *, DWORD);
LONG W32API ImmGetCompositionStringW(HANDLE, DWORD, void *, DWORD);
BOOL W32API ImmSetCompositionFontA(HANDLE, const void *);
BOOL W32API ImmSetCompositionFontW(HANDLE, const void *);
BOOL W32API ImmSetCompositionWindow(HANDLE, const void *);
BOOL W32API ImmIsUIMessageA(HWND, UINT, WPARAM, LPARAM);
BOOL W32API ImmIsUIMessageW(HWND, UINT, WPARAM, LPARAM);
void u32_imm_cleanup(DWORD);
#endif
