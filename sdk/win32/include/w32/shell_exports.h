/* Explicit platform-owned export set; everything else stays in the reused
 * Wine module. SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_SHELL_EXPORTS_H
#define CIUKI_SHELL_EXPORTS_H
#define W32_SHELL_EXPORTS(X) \
 X(SHGetSpecialFolderPathA) X(SHGetSpecialFolderPathW) \
 X(SHGetSpecialFolderLocation) X(SHGetPathFromIDListA) X(SHGetPathFromIDListW) \
 X(SHGetFolderPathA) X(SHGetFolderPathW) X(SHGetKnownFolderPath) X(SHFileOperationA) \
 X(ShellExecuteA) X(ShellExecuteW) X(ShellExecuteExA) X(ShellExecuteExW) \
 X(FindExecutableA) X(SHAppBarMessage) X(Shell_NotifyIconA) X(Shell_NotifyIconW) \
 X(SHChangeNotify) X(DllGetClassObject) X(SHGetMalloc) X(SHGetFileInfoA) \
 X(ExtractIconA) X(ExtractIconW) X(ExtractIconExA) X(ExtractIconExW) \
 X(DragAcceptFiles) X(DragQueryFileA) X(DragQueryFileW) X(DragQueryPoint) X(DragFinish) \
 X(IsUserAnAdmin) /* sec-user-05 */ \
 X(ShellAboutA) X(ShellAboutW) /* fx-aboutui */
#endif
