/* fx-t31-ddraw: native compile of Wine's filedlg31.c (fd31_tree_test.c).
 * The PE build takes the wcs functions from msvcrt (16-bit WCHAR); the host
 * C library's are 32-bit, so the unit gets its own.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_NO_STATUS
#define wcslen fd31_wcslen
#define wcschr fd31_wcschr
#define wcsrchr fd31_wcsrchr
#define wcsicmp fd31_wcsicmp
#include <stddef.h>
#include <windef.h>
#include <winbase.h>
extern HANDLE WINAPI GetProcessHeap(void);
size_t fd31_wcslen(const WCHAR *);
WCHAR *fd31_wcschr(const WCHAR *, WCHAR);
WCHAR *fd31_wcsrchr(const WCHAR *, WCHAR);
int fd31_wcsicmp(const WCHAR *, const WCHAR *);
