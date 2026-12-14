/* Link-only stand-ins for kernel32 entry points that files.c, text.c and
 * wide.c reference outside the named pipe paths. Any call is a test bug.
 * Kept apart from the Win32 headers: only the symbol names matter.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <stdlib.h>
#define UNUSED(name) void name(void); void name(void) { fprintf(stderr, "unexpected call: %s\n", #name); abort(); }
UNUSED(GetBinaryTypeA) UNUSED(GetEnvironmentVariableA) UNUSED(GetPrivateProfileIntA) UNUSED(GetPrivateProfileStringA)
UNUSED(GetPrivateProfileStructA) UNUSED(GetProfileStringA) UNUSED(k32_delay_move)
#if !defined(RPC_NP_TEST) && !defined(NPIPE_TEST_TICK)   /* rpc_np_transport_test.c models GetTickCount and w32_strlen
 * (start_rpcss); kernel32_npipe_test.c models the tick clock (fx-followups8 round 2: npipe.c's shutdown bound) */
UNUSED(GetTickCount)
#endif

UNUSED(OutputDebugStringA) UNUSED(RtlUpcaseUnicodeChar) UNUSED(SearchPathA)
#ifndef NTDEVICE_TEST   /* kernel32_ntdevice_test.c models the log and the memory query (fx-safedisc round 4) */
UNUSED(w32_diag)
#endif
UNUSED(w32_put32) UNUSED(w32_strcmp) UNUSED(w32_stricmp)
#ifndef RPC_NP_TEST   /* the system directory path: rpc_np_transport_test.c has these */
UNUSED(w32_strlen) UNUSED(w32_copy) UNUSED(w32_fill)
#endif
UNUSED(WritePrivateProfileStringA) UNUSED(WritePrivateProfileStructA)
UNUSED(CreateFileMappingA) UNUSED(CreateSemaphoreA) UNUSED(DosDateTimeToFileTime) UNUSED(FileTimeToDosDateTime)
UNUSED(FileTimeToLocalFileTime) UNUSED(FileTimeToSystemTime) UNUSED(k32_current_bias) UNUSED(OpenEventA)
UNUSED(OpenSemaphoreA)
#ifndef NTDEVICE_TEST
UNUSED(VirtualQuery)
#endif
/* wide.c's directory helpers (fx-gap61): GetSystem/WindowsDirectory and the TEMP path. */
#ifndef RPC_NP_TEST   /* start_rpcss reaches GetSystemDirectoryW: rpc_np_transport_test.c models them */
UNUSED(GetSystemDirectoryA) UNUSED(GetWindowsDirectoryA) UNUSED(GetTempPathA)
#endif
