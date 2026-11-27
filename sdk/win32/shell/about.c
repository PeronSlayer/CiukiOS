/* ShellAboutA/W. SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Windows 98 shell32: INT ShellAboutA(HWND hWnd, LPCSTR szApp, LPCSTR szOtherStuff, HICON hIcon),
 * TRUE on success and FALSE on failure with GetLastError (Microsoft Learn, shellapi.h ShellAboutW;
 * Wine dlls/shell32/shell32_main.c). The About window is the desktop's: user32's private
 * CiukiShellAboutA/W (sdk/win32/user32/shell_integration.c) build the request and send it
 * ("title#first line" split, szOtherStuff lines, UTF-8, limits).
 *
 * Like Windows the About window is modal to hWnd's top-level window and shows hIcon. Difference, recorded in
 * docs/validation/2026-11-19-aboutui-shellabout.md: the call returns TRUE as soon as the desktop has accepted the
 * request, where Windows returns after the user closed its dialog; a NULL hIcon shows the asking window's icon,
 * where Windows shows its default icon. */
#include <w32/shell.h>
#include <w32/user32.h>
extern BOOL W32API CiukiShellAboutA(HWND,const char *,const char *,HICON);
extern BOOL W32API CiukiShellAboutW(HWND,const WCHAR *,const WCHAR *,HICON);
int W32API ShellAboutA(HWND window,const char *app,const char *other,HICON icon){
  return CiukiShellAboutA(window,app,other,icon) ? 1 : 0;
}
int W32API ShellAboutW(HWND window,const WCHAR *app,const WCHAR *other,HICON icon){
  return CiukiShellAboutW(window,app,other,icon) ? 1 : 0;
}
