/* Private Toolhelp facade record, shared with console thread cleanup.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef K32_TOOLHELP_TYPES_H
#define K32_TOOLHELP_TYPES_H
#include <w32/kernel32.h>
struct process_entry {
  DWORD size, usage, pid;
  uintptr_t heap;
  DWORD module, threads, parent;
  LONG priority;
  DWORD flags;
  char exe[260];
};
#endif
