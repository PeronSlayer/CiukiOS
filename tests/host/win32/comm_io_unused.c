/* Link-only stand-ins for kernel32 entry points that files.c, npipe.c,
 * text.c and wide.c reference outside the COM paths of
 * kernel32_comm_io_test.c. Any call is a test bug.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <stdlib.h>
#define UNUSED(name) void name(void); void name(void) { fprintf(stderr, "unexpected call: %s\n", #name); abort(); }
UNUSED(CreateFileMappingA) UNUSED(CreateSemaphoreA) UNUSED(DosDateTimeToFileTime) UNUSED(FileTimeToDosDateTime)
UNUSED(FileTimeToLocalFileTime) UNUSED(FileTimeToSystemTime) UNUSED(FreeLibrary) UNUSED(GetBinaryTypeA)
UNUSED(GetPrivateProfileIntA) UNUSED(GetPrivateProfileStringA) UNUSED(GetPrivateProfileStructA) UNUSED(GetProcAddress)
UNUSED(GetProfileStringA) UNUSED(GetSystemDirectoryA) UNUSED(GetTempPathA) UNUSED(GetWindowsDirectoryA)
UNUSED(k32_current_bias) UNUSED(k32_delay_move) UNUSED(LoadLibraryA) UNUSED(OpenEventA) UNUSED(OpenSemaphoreA)
UNUSED(OutputDebugStringA) UNUSED(RtlUpcaseUnicodeChar) UNUSED(SearchPathA) UNUSED(VirtualQuery) UNUSED(w32_diag)
UNUSED(w32_strcmp) UNUSED(w32_stricmp) UNUSED(WritePrivateProfileStringA) UNUSED(WritePrivateProfileStructA)
