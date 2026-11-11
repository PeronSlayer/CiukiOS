/* Link-only stand-ins for kernel32 entry points that files.c, text.c and
 * wide.c reference outside the named pipe paths. Any call is a test bug.
 * Kept apart from the Win32 headers: only the symbol names matter.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <stdlib.h>
#define UNUSED(name) void name(void); void name(void) { fprintf(stderr, "unexpected call: %s\n", #name); abort(); }
UNUSED(GetBinaryTypeA) UNUSED(GetEnvironmentVariableA) UNUSED(GetPrivateProfileIntA) UNUSED(GetPrivateProfileStringA)
UNUSED(GetPrivateProfileStructA) UNUSED(GetProfileStringA) UNUSED(GetTickCount) UNUSED(k32_delay_move)
UNUSED(OutputDebugStringA) UNUSED(RtlUpcaseUnicodeChar) UNUSED(SearchPathA) UNUSED(w32_copy) UNUSED(w32_diag)
UNUSED(w32_fill) UNUSED(w32_put32) UNUSED(w32_strcmp) UNUSED(w32_stricmp) UNUSED(w32_strlen)
UNUSED(WritePrivateProfileStringA) UNUSED(WritePrivateProfileStructA)
UNUSED(CreateFileMappingA) UNUSED(CreateSemaphoreA) UNUSED(DosDateTimeToFileTime) UNUSED(FileTimeToDosDateTime)
UNUSED(FileTimeToLocalFileTime) UNUSED(FileTimeToSystemTime) UNUSED(k32_current_bias) UNUSED(OpenEventA)
UNUSED(OpenSemaphoreA) UNUSED(VirtualQuery)
