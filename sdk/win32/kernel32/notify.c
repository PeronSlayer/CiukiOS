/* Directory change notifications: FindFirstChangeNotificationA/W,
 * FindNextChangeNotification, FindCloseChangeNotification (fx-gap61 w32r3).
 *
 * Ported from Wine 10.0 dlls/kernelbase/file.c (FindFirstChangeNotificationA/W,
 * FindNextChangeNotification, FindCloseChangeNotification), adapted at the
 * kernel boundary: Wine opens the directory with NtOpenFile and arms
 * NtNotifyChangeDirectoryFile (which the Wine server completes by
 * signalling the directory handle); CiukiOS has one kernel call that does
 * both, W32_F_WATCH of the Win32 file service, over the VFS watch registry
 * (src/kernel/fs/vfs.c, vfs_watch_*), and returns a waitable W32_OBJ_CHANGE
 * handle. FindNext re-arms it (W32_F_WATCH_NEXT); WaitForSingleObject and
 * WaitForMultipleObjects work on it like any waitable object; closing it
 * (FindCloseChangeNotification is CloseHandle in Wine too) ends the watch.
 *
 * Windows 98 semantics (Platform SDK January 1999 and Microsoft Learn,
 * FindFirstChangeNotification): the filter is a combination of
 * FILE_NOTIFY_CHANGE_FILE_NAME 1, DIR_NAME 2, ATTRIBUTES 4, SIZE 8,
 * LAST_WRITE 0x10 (LAST_ACCESS 0x20 and CREATION 0x40 are accepted, as on
 * NT); SECURITY 0x100 is accepted and never signalled (no ACLs on Windows
 * 9x). Unlike ReadDirectoryChangesW (NT only), the notification carries no
 * name: the program rescans. The handle is a SYNCHRONIZE object that stays
 * signalled until FindNextChangeNotification.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
extern int k32_narrow(const WCHAR *, char *, DWORD, DWORD);
extern BOOL W32API CloseHandle(HANDLE);
#define K32_ERROR_PATH_NOT_FOUND 3u
#define K32_ERROR_INVALID_NAME 123u

HANDLE W32API FindFirstChangeNotificationA(const char *path, BOOL subtree, DWORD filter) {
  char p[778];
  if (!path) {   /* Wine: RtlDosPathNameToNtPathName_U fails -> ERROR_PATH_NOT_FOUND */
    SetLastError(K32_ERROR_PATH_NOT_FOUND);
    return K32_INVALID;
  }
  if (!k32_path(path, p))
    return K32_INVALID;
  struct ciuki_w32_file_args a = {.action = W32_F_WATCH,
                                  .path = K32_PTR(p),
                                  .flags = filter,
                                  .low = !!subtree};
  if (!k32_file(&a))
    return K32_INVALID;
  return (HANDLE)(uintptr_t)a.result;
}
HANDLE W32API FindFirstChangeNotificationW(const WCHAR *path, BOOL subtree, DWORD filter) {
  char a[262];
  if (!path) {
    SetLastError(K32_ERROR_PATH_NOT_FOUND);
    return K32_INVALID;
  }
  if (!k32_narrow(path, a, sizeof(a), K32_ERROR_INVALID_NAME))
    return K32_INVALID;
  return FindFirstChangeNotificationA(a, subtree, filter);
}
BOOL W32API FindNextChangeNotification(HANDLE h) {
  struct ciuki_w32_file_args a = {.action = W32_F_WATCH_NEXT, .handle = K32_PTR(h)};
  return k32_file(&a);
}
BOOL W32API FindCloseChangeNotification(HANDLE h) { return CloseHandle(h); }
