/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_SHELL_LINK_DIALOG_H
#define CIUKI_SHELL_LINK_DIALOG_H
#include <w32/shell.h>
/* OPENFILENAME version 4, the Windows 98 common-dialog layout. Private to
 * this call site: the later NT-only trailing members are not passed. */
struct link_openfile {
  DWORD size;
  HANDLE owner;
  HANDLE instance;
  const WCHAR *filter;
  WCHAR *custom;
  DWORD max_custom;
  DWORD filter_index;
  WCHAR *file;
  DWORD max_file;
  WCHAR *file_title;
  DWORD max_title;
  const WCHAR *directory;
  const WCHAR *title;
  DWORD flags;
  uint16_t file_offset;
  uint16_t extension_offset;
  const WCHAR *extension;
  intptr_t data;
  void *hook;
  const WCHAR *template_name;
};
#ifndef W32_HOST_MODEL
_Static_assert(sizeof(struct link_openfile)==76,"Windows 98 OPENFILENAME v4");
#endif
#endif
