/* Native host facade for the pinned Wine C sources. No PE ABI evidence.
 * SPDX-License-Identifier: MIT */
#define WIN32_NO_STATUS
#define GetDC d3d_native_GetDC
#define ReleaseDC d3d_native_ReleaseDC
#define RegisterClassA d3d_native_RegisterClassA
#define CreateWindowExA d3d_native_CreateWindowExA
#define DestroyWindow d3d_native_DestroyWindow
#define DefWindowProcA d3d_native_DefWindowProcA
#define AdjustWindowRect d3d_native_AdjustWindowRect
#define GetProcessHeap d3d_native_GetProcessHeap
#define HeapAlloc d3d_native_HeapAlloc
#define HeapFree d3d_native_HeapFree
#define HeapReAlloc d3d_native_HeapReAlloc
#define GetProcAddress d3d_native_GetProcAddress
#define LoadLibraryA d3d_native_LoadLibraryA
#define LoadLibraryW d3d_native_LoadLibraryW
#define FreeLibrary d3d_native_FreeLibrary
#define GetModuleHandleA d3d_native_GetModuleHandleA
#define GetModuleHandleW d3d_native_GetModuleHandleW
#define WriteFile d3d_native_WriteFile
#define ExitProcess d3d_native_ExitProcess
#define GetVersion d3d_native_GetVersion
#define GetLastError d3d_native_GetLastError
#define SetLastError d3d_native_SetLastError
#define stricmp strcasecmp
#define wcslen d3d_native_wcslen
#define wcscpy d3d_native_wcscpy
#define wcscmp d3d_native_wcscmp
#define wcsncmp d3d_native_wcsncmp
#define wcsncpy d3d_native_wcsncpy
#define wcschr d3d_native_wcschr
#define wcsrchr d3d_native_wcsrchr
#include <strings.h>
#include <windef.h>
#include <winbase.h>
/* WINE_UNIX_LIB suppresses the TEB-based Windows inline; use the host heap. */
extern HANDLE GetProcessHeap(void);
extern DWORD GetLastError(void);
extern void SetLastError(DWORD);
#include <stdint.h>
#define I64_MAX INT64_MAX
#define UI64_MAX UINT64_MAX
/* WINE_UNIX_LIB hides the Windows FormatMessage declarations. */
#include <stdarg.h>
extern DWORD WINAPI FormatMessageA(DWORD,const void *,DWORD,DWORD,char *,DWORD,va_list *);
#undef GetCurrentThreadId
#define GetCurrentThreadId() 1u
#undef GetCurrentThread
#define GetCurrentThread() ((HANDLE)(intptr_t)-2)
