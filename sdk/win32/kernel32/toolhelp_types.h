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
/* HEAPLIST32 and HEAPENTRY32 (Windows 98 tlhelp32.h; fx-gap61 w32r3). */
struct heap_list_entry {
  DWORD size, pid;
  uintptr_t heap;
  DWORD flags;
};
struct heap_entry {
  DWORD size;
  HANDLE handle;
  uintptr_t address;
  DWORD block_size, flags, lock_count, reserved, pid;
  uintptr_t heap;
};
#define K32_HF32_DEFAULT 1u
#define K32_LF32_FIXED 1u
#define K32_LF32_FREE 2u
#define K32_LF32_MOVEABLE 4u
#endif
